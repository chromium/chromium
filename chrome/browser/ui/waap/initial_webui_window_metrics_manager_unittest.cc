// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/waap/initial_webui_window_metrics_manager.h"

#include <optional>
#include <utility>

#include "base/strings/strcat.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "chrome/browser/ui/browser_init_state.h"
#include "chrome/browser/ui/browser_window/public/create_browser_window.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/waap/waap_utils.h"
#include "chrome/test/base/testing_profile.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features.h"
#include "ui/base/mojom/window_show_state.mojom.h"
#include "ui/base/test/mock_base_window.h"
#include "ui/base/unowned_user_data/unowned_user_data_host.h"

namespace {

constexpr base::TimeDelta kTestLatency = base::Milliseconds(100);

constexpr char kSurfaceSyncResultHistogram[] =
    "InitialWebUI.ReloadButton.SurfaceSync.Result";
constexpr char kSurfaceSyncTimeToPaintAfterBrowserPresentationHistogram[] =
    "InitialWebUI.ReloadButton.SurfaceSync.TimeToPaintAfterBrowserPresentation";
constexpr char kPaintedAtBrowserFirstPaintHistogram[] =
    "InitialWebUI.ReloadButton.PaintedAtBrowserFirstPaint";
constexpr char kPaintedWithin10SecondsHistogram[] =
    "InitialWebUI.ReloadButton.PaintedWithin10SecondsAfterBrowserPaint";
constexpr char kBrowserPaintToReloadButtonPaintHistogram[] =
    "InitialWebUI.ReloadButton.BrowserPaintToReloadButtonPaint";
constexpr char kBrowserWindowClosedBeforePaintHistogram[] =
    "InitialWebUI.ReloadButton.BrowserWindowClosedBeforePaint";

}  // namespace

class InitialWebUIWindowMetricsManagerTest : public testing::Test {
 protected:
  void SetUp() override {
    InitialWebUIWindowMetricsManager::ResetForTesting();
    EXPECT_CALL(browser_window_, GetProfile())
        .WillRepeatedly(testing::Return(&profile_));
    EXPECT_CALL(browser_window_, GetUnownedUserDataHost())
        .WillRepeatedly(testing::ReturnRef(unowned_user_data_host_));
  }

  void TearDown() override {
    InitialWebUIWindowMetricsManager::ResetForTesting();
  }

  // Verifies that surface sync metrics are emitted with `expected_result` and
  // optional `expected_time_to_paint` (or zero samples if nullopt).
  void VerifySurfaceSyncMetrics(
      const base::HistogramTester& tester,
      waap::InitialWebUISurfaceSyncResult expected_result,
      std::optional<base::TimeDelta> expected_time_to_paint = std::nullopt) {
    tester.ExpectUniqueSample(kSurfaceSyncResultHistogram, expected_result, 1);
    if (expected_time_to_paint.has_value()) {
      tester.ExpectUniqueTimeSample(
          kSurfaceSyncTimeToPaintAfterBrowserPresentationHistogram,
          *expected_time_to_paint, 1);
    } else {
      tester.ExpectTotalCount(
          kSurfaceSyncTimeToPaintAfterBrowserPresentationHistogram, 0);
    }
  }

  // Verifies that zero surface sync metrics were emitted.
  void ExpectNoSurfaceSyncMetrics(const base::HistogramTester& tester) {
    tester.ExpectTotalCount(kSurfaceSyncResultHistogram, 0);
    tester.ExpectTotalCount(
        kSurfaceSyncTimeToPaintAfterBrowserPresentationHistogram, 0);
  }

  content::BrowserTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  TestingProfile profile_;
  MockBrowserWindowInterface browser_window_;
  ui::UnownedUserDataHost unowned_user_data_host_;
};

TEST_F(InitialWebUIWindowMetricsManagerTest,
       OnBrowserWindowFirstPresentationForNewWindow) {
  const base::TimeTicks start_time = base::TimeTicks::Now();
  InitialWebUIWindowMetricsManager manager(&browser_window_);
  manager.SetWindowCreationInfo(waap::NewWindowCreationSource::kNewEmptyWindow,
                                start_time);
  base::HistogramTester tester;
  tester.ExpectUniqueTimeSample(
      "InitialWebUI.NewWindow.AllSources.WithoutExistingWindow.BrowserWindow."
      "FirstPaint.FromConstructor3",
      kTestLatency, 0);
  tester.ExpectUniqueTimeSample(
      "InitialWebUI.NewWindow.NewEmptyWindow.WithoutExistingWindow."
      "BrowserWindow.FirstPaint.FromConstructor3",
      kTestLatency, 0);

  manager.SkipStartupForTesting();

  base::TimeTicks timestamp = start_time + kTestLatency;
  manager.OnBrowserWindowFirstPresentation(timestamp);

  tester.ExpectUniqueTimeSample(
      "InitialWebUI.NewWindow.AllSources.WithoutExistingWindow.BrowserWindow."
      "FirstPaint.FromConstructor3",
      kTestLatency, 1);
  tester.ExpectUniqueTimeSample(
      "InitialWebUI.NewWindow.NewEmptyWindow.WithoutExistingWindow."
      "BrowserWindow.FirstPaint.FromConstructor3",
      kTestLatency, 1);
  tester.ExpectTotalCount(
      "InitialWebUI.NewWindow.AllSources.WithoutExistingWindow.BrowserWindow."
      "FirstPaint.FromTrigger3",
      0);
}

TEST_F(InitialWebUIWindowMetricsManagerTest,
       OnBrowserWindowFirstPresentationForNewWindowWithTrigger) {
  constexpr base::TimeDelta kTriggerLead = base::Milliseconds(25);
  const base::TimeTicks start_time = base::TimeTicks::Now() + kTriggerLead;
  InitialWebUIWindowMetricsManager manager(&browser_window_);
  manager.SetWindowCreationInfo(waap::NewWindowCreationSource::kNewEmptyWindow,
                                start_time, start_time - kTriggerLead);
  manager.SkipStartupForTesting();

  base::HistogramTester tester;
  manager.OnBrowserWindowFirstPresentation(start_time + kTestLatency);

  tester.ExpectUniqueTimeSample(
      "InitialWebUI.NewWindow.AllSources.WithoutExistingWindow.BrowserWindow."
      "FirstPaint.FromConstructor3",
      kTestLatency, 1);
  tester.ExpectUniqueTimeSample(
      "InitialWebUI.NewWindow.AllSources.WithoutExistingWindow.BrowserWindow."
      "FirstPaint.FromTrigger3",
      kTestLatency + kTriggerLead, 1);
  tester.ExpectUniqueTimeSample(
      "InitialWebUI.NewWindow.NewEmptyWindow.WithoutExistingWindow."
      "BrowserWindow.FirstPaint.FromTrigger3",
      kTestLatency + kTriggerLead, 1);
}

