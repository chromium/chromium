// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import Foundation

// Feature identifying which Live Activity schema owns a lifecycle event.
// Mirrors `LiveActivityFeature` in
// `ios/chrome/browser/live_activity/public/constants.h`.
// LINT.IfChange(IOSLiveActivityFeature)
@objc(LiveActivityFeatureObjC)
public enum LiveActivityFeature: Int, Sendable {
  // Unrecognized or unspecified Live Activity feature.
  case unknown = 0
  // First Run Experience (FRE) Onboarding Live Activity.
  case firstRunOnboarding = 1
}
// LINT.ThenChange(//ios/chrome/browser/live_activity/public/constants.h:IOSLiveActivityFeature)

// Mutually exclusive lifecycle states of an `ActivityKit` Live Activity
// reported to observers.
// LINT.IfChange(IOSLiveActivityState)
@objc(LiveActivityStateObjC)
public enum LiveActivityState: Int, Sendable {
  // Active and accepting updates (shown on the Lock Screen and, on supported
  // devices, in the Dynamic Island). Maps to `ActivityState.active`.
  case active = 0
  // Ended (e.g., via `Activity.end`) and no longer accepting updates; leaves
  // the Dynamic Island immediately and remains on the Lock Screen only until
  // its dismissal policy expires. Maps to `ActivityState.ended`.
  case ended = 1
  // Removed from the Lock Screen (e.g., swiped away by the user) before
  // `staleDate` while Live Activities remain enabled. Mutually exclusive with
  // `stale` and `disabled`.
  case dismissed = 2
  // Reached or passed `staleDate` while Live Activities remain enabled (either
  // via `ActivityState.stale` or natural dismissal at `staleDate`). Mutually
  // exclusive with `dismissed` and `disabled`.
  case stale = 3
  // Dismissed because Live Activities were disabled for Chrome in iOS Settings
  // or via the Lock Screen permission prompt. Mutually exclusive with
  // `dismissed`.
  case disabled = 4
}
// LINT.ThenChange(//ios/chrome/browser/live_activity/public/constants.h:IOSLiveActivityState)

// Outcome of a bounded background task window reported to observers.
// LINT.IfChange(IOSLiveActivityOutcome)
@objc(LiveActivityOutcomeObjC)
public enum LiveActivityOutcome: Int, Sendable {
  // The background grace delay elapsed and the Live Activity was ended as
  // scheduled.
  case completed = 0
  // The background window was canceled before elapsing (e.g., Chrome returned
  // to the foreground, the activity was dismissed or became stale, or the
  // manager shut down).
  case canceled = 1
  // iOS invoked the `UIBackgroundTask` expiration handler before the grace
  // delay completed.
  case expired = 2
}
// LINT.ThenChange(//ios/chrome/browser/live_activity/public/constants.h:IOSLiveActivityOutcome)

// Observer notified of Live Activity start, failure, state changes, and
// background completion. Callbacks pass `feature` so observers can route
// events to their own feature schema, and `activityID` (the `ActivityKit`
// `Activity.id` UUID, 1:1 with a single activity instance).
@objc(LiveActivityObserver)
@MainActor
public protocol LiveActivityObserver: AnyObject {
  // Called when a Live Activity for `feature` starts or updates with
  // `activityID`.
  @objc(activityDidStartWithFeature:activityID:)
  func activityDidStart(feature: LiveActivityFeature, activityID: String)

  // Called when starting a Live Activity for `feature` fails with the localized
  // or debug `errorDescription` from `ActivityKit`.
  @objc(activityDidFailToStartWithFeature:errorDescription:)
  func activityDidFailToStart(
    feature: LiveActivityFeature,
    errorDescription: String
  )

  // Called when a Live Activity for `feature` identified by `activityID`
  // transitions to `state`.
  @objc(activityDidChangeStateWithFeature:activityID:state:)
  func activityDidChangeState(
    feature: LiveActivityFeature,
    activityID: String,
    state: LiveActivityState
  )

  // Called when a bounded background task window for a Live Activity for
  // `feature` identified by `activityID` finishes with `outcome`.
  @objc(activityBackgroundDidFinishWithFeature:activityID:outcome:)
  func activityBackgroundDidFinish(
    feature: LiveActivityFeature,
    activityID: String,
    outcome: LiveActivityOutcome
  )
}
