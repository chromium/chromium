// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/page_content_annotations/core/page_content_cache.h"

#include <stdint.h>

#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/files/scoped_temp_dir.h"
#include "base/metrics/statistics_recorder.h"
#include "base/run_loop.h"
#include "base/task/thread_pool/thread_pool_instance.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "components/optimization_guide/core/optimization_guide_proto_util.h"
#include "components/optimization_guide/proto/features/common_quality_data.pb.h"
#include "components/os_crypt/async/browser/os_crypt_async.h"
#include "components/os_crypt/async/browser/test_utils.h"
#include "components/page_content_annotations/core/page_content_cache_handler.h"
#include "components/page_content_annotations/core/web_state_wrapper.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace page_content_annotations {

namespace {

constexpr char kDeleteAllEntriesLatencyMetric[] =
    "OptimizationGuide.PageContentStore.DeleteAllEntriesLatency";

optimization_guide::proto::PageContext TestContent(const std::string& title) {
  optimization_guide::proto::PageContext page_context;
  page_context.mutable_annotated_page_content()->set_version(
      optimization_guide::kAnnotatedPageContentVersion);
  page_context.mutable_annotated_page_content()
      ->mutable_main_frame_data()
      ->set_title(title);
  return page_context;
}

// This is used to synchronize with asynchronous tasks running on the database
// sequence. By flushing the ThreadPool first, we ensure that all background
// database tasks have completed and posted their reply callbacks to the main
// thread. Then, by running the main message loop until a newly posted task
// executes, we run all the reply callbacks (which log histograms) in order.
// This avoids the mock time from auto-advancing infinitely, with regularly
// scheduled tasks preventing idleness.
void FlushThreadPoolAndPumpMainThread() {
  base::ThreadPoolInstance::Get()->FlushForTesting();
  base::RunLoop run_loop;
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, run_loop.QuitClosure());
  run_loop.Run();
}

}  // namespace

class PageContentCacheTest : public testing::Test {
 public:
  void SetUp() override {
    ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());
    os_crypt_async_ = os_crypt_async::GetTestOSCryptAsyncForTesting();
  }

  void TearDown() override { cache_.reset(); }

 protected:
  PageContentCache* GetOrCreateCache() {
    if (!cache_) {
      cache_ = std::make_unique<PageContentCache>(
          os_crypt_async_.get(), temp_dir_.GetPath(), base::Days(7));
    }
    return cache_.get();
  }

  std::optional<optimization_guide::proto::PageContext> GetContentForTab(
      int64_t tab_id) {
    base::RunLoop run_loop;
    std::optional<optimization_guide::proto::PageContext> result;
    GetOrCreateCache()->GetPageContentForTab(
        tab_id,
        base::BindOnce(
            [](base::RunLoop* run_loop,
               std::optional<optimization_guide::proto::PageContext>* result,
               std::optional<optimization_guide::proto::PageContext>
                   page_context) {
              *result = std::move(page_context);
              run_loop->Quit();
            },
            &run_loop, &result));
    run_loop.Run();
    return result;
  }

  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  base::ScopedTempDir temp_dir_;
  std::unique_ptr<os_crypt_async::OSCryptAsync> os_crypt_async_;
  std::unique_ptr<PageContentCache> cache_;
};

TEST_F(PageContentCacheTest, CacheAndGet) {
  const int64_t kTabId = 1;
  const GURL kUrl("https://example.com/");
  const auto kPageContext = TestContent("test title");

  GetOrCreateCache()->CachePageContent(kTabId, kUrl, base::Time::Now(),
                                       base::Time::Now(), kPageContext);

  std::optional<optimization_guide::proto::PageContext> page_context =
      GetContentForTab(kTabId);
  ASSERT_TRUE(page_context.has_value());
  EXPECT_EQ(kPageContext.annotated_page_content().main_frame_data().title(),
            page_context->annotated_page_content().main_frame_data().title());
}

