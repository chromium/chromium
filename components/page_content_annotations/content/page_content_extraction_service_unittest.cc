// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/page_content_annotations/content/page_content_extraction_service.h"

#include <stdint.h>

#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/callback_list.h"
#include "base/command_line.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/memory/scoped_refptr.h"
#include "base/metrics/statistics_recorder.h"
#include "base/task/thread_pool/thread_pool_instance.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_command_line.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "components/feature_engagement/test/mock_tracker.h"
#include "components/optimization_guide/content/browser/page_content_proto_provider.h"
#include "components/optimization_guide/core/optimization_guide_proto_util.h"
#include "components/optimization_guide/proto/features/common_quality_data.pb.h"
#include "components/os_crypt/async/browser/os_crypt_async.h"
#include "components/os_crypt/async/browser/test_utils.h"
#include "components/page_content_annotations/content/annotate_page_content_request.h"
#include "components/page_content_annotations/content/logical_page_handle.h"
#include "components/page_content_annotations/content/page_context.h"
#include "components/page_content_annotations/content/page_context_fetcher.h"
#include "components/page_content_annotations/content/scoped_stage_execution_tracker.h"
#include "components/page_content_annotations/core/page_content_annotations_features.h"
#include "components/page_content_annotations/core/page_content_annotations_switches.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/page.h"
#include "content/public/browser/visibility.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_renderer_host.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace page_content_annotations {

namespace {

using testing::_;
using testing::Return;

ScopedStageExecutionTracker CreateCompletedExtractionTracker(
    content::Page& page) {
  ScopedStageExecutionTracker tracker =
      ScopedStageExecutionTracker::CreateForRootStage(
          "PageContentExtraction",
          PageContext::GetOrCreateLogicalPageHandle(page));
  tracker.SetExecutionStatus(ScopedStageExecutionTracker::Status::kSucceeded);
  return tracker;
}

class PageContentExtractionServiceTest
    : public content::RenderViewHostTestHarness {
 public:
  PageContentExtractionServiceTest() = default;
  ~PageContentExtractionServiceTest() override = default;

  void SetUp() override {
    content::RenderViewHostTestHarness::SetUp();
    ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());
    os_crypt_async_ = os_crypt_async::GetTestOSCryptAsyncForTesting();
  }

  void TearDown() override {
    os_crypt_async_.reset();
    content::RenderViewHostTestHarness::TearDown();
  }

 protected:
  base::test::ScopedFeatureList scoped_feature_list_;
  base::ScopedTempDir temp_dir_;
  std::unique_ptr<os_crypt_async::OSCryptAsync> os_crypt_async_;
  feature_engagement::test::MockTracker mock_tracker_;
};

TEST_F(PageContentExtractionServiceTest, CacheDisabled) {
  scoped_feature_list_.InitAndDisableFeature(features::kPageContentCache);

  PageContentExtractionService service(os_crypt_async_.get(),
                                       temp_dir_.GetPath(), &mock_tracker_);

  EXPECT_FALSE(service.IsOnDiskCacheEnabled());
}

TEST_F(PageContentExtractionServiceTest, CacheEnabled_NoEngagement) {
  scoped_feature_list_.InitAndEnableFeatureWithParameters(
      features::kPageContentCache,
      {{"page_content_cache_use_user_engagement", "false"}});

  PageContentExtractionService service(os_crypt_async_.get(),
                                       temp_dir_.GetPath(), &mock_tracker_);

  EXPECT_TRUE(service.IsOnDiskCacheEnabled());
}

#if BUILDFLAG(IS_ANDROID)
TEST_F(PageContentExtractionServiceTest,
       CacheEnabled_Engagement_ShouldTrigger) {
  scoped_feature_list_.InitAndEnableFeatureWithParameters(
      features::kPageContentCache,
      {{"page_content_cache_use_user_engagement", "true"}});

  EXPECT_CALL(mock_tracker_,
              WouldTriggerHelpUI(testing::Ref(
                  feature_engagement::kIPHFuseboxAttachmentFeature)))
      .WillOnce(Return(true));

  PageContentExtractionService service(os_crypt_async_.get(),
                                       temp_dir_.GetPath(), &mock_tracker_);

  EXPECT_TRUE(service.IsOnDiskCacheEnabled());
}

