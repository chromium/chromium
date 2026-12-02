// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/default_browser/visual_guided_setter_controller_win.h"

#include <windows.h>

#include <memory>
#include <optional>
#include <string_view>
#include <utility>

#include "base/base_paths.h"
#include "base/check.h"
#include "base/check_op.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/field_trial_params.h"
#include "base/metrics/histogram_functions.h"
#include "base/path_service.h"
#include "base/process/process.h"
#include "base/process/process_handle.h"
#include "base/scoped_observation.h"
#include "base/sequence_checker.h"
#include "base/task/single_thread_task_runner.h"
#include "base/task/task_runner.h"
#include "base/task/task_traits.h"
#include "base/task/thread_pool.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "base/types/expected.h"
#include "chrome/browser/default_browser/default_browser_features.h"
#include "chrome/browser/default_browser/win/settings_row_locator_win.h"
#include "chrome/browser/default_browser/win/settings_window_finder_win.h"
#include "chrome/browser/ui/webui/default_browser/guided_setter_overlay_window_win.h"
#include "chrome/browser/ui/webui/default_browser/visual_guided_setter_layout_utils.h"
#include "chrome/installer/util/shell_util.h"
#include "content/public/browser/visibility.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/common/url_constants.h"
#include "ui/color/color_id.h"
#include "ui/color/color_provider.h"
#include "ui/display/display.h"
#include "ui/display/screen.h"
#include "ui/display/win/screen_win.h"
#include "ui/display/win/screen_win_display.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/geometry/vector2d.h"
#include "ui/gfx/win/hwnd_util.h"
#include "ui/views/view.h"
#include "ui/views/widget/widget.h"
#include "ui/views/win/hwnd_util.h"
#include "url/gurl.h"

namespace {

bool IsDefaultBrowserWebUiUrl(const GURL& url) {
  return url.SchemeIs(content::kChromeUIScheme) &&
         url.host().starts_with("default-browser");
}

}  // namespace

VisualGuidedSetterControllerWin::VisualGuidedSetterControllerWin(
    views::Widget* parent_widget)
    : parent_widget_(parent_widget),
      is_continuous_docking_enabled_(
          default_browser::IsVisualGuidedSetterDockingEnabled()) {
  CHECK(parent_widget_);
  widget_observation_.Observe(parent_widget_);

  CHECK(parent_widget_->GetNativeWindow());
  chrome_hwnd_ = views::HWNDForNativeWindow(parent_widget_->GetNativeWindow());
  CHECK(::IsWindow(chrome_hwnd_));
}

VisualGuidedSetterControllerWin::~VisualGuidedSetterControllerWin() {
  Stop();
}

void VisualGuidedSetterControllerWin::Start() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (is_running_) {
    return;
  }

  CHECK(parent_widget_ && chrome_hwnd_);

  is_running_ = true;
  is_degraded_ = false;
  outcome_ = std::nullopt;
  last_applied_settings_rect_.reset();
  settled_settings_rect_.reset();
  last_reported_docked_bounds_ = gfx::Rect();
  last_known_chrome_bounds_ = gfx::Rect();
  last_known_chrome_active_ = parent_widget_->IsActive();

  if (!overlay_) {
    overlay_ = std::make_unique<GuidedSetterOverlayWindowWin>(
        parent_widget_->GetNativeWindow());
    UpdateOverlayColor();
  }

  LaunchSettings();
  StartFindSettingsWindow();
}

void VisualGuidedSetterControllerWin::Stop() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!is_running_) {
    return;
  }
  TearDownInternal();
}

void VisualGuidedSetterControllerWin::SetTopmostPolicy(TopmostPolicy policy) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  topmost_policy_ = policy;
  if (is_running_ && IsSettingsWindowValid()) {
    UpdateDockedLayout();
  }
}

void VisualGuidedSetterControllerWin::SetWebContents(
    content::WebContents* web_contents) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  content::WebContentsObserver::Observe(web_contents);

  if (is_running_) {
    UpdateDockedLayout();
  }
}

void VisualGuidedSetterControllerWin::SetErrorCallback(ErrorCallback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  error_callback_ = std::move(callback);
}

void VisualGuidedSetterControllerWin::SetDockedBoundsCallback(
    DockedBoundsCallback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  docked_bounds_callback_ = std::move(callback);
}

void VisualGuidedSetterControllerWin::ReportDockedSettingsBounds() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!last_applied_settings_rect_ || !web_contents() ||
      !IsSettingsWindowValid()) {
    return;
  }

  // The layout is applied with SWP_ASYNCWINDOWPOS, so the window can still be
  // wherever Settings opened when this runs. Its origin is the tell: Windows
  // honors that even when the app's minimum size clamps the requested size.
  std::optional<gfx::Rect> window_rect = GetSettingsWindowScreenRect();
  if (!window_rect ||
      window_rect->origin() != last_applied_settings_rect_->origin()) {
    return;
  }

  std::optional<gfx::Rect> client_rect = GetSettingsWindowClientScreenRect();
  if (!client_rect) {
    return;
  }

  // Back into the page's coordinate space: DIP, relative to the WebUI
  // viewport, the inverse of GetAnchorRectScreenDip().
  gfx::Rect bounds =
      display::win::GetScreenWin()->ScreenToDIPRect(chrome_hwnd_, *client_rect);
  bounds.Offset(-web_contents()->GetViewBounds().OffsetFromOrigin());
  NotifyDockedSettingsBounds(bounds);
}

