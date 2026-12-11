// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_TAB_SWITCHER_UI_BUNDLED_TAB_GRID_TOOLBARS_TAB_GRID_BOTTOM_TOOLBAR_H_
#define IOS_CHROME_BROWSER_TAB_SWITCHER_UI_BUNDLED_TAB_GRID_TOOLBARS_TAB_GRID_BOTTOM_TOOLBAR_H_

#import <UIKit/UIKit.h>

#import "ios/chrome/browser/keyboard/ui_bundled/key_command_actions.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/tab_grid_paging.h"

@class SceneLayoutState;
@class TabGridNewTabButton;
@protocol TabGridToolbarsGridDelegate;

// Bottom toolbar for TabGrid. The appearance of the toolbar is decided by
// screen size, current TabGrid page and mode:
//
// Horizontal-compact and vertical-regular screen size:
//   Small newTabButton, translucent background.
//   Incognito & Regular page: [CloseAllButton  newTabButton  DoneButton]
//   Tab Groups page:          [                              DoneButton]
//   Remote page:              [                              DoneButton]
//   Selection mode:           [CloseTabButton  shareButton  AddToButton]
//
// Other screen size:
//   Large newTabButton, floating layout without UIToolbar.
//   Normal mode:     [                                      newTabButton]
//   Tab Groups page: [                                                  ]
//   Remote page:     [                                                  ]
//   Selection mode:  [CloseTabButton       shareButton       AddToButton]
//
// While `verticalSidebarActive`, a vertical sidebar shows New Tab and Done
// instead, and the toolbar only shows in selection mode.
@interface TabGridBottomToolbar : UIView <KeyCommandActions>

// This property together with `mode` and self.traitCollection control the items
// shown in toolbar and its background color. Setting this property will also
// set it on `newTabButton`.
@property(nonatomic, assign) TabGridPage page;
// Whether the toolbar is in a tab group view or not.
@property(nonatomic, assign) BOOL isInTabGroupView;
// This property together with `page` and self.traitCollection control the
// items shown in toolbar and its background color.
@property(nonatomic, assign) TabGridMode mode;
// This property indicates the count of selected tabs when the tab grid is in
// selection mode. It will be used to update the buttons to use the correct
// title (singular or plural).
@property(nonatomic, assign) int selectedTabsCount;
// Delegate to call when a button is pushed.
@property(nonatomic, weak) id<TabGridToolbarsGridDelegate> buttonsDelegate;
// Whether the the scrolled to edge background should be hidden.
@property(nonatomic, assign) BOOL hideScrolledToEdgeBackground;
// The layout state.
@property(nonatomic, weak) SceneLayoutState* layoutState;
// Whether a vertical sidebar (iPhone Duo folded) shows New Tab and Done. The
// toolbar then hides its own.
@property(nonatomic, assign, getter=isVerticalSidebarActive)
    BOOL verticalSidebarActive;

// Sets `enabled` on the new tab button.
- (void)setNewTabButtonEnabled:(BOOL)enabled;
// Sets `enabled` on the done button.
- (void)setDoneButtonEnabled:(BOOL)enabled;

// Sets `enabled` on the close tabs button.
- (void)setCloseTabsButtonEnabled:(BOOL)enabled;

// Sets `enabled` on the share tabs button.
- (void)setShareTabsButtonEnabled:(BOOL)enabled;

// Sets the `menu` displayed on tapping the Add To button.
- (void)setAddToButtonMenu:(UIMenu*)menu;
// Sets `enabled` on the Add To button.
- (void)setAddToButtonEnabled:(BOOL)enabled;
// Updates the appearance of the this toolbar, based on whether the content
// below it is `scrolledToEdge` or not.
- (void)setScrollViewScrolledToEdge:(BOOL)scrolledToEdge;
// Sets the toolbar background offset to match the content scroll view offset.
- (void)setBackgroundContentOffset:(CGPoint)backgroundContentOffset
                          animated:(BOOL)animated;
// Sets whether the incognito toolbar background should be hidden.
- (void)setIncognitoBackgroundHidden:(BOOL)hidden;

// Sets the background color of the new tab button.
- (void)updateNewTabButtonBackgroundColor:(UIColor*)backgroundColor;

@end

#endif  // IOS_CHROME_BROWSER_TAB_SWITCHER_UI_BUNDLED_TAB_GRID_TOOLBARS_TAB_GRID_BOTTOM_TOOLBAR_H_
