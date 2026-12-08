// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/policy/core/common/cloud/network_name_cache.h"

#include <atomic>
#include <memory>
#include <string>

#include "base/functional/callback_helpers.h"
#include "base/memory/ref_counted.h"
#include "base/run_loop.h"
#include "base/synchronization/waitable_event.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/threading/platform_thread.h"
#include "base/threading/thread_restrictions.h"
#include "base/time/time.h"
#include "net/base/network_change_notifier.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace policy {

namespace {

using ConnectionType = net::NetworkChangeNotifier::ConnectionType;

class NetworkNameCacheTest : public testing::Test {
 protected:
  explicit NetworkNameCacheTest(
      base::test::TaskEnvironment::TimeSource time_source =
          base::test::TaskEnvironment::TimeSource::SYSTEM_TIME)
      : task_environment_(time_source) {}

  void NotifyNetworkChange(ConnectionType type) {
    net::NetworkChangeNotifier::NotifyObserversOfNetworkChangeForTests(type);
  }

  // Runs tasks on the main thread only, without waiting for (possibly hung)
  // ThreadPool tasks. Used to verify that something did *not* happen, which
  // `base::test::RunUntil()` cannot express.
  void RunMainThreadUntilIdle() { base::RunLoop().RunUntilIdle(); }

  base::test::TaskEnvironment task_environment_;
  std::unique_ptr<net::NetworkChangeNotifier> network_change_notifier_ =
      net::NetworkChangeNotifier::CreateMockIfNeeded();
};

class NetworkNameCacheMockTimeTest : public NetworkNameCacheTest {
 protected:
  NetworkNameCacheMockTimeTest()
      : NetworkNameCacheTest(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}
};

TEST_F(NetworkNameCacheTest, DoesNotQueryUntilRequested) {
  std::atomic<int> call_count{0};
  auto cache = NetworkNameCache::CreateForTesting(
      base::BindLambdaForTesting([&call_count] {
        call_count++;
        return std::string("WiFi");
      }));

  NotifyNetworkChange(ConnectionType::CONNECTION_WIFI);
  // Verifies that no query is made, so wait for all tasks, not for a value.
  task_environment_.RunUntilIdle();
  EXPECT_EQ(0, call_count.load());

  EXPECT_EQ("", cache->GetNetworkName());
  ASSERT_TRUE(
      base::test::RunUntil([&] { return cache->GetNetworkName() == "WiFi"; }));
  EXPECT_EQ(1, call_count.load());
}

TEST_F(NetworkNameCacheTest, DoesNotBlockCallingThreadWhenProviderHangs) {
  const base::PlatformThreadId main_thread_id =
      base::PlatformThread::CurrentId();
  std::atomic<base::PlatformThreadId> provider_thread_id{
      base::kInvalidThreadId};
  std::atomic<int> call_count{0};
  base::WaitableEvent provider_started;
  base::WaitableEvent unblock_provider;

  auto cache = NetworkNameCache::CreateForTesting(base::BindLambdaForTesting(
      [&provider_thread_id, &call_count, &provider_started, &unblock_provider] {
        provider_thread_id = base::PlatformThread::CurrentId();
        call_count++;
        provider_started.Signal();
        base::ScopedAllowBaseSyncPrimitivesForTesting allow_wait;
        unblock_provider.Wait();
        return std::string("EnterpriseWiFi-5G");
      }));

  // Returns immediately while the background query is blocked.
  EXPECT_EQ("", cache->GetNetworkName());
  {
    base::ScopedAllowBaseSyncPrimitivesForTesting allow_wait;
    provider_started.Wait();
  }
  EXPECT_NE(main_thread_id, provider_thread_id.load());

  // Subsequent calls also return immediately, without starting new queries.
  EXPECT_EQ("", cache->GetNetworkName());
  RunMainThreadUntilIdle();
  EXPECT_EQ(1, call_count.load());

  unblock_provider.Signal();
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return cache->GetNetworkName() == "EnterpriseWiFi-5G"; }));
  EXPECT_EQ(1, call_count.load());
}

