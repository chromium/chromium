// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_TAB_SWITCHER_UI_BUNDLED_TAB_GRID_TOOLBARS_TAB_GRID_TOOLBARS_UTILS_H_
#define IOS_CHROME_BROWSER_TAB_SWITCHER_UI_BUNDLED_TAB_GRID_TOOLBARS_TAB_GRID_TOOLBARS_UTILS_H_

#import <UIKit/UIKit.h>

#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/tab_grid_paging.h"

@protocol TabGridToolbarsGridDelegate;

// Returns a Toolbar background to be displayed when the content of the TabGrid
// is scrolled to the edge of the toolbar.
UIView* CreateTabGridScrolledToEdgeBackground();

// Returns a Toolbar background to be displayed when the content of the TabGrid
// is scrolled past the edge of the toolbar (content displayed below the
// toolbar).
UIView* CreateTabGridOverContentBackground();

// Returns the accessibility label of the tab grid's New Tab button on `page`.
NSString* TabGridNewTabButtonAccessibilityLabel(TabGridPage page);

// Returns the overflow menu of the tab grid's overflow menu `button` on
// `page`, with its actions going to `delegate`. The Select Tabs, Close All and
// Close Other Tabs actions are only added while enabled. Close All passes
// `button` to `delegate`, to anchor its confirmation.
UIMenu* CreateTabGridOverflowMenu(UIButton* button,
                                  id<TabGridToolbarsGridDelegate> delegate,
                                  TabGridPage page,
                                  BOOL select_tabs_action_enabled,
                                  BOOL close_all_action_enabled,
                                  BOOL close_other_tabs_enabled);

#endif  // IOS_CHROME_BROWSER_TAB_SWITCHER_UI_BUNDLED_TAB_GRID_TOOLBARS_TAB_GRID_TOOLBARS_UTILS_H_