void VisualGuidedSetterControllerWin::NotifyDockedSettingsBounds(
    const gfx::Rect& bounds) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (bounds == last_reported_docked_bounds_) {
    return;
  }
  last_reported_docked_bounds_ = bounds;
  if (docked_bounds_callback_) {
    docked_bounds_callback_.Run(bounds);
  }
}

void VisualGuidedSetterControllerWin::NotifyErrorState(bool is_error) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (last_reported_error_ != is_error) {
    last_reported_error_ = is_error;
    if (error_callback_) {
      error_callback_.Run(is_error);
    }
  }
}

void VisualGuidedSetterControllerWin::SetAnchorRectInWebUi(
    const gfx::Rect& rect) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  anchor_rect_in_webui_ = rect;
  has_anchor_rect_ = !rect.IsEmpty();
  if (!is_running_) {
    return;
  }
  UpdateDockedLayout();
}

void VisualGuidedSetterControllerWin::OnWidgetBoundsChanged(
    views::Widget* widget,
    const gfx::Rect& new_bounds) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK_EQ(widget, parent_widget_);
  if (!is_running_) {
    return;
  }
  if (is_continuous_docking_enabled_) {
    UpdateDockedLayout();
    return;
  }
  MaybeDegradeOnChromeWindowBoundsChanged(new_bounds);
}

void VisualGuidedSetterControllerWin::OnWidgetDestroyed(views::Widget* widget) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK_EQ(widget, parent_widget_);
  Stop();
  widget_observation_.Reset();
  parent_widget_ = nullptr;
  chrome_hwnd_ = nullptr;
}

void VisualGuidedSetterControllerWin::OnWidgetVisibilityChanged(
    views::Widget* widget,
    bool visible) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK_EQ(widget, parent_widget_);
  if (!is_running_) {
    return;
  }
  if (!visible) {
    // Without continuous docking this degrades the flow.
    OnWebContentsHidden();
    return;
  }
  if (web_contents() &&
      web_contents()->GetVisibility() != content::Visibility::VISIBLE) {
    return;
  }
  if (IsSettingsWindowValid()) {
    ResumeLayoutObservation();
  }
  UpdateDockedLayout();
}

void VisualGuidedSetterControllerWin::OnWidgetActivationChanged(
    views::Widget* widget,
    bool active) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK_EQ(widget, parent_widget_);
  if (!is_running_) {
    return;
  }
  last_known_chrome_active_ = active;
  if (active && !is_continuous_docking_enabled_) {
    // Without continuous docking nothing re-asserts the Settings window's
    // z-order, so activating Chrome brings it in front of the arrangement.
    MaybeDegradeOnUserDisturbance(Outcome::kChromeWindowActivated);
  }
  // Re-applies the z-order: once Chrome loses focus, e.g. to the Settings
  // window to press "Set default", Settings must stop being topmost. A no-op
  // once the flow has degraded.
  UpdateDockedLayout();
}

void VisualGuidedSetterControllerWin::OnWidgetShowStateChanged(
    views::Widget* widget) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK_EQ(widget, parent_widget_);
  if (!is_running_) {
    return;
  }
  if (!is_continuous_docking_enabled_) {
    // Minimize, maximize and restore all land here; the bounds tell which.
    MaybeDegradeOnChromeWindowBoundsChanged(
        parent_widget_->GetWindowBoundsInScreen());
    return;
  }
  UpdateDockedLayout();
}

void VisualGuidedSetterControllerWin::OnWidgetThemeChanged(
    views::Widget* widget) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK_EQ(widget, parent_widget_);
  UpdateOverlayColor();
}

void VisualGuidedSetterControllerWin::OnVisibilityChanged(
    content::Visibility visibility) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!is_running_) {
    return;
  }
  if (visibility != content::Visibility::VISIBLE) {
    OnWebContentsHidden();
    return;
  }
  if (parent_widget_ && !parent_widget_->IsVisible()) {
    return;
  }
  if (IsSettingsWindowValid()) {
    ResumeLayoutObservation();
  }
  UpdateDockedLayout();
}

void VisualGuidedSetterControllerWin::PrimaryPageChanged(content::Page& page) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!is_running_) {
    return;
  }
  if (!web_contents() ||
      !IsDefaultBrowserWebUiUrl(web_contents()->GetLastCommittedURL())) {
    outcome_ = Outcome::kSuccess;
    CloseSettingsWindow();
    Stop();
    return;
  }
  UpdateDockedLayout();
}

