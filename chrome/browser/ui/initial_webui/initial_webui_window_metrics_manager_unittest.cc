// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/initial_webui/initial_webui_window_metrics_manager.h"

#include <optional>
#include <utility>

#include "base/callback_list.h"
#include "base/run_loop.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/ui/browser_init_state.h"
#include "chrome/browser/ui/browser_window/public/create_browser_window.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/exclusive_access/exclusive_access_context.h"
#include "chrome/browser/ui/exclusive_access/exclusive_access_manager.h"
#include "chrome/browser/ui/exclusive_access/fullscreen_controller.h"
#include "chrome/browser/ui/fullscreen/browser_window_fullscreen_controller.h"
#include "chrome/browser/ui/initial_webui/initial_webui_utils.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/window_feature_controller/window_feature_controller.h"
#include "chrome/test/base/testing_profile.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features.h"
#include "ui/base/mojom/window_show_state.mojom.h"
#include "ui/base/test/mock_base_window.h"
#include "ui/base/unowned_user_data/unowned_user_data_host.h"

#if BUILDFLAG(IS_MAC)
#include "base/test/scoped_command_line.h"
#include "chrome/common/chrome_switches.h"
#include "chrome/common/pref_names.h"
#include "components/prefs/pref_service.h"
#endif

namespace {

constexpr base::TimeDelta kTestLatency = base::Milliseconds(100);

constexpr char kSurfaceSyncResultHistogram[] =
    "InitialWebUI.ReloadButton.SurfaceSync.Result";
constexpr char kSurfaceSyncTimeToPaintAfterBrowserPresentationHistogram[] =
    "InitialWebUI.ReloadButton.SurfaceSync.TimeToPaintAfterBrowserPresentation";

class FakeExclusiveAccessContext : public ExclusiveAccessContext {
 public:
  explicit FakeExclusiveAccessContext(Profile* profile) : profile_(profile) {}
  void set_is_fullscreen(bool is_fullscreen) { is_fullscreen_ = is_fullscreen; }
  Profile* GetProfile() override { return profile_; }
  bool IsFullscreen() const override { return is_fullscreen_; }
  void EnterFullscreen(const url::Origin&,
                       ExclusiveAccessBubbleType,
                       FullscreenTabParams) override {}
  void ExitFullscreen() override {}
  void UpdateExclusiveAccessBubble(const ExclusiveAccessBubbleParams&,
                                   ExclusiveAccessBubbleHideCallback) override {
  }
  bool IsExclusiveAccessBubbleDisplayed() const override { return false; }
  void OnExclusiveAccessUserInput() override {}
  content::WebContents* GetWebContentsForExclusiveAccess() override {
    return nullptr;
  }
  bool CanUserEnterFullscreen() const override { return true; }
  bool CanUserExitFullscreen() const override { return true; }

 private:
  const raw_ptr<Profile> profile_;
  bool is_fullscreen_ = false;
};

}  // namespace

class InitialWebUIWindowMetricsManagerTest : public testing::Test {
 protected:
  void SetUp() override {
    InitialWebUIWindowMetricsManager::ResetForTesting();
    EXPECT_CALL(browser_window_, GetProfile())
        .WillRepeatedly(testing::Return(&profile_));
    EXPECT_CALL(testing::Const(browser_window_), GetProfile())
        .WillRepeatedly(testing::Return(&profile_));
    EXPECT_CALL(browser_window_, GetUnownedUserDataHost())
        .WillRepeatedly(testing::ReturnRef(unowned_user_data_host_));
    EXPECT_CALL(browser_window_, GetWindow())
        .WillRepeatedly(testing::Return(nullptr));
    EXPECT_CALL(browser_window_, RegisterBrowserDidClose(testing::_))
        .WillRepeatedly([](auto) { return base::CallbackListSubscription(); });
  }

  void TearDown() override {
    InitialWebUIWindowMetricsManager::ResetForTesting();
  }