TEST_F(PageContentCacheTest, Remove) {
  const int64_t kTabId = 1;
  const GURL kUrl("https://example.com/");

  GetOrCreateCache()->CachePageContent(kTabId, kUrl, base::Time::Now(),
                                       base::Time::Now(),
                                       TestContent("test title"));

  ASSERT_TRUE(GetContentForTab(kTabId));

  GetOrCreateCache()->RemovePageContentForTab(kTabId);

  base::RunLoop run_loop_remove;
  ASSERT_FALSE(GetContentForTab(kTabId));

  // Verify that `CachePageContent` followed immediately by
  // `RemovePageContentForTab` before async store initialization finishes
  // executes in FIFO order via `pending_tasks_`.
  cache_.reset();
  task_environment_.RunUntilIdle();
  GetOrCreateCache()->CachePageContent(kTabId, kUrl, base::Time::Now(),
                                       base::Time::Now(),
                                       TestContent("test title"));
  GetOrCreateCache()->RemovePageContentForTab(kTabId);
  EXPECT_FALSE(GetContentForTab(kTabId).has_value());
}

TEST_F(PageContentCacheTest, UpdateTabId) {
  static constexpr char kUpdateTabIdLatencyMetric[] =
      "OptimizationGuide.PageContentStore.UpdateTabIdLatency";
  static constexpr char kDeletePageContentForTabLatencyMetric[] =
      "OptimizationGuide.PageContentStore.DeletePageContentForTabLatency";
  const GURL kUrl("https://example.com/");
  const optimization_guide::proto::PageContext kPageContext =
      TestContent("test title");

  GetOrCreateCache()->CachePageContent(1, kUrl, base::Time::Now(),
                                       base::Time::Now(), kPageContext);
  ASSERT_TRUE(GetContentForTab(1).has_value());

  base::HistogramTester histogram_tester;

  // Migrate tab 1 -> tab 2 while store is already initialized.
  GetOrCreateCache()->UpdateTabId(1, 2);
  EXPECT_FALSE(GetContentForTab(1).has_value());
  std::optional<optimization_guide::proto::PageContext> migrated =
      GetContentForTab(2);
  ASSERT_TRUE(migrated.has_value());
  EXPECT_EQ(kPageContext.annotated_page_content().main_frame_data().title(),
            migrated->annotated_page_content().main_frame_data().title());
  histogram_tester.ExpectTotalCount(kUpdateTabIdLatencyMetric, 1);
  histogram_tester.ExpectTotalCount(kDeletePageContentForTabLatencyMetric, 0);

  // Updating with identical IDs is a no-op and leaves existing data intact.
  GetOrCreateCache()->UpdateTabId(2, 2);
  std::optional<optimization_guide::proto::PageContext> same_id =
      GetContentForTab(2);
  ASSERT_TRUE(same_id.has_value());
  EXPECT_EQ(kPageContext.annotated_page_content().main_frame_data().title(),
            same_id->annotated_page_content().main_frame_data().title());
  histogram_tester.ExpectTotalCount(kUpdateTabIdLatencyMetric, 1);

  // Recreate the cache and call UpdateTabId(2, 3) before async store
  // initialization finishes to verify pending_tasks_ queueing.
  cache_.reset();
  task_environment_.RunUntilIdle();

  GetOrCreateCache()->UpdateTabId(2, 3);
  EXPECT_FALSE(GetContentForTab(2).has_value());
  std::optional<optimization_guide::proto::PageContext> migrated_on_startup =
      GetContentForTab(3);
  ASSERT_TRUE(migrated_on_startup.has_value());
  EXPECT_EQ(
      kPageContext.annotated_page_content().main_frame_data().title(),
      migrated_on_startup->annotated_page_content().main_frame_data().title());
  histogram_tester.ExpectTotalCount(kUpdateTabIdLatencyMetric, 2);
  histogram_tester.ExpectTotalCount(kDeletePageContentForTabLatencyMetric, 0);
}

TEST_F(PageContentCacheTest, DeleteOldDataOnTimer) {
  // Let initial deletion task run.
  task_environment_.FastForwardBy(base::Seconds(26));

  // Add old data.
  const GURL kOldUrl("https://old.com/");
  GetOrCreateCache()->CachePageContent(1, kOldUrl,
                                       base::Time::Now() - base::Days(8),
                                       base::Time::Now(), TestContent("old"));

  ASSERT_TRUE(GetContentForTab(1));

  // Fast forward to trigger the timer.
  task_environment_.FastForwardBy(base::Days(1));

  // Verify old data is gone.
  EXPECT_FALSE(GetContentForTab(1));
}

