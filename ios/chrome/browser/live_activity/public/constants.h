// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_LIVE_ACTIVITY_PUBLIC_CONSTANTS_H_
#define IOS_CHROME_BROWSER_LIVE_ACTIVITY_PUBLIC_CONSTANTS_H_

// Observed lifecycle states of an `ActivityKit` Live Activity. `kStale` is
// non-terminal and can precede `kDismissed` or `kDisabled`; `kDismissed` and
// `kDisabled` are terminal and mutually exclusive with each other. Mirrors
// `LiveActivityState` in
// ios/chrome/browser/live_activity/model/first_run_live_activity_controller_delegate.swift
// LINT.IfChange(IOSLiveActivityState)
enum class LiveActivityState {
  // Removed from the Lock Screen (e.g., swiped away by the user or dismissed
  // after becoming stale) while Live Activities remain enabled. Terminal and
  // mutually exclusive with `kDisabled`.
  kDismissed = 0,
  // Reached `staleDate` while Live Activities remain enabled
  // (`ActivityState.stale`). Non-terminal; can be followed by `kDismissed` or
  // `kDisabled`.
  kStale = 1,
  // Dismissed because Live Activities were disabled for Chrome in iOS Settings
  // or via the Lock Screen permission prompt. Terminal and mutually exclusive
  // with `kDismissed`.
  kDisabled = 2,
};
// LINT.ThenChange(//ios/chrome/browser/live_activity/model/first_run_live_activity_controller_delegate.swift:IOSLiveActivityState)

// Outcome of a scheduled delayed Dynamic Island dismissal. Only reported when
// delayed Dynamic Island dismissal is scheduled. Mirrors
// `DynamicIslandDismissalOutcome` in
// ios/chrome/browser/live_activity/model/first_run_live_activity_controller_delegate.swift
// LINT.IfChange(IOSDynamicIslandDismissalOutcome)
enum class DynamicIslandDismissalOutcome {
  // The delayed Dynamic Island dismissal ran as scheduled.
  kDismissedAsScheduled = 0,
  // The delayed dismissal was canceled before elapsing because it was no longer
  // needed (e.g., Chrome returned to the foreground, the activity ended, or the
  // controller shut down).
  kNoLongerNeeded = 1,
  // The delayed dismissal timed out before completing, so the activity will dim
  // instead.
  kFailedTimeoutWillDimInstead = 2,
  kMaxValue = kFailedTimeoutWillDimInstead,
};
// LINT.ThenChange(//ios/chrome/browser/live_activity/model/first_run_live_activity_controller_delegate.swift:IOSDynamicIslandDismissalOutcome)

#endif  // IOS_CHROME_BROWSER_LIVE_ACTIVITY_PUBLIC_CONSTANTS_H_