  // Verifies that surface sync metrics are emitted with `expected_result` and
  // optional `expected_time_to_paint` (or zero samples if nullopt).
  void VerifySurfaceSyncMetrics(
      const base::HistogramTester& tester,
      initial_webui::SurfaceSyncResult expected_result,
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
  manager.SetWindowCreationInfo(
      initial_webui::NewWindowCreationSource::kNewEmptyWindow, start_time);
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
  manager.SetWindowCreationInfo(
      initial_webui::NewWindowCreationSource::kNewEmptyWindow, start_time,
      start_time - kTriggerLead);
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
  manager.SetWindowCreationInfo(
      initial_webui::NewWindowCreationSource::kNewEmptyWindow, start_time);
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
  manager.SetWindowCreationInfo(
      initial_webui::NewWindowCreationSource::kNewEmptyWindow, start_time);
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
  manager.SetWindowCreationInfo(
      initial_webui::NewWindowCreationSource::kNewEmptyWindow, start_time);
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
        initial_webui::NewWindowCreationSource::kNewEmptyWindow, start_time2);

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
        initial_webui::NewWindowCreationSource::kNewEmptyWindow, start_time);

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
        initial_webui::NewWindowCreationSource::kNewEmptyWindow, start_time);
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
    manager.SetWindowCreationInfo(
        initial_webui::NewWindowCreationSource::kLaunch, start_time);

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

// Test suite with `blink::features::kInitialWebUISurfaceSync` enabled to verify
// surface synchronization metrics.
class InitialWebUIWindowMetricsManagerSurfaceSyncTest
    : public InitialWebUIWindowMetricsManagerTest {
 public:
  void SetUp() override {
    InitialWebUIWindowMetricsManagerTest::SetUp();
    scoped_feature_list_.InitAndEnableFeature(
        blink::features::kInitialWebUISurfaceSync);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

TEST_F(InitialWebUIWindowMetricsManagerSurfaceSyncTest,
       RecordsReloadButtonSyncStatusWhenReloadButtonPaintsFirst) {
  InitialWebUIWindowMetricsManager::ResetForTesting();
  const base::TimeTicks start_time = base::TimeTicks::Now();
  InitialWebUIWindowMetricsManager manager(&browser_window_);
  base::HistogramTester tester;

  // Reload button paints before browser window.
  manager.OnReloadButtonFirstPaint(start_time + base::Milliseconds(10),
                                   /*is_startup=*/true);
  manager.OnBrowserWindowFirstPresentation(start_time + base::Milliseconds(20));

  VerifySurfaceSyncMetrics(
      tester, initial_webui::SurfaceSyncResult::kPaintedByBrowserPresentation);
}

TEST_F(InitialWebUIWindowMetricsManagerSurfaceSyncTest,
       RecordsReloadButtonSyncStatusWhenBrowserPaintsFirst) {
  InitialWebUIWindowMetricsManager::ResetForTesting();
  const base::TimeTicks start_time = base::TimeTicks::Now();
  InitialWebUIWindowMetricsManager manager(&browser_window_);
  base::HistogramTester tester;

  // Browser window presents before reload button paints.
  manager.OnBrowserWindowFirstPresentation(start_time + base::Milliseconds(20));

  // Reload button paints 50ms later.
  manager.OnReloadButtonFirstPaint(start_time + base::Milliseconds(70),
                                   /*is_startup=*/true);

  VerifySurfaceSyncMetrics(
      tester,
      initial_webui::SurfaceSyncResult::kPaintedAfterBrowserPresentation,
      base::Milliseconds(50));
}

TEST_F(InitialWebUIWindowMetricsManagerSurfaceSyncTest,
       RecordsClosedBeforePaintWhenWindowCloses) {
  InitialWebUIWindowMetricsManager::ResetForTesting();
  const base::TimeTicks start_time = base::TimeTicks::Now();
  base::HistogramTester tester;

  {
    InitialWebUIWindowMetricsManager manager(&browser_window_);
    manager.OnBrowserWindowFirstPresentation(start_time +
                                             base::Milliseconds(20));
    // Window closes before reload button paints.
  }

  VerifySurfaceSyncMetrics(
      tester,
      initial_webui::SurfaceSyncResult::kClosedAfterBrowserPresentation);
}

// Verifies that when the reload button renderer process terminates after
// browser window presentation but before reload button paint, surface sync
// records `kRenderProcessGoneAfterBrowserPresentation`.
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

  tester.ExpectUniqueSample(kSurfaceSyncResultHistogram,
                            initial_webui::SurfaceSyncResult::
                                kRenderProcessGoneAfterBrowserPresentation,
                            1);
}

// Verifies that closing a browser window before its first presentation
// records `kClosedBeforeBrowserPresentation`.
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
      initial_webui::SurfaceSyncResult::kClosedBeforeBrowserPresentation, 1);
}

