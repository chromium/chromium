// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_TAB_SWITCHER_TAB_STRIP_UI_CONTEXT_MENU_TAB_STRIP_GROUP_ACTION_COMMANDS_H_
#define IOS_CHROME_BROWSER_TAB_SWITCHER_TAB_STRIP_UI_CONTEXT_MENU_TAB_STRIP_GROUP_ACTION_COMMANDS_H_

#import <UIKit/UIKit.h>

enum class TabGroupActionType;
@class TabGroupItem;

// Commands to act on a tab group from the tab strip.
@protocol TabStripGroupActionCommands

// Asks the user to confirm `actionType` on the group of `tabGroupItem`, then
// performs it. The confirmation is anchored to `sourceView`.
- (void)requestTabGroupAction:(TabGroupActionType)actionType
                    groupItem:(TabGroupItem*)tabGroupItem
                   sourceView:(UIView*)sourceView;

@end

#endif  // IOS_CHROME_BROWSER_TAB_SWITCHER_TAB_STRIP_UI_CONTEXT_MENU_TAB_STRIP_GROUP_ACTION_COMMANDS_H_
