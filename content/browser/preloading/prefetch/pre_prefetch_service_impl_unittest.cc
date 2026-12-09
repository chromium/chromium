// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/preloading/prefetch/pre_prefetch_service_impl.h"

#include <memory>
#include <optional>
#include <string>

#include "base/memory/weak_ptr.h"
#include "base/run_loop.h"
#include "base/task/thread_pool.h"
#include "base/test/bind.h"
#include "base/test/gtest_util.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/threading/thread_restrictions.h"
#include "base/time/time.h"
#include "content/browser/browser_context_impl.h"
#include "content/browser/preloading/prefetch/pre_prefetch_service_core.h"
#include "content/browser/preloading/prefetch/prefetch_features.h"
#include "content/browser/preloading/prefetch/prefetch_service.h"
#include "content/browser/preloading/prefetch/prefetch_test_util_internal.h"
#include "content/browser/preloading/prefetch/prefetch_url_loader_factory_utils.h"
#include "content/public/browser/pre_prefetch_handle.h"
#include "content/public/browser/pre_prefetch_service.h"
#include "content/public/browser/prefetch_priority.h"
#include "content/public/browser/prefetch_request_status_listener.h"
#include "content/public/common/content_features.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/preloading_test_util.h"
#include "content/public/test/test_browser_context.h"
#include "services/network/public/cpp/weak_wrapper_shared_url_loader_factory.h"
#include "services/network/test/test_url_loader_factory.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features.h"
#include "url/gurl.h"

namespace content {

class PrePrefetchServiceImplTest : public testing::Test {
 public:
  PrePrefetchServiceImplTest()
      : test_shared_url_loader_factory_(
            test_url_loader_factory_.GetSafeWeakWrapper()) {}

  void SetUp() override {
    scoped_feature_list_.InitWithFeaturesAndParameters(
        /*enabled_features=*/{{features::kPrefetchOffTheMainThread,
                               {{"update_missing_header_cache", "true"}}}},
        /*disabled_features=*/{});
    SetTerminalPrefetchURLLoaderFactoryForTesting(
        test_shared_url_loader_factory_.get());
  }

  void TearDown() override {
    SetTerminalPrefetchURLLoaderFactoryForTesting(nullptr);
    // For some tests calling `URLLoaderFactory` refresh, reset the service and
    // drain tasks (both on UI and Core sequences) to ensure all resources
    // associated with the `BrowserContext` accessed during `URLLoaderFactory`
    // refresh are fully released before `TestBrowserContext` is destroyed.
    RunUntilIdle();
  }

  network::TestURLLoaderFactory* test_url_loader_factory() {
    return &test_url_loader_factory_;
  }

  TestBrowserContext* browser_context() { return &browser_context_; }

  void RunUntilIdle() { task_environment_.RunUntilIdle(); }

  base::HistogramTester& histogram_tester() { return histogram_tester_; }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
  BrowserTaskEnvironment task_environment_;
  TestBrowserContext browser_context_;
  base::HistogramTester histogram_tester_;

