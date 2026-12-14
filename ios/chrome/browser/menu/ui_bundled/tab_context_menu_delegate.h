// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_MENU_UI_BUNDLED_TAB_CONTEXT_MENU_DELEGATE_H_
#define IOS_CHROME_BROWSER_MENU_UI_BUNDLED_TAB_CONTEXT_MENU_DELEGATE_H_

#import <Foundation/Foundation.h>

#import "base/memory/weak_ptr.h"
#import "ios/chrome/browser/sharing/ui_bundled/sharing_scenario.h"

class GURL;
class TabGroup;

namespace synced_sessions {
struct DistantSession;
}

namespace web {
class WebStateID;
}  // namespace web

// Methods used to create context menu actions for tabs.
// TODO(crbug.com/596874254): Split TabContextMenuDelegate into focused
// protocols.
@protocol TabContextMenuDelegate <NSObject>

// Tells the delegate to trigger the URL sharing flow for the given `URL` and
// `title`, with the origin `view` representing the UI component for that URL.
// `incognito` indicates whether the tab belongs to the incognito browser.
// TODO(crbug.com/40759896): Investigate removing `view` as a parameter.
- (void)shareURL:(const GURL&)URL
           title:(NSString*)title
        scenario:(SharingScenario)scenario
        fromView:(UIView*)view
       incognito:(BOOL)incognito;

// Tells the delegate to remove Sessions corresponding to the given the table
// view's `sectionIdentifier`.
- (void)removeSessionAtTableSectionWithIdentifier:(NSInteger)sectionIdentifier;

// Asks the delegate for the Session corresponding to the given the table view's
// `sectionIdentifier`.
- (synced_sessions::DistantSession const*)sessionForTableSectionWithIdentifier:
    (NSInteger)sectionIdentifier;

@optional
// Tells the delegate to add `URL` and `title` to the reading list.
- (void)addToReadingListURL:(const GURL&)URL title:(NSString*)title;

// Tells the delegate to create a bookmark for `URL` with `title`.
- (void)bookmarkURL:(const GURL&)URL title:(NSString*)title;

// Tells the delegate to edit the bookmark for `URL`.
- (void)editBookmarkWithURL:(const GURL&)URL;

// Tells the delegate to open the tab grid selection mode.
- (void)selectTabs;

// Tells the delegate to pin a tab with the item identifier `identifier`.
- (void)pinTabWithIdentifier:(web::WebStateID)identifier;

// Tells the delegate to unpin a tab with the item identifier `identifier`.
- (void)unpinTabWithIdentifier:(web::WebStateID)identifier;

// Tells the delegate to create a new tab group with the given identifier
// `identifier`. `incognito` YES if the given tab is incognito.
- (void)createNewTabGroupWithIdentifier:(web::WebStateID)identifier
                              incognito:(BOOL)incognito;

// Tells the delegate to display the group edition view of the group of the
// given identifier.
- (void)editTabGroup:(base::WeakPtr<const TabGroup>)group
           incognito:(BOOL)incognito;

// Tells the delegate to close the tab with the item identifier `identifier`.
// `incognito` tracks the incognito state of the tab.
- (void)closeTabWithIdentifier:(web::WebStateID)identifier
                     incognito:(BOOL)incognito;

// Tells the delegate to close all tabs except the one with `identifier`.
// `incognito` tracks the incognito state of the tab.
- (void)closeTabsExceptIdentifier:(web::WebStateID)identifier
                        incognito:(BOOL)incognito;

// Tells the delegate to close the group. `incognito` tracks the incognito state
// of the group.
- (void)closeTabGroup:(base::WeakPtr<const TabGroup>)group
            incognito:(BOOL)incognito;

// Tells the delegate to manage the shared group.
- (void)manageTabGroup:(base::WeakPtr<const TabGroup>)group;

// Tells the delegate to share the local group.
- (void)shareTabGroup:(base::WeakPtr<const TabGroup>)group;

// Tells the delegate to show the recent activity for the shared group.
- (void)showRecentActivityForTabGroup:(base::WeakPtr<const TabGroup>)tabGroup;

// Tells the delegate to open the device picker to send a tab to other devices.
- (void)sendTabToSelfWithIdentifier:(web::WebStateID)identifier;

@end

#endif  // IOS_CHROME_BROWSER_MENU_UI_BUNDLED_TAB_CONTEXT_MENU_DELEGATE_H_
