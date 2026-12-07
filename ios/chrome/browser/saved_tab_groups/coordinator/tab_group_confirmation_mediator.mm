// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/saved_tab_groups/coordinator/tab_group_confirmation_mediator.h"

#import <optional>
#import <utility>
#import <variant>

#import "base/memory/raw_ptr.h"
#import "base/strings/sys_string_conversions.h"
#import "base/uuid.h"
#import "components/saved_tab_groups/public/saved_tab_group.h"
#import "components/saved_tab_groups/public/tab_group_sync_service.h"
#import "components/tab_groups/tab_group_id.h"
#import "ios/chrome/browser/saved_tab_groups/model/ios_tab_group_sync_util.h"
#import "ios/chrome/browser/shared/model/browser/browser.h"
#import "ios/chrome/browser/shared/model/browser/browser_list.h"
#import "ios/chrome/browser/shared/model/web_state_list/tab_group.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"

namespace {

// Returns the group of `web_state_list` with `local_id`, or `nullptr`.
const TabGroup* GroupWithLocalID(WebStateList* web_state_list,
                                 const tab_groups::TabGroupId& local_id) {
  for (const TabGroup* group : web_state_list->GetGroups()) {
    if (group->tab_group_id() == local_id) {
      return group;
    }
  }
  return nullptr;
}

}  // namespace

@implementation TabGroupConfirmationMediator {
  // The `WebStateList` of the browser presenting the confirmation.
  raw_ptr<WebStateList> _webStateList;
  // The list of browsers of the profile, used for cross-window lookups.
  raw_ptr<BrowserList> _browserList;
  // The tab group sync service. May be `nullptr` (e.g. in incognito).
  raw_ptr<tab_groups::TabGroupSyncService> _tabGroupSyncService;
  // Whether local groups are looked up in incognito browsers.
  BOOL _incognito;
}

- (instancetype)initWithWebStateList:(WebStateList*)webStateList
                         browserList:(BrowserList*)browserList
                 tabGroupSyncService:
                     (tab_groups::TabGroupSyncService*)tabGroupSyncService
                           incognito:(BOOL)incognito {
  self = [super init];
  if (self) {
    _webStateList = webStateList;
    _browserList = browserList;
    _tabGroupSyncService = tabGroupSyncService;
    _incognito = incognito;
  }
  return self;
}

- (void)disconnect {
  _webStateList = nullptr;
  _browserList = nullptr;
  _tabGroupSyncService = nullptr;
}

- (BOOL)hasGroupWithID:(const tab_groups::EitherGroupID&)groupID {
  if (std::holds_alternative<tab_groups::TabGroupId>(groupID)) {
    auto [tabGroup, webStateList] =
        [self localGroupWithID:std::get<tab_groups::TabGroupId>(groupID)];
    return tabGroup != nullptr;
  }
  return [self savedGroupWithID:std::get<base::Uuid>(groupID)].has_value();
}

- (NSString*)titleForGroupWithID:(const tab_groups::EitherGroupID&)groupID {
  if (std::holds_alternative<tab_groups::TabGroupId>(groupID)) {
    auto [tabGroup, webStateList] =
        [self localGroupWithID:std::get<tab_groups::TabGroupId>(groupID)];
    return tabGroup ? tabGroup->GetTitle() : nil;
  }
  std::optional<tab_groups::SavedTabGroup> savedGroup =
      [self savedGroupWithID:std::get<base::Uuid>(groupID)];
  if (!savedGroup) {
    return nil;
  }
  return base::SysUTF16ToNSString(savedGroup->title());
}

- (BOOL)ungroupGroupWithID:(const tab_groups::TabGroupId&)groupID {
  auto [tabGroup, webStateList] = [self localGroupWithID:groupID];
  if (!tabGroup ||
      tab_groups::utils::IsTabGroupShared(tabGroup, _tabGroupSyncService)) {
    return NO;
  }
  const WebStateList::ScopedBatchOperation batch =
      webStateList->StartBatchOperation();
  webStateList->DeleteGroup(tabGroup);
  return YES;
}

- (BOOL)deleteGroupWithID:(const tab_groups::EitherGroupID&)groupID {
  if (std::holds_alternative<tab_groups::TabGroupId>(groupID)) {
    auto [tabGroup, webStateList] =
        [self localGroupWithID:std::get<tab_groups::TabGroupId>(groupID)];
    if (!tabGroup ||
        tab_groups::utils::IsTabGroupShared(tabGroup, _tabGroupSyncService)) {
      return NO;
    }
    CloseAllWebStatesInGroup(*webStateList, tabGroup,
                             WebStateList::ClosingReason::kUserAction);
    return YES;
  }

  const base::Uuid& syncID = std::get<base::Uuid>(groupID);
  std::optional<tab_groups::SavedTabGroup> savedGroup =
      [self savedGroupWithID:syncID];
  if (!savedGroup || savedGroup->is_shared_tab_group() || !_browserList) {
    return NO;
  }
  tab_groups::utils::LocalTabGroupInfo info =
      tab_groups::utils::GetLocalTabGroupInfo(_browserList, *savedGroup);
  if (info.tab_group && info.web_state_list) {
    // Delete the group and tabs in the group locally. It automatically updates
    // the tab group sync service. Closing all the tabs destroys the group, so
    // clear the pointer to it first to avoid leaving it dangling.
    CloseAllWebStatesInGroup(*info.web_state_list,
                             info.tab_group.ExtractAsDangling(),
                             WebStateList::ClosingReason::kUserAction);
  } else {
    // The group doesn't exist locally. Delete it from the sync service.
    _tabGroupSyncService->RemoveGroup(syncID);
  }
  return YES;
}

#pragma mark - Private

// Returns the local `TabGroup` with `localID` and its owning `WebStateList`,
// checking `_webStateList` first and then the other browsers of matching
// profile type. Returns `{nullptr, nullptr}` if not found. The returned
// pointers must not be held beyond the current task, as the group may be
// destroyed by any `WebStateList` mutation.
- (std::pair<const TabGroup*, WebStateList*>)localGroupWithID:
    (const tab_groups::TabGroupId&)localID {
  if (!_webStateList) {
    return {nullptr, nullptr};
  }
  if (const TabGroup* group = GroupWithLocalID(_webStateList, localID)) {
    return {group, _webStateList};
  }
  if (!_browserList) {
    return {nullptr, nullptr};
  }
  const BrowserList::BrowserType browserType =
      _incognito ? BrowserList::BrowserType::kIncognito
                 : BrowserList::BrowserType::kRegular;
  for (Browser* browser : _browserList->BrowsersOfType(browserType)) {
    WebStateList* webStateList = browser->GetWebStateList();
    if (webStateList == _webStateList) {
      continue;
    }
    if (const TabGroup* group = GroupWithLocalID(webStateList, localID)) {
      return {group, webStateList};
    }
  }
  return {nullptr, nullptr};
}

// Returns the saved group with `syncID`, or `std::nullopt` if it doesn't exist
// or there is no `_tabGroupSyncService`.
- (std::optional<tab_groups::SavedTabGroup>)savedGroupWithID:
    (const base::Uuid&)syncID {
  if (!_tabGroupSyncService) {
    return std::nullopt;
  }
  return _tabGroupSyncService->GetGroup(syncID);
}

@end
