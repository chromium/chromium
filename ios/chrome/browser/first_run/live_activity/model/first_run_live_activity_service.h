// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_FIRST_RUN_LIVE_ACTIVITY_MODEL_FIRST_RUN_LIVE_ACTIVITY_SERVICE_H_
#define IOS_CHROME_BROWSER_FIRST_RUN_LIVE_ACTIVITY_MODEL_FIRST_RUN_LIVE_ACTIVITY_SERVICE_H_

#import <string>

#import "base/sequence_checker.h"
#import "components/keyed_service/core/keyed_service.h"
#import "ios/chrome/browser/first_run/live_activity/model/first_run_live_activity_controller_delegate_bridge.h"
#import "ios/chrome/browser/first_run/live_activity/public/first_run_live_activity_constants.h"

@protocol FirstRunLiveActivityController;

// `KeyedService` coordinating the First Run Experience (FRE) Onboarding Live
// Activity directly through `FirstRunLiveActivityController`.
class FirstRunLiveActivityService
    : public KeyedService,
      private FirstRunLiveActivityControllerDelegateBridgeTarget {
 public:
  explicit FirstRunLiveActivityService(
      id<FirstRunLiveActivityController> controller);
  FirstRunLiveActivityService(const FirstRunLiveActivityService&) = delete;
  FirstRunLiveActivityService& operator=(const FirstRunLiveActivityService&) =
      delete;
  ~FirstRunLiveActivityService() override;

  // `KeyedService` implementation.
  void Shutdown() override;

  // Stages or updates the First Run Experience Live Activity for `step` while
  // Chrome is in the foreground. Passing `FirstRunLiveActivityStep::kNone` is a
  // no-op. Ignored once the user dismisses or disables the Live Activity during
  // the current FRE session.
  void StageActivity(FirstRunLiveActivityStep step);

  // Starts or updates the staged First Run Experience Live Activity when
  // Chrome enters the background. Does nothing if no step is currently staged,
  // or once the user dismisses or disables the Live Activity during the current
  // FRE session.
  void StartActivity();

  // Ends any staged or active First Run Experience Live Activity immediately on
  // foreground return. Returns `true` only when an active, non-stale activity
  // was ended.
  bool EndActivityForForegroundReturn();

  // Returns the step restored from an active First Run Experience Live Activity
  // from a previous session, or `FirstRunLiveActivityStep::kNone` if none
  // exists. Cleans up any inactive staged or stale activity.
  FirstRunLiveActivityStep RestoreStepFromPreviousSession();

 private:
  // Lifecycle state of the FRE Live Activity managed by this service.
  enum class ActivityState {
    // No Live Activity is staged or active.
    kNone,
    // A step has been staged in the foreground and is waiting to start in the
    // background.
    kStaged,
    // A Live Activity has started with no newly staged step pending.
    kStarted,
    // A started Live Activity has dimmed and is no longer treated as active.
    kStale,
  };

  // `FirstRunLiveActivityControllerDelegateBridgeTarget` implementation.
  void OnLiveActivityDidStart() override;
  void OnLiveActivityDidFailToStart(
      const std::string& error_description) override;
  void OnLiveActivityDidChangeState(LiveActivityState state) override;
  void OnDynamicIslandDismissalDidFinish(
      DynamicIslandDismissalOutcome outcome) override;

  SEQUENCE_CHECKER(sequence_checker_);

  // Current lifecycle state of the managed Live Activity.
  ActivityState activity_state_ = ActivityState::kNone;

  // Owned Swift controller; non-nil until `Shutdown()`.
  id<FirstRunLiveActivityController> controller_;

  // Bridge forwarding controller callbacks to `this`; non-nil until
  // `Shutdown()`.
  FirstRunLiveActivityControllerDelegateBridge* delegate_bridge_;
  // Whether this service may still stage and start Live Activities during
  // the current FRE session. Set to false once the user dismisses an active
  // Live Activity, disables Live Activities, or `Shutdown()` runs.
  bool can_start_live_activity_ = true;
};

#endif  // IOS_CHROME_BROWSER_FIRST_RUN_LIVE_ACTIVITY_MODEL_FIRST_RUN_LIVE_ACTIVITY_SERVICE_H_
