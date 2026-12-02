// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/default_browser/visual_guided_setter_controller_win.h"

#include <windows.h>

#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/process/launch.h"
#include "base/process/process.h"
#include "base/run_loop.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/thread_pool/thread_pool_instance.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/multiprocess_test.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_timeouts.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "base/win/message_window.h"
#include "chrome/browser/default_browser/default_browser_features.h"
#include "chrome/browser/default_browser/win/settings_row_locator_win.h"
#include "chrome/browser/default_browser/win/settings_window_finder_win.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/views/chrome_views_test_base.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "testing/multiprocess_func_list.h"
#include "ui/display/win/screen_win.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/views/widget/widget.h"
#include "url/gurl.h"

namespace {

base::Process OpenCurrentProcess() {
  return base::Process::OpenWithAccess(
      ::GetCurrentProcessId(), PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE);
}

// Stands in for a Settings process that has gone away.
MULTIPROCESS_TEST_MAIN(VisualGuidedSetterExitedSettingsProcess) {
  return 0;
}

// Leaves every message to ::DefWindowProc().
bool IgnoreMessage(UINT, WPARAM, LPARAM, LRESULT*) {
  return false;
}

// Whether a WM_CLOSE was posted to `hwnd`. Removes it, so it is never handled.
bool TakePostedClose(HWND hwnd) {
  MSG msg;
  return ::PeekMessage(&msg, hwnd, WM_CLOSE, WM_CLOSE, PM_REMOVE) != 0;
}

class TestSettingsWindowFinderWin : public SettingsWindowFinderWin {
 public:
  TestSettingsWindowFinderWin() = default;

  TestSettingsWindowFinderWin(const TestSettingsWindowFinderWin&) = delete;
  TestSettingsWindowFinderWin& operator=(const TestSettingsWindowFinderWin&) =
      delete;

  ~TestSettingsWindowFinderWin() override = default;

  void Start(base::TimeDelta timeout,
             WindowFoundCallback on_found,
             base::OnceClosure on_timeout) override {
    timeout_ = timeout;
    on_found_ = std::move(on_found);
    on_timeout_ = std::move(on_timeout);
    ++start_called_count_;
  }

  void Stop() override {
    ++stop_called_count_;
    on_found_.Reset();
    on_timeout_.Reset();
  }

  void StartObservingLocationChanges(
      HWND settings_hwnd,
      WindowResizedCallback on_resized) override {
    observed_hwnd_ = settings_hwnd;
    on_resized_ = std::move(on_resized);
    ++start_observing_called_count_;
  }

  void StopObservingLocationChanges() override {
    ++stop_observing_called_count_;
    observed_hwnd_ = nullptr;
    on_resized_.Reset();
    on_move_size_.Reset();
  }

  void SetMoveSizeCallback(WindowMoveSizeCallback on_move_size) override {
    on_move_size_ = std::move(on_move_size);
  }

  // Delivers `hwnd` as the Settings window, or the timeout when it is null.
  void TriggerFound(HWND hwnd, base::Process process = OpenCurrentProcess()) {
    if (hwnd) {
      if (on_found_) {
        std::move(on_found_).Run(hwnd, std::move(process));
      }
    } else {
      if (on_timeout_) {
        std::move(on_timeout_).Run();
      }
    }
  }

  void TriggerResized() {
    if (on_resized_) {
      on_resized_.Run();
    }
  }

  // Simulates the user grabbing (true) or releasing (false) the window.
  void TriggerMoveSize(bool in_progress) {
    if (on_move_size_) {
      on_move_size_.Run(in_progress);
    }
  }

  int start_called_count() const { return start_called_count_; }
  int stop_called_count() const { return stop_called_count_; }
  int start_observing_called_count() const {
    return start_observing_called_count_;
  }
  int stop_observing_called_count() const {
    return stop_observing_called_count_;
  }
  base::TimeDelta timeout() const { return timeout_; }

 private:
  WindowFoundCallback on_found_;
  base::OnceClosure on_timeout_;
  WindowResizedCallback on_resized_;
  WindowMoveSizeCallback on_move_size_;
  HWND observed_hwnd_ = nullptr;
  base::TimeDelta timeout_;
  int start_called_count_ = 0;
  int stop_called_count_ = 0;
  int start_observing_called_count_ = 0;
  int stop_observing_called_count_ = 0;
};

// Captures measurement requests so a test can answer them by hand. Overriding
// Measure() means no service process is ever launched.
class TestSettingsRowLocatorWin : public SettingsRowLocatorWin {
 public:
  void Measure(HWND settings_hwnd,
               base::Process settings_process,
               MeasurementCallback callback) override {
    ++measure_count_;
    pending_ = std::move(callback);
  }

  int measure_count() const { return measure_count_; }
  bool has_pending() const { return !pending_.is_null(); }

  void Answer(SettingsRowLocatorWin::Result result) {
    ASSERT_FALSE(pending_.is_null());
    std::move(pending_).Run(std::move(result));
  }

  base::WeakPtr<TestSettingsRowLocatorWin> GetWeakPtr() {
    return weak_ptr_factory_.GetWeakPtr();
  }

