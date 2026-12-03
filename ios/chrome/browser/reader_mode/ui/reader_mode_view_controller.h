// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_READER_MODE_UI_READER_MODE_VIEW_CONTROLLER_H_
#define IOS_CHROME_BROWSER_READER_MODE_UI_READER_MODE_VIEW_CONTROLLER_H_

#import <UIKit/UIKit.h>

#import "base/ios/block_types.h"
#import "ios/chrome/browser/reader_mode/ui/reader_mode_consumer.h"

@class ReaderModeViewController;
@protocol ReaderModeCommands;
@protocol ReaderModeMutator;
@protocol OverscrollActionsControllerDelegate;

// Delegate for ReaderModeViewController.
@protocol ReaderModeViewControllerDelegate <NSObject>
// Called when the tabs closure animation completes.
- (void)readerModeViewControllerAnimationDidComplete:
    (ReaderModeViewController*)controller;
@end

// View controller for displaying the Reader mode content.
@interface ReaderModeViewController : UIViewController <ReaderModeConsumer>

@property(nonatomic, weak) id<ReaderModeViewControllerDelegate> delegate;
@property(nonatomic, weak) id<ReaderModeMutator> mutator;
@property(nonatomic, weak) id<ReaderModeCommands> readerModeHandler;
// Required to support Overscroll Actions UI, which is displayed when Reader
// mode is pulled down.
@property(nonatomic, weak) id<OverscrollActionsControllerDelegate>
    overscrollDelegate;

// Plays the reveal animation for Reader mode content.
- (void)animateIn;

// Plays the dismissal animation for Reader mode content and runs `completion`
// when finished.
- (void)animateOutWithCompletion:(ProceduralBlock)completion;

// Invalidates the overscroll actions controller.
- (void)invalidateOverscrollActions;

@end

#endif  // IOS_CHROME_BROWSER_READER_MODE_UI_READER_MODE_VIEW_CONTROLLER_H_