TEST_F(PageContentCacheTest, DeleteOldDataOnStartup) {
  auto os_crypt_async = os_crypt_async::GetTestOSCryptAsyncForTesting();

  // 1. Add both old and new data to the cache.
  GetOrCreateCache()->CachePageContent(1, GURL("https://old.com/"),
                                       base::Time::Now() - base::Days(8),
                                       base::Time::Now(), TestContent("old"));
  GetOrCreateCache()->CachePageContent(2, GURL("https://new.com/"),
                                       base::Time::Now(), base::Time::Now(),
                                       TestContent("new"));

  ASSERT_TRUE(GetContentForTab(1));

  // 2. Shut down the old cache and wait for its database to close.
  cache_.reset();
  task_environment_.RunUntilIdle();

  // 3. Create a new cache instance, simulating a browser restart.
  // This is the instance under test.
  GetOrCreateCache();

  // 4. Fast forward past the startup deletion delay.
  task_environment_.FastForwardBy(base::Seconds(26));
  task_environment_.RunUntilIdle();

  // 5. Verify that the old data is gone and the new data is still there.
  EXPECT_FALSE(GetContentForTab(1));
  EXPECT_TRUE(GetContentForTab(2));
}

TEST_F(PageContentCacheTest, DeleteOldDataWithCustomMaxAge) {
  // Create a cache with a custom max age of 5 days.
  cache_ = std::make_unique<PageContentCache>(
      os_crypt_async_.get(), temp_dir_.GetPath(), base::Days(5));

  // Add data that is 6 days old (should be deleted).
  GetOrCreateCache()->CachePageContent(1, GURL("https://old.com/"),
                                       base::Time::Now() - base::Days(6),
                                       base::Time::Now(), TestContent("old"));

  // Add data that is 4 days old (should be kept).
  GetOrCreateCache()->CachePageContent(2, GURL("https://new.com/"),
                                       base::Time::Now() - base::Days(4),
                                       base::Time::Now(), TestContent("new"));

  ASSERT_TRUE(GetContentForTab(1));
  ASSERT_TRUE(GetContentForTab(2));

  // Trigger the deletion task.
  task_environment_.FastForwardBy(base::Seconds(26));

  // Verify old data is gone and new data remains.
  EXPECT_FALSE(GetContentForTab(1));
  EXPECT_TRUE(GetContentForTab(2));
}

TEST_F(PageContentCacheTest, RecordMetrics) {
  base::HistogramTester histogram_tester;

  // 1. Add some data to the cache.
  GetOrCreateCache()->CachePageContent(1, GURL("https://one.com/"),
                                       base::Time::Now(), base::Time::Now(),
                                       TestContent("one"));
  GetOrCreateCache()->CachePageContent(2, GURL("https://two.com/"),
                                       base::Time::Now(), base::Time::Now(),
                                       TestContent("two"));
  GetOrCreateCache()->CachePageContent(3, GURL("https://three.com/"),
                                       base::Time::Now(), base::Time::Now(),
                                       TestContent("three"));

  // 2. Call RunCleanUpTasksWithActiveTabs.
  // Eligible tabs are 1, 3, 4.
  // Cached tabs are 1, 2, 3.
  // Cached and eligible: 1, 3 (count = 2)
  // Stale cache entries: 2 (count = 1)
  // Not cached eligible tabs: 4 (count = 1)
  base::StatisticsRecorder::HistogramWaiter waiter(
      "OptimizationGuide.PageContentCache.EligibleTabsCachedPercentage");
  GetOrCreateCache()->RunCleanUpTasksWithActiveTabs({1, 3, 4});
  task_environment_.FastForwardBy(base::Seconds(26));

  // 3. Wait for metrics calculation to complete.
  waiter.Wait();

  // 4. Verify histograms, which reflects before the stale data clean up
  // happens.
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentCache.TotalCacheSize", 1);
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.PageContentCache.CachedTabsCount", 2, 1);
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.PageContentCache.NotCachedTabsCount", 1, 1);
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.PageContentCache.StaleCacheEntriesCount", 1, 1);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentCache.AvgPageSize", 1);
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.PageContentCache.EligibleTabsCachedPercentage", 66, 1);
}

