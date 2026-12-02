// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_LIVE_ACTIVITY_PUBLIC_CONSTANTS_H_
#define IOS_CHROME_BROWSER_LIVE_ACTIVITY_PUBLIC_CONSTANTS_H_

// Feature identifying which Live Activity schema owns a lifecycle event.
// Mirrors `LiveActivityFeature` in
// `ios/chrome/browser/live_activity/model/live_activity_observer.swift`.
// LINT.IfChange(IOSLiveActivityFeature)
enum class LiveActivityFeature {
  // Unrecognized or unspecified Live Activity feature.
  kUnknown = 0,
  // First Run Experience (FRE) Onboarding Live Activity.
  kFirstRunOnboarding = 1,
};
// LINT.ThenChange(//ios/chrome/browser/live_activity/model/live_activity_observer.swift:IOSLiveActivityFeature)

// Mutually exclusive lifecycle states of an `ActivityKit` Live Activity
// reported to C++ `IOSChromeLiveActivityManager::Observer` listeners. Mirrors
// `LiveActivityState` in
// `ios/chrome/browser/live_activity/model/live_activity_observer.swift`.
// LINT.IfChange(IOSLiveActivityState)
enum class LiveActivityState {
  // Active and accepting updates (shown on the Lock Screen and, on supported
  // devices, in the Dynamic Island). Maps to `ActivityState.active`.
  kActive = 0,
  // Ended (e.g., via `Activity.end`) and no longer accepting updates; leaves
  // the Dynamic Island immediately and remains on the Lock Screen only until
  // its dismissal policy expires. Maps to `ActivityState.ended`.
  kEnded = 1,
  // Removed from the Lock Screen (e.g., swiped away by the user) before
  // `staleDate` while Live Activities remain enabled. Mutually exclusive with
  // `kStale` and `kDisabled`.
  kDismissed = 2,
  // Reached or passed `staleDate` while Live Activities remain enabled (either
  // via `ActivityState.stale` or natural dismissal at `staleDate`). Mutually
  // exclusive with `kDismissed` and `kDisabled`.
  kStale = 3,
  // Dismissed because Live Activities were disabled for Chrome in iOS Settings
  // or via the Lock Screen permission prompt. Mutually exclusive with
  // `kDismissed`.
  kDisabled = 4,
  kMaxValue = kDisabled,
};
// LINT.ThenChange(//ios/chrome/browser/live_activity/model/live_activity_observer.swift:IOSLiveActivityState)

// Outcome of a bounded background task window. Mirrors `LiveActivityOutcome` in
// `ios/chrome/browser/live_activity/model/live_activity_observer.swift`.
// LINT.IfChange(IOSLiveActivityOutcome)
enum class LiveActivityOutcome {
  // The background grace delay elapsed and the Live Activity was ended as
  // scheduled.
  kCompleted = 0,
  // The background window was canceled before elapsing (e.g., Chrome returned
  // to the foreground, the activity was dismissed or became stale, or the
  // manager shut down).
  kCanceled = 1,
  // iOS invoked the `UIBackgroundTask` expiration handler before the grace
  // delay completed.
  kExpired = 2,
  kMaxValue = kExpired,
};
// LINT.ThenChange(//ios/chrome/browser/live_activity/model/live_activity_observer.swift:IOSLiveActivityOutcome)

#endif  // IOS_CHROME_BROWSER_LIVE_ACTIVITY_PUBLIC_CONSTANTS_H_
