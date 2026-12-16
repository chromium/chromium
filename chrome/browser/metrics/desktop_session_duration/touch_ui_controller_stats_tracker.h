// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_METRICS_DESKTOP_SESSION_DURATION_TOUCH_UI_CONTROLLER_STATS_TRACKER_H_
#define CHROME_BROWSER_METRICS_DESKTOP_SESSION_DURATION_TOUCH_UI_CONTROLLER_STATS_TRACKER_H_

#include "base/callback_list.h"
#include "base/memory/raw_ptr.h"
#include "base/time/time.h"
#include "chrome/browser/metrics/desktop_session_duration/desktop_session_duration_tracker.h"
#include "ui/base/pointer/touch_ui_controller.h"

// Records active time spent in tablet mode on Windows. Emits one sample to
// `kSessionTabletDurationHistogramName` (and
// `kSessionTabletPercentHistogramName` when session length is positive) for
// every sample in "Session.TotalDuration", which is managed by
// `metrics::DesktopSessionDurationTracker`.
class TouchUIControllerStatsTracker
    : public metrics::DesktopSessionDurationTracker::Observer {
 public:
  TouchUIControllerStatsTracker(
      metrics::DesktopSessionDurationTracker* session_duration_tracker,
      ui::TouchUiController* touch_ui_controller);

  ~TouchUIControllerStatsTracker() override;

  // Creates the global instance. Any call after the first is a no-op.
  static void Initialize(
      metrics::DesktopSessionDurationTracker* session_duration_tracker,
      ui::TouchUiController* touch_ui_controller);

  static const char kSessionTabletDurationHistogramName[];
  static const char kSessionTabletPercentHistogramName[];

 private:
  void TabletModeChanged();

  // metrics::DesktopSessionDurationTracker::Observer:
  void OnSessionStarted(base::TimeTicks session_start) override;
  void OnSessionEnded(base::TimeDelta session_length,
                      base::TimeTicks session_end) override;

  const raw_ptr<ui::TouchUiController> touch_ui_controller_;

  base::CallbackListSubscription tablet_mode_change_subscription_;

  // The time passed by OnSessionStarted() if there is an ongoing
  // session, or 0 otherwise.
  base::TimeTicks session_start_time_;

  // The time when the last posture mode change was detected.
  // This is used to calculate the time spent in tablet mode.
  base::TimeTicks last_tablet_mode_switch_in_session_;

  // The total time spent in tablet mode since the last OnSessionStarted() call,
  // and before the corresponding OnSessionEnded() call. This value is logged
  // and discarded upon OnSessionEnded().
  base::TimeDelta tablet_mode_duration_in_session_;
};

#endif  // CHROME_BROWSER_METRICS_DESKTOP_SESSION_DURATION_TOUCH_UI_CONTROLLER_STATS_TRACKER_H_
