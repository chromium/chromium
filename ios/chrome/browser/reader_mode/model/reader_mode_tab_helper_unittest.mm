// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/reader_mode/model/reader_mode_tab_helper.h"

#import "base/scoped_observation.h"
#import "base/test/bind.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/scoped_feature_list.h"
#import "components/infobars/core/infobar.h"
#import "components/infobars/core/infobar_delegate.h"
#import "components/infobars/core/infobar_manager.h"
#import "components/optimization_guide/proto/hints.pb.h"
#import "components/sync/test/test_sync_service.h"
#import "components/translate/core/browser/language_state.h"
#import "components/translate/core/browser/translate_manager.h"
#import "components/ukm/ios/ukm_url_recorder.h"
#import "components/ukm/test_ukm_recorder.h"
#import "components/web_distiller/core/distiller_page.h"
#import "components/web_distiller/core/eligibility/reader_mode_eligibility.h"
#import "components/web_distiller/core/proto/distilled_article.pb.h"
#import "ios/chrome/browser/browser_content/model/edit_menu_tab_helper.h"
#import "ios/chrome/browser/infobars/model/infobar_manager_impl.h"
#import "ios/chrome/browser/infobars/model/overlays/fake_infobar_overlay_request_factory.h"
#import "ios/chrome/browser/infobars/model/overlays/infobar_overlay_request_inserter.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/optimization_guide/model/optimization_guide_service.h"
#import "ios/chrome/browser/optimization_guide/model/optimization_guide_service_factory.h"
#import "ios/chrome/browser/overlays/model/public/overlay_request_queue.h"
#import "ios/chrome/browser/reader_mode/model/constants.h"
#import "ios/chrome/browser/reader_mode/model/reader_mode_content_tab_helper.h"
#import "ios/chrome/browser/reader_mode/model/reader_mode_test.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/public/commands/reader_mode_commands.h"
#import "ios/chrome/browser/snapshots/model/snapshot_source_tab_helper.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"
#import "ios/chrome/browser/translate/model/chrome_ios_translate_client.h"
#import "ios/chrome/browser/web/model/web_view_proxy/web_view_proxy_tab_helper.h"
#import "ios/chrome/browser/web_distiller/model/distiller_service.h"
#import "ios/chrome/browser/web_distiller/model/distiller_service_factory.h"
#import "ios/chrome/browser/web_selection/model/web_selection_tab_helper.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/web/public/js_messaging/web_frames_manager.h"
#import "ios/web/public/test/fakes/fake_navigation_context.h"
#import "ios/web/public/test/fakes/fake_navigation_manager.h"
#import "ios/web/public/test/fakes/fake_web_frame.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "services/metrics/public/cpp/ukm_builders.h"
#import "testing/gmock/include/gmock/gmock.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"

using IOS_ReaderMode_Distiller_Latency =
    ukm::builders::IOS_ReaderMode_Distiller_Latency;
using IOS_ReaderMode_Distiller_Result =
    ukm::builders::IOS_ReaderMode_Distiller_Result;
using IOS_ReaderMode_Heuristic_Result =
    ukm::builders::IOS_ReaderMode_Heuristic_Result;
using base::Bucket;
using base::BucketsAre;
using testing::_;

// Mock implementation of ReaderModeTabHelper::Observer using gMock.
class MockReaderModeTabHelperObserver : public ReaderModeTabHelper::Observer {
 public:
  MockReaderModeTabHelperObserver() = default;
  ~MockReaderModeTabHelperObserver() override = default;

  MOCK_METHOD(void,
              ReaderModeWebStateDidLoadContent,
              (ReaderModeTabHelper * tab_helper, web::WebState* web_state),
              (override));
  MOCK_METHOD(void,
              ReaderModeWebStateWillBecomeUnavailable,
              (ReaderModeTabHelper * tab_helper,
               web::WebState* web_state,
               ReaderModeDeactivationReason reason),
              (override));
  MOCK_METHOD(void,
              ReaderModeDistillationFailed,
              (ReaderModeTabHelper * tab_helper),
              (override));
  MOCK_METHOD(void,
              ReaderModeTabHelperDestroyed,
              (ReaderModeTabHelper * tab_helper, web::WebState* web_state),
              (override));
};

// Fake implementation of DistillerService for testing.
class FakeDistillerService : public DistillerService {
 public:
  FakeDistillerService(PrefService* pref_service)
      : DistillerService(nullptr, pref_service) {}
  ~FakeDistillerService() override = default;

  // Does not perform any action on page distillation.
  void DistillPage(const GURL& url,
                   std::unique_ptr<web_distiller::DistillerPage> distiller_page,
                   web_distiller::Distiller::DistillationFinishedCallback
                       finished_cb) override {}
};

// DistillerService that holds the most recent distillation callback so tests
// can complete distillation deterministically on demand.
class ManualDistillerService : public DistillerService {
 public:
  explicit ManualDistillerService(PrefService* pref_service)
      : DistillerService(nullptr, pref_service) {}
  ~ManualDistillerService() override = default;

  void DistillPage(const GURL& url,
                   std::unique_ptr<web_distiller::DistillerPage> distiller_page,
                   web_distiller::Distiller::DistillationFinishedCallback
                       finished_cb) override {
    pending_callback_ = std::move(finished_cb);
  }

  bool HasPendingCallback() const { return !pending_callback_.is_null(); }

  void CompleteDistillationWithHtml(const std::string& html) {
    ASSERT_TRUE(HasPendingCallback());
    auto article = std::make_unique<web_distiller::DistilledArticleProto>();
    article->set_title("Title");
    article->add_pages()->set_html(html);
    std::move(pending_callback_)
        .Run(std::move(article),
             web_distiller::DistillationParseResult::kSuccess);
  }

 private:
  web_distiller::Distiller::DistillationFinishedCallback pending_callback_;
};

class ReaderModeTabHelperTest : public ReaderModeTest {
 public:
  void SetUp() override {
    ReaderModeTest::SetUp();

    web_state_ = CreateWebState();

    ukm::InitializeSourceUrlRecorderForWebState(web_state());
  }

  void TearDown() override {
    test_ukm_recorder_.Purge();
    ReaderModeTest::TearDown();
  }

  ReaderModeTabHelper* reader_mode_tab_helper() {
    return ReaderModeTabHelper::FromWebState(web_state());
  }

  web::FakeWebState* web_state() { return web_state_.get(); }

  // Expects the recorded distiller latency UKM event entries to have
  // `expected_count` elements.
  void ExpectDistillerLatencyEntriesCount(size_t expected_count) {
    EXPECT_EQ(
        expected_count,
        test_ukm_recorder_
            .GetEntriesByName(IOS_ReaderMode_Distiller_Latency::kEntryName)
            .size());
  }

  // Returns the heuristic results from the UKM recorder.
  std::vector<raw_ptr<const ukm::mojom::UkmEntry>> GetHeuristicResultEntries() {
    return test_ukm_recorder_.GetEntriesByName(
        IOS_ReaderMode_Heuristic_Result::kEntryName);
  }

  // Destroys the web state to flush all associated Reading Mode metrics.
  void FlushMetrics() { web_state_.reset(); }

  // Loads `url`, configures it as eligible with `content`, and advances past
  // the heuristic trigger delay.
  void LoadEligiblePage(const GURL& url,
                        std::string content = "Article content") {
    LoadWebpage(web_state(), url);
    SetReaderModeState(
        web_state(), url,
        web_distiller::ReaderModeEligibility::kReaderModeEligible,
        std::move(content));
    task_environment()->FastForwardBy(base::Seconds(1));
    ASSERT_TRUE(reader_mode_tab_helper()->CurrentPageIsEligibleForReaderMode());
  }

  // Expects `showReaderModeBlurOverlay:` on `reader_mode_handler`, activates
  // Reader Mode, and returns the captured completion block.
  ProceduralBlock ActivateReaderCapturingBlurCompletion(
      id reader_mode_handler) {
    __block ProceduralBlock blur_completion = nil;
    OCMExpect([reader_mode_handler
        showReaderModeBlurOverlay:[OCMArg checkWithBlock:^BOOL(
                                              ProceduralBlock completion) {
          blur_completion = [completion copy];
          return completion != nil;
        }]]);
    reader_mode_tab_helper()->ActivateReader(
        ReaderModeAccessPoint::kContextualChip);
    EXPECT_OCMOCK_VERIFY(reader_mode_handler);
    EXPECT_TRUE(blur_completion);
    return blur_completion;
  }

  // Replaces `ReaderModeTabHelper` on `web_state()` with one backed by a new
  // `ManualDistillerService` and returns the service.
  ManualDistillerService* InstallManualDistillerService() {
    auto manual_distiller =
        std::make_unique<ManualDistillerService>(profile()->GetPrefs());
    ManualDistillerService* distiller_ptr = manual_distiller.get();
    fake_distiller_service_ = std::move(manual_distiller);
    ReaderModeTabHelper::RemoveFromWebState(web_state());
    ReaderModeTabHelper::CreateForWebState(web_state(), distiller_ptr);
    return distiller_ptr;
  }

  // Activates, loads, and deactivates Reader Mode once using `distiller` so
  // tests can obtain the reused Reader Mode content WebState before observing
  // the scenario under test.
  web::WebState* PrepareReusedReaderModeWebState(
      ManualDistillerService* distiller) {
    reader_mode_tab_helper()->ActivateReader(
        ReaderModeAccessPoint::kContextualChip);
    distiller->CompleteDistillationWithHtml("<div>Initial content</div>");
    EXPECT_TRUE(WaitForAvailableReaderModeContentInWebState(web_state()));
    web::WebState* reader_mode_web_state =
        reader_mode_tab_helper()->GetReaderModeWebState();
    EXPECT_NE(nullptr, reader_mode_web_state);
    reader_mode_tab_helper()->DeactivateReader(
        ReaderModeDeactivationReason::kUserDeactivated);
    return reader_mode_web_state;
  }

 protected:
  // Distiller service must be initialized before web state to avoid
  // dangling raw ptr on `DistilledPagePrefs`.
  std::unique_ptr<DistillerService> fake_distiller_service_;

  std::unique_ptr<web::FakeWebState> web_state_;
  base::HistogramTester histogram_tester_;
  ukm::TestAutoSetUkmRecorder test_ukm_recorder_;
};