TEST_F(NetworkNameCacheTest, RefreshesOnNetworkChangeAndClearsOnDisconnect) {
  std::atomic<int> call_count{0};
  auto cache = NetworkNameCache::CreateForTesting(
      base::BindLambdaForTesting([&call_count] {
        return std::string(++call_count == 1 ? "WiFi-Network-1"
                                             : "WiFi-Network-2");
      }));

  EXPECT_EQ("", cache->GetNetworkName());
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return cache->GetNetworkName() == "WiFi-Network-1"; }));

  // Disconnecting clears the name without querying the provider. Wait for all
  // tasks to verify that no query is made.
  NotifyNetworkChange(ConnectionType::CONNECTION_NONE);
  task_environment_.RunUntilIdle();
  EXPECT_EQ("", cache->GetNetworkName());
  EXPECT_EQ(1, call_count.load());

  // Reconnecting queries the new name.
  NotifyNetworkChange(ConnectionType::CONNECTION_WIFI);
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return cache->GetNetworkName() == "WiFi-Network-2"; }));
  EXPECT_EQ(2, call_count.load());
}

TEST_F(NetworkNameCacheTest, SupersedesQueriesWhileProviderHangs) {
  std::atomic<int> call_count{0};
  base::WaitableEvent first_call_started;
  base::WaitableEvent unblock_first_call;

  auto cache = NetworkNameCache::CreateForTesting(base::BindLambdaForTesting(
      [&call_count, &first_call_started, &unblock_first_call] {
        if (++call_count == 1) {
          first_call_started.Signal();
          base::ScopedAllowBaseSyncPrimitivesForTesting allow_wait;
          unblock_first_call.Wait();
          return std::string("StaleWiFi");
        }
        return std::string("FreshWiFi");
      }));

  EXPECT_EQ("", cache->GetNetworkName());
  {
    base::ScopedAllowBaseSyncPrimitivesForTesting allow_wait;
    first_call_started.Wait();
  }

  // Several network changes while the first query is hung.
  NotifyNetworkChange(ConnectionType::CONNECTION_NONE);
  NotifyNetworkChange(ConnectionType::CONNECTION_WIFI);
  NotifyNetworkChange(ConnectionType::CONNECTION_WIFI);
  RunMainThreadUntilIdle();

  // No other query runs concurrently with the hung one.
  EXPECT_EQ(1, call_count.load());
  EXPECT_EQ("", cache->GetNetworkName());

  // Once unblocked, the stale result is dropped and only the latest queued
  // query runs.
  unblock_first_call.Signal();
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return cache->GetNetworkName() == "FreshWiFi"; }));
  EXPECT_EQ(2, call_count.load());
}

TEST_F(NetworkNameCacheTest, SetProviderForTestingDropsInFlightResult) {
  base::WaitableEvent first_call_started;
  base::WaitableEvent unblock_first_call;

  auto cache = NetworkNameCache::CreateForTesting(
      base::BindLambdaForTesting([&first_call_started, &unblock_first_call] {
        first_call_started.Signal();
        base::ScopedAllowBaseSyncPrimitivesForTesting allow_wait;
        unblock_first_call.Wait();
        return std::string("OldProviderWiFi");
      }));

  EXPECT_EQ("", cache->GetNetworkName());
  {
    base::ScopedAllowBaseSyncPrimitivesForTesting allow_wait;
    first_call_started.Wait();
  }

  cache->SetProviderForTesting(base::BindLambdaForTesting(
      [] { return std::string("NewProviderWiFi"); }));
  unblock_first_call.Signal();
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return cache->GetNetworkName() == "NewProviderWiFi"; }));
}

