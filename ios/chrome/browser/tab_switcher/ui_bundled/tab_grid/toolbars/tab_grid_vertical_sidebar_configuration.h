// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_TAB_SWITCHER_UI_BUNDLED_TAB_GRID_TOOLBARS_TAB_GRID_VERTICAL_SIDEBAR_CONFIGURATION_H_
#define IOS_CHROME_BROWSER_TAB_SWITCHER_UI_BUNDLED_TAB_GRID_TOOLBARS_TAB_GRID_VERTICAL_SIDEBAR_CONFIGURATION_H_

#import <Foundation/Foundation.h>

#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/tab_grid_paging.h"

// Snapshot of the tab grid toolbars state for the buttons shown in the vertical
// sidebar (iPhone Duo folded). Delivered in one call so pill layout and menu
// construction never run on intermediate states.
struct TabGridVerticalSidebarConfiguration {
  TabGridPage page = TabGridPageRegularTabs;
  bool search_button_enabled = false;
  // Whether Search is unavailable in normal mode (e.g. on a page without tabs
  // to search).
  bool search_button_hidden = false;
  bool new_tab_button_enabled = false;
  bool done_button_enabled = false;
  // The number of tabs in the browser Done returns to.
  NSUInteger tab_count = 0;
  bool overflow_menu_enabled = false;
  bool select_tabs_action_enabled = false;
  bool close_all_action_enabled = false;
  bool close_other_tabs_enabled = false;

  bool operator==(const TabGridVerticalSidebarConfiguration&) const = default;
};

#endif  // IOS_CHROME_BROWSER_TAB_SWITCHER_UI_BUNDLED_TAB_GRID_TOOLBARS_TAB_GRID_VERTICAL_SIDEBAR_CONFIGURATION_H_
