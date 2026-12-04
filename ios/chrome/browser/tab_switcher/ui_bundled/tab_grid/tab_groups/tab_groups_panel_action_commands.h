// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_TAB_SWITCHER_UI_BUNDLED_TAB_GRID_TAB_GROUPS_TAB_GROUPS_PANEL_ACTION_COMMANDS_H_
#define IOS_CHROME_BROWSER_TAB_SWITCHER_UI_BUNDLED_TAB_GRID_TAB_GROUPS_TAB_GROUPS_PANEL_ACTION_COMMANDS_H_

#import <UIKit/UIKit.h>

enum class TabGroupActionType;
@class TabGroupsPanelItem;

// Commands to act on a tab group from the Tab Groups panel.
@protocol TabGroupsPanelActionCommands

// Asks the user to confirm `actionType` on the group of `item`, then performs
// it. The confirmation is anchored to `sourceView`. Ungrouping is not
// supported, as the panel only lists saved groups.
- (void)requestTabGroupAction:(TabGroupActionType)actionType
                         item:(TabGroupsPanelItem*)item
                   sourceView:(UIView*)sourceView;

@end

#endif  // IOS_CHROME_BROWSER_TAB_SWITCHER_UI_BUNDLED_TAB_GRID_TAB_GROUPS_TAB_GROUPS_PANEL_ACTION_COMMANDS_H_
