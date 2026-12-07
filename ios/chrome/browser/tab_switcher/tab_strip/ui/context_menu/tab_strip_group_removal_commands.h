// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_TAB_SWITCHER_TAB_STRIP_UI_CONTEXT_MENU_TAB_STRIP_GROUP_REMOVAL_COMMANDS_H_
#define IOS_CHROME_BROWSER_TAB_SWITCHER_TAB_STRIP_UI_CONTEXT_MENU_TAB_STRIP_GROUP_REMOVAL_COMMANDS_H_

#import <UIKit/UIKit.h>

enum class TabGroupRemovalType;
@class TabGroupItem;

// Commands for the tab strip to request the removal of a tab group.
@protocol TabStripGroupRemovalCommands

// Asks the user to confirm `removalType` on the group of `tabGroupItem`, then
// performs it. The confirmation is anchored to `sourceView`.
- (void)requestTabGroupRemoval:(TabGroupRemovalType)removalType
                     groupItem:(TabGroupItem*)tabGroupItem
                    sourceView:(UIView*)sourceView;

@end

#endif  // IOS_CHROME_BROWSER_TAB_SWITCHER_TAB_STRIP_UI_CONTEXT_MENU_TAB_STRIP_GROUP_REMOVAL_COMMANDS_H_
