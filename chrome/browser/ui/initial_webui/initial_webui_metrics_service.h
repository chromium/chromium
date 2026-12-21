// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_INITIAL_WEBUI_INITIAL_WEBUI_METRICS_SERVICE_H_
#define CHROME_BROWSER_UI_INITIAL_WEBUI_INITIAL_WEBUI_METRICS_SERVICE_H_

#include "base/time/time.h"
#include "base/types/pass_key.h"
#include "chrome/browser/ui/initial_webui/initial_webui_metrics_recorder.h"
#include "chrome/browser/ui/initial_webui/initial_webui_utils.h"
#include "components/keyed_service/core/keyed_service.h"

class InitialWebUIMetricsServiceFactory;
class Profile;

// `InitialWebUIMetricsService` is responsible for receiving UI metrics from
// InitialWebUI elements, either renderers or browsers.
//
// It is scoped to the lifetime of a Profile, and is expected to be created in
// all kinds of profiles.
class InitialWebUIMetricsService : public KeyedService {
 public:
  explicit InitialWebUIMetricsService(
      base::PassKey<InitialWebUIMetricsServiceFactory>);

  // Disallow copy and assign.
  InitialWebUIMetricsService(const InitialWebUIMetricsService&) = delete;
  InitialWebUIMetricsService& operator=(const InitialWebUIMetricsService&) =
      delete;

  ~InitialWebUIMetricsService() override;

  // Returns the instance of the service for the profile.
  // May return nullptr if profile is null.
  static InitialWebUIMetricsService* Get(Profile* profile);

  // Resets static markers tracking whether startup metrics have been emitted.
  static void ResetForTesting();

  // Skips recording startup metrics for testing, marking them as already
  // recorded, so windows created afterwards record new-window metrics even if
  // no window has painted yet.
  static void SkipStartupForTesting();

  static bool IsStartupBrowserWindowFirstPaintRecorded();
  static bool IsStartupFirstPaintRecorded();
  static bool IsStartupFirstContentfulPaintRecorded();

  // Called when the browser window is created.
  void OnBrowserWindowCreated();

  // Called when the ReloadButton is created.
  void OnReloadButtonCreated();

  // Called when the renderer process is created and launched.
  void OnReloadButtonRendererProcessCreatedAndLaunched(
      base::TimeTicks created_timestamp,
      base::TimeTicks launched_timestamp);

  // Called when the browser window is presented onto the screen for the first
  // time.
  void OnBrowserWindowFirstPresentation(base::TimeTicks time);

  // Called whenever the InitialWebUI has its first paint finished.
  void OnFirstPaint(base::TimeTicks time);

  // Called whenever the InitialWebUI has its first contentful paint finished.
  void OnFirstContentfulPaint(base::TimeTicks time);

  // Called when a new browser window (not the initial one) is first painted.
  // `trigger_time` is the originating input or trigger timestamp, or null if
  // unknown.
  void OnNewWindowBrowserWindowFirstPresentation(
      initial_webui::NewWindowCreationSource source,
      bool with_existing_window,
      base::TimeTicks start_time,
      base::TimeTicks paint_time,
      base::TimeTicks trigger_time = base::TimeTicks());

  // Called when the ReloadButton in a new browser window is first painted.
  void OnNewWindowReloadButtonFirstPaint(
      initial_webui::NewWindowCreationSource source,
      bool with_existing_window,
      base::TimeTicks start_time,
      base::TimeTicks paint_time);

  // Called when the ReloadButton in a new browser window is first contentful
  // painted.
  void OnNewWindowReloadButtonFirstContentfulPaint(
      initial_webui::NewWindowCreationSource source,
      bool with_existing_window,
      base::TimeTicks start_time,
      base::TimeTicks paint_time);

  // Called when both the browser window and the ReloadButton have painted for
  // the first time during startup.
  void OnStartupBrowserWindowToReloadButtonFirstPaintGap(
      base::TimeTicks browser_window_paint_time,
      base::TimeTicks reload_button_paint_time);

  // Called when both the browser window and the ReloadButton have painted for
  // the first time in a new window.
  void OnNewWindowBrowserWindowToReloadButtonFirstPaintGap(
      initial_webui::NewWindowCreationSource source,
      bool with_existing_window,
      base::TimeTicks browser_window_paint_time,
      base::TimeTicks reload_button_paint_time);

  // Records the result of initial surface synchronization for the WebUI
  // toolbar.
  void OnInitialWebUISurfaceSyncResult(
      initial_webui::InitialWebUISurfaceSyncResult result);

  // Records the time from the browser window's first presentation to a later
  // reload button first paint.
  void OnSurfaceSyncTimeToPaintAfterBrowserPresentation(base::TimeDelta delta);

  // Records the input type used to activate the ReloadButton.
  void OnReloadButtonInput(
      InitialWebUIMetricsRecorder::ReloadButtonInputType input_type);

  void RecordReloadButtonInteractionToReload(
      base::TimeTicks interaction_ticks,
      base::TimeTicks execution_ticks,
      InitialWebUIMetricsRecorder::ReloadButtonInputType input_type);

  // Called when the first browser window is painted after it's requested to be
  // shown during startup.
  void OnStartupBrowserWindowShowRequestedToFirstPaint(
      base::TimeTicks request_time,
      base::TimeTicks paint_time);

  // Called when a new browser window (not the initial one) is first painted
  // after it's requested to be shown.
  void OnNewWindowBrowserWindowShowRequestedToFirstPaint(
      initial_webui::NewWindowCreationSource source,
      bool with_existing_window,
      base::TimeTicks request_time,
      base::TimeTicks paint_time);

  // Called when the browser window is closed before the first paint.
  void OnStartupBrowserWindowClosedBeforeFirstPaint(
      base::TimeTicks request_time,
      base::TimeTicks close_time);

  // Called when a new browser window (not the initial one) is closed before the
  // first paint.
  void OnNewWindowBrowserWindowClosedBeforeFirstPaint(
      initial_webui::NewWindowCreationSource source,
      bool with_existing_window,
      base::TimeTicks start_time,
      base::TimeTicks close_time);
};

#endif  // CHROME_BROWSER_UI_INITIAL_WEBUI_INITIAL_WEBUI_METRICS_SERVICE_H_