  network::TestURLLoaderFactory test_url_loader_factory_;
  scoped_refptr<network::SharedURLLoaderFactory>
      test_shared_url_loader_factory_;
};

// Test that `PrePrefetchServiceImpl` can be created on the UI thread.
TEST_F(PrePrefetchServiceImplTest, CreateOnUIThread) {
  auto service = PrePrefetchService::Create(browser_context());
  EXPECT_NE(service, nullptr);
}

// Test the metrics recorded by `PrePrefetchService::Create()` and the
// subsequent creation of `PrefetchService`.
TEST_F(PrePrefetchServiceImplTest, CreationMetrics) {
  const bool is_high_resolution = base::TimeTicks::IsHighResolution();

  auto service = PrePrefetchService::Create(browser_context());
  ASSERT_NE(service, nullptr);
  histogram_tester().ExpectTotalCount(
      "Preloading.Prefetch.PrePrefetch.ServiceCreationTime",
      is_high_resolution ? 1 : 0);
  histogram_tester().ExpectTotalCount(
      "Preloading.Prefetch.PrefetchService.ServiceCreationTime", 0);
  histogram_tester().ExpectTotalCount(
      "Preloading.Prefetch.PrePrefetch.EagerPrefetchServiceCreationTime", 0);

  // `PrefetchService` is created later, e.g. on the first navigation.
  BrowserContextImpl* browser_context_impl =
      BrowserContextImpl::From(browser_context());
  ASSERT_TRUE(browser_context_impl->GetPrefetchService());
  histogram_tester().ExpectTotalCount(
      "Preloading.Prefetch.PrefetchService.ServiceCreationTime",
      is_high_resolution ? 1 : 0);

  // The metrics are recorded only when `PrefetchService` is created.
  ASSERT_TRUE(browser_context_impl->GetPrefetchService());
  histogram_tester().ExpectTotalCount(
      "Preloading.Prefetch.PrefetchService.ServiceCreationTime",
      is_high_resolution ? 1 : 0);
}

class PrePrefetchServiceImplCreatesPrefetchServiceTest
    : public PrePrefetchServiceImplTest {
 public:
  void SetUp() override {
    PrePrefetchServiceImplTest::SetUp();
    // Initialized after `PrePrefetchServiceImplTest::SetUp()`, so that this is
    // destroyed before the `base::test::ScopedFeatureList` of the base class.
    creates_prefetch_service_feature_list_.InitAndEnableFeature(
        features::kPrePrefetchServiceCreatesPrefetchService);
  }

 private:
  base::test::ScopedFeatureList creates_prefetch_service_feature_list_;
};

// Test that `PrePrefetchService::Create()` creates `PrefetchService` when
// `features::kPrePrefetchServiceCreatesPrefetchService` is enabled.
TEST_F(PrePrefetchServiceImplCreatesPrefetchServiceTest,
       CreatesPrefetchService) {
  const bool is_high_resolution = base::TimeTicks::IsHighResolution();

  auto service = PrePrefetchService::Create(browser_context());
  ASSERT_NE(service, nullptr);
  histogram_tester().ExpectTotalCount(
      "Preloading.Prefetch.PrePrefetch.EagerPrefetchServiceCreationTime",
      is_high_resolution ? 1 : 0);
  histogram_tester().ExpectTotalCount(
      "Preloading.Prefetch.PrefetchService.ServiceCreationTime",
      is_high_resolution ? 1 : 0);
  histogram_tester().ExpectTotalCount(
      "Preloading.Prefetch.PrePrefetch.ServiceCreationTime",
      is_high_resolution ? 1 : 0);

  // `PrefetchService` is already created, and thus isn't created again.
  ASSERT_TRUE(
      BrowserContextImpl::From(browser_context())->GetPrefetchService());
  histogram_tester().ExpectTotalCount(
      "Preloading.Prefetch.PrefetchService.ServiceCreationTime",
      is_high_resolution ? 1 : 0);
}

// Test that `PrePrefetchServiceImpl::StartPrePrefetchRequest` can be called
// from non UI thread.
TEST_F(PrePrefetchServiceImplTest, StartPrePrefetchRequestFromNonUIThread) {
  const GURL prefetch_url("https://example.com/prefetch");
  base::test::TestFuture<network::ResourceRequest> request_future;

  test_url_loader_factory()->SetInterceptor(
      base::BindLambdaForTesting([&](const network::ResourceRequest& request) {
        request_future.SetValue(request);
      }));

  auto service = PrePrefetchService::Create(
      browser_context(),
      /*embedder_non_ui_thread_update_headers_callbacks=*/{},
      url::Origin::Create(prefetch_url),
      /*initial_javascript_enabled_hint=*/true,
      /*initial_should_append_variations_header_hint=*/false);
  ASSERT_NE(service, nullptr);

  // Start PrePrefetch from non UI thread.
  std::unique_ptr<PrePrefetchHandle> handle =
      PostStartPrePrefetchRequestAndWaitForTesting(*service, prefetch_url);
  EXPECT_NE(handle, nullptr);

  // Verify that the UI-thread `PrePrefetchHeadersCache` entry is properly
  // included in the request.
  network::ResourceRequest request = request_future.Take();
  VerifyCommonRequestStateOptions options;
  options.expected_priority = net::RequestPriority::HIGHEST;
  VerifyCommonRequestState(prefetch_url, options, request, browser_context());

  histogram_tester().ExpectUniqueSample(
      "Preloading.Prefetch.PrePrefetch.StartResult",
      PrePrefetchStartResult::kStarted, 1);
}

// Test that `PrePrefetchServiceCore::StartPrePrefetchRequest()` currently fails
// if we do not have a matched `PrePrefetchHeadersCache` entry.
TEST_F(PrePrefetchServiceImplTest,
       StartPrePrefetchRequestFailsWithoutMatchedPrePrefetchHeadersCacheEntry) {
  const GURL pre_prefetch_hint_url("https://example.com/prefetch");
  const GURL pre_prefetch_actual_url("https://another.com/prefetch");

  auto service = PrePrefetchService::Create(
      browser_context(),
      /*embedder_non_ui_thread_update_headers_callbacks=*/{},
      url::Origin::Create(pre_prefetch_hint_url),
      /*initial_javascript_enabled_hint=*/true,
      /*initial_should_append_variations_header_hint=*/false);
  ASSERT_NE(service, nullptr);

  // Start PrePrefetch from the non UI thread, but with the origin different
  // from the hint's origin (`pre_prefetch_hint_url`'s origin vs
  // `pre_prefetch_actual_url`'s origin), meaning that the
  // `PrePrefetchHeadersCache` entry won't match.
  std::unique_ptr<PrePrefetchHandle> handle =
      PostStartPrePrefetchRequestAndWaitForTesting(*service,
                                                   pre_prefetch_actual_url);
  EXPECT_EQ(handle, nullptr);

  histogram_tester().ExpectUniqueSample(
      "Preloading.Prefetch.PrePrefetch.StartResult",
      PrePrefetchStartResult::kFailedPrePrefetchHeadersCacheMissed, 1);
}

// Test that `PrePrefetchServiceImpl` computes the `PrePrefetchHeadersCache`
// entry on missing so that a subsequent PrePrefetch request succeeds.
TEST_F(PrePrefetchServiceImplTest,
       StartPrePrefetchRequestComputesPrePrefetchHeadersCacheEntryOnMissing) {
  const GURL prefetch_url1("https://example.com/prefetch");
  const GURL prefetch_url2("https://another.com/prefetch");

  // Create service with initial hint for prefetch_url1.
  auto service = PrePrefetchService::Create(
      browser_context(),
      /*embedder_non_ui_thread_update_headers_callbacks=*/{},
      url::Origin::Create(prefetch_url1),
      /*initial_javascript_enabled_hint=*/true,
      /*initial_should_append_variations_header_hint=*/false);
  ASSERT_NE(service, nullptr);

  // Start PrePrefetch for prefetch_url2, which is not in initial hints.
  // This should fail because headers are missing, but trigger calculation.
  std::unique_ptr<PrePrefetchHandle> handle =
      PostStartPrePrefetchRequestAndWaitForTesting(*service, prefetch_url2);

  // PrePrefetch fails for the current request.
  ASSERT_EQ(handle, nullptr);

  // Wait for the calculation task to run on UI thread and then update
  // `PrePrefetchServiceCore`.
  RunUntilIdle();

  // Now try again for `prefetch_url2`. It should find the cached headers and
  // succeed.
  std::unique_ptr<PrePrefetchHandle> handle2 =
      PostStartPrePrefetchRequestAndWaitForTesting(*service, prefetch_url2);
  EXPECT_NE(handle2, nullptr);
}

// Test that deduplicated in-flight `PrePrefetchHeadersCache` entry computation
// requests won't cause any crash.
TEST_F(PrePrefetchServiceImplTest,
       DeduplicatesInFlightPrePrefetchHeadersCacheEntryComputations) {
  const GURL prefetch_url("https://example.com/prefetch");

  auto service = PrePrefetchService::Create(
      browser_context(),
      /*embedder_non_ui_thread_update_headers_callbacks=*/{},
      /*initial_origin_hint=*/std::nullopt,
      /*initial_javascript_enabled_hint=*/std::nullopt,
      /*initial_should_append_variations_header_hint=*/std::nullopt);
  ASSERT_NE(service, nullptr);

  // Start duplicated PrePrefetches for `prefetch_url`, which will trigger two
  // `PrePrefetchHeadersCache` entry computation requests.
  // `PostStartPrePrefetchRequestAndWaitForTesting()` blocks the UI thread via
  // `base::WaitableEvent` without running UI tasks, preventing UI tasks from
  // racing ahead before both requests complete submitting to
  // `PrePrefetchServiceCore`.
  std::unique_ptr<PrePrefetchHandle> handle1 =
      PostStartPrePrefetchRequestAndWaitForTesting(*service, prefetch_url);
  std::unique_ptr<PrePrefetchHandle> handle2 =
      PostStartPrePrefetchRequestAndWaitForTesting(*service, prefetch_url);

  EXPECT_EQ(handle1, nullptr);
  EXPECT_EQ(handle2, nullptr);

  // Drains all scheduled tasks. If deduplication tracking failed,
  // `OnPrePrefetchHeadersCacheEntryComputed()` would crash due to
  // `CHECK(pending_pre_prefetch_headers_cache_keys_.contains(key))`.
  RunUntilIdle();
}

// Test that `PrePrefetchServiceImpl` fails if we do not have a connected
// `URLLoaderFactory` and refresh is ongoing.
TEST_F(PrePrefetchServiceImplTest,
       StartPrePrefetchRequestFailsWithoutConnectedURLLoaderFactory) {
  PrePrefetchServiceImpl::SetShouldProhibitURLLoaderFactoryRefreshForTesting(
      true);

  auto local_factory = std::make_unique<network::TestURLLoaderFactory>();
  auto shared_factory = local_factory->GetSafeWeakWrapper();
  SetTerminalPrefetchURLLoaderFactoryForTesting(shared_factory.get());

  const GURL prefetch_url("https://example.com/prefetch");
  auto service = PrePrefetchService::Create(
      browser_context(),
      /*embedder_non_ui_thread_update_headers_callbacks=*/{},
      url::Origin::Create(prefetch_url),
      /*initial_javascript_enabled_hint=*/true,
      /*initial_should_append_variations_header_hint=*/false);
  ASSERT_NE(service, nullptr);

  // Destroy the factory to close the pipe.
  local_factory.reset();

  // Wait for the mojo disconnection to be propagated to `core_` on its
  // `SequencedTaskRunner`.
  RunUntilIdle();

  // Start PrePrefetch from non UI thread, this will match the cache, but
  // the URLLoaderFactory is disconnected.
  std::unique_ptr<PrePrefetchHandle> handle =
      PostStartPrePrefetchRequestAndWaitForTesting(*service, prefetch_url);
  // PrePrefetch fails.
  EXPECT_EQ(handle, nullptr);

  histogram_tester().ExpectUniqueSample(
      "Preloading.Prefetch.PrePrefetch.StartResult",
      PrePrefetchStartResult::kFailedURLLoaderFactoryDisconnected, 1);

  PrePrefetchServiceImpl::SetShouldProhibitURLLoaderFactoryRefreshForTesting(
      false);
}

// Test that `PrePrefetchServiceImpl` refreshes URLLoaderFactory automatically
// on disconnection.
TEST_F(PrePrefetchServiceImplTest,
       StartPrePrefetchRequestRefreshesURLLoaderFactoryOnDisconnection) {
  auto local_factory1 = std::make_unique<network::TestURLLoaderFactory>();
  auto shared_factory1 = local_factory1->GetSafeWeakWrapper();
  SetTerminalPrefetchURLLoaderFactoryForTesting(shared_factory1.get());

  const GURL prefetch_url("https://example.com/prefetch");
  auto service = PrePrefetchService::Create(
      browser_context(),
      /*embedder_non_ui_thread_update_headers_callbacks=*/{},
      url::Origin::Create(prefetch_url),
      /*initial_javascript_enabled_hint=*/true,
      /*initial_should_append_variations_header_hint=*/false);
  ASSERT_NE(service, nullptr);

  // Setup to refresh a new factory **on the main thread**
  // (`g_url_loader_factory_for_testing`) that will be picked up during
  // `CreatePrePrefetchURLLoaderFactoryOnUIThread()`.
  // The pending factory on `PrePrefetchServiceCore` is not updated and thus
  // still disconnected.
  auto local_factory2 = std::make_unique<network::TestURLLoaderFactory>();
  auto shared_factory2 = local_factory2->GetSafeWeakWrapper();
  SetTerminalPrefetchURLLoaderFactoryForTesting(shared_factory2.get());

  // Destroy the first factory to close the pipe.
  local_factory1.reset();

  // Wait for the mojo disconnection to be propagated to `core_` on its
  // `SequencedTaskRunner`.
  RunUntilIdle();

  // Start PrePrefetch. It should succeed because the `URLLoaderFactory` refresh
  // is completed.
  std::unique_ptr<PrePrefetchHandle> handle =
      PostStartPrePrefetchRequestAndWaitForTesting(*service, prefetch_url);

  // PrePrefetch succeeds.
  EXPECT_NE(handle, nullptr);
}

// Test that the `PrePrefetchUpdateHeadersCallback`s passed to
// `PrePrefetchService::Create` are correctly executed on the non-UI thread
// and their modifications to `ResourceRequest` headers are applied.
TEST_F(PrePrefetchServiceImplTest,
       StartPrePrefetchRequestWithNonUIThreadUpdateHeadersCallbacks) {
  const GURL prefetch_url("https://example.com/prefetch");

  auto embedder_non_ui_thread_update_headers_callback =
      base::BindRepeating([](const network::ResourceRequest& request) {
        EXPECT_TRUE(!BrowserThread::CurrentlyOn(BrowserThread::UI));
        network::HttpRequestHeadersUpdateParams headers_update_params;
        headers_update_params.modified_headers.SetHeader("X-Test-Header",
                                                         "Value1");
        headers_update_params.modified_cors_exempt_headers.SetHeader(
            "X-Test-Cors-Exempt-Header", "Value2");
        return headers_update_params;
      });

  base::test::TestFuture<network::ResourceRequest> request_future;

  test_url_loader_factory()->SetInterceptor(
      base::BindLambdaForTesting([&](const network::ResourceRequest& request) {
        request_future.SetValue(request);
      }));

  auto service = PrePrefetchService::Create(
      browser_context(),
      {std::move(embedder_non_ui_thread_update_headers_callback)},
      url::Origin::Create(prefetch_url),
      /*initial_javascript_enabled_hint=*/true,
      /*initial_should_append_variations_header_hint=*/false);
  ASSERT_NE(service, nullptr);

  base::test::TestFuture<std::unique_ptr<PrePrefetchHandle>> handle_future;

  // Start PrePrefetch from non UI thread.
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, {base::MayBlock()},
      base::BindOnce(
          [](PrePrefetchService* service_ptr, const GURL& url) {
            base::ScopedAllowBaseSyncPrimitivesForTesting allow_blocking;
            return service_ptr->StartPrePrefetchRequest(
                url, test::kPreloadingEmbedderHistogramSuffixForTesting,
                /*javascript_enabled=*/true,
                /*no_vary_search_hint=*/std::nullopt,
                /*priority=*/content::PrefetchPriority::kHighest,
                /*additional_headers=*/{},
                /*request_status_listener=*/nullptr, base::TimeDelta(),
                /*should_append_variations_header=*/false,
                /*should_disable_block_until_head_timeout=*/false,
                /*should_bypass_http_cache=*/false);
          },
          service.get(), prefetch_url),
      handle_future.GetCallback());