TEST_F(NetworkNameCacheTest, DestroyingCacheDropsInFlightReply) {
  base::WaitableEvent provider_started;
  base::WaitableEvent unblock_provider;

  auto cache = NetworkNameCache::CreateForTesting(
      base::BindLambdaForTesting([&provider_started, &unblock_provider] {
        provider_started.Signal();
        base::ScopedAllowBaseSyncPrimitivesForTesting allow_wait;
        unblock_provider.Wait();
        return std::string("WiFi");
      }));

  EXPECT_EQ("", cache->GetNetworkName());
  {
    base::ScopedAllowBaseSyncPrimitivesForTesting allow_wait;
    provider_started.Wait();
  }

  cache.reset();
  unblock_provider.Signal();
  // Must not run the reply on the destroyed cache (which would be a
  // use-after-free caught by ASan). Wait for all tasks, since this verifies
  // that something does *not* happen.
  task_environment_.RunUntilIdle();
}

TEST_F(NetworkNameCacheTest, RecordsHistograms) {
  base::HistogramTester histogram_tester;
  std::atomic<int> call_count{0};
  auto cache = NetworkNameCache::CreateForTesting(
      base::BindLambdaForTesting([&call_count] {
        return std::string(++call_count == 1 ? "CorpWiFi" : "");
      }));

  // Initial read misses while starting the first background query.
  EXPECT_EQ("", cache->GetNetworkName());
  histogram_tester.ExpectUniqueSample(
      "Enterprise.NetworkNameCache.HasValueOnRead", false, 1);

  // The provider never hangs, so wait for all tasks instead of polling
  // `GetNetworkName()`, which would record extra `HasValueOnRead` samples.
  task_environment_.RunUntilIdle();
  histogram_tester.ExpectUniqueSample("Enterprise.NetworkNameCache.QueryResult",
                                      true, 1);
  histogram_tester.ExpectTotalCount("Enterprise.NetworkNameCache.QueryDuration",
                                    1);

  // Subsequent read hits the populated cache.
  EXPECT_EQ("CorpWiFi", cache->GetNetworkName());
  histogram_tester.ExpectBucketCount(
      "Enterprise.NetworkNameCache.HasValueOnRead", false, 1);
  histogram_tester.ExpectBucketCount(
      "Enterprise.NetworkNameCache.HasValueOnRead", true, 1);

  // Refresh returning an empty name records false for QueryResult.
  NotifyNetworkChange(ConnectionType::CONNECTION_ETHERNET);
  task_environment_.RunUntilIdle();
  histogram_tester.ExpectBucketCount("Enterprise.NetworkNameCache.QueryResult",
                                     true, 1);
  histogram_tester.ExpectBucketCount("Enterprise.NetworkNameCache.QueryResult",
                                     false, 1);
  histogram_tester.ExpectTotalCount("Enterprise.NetworkNameCache.QueryDuration",
                                    2);

  EXPECT_EQ("", cache->GetNetworkName());
  histogram_tester.ExpectBucketCount(
      "Enterprise.NetworkNameCache.HasValueOnRead", false, 2);
  histogram_tester.ExpectBucketCount(
      "Enterprise.NetworkNameCache.HasValueOnRead", true, 1);
}

TEST_F(NetworkNameCacheTest, WaitForRefreshPopulatesBeforeInvokingCallback) {
  base::HistogramTester histogram_tester;
  auto cache = NetworkNameCache::CreateForTesting(
      base::BindLambdaForTesting([] { return std::string("CorpWiFi"); }));

  base::test::TestFuture<void> first_wait;
  cache->WaitForRefresh(base::Seconds(2), first_wait.GetCallback());
  ASSERT_TRUE(first_wait.Wait());
  EXPECT_EQ("CorpWiFi", cache->GetNetworkName());
  histogram_tester.ExpectUniqueSample("Enterprise.NetworkNameCache.WaitOutcome",
                                      1 /* kCompleted */, 1);
  histogram_tester.ExpectTotalCount("Enterprise.NetworkNameCache.WaitDuration",
                                    1);

  // Subsequent waits invoke their callback synchronously once ready.
  bool invoked_sync = false;
  cache->WaitForRefresh(base::Seconds(2), base::BindLambdaForTesting(
                                              [&] { invoked_sync = true; }));
  EXPECT_TRUE(invoked_sync);
  histogram_tester.ExpectBucketCount("Enterprise.NetworkNameCache.WaitOutcome",
                                     0 /* kAlreadyCompleted */, 1);
  histogram_tester.ExpectTotalCount("Enterprise.NetworkNameCache.WaitDuration",
                                    1);
}