TEST_F(PageContentExtractionServiceTest,
       CacheEnabled_Engagement_ShouldNotTrigger) {
  scoped_feature_list_.InitAndEnableFeatureWithParameters(
      features::kPageContentCache,
      {{"page_content_cache_use_user_engagement", "true"}});

  EXPECT_CALL(mock_tracker_,
              WouldTriggerHelpUI(testing::Ref(
                  feature_engagement::kIPHFuseboxAttachmentFeature)))
      .WillOnce(Return(false));

  PageContentExtractionService service(os_crypt_async_.get(),
                                       temp_dir_.GetPath(), &mock_tracker_);

  EXPECT_FALSE(service.IsOnDiskCacheEnabled());
}
#endif  // BUILDFLAG(IS_ANDROID)

class TestObserver : public PageContentExtractionService::Observer {
 public:
  TestObserver() = default;
  ~TestObserver() override = default;
};

class TestPageContentExtractionService : public PageContentExtractionService {
 public:
  using PageContentExtractionService::OnPageContentExtracted;
  using PageContentExtractionService::PageContentExtractionService;
};

TEST_F(PageContentExtractionServiceTest, OnNewNavigation_Metrics) {
  PageContentExtractionService service(os_crypt_async_.get(),
                                       temp_dir_.GetPath(), &mock_tracker_);

  // Case 1: Feature disabled, no observers -> kNone
  {
    base::HistogramTester histogram_tester;
    scoped_feature_list_.InitAndDisableFeature(
        features::kAnnotatedPageContentExtraction);

    service.OnNewNavigation(std::nullopt, web_contents(),
                            /*is_same_document=*/false);

    histogram_tester.ExpectUniqueSample(
        "OptimizationGuide.PageContentExtraction.EnablementSourcePerNavigation",
        0, 1);  // kNone
    histogram_tester.ExpectUniqueSample(
        "OptimizationGuide.PageContentExtraction.ObserverCountPerNavigation", 0,
        1);
  }

  // Case 2: Feature enabled, no observers -> kFeatureFlag
  {
    base::HistogramTester histogram_tester;
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeature(
        features::kAnnotatedPageContentExtraction);

    service.OnNewNavigation(std::nullopt, web_contents(),
                            /*is_same_document=*/false);

    histogram_tester.ExpectUniqueSample(
        "OptimizationGuide.PageContentExtraction.EnablementSourcePerNavigation",
        1, 1);  // kFeatureFlag
    histogram_tester.ExpectUniqueSample(
        "OptimizationGuide.PageContentExtraction.ObserverCountPerNavigation", 0,
        1);
  }

  // Case 3: Feature disabled, with observer -> kObserverPresent
  {
    base::HistogramTester histogram_tester;
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndDisableFeature(
        features::kAnnotatedPageContentExtraction);

    TestObserver observer;
    service.AddObserver(&observer);

    service.OnNewNavigation(std::nullopt, web_contents(),
                            /*is_same_document=*/false);

    histogram_tester.ExpectUniqueSample(
        "OptimizationGuide.PageContentExtraction.EnablementSourcePerNavigation",
        2, 1);  // kObserverPresent
    histogram_tester.ExpectUniqueSample(
        "OptimizationGuide.PageContentExtraction.ObserverCountPerNavigation", 1,
        1);

    service.RemoveObserver(&observer);
  }

  // Case 4: Feature enabled, with observer -> kBoth
  {
    base::HistogramTester histogram_tester;
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeature(
        features::kAnnotatedPageContentExtraction);

    TestObserver observer;
    service.AddObserver(&observer);

    service.OnNewNavigation(std::nullopt, web_contents(),
                            /*is_same_document=*/false);

    histogram_tester.ExpectUniqueSample(
        "OptimizationGuide.PageContentExtraction.EnablementSourcePerNavigation",
        3, 1);  // kBoth
    histogram_tester.ExpectUniqueSample(
        "OptimizationGuide.PageContentExtraction.ObserverCountPerNavigation", 1,
        1);

    service.RemoveObserver(&observer);
  }

  // Case 5: Same document navigation -> No logging
  {
    base::HistogramTester histogram_tester;
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeature(
        features::kAnnotatedPageContentExtraction);

    service.OnNewNavigation(std::nullopt, web_contents(),
                            /*is_same_document=*/true);

    histogram_tester.ExpectTotalCount(
        "OptimizationGuide.PageContentExtraction.EnablementSourcePerNavigation",
        0);
    histogram_tester.ExpectTotalCount(
        "OptimizationGuide.PageContentExtraction.ObserverCountPerNavigation",
        0);
  }

  // Case 6: Multiple observers -> count is correct
  {
    base::HistogramTester histogram_tester;
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndDisableFeature(
        features::kAnnotatedPageContentExtraction);

    TestObserver observer1;
    TestObserver observer2;
    TestObserver observer3;
    service.AddObserver(&observer1);
    service.AddObserver(&observer2);
    service.AddObserver(&observer3);

    service.OnNewNavigation(std::nullopt, web_contents(),
                            /*is_same_document=*/false);

    histogram_tester.ExpectUniqueSample(
        "OptimizationGuide.PageContentExtraction.EnablementSourcePerNavigation",
        2, 1);  // kObserverPresent
    histogram_tester.ExpectUniqueSample(
        "OptimizationGuide.PageContentExtraction.ObserverCountPerNavigation", 3,
        1);

    service.RemoveObserver(&observer1);
    service.RemoveObserver(&observer2);
    service.RemoveObserver(&observer3);
  }

  // Case 7: Subscribers count toward enablement and observer count metrics
  {
    base::HistogramTester histogram_tester;
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndDisableFeature(
        features::kAnnotatedPageContentExtraction);

    EXPECT_FALSE(service.ShouldEnablePageContentExtraction(false));

    TestObserver observer;
    service.AddObserver(&observer);
    std::optional<base::CallbackListSubscription> sub1 = service.Subscribe(
        "TestStage1",
        base::BindRepeating([](LogicalPageHandle&, ScopedStageExecutionTracker,
                               const PageContent&) {}));
    std::optional<base::CallbackListSubscription> sub2 = service.Subscribe(
        "TestStage2",
        base::BindRepeating([](LogicalPageHandle&, ScopedStageExecutionTracker,
                               const PageContent&) {}));

    EXPECT_TRUE(service.ShouldEnablePageContentExtraction(false));

    service.OnNewNavigation(std::nullopt, web_contents(),
                            /*is_same_document=*/false);

    histogram_tester.ExpectUniqueSample(
        "OptimizationGuide.PageContentExtraction.EnablementSourcePerNavigation",
        2, 1);  // kObserverPresent
    histogram_tester.ExpectUniqueSample(
        "OptimizationGuide.PageContentExtraction.ObserverCountPerNavigation", 3,
        1);

    sub1.reset();
    sub2.reset();
    service.RemoveObserver(&observer);
    EXPECT_FALSE(service.ShouldEnablePageContentExtraction(false));
  }
}

