// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_TAB_SWITCHER_UI_BUNDLED_TAB_GRID_TOOLBARS_TAB_GRID_TOP_TOOLBAR_H_
#define IOS_CHROME_BROWSER_TAB_SWITCHER_UI_BUNDLED_TAB_GRID_TOOLBARS_TAB_GRID_TOP_TOOLBAR_H_

#import <UIKit/UIKit.h>

#import "ios/chrome/browser/keyboard/ui_bundled/key_command_actions.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/tab_grid_paging.h"

@class LayoutGuideCenter;
@class SceneLayoutState;
@class TabGridPageControl;
@protocol TabGridToolbarsGridDelegate;

// Top toolbar for TabGrid. The appearance of the toolbar is decided by screen
// size class, current TabGrid page, and mode:
//
// Normal mode (App Bar present, e.g. iPhone, compact iPad windows):
//   Incognito & Regular: [Search            PageControl              Menu]
//   Tab Groups:          [Search            PageControl                  ]
//
// Normal mode (regular width, regular height, e.g. iPad, unfolded iPhone Duo):
//   Incognito & Regular: [Search            PageControl         Menu Done]
//   Tab Groups:          [Search            PageControl              Done]
//
// Search mode:
//   Compact width, regular height (e.g. iPhone portrait):
//                        [SearchBar                                Cancel]
//   Other size classes (e.g. iPhone landscape, iPad):
//                        [SearchBar Cancel                               ]
//
// Selection mode:        [SelectAll      SelectedTabsCount           Done]
//
// Notes:
// - Search is omitted on the Incognito page when unlocked with no tabs, and
//   is shown disabled on the Tab Groups page.
// - On the Regular page in Normal mode, PageActionMenu is also shown in the
//   trailing slot (before Done when shown) when Page Action Menu and Smart
//   Tab Grouping are enabled.
// - While the vertical sidebar is active (iPhone Duo folded), the top toolbar
//   is hidden in Normal mode and `pageControl` floats at the bottom; Search
//   and Selection modes still show the top toolbar.
@interface TabGridTopToolbar : UIToolbar <KeyCommandActions>

// These components are publicly available to allow the user to set their
// contents, visibility and actions.
@property(nonatomic, strong, readonly) TabGridPageControl* pageControl;
// This property together with `mode` control the items shown in toolbar.
@property(nonatomic, assign) TabGridPage page;
// TabGrid mode, it controls the items shown in toolbar.
@property(nonatomic, assign) TabGridMode mode;
// This property indicates the count of selected tabs when the tab grid is in
// selection mode. It will be used to update the buttons to use the correct
// title (singular or plural).
@property(nonatomic, assign) int selectedTabsCount;
// Delegate to call when a button is tapped.
@property(nonatomic, weak) id<TabGridToolbarsGridDelegate> buttonsDelegate;
// The layout state.
@property(nonatomic, weak) SceneLayoutState* layoutState;

- (instancetype)initWithLayoutGuideCenter:(LayoutGuideCenter*)layoutGuideCenter
    NS_DESIGNATED_INITIALIZER;

- (instancetype)init NS_UNAVAILABLE;
- (instancetype)initWithFrame:(CGRect)frame NS_UNAVAILABLE;
- (instancetype)initWithCoder:(NSCoder*)aDecoder NS_UNAVAILABLE;

// Sets the delegate for the searchbar.
- (void)setSearchBarDelegate:(id<UISearchBarDelegate>)delegate;
// Sets `enabled` on the search button.
- (void)setSearchButtonEnabled:(BOOL)enabled;
// Sets `enabled` on the select tabs action.
- (void)setSelectTabsActionEnabled:(BOOL)enabled;
// Sets `enabled` on the close all tabs and groups action.
- (void)setCloseAllActionEnabled:(BOOL)enabled;
// Sets `enabled` on the select all button.
- (void)setSelectAllButtonEnabled:(BOOL)enabled;
// Sets `enabled` on the close other tabs action.
- (void)setCloseOtherTabsEnabled:(BOOL)enabled;
// Sets `enabled` on the Exit Tab Grid button.
- (void)setExitTabGridButtonEnabled:(BOOL)enabled;
// Sets `enabled` on the page action menu entry point.
- (void)setPageActionMenuButtonEnabled:(BOOL)enabled;
// Sets `visible` on the page action menu entry point.
- (void)setPageActionMenuButtonVisible:(BOOL)visible;

// Sets `enabled` on the Overflow Menu.
- (void)setOverflowMenuEnabled:(BOOL)enabled;

// Sets the title of the (De)Select All button.
- (void)configureSelectionButtonTitleSelectAll:(BOOL)selectAll;

// Highlights (put a blue background) `page` of the page control.
- (void)highlightPageControlItem:(TabGridPage)page;
// Removes the last highlighted page, if there is one.
- (void)resetLastPageControlHighlight;
// Updates the appearance of the this toolbar, based on whether the content
// below it is `scrolledToEdge` or not.
- (void)setScrollViewScrolledToEdge:(BOOL)scrolledToEdge;
// Relinquishs the searchBar status as first responder.
- (void)unfocusSearchBar;
// Sets the text of the UISearchBar.
- (void)setSearchBarText:(NSString*)text;
// Sets the toolbar background offset to match the content scroll view offset.
- (void)setBackgroundContentOffset:(CGPoint)backgroundContentOffset
                          animated:(BOOL)animated;
// Sets whether the incognito toolbar background should be hidden.
- (void)setIncognitoBackgroundHidden:(BOOL)hidden;
// Sets whether the search button is hidden or not
- (void)setSearchButtonHidden:(BOOL)hidden;
// Puts `pageControl` back in the toolbar, after its owner laid it out
// elsewhere (floating while the toolbar is hidden for a vertical sidebar). The
// toolbar keeps controlling its visibility meanwhile. No-op if it's already in
// the toolbar.
- (void)restorePageControl;

@end

#endif  // IOS_CHROME_BROWSER_TAB_SWITCHER_UI_BUNDLED_TAB_GRID_TOOLBARS_TAB_GRID_TOP_TOOLBAR_H_
