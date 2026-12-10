// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/web/model/web_performance_metrics/web_performance_metrics_java_script_feature.h"

#import <Foundation/Foundation.h>

#import <memory>
#import <string_view>
#import <utility>

#import "base/strings/sys_string_conversions.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/scoped_feature_list.h"
#import "base/time/time.h"
#import "ios/chrome/browser/web/model/web_performance_metrics/features.h"
#import "ios/chrome/browser/web/model/web_performance_metrics/web_performance_metrics_java_script_feature_util.h"
#import "ios/chrome/browser/web/model/web_performance_metrics/web_performance_metrics_tab_helper.h"
#import "ios/web/public/js_messaging/script_message.h"
#import "ios/web/public/js_messaging/script_message_dict_value.h"
#import "ios/web/public/js_messaging/script_message_value.h"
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

  NSDictionary* main_frame_ns_dict = @{
    base::SysUTF8ToNSString(web_performance_metrics::kMetricKey) :
        base::SysUTF8ToNSString(
            web_performance_metrics::kInteractionToNextPaintMetric),
    base::SysUTF8ToNSString(web_performance_metrics::kDurationsKey) :
        @[ @(base::Milliseconds(85).InMillisecondsF()) ],
    base::SysUTF8ToNSString(web_performance_metrics::kInteractionCountKey) :
        @(1.0),
    base::SysUTF8ToNSString(web_performance_metrics::kFrameIdKey) :
        base::SysUTF8ToNSString(web::kMainFakeFrameId),
  };
  web::ScriptMessage main_frame_message(
      web::ScriptMessageValue(main_frame_ns_dict),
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

  NSDictionary* main_frame_ns_dict = @{
    base::SysUTF8ToNSString(web_performance_metrics::kMetricKey) :
        base::SysUTF8ToNSString(
            web_performance_metrics::kInteractionToNextPaintMetric),
    base::SysUTF8ToNSString(web_performance_metrics::kDurationsKey) :
        @[ @(base::Milliseconds(85).InMillisecondsF()) ],
    base::SysUTF8ToNSString(web_performance_metrics::kInteractionCountKey) :
        @(1.0),
    base::SysUTF8ToNSString(web_performance_metrics::kFrameIdKey) :
        base::SysUTF8ToNSString(web::kMainFakeFrameId),
  };
  web::ScriptMessage main_frame_message(
      web::ScriptMessageValue(main_frame_ns_dict),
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
  web::ScriptMessageDictValue main_dict(@{
    base::SysUTF8ToNSString(web_performance_metrics::kDurationsKey) :
        @[ @(base::Milliseconds(110).InMillisecondsF()) ],
    base::SysUTF8ToNSString(web_performance_metrics::kInteractionCountKey) :
        @(1.0),
    base::SysUTF8ToNSString(web_performance_metrics::kFrameIdKey) :
        base::SysUTF8ToNSString(web::kMainFakeFrameId),
  });

  WebPerformanceMetricsJavaScriptFeature::GetInstance()
      ->LogInteractionToNextPaint(&fake_web_state, main_dict,
                                  /*is_main_frame=*/true);

  // 2. Direct call with subframe dictionary.
  web::ScriptMessageDictValue sub_dict(@{
    base::SysUTF8ToNSString(web_performance_metrics::kDurationsKey) :
        @[ @(base::Milliseconds(75).InMillisecondsF()) ],
    base::SysUTF8ToNSString(web_performance_metrics::kInteractionCountKey) :
        @(1.0),
    base::SysUTF8ToNSString(web_performance_metrics::kFrameIdKey) :
        base::SysUTF8ToNSString(web::kChildFakeFrameId),
  });

  WebPerformanceMetricsJavaScriptFeature::GetInstance()
      ->LogInteractionToNextPaint(&fake_web_state, sub_dict,
                                  /*is_main_frame=*/false);

  // 3. Direct call with a missing interaction count (safely ignored). The frame
  // id is distinct so that a regression dropping the early return would
  // register an extra frame entry in the tab helper.
  web::ScriptMessageDictValue missing_count_dict(@{
    base::SysUTF8ToNSString(web_performance_metrics::kDurationsKey) : @[],
    base::SysUTF8ToNSString(web_performance_metrics::kFrameIdKey) :
        @"missing_count_frame_1",
  });
  WebPerformanceMetricsJavaScriptFeature::GetInstance()
      ->LogInteractionToNextPaint(&fake_web_state, missing_count_dict,
                                  /*is_main_frame=*/false);

  // 4. Direct call with an explicit zero interaction count (safely ignored).
  web::ScriptMessageDictValue zero_count_dict(@{
    base::SysUTF8ToNSString(web_performance_metrics::kDurationsKey) : @[],
    base::SysUTF8ToNSString(web_performance_metrics::kInteractionCountKey) :
        @(0.0),
    base::SysUTF8ToNSString(web_performance_metrics::kFrameIdKey) :
        @"zero_count_frame_1",
  });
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

  web::ScriptMessageDictValue main_dict(@{
    base::SysUTF8ToNSString(web_performance_metrics::kDurationsKey) : @[],
    base::SysUTF8ToNSString(web_performance_metrics::kInteractionCountKey) :
        @(5.0),
    base::SysUTF8ToNSString(web_performance_metrics::kFrameIdKey) :
        base::SysUTF8ToNSString(web::kMainFakeFrameId),
  });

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

  web::ScriptMessageDictValue main_dict(@{
    base::SysUTF8ToNSString(web_performance_metrics::kDurationsKey) :
        @[ @(base::Milliseconds(90).InMillisecondsF()) ],
    base::SysUTF8ToNSString(web_performance_metrics::kInteractionCountKey) :
        @(1.0),
    base::SysUTF8ToNSString(web_performance_metrics::kFrameIdKey) :
        base::SysUTF8ToNSString(web::kMainFakeFrameId),
    base::SysUTF8ToNSString(web_performance_metrics::kCachedKey) : @YES,
  });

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

// Tests that `LogInteractionToNextPaint` handles integer and floating-point
// durations while safely ignoring non-numeric entries (including booleans,
// strings, null, and nested containers).
TEST_F(WebPerformanceMetricsJavaScriptFeatureTest,
       LogInteractionToNextPaint_IntegerAndInvalidDurations) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(kIOSWebPerformanceMetricsINP);

  base::HistogramTester histogram_tester;
  web::FakeWebState fake_web_state;
  SetUpWebStateWithTabHelper(fake_web_state);

  web::ScriptMessageDictValue main_dict(@{
    base::SysUTF8ToNSString(web_performance_metrics::kDurationsKey) : @[
      @120,
      @45.0,
      @"invalid",
      @YES,
      [NSNull null],
      @{@"nested" : @999},
      @[ @999 ],
    ],
    base::SysUTF8ToNSString(web_performance_metrics::kInteractionCountKey) : @2,
    base::SysUTF8ToNSString(web_performance_metrics::kFrameIdKey) :
        base::SysUTF8ToNSString(web::kMainFakeFrameId),
  });
  WebPerformanceMetricsJavaScriptFeature::GetInstance()
      ->LogInteractionToNextPaint(&fake_web_state, main_dict,
                                  /*is_main_frame=*/true);

  // Subframe whose durations list contains only non-numeric entries falls back
  // to the sub-threshold duration rather than treating booleans or nested
  // values as numbers.
  web::ScriptMessageDictValue sub_dict(@{
    base::SysUTF8ToNSString(web_performance_metrics::kDurationsKey) : @[
      @"invalid",
      @YES,
      [NSNull null],
      @{@"nested" : @500},
      @[ @500 ],
    ],
    base::SysUTF8ToNSString(web_performance_metrics::kInteractionCountKey) : @1,
    base::SysUTF8ToNSString(web_performance_metrics::kFrameIdKey) :
        base::SysUTF8ToNSString(web::kChildFakeFrameId),
  });
  WebPerformanceMetricsJavaScriptFeature::GetInstance()
      ->LogInteractionToNextPaint(&fake_web_state, sub_dict,
                                  /*is_main_frame=*/false);

  WebPerformanceMetricsTabHelper::FromWebState(&fake_web_state)
      ->FlushInteractionToNextPaintMetrics();

  histogram_tester.ExpectUniqueTimeSample(
      web_performance_metrics::kInteractionToNextPaintMainFrameHistogram,
      base::Milliseconds(120), 1);
  histogram_tester.ExpectUniqueTimeSample(
      web_performance_metrics::kInteractionToNextPaintSubFrameHistogram,
      web_performance_metrics::kSubThresholdInteractionDuration, 1);
  histogram_tester.ExpectUniqueTimeSample(
      web_performance_metrics::kAggregateInteractionToNextPaintHistogram,
      base::Milliseconds(120), 1);
}

// Tests that `ScriptMessageReceived` safely ignores non-dictionary message
// bodies.
TEST_F(WebPerformanceMetricsJavaScriptFeatureTest,
       ScriptMessageReceived_IgnoresNonDictBody) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(kIOSWebPerformanceMetricsINP);

  base::HistogramTester histogram_tester;
  web::FakeWebState fake_web_state;
  SetUpWebStateWithTabHelper(fake_web_state);
  WebPerformanceMetricsTabHelper* tab_helper =
      WebPerformanceMetricsTabHelper::FromWebState(&fake_web_state);

  const GURL kUrl("https://chromium.org");
  const url::Origin kOrigin = url::Origin::Create(kUrl);
  auto send_body = [&](web::ScriptMessageValue body) {
    web::ScriptMessage message(std::move(body),
                               /*is_user_interacting=*/true,
                               /*is_main_frame=*/true,
                               /*request_url=*/kUrl, kOrigin);
    WebPerformanceMetricsJavaScriptFeature::GetInstance()
        ->ScriptMessageReceived(&fake_web_state, message);
  };

  send_body(web::ScriptMessageValue());
  send_body(web::ScriptMessageValue(true));
  send_body(web::ScriptMessageValue(42));
  send_body(web::ScriptMessageValue(std::string_view("not a dict")));
  send_body(web::ScriptMessageValue(@[ @1 ]));

  tab_helper->FlushInteractionToNextPaintMetrics();

  histogram_tester.ExpectTotalCount("IOS.Frame.FirstContentfulPaint.MainFrame",
                                    0);
  histogram_tester.ExpectTotalCount("IOS.Frame.FirstInputDelay.MainFrame2", 0);
  histogram_tester.ExpectTotalCount(
      web_performance_metrics::kInteractionToNextPaintMainFrameHistogram, 0);
}