TEST_F(PageContentExtractionServiceTest,
       SubscriberOnlyEnablesExtractionAndNotifies) {
  scoped_feature_list_.InitAndDisableFeature(
      features::kAnnotatedPageContentExtraction);

  TestPageContentExtractionService service(os_crypt_async_.get(),
                                           temp_dir_.GetPath(), &mock_tracker_);
  EXPECT_FALSE(service.ShouldEnablePageContentExtraction(false));

  LogicalPageHandle* notified_handle = nullptr;
  content::Page* notified_page = nullptr;
  PageContent notified_content;
  int notification_count = 0;

  std::optional<base::CallbackListSubscription> sub = service.Subscribe(
      "TestStage",
      base::BindLambdaForTesting([&](LogicalPageHandle& logical_page,
                                     ScopedStageExecutionTracker tracker,
                                     const PageContent& content) {
        tracker.SetExecutionStatus(
            ScopedStageExecutionTracker::Status::kSucceeded);
        notified_handle = &logical_page;
        notified_page = &logical_page.page();
        notified_content = content;
        ++notification_count;
      }));

  EXPECT_TRUE(service.ShouldEnablePageContentExtraction(false));

  base::HistogramTester histogram_tester;
  service.OnNewNavigation(std::nullopt, web_contents(),
                          /*is_same_document=*/false);
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.PageContentExtraction.EnablementSourcePerNavigation",
      2, 1);  // kObserverPresent
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.PageContentExtraction.ObserverCountPerNavigation", 1,
      1);

  auto apc = base::MakeRefCounted<RefCountedAnnotatedPageContent>();
  apc->data.mutable_main_frame_data()->set_title("Extracted title");
  ScopedStageExecutionTracker completed_stage_tracker =
      CreateCompletedExtractionTracker(web_contents()->GetPrimaryPage());
  service.OnPageContentExtracted(web_contents()->GetPrimaryPage(),
                                 completed_stage_tracker, apc,
                                 /*screenshot_data=*/{},
                                 /*tab_id=*/std::nullopt, base::Time::Now());

  EXPECT_EQ(1, notification_count);
  EXPECT_EQ(notified_handle, &service.GetOrCreateLogicalPageHandle(
                                 web_contents()->GetPrimaryPage()));
  EXPECT_EQ(&web_contents()->GetPrimaryPage(), notified_page);
  ASSERT_TRUE(IsAnnotatedPageContentPtr(notified_content));
  EXPECT_EQ("Extracted title",
            GetAnnotatedPageContentPtrFromPageContent(notified_content)
                ->data.main_frame_data()
                .title());

  sub.reset();
  EXPECT_FALSE(service.ShouldEnablePageContentExtraction(false));

  service.OnPageContentExtracted(web_contents()->GetPrimaryPage(),
                                 completed_stage_tracker, apc,
                                 /*screenshot_data=*/{},
                                 /*tab_id=*/std::nullopt, base::Time::Now());
  EXPECT_EQ(1, notification_count);
}