void VisualGuidedSetterControllerWin::LaunchSettings() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // Querying base::FILE_EXE and launching the Settings shell URI may block, so
  // run it off the UI thread.
  base::ThreadPool::CreateCOMSTATaskRunner(
      {base::MayBlock(), base::TaskPriority::USER_VISIBLE})
      ->PostTaskAndReplyWithResult(
          FROM_HERE, base::BindOnce([]() {
            base::FilePath chrome_exe;
            return base::PathService::Get(base::FILE_EXE, &chrome_exe) &&
                   ShellUtil::ShowMakeChromeDefaultSystemUI(chrome_exe);
          }),
          base::BindOnce(
              &VisualGuidedSetterControllerWin::OnLaunchSettingsResult,
              weak_ptr_factory_.GetWeakPtr()));
}

void VisualGuidedSetterControllerWin::OnLaunchSettingsResult(bool succeeded) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!is_running_ || succeeded) {
    return;
  }

  outcome_ = Outcome::kSettingsLaunchFailed;
  NotifyErrorState(true);
  TearDownInternal();
}

void VisualGuidedSetterControllerWin::StartFindSettingsWindow() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  find_settings_start_time_ = base::TimeTicks::Now();
  if (!settings_window_finder_) {
    settings_window_finder_ = CreateSettingsWindowFinder();
  }
  settings_window_finder_->Start(
      default_browser::kFindSettingsTimeout.Get(),
      base::BindOnce(&VisualGuidedSetterControllerWin::OnSettingsWindowFound,
                     weak_ptr_factory_.GetWeakPtr()),
      base::BindOnce(&VisualGuidedSetterControllerWin::OnFindSettingsTimeout,
                     weak_ptr_factory_.GetWeakPtr()));
}

void VisualGuidedSetterControllerWin::OnSettingsWindowFound(
    HWND hwnd,
    base::Process process) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(hwnd);
  CHECK(process.IsValid());

  if (!find_settings_start_time_.is_null()) {
    base::UmaHistogramTimes("DefaultBrowser.VisualGuide.EventHookDiscoveryTime",
                            base::TimeTicks::Now() - find_settings_start_time_);
    find_settings_start_time_ = base::TimeTicks();
  }

  settings_hwnd_ = hwnd;
  settings_process_ = std::move(process);

  if ((web_contents() &&
       web_contents()->GetVisibility() != content::Visibility::VISIBLE) ||
      (parent_widget_ && !parent_widget_->IsVisible())) {
    OnWebContentsHidden();
    return;
  }

  ResumeLayoutObservation();
  UpdateDockedLayout();
}

void VisualGuidedSetterControllerWin::OnFindSettingsTimeout() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  find_settings_start_time_ = base::TimeTicks();
  outcome_ = Outcome::kSettingsWindowNotFound;
  NotifyErrorState(true);
  TearDownInternal();
}

void VisualGuidedSetterControllerWin::StartRuntimeTimers() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  constexpr base::TimeDelta kDockTickInterval = base::Milliseconds(100);
  if (!dock_timer_.IsRunning()) {
    dock_timer_.Start(FROM_HERE, kDockTickInterval,
                      base::BindRepeating(
                          &VisualGuidedSetterControllerWin::UpdateDockedLayout,
                          // base::Unretained is safe because dock_timer_ is
                          // owned by `this` and destroyed before `this`.
                          base::Unretained(this)));
  }
}

void VisualGuidedSetterControllerWin::StopAllTimers() {
  if (settings_window_finder_) {
    settings_window_finder_->Stop();
    settings_window_finder_->StopObservingLocationChanges();
  }
  dock_timer_.Stop();
  measure_debounce_timer_.Stop();
}

void VisualGuidedSetterControllerWin::ResumeLayoutObservation() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (is_degraded_) {
    return;
  }
  if (is_continuous_docking_enabled_) {
    StartRuntimeTimers();
  }

  if (settings_window_finder_) {
    // Observed in both modes. Continuous docking re-imposes the docked rect on
    // every tick, so it needs to know the user has taken the window over at
    // least as much as the event-driven mode does; a redundant re-dock from a
    // location change costs nothing, since an unchanged rect is applied with
    // SWP_NOMOVE | SWP_NOSIZE.
    settings_window_finder_->StartObservingLocationChanges(
        settings_hwnd_,
        base::BindRepeating(
            &VisualGuidedSetterControllerWin::UpdateDockedLayout,
            weak_ptr_factory_.GetWeakPtr()));
    settings_window_finder_->SetMoveSizeCallback(base::BindRepeating(
        &VisualGuidedSetterControllerWin::OnSettingsWindowMoveSize,
        weak_ptr_factory_.GetWeakPtr()));
  }
}

void VisualGuidedSetterControllerWin::PauseLayoutObservation() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (settings_window_finder_) {
    settings_window_finder_->StopObservingLocationChanges();
  }
  dock_timer_.Stop();
  // Forget the size so it is measured once visible again.
  if (measure_debounce_timer_.IsRunning()) {
    measure_debounce_timer_.Stop();
    last_seen_settings_size_.reset();
  }
}