TEST_F(PageContentCacheTest, RunCleanUpTasksWithActiveTabs) {
  // 1. Add some data to the cache.
  GetOrCreateCache()->CachePageContent(1, GURL("https://one.com/"),
                                       base::Time::Now(), base::Time::Now(),
                                       TestContent("one"));
  GetOrCreateCache()->CachePageContent(2, GURL("https://two.com/"),
                                       base::Time::Now(), base::Time::Now(),
                                       TestContent("two"));
  GetOrCreateCache()->CachePageContent(3, GURL("https://three.com/"),
                                       base::Time::Now(), base::Time::Now(),
                                       TestContent("three"));

  ASSERT_TRUE(GetContentForTab(1));
  ASSERT_TRUE(GetContentForTab(2));
  ASSERT_TRUE(GetContentForTab(3));

  // 2. Call RunCleanUpTasksWithActiveTabs, which should clear out tab 2.
  GetOrCreateCache()->RunCleanUpTasksWithActiveTabs({1, 3});
  task_environment_.FastForwardBy(base::Seconds(26));

  // 3. Verify that tab 2 is gone, but 1 and 3 remain.
  EXPECT_FALSE(GetContentForTab(2));
  EXPECT_TRUE(GetContentForTab(1));
  EXPECT_TRUE(GetContentForTab(3));
}

TEST_F(PageContentCacheTest, RecordPerformanceAndLatencyMetrics) {
  base::HistogramTester histogram_tester;

  // 1. Force cache initialization.
  GetOrCreateCache();
  // Initialization has two asynchronous background thread hops:
  // Hop 1: OSCryptAsync initialization.
  // Hop 2: PageContentStore database initialization.
  FlushThreadPoolAndPumpMainThread();
  FlushThreadPoolAndPumpMainThread();

  // Verify initialization histograms.
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentCache.InitTime", 1);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentStore.DbInitTime", 1);

  // 2. Caching page content.
  const int64_t kTabId = 1;
  const GURL kUrl("https://example.com/");
  const auto kPageContext = TestContent("test title");

  GetOrCreateCache()->CachePageContent(kTabId, kUrl, base::Time::Now(),
                                       base::Time::Now(), kPageContext);
  FlushThreadPoolAndPumpMainThread();

  // Verify caching histograms.
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentCache.CachePageContentLatency", 1);
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.PageContentCache.AddPageContentResult", true, 1);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentStore.AddPageContentLatency", 1);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentStore.EncryptionLatency", 1);

  // 3. Query cached tab (hit).
  std::optional<optimization_guide::proto::PageContext> page_context =
      GetContentForTab(kTabId);
  ASSERT_TRUE(page_context.has_value());

  // Verify cache hit histograms.
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.PageContentCache.GetPageContentForTabCacheHit", true,
      1);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentCache.GetPageContentForTabLatency", 1);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentStore.GetPageContentForTabLatency", 1);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentStore.DecryptionLatency", 1);

  // 4. Query non-cached tab (miss).
  const int64_t kMissingTabId = 999;
  std::optional<optimization_guide::proto::PageContext> missing_page_context =
      GetContentForTab(kMissingTabId);
  ASSERT_FALSE(missing_page_context.has_value());

  // Verify cache miss updates histograms.
  histogram_tester.ExpectBucketCount(
      "OptimizationGuide.PageContentCache.GetPageContentForTabCacheHit", true,
      1);
  histogram_tester.ExpectBucketCount(
      "OptimizationGuide.PageContentCache.GetPageContentForTabCacheHit", false,
      1);

  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentCache.GetPageContentForTabLatency", 2);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentStore.GetPageContentForTabLatency", 2);
  // No additional decryption latency entry, since SQL select was empty/failed.
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentStore.DecryptionLatency", 1);

  // 5. Test RemovePageContentForTab (Single delete)
  GetOrCreateCache()->RemovePageContentForTab(kTabId);
  FlushThreadPoolAndPumpMainThread();

  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentCache.RemovePageContentForTabLatency", 1);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentStore.DeletePageContentForTabLatency", 2);
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.PageContentCache.RemovePageContentForTabResult", true,
      1);

  // 6. Test RunCleanUpTasksWithActiveTabs (Batch delete)
  // Cache a new page first.
  const int64_t kTabId2 = 2;
  GetOrCreateCache()->CachePageContent(kTabId2, kUrl, base::Time::Now(),
                                       base::Time::Now(), kPageContext);
  FlushThreadPoolAndPumpMainThread();

  // Run cleanup with empty active tabs, making tab 2 stale.
  GetOrCreateCache()->RunCleanUpTasksWithActiveTabs({});
  // Fast forward to trigger the delayed cleanup task and startup DeleteOldData.
  constexpr base::TimeDelta kStartupDeleteDelay = base::Seconds(25);
  task_environment_.FastForwardBy(kStartupDeleteDelay);
  FlushThreadPoolAndPumpMainThread();
  EXPECT_FALSE(GetContentForTab(kTabId2));

  // Verify GetAllTabIds metrics (invoked inside RunCleanUpTasksWithActiveTabs).
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentCache.GetAllTabIdsLatency", 1);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentStore.GetAllTabIdsLatency", 1);

  // Verify DeletePageContentForTabs (batch delete) metrics.
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentCache.DeletePageContentForTabsLatency", 1);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentStore.DeletePageContentForTabsLatency", 1);
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.PageContentCache.DeletePageContentForTabsResult", true,
      1);

  // Verify DeletePageContentOlderThan (age-based purge) metrics.
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentCache.DeletePageContentOlderThanLatency",
      1);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentStore.DeletePageContentOlderThanLatency",
      1);
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.PageContentCache.DeletePageContentOlderThanResult",
      true, 1);
}

