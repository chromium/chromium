// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/first_run/live_activity/model/first_run_live_activity_service.h"

#import <utility>

#import "base/check.h"
#import "base/time/time.h"
#import "ios/chrome/browser/first_run/live_activity/public/features.h"
#import "ios/chrome/browser/live_activity/model/live_activity_swift.h"

namespace {

// Converts a raw integer step from Swift into a valid
// `FirstRunLiveActivityStep`, falling back to `kNone` when out of enum range.
FirstRunLiveActivityStep SanitizeStep(NSInteger raw_step) {
  if (raw_step < std::to_underlying(FirstRunLiveActivityStep::kNone) ||
      raw_step > std::to_underlying(FirstRunLiveActivityStep::kMaxValue)) {
    return FirstRunLiveActivityStep::kNone;
  }
  return static_cast<FirstRunLiveActivityStep>(raw_step);
}

}  // namespace

FirstRunLiveActivityService::FirstRunLiveActivityService(
    id<FirstRunLiveActivityController> controller)
    : controller_(controller) {
  CHECK(IsFreLiveActivityEnabled());
  CHECK(controller_);
  delegate_bridge_ = [[FirstRunLiveActivityControllerDelegateBridge alloc]
      initWithTarget:this];
  controller_.delegate = delegate_bridge_;
}

FirstRunLiveActivityService::~FirstRunLiveActivityService() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(!controller_);
  CHECK(!delegate_bridge_);
}

#pragma mark - KeyedService

void FirstRunLiveActivityService::Shutdown() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  activity_state_ = ActivityState::kNone;
  controller_.delegate = nil;
  [delegate_bridge_ disconnect];
  delegate_bridge_ = nil;
  [controller_ shutdown];
  controller_ = nil;
}

#pragma mark - Public

void FirstRunLiveActivityService::StageActivity(FirstRunLiveActivityStep step) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!controller_ || step == FirstRunLiveActivityStep::kNone) {
    return;
  }
  activity_state_ = ActivityState::kStaged;
  [controller_ stageActivityInForegroundWithStep:std::to_underlying(step)];
}

void FirstRunLiveActivityService::StartActivity() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!controller_) {
    return;
  }
  switch (activity_state_) {
    case ActivityState::kNone:
    case ActivityState::kStarted:
      return;
    case ActivityState::kStaged:
      activity_state_ = ActivityState::kNone;
      break;
  }
  const base::TimeDelta lock_screen_duration =
      GetFreLiveActivityLockScreenDuration();
  FirstRunLiveActivityConfig* config = nil;
  switch (GetFreLiveActivityTimeoutBehavior()) {
    case FreLiveActivityTimeoutBehavior::kDismiss:
      config = [FirstRunLiveActivityConfig
          configDismissingDynamicIslandAfter:
              GetFreLiveActivityDynamicIslandDuration().InSecondsF()
                             lockScreenAfter:lock_screen_duration.InSecondsF()];
      break;
    case FreLiveActivityTimeoutBehavior::kDim:
      config = [FirstRunLiveActivityConfig
          configDimmingAfter:lock_screen_duration.InSecondsF()];
      break;
  }
  [controller_ startActivityWithConfig:config];
}

FirstRunLiveActivityStep
FirstRunLiveActivityService::RestoreStepFromPreviousSession() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!controller_) {
    return FirstRunLiveActivityStep::kNone;
  }
  const FirstRunLiveActivityStep step =
      SanitizeStep([controller_ restoreStepFromPreviousSession]);
  activity_state_ = step == FirstRunLiveActivityStep::kNone
                        ? ActivityState::kNone
                        : ActivityState::kStarted;
  return step;
}

#pragma mark - FirstRunLiveActivityControllerDelegateBridgeTarget

// TODO(crbug.com/590506566): Handle FRE Live Activity lifecycle callbacks.
void FirstRunLiveActivityService::OnLiveActivityDidStart() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  switch (activity_state_) {
    case ActivityState::kNone:
      activity_state_ = ActivityState::kStarted;
      break;
    case ActivityState::kStarted:
      return;
    case ActivityState::kStaged:
      // A newer step was staged while an earlier start callback was in flight;
      // keep `kStaged` so the next `StartActivity()` does not skip it.
      return;
  }
}

void FirstRunLiveActivityService::OnLiveActivityDidFailToStart(
    const std::string& error_description) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
}

void FirstRunLiveActivityService::OnLiveActivityDidChangeState(
    LiveActivityState state) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
}

void FirstRunLiveActivityService::OnDynamicIslandDismissalDidFinish(
    DynamicIslandDismissalOutcome outcome) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
}