 private:
  MeasurementCallback pending_;
  int measure_count_ = 0;
  base::WeakPtrFactory<TestSettingsRowLocatorWin> weak_ptr_factory_{this};
};

class TestVisualGuidedSetterControllerWin
    : public VisualGuidedSetterControllerWin {
 public:
  explicit TestVisualGuidedSetterControllerWin(views::Widget* parent_widget)
      : VisualGuidedSetterControllerWin(parent_widget) {}

  void SetAnchorRect(const std::optional<gfx::Rect>& anchor_rect) {
    anchor_rect_ = anchor_rect;
  }

  void SetSettingsWindowValid(bool valid) { settings_window_valid_ = valid; }
  void SetSettingsWindowClosed(bool closed) {
    settings_window_closed_ = closed;
  }
  void SetChromeWindowActive(bool active) { chrome_window_active_ = active; }
  void SetDpiCompatible(bool compatible) { dpi_compatible_ = compatible; }
  // Fakes IsValidSettingsProcess() from now on. Until a test calls this, the
  // real check runs.
  void SetSettingsProcessValid(bool valid) { settings_process_valid_ = valid; }

  void CloseSettingsWindow() override { close_settings_window_called_ = true; }
  bool close_settings_window_called() const {
    return close_settings_window_called_;
  }

  const std::vector<gfx::Rect>& applied_rects() const { return applied_rects_; }
  void clear_applied_rects() { applied_rects_.clear(); }

  const std::vector<HWND>& applied_z_orders() const {
    return applied_z_orders_;
  }
  void clear_applied_z_orders() { applied_z_orders_.clear(); }

  void set_run_loop_quit_closure(base::OnceClosure closure) {
    run_loop_quit_closure_ = std::move(closure);
  }

  TestSettingsWindowFinderWin* test_finder() const { return test_finder_; }

  static constexpr gfx::Rect kTestDockedRect{1200, 300, 600, 220};

  // VisualGuidedSetterControllerWin:
  bool IsSettingsWindowAlive() const override {
    return settings_hwnd_for_testing() != nullptr;
  }
  bool IsSettingsWindowValid() const override {
    return settings_window_valid_ && IsSettingsWindowAlive();
  }
  bool IsSettingsWindowClosed() const override {
    return settings_window_closed_;
  }

  std::optional<gfx::Rect> GetAnchorRectScreen() const override {
    return anchor_rect_;
  }

  void ApplySettingsRectAndZOrder(const gfx::Rect& target_rect,
                                  HWND insert_after) override {
    applied_rects_.push_back(target_rect);
    applied_z_orders_.push_back(insert_after);
    if (run_loop_quit_closure_) {
      std::move(run_loop_quit_closure_).Run();
    }
  }

  bool IsChromeWindowActive() const override { return chrome_window_active_; }
  void LaunchSettings() override {}

  // Simulates the asynchronous reply of the real LaunchSettings(), which
  // posts ShellUtil::ShowMakeChromeDefaultSystemUI() to a COM STA task runner
  // and replies with its result on the UI sequence.
  void SimulateLaunchSettingsResult(bool succeeded) {
    OnLaunchSettingsResult(succeeded);
  }

  std::unique_ptr<SettingsWindowFinderWin> CreateSettingsWindowFinder()
      override {
    auto finder = std::make_unique<TestSettingsWindowFinderWin>();
    test_finder_ = finder.get();
    return finder;
  }

  std::unique_ptr<SettingsRowLocatorWin> CreateSettingsRowLocator() override {
    auto locator = std::make_unique<TestSettingsRowLocatorWin>();
    test_locator_ = locator->GetWeakPtr();
    return locator;
  }

  // Null until the first measurement, and again once the controller has
  // dropped the locator.
  TestSettingsRowLocatorWin* test_locator() const {
    return test_locator_.get();
  }

  // Runs what the debounce timer would run, without waiting it out, and lets
  // the request reach the locator: the handle is opened on the thread pool
  // first, so this flushes the pool and then the reply posted back here.
  void TriggerRowMeasurement() {
    MeasureRowNow();
    base::ThreadPoolInstance::Get()->FlushForTesting();
    base::RunLoop run_loop;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }

  bool IsDpiCompatibleForDocking(HWND hwnd,
                                 const gfx::Rect& target_rect) const override {
    return dpi_compatible_;
  }

  bool IsValidSettingsProcess(HWND hwnd) const override {
    if (settings_process_valid_.has_value()) {
      return *settings_process_valid_;
    }
    return VisualGuidedSetterControllerWin::IsValidSettingsProcess(hwnd);
  }

  void ShowOverlayArrow(const gfx::Point& start,
                        const gfx::Point& end) override {
    ++show_overlay_count_;
  }
  void HideOverlayArrow() override { ++hide_overlay_count_; }
  std::optional<gfx::Rect> GetSettingsWindowScreenRect() const override {
    return settings_window_rect_;
  }
  std::optional<gfx::Rect> GetSettingsWindowClientScreenRect() const override {
    return settings_client_rect_;
  }
  // Where the fake Settings window is; by default somewhere other than the
  // docked rect, as a window the async layout has not yet moved.
  void set_settings_window_rect(std::optional<gfx::Rect> rect) {
    settings_window_rect_ = std::move(rect);
  }
  void set_settings_client_rect(std::optional<gfx::Rect> rect) {
    settings_client_rect_ = std::move(rect);
  }
  int show_overlay_count() const { return show_overlay_count_; }
  int hide_overlay_count() const { return hide_overlay_count_; }
  void clear_overlay_counts() {
    show_overlay_count_ = 0;
    hide_overlay_count_ = 0;
  }

  gfx::Rect ComputeDockedSettingsRect() const override { return docked_rect_; }

  // Where the next layout will ask the Settings window to go. Defaults to a
  // rect wide enough for the "Default apps" page to lay out predictably.
  void set_docked_rect(const gfx::Rect& rect) { docked_rect_ = rect; }

  // Fake ::IsIconic() / ::IsZoomed(), for the Chrome window and the latched
  // Settings window.
  void set_chrome_minimized(bool minimized) { chrome_minimized_ = minimized; }
  void set_settings_minimized(bool minimized) {
    settings_minimized_ = minimized;
  }
  void set_settings_maximized(bool maximized) {
    settings_maximized_ = maximized;
  }
  bool IsWindowMinimized(HWND hwnd) const override {
    return hwnd == settings_hwnd_for_testing() ? settings_minimized_
                                               : chrome_minimized_;
  }
  bool IsWindowMaximized(HWND hwnd) const override {
    return hwnd == settings_hwnd_for_testing() && settings_maximized_;
  }

 private:
  int show_overlay_count_ = 0;
  int hide_overlay_count_ = 0;
  std::optional<gfx::Rect> anchor_rect_;

  bool settings_window_valid_ = true;
  bool settings_window_closed_ = false;
  bool chrome_window_active_ = true;
  bool dpi_compatible_ = true;
  std::optional<bool> settings_process_valid_;
  bool close_settings_window_called_ = false;
  gfx::Rect docked_rect_ = kTestDockedRect;
  bool chrome_minimized_ = false;
  bool settings_minimized_ = false;
  bool settings_maximized_ = false;
  std::optional<gfx::Rect> settings_window_rect_ =
      gfx::Rect(1000, 300, 800, 600);
  std::optional<gfx::Rect> settings_client_rect_;
  std::vector<gfx::Rect> applied_rects_;
  std::vector<HWND> applied_z_orders_;
  base::OnceClosure run_loop_quit_closure_;
  mutable raw_ptr<TestSettingsWindowFinderWin> test_finder_ = nullptr;
  base::WeakPtr<TestSettingsRowLocatorWin> test_locator_;
};

// Routes the window-state predicates back to the REAL implementations and
// fakes the low-level Win32 probes underneath.
class WindowStateTestControllerWin
    : public TestVisualGuidedSetterControllerWin {
 public:
  explicit WindowStateTestControllerWin(views::Widget* parent_widget)
      : TestVisualGuidedSetterControllerWin(parent_widget) {}

  bool IsSettingsWindowAlive() const override {
    return VisualGuidedSetterControllerWin::IsSettingsWindowAlive();
  }

  bool IsSettingsWindowValid() const override {
    return VisualGuidedSetterControllerWin::IsSettingsWindowValid();
  }

  bool IsSettingsWindowClosed() const override {
    return VisualGuidedSetterControllerWin::IsSettingsWindowClosed();
  }

  // Fake probes.
  void set_settings_probe_hwnd(HWND hwnd) { settings_probe_hwnd_ = hwnd; }
  void set_settings_alive(bool value) { settings_alive_ = value; }
  void set_settings_on_screen(bool value) { settings_on_screen_ = value; }
  void set_settings_cloaked(bool value) { settings_cloaked_ = value; }
  void set_settings_minimized(bool value) { settings_minimized_ = value; }
  void set_chrome_cloaked(bool value) { chrome_cloaked_ = value; }

  bool IsWindowAlive(HWND hwnd) const override {
    return hwnd == settings_probe_hwnd_ ? settings_alive_ : true;
  }
  bool IsWindowOnScreen(HWND hwnd) const override {
    return hwnd == settings_probe_hwnd_ ? settings_on_screen_ : true;
  }
  bool IsWindowCloaked(HWND hwnd) const override {
    return hwnd == settings_probe_hwnd_ ? settings_cloaked_ : chrome_cloaked_;
  }
  bool IsWindowMinimized(HWND hwnd) const override {
    return hwnd == settings_probe_hwnd_ ? settings_minimized_ : false;
  }

  bool settings_window_closed() const { return IsSettingsWindowClosed(); }
  bool settings_window_valid() const { return IsSettingsWindowValid(); }

 private:
  HWND settings_probe_hwnd_ = nullptr;
  bool settings_alive_ = true;
  bool settings_on_screen_ = true;
  bool settings_cloaked_ = false;
  bool settings_minimized_ = false;
  bool chrome_cloaked_ = false;
};

class SettingsProcessTestControllerWin
    : public TestVisualGuidedSetterControllerWin {
 public:
  explicit SettingsProcessTestControllerWin(views::Widget* parent_widget)
      : TestVisualGuidedSetterControllerWin(parent_widget) {}

  using VisualGuidedSetterControllerWin::IsValidSettingsProcess;

  void CloseSettingsWindow() override {
    VisualGuidedSetterControllerWin::CloseSettingsWindow();
  }
};

}  // namespace

class VisualGuidedSetterControllerWinTest : public ChromeViewsTestBase {
 protected:
  VisualGuidedSetterControllerWinTest() {
    scoped_feature_list_.InitAndEnableFeature(
        default_browser::kVisualGuidedSetterDocking);
  }

  void SetUp() override {
    ChromeViewsTestBase::SetUp();
    widget_ = CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
    widget_->Show();

    profile_ = std::make_unique<TestingProfile>();
    web_contents_ = content::WebContentsTester::CreateTestWebContents(
        profile_.get(), nullptr);
    content::WebContentsTester::For(web_contents_.get())
        ->SetLastCommittedURL(GURL("chrome://default-browser"));

    controller_ =
        std::make_unique<TestVisualGuidedSetterControllerWin>(widget_.get());
    controller_->SetWebContents(web_contents_.get());

    gfx::Rect anchor(400, 300, 600, 400);
    controller_->SetAnchorRect(anchor);
    controller_->SetAnchorRectInWebUi(gfx::Rect(0, 0, 600, 400));
  }

  void TearDown() override {
    controller_.reset();
    web_contents_.reset();
    profile_.reset();
    widget_.reset();
    ChromeViewsTestBase::TearDown();
  }

  // What the controller reports for a docked window whose client area is at
  // `client_screen_px`: the page's coordinate space, which is DIP relative to
  // the WebUI viewport.
  gfx::Rect ExpectedDockedBounds(const gfx::Rect& client_screen_px) const {
    gfx::Rect bounds = display::win::GetScreenWin()->ScreenToDIPRect(
        nullptr, client_screen_px);
    bounds.Offset(-web_contents_->GetViewBounds().OffsetFromOrigin());
    return bounds;
  }

  std::unique_ptr<WindowStateTestControllerWin> MakeWindowStateController() {
    auto controller =
        std::make_unique<WindowStateTestControllerWin>(widget_.get());
    controller->SetWebContents(web_contents_.get());
    controller->SetAnchorRect(gfx::Rect(400, 300, 600, 400));
    controller->SetAnchorRectInWebUi(gfx::Rect(0, 0, 600, 400));
    return controller;
  }

  std::unique_ptr<SettingsProcessTestControllerWin>
  MakeSettingsProcessController() {
    auto controller =
        std::make_unique<SettingsProcessTestControllerWin>(widget_.get());
    controller->SetWebContents(web_contents_.get());
    controller->SetAnchorRect(gfx::Rect(400, 300, 600, 400));
    controller->SetAnchorRectInWebUi(gfx::Rect(0, 0, 600, 400));
    return controller;
  }

  base::test::ScopedFeatureList scoped_feature_list_;
  content::RenderViewHostTestEnabler rvh_test_enabler_;
  std::unique_ptr<TestingProfile> profile_;
  std::unique_ptr<content::WebContents> web_contents_;
  std::unique_ptr<views::Widget> widget_;
  std::unique_ptr<TestVisualGuidedSetterControllerWin> controller_;
};

