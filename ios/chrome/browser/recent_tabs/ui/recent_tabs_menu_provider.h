// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_RECENT_TABS_UI_RECENT_TABS_MENU_PROVIDER_H_
#define IOS_CHROME_BROWSER_RECENT_TABS_UI_RECENT_TABS_MENU_PROVIDER_H_

#import <UIKit/UIKit.h>

@class TableViewURLItem;

// Identifies the kind of tab item for which a context menu is requested.
enum class RecentTabsMenuItemType {
  kRecentlyClosedTab,
  kDistantTab,
};

// Protocol for instances that will provide menus to RecentTabs components.
@protocol RecentTabsMenuProvider

// Creates a context menu configuration instance for the given `item` of
// `itemType` and its associated `view`.
- (UIContextMenuConfiguration*)
    contextMenuConfigurationForItem:(TableViewURLItem*)item
                           fromView:(UIView*)view
                           itemType:(RecentTabsMenuItemType)itemType;

// Creates a context menu configuration instance for the header of the given
// `sectionIdentifier`.
- (UIContextMenuConfiguration*)
    contextMenuConfigurationForHeaderWithSectionIdentifier:
        (NSInteger)sectionIdentifier;

@end

#endif  // IOS_CHROME_BROWSER_RECENT_TABS_UI_RECENT_TABS_MENU_PROVIDER_H_
