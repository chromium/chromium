// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_FULLSCREEN_PUBLIC_FULLSCREEN_METRICS_H_
#define IOS_CHROME_BROWSER_FULLSCREEN_PUBLIC_FULLSCREEN_METRICS_H_

namespace base {
class TimeDelta;
}  // namespace base

extern const char kEnterFullscreenModeTransitionTriggerHistogram[];
extern const char kExitFullscreenModeTransitionTriggerHistogram[];
extern const char kTimeInFullscreenHistogram[];
extern const char kTimeNotInFullscreenHistogram[];
extern const char kFullscreenScrollToTheBottomTime[];
inline constexpr char kFullscreenBackgroundDurationHistogram[] =
    "IOS.Fullscreen.BackgroundDurationFromFullscreen";

extern const char kFullscreenUnexpectedScrollOffsetJumpRestoredCountHistogram[];

extern const char kFullscreenSnapProgressEnterHistogram[];
extern const char kFullscreenSnapProgressExitHistogram[];

// These values are persisted to IOS.Fullscreen.TransitionTrigger.{Enter,Exit}
// histograms. Entries should not be renumbered and numeric values should never
// be reused.
// LINT.IfChange(FullscreenModeTransitionTrigger)
enum class FullscreenModeTransitionTrigger {
  // Reported when fullscreen mode is triggered by a sustained downward scroll
  // gesture, with the animation of entering or exiting fullscreen mode being
  // fully controlled by the scroll action.
  kUserControlled = 0,
  // Reported when entering or exiting fullscreen mode is forced by the code,
  // either without any user action or in response to a user action where the
  // user's intent wasn't explicitly to change the fullscreen state.
  kForcedByCode = 1,
  // Reported when fullscreen mode is triggered by a minimal downward scroll
  // gesture. The system automatically completes the fullscreen animation after
  // the user lifts their finger during the animation.
  kUserInitiatedFinishedByCode = 2,
  // Numeric value 3 was previously `kForcedByUser` (obsolete).
  // kForcedByUser = 3,
  // Reported when exiting fullscreen mode by reaching the bottom of the page.
  kBottomReached = 4,
  // Reported when the animation is called but the state is still the same, so
  // for example, when the user start in fullscreen mode and the animation is
  // triggered to go in fullscreen mode.
  kNoChange = 5,
  // Default value reported when a transition trigger is not explicitly set.
  kUnknown = 6,
  // Reported when entering fullscreen mode via "Hide Toolbars".
  kForcedByHideToolbars = 7,
  // Reported when exiting fullscreen mode by tapping the collapsed toolbar.
  kUserTappedCollapsedToolbar = 8,
  // Reported when exiting fullscreen mode by tapping the iOS status bar.
  kUserTappedStatusBar = 9,
  // Reported when fullscreen mode is exited due to a non-same-document
  // navigation or page load start.
  kNavigation = 10,
  // Reported when fullscreen mode is exited due to a page reload.
  kPageReload = 11,
  // Reported when fullscreen mode is exited due to switching the active tab or
  // showing a WebState.
  kTabSwitch = 12,
  // Reported when fullscreen mode is exited because the app entered background.
  kAppBackgrounded = 13,
  // Reported when fullscreen mode is exited because the app entered foreground.
  kAppForegrounded = 14,
  // Reported when entering or exiting forced fullscreen for Find in Page.
  kForcedByFindInPage = 15,
  // Reported when entering or exiting forced fullscreen for Lens Overlay.
  kForcedByLensOverlay = 16,
  // Reported when entering or exiting forced fullscreen for Assistant.
  kForcedByAssistant = 17,
  // Reported when entering or exiting forced fullscreen for the keyboard.
  kForcedByKeyboard = 18,
  // Reported when entering or exiting fullscreen (non-forced) for Lens Overlay.
  kLensOverlay = 19,
  // Reported when exiting fullscreen (non-forced) for Gemini/BWG.
  kGemini = 20,
  // Reported when exiting fullscreen (non-forced) when entering the Tab Grid.
  kTabGrid = 21,
  // Reported when exiting fullscreen (non-forced) for Composebox.
  kComposebox = 22,
  // Reported when exiting fullscreen (non-forced) for the Share Sheet.
  kShareSheet = 23,
  // Reported when exiting fullscreen (non-forced) for the background tab
  // animation.
  kNewTabAnimation = 24,
  // Reported when fullscreen mode is exited because the page content is too
  // short to collapse the toolbars.
  kDisabledByShortContent = 25,
  // Reported when fullscreen mode is exited because VoiceOver was enabled.
  kDisabledByVoiceOver = 26,
  // Reported when fullscreen mode is exited for an IPH/help bubble.
  kDisabledByBubble = 27,
  // Reported when fullscreen mode is exited for the Contextual Panel.
  kDisabledByContextualPanel = 28,
  // Reported when fullscreen mode is exited for an Infobar banner.
  kDisabledByInfobar = 29,
  // Reported when fullscreen mode is exited for Gemini/BWG disabler.
  kDisabledByGemini = 30,
  // Reported when fullscreen mode is exited for a Location Bar badge.
  kDisabledByLocationBarBadge = 31,
  // Reported when fullscreen mode is exited for an Overlay presentation.
  kDisabledByOverlay = 32,
  // Reported when fullscreen mode is exited for Overscroll Actions.
  kDisabledByOverscrollActions = 33,
  // Reported when fullscreen mode is exited for a Sad Tab crash view.
  kDisabledBySadTab = 34,
  // Reported when fullscreen mode is exited for a Side Swipe gesture.
  kDisabledBySideSwipe = 35,
  kMaxValue = kDisabledBySideSwipe,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/ios/enums.xml:FullscreenModeTransitionTrigger)

// Records the number of unexpected programmatic WebKit scroll offset jumps that
// were intercepted and restored during a page session if at least one occurred.
void RecordFullscreenUnexpectedScrollOffsetJumpRestoredCount(
    int restored_count);

// Records the current fullscreen progress percentage (0-100%, where 0% is fully
// collapsed and 100% is fully expanded) when a scroll-end snap
// (`kUserInitiatedFinishedByCode`) initiates an enter or exit fullscreen
// transition. Skips recording if `progress` is already at the target settled
// state (0.0 for enter, 1.0 for exit).
void RecordFullscreenSnapProgress(double progress, bool is_enter);

// Returns true if `trigger` represents a code-forced fullscreen transition
// (which discards accumulated `TimeInFullscreen` duration rather than logging a
// user-driven session duration).
bool IsForcedByCodeTransitionTrigger(FullscreenModeTransitionTrigger trigger);

// Records the time spent in the background before returning to the foreground
// when the app entered background while fullscreen was active. Skips recording
// if `duration` is negative.
void RecordFullscreenBackgroundDuration(base::TimeDelta duration);

#endif  // IOS_CHROME_BROWSER_FULLSCREEN_PUBLIC_FULLSCREEN_METRICS_H_