// Tests that multiple navigations before the trigger heuristic delay only
// records metrics from the latest navigation.
TEST_F(ReaderModeTabHelperTest, TriggerHeuristicSkippedOnNewNavigation) {
  histogram_tester_.ExpectTotalCount(kReaderModeHeuristicResultHistogram, 0);
  ASSERT_EQ(0u, GetHeuristicResultEntries().size());

  GURL test_url("https://test.url/");
  SetReaderModeState(web_state(), test_url,
                     web_distiller::ReaderModeEligibility::kReaderModeEligible,
                     "");
  LoadWebpage(web_state(), test_url);
  task_environment()->RunUntilIdle();

  // There is no change in the recorded metrics.
  histogram_tester_.ExpectTotalCount(kReaderModeHeuristicResultHistogram, 0);
  ASSERT_EQ(0u, GetHeuristicResultEntries().size());

  LoadWebpage(web_state(), test_url);
  WaitForPageLoadDelayAndRunUntilIdle();

  // The metrics for the navigation are recorded.
  FlushMetrics();
  EXPECT_THAT(histogram_tester_.GetAllSamples(kReaderModeStateHistogram),
              BucketsAre(Bucket(ReaderModeState::kHeuristicCanceled, 1),
                         Bucket(ReaderModeState::kHeuristicCompleted, 1)));
  EXPECT_THAT(
      histogram_tester_.GetAllSamples(kReaderModeHeuristicResultHistogram),
      BucketsAre(Bucket(
          web_distiller::ReaderModeEligibility::kReaderModeEligible, 1)));
  std::vector<int64_t> ukm_entries = test_ukm_recorder_.GetMetricsEntryValues(
      IOS_ReaderMode_Heuristic_Result::kEntryName,
      IOS_ReaderMode_Heuristic_Result::kResultName);
  EXPECT_THAT(ukm_entries,
              testing::UnorderedElementsAre(static_cast<int>(
                  web_distiller::ReaderModeEligibility::kReaderModeEligible)));
}

// Tests that multiple navigations after the trigger heuristic delay records
// metrics from the previous and current navigation.
TEST_F(ReaderModeTabHelperTest, TriggerHeuristicFlushedOnNewNavigation) {
  histogram_tester_.ExpectTotalCount(kReaderModeHeuristicResultHistogram, 0);
  ASSERT_EQ(0u, GetHeuristicResultEntries().size());

  GURL test_url("https://test.url/");
  SetReaderModeState(web_state(), test_url,
                     web_distiller::ReaderModeEligibility::kReaderModeEligible,
                     "");
  LoadWebpage(web_state(), test_url);
  WaitForPageLoadDelayAndRunUntilIdle();

  SetReaderModeState(web_state(), test_url,
                     web_distiller::ReaderModeEligibility::kReaderModeEligible,
                     "");
  LoadWebpage(web_state(), test_url);
  WaitForPageLoadDelayAndRunUntilIdle();

  // The metrics for the navigation are recorded.
  FlushMetrics();
  EXPECT_THAT(histogram_tester_.GetAllSamples(kReaderModeStateHistogram),
              BucketsAre(Bucket(ReaderModeState::kHeuristicCompleted, 2)));
  EXPECT_THAT(
      histogram_tester_.GetAllSamples(kReaderModeHeuristicResultHistogram),
      BucketsAre(Bucket(
          web_distiller::ReaderModeEligibility::kReaderModeEligible, 2)));
}

// Tests that trigger heuristic is canceled after a web state is destroyed.
TEST_F(ReaderModeTabHelperTest, WebStateDestructionCancelsHeuristic) {
  GURL test_url("https://test.url/");
  SetReaderModeState(web_state(), test_url,
                     web_distiller::ReaderModeEligibility::kReaderModeEligible,
                     "");
  LoadWebpage(web_state(), test_url);
  task_environment()->RunUntilIdle();

  // Destroy the web state, which also flushes metrics.
  web_state_.reset();
  WaitForPageLoadDelayAndRunUntilIdle();

  // Metrics reflect that the heuristic was canceled before running on page
  // load.
  histogram_tester_.ExpectTotalCount(kReaderModeHeuristicResultHistogram, 0);
  histogram_tester_.ExpectTotalCount(kReaderModeHeuristicResultHistogram, 0);
  histogram_tester_.ExpectTotalCount(kReaderModeHeuristicLatencyHistogram, 0);
  std::vector<int64_t> ukm_entries = test_ukm_recorder_.GetMetricsEntryValues(
      IOS_ReaderMode_Heuristic_Result::kEntryName,
      IOS_ReaderMode_Heuristic_Result::kResultName);
  EXPECT_EQ(0u, ukm_entries.size());
}

// Tests that reader mode is not eligible on google search result page.
TEST_F(ReaderModeTabHelperTest, ReaderModeNotEligibleOnGoogleSearch) {
  GURL google_search_url("https://www.google.com/search?q=test");
  SetReaderModeState(web_state(), google_search_url,
                     web_distiller::ReaderModeEligibility::kReaderModeEligible,
                     "");

  LoadWebpage(web_state(), google_search_url);
  WaitForPageLoadDelayAndRunUntilIdle();

  ASSERT_FALSE(reader_mode_tab_helper()->CurrentPageIsEligibleForReaderMode());
}

// Tests that reader mode is not eligible on google home page.
TEST_F(ReaderModeTabHelperTest, ReaderModeNotEligibleOnGoogleHomePage) {
  GURL google_home_page_url("https://www.google.com");
  SetReaderModeState(web_state(), google_home_page_url,
                     web_distiller::ReaderModeEligibility::kReaderModeEligible,
                     "");

  LoadWebpage(web_state(), google_home_page_url);
  WaitForPageLoadDelayAndRunUntilIdle();

  ASSERT_FALSE(reader_mode_tab_helper()->CurrentPageIsEligibleForReaderMode());
}

// Tests that reader mode is not eligible on youtube page.
TEST_F(ReaderModeTabHelperTest, ReaderModeNotEligibleOnYoutube) {
  GURL youtube_url("https://www.youtube.com/watch?v=test");
  SetReaderModeState(web_state(), youtube_url,
                     web_distiller::ReaderModeEligibility::kReaderModeEligible,
                     "");

  LoadWebpage(web_state(), youtube_url);
  WaitForPageLoadDelayAndRunUntilIdle();

  ASSERT_FALSE(reader_mode_tab_helper()->CurrentPageIsEligibleForReaderMode());
}

// Tests that reader mode is not eligible on google workspace page.
TEST_F(ReaderModeTabHelperTest, ReaderModeNotEligibleOnGoogleWorkspace) {
  GURL docs_url("https://docs.google.com/document/d/test");
  SetReaderModeState(web_state(), docs_url,
                     web_distiller::ReaderModeEligibility::kReaderModeEligible,
                     "");

  LoadWebpage(web_state(), docs_url);
  WaitForPageLoadDelayAndRunUntilIdle();

  ASSERT_FALSE(reader_mode_tab_helper()->CurrentPageIsEligibleForReaderMode());
}

// Tests that reader mode is not eligible on chrome URLs.
TEST_F(ReaderModeTabHelperTest, ReaderModeNotEligibleOnChromeURL) {
  GURL chrome_url("chrome://version");
  SetReaderModeState(web_state(), chrome_url,
                     web_distiller::ReaderModeEligibility::kReaderModeEligible,
                     "");

  LoadWebpage(web_state(), chrome_url);
  WaitForPageLoadDelayAndRunUntilIdle();

  ASSERT_FALSE(reader_mode_tab_helper()->CurrentPageIsEligibleForReaderMode());
}

// Tests that reader mode is not eligible on NTP.
TEST_F(ReaderModeTabHelperTest, ReaderModeNotEligibleOnNtp) {
  GURL ntp_url("chrome://newtab");
  SetReaderModeState(web_state(), ntp_url,
                     web_distiller::ReaderModeEligibility::kReaderModeEligible,
                     "");

  LoadWebpage(web_state(), ntp_url);
  WaitForPageLoadDelayAndRunUntilIdle();

  ASSERT_FALSE(reader_mode_tab_helper()->CurrentPageIsDistillable());
}

// Tests that reader mode is not eligible on pages that are not html.
TEST_F(ReaderModeTabHelperTest, ReaderModeNotEligibleOnNonHTML) {
  GURL test_url("https://test.url/");
  SetReaderModeState(web_state(), test_url,
                     web_distiller::ReaderModeEligibility::kReaderModeEligible,
                     "");
  LoadWebpage(web_state(), test_url);
  web_state()->SetContentIsHTML(false);
  WaitForPageLoadDelayAndRunUntilIdle();

  ASSERT_FALSE(reader_mode_tab_helper()->CurrentPageIsDistillable());
}

// Tests that reader mode page eligibility supports same-page navigations.
TEST_F(ReaderModeTabHelperTest, ReaderModeEligibleForSamePageNavigation) {
  GURL test_url("https://test.url/ref");
  SetReaderModeState(web_state(), test_url,
                     web_distiller::ReaderModeEligibility::kReaderModeEligible,
                     "");

  LoadWebpage(web_state(), test_url);
  WaitForPageLoadDelayAndRunUntilIdle();

  // Start same page navigation.
  GURL test_url_with_ref("https://test.url/ref#");
  web::FakeNavigationContext navigation_context;
  navigation_context.SetIsSameDocument(true);
  navigation_context.SetHasCommitted(true);
  web_state()->OnNavigationStarted(&navigation_context);
  web_state()->SetCurrentURL(test_url_with_ref);
  web_state()->OnNavigationFinished(&navigation_context);
  web_state()->LoadSimulatedRequest(test_url_with_ref,
                                    @"<html><body>Content</body></html>");

  ASSERT_TRUE(reader_mode_tab_helper()->CurrentPageIsDistillable());

  // The last committed URL result should be the same as the previous same-page
  // navigation result.
  __block std::optional<bool>
      current_page_supports_reader_mode_completion_result;
  reader_mode_tab_helper()->FetchLastCommittedUrlDistillabilityResult(
      base::BindOnce(^(std::optional<bool> current_page_supports_reader_mode) {
        current_page_supports_reader_mode_completion_result =
            std::move(current_page_supports_reader_mode);
      }));

  ASSERT_TRUE(current_page_supports_reader_mode_completion_result.has_value());
  EXPECT_TRUE(current_page_supports_reader_mode_completion_result.value());
}

