// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/organizer_panel/tab_groups_organizer_page_handler.h"

#include <algorithm>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/metrics/user_metrics.h"
#include "base/metrics/user_metrics_action.h"
#include "base/strings/utf_string_conversions.h"
#include "base/time/time.h"
#include "base/uuid.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/tab_group_sync/tab_group_sync_service_factory.h"
#include "chrome/browser/ui/browser_command_controller.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/organizer/organizer_panel_controller.h"
#include "chrome/browser/ui/tabs/saved_tab_groups/saved_tab_group_metrics.h"
#include "chrome/browser/ui/tabs/saved_tab_groups/saved_tab_group_utils.h"
#include "chrome/browser/ui/tabs/saved_tab_groups/tab_group_menu_utils.h"
#include "chrome/browser/ui/tabs/tab_group_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/views/bookmarks/saved_tab_groups/saved_tab_group_tabs_menu_model.h"
#include "chrome/browser/ui/webui/organizer_panel/organizer_panel_handler_utils.h"
#include "chrome/browser/ui/webui/webui_embedding_context.h"
#include "components/saved_tab_groups/public/saved_tab_group.h"
#include "components/saved_tab_groups/public/tab_group_sync_service.h"
#include "components/saved_tab_groups/public/types.h"
#include "components/saved_tab_groups/public/utils.h"
#include "components/tab_groups/tab_group_id.h"
#include "components/tabs/public/tab_group.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "ui/base/mojom/menu_source_type.mojom.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/range/range.h"
#include "ui/views/controls/menu/menu_runner.h"
#include "ui/views/widget/widget.h"

namespace {

base::Time GetLastUsedTime(TabStripModel* tab_strip_model,
                           const TabGroup* tab_group) {
  base::Time last_used_time;
  const gfx::Range tab_range = tab_group->ListTabs();
  for (tabs::TabInterface* tab :
       tab_strip_model->GetTabsAtIndices(tab_range.ToIntVector())) {
    if (tab && tab->GetContents()) {
      last_used_time =
          std::max(last_used_time, tab->GetContents()->GetLastActiveTime());
    }
  }
  return last_used_time;
}

base::Time GetLastUsedTime(const tab_groups::TabGroupId& group_id) {
  BrowserWindowInterface* browser =
      tab_groups::SavedTabGroupUtils::GetBrowserWithTabGroupId(group_id);
  if (!browser || !browser->GetTabStripModel()) {
    return base::Time();
  }
  TabStripModel* tab_strip_model = browser->GetTabStripModel();
  if (!tab_strip_model->SupportsTabGroups() ||
      !tab_strip_model->group_model()->ContainsTabGroup(group_id)) {
    return base::Time();
  }
  return GetLastUsedTime(tab_strip_model,
                         tab_strip_model->group_model()->GetTabGroup(group_id));
}

base::Time GetLastUsedTime(const TabGroup* tab_group) {
  return GetLastUsedTime(tab_group->id());
}

base::Time GetLastUsedTime(const tab_groups::SavedTabGroup& group) {
  base::Time last_used_time = group.last_user_interaction_time();

  for (const tab_groups::SavedTabGroupTab& tab : group.saved_tabs()) {
    last_used_time = std::max({
        last_used_time,
        tab.update_time(),
        tab.navigation_time(),
    });
  }

  if (group.local_group_id().has_value()) {
    last_used_time =
        std::max(last_used_time, GetLastUsedTime(*group.local_group_id()));
  }

  return last_used_time.is_null() ? group.creation_time() : last_used_time;
}

organizer_panel::mojom::TabGroupPtr CreateMojoTabGroup(
    const tab_groups::SavedTabGroup& group) {
  auto tab_group = organizer_panel::mojom::TabGroup::New();
  tab_group->id = group.saved_guid().AsLowercaseString();
  tab_group->title =
      base::UTF16ToUTF8(tab_groups::TabGroupMenuUtils::GetMenuTextForGroup(
          group.title(), group.saved_tabs().size()));
  tab_group->color = group.color();
  tab_group->is_open = group.local_group_id().has_value();
  tab_group->last_active_time = GetLastUsedTime(group);
  tab_group->last_active_elapsed_text =
      organizer_panel::GetLastActiveElapsedText(tab_group->last_active_time);
  return tab_group;
}

organizer_panel::mojom::TabGroupPtr CreateMojoTabGroup(const TabGroup* group) {
  auto tab_group = organizer_panel::mojom::TabGroup::New();
  tab_group->id = tab_groups::LocalTabGroupIDToString(group->id());
  tab_group->title =
      base::UTF16ToUTF8(tab_groups::TabGroupMenuUtils::GetMenuTextForGroup(
          group->visual_data()->title(), group->tab_count()));
  tab_group->color = group->visual_data()->color();
  tab_group->is_open = true;
  tab_group->last_active_time = GetLastUsedTime(group);
  tab_group->last_active_elapsed_text =
      organizer_panel::GetLastActiveElapsedText(tab_group->last_active_time);
  return tab_group;
}

}  // namespace