// Verifies that a renderer crash before browser window presentation records
// `kRenderProcessGoneBeforeBrowserPresentation` even if the window subsequently
// presents.
TEST_F(InitialWebUIWindowMetricsManagerTest,
       RecordsRenderProcessGoneBeforeBrowserPresentation) {
  base::test::ScopedFeatureList feature_list(
      blink::features::kInitialWebUISurfaceSync);
  InitialWebUIWindowMetricsManager::ResetForTesting();
  base::HistogramTester tester;

  InitialWebUIWindowMetricsManager manager(&browser_window_);
  manager.OnReloadButtonRenderProcessGone();
  manager.OnBrowserWindowFirstPresentation(base::TimeTicks::Now());

  tester.ExpectUniqueSample(kSurfaceSyncResultHistogram,
                            initial_webui::SurfaceSyncResult::
                                kRenderProcessGoneBeforeBrowserPresentation,
                            1);
}

TEST_F(InitialWebUIWindowMetricsManagerTest, IgnoresNullPresentationTimestamp) {
  InitialWebUIWindowMetricsManager::ResetForTesting();
  const base::TimeTicks start_time = base::TimeTicks::Now();
  base::HistogramTester tester;

  InitialWebUIWindowMetricsManager manager(&browser_window_);
  manager.SetWindowCreationInfo(
      initial_webui::NewWindowCreationSource::kNewEmptyWindow, start_time);
  manager.SkipStartupForTesting();

  // Null timestamp presentation is ignored.
  manager.OnBrowserWindowFirstPresentation(base::TimeTicks());
  tester.ExpectTotalCount(
      "InitialWebUI.NewWindow.AllSources.WithoutExistingWindow.BrowserWindow."
      "FirstPaint.FromConstructor3",
      0);

  // Subsequent valid presentation is recorded.
  const base::TimeTicks presentation_time = start_time + base::Milliseconds(30);
  manager.OnBrowserWindowFirstPresentation(presentation_time);
  tester.ExpectUniqueTimeSample(
      "InitialWebUI.NewWindow.AllSources.WithoutExistingWindow.BrowserWindow."
      "FirstPaint.FromConstructor3",
      base::Milliseconds(30), 1);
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
  tester.ExpectTotalCount(
      "InitialWebUI.Startup.BrowserWindowToReloadButton.FirstPaintGap", 0);

  // Subsequent valid paint records the expected unique metric values.
  manager.OnReloadButtonFirstPaint(start_time + base::Milliseconds(50),
                                   /*is_startup=*/true);
  tester.ExpectUniqueTimeSample(
      "InitialWebUI.Startup.BrowserWindowToReloadButton.FirstPaintGap",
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
    manager.SetWindowCreationInfo(
        initial_webui::NewWindowCreationSource::kLaunch,
        base::TimeTicks::Now());
    manager.OnBrowserWindowShowRequested(base::TimeTicks::Now());
    manager.OnBrowserWindowFirstPresentation(base::TimeTicks::Now());
    manager.OnReloadButtonFirstPaint(base::TimeTicks::Now(),
                                     /*is_startup=*/false);
  }

  ExpectNoSurfaceSyncMetrics(tester);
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
  manager.SetWindowCreationInfo(
      initial_webui::NewWindowCreationSource::kSessionRestore, start_time);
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
  manager.SetWindowCreationInfo(
      initial_webui::NewWindowCreationSource::kSessionRestore, start_time);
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
        initial_webui::NewWindowCreationSource::kSessionRestore, start_time);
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
      initial_webui::SurfaceSyncResult::kPaintedByBrowserPresentation, 1);
  tester.ExpectBucketCount(kSurfaceSyncResultHistogram,
                           initial_webui::SurfaceSyncResult::
                               kRenderProcessGoneAfterBrowserPresentation,
                           0);
}

// Verifies that newly created non-startup browser windows record surface sync
// metrics identically to startup windows when startup metrics are skipped.
TEST_F(InitialWebUIWindowMetricsManagerSurfaceSyncTest,
       RecordsReloadButtonSyncMetricsForNewWindow) {
  InitialWebUIWindowMetricsManager::ResetForTesting();
  const base::TimeTicks start_time = base::TimeTicks::Now();
  InitialWebUIWindowMetricsManager manager(&browser_window_);
  manager.SetWindowCreationInfo(
      initial_webui::NewWindowCreationSource::kNewEmptyWindow, start_time);
  manager.SkipStartupForTesting();
  base::HistogramTester tester;

  // Browser window presents before reload button paints for a newly created
  // window.
  manager.OnBrowserWindowFirstPresentation(start_time + base::Milliseconds(20));
  manager.OnReloadButtonFirstPaint(start_time + base::Milliseconds(70),
                                   /*is_startup=*/false);

  VerifySurfaceSyncMetrics(
      tester,
      initial_webui::SurfaceSyncResult::kPaintedAfterBrowserPresentation,
      base::Milliseconds(50));
}

