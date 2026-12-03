// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_BROWSER_CONTENT_UI_BUNDLED_BROWSER_CONTENT_COORDINATOR_H_
#define IOS_CHROME_BROWSER_BROWSER_CONTENT_UI_BUNDLED_BROWSER_CONTENT_COORDINATOR_H_

#import <UIKit/UIKit.h>

#import "base/ios/block_types.h"
#import "ios/chrome/browser/shared/coordinator/chrome_coordinator/chrome_coordinator.h"

@class BrowserContentViewController;
@protocol EditMenuBuilder;
@protocol OverscrollActionsControllerDelegate;

// A coordinator that creates a container UIViewController that displays the
// web contents of the browser view.
@interface BrowserContentCoordinator : ChromeCoordinator

// The view controller managing the container view.
@property(nonatomic, strong, readonly)
    BrowserContentViewController* viewController;

// Delegate for overscroll actions in Reader Mode.
@property(nonatomic, weak) id<OverscrollActionsControllerDelegate>
    overscrollDelegate;

// The builder for the edit menu.
- (id<EditMenuBuilder>)editMenuBuilder;

// Shows the Reader Mode blur overlay. `completion` may be nil and runs once the
// blur animation finishes, or immediately if the overlay is already shown.
- (void)showReaderModeBlurOverlay:(ProceduralBlock)completion;

// Hides the Reader Mode blur overlay if it is currently shown.
- (void)hideReaderModeBlurOverlay;

@end

#endif  // IOS_CHROME_BROWSER_BROWSER_CONTENT_UI_BUNDLED_BROWSER_CONTENT_COORDINATOR_H_