TabGroupsOrganizerPageHandler::TabGroupsOrganizerPageHandler(
    mojo::PendingReceiver<organizer_panel::mojom::TabGroupsOrganizerPageHandler>
        receiver,
    mojo::PendingRemote<organizer_panel::mojom::TabGroupsOrganizerPage> page,
    content::WebContents* web_contents)
    : receiver_(this, std::move(receiver)),
      page_(std::move(page)),
      web_contents_(web_contents),
      profile_(Profile::FromBrowserContext(web_contents->GetBrowserContext())),
      tab_group_sync_service_(
          tab_groups::TabGroupSyncServiceFactory::GetForProfile(profile_)) {
  if (tab_group_sync_service_) {
    tab_group_sync_service_observation_.Observe(tab_group_sync_service_);
  }
  if (ProfileBrowserCollection* browser_collection =
          ProfileBrowserCollection::GetForProfile(profile_)) {
    browser_collection_observation_.Observe(browser_collection);
    browser_collection->ForEach([this](BrowserWindowInterface* browser) {
      OnBrowserCreated(browser);
      return true;
    });
  }
}

TabGroupsOrganizerPageHandler::~TabGroupsOrganizerPageHandler() {
  TabStripModelObserver::StopObservingAll(this);
  OnContextMenuClosed();
}

void TabGroupsOrganizerPageHandler::GetTabGroups(
    GetTabGroupsCallback callback) {
  std::vector<organizer_panel::mojom::TabGroupPtr> tab_groups;

  if (tab_group_sync_service_) {
    std::vector<tab_groups::SavedTabGroup> groups =
        tab_group_sync_service_->GetAllGroups();
    for (const tab_groups::SavedTabGroup& group : groups) {
      if (group.saved_tabs().empty()) {
        continue;
      }
      tab_groups.push_back(CreateMojoTabGroup(group));
    }
  }

  if (ProfileBrowserCollection* browser_collection =
          ProfileBrowserCollection::GetForProfile(profile_)) {
    browser_collection->ForEach(
        [this, &tab_groups](BrowserWindowInterface* browser) {
          TabStripModel* tab_strip_model = browser->GetTabStripModel();
          if (tab_strip_model && tab_strip_model->SupportsTabGroups()) {
            for (const tab_groups::TabGroupId& group_id :
                 tab_strip_model->group_model()->ListTabGroups()) {
              if (const TabGroup* tab_group = GetUnsavedTabGroup(group_id)) {
                tab_groups.push_back(CreateMojoTabGroup(tab_group));
              }
            }
          }
          return true;
        });
  }

  std::ranges::sort(tab_groups, std::ranges::greater(),
                    &organizer_panel::mojom::TabGroup::last_active_time);

  std::move(callback).Run(std::move(tab_groups));
}

void TabGroupsOrganizerPageHandler::OpenTabGroup(
    const std::string& id,
    OpenTabGroupCallback callback) {
  base::ScopedClosureRunner callback_runner(std::move(callback));
  BrowserWindowInterface* browser =
      webui::GetBrowserWindowInterface(web_contents_);
  if (!browser || browser->GetType() != BrowserWindowInterface::TYPE_NORMAL) {
    return;
  }

  const base::Uuid uuid = base::Uuid::ParseLowercase(id);
  if (tab_group_sync_service_ && uuid.is_valid()) {
    const std::optional<tab_groups::SavedTabGroup> group =
        tab_group_sync_service_->GetGroup(uuid);
    if (group && !group->saved_tabs().empty()) {
      if (auto* organizer_controller =
              OrganizerPanelController::From(browser)) {
        organizer_controller->SetCloseAction(
            OrganizerPanelCloseAction::kOpenTabGroup);
      }
      tab_groups::SavedTabGroupUtils::OpenSavedTabGroup(
          browser, group->saved_guid(),
          tab_groups::OpeningSource::kOpenedFromRevisitUi,
          tab_group_sync_service_);
      return;
    }
  }

  std::optional<tab_groups::LocalTabGroupID> group_id =
      tab_groups::LocalTabGroupIDFromString(id);
  if (group_id && GetUnsavedTabGroup(*group_id)) {
    if (auto* organizer_controller = OrganizerPanelController::From(browser)) {
      organizer_controller->SetCloseAction(
          OrganizerPanelCloseAction::kOpenTabGroup);
    }
    tab_groups::SavedTabGroupUtils::FocusFirstTabOrWindowInOpenGroup(*group_id);
  }
}

