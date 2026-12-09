// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WAAP_INITIAL_WEBUI_WINDOW_METRICS_MANAGER_H_
#define CHROME_BROWSER_UI_WAAP_INITIAL_WEBUI_WINDOW_METRICS_MANAGER_H_

#include <optional>

#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "chrome/browser/ui/waap/initial_webui_metrics_dispatcher.h"
#include "chrome/browser/ui/waap/waap_utils.h"
#include "ui/base/unowned_user_data/scoped_unowned_user_data.h"

class WaapUIMetricsService;
class BrowserWindowInterface;

// Manages the recording of InitialWebUI latency metrics related to the
// creation and first paint of browser windows and its UI elements, e.g.
// ReloadButton.
//
// It distinguishes between "Startup" and "New Window" metrics:
// - "Startup" metrics are recorded only ONCE per browser process lifetime,
//   for the very first window that paints.
// - "New Window" metrics are recorded for *every* window (not including the
//    first one), if the window was created with a valid
//    `new_window_start_time`.
//
// This class is a feature of BrowserWindowFeature, meaning an instance is
// created per browser window and is scoped to the window's lifetime.
class InitialWebUIWindowMetricsManager {
 public:
  DECLARE_USER_DATA(InitialWebUIWindowMetricsManager);

  explicit InitialWebUIWindowMetricsManager(BrowserWindowInterface* browser);

  // Not copyable or movable.
  InitialWebUIWindowMetricsManager(const InitialWebUIWindowMetricsManager&) =
      delete;
  InitialWebUIWindowMetricsManager& operator=(
      const InitialWebUIWindowMetricsManager&) = delete;

  ~InitialWebUIWindowMetricsManager();

  static InitialWebUIWindowMetricsManager* From(
      BrowserWindowInterface* browser_window_interface);

  // Returns the metrics dispatcher used by native views (e.g. the Views
  // `ReloadButton`) in this window.
  InitialWebUIMetricsDispatcher& GetMetricsDispatcher();

  // Sets the window creation info. Prefer
  // `waap::CreateBrowserWindowAndRecordCreationSource()` when creating a window
  // synchronously via `CreateBrowserWindow()`. If calling this directly, call
  // it immediately after the `Browser` object is created, with `creation_time`
  // sampled prior to calling `CreateBrowserWindow()` so synchronous window
  // construction is included. `trigger_time` is the timestamp of the
  // originating input event or trigger, or null when unknown.
  void SetWindowCreationInfo(waap::NewWindowCreationSource source,
                             base::TimeTicks creation_time,
                             base::TimeTicks trigger_time = base::TimeTicks());

  // Notifies the manager that a request to show the browser window has been
  // made.
  void OnBrowserWindowShowRequested(base::TimeTicks time);

  // Called when the browser window is presented first time.
  // This handles both startup window and new window metrics.
  void OnBrowserWindowFirstPresentation(base::TimeTicks timestamp);

  // Called when the browser window is created.
  void OnBrowserWindowCreated();

  // Called by `InitialWebUIMetricsDispatcher` when the ReloadButton paints its
  // first frame. This handles reload button paint delta and new window metrics.
  // `is_startup` is decided by the dispatcher; when true, the startup metric
  // has already been recorded, and the paint delta is recorded as a startup
  // metric instead of a new window metric.
  void OnReloadButtonFirstPaint(base::TimeTicks timestamp, bool is_startup);

  // Called by `InitialWebUIMetricsDispatcher` when the ReloadButton paints its
  // first contentful paint. This handles reload button new window metrics.
  void OnReloadButtonFirstContentfulPaint(base::TimeTicks timestamp,
                                          bool is_startup);

  // Called when the reload button renderer process terminates or crashes.
  void OnReloadButtonRenderProcessGone();

  // Returns true if latency metrics should be skipped for this window (e.g.
  // when the window is initially shown or restored in a minimized state).
  bool should_skip_latency_metrics() const {
    return should_skip_latency_metrics_;
  }

  // Returns true if startup metrics should not be recorded for this window.
  // Only set via `SkipStartupForTesting()`.
  bool should_skip_startup_metrics() const {
    return skip_startup_metrics_for_testing_;
  }

  // Skips recording startup metrics for this window, for testing.
  void SkipStartupForTesting();