// Tests that `DeleteAllEntries` clears all cached entries once the store is
// initialized.
TEST_F(PageContentCacheTest, DeleteAllEntries) {
  base::HistogramTester histogram_tester;

  GetOrCreateCache()->CachePageContent(1, GURL("https://first.example.com/"),
                                       base::Time::Now(), base::Time::Now(),
                                       TestContent("first title"));
  GetOrCreateCache()->CachePageContent(2, GURL("https://second.example.com/"),
                                       base::Time::Now(), base::Time::Now(),
                                       TestContent("second title"));
  ASSERT_TRUE(GetContentForTab(1).has_value());
  ASSERT_TRUE(GetContentForTab(2).has_value());

  base::test::TestFuture<void> delete_future;
  GetOrCreateCache()->DeleteAllEntries(delete_future.GetCallback());
  ASSERT_TRUE(delete_future.Wait());

  EXPECT_FALSE(GetContentForTab(1).has_value());
  EXPECT_FALSE(GetContentForTab(2).has_value());
  histogram_tester.ExpectTotalCount(kDeleteAllEntriesLatencyMetric, 1);
}

// Tests that `DeleteAllEntries` queued before store initialization completes
// clears pre-existing on-disk entries and prior queued writes while preserving
// subsequent queued writes in FIFO order.
TEST_F(PageContentCacheTest, DeleteAllEntriesBeforeInit) {
  base::HistogramTester histogram_tester;

  GetOrCreateCache()->CachePageContent(1, GURL("https://example.com/"),
                                       base::Time::Now(), base::Time::Now(),
                                       TestContent("persisted title"));
  ASSERT_TRUE(GetContentForTab(1).has_value());

  // Restart the cache so subsequent calls arrive before async `OSCryptAsync` /
  // store initialization finishes.
  cache_.reset();
  FlushThreadPoolAndPumpMainThread();

  base::test::TestFuture<void> delete_future;
  GetOrCreateCache()->CachePageContent(2, GURL("https://before.example.com/"),
                                       base::Time::Now(), base::Time::Now(),
                                       TestContent("before delete"));
  GetOrCreateCache()->DeleteAllEntries(delete_future.GetCallback());
  GetOrCreateCache()->CachePageContent(3, GURL("https://after.example.com/"),
                                       base::Time::Now(), base::Time::Now(),
                                       TestContent("after delete"));
  ASSERT_TRUE(delete_future.Wait());

  EXPECT_FALSE(GetContentForTab(1).has_value());
  EXPECT_FALSE(GetContentForTab(2).has_value());
  std::optional<optimization_guide::proto::PageContext> kept_context =
      GetContentForTab(3);
  ASSERT_TRUE(kept_context.has_value());
  EXPECT_EQ("after delete",
            kept_context->annotated_page_content().main_frame_data().title());
  histogram_tester.ExpectTotalCount(kDeleteAllEntriesLatencyMetric, 1);
}