void VisualGuidedSetterControllerWin::OnWebContentsHidden() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  const bool is_occluded = web_contents() && web_contents()->GetVisibility() ==
                                                 content::Visibility::OCCLUDED;
  if (!is_occluded) {
    MaybeDegradeOnUserDisturbance(Outcome::kChromeWindowHidden);
    if (!is_running_) {
      // The Settings window turned out to be closed, which ended the flow.
      return;
    }
  }
  HideOverlayArrow();
  if (!is_degraded_ && IsSettingsWindowAlive()) {
    // Drop HWND_TOPMOST so the Settings window behaves like a normal floating
    // window and doesn't remain pinned on top of Chrome while viewing other
    // tabs. We avoid calling ::ShowWindow(SW_HIDE) because hiding external
    // UWP apps (SystemSettings.exe) suspends their UI thread and breaks input
    // control.
    HWND insert_after =
        (!is_occluded && chrome_hwnd_ && ::IsWindow(chrome_hwnd_))
            ? chrome_hwnd_
            : HWND_NOTOPMOST;
    ::SetWindowPos(
        settings_hwnd_, insert_after, 0, 0, 0, 0,
        SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
  }
  PauseLayoutObservation();
}

void VisualGuidedSetterControllerWin::UpdateDockedLayout() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!is_running_ || is_degraded_) {
    return;
  }
  if (!web_contents() ||
      web_contents()->GetVisibility() != content::Visibility::VISIBLE) {
    return;
  }
  if (IsSettingsWindowClosed()) {
    outcome_ = Outcome::kSettingsWindowClosed;
    TearDownInternal();
    return;
  }
  if (ShouldDegradeOnUserDisturbance()) {
    // Without continuous docking the guide places the window once and then
    // only re-applies that placement, which would undo whatever the user did
    // to the window (the layout restores a minimized or maximized window).
    if (HasUserChangedSettingsWindow()) {
      EnterDegradedFloating(Outcome::kSettingsWindowStateChanged);
      return;
    }
    MaybeRecordSettledSettingsRect();
  }
  if (!IsSettingsWindowValid()) {
    // Reachable for a latched window that is not closed but is not showable
    // either minimized, or cloaked because the whole desktop is inactive.
    // Both are exempted from IsSettingsWindowClosed() above, so the flow stays
    // alive; only the arrow must not be left pointing at a hidden window.
    UpdateOverlay();
    return;
  }

  std::optional<gfx::Rect> anchor_rect_screen = GetAnchorRectScreen();
  if (!anchor_rect_screen.has_value()) {
    // If the anchor is unavailable (e.g. Chrome window was closed), enter
    // degraded floating mode.
    EnterDegradedFloating(Outcome::kStageTooSmall);
    return;
  }

  if (!visual_guided_setter::IsAnchorLargeEnoughForDocking(
          GetAnchorRectScreenDip())) {
    EnterDegradedFloating(Outcome::kStageTooSmall);
    return;
  }

  const gfx::Rect settings_target = ComputeDockedSettingsRect();

  if (!visual_guided_setter::IsSettingsLayoutStableForDocking(
          settings_hwnd_, settings_target)) {
    EnterDegradedFloating(Outcome::kSettingsLayoutUnstable);
    return;
  }

  bool dpi_compatible =
      IsDpiCompatibleForDocking(chrome_hwnd_, settings_target);
  if (!dpi_compatible) {
    EnterDegradedFloating(Outcome::kDpiMismatch);
    return;
  }

  NotifyErrorState(false);

  if (last_applied_settings_rect_ != settings_target) {
    // A new placement has to land before it can be compared against.
    settled_settings_rect_.reset();
  }
  ApplySettingsRectAndZOrder(settings_target, GetSettingsWindowInsertAfter());
  last_applied_settings_rect_ = settings_target;
  last_known_chrome_bounds_ = parent_widget_->GetWindowBoundsInScreen();
  UpdateOverlay();
  ReportDockedSettingsBounds();
}

gfx::Rect VisualGuidedSetterControllerWin::ComputeDockedSettingsRect() const {
  const gfx::Rect work_area =
      display::win::GetScreenWin()
          ->GetScreenWinDisplayWithDisplayId(
              display::Screen::Get()
                  ->GetDisplayNearestWindow(parent_widget_->GetNativeWindow())
                  .id())
          .screen_work_rect();
  gfx::Rect anchor_rect_screen_dip = anchor_rect_in_webui_;
  if (web_contents()) {
    anchor_rect_screen_dip.Offset(
        web_contents()->GetViewBounds().OffsetFromOrigin());
  } else if (parent_widget_ && parent_widget_->GetContentsView()) {
    anchor_rect_screen_dip.Offset(parent_widget_->GetContentsView()
                                      ->GetBoundsInScreen()
                                      .OffsetFromOrigin());
  }
  return visual_guided_setter::ComputeDockedSettingsRectFromAnchor(
      chrome_hwnd_, anchor_rect_screen_dip, work_area, settings_hwnd_);
}

