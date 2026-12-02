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
@objc(FirstRunLiveActivityManaging)
@MainActor
public protocol FirstRunLiveActivityManaging: AnyObject {
  // Returns the raw `FirstRunLiveActivityStep` integer value for any active
  // First Run Experience Live Activity, or `0`
  // (`FirstRunLiveActivityStep::kNone`) if none exists.
  @objc(rehydratedActiveStep)
  func rehydratedActiveStep() -> Int
}

// Manages the First Run Experience (FRE) Onboarding Live Activity for a
// specific `ProfileIOS`.
@objc(FirstRunLiveActivityManager)
@objcMembers
@MainActor
public final class FirstRunLiveActivityManager: LiveActivityBaseManager,
  FirstRunLiveActivityManaging
{
  public init(profileName: String) {
    super.init(profileName: profileName, feature: .firstRunOnboarding)
  }

  public func rehydratedActiveStep() -> Int {
    // TODO(crbug.com/466213758): Rehydrate active FRE step from ActivityKit.
    return kFirstRunStepNone
  }
}
