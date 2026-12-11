// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/tabs/saved_tab_groups/saved_tab_group_utils.h"

#include <numeric>
#include <optional>
#include <utility>
#include <variant>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/metrics/histogram_functions.h"
#include "base/metrics/user_metrics.h"
#include "base/notreached.h"
#include "base/strings/utf_string_conversions.h"
#include "base/uuid.h"
#include "chrome/browser/collaboration/collaboration_service_factory.h"
#include "chrome/browser/collaboration/messaging/messaging_backend_service_factory.h"
#include "chrome/browser/data_sharing/data_sharing_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/sync/sync_service_factory.h"
#include "chrome/browser/tab_group_sync/tab_group_sync_service_factory.h"
#include "chrome/browser/tab_group_sync/tab_group_sync_utils.h"
#include "chrome/browser/ui/bookmarks/bookmark_utils_desktop.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface_iterator.h"
#include "chrome/browser/ui/navigator/browser_navigator.h"
#include "chrome/browser/ui/navigator/browser_navigator_params.h"
#include "chrome/browser/ui/tabs/pick_up_cuj_controller.h"
#include "chrome/browser/ui/tabs/saved_tab_groups/saved_tab_group_metrics.h"
#include "chrome/browser/ui/tabs/saved_tab_groups/tab_group_action_context_desktop.h"
#include "chrome/browser/ui/tabs/tab_copy_links_helper.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_group_deletion_dialog_controller.h"
#include "chrome/browser/ui/tabs/tab_group_model.h"
#include "chrome/browser/ui/tabs/tab_group_theme.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model_delegate.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/views/data_sharing/collaboration_controller_delegate_desktop.h"
#include "chrome/browser/ui/views/tabs/groups/recent_activity_bubble_dialog_view.h"
#include "chrome/common/pref_names.h"
#include "chrome/common/webui_url_constants.h"
#include "components/collaboration/public/collaboration_service.h"
#include "components/collaboration/public/messaging/messaging_backend_service.h"
#include "components/data_sharing/public/data_sharing_service.h"
#include "components/data_sharing/public/features.h"
#include "components/data_sharing/public/group_data.h"
#include "components/prefs/pref_service.h"
#include "components/saved_tab_groups/public/features.h"
#include "components/saved_tab_groups/public/pref_names.h"
#include "components/saved_tab_groups/public/saved_tab_group_tab.h"
#include "components/saved_tab_groups/public/tab_group_sync_service.h"
#include "components/saved_tab_groups/public/types.h"
#include "components/saved_tab_groups/public/utils.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/sync/base/user_selectable_type.h"
#include "components/sync/service/sync_service.h"
#include "components/sync/service/sync_user_settings.h"
#include "components/tab_groups/tab_group_id.h"
#include "components/tabs/public/tab_interface.h"
#include "components/user_education/common/help_bubble/help_bubble_params.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_delegate.h"
#include "ui/base/base_window.h"
#include "ui/base/clipboard/clipboard_url_info.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/base/page_transition_types.h"
#include "ui/gfx/range/range.h"
#include "url/gurl.h"

