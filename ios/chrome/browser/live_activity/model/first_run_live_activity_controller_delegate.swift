// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import Foundation

// Observed lifecycle states of an `ActivityKit` Live Activity. `stale` is
// non-terminal and can precede `dismissed` or `disabled`; `dismissed` and
// `disabled` are terminal and mutually exclusive with each other. Mirrors
// `LiveActivityState` in ios/chrome/browser/live_activity/public/constants.h
// LINT.IfChange(IOSLiveActivityState)
@objc(LiveActivityStateObjC)
public enum LiveActivityState: Int, Sendable {
  case dismissed = 0
  case stale = 1
  case disabled = 2
}
// LINT.ThenChange(//ios/chrome/browser/live_activity/public/constants.h:IOSLiveActivityState)

// Outcome of a bounded background task window. Mirrors `LiveActivityOutcome` in
// ios/chrome/browser/live_activity/public/constants.h
// LINT.IfChange(IOSLiveActivityOutcome)
@objc(LiveActivityOutcomeObjC)
public enum LiveActivityOutcome: Int, Sendable {
  case completed = 0
  case canceled = 1
  case expired = 2
}
// LINT.ThenChange(//ios/chrome/browser/live_activity/public/constants.h:IOSLiveActivityOutcome)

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

  // Called when the Live Activity transitions to `state`.
  @objc(firstRunLiveActivityController:didChangeState:)
  func firstRunLiveActivityController(
    _ controller: any FirstRunLiveActivityController,
    didChangeState state: LiveActivityState
  )

  // Called when a bounded background task window finishes with `outcome`.
  @objc(firstRunLiveActivityController:backgroundDidFinishWithOutcome:)
  func firstRunLiveActivityController(
    _ controller: any FirstRunLiveActivityController,
    backgroundDidFinishWithOutcome outcome: LiveActivityOutcome
  )
}