  std::unique_ptr<PrePrefetchHandle> handle = handle_future.Take();
  EXPECT_NE(handle, nullptr);

  network::ResourceRequest request = request_future.Take();
  VerifyCommonRequestStateOptions options;
  options.expected_priority = net::RequestPriority::HIGHEST;
  VerifyCommonRequestState(prefetch_url, options, request, browser_context());

  // Check that the intercepted request has the expected header params.
  EXPECT_EQ(request.headers.GetHeader("X-Test-Header"),
            std::optional<std::string>("Value1"));
  EXPECT_EQ(request.cors_exempt_headers.GetHeader("X-Test-Cors-Exempt-Header"),
            std::optional<std::string>("Value2"));

  histogram_tester().ExpectUniqueSample(
      "Preloading.Prefetch.PrePrefetch.StartResult",
      PrePrefetchStartResult::kStarted, 1);
}

// Test that shutting down a `BrowserContext` (via `NotifyWillBeDestroyed()` and
// `ShutdownStoragePartitions()`, as in `~TestBrowserContext()`) while a
// `PrefetchService`, a standalone `PrePrefetchService`, and a pending UI-thread
// `PrePrefetchHeadersCache` entry computation task are active resets
// `PrefetchService` without recreating `StoragePartitionImplMap` after
// `ShutdownStoragePartitions()`.
TEST_F(PrePrefetchServiceImplTest,
       BrowserContextShutdownDoesNotRecreateStoragePartition) {
  // Bind `PrePrefetchServiceCore` to the real `StoragePartition`'s
  // `NetworkContext` so `ShutdownStoragePartitions()` disconnects the Mojo pipe
  // and triggers `PostGetNewURLLoaderFactoryToUIThread()`.
  SetTerminalPrefetchURLLoaderFactoryForTesting(nullptr);

  const GURL prefetch_url("https://example.com/prefetch");
  const GURL uncached_url("https://uncached.example.com/prefetch");
  auto local_browser_context = std::make_unique<TestBrowserContext>();

  const base::WeakPtr<PrefetchService> weak_prefetch_service =
      BrowserContextImpl::From(local_browser_context.get())
          ->GetPrefetchService()
          ->GetWeakPtr();
  ASSERT_TRUE(weak_prefetch_service);

  std::unique_ptr<PrePrefetchService> standalone_service =
      PrePrefetchService::Create(
          local_browser_context.get(),
          /*embedder_non_ui_thread_update_headers_callbacks=*/{},
          url::Origin::Create(prefetch_url),
          /*initial_javascript_enabled_hint=*/true,
          /*initial_should_append_variations_header_hint=*/false);
  ASSERT_NE(standalone_service, nullptr);

  // Request `uncached_url` (not in the initial hints), which posts a task to
  // the UI thread via
  // `PrePrefetchServiceCore::PostComputePrePrefetchHeadersCacheEntryToUIThread()`.
  // Because `PostStartPrePrefetchRequestAndWaitForTesting()` blocks the UI
  // thread via `base::WaitableEvent` without running UI-thread tasks, and
  // nothing pumps the UI-thread task queue before
  // `local_browser_context.reset()` below, that posted UI-thread task remains
  // queued and is not executed until
  // `~TestBrowserContext()`'s `RunAllTasksUntilIdle()` inside
  // `local_browser_context.reset()`.
  std::unique_ptr<PrePrefetchHandle> uncached_handle =
      PostStartPrePrefetchRequestAndWaitForTesting(*standalone_service,
                                                   uncached_url);
  // Returns `nullptr` because the `PrePrefetchHeadersCache` missed for
  // `uncached_url` (`local_browser_context` has not started shutting down yet).
  EXPECT_EQ(uncached_handle, nullptr);

  // Queue a UI-thread task that runs during `~TestBrowserContext()`'s
  // `RunAllTasksUntilIdle()` immediately after `NotifyWillBeDestroyed()` and
  // `ShutdownStoragePartitions()`, while `BrowserContext`'s `WeakPtr` is still
  // valid (before `~BrowserContext()`).
  bool post_shutdown_check_ran = false;
  GetUIThreadTaskRunner({})->PostTask(
      FROM_HERE,
      base::BindLambdaForTesting(
          [&, weak_browser_context = local_browser_context->GetWeakPtr()]() {
            ASSERT_TRUE(weak_browser_context);
            EXPECT_TRUE(weak_browser_context->ShutdownStarted());
            // `PrefetchService` is destroyed in `ShutdownStoragePartitions()`.
            // (`GetPrefetchService()` must not be called after that.)
            EXPECT_FALSE(weak_prefetch_service);
            EXPECT_EQ(BrowserContextImpl::From(weak_browser_context.get())
                          ->storage_partition_map(),
                      nullptr);
            post_shutdown_check_ran = true;
          }));

  // `~TestBrowserContext()` runs `NotifyWillBeDestroyed()`,
  // `ShutdownStoragePartitions()`, and `RunAllTasksUntilIdle()` (draining
  // `PostComputePrePrefetchHeadersCacheEntryToUIThread()`,
  // `PostGetNewURLLoaderFactoryToUIThread()`, and the check above), followed by
  // `~BrowserContextImpl()`'s `DCHECK(!storage_partition_map_)`.
  local_browser_context.reset();
  EXPECT_TRUE(post_shutdown_check_ran);

  RunUntilIdle();
  standalone_service.reset();
  RunUntilIdle();
}

}  // namespace content