TEST_F(InitialWebUIWindowMetricsManagerSurfaceSyncTest,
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

  VerifySurfaceSyncMetrics(tester,
                           initial_webui::SurfaceSyncResult::
                               kRenderProcessGoneAfterBrowserPresentation);
}

TEST_F(InitialWebUIWindowMetricsManagerSurfaceSyncTest,
       RecordsPaintedByBrowserPresentationWhenPaintIsNotLater) {
  InitialWebUIWindowMetricsManager::ResetForTesting();
  const base::TimeTicks start_time = base::TimeTicks::Now();
  InitialWebUIWindowMetricsManager manager(&browser_window_);
  base::HistogramTester tester;

  // Browser window presents at t=50ms.
  manager.OnBrowserWindowFirstPresentation(start_time + base::Milliseconds(50));

  // Reload button paint IPC arrives at t=60ms, but with monotonic timestamp of
  // t=40ms (Blink painted prior to presentation feedback delivery).
  manager.OnReloadButtonFirstPaint(start_time + base::Milliseconds(40),
                                   /*is_startup=*/true);

  VerifySurfaceSyncMetrics(
      tester, initial_webui::SurfaceSyncResult::kPaintedByBrowserPresentation);
}

// Verifies that when `blink::features::kInitialWebUISurfaceSync` is disabled,
// neither `InitialWebUI.ReloadButton.SurfaceSync.Result` nor
// `InitialWebUI.ReloadButton.SurfaceSync.TimeToPaintAfterBrowserPresentation`
// is emitted.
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
}

