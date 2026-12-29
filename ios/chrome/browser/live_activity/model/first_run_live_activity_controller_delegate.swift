// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import Foundation

// Observed lifecycle states of an `ActivityKit` Live Activity. Mirrors
// `LiveActivityState` in ios/chrome/browser/live_activity/public/constants.h.
// LINT.IfChange(IOSLiveActivityState)
@objc(LiveActivityStateObjC)
public enum LiveActivityState: Int, Sendable {
  // Removed from the Lock Screen (for example, swiped away by the user or
  // dismissed after becoming stale) while Live Activities remain enabled.
  case dismissed = 0
  // Dimmed after its Lock Screen duration elapsed while Live Activities remain
  // enabled (`ActivityState.stale`). Can later transition to `dismissed` or
  // `disabled`.
  case stale = 1
  // Ended because Live Activities were disabled for Chrome in iOS Settings or
  // from the Lock Screen permission prompt.
  case disabled = 2
}
// LINT.ThenChange(//ios/chrome/browser/live_activity/public/constants.h:IOSLiveActivityState)

// Outcome of a scheduled delayed Dynamic Island dismissal. Only reported when
// delayed Dynamic Island dismissal is scheduled. Mirrors
// `DynamicIslandDismissalOutcome` in
// ios/chrome/browser/live_activity/public/constants.h
// LINT.IfChange(IOSDynamicIslandDismissalOutcome)
@objc(DynamicIslandDismissalOutcomeObjC)
public enum DynamicIslandDismissalOutcome: Int, Sendable {
  case dismissedAsScheduled = 0
  case noLongerNeeded = 1
  case failedTimeoutWillDimInstead = 2
}
// LINT.ThenChange(//ios/chrome/browser/live_activity/public/constants.h:IOSDynamicIslandDismissalOutcome)

// Delegate notified of First Run Experience Live Activity lifecycle events.
@objc(FirstRunLiveActivityControllerDelegate)
@MainActor
public protocol FirstRunLiveActivityControllerDelegate: AnyObject {
  // Called when the Live Activity starts or updates.
  @objc(firstRunLiveActivityControllerDidStart:)
  func firstRunLiveActivityControllerDidStart(
    _ controller: any FirstRunLiveActivityController
  )

  // Called when starting the Live Activity fails with `errorDescription` from
  // `ActivityKit`.
  @objc(firstRunLiveActivityController:didFailToStartWithErrorDescription:)
  func firstRunLiveActivityController(
    _ controller: any FirstRunLiveActivityController,
    didFailToStartWithErrorDescription errorDescription: String
  )

  // Called when the user or iOS removes the Live Activity, with `.dismissed` or
  // `.disabled`. If it was already stale, `.stale` is reported first.
  //
  // `.stale` is not reported when the Live Activity dims. It is only reported
  // on removal, or if `restoreStepFromPreviousSession()` finds a stale one.
  @objc(firstRunLiveActivityController:didChangeState:)
  func firstRunLiveActivityController(
    _ controller: any FirstRunLiveActivityController,
    didChangeState state: LiveActivityState
  )

  // Called when a scheduled delayed Dynamic Island dismissal finishes with
  // `outcome`. Only reported when delayed Dynamic Island dismissal is
  // scheduled.
  @objc(firstRunLiveActivityController:didFinishDynamicIslandDismissalWithOutcome:)
  func firstRunLiveActivityController(
    _ controller: any FirstRunLiveActivityController,
    didFinishDynamicIslandDismissalWithOutcome outcome: DynamicIslandDismissalOutcome
  )
}
