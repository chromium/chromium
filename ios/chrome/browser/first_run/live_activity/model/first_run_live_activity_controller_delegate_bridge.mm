// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/first_run/live_activity/model/first_run_live_activity_controller_delegate_bridge.h"

#import "base/check.h"
#import "base/memory/raw_ptr.h"
#import "base/strings/sys_string_conversions.h"

static_assert(static_cast<NSInteger>(LiveActivityState::kActive) ==
              LiveActivityStateObjCActive);
static_assert(static_cast<NSInteger>(LiveActivityState::kEnded) ==
              LiveActivityStateObjCEnded);
static_assert(static_cast<NSInteger>(LiveActivityState::kDismissed) ==
              LiveActivityStateObjCDismissed);
static_assert(static_cast<NSInteger>(LiveActivityState::kStale) ==
              LiveActivityStateObjCStale);
static_assert(static_cast<NSInteger>(LiveActivityState::kDisabled) ==
              LiveActivityStateObjCDisabled);
static_assert(static_cast<NSInteger>(LiveActivityOutcome::kCompleted) ==
              LiveActivityOutcomeObjCCompleted);
static_assert(static_cast<NSInteger>(LiveActivityOutcome::kCanceled) ==
              LiveActivityOutcomeObjCCanceled);
static_assert(static_cast<NSInteger>(LiveActivityOutcome::kExpired) ==
              LiveActivityOutcomeObjCExpired);

@implementation FirstRunLiveActivityControllerDelegateBridge {
  // Non-owning pointer to the C++ target; non-null on init and cleared in
  // `-disconnect` before target destruction.
  raw_ptr<FirstRunLiveActivityControllerDelegateBridgeTarget> _target;
}

#pragma mark - Public

- (instancetype)initWithTarget:
    (FirstRunLiveActivityControllerDelegateBridgeTarget*)target {
  CHECK(target);
  self = [super init];
  if (self) {
    _target = target;
  }
  return self;
}

- (void)disconnect {
  _target = nullptr;
}

#pragma mark - FirstRunLiveActivityControllerDelegate

- (void)firstRunLiveActivityControllerDidStart:
    (id<FirstRunLiveActivityController>)controller {
  if (_target) {
    _target->OnLiveActivityDidStart();
  }
}

- (void)firstRunLiveActivityController:
            (id<FirstRunLiveActivityController>)controller
    didFailToStartWithErrorDescription:(NSString*)errorDescription {
  if (_target) {
    _target->OnLiveActivityDidFailToStart(
        base::SysNSStringToUTF8(errorDescription));
  }
}

- (void)firstRunLiveActivityController:
            (id<FirstRunLiveActivityController>)controller
                        didChangeState:(LiveActivityStateObjC)state {
  if (_target) {
    _target->OnLiveActivityDidChangeState(
        static_cast<LiveActivityState>(state));
  }
}

- (void)firstRunLiveActivityController:
            (id<FirstRunLiveActivityController>)controller
        backgroundDidFinishWithOutcome:(LiveActivityOutcomeObjC)outcome {
  if (_target) {
    _target->OnLiveActivityBackgroundDidFinish(
        static_cast<LiveActivityOutcome>(outcome));
  }
}

@end