namespace {

tab_groups::saved_tab_groups::metrics::SharedTabGroupRecallTypeDesktop
GetSharedTabGroupRecallTypeMetric(
    const tab_groups::TabGroupMenuContext& context) {
  switch (context) {
    case tab_groups::TabGroupMenuContext::SAVED_TAB_GROUP_BUTTON_CONTEXT_MENU:
      return tab_groups::saved_tab_groups::metrics::
          SharedTabGroupRecallTypeDesktop::kOpenedFromSubmenuFromBookmarksBar;
    case tab_groups::TabGroupMenuContext::SAVED_TAB_GROUP_EVERYTHING_MENU:
      return tab_groups::saved_tab_groups::metrics::
          SharedTabGroupRecallTypeDesktop::kOpenedFromEverythingMenu;
    case tab_groups::TabGroupMenuContext::APP_MENU:
      return tab_groups::saved_tab_groups::metrics::
          SharedTabGroupRecallTypeDesktop::kOpenedFromSubmenuFromAppMenu;
    case tab_groups::TabGroupMenuContext::ORGANIZER_PANEL:
      return tab_groups::saved_tab_groups::metrics::
          SharedTabGroupRecallTypeDesktop::kOpenedFromSubmenuFromOrganizerPanel;
  }
}

tab_groups::saved_tab_groups::metrics::SavedTabGroupOpenedSubmenuDesktop
GetSavedTabGroupSubmenuOpenedMetric(
    const tab_groups::TabGroupMenuContext& context) {
  switch (context) {
    case tab_groups::TabGroupMenuContext::SAVED_TAB_GROUP_BUTTON_CONTEXT_MENU:
      return tab_groups::saved_tab_groups::metrics::
          SavedTabGroupOpenedSubmenuDesktop::kBookmarksBar;
    case tab_groups::TabGroupMenuContext::SAVED_TAB_GROUP_EVERYTHING_MENU:
      return tab_groups::saved_tab_groups::metrics::
          SavedTabGroupOpenedSubmenuDesktop::kEverythingMenu;
    case tab_groups::TabGroupMenuContext::APP_MENU:
      return tab_groups::saved_tab_groups::metrics::
          SavedTabGroupOpenedSubmenuDesktop::kAppMenu;
    case tab_groups::TabGroupMenuContext::ORGANIZER_PANEL:
      return tab_groups::saved_tab_groups::metrics::
          SavedTabGroupOpenedSubmenuDesktop::kOrganizerPanel;
  }
}

// The three mappings below must stay in sync: each TabGroupMenuContext maps to
// one surface across the entry point histogram, exit reason histogram, and
// user action.
// LINT.IfChange(TabGroupMenuContextFocusSurface)
TabGroupFocusEntryPoint GetTabGroupFocusEntryPoint(
    const tab_groups::TabGroupMenuContext& context) {
  switch (context) {
    case tab_groups::TabGroupMenuContext::SAVED_TAB_GROUP_BUTTON_CONTEXT_MENU:
    case tab_groups::TabGroupMenuContext::SAVED_TAB_GROUP_EVERYTHING_MENU:
      return TabGroupFocusEntryPoint::kBookmarksBarContextMenu;
    case tab_groups::TabGroupMenuContext::APP_MENU:
      return TabGroupFocusEntryPoint::kAppMenu;
    case tab_groups::TabGroupMenuContext::ORGANIZER_PANEL:
      return TabGroupFocusEntryPoint::kOrganizerPanel;
  }
}

TabGroupFocusExitReason GetTabGroupFocusExitReason(
    const tab_groups::TabGroupMenuContext& context) {
  switch (context) {
    case tab_groups::TabGroupMenuContext::SAVED_TAB_GROUP_BUTTON_CONTEXT_MENU:
    case tab_groups::TabGroupMenuContext::SAVED_TAB_GROUP_EVERYTHING_MENU:
      return TabGroupFocusExitReason::kBookmarksBarContextMenu;
    case tab_groups::TabGroupMenuContext::APP_MENU:
      return TabGroupFocusExitReason::kAppMenu;
    case tab_groups::TabGroupMenuContext::ORGANIZER_PANEL:
      return TabGroupFocusExitReason::kOrganizerPanel;
  }
}

// Records a per-surface user action for focusing or unfocusing a group from a
// saved tab group menu.
void RecordFocusToggleUserAction(const tab_groups::TabGroupMenuContext& context,
                                 bool is_unfocus) {
  switch (context) {
    // Both the group button context menu and the Everything menu live on the
    // bookmarks bar, so they share a single surface.
    case tab_groups::TabGroupMenuContext::SAVED_TAB_GROUP_BUTTON_CONTEXT_MENU:
    case tab_groups::TabGroupMenuContext::SAVED_TAB_GROUP_EVERYTHING_MENU:
      base::RecordAction(base::UserMetricsAction(
          is_unfocus ? "TabGroups_SavedTabGroups_BookmarksBar_UnfocusGroup"
                     : "TabGroups_SavedTabGroups_BookmarksBar_FocusGroup"));
      return;
    case tab_groups::TabGroupMenuContext::APP_MENU:
      base::RecordAction(base::UserMetricsAction(
          is_unfocus ? "TabGroups_SavedTabGroups_AppMenu_UnfocusGroup"
                     : "TabGroups_SavedTabGroups_AppMenu_FocusGroup"));
      return;
    case tab_groups::TabGroupMenuContext::ORGANIZER_PANEL:
      base::RecordAction(base::UserMetricsAction(
          is_unfocus ? "TabGroups_SavedTabGroups_OrganizerPanel_UnfocusGroup"
                     : "TabGroups_SavedTabGroups_OrganizerPanel_FocusGroup"));
      return;
  }
}
// LINT.ThenChange(:TabGroupMenuContextFocusSurface)

struct ResolvedLocalTabGroup {
  tab_groups::LocalTabGroupID local_group_id;
  raw_ptr<BrowserWindowInterface> browser;
};

// Resolves `group_id` to an open local tab group and its owning browser,
// returning `std::nullopt` if the group is no longer open in any browser
// window.
std::optional<ResolvedLocalTabGroup> ResolveOpenLocalTabGroup(
    const tab_groups::EitherGroupID& group_id,
    tab_groups::TabGroupSyncService* tab_group_service) {
  std::optional<tab_groups::LocalTabGroupID> local_group_id;
  if (const auto* local_id =
          std::get_if<tab_groups::LocalTabGroupID>(&group_id)) {
    local_group_id = *local_id;
  } else {
    CHECK(tab_group_service);
    if (std::optional<tab_groups::SavedTabGroup> saved_group =
            tab_group_service->GetGroup(std::get<base::Uuid>(group_id))) {
      local_group_id = saved_group->local_group_id();
    }
  }
  if (!local_group_id.has_value()) {
    return std::nullopt;
  }
  BrowserWindowInterface* const browser =
      tab_groups::SavedTabGroupUtils::GetBrowserWithTabGroupId(*local_group_id);
  return browser ? std::make_optional(
                       ResolvedLocalTabGroup{*local_group_id, browser})
                 : std::nullopt;
}

std::optional<tab_groups::LocalTabGroupID> OpenSavedTabGroupImpl(
    BrowserWindowInterface* browser,
    const base::Uuid& saved_group_guid,
    tab_groups::OpeningSource opening_source,
    tab_groups::TabGroupSyncService* tab_group_service,
    bool focus_on_open,
    bool notify_revisit) {
  if (!tab_group_service) {
    if (!browser) {
      return std::nullopt;
    }
    tab_group_service = tab_groups::TabGroupSyncServiceFactory::GetForProfile(
        browser->GetProfile());
    if (!tab_group_service) {
      return std::nullopt;
    }
  }

  std::optional<tab_groups::LocalTabGroupID> opened_group_id =
      tab_group_service->OpenTabGroup(
          saved_group_guid,
          std::make_unique<tab_groups::TabGroupActionContextDesktop>(
              browser, opening_source, focus_on_open));

  if (notify_revisit && opened_group_id.has_value() &&
      opening_source == tab_groups::OpeningSource::kOpenedFromRevisitUi) {
    if (BrowserWindowInterface* const target_browser =
            tab_groups::SavedTabGroupUtils::GetBrowserWithTabGroupId(
                *opened_group_id)) {
      PickUpCujController::NotifyRevisit(
          PickUpCujController::EntryPoint::kSavedTabGroup,
          target_browser->GetTabStripModel()->GetActiveWebContents());
    }
  }

  return opened_group_id;
}

// Resolves `group_id` to an open local tab group and its owning browser,
// opening a closed saved group in `browser` if needed.
std::optional<ResolvedLocalTabGroup> ResolveOrOpenLocalTabGroup(
    const tab_groups::EitherGroupID& group_id,
    BrowserWindowInterface* browser,
    tab_groups::TabGroupSyncService* tab_group_service,
    bool focus_on_open = false,
    bool notify_revisit = true) {
  if (std::optional<ResolvedLocalTabGroup> resolved =
          ResolveOpenLocalTabGroup(group_id, tab_group_service)) {
    return resolved;
  }
  const auto* uuid = std::get_if<base::Uuid>(&group_id);
  if (!uuid) {
    return std::nullopt;
  }
  CHECK(tab_group_service);
  std::optional<tab_groups::SavedTabGroup> saved_group =
      tab_group_service->GetGroup(*uuid);
  if (!saved_group.has_value() || saved_group->local_group_id().has_value() ||
      saved_group->saved_tabs().empty()) {
    return std::nullopt;
  }
  std::optional<tab_groups::LocalTabGroupID> opened_id = OpenSavedTabGroupImpl(
      browser, *uuid, tab_groups::OpeningSource::kOpenedFromRevisitUi,
      tab_group_service, focus_on_open, notify_revisit);
  if (!opened_id.has_value()) {
    return std::nullopt;
  }
  BrowserWindowInterface* const target_browser =
      tab_groups::SavedTabGroupUtils::GetBrowserWithTabGroupId(*opened_id);
  return target_browser ? std::make_optional(
                              ResolvedLocalTabGroup{*opened_id, target_browser})
                        : std::nullopt;
}

}  // namespace

