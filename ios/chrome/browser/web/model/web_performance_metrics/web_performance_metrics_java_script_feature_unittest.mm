// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/web/model/web_performance_metrics/web_performance_metrics_java_script_feature.h"

#import <memory>

#import "base/test/metrics/histogram_tester.h"
#import "base/test/scoped_feature_list.h"
#import "base/time/time.h"
#import "base/values.h"
#import "ios/chrome/browser/web/model/web_performance_metrics/features.h"
#import "ios/chrome/browser/web/model/web_performance_metrics/web_performance_metrics_java_script_feature_util.h"
#import "ios/chrome/browser/web/model/web_performance_metrics/web_performance_metrics_tab_helper.h"
#import "ios/web/public/js_messaging/script_message.h"
#import "ios/web/public/test/fakes/fake_navigation_context.h"
#import "ios/web/public/test/fakes/fake_web_frame.h"
#import "ios/web/public/test/fakes/fake_web_frames_manager.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "testing/gmock/include/gmock/gmock.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "url/gurl.h"
#import "url/origin.h"

namespace {

// Creates `WebPerformanceMetricsTabHelper` for `web_state` with a main frame
// and a child frame.
void SetUpWebStateWithTabHelper(web::FakeWebState& web_state) {
  // FakeWebFramesManager is needed for the observer.
  auto web_frames_manager = std::make_unique<web::FakeWebFramesManager>();
  web_frames_manager->AddWebFrame(web::FakeWebFrame::CreateMainWebFrame());
  web_frames_manager->AddWebFrame(web::FakeWebFrame::CreateChildWebFrame());
  web_state.SetWebFramesManager(
      WebPerformanceMetricsJavaScriptFeature::GetInstance()
          ->GetSupportedContentWorld(),
      std::move(web_frames_manager));
  WebPerformanceMetricsTabHelper::CreateForWebState(&web_state);
}

// Simulates a committed cross-document navigation in `web_state`.
void CommitCrossDocumentNavigation(web::FakeWebState& web_state) {
  web::FakeNavigationContext navigation_context;
  navigation_context.SetHasCommitted(true);
  web_state.OnNavigationStarted(&navigation_context);
  web_state.OnNavigationFinished(&navigation_context);
}

}  // namespace

using WebPerformanceMetricsJavaScriptFeatureTest = PlatformTest;

// Tests that ScriptMessageReceived parses an INP message and updates
// the metric.
TEST_F(WebPerformanceMetricsJavaScriptFeatureTest,
       ScriptMessageReceived_InteractionToNextPaint) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(kIOSWebPerformanceMetricsINP);

  base::HistogramTester histogram_tester;
  web::FakeWebState fake_web_state;
  SetUpWebStateWithTabHelper(fake_web_state);
  WebPerformanceMetricsTabHelper* tab_helper =
      WebPerformanceMetricsTabHelper::FromWebState(&fake_web_state);

  base::DictValue main_frame_dict;
  main_frame_dict.Set(web_performance_metrics::kMetricKey,
                      web_performance_metrics::kInteractionToNextPaintMetric);
  base::ListValue main_durations;
  main_durations.Append(base::Milliseconds(85).InMillisecondsF());
  main_frame_dict.Set(web_performance_metrics::kDurationsKey,
                      std::move(main_durations));
  main_frame_dict.Set(web_performance_metrics::kInteractionCountKey, 1.0);
  main_frame_dict.Set(web_performance_metrics::kFrameIdKey,
                      web::kMainFakeFrameId);
  web::ScriptMessage main_frame_message(
      std::make_unique<base::Value>(std::move(main_frame_dict)),
      /*is_user_interacting=*/true, /*is_main_frame=*/true,
      /*request_url=*/GURL("https://chromium.org"),
      url::Origin::Create(GURL("https://chromium.org")));

  WebPerformanceMetricsJavaScriptFeature::GetInstance()->ScriptMessageReceived(
      &fake_web_state, main_frame_message);

  // Directly flush the tab helper to verify that the message was recorded.
  tab_helper->FlushInteractionToNextPaintMetrics();

  histogram_tester.ExpectUniqueTimeSample(
      web_performance_metrics::kInteractionToNextPaintMainFrameHistogram,
      base::Milliseconds(85), 1);
  histogram_tester.ExpectUniqueTimeSample(
      web_performance_metrics::kAggregateInteractionToNextPaintHistogram,
      base::Milliseconds(85), 1);
}