// Tests that `ScriptMessageReceived` parses a First Contentful Paint message
// and records both relative and aggregate histograms.
TEST_F(WebPerformanceMetricsJavaScriptFeatureTest,
       ScriptMessageReceived_FirstContentfulPaint) {
  base::HistogramTester histogram_tester;
  web::FakeWebState fake_web_state;
  SetUpWebStateWithTabHelper(fake_web_state);
  WebPerformanceMetricsTabHelper* tab_helper =
      WebPerformanceMetricsTabHelper::FromWebState(&fake_web_state);

  NSDictionary* fcp_dict = @{
    base::SysUTF8ToNSString(web_performance_metrics::kMetricKey) :
        base::SysUTF8ToNSString(
            web_performance_metrics::kFirstContentfulPaintMetric),
    base::SysUTF8ToNSString(web_performance_metrics::kValueKey) : @(50.0),
    base::SysUTF8ToNSString(
        web_performance_metrics::kFrameNavigationStartTimeKey) : @(100.0),
  };
  web::ScriptMessage message(web::ScriptMessageValue(fcp_dict),
                             /*is_user_interacting=*/false,
                             /*is_main_frame=*/true,
                             /*request_url=*/GURL("https://chromium.org"),
                             url::Origin::Create(GURL("https://chromium.org")));

  WebPerformanceMetricsJavaScriptFeature::GetInstance()->ScriptMessageReceived(
      &fake_web_state, message);

  histogram_tester.ExpectUniqueTimeSample(
      "IOS.Frame.FirstContentfulPaint.MainFrame", base::Milliseconds(50), 1);
  histogram_tester.ExpectUniqueTimeSample(
      "PageLoad.PaintTiming.NavigationToFirstContentfulPaint",
      base::Milliseconds(50), 1);
  EXPECT_DOUBLE_EQ(tab_helper->GetAggregateAbsoluteFirstContentfulPaint(),
                   150.0);
}