// Tests that reader mode page eligibility supports same-page navigations from
// fragment change navigations or pushState/replaceState, which do not result
// in a document change. Regression test for crbug.com/438667588.
TEST_F(ReaderModeTabHelperTest,
       ReaderModeEligibleForFragmentChangeNavigations) {
  GURL test_url("https://test.url/ref-with-page-one");
  SetReaderModeState(web_state(), test_url,
                     web_distiller::ReaderModeEligibility::kReaderModeEligible,
                     "");

  LoadWebpage(web_state(), test_url);
  WaitForPageLoadDelayAndRunUntilIdle();

  // Start same page navigation.
  GURL test_url_with_ref("https://test.url/ref-with-page-two");
  web::FakeNavigationContext navigation_context;
  navigation_context.SetIsSameDocument(true);
  navigation_context.SetHasCommitted(true);
  web_state()->OnNavigationStarted(&navigation_context);
  // Fragment change navigation will not call PageLoaded, set new committed URL.
  web_state()->SetCurrentURL(test_url_with_ref);
  web_state()->OnNavigationFinished(&navigation_context);

  ASSERT_TRUE(reader_mode_tab_helper()->CurrentPageIsDistillable());

  // The last committed URL result should be the same as the previous same-page
  // navigation result.
  __block std::optional<bool>
      current_page_supports_reader_mode_completion_result;
  reader_mode_tab_helper()->FetchLastCommittedUrlDistillabilityResult(
      base::BindOnce(^(std::optional<bool> current_page_supports_reader_mode) {
        current_page_supports_reader_mode_completion_result =
            std::move(current_page_supports_reader_mode);
      }));

  ASSERT_TRUE(current_page_supports_reader_mode_completion_result.has_value());
  EXPECT_TRUE(current_page_supports_reader_mode_completion_result.value());
}

// Tests that
// ReaderModeTabHelper::FetchLastCommittedUrlDistillabilityResult calls
// its completion once the page Reader mode eligibility has been determined.
TEST_F(ReaderModeTabHelperTest, FetchLastCommittedUrlDistillabilityResult) {
  GURL test_url("https://test.url/ref");
  SetReaderModeState(web_state(), test_url,
                     web_distiller::ReaderModeEligibility::kReaderModeEligible,
                     "");

  LoadWebpage(web_state(), test_url);
  __block std::optional<bool>
      current_page_supports_reader_mode_completion_result;
  reader_mode_tab_helper()->FetchLastCommittedUrlDistillabilityResult(
      base::BindOnce(^(std::optional<bool> current_page_supports_reader_mode) {
        current_page_supports_reader_mode_completion_result =
            std::move(current_page_supports_reader_mode);
      }));
  EXPECT_FALSE(current_page_supports_reader_mode_completion_result.has_value());
  WaitForPageLoadDelayAndRunUntilIdle();
  ASSERT_TRUE(current_page_supports_reader_mode_completion_result.has_value());
  EXPECT_TRUE(current_page_supports_reader_mode_completion_result.value());
}

// Tests that ReaderModeTabHelper observers are notified when the Reader mode
// WebState becomes available, and unavailable.
TEST_F(ReaderModeTabHelperTest, NotifiesObserversOfAvailability) {
  MockReaderModeTabHelperObserver mock_observer;
  base::ScopedObservation<ReaderModeTabHelper, ReaderModeTabHelper::Observer>
      observation(&mock_observer);
  observation.Observe(reader_mode_tab_helper());

  // Set a non-empty Web Distiller result.
  GURL test_url("https://test.url/");
  LoadWebpage(web_state(), test_url);
  SetReaderModeState(web_state(), test_url,
                     web_distiller::ReaderModeEligibility::kReaderModeEligible,
                     "Content");

  // Initially, no observer methods should be called.
  WaitForPageLoadDelayAndRunUntilIdle();

  // When ActivateReader() is called and distillation completes,
  // ReaderModeWebStateDidLoadContent should be called.
  EXPECT_CALL(mock_observer,
              ReaderModeWebStateDidLoadContent(reader_mode_tab_helper(), _));
  reader_mode_tab_helper()->ActivateReader(
      ReaderModeAccessPoint::kContextualChip);
  ASSERT_TRUE(WaitForAvailableReaderModeContentInWebState(web_state()));
  testing::Mock::VerifyAndClearExpectations(&mock_observer);

  // When DeactivateReader() is called,
  // ReaderModeWebStateWillBecomeUnavailable should be called.
  EXPECT_CALL(mock_observer,
              ReaderModeWebStateWillBecomeUnavailable(
                  reader_mode_tab_helper(), _,
                  ReaderModeDeactivationReason::kUserDeactivated));
  reader_mode_tab_helper()->DeactivateReader(
      ReaderModeDeactivationReason::kUserDeactivated);
  testing::Mock::VerifyAndClearExpectations(&mock_observer);
}

// Tests that ReaderModeTabHelper observers are notified when the tab helper is
// destroyed.
TEST_F(ReaderModeTabHelperTest, NotifiesObserverOfDestruction) {
  MockReaderModeTabHelperObserver mock_observer;
  reader_mode_tab_helper()->AddObserver(&mock_observer);

  // When the tab helper is destroyed, ReaderModeTabHelperDestroyed should be
  // called.
  EXPECT_CALL(mock_observer,
              ReaderModeTabHelperDestroyed(reader_mode_tab_helper(), _))
      .WillOnce([&mock_observer](ReaderModeTabHelper* tab_helper,
                                 web::WebState* web_state) {
        tab_helper->RemoveObserver(&mock_observer);
      });
  ReaderModeTabHelper::RemoveFromWebState(web_state_.get());
}

// Tests that ReaderModeTabHelper observers are notified when distillation
// fails.
TEST_F(ReaderModeTabHelperTest, NotifiesObserversOfDistillationFailure) {
  MockReaderModeTabHelperObserver mock_observer;
  base::ScopedObservation<ReaderModeTabHelper, ReaderModeTabHelper::Observer>
      observation(&mock_observer);
  observation.Observe(reader_mode_tab_helper());

  // Set an empty Web Distiller result to simulate failure.
  GURL test_url("https://test.url/");
  LoadWebpage(web_state(), test_url);
  SetReaderModeState(web_state(), test_url,
                     web_distiller::ReaderModeEligibility::kReaderModeEligible,
                     "");

  // Initially, no observer methods should be called.
  WaitForPageLoadDelayAndRunUntilIdle();

  // When ActivateReader() is called and distillation fails,
  // ReaderModeDistillationFailed should be called.
  EXPECT_CALL(mock_observer,
              ReaderModeDistillationFailed(reader_mode_tab_helper()));
  reader_mode_tab_helper()->ActivateReader(
      ReaderModeAccessPoint::kContextualChip);
  WaitForPageLoadDelayAndRunUntilIdle();
  testing::Mock::VerifyAndClearExpectations(&mock_observer);

  // Access point metric should still be triggered on distillation failure.
  EXPECT_THAT(histogram_tester_.GetAllSamples(kReaderModeAccessPointHistogram),
              BucketsAre(Bucket(ReaderModeAccessPoint::kContextualChip, 1)));
}

// Tests that ReaderModeTabHelper observers are notified when distillation
// fails.
TEST_F(ReaderModeTabHelperTest, DistillationFailureOnIneligiblePage) {
  MockReaderModeTabHelperObserver mock_observer;
  base::ScopedObservation<ReaderModeTabHelper, ReaderModeTabHelper::Observer>
      observation(&mock_observer);
  observation.Observe(reader_mode_tab_helper());

  // Set an empty Web Distiller result to simulate failure.
  GURL test_url("https://www.google.com");
  LoadWebpage(web_state(), test_url);
  SetReaderModeState(web_state(), test_url,
                     web_distiller::ReaderModeEligibility::kReaderModeEligible,
                     "");

  // Initially, no observer methods should be called.
  WaitForPageLoadDelayAndRunUntilIdle();

  // When ActivateReader() is called and distillation fails,
  // ReaderModeDistillationFailed should be called.
  EXPECT_CALL(mock_observer,
              ReaderModeDistillationFailed(reader_mode_tab_helper()));
  reader_mode_tab_helper()->ActivateReader(
      ReaderModeAccessPoint::kContextualChip);
  WaitForPageLoadDelayAndRunUntilIdle();
  testing::Mock::VerifyAndClearExpectations(&mock_observer);
}

// Tests that the WebViewProxy is updated when reader mode is toggled.
TEST_F(ReaderModeTabHelperTest, WebViewProxyUpdated) {
  WebViewProxyTabHelper::CreateForWebState(web_state());
  WebViewProxyTabHelper* web_view_proxy_tab_helper =
      WebViewProxyTabHelper::FromWebState(web_state());

  id<CRWWebViewProxy> original_proxy =
      web_view_proxy_tab_helper->GetWebViewProxy();

  // Set a non-empty Web Distiller result.
  GURL test_url("https://test.url/");
  LoadWebpage(web_state(), test_url);
  SetReaderModeState(web_state(), test_url,
                     web_distiller::ReaderModeEligibility::kReaderModeEligible,
                     "Content");
  WaitForPageLoadDelayAndRunUntilIdle();

  MockReaderModeTabHelperObserver mock_observer;
  base::ScopedObservation<ReaderModeTabHelper, ReaderModeTabHelper::Observer>
      observation(&mock_observer);
  observation.Observe(reader_mode_tab_helper());

  EXPECT_CALL(mock_observer,
              ReaderModeWebStateDidLoadContent(reader_mode_tab_helper(), _));
  reader_mode_tab_helper()->ActivateReader(
      ReaderModeAccessPoint::kContextualChip);
  ASSERT_TRUE(WaitForAvailableReaderModeContentInWebState(web_state()));
  testing::Mock::VerifyAndClearExpectations(&mock_observer);

  id<CRWWebViewProxy> reader_mode_proxy =
      reader_mode_tab_helper()->GetReaderModeWebState()->GetWebViewProxy();
  EXPECT_EQ(reader_mode_proxy, web_view_proxy_tab_helper->GetWebViewProxy());

  EXPECT_CALL(mock_observer,
              ReaderModeWebStateWillBecomeUnavailable(
                  reader_mode_tab_helper(), _,
                  ReaderModeDeactivationReason::kUserDeactivated));
  reader_mode_tab_helper()->DeactivateReader(
      ReaderModeDeactivationReason::kUserDeactivated);
  EXPECT_EQ(original_proxy, web_view_proxy_tab_helper->GetWebViewProxy());
}