// Tests that ScriptMessageReceived ignores INP messages when the killswitch is
// disabled.
TEST_F(WebPerformanceMetricsJavaScriptFeatureTest,
       ScriptMessageReceived_InteractionToNextPaint_FeatureDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(kIOSWebPerformanceMetricsINP);

  base::HistogramTester histogram_tester;
  web::FakeWebState fake_web_state;
  SetUpWebStateWithTabHelper(fake_web_state);
  WebPerformanceMetricsTabHelper* tab_helper =
      WebPerformanceMetricsTabHelper::FromWebState(&fake_web_state);

  base::DictValue main_frame_dict;
  main_frame_dict.Set(web_performance_metrics::kMetricKey,
                      web_performance_metrics::kInteractionToNextPaintMetric);
  base::ListValue main_durations;
  main_durations.Append(base::Milliseconds(85).InMillisecondsF());
  main_frame_dict.Set(web_performance_metrics::kDurationsKey,
                      std::move(main_durations));
  main_frame_dict.Set(web_performance_metrics::kInteractionCountKey, 1.0);
  main_frame_dict.Set(web_performance_metrics::kFrameIdKey,
                      web::kMainFakeFrameId);
  web::ScriptMessage main_frame_message(
      std::make_unique<base::Value>(std::move(main_frame_dict)),
      /*is_user_interacting=*/true, /*is_main_frame=*/true,
      /*request_url=*/GURL("https://chromium.org"),
      url::Origin::Create(GURL("https://chromium.org")));

  WebPerformanceMetricsJavaScriptFeature::GetInstance()->ScriptMessageReceived(
      &fake_web_state, main_frame_message);

  tab_helper->FlushInteractionToNextPaintMetrics();

  histogram_tester.ExpectTotalCount(
      web_performance_metrics::kInteractionToNextPaintMainFrameHistogram, 0);
  histogram_tester.ExpectTotalCount(
      web_performance_metrics::kInteractionToNextPaintSubFrameHistogram, 0);
  histogram_tester.ExpectTotalCount(
      web_performance_metrics::kAggregateInteractionToNextPaintHistogram, 0);
}

// Tests that LogInteractionToNextPaint parses dictionary payloads and records
// interaction timing data for both main frame and subframes, while ignoring
// payloads that report no interactions.
TEST_F(WebPerformanceMetricsJavaScriptFeatureTest, LogInteractionToNextPaint) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(kIOSWebPerformanceMetricsINP);

  base::HistogramTester histogram_tester;
  web::FakeWebState fake_web_state;
  SetUpWebStateWithTabHelper(fake_web_state);

  // 1. Direct call with main frame dictionary.
  base::DictValue main_dict;
  base::ListValue main_durations;
  main_durations.Append(base::Milliseconds(110).InMillisecondsF());
  main_dict.Set(web_performance_metrics::kDurationsKey,
                std::move(main_durations));
  main_dict.Set(web_performance_metrics::kInteractionCountKey, 1.0);
  main_dict.Set(web_performance_metrics::kFrameIdKey, web::kMainFakeFrameId);

  WebPerformanceMetricsJavaScriptFeature::GetInstance()
      ->LogInteractionToNextPaint(&fake_web_state, main_dict,
                                  /*is_main_frame=*/true);

  // 2. Direct call with subframe dictionary.
  base::DictValue sub_dict;
  base::ListValue sub_durations;
  sub_durations.Append(base::Milliseconds(75).InMillisecondsF());
  sub_dict.Set(web_performance_metrics::kDurationsKey,
               std::move(sub_durations));
  sub_dict.Set(web_performance_metrics::kInteractionCountKey, 1.0);
  sub_dict.Set(web_performance_metrics::kFrameIdKey, web::kChildFakeFrameId);

  WebPerformanceMetricsJavaScriptFeature::GetInstance()
      ->LogInteractionToNextPaint(&fake_web_state, sub_dict,
                                  /*is_main_frame=*/false);

  // 3. Direct call with a missing interaction count (safely ignored). The frame
  // id is distinct so that a regression dropping the early return would
  // register an extra frame entry in the tab helper.
  base::DictValue missing_count_dict;
  missing_count_dict.Set(web_performance_metrics::kDurationsKey,
                         base::ListValue());
  missing_count_dict.Set(web_performance_metrics::kFrameIdKey,
                         "missing_count_frame_1");
  WebPerformanceMetricsJavaScriptFeature::GetInstance()
      ->LogInteractionToNextPaint(&fake_web_state, missing_count_dict,
                                  /*is_main_frame=*/false);

  // 4. Direct call with an explicit zero interaction count (safely ignored).
  base::DictValue zero_count_dict;
  zero_count_dict.Set(web_performance_metrics::kDurationsKey,
                      base::ListValue());
  zero_count_dict.Set(web_performance_metrics::kInteractionCountKey, 0.0);
  zero_count_dict.Set(web_performance_metrics::kFrameIdKey,
                      "zero_count_frame_1");
  WebPerformanceMetricsJavaScriptFeature::GetInstance()
      ->LogInteractionToNextPaint(&fake_web_state, zero_count_dict,
                                  /*is_main_frame=*/false);

  // Trigger the flush by committing two navigations: the page that is left is
  // only logged at the next committed navigation, because its last message can
  // arrive after the first commit.
  CommitCrossDocumentNavigation(fake_web_state);
  CommitCrossDocumentNavigation(fake_web_state);

  histogram_tester.ExpectUniqueTimeSample(
      web_performance_metrics::kInteractionToNextPaintMainFrameHistogram,
      base::Milliseconds(110), 1);
  histogram_tester.ExpectUniqueTimeSample(
      web_performance_metrics::kInteractionToNextPaintSubFrameHistogram,
      base::Milliseconds(75), 1);
  histogram_tester.ExpectUniqueTimeSample(
      web_performance_metrics::kAggregateInteractionToNextPaintHistogram,
      base::Milliseconds(110), 1);
}

