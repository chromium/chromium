// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_TOOLBAR_TAB_GROUP_UI_TAB_GROUP_INDICATOR_ACTION_COMMANDS_H_
#define IOS_CHROME_BROWSER_TOOLBAR_TAB_GROUP_UI_TAB_GROUP_INDICATOR_ACTION_COMMANDS_H_

#import "components/tab_groups/tab_group_id.h"

enum class TabGroupActionType;

// Commands to act on a tab group from the tab group indicator.
@protocol TabGroupIndicatorActionCommands

// Asks the user to confirm `actionType` on the group identified by `groupID`,
// then performs it.
- (void)requestTabGroupAction:(TabGroupActionType)actionType
                      groupID:(tab_groups::TabGroupId)groupID;

@end

#endif  // IOS_CHROME_BROWSER_TOOLBAR_TAB_GROUP_UI_TAB_GROUP_INDICATOR_ACTION_COMMANDS_H_