  // Resets the static markers tracking whether startup metrics have been
  // emitted.
  static void ResetForTesting();

  base::OneShotTimer* GetUnpainted10sTimerForTesting() {
    return &unpainted_10s_timer_;
  }

  // Returns the creation source recorded via `SetWindowCreationInfo()`, or
  // `std::nullopt` if not yet set.
  std::optional<waap::NewWindowCreationSource> GetCreationSourceForTesting()
      const {
    return window_creation_info_
               ? std::make_optional(window_creation_info_->source)
               : std::nullopt;
  }

  base::TimeTicks GetTriggerTimeForTesting() const {
    return window_creation_info_ ? window_creation_info_->trigger_time
                                 : base::TimeTicks();
  }

 private:
  enum class UnpaintedTerminationReason {
    kWindowClosed,
    kRenderProcessGone,
  };

  // Creation metadata recorded via `SetWindowCreationInfo()`.
  struct WindowCreationInfo {
    // The source that initiated this window's creation.
    waap::NewWindowCreationSource source;

    // The non-null timestamp when this window creation was initiated.
    base::TimeTicks creation_time;

    // The timestamp of the input event or trigger that initiated this window
    // creation, or null if unknown.
    base::TimeTicks trigger_time;
  };

  // Helper to record unpainted termination metrics on window close or crash.
  void RecordUnpaintedTermination(UnpaintedTerminationReason reason);

  // Helper to record visual readiness at browser first presentation.
  void RecordPaintedAtBrowserFirstPaint(bool painted);

  // Helper to record 10-second SLO metric and stop the timer.
  void RecordPaintedWithin10Seconds(bool painted);

  // Helper to record surface sync outcome when feature is enabled.
  void RecordSurfaceSyncResult(waap::InitialWebUISurfaceSyncResult result);

  // Helper to record the time from the browser window's first presentation to
  // a later reload button first paint when the feature is enabled.
  void RecordSurfaceSyncTimeToPaintAfterBrowserPresentation(
      base::TimeDelta delta);

  // Helper to emit the delta metric once both timestamps are available.
  void RecordPaintDeltaIfAvailable();

  // Invoked when 10 seconds elapse after browser window presentation without
  // reload button paint.
  void OnUnpainted10sTimeout();

  // The service used to record metrics. Never null.
  const raw_ptr<WaapUIMetricsService> waap_service_;

  const raw_ptr<BrowserWindowInterface> browser_;

  InitialWebUINativeMetricsDispatcher metrics_dispatcher_;

  ui::ScopedUnownedUserData<InitialWebUIWindowMetricsManager>
      scoped_data_holder_;

  // Creation metadata for this window. Populated via `SetWindowCreationInfo()`
  // prior to showing the window.
  std::optional<WindowCreationInfo> window_creation_info_;

  bool is_new_window_first_paint_recorded_ = false;
  bool is_new_window_reload_button_first_paint_recorded_ = false;
  bool is_new_window_reload_button_first_contentful_paint_recorded_ = false;

  bool new_window_delta_recorded_ = false;

  base::OneShotTimer unpainted_10s_timer_;
  bool painted_at_browser_first_paint_recorded_ = false;
  bool painted_within_10s_recorded_ = false;
  bool surface_sync_result_recorded_ = false;
  bool unpainted_termination_recorded_ = false;

  // Track timestamps to calculate the delta between the two paint events.
  std::optional<base::TimeTicks> browser_window_first_paint_time_;
  std::optional<base::TimeTicks> reload_button_first_paint_time_;

  // Whether the reload button first paint above was recorded as the startup
  // paint, as decided by `InitialWebUIMetricsDispatcher`.
  bool is_startup_reload_button_first_paint_ = false;

  // Track the first time a request to show the window was made.
  std::optional<base::TimeTicks> window_show_first_requested_time_;

  bool skip_startup_metrics_for_testing_ = false;
  bool was_created_with_existing_windows_ = false;
  bool should_skip_latency_metrics_ = false;

  base::WeakPtrFactory<InitialWebUIWindowMetricsManager> weak_ptr_factory_{
      this};
};

#endif  // CHROME_BROWSER_UI_WAAP_INITIAL_WEBUI_WINDOW_METRICS_MANAGER_H_