TEST_F(PageContentExtractionServiceTest,
       ObserverInvalidatingHandleDuringCallbackSuppressesSubscriberNotify) {
  TestPageContentExtractionService service(os_crypt_async_.get(),
                                           temp_dir_.GetPath(), &mock_tracker_);

  class InvalidatingObserver : public PageContentExtractionService::Observer {
   public:
    void OnPageContentExtracted(content::Page& page,
                                PageContent page_content) override {
      PageContext::ClearLogicalPageHandleForTesting(page);
    }
  };

  class RecordingObserver : public PageContentExtractionService::Observer {
   public:
    void OnPageContentExtracted(content::Page& page,
                                PageContent page_content) override {
      notified = true;
    }

    bool notified = false;
  };

  InvalidatingObserver observer;
  RecordingObserver trailing_observer;
  service.AddObserver(&observer);
  service.AddObserver(&trailing_observer);

  bool subscriber_notified = false;
  base::CallbackListSubscription sub = service.Subscribe(
      "PageEmbeddings",
      base::BindRepeating(
          [](bool* notified, LogicalPageHandle&, ScopedStageExecutionTracker,
             const PageContent&) { *notified = true; },
          &subscriber_notified));

  auto apc = base::MakeRefCounted<RefCountedAnnotatedPageContent>();
  ScopedStageExecutionTracker completed_stage_tracker =
      CreateCompletedExtractionTracker(web_contents()->GetPrimaryPage());
  service.OnPageContentExtracted(web_contents()->GetPrimaryPage(),
                                 completed_stage_tracker, apc,
                                 /*screenshot_data=*/{},
                                 /*tab_id=*/std::nullopt, base::Time::Now());
  EXPECT_FALSE(trailing_observer.notified);
  EXPECT_FALSE(subscriber_notified);

  service.RemoveObserver(&trailing_observer);
  service.RemoveObserver(&observer);
}

