// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import Foundation

// Live Activity hub vending feature-specific Live Activity managers and
// forwarding lifecycle events to its `observer`.
@objc(LiveActivityHandling)
@MainActor
public protocol LiveActivityHandling: LiveActivityObserver {
  // Originating `ProfileIOS` name used for Multi-Profile (MIM) attribution.
  var profileName: String { get }

  // Weakly held observer notified of Live Activity lifecycle events.
  var observer: (any LiveActivityObserver)? { get set }

  // Feature manager for the First Run Experience (FRE) Onboarding Live
  // Activity, or `nil` after `shutdown()`.
  var firstRunManager: (any FirstRunLiveActivityManaging)? { get }

  // Shuts down and releases any instantiated feature managers, clears
  // `observer`, and causes subsequent feature-manager accesses to return `nil`.
  func shutdown()
}

// Swift hub owned by `IOSChromeLiveActivityManager` that vends feature-specific
// Live Activity managers and forwards lifecycle events to its `observer`.
@objc(LiveActivityHandler)
@objcMembers
@MainActor
public final class LiveActivityHandler: NSObject, LiveActivityHandling {
  // Originating `ProfileIOS` name used for Multi-Profile (MIM) attribution.
  public let profileName: String

  // Weakly held observer notified of Live Activity lifecycle events.
  public weak var observer: (any LiveActivityObserver)?

  // Whether `shutdown()` has been called.
  private var isShutdown = false

  // Backing storage for `firstRunManager`, cleared on `shutdown()`.
  private var cachedFirstRunManager: FirstRunLiveActivityManager?

  // Feature manager for the First Run Experience (FRE) Onboarding Live
  // Activity, lazily created on first access, or `nil` after `shutdown()`.
  public var firstRunManager: (any FirstRunLiveActivityManaging)? {
    guard !isShutdown else { return nil }
    if let manager = cachedFirstRunManager {
      return manager
    }
    let manager = FirstRunLiveActivityManager(profileName: profileName)
    manager.observer = self
    cachedFirstRunManager = manager
    return manager
  }

  // Initializes the handler with the originating `profileName`.
  public init(profileName: String) {
    self.profileName = profileName
    super.init()
  }

  // Shuts down and releases any instantiated feature managers, clears
  // `observer` so no further lifecycle events are forwarded, and causes
  // subsequent `firstRunManager` accesses to return `nil`.
  public func shutdown() {
    isShutdown = true
    cachedFirstRunManager?.shutdown()
    cachedFirstRunManager = nil
    observer = nil
  }

  // MARK: - LiveActivityObserver

  @objc(activityDidStartWithFeature:activityID:)
  public func activityDidStart(
    feature: LiveActivityFeature,
    activityID: String
  ) {
    observer?.activityDidStart(feature: feature, activityID: activityID)
  }

  @objc(activityDidFailToStartWithFeature:errorDescription:)
  public func activityDidFailToStart(
    feature: LiveActivityFeature,
    errorDescription: String
  ) {
    observer?.activityDidFailToStart(
      feature: feature,
      errorDescription: errorDescription
    )
  }

  @objc(activityDidChangeStateWithFeature:activityID:state:)
  public func activityDidChangeState(
    feature: LiveActivityFeature,
    activityID: String,
    state: LiveActivityState
  ) {
    observer?.activityDidChangeState(
      feature: feature,
      activityID: activityID,
      state: state
    )
  }

  @objc(activityBackgroundDidFinishWithFeature:activityID:outcome:)
  public func activityBackgroundDidFinish(
    feature: LiveActivityFeature,
    activityID: String,
    outcome: LiveActivityOutcome
  ) {
    observer?.activityBackgroundDidFinish(
      feature: feature,
      activityID: activityID,
      outcome: outcome
    )
  }
}
