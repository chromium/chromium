// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import ActivityKit
import Foundation
import ios_chrome_common_live_activity

private typealias FirstRunActivity = Activity<FirstRunActivityAttributes>
private typealias FirstRunContent = ActivityContent<FirstRunActivityAttributes.ContentState>

// Mirrors `FirstRunLiveActivityStep::kNone`.
// LINT.IfChange(IOSFirstRunLiveActivityStep)
private let kFirstRunStepNone = 0
// LINT.ThenChange(//ios/chrome/browser/first_run/live_activity/public/first_run_live_activity_constants.h:IOSFirstRunLiveActivityStep)

// Manages the First Run Live Activity with ActivityKit. It is staged while
// Chrome is open, and starts when Chrome enters the background.
@objc(FirstRunLiveActivityControllerImpl)
@objcMembers
@MainActor
public final class FirstRunLiveActivityControllerImpl: NSObject, FirstRunLiveActivityController {
  // A Live Activity that this controller manages.
  private struct TrackedActivity {
    // The ID that ActivityKit gave to the Live Activity.
    let id: String

    // When the Live Activity becomes stale, or `nil` until it starts.
    // It is stored here because `Activity.content` is not updated immediately.
    var staleDate: Date?
  }

  // Whether ActivityKit applied a change to a Live Activity.
  private enum ActivityUpdateResult {
    case applied
    // The Live Activity had already ended or been removed.
    case unavailable
  }

  // The name of the `ProfileIOS` that starts the Live Activity.
  public let profileName: String

  public weak var delegate: (any FirstRunLiveActivityControllerDelegate)?

  // The current Live Activity, or `nil` if there is none.
  private var trackedActivity: TrackedActivity?

  // The step of the staged Live Activity, or `nil` if none is staged.
  private var stagedStep: FirstRunActivityStep?

  // Reports when the user or iOS removes the Live Activity.
  private var stateObserver: Task<Void, Never>?

  // The last task that `enqueue(_:)` added. The next one waits for it.
  private var lastQueuedTask: Task<Void, Never>?

  // The task that starts the Live Activity. It can run for several seconds, so
  // it must be canceled before a removal is queued behind it.
  private var startTask: Task<Void, Never>?

  // Initializes the controller for `profileName`. Stays lightweight because it
  // runs synchronously during profile startup.
  public init(profileName: String) {
    self.profileName = profileName
    super.init()
  }

  // MARK: - FirstRunLiveActivityController

  public func stageActivityInForeground(step: Int) {
    guard let step = FirstRunActivityStep(rawValue: step) else {
      return
    }

    // If a Live Activity is already staged, only its step is updated. If the
    // user or iOS removed it, a new one is staged below.
    if let trackedActivity, stagedStep != nil,
      Self.findActivity(id: trackedActivity.id)?.activityState == .active
    {
      stagedStep = step
      enqueue { await Self.updateStagedStep(id: trackedActivity.id, step: step) }
      return
    }

    stopTracking()
    endAllActivities()
    // Stages a new Live Activity. If iOS refuses, `startActivity()` reports the
    // failure.
    let attributes = FirstRunActivityAttributes(profileName: profileName)
    let content = FirstRunContent(state: .init(currentStep: step), staleDate: nil)
    if let activity = try? FirstRunActivity.request(attributes: attributes, content: content) {
      stagedStep = step
      track(activity)
    }
  }

  public func startActivity(config: FirstRunLiveActivityConfig) {
    guard let step = stagedStep, let id = trackedActivity?.id else {
      // Nothing is staged, for example because iOS refused the request. A new
      // request is only allowed while Chrome is open.
      notifyFailure()
      return
    }
    stagedStep = nil

    let staleDate = Date().addingTimeInterval(config.lockScreenDuration)
    let content = FirstRunContent(state: .init(currentStep: step), staleDate: staleDate)
    let backgroundTask = LiveActivityBackgroundTask(name: "ChromeLiveActivityStart")
    startTask = enqueue { [weak self] in
      await backgroundTask.run {
        guard let self, !Task.isCancelled else {
          // This is not a failure. For example, the user returned to Chrome.
          return
        }
        await self.start(
          id: id, content: content, config: config, backgroundTask: backgroundTask)
      }
    }
  }

