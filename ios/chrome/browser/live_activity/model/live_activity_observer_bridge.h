// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_LIVE_ACTIVITY_MODEL_LIVE_ACTIVITY_OBSERVER_BRIDGE_H_
#define IOS_CHROME_BROWSER_LIVE_ACTIVITY_MODEL_LIVE_ACTIVITY_OBSERVER_BRIDGE_H_

#import <Foundation/Foundation.h>

#import "ios/chrome/browser/live_activity/model/live_activity_swift.h"

class IOSChromeLiveActivityManager;

// Objective-C bridge conforming to `<LiveActivityObserver>` that forwards
// Swift `LiveActivityHandler` lifecycle callbacks to
// `IOSChromeLiveActivityManager`.
@interface LiveActivityObserverBridge : NSObject <LiveActivityObserver>

// Initializes the bridge with a non-owning `manager` pointer that must remain
// valid until `-disconnect` is called.
- (instancetype)initWithManager:(IOSChromeLiveActivityManager*)manager
    NS_DESIGNATED_INITIALIZER;
- (instancetype)init NS_UNAVAILABLE;

// Clears the underlying `IOSChromeLiveActivityManager` pointer before teardown.
- (void)disconnect;

@end

#endif  // IOS_CHROME_BROWSER_LIVE_ACTIVITY_MODEL_LIVE_ACTIVITY_OBSERVER_BRIDGE_H_
