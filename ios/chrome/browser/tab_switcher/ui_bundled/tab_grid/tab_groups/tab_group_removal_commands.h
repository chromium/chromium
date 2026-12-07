// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_TAB_SWITCHER_UI_BUNDLED_TAB_GRID_TAB_GROUPS_TAB_GROUP_REMOVAL_COMMANDS_H_
#define IOS_CHROME_BROWSER_TAB_SWITCHER_UI_BUNDLED_TAB_GRID_TAB_GROUPS_TAB_GROUP_REMOVAL_COMMANDS_H_

#import <UIKit/UIKit.h>

#import "base/memory/weak_ptr.h"

class TabGroup;
enum class TabGroupRemovalType;

// Commands for the tab grid to request the removal of a tab group.
@protocol TabGroupRemovalCommands

// Asks the user to confirm `removalType` on `group`, then performs it. The
// confirmation is anchored to `sourceView`.
- (void)requestTabGroupRemoval:(TabGroupRemovalType)removalType
                         group:(base::WeakPtr<const TabGroup>)group
                    sourceView:(UIView*)sourceView;

@end

#endif  // IOS_CHROME_BROWSER_TAB_SWITCHER_UI_BUNDLED_TAB_GRID_TAB_GROUPS_TAB_GROUP_REMOVAL_COMMANDS_H_