namespace tab_groups {

// static
bool SavedTabGroupUtils::IsEnabledForProfile(Profile* profile) {
  if (!profile) {
    return false;
  }

  return tab_groups::TabGroupSyncServiceFactory::GetForProfile(profile) !=
         nullptr;
}

// static
void SavedTabGroupUtils::RemoveGroupFromTabstrip(
    BrowserWindowInterface* browser,
    const tab_groups::TabGroupId& local_group) {
  BrowserWindowInterface* const browser_with_local_group_id =
      browser ? browser
              : SavedTabGroupUtils::GetBrowserWithTabGroupId(local_group);
  // TODO(crbug.com/577226586): CHECK-exclusion: Convert to a CHECK once we are
  // confident it won't be triggered.
  DCHECK(browser_with_local_group_id);
  if (!browser_with_local_group_id) {
    return;
  }

  browser_with_local_group_id->GetTabStripModel()->CloseAllTabsInGroup(
      local_group);
}

// static
void SavedTabGroupUtils::UngroupSavedGroup(BrowserWindowInterface* browser,
                                           const base::Uuid& saved_group_guid) {
  tab_groups::TabGroupSyncService* tab_group_service =
      tab_groups::TabGroupSyncServiceFactory::GetForProfile(
          browser->GetProfile());
  if (!tab_group_service) {
    return;
  }

  // The group must exist and be in the tabstrip for ungrouping.
  const std::optional<SavedTabGroup> group =
      tab_group_service->GetGroup(saved_group_guid);
  if (!group.has_value() || !group->local_group_id().has_value()) {
    return;
  }

  base::OnceCallback<void()> ungroup_callback = base::BindOnce(
      [](BrowserWindowInterface* browser,
         const tab_groups::TabGroupId& local_group) {
        TabStripModel* const model = browser->GetTabStripModel();
        const gfx::Range tab_range =
            model->group_model()->GetTabGroup(local_group)->ListTabs();

        std::vector<int> tabs;
        tabs.reserve(tab_range.length());
        for (auto i = tab_range.start(); i < tab_range.end(); ++i) {
          tabs.push_back(i);
        }

        model->RemoveFromGroup(tabs);
      },
      browser, group->local_group_id().value());

  const bool closing_multiple_tabs = group->saved_tabs().size() > 1;
  DeletionDialogController::DialogMetadata dialog_metadata(
      DeletionDialogController::DialogType::UngroupSingle,
      /*closing_group_count=*/1, closing_multiple_tabs);
  tab_groups::DeletionDialogController::From(browser)->MaybeShowDialog(
      dialog_metadata,
      base::IgnoreArgs<DeletionDialogController::DeletionDialogTiming>(
          std::move(ungroup_callback)));
}

// static
void SavedTabGroupUtils::DeleteSavedGroup(BrowserWindowInterface* browser,
                                          const base::Uuid& saved_group_guid) {
  tab_groups::TabGroupSyncService* tab_group_service =
      tab_groups::TabGroupSyncServiceFactory::GetForProfile(
          browser->GetProfile());
  if (!tab_group_service) {
    return;
  }

  const std::optional<SavedTabGroup> group =
      tab_group_service->GetGroup(saved_group_guid);
  if (!group.has_value()) {
    return;
  }

  if (tab_groups::SavedTabGroupUtils::SupportsSharedTabGroups() &&
      group->is_shared_tab_group()) {
    // Shared groups must go through the CollaborationService to be removed
    // properly.
    collaboration::CollaborationService* collaboration_service =
        collaboration::CollaborationServiceFactory::GetForProfile(
            browser->GetProfile());
    auto delegate = std::make_unique<CollaborationControllerDelegateDesktop>(
        browser, data_sharing::FlowType::kDelete);
    collaboration_service->StartLeaveOrDeleteFlow(
        std::move(delegate), group->saved_guid(),
        collaboration::CollaborationServiceLeaveOrDeleteEntryPoint::kUnknown);
    return;
  }

  base::OnceCallback<void()> close_callback = base::BindOnce(
      [](BrowserWindowInterface* browser, const base::Uuid& saved_group_guid) {
        TabGroupSyncService* tab_group_service =
            tab_groups::TabGroupSyncServiceFactory::GetForProfile(
                browser->GetProfile());
        if (!tab_group_service) {
          return;
        }

        const std::optional<SavedTabGroup> group =
            tab_group_service->GetGroup(saved_group_guid);
        if (!group.has_value()) {
          return;
        }

        if (tab_groups::SavedTabGroupUtils::SupportsSharedTabGroups() &&
            group->is_shared_tab_group()) {
          // Shared groups must go through the CollaborationService to be
          // removed properly.
          return;
        }

        std::optional<TabGroupId> local_group_id = group->local_group_id();

        if (local_group_id) {
          tab_group_service->RemoveGroup(local_group_id.value());
          SavedTabGroupUtils::RemoveGroupFromTabstrip(nullptr,
                                                      local_group_id.value());
        } else {
          tab_group_service->RemoveGroup(group->saved_guid());
        }
      },
      browser, saved_group_guid);

  DeletionDialogController::DialogMetadata saved_dialog_metadata(
      DeletionDialogController::DialogType::DeleteSingle,
      /*closing_group_count=*/1,
      /*closing_multiple_tabs=*/group->saved_tabs().size() > 1);

  DeletionDialogController::DialogMetadata shared_dialog_metadata(
      DeletionDialogController::DialogType::DeleteSingleShared,
      /*closing_group_count=*/1,
      /*closing_multiple_tabs=*/group->saved_tabs().size() > 1);
  shared_dialog_metadata.title_of_closing_group = group->title();

  const bool is_group_shared = group.value().collaboration_id().has_value();
  tab_groups::DeletionDialogController::From(browser)->MaybeShowDialog(
      is_group_shared ? shared_dialog_metadata : saved_dialog_metadata,
      base::IgnoreArgs<DeletionDialogController::DeletionDialogTiming>(
          std::move(close_callback)));
}

// static
void SavedTabGroupUtils::LeaveSharedGroup(BrowserWindowInterface* browser,
                                          const base::Uuid& saved_group_guid) {
  if (!tab_groups::SavedTabGroupUtils::SupportsSharedTabGroups()) {
    return;
  }

  TabGroupSyncService* tab_group_service =
      tab_groups::TabGroupSyncServiceFactory::GetForProfile(
          browser->GetProfile());
  if (!tab_group_service) {
    return;
  }

  const std::optional<SavedTabGroup> saved_group =
      tab_group_service->GetGroup(saved_group_guid);
  if (!saved_group) {
    return;
  }

  if (!saved_group->collaboration_id()) {
    return;
  }

  collaboration::CollaborationService* collaboration_service =
      collaboration::CollaborationServiceFactory::GetForProfile(
          browser->GetProfile());
  auto delegate = std::make_unique<CollaborationControllerDelegateDesktop>(
      browser, data_sharing::FlowType::kLeave);
  collaboration_service->StartLeaveOrDeleteFlow(
      std::move(delegate), saved_group->saved_guid(),
      collaboration::CollaborationServiceLeaveOrDeleteEntryPoint::kUnknown);
}

// static
void SavedTabGroupUtils::MaybeShowSavedTabGroupDeletionDialog(
    BrowserWindowInterface* browser,
    GroupDeletionReason reason,
    base::span<const TabGroupId> group_ids,
    base::OnceCallback<void(DeletionDialogController::DeletionDialogTiming)>
        callback) {
  tab_groups::TabGroupSyncService* tab_group_service =
      tab_groups::TabGroupSyncServiceFactory::GetForProfile(
          browser->GetProfile());

  CHECK(!group_ids.empty());

  // Confirmation is only needed if SavedTabGroups are being deleted. If the
  // service doesnt exist there are no saved tab groups.
  if (!tab_group_service) {
    std::move(callback).Run(
        DeletionDialogController::DeletionDialogTiming::Synchronous);
    return;
  }

  // If there's no way to show the group deletion dialog, then fallback to
  // running the callback.
  auto* const dialog_controller =
      tab_groups::DeletionDialogController::From(browser);
  if (!dialog_controller || !dialog_controller->CanShowDialog()) {
    std::move(callback).Run(
        DeletionDialogController::DeletionDialogTiming::Synchronous);
    return;
  }

  // Check to see if any of the groups are saved. If so then show the dialog,
  // else, just perform the callback. Also count the number of group and tabs.
  int num_saved_tabs = 0;
  int closing_group_count = 0;
  for (const auto& group : group_ids) {
    const std::optional<SavedTabGroup> saved_group =
        tab_group_service->GetGroup(group);
    if (!saved_group.has_value()) {
      continue;
    }

    num_saved_tabs += saved_group->saved_tabs().size();
    ++closing_group_count;
  }

  if (closing_group_count == 0) {
    std::move(callback).Run(
        DeletionDialogController::DeletionDialogTiming::Synchronous);
    return;
  }

  // TODO(tbergquist): If multiple types of groups are being closed, queue
  // multiple dialogs. For now, just act as if they are all the kind of the
  // first group.
  const auto saved_group_opt = tab_group_service->GetGroup(group_ids[0]);
  const tab_groups::SavedTabGroup& saved_group = saved_group_opt.value();

  DeletionDialogController::DialogType dialog_type =
      reason == GroupDeletionReason::ClosedLastTab
          ? DeletionDialogController::DialogType::CloseTabAndDelete
          : DeletionDialogController::DialogType::RemoveTabAndDelete;
  std::optional<base::OnceCallback<void()>> keep_callback;

  if (tab_groups::SavedTabGroupUtils::SupportsSharedTabGroups() &&
      saved_group.collaboration_id()) {
    if (reason == GroupDeletionReason::ClosedLastTab) {
      tab_group_service->OnLastTabClosed(saved_group);
    }
    collaboration::CollaborationService* collaboration_service =
        collaboration::CollaborationServiceFactory::GetForProfile(
            browser->GetProfile());
    auto delegate = std::make_unique<CollaborationControllerDelegateDesktop>(
        browser, data_sharing::FlowType::kClose);
    collaboration_service->StartLeaveOrDeleteFlow(
        std::move(delegate), saved_group.saved_guid(),
        collaboration::CollaborationServiceLeaveOrDeleteEntryPoint::kUnknown);
    return;
  }

  DeletionDialogController::DialogMetadata dialog_metadata(
      dialog_type, closing_group_count,
      /*closing_multiple_tabs=*/num_saved_tabs > 1);
  dialog_controller->MaybeShowDialog(dialog_metadata, std::move(callback),
                                     std::move(keep_callback));
}

// static
void SavedTabGroupUtils::OpenUrlInNewUngroupedTab(
    BrowserWindowInterface* browser,
    const GURL& url) {
  NavigateParams params(browser, url, ui::PAGE_TRANSITION_AUTO_BOOKMARK);
  params.disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
  params.started_from_context_menu = true;
  Navigate(&params);
}

// static
void SavedTabGroupUtils::OpenOrMoveGroupToNewWindow(
    BrowserWindowInterface* browser,
    const EitherGroupID& group_id,
    TabGroupSyncService* tab_group_service) {
  if (std::holds_alternative<base::Uuid>(group_id) && !tab_group_service) {
    if (!browser) {
      return;
    }
    tab_group_service =
        TabGroupSyncServiceFactory::GetForProfile(browser->GetProfile());
    if (!tab_group_service) {
      return;
    }
  }

  const bool was_closed =
      !ResolveOpenLocalTabGroup(group_id, tab_group_service).has_value();
  std::optional<ResolvedLocalTabGroup> resolved = ResolveOrOpenLocalTabGroup(
      group_id, browser, tab_group_service, /*focus_on_open=*/false,
      /*notify_revisit=*/!was_closed);
  if (!resolved) {
    return;
  }

  base::RecordAction(
      base::UserMetricsAction("TabGroups_SavedTabGroups_MoveGroupToNewWindow"));
  // Move the open group to a new browser window.
  resolved->browser->GetTabStripModel()->delegate()->MoveGroupToNewWindow(
      resolved->local_group_id);
  if (was_closed) {
    if (BrowserWindowInterface* const target_browser =
            GetBrowserWithTabGroupId(resolved->local_group_id)) {
      PickUpCujController::NotifyRevisit(
          PickUpCujController::EntryPoint::kSavedTabGroup,
          target_browser->GetTabStripModel()->GetActiveWebContents());
    }
  }
}

// static
void SavedTabGroupUtils::ToggleGroupPinState(
    BrowserWindowInterface* browser,
    const base::Uuid& saved_group_guid) {
  tab_groups::TabGroupSyncService* tab_group_service =
      tab_groups::TabGroupSyncServiceFactory::GetForProfile(
          browser->GetProfile());
  std::optional<SavedTabGroup> group =
      tab_group_service->GetGroup(saved_group_guid);
  CHECK(group.has_value());
  tab_group_service->UpdateGroupPosition(saved_group_guid, !group->is_pinned(),
                                         std::nullopt);
}

// static
std::optional<tab_groups::LocalTabGroupID>
SavedTabGroupUtils::OpenSavedTabGroup(BrowserWindowInterface* browser,
                                      const base::Uuid& saved_group_guid,
                                      OpeningSource opening_source,
                                      TabGroupSyncService* tab_group_service,
                                      bool focus_on_open) {
  return OpenSavedTabGroupImpl(browser, saved_group_guid, opening_source,
                               tab_group_service, focus_on_open,
                               /*notify_revisit=*/true);
}

// static
SavedTabGroupTab SavedTabGroupUtils::CreateSavedTabGroupTabFromWebContents(
    content::WebContents* contents,
    base::Uuid saved_tab_group_id) {
  SavedTabGroupTab tab(
      contents->GetVisibleURL().is_empty() ? chrome::ChromeUINewTabURLAsGURL()
                                           : contents->GetVisibleURL(),
      contents->GetTitle(), saved_tab_group_id, /*position=*/std::nullopt);
  return tab;
}

// static
content::NavigationHandle* SavedTabGroupUtils::OpenTabInBrowser(
    const GURL& url,
    BrowserWindowInterface* browser,
    Profile* profile,
    ui::mojom::WindowOpenDisposition disposition,
    std::optional<int> tabstrip_index,
    std::optional<tab_groups::TabGroupId> local_group_id) {
  NavigateParams params(profile, url, ui::PAGE_TRANSITION_AUTO_BOOKMARK);
  params.disposition = disposition;
  params.browser = browser;
  params.tabstrip_index = tabstrip_index.value_or(params.tabstrip_index);
  params.group = local_group_id;
  params.navigation_initiated_from_sync = true;
  params.window_action = NavigateParams::WindowAction::kNoAction;
  base::WeakPtr<content::NavigationHandle> handle = Navigate(&params);
  return handle.get();
}

// static
BrowserWindowInterface* SavedTabGroupUtils::GetBrowserWithTabGroupId(
    tab_groups::TabGroupId group_id) {
  BrowserWindowInterface* result = nullptr;
  ForEachCurrentBrowserWindowInterfaceOrderedByActivation(
      [group_id, &result](BrowserWindowInterface* browser) {
        const TabStripModel* const tab_strip_model =
            browser->GetTabStripModel();
        if (tab_strip_model && tab_strip_model->SupportsTabGroups() &&
            tab_strip_model->group_model()->ContainsTabGroup(group_id)) {
          result = browser;
        }
        return !result;
      });
  return result;
}

// static
TabGroup* SavedTabGroupUtils::GetTabGroupWithId(
    tab_groups::TabGroupId group_id) {
  BrowserWindowInterface* browser = GetBrowserWithTabGroupId(group_id);
  if (!browser) {
    return nullptr;
  }

  TabGroupModel* tab_group_model = browser->GetTabStripModel()->group_model();
  CHECK(tab_group_model);

  return tab_group_model->GetTabGroup(group_id);
}

// static
std::vector<tabs::TabInterface*> SavedTabGroupUtils::GetTabsInGroup(
    tab_groups::TabGroupId group_id) {
  BrowserWindowInterface* browser = GetBrowserWithTabGroupId(group_id);
  if (!browser) {
    return {};
  }

  const gfx::Range local_tab_group_indices =
      SavedTabGroupUtils::GetTabGroupWithId(group_id)->ListTabs();
  std::vector<tabs::TabInterface*> local_tabs;
  for (tabs::TabInterface* tab : browser->GetTabStripModel()->GetTabsAtIndices(
           local_tab_group_indices.ToIntVector())) {
    local_tabs.push_back(tab);
  }
  return local_tabs;
}

// static
SavedTabGroup SavedTabGroupUtils::CreateSavedTabGroupFromLocalId(
    const tab_groups::LocalTabGroupID& local_id) {
  BrowserWindowInterface* browser = GetBrowserWithTabGroupId(local_id);
  CHECK(browser);

  const TabGroup* local_group =
      browser->GetTabStripModel()->group_model()->GetTabGroup(local_id);
  tab_groups::SavedTabGroup saved_tab_group(
      local_group->visual_data()->title(), local_group->visual_data()->color(),
      {}, std::nullopt, std::nullopt, local_id);
  saved_tab_group.SetPinned(
      tab_groups::SavedTabGroupUtils::ShouldAutoPinNewTabGroups(
          browser->GetProfile()));

  const std::vector<tabs::TabInterface*>& tabs =
      tab_groups::SavedTabGroupUtils::GetTabsInGroup(local_id);
  for (tabs::TabInterface* tab : tabs) {
    tab_groups::SavedTabGroupTab saved_tab_group_tab =
        tab_groups::SavedTabGroupUtils::CreateSavedTabGroupTabFromWebContents(
            tab->GetContents(), saved_tab_group.saved_guid());
    saved_tab_group.AddTabLocally(std::move(saved_tab_group_tab));
  }

  return saved_tab_group;
}

// static
void SavedTabGroupUtils::FocusFirstTabOrWindowInOpenGroup(
    tab_groups::TabGroupId local_group_id) {
  BrowserWindowInterface* browser_for_activation =
      SavedTabGroupUtils::GetBrowserWithTabGroupId(local_group_id);

  // Only activate the tab group's first tab, if it exists in any browser's
  // tabstrip model and it is not in the active tab in the tab group.
  CHECK(browser_for_activation);
  TabGroup* tab_group =
      browser_for_activation->GetTabStripModel()->group_model()->GetTabGroup(
          local_group_id);

  gfx::Range tab_group_index_range = tab_group->ListTabs();
  CHECK(!tab_group_index_range.is_empty());

  int active_index = browser_for_activation->GetTabStripModel()->active_index();
  CHECK_GE(active_index, 0);

  if (active_index >= static_cast<int>(tab_group_index_range.GetMin()) &&
      active_index < static_cast<int>(tab_group_index_range.GetMax())) {
    browser_for_activation->GetWindow()->Activate();
    return;
  }

  if (auto* delegate = tab_group->GetFirstTab()->GetContents()->GetDelegate()) {
    delegate->ActivateContents(tab_group->GetFirstTab()->GetContents());
  }

  base::RecordAction(
      base::UserMetricsAction("TabGroups_SavedTabGroups_Focused"));
}

// static
ui::TrackedElement* SavedTabGroupUtils::GetAnchorElementForTabGroupsV2IPH(
    const ui::ElementTracker::ElementList& elements) {
  // If there's no AppMenu with an element ID, we cant find a
  // browser to show the IPH on.
  if (elements.empty()) {
    return nullptr;
  }

  // Get the context from the first element. This is the browser
  // that the IPH will be displayed in.
  ui::ElementContext context = elements[0]->context();

  // Get the OverflowButton from the bookmarks bar. If it exists
  // use it as the anchor.
  ui::TrackedElement* overflow_button_element =
      ui::ElementTracker::GetElementTracker()->GetFirstMatchingElement(
          kSavedTabGroupOverflowButtonElementId, context);
  if (overflow_button_element) {
    return overflow_button_element;
  }

  // Fallback to the AppMenuButton.
  return elements[0];
}

// static
user_education::HelpBubbleArrow SavedTabGroupUtils::GetArrowForTabGroupsV2IPH(
    const ui::TrackedElement* el) {
  // Because the overflow button is often on the left side of the browser
  // window, switch the arrow to the top left to avoid bubble placement that
  // would otherwise leave the browser's bounds.
  return el->identifier() == kSavedTabGroupOverflowButtonElementId
             ? user_education::HelpBubbleArrow::kTopLeft
             : user_education::HelpBubbleArrow::kTopRight;
}

// static
bool SavedTabGroupUtils::ShouldAutoPinNewTabGroups(Profile* profile) {
  return profile->GetPrefs()->GetBoolean(
      tab_groups::prefs::kAutoPinNewTabGroups);
}

// static
bool SavedTabGroupUtils::AreSavedTabGroupsSyncedForProfile(Profile* profile) {
  const syncer::SyncService* const sync_service =
      SyncServiceFactory::GetForProfile(profile);

  return sync_service &&
         sync_service->GetUserSettings()->GetSelectedTypes().Has(
             syncer::UserSelectableType::kSavedTabGroups);
}

// static
bool SavedTabGroupUtils::SupportsSharedTabGroups() {
  return data_sharing::features::IsDataSharingFunctionalityEnabled();
}

// static
bool SavedTabGroupUtils::IsOwnerOfSharedTabGroup(Profile* profile,
                                                 const base::Uuid& sync_id) {
  TabGroupSyncService* tab_group_service =
      tab_groups::TabGroupSyncServiceFactory::GetForProfile(profile);
  if (!tab_group_service) {
    return true;
  }

  const std::optional<SavedTabGroup> saved_group =
      tab_group_service->GetGroup(sync_id);
  if (!saved_group) {
    return true;
  }

  std::optional<syncer::CollaborationId> collaboration_id =
      saved_group->collaboration_id();
  if (!collaboration_id) {
    return true;
  }

  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(profile);
  CHECK(identity_manager);
  CoreAccountInfo account =
      identity_manager->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin);
  if (account.IsEmpty()) {
    return true;
  }

