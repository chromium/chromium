// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_READER_MODE_COORDINATOR_READER_MODE_COORDINATOR_H_
#define IOS_CHROME_BROWSER_READER_MODE_COORDINATOR_READER_MODE_COORDINATOR_H_

#import "base/ios/block_types.h"
#import "ios/chrome/browser/reader_mode/ui/reader_mode_view_controller.h"
#import "ios/chrome/browser/shared/coordinator/chrome_coordinator/chrome_coordinator.h"

@class ReaderModeCoordinator;
@protocol OverscrollActionsControllerDelegate;

// Delegate for ReaderModeCoordinator.
@protocol ReaderModeCoordinatorDelegate <NSObject>
// Called when the reader mode animation completes.
- (void)readerModeCoordinatorAnimationDidComplete:
    (ReaderModeCoordinator*)coordinator;
@end

// Coordinator for the Reader mode UI.
@interface ReaderModeCoordinator
    : ChromeCoordinator <ReaderModeViewControllerDelegate>

// The view controller displaying the Reader mode content.
@property(nonatomic, strong, readonly) UIViewController* viewController;

// Required to support Overscroll Actions UI, which is displayed when Reader
// mode is pulled down.
@property(nonatomic, weak) id<OverscrollActionsControllerDelegate>
    overscrollDelegate;

@property(nonatomic, weak) id<ReaderModeCoordinatorDelegate> delegate;

// Plays the reveal animation after `viewController` has been added to the view
// hierarchy.
- (void)animateIn;

// Stops the coordinator, optionally playing the dismissal animation before
// invoking `completion`.
- (void)stopAnimated:(BOOL)animated completion:(ProceduralBlock)completion;

@end

#endif  // IOS_CHROME_BROWSER_READER_MODE_COORDINATOR_READER_MODE_COORDINATOR_H_