void TabGroupsOrganizerPageHandler::ShowContextMenu(
    const std::string& group_id,
    const gfx::Rect& anchor_rect,
    ShowContextMenuCallback callback) {
  auto weak_this = weak_ptr_factory_.GetWeakPtr();
  // If the menu was already open, close it.
  OnContextMenuClosed();
  if (!weak_this) {
    return;
  }

  on_menu_closed_callback_ = std::move(callback);

  std::optional<
      std::variant<tab_groups::SavedTabGroup, tab_groups::LocalTabGroupID>>
      menu_group;
  const base::Uuid uuid = base::Uuid::ParseLowercase(group_id);
  if (tab_group_sync_service_ && uuid.is_valid()) {
    if (std::optional<tab_groups::SavedTabGroup> saved_group =
            tab_group_sync_service_->GetGroup(uuid)) {
      menu_group.emplace(std::move(*saved_group));
    }
  }
  if (!menu_group.has_value()) {
    if (std::optional<tab_groups::LocalTabGroupID> local_group_id =
            tab_groups::LocalTabGroupIDFromString(group_id);
        local_group_id && GetUnsavedTabGroup(*local_group_id)) {
      menu_group.emplace(*local_group_id);
    }
  }
  if (!menu_group.has_value()) {
    OnContextMenuClosed();
    return;
  }

  BrowserWindowInterface* browser =
      webui::GetBrowserWindowInterface(web_contents_);
  if (!browser || browser->GetType() != BrowserWindowInterface::TYPE_NORMAL) {
    OnContextMenuClosed();
    return;
  }

  OrganizerPanelController* organizer_controller =
      OrganizerPanelController::From(browser);
  if (organizer_controller &&
      web_contents_ == organizer_controller->web_contents() &&
      !organizer_controller->IsOrganizerPanelVisible()) {
    OnContextMenuClosed();
    return;
  }

  views::Widget* widget = views::Widget::GetTopLevelWidgetForNativeView(
      web_contents_->GetNativeView());
  if (!widget) {
    OnContextMenuClosed();
    return;
  }

  const gfx::Rect container_bounds = web_contents_->GetContainerBounds();
  if (!gfx::Rect(container_bounds.size()).Contains(anchor_rect)) {
    OnContextMenuClosed();
    return;
  }

  latest_command_id_ = 0;
  menu_model_ = std::make_unique<tab_groups::STGTabsMenuModel>(
      browser, tab_groups::TabGroupMenuContext::ORGANIZER_PANEL);
  menu_model_->Build(
      std::move(*menu_group),
      base::BindRepeating(
          &TabGroupsOrganizerPageHandler::GetAndIncrementLatestCommandId,
          base::Unretained(this)),
      base::BindRepeating(
          &TabGroupsOrganizerPageHandler::OnContextMenuCommandExecuted,
          weak_ptr_factory_.GetWeakPtr()));

  gfx::Rect screen_rect = anchor_rect + container_bounds.OffsetFromOrigin();

  context_menu_runner_ = std::make_unique<views::MenuRunner>(
      menu_model_.get(),
      views::MenuRunner::CONTEXT_MENU | views::MenuRunner::IS_NESTED,
      base::BindRepeating(&TabGroupsOrganizerPageHandler::OnContextMenuClosed,
                          weak_ptr_factory_.GetWeakPtr()));
  tab_groups::saved_tab_groups::metrics::RecordTabGroupContextMenuAccessed(
      tab_groups::saved_tab_groups::metrics::SavedTabGroupOpenedSubmenuDesktop::
          kOrganizerPanel);
  if (organizer_controller) {
    organizer_controller->SetCloseAction(
        OrganizerPanelCloseAction::kOpenTabGroupMenu);
    organizer_panel_subscription_ =
        organizer_controller->RegisterOnStateChanged(base::BindRepeating(
            &TabGroupsOrganizerPageHandler::OnOrganizerPanelStateChanged,
            base::Unretained(this)));
  }
  context_menu_runner_->RunMenuAt(widget, nullptr, screen_rect,
                                  views::MenuAnchorPosition::kTopLeft,
                                  ui::mojom::MenuSourceType::kNone);
  if (weak_this && on_menu_closed_callback_ &&
      (!context_menu_runner_ || !context_menu_runner_->IsRunning())) {
    OnContextMenuClosed();
  }
}

