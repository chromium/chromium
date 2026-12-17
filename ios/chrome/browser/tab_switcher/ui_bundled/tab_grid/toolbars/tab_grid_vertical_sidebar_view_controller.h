// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_TAB_SWITCHER_UI_BUNDLED_TAB_GRID_TOOLBARS_TAB_GRID_VERTICAL_SIDEBAR_VIEW_CONTROLLER_H_
#define IOS_CHROME_BROWSER_TAB_SWITCHER_UI_BUNDLED_TAB_GRID_TOOLBARS_TAB_GRID_VERTICAL_SIDEBAR_VIEW_CONTROLLER_H_

#import <UIKit/UIKit.h>

#import "ios/chrome/browser/shared/ui/elements/vertical_sidebar_view.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/toolbars/tab_grid_vertical_sidebar_consumer.h"

// Shows the tab grid buttons in the system vertical bar column (iPhone Duo
// folded): Search and the overflow menu at the top, and New Tab and Done at
// the bottom. Done shows the tab count. Like in the toolbars, search and
// selection modes take Search, New Tab and the overflow menu out, and the Tab
// Groups page has no overflow menu. Its owner places and shows the view. The
// buttons are only made once the view loads, so the sidebar costs nothing until
// it's first shown.
@interface TabGridVerticalSidebarViewController
    : UIViewController <TabGridVerticalSidebarConsumer>

// The view, created on first access.
@property(nonatomic, strong) VerticalSidebarView* view;

- (instancetype)init NS_DESIGNATED_INITIALIZER;
- (instancetype)initWithNibName:(NSString*)nibNameOrNil
                         bundle:(NSBundle*)nibBundleOrNil NS_UNAVAILABLE;
- (instancetype)initWithCoder:(NSCoder*)coder NS_UNAVAILABLE;

@end

#endif  // IOS_CHROME_BROWSER_TAB_SWITCHER_UI_BUNDLED_TAB_GRID_TOOLBARS_TAB_GRID_VERTICAL_SIDEBAR_VIEW_CONTROLLER_H_