class PageContentCacheHandlerTest : public testing::Test {
 public:
  void SetUp() override {
    ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());
    os_crypt_async_ = os_crypt_async::GetTestOSCryptAsyncForTesting();
    handler_ = std::make_unique<PageContentCacheHandler>(
        os_crypt_async_.get(), temp_dir_.GetPath(), base::Days(7));
  }

  void TearDown() override {
    handler_.reset();
    base::ThreadPoolInstance::Get()->FlushForTesting();
  }

 protected:
  static constexpr char kStatusHistogram[] =
      "OptimizationGuide.PageContentCache.ExtractionAndCachingStatus";
  static constexpr char kAddResultHistogram[] =
      "OptimizationGuide.PageContentCache.AddPageContentResult";
  static constexpr int kExtractionObservedInForeground = 1;
  static constexpr int kExtractionObservedInBackground = 2;
  static constexpr int kContentsAvailableWhenBackgrounded = 3;

  std::optional<std::string> GetCachedTitle(int64_t tab_id) {
    base::test::TestFuture<
        std::optional<optimization_guide::proto::PageContext>>
        future;
    handler_->page_content_cache()->GetPageContentForTab(tab_id,
                                                         future.GetCallback());
    auto cached = future.Take();
    if (!cached) {
      return std::nullopt;
    }
    return cached->annotated_page_content().main_frame_data().title();
  }

  WebStateWrapper MakeWebState(PageContentVisibility visibility,
                               bool is_off_the_record = false) const {
    return WebStateWrapper(is_off_the_record, GURL("https://example.com/"),
                           base::Time::Now(), visibility);
  }

  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  base::ScopedTempDir temp_dir_;
  std::unique_ptr<os_crypt_async::OSCryptAsync> os_crypt_async_;
  std::unique_ptr<PageContentCacheHandler> handler_;
};

TEST_F(PageContentCacheHandlerTest, ShouldCachePageContent) {
  const base::Time t1 = base::Time::Now();
  const base::Time t2 = t1 + base::Seconds(1);
  const WebStateWrapper hidden = MakeWebState(PageContentVisibility::kHidden);
  const WebStateWrapper visible = MakeWebState(PageContentVisibility::kVisible);
  const WebStateWrapper hidden_otr =
      MakeWebState(PageContentVisibility::kHidden, /*is_off_the_record=*/true);

  EXPECT_TRUE(handler_->ShouldCachePageContent(1, hidden));
  EXPECT_TRUE(handler_->ShouldCachePageContent(1, hidden, t1));
  EXPECT_FALSE(handler_->ShouldCachePageContent(1, visible));
  EXPECT_FALSE(handler_->ShouldCachePageContent(1, visible, t1));
  EXPECT_FALSE(handler_->ShouldCachePageContent(std::nullopt, hidden));
  EXPECT_FALSE(handler_->ShouldCachePageContent(std::nullopt, hidden, t1));
  EXPECT_FALSE(handler_->ShouldCachePageContent(1, hidden_otr));
  EXPECT_FALSE(handler_->ShouldCachePageContent(1, hidden_otr, t1));

  // Closed tab is ineligible until close is undone.
  handler_->OnTabClosed(1);
  EXPECT_FALSE(handler_->ShouldCachePageContent(1, hidden));
  EXPECT_FALSE(handler_->ShouldCachePageContent(1, hidden, t1));
  handler_->OnTabCloseUndone(1);
  EXPECT_TRUE(handler_->ShouldCachePageContent(1, hidden));
  EXPECT_TRUE(handler_->ShouldCachePageContent(1, hidden, t1));

  // Once cached at t1, matching extraction_time returns false while omitted,
  // null, or newer timestamps remain eligible.
  handler_->OnVisibilityChanged(1, hidden, TestContent("v1"), t1);
  EXPECT_TRUE(handler_->ShouldCachePageContent(1, hidden));
  EXPECT_TRUE(handler_->ShouldCachePageContent(1, hidden, base::Time()));
  EXPECT_FALSE(handler_->ShouldCachePageContent(1, hidden, t1));
  EXPECT_TRUE(handler_->ShouldCachePageContent(1, hidden, t2));
}