// Measuring the row costs a cross-process tree walk each time, so the flow
// only keeps paying for it while it is working.
class VisualGuidedSetterMeasuredArrowTest
    : public VisualGuidedSetterControllerWinTest {
 protected:
  using FailureReason = SettingsRowLocatorWin::FailureReason;

  void SetUp() override {
    VisualGuidedSetterControllerWinTest::SetUp();
    // A real window of this process, so the controller's own window and
    // process checks pass.
    settings_window_.emplace();
    ASSERT_TRUE(settings_window_->Create(base::BindRepeating(
        [](UINT, WPARAM, LPARAM, LRESULT*) { return false; })));
  }

  // Starts the flow with a Settings window found, which is what the layout
  // pass needs before it will ask for a measurement.
  void StartWithSettingsWindow() {
    controller_->Start();
    controller_->test_finder()->TriggerFound(settings_window_->hwnd());
  }

  void MeasureAndAnswer(SettingsRowLocatorWin::Result result) {
    controller_->TriggerRowMeasurement();
    ASSERT_TRUE(controller_->test_locator());
    ASSERT_TRUE(controller_->test_locator()->has_pending());
    controller_->test_locator()->Answer(std::move(result));
  }

  std::optional<base::win::MessageWindow> settings_window_;
};

TEST_F(VisualGuidedSetterMeasuredArrowTest,
       StopsMeasuringAfterRepeatedFailures) {
  StartWithSettingsWindow();

  // A Settings build without the control never grows one, so after a few of
  // these the flow stops asking, and lets the locator and its service go.
  for (int i = 0; i < 3; ++i) {
    MeasureAndAnswer(base::unexpected(FailureReason::kNotFound));
  }
  EXPECT_FALSE(controller_->test_locator());
  EXPECT_FALSE(controller_->has_pending_row_measurement_for_testing());

  controller_->TriggerRowMeasurement();

  EXPECT_FALSE(controller_->test_locator());
  controller_->Stop();
}

// A failure on a window that has settled at its size is retried from the
// clock alone, so the rest of the budget does not wait for a resize that may
// never come.
TEST_F(VisualGuidedSetterMeasuredArrowTest, FailureIsRetriedWithoutAResize) {
  StartWithSettingsWindow();
  task_environment()->FastForwardBy(
      VisualGuidedSetterControllerWin::kMeasureDebounce);
  ASSERT_TRUE(controller_->test_locator());
  ASSERT_EQ(controller_->test_locator()->measure_count(), 1);

  // The window raced its own first layout.
  controller_->test_locator()->Answer(
      base::unexpected(FailureReason::kUnusable));
  EXPECT_TRUE(controller_->has_pending_row_measurement_for_testing());
  EXPECT_EQ(controller_->show_overlay_count(), 0);

  task_environment()->FastForwardBy(
      VisualGuidedSetterControllerWin::kMeasureRetryDelay);
  ASSERT_TRUE(controller_->test_locator());
  ASSERT_EQ(controller_->test_locator()->measure_count(), 2);
  controller_->test_locator()->Answer(164);

  EXPECT_GT(controller_->show_overlay_count(), 0);
  EXPECT_FALSE(controller_->has_pending_row_measurement_for_testing());
  controller_->Stop();
}

TEST_F(VisualGuidedSetterMeasuredArrowTest, RetriesEndWithTheBudget) {
  StartWithSettingsWindow();
  task_environment()->FastForwardBy(
      VisualGuidedSetterControllerWin::kMeasureDebounce);

  for (int attempt = 1; attempt <= 3; ++attempt) {
    ASSERT_TRUE(controller_->test_locator());
    ASSERT_EQ(controller_->test_locator()->measure_count(), attempt);
    controller_->test_locator()->Answer(
        base::unexpected(FailureReason::kNotFound));
    task_environment()->FastForwardBy(
        VisualGuidedSetterControllerWin::kMeasureRetryDelay);
  }

  EXPECT_FALSE(controller_->test_locator());
  EXPECT_FALSE(controller_->has_pending_row_measurement_for_testing());
  controller_->Stop();
}

// Stopping with a measurement in flight drops the locator, which abandons the
// request instead of letting the service probe on for its full wait.
TEST_F(VisualGuidedSetterMeasuredArrowTest, StoppingDropsAMeasurementInFlight) {
  StartWithSettingsWindow();
  controller_->TriggerRowMeasurement();
  ASSERT_TRUE(controller_->test_locator());
  ASSERT_TRUE(controller_->test_locator()->has_pending());

  controller_->Stop();

  EXPECT_FALSE(controller_->test_locator());
}

TEST_F(VisualGuidedSetterMeasuredArrowTest,
       DegradingDropsAMeasurementInFlight) {
  StartWithSettingsWindow();
  controller_->TriggerRowMeasurement();
  ASSERT_TRUE(controller_->test_locator());
  ASSERT_TRUE(controller_->test_locator()->has_pending());

  controller_->test_finder()->TriggerMoveSize(/*in_progress=*/true);

  EXPECT_FALSE(controller_->test_locator());
  EXPECT_FALSE(controller_->has_pending_row_measurement_for_testing());
  controller_->Stop();
}

// A measurement the flow superseded itself says nothing about whether
// measuring works, so it must not count against the budget -- otherwise a
// resize would switch measuring off exactly when it is wanted.
TEST_F(VisualGuidedSetterMeasuredArrowTest,
       SupersededMeasurementsAreNotFailures) {
  StartWithSettingsWindow();

  for (int i = 0; i < 5; ++i) {
    MeasureAndAnswer(base::unexpected(FailureReason::kSuperseded));
  }

  controller_->TriggerRowMeasurement();

  EXPECT_EQ(controller_->test_locator()->measure_count(), 6);
  controller_->Stop();
}

TEST_F(VisualGuidedSetterMeasuredArrowTest, SuccessResetsTheFailureBudget) {
  StartWithSettingsWindow();

  MeasureAndAnswer(base::unexpected(FailureReason::kTimedOut));
  MeasureAndAnswer(base::unexpected(FailureReason::kTimedOut));
  MeasureAndAnswer(164);
  MeasureAndAnswer(base::unexpected(FailureReason::kTimedOut));
  MeasureAndAnswer(base::unexpected(FailureReason::kTimedOut));

  // Five attempts, but never three failures in a row, so the flow is still
  // asking.
  controller_->TriggerRowMeasurement();

  EXPECT_EQ(controller_->test_locator()->measure_count(), 6);
  controller_->Stop();
}

// The first dock is itself a resize, so the flow's very first measurement is
// waiting on the debounce when the window appears. Hiding the tab in that
// window must not take the size for measured: shown again, the layout pass has
// to schedule it afresh.
TEST_F(VisualGuidedSetterMeasuredArrowTest,
       HidingTheTabDuringTheDebounceKeepsTheSizeMeasurable) {
  StartWithSettingsWindow();
  ASSERT_TRUE(controller_->has_pending_row_measurement_for_testing());

  web_contents_->WasHidden();
  EXPECT_FALSE(controller_->has_pending_row_measurement_for_testing());

  web_contents_->WasShown();
  EXPECT_TRUE(controller_->has_pending_row_measurement_for_testing());

  controller_->Stop();
}

// A handle that no longer belongs to the Settings process is not sent anywhere:
// asking whatever window it now names for its accessibility object could turn
// on Chrome's own accessibility mode.
TEST_F(VisualGuidedSetterMeasuredArrowTest,
       NoMeasurementWhenTheWindowIsNoLongerSettings) {
  StartWithSettingsWindow();
  MeasureAndAnswer(164);
  ASSERT_EQ(controller_->test_locator()->measure_count(), 1);

  // Destroyed, so the handle no longer names a window of the process the flow
  // found it in, and the real check refuses it.
  settings_window_.reset();
  controller_->TriggerRowMeasurement();

  EXPECT_EQ(controller_->test_locator()->measure_count(), 1);
  controller_->Stop();
}

TEST_F(VisualGuidedSetterMeasuredArrowTest, ReplyForAnOldSizeIsDropped) {
  StartWithSettingsWindow();
  controller_->TriggerRowMeasurement();
  ASSERT_TRUE(controller_->test_locator()->has_pending());

  // Resized while the measurement is in flight; the next layout pass sees it.
  controller_->set_settings_window_rect(gfx::Rect(1000, 300, 700, 600));
  task_environment()->FastForwardBy(base::Milliseconds(100));
  ASSERT_TRUE(controller_->has_pending_row_measurement_for_testing());

  controller_->clear_overlay_counts();
  controller_->test_locator()->Answer(164);
  task_environment()->FastForwardBy(base::Milliseconds(100));
  EXPECT_EQ(controller_->show_overlay_count(), 0);

  // The new size is measured once the debounce runs out.
  task_environment()->FastForwardBy(base::Milliseconds(300));
  EXPECT_EQ(controller_->test_locator()->measure_count(), 2);
  controller_->Stop();
}

// The arrow only ever points at a measured row: nothing is drawn before the
// first measurement lands, and it is drawn as soon as one does.
TEST_F(VisualGuidedSetterMeasuredArrowTest, ArrowHiddenUntilRowIsMeasured) {
  StartWithSettingsWindow();
  task_environment()->FastForwardBy(base::Milliseconds(100));
  EXPECT_EQ(controller_->show_overlay_count(), 0);

  MeasureAndAnswer(164);

  EXPECT_GT(controller_->show_overlay_count(), 0);
  controller_->Stop();
}

// A failed measurement leaves nothing to point at, so still no arrow.
TEST_F(VisualGuidedSetterMeasuredArrowTest, ArrowHiddenWhenMeasurementFails) {
  StartWithSettingsWindow();

  MeasureAndAnswer(base::unexpected(FailureReason::kNotFound));
  task_environment()->FastForwardBy(base::Milliseconds(100));

  EXPECT_EQ(controller_->show_overlay_count(), 0);
  controller_->Stop();
}