TEST_F(InitialWebUIWindowMetricsManagerTest, RecordsFirstPaintGapDelta) {
  const base::TimeTicks start_time = base::TimeTicks::Now();
  InitialWebUIWindowMetricsManager manager(&browser_window_);
  manager.SetWindowCreationInfo(waap::NewWindowCreationSource::kNewEmptyWindow,
                                start_time);
  manager.SkipStartupForTesting();

  base::HistogramTester tester;

  // Simulate presenting native window.
  base::TimeTicks browser_window_time = start_time + kTestLatency;
  manager.OnBrowserWindowFirstPresentation(browser_window_time);

  // Still no metric because WebUI hasn't painted.
  tester.ExpectTotalCount(
      "InitialWebUI.NewWindow.AllSources.BrowserWindowToReloadButton."
      "FirstPaintGap3",
      0);

  // Simulate paint of WebUI reload button.
  base::TimeDelta webui_delay = base::Milliseconds(50);
  base::TimeTicks reload_button_time = browser_window_time + webui_delay;
  manager.OnReloadButtonFirstPaint(reload_button_time, /*is_startup=*/false);

  // Now the gap metric should be emitted with the correct delta
  tester.ExpectUniqueTimeSample(
      "InitialWebUI.NewWindow.AllSources.WithoutExistingWindow."
      "BrowserWindowToReloadButton.FirstPaintGap3",
      webui_delay, 1);
  tester.ExpectUniqueTimeSample(
      "InitialWebUI.NewWindow.NewEmptyWindow.WithoutExistingWindow."
      "BrowserWindowToReloadButton.FirstPaintGap3",
      webui_delay, 1);
}

TEST_F(InitialWebUIWindowMetricsManagerTest, RecordsShowRequestedToFirstPaint) {
  const base::TimeTicks start_time = base::TimeTicks::Now();
  InitialWebUIWindowMetricsManager manager(&browser_window_);
  manager.SetWindowCreationInfo(waap::NewWindowCreationSource::kNewEmptyWindow,
                                start_time);
  manager.SkipStartupForTesting();

  base::HistogramTester tester;

  // Simulate show request.
  base::TimeDelta show_request_delay = base::Milliseconds(30);
  base::TimeTicks show_request_time = start_time + show_request_delay;
  manager.OnBrowserWindowShowRequested(show_request_time);

  // Still no metric because first presentation hasn't happened.
  tester.ExpectTotalCount(
      "InitialWebUI.NewWindow.AllSources.WithoutExistingWindow.BrowserWindow."
      "ShowRequestedToFirstPaint3",
      0);

  // Simulate presenting native window.
  base::TimeDelta total_delay = base::Milliseconds(100);
  base::TimeTicks browser_window_time = start_time + total_delay;
  manager.OnBrowserWindowFirstPresentation(browser_window_time);

  // ShowRequestedToFirstPaint should be the time between show request and
  // presentation.
  base::TimeDelta expected_delta = total_delay - show_request_delay;

  tester.ExpectUniqueTimeSample(
      "InitialWebUI.NewWindow.AllSources.WithoutExistingWindow.BrowserWindow."
      "ShowRequestedToFirstPaint3",
      expected_delta, 1);
  tester.ExpectUniqueTimeSample(
      "InitialWebUI.NewWindow.NewEmptyWindow.WithoutExistingWindow."
      "BrowserWindow."
      "ShowRequestedToFirstPaint3",
      expected_delta, 1);
}

TEST_F(InitialWebUIWindowMetricsManagerTest,
       ShowRequestedToFirstPaintIsIdempotent) {
  const base::TimeTicks start_time = base::TimeTicks::Now();
  InitialWebUIWindowMetricsManager manager(&browser_window_);
  manager.SetWindowCreationInfo(waap::NewWindowCreationSource::kNewEmptyWindow,
                                start_time);
  manager.SkipStartupForTesting();

  base::HistogramTester tester;

  // 1st show request.
  base::TimeDelta first_delay = base::Milliseconds(30);
  base::TimeTicks first_time = start_time + first_delay;
  manager.OnBrowserWindowShowRequested(first_time);

  // 2nd show request, which should be ignored.
  base::TimeDelta second_delay = base::Milliseconds(60);
  base::TimeTicks second_time = start_time + second_delay;
  manager.OnBrowserWindowShowRequested(second_time);

  // Simulate presentation.
  base::TimeDelta total_delay = base::Milliseconds(100);
  base::TimeTicks browser_window_time = start_time + total_delay;
  manager.OnBrowserWindowFirstPresentation(browser_window_time);

  // Baseline should be the 1st show request.
  base::TimeDelta expected_delta = total_delay - first_delay;

  tester.ExpectUniqueTimeSample(
      "InitialWebUI.NewWindow.AllSources.WithoutExistingWindow.BrowserWindow."
      "ShowRequestedToFirstPaint3",
      expected_delta, 1);
}

TEST_F(InitialWebUIWindowMetricsManagerTest,
       RecordsNewWindowIfStartupDeltaIsNegative) {
  // Ensure pristine static state across tests if tests are run in the same
  // process.
  InitialWebUIWindowMetricsManager::ResetForTesting();

  base::HistogramTester tester;

  {
    // Window 1: Startup Window (First window created)
    const base::TimeTicks start_time1 = base::TimeTicks::Now();
    InitialWebUIWindowMetricsManager startup_manager(&browser_window_);
    // We do NOT call `SkipStartupForTesting()` because we want to test the
    // startup logic.

    // Simulate presentation of native window.
    base::TimeTicks browser_window_time1 = start_time1 + kTestLatency;
    startup_manager.OnBrowserWindowFirstPresentation(browser_window_time1);

    // Simulate an invalid/negative gap (reload button paints BEFORE the window
    // presentation).
    base::TimeTicks reload_button_time1 =
        browser_window_time1 - base::Milliseconds(10);
    startup_manager.OnReloadButtonFirstPaint(reload_button_time1,
                                             /*is_startup=*/true);
  }

  // Verify the startup metric was NOT recorded because the gap is negative.
  tester.ExpectTotalCount(
      "InitialWebUI.Startup.BrowserWindowToReloadButton.FirstPaintGap", 0);

  base::TimeDelta webui_delay = base::Milliseconds(50);
  {
    // Window 2: New Window
    const base::TimeTicks start_time2 = base::TimeTicks::Now();
    InitialWebUIWindowMetricsManager new_window_manager(&browser_window_);
    new_window_manager.SetWindowCreationInfo(
        waap::NewWindowCreationSource::kNewEmptyWindow, start_time2);

    // Simulate presentation of native window.
    base::TimeTicks browser_window_time2 = start_time2 + kTestLatency;
    new_window_manager.OnBrowserWindowFirstPresentation(browser_window_time2);

    // Simulate a valid positive gap.
    base::TimeTicks reload_button_time2 = browser_window_time2 + webui_delay;
    new_window_manager.OnReloadButtonFirstPaint(reload_button_time2,
                                                /*is_startup=*/false);
  }

  // The critical verification: This window must incorrectly NOT be logged as
  // Startup, but correctly as a New Window.
  tester.ExpectTotalCount(
      "InitialWebUI.Startup.BrowserWindowToReloadButton.FirstPaintGap", 0);
  tester.ExpectUniqueTimeSample(
      "InitialWebUI.NewWindow.AllSources.WithoutExistingWindow."
      "BrowserWindowToReloadButton.FirstPaintGap3",
      webui_delay, 1);
}

