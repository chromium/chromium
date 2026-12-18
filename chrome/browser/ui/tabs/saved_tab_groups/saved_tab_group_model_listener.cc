// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/tabs/saved_tab_groups/saved_tab_group_model_listener.h"

#include <algorithm>

#include "base/check.h"
#include "base/containers/map_util.h"
#include "base/memory/raw_ptr.h"
#include "chrome/browser/ui/browser_window/public/browser_collection.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface_iterator.h"
#include "chrome/browser/ui/browser_window/public/profile_browser_collection.h"
#include "chrome/browser/ui/tabs/saved_tab_groups/local_tab_group_listener.h"
#include "chrome/browser/ui/tabs/saved_tab_groups/saved_tab_group_utils.h"
#include "chrome/browser/ui/tabs/tab_group_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "components/saved_tab_groups/internal/saved_tab_group_model.h"
#include "components/saved_tab_groups/public/features.h"
#include "components/saved_tab_groups/public/tab_group_sync_service.h"
#include "components/tab_groups/tab_group_id.h"
#include "components/tabs/public/tab_group.h"
#include "components/tabs/public/tab_interface.h"

namespace content {
class WebContents;
}

namespace tab_groups {

SavedTabGroupModelListener::SavedTabGroupModelListener() = default;

SavedTabGroupModelListener::SavedTabGroupModelListener(
    TabGroupSyncService* service,
    Profile* profile)
    : service_(service), profile_(profile) {
  CHECK(service);
  CHECK(profile);

  auto* browser_collection = ProfileBrowserCollection::GetForProfile(profile_);
  browser_collection_observation_.Observe(browser_collection);
  browser_collection->ForEach([this](BrowserWindowInterface* browser) {
    OnBrowserCreated(browser);
    return true;
  });
}

SavedTabGroupModelListener::~SavedTabGroupModelListener() {
  ForEachCurrentBrowserWindowInterfaceOrderedByActivation(
      [this](BrowserWindowInterface* browser) {
        if (browser->GetProfile() == profile_) {
          OnBrowserClosed(browser);
        }
        return true;
      });
}

void SavedTabGroupModelListener::OnTabGroupAdded(
    const tab_groups::TabGroupId& group_id) {
  if (local_tab_group_listeners_.contains(group_id)) {
    return;
  }

  auto group_and_tab_guid_mapping = CreateSavedTabGroupAndTabMapping(group_id);

  SavedTabGroup copy_group = group_and_tab_guid_mapping.first;
  std::map<tabs::TabInterface*, base::Uuid>& tab_guid_mapping =
      group_and_tab_guid_mapping.second;
  service_->AddGroup(std::move(copy_group));

  // It's possible that the group is null, which happens in case
  // TabGroupSyncService is not yet initialized. In that case, we will skip the
  // "Connect" step, as that will happen as a part of post-init reconcilition.
  std::optional<SavedTabGroup> group = service_->GetGroup(group_id);
  if (group.has_value()) {
    ConnectToLocalTabGroup(group.value(), tab_guid_mapping);
  }
}

void SavedTabGroupModelListener::OnTabGroupWillBeRemoved(
    const tab_groups::TabGroupId& group_id) {
  if (!local_tab_group_listeners_.contains(group_id)) {
    return;
  }

  DisconnectLocalTabGroup(group_id, ClosingSource::kDeletedByUser);
}

void SavedTabGroupModelListener::OnTabGroupChanged(
    const TabGroupChange& change) {
  LocalTabGroupListener* listener =
      base::FindOrNull(local_tab_group_listeners_, change.group);
  if (!listener) {
    if (change.type == TabGroupChange::kClosed &&
        change.GetCloseChange()->reason() ==
            TabGroupChange::TabGroupClosureReason::kGroupClosed) {
      // If `change.group` was created or restored before `TabGroupSyncService`
      // finished initializing, cancel any pending pre-init actions for it.
      DisconnectLocalTabGroup(change.group, ClosingSource::kUnknown);
    }
    return;
  }

  switch (change.type) {
    // Called when a group's title or color changes.
    case TabGroupChange::kVisualsChanged: {
      listener->UpdateVisualDataFromLocal(change.GetVisualsChange());
      return;
    }

    // We should never get close notifications, because we destroy the
    // LocalTabGroupListener when the last tab is closed, which happens before
    // this event is sent out.
    // TODO (dpenning): provide closing information about the local group
    // only prevent checks here if the group is actually closing.
    case TabGroupChange::kClosed: {
      return;
    }
    // We should never get created notifications, because we only are
    // connected to the local group after it has been created and populated.
    case TabGroupChange::kCreated: {
      // The exception to both of these is when the group is being moved between
      // browser windows, as it gets created in the new window and destroyed in
      // the old window. In these cases, tracking must be paused, as otherwise
      // the saved group will get emptied out during the move.
      if (change.GetCreateChange()->reason() ==
          TabGroupChange::TabGroupCreationReason::kNewGroupCreated) {
        CHECK(listener->IsTrackingPaused());
      }
      return;
    }

    // kEditorOpened doesn't affect the SavedTabGroup.
    case TabGroupChange::kEditorOpened:
    // kMoved doesn't affect the order of the saved tab groups.
    case TabGroupChange::kMoved: {
      return;
    }
  }
}

void SavedTabGroupModelListener::TabGroupedStateChanged(
    TabStripModel* tab_strip_model,
    std::optional<tab_groups::TabGroupId> old_local_group_id,
    std::optional<tab_groups::TabGroupId> new_local_group_id,
    tabs::TabHandle tab) {
  tabs::TabInterface* tab_interface = tab.Get();
  if (!tab_interface) {
    return;
  }
  // Remove `contents` from its current saved group, if it's in one.
  for (auto& [local_group_id, listener] : local_tab_group_listeners_) {
    if (local_group_id != new_local_group_id) {
      if (listener.MaybeRemoveWebContentsFromLocal(
              tab_interface->GetContents()) ==
          LocalTabGroupListener::Liveness::kGroupDeleted) {
        // If this emptied the group, the saved group was removed, so we must
        // stop listening to `local_group_id`.
        DisconnectLocalTabGroup(local_group_id, ClosingSource::kUnknown);
        // Not only did we find our old group, we also concurrently modified the
        // data structure we're iterating over. Abort, abort.
        break;
      }
    }
  }

  // Add it to its new group.
  if (new_local_group_id.has_value()) {
    if (LocalTabGroupListener* listener = base::FindOrNull(
            local_tab_group_listeners_, new_local_group_id.value())) {
      const BrowserWindowInterface* const browser =
          SavedTabGroupUtils::GetBrowserWithTabGroupId(
              new_local_group_id.value());
      CHECK(browser);
      listener->AddTabFromLocal(tab_interface, browser->GetTabStripModel());
    }
  }
}

void SavedTabGroupModelListener::OnTabStripModelChanged(
    TabStripModel* tab_strip_model,
    const TabStripModelChange& change,
    const TabStripSelectionChange& selection) {
  switch (change.type()) {
    case TabStripModelChange::kMoved: {
      std::optional<tab_groups::TabGroupId> local_id =
          tab_strip_model->GetTabGroupForTab(change.GetMove()->to_index);

      // Do nothing if the tab is no longer in a group.
      if (!local_id.has_value()) {
        return;
      }

      // Do nothing if the tab is not part of a saved group.
      LocalTabGroupListener* local_tab_group_listener =
          base::FindOrNull(local_tab_group_listeners_, local_id.value());
      if (!local_tab_group_listener) {
        return;
      }

      local_tab_group_listener->MoveWebContentsFromLocal(
          tab_strip_model, change.GetMove()->contents,
          change.GetMove()->to_index);

      return;
    }
    case TabStripModelChange::kSelectionOnly: {
      if (selection.active_tab_changed()) {
        tabs::TabInterface* const new_tab = selection.new_state.active_tab();
        CHECK(new_tab)
            << "Selection change detected but no new tab was selected.";
        service_->OnTabSelected(
            /*group_id=*/new_tab->GetGroup(),
            /*tab_id=*/selection.new_state.active_tab_handle().raw_value(),
            /*title=*/new_tab->GetContents()->GetTitle());
      }
      return;
    }
    case TabStripModelChange::kInserted:
    case TabStripModelChange::kReplaced:
    case TabStripModelChange::kRemoved: {
      return;
    }
  }
}

void SavedTabGroupModelListener::WillCloseAllTabs(
    TabStripModel* tab_strip_model) {
  CHECK(tab_strip_model);
  if (!tab_strip_model->group_model()) {
    return;
  }

  for (const tab_groups::TabGroupId& group_id :
       tab_strip_model->group_model()->ListTabGroups()) {
    if (local_tab_group_listeners_.contains(group_id)) {
      DisconnectLocalTabGroup(group_id, ClosingSource::kCloseAllTabs);
    }
  }
}

bool SavedTabGroupModelListener::IsTrackingLocalTabGroup(
    const tab_groups::TabGroupId& group_id) {
  return local_tab_group_listeners_.contains(group_id);
}

void SavedTabGroupModelListener::ConnectToLocalTabGroup(
    const SavedTabGroup& saved_tab_group,
    std::map<tabs::TabInterface*, base::Uuid> tab_guid_mapping) {
  const tab_groups::TabGroupId local_group_id =
      saved_tab_group.local_group_id().value();

  // in cases like session restore on mac, it may be possible for this saved
  // group to have connect called on it multiple times. in order to prevent this
  // from causing check failures verify that the group is listened to correctly,
  // and early return
  if (LocalTabGroupListener* listener =
          base::FindOrNull(local_tab_group_listeners_, local_group_id)) {
    CHECK_EQ(listener->saved_guid(), saved_tab_group.saved_guid());
    return;
  }

  // `tab_guid_mapping` should have one entry per tab in the local group. This
  // may not equal the saved group's size, if the saved group contains invalid
  // URLs.
  const size_t local_group_size =
      SavedTabGroupUtils::GetTabGroupWithId(local_group_id)->tab_count();
  CHECK_EQ(local_group_size, tab_guid_mapping.size());

  auto [iterator, success] = local_tab_group_listeners_.try_emplace(
      local_group_id, local_group_id, saved_tab_group.saved_guid(), service_,
      tab_guid_mapping);
  CHECK(success);
}

void SavedTabGroupModelListener::PauseTrackingLocalTabGroup(
    const tab_groups::TabGroupId& group_id) {
  if (LocalTabGroupListener* listener =
          base::FindOrNull(local_tab_group_listeners_, group_id)) {
    listener->PauseTracking();
  }
}

void SavedTabGroupModelListener::ResumeTrackingLocalTabGroup(
    const tab_groups::TabGroupId& group_id) {
  if (LocalTabGroupListener* listener =
          base::FindOrNull(local_tab_group_listeners_, group_id)) {
    listener->ResumeTracking();
  }
}

void SavedTabGroupModelListener::PauseLocalObservation() {
  for (auto& pair : local_tab_group_listeners_) {
    LocalTabGroupListener& listener = pair.second;
    listener.PauseTracking();
  }
}

void SavedTabGroupModelListener::ResumeLocalObservation() {
  for (auto& pair : local_tab_group_listeners_) {
    LocalTabGroupListener& listener = pair.second;
    listener.ResumeTracking();
  }
}

void SavedTabGroupModelListener::DisconnectLocalTabGroup(
    tab_groups::TabGroupId tab_group_id,
    ClosingSource closing_source) {
  service_->RemoveLocalTabGroupMapping(tab_group_id, closing_source);
  local_tab_group_listeners_.erase(tab_group_id);
}

void SavedTabGroupModelListener::RemoveLocalGroupFromSync(
    tab_groups::TabGroupId local_group_id) {
  if (local_tab_group_listeners_.contains(local_group_id)) {
    // Prevent further observations for `local_group_id` as we attempt to close
    // the tab group.
    DisconnectLocalTabGroup(local_group_id, ClosingSource::kDeletedFromSync);
  }

  SavedTabGroupUtils::RemoveGroupFromTabstrip(/*browser=*/nullptr,
                                              local_group_id);
}

void SavedTabGroupModelListener::UpdateLocalGroupFromSync(
    tab_groups::TabGroupId local_group_id) {
  LocalTabGroupListener* listener =
      base::FindOrNull(local_tab_group_listeners_, local_group_id);
  if (!listener) {
    return;
  }

  if (listener->UpdateFromSync() ==
      LocalTabGroupListener::Liveness::kGroupDeleted) {
    DisconnectLocalTabGroup(local_group_id, ClosingSource::kDeletedFromSync);
  }
}

void SavedTabGroupModelListener::OnBrowserCreated(
    BrowserWindowInterface* browser) {
  browser->GetTabStripModel()->AddObserver(this);
}

std::pair<SavedTabGroup, std::map<tabs::TabInterface*, base::Uuid>>
SavedTabGroupModelListener::CreateSavedTabGroupAndTabMapping(
    const tab_groups::TabGroupId& group_id) {
  BrowserWindowInterface* browser =
      tab_groups::SavedTabGroupUtils::GetBrowserWithTabGroupId(group_id);
  CHECK(browser);
  TabStripModel* tab_strip_model = browser->GetTabStripModel();
  CHECK(tab_strip_model);
  CHECK(tab_strip_model->SupportsTabGroups());

  TabGroup* tab_group = tab_strip_model->group_model()->GetTabGroup(group_id);

  tab_groups::SavedTabGroup saved_tab_group(
      tab_group->visual_data()->title(), tab_group->visual_data()->color(), {},
      std::nullopt, std::nullopt, group_id);
  saved_tab_group.SetPinned(
      /*pinned=*/tab_groups::SavedTabGroupUtils::ShouldAutoPinNewTabGroups(
          profile_));

  const gfx::Range tab_range = tab_group->ListTabs();
  std::map<tabs::TabInterface*, base::Uuid> tab_guid_mapping;
  for (tabs::TabInterface* tab :
       tab_strip_model->GetTabsAtIndices(tab_range.ToIntVector())) {
    CHECK(tab);

    tab_groups::SavedTabGroupTab saved_tab_group_tab =
        tab_groups::SavedTabGroupUtils::CreateSavedTabGroupTabFromWebContents(
            tab->GetContents(), saved_tab_group.saved_guid());

    tab_guid_mapping.emplace(tab, saved_tab_group_tab.saved_tab_guid());
    saved_tab_group.AddTabLocally(std::move(saved_tab_group_tab));
  }

  return std::pair(std::move(saved_tab_group), std::move(tab_guid_mapping));
}

}  // namespace tab_groups