TEST_F(VisualGuidedSetterMeasuredArrowTest,
       OverlayShownWhenMeasuredAndHiddenWhenInvalid) {
  StartWithSettingsWindow();
  MeasureAndAnswer(164);
  task_environment()->FastForwardBy(base::Milliseconds(100));

  EXPECT_GT(controller_->show_overlay_count(), 0);
  controller_->clear_overlay_counts();
  controller_->SetSettingsWindowValid(false);

  task_environment()->FastForwardBy(base::Milliseconds(100));
  EXPECT_GT(controller_->hide_overlay_count(), 0);
  EXPECT_EQ(controller_->show_overlay_count(), 0);

  controller_->Stop();
}

TEST_F(VisualGuidedSetterControllerWinTest, StartFindsSettingsWindow) {
  base::HistogramTester histograms;
  HWND fake_hwnd = reinterpret_cast<HWND>(0x12345);

  controller_->Start();

  EXPECT_TRUE(controller_->is_running());
  EXPECT_EQ(controller_->test_finder()->start_called_count(), 1);

  // Simulate finding the window through the mock finder.
  base::RunLoop run_loop;
  controller_->set_run_loop_quit_closure(run_loop.QuitClosure());
  controller_->test_finder()->TriggerFound(fake_hwnd);
  run_loop.Run();

  EXPECT_GT(controller_->applied_rects().size(), 0u);

  controller_->Stop();
}

TEST_F(VisualGuidedSetterControllerWinTest, FindSettingsTimeout) {
  base::HistogramTester histograms;

  controller_->Start();

  EXPECT_EQ(controller_->test_finder()->start_called_count(), 1);

  // Simulate finder timing out (calls back with nullptr).
  controller_->test_finder()->TriggerFound(nullptr);

  histograms.ExpectUniqueSample(
      "DefaultBrowser.VisualGuide.Outcome",
      TestVisualGuidedSetterControllerWin::Outcome::kSettingsWindowNotFound, 1);
}

TEST_F(VisualGuidedSetterControllerWinTest, LaunchSettingsFailureFailsFast) {
  base::HistogramTester histograms;
  bool error_state = false;
  controller_->SetErrorCallback(base::BindLambdaForTesting(
      [&](bool is_error) { error_state = is_error; }));

  controller_->Start();
  EXPECT_TRUE(controller_->is_running());
  EXPECT_EQ(controller_->test_finder()->start_called_count(), 1);

  // The launch reply arrives asynchronously after Start().
  controller_->SimulateLaunchSettingsResult(false);

  EXPECT_FALSE(controller_->is_running());
  EXPECT_TRUE(error_state);
  EXPECT_GE(controller_->test_finder()->stop_called_count(), 1);
  histograms.ExpectUniqueSample(
      "DefaultBrowser.VisualGuide.Outcome",
      TestVisualGuidedSetterControllerWin::Outcome::kSettingsLaunchFailed, 1);

  // The finder was stopped, so no timeout can double-record an outcome.
  controller_->test_finder()->TriggerFound(nullptr);
  histograms.ExpectUniqueSample(
      "DefaultBrowser.VisualGuide.Outcome",
      TestVisualGuidedSetterControllerWin::Outcome::kSettingsLaunchFailed, 1);
}

TEST_F(VisualGuidedSetterControllerWinTest, LaunchSettingsSuccessKeepsRunning) {
  HWND fake_hwnd = reinterpret_cast<HWND>(0x12345);

  controller_->Start();
  controller_->SimulateLaunchSettingsResult(true);

  EXPECT_TRUE(controller_->is_running());
  EXPECT_EQ(controller_->test_finder()->start_called_count(), 1);

  controller_->test_finder()->TriggerFound(fake_hwnd);
  EXPECT_GT(controller_->applied_rects().size(), 0u);

  controller_->Stop();
}

TEST_F(VisualGuidedSetterControllerWinTest,
       LaunchSettingsFailureAfterStopIsIgnored) {
  base::HistogramTester histograms;

  controller_->Start();
  controller_->Stop();

  controller_->SimulateLaunchSettingsResult(false);

  histograms.ExpectBucketCount(
      "DefaultBrowser.VisualGuide.Outcome",
      TestVisualGuidedSetterControllerWin::Outcome::kSettingsLaunchFailed, 0);
}

TEST_F(VisualGuidedSetterControllerWinTest, DpiMismatchDegrades) {
  base::HistogramTester histograms;
  HWND fake_hwnd = reinterpret_cast<HWND>(0x12345);

  controller_->Start();
  controller_->test_finder()->TriggerFound(fake_hwnd);
  task_environment()->FastForwardBy(base::Milliseconds(100));

  // DPI compatible initially.
  EXPECT_GT(controller_->applied_rects().size(), 0u);
  controller_->clear_applied_rects();

  // DPI mismatch triggers on next dock tick.
  controller_->SetDpiCompatible(false);
  task_environment()->FastForwardBy(base::Milliseconds(100));

  // Degradation should occur, meaning it stops applying positioning.
  EXPECT_EQ(controller_->applied_rects().size(), 0u);

  controller_->Stop();
  histograms.ExpectUniqueSample(
      "DefaultBrowser.VisualGuide.Outcome",
      TestVisualGuidedSetterControllerWin::Outcome::kDpiMismatch, 1);
}

TEST_F(VisualGuidedSetterControllerWinTest, StageTooSmallDegrades) {
  base::HistogramTester histograms;
  HWND fake_hwnd = reinterpret_cast<HWND>(0x12345);

  controller_->Start();
  controller_->test_finder()->TriggerFound(fake_hwnd);
  task_environment()->FastForwardBy(base::Milliseconds(100));

  // Stage too small triggers on next dock tick. The size gate reads the anchor
  // the page reported, not the screen rect, so that is the one to shrink.
  gfx::Rect small_anchor(100, 100, 200, 100);  // 200x100 is too small.
  controller_->SetAnchorRect(small_anchor);
  controller_->SetAnchorRectInWebUi(gfx::Rect(0, 0, 200, 100));
  task_environment()->FastForwardBy(base::Milliseconds(100));

  controller_->Stop();
  histograms.ExpectUniqueSample(
      "DefaultBrowser.VisualGuide.Outcome",
      TestVisualGuidedSetterControllerWin::Outcome::kStageTooSmall, 1);
}

TEST_F(VisualGuidedSetterControllerWinTest, UnstableSettingsLayoutDegrades) {
  base::HistogramTester histograms;
  HWND fake_hwnd = reinterpret_cast<HWND>(0x12345);

  controller_->Start();
  controller_->test_finder()->TriggerFound(fake_hwnd);
  task_environment()->FastForwardBy(base::Milliseconds(100));

  ASSERT_GT(controller_->applied_rects().size(), 0u);
  controller_->clear_applied_rects();

  // A window this narrow stacks the "Set default" button below the name Chrome
  // is registered under, which is not a shape the arrow knows how to aim at.
  // The stage it docks into is unchanged and still large enough, so this is a
  // layout the flow cannot read rather than a stage it cannot fit.
  controller_->set_docked_rect(gfx::Rect(1200, 300, 120, 220));
  task_environment()->FastForwardBy(base::Milliseconds(100));

  // Degradation should occur, meaning it stops applying positioning.
  EXPECT_EQ(controller_->applied_rects().size(), 0u);

  controller_->Stop();
  histograms.ExpectUniqueSample(
      "DefaultBrowser.VisualGuide.Outcome",
      TestVisualGuidedSetterControllerWin::Outcome::kSettingsLayoutUnstable, 1);
}

TEST_F(VisualGuidedSetterControllerWinTest, TopmostPolicyRequiresFocus) {
  HWND fake_hwnd = reinterpret_cast<HWND>(0x12345);

  controller_->Start();
  controller_->test_finder()->TriggerFound(fake_hwnd);
  task_environment()->FastForwardBy(base::Milliseconds(100));

  // Default policy is kRequiresFocus, and Chrome is active initially.
  // The Settings window should be positioned as TOPMOST.
  ASSERT_GT(controller_->applied_z_orders().size(), 0u);
  EXPECT_EQ(controller_->applied_z_orders().back(), HWND_TOPMOST);
  controller_->clear_applied_z_orders();

  // If Chrome loses focus, the next tick should apply NOTOPMOST.
  controller_->SetChromeWindowActive(false);
  task_environment()->FastForwardBy(base::Milliseconds(100));
  ASSERT_GT(controller_->applied_z_orders().size(), 0u);
  EXPECT_EQ(controller_->applied_z_orders().back(), HWND_NOTOPMOST);
  controller_->clear_applied_z_orders();

  // If Chrome regains focus, it should go back to TOPMOST.
  controller_->SetChromeWindowActive(true);
  task_environment()->FastForwardBy(base::Milliseconds(100));
  ASSERT_GT(controller_->applied_z_orders().size(), 0u);
  EXPECT_EQ(controller_->applied_z_orders().back(), HWND_TOPMOST);
  controller_->clear_applied_z_orders();

  // Switch policy to kAlways. Even when Chrome is inactive, it should stay
  // TOPMOST.
  controller_->SetTopmostPolicy(
      TestVisualGuidedSetterControllerWin::TopmostPolicy::kAlways);
  controller_->SetChromeWindowActive(false);
  task_environment()->FastForwardBy(base::Milliseconds(100));
  ASSERT_GT(controller_->applied_z_orders().size(), 0u);
  EXPECT_EQ(HWND_TOPMOST, controller_->applied_z_orders().back());

  controller_->Stop();
}

