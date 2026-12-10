// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_TAB_SWITCHER_UI_BUNDLED_TAB_GRID_TAB_GRID_CONSTANTS_H_
#define IOS_CHROME_BROWSER_TAB_SWITCHER_UI_BUNDLED_TAB_GRID_TAB_GRID_CONSTANTS_H_

#import <CoreGraphics/CoreGraphics.h>
#import <UIKit/UIKit.h>

namespace base {
class TimeDelta;
}  // namespace base

// Keys of UMA IOS.TabSwitcher.Idle histograms.
extern const char kUMATabSwitcherIdleIncognitoTabGridPageHistogram[];
extern const char kUMATabSwitcherIdleRegularTabGridPageHistogram[];
extern const char kUMATabSwitcherIdleTabGroupsHistogram[];

// Accessibility identifiers for automated testing.
extern NSString* const kTabGridIncognitoTabsPageButtonIdentifier;
extern NSString* const kTabGridRegularTabsPageButtonIdentifier;
extern NSString* const kTabGridRemoteTabsPageButtonIdentifier;
extern NSString* const kTabGridTabGroupsPageButtonIdentifier;
extern NSString* const kTabGridExitTabGridButtonIdentifier;
extern NSString* const kTabGridExitSelectionButtonIdentifier;
extern NSString* const kTabGridSearchButtonIdentifier;
extern NSString* const kTabGridCancelButtonIdentifier;
extern NSString* const kTabGridIncognitoTabsEmptyStateIdentifier;
extern NSString* const kTabGridRegularTabsEmptyStateIdentifier;
extern NSString* const kTabGridScrollViewIdentifier;
extern NSString* const kRegularTabGridIdentifier;
extern NSString* const kIncognitoTabGridIdentifier;
extern NSString* const kInactiveTabGridIdentifier;
extern NSString* const kInactiveTabGridCloseAllButtonIdentifier;

extern NSString* const kTabGridEditCloseTabsButtonIdentifier;
extern NSString* const kTabGridEditSelectAllButtonIdentifier;
extern NSString* const kTabGridEditAddToButtonIdentifier;
extern NSString* const kTabGridEditShareButtonIdentifier;
extern NSString* const kTabGridSearchBarIdentifier;
extern NSString* const kTabGridSearchTextFieldIdentifierPrefix;
extern NSString* const kTabGridScrimIdentifier;
extern NSString* const kTabGridOverflowMenuButtonIdentifier;
extern NSString* const kTabGridNewTabButtonIdentifier;
// Accessibility identifier of the sidebar hosting the tab grid buttons in the
// iPhone Duo vertical bar column.
extern NSString* const kTabGridVerticalSidebarIdentifier;
// Accessibility identifier of the container of the page control floating at
// the bottom of the tab grid next to the vertical sidebar.
extern NSString* const kTabGridFloatingPageControlIdentifier;

// Accessibility identifier for the activity label on a tab cell.
extern NSString* const kTabCellActivityLabelIdentifier;

// All kxxxColor constants are RGB values stored in a Hex integer. These will be
// converted into UIColors using the UIColorFromRGB() function, from
// uikit_ui_util.h

// Tint color for the buttons in the TabGrid.
UIColor* TabGridGlassButtonTintColor();

// The distance the toolbar content is inset from either side.
extern const CGFloat kTabGridToolbarHorizontalInset;

// The distance between the title and body of the empty state view.
extern const CGFloat kTabGridEmptyStateVerticalMargin;

// The insets from the edges for empty state.
extern const CGFloat kTabGridEmptyStateVerticalInset;
extern const CGFloat kTabGridEmptyStateHorizontalInset;

// The insets from the edges for the floating button.
extern const CGFloat kTabGridFloatingButtonInset;
extern const CGFloat kTabGridFloatingButtonInsetIPad;

// Intrinsic heights of the tab grid toolbars.
extern const CGFloat kTabGridTopToolbarHeight;
extern const CGFloat kTabGridBottomToolbarHeight;

// Additional top padding for the top toolbar when there is no safe area top
// inset (e.g. status bar is hidden or along the side).
inline constexpr CGFloat kTabGridTopToolbarNoSafeAreaTopPadding = 12.0;

// Additional horizontal padding for the top toolbar on Regular x Regular
// devices.
inline constexpr CGFloat kTabGridTopToolbarRegularHorizontalPadding = 6.0;

// The Search bar original width ratio before any width modifiers.
extern const CGFloat kTabGridSearchBarWidthRatio;
// The tab grid Search bar height.
extern const CGFloat kTabGridSearchBarHeight;
// The Search bar width ratio modifier for non-compact orientation.
extern const CGFloat kTabGridSearchBarNonCompactWidthRatioModifier;

// The accessibility identifier of the history search result item.
extern NSString* const kTabGridSearchSuggestedHistoryItemId;

// Alpha of the background color of the toolbar.
extern const CGFloat kToolbarBackgroundAlpha;

// Duration for animations in the tab grid.
extern const base::TimeDelta kAnimationDuration;

#endif  // IOS_CHROME_BROWSER_TAB_SWITCHER_UI_BUNDLED_TAB_GRID_TAB_GRID_CONSTANTS_H_
