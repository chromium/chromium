// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_SAVED_TAB_GROUPS_COORDINATOR_TAB_GROUP_REMOVAL_COORDINATOR_H_
#define IOS_CHROME_BROWSER_SAVED_TAB_GROUPS_COORDINATOR_TAB_GROUP_REMOVAL_COORDINATOR_H_

#import <UIKit/UIKit.h>

#import "components/saved_tab_groups/public/types.h"
#import "ios/chrome/browser/shared/coordinator/chrome_coordinator/chrome_coordinator.h"
#import "ios/chrome/browser/shared/public/commands/tab_group_confirmation_commands.h"

class Browser;
enum class TabGroupRemovalType;

// Called when the flow ends. `confirmed` is YES if the user confirmed and the
// action was performed or, for shared groups, requested.
typedef void (^TabGroupRemovalCompletionBlock)(BOOL confirmed);

// Confirms and runs the removal of a tab group: ungroup, delete, leave shared
// or delete shared. Shared group removals go through `CollaborationService`.
@interface TabGroupRemovalCoordinator
    : ChromeCoordinator <TabGroupConfirmationCommands>

// Called when the flow ends, unless `-stop` is called before the user
// confirms. Once confirmed, it is called even if `-stop` is called while the
// action runs.
@property(nonatomic, copy) TabGroupRemovalCompletionBlock completion;

// `groupID` is a local `TabGroupId` or a synced `Uuid`. `sourceView` anchors
// the popover on iPad.
- (instancetype)initWithBaseViewController:(UIViewController*)viewController
                                   browser:(Browser*)browser
                               removalType:(TabGroupRemovalType)removalType
                                   groupID:(tab_groups::EitherGroupID)groupID
                                sourceView:(UIView*)sourceView
    NS_DESIGNATED_INITIALIZER;

- (instancetype)initWithBaseViewController:(UIViewController*)viewController
                                   browser:(Browser*)browser NS_UNAVAILABLE;

@end

#endif  // IOS_CHROME_BROWSER_SAVED_TAB_GROUPS_COORDINATOR_TAB_GROUP_REMOVAL_COORDINATOR_H_