// Tests that ReaderMode WebState has the correct TabHelpers attached for edit
// menu.
TEST_F(ReaderModeTabHelperTest, TestTabHelpers) {
  EditMenuTabHelper::CreateForWebState(web_state());

  // Set a non-empty Web Distiller result.
  GURL test_url("https://test.url/");
  LoadWebpage(web_state(), test_url);
  SetReaderModeState(web_state(), test_url,
                     web_distiller::ReaderModeEligibility::kReaderModeEligible,
                     "Content");

  // Initially, no observer methods should be called.
  WaitForPageLoadDelayAndRunUntilIdle();

  reader_mode_tab_helper()->ActivateReader(
      ReaderModeAccessPoint::kContextualChip);
  ASSERT_TRUE(WaitForAvailableReaderModeContentInWebState(web_state()));
  web::WebState* reader_mode_web_state =
      reader_mode_tab_helper()->GetReaderModeWebState();
  EXPECT_NE(nullptr, reader_mode_web_state);
  EXPECT_NE(nullptr, EditMenuTabHelper::FromWebState(reader_mode_web_state));
  EXPECT_NE(nullptr,
            WebSelectionTabHelper::FromWebState(reader_mode_web_state));
}

// Tests that when eligible content is displayed, the reader mode state is
// recorded correctly.
TEST_F(ReaderModeTabHelperTest, TestEligibleContentIsDisplayed) {
  // Set a non-empty Web Distiller result.
  GURL test_url("https://test.url/");
  LoadWebpage(web_state(), test_url);
  SetReaderModeState(web_state(), test_url,
                     web_distiller::ReaderModeEligibility::kReaderModeEligible,
                     "Content");

  // Initially, no observer methods should be called.
  WaitForPageLoadDelayAndRunUntilIdle();

  // When ActivateReader() is called and distillation completes,
  // ReaderModeWebStateDidBecomeAvailable should be called.
  reader_mode_tab_helper()->ActivateReader(
      ReaderModeAccessPoint::kContextualChip);
  ASSERT_TRUE(WaitForAvailableReaderModeContentInWebState(web_state()));

  // The metrics for the navigation are recorded.
  FlushMetrics();
  EXPECT_THAT(histogram_tester_.GetAllSamples(kReaderModeStateHistogram),
              BucketsAre(Bucket(ReaderModeState::kReaderShown, 1)));
  histogram_tester_.ExpectTotalCount(kReaderModeCustomizationHistogram, 0);
}

// Tests that when Reading Mode is activated multiple times on the same URL
// that the reader mode state is shown the same number of times.
TEST_F(ReaderModeTabHelperTest, TestMultipleActivationsOnURL) {
  GURL test_url("https://test.url");
  LoadWebpage(web_state(), test_url);
  SetReaderModeState(web_state(), test_url,
                     web_distiller::ReaderModeEligibility::kReaderModeEligible,
                     "Content");

  // Initially, no observer methods should be called.
  WaitForPageLoadDelayAndRunUntilIdle();

  // When ActivateReader() is called and distillation completes,
  // ReaderModeWebStateDidBecomeAvailable should be called.
  reader_mode_tab_helper()->ActivateReader(
      ReaderModeAccessPoint::kContextualChip);
  ASSERT_TRUE(WaitForAvailableReaderModeContentInWebState(web_state()));

  reader_mode_tab_helper()->DeactivateReader(
      ReaderModeDeactivationReason::kHostTabDestructionDeactivated);

  // Activate the reader a second time.
  reader_mode_tab_helper()->ActivateReader(
      ReaderModeAccessPoint::kContextualChip);
  ASSERT_TRUE(WaitForAvailableReaderModeContentInWebState(web_state()));

  // The metrics for the navigation are recorded.
  FlushMetrics();
  EXPECT_THAT(histogram_tester_.GetAllSamples(kReaderModeStateHistogram),
              BucketsAre(Bucket(ReaderModeState::kReaderShown, 2)));
}

// Tests that when Reading Mode is activated multiple times on the same fragment
// URL that the reader mode state is shown the same number of times. Regression
// test for crbug.com/454302739.
TEST_F(ReaderModeTabHelperTest, TestMultipleActivationsOnFragmentURL) {
  GURL test_url("https://test.url/page#fragment");
  LoadWebpage(web_state(), test_url);
  SetReaderModeState(web_state(), test_url,
                     web_distiller::ReaderModeEligibility::kReaderModeEligible,
                     "Content");

  // Initially, no observer methods should be called.
  WaitForPageLoadDelayAndRunUntilIdle();

  // When ActivateReader() is called and distillation completes,
  // ReaderModeWebStateDidBecomeAvailable should be called.
  reader_mode_tab_helper()->ActivateReader(
      ReaderModeAccessPoint::kContextualChip);
  ASSERT_TRUE(WaitForAvailableReaderModeContentInWebState(web_state()));

  reader_mode_tab_helper()->DeactivateReader(
      ReaderModeDeactivationReason::kHostTabDestructionDeactivated);

  // Activate the reader a second time.
  reader_mode_tab_helper()->ActivateReader(
      ReaderModeAccessPoint::kContextualChip);
  ASSERT_TRUE(WaitForAvailableReaderModeContentInWebState(web_state()));

  // The metrics for the navigation are recorded.
  FlushMetrics();
  EXPECT_THAT(histogram_tester_.GetAllSamples(kReaderModeStateHistogram),
              BucketsAre(Bucket(ReaderModeState::kReaderShown, 2)));
}

// Tests that distillation that takes longer than the expected timeout will
// abort and deactivate reader.
TEST_F(ReaderModeTabHelperTest, TestDistillationTimeout) {
  // Reset the Reading Mode tab helper with a fake distiller service.
  fake_distiller_service_ =
      std::make_unique<FakeDistillerService>(profile()->GetPrefs());
  ReaderModeTabHelper::RemoveFromWebState(web_state());
  ReaderModeTabHelper::CreateForWebState(web_state(),
                                         fake_distiller_service_.get());

  // Set a non-empty Web Distiller result.
  GURL test_url("https://test.url/");
  LoadWebpage(web_state(), test_url);
  SetReaderModeState(web_state(), test_url,
                     web_distiller::ReaderModeEligibility::kReaderModeEligible,
                     "Content");

  // Move past the custom heuristic page load time.
  WaitForPageLoadDelayAndRunUntilIdle();

  // When ActivateReader() is called and distillation completes,
  // ReaderModeWebStateDidBecomeAvailable should be called.
  reader_mode_tab_helper()->ActivateReader(
      ReaderModeAccessPoint::kContextualChip);

  // Move past the distillation time.
  task_environment()->AdvanceClock(base::Seconds(2));
  task_environment()->RunUntilIdle();

  // The time out is recorded.
  EXPECT_THAT(histogram_tester_.GetAllSamples(kReaderModeStateHistogram),
              BucketsAre(Bucket(ReaderModeState::kDistillationTimedOut, 1)));
  EXPECT_FALSE(reader_mode_tab_helper()->IsActive());
}

// Tests that distillation that completes prior to the timeout is recorded.
TEST_F(ReaderModeTabHelperTest, TestDistillationCompletedAfterTimeout) {
  // Set a non-empty Web Distiller result.
  GURL test_url("https://test.url/");
  LoadWebpage(web_state(), test_url);
  SetReaderModeState(web_state(), test_url,
                     web_distiller::ReaderModeEligibility::kReaderModeEligible,
                     "Content");

  // Move past the custom heuristic page load time.
  WaitForPageLoadDelayAndRunUntilIdle();

  // When ActivateReader() is called and distillation completes,
  // ReaderModeWebStateDidBecomeAvailable should be called.
  reader_mode_tab_helper()->ActivateReader(
      ReaderModeAccessPoint::kContextualChip);
  ASSERT_TRUE(WaitForAvailableReaderModeContentInWebState(web_state()));

  // The completion is recorded.
  EXPECT_THAT(histogram_tester_.GetAllSamples(kReaderModeStateHistogram),
              BucketsAre(Bucket(ReaderModeState::kReaderShown, 1)));
  EXPECT_TRUE(reader_mode_tab_helper()->IsActive());

  // Move past the distillation time.
  task_environment()->AdvanceClock(base::Seconds(2));
  task_environment()->RunUntilIdle();

  // The record should not change.
  EXPECT_THAT(histogram_tester_.GetAllSamples(kReaderModeStateHistogram),
              BucketsAre(Bucket(ReaderModeState::kReaderShown, 1)));
  EXPECT_TRUE(reader_mode_tab_helper()->IsActive());
}

// Tests that reader mode is eligible when the OptimizationGuideService provides
// a hint on an eligible page.
TEST_F(ReaderModeTabHelperTest, EligibilityForEligiblePage) {
  GURL test_url("https://test.url/");
  SetReaderModeState(web_state(), test_url,
                     web_distiller::ReaderModeEligibility::kReaderModeEligible,
                     "",
                     /*mock_opt_guide=*/false);

  // Prepare optimization guide metadata.
  OptimizationGuideService* optimization_guide_service =
      OptimizationGuideServiceFactory::GetForProfile(profile());
  optimization_guide::proto::Any any_metadata;
  optimization_guide::OptimizationMetadata metadata;
  metadata.set_any_metadata(any_metadata);
  optimization_guide_service->AddHintForTesting(
      GURL(test_url), optimization_guide::proto::READER_MODE_ELIGIBLE,
      metadata);

  LoadWebpage(web_state(), test_url);
  WaitForPageLoadDelayAndRunUntilIdle();

  ASSERT_TRUE(reader_mode_tab_helper()->CurrentPageIsDistillable());
  EXPECT_THAT(
      histogram_tester_.GetAllSamples(kReaderModeHeuristicResultHistogram),
      BucketsAre(Bucket(
          web_distiller::ReaderModeEligibility::kReaderModeEligible, 1)));
}

// Tests that reader mode is not eligible when the heuristic is not eligible
// regardless of the OptimizationGuideService hint.
TEST_F(ReaderModeTabHelperTest,
       EligibilityForNotEligiblePage) {
  GURL test_url("https://test.url/");
  SetReaderModeState(web_state(), test_url,
                     web_distiller::ReaderModeEligibility::
                         kReaderModeNotEligibleContentAndLength,
                     "");

  // Prepare optimization guide metadata.
  OptimizationGuideService* optimization_guide_service =
      OptimizationGuideServiceFactory::GetForProfile(profile());
  optimization_guide::proto::Any any_metadata;
  optimization_guide::OptimizationMetadata metadata;
  metadata.set_any_metadata(any_metadata);
  optimization_guide_service->AddHintForTesting(
      GURL(test_url), optimization_guide::proto::READER_MODE_ELIGIBLE,
      metadata);

  LoadWebpage(web_state(), test_url);
  WaitForPageLoadDelayAndRunUntilIdle();

  ASSERT_FALSE(reader_mode_tab_helper()->CurrentPageIsDistillable());
  EXPECT_THAT(
      histogram_tester_.GetAllSamples(kReaderModeHeuristicResultHistogram),
      BucketsAre(Bucket(web_distiller::ReaderModeEligibility::
                            kReaderModeNotEligibleContentAndLength,
                        1)));
}

