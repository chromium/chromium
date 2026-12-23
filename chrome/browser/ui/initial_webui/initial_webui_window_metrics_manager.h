// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_INITIAL_WEBUI_INITIAL_WEBUI_WINDOW_METRICS_MANAGER_H_
#define CHROME_BROWSER_UI_INITIAL_WEBUI_INITIAL_WEBUI_WINDOW_METRICS_MANAGER_H_

#include <optional>

#include "base/callback_list.h"
#include "base/memory/raw_ptr.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/ui/initial_webui/initial_webui_metrics_dispatcher.h"
#include "chrome/browser/ui/initial_webui/initial_webui_utils.h"
#include "ui/base/unowned_user_data/scoped_unowned_user_data.h"

#if BUILDFLAG(IS_MAC)
#include "components/prefs/pref_change_registrar.h"
#endif

class BrowserWindowInterface;
class InitialWebUIMetricsService;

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
  // `initial_webui::CreateBrowserWindowAndRecordCreationSource()` when creating
  // a window synchronously via `CreateBrowserWindow()`. If calling this
  // directly, call it immediately after the `Browser` object is created, with
  // `creation_time` sampled prior to calling `CreateBrowserWindow()` so
  // synchronous window construction is included. `trigger_time` is the
  // timestamp of the originating input event or trigger, or null when unknown.
  void SetWindowCreationInfo(initial_webui::NewWindowCreationSource source,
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

  // Subscribes to fullscreen state changes and (on macOS) toolbar visibility
  // preferences once `ExclusiveAccessManager` and the window exist, and checks
  // current toolbar visibility.
  void InitPostWindowConstruction();

  // Drops toolbar-visibility and close subscriptions before teardown.
  void TearDownPreBrowserWindowDestruction();

  // Re-checks current toolbar visibility before returning whether latency
  // metrics should be skipped for this window (e.g. when the window is
  // initially shown or restored in a minimized state, or when its toolbar is
  // hidden before initial paints complete).
  bool ShouldSkipLatencyMetrics();

  // Returns the latched skip state without re-querying window state.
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

  // Returns the creation source recorded via `SetWindowCreationInfo()`, or
  // `std::nullopt` if not yet set.
  std::optional<initial_webui::NewWindowCreationSource>
  GetCreationSourceForTesting() const {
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
    initial_webui::NewWindowCreationSource source;

    // The non-null timestamp when this window creation was initiated.
    base::TimeTicks creation_time;

    // The timestamp of the input event or trigger that initiated this window
    // creation, or null if unknown.
    base::TimeTicks trigger_time;
  };

  // Helper to record unpainted termination metrics on window close or crash.
  void RecordUnpaintedTermination(UnpaintedTerminationReason reason);

  // Helper to record surface sync outcome when feature is enabled.
  void RecordSurfaceSyncResult(initial_webui::SurfaceSyncResult result);

  // Helper to record the time from the browser window's first presentation to
  // a later reload button first paint when the feature is enabled.
  void RecordSurfaceSyncTimeToPaintAfterBrowserPresentation(
      base::TimeDelta delta);

  // Helper to emit the delta metric once both timestamps are available.
  void RecordPaintDeltaIfAvailable();

  bool HasCompletedInitialPaints() const;
  void OnBrowserDidClose(BrowserWindowInterface* browser);
  void MaybeSkipMetricsForHiddenToolbar();
  void StopObservingToolbarVisibility();

  // The service used to record metrics. Never null.
  const raw_ptr<InitialWebUIMetricsService> metrics_service_;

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
  bool reload_button_first_contentful_paint_recorded_ = false;
  bool is_torn_down_ = false;

  base::CallbackListSubscription browser_did_close_subscription_;
  base::CallbackListSubscription fullscreen_state_changed_subscription_;
#if BUILDFLAG(IS_MAC)
  PrefChangeRegistrar pref_change_registrar_;
#endif
};

#endif  // CHROME_BROWSER_UI_INITIAL_WEBUI_INITIAL_WEBUI_WINDOW_METRICS_MANAGER_H_