  collaboration::CollaborationService* collaboration_service =
      collaboration::CollaborationServiceFactory::GetForProfile(profile);
  if (!collaboration_service) {
    return true;
  }

  data_sharing::MemberRole member_role =
      collaboration_service->GetCurrentUserRoleForGroup(
          data_sharing::GroupId(collaboration_id.value().value()));

  return data_sharing::MemberRole::kOwner == member_role;
}

// static
std::vector<data_sharing::GroupMember>
SavedTabGroupUtils::GetMembersOfSharedTabGroup(
    Profile* profile,
    const syncer::CollaborationId& collaboration_id) {
  collaboration::CollaborationService* collaboration_service =
      collaboration::CollaborationServiceFactory::GetForProfile(profile);
  if (!collaboration_service) {
    return {};
  }

  const std::optional<data_sharing::GroupData> group_data =
      collaboration_service->GetGroupData(
          data_sharing::GroupId(collaboration_id.value()));

  if (!group_data.has_value()) {
    return {};
  }

  return group_data->members;
}

// static
std::optional<data_sharing::GroupId> SavedTabGroupUtils::GetDataSharingGroupId(
    Profile* profile,
    LocalTabGroupID group_id) {
  auto* tab_group_sync_service =
      tab_groups::TabGroupSyncServiceFactory::GetForProfile(profile);
  CHECK(tab_group_sync_service);

  std::optional<SavedTabGroup> saved_tab_group =
      tab_group_sync_service->GetGroup(group_id);
  if (!saved_tab_group) {
    return std::nullopt;
  }

  std::optional<syncer::CollaborationId> collaboration_id =
      saved_tab_group->collaboration_id();
  if (!collaboration_id.has_value()) {
    return std::nullopt;
  }

  return data_sharing::GroupId(collaboration_id.value().value());
}