// The startup gap must pair with the startup reload button paint. If the
// startup window paints its reload button but closes before its first
// presentation, a later window records the new window gap instead.
TEST_F(InitialWebUIWindowMetricsManagerTest,
       NoStartupGapIfStartupWindowClosesBeforePresentation) {
  base::HistogramTester tester;

  {
    // Window 1: Startup Window. Its reload button paints, but the window
    // closes before its first presentation.
    InitialWebUIWindowMetricsManager startup_manager(&browser_window_);
    startup_manager.OnReloadButtonFirstPaint(base::TimeTicks::Now(),
                                             /*is_startup=*/true);
  }

  base::TimeDelta webui_delay = base::Milliseconds(50);
  {
    // Window 2: New Window.
    const base::TimeTicks start_time = base::TimeTicks::Now();
    InitialWebUIWindowMetricsManager new_window_manager(&browser_window_);
    new_window_manager.SetWindowCreationInfo(
        waap::NewWindowCreationSource::kNewEmptyWindow, start_time);

    base::TimeTicks browser_window_time = start_time + kTestLatency;
    new_window_manager.OnBrowserWindowFirstPresentation(browser_window_time);
    new_window_manager.OnReloadButtonFirstPaint(
        browser_window_time + webui_delay, /*is_startup=*/false);
  }

  tester.ExpectTotalCount(
      "InitialWebUI.Startup.BrowserWindowToReloadButton.FirstPaintGap", 0);
  tester.ExpectUniqueTimeSample(
      "InitialWebUI.NewWindow.AllSources.WithoutExistingWindow."
      "BrowserWindowToReloadButton.FirstPaintGap3",
      webui_delay, 1);
}

TEST_F(InitialWebUIWindowMetricsManagerTest,
       RecordsClosedBeforeFirstPaintForNewWindow) {
  InitialWebUIWindowMetricsManager::ResetForTesting();
  const base::TimeTicks start_time = base::TimeTicks::Now();
  base::HistogramTester tester;

  {
    InitialWebUIWindowMetricsManager manager(&browser_window_);
    manager.SetWindowCreationInfo(
        waap::NewWindowCreationSource::kNewEmptyWindow, start_time);
    manager.SkipStartupForTesting();

    // Simulate show request.
    base::TimeDelta show_request_delay = base::Milliseconds(30);
    base::TimeTicks show_request_time = start_time + show_request_delay;
    manager.OnBrowserWindowShowRequested(show_request_time);

    // Fast forward to verify the recorded closed-before-paint duration.
    task_environment_.FastForwardBy(base::Milliseconds(50));
    // Destruction happens here when 'manager' goes out of scope.
  }

  // Verify metric was recorded with the expected duration value.
  tester.ExpectUniqueTimeSample(
      "InitialWebUI.NewWindow.AllSources.WithoutExistingWindow.BrowserWindow."
      "ClosedBeforeFirstPaint3",
      base::Milliseconds(50), 1);
  tester.ExpectUniqueTimeSample(
      "InitialWebUI.NewWindow.NewEmptyWindow.WithoutExistingWindow."
      "BrowserWindow.ClosedBeforeFirstPaint3",
      base::Milliseconds(50), 1);
}

TEST_F(InitialWebUIWindowMetricsManagerTest,
       RecordsClosedBeforeFirstPaintForStartupWindow) {
  InitialWebUIWindowMetricsManager::ResetForTesting();
  const base::TimeTicks start_time = base::TimeTicks::Now();
  base::HistogramTester tester;

  {
    InitialWebUIWindowMetricsManager manager(&browser_window_);
    manager.SetWindowCreationInfo(waap::NewWindowCreationSource::kLaunch,
                                  start_time);

    // Simulate show request.
    base::TimeDelta show_request_delay = base::Milliseconds(30);
    base::TimeTicks show_request_time = start_time + show_request_delay;
    manager.OnBrowserWindowShowRequested(show_request_time);

    // Fast forward to verify the recorded closed-before-paint duration.
    task_environment_.FastForwardBy(base::Milliseconds(50));
    // Destruction happens here when 'manager' goes out of scope.
  }

  // Verify metric was recorded with the expected duration value.
  tester.ExpectUniqueTimeSample(
      "InitialWebUI.Startup.BrowserWindow.ClosedBeforeFirstPaint",
      base::Milliseconds(20), 1);
}

