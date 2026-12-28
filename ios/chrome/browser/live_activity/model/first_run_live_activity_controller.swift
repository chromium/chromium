// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import Foundation

// Step value indicating no active First Run Experience Live Activity. Mirrors
// `FirstRunLiveActivityStep::kNone` in
// `ios/chrome/browser/first_run/live_activity/public/first_run_live_activity_constants.h`.
// LINT.IfChange(IOSFirstRunLiveActivityStep)
private let kFirstRunStepNone = 0
// LINT.ThenChange(//ios/chrome/browser/first_run/live_activity/public/first_run_live_activity_constants.h:IOSFirstRunLiveActivityStep)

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

  // Returns the raw `FirstRunLiveActivityStep` value for an active Live
  // Activity from a previous session, or `FirstRunLiveActivityStep::kNone` if
  // none exists.
  @objc(restoreStepFromPreviousSession)
  func restoreStepFromPreviousSession() -> Int

  // Stops observation, cancels pending work, clears staging state, and clears
  // `delegate`.
  @objc(shutdown)
  func shutdown()
}

// Manages the First Run Experience (FRE) Onboarding Live Activity for a
// specific `ProfileIOS`.
@objc(FirstRunLiveActivityControllerImpl)
@objcMembers
@MainActor
public final class FirstRunLiveActivityControllerImpl: NSObject,
  FirstRunLiveActivityController
{
  public let profileName: String
  public weak var delegate: (any FirstRunLiveActivityControllerDelegate)?

  // Initializes the controller for `profileName`. Stays lightweight because it
  // runs synchronously during profile startup.
  public init(profileName: String) {
    self.profileName = profileName
    super.init()
  }

  // Stages or updates the FRE Live Activity in the foreground for `step`.
  public func stageActivityInForeground(step: Int) {
    // TODO(crbug.com/590506566): Stage or update FRE Live Activity via
    // ActivityKit.
  }

  // Activates or updates the staged FRE Live Activity using `config`.
  public func startActivity(config: FirstRunLiveActivityConfig) {
    // TODO(crbug.com/590506566): Activate staged FRE Live Activity via
    // ActivityKit.
  }

  // Returns the active step from a previous session, or `kFirstRunStepNone` if
  // none exists.
  public func restoreStepFromPreviousSession() -> Int {
    // TODO(crbug.com/590506566): Restore active FRE step from ActivityKit.
    return kFirstRunStepNone
  }

  // Stops observation, cancels pending work, clears staging state, and clears
  // `delegate`.
  public func shutdown() {
    // TODO(crbug.com/590506566): Cancel ActivityKit work and background tasks.
    delegate = nil
  }
}