TEST_F(PageContentCacheHandlerTest, ProcessPageContentExtractionInForeground) {
  base::HistogramTester histogram_tester;
  const base::Time t1 = base::Time::Now();
  const WebStateWrapper hidden = MakeWebState(PageContentVisibility::kHidden);
  const WebStateWrapper visible = MakeWebState(PageContentVisibility::kVisible);

  // Foreground extraction records telemetry without writing to the cache.
  handler_->ProcessPageContentExtraction(1, visible, std::nullopt, t1);
  EXPECT_EQ(GetCachedTitle(1), std::nullopt);
  histogram_tester.ExpectBucketCount(kStatusHistogram,
                                     kExtractionObservedInForeground, 1);
  histogram_tester.ExpectTotalCount(kAddResultHistogram, 0);

  // Foreground extraction clears any previously cached timestamp so a later
  // hide with the same timestamp re-caches.
  handler_->OnVisibilityChanged(1, hidden, TestContent("v1"), t1);
  EXPECT_EQ(GetCachedTitle(1), "v1");
  EXPECT_FALSE(handler_->ShouldCachePageContent(1, hidden, t1));

  handler_->ProcessPageContentExtraction(1, visible, std::nullopt, t1);
  EXPECT_TRUE(handler_->ShouldCachePageContent(1, hidden, t1));
  histogram_tester.ExpectBucketCount(kStatusHistogram,
                                     kExtractionObservedInForeground, 2);

  handler_->OnVisibilityChanged(1, hidden, TestContent("v2"), t1);
  EXPECT_EQ(GetCachedTitle(1), "v2");
  histogram_tester.ExpectBucketCount(kStatusHistogram,
                                     kContentsAvailableWhenBackgrounded, 2);
  histogram_tester.ExpectUniqueSample(kAddResultHistogram, true, 2);
}

TEST_F(PageContentCacheHandlerTest,
       OnVisibilityChangedSkipsDuplicateTimestamp) {
  base::HistogramTester histogram_tester;
  const base::Time t1 = base::Time::Now();
  const base::Time t2 = t1 + base::Seconds(1);
  const WebStateWrapper hidden = MakeWebState(PageContentVisibility::kHidden);
  const WebStateWrapper visible = MakeWebState(PageContentVisibility::kVisible);

  handler_->OnVisibilityChanged(1, hidden, TestContent("v1"), t1);
  EXPECT_FALSE(handler_->ShouldCachePageContent(1, hidden, t1));
  EXPECT_EQ(GetCachedTitle(1), "v1");

  // Repeat hide with the same timestamp is skipped.
  handler_->OnVisibilityChanged(1, hidden, TestContent("dup"), t1);
  EXPECT_EQ(GetCachedTitle(1), "v1");
  histogram_tester.ExpectBucketCount(kStatusHistogram,
                                     kContentsAvailableWhenBackgrounded, 1);
  histogram_tester.ExpectUniqueSample(kAddResultHistogram, true, 1);

  // Newer extraction timestamp updates the cached entry.
  EXPECT_TRUE(handler_->ShouldCachePageContent(1, hidden, t2));
  handler_->OnVisibilityChanged(1, hidden, TestContent("v2"), t2);
  EXPECT_TRUE(handler_->ShouldCachePageContent(1, hidden, t1));
  EXPECT_FALSE(handler_->ShouldCachePageContent(1, hidden, t2));
  EXPECT_EQ(GetCachedTitle(1), "v2");

  // New navigation clears tracking so hiding re-caches.
  handler_->OnNewNavigation(1, visible);
  EXPECT_TRUE(handler_->ShouldCachePageContent(1, hidden, t2));
  handler_->OnVisibilityChanged(1, hidden, TestContent("v3"), t2);
  EXPECT_EQ(GetCachedTitle(1), "v3");

  // Tab close + undo clears tracking so hiding re-caches.
  handler_->OnTabClosed(1);
  EXPECT_FALSE(handler_->ShouldCachePageContent(1, hidden));
  handler_->OnTabCloseUndone(1);
  EXPECT_TRUE(handler_->ShouldCachePageContent(1, hidden, t2));
  handler_->OnVisibilityChanged(1, hidden, TestContent("v4"), t2);
  EXPECT_EQ(GetCachedTitle(1), "v4");
  histogram_tester.ExpectBucketCount(kStatusHistogram,
                                     kContentsAvailableWhenBackgrounded, 4);
  histogram_tester.ExpectUniqueSample(kAddResultHistogram, true, 4);
}