TEST_F(NetworkNameCacheTest, WaitForRefreshInvokesSynchronouslyAfterEmptyName) {
  base::HistogramTester histogram_tester;
  auto cache = NetworkNameCache::CreateForTesting(
      base::BindLambdaForTesting([] { return std::string(); }));

  base::test::TestFuture<void> first_wait;
  cache->WaitForRefresh(base::Seconds(2), first_wait.GetCallback());
  ASSERT_TRUE(first_wait.Wait());
  EXPECT_EQ("", cache->GetNetworkName());

  // A completed empty query (e.g. wired desktop) does not block later waiters.
  bool invoked_sync = false;
  cache->WaitForRefresh(base::Seconds(2), base::BindLambdaForTesting(
                                              [&] { invoked_sync = true; }));
  EXPECT_TRUE(invoked_sync);
  histogram_tester.ExpectBucketCount("Enterprise.NetworkNameCache.WaitOutcome",
                                     1 /* kCompleted */, 1);
  histogram_tester.ExpectBucketCount("Enterprise.NetworkNameCache.WaitOutcome",
                                     0 /* kAlreadyCompleted */, 1);
}

TEST_F(NetworkNameCacheTest, WaitForRefreshTimesOutWhenProviderHangs) {
  base::HistogramTester histogram_tester;
  auto provider_started =
      base::MakeRefCounted<base::RefCountedData<base::WaitableEvent>>();
  auto unblock_provider =
      base::MakeRefCounted<base::RefCountedData<base::WaitableEvent>>();
  auto cache = NetworkNameCache::CreateForTesting(
      base::BindLambdaForTesting([provider_started, unblock_provider] {
        provider_started->data.Signal();
        base::ScopedAllowBaseSyncPrimitivesForTesting allow_wait;
        unblock_provider->data.Wait();
        return std::string("LateWiFi");
      }));
  base::ScopedClosureRunner unblock_on_exit(base::BindLambdaForTesting(
      [unblock_provider] { unblock_provider->data.Signal(); }));

  base::test::TestFuture<void> first_wait;
  cache->WaitForRefresh(base::Milliseconds(50), first_wait.GetCallback());
  {
    base::ScopedAllowBaseSyncPrimitivesForTesting allow_wait;
    provider_started->data.Wait();
  }
  ASSERT_TRUE(first_wait.Wait());
  EXPECT_EQ("", cache->GetNetworkName());
  histogram_tester.ExpectUniqueSample("Enterprise.NetworkNameCache.WaitOutcome",
                                      2 /* kTimedOut */, 1);
  histogram_tester.ExpectTotalCount("Enterprise.NetworkNameCache.WaitDuration",
                                    1);

  // Subsequent waits with the same (or shorter) timeout while the same hung
  // query is still running invoke their callback synchronously.
  bool second_invoked_sync = false;
  cache->WaitForRefresh(base::Milliseconds(50), base::BindLambdaForTesting([&] {
                          second_invoked_sync = true;
                        }));
  EXPECT_TRUE(second_invoked_sync);
  histogram_tester.ExpectUniqueSample("Enterprise.NetworkNameCache.WaitOutcome",
                                      2 /* kTimedOut */, 2);
  histogram_tester.ExpectTotalCount("Enterprise.NetworkNameCache.WaitDuration",
                                    1);

  // Once the hung query eventually returns, the cached name is populated.
  unblock_provider->data.Signal();
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return cache->GetNetworkName() == "LateWiFi"; }));
}

