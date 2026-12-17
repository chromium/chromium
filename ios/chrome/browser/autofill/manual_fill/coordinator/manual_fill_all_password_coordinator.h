// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_AUTOFILL_MANUAL_FILL_COORDINATOR_MANUAL_FILL_ALL_PASSWORD_COORDINATOR_H_
#define IOS_CHROME_BROWSER_AUTOFILL_MANUAL_FILL_COORDINATOR_MANUAL_FILL_ALL_PASSWORD_COORDINATOR_H_

#import <string>

#import "ios/chrome/browser/autofill/manual_fill/coordinator/fallback_coordinator.h"
#import "url/origin.h"

@protocol ManualFillAllPasswordCoordinatorDelegate;

// Creates and manages a view controller to present all the passwords to the
// user. The view controller contains a search bar. The presentation is done
// with a table view presentation controller. Any selected password will be sent
// to the current field in the active web state.
@interface ManualFillAllPasswordCoordinator : FallbackCoordinator

@property(nonatomic, weak) id<ManualFillAllPasswordCoordinatorDelegate>
    manualFillAllPasswordCoordinatorDelegate;

// Creates a coordinator that uses `viewController`, `browser`,
// `injectionHandler`, and the `confirmedOrigin` and `confirmedFrameID` of the
// active web frame that the user approved before opening the all passwords
// list.
- (instancetype)initWithBaseViewController:(UIViewController*)viewController
                                   browser:(Browser*)browser
                          injectionHandler:
                              (ManualFillInjectionHandler*)injectionHandler
                           confirmedOrigin:(url::Origin)confirmedOrigin
                          confirmedFrameID:(std::string)confirmedFrameID
    NS_DESIGNATED_INITIALIZER;

- (instancetype)initWithBaseViewController:(UIViewController*)viewController
                                   browser:(Browser*)browser
                          injectionHandler:
                              (ManualFillInjectionHandler*)injectionHandler
    NS_UNAVAILABLE;

@end

#endif  // IOS_CHROME_BROWSER_AUTOFILL_MANUAL_FILL_COORDINATOR_MANUAL_FILL_ALL_PASSWORD_COORDINATOR_H_