TEST_F(VisualGuidedSetterControllerWinTest,
       RepeatedStartWithoutAnchorDoesNotCrash) {
  // Starting without an anchor rect is now supported; it should start running.
  controller_->SetAnchorRectInWebUi(gfx::Rect());
  controller_->Start();
  EXPECT_TRUE(controller_->is_running());

  // A duplicate Start() call should return early without starting the window
  // finder again.
  controller_->Start();
  EXPECT_TRUE(controller_->is_running());
  EXPECT_EQ(controller_->test_finder()->start_called_count(), 1);
}

TEST_F(VisualGuidedSetterControllerWinTest, StartWithEmptyAnchorRectDegrades) {
  base::HistogramTester histograms;
  HWND fake_hwnd = reinterpret_cast<HWND>(0x12345);

  controller_->SetAnchorRectInWebUi(gfx::Rect());
  controller_->SetAnchorRect(std::nullopt);
  controller_->Start();

  EXPECT_TRUE(controller_->is_running());
  controller_->test_finder()->TriggerFound(fake_hwnd);
  task_environment()->FastForwardBy(base::Milliseconds(100));

  // The visual guide should have entered degraded floating mode.
  controller_->Stop();
  histograms.ExpectUniqueSample(
      "DefaultBrowser.VisualGuide.Outcome",
      TestVisualGuidedSetterControllerWin::Outcome::kStageTooSmall, 1);
}

TEST_F(VisualGuidedSetterControllerWinTest, SettingsWindowClosedRecordsError) {
  base::HistogramTester histograms;
  HWND fake_hwnd = reinterpret_cast<HWND>(0x12345);

  controller_->Start();
  controller_->test_finder()->TriggerFound(fake_hwnd);
  task_environment()->FastForwardBy(base::Milliseconds(100));
  EXPECT_TRUE(controller_->is_running());

  // Simulate user closing external Settings window.
  controller_->SetSettingsWindowClosed(true);
  task_environment()->FastForwardBy(base::Milliseconds(100));
  EXPECT_FALSE(controller_->is_running());

  histograms.ExpectUniqueSample(
      "DefaultBrowser.VisualGuide.Outcome",
      TestVisualGuidedSetterControllerWin::Outcome::kSettingsWindowClosed, 1);
}

TEST_F(VisualGuidedSetterControllerWinTest, UserMoveDegradesToFloating) {
  base::HistogramTester histograms;
  HWND fake_hwnd = reinterpret_cast<HWND>(0x12345);

  controller_->Start();
  controller_->test_finder()->TriggerFound(fake_hwnd);
  task_environment()->FastForwardBy(base::Milliseconds(100));

  // Until the user intervenes, the window is placed where the stage says.
  ASSERT_GT(controller_->applied_rects().size(), 0u);
  EXPECT_EQ(controller_->applied_rects().back(),
            TestVisualGuidedSetterControllerWin::kTestDockedRect);

  controller_->clear_applied_rects();
  controller_->clear_overlay_counts();
  controller_->test_finder()->TriggerMoveSize(/*in_progress=*/true);

  EXPECT_GT(controller_->hide_overlay_count(), 0);
  histograms.ExpectUniqueSample(
      "DefaultBrowser.VisualGuide.Outcome",
      TestVisualGuidedSetterControllerWin::Outcome::kUserRepositioned, 1);

  // The flow stays alive so the user can still finish in the Settings window,
  // but it imposes no further geometry on it.
  EXPECT_TRUE(controller_->is_running());
  controller_->test_finder()->TriggerResized();
  task_environment()->FastForwardBy(base::Milliseconds(500));

  EXPECT_EQ(controller_->applied_rects().size(), 0u);

  controller_->Stop();
}

TEST_F(VisualGuidedSetterControllerWinTest, UserMoveDegradesOnlyOnce) {
  base::HistogramTester histograms;
  HWND fake_hwnd = reinterpret_cast<HWND>(0x12345);

  controller_->Start();
  controller_->test_finder()->TriggerFound(fake_hwnd);
  task_environment()->FastForwardBy(base::Milliseconds(100));

  controller_->test_finder()->TriggerMoveSize(/*in_progress=*/true);
  controller_->test_finder()->TriggerMoveSize(/*in_progress=*/false);
  controller_->test_finder()->TriggerMoveSize(/*in_progress=*/true);

  histograms.ExpectUniqueSample(
      "DefaultBrowser.VisualGuide.Outcome",
      TestVisualGuidedSetterControllerWin::Outcome::kUserRepositioned, 1);

  controller_->Stop();
}

TEST_F(VisualGuidedSetterControllerWinTest, RestartDocksAfterAUserMove) {
  HWND fake_hwnd = reinterpret_cast<HWND>(0x12345);

  controller_->Start();
  controller_->test_finder()->TriggerFound(fake_hwnd);
  controller_->test_finder()->TriggerMoveSize(/*in_progress=*/true);
  controller_->Stop();

  controller_->clear_applied_rects();

  controller_->Start();
  controller_->test_finder()->TriggerFound(fake_hwnd);
  task_environment()->FastForwardBy(base::Milliseconds(100));

  ASSERT_GT(controller_->applied_rects().size(), 0u);
  EXPECT_EQ(controller_->applied_rects().back(),
            TestVisualGuidedSetterControllerWin::kTestDockedRect);

  controller_->Stop();
}

// The shipping configuration: continuous docking off. The guide places the
// Settings window once, so once it has, anything that disturbs the
// arrangement must surface the manual "Open Windows Settings" link instead.
class VisualGuidedSetterControllerWinNoDockingTest
    : public VisualGuidedSetterControllerWinTest {
 protected:
  VisualGuidedSetterControllerWinNoDockingTest() {
    // Layered over the base fixture's list, which enables the feature.
    no_docking_feature_list_.InitAndDisableFeature(
        default_browser::kVisualGuidedSetterDocking);
  }

  // Runs the flow up to a placed Settings window, and clears the bookkeeping
  // the placement left behind.
  void StartAndFindSettingsWindow() {
    controller_->Start();
    controller_->test_finder()->TriggerFound(reinterpret_cast<HWND>(0x12345));
    controller_->clear_applied_rects();
    controller_->clear_overlay_counts();
  }

 private:
  base::test::ScopedFeatureList no_docking_feature_list_;
};

TEST_F(VisualGuidedSetterControllerWinNoDockingTest,
       ChromeWindowMoveDegradesToFloating) {
  base::HistogramTester histograms;
  bool error_state = false;
  controller_->SetErrorCallback(base::BindLambdaForTesting(
      [&](bool is_error) { error_state = is_error; }));

  StartAndFindSettingsWindow();

  // Windows emits bounds changes that do not actually move the window.
  controller_->OnWidgetBoundsChanged(widget_.get(),
                                     widget_->GetWindowBoundsInScreen());
  histograms.ExpectTotalCount("DefaultBrowser.VisualGuide.Outcome", 0);

  controller_->OnWidgetBoundsChanged(widget_.get(),
                                     gfx::Rect(50, 60, 800, 600));
  controller_->OnWidgetBoundsChanged(widget_.get(),
                                     gfx::Rect(70, 80, 800, 600));

  EXPECT_TRUE(error_state);
  EXPECT_GT(controller_->hide_overlay_count(), 0);
  histograms.ExpectUniqueSample(
      "DefaultBrowser.VisualGuide.Outcome",
      TestVisualGuidedSetterControllerWin::Outcome::kChromeWindowRepositioned,
      1);

  // The flow stays alive so the user can still finish in the Settings window,
  // but it imposes no further geometry on it.
  EXPECT_TRUE(controller_->is_running());
  controller_->test_finder()->TriggerResized();
  EXPECT_TRUE(controller_->applied_rects().empty());

  controller_->Stop();
}

TEST_F(VisualGuidedSetterControllerWinNoDockingTest,
       ChromeWindowMinimizeDegrades) {
  base::HistogramTester histograms;

  StartAndFindSettingsWindow();

  controller_->set_chrome_minimized(true);
  controller_->OnWidgetBoundsChanged(widget_.get(),
                                     gfx::Rect(-32000, -32000, 160, 28));

  histograms.ExpectUniqueSample(
      "DefaultBrowser.VisualGuide.Outcome",
      TestVisualGuidedSetterControllerWin::Outcome::kChromeWindowHidden, 1);

  controller_->Stop();
}

// Activating Chrome brings it in front of the Settings window the guide
// placed. Deactivating it is the happy path: the user clicking into Settings,
// which then stops being topmost.
TEST_F(VisualGuidedSetterControllerWinNoDockingTest,
       ChromeWindowActivationDegrades) {
  base::HistogramTester histograms;

  StartAndFindSettingsWindow();
  ASSERT_FALSE(controller_->applied_z_orders().empty());
  EXPECT_EQ(controller_->applied_z_orders().back(), HWND_TOPMOST);

  controller_->SetChromeWindowActive(false);
  controller_->OnWidgetActivationChanged(widget_.get(), false);
  histograms.ExpectTotalCount("DefaultBrowser.VisualGuide.Outcome", 0);
  EXPECT_EQ(controller_->applied_z_orders().back(), HWND_NOTOPMOST);

  controller_->SetChromeWindowActive(true);
  controller_->OnWidgetActivationChanged(widget_.get(), true);
  histograms.ExpectUniqueSample(
      "DefaultBrowser.VisualGuide.Outcome",
      TestVisualGuidedSetterControllerWin::Outcome::kChromeWindowActivated, 1);
  EXPECT_TRUE(controller_->is_running());

  controller_->Stop();
}