void TabGroupsOrganizerPageHandler::CreateNewTabGroup() {
  BrowserWindowInterface* browser =
      webui::GetBrowserWindowInterface(web_contents_);
  if (!browser || browser->GetType() != BrowserWindowInterface::TYPE_NORMAL) {
    return;
  }

  base::RecordAction(
      base::UserMetricsAction("TabGroups_SavedTabGroups_"
                              "CreateNewGroupTriggeredFromOrganizerPanel"));
  if (auto* organizer_controller = OrganizerPanelController::From(browser)) {
    organizer_controller->SetCloseAction(
        OrganizerPanelCloseAction::kCreateTabGroup);
    organizer_controller->SetOrganizerVisible(false);
  }
  chrome::BrowserCommandController::From(browser)->ExecuteCommand(
      IDC_CREATE_NEW_TAB_GROUP);
}

bool TabGroupsOrganizerPageHandler::IsContextMenuRunningForTesting() const {
  return context_menu_runner_ && context_menu_runner_->IsRunning();
}

void TabGroupsOrganizerPageHandler::OnTabGroupAdded(
    const tab_groups::SavedTabGroup& group,
    tab_groups::TriggerSource source) {
  if (group.saved_tabs().empty()) {
    return;
  }
  if (group.local_group_id().has_value()) {
    page_->TabGroupRemoved(
        tab_groups::LocalTabGroupIDToString(*group.local_group_id()));
  }
  page_->TabGroupAdded(CreateMojoTabGroup(group));
}

void TabGroupsOrganizerPageHandler::OnTabGroupUpdated(
    const tab_groups::SavedTabGroup& group,
    tab_groups::TriggerSource source) {
  page_->TabGroupUpdated(CreateMojoTabGroup(group));
}

void TabGroupsOrganizerPageHandler::OnTabGroupRemoved(
    const base::Uuid& sync_id,
    tab_groups::TriggerSource source) {
  page_->TabGroupRemoved(sync_id.AsLowercaseString());
}

void TabGroupsOrganizerPageHandler::OnTabGroupLocalIdChanged(
    const base::Uuid& sync_id,
    const std::optional<tab_groups::LocalTabGroupID>& local_id) {
  if (!tab_group_sync_service_) {
    return;
  }
  std::optional<tab_groups::SavedTabGroup> group =
      tab_group_sync_service_->GetGroup(sync_id);
  if (!group) {
    return;
  }
  if (local_id.has_value()) {
    page_->TabGroupRemoved(tab_groups::LocalTabGroupIDToString(*local_id));
  }
  page_->TabGroupUpdated(CreateMojoTabGroup(*group));
}

void TabGroupsOrganizerPageHandler::OnWillBeDestroyed() {
  tab_group_sync_service_observation_.Reset();
  tab_group_sync_service_ = nullptr;
}

void TabGroupsOrganizerPageHandler::OnBrowserCreated(
    BrowserWindowInterface* browser) {
  if (TabStripModel* tab_strip_model = browser->GetTabStripModel()) {
    tab_strip_model->AddObserver(this);
  }
}

void TabGroupsOrganizerPageHandler::OnBrowserClosed(
    BrowserWindowInterface* browser) {
  if (TabStripModel* tab_strip_model = browser->GetTabStripModel()) {
    tab_strip_model->RemoveObserver(this);
  }
}

void TabGroupsOrganizerPageHandler::OnTabGroupAdded(
    const tab_groups::TabGroupId& group_id) {
  if (const TabGroup* tab_group = GetUnsavedTabGroup(group_id)) {
    page_->TabGroupAdded(CreateMojoTabGroup(tab_group));
  }
}

