// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_TAB_SWITCHER_UI_BUNDLED_TAB_GRID_TOOLBARS_TAB_GRID_VERTICAL_SIDEBAR_CONSUMER_H_
#define IOS_CHROME_BROWSER_TAB_SWITCHER_UI_BUNDLED_TAB_GRID_TOOLBARS_TAB_GRID_VERTICAL_SIDEBAR_CONSUMER_H_

#import <Foundation/Foundation.h>

@protocol TabGridToolbarsGridDelegate;
enum class TabGridMode;
struct TabGridVerticalSidebarConfiguration;

// Receives the state of the tab grid buttons shown in the system vertical bar
// column (iPhone Duo folded). Gets the same configuration as the tab grid
// toolbars, for the buttons it shows: Search, New Tab, Done and the overflow
// menu.
@protocol TabGridVerticalSidebarConsumer <NSObject>

// The receiver of the buttons' actions.
@property(nonatomic, weak) id<TabGridToolbarsGridDelegate> buttonsDelegate;

// The current mode of the tab grid.
@property(nonatomic, assign) TabGridMode mode;

// Applies a complete button and menu configuration in one pass.
- (void)applyConfiguration:
    (const TabGridVerticalSidebarConfiguration&)configuration;

@end

#endif  // IOS_CHROME_BROWSER_TAB_SWITCHER_UI_BUNDLED_TAB_GRID_TOOLBARS_TAB_GRID_VERTICAL_SIDEBAR_CONSUMER_H_