// Nothing has been arranged before the Settings window is placed.
TEST_F(VisualGuidedSetterControllerWinNoDockingTest,
       DisturbanceBeforeSettingsPlacedIsIgnored) {
  base::HistogramTester histograms;

  controller_->Start();
  controller_->OnWidgetBoundsChanged(widget_.get(),
                                     gfx::Rect(50, 60, 800, 600));
  controller_->OnWidgetActivationChanged(widget_.get(), true);
  histograms.ExpectTotalCount("DefaultBrowser.VisualGuide.Outcome", 0);

  controller_->test_finder()->TriggerFound(reinterpret_cast<HWND>(0x12345));
  EXPECT_FALSE(controller_->applied_rects().empty());
  histograms.ExpectTotalCount("DefaultBrowser.VisualGuide.Outcome", 0);

  controller_->Stop();
}

// Closing the Settings window hands activation back to Chrome. That is a
// close, not the user bringing Chrome to the front.
TEST_F(VisualGuidedSetterControllerWinNoDockingTest,
       ChromeWindowActivationAfterSettingsClosedRecordsClosed) {
  base::HistogramTester histograms;

  StartAndFindSettingsWindow();

  controller_->SetSettingsWindowClosed(true);
  controller_->OnWidgetActivationChanged(widget_.get(), true);

  EXPECT_FALSE(controller_->is_running());
  histograms.ExpectUniqueSample(
      "DefaultBrowser.VisualGuide.Outcome",
      TestVisualGuidedSetterControllerWin::Outcome::kSettingsWindowClosed, 1);
}

TEST_F(VisualGuidedSetterControllerWinNoDockingTest,
       SettingsWindowMinimizeDegrades) {
  base::HistogramTester histograms;

  StartAndFindSettingsWindow();

  controller_->set_settings_minimized(true);
  controller_->test_finder()->TriggerResized();

  histograms.ExpectUniqueSample(
      "DefaultBrowser.VisualGuide.Outcome",
      TestVisualGuidedSetterControllerWin::Outcome::kSettingsWindowStateChanged,
      1);
  // The window is left as the user put it, not restored and re-docked.
  EXPECT_TRUE(controller_->applied_rects().empty());

  controller_->Stop();
}

// Snapping (e.g. Win+Left) moves the window without a drag loop, so it is
// caught by comparing against where the placement landed.
TEST_F(VisualGuidedSetterControllerWinNoDockingTest,
       SettingsWindowSnapDegrades) {
  base::HistogramTester histograms;

  StartAndFindSettingsWindow();

  // The guide's own asynchronous move has not landed yet: the window is still
  // where Settings opened it.
  controller_->test_finder()->TriggerResized();
  histograms.ExpectTotalCount("DefaultBrowser.VisualGuide.Outcome", 0);

  // The move lands, taller than requested because of the app's minimum size.
  controller_->set_settings_window_rect(gfx::Rect(1200, 300, 600, 500));
  controller_->test_finder()->TriggerResized();
  controller_->test_finder()->TriggerResized();
  histograms.ExpectTotalCount("DefaultBrowser.VisualGuide.Outcome", 0);

  controller_->clear_applied_rects();
  controller_->set_settings_window_rect(gfx::Rect(0, 0, 960, 1040));
  controller_->test_finder()->TriggerResized();

  histograms.ExpectUniqueSample(
      "DefaultBrowser.VisualGuide.Outcome",
      TestVisualGuidedSetterControllerWin::Outcome::kSettingsWindowStateChanged,
      1);
  EXPECT_TRUE(controller_->applied_rects().empty());

  controller_->Stop();
}

// Switching to a maximized app occludes the Chrome window without hiding the
// tab or widget; that should pause observation and hide the guidance arrow
// while covered and restore both when uncovered, without degrading the flow.
TEST_F(VisualGuidedSetterControllerWinNoDockingTest,
       ChromeWindowOcclusionDoesNotDegrade) {
  base::HistogramTester histograms;

  // The fixture's Settings handle is not a real window, so the real process
  // check would refuse to measure it.
  controller_->SetSettingsProcessValid(true);
  StartAndFindSettingsWindow();
  // The arrow is only drawn once the debounced measurement has landed.
  task_environment()->FastForwardBy(base::Milliseconds(300));
  ASSERT_TRUE(controller_->test_locator());
  ASSERT_TRUE(controller_->test_locator()->has_pending());
  controller_->test_locator()->Answer(164);
  ASSERT_EQ(controller_->show_overlay_count(), 1);
  controller_->clear_overlay_counts();

  web_contents_->WasOccluded();
  EXPECT_EQ(controller_->hide_overlay_count(), 1);
  EXPECT_EQ(controller_->test_finder()->stop_observing_called_count(), 1);
  histograms.ExpectTotalCount("DefaultBrowser.VisualGuide.Outcome", 0);

  web_contents_->WasShown();
  EXPECT_EQ(controller_->test_finder()->start_observing_called_count(), 2);
  EXPECT_EQ(controller_->show_overlay_count(), 1);
  histograms.ExpectTotalCount("DefaultBrowser.VisualGuide.Outcome", 0);

  controller_->Stop();
}

TEST_F(VisualGuidedSetterControllerWinTest, ContinuousDockingDisabled) {
  // Disable the continuous docking feature for this test.
  base::test::ScopedFeatureList disabled_feature_list;
  disabled_feature_list.InitAndDisableFeature(
      default_browser::kVisualGuidedSetterDocking);

  // We must recreate the controller so that it reads the new feature state
  // at construction.
  controller_ =
      std::make_unique<TestVisualGuidedSetterControllerWin>(widget_.get());
  controller_->SetWebContents(web_contents_.get());
  gfx::Rect anchor(400, 300, 600, 400);
  controller_->SetAnchorRect(anchor);
  controller_->SetAnchorRectInWebUi(gfx::Rect(0, 0, 600, 400));

  base::HistogramTester histograms;
  HWND fake_hwnd = reinterpret_cast<HWND>(0x12345);

  controller_->Start();

  EXPECT_TRUE(controller_->is_running());
  EXPECT_EQ(controller_->test_finder()->start_called_count(), 1);

  // Simulate finding the window.
  controller_->test_finder()->TriggerFound(fake_hwnd);

  // The initial docking operation should apply.
  EXPECT_GT(controller_->applied_rects().size(), 0u);
  controller_->clear_applied_rects();
  controller_->clear_applied_z_orders();

  // Fast-forwarding time should NOT run the timer.
  task_environment()->FastForwardBy(base::Milliseconds(100));
  // No subsequent positioning should be applied because timers are not started.
  EXPECT_EQ(controller_->applied_rects().size(), 0u);

  // Simulate window changes (e.g. Chrome loses focus).
  controller_->SetChromeWindowActive(false);
  task_environment()->FastForwardBy(base::Milliseconds(100));
  // No Z-order changes should be applied.
  EXPECT_EQ(controller_->applied_z_orders().size(), 0u);

  controller_->Stop();
}

TEST_F(VisualGuidedSetterControllerWinTest,
       ObservesLocationChangesIfContinuousDockingDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      default_browser::kVisualGuidedSetterDocking);

  // We must recreate the controller so that it reads the new feature state
  // at construction.
  controller_ =
      std::make_unique<TestVisualGuidedSetterControllerWin>(widget_.get());
  controller_->SetWebContents(web_contents_.get());
  gfx::Rect anchor(400, 300, 600, 400);
  controller_->SetAnchorRect(anchor);
  controller_->SetAnchorRectInWebUi(gfx::Rect(0, 0, 600, 400));

  HWND fake_hwnd = reinterpret_cast<HWND>(0x12345);

  controller_->Start();
  controller_->test_finder()->TriggerFound(fake_hwnd);

  // Triggering window discovery should call StartObservingLocationChanges.
  EXPECT_EQ(controller_->test_finder()->start_observing_called_count(), 1);

  // Clear previously recorded calls.
  controller_->clear_applied_rects();

  // Simulate a window resize/move event.
  controller_->test_finder()->TriggerResized();

  // Triggering the resize callback should run UpdateDockedLayout, which calls
  // ApplySettingsRectAndZOrder.
  EXPECT_GT(controller_->applied_rects().size(), 0u);

  // Stopping the controller should call StopObservingLocationChanges.
  controller_->Stop();
  EXPECT_EQ(controller_->test_finder()->stop_observing_called_count(), 1);
}

// Verifies that continuous docking layout updates pause when the tab is
// hidden and resume when returning to the tab.
TEST_F(VisualGuidedSetterControllerWinTest,
       OnVisibilityChangedHidesAndRestoresLayout) {
  gfx::Rect anchor(400, 300, 600, 400);
  controller_->SetAnchorRect(anchor);
  controller_->SetAnchorRectInWebUi(gfx::Rect(0, 0, 600, 400));

  HWND fake_hwnd = reinterpret_cast<HWND>(0x12345);

  controller_->Start();
  controller_->test_finder()->TriggerFound(fake_hwnd);
  controller_->clear_applied_rects();

  web_contents_->WasHidden();

  task_environment()->FastForwardBy(base::Milliseconds(200));
  EXPECT_EQ(controller_->applied_rects().size(), 0u);

  web_contents_->WasShown();
  controller_->clear_applied_rects();

  task_environment()->FastForwardBy(base::Milliseconds(200));
  EXPECT_EQ(controller_->applied_rects().size(), 2u);

  controller_->Stop();
}