TEST_F(InitialWebUIWindowMetricsManagerTest,
       TestCreationSourceSkipsNewWindowMetrics) {
  InitialWebUIWindowMetricsManager::ResetForTesting();
  const base::TimeTicks start_time = base::TimeTicks::Now();
  base::HistogramTester tester;

  {
    InitialWebUIWindowMetricsManager manager(&browser_window_);
    manager.SetWindowCreationInfo(initial_webui::NewWindowCreationSource::kTest,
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
    manager.SetWindowCreationInfo(initial_webui::NewWindowCreationSource::kTest,
                                  start_time);
    manager.SkipStartupForTesting();
    manager.OnBrowserWindowShowRequested(start_time + base::Milliseconds(10));
  }

  EXPECT_TRUE(
      tester.GetTotalCountsForPrefix("InitialWebUI.NewWindow.").empty());
}

// Verifies that a window created in fullscreen skips metrics from construction
// when its toolbar is hidden in fullscreen.
TEST_F(InitialWebUIWindowMetricsManagerTest,
       SkipsLatencyMetricsWhenWindowCreatedFullscreen) {
  BrowserWindowCreateParams create_params(profile_, false);
  create_params.initial_show_state = ui::mojom::WindowShowState::kFullscreen;
  BrowserInitState init_state(std::move(create_params),
                              unowned_user_data_host_);
  const base::TimeTicks t = base::TimeTicks::Now();
  auto run_window = [&](bool expect_skip) {
    base::HistogramTester tester;
    {
      InitialWebUIWindowMetricsManager manager(&browser_window_);
      EXPECT_EQ(expect_skip, manager.should_skip_latency_metrics());
      manager.SetWindowCreationInfo(
          initial_webui::NewWindowCreationSource::kSessionRestore, t);
      manager.SkipStartupForTesting();
      manager.InitPostWindowConstruction();
      manager.OnBrowserWindowShowRequested(t + base::Milliseconds(10));
      manager.OnBrowserWindowFirstPresentation(t + kTestLatency);
      manager.TearDownPreBrowserWindowDestruction();
    }
    EXPECT_EQ(expect_skip,
              tester.GetTotalCountsForPrefix("InitialWebUI.").empty());
  };

#if BUILDFLAG(IS_MAC)
  profile_.GetPrefs()->SetBoolean(prefs::kShowFullscreenToolbar, true);
  run_window(/*expect_skip=*/false);
  profile_.GetPrefs()->SetBoolean(prefs::kShowFullscreenToolbar, false);
#endif
  run_window(/*expect_skip=*/true);
}

// Verifies runtime hidden-toolbar detection across fullscreen entry/exit,
// `WindowFeatureController`, and (on macOS) `kShowFullscreenToolbar`.
TEST_F(InitialWebUIWindowMetricsManagerTest,
       HiddenToolbarBeforeFirstPaintSkipsMetrics) {
  base::test::ScopedFeatureList feature_list(
      blink::features::kInitialWebUISurfaceSync);
#if BUILDFLAG(IS_MAC)
  profile_.GetPrefs()->SetBoolean(prefs::kShowFullscreenToolbar, false);
#endif

  FakeExclusiveAccessContext ea_context(&profile_);
  ExclusiveAccessManager ea_manager(&browser_window_, &ea_context, nullptr,
                                    nullptr);
  testing::NiceMock<ui::MockBaseWindow> test_window;
  bool is_fullscreen = false;
  EXPECT_CALL(test_window, IsFullscreen()).WillRepeatedly([&]() {
    return is_fullscreen;
  });
  EXPECT_CALL(browser_window_, GetWindow())
      .WillRepeatedly(testing::Return(&test_window));

  const base::TimeTicks t = base::TimeTicks::Now();
  constexpr base::TimeDelta d = base::Milliseconds(20);
  auto set_fs = [&](bool fs, bool notify = false) {
    is_fullscreen = fs;
    ea_context.set_is_fullscreen(fs);
    if (notify) {
      base::RunLoop run_loop;
      base::CallbackListSubscription quit_sub =
          ea_manager.fullscreen_controller()->RegisterOnFullscreenStateChanged(
              run_loop.QuitClosure());
      ea_manager.fullscreen_controller()->WindowFullscreenStateChanged();
      run_loop.Run();
    }
  };
  auto init = [&](InitialWebUIWindowMetricsManager& m) {
    m.SetWindowCreationInfo(
        initial_webui::NewWindowCreationSource::kNewEmptyWindow, t);
    m.SkipStartupForTesting();
    m.InitPostWindowConstruction();
  };
  auto expect_skipped = [&](auto before_lifecycle) {
    base::HistogramTester tester;
    {
      InitialWebUIWindowMetricsManager m(&browser_window_);
      init(m);
      before_lifecycle(m);
      EXPECT_TRUE(m.should_skip_latency_metrics());
      m.OnBrowserWindowShowRequested(t + d);
      m.OnBrowserWindowFirstPresentation(t + 2 * d);
      m.OnReloadButtonFirstPaint(t + 3 * d, false);
      m.OnReloadButtonFirstContentfulPaint(t + 4 * d, false);
      m.TearDownPreBrowserWindowDestruction();
    }
    EXPECT_TRUE(tester.GetTotalCountsForPrefix("InitialWebUI.").empty());
  };

  // Fullscreen before presentation skips all metrics even after exiting.
  set_fs(true);
  expect_skipped([&](auto&) { set_fs(false); });

  // Fullscreen via `FullscreenController` while unpainted latches skip.
  set_fs(false);
  {
    base::HistogramTester tester;
    {
      InitialWebUIWindowMetricsManager m(&browser_window_);
      init(m);
      m.OnBrowserWindowFirstPresentation(t + d);
      EXPECT_FALSE(m.should_skip_latency_metrics());
      set_fs(true, /*notify=*/true);
      EXPECT_TRUE(m.should_skip_latency_metrics());
      set_fs(false);
      m.OnReloadButtonFirstPaint(t + 2 * d, false);
      m.TearDownPreBrowserWindowDestruction();
    }
    EXPECT_TRUE(
        tester.GetTotalCountsForPrefix("InitialWebUI.ReloadButton.").empty());
  }

  // Fullscreen entered between FP and FCP skips FCP while preserving already
  // recorded FP and SurfaceSync metrics.
  set_fs(false);
  {
    base::HistogramTester tester;
    InitialWebUIWindowMetricsManager m(&browser_window_);
    init(m);
    m.OnBrowserWindowFirstPresentation(t + d);
    m.OnReloadButtonFirstPaint(t + 2 * d, false);
    set_fs(true, /*notify=*/true);
    EXPECT_TRUE(m.should_skip_latency_metrics());
    set_fs(false);
    m.OnReloadButtonFirstContentfulPaint(t + 3 * d, false);
    m.TearDownPreBrowserWindowDestruction();
    VerifySurfaceSyncMetrics(
        tester,
        initial_webui::SurfaceSyncResult::kPaintedAfterBrowserPresentation, d);
    tester.ExpectTotalCount(
        "InitialWebUI.NewWindow.AllSources.WithoutExistingWindow."
        "ReloadButton.FirstContentfulPaint.FromConstructor3",
        0);
  }

  // Fullscreen entered after all initial paints (including FCP) is a no-op.
  set_fs(false);
  {
    base::HistogramTester tester;
    InitialWebUIWindowMetricsManager m(&browser_window_);
    init(m);
    m.OnBrowserWindowFirstPresentation(t + d);
    m.OnReloadButtonFirstPaint(t + 2 * d, false);
    m.OnReloadButtonFirstContentfulPaint(t + 2 * d, false);
    set_fs(true, /*notify=*/true);
    m.TearDownPreBrowserWindowDestruction();
    EXPECT_FALSE(m.should_skip_latency_metrics());
    VerifySurfaceSyncMetrics(
        tester,
        initial_webui::SurfaceSyncResult::kPaintedAfterBrowserPresentation, d);
  }

  // Fullscreen entered before `BrowserDidClose` suppresses close metrics even
  // before `PostFullscreenChangeNotification()` runs, while `GetWindow()` is
  // still alive. Subsequent teardown with `GetWindow()` already nulled is safe.
  set_fs(false);
  {
    base::HistogramTester tester;
    base::RepeatingCallbackList<void(BrowserWindowInterface*)> close_callbacks;
    EXPECT_CALL(browser_window_, RegisterBrowserDidClose(testing::_))
        .WillRepeatedly(
            [&](auto cb) { return close_callbacks.Add(std::move(cb)); });
    {
      InitialWebUIWindowMetricsManager m(&browser_window_);
      init(m);
      m.OnBrowserWindowFirstPresentation(t + d);
      is_fullscreen = true;
      close_callbacks.Notify(&browser_window_);
      EXPECT_TRUE(m.should_skip_latency_metrics());
      EXPECT_CALL(browser_window_, GetWindow())
          .WillRepeatedly(testing::Return(nullptr));
      m.TearDownPreBrowserWindowDestruction();
    }
    ExpectNoSurfaceSyncMetrics(tester);
    EXPECT_CALL(browser_window_, GetWindow())
        .WillRepeatedly(testing::Return(&test_window));
    EXPECT_CALL(browser_window_, RegisterBrowserDidClose(testing::_))
        .WillRepeatedly([](auto) { return base::CallbackListSubscription(); });
  }

  // `TearDownPreBrowserWindowDestruction()` on an unpainted non-skipped window
  // when `GetWindow()` is already `nullptr` does not query
  // `ExclusiveAccessContext::IsFullscreen()` or crash, and stops further
  // hidden-toolbar checks.
  set_fs(false);
  {
    InitialWebUIWindowMetricsManager m(&browser_window_);
    init(m);
    EXPECT_CALL(browser_window_, GetWindow())
        .WillRepeatedly(testing::Return(nullptr));
    ea_context.set_is_fullscreen(true);
    m.TearDownPreBrowserWindowDestruction();
    EXPECT_FALSE(m.ShouldSkipLatencyMetrics());
    EXPECT_FALSE(m.should_skip_latency_metrics());
    EXPECT_CALL(browser_window_, GetWindow())
        .WillRepeatedly(testing::Return(&test_window));
  }

  // `WindowFeatureController` hiding the toolbar skips all metrics.
  set_fs(false);
  {
    BrowserWindowFullscreenController fs_controller(browser_window_);
    fs_controller.set_should_hide_ui_for_fullscreen_for_testing(true);
    WindowFeatureController feature_controller(
        &fs_controller, nullptr, BrowserWindowInterface::Type::TYPE_NORMAL,
        false, unowned_user_data_host_);
    expect_skipped([](auto&) {});
  }

#if BUILDFLAG(IS_MAC)
  // Toggling `prefs::kShowFullscreenToolbar` off before first paint skips.
  profile_.GetPrefs()->SetBoolean(prefs::kShowFullscreenToolbar, true);
  set_fs(true);
  expect_skipped([&](auto& m) {
    EXPECT_FALSE(m.should_skip_latency_metrics());
    profile_.GetPrefs()->SetBoolean(prefs::kShowFullscreenToolbar, false);
  });

  // `--kiosk` hides the toolbar in fullscreen even with always-show enabled.
  profile_.GetPrefs()->SetBoolean(prefs::kShowFullscreenToolbar, true);
  set_fs(true);
  {
    base::test::ScopedCommandLine scoped_command_line;
    scoped_command_line.GetProcessCommandLine()->AppendSwitch(
        switches::kKioskMode);
    expect_skipped([](auto&) {});
  }
#endif
}
