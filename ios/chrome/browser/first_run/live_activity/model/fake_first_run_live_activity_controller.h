// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_FIRST_RUN_LIVE_ACTIVITY_MODEL_FAKE_FIRST_RUN_LIVE_ACTIVITY_CONTROLLER_H_
#define IOS_CHROME_BROWSER_FIRST_RUN_LIVE_ACTIVITY_MODEL_FAKE_FIRST_RUN_LIVE_ACTIVITY_CONTROLLER_H_

#import <Foundation/Foundation.h>

#import "ios/chrome/browser/live_activity/model/live_activity_swift.h"

// Fake `FirstRunLiveActivityController` for unit tests.
@interface FakeFirstRunLiveActivityController
    : NSObject <FirstRunLiveActivityController>

// Raw step value returned by `-restoreStepFromPreviousSession`. Defaults to
// `FirstRunLiveActivityStep::kNone`.
@property(nonatomic, assign) NSInteger previousSessionStep;

// Whether the simulated active Live Activity has dimmed without firing a
// delegate callback.
@property(nonatomic, assign, getter=isStale) BOOL stale;

// Whether the simulated active Live Activity was dismissed while Chrome was
// suspended, causing `-endActivityImmediately` to report `.dismissed` and
// return `LiveActivityEndResultNone`.
@property(nonatomic, assign, getter=isDismissedWhileSuspended)
    BOOL dismissedWhileSuspended;

// Raw `FirstRunLiveActivityStep` value currently staged in the foreground, or
// `FirstRunLiveActivityStep::kNone` when nothing is staged.
@property(nonatomic, readonly) NSInteger stagedStep;

// Raw `FirstRunLiveActivityStep` value currently started, or
// `FirstRunLiveActivityStep::kNone` when none is started.
@property(nonatomic, readonly) NSInteger startedStep;

// Number of `-stageActivityInForegroundWithStep:` calls received.
@property(nonatomic, readonly) NSInteger stageCount;

// Number of `-startActivityWithConfig:` calls received.
@property(nonatomic, readonly) NSInteger startCount;

// Number of `-endActivityImmediately` calls received.
@property(nonatomic, readonly) NSInteger endCount;

// Most recent config passed to `-startActivityWithConfig:`.
@property(nonatomic, strong, readonly) FirstRunLiveActivityConfig* lastConfig;

// Set to `YES` once `-shutdown` is called.
@property(nonatomic, readonly, getter=isShutdownCalled) BOOL shutdownCalled;

@end

#endif  // IOS_CHROME_BROWSER_FIRST_RUN_LIVE_ACTIVITY_MODEL_FAKE_FIRST_RUN_LIVE_ACTIVITY_CONTROLLER_H_