// Verifies that, when continuous docking is disabled, hiding the tab after the
// Settings window is placed degrades the flow and stops location observation,
// and that returning to the tab does not re-dock.
TEST_F(VisualGuidedSetterControllerWinTest,
       OnVisibilityChangedDegradesWhenContinuousDockingDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      default_browser::kVisualGuidedSetterDocking);

  controller_ =
      std::make_unique<TestVisualGuidedSetterControllerWin>(widget_.get());
  controller_->SetWebContents(web_contents_.get());
  gfx::Rect anchor(400, 300, 600, 400);
  controller_->SetAnchorRect(anchor);
  controller_->SetAnchorRectInWebUi(gfx::Rect(0, 0, 600, 400));

  base::HistogramTester histograms;
  HWND fake_hwnd = reinterpret_cast<HWND>(0x12345);

  controller_->Start();
  controller_->test_finder()->TriggerFound(fake_hwnd);
  EXPECT_EQ(controller_->test_finder()->start_observing_called_count(), 1);

  web_contents_->WasHidden();
  EXPECT_EQ(controller_->test_finder()->stop_observing_called_count(), 1);
  histograms.ExpectUniqueSample(
      "DefaultBrowser.VisualGuide.Outcome",
      TestVisualGuidedSetterControllerWin::Outcome::kChromeWindowHidden, 1);

  controller_->clear_applied_rects();
  web_contents_->WasShown();
  EXPECT_TRUE(controller_->applied_rects().empty());

  controller_->Stop();
}

// Verifies that finding the Settings window while the tab is hidden suppresses
// starting docking layout updates.
TEST_F(VisualGuidedSetterControllerWinTest,
       OnSettingsWindowFoundHidesIfTabHidden) {
  gfx::Rect anchor(400, 300, 600, 400);
  controller_->SetAnchorRect(anchor);
  controller_->SetAnchorRectInWebUi(gfx::Rect(0, 0, 600, 400));

  HWND fake_hwnd = reinterpret_cast<HWND>(0x12345);

  controller_->Start();
  web_contents_->WasHidden();

  controller_->test_finder()->TriggerFound(fake_hwnd);

  task_environment()->FastForwardBy(base::Milliseconds(200));
  EXPECT_EQ(controller_->applied_rects().size(), 0u);

  controller_->Stop();
}

// Verifies that navigating away from chrome://default-browser stops the
// controller and tears down docking.
TEST_F(VisualGuidedSetterControllerWinTest,
       PrimaryPageChangedStopsControllerWhenNavigatedAway) {
  base::HistogramTester histograms;
  content::WebContentsTester::For(web_contents_.get())
      ->SetLastCommittedURL(GURL("https://www.google.com"));

  HWND fake_hwnd = reinterpret_cast<HWND>(0x12345);

  controller_->Start();
  controller_->test_finder()->TriggerFound(fake_hwnd);
  EXPECT_TRUE(controller_->is_running());

  controller_->PrimaryPageChanged(web_contents_->GetPrimaryPage());

  EXPECT_TRUE(controller_->close_settings_window_called());
  EXPECT_FALSE(controller_->is_running());
  histograms.ExpectUniqueSample(
      "DefaultBrowser.VisualGuide.Outcome",
      TestVisualGuidedSetterControllerWin::Outcome::kSuccess, 1);
}

// Verifies that returning to a tab does not resume layout observation if the
// Settings window was closed while hidden.
TEST_F(VisualGuidedSetterControllerWinTest,
       OnVisibilityChangedDoesNotRestoreIfSettingsWindowClosed) {
  gfx::Rect anchor(400, 300, 600, 400);
  controller_->SetAnchorRect(anchor);
  controller_->SetAnchorRectInWebUi(gfx::Rect(0, 0, 600, 400));

  HWND fake_hwnd = reinterpret_cast<HWND>(0x12345);

  controller_->Start();
  controller_->test_finder()->TriggerFound(fake_hwnd);

  web_contents_->WasHidden();
  controller_->SetSettingsWindowValid(false);
  controller_->clear_applied_rects();

  web_contents_->WasShown();

  task_environment()->FastForwardBy(base::Milliseconds(200));
  EXPECT_EQ(controller_->applied_rects().size(), 0u);

  controller_->Stop();
}

TEST_F(VisualGuidedSetterControllerWinTest, RealValidityPredicateCloakAware) {
  auto controller = MakeWindowStateController();
  HWND fake_hwnd = reinterpret_cast<HWND>(0x12345);
  controller->set_settings_probe_hwnd(fake_hwnd);
  // Nothing latched yet: not valid.
  EXPECT_FALSE(controller->settings_window_valid());
  EXPECT_FALSE(controller->settings_window_closed());

  controller->Start();
  controller->test_finder()->TriggerFound(fake_hwnd);

  // Latched, alive, on screen, not cloaked: valid.
  EXPECT_TRUE(controller->settings_window_valid());
  EXPECT_FALSE(controller->settings_window_closed());

  // Destroyed window: invalid and closed.
  controller->set_settings_alive(false);
  EXPECT_FALSE(controller->settings_window_valid());
  EXPECT_TRUE(controller->settings_window_closed());
  controller->set_settings_alive(true);

  // Hidden (WS_VISIBLE cleared): invalid.
  controller->set_settings_on_screen(false);
  EXPECT_FALSE(controller->settings_window_valid());
  controller->set_settings_on_screen(true);

  // DWM-cloaked: invalid.
  controller->set_settings_cloaked(true);
  EXPECT_FALSE(controller->settings_window_valid());

  controller->Stop();
}

TEST_F(VisualGuidedSetterControllerWinTest,
       OverlayNotShownBeforeSettingsWindowFound) {
  controller_->Start();
  task_environment()->FastForwardBy(base::Milliseconds(500));
  EXPECT_EQ(controller_->show_overlay_count(), 0);
  controller_->Stop();
}

TEST_F(VisualGuidedSetterControllerWinTest, RealClosedPredicateUwpSemantics) {
  auto controller = MakeWindowStateController();
  HWND fake_hwnd = reinterpret_cast<HWND>(0x12345);
  controller->set_settings_probe_hwnd(fake_hwnd);
  controller->Start();
  controller->test_finder()->TriggerFound(fake_hwnd);

  // Latched, alive, on screen, not cloaked: not closed.
  EXPECT_FALSE(controller->settings_window_closed());

  // Destroyed window: closed.
  controller->set_settings_alive(false);
  EXPECT_TRUE(controller->settings_window_closed());
  controller->set_settings_alive(true);

  // Hidden (WS_VISIBLE cleared): closed.
  controller->set_settings_on_screen(false);
  EXPECT_TRUE(controller->settings_window_closed());
  controller->set_settings_on_screen(true);

  // DWM-cloaked (typical UWP close): closed.
  controller->set_settings_cloaked(true);
  EXPECT_TRUE(controller->settings_window_closed());

  controller->Stop();
}

// The process the Settings window was found in vouches for that window, so
// CloseSettingsWindow() closes it.
TEST_F(VisualGuidedSetterControllerWinTest, RunningSettingsProcessIsValid) {
  base::win::MessageWindow window;
  ASSERT_TRUE(window.Create(base::BindRepeating(&IgnoreMessage)));
  auto controller = MakeSettingsProcessController();
  controller->Start();
  controller->test_finder()->TriggerFound(window.hwnd(), OpenCurrentProcess());

  EXPECT_TRUE(controller->IsValidSettingsProcess(window.hwnd()));
  controller->CloseSettingsWindow();
  EXPECT_TRUE(TakePostedClose(window.hwnd()));

  controller->Stop();
}

// An exited process vouches for no window, so CloseSettingsWindow() leaves the
// latched one alone.
TEST_F(VisualGuidedSetterControllerWinTest, ExitedSettingsProcessIsInvalid) {
  base::Process exited = base::SpawnMultiProcessTestChild(
      "VisualGuidedSetterExitedSettingsProcess",
      base::GetMultiProcessTestChildBaseCommandLine(), base::LaunchOptions());
  ASSERT_TRUE(exited.IsValid());
  int exit_code = -1;
  ASSERT_TRUE(base::WaitForMultiprocessTestChildExit(
      exited, TestTimeouts::action_timeout(), &exit_code));
  ASSERT_FALSE(exited.IsRunning());

  base::win::MessageWindow window;
  ASSERT_TRUE(window.Create(base::BindRepeating(&IgnoreMessage)));
  auto controller = MakeSettingsProcessController();
  controller->Start();
  controller->test_finder()->TriggerFound(window.hwnd(), std::move(exited));

  EXPECT_FALSE(controller->IsValidSettingsProcess(window.hwnd()));
  controller->CloseSettingsWindow();
  EXPECT_FALSE(TakePostedClose(window.hwnd()));

  controller->Stop();
}

// Ending the flow closes the process handle, after which no window is vouched
// for.
TEST_F(VisualGuidedSetterControllerWinTest, ClosedSettingsProcessIsInvalid) {
  base::win::MessageWindow window;
  ASSERT_TRUE(window.Create(base::BindRepeating(&IgnoreMessage)));
  auto controller = MakeSettingsProcessController();
  controller->Start();
  controller->test_finder()->TriggerFound(window.hwnd(), OpenCurrentProcess());
  ASSERT_TRUE(controller->IsValidSettingsProcess(window.hwnd()));

  controller->Stop();

  EXPECT_FALSE(controller->IsValidSettingsProcess(window.hwnd()));
}