// static
std::vector<collaboration::messaging::ActivityLogItem>
SavedTabGroupUtils::GetRecentActivity(Profile* profile,
                                      LocalTabGroupID group_id,
                                      std::optional<LocalTabID> tab_id) {
  auto* messaging_service =
      collaboration::messaging::MessagingBackendServiceFactory::GetForProfile(
          profile);
  CHECK(messaging_service);

  std::optional<data_sharing::GroupId> collaboration_group_id =
      SavedTabGroupUtils::GetDataSharingGroupId(profile, group_id);
  if (!collaboration_group_id.has_value()) {
    return {};
  }

  collaboration::messaging::ActivityLogQueryParams activity_log_params;
  activity_log_params.result_length =
      tab_id.has_value() ? 1 : RecentActivityBubbleDialogView::kMaxNumberRows;
  activity_log_params.collaboration_id = collaboration_group_id.value();
  activity_log_params.local_tab_id = tab_id;

  return messaging_service->GetActivityLog(activity_log_params);
}

// static
tabs::TabInterface* SavedTabGroupUtils::GetGroupedTab(LocalTabGroupID group_id,
                                                      LocalTabID tab_id) {
  BrowserWindowInterface* const browser =
      SavedTabGroupUtils::GetBrowserWithTabGroupId(group_id);
  if (!browser) {
    return nullptr;
  }

  TabStripModel* tab_strip_model = browser->GetTabStripModel();
  const gfx::Range tab_indices =
      tab_strip_model->group_model()->GetTabGroup(group_id)->ListTabs();
  for (tabs::TabInterface* tab : browser->GetTabStripModel()->GetTabsAtIndices(
           tab_indices.ToIntVector())) {
    if (tab->GetHandle().raw_value() == tab_id) {
      return tab;
    }
  }

  return nullptr;
}

