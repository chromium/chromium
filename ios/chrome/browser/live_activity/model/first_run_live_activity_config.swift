// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import Foundation

// Behavior when a First Run Experience Live Activity reaches its
// `lockScreenDuration`.
@objc(FirstRunLiveActivityTimeoutBehavior)
public enum FirstRunLiveActivityTimeoutBehavior: Int, Sendable {
  // Ends the Dynamic Island after `dynamicIslandDuration` and dismisses the
  // Lock Screen banner after `lockScreenDuration`.
  case dismiss = 0
  // Keeps the Dynamic Island and Lock Screen visible, dimming after
  // `lockScreenDuration`.
  case dim = 1
}

// Presentation and timeout configuration for a First Run Experience Live
// Activity when Chrome enters the background.
@objc(FirstRunLiveActivityConfig)
public final class FirstRunLiveActivityConfig: NSObject {
  // Duration in seconds the Dynamic Island stays bright before
  // `timeoutBehavior` applies. A value of `0` or less skips the Dynamic Island
  // under `.dismiss` and dims immediately under `.dim`.
  @objc public let dynamicIslandDuration: TimeInterval

  // Duration in seconds the Lock Screen banner stays bright before
  // `timeoutBehavior` applies.
  @objc public let lockScreenDuration: TimeInterval

  // Behavior applied when `lockScreenDuration` elapses.
  @objc public let timeoutBehavior: FirstRunLiveActivityTimeoutBehavior

  // Initializes a configuration with the given durations and timeout behavior.
  private init(
    dynamicIslandDuration: TimeInterval,
    lockScreenDuration: TimeInterval,
    timeoutBehavior: FirstRunLiveActivityTimeoutBehavior
  ) {
    self.dynamicIslandDuration = dynamicIslandDuration
    self.lockScreenDuration = lockScreenDuration
    self.timeoutBehavior = timeoutBehavior
    super.init()
  }

  // Returns a config that ends the Dynamic Island after `dynamicIslandDuration`
  // seconds and dismisses the Lock Screen banner after `lockScreenDuration`
  // seconds. A `dynamicIslandDuration` of `0` or less ends the Dynamic Island
  // immediately so the activity appears only on the Lock Screen.
  @objc(configDismissingDynamicIslandAfter:lockScreenAfter:)
  public static func dismissing(
    dynamicIslandAfter dynamicIslandDuration: TimeInterval,
    lockScreenAfter lockScreenDuration: TimeInterval
  ) -> FirstRunLiveActivityConfig {
    return FirstRunLiveActivityConfig(
      dynamicIslandDuration: dynamicIslandDuration,
      lockScreenDuration: lockScreenDuration,
      timeoutBehavior: .dismiss
    )
  }

  // Returns a config that keeps the activity on the Dynamic Island and Lock
  // Screen, dimming both surfaces after `dimmingDuration` seconds instead of
  // dismissing.
  @objc(configDimmingAfter:)
  public static func dimming(
    after dimmingDuration: TimeInterval
  ) -> FirstRunLiveActivityConfig {
    return FirstRunLiveActivityConfig(
      dynamicIslandDuration: dimmingDuration,
      lockScreenDuration: dimmingDuration,
      timeoutBehavior: .dim
    )
  }
}
