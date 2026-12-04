// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_SAVED_TAB_GROUPS_MODEL_IOS_TAB_GROUP_SYNC_UTIL_H_
#define IOS_CHROME_BROWSER_SAVED_TAB_GROUPS_MODEL_IOS_TAB_GROUP_SYNC_UTIL_H_

#import <Foundation/Foundation.h>

#import <string>
#import <utility>

#import "base/memory/raw_ptr.h"
#import "components/data_sharing/public/group_data.h"
#import "components/saved_tab_groups/public/types.h"
#import "components/sync/base/collaboration_id.h"
#import "ios/chrome/browser/shared/model/web_state_list/tab_group.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/web/public/navigation/navigation_context.h"
#import "ios/web/public/web_state.h"
#import "url/gurl.h"

namespace collaboration {
class CollaborationService;
}  // namespace collaboration

namespace tab_groups {
class SavedTabGroup;
class TabGroupSyncService;
}  // namespace tab_groups

class Browser;
class BrowserList;

namespace tab_groups {
namespace utils {

// Struct containing local tab group information.
struct LocalTabGroupInfo {
  raw_ptr<const TabGroup> tab_group = nullptr;
  raw_ptr<WebStateList> web_state_list = nullptr;
  raw_ptr<Browser> browser = nullptr;
};

// Struct containing local tab information.
struct LocalTabInfo {
  raw_ptr<const TabGroup> tab_group = nullptr;
  int index_in_group = WebStateList::kInvalidIndex;
};

// Find the `tab_group` and the `web_state_list` corresponding to
// the given `saved_tab_group`.
LocalTabGroupInfo GetLocalTabGroupInfo(
    BrowserList* browser_list,
    const tab_groups::SavedTabGroup& saved_tab_group);

// Find the `tab_group` and the `web_state_list` corresponding to
// the given `tab_group_id`.
LocalTabGroupInfo GetLocalTabGroupInfo(
    BrowserList* browser_list,
    const tab_groups::LocalTabGroupID& tab_group_id);

// Find the `tab_group` and the `tab_index` corresponding to
// the given `web_state_identifier` into regular browsers.
LocalTabInfo GetLocalTabInfo(BrowserList* browser_list,
                             web::WebStateID web_state_identifier);

// Find the `tab_group` and the `tab_index` corresponding to
// the given `web_state_identifier`.
LocalTabInfo GetLocalTabInfo(WebStateList* web_state_list,
                             web::WebStateID web_state_identifier);

// Removes the association between the local tab group mapping and the
// `tab_group`. All tabs within the tab_group are closed.
void CloseTabGroupLocally(const TabGroup* tab_group,
                          WebStateList* web_state_list,
                          TabGroupSyncService* sync_service);

// Moves tab group to the `destination_tab_group_index` in
// `destination_browser`. It is an error to try to move a tab across profiles
// (incognito <-> regular).
void MoveTabGroupToBrowser(const TabGroup* tab_group,
                           Browser* destination_browser,
                           int destination_tab_group_index);

// Whether a navigation should update history. Used from IsSaveableNavigation().
bool ShouldUpdateHistory(web::NavigationContext* navigation_context);

// Whether the destination URL from a NavigationContext can be saved and
// can be reloaded later on another machine.
bool IsSaveableNavigation(web::NavigationContext* navigation_context);

// Returns the committed URL and title of `web_state` suitable for syncing in a
// saved or shared tab group. Uses `GetLastCommittedURL()` (never a pending
// navigation's visible URL) and reads the committed navigation item's display
// title when a pending navigation is visible so pending URLs are not leaked via
// the title. Falls back to `GetDefaultUrlAndTitle()` if the committed URL is
// empty or invalid for saved tab groups. Does not force realization of
// unrealized WebStates. `web_state` must be non-null.
std::pair<GURL, std::u16string> GetSavedTabGroupURLAndTitle(
    const web::WebState* web_state);

// Whether the given `tab_group` is shared or not.
bool IsTabGroupShared(const TabGroup* tab_group,
                      TabGroupSyncService* sync_service);

// Returns the `MemberRole` for the given `tab_group`. If
// `tab_group_sync_service` or `collaboration_service` is nil, returns
// `kUnknown`.
data_sharing::MemberRole GetUserRoleForGroup(
    const TabGroup* tab_group,
    TabGroupSyncService* tab_group_sync_service,
    collaboration::CollaborationService* collaboration_service);

// Returns the collabID of the given `tab_group` if it's shared.
// Otherwise returns an empty collabID.
syncer::CollaborationId GetTabGroupCollabID(
    const TabGroup* tab_group,
    TabGroupSyncService* tab_group_sync_service);

// Returns the collabID of the given `tab_group_id` if it's shared.
// Otherwise returns an empty collabID.
syncer::CollaborationId GetTabGroupCollabID(
    const tab_groups::EitherGroupID& tab_group_id,
    TabGroupSyncService* tab_group_sync_service);

}  // namespace utils
}  // namespace tab_groups

#endif  // IOS_CHROME_BROWSER_SAVED_TAB_GROUPS_MODEL_IOS_TAB_GROUP_SYNC_UTIL_H_