HWND VisualGuidedSetterControllerWin::GetSettingsWindowInsertAfter() const {
  HWND insert_after = HWND_TOPMOST;
  if (topmost_policy_ == TopmostPolicy::kRequiresFocus &&
      !IsChromeWindowActive()) {
    insert_after = HWND_NOTOPMOST;
  }
  return insert_after;
}

void VisualGuidedSetterControllerWin::OnSettingsWindowMoveSize(
    bool in_progress) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!in_progress || is_degraded_ || !is_running_) {
    return;
  }
  // The user has taken the window over, so stop docking it.
  EnterDegradedFloating(Outcome::kUserRepositioned);
}

bool VisualGuidedSetterControllerWin::ShouldDegradeOnUserDisturbance() const {
  // With continuous docking the Settings window follows the Chrome window and
  // re-asserts its z-order, so a disturbance is recoverable and must not tear
  // the guide down. Before the first placement nothing has been arranged, and
  // a degraded flow has already reported itself.
  return !is_continuous_docking_enabled_ && is_running_ && !is_degraded_ &&
         settings_hwnd_ && last_applied_settings_rect_.has_value();
}

void VisualGuidedSetterControllerWin::MaybeDegradeOnUserDisturbance(
    Outcome reason) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!ShouldDegradeOnUserDisturbance()) {
    return;
  }
  if (IsSettingsWindowClosed()) {
    outcome_ = Outcome::kSettingsWindowClosed;
    TearDownInternal();
    return;
  }
  if (HasUserChangedSettingsWindow()) {
    EnterDegradedFloating(Outcome::kSettingsWindowStateChanged);
    return;
  }
  EnterDegradedFloating(reason);
}

void VisualGuidedSetterControllerWin::MaybeDegradeOnChromeWindowBoundsChanged(
    const gfx::Rect& new_bounds) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!ShouldDegradeOnUserDisturbance()) {
    return;
  }
  if (IsWindowMinimized(chrome_hwnd_) || !parent_widget_->IsVisible()) {
    MaybeDegradeOnUserDisturbance(Outcome::kChromeWindowHidden);
    return;
  }
  if (new_bounds == last_known_chrome_bounds_) {
    return;
  }
  MaybeDegradeOnUserDisturbance(Outcome::kChromeWindowRepositioned);
}

bool VisualGuidedSetterControllerWin::HasUserChangedSettingsWindow() const {
  if (IsWindowMinimized(settings_hwnd_) || IsWindowMaximized(settings_hwnd_)) {
    return true;
  }
  if (!settled_settings_rect_) {
    return false;
  }
  std::optional<gfx::Rect> current = GetSettingsWindowScreenRect();
  return current && *current != *settled_settings_rect_;
}

void VisualGuidedSetterControllerWin::MaybeRecordSettledSettingsRect() {
  if (settled_settings_rect_ || !last_applied_settings_rect_) {
    return;
  }
  // The origin is the tell that the placement has landed: Windows honors it
  // even when the app's minimum size clamps the requested size.
  std::optional<gfx::Rect> current = GetSettingsWindowScreenRect();
  if (current && current->origin() == last_applied_settings_rect_->origin()) {
    settled_settings_rect_ = current;
  }
}

bool VisualGuidedSetterControllerWin::IsSettingsWindowAlive() const {
  return settings_hwnd_ && IsWindowAlive(settings_hwnd_);
}

bool VisualGuidedSetterControllerWin::IsSettingsWindowValid() const {
  return IsSettingsWindowAlive() && IsWindowOnScreen(settings_hwnd_) &&
         !IsWindowCloaked(settings_hwnd_);
}

bool VisualGuidedSetterControllerWin::IsSettingsWindowClosed() const {
  if (!settings_hwnd_) {
    return false;
  }
  if (!IsWindowAlive(settings_hwnd_)) {
    return true;
  }
  // Closing a UWP window such as Settings often does not destroy its
  // ApplicationFrameWindow: the frame is kept alive hidden or DWM-cloaked
  // while the process is suspended. Treat the latched window as closed when
  // it is no longer genuinely visible — unless that is explained by
  // something other than a close:
  // - a minimized window is cloaked by the shell but the user can restore it;
  // - when the Chrome window is cloaked too, the whole desktop went inactive
  //   (virtual desktop switch, Win+D), which says nothing about Settings.
  if (IsWindowMinimized(settings_hwnd_)) {
    return false;
  }
  if (chrome_hwnd_ && IsWindowAlive(chrome_hwnd_) &&
      IsWindowCloaked(chrome_hwnd_)) {
    return false;
  }
  return !IsWindowOnScreen(settings_hwnd_) || IsWindowCloaked(settings_hwnd_);
}

