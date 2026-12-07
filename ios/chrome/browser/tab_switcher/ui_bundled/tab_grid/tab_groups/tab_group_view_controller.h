// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_TAB_SWITCHER_UI_BUNDLED_TAB_GRID_TAB_GROUPS_TAB_GROUP_VIEW_CONTROLLER_H_
#define IOS_CHROME_BROWSER_TAB_SWITCHER_UI_BUNDLED_TAB_GRID_TAB_GROUPS_TAB_GROUP_VIEW_CONTROLLER_H_

#import <UIKit/UIKit.h>

#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/grid/grid_view_delegate.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/tab_groups/tab_group_consumer.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/tab_groups/tab_group_edition_delegate.h"

@class SceneLayoutState;
@class TabGroupGridViewController;
class TabGroup;
@protocol TabGroupRemovalCommands;
@protocol TabGroupsCommands;
@protocol TabGroupMutator;
@protocol TabGroupPresentationCommands;

// Tab group view controller displaying one group.
@interface TabGroupViewController : UIViewController <GridViewDelegate,
                                                      TabGroupConsumer,
                                                      TabGroupHeaderDelegate>

// Mutator used to send notification to the tab group  model.
@property(nonatomic, weak) id<TabGroupMutator> mutator;

// Handler for actions within the view controller.
@property(nonatomic, weak) id<TabGroupPresentationCommands> presentationHandler;

// Handler for the removal of the displayed tab group.
@property(nonatomic, weak) id<TabGroupRemovalCommands> tabGroupRemovalHandler;

// The layout state.
@property(nonatomic, weak) SceneLayoutState* layoutState;

// The embedded grid view controller.
@property(nonatomic, readonly) TabGroupGridViewController* gridViewController;

// Initiates a TabGroupViewController with `tabGroupsHandler` to handle user
// action, `incognito` to YES to have a dark theme, `tabGroup` to get tab group
// information.
- (instancetype)initWithHandler:(id<TabGroupsCommands>)tabGroupsHandler
                      incognito:(BOOL)incognito
                       tabGroup:(const TabGroup*)tabGroup;

// Let this view controller know that its content will appear.
- (void)contentWillAppearAnimated:(BOOL)animated;

// Methods handling the presentation animation of this view controller.
- (void)prepareForPresentation;
- (void)animateTopElementsPresentation;
- (void)animateGridPresentation;
- (void)fadeBlurIn;

// Methods handling the dismissal animation of this view controller.
- (void)animateDismissal;
- (void)fadeBlurOut;

// Called when the contained grid view controller scrolled.
- (void)gridViewControllerDidScroll;

@end

#endif  // IOS_CHROME_BROWSER_TAB_SWITCHER_UI_BUNDLED_TAB_GRID_TAB_GROUPS_TAB_GROUP_VIEW_CONTROLLER_H_
