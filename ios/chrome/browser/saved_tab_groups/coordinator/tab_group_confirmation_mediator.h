// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_SAVED_TAB_GROUPS_COORDINATOR_TAB_GROUP_CONFIRMATION_MEDIATOR_H_
#define IOS_CHROME_BROWSER_SAVED_TAB_GROUPS_COORDINATOR_TAB_GROUP_CONFIRMATION_MEDIATOR_H_

#import <Foundation/Foundation.h>

#import "components/saved_tab_groups/public/types.h"
#import "components/tab_groups/tab_group_id.h"

class BrowserList;
class WebStateList;

namespace tab_groups {
class TabGroupSyncService;
}  // namespace tab_groups

// Mediator resolving and mutating the tab group targeted by a
// `TabGroupConfirmationCoordinator`.
@interface TabGroupConfirmationMediator : NSObject

// Initializes the mediator. `tabGroupSyncService` may be `nullptr` (e.g. in
// incognito).
- (instancetype)initWithWebStateList:(WebStateList*)webStateList
                         browserList:(BrowserList*)browserList
                 tabGroupSyncService:
                     (tab_groups::TabGroupSyncService*)tabGroupSyncService
                           incognito:(BOOL)incognito NS_DESIGNATED_INITIALIZER;
- (instancetype)init NS_UNAVAILABLE;

// Disconnects the mediator from its model objects.
- (void)disconnect;

// Returns YES if the group identified by `groupID` currently exists.
- (BOOL)hasGroupWithID:(const tab_groups::EitherGroupID&)groupID;

// Returns the current title of the group identified by `groupID`, or nil if
// the group no longer exists.
- (NSString*)titleForGroupWithID:(const tab_groups::EitherGroupID&)groupID;

// Ungroups the local group with `groupID`, keeping its tabs open. Returns YES
// if the group was ungrouped, or NO if it doesn't exist or is shared.
- (BOOL)ungroupGroupWithID:(const tab_groups::TabGroupId&)groupID;

// Deletes the group identified by `groupID`, closing its local tabs if it is
// open, or removing it from the sync service if it is only synced. Returns YES
// if the group was deleted, or NO if it doesn't exist or is shared.
- (BOOL)deleteGroupWithID:(const tab_groups::EitherGroupID&)groupID;

@end

#endif  // IOS_CHROME_BROWSER_SAVED_TAB_GROUPS_COORDINATOR_TAB_GROUP_CONFIRMATION_MEDIATOR_H_