TEST_F(VisualGuidedSetterControllerWinTest,
       CloakedSettingsWindowTearsDownFlow) {
  base::HistogramTester histograms;
  auto controller = MakeWindowStateController();
  HWND fake_hwnd = reinterpret_cast<HWND>(0x12345);
  controller->set_settings_probe_hwnd(fake_hwnd);
  controller->Start();
  controller->test_finder()->TriggerFound(fake_hwnd);

  task_environment()->FastForwardBy(base::Milliseconds(100));
  EXPECT_TRUE(controller->is_running());

  controller->set_settings_cloaked(true);
  task_environment()->FastForwardBy(base::Milliseconds(100));
  EXPECT_FALSE(controller->is_running());

  histograms.ExpectUniqueSample(
      "DefaultBrowser.VisualGuide.Outcome",
      TestVisualGuidedSetterControllerWin::Outcome::kSettingsWindowClosed, 1);
}

TEST_F(VisualGuidedSetterControllerWinTest, OverlayHiddenWhenInvalid) {
  HWND fake_hwnd = reinterpret_cast<HWND>(0x12345);
  controller_->Start();
  controller_->test_finder()->TriggerFound(fake_hwnd);
  task_environment()->FastForwardBy(base::Milliseconds(100));

  controller_->clear_overlay_counts();
  controller_->SetSettingsWindowValid(false);

  task_environment()->FastForwardBy(base::Milliseconds(100));
  EXPECT_GT(controller_->hide_overlay_count(), 0);
  EXPECT_EQ(controller_->show_overlay_count(), 0);

  controller_->Stop();
}

TEST_F(VisualGuidedSetterControllerWinTest,
       RealClosedPredicateMinimizeAndVirtualDesktopExemptions) {
  auto controller = MakeWindowStateController();
  HWND fake_hwnd = reinterpret_cast<HWND>(0x12345);
  controller->set_settings_probe_hwnd(fake_hwnd);
  controller->Start();
  controller->test_finder()->TriggerFound(fake_hwnd);

  // Minimized (shell cloaks minimized UWP windows): not closed, not valid.
  controller->set_settings_cloaked(true);
  controller->set_settings_minimized(true);
  EXPECT_FALSE(controller->settings_window_closed());
  EXPECT_FALSE(controller->settings_window_valid());
  controller->set_settings_minimized(false);

  // Virtual desktop switch: Chrome's window is cloaked too, so the cloaked
  // Settings window says nothing about a close.
  controller->set_chrome_cloaked(true);
  EXPECT_FALSE(controller->settings_window_closed());
  EXPECT_FALSE(controller->settings_window_valid());

  // Back on the active desktop with Settings still cloaked: now it is closed.
  controller->set_chrome_cloaked(false);
  EXPECT_TRUE(controller->settings_window_closed());

  controller->Stop();
}

// The Settings app enforces a minimum window size, so the window the layout
// asks for and the window it gets can differ. The page fits its slot to the
// client bounds the controller reports, once the window is where the layout
// put it.
TEST_F(VisualGuidedSetterControllerWinTest, DockedBoundsReportedOnceLanded) {
  HWND fake_hwnd = reinterpret_cast<HWND>(0x12345);
  std::vector<gfx::Rect> reported;
  controller_->SetDockedBoundsCallback(base::BindLambdaForTesting(
      [&](const gfx::Rect& bounds) { reported.push_back(bounds); }));

  // Taller than kTestDockedRect asked for, at the origin it asked for.
  const gfx::Rect landed_window(1200, 300, 600, 500);
  const gfx::Rect landed_client(1200, 340, 600, 460);
  controller_->set_settings_window_rect(landed_window);
  controller_->set_settings_client_rect(landed_client);

  controller_->Start();
  controller_->test_finder()->TriggerFound(fake_hwnd);
  task_environment()->FastForwardBy(base::Milliseconds(100));

  // Reported once, not on every tick.
  ASSERT_EQ(reported.size(), 1u);
  EXPECT_EQ(reported.back(), ExpectedDockedBounds(landed_client));

  task_environment()->FastForwardBy(base::Milliseconds(500));
  EXPECT_EQ(reported.size(), 1u);

  controller_->Stop();
}

TEST_F(VisualGuidedSetterControllerWinTest, DockedBoundsWaitForWindowToLand) {
  HWND fake_hwnd = reinterpret_cast<HWND>(0x12345);
  std::vector<gfx::Rect> reported;
  controller_->SetDockedBoundsCallback(base::BindLambdaForTesting(
      [&](const gfx::Rect& bounds) { reported.push_back(bounds); }));

  // The window is still where Settings opened it: not the docked origin.
  controller_->set_settings_window_rect(gfx::Rect(1000, 300, 800, 600));
  controller_->set_settings_client_rect(gfx::Rect(1000, 340, 800, 560));

  controller_->Start();
  controller_->test_finder()->TriggerFound(fake_hwnd);
  task_environment()->FastForwardBy(base::Milliseconds(300));

  // Nothing to fit the slot to yet: those bounds are not the docked window's.
  EXPECT_TRUE(reported.empty());

  // The async move lands and the location hook fires.
  const gfx::Rect landed_client(1200, 340, 600, 460);
  controller_->set_settings_window_rect(gfx::Rect(1200, 300, 600, 500));
  controller_->set_settings_client_rect(landed_client);
  controller_->test_finder()->TriggerResized();

  ASSERT_EQ(reported.size(), 1u);
  EXPECT_EQ(reported.back(), ExpectedDockedBounds(landed_client));

  controller_->Stop();
}

TEST_F(VisualGuidedSetterControllerWinTest, DockedBoundsKeptWhenFloating) {
  HWND fake_hwnd = reinterpret_cast<HWND>(0x12345);
  std::vector<gfx::Rect> reported;
  controller_->SetDockedBoundsCallback(base::BindLambdaForTesting(
      [&](const gfx::Rect& bounds) { reported.push_back(bounds); }));

  controller_->set_settings_window_rect(gfx::Rect(1200, 300, 600, 500));
  controller_->set_settings_client_rect(gfx::Rect(1200, 340, 600, 460));

  controller_->Start();
  controller_->test_finder()->TriggerFound(fake_hwnd);
  task_environment()->FastForwardBy(base::Milliseconds(100));

  ASSERT_EQ(reported.size(), 1u);
  const gfx::Rect docked = reported.back();
  ASSERT_FALSE(docked.IsEmpty());

  // The user takes the window over: it is no longer in the slot.
  controller_->test_finder()->TriggerMoveSize(/*in_progress=*/true);

  ASSERT_EQ(reported.size(), 1u);
  EXPECT_EQ(reported.back(), docked);

  // Nor when the flow stops afterwards.
  ASSERT_EQ(reported.size(), 1u);
  EXPECT_EQ(reported.back(), docked);
}

TEST_F(VisualGuidedSetterControllerWinTest, DockedBoundsKeptOnStop) {
  HWND fake_hwnd = reinterpret_cast<HWND>(0x12345);
  std::vector<gfx::Rect> reported;
  controller_->SetDockedBoundsCallback(base::BindLambdaForTesting(
      [&](const gfx::Rect& bounds) { reported.push_back(bounds); }));

  controller_->set_settings_window_rect(gfx::Rect(1200, 300, 600, 500));
  controller_->set_settings_client_rect(gfx::Rect(1200, 340, 600, 460));

  controller_->Start();
  controller_->test_finder()->TriggerFound(fake_hwnd);
  task_environment()->FastForwardBy(base::Milliseconds(100));

  ASSERT_EQ(reported.size(), 1u);

  const gfx::Rect docked = reported.back();
  ASSERT_FALSE(docked.IsEmpty());

  // Closing the Settings window tears the flow down. The slot stays fitted.
  controller_->Stop();

  ASSERT_EQ(reported.size(), 1u);
  EXPECT_EQ(reported.back(), docked);
}

TEST_F(VisualGuidedSetterControllerWinTest, DockedBoundsResetOnRestart) {
  HWND fake_hwnd = reinterpret_cast<HWND>(0x12345);
  std::vector<gfx::Rect> reported;
  controller_->SetDockedBoundsCallback(base::BindLambdaForTesting(
      [&](const gfx::Rect& bounds) { reported.push_back(bounds); }));

  controller_->set_settings_window_rect(gfx::Rect(1200, 300, 600, 500));
  controller_->set_settings_client_rect(gfx::Rect(1200, 340, 600, 460));

  controller_->Start();
  controller_->test_finder()->TriggerFound(fake_hwnd);
  task_environment()->FastForwardBy(base::Milliseconds(100));

  ASSERT_EQ(reported.size(), 1u);
  const gfx::Rect first = reported.back();
  ASSERT_FALSE(first.IsEmpty());
  controller_->Stop();
  ASSERT_EQ(reported.size(), 1u);

  // The next flow docks a shorter window. Nothing is reported until it does,
  // and what is reported is the new window, not the old one.
  controller_->set_settings_window_rect(gfx::Rect(1200, 300, 600, 400));
  controller_->set_settings_client_rect(gfx::Rect(1200, 340, 600, 360));
  controller_->Start();
  controller_->test_finder()->TriggerFound(fake_hwnd);
  task_environment()->FastForwardBy(base::Milliseconds(100));

  ASSERT_EQ(reported.size(), 2u);
  EXPECT_NE(reported.back(), first);
  EXPECT_FALSE(reported.back().IsEmpty());
}
