// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_TAB_SWITCHER_UI_BUNDLED_TAB_GRID_TAB_GROUPS_TAB_GROUP_COORDINATOR_H_
#define IOS_CHROME_BROWSER_TAB_SWITCHER_UI_BUNDLED_TAB_GRID_TAB_GROUPS_TAB_GROUP_COORDINATOR_H_

#import "ios/chrome/browser/shared/coordinator/chrome_coordinator/chrome_coordinator.h"
#import "ios/chrome/browser/shared/public/commands/shared_tab_group_last_tab_closed_alert_command.h"
#import "ios/chrome/browser/tab_switcher/tab_grid/base_grid/coordinator/base_grid_mediator.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/tab_groups/tab_group_mediator.h"

@protocol TabContextMenuDelegate;
@protocol TabGridIdleStatusHandler;
@class TabGridModeHolder;
class TabGroup;
@protocol TabGroupActionCommands;
@protocol TabGroupPositioner;
@class TabGroupViewController;

// Coordinator to display the given tab group.
@interface TabGroupCoordinator
    : ChromeCoordinator <BaseGridMediatorDelegate, TabGroupMediatorDelegate>

// View controller for tab groups.
@property(nonatomic, weak, readonly) TabGroupViewController* viewController;

// Whether this coordinator should be presented with animations. Default YES.
@property(nonatomic, assign) BOOL animatedPresentation;

// Handler that trackes and updates the idle status of the tab grid.
@property(nonatomic, weak) id<TabGridIdleStatusHandler>
    tabGridIdleStatusHandler;

// Tab Context Menu delegate.
@property(nonatomic, weak) id<TabContextMenuDelegate> tabContextMenuDelegate;

// Positioner providing layer information for Tab Group.
@property(nonatomic, weak) id<TabGroupPositioner> tabGroupPositioner;

// Handler for the actions on the displayed tab group.
@property(nonatomic, weak) id<TabGroupActionCommands> tabGroupActionHandler;

// Holder for the current Tab Grid mode.
@property(nonatomic, strong) TabGridModeHolder* modeHolder;

// Init the coordinator with the tab group to display.
// - `tabGroup` should not be nil.
- (instancetype)initWithBaseViewController:(UIViewController*)viewController
                                   browser:(Browser*)browser
                                  tabGroup:(const TabGroup*)tabGroup
    NS_DESIGNATED_INITIALIZER;
- (instancetype)initWithBaseViewController:(UIViewController*)viewController
                                   browser:(Browser*)browser NS_UNAVAILABLE;

// Stops all child coordinators.
- (void)stopChildCoordinators;

@end

#endif  // IOS_CHROME_BROWSER_TAB_SWITCHER_UI_BUNDLED_TAB_GRID_TAB_GROUPS_TAB_GROUP_COORDINATOR_H_