bool VisualGuidedSetterControllerWin::IsWindowAlive(HWND hwnd) const {
  return ::IsWindow(hwnd);
}

bool VisualGuidedSetterControllerWin::IsWindowOnScreen(HWND hwnd) const {
  return ::IsWindowVisible(hwnd);
}

bool VisualGuidedSetterControllerWin::IsWindowCloaked(HWND hwnd) const {
  return gfx::IsWindowCloaked(hwnd);
}

bool VisualGuidedSetterControllerWin::IsWindowMinimized(HWND hwnd) const {
  return ::IsIconic(hwnd);
}

bool VisualGuidedSetterControllerWin::IsWindowMaximized(HWND hwnd) const {
  return ::IsZoomed(hwnd);
}

std::optional<gfx::Rect> VisualGuidedSetterControllerWin::GetAnchorRectScreen()
    const {
  if (!has_anchor_rect_ || !chrome_hwnd_ || !::IsWindow(chrome_hwnd_) ||
      !parent_widget_ || !parent_widget_->GetContentsView()) {
    return std::nullopt;
  }

  gfx::Rect anchor_rect_dip = GetAnchorRectScreenDip();

  // Scale to physical screen pixels using the monitor's DPI scaling factor so
  // that the overlay and docked window align correctly regardless of display
  // scaling.
  gfx::Rect anchor_rect = display::win::GetScreenWin()->DIPToScreenRect(
      chrome_hwnd_, anchor_rect_dip);

  if (anchor_rect.IsEmpty()) {
    return std::nullopt;
  }

  return anchor_rect;
}

void VisualGuidedSetterControllerWin::EnterDegradedFloating(Outcome reason) {
  outcome_ = reason;
  HideOverlayArrow();
  // Degraded is for the rest of this flow, and the arrow is gone with it.
  StopRowMeasurement();
  if (IsSettingsWindowAlive()) {
    ::SetWindowPos(
        settings_hwnd_, HWND_NOTOPMOST, 0, 0, 0, 0,
        SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
  }
  is_degraded_ = true;
  base::UmaHistogramEnumeration("DefaultBrowser.VisualGuide.Outcome", reason);
  NotifyErrorState(true);
}

void VisualGuidedSetterControllerWin::ApplySettingsRectAndZOrder(
    const gfx::Rect& target_rect,
    HWND insert_after) {
  if (!IsSettingsWindowValid()) {
    return;
  }
  WINDOWPLACEMENT placement;
  placement.length = sizeof(placement);
  if (::GetWindowPlacement(settings_hwnd_, &placement) &&
      placement.showCmd != SW_SHOWNORMAL) {
    ::ShowWindow(settings_hwnd_, SW_RESTORE);
  }

  UINT flags = SWP_NOACTIVATE | SWP_SHOWWINDOW | SWP_ASYNCWINDOWPOS;
  RECT current_rect;
  if (::GetWindowRect(settings_hwnd_, &current_rect)) {
    gfx::Rect current(current_rect);
    if (current == target_rect || current == settled_settings_rect_) {
      flags |= SWP_NOMOVE | SWP_NOSIZE;
    }
  }

  bool is_currently_topmost =
      (::GetWindowLong(settings_hwnd_, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0;
  bool want_topmost = (insert_after == HWND_TOPMOST);
  if (is_currently_topmost == want_topmost) {
    flags |= SWP_NOZORDER;
  }

  ::SetWindowPos(settings_hwnd_, insert_after, target_rect.x(), target_rect.y(),
                 target_rect.width(), target_rect.height(), flags);
}

void VisualGuidedSetterControllerWin::UpdateOverlay() {
  if (!overlay_) {
    return;
  }
  if (!is_running_ || is_degraded_ || !IsSettingsWindowValid() ||
      !chrome_hwnd_ || ::IsIconic(chrome_hwnd_) ||
      (parent_widget_ && parent_widget_->IsMinimized())) {
    HideOverlayArrow();
    return;
  }

  if (!web_contents() ||
      web_contents()->GetVisibility() != content::Visibility::VISIBLE ||
      !IsDefaultBrowserWebUiUrl(web_contents()->GetLastCommittedURL())) {
    HideOverlayArrow();
    return;
  }

  std::optional<gfx::Rect> anchor_rect_screen = GetAnchorRectScreen();
  if (!anchor_rect_screen.has_value()) {
    HideOverlayArrow();
    return;
  }

  std::optional<gfx::Rect> settings_rect = GetSettingsWindowScreenRect();
  if (!settings_rect.has_value()) {
    HideOverlayArrow();
    return;
  }

  MaybeScheduleRowMeasurement(settings_rect->size());

  // Only point at a measured row.
  if (!measured_arrow_offset_px_.has_value()) {
    HideOverlayArrow();
    return;
  }

  ShowOverlayArrow(visual_guided_setter::ComputeArrowStartPointFromAnchor(
                       *anchor_rect_screen),
                   visual_guided_setter::ComputeArrowEndPoint(
                       *settings_rect, *measured_arrow_offset_px_));
}

void VisualGuidedSetterControllerWin::MaybeScheduleRowMeasurement(
    const gfx::Size& settings_size) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  // Restarting the debounce on every layout pass would keep it from firing.
  if (stopped_measuring_ || last_seen_settings_size_ == settings_size) {
    return;
  }

  last_seen_settings_size_ = settings_size;
  measured_arrow_offset_px_.reset();
  ScheduleRowMeasurement(kMeasureDebounce);
}

void VisualGuidedSetterControllerWin::ScheduleRowMeasurement(
    base::TimeDelta delay) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  measure_debounce_timer_.Start(
      FROM_HERE, delay,
      base::BindOnce(&VisualGuidedSetterControllerWin::MeasureRowNow,
                     weak_ptr_factory_.GetWeakPtr()));
}

void VisualGuidedSetterControllerWin::MeasureRowNow() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  if (stopped_measuring_ || !last_seen_settings_size_) {
    return;
  }

  // A reused handle could now belong to a Chrome window, and querying one
  // turns on Chrome's accessibility mode. The probe re-checks too.
  if (!is_running_ || is_degraded_ || !IsSettingsWindowValid() ||
      !IsValidSettingsProcess(settings_hwnd_)) {
    // Lets the next layout pass reschedule this size.
    last_seen_settings_size_.reset();
    return;
  }

  // The service gets its own handle to the Settings process. Opening one is
  // not cheap (see base::Process::Duplicate()), so it happens on the thread
  // pool, by pid rather than from `settings_process_`, which the pool must not
  // touch: `settings_process_` pins the pid for as long as this flow holds it,
  // and TearDownInternal(), which closes it, also drops this reply.
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, {base::MayBlock(), base::TaskPriority::USER_VISIBLE},
      base::BindOnce(
          [](base::ProcessId pid) {
            return pid == base::kNullProcessId
                       ? base::Process()
                       : base::Process::OpenWithAccess(
                             pid, PROCESS_QUERY_LIMITED_INFORMATION);
          },
          settings_process_.IsValid() ? settings_process_.Pid()
                                      : base::kNullProcessId),
      base::BindOnce(&VisualGuidedSetterControllerWin::OnSettingsProcessOpened,
                     weak_ptr_factory_.GetWeakPtr(),
                     *last_seen_settings_size_));
}