// Tests that reader mode is not eligible when the OptimizationGuideService hint
// returns ineligibility.
TEST_F(ReaderModeTabHelperTest,
       NotEligibleWithOptimizationGuide) {
  GURL test_url("https://test.url/");
  SetReaderModeState(web_state(), test_url,
                     web_distiller::ReaderModeEligibility::kReaderModeEligible,
                     "",
                     /*mock_opt_guide=*/false);

  // No optimization guide metadata provided.
  LoadWebpage(web_state(), test_url);
  WaitForPageLoadDelayAndRunUntilIdle();

  ASSERT_FALSE(reader_mode_tab_helper()->CurrentPageIsDistillable());
  EXPECT_THAT(
      histogram_tester_.GetAllSamples(kReaderModeHeuristicResultHistogram),
      BucketsAre(Bucket(web_distiller::ReaderModeEligibility::
                            kReaderModeNotEligibleOptimizationGuideIneligible,
                        1)));
}

class ReaderModeTabHelperWithEligibilityTest
    : public ReaderModeTabHelperTest,
      public ::testing::WithParamInterface<
          web_distiller::ReaderModeEligibility> {
 protected:
  web_distiller::ReaderModeEligibility GetEligibility() { return GetParam(); }
};

// Tests that metrics are recorded correctly when the trigger heuristic runs
// on page load and returns a result.
TEST_P(ReaderModeTabHelperWithEligibilityTest, TriggerHeuristicOnPageLoad) {
  histogram_tester_.ExpectTotalCount(kReaderModeHeuristicResultHistogram, 0);
  ASSERT_EQ(0u, GetHeuristicResultEntries().size());

  web_distiller::ReaderModeEligibility eligibility = GetEligibility();
  GURL test_url("https://test.url/");
  SetReaderModeState(web_state(), test_url, eligibility, "");

  LoadWebpage(web_state(), test_url);
  WaitForPageLoadDelayAndRunUntilIdle();

  ASSERT_EQ(
      eligibility == web_distiller::ReaderModeEligibility::kReaderModeEligible,
      reader_mode_tab_helper()->CurrentPageIsDistillable());

  // The metrics for the navigation are recorded.
  FlushMetrics();
  EXPECT_THAT(histogram_tester_.GetAllSamples(kReaderModeStateHistogram),
              BucketsAre(Bucket(ReaderModeState::kHeuristicCompleted, 1)));
  EXPECT_THAT(
      histogram_tester_.GetAllSamples(kReaderModeHeuristicResultHistogram),
      BucketsAre(Bucket(eligibility, 1)));
  EXPECT_THAT(
      histogram_tester_.GetAllSamples(kReaderModeHeuristicLatencyHistogram),
      BucketsAre(Bucket(0, 1)));
  std::vector<int64_t> ukm_entries = test_ukm_recorder_.GetMetricsEntryValues(
      IOS_ReaderMode_Heuristic_Result::kEntryName,
      IOS_ReaderMode_Heuristic_Result::kResultName);
  EXPECT_THAT(ukm_entries, testing::ElementsAre(static_cast<int>(eligibility)));
}

// Tests that histograms related to distillation results are recorded after the
// JavaScript execution.
TEST_P(ReaderModeTabHelperWithEligibilityTest, TriggerDistillationOnActive) {
  GURL test_url("https://test.url/");
  SetReaderModeState(web_state(), test_url, GetParam(), "");

  LoadWebpage(web_state(), test_url);
  WaitForPageLoadDelayAndRunUntilIdle();

  // The user explicitly requests distillation independent of the Reader Mode
  // eligibility.
  reader_mode_tab_helper()->ActivateReader(
      ReaderModeAccessPoint::kContextualChip);
  task_environment()->RunUntilIdle();

  // The metrics for the navigation are recorded.
  FlushMetrics();
  EXPECT_THAT(histogram_tester_.GetAllSamples(kReaderModeStateHistogram),
              BucketsAre(Bucket(ReaderModeState::kDistillationCompleted, 1)));
  EXPECT_THAT(histogram_tester_.GetAllSamples(kReaderModeAccessPointHistogram),
              BucketsAre(Bucket(ReaderModeAccessPoint::kContextualChip, 1)));
  EXPECT_THAT(
      histogram_tester_.GetAllSamples(kReaderModeDistillerLatencyHistogram),
      BucketsAre(Bucket(0, 1)));
  ExpectDistillerLatencyEntriesCount(1u);
  // The metrics for the navigation are recorded.
  std::vector<int64_t> ukm_entries = test_ukm_recorder_.GetMetricsEntryValues(
      IOS_ReaderMode_Distiller_Result::kEntryName,
      IOS_ReaderMode_Distiller_Result::kResultName);
  EXPECT_THAT(ukm_entries,
              testing::ElementsAre(static_cast<int>(
                  ReaderModeDistillerResult::kPageIsNotDistillable)));
}

// Tests that the Reader Mode infobar is added when Reader Mode is activated.
TEST_F(ReaderModeTabHelperTest, AddsInfobarWhenActivated) {
  GURL test_url("https://test.url/");
  LoadWebpage(web_state(), test_url);
  SetReaderModeState(web_state(), test_url,
                     web_distiller::ReaderModeEligibility::kReaderModeEligible,
                     "Content");
  WaitForPageLoadDelayAndRunUntilIdle();

  reader_mode_tab_helper()->ActivateReader(
      ReaderModeAccessPoint::kContextualChip);
  ASSERT_TRUE(WaitForAvailableReaderModeContentInWebState(web_state()));

  infobars::InfoBarManager* infobar_manager =
      InfoBarManagerImpl::FromWebState(web_state());
  ASSERT_EQ(1u, infobar_manager->infobars().size());
  EXPECT_EQ(infobars::InfoBarDelegate::READER_MODE_INFOBAR_DELEGATE_IOS,
            infobar_manager->infobars()[0]->delegate()->GetIdentifier());

  reader_mode_tab_helper()->DeactivateReader(
      ReaderModeDeactivationReason::kUserDeactivated);
  EXPECT_EQ(0u, infobar_manager->infobars().size());
}

// Tests that when Reader Mode cancels a request, the request is forwarded to
// the navigation manager with the correct
// ReferrerPolicyStrictOriginWhenCrossOrigin policy.
TEST_F(ReaderModeTabHelperTest, ReaderModeContentDidCancelRequestForwarding) {
  web_state()->WasShown();
  GURL test_url("https://test.url/");
  LoadWebpage(web_state(), test_url);
  SetReaderModeState(web_state(), test_url,
                     web_distiller::ReaderModeEligibility::kReaderModeEligible,
                     "Content");
  WaitForPageLoadDelayAndRunUntilIdle();

  // Activate Reader Mode.
  reader_mode_tab_helper()->ActivateReader(
      ReaderModeAccessPoint::kContextualChip);
  ASSERT_TRUE(WaitForAvailableReaderModeContentInWebState(web_state()));

  // Ensure the host tab navigation manager has not been called yet.
  web::FakeNavigationManager* navigation_manager =
      static_cast<web::FakeNavigationManager*>(
          web_state()->GetNavigationManager());
  ASSERT_FALSE(navigation_manager->LoadURLWithParamsWasCalled());

  // Simulate a navigation cancellation with a referrer.
  NSMutableURLRequest* request = [NSMutableURLRequest
      requestWithURL:[NSURL URLWithString:@"https://destination.url/"]];
  [request setValue:@"https://referrer.url/" forHTTPHeaderField:@"Referer"];

  web::WebStatePolicyDecider::RequestInfo request_info(
      ui::PageTransition::PAGE_TRANSITION_LINK,
      /*target_frame_is_main=*/true,
      /*target_frame_is_cross_origin=*/true,
      /*target_window_is_cross_origin=*/false,
      /*is_user_initiated=*/true,
      /*user_tapped_recently=*/true);

  reader_mode_tab_helper()->ReaderModeContentDidCancelRequest(nil, request,
                                                              request_info);

  // Verify that the host WebState's navigation manager loaded the request
  // with web::ReferrerPolicyStrictOriginWhenCrossOrigin.
  EXPECT_TRUE(navigation_manager->LoadURLWithParamsWasCalled());
  web::NavigationManager::WebLoadParams load_params =
      navigation_manager->GetLastLoadURLWithParams().value();
  EXPECT_EQ(GURL("https://destination.url/"), load_params.url);
  EXPECT_EQ(GURL("https://referrer.url/"), load_params.referrer.url);
  EXPECT_EQ(web::ReferrerPolicyStrictOriginWhenCrossOrigin,
            load_params.referrer.policy);
}

// Tests that when activating Reader Mode on a translated page, the scroll
// anchor element is prepared before reverting the translation on the source
// page, and the scroll anchor text is hashed after reverting the translation.
TEST_F(ReaderModeTabHelperTest, RevertsTranslationBeforeFindingScrollAnchor) {
  GURL test_url("https://test.url/");
  LoadWebpage(web_state(), test_url);
  SetReaderModeState(web_state(), test_url,
                     web_distiller::ReaderModeEligibility::kReaderModeEligible,
                     "Content");
  task_environment()->FastForwardBy(base::Seconds(1));
  ASSERT_TRUE(reader_mode_tab_helper()->CurrentPageIsEligibleForReaderMode());

  ChromeIOSTranslateClient::CreateForWebState(
      web_state(), InfoBarManagerImpl::FromWebState(web_state()));
  ChromeIOSTranslateClient* translate_client =
      ChromeIOSTranslateClient::FromWebState(web_state());
  translate::LanguageState* language_state =
      translate_client->GetTranslateManager()->GetLanguageState();
  language_state->SetSourceLanguage("fr");
  language_state->SetCurrentLanguage("en");
  ASSERT_TRUE(language_state->IsPageTranslated());

  web::FakeWebFrame* main_frame = static_cast<web::FakeWebFrame*>(
      web_state()
          ->GetWebFramesManager(web::ContentWorld::kIsolatedWorld)
          ->GetMainWebFrame());
  ASSERT_NE(nullptr, main_frame);

  bool prepare_scroll_anchor_called = false;
  bool revert_translation_called = false;
  bool find_scroll_anchor_called = false;
  main_frame->SetJavaScriptFunctionCallback(
      "readerModeScrollAnchor.prepareScrollAnchor",
      base::BindLambdaForTesting([&]() {
        EXPECT_FALSE(revert_translation_called);
        EXPECT_FALSE(find_scroll_anchor_called);
        prepare_scroll_anchor_called = true;
      }));
  main_frame->SetJavaScriptFunctionCallback(
      "translate.revertTranslation", base::BindLambdaForTesting([&]() {
        EXPECT_TRUE(prepare_scroll_anchor_called);
        EXPECT_FALSE(find_scroll_anchor_called);
        revert_translation_called = true;
      }));
  main_frame->SetJavaScriptFunctionCallback(
      "readerModeScrollAnchor.findScrollAnchor",
      base::BindLambdaForTesting([&]() {
        EXPECT_TRUE(prepare_scroll_anchor_called);
        EXPECT_TRUE(revert_translation_called);
        find_scroll_anchor_called = true;
      }));

  reader_mode_tab_helper()->ActivateReader(
      ReaderModeAccessPoint::kContextualChip);
  EXPECT_TRUE(prepare_scroll_anchor_called);
  EXPECT_TRUE(revert_translation_called);
  EXPECT_TRUE(find_scroll_anchor_called);
}