TEST_F(NetworkNameCacheTest,
       WaitForRefreshShorterTimeoutDoesNotExpireEarlierWaiter) {
  auto provider_started =
      base::MakeRefCounted<base::RefCountedData<base::WaitableEvent>>();
  auto unblock_provider =
      base::MakeRefCounted<base::RefCountedData<base::WaitableEvent>>();
  auto cache = NetworkNameCache::CreateForTesting(
      base::BindLambdaForTesting([provider_started, unblock_provider] {
        provider_started->data.Signal();
        base::ScopedAllowBaseSyncPrimitivesForTesting allow_wait;
        unblock_provider->data.Wait();
        return std::string("LateWiFi");
      }));
  base::ScopedClosureRunner unblock_on_exit(base::BindLambdaForTesting(
      [unblock_provider] { unblock_provider->data.Signal(); }));

  base::test::TestFuture<void> long_wait;
  cache->WaitForRefresh(base::Seconds(30), long_wait.GetCallback());
  {
    base::ScopedAllowBaseSyncPrimitivesForTesting allow_wait;
    provider_started->data.Wait();
  }

  // A second caller with a shorter timeout expires on its own without waking
  // the earlier caller whose longer timeout has not elapsed.
  base::test::TestFuture<void> short_wait;
  cache->WaitForRefresh(base::Milliseconds(20), short_wait.GetCallback());
  ASSERT_TRUE(short_wait.Wait());
  EXPECT_FALSE(long_wait.IsReady());

  // Even a synchronous immediate timeout on a subsequent caller must not wake
  // the earlier waiter.
  bool immediate_invoked = false;
  cache->WaitForRefresh(base::Milliseconds(1), base::BindLambdaForTesting([&] {
                          immediate_invoked = true;
                        }));
  EXPECT_TRUE(immediate_invoked);
  EXPECT_FALSE(long_wait.IsReady());

  // Completing the background query populates the cache before waking the
  // remaining longer waiter.
  unblock_provider->data.Signal();
  ASSERT_TRUE(long_wait.Wait());
  EXPECT_EQ("LateWiFi", cache->GetNetworkName());
}

TEST_F(NetworkNameCacheTest, WaitForRefreshWakesOnDisconnect) {
  base::HistogramTester histogram_tester;
  auto provider_started =
      base::MakeRefCounted<base::RefCountedData<base::WaitableEvent>>();
  auto unblock_provider =
      base::MakeRefCounted<base::RefCountedData<base::WaitableEvent>>();
  auto cache = NetworkNameCache::CreateForTesting(
      base::BindLambdaForTesting([provider_started, unblock_provider] {
        provider_started->data.Signal();
        base::ScopedAllowBaseSyncPrimitivesForTesting allow_wait;
        unblock_provider->data.Wait();
        return std::string("WiFi");
      }));
  base::ScopedClosureRunner unblock_on_exit(base::BindLambdaForTesting(
      [unblock_provider] { unblock_provider->data.Signal(); }));

  bool invoked = false;
  cache->WaitForRefresh(base::Seconds(30),
                        base::BindLambdaForTesting([&] { invoked = true; }));
  {
    base::ScopedAllowBaseSyncPrimitivesForTesting allow_wait;
    provider_started->data.Wait();
  }
  EXPECT_FALSE(invoked);

  NotifyNetworkChange(ConnectionType::CONNECTION_NONE);
  RunMainThreadUntilIdle();
  EXPECT_TRUE(invoked);
  EXPECT_EQ("", cache->GetNetworkName());
  histogram_tester.ExpectUniqueSample("Enterprise.NetworkNameCache.WaitOutcome",
                                      3 /* kCanceled */, 1);
  histogram_tester.ExpectTotalCount("Enterprise.NetworkNameCache.WaitDuration",
                                    1);
}

