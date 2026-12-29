// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/fullscreen/public/fullscreen_metrics.h"

#import <algorithm>
#import <cmath>

#import "base/metrics/histogram_functions.h"
#import "base/time/time.h"
#import "ios/chrome/common/ui/util/ui_util.h"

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

const char kFullscreenSnapProgressEnterHistogram[] =
    "IOS.Fullscreen.SnapProgress.Enter";
const char kFullscreenSnapProgressExitHistogram[] =
    "IOS.Fullscreen.SnapProgress.Exit";

void RecordFullscreenUnexpectedScrollOffsetJumpRestoredCount(
    int restored_count) {
  if (restored_count <= 0) {
    return;
  }
  base::UmaHistogramCounts100(
      kFullscreenUnexpectedScrollOffsetJumpRestoredCountHistogram,
      restored_count);
}

void RecordFullscreenSnapProgress(double progress, bool is_enter) {
  if (is_enter ? (progress <= 0.0 || AreCGFloatsEqual(progress, 0.0))
               : (progress >= 1.0 || AreCGFloatsEqual(progress, 1.0))) {
    return;
  }

  int percentage =
      std::clamp(static_cast<int>(std::nearbyint(progress * 100.0)), 0, 100);
  base::UmaHistogramPercentage(is_enter ? kFullscreenSnapProgressEnterHistogram
                                        : kFullscreenSnapProgressExitHistogram,
                               percentage);
}

bool IsForcedByCodeTransitionTrigger(FullscreenModeTransitionTrigger trigger) {
  switch (trigger) {
    case FullscreenModeTransitionTrigger::kUnknown:
    case FullscreenModeTransitionTrigger::kForcedByCode:
    case FullscreenModeTransitionTrigger::kNavigation:
    case FullscreenModeTransitionTrigger::kPageReload:
    case FullscreenModeTransitionTrigger::kTabSwitch:
    case FullscreenModeTransitionTrigger::kAppBackgrounded:
    case FullscreenModeTransitionTrigger::kAppForegrounded:
    case FullscreenModeTransitionTrigger::kForcedByFindInPage:
    case FullscreenModeTransitionTrigger::kForcedByLensOverlay:
    case FullscreenModeTransitionTrigger::kForcedByAssistant:
    case FullscreenModeTransitionTrigger::kForcedByKeyboard:
    case FullscreenModeTransitionTrigger::kLensOverlay:
    case FullscreenModeTransitionTrigger::kGemini:
    case FullscreenModeTransitionTrigger::kTabGrid:
    case FullscreenModeTransitionTrigger::kComposebox:
    case FullscreenModeTransitionTrigger::kShareSheet:
    case FullscreenModeTransitionTrigger::kNewTabAnimation:
    case FullscreenModeTransitionTrigger::kDisabledByShortContent:
    case FullscreenModeTransitionTrigger::kDisabledByVoiceOver:
    case FullscreenModeTransitionTrigger::kDisabledByBubble:
    case FullscreenModeTransitionTrigger::kDisabledByContextualPanel:
    case FullscreenModeTransitionTrigger::kDisabledByInfobar:
    case FullscreenModeTransitionTrigger::kDisabledByGemini:
    case FullscreenModeTransitionTrigger::kDisabledByLocationBarBadge:
    case FullscreenModeTransitionTrigger::kDisabledByOverlay:
    case FullscreenModeTransitionTrigger::kDisabledByOverscrollActions:
    case FullscreenModeTransitionTrigger::kDisabledBySadTab:
    case FullscreenModeTransitionTrigger::kDisabledBySideSwipe:
      return true;
    case FullscreenModeTransitionTrigger::kUserControlled:
    case FullscreenModeTransitionTrigger::kUserInitiatedFinishedByCode:
    case FullscreenModeTransitionTrigger::kBottomReached:
    case FullscreenModeTransitionTrigger::kNoChange:
    case FullscreenModeTransitionTrigger::kForcedByHideToolbars:
    case FullscreenModeTransitionTrigger::kUserTappedCollapsedToolbar:
    case FullscreenModeTransitionTrigger::kUserTappedStatusBar:
      return false;
  }
}

void RecordFullscreenBackgroundDuration(base::TimeDelta duration) {
  if (duration.is_negative()) {
    return;
  }
  base::UmaHistogramMediumTimes(kFullscreenBackgroundDurationHistogram,
                                duration);
}
