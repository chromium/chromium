// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_TAB_SWITCHER_UI_BUNDLED_TAB_GRID_TAB_GROUPS_TAB_GROUP_ACTION_COMMANDS_H_
#define IOS_CHROME_BROWSER_TAB_SWITCHER_UI_BUNDLED_TAB_GRID_TAB_GROUPS_TAB_GROUP_ACTION_COMMANDS_H_

#import <UIKit/UIKit.h>

#import "base/memory/weak_ptr.h"

class TabGroup;
enum class TabGroupActionType;

// Commands to act on a tab group from the tab grid.
@protocol TabGroupActionCommands

// Asks the user to confirm `actionType` on `group`, then performs it. The
// confirmation is anchored to `sourceView`.
- (void)requestTabGroupAction:(TabGroupActionType)actionType
                        group:(base::WeakPtr<const TabGroup>)group
                   sourceView:(UIView*)sourceView;

@end

#endif  // IOS_CHROME_BROWSER_TAB_SWITCHER_UI_BUNDLED_TAB_GRID_TAB_GROUPS_TAB_GROUP_ACTION_COMMANDS_H_
