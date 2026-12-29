// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import ActivityKit

// Onboarding steps (`1..4`) for the First Run Experience (FRE) Live Activity.
// LINT.IfChange(IOSFirstRunLiveActivityStep)
public enum FirstRunActivityStep: Int, Codable, Hashable, Sendable {
  case signIn = 1
  case historySync = 2
  case defaultBrowserPromo = 3
  case lensInteractivePromo = 4
}
// LINT.ThenChange(//ios/chrome/browser/first_run/live_activity/public/first_run_live_activity_constants.h:IOSFirstRunLiveActivityStep)

// `ActivityAttributes` schema for the First Run Experience (FRE) Onboarding
// Live Activity shared between the browser process and
// `widget_kit_extension.appex`.
public struct FirstRunActivityAttributes: ChromeActivityAttributes {
  public struct ContentState: Codable, Hashable, Sendable {
    public let currentStep: FirstRunActivityStep

    public init(currentStep: FirstRunActivityStep) {
      self.currentStep = currentStep
    }
  }

  public let profileName: String

  public init(profileName: String) {
    self.profileName = profileName
  }
}
