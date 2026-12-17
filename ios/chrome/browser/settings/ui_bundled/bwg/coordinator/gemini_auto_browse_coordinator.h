// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_SETTINGS_UI_BUNDLED_BWG_COORDINATOR_GEMINI_AUTO_BROWSE_COORDINATOR_H_
#define IOS_CHROME_BROWSER_SETTINGS_UI_BUNDLED_BWG_COORDINATOR_GEMINI_AUTO_BROWSE_COORDINATOR_H_

#import "ios/chrome/browser/shared/coordinator/chrome_coordinator/chrome_coordinator.h"

@class GeminiAutoBrowseCoordinator;
enum class IOSGeminiAutoBrowseSettingsEntryPoint;

// Delegate for `GeminiAutoBrowseCoordinator`.
@protocol GeminiAutoBrowseCoordinatorDelegate <NSObject>

// Called when the view controller is removed from navigation controller.
- (void)geminiAutoBrowseCoordinatorViewControllerWasRemoved:
    (GeminiAutoBrowseCoordinator*)coordinator;

@end

// Coordinator for the Gemini Auto Browse settings view.
@interface GeminiAutoBrowseCoordinator : ChromeCoordinator

// Delegate for coordinator lifecycle events.
@property(nonatomic, weak) id<GeminiAutoBrowseCoordinatorDelegate> delegate;

- (instancetype)initWithBaseViewController:(UIViewController*)viewController
                                   browser:(Browser*)browser NS_UNAVAILABLE;

// Initializes the coordinator to push the Auto Browse settings view controller
// onto `navigationController` using `browser`, recording `entryPoint` when
// started.
- (instancetype)
    initWithBaseNavigationController:
        (UINavigationController*)navigationController
                             browser:(Browser*)browser
                          entryPoint:
                              (IOSGeminiAutoBrowseSettingsEntryPoint)entryPoint
    NS_DESIGNATED_INITIALIZER;

@end

#endif  // IOS_CHROME_BROWSER_SETTINGS_UI_BUNDLED_BWG_COORDINATOR_GEMINI_AUTO_BROWSE_COORDINATOR_H_