TEST_F(PageContentCacheHandlerTest,
       BackgroundExtractionThenHideSkipsDuplicateWrite) {
  base::HistogramTester histogram_tester;
  const base::Time t1 = base::Time::Now();
  const WebStateWrapper hidden = MakeWebState(PageContentVisibility::kHidden);

  handler_->ProcessPageContentExtraction(1, hidden, TestContent("bg"), t1);
  EXPECT_FALSE(handler_->ShouldCachePageContent(1, hidden, t1));
  EXPECT_EQ(GetCachedTitle(1), "bg");
  histogram_tester.ExpectBucketCount(kStatusHistogram,
                                     kExtractionObservedInBackground, 1);

  handler_->OnVisibilityChanged(1, hidden, TestContent("dup"), t1);
  EXPECT_EQ(GetCachedTitle(1), "bg");
  histogram_tester.ExpectBucketCount(kStatusHistogram,
                                     kContentsAvailableWhenBackgrounded, 0);
  histogram_tester.ExpectUniqueSample(kAddResultHistogram, true, 1);
}

TEST_F(PageContentCacheHandlerTest, UpdateTabIdMigratesTimestampTracking) {
  base::HistogramTester histogram_tester;
  const base::Time t1 = base::Time::Now();
  const base::Time t2 = t1 + base::Seconds(1);
  const WebStateWrapper hidden = MakeWebState(PageContentVisibility::kHidden);

  handler_->OnVisibilityChanged(1, hidden, TestContent("t1"), t1);
  EXPECT_EQ(GetCachedTitle(1), "t1");

  // Migrate 1 -> 2: duplicate hide on tab 2 is skipped.
  handler_->UpdateTabId(1, 2);
  EXPECT_TRUE(handler_->ShouldCachePageContent(1, hidden, t1));
  EXPECT_FALSE(handler_->ShouldCachePageContent(2, hidden, t1));
  handler_->OnVisibilityChanged(2, hidden, TestContent("dup"), t1);
  EXPECT_EQ(GetCachedTitle(1), std::nullopt);
  EXPECT_EQ(GetCachedTitle(2), "t1");
  histogram_tester.ExpectUniqueSample(kAddResultHistogram, true, 1);

  // Self-update is a no-op.
  handler_->UpdateTabId(2, 2);
  EXPECT_FALSE(handler_->ShouldCachePageContent(2, hidden, t1));
  EXPECT_EQ(GetCachedTitle(2), "t1");

  // Migrating an untracked tab into 2 clears the stale entry for 2.
  handler_->UpdateTabId(3, 2);
  EXPECT_TRUE(handler_->ShouldCachePageContent(2, hidden, t1));
  EXPECT_EQ(GetCachedTitle(2), std::nullopt);
  handler_->OnVisibilityChanged(2, hidden, TestContent("t2"), t1);
  EXPECT_EQ(GetCachedTitle(2), "t2");
  histogram_tester.ExpectUniqueSample(kAddResultHistogram, true, 2);

  // Migrating a tracked tab into another tracked tab replaces the target's
  // tracked timestamp.
  handler_->OnVisibilityChanged(4, hidden, TestContent("t4"), t2);
  handler_->UpdateTabId(4, 2);
  EXPECT_TRUE(handler_->ShouldCachePageContent(4, hidden, t2));
  EXPECT_TRUE(handler_->ShouldCachePageContent(2, hidden, t1));
  EXPECT_FALSE(handler_->ShouldCachePageContent(2, hidden, t2));
  EXPECT_EQ(GetCachedTitle(4), std::nullopt);
  EXPECT_EQ(GetCachedTitle(2), "t4");
}

}  // namespace page_content_annotations
