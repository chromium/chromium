// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_FIRST_RUN_LIVE_ACTIVITY_MODEL_FIRST_RUN_LIVE_ACTIVITY_CONTROLLER_DELEGATE_BRIDGE_H_
#define IOS_CHROME_BROWSER_FIRST_RUN_LIVE_ACTIVITY_MODEL_FIRST_RUN_LIVE_ACTIVITY_CONTROLLER_DELEGATE_BRIDGE_H_

#import <Foundation/Foundation.h>

#import <string>

#import "ios/chrome/browser/live_activity/model/live_activity_swift.h"
#import "ios/chrome/browser/live_activity/public/constants.h"

// Pure-virtual C++ target receiving forwarded
// `FirstRunLiveActivityControllerDelegate` callbacks from Swift.
class FirstRunLiveActivityControllerDelegateBridgeTarget {
 public:
  virtual ~FirstRunLiveActivityControllerDelegateBridgeTarget() = default;

  virtual void OnLiveActivityDidStart() = 0;
  virtual void OnLiveActivityDidFailToStart(
      const std::string& error_description) = 0;
  virtual void OnLiveActivityDidChangeState(LiveActivityState state) = 0;
  virtual void OnDynamicIslandDismissalDidFinish(
      DynamicIslandDismissalOutcome outcome) = 0;
};

// Objective-C bridge conforming to `<FirstRunLiveActivityControllerDelegate>`
// that forwards Swift lifecycle callbacks to a
// `FirstRunLiveActivityControllerDelegateBridgeTarget`.
@interface FirstRunLiveActivityControllerDelegateBridge
    : NSObject <FirstRunLiveActivityControllerDelegate>

// Initializes the bridge with a non-owning `target` pointer that must remain
// valid until `-disconnect` is called.
- (instancetype)initWithTarget:
    (FirstRunLiveActivityControllerDelegateBridgeTarget*)target
    NS_DESIGNATED_INITIALIZER;
- (instancetype)init NS_UNAVAILABLE;

// Clears the underlying target pointer before teardown.
- (void)disconnect;

@end

#endif  // IOS_CHROME_BROWSER_FIRST_RUN_LIVE_ACTIVITY_MODEL_FIRST_RUN_LIVE_ACTIVITY_CONTROLLER_DELEGATE_BRIDGE_H_
