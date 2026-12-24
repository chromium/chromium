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

// Set to `YES` once `-shutdown` is called.
@property(nonatomic, readonly, getter=isShutdownCalled) BOOL shutdownCalled;

@end

#endif  // IOS_CHROME_BROWSER_FIRST_RUN_LIVE_ACTIVITY_MODEL_FAKE_FIRST_RUN_LIVE_ACTIVITY_CONTROLLER_H_
