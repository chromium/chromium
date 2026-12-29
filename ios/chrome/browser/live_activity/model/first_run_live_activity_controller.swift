// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import Foundation

// Result of ending a Live Activity immediately via `endActivityImmediately()`.
@objc(LiveActivityEndResult)
public enum LiveActivityEndResult: Int, Sendable {
  // No active Live Activity was ended.
  case none = 0
  // An active, non-stale Live Activity was ended.
  case endedActive = 1
  // A Live Activity that had already dimmed after its Lock Screen duration
  // was ended.
  case endedStale = 2
}

// Objective-C protocol for managing the First Run Experience (FRE) Onboarding
// Live Activity.
@objc(FirstRunLiveActivityController)
@MainActor
public protocol FirstRunLiveActivityController: AnyObject {
  // Weakly held delegate receiving lifecycle callbacks.
  var delegate: (any FirstRunLiveActivityControllerDelegate)? { get set }

  // Stages or updates the Live Activity in the foreground for raw
  // `FirstRunLiveActivityStep` value `step`, replacing any previously active
  // activity. Values out of enum range or `FirstRunLiveActivityStep::kNone` are
  // ignored.
  @objc(stageActivityInForegroundWithStep:)
  func stageActivityInForeground(step: Int)

  // Activates or updates the staged Live Activity using `config` when Chrome
  // enters the background. Notifies `delegate` of a start failure if no staged
  // activity is available.
  @objc(startActivityWithConfig:)
  func startActivity(config: FirstRunLiveActivityConfig)

  // Ends any staged or active Live Activity immediately and returns whether no
  // active activity, an active activity, or an already-stale activity was
  // ended. If the user or iOS had already removed an active activity, notifies
  // `delegate` and returns `.none`.
  @objc(endActivityImmediately)
  @discardableResult
  func endActivityImmediately() -> LiveActivityEndResult

  // Returns the raw `FirstRunLiveActivityStep` value for an active Live
  // Activity from a previous session, or `FirstRunLiveActivityStep::kNone` if
  // none exists. Cleans up any staged or stale activity that is no longer
  // active.
  @objc(restoreStepFromPreviousSession)
  func restoreStepFromPreviousSession() -> Int

  // Stops observation, cancels pending work, clears staging state, and clears
  // `delegate`.
  @objc(shutdown)
  func shutdown()
}