// Tests that when activating Reader Mode, the blur overlay is shown and is not
// prematurely hidden before the blur animation and distillation complete.
TEST_F(ReaderModeTabHelperTest, BlurOverlayShownAndNotHiddenBeforeTimeout) {
  GURL test_url("https://test.url/");
  LoadWebpage(web_state(), test_url);
  SetReaderModeState(web_state(), test_url,
                     web_distiller::ReaderModeEligibility::kReaderModeEligible,
                     "Content");
  task_environment()->FastForwardBy(base::Seconds(1));
  ASSERT_TRUE(reader_mode_tab_helper()->CurrentPageIsEligibleForReaderMode());

  id reader_mode_handler = OCMStrictProtocolMock(@protocol(ReaderModeCommands));
  reader_mode_tab_helper()->SetReaderModeHandler(reader_mode_handler);

  __block ProceduralBlock blur_completion = nil;
  OCMExpect([reader_mode_handler
      showReaderModeBlurOverlay:[OCMArg checkWithBlock:^BOOL(
                                            ProceduralBlock completion) {
        blur_completion = [completion copy];
        return completion != nil;
      }]]);

  reader_mode_tab_helper()->ActivateReader(
      ReaderModeAccessPoint::kContextualChip);
  EXPECT_OCMOCK_VERIFY(reader_mode_handler);
  ASSERT_TRUE(blur_completion);

  // Advance time for the 0.25s blur animation; `hideReaderModeBlurOverlay`
  // must not be called before `kReaderModeDistillationTimeout`.
  task_environment()->FastForwardBy(base::Milliseconds(250));
  blur_completion();
  ASSERT_TRUE(WaitForAvailableReaderModeContentInWebState(web_state()));

  // Once Reader Mode content has loaded, the precautionary blur timeout timer
  // is stopped, so advancing past `kReaderModeDistillationTimeout` does not
  // call `hideReaderModeBlurOverlay`.
  task_environment()->FastForwardBy(kReaderModeDistillationTimeout);

  OCMExpect([reader_mode_handler hideReaderModeBlurOverlay]);
  reader_mode_tab_helper()->DeactivateReader(
      ReaderModeDeactivationReason::kUserDeactivated);
  EXPECT_OCMOCK_VERIFY(reader_mode_handler);
}

// Tests that an uncommitted navigation does not deactivate active Reader Mode.
// TODO(crbug.com/594353467): Flaky UKM source_id DCHECK crash.
TEST_F(ReaderModeTabHelperTest,
       DISABLED_UncommittedNavigationDoesNotDeactivateReader) {
  MockReaderModeTabHelperObserver mock_observer;
  base::ScopedObservation<ReaderModeTabHelper, ReaderModeTabHelper::Observer>
      observation(&mock_observer);
  observation.Observe(reader_mode_tab_helper());

  // Load an eligible page and activate Reading Mode.
  GURL test_url("https://test.url/");
  LoadWebpage(web_state(), test_url);
  SetReaderModeState(web_state(), test_url,
                     web_distiller::ReaderModeEligibility::kReaderModeEligible,
                     "Content");
  WaitForPageLoadDelayAndRunUntilIdle();

  EXPECT_CALL(mock_observer,
              ReaderModeWebStateDidLoadContent(reader_mode_tab_helper(), _));
  reader_mode_tab_helper()->ActivateReader(
      ReaderModeAccessPoint::kContextualChip);
  ASSERT_TRUE(WaitForAvailableReaderModeContentInWebState(web_state()));
  ASSERT_TRUE(reader_mode_tab_helper()->IsActive());
  ASSERT_TRUE(reader_mode_tab_helper()->CurrentPageIsDistillable());
  testing::Mock::VerifyAndClearExpectations(&mock_observer);

  base::HistogramTester histogram_tester;

  // An uncommitted cross-document navigation (e.g. download or 204 response)
  // should leave Reading Mode, distillability, and session metrics intact.
  EXPECT_CALL(mock_observer, ReaderModeWebStateWillBecomeUnavailable(_, _, _))
      .Times(0);
  GURL other_url("https://other.url/");
  web::FakeNavigationContext uncommitted_context;
  uncommitted_context.SetHasCommitted(false);
  uncommitted_context.SetIsSameDocument(false);
  uncommitted_context.SetUrl(other_url);
  web_state()->OnNavigationStarted(&uncommitted_context);
  web_state()->OnNavigationFinished(&uncommitted_context);
  EXPECT_TRUE(reader_mode_tab_helper()->IsActive());
  EXPECT_TRUE(reader_mode_tab_helper()->CurrentPageIsDistillable());
  histogram_tester.ExpectTotalCount(kReaderModeDeactivationReasonHistogram, 0);
  histogram_tester.ExpectTotalCount(kReaderModeTimeSpentHistogram, 0);
  testing::Mock::VerifyAndClearExpectations(&mock_observer);

  // A subsequent committed cross-document navigation should deactivate
  // Reading Mode and flush session metrics.
  EXPECT_CALL(mock_observer,
              ReaderModeWebStateWillBecomeUnavailable(
                  reader_mode_tab_helper(), _,
                  ReaderModeDeactivationReason::kNavigationDeactivated));
  web::FakeNavigationContext committed_context;
  committed_context.SetHasCommitted(true);
  committed_context.SetIsSameDocument(false);
  committed_context.SetUrl(other_url);
  web_state()->OnNavigationStarted(&committed_context);
  web_state()->SetCurrentURL(other_url);
  web_state()->OnNavigationFinished(&committed_context);
  EXPECT_FALSE(reader_mode_tab_helper()->IsActive());
  EXPECT_FALSE(reader_mode_tab_helper()->CurrentPageIsDistillable());
  // Both `ResetDecision` and `DeactivateReader` flush `kNavigationDeactivated`
  // when navigating away from an active Reading Mode page.
  histogram_tester.ExpectUniqueSample(
      kReaderModeDeactivationReasonHistogram,
      ReaderModeDeactivationReason::kNavigationDeactivated, 2);
  histogram_tester.ExpectTotalCount(kReaderModeTimeSpentHistogram, 1);
}

// Tests that navigating to a new page and rapidly re-activating Reader Mode
// ignores stale `LoadData` completions from the previous page's URL, and only
// presents Reader Mode once the new page's content finishes loading.
TEST_F(ReaderModeTabHelperTest,
       IgnoresStaleLoadDataOnRapidCrossPageReactivation) {
  MockReaderModeTabHelperObserver mock_observer;
  base::ScopedObservation<ReaderModeTabHelper, ReaderModeTabHelper::Observer>
      observation(&mock_observer);
  observation.Observe(reader_mode_tab_helper());

  // Activate Reader Mode on Page 1 so the reused Reader Mode WebState holds
  // Page 1's URL.
  const GURL page1_url("https://page1.test/article");
  LoadEligiblePage(page1_url, "Page 1 content");

  EXPECT_CALL(mock_observer,
              ReaderModeWebStateDidLoadContent(reader_mode_tab_helper(), _));
  reader_mode_tab_helper()->ActivateReader(
      ReaderModeAccessPoint::kContextualChip);
  ASSERT_TRUE(WaitForAvailableReaderModeContentInWebState(web_state()));
  web::WebState* reader_mode_web_state =
      reader_mode_tab_helper()->GetReaderModeWebState();
  ASSERT_NE(nullptr, reader_mode_web_state);
  ASSERT_TRUE(reader_mode_web_state->GetLastCommittedURL().EqualsIgnoringRef(
      page1_url));
  ReaderModeContentTabHelper* content_tab_helper =
      ReaderModeContentTabHelper::FromWebState(reader_mode_web_state);
  ASSERT_NE(nullptr, content_tab_helper);
  testing::Mock::VerifyAndClearExpectations(&mock_observer);

  // Navigate to Page 2, which deactivates Page 1's Reader Mode and cancels any
  // in-flight load on the reused WebState.
  EXPECT_CALL(mock_observer,
              ReaderModeWebStateWillBecomeUnavailable(
                  reader_mode_tab_helper(), reader_mode_web_state,
                  ReaderModeDeactivationReason::kNavigationDeactivated));
  const GURL page2_url("https://page2.test/article");
  LoadEligiblePage(page2_url, "Page 2 content");
  ASSERT_FALSE(reader_mode_tab_helper()->IsActive());
  ASSERT_EQ(nullptr, reader_mode_tab_helper()->GetReaderModeWebState());
  testing::Mock::VerifyAndClearExpectations(&mock_observer);

  // Activate Reader Mode on Page 2, pausing before Page 2 distills so the
  // reused Reader Mode WebState still has Page 1's committed URL.
  id reader_mode_handler = OCMStrictProtocolMock(@protocol(ReaderModeCommands));
  reader_mode_tab_helper()->SetReaderModeHandler(reader_mode_handler);
  ProceduralBlock page2_blur_completion =
      ActivateReaderCapturingBlurCompletion(reader_mode_handler);
  ASSERT_TRUE(reader_mode_tab_helper()->IsActive());
  ASSERT_TRUE(reader_mode_web_state->GetLastCommittedURL().EqualsIgnoringRef(
      page1_url));

  // Simulate Page 1's in-flight `LoadData` completing while Page 2 is active
  // (both through `ReaderModeContentTabHelper::PageLoaded` and directly on the
  // delegate). Neither must surface Page 1's content under Page 2's URL.
  EXPECT_CALL(mock_observer, ReaderModeWebStateDidLoadContent(_, _)).Times(0);
  content_tab_helper->PageLoaded(reader_mode_web_state,
                                 web::PageLoadCompletionStatus::SUCCESS);
  reader_mode_tab_helper()->ReaderModeContentDidLoadData(content_tab_helper);
  EXPECT_EQ(nullptr, reader_mode_tab_helper()->GetReaderModeWebState());
  EXPECT_TRUE(reader_mode_tab_helper()->IsActive());
  testing::Mock::VerifyAndClearExpectations(&mock_observer);

  // Completing Page 2's distillation loads Page 2's content and notifies
  // observers.
  EXPECT_CALL(mock_observer,
              ReaderModeWebStateDidLoadContent(reader_mode_tab_helper(),
                                               reader_mode_web_state));
  page2_blur_completion();
  ASSERT_TRUE(WaitForAvailableReaderModeContentInWebState(web_state()));
  EXPECT_EQ(reader_mode_web_state,
            reader_mode_tab_helper()->GetReaderModeWebState());
  EXPECT_TRUE(reader_mode_web_state->GetLastCommittedURL().EqualsIgnoringRef(
      page2_url));
  testing::Mock::VerifyAndClearExpectations(&mock_observer);

  OCMExpect([reader_mode_handler hideReaderModeBlurOverlay]);
  EXPECT_CALL(mock_observer,
              ReaderModeWebStateWillBecomeUnavailable(
                  reader_mode_tab_helper(), reader_mode_web_state,
                  ReaderModeDeactivationReason::kUserDeactivated));
  reader_mode_tab_helper()->DeactivateReader(
      ReaderModeDeactivationReason::kUserDeactivated);
  EXPECT_OCMOCK_VERIFY(reader_mode_handler);
}