// Tests that LogInteractionToNextPaint records the synthesized sub-threshold
// duration when every interaction completed below WebKit's 16ms Event Timing
// threshold, leaving the reported durations empty.
TEST_F(WebPerformanceMetricsJavaScriptFeatureTest,
       LogInteractionToNextPaintSubThreshold) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(kIOSWebPerformanceMetricsINP);

  base::HistogramTester histogram_tester;
  web::FakeWebState fake_web_state;
  SetUpWebStateWithTabHelper(fake_web_state);

  base::DictValue main_dict;
  main_dict.Set(web_performance_metrics::kDurationsKey, base::ListValue());
  main_dict.Set(web_performance_metrics::kInteractionCountKey, 5.0);
  main_dict.Set(web_performance_metrics::kFrameIdKey, web::kMainFakeFrameId);

  WebPerformanceMetricsJavaScriptFeature::GetInstance()
      ->LogInteractionToNextPaint(&fake_web_state, main_dict,
                                  /*is_main_frame=*/true);

  // Trigger the flush by committing two navigations: the page that is left is
  // only logged at the next committed navigation, because its last message can
  // arrive after the first commit.
  CommitCrossDocumentNavigation(fake_web_state);
  CommitCrossDocumentNavigation(fake_web_state);

  histogram_tester.ExpectUniqueTimeSample(
      web_performance_metrics::kInteractionToNextPaintMainFrameHistogram,
      web_performance_metrics::kSubThresholdInteractionDuration, 1);
  histogram_tester.ExpectUniqueTimeSample(
      web_performance_metrics::kAggregateInteractionToNextPaintHistogram,
      web_performance_metrics::kSubThresholdInteractionDuration, 1);
}

