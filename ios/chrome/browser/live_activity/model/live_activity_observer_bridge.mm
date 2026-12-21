// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/live_activity/model/live_activity_observer_bridge.h"

#import "base/check.h"
#import "base/memory/raw_ptr.h"
#import "base/strings/sys_string_conversions.h"
#import "ios/chrome/browser/live_activity/model/live_activity_service.h"
#import "ios/chrome/browser/live_activity/public/constants.h"

static_assert(static_cast<NSInteger>(LiveActivityFeature::kUnknown) ==
              LiveActivityFeatureObjCUnknown);
static_assert(
    static_cast<NSInteger>(LiveActivityFeature::kFirstRunOnboarding) ==
    LiveActivityFeatureObjCFirstRunOnboarding);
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

@implementation LiveActivityObserverBridge {
  // Non-owning pointer to the owning `LiveActivityService`, cleared in
  // `-disconnect` before service destruction.
  raw_ptr<LiveActivityService> _service;
}

- (instancetype)initWithService:(LiveActivityService*)service {
  CHECK(service);
  self = [super init];
  if (self) {
    _service = service;
  }
  return self;
}

- (void)disconnect {
  _service = nullptr;
}

#pragma mark - LiveActivityObserver

- (void)activityDidStartWithFeature:(LiveActivityFeatureObjC)feature
                         activityID:(NSString*)activityID {
  if (_service) {
    _service->OnActivityDidStart(static_cast<LiveActivityFeature>(feature),
                                 base::SysNSStringToUTF8(activityID));
  }
}

- (void)activityDidFailToStartWithFeature:(LiveActivityFeatureObjC)feature
                         errorDescription:(NSString*)errorDescription {
  if (_service) {
    _service->OnActivityDidFailToStart(
        static_cast<LiveActivityFeature>(feature),
        base::SysNSStringToUTF8(errorDescription));
  }
}

- (void)activityDidChangeStateWithFeature:(LiveActivityFeatureObjC)feature
                               activityID:(NSString*)activityID
                                    state:(LiveActivityStateObjC)state {
  if (_service) {
    _service->OnActivityDidChangeState(
        static_cast<LiveActivityFeature>(feature),
        base::SysNSStringToUTF8(activityID),
        static_cast<LiveActivityState>(state));
  }
}

- (void)activityBackgroundDidFinishWithFeature:(LiveActivityFeatureObjC)feature
                                    activityID:(NSString*)activityID
                                       outcome:
                                           (LiveActivityOutcomeObjC)outcome {
  if (_service) {
    _service->OnActivityBackgroundDidFinish(
        static_cast<LiveActivityFeature>(feature),
        base::SysNSStringToUTF8(activityID),
        static_cast<LiveActivityOutcome>(outcome));
  }
}

@end
