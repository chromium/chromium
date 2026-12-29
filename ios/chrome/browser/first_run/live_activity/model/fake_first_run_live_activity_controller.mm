// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/first_run/live_activity/model/fake_first_run_live_activity_controller.h"

#import <utility>

#import "ios/chrome/browser/first_run/live_activity/public/first_run_live_activity_constants.h"

namespace {

constexpr NSInteger kFirstRunStepNone =
    std::to_underlying(FirstRunLiveActivityStep::kNone);

bool IsValidFirstRunLiveActivityStep(NSInteger step) {
  return step >= std::to_underlying(FirstRunLiveActivityStep::kSignIn) &&
         step <= std::to_underlying(FirstRunLiveActivityStep::kMaxValue);
}

}  // namespace

@implementation FakeFirstRunLiveActivityController

@synthesize delegate = _delegate;

- (instancetype)init {
  self = [super init];
  if (self) {
    _previousSessionStep = kFirstRunStepNone;
    _stagedStep = kFirstRunStepNone;
    _startedStep = kFirstRunStepNone;
  }
  return self;
}

#pragma mark - Properties

- (void)setPreviousSessionStep:(NSInteger)previousSessionStep {
  _previousSessionStep = previousSessionStep;
  _startedStep = IsValidFirstRunLiveActivityStep(previousSessionStep)
                     ? previousSessionStep
                     : kFirstRunStepNone;
  _stale = NO;
  _dismissedWhileSuspended = NO;
}

#pragma mark - FirstRunLiveActivityController

- (void)stageActivityInForegroundWithStep:(NSInteger)step {
  _stageCount++;
  if (!IsValidFirstRunLiveActivityStep(step)) {
    return;
  }
  self.previousSessionStep = kFirstRunStepNone;
  _stagedStep = step;
}

- (void)startActivityWithConfig:(FirstRunLiveActivityConfig*)config {
  _startCount++;
  _lastConfig = config;
  if (!IsValidFirstRunLiveActivityStep(_stagedStep)) {
    [self.delegate firstRunLiveActivityController:self
               didFailToStartWithErrorDescription:@"Simulated staging failure"];
    return;
  }
  _startedStep = _stagedStep;
  _stagedStep = kFirstRunStepNone;
  _stale = NO;
  _dismissedWhileSuspended = NO;
  [self.delegate firstRunLiveActivityControllerDidStart:self];
}

- (LiveActivityEndResult)endActivityImmediately {
  _endCount++;
  const BOOL wasActive = _startedStep != kFirstRunStepNone;
  const BOOL wasStale = _stale;
  const BOOL wasDismissedWhileSuspended = _dismissedWhileSuspended;
  self.previousSessionStep = kFirstRunStepNone;
  _stagedStep = kFirstRunStepNone;
  if (!wasActive) {
    return LiveActivityEndResultNone;
  }
  if (wasDismissedWhileSuspended) {
    [self.delegate
        firstRunLiveActivityController:self
                        didChangeState:LiveActivityStateObjCDismissed];
    return LiveActivityEndResultNone;
  }
  return wasStale ? LiveActivityEndResultEndedStale
                  : LiveActivityEndResultEndedActive;
}

- (NSInteger)restoreStepFromPreviousSession {
  _stagedStep = kFirstRunStepNone;
  return self.previousSessionStep;
}

- (void)shutdown {
  _shutdownCalled = YES;
  _stagedStep = kFirstRunStepNone;
  _startedStep = kFirstRunStepNone;
  _stale = NO;
  _dismissedWhileSuspended = NO;
}

@end
