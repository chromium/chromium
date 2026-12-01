// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/fullscreen/public/fullscreen_metrics.h"

#import "base/metrics/histogram_functions.h"

const char kEnterFullscreenModeTransitionTriggerHistogram[] =
    "IOS.Fullscreen.TransitionTrigger.Enter";

const char kExitFullscreenModeTransitionTriggerHistogram[] =
    "IOS.Fullscreen.TransitionTrigger.Exit";

const char kTimeInFullscreenHistogram[] = "IOS.Fullscreen.TimeInFullscreen";
const char kTimeNotInFullscreenHistogram[] =
    "IOS.Fullscreen.TimeNotInFullscreen";
const char kFullscreenScrollToTheBottomTime[] =
    "IOS.Fullscreen.TimeSpentScrollingToTheBottom";
const char kFullscreenUnexpectedScrollOffsetJumpRestoredCountHistogram[] =
    "IOS.Fullscreen.UnexpectedScrollOffsetJumpRestoredCount";
void RecordFullscreenUnexpectedScrollOffsetJumpRestoredCount(
    int restored_count) {
  if (restored_count <= 0) {
    return;
  }
  base::UmaHistogramCounts100(
      kFullscreenUnexpectedScrollOffsetJumpRestoredCountHistogram,
      restored_count);
}