void VisualGuidedSetterControllerWin::OnSettingsProcessOpened(
    gfx::Size measured_size,
    base::Process settings_process) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  // The flow may have moved on while the handle was being opened.
  if (stopped_measuring_ || !is_running_ || is_degraded_ ||
      last_seen_settings_size_ != measured_size) {
    return;
  }

  if (!row_locator_) {
    row_locator_ = CreateSettingsRowLocator();
  }
  if (!row_locator_) {
    last_seen_settings_size_.reset();
    return;
  }

  // An invalid handle (the process exited meanwhile) is answered kWindowGone.
  row_locator_->Measure(
      settings_hwnd_, std::move(settings_process),
      base::BindOnce(&VisualGuidedSetterControllerWin::OnRowMeasured,
                     weak_ptr_factory_.GetWeakPtr(), measured_size));
}

void VisualGuidedSetterControllerWin::OnRowMeasured(
    gfx::Size measured_size,
    SettingsRowLocatorWin::Result result) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  // A superseded request is followed by a newer one, and a reply for a size
  // the window has since left says nothing about where the row is now.
  // Neither counts as a failure.
  using FailureReason = SettingsRowLocatorWin::FailureReason;
  const bool superseded =
      !result.has_value() && result.error() == FailureReason::kSuperseded;
  if (!is_running_ || superseded || last_seen_settings_size_ != measured_size) {
    return;
  }

  if (!result.has_value()) {
    if (++consecutive_measurement_failures_ >=
        kMaxConsecutiveMeasurementFailures) {
      StopRowMeasurement();
      return;
    }
    // The layout pass alone would not try again: the size has not changed.
    // Retrying lets the budget run on a window that has since settled.
    ScheduleRowMeasurement(kMeasureRetryDelay);
    return;
  }

  consecutive_measurement_failures_ = 0;
  // A retry still pending for this size is moot now.
  measure_debounce_timer_.Stop();
  measured_arrow_offset_px_ = *result;
  UpdateOverlay();
}

void VisualGuidedSetterControllerWin::StopRowMeasurement() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  stopped_measuring_ = true;
  measure_debounce_timer_.Stop();
  // Also ends a measurement in flight, and with it the service process, which
  // would otherwise keep probing for up to its full wait. Safe from within the
  // locator's own reply: nothing in it runs after the callback.
  row_locator_.reset();
}

std::optional<gfx::Rect>
VisualGuidedSetterControllerWin::GetSettingsWindowScreenRect() const {
  RECT rect_win;
  if (!::GetWindowRect(settings_hwnd_, &rect_win)) {
    return std::nullopt;
  }
  gfx::Rect rect(rect_win);
  if (rect.IsEmpty()) {
    return std::nullopt;
  }
  return rect;
}

