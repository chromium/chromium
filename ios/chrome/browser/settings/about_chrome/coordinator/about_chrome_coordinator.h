// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_SETTINGS_ABOUT_CHROME_COORDINATOR_ABOUT_CHROME_COORDINATOR_H_
#define IOS_CHROME_BROWSER_SETTINGS_ABOUT_CHROME_COORDINATOR_ABOUT_CHROME_COORDINATOR_H_

#import "ios/chrome/browser/shared/coordinator/chrome_coordinator/chrome_coordinator.h"

@protocol AboutChromeCoordinatorDelegate;

// Coordinator for the About Chrome settings screen.
@interface AboutChromeCoordinator : ChromeCoordinator

// Delegate notified when About Chrome is removed from the navigation stack.
@property(nonatomic, weak) id<AboutChromeCoordinatorDelegate> delegate;

// Initializes the coordinator with `navigationController` and `browser`.
- (instancetype)initWithBaseNavigationController:
                    (UINavigationController*)navigationController
                                         browser:(Browser*)browser
    NS_DESIGNATED_INITIALIZER;
- (instancetype)initWithBaseViewController:(UIViewController*)viewController
                                   browser:(Browser*)browser NS_UNAVAILABLE;

@end

#endif  // IOS_CHROME_BROWSER_SETTINGS_ABOUT_CHROME_COORDINATOR_ABOUT_CHROME_COORDINATOR_H_