// Test suite parameterized on `blink::features::kInitialWebUISurfaceSync` to
// verify surface synchronization metrics across enabled and disabled
// configurations.
class InitialWebUIWindowMetricsManagerSurfaceSyncTest
    : public InitialWebUIWindowMetricsManagerTest,
      public testing::WithParamInterface<bool> {
 public:
  void SetUp() override {
    InitialWebUIWindowMetricsManagerTest::SetUp();
    scoped_feature_list_.InitWithFeatureState(
        blink::features::kInitialWebUISurfaceSync, IsSurfaceSyncEnabled());
  }

  bool IsSurfaceSyncEnabled() const { return GetParam(); }
  std::string Suffix() const {
    return IsSurfaceSyncEnabled() ? ".SurfaceSyncEnabled"
                                  : ".SurfaceSyncDisabled";
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

INSTANTIATE_TEST_SUITE_P(All,
                         InitialWebUIWindowMetricsManagerSurfaceSyncTest,
                         testing::Bool());

TEST_P(InitialWebUIWindowMetricsManagerSurfaceSyncTest,
       RecordsReloadButtonSyncStatusWhenReloadButtonPaintsFirst) {
  InitialWebUIWindowMetricsManager::ResetForTesting();
  const base::TimeTicks start_time = base::TimeTicks::Now();
  InitialWebUIWindowMetricsManager manager(&browser_window_);
  base::HistogramTester tester;

  // Reload button paints before browser window.
  manager.OnReloadButtonFirstPaint(start_time + base::Milliseconds(10),
                                   /*is_startup=*/true);
  manager.OnBrowserWindowFirstPresentation(start_time + base::Milliseconds(20));

  tester.ExpectUniqueSample(
      base::StrCat({kPaintedAtBrowserFirstPaintHistogram, Suffix()}), true, 1);
  tester.ExpectUniqueSample(
      base::StrCat({kPaintedWithin10SecondsHistogram, Suffix()}), true, 1);
  tester.ExpectUniqueTimeSample(
      base::StrCat({kBrowserPaintToReloadButtonPaintHistogram, Suffix()}),
      base::TimeDelta(), 1);

  if (IsSurfaceSyncEnabled()) {
    VerifySurfaceSyncMetrics(
        tester,
        waap::InitialWebUISurfaceSyncResult::kPaintedByBrowserPresentation);
  } else {
    ExpectNoSurfaceSyncMetrics(tester);
  }
}

TEST_P(InitialWebUIWindowMetricsManagerSurfaceSyncTest,
       RecordsReloadButtonSyncStatusWhenBrowserPaintsFirst) {
  InitialWebUIWindowMetricsManager::ResetForTesting();
  const base::TimeTicks start_time = base::TimeTicks::Now();
  InitialWebUIWindowMetricsManager manager(&browser_window_);
  base::HistogramTester tester;

  // Browser window presents before reload button paints.
  manager.OnBrowserWindowFirstPresentation(start_time + base::Milliseconds(20));

  // Metric is deferred until paint resolves or timeout fires.
  tester.ExpectTotalCount(
      base::StrCat({kPaintedAtBrowserFirstPaintHistogram, Suffix()}), 0);

  // Reload button paints 50ms later.
  manager.OnReloadButtonFirstPaint(start_time + base::Milliseconds(70),
                                   /*is_startup=*/true);

  tester.ExpectUniqueSample(
      base::StrCat({kPaintedAtBrowserFirstPaintHistogram, Suffix()}), false, 1);
  tester.ExpectUniqueSample(
      base::StrCat({kPaintedWithin10SecondsHistogram, Suffix()}), true, 1);
  tester.ExpectUniqueTimeSample(
      base::StrCat({kBrowserPaintToReloadButtonPaintHistogram, Suffix()}),
      base::Milliseconds(50), 1);

  if (IsSurfaceSyncEnabled()) {
    VerifySurfaceSyncMetrics(
        tester,
        waap::InitialWebUISurfaceSyncResult::kPaintedAfterBrowserPresentation,
        base::Milliseconds(50));
  } else {
    ExpectNoSurfaceSyncMetrics(tester);
  }
}

TEST_P(InitialWebUIWindowMetricsManagerSurfaceSyncTest,
       RecordsPaintedWithin10SecondsFalseWhenTimeoutFires) {
  InitialWebUIWindowMetricsManager::ResetForTesting();
  const base::TimeTicks start_time = base::TimeTicks::Now();
  InitialWebUIWindowMetricsManager manager(&browser_window_);
  base::HistogramTester tester;

  manager.OnBrowserWindowFirstPresentation(start_time + base::Milliseconds(20));

  // Advance time past 10 seconds.
  task_environment_.FastForwardBy(base::Seconds(10));

  tester.ExpectUniqueSample(
      base::StrCat({kPaintedAtBrowserFirstPaintHistogram, Suffix()}), false, 1);
  tester.ExpectUniqueSample(
      base::StrCat({kPaintedWithin10SecondsHistogram, Suffix()}), false, 1);

  ExpectNoSurfaceSyncMetrics(tester);
}

TEST_P(InitialWebUIWindowMetricsManagerSurfaceSyncTest,
       RecordsClosedBeforePaintWhenWindowCloses) {
  InitialWebUIWindowMetricsManager::ResetForTesting();
  const base::TimeTicks start_time = base::TimeTicks::Now();
  base::HistogramTester tester;

  {
    InitialWebUIWindowMetricsManager manager(&browser_window_);
    manager.OnBrowserWindowFirstPresentation(start_time +
                                             base::Milliseconds(20));
    task_environment_.FastForwardBy(base::Milliseconds(50));
    // Window closes before reload button paints.
  }

  tester.ExpectUniqueSample(
      base::StrCat({kPaintedAtBrowserFirstPaintHistogram, Suffix()}), false, 1);
  tester.ExpectUniqueSample(
      base::StrCat({kPaintedWithin10SecondsHistogram, Suffix()}), false, 1);
  tester.ExpectUniqueTimeSample(
      base::StrCat({kBrowserWindowClosedBeforePaintHistogram, Suffix()}),
      base::Milliseconds(30), 1);
  tester.ExpectTotalCount(
      base::StrCat({kBrowserPaintToReloadButtonPaintHistogram, Suffix()}), 0);

  if (IsSurfaceSyncEnabled()) {
    VerifySurfaceSyncMetrics(
        tester,
        waap::InitialWebUISurfaceSyncResult::kClosedAfterBrowserPresentation);
  } else {
    ExpectNoSurfaceSyncMetrics(tester);
  }
}

// Verifies that when the reload button renderer process terminates after
// browser window presentation but before reload button paint, surface sync
// records `kRenderProcessGoneAfterBrowserPresentation` and the 10-second
// readiness metric records false.
TEST_F(InitialWebUIWindowMetricsManagerTest,
       RecordsRenderProcessGoneWhenRendererCrashes) {
  base::test::ScopedFeatureList feature_list(
      blink::features::kInitialWebUISurfaceSync);
  InitialWebUIWindowMetricsManager::ResetForTesting();
  const base::TimeTicks start_time = base::TimeTicks::Now();
  base::HistogramTester tester;

  InitialWebUIWindowMetricsManager manager(&browser_window_);
  manager.OnBrowserWindowFirstPresentation(start_time + base::Milliseconds(20));
  manager.OnReloadButtonRenderProcessGone();

  tester.ExpectUniqueSample(
      base::StrCat({kPaintedWithin10SecondsHistogram, ".SurfaceSyncEnabled"}),
      false, 1);
  tester.ExpectUniqueSample(kSurfaceSyncResultHistogram,
                            waap::InitialWebUISurfaceSyncResult::
                                kRenderProcessGoneAfterBrowserPresentation,
                            1);
}

// Verifies that closing a browser window before its first presentation
// records `kClosedBeforeBrowserPresentation` and suppresses the 10-second
// readiness metric.
TEST_F(InitialWebUIWindowMetricsManagerTest,
       RecordsClosedBeforeBrowserPresentation) {
  base::test::ScopedFeatureList feature_list(
      blink::features::kInitialWebUISurfaceSync);
  InitialWebUIWindowMetricsManager::ResetForTesting();
  base::HistogramTester tester;

  {
    InitialWebUIWindowMetricsManager manager(&browser_window_);
    // Closes before presentation.
  }

  tester.ExpectUniqueSample(
      kSurfaceSyncResultHistogram,
      waap::InitialWebUISurfaceSyncResult::kClosedBeforeBrowserPresentation, 1);
  tester.ExpectTotalCount(
      base::StrCat({kPaintedWithin10SecondsHistogram, ".SurfaceSyncEnabled"}),
      0);
  tester.ExpectTotalCount(base::StrCat({kPaintedAtBrowserFirstPaintHistogram,
                                        ".SurfaceSyncEnabled"}),
                          0);
}

// Verifies that a renderer crash before browser window presentation records
// `kRenderProcessGoneBeforeBrowserPresentation` and suppresses the 10-second
// readiness metric even if the window subsequently presents.
TEST_F(InitialWebUIWindowMetricsManagerTest,
       RecordsRenderProcessGoneBeforeBrowserPresentation) {
  base::test::ScopedFeatureList feature_list(
      blink::features::kInitialWebUISurfaceSync);
  InitialWebUIWindowMetricsManager::ResetForTesting();
  base::HistogramTester tester;

  InitialWebUIWindowMetricsManager manager(&browser_window_);
  manager.OnReloadButtonRenderProcessGone();

  // Subsequent presentation of the window must not start the 10s timer or emit
  // false readiness metrics.
  manager.OnBrowserWindowFirstPresentation(base::TimeTicks::Now());
  EXPECT_FALSE(manager.GetUnpainted10sTimerForTesting()->IsRunning());
  task_environment_.FastForwardBy(base::Seconds(10));

  tester.ExpectUniqueSample(base::StrCat({kPaintedAtBrowserFirstPaintHistogram,
                                          ".SurfaceSyncEnabled"}),
                            false, 1);
  tester.ExpectUniqueSample(kSurfaceSyncResultHistogram,
                            waap::InitialWebUISurfaceSyncResult::
                                kRenderProcessGoneBeforeBrowserPresentation,
                            1);
}

TEST_F(InitialWebUIWindowMetricsManagerTest, IgnoresNullPresentationTimestamp) {
  InitialWebUIWindowMetricsManager::ResetForTesting();
  const base::TimeTicks start_time = base::TimeTicks::Now();
  base::HistogramTester tester;

  InitialWebUIWindowMetricsManager manager(&browser_window_);
  manager.SetWindowCreationInfo(waap::NewWindowCreationSource::kNewEmptyWindow,
                                start_time);
  manager.SkipStartupForTesting();

  // Null timestamp presentation is ignored and does not start the 10s timer.
  manager.OnBrowserWindowFirstPresentation(base::TimeTicks());
  EXPECT_FALSE(manager.GetUnpainted10sTimerForTesting()->IsRunning());
  tester.ExpectTotalCount(base::StrCat({kPaintedAtBrowserFirstPaintHistogram,
                                        ".SurfaceSyncDisabled"}),
                          0);

  // Subsequent valid presentation starts the timer; metric is deferred while
  // timer runs.
  const base::TimeTicks presentation_time = start_time + base::Milliseconds(30);
  manager.OnBrowserWindowFirstPresentation(presentation_time);
  EXPECT_TRUE(manager.GetUnpainted10sTimerForTesting()->IsRunning());
  tester.ExpectTotalCount(base::StrCat({kPaintedAtBrowserFirstPaintHistogram,
                                        ".SurfaceSyncDisabled"}),
                          0);

  task_environment_.FastForwardBy(base::Seconds(10));
  tester.ExpectUniqueSample(base::StrCat({kPaintedAtBrowserFirstPaintHistogram,
                                          ".SurfaceSyncDisabled"}),
                            false, 1);
}

TEST_F(InitialWebUIWindowMetricsManagerTest,
       IgnoresNullReloadButtonFirstPaintTimestamp) {
  InitialWebUIWindowMetricsManager::ResetForTesting();
  const base::TimeTicks start_time = base::TimeTicks::Now();
  base::HistogramTester tester;

  InitialWebUIWindowMetricsManager manager(&browser_window_);
  manager.OnBrowserWindowFirstPresentation(start_time + base::Milliseconds(20));

  // Null timestamp paint is ignored.
  manager.OnReloadButtonFirstPaint(base::TimeTicks(), /*is_startup=*/false);

  // Subsequent valid paint records the expected unique metric values.
  manager.OnReloadButtonFirstPaint(start_time + base::Milliseconds(50),
                                   /*is_startup=*/true);

  tester.ExpectUniqueSample(
      base::StrCat({kPaintedWithin10SecondsHistogram, ".SurfaceSyncDisabled"}),
      true, 1);
  tester.ExpectUniqueTimeSample(
      base::StrCat(
          {kBrowserPaintToReloadButtonPaintHistogram, ".SurfaceSyncDisabled"}),
      base::Milliseconds(30), 1);
}

// Verifies that initial window presentation metrics and surface sync results
// are skipped entirely when the browser window is created in a minimized
// state.
TEST_F(InitialWebUIWindowMetricsManagerTest,
       SkipsSurfaceSyncMetricsWhenWindowMinimized) {
  base::test::ScopedFeatureList feature_list(
      blink::features::kInitialWebUISurfaceSync);
  InitialWebUIWindowMetricsManager::ResetForTesting();
  base::HistogramTester tester;

  testing::NiceMock<ui::MockBaseWindow> test_window;
  EXPECT_CALL(test_window, IsMinimized()).WillRepeatedly(testing::Return(true));
  EXPECT_CALL(browser_window_, GetWindow())
      .WillRepeatedly(testing::Return(&test_window));

  {
    InitialWebUIWindowMetricsManager manager(&browser_window_);
    manager.SetWindowCreationInfo(waap::NewWindowCreationSource::kLaunch,
                                  base::TimeTicks::Now());
    manager.OnBrowserWindowShowRequested(base::TimeTicks::Now());
    manager.OnBrowserWindowFirstPresentation(base::TimeTicks::Now());
    manager.OnReloadButtonFirstPaint(base::TimeTicks::Now(),
                                     /*is_startup=*/false);
  }

  tester.ExpectTotalCount(base::StrCat({kPaintedAtBrowserFirstPaintHistogram,
                                        ".SurfaceSyncEnabled"}),
                          0);
  tester.ExpectTotalCount(
      base::StrCat({kPaintedWithin10SecondsHistogram, ".SurfaceSyncEnabled"}),
      0);
  ExpectNoSurfaceSyncMetrics(tester);
  tester.ExpectTotalCount(
      base::StrCat(
          {kBrowserPaintToReloadButtonPaintHistogram, ".SurfaceSyncEnabled"}),
      0);
}

// Verifies that latency metrics are skipped from construction for a window
// created minimized, even when the native window doesn't report being minimized
// yet when the show is requested.
TEST_F(InitialWebUIWindowMetricsManagerTest,
       SkipsLatencyMetricsWhenWindowCreatedMinimized) {
  BrowserWindowCreateParams create_params(profile_,
                                          /*from_user_gesture=*/false);
  create_params.initial_show_state = ui::mojom::WindowShowState::kMinimized;
  BrowserInitState init_state(std::move(create_params),
                              unowned_user_data_host_);

  const base::TimeTicks start_time = base::TimeTicks::Now();
  InitialWebUIWindowMetricsManager manager(&browser_window_);
  EXPECT_TRUE(manager.should_skip_latency_metrics());
  manager.SetWindowCreationInfo(waap::NewWindowCreationSource::kSessionRestore,
                                start_time);
  manager.SkipStartupForTesting();

  base::HistogramTester tester;
  manager.OnBrowserWindowShowRequested(start_time + base::Milliseconds(10));
  manager.OnBrowserWindowFirstPresentation(start_time + kTestLatency);

  tester.ExpectTotalCount(
      "InitialWebUI.NewWindow.AllSources.WithoutExistingWindow.BrowserWindow."
      "ShowRequestedToFirstPaint3",
      0);
  tester.ExpectTotalCount(
      "InitialWebUI.NewWindow.AllSources.WithoutExistingWindow.BrowserWindow."
      "FirstPaint.FromConstructor3",
      0);
}

// Verifies that a non-minimized `BrowserInitState` does not skip latency
// metrics.
TEST_F(InitialWebUIWindowMetricsManagerTest,
       RecordsLatencyMetricsWhenWindowCreatedNormal) {
  BrowserWindowCreateParams create_params(profile_,
                                          /*from_user_gesture=*/false);
  create_params.initial_show_state = ui::mojom::WindowShowState::kNormal;
  BrowserInitState init_state(std::move(create_params),
                              unowned_user_data_host_);

  const base::TimeTicks start_time = base::TimeTicks::Now();
  InitialWebUIWindowMetricsManager manager(&browser_window_);
  EXPECT_FALSE(manager.should_skip_latency_metrics());
  manager.SetWindowCreationInfo(waap::NewWindowCreationSource::kSessionRestore,
                                start_time);
  manager.SkipStartupForTesting();

  base::HistogramTester tester;
  constexpr base::TimeDelta kShowRequestDelay = base::Milliseconds(10);
  manager.OnBrowserWindowShowRequested(start_time + kShowRequestDelay);
  manager.OnBrowserWindowFirstPresentation(start_time + kTestLatency);

  EXPECT_FALSE(manager.should_skip_latency_metrics());
  tester.ExpectUniqueTimeSample(
      "InitialWebUI.NewWindow.AllSources.WithoutExistingWindow.BrowserWindow."
      "ShowRequestedToFirstPaint3",
      kTestLatency - kShowRequestDelay, 1);
  tester.ExpectUniqueTimeSample(
      "InitialWebUI.NewWindow.AllSources.WithoutExistingWindow.BrowserWindow."
      "FirstPaint.FromConstructor3",
      kTestLatency, 1);
}

// Verifies that `ClosedBeforeFirstPaint` isn't recorded when a window created
// minimized closes before being shown.
TEST_F(InitialWebUIWindowMetricsManagerTest,
       SkipsClosedBeforeFirstPaintWhenWindowCreatedMinimized) {
  BrowserWindowCreateParams create_params(profile_,
                                          /*from_user_gesture=*/false);
  create_params.initial_show_state = ui::mojom::WindowShowState::kMinimized;
  BrowserInitState init_state(std::move(create_params),
                              unowned_user_data_host_);

  const base::TimeTicks start_time = base::TimeTicks::Now();
  base::HistogramTester tester;
  {
    InitialWebUIWindowMetricsManager manager(&browser_window_);
    manager.SetWindowCreationInfo(
        waap::NewWindowCreationSource::kSessionRestore, start_time);
    manager.SkipStartupForTesting();
    task_environment_.FastForwardBy(base::Milliseconds(50));
  }

  tester.ExpectTotalCount(
      "InitialWebUI.NewWindow.AllSources.WithoutExistingWindow.BrowserWindow."
      "ClosedBeforeFirstPaint3",
      0);
}

// Verifies that a renderer process termination occurring after a successful
// reload button paint does not overwrite `kPaintedByBrowserPresentation` or
// emit failure metrics.
TEST_F(InitialWebUIWindowMetricsManagerTest,
       IgnoresRenderProcessGoneAfterReloadButtonFirstPaint) {
  base::test::ScopedFeatureList feature_list(
      blink::features::kInitialWebUISurfaceSync);
  InitialWebUIWindowMetricsManager::ResetForTesting();
  const base::TimeTicks start_time = base::TimeTicks::Now();
  base::HistogramTester tester;

  InitialWebUIWindowMetricsManager manager(&browser_window_);
  manager.OnReloadButtonFirstPaint(start_time + base::Milliseconds(10),
                                   /*is_startup=*/true);
  manager.OnBrowserWindowFirstPresentation(start_time + base::Milliseconds(20));

  // A later crash should not overwrite or emit crash failure metrics.
  manager.OnReloadButtonRenderProcessGone();

  tester.ExpectUniqueSample(
      kSurfaceSyncResultHistogram,
      waap::InitialWebUISurfaceSyncResult::kPaintedByBrowserPresentation, 1);
  tester.ExpectBucketCount(kSurfaceSyncResultHistogram,
                           waap::InitialWebUISurfaceSyncResult::
                               kRenderProcessGoneAfterBrowserPresentation,
                           0);
}

// Verifies that newly created non-startup browser windows record visual
// readiness, paint gap, and surface sync metrics identically to startup
// windows when startup metrics are skipped.
TEST_P(InitialWebUIWindowMetricsManagerSurfaceSyncTest,
       RecordsReloadButtonSyncMetricsForNewWindow) {
  InitialWebUIWindowMetricsManager::ResetForTesting();
  const base::TimeTicks start_time = base::TimeTicks::Now();
  InitialWebUIWindowMetricsManager manager(&browser_window_);
  manager.SetWindowCreationInfo(waap::NewWindowCreationSource::kNewEmptyWindow,
                                start_time);
  manager.SkipStartupForTesting();
  base::HistogramTester tester;

  // Browser window presents before reload button paints for a newly created
  // window.
  manager.OnBrowserWindowFirstPresentation(start_time + base::Milliseconds(20));
  manager.OnReloadButtonFirstPaint(start_time + base::Milliseconds(70),
                                   /*is_startup=*/false);

  tester.ExpectUniqueSample(
      base::StrCat({kPaintedAtBrowserFirstPaintHistogram, Suffix()}), false, 1);
  tester.ExpectUniqueSample(
      base::StrCat({kPaintedWithin10SecondsHistogram, Suffix()}), true, 1);
  tester.ExpectUniqueTimeSample(
      base::StrCat({kBrowserPaintToReloadButtonPaintHistogram, Suffix()}),
      base::Milliseconds(50), 1);

  if (IsSurfaceSyncEnabled()) {
    VerifySurfaceSyncMetrics(
        tester,
        waap::InitialWebUISurfaceSyncResult::kPaintedAfterBrowserPresentation,
        base::Milliseconds(50));
  } else {
    ExpectNoSurfaceSyncMetrics(tester);
  }
}

TEST_P(InitialWebUIWindowMetricsManagerSurfaceSyncTest,
       RecordsPaintedWithin10SecondsFalseWhenPaintExceeds10sBeforeTimerFires) {
  InitialWebUIWindowMetricsManager::ResetForTesting();
  const base::TimeTicks start_time = base::TimeTicks::Now();
  InitialWebUIWindowMetricsManager manager(&browser_window_);
  base::HistogramTester tester;

  const base::TimeTicks browser_window_time =
      start_time + base::Milliseconds(20);
  manager.OnBrowserWindowFirstPresentation(browser_window_time);

  // Simulate timer callback delay: paint occurs at 11s, but timer has not yet
  // executed because time has not been advanced in mock time.
  const base::TimeTicks late_paint_time =
      browser_window_time + base::Seconds(11);
  manager.OnReloadButtonFirstPaint(late_paint_time, /*is_startup=*/true);

  tester.ExpectUniqueSample(
      base::StrCat({kPaintedWithin10SecondsHistogram, Suffix()}), false, 1);

  // Advance time past 10s to verify the timer was stopped and does not emit a
  // second sample.
  task_environment_.FastForwardBy(base::Seconds(10));
  tester.ExpectUniqueSample(
      base::StrCat({kPaintedWithin10SecondsHistogram, Suffix()}), false, 1);
}

TEST_P(InitialWebUIWindowMetricsManagerSurfaceSyncTest,
       SkipsSurfaceSyncTimeToPaintWhenRenderProcessGoneFirst) {
  InitialWebUIWindowMetricsManager::ResetForTesting();
  const base::TimeTicks start_time = base::TimeTicks::Now();
  InitialWebUIWindowMetricsManager manager(&browser_window_);
  base::HistogramTester tester;

  const base::TimeTicks browser_window_time =
      start_time + base::Milliseconds(20);
  manager.OnBrowserWindowFirstPresentation(browser_window_time);

  // Render process terminates before reload button paints.
  manager.OnReloadButtonRenderProcessGone();

  // Late paint IPC arrives out of order after crash.
  manager.OnReloadButtonFirstPaint(
      browser_window_time + base::Milliseconds(200), /*is_startup=*/true);

  if (IsSurfaceSyncEnabled()) {
    VerifySurfaceSyncMetrics(tester,
                             waap::InitialWebUISurfaceSyncResult::
                                 kRenderProcessGoneAfterBrowserPresentation);
  } else {
    ExpectNoSurfaceSyncMetrics(tester);
  }
}

TEST_P(InitialWebUIWindowMetricsManagerSurfaceSyncTest,
       RecordsPaintedByBrowserPresentationWhenPaintIsNotLater) {
  InitialWebUIWindowMetricsManager::ResetForTesting();
  const base::TimeTicks start_time = base::TimeTicks::Now();
  InitialWebUIWindowMetricsManager manager(&browser_window_);
  base::HistogramTester tester;

  // Browser window presents at t=50ms.
  manager.OnBrowserWindowFirstPresentation(start_time + base::Milliseconds(50));

  // Visual readiness metric is deferred until reload button paint resolves.
  tester.ExpectTotalCount(
      base::StrCat({kPaintedAtBrowserFirstPaintHistogram, Suffix()}), 0);

  // Reload button paint IPC arrives at t=60ms, but with monotonic timestamp of
  // t=40ms (Blink painted prior to presentation feedback delivery).
  manager.OnReloadButtonFirstPaint(start_time + base::Milliseconds(40),
                                   /*is_startup=*/true);

  tester.ExpectUniqueSample(
      base::StrCat({kPaintedAtBrowserFirstPaintHistogram, Suffix()}), true, 1);
  tester.ExpectUniqueSample(
      base::StrCat({kPaintedWithin10SecondsHistogram, Suffix()}), true, 1);
  tester.ExpectUniqueTimeSample(
      base::StrCat({kBrowserPaintToReloadButtonPaintHistogram, Suffix()}),
      base::TimeDelta(), 1);

  if (IsSurfaceSyncEnabled()) {
    VerifySurfaceSyncMetrics(
        tester,
        waap::InitialWebUISurfaceSyncResult::kPaintedByBrowserPresentation);
  } else {
    ExpectNoSurfaceSyncMetrics(tester);
  }
}

// Verifies that when `blink::features::kInitialWebUISurfaceSync` is disabled,
// neither `InitialWebUI.ReloadButton.SurfaceSync.Result` nor
// `InitialWebUI.ReloadButton.SurfaceSync.TimeToPaintAfterBrowserPresentation`
// is emitted, while baseline
// `BrowserPaintToReloadButtonPaint.SurfaceSyncDisabled` is recorded.
TEST_F(InitialWebUIWindowMetricsManagerTest,
       DoesNotRecordSurfaceSyncMetricsWhenFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(blink::features::kInitialWebUISurfaceSync);
  InitialWebUIWindowMetricsManager::ResetForTesting();
  const base::TimeTicks start_time = base::TimeTicks::Now();
  base::HistogramTester tester;

  InitialWebUIWindowMetricsManager manager(&browser_window_);
  // Browser presents before reload button paints.
  manager.OnBrowserWindowFirstPresentation(start_time + base::Milliseconds(20));
  manager.OnReloadButtonFirstPaint(start_time + base::Milliseconds(70),
                                   /*is_startup=*/true);

  ExpectNoSurfaceSyncMetrics(tester);
  tester.ExpectUniqueTimeSample(
      base::StrCat(
          {kBrowserPaintToReloadButtonPaintHistogram, ".SurfaceSyncDisabled"}),
      base::Milliseconds(50), 1);
}

// Verifies that when the reload button paints before the browser window is
// closed, `BrowserWindowClosedBeforePaint` is not emitted.
TEST_P(InitialWebUIWindowMetricsManagerSurfaceSyncTest,
       DoesNotRecordBrowserWindowClosedBeforePaintWhenReloadButtonPaints) {
  InitialWebUIWindowMetricsManager::ResetForTesting();
  const base::TimeTicks start_time = base::TimeTicks::Now();
  base::HistogramTester tester;

  {
    InitialWebUIWindowMetricsManager manager(&browser_window_);
    manager.OnBrowserWindowFirstPresentation(start_time +
                                             base::Milliseconds(20));
    manager.OnReloadButtonFirstPaint(start_time + base::Milliseconds(50),
                                     /*is_startup=*/true);
    // Window closes after reload button painted.
  }

  tester.ExpectUniqueSample(
      base::StrCat({kPaintedAtBrowserFirstPaintHistogram, Suffix()}), false, 1);
  tester.ExpectUniqueSample(
      base::StrCat({kPaintedWithin10SecondsHistogram, Suffix()}), true, 1);
  tester.ExpectUniqueTimeSample(
      base::StrCat({kBrowserPaintToReloadButtonPaintHistogram, Suffix()}),
      base::Milliseconds(30), 1);
  tester.ExpectTotalCount(
      base::StrCat({kBrowserWindowClosedBeforePaintHistogram, Suffix()}), 0);

  if (IsSurfaceSyncEnabled()) {
    VerifySurfaceSyncMetrics(
        tester,
        waap::InitialWebUISurfaceSyncResult::kPaintedAfterBrowserPresentation,
        base::Milliseconds(30));
  } else {
    ExpectNoSurfaceSyncMetrics(tester);
  }
}

// Verifies that when the reload button renderer process terminates before
// paint and the window subsequently closes, `BrowserWindowClosedBeforePaint` is
// suppressed to prevent misclassifying a process crash as a user window
// closure.
TEST_P(InitialWebUIWindowMetricsManagerSurfaceSyncTest,
       DoesNotRecordBrowserWindowClosedBeforePaintWhenRenderProcessGone) {
  InitialWebUIWindowMetricsManager::ResetForTesting();
  const base::TimeTicks start_time = base::TimeTicks::Now();
  base::HistogramTester tester;

  {
    InitialWebUIWindowMetricsManager manager(&browser_window_);
    manager.OnBrowserWindowFirstPresentation(start_time +
                                             base::Milliseconds(20));
    manager.OnReloadButtonRenderProcessGone();
    // Window closes after renderer process crashed.
  }

  tester.ExpectUniqueSample(
      base::StrCat({kPaintedAtBrowserFirstPaintHistogram, Suffix()}), false, 1);
  tester.ExpectUniqueSample(
      base::StrCat({kPaintedWithin10SecondsHistogram, Suffix()}), false, 1);
  tester.ExpectTotalCount(
      base::StrCat({kBrowserPaintToReloadButtonPaintHistogram, Suffix()}), 0);
  tester.ExpectTotalCount(
      base::StrCat({kBrowserWindowClosedBeforePaintHistogram, Suffix()}), 0);

  if (IsSurfaceSyncEnabled()) {
    VerifySurfaceSyncMetrics(tester,
                             waap::InitialWebUISurfaceSyncResult::
                                 kRenderProcessGoneAfterBrowserPresentation);
  } else {
    ExpectNoSurfaceSyncMetrics(tester);
  }
}

// Verifies that a late reload button paint arriving after the 10-second timeout
// does not record a duplicate sample for visual readiness metrics.
TEST_P(InitialWebUIWindowMetricsManagerSurfaceSyncTest,
       DoesNotDoubleRecordPaintedAtBrowserFirstPaintOnLatePaint) {
  InitialWebUIWindowMetricsManager::ResetForTesting();
  const base::TimeTicks start_time = base::TimeTicks::Now();
  InitialWebUIWindowMetricsManager manager(&browser_window_);
  base::HistogramTester tester;

  const base::TimeTicks browser_window_time =
      start_time + base::Milliseconds(20);
  manager.OnBrowserWindowFirstPresentation(browser_window_time);

  // Advance time past 10 seconds to trigger the timeout.
  task_environment_.FastForwardBy(base::Seconds(10));

  tester.ExpectUniqueSample(
      base::StrCat({kPaintedAtBrowserFirstPaintHistogram, Suffix()}), false, 1);
  tester.ExpectUniqueSample(
      base::StrCat({kPaintedWithin10SecondsHistogram, Suffix()}), false, 1);

  // Late paint arrives after timeout has already recorded failure.
  manager.OnReloadButtonFirstPaint(browser_window_time + base::Seconds(12),
                                   /*is_startup=*/true);

  // Must not emit duplicate samples.
  tester.ExpectUniqueSample(
      base::StrCat({kPaintedAtBrowserFirstPaintHistogram, Suffix()}), false, 1);
  tester.ExpectUniqueSample(
      base::StrCat({kPaintedWithin10SecondsHistogram, Suffix()}), false, 1);
}

TEST_F(InitialWebUIWindowMetricsManagerTest,
       TestCreationSourceSkipsNewWindowMetrics) {
  InitialWebUIWindowMetricsManager::ResetForTesting();
  const base::TimeTicks start_time = base::TimeTicks::Now();
  base::HistogramTester tester;

  {
    InitialWebUIWindowMetricsManager manager(&browser_window_);
    manager.SetWindowCreationInfo(waap::NewWindowCreationSource::kTest,
                                  start_time);
    manager.SkipStartupForTesting();

    manager.OnBrowserWindowShowRequested(start_time + base::Milliseconds(10));
    manager.OnBrowserWindowFirstPresentation(start_time +
                                             base::Milliseconds(30));
    manager.OnReloadButtonFirstPaint(start_time + base::Milliseconds(50),
                                     /*is_startup=*/false);
    manager.OnReloadButtonFirstContentfulPaint(
        start_time + base::Milliseconds(60), /*is_startup=*/false);
  }

  // Also verify `ClosedBeforeFirstPaint` is skipped when closed unpainted.
  {
    InitialWebUIWindowMetricsManager manager(&browser_window_);
    manager.SetWindowCreationInfo(waap::NewWindowCreationSource::kTest,
                                  start_time);
    manager.SkipStartupForTesting();
    manager.OnBrowserWindowShowRequested(start_time + base::Milliseconds(10));
  }

  EXPECT_TRUE(
      tester.GetTotalCountsForPrefix("InitialWebUI.NewWindow.").empty());
}
