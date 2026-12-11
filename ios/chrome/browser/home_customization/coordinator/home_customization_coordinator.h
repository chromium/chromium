// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_HOME_CUSTOMIZATION_COORDINATOR_HOME_CUSTOMIZATION_COORDINATOR_H_
#define IOS_CHROME_BROWSER_HOME_CUSTOMIZATION_COORDINATOR_HOME_CUSTOMIZATION_COORDINATOR_H_

#import <UIKit/UIKit.h>

#import "ios/chrome/browser/home_customization/coordinator/home_customization_navigation_delegate.h"
#import "ios/chrome/browser/shared/coordinator/chrome_coordinator/chrome_coordinator.h"

@protocol HomeCustomizationDelegate;
@protocol SnackbarCommands;

// The coordinator for the Home surface's customization menu.
@interface HomeCustomizationCoordinator
    : ChromeCoordinator <HomeCustomizationNavigationDelegate>

// Delegate for communicating back to the Home surface.
@property(nonatomic, weak) id<HomeCustomizationDelegate> delegate;

// Whether or not the coordinator was opened for user education, as a promo
// displayed by the Promos Manager. If it was, then the coordinator is
// responsible for reporting its dismissal to the Promos Manager, which alerts
// the Feature Engagement Tracker.
@property(nonatomic, assign) BOOL openedForUserEducation;

// Whether to display a snackbar upon dismissal informing the user that their
// uploaded photo will not sync across devices.
@property(nonatomic, readonly) BOOL shouldShowPhotoNotSyncedSnackbarOnDismiss;

// Updates the data for all existing menu pages.
- (void)updateMenuData;

// Scrolls the main customization menu page to the bottom.
- (void)scrollMainPageToBottom;

// Directly presents the photo library picker for a user-uploaded background.
- (void)presentPhotoPicker;

@end

#endif  // IOS_CHROME_BROWSER_HOME_CUSTOMIZATION_COORDINATOR_HOME_CUSTOMIZATION_COORDINATOR_H_