// Tests that `LogInteractionToNextPaint` records INP under the
// AfterBackForwardCacheRestore histograms when the payload is marked as cached.
TEST_F(WebPerformanceMetricsJavaScriptFeatureTest,
       LogInteractionToNextPaint_AfterBackForwardCacheRestore) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(kIOSWebPerformanceMetricsINP);

  base::HistogramTester histogram_tester;
  web::FakeWebState fake_web_state;
  SetUpWebStateWithTabHelper(fake_web_state);

  base::DictValue main_dict;
  base::ListValue durations;
  durations.Append(base::Milliseconds(90).InMillisecondsF());
  main_dict.Set(web_performance_metrics::kDurationsKey, std::move(durations));
  main_dict.Set(web_performance_metrics::kInteractionCountKey, 1.0);
  main_dict.Set(web_performance_metrics::kFrameIdKey, web::kMainFakeFrameId);
  main_dict.Set(web_performance_metrics::kCachedKey, true);

  WebPerformanceMetricsJavaScriptFeature::GetInstance()
      ->LogInteractionToNextPaint(&fake_web_state, main_dict,
                                  /*is_main_frame=*/true);
  WebPerformanceMetricsTabHelper::FromWebState(&fake_web_state)
      ->FlushInteractionToNextPaintMetrics();

  histogram_tester.ExpectUniqueTimeSample(
      web_performance_metrics::
          kInteractionToNextPaintMainFrameAfterBackForwardCacheRestoreHistogram,
      base::Milliseconds(90), 1);
  histogram_tester.ExpectTotalCount(
      web_performance_metrics::kInteractionToNextPaintMainFrameHistogram, 0);
}

class MockObserver : public WebPerformanceMetricsTabHelper::Observer {
 public:
  MOCK_METHOD(void,
              OnFirstContentfulPaint,
              (WebPerformanceMetricsTabHelper * tab_helper,
               double absolute_first_contentful_paint),
              (override));
};

// Test that observers registered with WebPerformanceMetricsTabHelper receive
// notifications when the aggregate First Contentful Paint is updated.
TEST_F(WebPerformanceMetricsJavaScriptFeatureTest, TabHelperObserver) {
  auto web_state = std::make_unique<web::FakeWebState>();
  SetUpWebStateWithTabHelper(*web_state);
  WebPerformanceMetricsTabHelper* tab_helper =
      WebPerformanceMetricsTabHelper::FromWebState(web_state.get());
  ASSERT_THAT(tab_helper, testing::NotNull());

  MockObserver observer;
  tab_helper->AddObserver(&observer);

  EXPECT_CALL(observer, OnFirstContentfulPaint(tab_helper, 200.0));
  tab_helper->SetAggregateAbsoluteFirstContentfulPaint(200.0);

  WebPerformanceMetricsJavaScriptFeature* feature =
      WebPerformanceMetricsJavaScriptFeature::GetInstance();
  EXPECT_CALL(observer, OnFirstContentfulPaint(tab_helper, 150.0)).Times(1);
  feature->LogAggregateFirstContentfulPaint(web_state.get(), 100.0, 50.0, true);

  tab_helper->RemoveObserver(&observer);
}

// Test that LogAggregateFirstContentfulPaint updates the stored aggregate
// FCP time when a main frame reports an earlier absolute paint time.
TEST_F(WebPerformanceMetricsJavaScriptFeatureTest,
       LogAggregateFirstContentfulPaintUpdatesAggregate) {
  auto web_state = std::make_unique<web::FakeWebState>();
  SetUpWebStateWithTabHelper(*web_state);
  WebPerformanceMetricsTabHelper* tab_helper =
      WebPerformanceMetricsTabHelper::FromWebState(web_state.get());
  ASSERT_THAT(tab_helper, testing::NotNull());

  // Set initial aggregate
  tab_helper->SetAggregateAbsoluteFirstContentfulPaint(200.0);

  WebPerformanceMetricsJavaScriptFeature* feature =
      WebPerformanceMetricsJavaScriptFeature::GetInstance();

  // Main frame reports FCP earlier than current aggregate (150 < 200)
  // navigation_start = 100, relative_fcp = 50 -> absolute_fcp = 150
  feature->LogAggregateFirstContentfulPaint(web_state.get(), 100.0, 50.0, true);

  EXPECT_DOUBLE_EQ(tab_helper->GetAggregateAbsoluteFirstContentfulPaint(),
                   150.0);

  // Main frame reports FCP later than current aggregate (180 > 150)
  // navigation_start = 100, relative_fcp = 80 -> absolute_fcp = 180
  feature->LogAggregateFirstContentfulPaint(web_state.get(), 100.0, 80.0, true);

  // Should NOT be updated because 180 > 150
  EXPECT_DOUBLE_EQ(tab_helper->GetAggregateAbsoluteFirstContentfulPaint(),
                   150.0);
}