TEST_F(NetworkNameCacheMockTimeTest,
       WaitForRefreshFlushesWaitersAndStopsTimerOnRefresh) {
  base::HistogramTester histogram_tester;
  auto first_started =
      base::MakeRefCounted<base::RefCountedData<base::WaitableEvent>>();
  auto unblock_first =
      base::MakeRefCounted<base::RefCountedData<base::WaitableEvent>>();
  auto second_started =
      base::MakeRefCounted<base::RefCountedData<base::WaitableEvent>>();
  auto unblock_second =
      base::MakeRefCounted<base::RefCountedData<base::WaitableEvent>>();
  std::atomic<int> call_count{0};
  auto cache = NetworkNameCache::CreateForTesting(
      base::BindLambdaForTesting([&call_count, first_started, unblock_first,
                                  second_started, unblock_second] {
        if (++call_count == 1) {
          first_started->data.Signal();
          base::ScopedAllowBaseSyncPrimitivesForTesting allow_wait;
          unblock_first->data.Wait();
          return std::string("OldWiFi");
        }
        second_started->data.Signal();
        base::ScopedAllowBaseSyncPrimitivesForTesting allow_wait;
        unblock_second->data.Wait();
        return std::string("NewWiFi");
      }));
  base::ScopedClosureRunner unblock_on_exit(base::BindLambdaForTesting([&] {
    unblock_first->data.Signal();
    unblock_second->data.Signal();
  }));

  // First caller waits up to 50 ms on the initial refresh. Because time is
  // mocked, worker startup latency cannot expire the timer before the network
  // change runs.
  bool first_invoked = false;
  cache->WaitForRefresh(base::Milliseconds(50), base::BindLambdaForTesting([&] {
                          first_invoked = true;
                        }));
  {
    base::ScopedAllowBaseSyncPrimitivesForTesting allow_wait;
    first_started->data.Wait();
  }
  EXPECT_FALSE(first_invoked);

  // A back-to-back online network change starts a new refresh: the pending
  // waiter is flushed immediately and its stale 50 ms timer is stopped.
  NotifyNetworkChange(ConnectionType::CONNECTION_WIFI);
  RunMainThreadUntilIdle();
  EXPECT_TRUE(first_invoked);
  histogram_tester.ExpectUniqueSample("Enterprise.NetworkNameCache.WaitOutcome",
                                      3 /* kCanceled */, 1);

  base::test::TestFuture<void> second_wait;
  cache->WaitForRefresh(base::Seconds(30), second_wait.GetCallback());

  // Advance mock time past the first waiter's 50 ms deadline without blocking
  // on the hung ThreadPool worker to verify the stale timer was stopped.
  task_environment_.AdvanceClock(base::Milliseconds(100));
  RunMainThreadUntilIdle();
  EXPECT_FALSE(second_wait.IsReady());

  unblock_first->data.Signal();
  {
    base::ScopedAllowBaseSyncPrimitivesForTesting allow_wait;
    second_started->data.Wait();
  }
  EXPECT_FALSE(second_wait.IsReady());

  unblock_second->data.Signal();
  ASSERT_TRUE(second_wait.Wait());
  EXPECT_EQ("NewWiFi", cache->GetNetworkName());
  histogram_tester.ExpectBucketCount("Enterprise.NetworkNameCache.WaitOutcome",
                                     1 /* kCompleted */, 1);
}

TEST_F(NetworkNameCacheTest, DestroyingCacheDropsPendingWaiters) {
  auto provider_started =
      base::MakeRefCounted<base::RefCountedData<base::WaitableEvent>>();
  auto unblock_provider =
      base::MakeRefCounted<base::RefCountedData<base::WaitableEvent>>();
  auto cache = NetworkNameCache::CreateForTesting(
      base::BindLambdaForTesting([provider_started, unblock_provider] {
        provider_started->data.Signal();
        base::ScopedAllowBaseSyncPrimitivesForTesting allow_wait;
        unblock_provider->data.Wait();
        return std::string("WiFi");
      }));
  base::ScopedClosureRunner unblock_on_exit(base::BindLambdaForTesting(
      [unblock_provider] { unblock_provider->data.Signal(); }));

  bool invoked = false;
  cache->WaitForRefresh(base::Seconds(2),
                        base::BindLambdaForTesting([&] { invoked = true; }));
  {
    base::ScopedAllowBaseSyncPrimitivesForTesting allow_wait;
    provider_started->data.Wait();
  }

  cache.reset();
  unblock_provider->data.Signal();
  task_environment_.RunUntilIdle();
  EXPECT_FALSE(invoked);
}

}  // namespace

}  // namespace policy