  @discardableResult
  public func endActivityImmediately() -> LiveActivityEndResult {
    let previous = stopTracking()
    let activityStillExists = FirstRunActivity.activities.contains {
      $0.id == previous?.id && $0.activityState != .dismissed
    }
    // This is queued, so the activity ends just after this function returns.
    endAllActivities()
    guard let staleDate = previous?.staleDate else {
      // There was no Live Activity, or it had not started.
      return .none
    }
    if activityStillExists {
      // Chrome ends it, not the user or iOS, so skip notifying the delegate.
      return Date() < staleDate ? .endedActive : .endedStale
    }

    // The Live Activity was removed while Chrome was suspended. The permission
    // is checked synchronously, so that an opt-out is reported before another
    // activity is staged.
    let isEnabled = ActivityAuthorizationInfo().areActivitiesEnabled
    notifyRemoval(at: Date(), staleDate: staleDate, areActivitiesEnabled: isEnabled)
    return .none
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
      track(activeActivity)
      return activeActivity.content.state.currentStep.rawValue
    }
    // None is active, so any Live Activity with a stale date is now stale.
    if existingActivities.contains(where: { $0.content.staleDate != nil }) {
      notifyState(.stale)
    }
    return kFirstRunStepNone
  }

  public func shutdown() {
    // The Live Activity is not removed, so that the next launch can restore it.
    delegate = nil
    stopTracking()
  }

  // MARK: - Starting

  // Starts the Live Activity, and later dismisses it from the Dynamic Island if
  // needed.
  private func start(
    id: String, content: FirstRunContent, config: FirstRunLiveActivityConfig,
    backgroundTask: LiveActivityBackgroundTask
  ) async {
    // Whether the activity should also show in the Dynamic Island.
    let showInDynamicIsland = config.timeoutBehavior == .dim || config.dynamicIslandDuration > 0
    // Whether the activity should be dismissed from the Dynamic Island later.
    let dismissFromDynamicIslandLater = config.timeoutBehavior == .dismiss && showInDynamicIsland

    let result = await Self.startStagedActivity(
      id: id, content: content, showInDynamicIsland: showInDynamicIsland)
    if Task.isCancelled {
      // Canceled, for example because the user returned to Chrome.
      return
    }
    guard result == .applied else {
      // The user or iOS had already removed the staged Live Activity. Tracking
      // stops first, so that only the failure is reported.
      stopTracking()
      notifyFailure()
      return
    }
    // Saves when the activity becomes stale, and reports that it started.
    trackedActivity?.staleDate = content.staleDate
    delegate?.firstRunLiveActivityControllerDidStart(self)

    if dismissFromDynamicIslandLater {
      // Waits, dismisses it from the Dynamic Island, and reports the result.
      let outcome = await dismissFromDynamicIsland(
        id: id, content: content, after: config.dynamicIslandDuration,
        backgroundTask: backgroundTask)
      delegate?.firstRunLiveActivityController(
        self, didFinishDynamicIslandDismissalWithOutcome: outcome)
    }
  }

  // Waits up to `duration`, then dismisses the Live Activity from the Dynamic
  // Island. It stays on the Lock Screen until it becomes stale.
  private func dismissFromDynamicIsland(
    id: String, content: FirstRunContent, after duration: TimeInterval,
    backgroundTask: LiveActivityBackgroundTask
  ) async -> DynamicIslandDismissalOutcome {
    // If background time runs out, canceling `startTask` ends the wait below.
    let currentTask = startTask
    backgroundTask.onExpiration = { currentTask?.cancel() }

    // Dismissing takes a moment, so the wait ends 5 seconds before iOS suspends
    // Chrome, or 1 second before the activity becomes stale.
    let timeUntilStale = content.staleDate?.timeIntervalSinceNow ?? 0
    let delay = min(duration, backgroundTask.timeRemaining - 5, timeUntilStale - 1)
    try? await Task.sleep(for: .seconds(max(0, delay)))

    // Background time can also run out before `onExpiration` is set above.
    let canDismiss = !Task.isCancelled && !backgroundTask.isExpired
    if canDismiss, await Self.transitionToLockScreenOnly(id: id, content: content) == .applied {
      return .dismissedAsScheduled
    }
    if backgroundTask.isExpired {
      // The activity stays in the Dynamic Island and dims later.
      return .failedTimeoutWillDimInstead
    }
    // The user returned to Chrome or removed the activity.
    return .noLongerNeeded
  }

  // MARK: - Tracking

  // Starts tracking `activity` and observing its state.
  private func track(_ activity: FirstRunActivity) {
    trackedActivity = TrackedActivity(
      id: activity.id, staleDate: activity.content.staleDate)
    let states = activity.activityStateUpdates
    stateObserver = Task { [weak self] in
      for await state in states where state == .dismissed {
        // Chrome stops observing before it removes a Live Activity, so the user
        // or iOS removed this one.
        await self?.handleRemovalByUserOrSystem()
        return
      }
    }
  }

  // Cancels `startTask`, and returns the Live Activity that was tracked.
  @discardableResult
  private func stopTracking() -> TrackedActivity? {
    startTask?.cancel()
    startTask = nil
    stateObserver?.cancel()
    stateObserver = nil
    stagedStep = nil
    let previous = trackedActivity
    trackedActivity = nil
    return previous
  }

  // Reports that the user or iOS removed the Live Activity.
  private func handleRemovalByUserOrSystem() async {
    let backgroundTask = LiveActivityBackgroundTask(name: "ChromeLiveActivityRemovalCheck")
    await backgroundTask.run {
      // Saved first, because the stale date can pass during the check below.
      let removalDate = Date()
      let isEnabled = await Self.areActivitiesEnabled()
      // Canceled, for example because the user returned to Chrome.
      if Task.isCancelled {
        return
      }
      let previous = stopTracking()
      notifyRemoval(
        at: removalDate, staleDate: previous?.staleDate, areActivitiesEnabled: isEnabled)
    }
  }

  // Notifies the delegate that the Live Activity was removed. If it was stale,
  // that is reported first, so that the removal is not counted as an opt-out.
  private func notifyRemoval(at date: Date, staleDate: Date?, areActivitiesEnabled: Bool) {
    if let staleDate, staleDate <= date {
      notifyState(.stale)
    }
    notifyState(areActivitiesEnabled ? .dismissed : .disabled)
  }

  // Notifies the delegate that the Live Activity changed to `state`.
  private func notifyState(_ state: LiveActivityState) {
    delegate?.firstRunLiveActivityController(self, didChangeState: state)
  }

  // Notifies the delegate that the Live Activity could not start.
  private func notifyFailure() {
    delegate?.firstRunLiveActivityController(
      self, didFailToStartWithErrorDescription: "No staged Live Activity to start")
  }

  // MARK: - ActivityKit

  // Runs `work` after the tasks that are already queued. ActivityKit updates
  // can be applied in the wrong order if they run at the same time.
  @discardableResult
  private func enqueue(_ work: @escaping @MainActor () async -> Void) -> Task<Void, Never> {
    let previousTask = lastQueuedTask
    let task = Task {
      await previousTask?.value
      await work()
    }
    lastQueuedTask = task
    return task
  }

  // Ends all First Run Live Activities, even those from a previous session.
  private func endAllActivities() {
    for activity in FirstRunActivity.activities where activity.activityState != .dismissed {
      queueRemoval(id: activity.id)
    }
  }

  // Queues a removal, and keeps Chrome running until it is done.
  private func queueRemoval(id: String) {
    let backgroundTask = LiveActivityBackgroundTask(name: "ChromeLiveActivityRemoval")
    enqueue {
      await backgroundTask.run { await Self.remove(id: id) }
    }
  }

  // Updates the step of the staged Live Activity.
  private nonisolated static func updateStagedStep(id: String, step: FirstRunActivityStep) async {
    let content = FirstRunContent(state: .init(currentStep: step), staleDate: nil)
    await findActivity(id: id)?.update(content)
  }

  // Starts the staged Live Activity on the Lock Screen, and also in the Dynamic
  // Island if `showInDynamicIsland`.
  private nonisolated static func startStagedActivity(
    id: String, content: FirstRunContent, showInDynamicIsland: Bool
  ) async -> ActivityUpdateResult {
    guard showInDynamicIsland else {
      return await transitionToLockScreenOnly(id: id, content: content)
    }
    let activity = findActivity(id: id)
    await activity?.update(content)
    return activity?.activityState == .active ? .applied : .unavailable
  }

  // Shows the Live Activity only on the Lock Screen, until it becomes stale.
  private nonisolated static func transitionToLockScreenOnly(
    id: String, content: FirstRunContent
  ) async -> ActivityUpdateResult {
    // A Live Activity that has already ended cannot be updated.
    guard let staleDate = content.staleDate,
      let activity = findActivity(id: id),
      activity.activityState == .active
    else {
      return .unavailable
    }
    // Ending a Live Activity removes it from the Dynamic Island, but iOS keeps
    // it on the Lock Screen until `staleDate`.
    await activity.end(content, dismissalPolicy: .after(staleDate))
    return activity.activityState != .dismissed ? .applied : .unavailable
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

  // Returns whether Live Activities are enabled for Chrome. Runs off the main
  // thread because the ActivityKit check can be slow.
  private nonisolated static func areActivitiesEnabled() async -> Bool {
    await Task.detached(priority: .utility) {
      ActivityAuthorizationInfo().areActivitiesEnabled
    }.value
  }
}
