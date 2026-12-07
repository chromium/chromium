// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_TOOLBAR_TAB_GROUP_UI_TAB_GROUP_INDICATOR_REMOVAL_COMMANDS_H_
#define IOS_CHROME_BROWSER_TOOLBAR_TAB_GROUP_UI_TAB_GROUP_INDICATOR_REMOVAL_COMMANDS_H_

#import "components/tab_groups/tab_group_id.h"

enum class TabGroupRemovalType;

// Commands for the tab group indicator to request the removal of a tab group.
@protocol TabGroupIndicatorRemovalCommands

// Asks the user to confirm `removalType` on the group identified by `groupID`,
// then performs it.
- (void)requestTabGroupRemoval:(TabGroupRemovalType)removalType
                       groupID:(tab_groups::TabGroupId)groupID;

@end

#endif  // IOS_CHROME_BROWSER_TOOLBAR_TAB_GROUP_UI_TAB_GROUP_INDICATOR_REMOVAL_COMMANDS_H_