TEST_F(PageContentExtractionServiceTest,
       SubscriberInvalidatingHandleDuringNotifySuppressesOnDiskCacheWrite) {
  scoped_feature_list_.InitAndEnableFeatureWithParameters(
      features::kPageContentCache,
      {{"page_content_cache_use_user_engagement", "false"}});

  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("https://example.com/page1"));

  TestPageContentExtractionService service(os_crypt_async_.get(),
                                           temp_dir_.GetPath(), &mock_tracker_);
  ASSERT_TRUE(service.IsOnDiskCacheEnabled());

  base::CallbackListSubscription sub = service.Subscribe(
      "PageEmbeddings",
      base::BindRepeating([](LogicalPageHandle& logical_page,
                             ScopedStageExecutionTracker, const PageContent&) {
        PageContext::ClearLogicalPageHandleForTesting(logical_page.page());
      }));

  base::HistogramTester histogram_tester;
  auto apc = base::MakeRefCounted<RefCountedAnnotatedPageContent>();
  ScopedStageExecutionTracker completed_stage_tracker =
      CreateCompletedExtractionTracker(web_contents()->GetPrimaryPage());
  service.OnPageContentExtracted(web_contents()->GetPrimaryPage(),
                                 completed_stage_tracker, apc,
                                 /*screenshot_data=*/{},
                                 /*tab_id=*/1, base::Time::Now());
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PageContentCache.ExtractionAndCachingStatus", 0);
}

