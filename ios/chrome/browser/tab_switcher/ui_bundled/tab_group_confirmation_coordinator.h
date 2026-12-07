// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_TAB_SWITCHER_UI_BUNDLED_TAB_GROUP_CONFIRMATION_COORDINATOR_H_
#define IOS_CHROME_BROWSER_TAB_SWITCHER_UI_BUNDLED_TAB_GROUP_CONFIRMATION_COORDINATOR_H_

#import <UIKit/UIKit.h>

#import "components/saved_tab_groups/public/types.h"
#import "ios/chrome/browser/shared/coordinator/chrome_coordinator/chrome_coordinator.h"
#import "ios/chrome/browser/shared/public/commands/tab_group_confirmation_commands.h"

class Browser;
enum class TabGroupActionType;

// Block modifying a tab group.
typedef void (^TabGroupActionBlock)();

// Called when the flow ends. `confirmed` is YES if the user confirmed and the
// action was performed or, for shared groups, requested.
typedef void (^TabGroupConfirmationCompletionBlock)(BOOL confirmed);

// Confirms and runs an ungroup, delete, leave shared or delete shared action on
// a tab group. Shared group actions go through `CollaborationService`.
@interface TabGroupConfirmationCoordinator
    : ChromeCoordinator <TabGroupConfirmationCommands>

// Called when the flow ends, unless `-stop` is called before the user
// confirms. Once confirmed, it is called even if `-stop` is called while the
// action runs.
@property(nonatomic, copy) TabGroupConfirmationCompletionBlock completion;

// Runs a confirmed ungroup or delete. Required for those actions only.
// TODO(crbug.com/545566706): Remove once the coordinator runs them.
@property(nonatomic, copy) TabGroupActionBlock primaryAction;

// `groupID` is a local `TabGroupId` or a synced `Uuid`. `sourceView` anchors
// the popover on iPad.
- (instancetype)initWithBaseViewController:(UIViewController*)viewController
                                   browser:(Browser*)browser
                                actionType:(TabGroupActionType)actionType
                                   groupID:(tab_groups::EitherGroupID)groupID
                                sourceView:(UIView*)sourceView
    NS_DESIGNATED_INITIALIZER;

- (instancetype)initWithBaseViewController:(UIViewController*)viewController
                                   browser:(Browser*)browser NS_UNAVAILABLE;

@end

#endif  // IOS_CHROME_BROWSER_TAB_SWITCHER_UI_BUNDLED_TAB_GROUP_CONFIRMATION_COORDINATOR_H_
