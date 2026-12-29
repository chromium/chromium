// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import ActivityKit
import Foundation
import ios_chrome_common_live_activity

private typealias FirstRunActivity = Activity<FirstRunActivityAttributes>

// Mirrors `FirstRunLiveActivityStep::kNone`.
// LINT.IfChange(IOSFirstRunLiveActivityStep)
private let kFirstRunStepNone = 0
// LINT.ThenChange(//ios/chrome/browser/first_run/live_activity/public/first_run_live_activity_constants.h:IOSFirstRunLiveActivityStep)

// Manages the First Run Live Activity with ActivityKit. It is staged while
// Chrome is open, and becomes active when Chrome enters the background.
@objc(FirstRunLiveActivityControllerImpl)
@objcMembers
@MainActor
public final class FirstRunLiveActivityControllerImpl: NSObject, FirstRunLiveActivityController {
  // A Live Activity that this controller manages.
  private struct TrackedActivity {
    // The ID that ActivityKit gave to the Live Activity.
    let id: String

    // When the Live Activity becomes stale, or `nil` until it is active.
    var staleDate: Date?
  }

  // The name of the `ProfileIOS` that starts the Live Activity.
  public let profileName: String

  public weak var delegate: (any FirstRunLiveActivityControllerDelegate)?

  // The current Live Activity, or `nil` if there is none.
  private var trackedActivity: TrackedActivity?

  // The last task that `enqueue(_:)` added. The next one waits for it.
  private var lastQueuedTask: Task<Void, Never>?

  // Initializes the controller for `profileName`. Stays lightweight because it
  // runs synchronously during profile startup.
  public init(profileName: String) {
    self.profileName = profileName
    super.init()
  }

  // MARK: - FirstRunLiveActivityController

  public func stageActivityInForeground(step: Int) {
    // TODO(crbug.com/590505660): Stage or update the activity.
  }

  public func startActivity(config: FirstRunLiveActivityConfig) {
    // TODO(crbug.com/590506647): Activate the staged activity.
  }

  @discardableResult
  public func endActivityImmediately() -> LiveActivityEndResult {
    let previous = stopTracking()
    removeAllActivities()
    guard let staleDate = previous?.staleDate else {
      return .none
    }
    return Date() < staleDate ? .endedActive : .endedStale
  }

  public func restoreStepFromPreviousSession() -> Int {
    stopTracking()
    let existingActivities = FirstRunActivity.activities.filter { $0.activityState != .dismissed }
    // A Live Activity without a stale date was only staged.
    let activeActivity = existingActivities.first {
      ($0.content.staleDate ?? .distantPast) > Date()
    }
    for activity in existingActivities where activity.id != activeActivity?.id {
      queueRemoval(id: activity.id)
    }

    if let activeActivity {
      trackedActivity = TrackedActivity(
        id: activeActivity.id, staleDate: activeActivity.content.staleDate)
      return activeActivity.content.state.currentStep.rawValue
    }
    // None is active, so any Live Activity with a stale date is now stale.
    if existingActivities.contains(where: { $0.content.staleDate != nil }) {
      delegate?.firstRunLiveActivityController(self, didChangeState: .stale)
    }
    return kFirstRunStepNone
  }

  public func shutdown() {
    // The Live Activity is not removed, so that the next launch can restore it.
    delegate = nil
    stopTracking()
  }

  // MARK: - Tracking

  // Returns the Live Activity that was tracked.
  @discardableResult
  private func stopTracking() -> TrackedActivity? {
    let previous = trackedActivity
    trackedActivity = nil
    return previous
  }

  // MARK: - ActivityKit

  // Runs `work` after the tasks that are already queued. ActivityKit updates
  // can be applied in the wrong order if they run at the same time.
  private func enqueue(_ work: @escaping @MainActor () async -> Void) {
    let previousTask = lastQueuedTask
    lastQueuedTask = Task {
      await previousTask?.value
      await work()
    }
  }

  // Removes all First Run Live Activities, including those from a previous
  // session.
  private func removeAllActivities() {
    for activity in FirstRunActivity.activities where activity.activityState != .dismissed {
      queueRemoval(id: activity.id)
    }
  }

  // Queues a removal, and keeps Chrome running until it is done.
  private func queueRemoval(id: String) {
    let backgroundTask = LiveActivityBackgroundTask(name: "ChromeLiveActivityRemoval")
    enqueue {
      defer { backgroundTask.end() }
      await Self.remove(id: id)
    }
  }

  // Removes the Live Activity from the Dynamic Island and the Lock Screen.
  private nonisolated static func remove(id: String) async {
    await findActivity(id: id)?.end(nil, dismissalPolicy: .immediate)
  }

  // Returns the First Run Live Activity with `id`, or `nil` if none matches.
  // Takes an ID rather than an `Activity` because `Activity` is not `Sendable`.
  private nonisolated static func findActivity(id: String) -> FirstRunActivity? {
    return FirstRunActivity.activities.first { $0.id == id }
  }
}
