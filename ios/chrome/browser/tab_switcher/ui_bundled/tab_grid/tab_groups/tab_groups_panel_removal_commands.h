// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_TAB_SWITCHER_UI_BUNDLED_TAB_GRID_TAB_GROUPS_TAB_GROUPS_PANEL_REMOVAL_COMMANDS_H_
#define IOS_CHROME_BROWSER_TAB_SWITCHER_UI_BUNDLED_TAB_GRID_TAB_GROUPS_TAB_GROUPS_PANEL_REMOVAL_COMMANDS_H_

#import <UIKit/UIKit.h>

enum class TabGroupRemovalType;
@class TabGroupsPanelItem;

// Commands for the Tab Groups panel to request the removal of a tab group.
@protocol TabGroupsPanelRemovalCommands

// Asks the user to confirm `removalType` on the group of `item`, then performs
// it. The confirmation is anchored to `sourceView`. Ungrouping is not
// supported, as the panel only lists saved groups.
- (void)requestTabGroupRemoval:(TabGroupRemovalType)removalType
                          item:(TabGroupsPanelItem*)item
                    sourceView:(UIView*)sourceView;

@end

#endif  // IOS_CHROME_BROWSER_TAB_SWITCHER_UI_BUNDLED_TAB_GRID_TAB_GROUPS_TAB_GROUPS_PANEL_REMOVAL_COMMANDS_H_