void SavedTabGroupUtils::PerformTabGroupMenuAction(
    const TabGroupMenuAction& action,
    const TabGroupMenuContext& context,
    BrowserWindowInterface* browser,
    TabGroupSyncService* tab_group_service) {
  auto type = action.type;
  if (type != TabGroupMenuAction::Type::DEFAULT) {
    saved_tab_groups::metrics::RecordTabGroupContextMenuAction(
        GetSavedTabGroupSubmenuOpenedMetric(context), type);
  }

  if (type == TabGroupMenuAction::Type::OPEN_URL) {
    SavedTabGroupUtils::OpenUrlInNewUngroupedTab(
        browser, std::get<GURL>(action.element));
    return;
  }
  if (type == TabGroupMenuAction::Type::DEFAULT) {
    return;
  }

  const EitherGroupID& group_id = std::get<EitherGroupID>(action.element);
  switch (type) {
    case TabGroupMenuAction::Type::OPEN_IN_BROWSER: {
      CHECK(tab_group_service);
      const auto& uuid = std::get<base::Uuid>(group_id);
      base::RecordAction(base::UserMetricsAction(
          "TabGroups_SavedTabGroups_TabGroupSubmenu_Opened"));

      if (context == TabGroupMenuContext::APP_MENU) {
        base::RecordAction(base::UserMetricsAction(
            "TabGroups_SavedTabGroups_OpenedFromTabGroupsAppMenu"));
      }

      RecordSavedTabGroupSubmenuMetric(context);

      bool will_open_shared_group = false;
      if (std::optional<tab_groups::SavedTabGroup> saved_group =
              tab_group_service->GetGroup(uuid)) {
        will_open_shared_group = !saved_group->local_group_id().has_value() &&
                                 saved_group->is_shared_tab_group();
      }

      OpenSavedTabGroup(browser, uuid, OpeningSource::kOpenedFromRevisitUi);

      if (will_open_shared_group) {
        RecordOpenSharedGroupMetrics(context);
      }
      break;
    }
    case TabGroupMenuAction::Type::CLOSE_GROUP: {
      std::optional<ResolvedLocalTabGroup> resolved =
          ResolveOpenLocalTabGroup(group_id, tab_group_service);
      if (!resolved) {
        break;
      }
      if (const auto* uuid = std::get_if<base::Uuid>(&group_id)) {
        std::optional<tab_groups::SavedTabGroup> saved_group =
            tab_group_service->GetGroup(*uuid);
        if (saved_group && saved_group->is_shared_tab_group()) {
          saved_tab_groups::metrics::RecordSharedTabGroupRecallType(
              saved_tab_groups::metrics::SharedTabGroupRecallTypeDesktop::
                  kClosed);
        }
      }

      base::RecordAction(base::UserMetricsAction(
          "TabGroups_SavedTabGroups_TabGroupSubmenu_Closed"));
      SavedTabGroupUtils::RemoveGroupFromTabstrip(resolved->browser,
                                                  resolved->local_group_id);
      break;
    }
    case TabGroupMenuAction::Type::OPEN_OR_MOVE_TO_NEW_WINDOW: {
      SavedTabGroupUtils::OpenOrMoveGroupToNewWindow(browser, group_id,
                                                     tab_group_service);
      break;
    }
    case TabGroupMenuAction::Type::FOCUS_OR_UNFOCUS_GROUP: {
      std::optional<ResolvedLocalTabGroup> resolved =
          ResolveOrOpenLocalTabGroup(group_id, browser, tab_group_service,
                                     /*focus_on_open=*/true);
      if (!resolved) {
        break;
      }

      TabStripModel* const tab_strip_model =
          resolved->browser->GetTabStripModel();
      if (tab_strip_model->GetFocusedGroup() == resolved->local_group_id) {
        RecordFocusToggleUserAction(context, /*is_unfocus=*/true);
        tab_strip_model->ExitFocusMode(GetTabGroupFocusExitReason(context));
      } else {
        RecordFocusToggleUserAction(context, /*is_unfocus=*/false);
        tab_strip_model->EnterFocusMode(resolved->local_group_id,
                                        GetTabGroupFocusEntryPoint(context));
      }
      break;
    }
    case TabGroupMenuAction::Type::PIN_OR_UNPIN_GROUP: {
      CHECK(tab_group_service);
      const auto& uuid = std::get<base::Uuid>(group_id);
      if (std::optional<tab_groups::SavedTabGroup> group =
              tab_group_service->GetGroup(uuid)) {
        if (group->is_pinned()) {
          base::RecordAction(
              base::UserMetricsAction("TabGroups_SavedTabGroups_Unpinned"));
        } else {
          base::RecordAction(
              base::UserMetricsAction("TabGroups_SavedTabGroups_Pinned"));
        }
      }

      SavedTabGroupUtils::ToggleGroupPinState(browser, uuid);
      break;
    }
    case TabGroupMenuAction::Type::DELETE_GROUP:
      SavedTabGroupUtils::DeleteSavedGroup(browser,
                                           std::get<base::Uuid>(group_id));
      break;
    case TabGroupMenuAction::Type::LEAVE_GROUP:
      SavedTabGroupUtils::LeaveSharedGroup(browser,
                                           std::get<base::Uuid>(group_id));
      break;
    case TabGroupMenuAction::Type::COPY_LINKS: {
      CHECK(tab_group_service);
      std::optional<tab_groups::SavedTabGroup> saved_group =
          tab_group_service->GetGroup(std::get<base::Uuid>(group_id));
      if (!saved_group.has_value()) {
        break;
      }
      std::vector<ui::ClipboardUrlInfo> url_infos;
      url_infos.reserve(saved_group->saved_tabs().size());
      for (const SavedTabGroupTab& tab : saved_group->saved_tabs()) {
        url_infos.push_back({.url = tab.url(), .title = tab.title()});
      }
      const size_t count = tabs::CopyLinks(browser, url_infos);
      if (count > 0) {
        base::UmaHistogramCounts100("TabGroups.CopyLinks.Count", count);
      }
      break;
    }
    case TabGroupMenuAction::Type::OPEN_URL:
    case TabGroupMenuAction::Type::DEFAULT:
      break;
  }
}

void SavedTabGroupUtils::RecordOpenSharedGroupMetrics(
    const TabGroupMenuContext& context) {
  saved_tab_groups::metrics::RecordSharedTabGroupRecallType(
      GetSharedTabGroupRecallTypeMetric(context));
}

void SavedTabGroupUtils::RecordSavedTabGroupSubmenuMetric(
    const TabGroupMenuContext& context) {
  saved_tab_groups::metrics::RecordSavedTabGroupOpenedSubmenu(
      GetSavedTabGroupSubmenuOpenedMetric(context));
}

}  // namespace tab_groups