class PageContentExtractionServiceCacheTest
    : public content::RenderViewHostTestHarness {
 public:
  PageContentExtractionServiceCacheTest()
      : content::RenderViewHostTestHarness(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME) {
    scoped_feature_list_.InitWithFeaturesAndParameters(
        /*enabled_features=*/
        {{features::kPageContentCache,
          {{"page_content_cache_use_user_engagement", "false"}}},
         {features::kAnnotatedPageContentExtraction,
          {{"capture_delay", "0s"}, {"triggering_mode", "on_load"}}}},
        /*disabled_features=*/
        {features::kPageContentExtractionUsingPageSettledMonitor});
  }

  void SetUp() override {
    content::RenderViewHostTestHarness::SetUp();
    scoped_command_line_.GetProcessCommandLine()->AppendSwitch(
        switches::kPageContentAnnotationsSkipFCPWaitForTesting);
    ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());
    os_crypt_async_ = os_crypt_async::GetTestOSCryptAsyncForTesting();
    service_ = std::make_unique<PageContentExtractionService>(
        os_crypt_async_.get(), temp_dir_.GetPath(), &mock_tracker_);
    ASSERT_TRUE(service_->IsOnDiskCacheEnabled());

    tabs::TabLookupFromWebContents::CreateForWebContents(web_contents(), &tab_);
    request_ = std::make_unique<AnnotatedPageContentRequest>(
        tab_, web_contents(), *service_,
        base::BindRepeating(
            [](PageContentExtractionServiceCacheTest* test,
               content::WebContents&, const FetchPageContextOptions&,
               std::unique_ptr<FetchPageProgressListener>,
               FetchPageContextResultCallback callback) {
              auto result = std::make_unique<FetchPageContextResult>();
              optimization_guide::AIPageContentResult page_content;
              page_content.proto.set_version(
                  optimization_guide::kAnnotatedPageContentVersion);
              page_content.proto.mutable_main_frame_data()->set_title(
                  test->next_title_);
              result->annotated_page_content_result =
                  PageContentResultWithEndTime(std::move(page_content));
              std::move(callback).Run(std::move(result));
            },
            base::Unretained(this)),
        base::BindRepeating(
            [](PageContentExtractionServiceCacheTest* test,
               content::WebContents*) { return test->current_tab_id_; },
            base::Unretained(this)));
  }

  void TearDown() override {
    request_.reset();
    service_.reset();
    base::ThreadPoolInstance::Get()->FlushForTesting();
    os_crypt_async_.reset();
    content::RenderViewHostTestHarness::TearDown();
  }

 protected:
  static constexpr char kStatusHistogram[] =
      "OptimizationGuide.PageContentCache.ExtractionAndCachingStatus";
  static constexpr char kAddResultHistogram[] =
      "OptimizationGuide.PageContentCache.AddPageContentResult";
  static constexpr int kExtractionObservedInForeground = 1;
  static constexpr int kExtractionObservedInBackground = 2;
  static constexpr int kContentsAvailableWhenBackgrounded = 3;

  void NavigateAndWaitForExtraction(const GURL& url) {
    base::StatisticsRecorder::HistogramWaiter waiter(
        "OptimizationGuide.PageContentExtraction.TriggerSource");
    auto navigation = content::NavigationSimulator::CreateBrowserInitiated(
        url, web_contents());
    navigation->Start();
    navigation->Commit();
    waiter.Wait();
  }

  std::optional<std::string> GetCachedTitle(int64_t tab_id) {
    base::test::TestFuture<
        std::optional<optimization_guide::proto::PageContext>>
        future;
    service_->GetPageContentFromOnDiskCache(tab_id, future.GetCallback());
    auto cached = future.Take();
    if (!cached) {
      return std::nullopt;
    }
    return cached->annotated_page_content().main_frame_data().title();
  }

  base::test::ScopedFeatureList scoped_feature_list_;
  base::test::ScopedCommandLine scoped_command_line_;
  base::ScopedTempDir temp_dir_;
  std::unique_ptr<os_crypt_async::OSCryptAsync> os_crypt_async_;
  feature_engagement::test::MockTracker mock_tracker_;
  std::unique_ptr<PageContentExtractionService> service_;
  tabs::MockTabInterface tab_;
  std::optional<int64_t> current_tab_id_ = 1;
  std::string next_title_ = "title 1";
  std::unique_ptr<AnnotatedPageContentRequest> request_;
};

TEST_F(PageContentExtractionServiceCacheTest,
       ForegroundExtractionAndVisibilityChangeCaching) {
  base::HistogramTester histogram_tester;

  // Visibility changes before any navigation commits do not crash and do not
  // cache.
  ASSERT_TRUE(web_contents()->GetController().IsInitialNavigation());
  web_contents()->WasHidden();
  EXPECT_EQ(GetCachedTitle(1), std::nullopt);
  histogram_tester.ExpectTotalCount(kAddResultHistogram, 0);

  web_contents()->UpdateWebContentsVisibility(content::Visibility::VISIBLE);

  NavigateAndWaitForExtraction(GURL("https://example.com/1"));
  EXPECT_EQ(GetCachedTitle(1), std::nullopt);
  histogram_tester.ExpectBucketCount(kStatusHistogram,
                                     kExtractionObservedInForeground, 1);
  histogram_tester.ExpectTotalCount(kAddResultHistogram, 0);

  // Null `web_contents` is a no-op.
  service_->OnVisibilityChanged(1, /*web_contents=*/nullptr,
                                content::Visibility::HIDDEN);
  EXPECT_EQ(GetCachedTitle(1), std::nullopt);
  histogram_tester.ExpectBucketCount(kStatusHistogram,
                                     kContentsAvailableWhenBackgrounded, 0);
  histogram_tester.ExpectTotalCount(kAddResultHistogram, 0);

  // Hiding caches once; repeat hides skip duplicate writes.
  web_contents()->WasHidden();
  EXPECT_EQ(GetCachedTitle(1), "title 1");
  histogram_tester.ExpectBucketCount(kStatusHistogram,
                                     kContentsAvailableWhenBackgrounded, 1);
  histogram_tester.ExpectUniqueSample(kAddResultHistogram, true, 1);

  web_contents()->WasOccluded();
  web_contents()->WasHidden();
  web_contents()->WasShown();
  web_contents()->WasHidden();
  EXPECT_EQ(GetCachedTitle(1), "title 1");
  histogram_tester.ExpectBucketCount(kStatusHistogram,
                                     kContentsAvailableWhenBackgrounded, 1);
  histogram_tester.ExpectUniqueSample(kAddResultHistogram, true, 1);

  // A new navigation resets tracking and re-caches on the next hide.
  web_contents()->WasShown();
  next_title_ = "title 2";
  NavigateAndWaitForExtraction(GURL("https://example.com/2"));
  EXPECT_EQ(GetCachedTitle(1), std::nullopt);
  histogram_tester.ExpectBucketCount(kStatusHistogram,
                                     kExtractionObservedInForeground, 2);

  web_contents()->WasHidden();
  EXPECT_EQ(GetCachedTitle(1), "title 2");
  histogram_tester.ExpectBucketCount(kStatusHistogram,
                                     kContentsAvailableWhenBackgrounded, 2);
  histogram_tester.ExpectUniqueSample(kAddResultHistogram, true, 2);
}

