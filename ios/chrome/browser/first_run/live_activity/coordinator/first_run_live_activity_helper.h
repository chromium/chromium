// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_FIRST_RUN_LIVE_ACTIVITY_COORDINATOR_FIRST_RUN_LIVE_ACTIVITY_HELPER_H_
#define IOS_CHROME_BROWSER_FIRST_RUN_LIVE_ACTIVITY_COORDINATOR_FIRST_RUN_LIVE_ACTIVITY_HELPER_H_

#import <Foundation/Foundation.h>

class FirstRunLiveActivityService;
class PrefService;
@class ScreenProvider;
enum class ScreenType;

namespace signin {
class IdentityManager;
}  // namespace signin

// Coordinates the First Run Experience (FRE) Onboarding Live Activity during
// First Run, handling step resumption onto `ScreenProvider` on launch,
// foreground staging as eligible screens present, and background starts.
@interface FirstRunLiveActivityHelper : NSObject

// Initializes the helper with required non-null `liveActivityService`,
// `screenProvider`, `identityManager`, and `localState` dependencies. Must only
// be called when `IsFreLiveActivityEnabled()` is true. All dependencies must
// remain valid until `-disconnect` is called.
- (instancetype)initWithLiveActivityService:
                    (FirstRunLiveActivityService*)liveActivityService
                             screenProvider:(ScreenProvider*)screenProvider
                            identityManager:
                                (signin::IdentityManager*)identityManager
                                 localState:(PrefService*)localState
    NS_DESIGNATED_INITIALIZER;
- (instancetype)init NS_UNAVAILABLE;

// Restores any active FRE Live Activity step from a previous session onto
// `screenProvider` before the first screen presents.
- (void)start;

// Stages the FRE Live Activity for `screenType` when `inForeground` is `YES`,
// unless the screen was resumed from a previous-session Live Activity.
- (void)didPresentScreen:(ScreenType)screenType inForeground:(BOOL)inForeground;

// Starts or updates the FRE Live Activity when the First Run scene enters the
// background. Does nothing if no step is staged.
- (void)didEnterBackground;

// Clears service, identity, pref, and screen provider references. Must be
// called before deallocation.
- (void)disconnect;

@end

#endif  // IOS_CHROME_BROWSER_FIRST_RUN_LIVE_ACTIVITY_COORDINATOR_FIRST_RUN_LIVE_ACTIVITY_HELPER_H_