std::optional<gfx::Rect>
VisualGuidedSetterControllerWin::GetSettingsWindowClientScreenRect() const {
  RECT client_win;
  if (!::GetClientRect(settings_hwnd_, &client_win)) {
    return std::nullopt;
  }

  POINT origin = {client_win.left, client_win.top};
  if (!::ClientToScreen(settings_hwnd_, &origin)) {
    return std::nullopt;
  }

  gfx::Rect rect(origin.x, origin.y, client_win.right, client_win.bottom);

  if (rect.IsEmpty()) {
    return std::nullopt;
  }

  return rect;
}

void VisualGuidedSetterControllerWin::ShowOverlayArrow(const gfx::Point& start,
                                                       const gfx::Point& end) {
  if (overlay_) {
    overlay_->UpdateAndShow(start, end);
  }
}

void VisualGuidedSetterControllerWin::HideOverlayArrow() {
  if (overlay_) {
    overlay_->Hide();
  }
}

void VisualGuidedSetterControllerWin::UpdateOverlayColor() {
  if (!overlay_ || !parent_widget_) {
    return;
  }

  const ui::ColorProvider* provider = parent_widget_->GetColorProvider();
  if (!provider) {
    return;
  }

  overlay_->SetArrowColor(provider->GetColor(ui::kColorSysPrimary));
}

gfx::Rect VisualGuidedSetterControllerWin::GetAnchorRectScreenDip() const {
  CHECK(web_contents());
  gfx::Rect anchor_rect_dip = anchor_rect_in_webui_;
  anchor_rect_dip.Offset(web_contents()->GetViewBounds().OffsetFromOrigin());
  return anchor_rect_dip;
}

bool VisualGuidedSetterControllerWin::IsChromeWindowActive() const {
  if (chrome_hwnd_ && ::IsWindow(chrome_hwnd_)) {
    return ::GetForegroundWindow() == chrome_hwnd_;
  }
  return last_known_chrome_active_;
}

void VisualGuidedSetterControllerWin::CloseSettingsWindow() {
  if (IsSettingsWindowAlive() && IsValidSettingsProcess(settings_hwnd_)) {
    ::SetWindowPos(
        settings_hwnd_, HWND_NOTOPMOST, 0, 0, 0, 0,
        SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
    ::PostMessage(settings_hwnd_, WM_CLOSE, 0, 0);
  }
}

bool VisualGuidedSetterControllerWin::IsValidSettingsProcess(HWND hwnd) const {
  // While `settings_process_` is held its pid is not reused, even after it
  // exits, so a pid match below is that process's window. IsRunning() (a
  // zero-timeout wait on the handle) rules out an exited one up front.
  if (!hwnd || !settings_process_.IsValid() || !settings_process_.IsRunning()) {
    return false;
  }
  DWORD pid = 0;
  ::GetWindowThreadProcessId(hwnd, &pid);
  return pid != 0 && pid == settings_process_.Pid();
}

std::unique_ptr<SettingsWindowFinderWin>
VisualGuidedSetterControllerWin::CreateSettingsWindowFinder() {
  return std::make_unique<SettingsWindowFinderWin>();
}

std::unique_ptr<SettingsRowLocatorWin>
VisualGuidedSetterControllerWin::CreateSettingsRowLocator() {
  return std::make_unique<SettingsRowLocatorWin>();
}

bool VisualGuidedSetterControllerWin::IsDpiCompatibleForDocking(
    HWND hwnd,
    const gfx::Rect& target_rect) const {
  return visual_guided_setter::IsDpiCompatibleForDocking(hwnd, target_rect);
}

void VisualGuidedSetterControllerWin::TearDownInternal() {
  StopAllTimers();
  // Invalidate any outstanding weak replies.
  weak_ptr_factory_.InvalidateWeakPtrs();

  HideOverlayArrow();
  overlay_.reset();

  measured_arrow_offset_px_.reset();
  last_seen_settings_size_.reset();
  consecutive_measurement_failures_ = 0;
  stopped_measuring_ = false;
  // Abandons a measurement in flight, and with it the service process.
  row_locator_.reset();

  if (IsSettingsWindowAlive()) {
    ::SetWindowPos(
        settings_hwnd_, HWND_NOTOPMOST, 0, 0, 0, 0,
        SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
  }

  settings_hwnd_ = nullptr;
  settings_process_.Close();
  last_applied_settings_rect_.reset();
  settled_settings_rect_.reset();

  if (is_running_ && !is_degraded_) {
    base::UmaHistogramEnumeration(
        "DefaultBrowser.VisualGuide.Outcome",
        outcome_.value_or(Outcome::kSettingsWindowClosed));
  }

  if (outcome_.has_value() && outcome_.value() != Outcome::kSuccess) {
    NotifyErrorState(true);
  }

  is_running_ = false;
  is_degraded_ = false;
}