TEST_F(PageContentExtractionServiceCacheTest,
       BackgroundExtractionThenShowAndHideSkipsRewrite) {
  base::HistogramTester histogram_tester;
  // Advance mock time between extraction timestamp capture and caching inside
  // `OnPageContentExtracted` to verify we match the cached timestamp rather
  // than calling `base::Time::Now()`.
  base::CallbackListSubscription sub = service_->Subscribe(
      "TestStage",
      base::BindLambdaForTesting([&](LogicalPageHandle&,
                                     ScopedStageExecutionTracker tracker,
                                     const PageContent&) {
        tracker.SetExecutionStatus(
            ScopedStageExecutionTracker::Status::kSucceeded);
        task_environment()->AdvanceClock(base::Seconds(1));
      }));
  next_title_ = "bg title";
  web_contents()->WasHidden();
  NavigateAndWaitForExtraction(GURL("https://example.com/bg"));

  EXPECT_EQ(GetCachedTitle(1), "bg title");
  histogram_tester.ExpectBucketCount(kStatusHistogram,
                                     kExtractionObservedInBackground, 1);
  histogram_tester.ExpectUniqueSample(kAddResultHistogram, true, 1);

  web_contents()->WasShown();
  web_contents()->WasHidden();
  EXPECT_EQ(GetCachedTitle(1), "bg title");
  histogram_tester.ExpectBucketCount(kStatusHistogram,
                                     kContentsAvailableWhenBackgrounded, 0);
  histogram_tester.ExpectUniqueSample(kAddResultHistogram, true, 1);
}

TEST_F(PageContentExtractionServiceCacheTest, UpdateTabIdSkipsDuplicateHide) {
  base::HistogramTester histogram_tester;
  web_contents()->UpdateWebContentsVisibility(content::Visibility::VISIBLE);
  NavigateAndWaitForExtraction(GURL("https://example.com/1"));

  web_contents()->WasHidden();
  EXPECT_EQ(GetCachedTitle(1), "title 1");
  histogram_tester.ExpectUniqueSample(kAddResultHistogram, true, 1);

  service_->UpdateTabId(1, 2);
  current_tab_id_ = 2;
  web_contents()->WasShown();
  web_contents()->WasHidden();
  EXPECT_EQ(GetCachedTitle(1), std::nullopt);
  EXPECT_EQ(GetCachedTitle(2), "title 1");
  histogram_tester.ExpectBucketCount(kStatusHistogram,
                                     kContentsAvailableWhenBackgrounded, 1);
  histogram_tester.ExpectUniqueSample(kAddResultHistogram, true, 1);
}

}  // namespace

}  // namespace page_content_annotations