// Tests that rapidly deactivating and reactivating Reader Mode on the same URL
// ignores stale `LoadData` callbacks from the previous activation.
TEST_F(ReaderModeTabHelperTest, IgnoresStaleLoadDataOnSameURLReactivation) {
  MockReaderModeTabHelperObserver mock_observer;
  base::ScopedObservation<ReaderModeTabHelper, ReaderModeTabHelper::Observer>
      observation(&mock_observer);
  observation.Observe(reader_mode_tab_helper());

  const GURL page_url("https://test.url/article");
  LoadEligiblePage(page_url);

  EXPECT_CALL(mock_observer,
              ReaderModeWebStateDidLoadContent(reader_mode_tab_helper(), _));
  reader_mode_tab_helper()->ActivateReader(
      ReaderModeAccessPoint::kContextualChip);
  ASSERT_TRUE(WaitForAvailableReaderModeContentInWebState(web_state()));
  web::WebState* reader_mode_web_state =
      reader_mode_tab_helper()->GetReaderModeWebState();
  ASSERT_NE(nullptr, reader_mode_web_state);
  ReaderModeContentTabHelper* content_tab_helper =
      ReaderModeContentTabHelper::FromWebState(reader_mode_web_state);
  ASSERT_NE(nullptr, content_tab_helper);
  testing::Mock::VerifyAndClearExpectations(&mock_observer);

  // Deactivate on the same URL.
  EXPECT_CALL(mock_observer,
              ReaderModeWebStateWillBecomeUnavailable(
                  reader_mode_tab_helper(), reader_mode_web_state,
                  ReaderModeDeactivationReason::kUserDeactivated));
  reader_mode_tab_helper()->DeactivateReader(
      ReaderModeDeactivationReason::kUserDeactivated);
  testing::Mock::VerifyAndClearExpectations(&mock_observer);

  // Reactivate on the same URL, paused before distillation starts.
  id reader_mode_handler = OCMStrictProtocolMock(@protocol(ReaderModeCommands));
  reader_mode_tab_helper()->SetReaderModeHandler(reader_mode_handler);
  ProceduralBlock blur_completion =
      ActivateReaderCapturingBlurCompletion(reader_mode_handler);
  ASSERT_TRUE(reader_mode_tab_helper()->IsActive());
  ASSERT_TRUE(
      reader_mode_web_state->GetLastCommittedURL().EqualsIgnoringRef(page_url));

  // Even though both WebStates have the same URL, a stale load callback from
  // before the new activation started `LoadContent` must be ignored.
  EXPECT_CALL(mock_observer, ReaderModeWebStateDidLoadContent(_, _)).Times(0);
  content_tab_helper->PageLoaded(reader_mode_web_state,
                                 web::PageLoadCompletionStatus::SUCCESS);
  reader_mode_tab_helper()->ReaderModeContentDidLoadData(content_tab_helper);
  EXPECT_EQ(nullptr, reader_mode_tab_helper()->GetReaderModeWebState());
  EXPECT_TRUE(reader_mode_tab_helper()->IsActive());
  testing::Mock::VerifyAndClearExpectations(&mock_observer);

  // Completing the new activation loads the content normally.
  EXPECT_CALL(mock_observer,
              ReaderModeWebStateDidLoadContent(reader_mode_tab_helper(),
                                               reader_mode_web_state));
  blur_completion();
  ASSERT_TRUE(WaitForAvailableReaderModeContentInWebState(web_state()));
  EXPECT_EQ(reader_mode_web_state,
            reader_mode_tab_helper()->GetReaderModeWebState());
  testing::Mock::VerifyAndClearExpectations(&mock_observer);

  OCMExpect([reader_mode_handler hideReaderModeBlurOverlay]);
  EXPECT_CALL(mock_observer,
              ReaderModeWebStateWillBecomeUnavailable(
                  reader_mode_tab_helper(), reader_mode_web_state,
                  ReaderModeDeactivationReason::kUserDeactivated));
  reader_mode_tab_helper()->DeactivateReader(
      ReaderModeDeactivationReason::kUserDeactivated);
  EXPECT_OCMOCK_VERIFY(reader_mode_handler);
}

// Tests that a stale blur overlay completion from a deactivated activation is
// ignored after navigating to a new page and reactivating Reader Mode.
TEST_F(ReaderModeTabHelperTest,
       IgnoresStaleBlurCompletionAfterCrossPageNavigation) {
  MockReaderModeTabHelperObserver mock_observer;
  base::ScopedObservation<ReaderModeTabHelper, ReaderModeTabHelper::Observer>
      observation(&mock_observer);
  observation.Observe(reader_mode_tab_helper());

  const GURL page1_url("https://page1.test/article");
  LoadEligiblePage(page1_url, "Page 1 content");

  id reader_mode_handler = OCMStrictProtocolMock(@protocol(ReaderModeCommands));
  reader_mode_tab_helper()->SetReaderModeHandler(reader_mode_handler);
  ProceduralBlock page1_blur_completion =
      ActivateReaderCapturingBlurCompletion(reader_mode_handler);

  // Navigate to Page 2, which deactivates Page 1 and hides its blur overlay.
  OCMExpect([reader_mode_handler hideReaderModeBlurOverlay]);
  EXPECT_CALL(mock_observer,
              ReaderModeWebStateWillBecomeUnavailable(
                  reader_mode_tab_helper(), _,
                  ReaderModeDeactivationReason::kNavigationDeactivated));
  const GURL page2_url("https://page2.test/article");
  LoadEligiblePage(page2_url, "Page 2 content");
  EXPECT_OCMOCK_VERIFY(reader_mode_handler);
  testing::Mock::VerifyAndClearExpectations(&mock_observer);

  // Activate Reader Mode on Page 2.
  ProceduralBlock page2_blur_completion =
      ActivateReaderCapturingBlurCompletion(reader_mode_handler);

  // Firing Page 1's canceled blur completion must not trigger distillation
  // while Page 2 is waiting on its own blur animation.
  EXPECT_CALL(mock_observer, ReaderModeWebStateDidLoadContent(_, _)).Times(0);
  page1_blur_completion();
  task_environment()->FastForwardBy(base::Milliseconds(100));
  EXPECT_EQ(nullptr, reader_mode_tab_helper()->GetReaderModeWebState());
  EXPECT_TRUE(reader_mode_tab_helper()->IsActive());
  testing::Mock::VerifyAndClearExpectations(&mock_observer);

  // Firing Page 2's blur completion loads Page 2's content normally.
  EXPECT_CALL(mock_observer,
              ReaderModeWebStateDidLoadContent(reader_mode_tab_helper(), _));
  page2_blur_completion();
  ASSERT_TRUE(WaitForAvailableReaderModeContentInWebState(web_state()));
  web::WebState* reader_mode_web_state =
      reader_mode_tab_helper()->GetReaderModeWebState();
  ASSERT_NE(nullptr, reader_mode_web_state);
  EXPECT_TRUE(reader_mode_web_state->GetLastCommittedURL().EqualsIgnoringRef(
      page2_url));
  testing::Mock::VerifyAndClearExpectations(&mock_observer);

  OCMExpect([reader_mode_handler hideReaderModeBlurOverlay]);
  EXPECT_CALL(mock_observer,
              ReaderModeWebStateWillBecomeUnavailable(
                  reader_mode_tab_helper(), reader_mode_web_state,
                  ReaderModeDeactivationReason::kUserDeactivated));
  reader_mode_tab_helper()->DeactivateReader(
      ReaderModeDeactivationReason::kUserDeactivated);
  EXPECT_OCMOCK_VERIFY(reader_mode_handler);
}