// Tests that `ScriptMessageReceived` parses a First Input Delay message and
// records both relative and aggregate histograms.
TEST_F(WebPerformanceMetricsJavaScriptFeatureTest,
       ScriptMessageReceived_FirstInputDelay) {
  base::HistogramTester histogram_tester;
  web::FakeWebState fake_web_state;
  SetUpWebStateWithTabHelper(fake_web_state);
  WebPerformanceMetricsTabHelper* tab_helper =
      WebPerformanceMetricsTabHelper::FromWebState(&fake_web_state);

  NSDictionary* fid_dict = @{
    base::SysUTF8ToNSString(web_performance_metrics::kMetricKey) :
        base::SysUTF8ToNSString(
            web_performance_metrics::kFirstInputDelayMetric),
    base::SysUTF8ToNSString(web_performance_metrics::kValueKey) : @(25.0),
    base::SysUTF8ToNSString(web_performance_metrics::kCachedKey) : @NO,
  };
  web::ScriptMessage message(web::ScriptMessageValue(fid_dict),
                             /*is_user_interacting=*/true,
                             /*is_main_frame=*/true,
                             /*request_url=*/GURL("https://chromium.org"),
                             url::Origin::Create(GURL("https://chromium.org")));

  WebPerformanceMetricsJavaScriptFeature::GetInstance()->ScriptMessageReceived(
      &fake_web_state, message);

  histogram_tester.ExpectUniqueTimeSample(
      "IOS.Frame.FirstInputDelay.MainFrame2", base::Milliseconds(25), 1);
  histogram_tester.ExpectUniqueTimeSample(
      "PageLoad.InteractiveTiming.FirstInputDelay4", base::Milliseconds(25), 1);
  histogram_tester.ExpectUniqueTimeSample(
      "PageLoad.InteractiveTiming.FirstInputDelay4_iOSFixed",
      base::Milliseconds(25), 1);
  EXPECT_TRUE(tab_helper->GetFirstInputDelayLoggingStatus());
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
