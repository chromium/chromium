// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import Foundation

// Non-generic `NSObject` base class for feature-specific `@objc` Live Activity
// managers.
@objc(LiveActivityBaseManager)
@objcMembers
@MainActor
open class LiveActivityBaseManager: NSObject {
  // Originating `ProfileIOS` name used for Multi-Profile (MIM) attribution.
  public let profileName: String

  // Feature identifying this manager's Live Activity schema.
  public let feature: LiveActivityFeature

  // Observer notified of Live Activity start, failure, state changes, and
  // background completion.
  weak var observer: (any LiveActivityObserver)?

  // Initializes the base manager with `profileName` and `feature`.
  public init(profileName: String, feature: LiveActivityFeature) {
    self.profileName = profileName
    self.feature = feature
    super.init()
  }

  // Cancels all in-flight mutation and state observation tasks and clears
  // `observer`.
  open func shutdown() {
    // TODO(crbug.com/466213758): Cancel in-flight ActivityKit tasks on
    // shutdown.
    observer = nil
  }
}
