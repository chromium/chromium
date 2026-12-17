// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_UI_ACTUATION_WORKLOG_VIEW_CONTROLLER_H_
#define IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_UI_ACTUATION_WORKLOG_VIEW_CONTROLLER_H_

#import <UIKit/UIKit.h>

#import "ios/chrome/browser/intelligence/actor/ui/actuation_worklog_consumer.h"
#import "ios/chrome/browser/intelligence/actor/ui/actuation_worklog_item_view.h"
#import "ios/chrome/browser/intelligence/actor/ui/actuation_worklog_view_data.h"

@class ActuationWorklogViewController;
@protocol ActuationSuggestionsPresenter;
@protocol ActuationWorklogMutator;

// Delegate protocol for ActuationWorklogViewController events.
@protocol ActuationWorklogViewControllerDelegate <NSObject>

// Called when the fitting heights of `viewController` may have changed.
- (void)worklogViewControllerDidChangeHeight:
    (ActuationWorklogViewController*)viewController;

// Called when the user asks to see the pending intervention, which isn't
// displayed in `ActuationWorklogDisplayModeMinimized`, or triggers its action
// from the minimized header.
// TODO(crbug.com/583897274): Remove once the host owns the header.
- (void)worklogViewControllerDidRequestIntervention:
    (ActuationWorklogViewController*)viewController;

@end

// View controller displaying the actuation header and, in compact mode, the
// current step. Its content is laid out from the top of its view, whose height
// (see `-heightForDisplayMode:`) and visibility are set by the host.
// TODO(crbug.com/583897274): Only display the compact worklog once the host
// owns the header.
@interface ActuationWorklogViewController
    : UIViewController <ActuationWorklogConsumer,
                        ActuationWorklogItemViewDelegate>

// The delegate for this view controller.
@property(nonatomic, weak) id<ActuationWorklogViewControllerDelegate> delegate;

// Mutator for dispatching user actions.
@property(nonatomic, weak) id<ActuationWorklogMutator> mutator;

// Presenter for managing suggestion picker presentation.
@property(nonatomic, weak) id<ActuationSuggestionsPresenter>
    suggestionsPresenter;

// How the worklog is presented. Defaults to
// `ActuationWorklogDisplayModeCompact`.
@property(nonatomic, assign) ActuationWorklogDisplayMode displayMode;

// Returns the fitting height of the worklog when presented in `mode`,
// regardless of the currently active `displayMode`.
- (CGFloat)heightForDisplayMode:(ActuationWorklogDisplayMode)mode;

// Designated initializer.
- (instancetype)init NS_DESIGNATED_INITIALIZER;

- (instancetype)initWithNibName:(NSString*)nibNameOrNil
                         bundle:(NSBundle*)nibBundleOrNil NS_UNAVAILABLE;
- (instancetype)initWithCoder:(NSCoder*)coder NS_UNAVAILABLE;

@end

#endif  // IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_UI_ACTUATION_WORKLOG_VIEW_CONTROLLER_H_