void TabGroupsOrganizerPageHandler::OnTabGroupChanged(
    const TabGroupChange& change) {
  if (IsGroupInSyncService(change.group)) {
    return;
  }
  if (change.type == TabGroupChange::kClosed) {
    if (change.GetCloseChange()->reason() !=
        TabGroupChange::TabGroupClosureReason::kDetachedToAnotherTabstrip) {
      page_->TabGroupRemoved(tab_groups::LocalTabGroupIDToString(change.group));
    }
    return;
  }
  const bool is_reattached =
      change.type == TabGroupChange::kCreated &&
      change.GetCreateChange()->reason() ==
          TabGroupChange::TabGroupCreationReason::kInsertedFromAnotherTabstrip;
  const bool is_visuals_changed =
      change.type == TabGroupChange::kVisualsChanged &&
      change.GetVisualsChange()->new_visuals.has_value();
  if (!is_reattached && !is_visuals_changed) {
    return;
  }
  if (const TabGroup* tab_group = GetUnsavedTabGroup(change.group)) {
    page_->TabGroupUpdated(CreateMojoTabGroup(tab_group));
  }
}

void TabGroupsOrganizerPageHandler::OnOrganizerPanelStateChanged(
    OrganizerPanelController* controller) {
  CHECK(controller);
  if (!controller->IsOrganizerPanelVisible() && context_menu_runner_ &&
      context_menu_runner_->IsRunning()) {
    OnContextMenuClosed();
  }
}

void TabGroupsOrganizerPageHandler::OnContextMenuCommandExecuted(
    const tab_groups::TabGroupMenuAction& action) {
  if (action.type == tab_groups::TabGroupMenuAction::Type::DELETE_GROUP ||
      action.type == tab_groups::TabGroupMenuAction::Type::LEAVE_GROUP) {
    return;
  }
  if (BrowserWindowInterface* browser =
          webui::GetBrowserWindowInterface(web_contents_)) {
    if (auto* organizer_controller = OrganizerPanelController::From(browser)) {
      organizer_controller->SetOrganizerVisible(false);
    }
  }
}

void TabGroupsOrganizerPageHandler::OnContextMenuClosed() {
  organizer_panel_subscription_ = {};

  // Move state to locals before cancelling `runner` so re-entrant
  // `OnContextMenuClosed()` calls during `Cancel()` are no-ops, `runner` is
  // destroyed before `menu_model` (which it holds a raw pointer to), and
  // `callback` runs after the menu has finished closing with no member
  // accesses left on `this`.
  auto callback = std::move(on_menu_closed_callback_);
  auto menu_model = std::move(menu_model_);
  if (auto runner = std::move(context_menu_runner_)) {
    if (runner->IsRunning()) {
      runner->Cancel();
    }
  }
  if (callback) {
    std::move(callback).Run();
  }
}

int TabGroupsOrganizerPageHandler::GetAndIncrementLatestCommandId() {
  return latest_command_id_ += 1;
}

const TabGroup* TabGroupsOrganizerPageHandler::GetUnsavedTabGroup(
    const tab_groups::TabGroupId& group_id) const {
  if (IsGroupInSyncService(group_id)) {
    return nullptr;
  }
  ProfileBrowserCollection* browser_collection =
      ProfileBrowserCollection::GetForProfile(profile_);
  if (!browser_collection) {
    return nullptr;
  }

  const TabGroup* result = nullptr;
  browser_collection->ForEach(
      [&group_id, &result](BrowserWindowInterface* browser) {
        TabStripModel* tab_strip_model = browser->GetTabStripModel();
        if (tab_strip_model && tab_strip_model->SupportsTabGroups() &&
            !tab_strip_model->IsEphemeralTabGroup(group_id) &&
            tab_strip_model->group_model()->ContainsTabGroup(group_id)) {
          const TabGroup* tab_group =
              tab_strip_model->group_model()->GetTabGroup(group_id);
          if (tab_group && !tab_group->IsEmpty()) {
            result = tab_group;
            return false;
          }
        }
        return true;
      });
  return result;
}

bool TabGroupsOrganizerPageHandler::IsGroupInSyncService(
    const tab_groups::TabGroupId& group_id) const {
  if (!tab_group_sync_service_) {
    return false;
  }
  std::optional<tab_groups::SavedTabGroup> saved_group =
      tab_group_sync_service_->GetGroup(group_id);
  return saved_group.has_value() && !saved_group->saved_tabs().empty();
}
