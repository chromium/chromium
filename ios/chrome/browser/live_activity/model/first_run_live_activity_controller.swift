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

  // Returns the raw `FirstRunLiveActivityStep` integer value for any active
  // First Run Experience Live Activity, or `0`
  // (`FirstRunLiveActivityStep::kNone`) if none exists.
  @objc(rehydratedActiveStep)
  func rehydratedActiveStep() -> Int

  // Stops observation, cancels pending work, and clears `delegate`.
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

  // Must stay lightweight (pure field assignment; no `ActivityKit` IPC or async
  // tasks) because it runs synchronously during profile startup.
  public init(profileName: String) {
    self.profileName = profileName
    super.init()
  }

  public func rehydratedActiveStep() -> Int {
    // TODO(crbug.com/590506566): Rehydrate active FRE step from ActivityKit.
    return kFirstRunStepNone
  }

  public func shutdown() {
    // TODO(crbug.com/590506566): Cancel ActivityKit work and background tasks.
    delegate = nil
  }
}
