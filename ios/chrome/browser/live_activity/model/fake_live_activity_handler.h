// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_LIVE_ACTIVITY_MODEL_FAKE_LIVE_ACTIVITY_HANDLER_H_
#define IOS_CHROME_BROWSER_LIVE_ACTIVITY_MODEL_FAKE_LIVE_ACTIVITY_HANDLER_H_

#import <Foundation/Foundation.h>

#import "ios/chrome/browser/live_activity/model/ios_chrome_live_activity_manager_factory.h"
#import "ios/chrome/browser/live_activity/model/live_activity_swift.h"

// Deterministic fake implementing `LiveActivityHandling` for unit tests.
// Holds `observer` weakly to match `LiveActivityHandler` ownership semantics.
@interface FakeLiveActivityHandler : NSObject <LiveActivityHandling>

// Originating profile name exposed through `LiveActivityHandling`.
@property(nonatomic, copy) NSString* profileName;

// Feature manager returned by `firstRunManager`, cleared on `-shutdown`.
@property(nonatomic, strong) id<FirstRunLiveActivityManaging> firstRunManager;

// Whether `-shutdown` has been called.
@property(nonatomic, assign, readonly, getter=isShutdownCalled)
    BOOL shutdownCalled;

// Initializes the fake with `"TestProfile"`.
- (instancetype)init;

// Initializes the fake with `profileName`.
- (instancetype)initWithProfileName:(NSString*)profileName
    NS_DESIGNATED_INITIALIZER;

@end

// Returns a `TestingFactory` for `IOSChromeLiveActivityManagerFactory` that
// builds an `IOSChromeLiveActivityManager` backed by `handler`, or returns
// `nullptr` when `kIOSLiveActivityManager` is disabled.
IOSChromeLiveActivityManagerFactory::TestingFactory
CreateFakeLiveActivityManagerFactory(id<LiveActivityHandling> handler);

#endif  // IOS_CHROME_BROWSER_LIVE_ACTIVITY_MODEL_FAKE_LIVE_ACTIVITY_HANDLER_H_