// Tests that a content load failure deactivates Reader Mode instead of leaving
// it stuck active.
TEST_F(ReaderModeTabHelperTest, DeactivatesOnContentLoadFailure) {
  ManualDistillerService* distiller = InstallManualDistillerService();
  LoadEligiblePage(GURL("https://test.url/article"));
  web::WebState* reader_mode_web_state =
      PrepareReusedReaderModeWebState(distiller);
  ASSERT_NE(nullptr, reader_mode_web_state);
  ReaderModeContentTabHelper* content_tab_helper =
      ReaderModeContentTabHelper::FromWebState(reader_mode_web_state);
  ASSERT_NE(nullptr, content_tab_helper);

  MockReaderModeTabHelperObserver mock_observer;
  base::ScopedObservation<ReaderModeTabHelper, ReaderModeTabHelper::Observer>
      observation(&mock_observer);
  observation.Observe(reader_mode_tab_helper());

  // Activate and complete distillation so `LoadData` is pending, then simulate
  // a load failure.
  reader_mode_tab_helper()->ActivateReader(
      ReaderModeAccessPoint::kContextualChip);
  distiller->CompleteDistillationWithHtml("<div>Article content</div>");
  ASSERT_TRUE(reader_mode_tab_helper()->IsActive());

  EXPECT_CALL(mock_observer, ReaderModeWebStateDidLoadContent(_, _)).Times(0);
  EXPECT_CALL(mock_observer,
              ReaderModeDistillationFailed(reader_mode_tab_helper()));
  EXPECT_CALL(
      mock_observer,
      ReaderModeWebStateWillBecomeUnavailable(
          reader_mode_tab_helper(), reader_mode_web_state,
          ReaderModeDeactivationReason::kDistillationFailureDeactivated));
  content_tab_helper->PageLoaded(reader_mode_web_state,
                                 web::PageLoadCompletionStatus::FAILURE);
  testing::Mock::VerifyAndClearExpectations(&mock_observer);

  EXPECT_FALSE(reader_mode_tab_helper()->IsActive());
  EXPECT_EQ(nullptr, reader_mode_tab_helper()->GetReaderModeWebState());
  EXPECT_TRUE(reader_mode_tab_helper()->CurrentPageDistillationAlreadyFailed());

  // Simulate that the underlying WebState aborted the failed load, then
  // navigate to a new eligible page and verify Reader Mode is not stuck and can
  // activate and load content cleanly.
  reader_mode_web_state->Stop();
  const GURL next_url("https://test.url/next-article");
  LoadEligiblePage(next_url, "Recovered content");
  EXPECT_FALSE(
      reader_mode_tab_helper()->CurrentPageDistillationAlreadyFailed());

  EXPECT_CALL(mock_observer,
              ReaderModeWebStateDidLoadContent(reader_mode_tab_helper(),
                                               reader_mode_web_state));
  reader_mode_tab_helper()->ActivateReader(
      ReaderModeAccessPoint::kContextualChip);
  distiller->CompleteDistillationWithHtml("<div>Recovered content</div>");
  ASSERT_TRUE(WaitForAvailableReaderModeContentInWebState(web_state()));
  EXPECT_TRUE(reader_mode_tab_helper()->IsActive());
  EXPECT_TRUE(
      reader_mode_web_state->GetLastCommittedURL().EqualsIgnoringRef(next_url));
  testing::Mock::VerifyAndClearExpectations(&mock_observer);

  EXPECT_CALL(mock_observer,
              ReaderModeWebStateWillBecomeUnavailable(
                  reader_mode_tab_helper(), reader_mode_web_state,
                  ReaderModeDeactivationReason::kUserDeactivated));
  reader_mode_tab_helper()->DeactivateReader(
      ReaderModeDeactivationReason::kUserDeactivated);
}

// Tests that if a same-document navigation changes the host URL while Reader
// Mode content is loading, Reader Mode deactivates rather than presenting
// mismatched content or staying stuck active.
TEST_F(ReaderModeTabHelperTest,
       DeactivatesOnSameDocumentURLChangeDuringLoadData) {
  ManualDistillerService* distiller = InstallManualDistillerService();
  LoadEligiblePage(GURL("https://test.url/page-one"), "Page 1 content");
  web::WebState* reader_mode_web_state =
      PrepareReusedReaderModeWebState(distiller);
  ASSERT_NE(nullptr, reader_mode_web_state);
  ReaderModeContentTabHelper* content_tab_helper =
      ReaderModeContentTabHelper::FromWebState(reader_mode_web_state);
  ASSERT_NE(nullptr, content_tab_helper);

  MockReaderModeTabHelperObserver mock_observer;
  base::ScopedObservation<ReaderModeTabHelper, ReaderModeTabHelper::Observer>
      observation(&mock_observer);
  observation.Observe(reader_mode_tab_helper());

  // Enter the pending `LoadData` state for `page-one`.
  reader_mode_tab_helper()->ActivateReader(
      ReaderModeAccessPoint::kContextualChip);
  distiller->CompleteDistillationWithHtml("<div>Page 1 content</div>");
  ASSERT_TRUE(reader_mode_tab_helper()->IsActive());

  // Perform a same-document navigation (e.g. history.pushState) to a different
  // path. `DidFinishNavigation` ignores same-document navigations, so Reader
  // Mode remains active until `PageLoaded` detects the mismatch.
  const GURL page2_url("https://test.url/page-two");
  web::FakeNavigationContext same_doc_context;
  same_doc_context.SetIsSameDocument(true);
  same_doc_context.SetHasCommitted(true);
  same_doc_context.SetUrl(page2_url);
  web_state()->OnNavigationStarted(&same_doc_context);
  web_state()->SetCurrentURL(page2_url);
  web_state()->OnNavigationFinished(&same_doc_context);
  ASSERT_TRUE(reader_mode_tab_helper()->IsActive());

  EXPECT_CALL(mock_observer, ReaderModeWebStateDidLoadContent(_, _)).Times(0);
  EXPECT_CALL(mock_observer,
              ReaderModeWebStateWillBecomeUnavailable(
                  reader_mode_tab_helper(), reader_mode_web_state,
                  ReaderModeDeactivationReason::kNavigationDeactivated));
  content_tab_helper->PageLoaded(reader_mode_web_state,
                                 web::PageLoadCompletionStatus::SUCCESS);
  testing::Mock::VerifyAndClearExpectations(&mock_observer);

  EXPECT_FALSE(reader_mode_tab_helper()->IsActive());
  EXPECT_EQ(nullptr, reader_mode_tab_helper()->GetReaderModeWebState());
}

// Tests that if a same-document navigation changes the host URL while Reader
// Mode distillation is in flight, completing distillation with non-empty HTML
// safely deactivates Reader Mode without use-after-free on the distiller
// viewer.
TEST_F(ReaderModeTabHelperTest,
       DeactivatesOnSameDocumentURLChangeDuringDistillation) {
  ManualDistillerService* distiller = InstallManualDistillerService();
  LoadEligiblePage(GURL("https://test.url/page-one"), "Page 1 content");

  MockReaderModeTabHelperObserver mock_observer;
  base::ScopedObservation<ReaderModeTabHelper, ReaderModeTabHelper::Observer>
      observation(&mock_observer);
  observation.Observe(reader_mode_tab_helper());

  // Activate Reader Mode so distillation is in flight for `page-one`.
  reader_mode_tab_helper()->ActivateReader(
      ReaderModeAccessPoint::kContextualChip);
  ASSERT_TRUE(reader_mode_tab_helper()->IsActive());
  ASSERT_TRUE(distiller->HasPendingCallback());

  // Perform a same-document navigation (e.g. history.pushState) to a different
  // path before distillation finishes.
  const GURL page2_url("https://test.url/page-two");
  web::FakeNavigationContext same_doc_context;
  same_doc_context.SetIsSameDocument(true);
  same_doc_context.SetHasCommitted(true);
  same_doc_context.SetUrl(page2_url);
  web_state()->OnNavigationStarted(&same_doc_context);
  web_state()->SetCurrentURL(page2_url);
  web_state()->OnNavigationFinished(&same_doc_context);
  ASSERT_TRUE(reader_mode_tab_helper()->IsActive());

  // Completing distillation with non-empty HTML detects the URL mismatch and
  // synchronously destroys `distiller_viewer_` during deactivation.
  EXPECT_CALL(mock_observer, ReaderModeWebStateDidLoadContent(_, _)).Times(0);
  EXPECT_CALL(mock_observer,
              ReaderModeWebStateWillBecomeUnavailable(
                  reader_mode_tab_helper(), _,
                  ReaderModeDeactivationReason::kNavigationDeactivated));
  distiller->CompleteDistillationWithHtml("<div>Page 1 content</div>");
  testing::Mock::VerifyAndClearExpectations(&mock_observer);

  EXPECT_FALSE(reader_mode_tab_helper()->IsActive());
  EXPECT_EQ(nullptr, reader_mode_tab_helper()->GetReaderModeWebState());
}

// Tests that deactivating Reader Mode before distillation completes stops the
// distillation timeout timer so no spurious timeout or failure is recorded.
TEST_F(ReaderModeTabHelperTest, DeactivationStopsDistillationTimeoutTimer) {
  fake_distiller_service_ =
      std::make_unique<FakeDistillerService>(profile()->GetPrefs());
  ReaderModeTabHelper::RemoveFromWebState(web_state());
  ReaderModeTabHelper::CreateForWebState(web_state(),
                                         fake_distiller_service_.get());

  MockReaderModeTabHelperObserver mock_observer;
  base::ScopedObservation<ReaderModeTabHelper, ReaderModeTabHelper::Observer>
      observation(&mock_observer);
  observation.Observe(reader_mode_tab_helper());

  LoadEligiblePage(GURL("https://test.url/article"));

  reader_mode_tab_helper()->ActivateReader(
      ReaderModeAccessPoint::kContextualChip);
  ASSERT_TRUE(reader_mode_tab_helper()->IsActive());

  EXPECT_CALL(mock_observer,
              ReaderModeWebStateWillBecomeUnavailable(
                  reader_mode_tab_helper(), _,
                  ReaderModeDeactivationReason::kUserDeactivated));
  reader_mode_tab_helper()->DeactivateReader(
      ReaderModeDeactivationReason::kUserDeactivated);
  testing::Mock::VerifyAndClearExpectations(&mock_observer);

  // Advancing past the distillation timeout must not fire `CancelDistillation`.
  EXPECT_CALL(mock_observer, ReaderModeDistillationFailed(_)).Times(0);
  task_environment()->FastForwardBy(kReaderModeDistillationTimeout +
                                    base::Seconds(1));
  EXPECT_FALSE(reader_mode_tab_helper()->IsActive());
  EXPECT_FALSE(
      reader_mode_tab_helper()->CurrentPageDistillationAlreadyFailed());
  histogram_tester_.ExpectBucketCount(
      kReaderModeStateHistogram, ReaderModeState::kDistillationTimedOut, 0);
}

INSTANTIATE_TEST_SUITE_P(
    All,
    ReaderModeTabHelperWithEligibilityTest,
    ::testing::Values(web_distiller::ReaderModeEligibility::kMalformedResponse,
                      web_distiller::ReaderModeEligibility::kReaderModeEligible,
                      web_distiller::ReaderModeEligibility::
                          kReaderModeNotEligibleContentAndLength),
    ReaderModeTest::TestParametersReaderModeHeuristicResultToString);
