// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/agents/agent_tab_group_coordinator.h"

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/auto_reset.h"
#include "base/check.h"
#include "base/containers/flat_set.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_group_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model_delegate.h"
#include "components/tab_groups/tab_group_id.h"
#include "components/tab_groups/tab_group_visual_data.h"
#include "components/tabs/public/tab_collection.h"
#include "components/tabs/public/tab_group.h"
#include "components/tabs/public/tab_group_tab_collection.h"
#include "components/tabs/public/tab_interface.h"

namespace agents {

namespace {

bool IsNormalNonClosingTabStrip(const Profile* profile,
                                const BrowserWindowInterface* browser,
                                const TabStripModel* tab_strip) {
  if (!profile || !browser || !tab_strip) {
    return false;
  }
  if (browser->GetProfile() != profile ||
      browser->GetType() != BrowserWindowInterface::TYPE_NORMAL ||
      browser->IsDeleteScheduled()) {
    return false;
  }
  return tab_strip->SupportsTabGroups() && !tab_strip->closing_all();
}

bool IsNormalEditableTabStrip(const Profile* profile,
                              const BrowserWindowInterface* browser,
                              const TabStripModel* tab_strip) {
  return IsNormalNonClosingTabStrip(profile, browser, tab_strip) &&
         tab_strip->delegate() && tab_strip->delegate()->IsTabStripEditable();
}

bool PullTabIntoGroup(
    tabs::TabInterface* tab,
    std::u16string_view default_title,
    const std::optional<AgentTabGroupCoordinator::LiveTabGroup>& live_group,
    tabs::TabCollectionHandle& group_handle) {
  BrowserWindowInterface* browser = tab->GetBrowserWindowInterface();
  TabStripModel* tab_strip = browser->GetTabStripModel();
  const int tab_index = tab_strip->GetIndexOfTab(tab);
  CHECK_NE(tab_index, TabStripModel::kNoTab);

  if (live_group) {
    tab_strip->AddToExistingGroup({tab_index}, live_group->group->id(),
                                  /*add_to_end=*/true);
    return false;
  }

  const tab_groups::TabGroupId group_id = tab_strip->AddToNewGroup({tab_index});
  TabGroupModel* group_model = tab_strip->group_model();
  if (!group_model || !group_model->ContainsTabGroup(group_id)) {
    return false;
  }
  TabGroup* group = group_model->GetTabGroup(group_id);
  const tabs::TabCollectionHandle new_group_handle =
      group->GetCollectionHandle();
  if (!default_title.empty()) {
    const tab_groups::TabGroupVisualData* visuals = group->visual_data();
    tab_strip->ChangeTabGroupVisuals(
        group_id,
        tab_groups::TabGroupVisualData(std::u16string(default_title),
                                       visuals->color(),
                                       visuals->is_collapsed()),
        /*is_customized=*/false);
  }
  if (!new_group_handle.Get()) {
    return false;
  }
  group_handle = new_group_handle;
  return true;
}

}  // namespace

AgentTabGroupCoordinator::AgentTabGroupCoordinator(Profile* profile)
    : profile_(profile) {}

AgentTabGroupCoordinator::~AgentTabGroupCoordinator() = default;

// static
std::optional<AgentTabGroupCoordinator::LiveTabGroup>
AgentTabGroupCoordinator::ResolveLiveTabGroup(
    const Profile* profile,
    tabs::TabCollectionHandle group_handle) {
  if (!profile || group_handle == tabs::TabCollectionHandle::Null()) {
    return std::nullopt;
  }
  tabs::TabCollection* collection = group_handle.Get();
  if (!collection || collection->type() != tabs::TabCollection::Type::GROUP) {
    return std::nullopt;
  }
  TabGroup* group =
      static_cast<tabs::TabGroupTabCollection*>(collection)->GetTabGroup();
  if (!group || group->is_ephemeral() || group->IsGroupClosing()) {
    return std::nullopt;
  }
  // `GetFirstTab()` verifies the collection is attached to a live tab strip
  // tree and non-empty, filtering out detached and closing intermediate states.
  tabs::TabInterface* first_tab = group->GetFirstTab();
  if (!first_tab) {
    return std::nullopt;
  }
  BrowserWindowInterface* browser = first_tab->GetBrowserWindowInterface();
  TabStripModel* tab_strip = browser ? browser->GetTabStripModel() : nullptr;
  if (!IsNormalNonClosingTabStrip(profile, browser, tab_strip)) {
    return std::nullopt;
  }
  TabGroupModel* group_model = tab_strip->group_model();
  if (!group_model || !group_model->ContainsTabGroup(group->id()) ||
      group_model->GetTabGroup(group->id()) != group) {
    return std::nullopt;
  }
  return LiveTabGroup{
      .group = group,
      .tab_strip = tab_strip,
      .browser = browser,
  };
}

// static
bool AgentTabGroupCoordinator::CanPullTabIntoGroup(
    const Profile* profile,
    tabs::TabInterface* tab,
    tabs::TabCollectionHandle target_group_handle) {
  if (!profile || !tab) {
    return false;
  }
  // Never unpin pinned tabs, break split views, or steal tabs from another
  // group (including ephemeral focus-mode groups).
  if (tab->IsPinned() || tab->IsSplit() || tab->GetGroup().has_value()) {
    return false;
  }
  BrowserWindowInterface* browser = tab->GetBrowserWindowInterface();
  TabStripModel* tab_strip = browser ? browser->GetTabStripModel() : nullptr;
  if (!IsNormalEditableTabStrip(profile, browser, tab_strip)) {
    return false;
  }
  if (tab_strip->GetIndexOfTab(tab) == TabStripModel::kNoTab) {
    return false;
  }

  const std::optional<tab_groups::TabGroupId> focused_group =
      tab_strip->GetFocusedGroup();

  // If the target group still exists, the tab may only be pulled into it when
  // the group is live and attached to the same window. If the group is
  // currently detached or closing, leave the tab standalone rather than
  // creating a duplicate group.
  if (target_group_handle != tabs::TabCollectionHandle::Null() &&
      target_group_handle.Get() != nullptr) {
    std::optional<LiveTabGroup> live_group =
        ResolveLiveTabGroup(profile, target_group_handle);
    if (!live_group || live_group->tab_strip != tab_strip) {
      return false;
    }
    if (focused_group.has_value() &&
        live_group->group->id() != *focused_group) {
      return false;
    }
    return true;
  }

  // Creating a new group in a focused window unconditionally exits Focus Mode.
  return !focused_group.has_value();
}

bool AgentTabGroupCoordinator::SyncConversation(
    const extensions::ExtensionId& extension_id,
    std::string_view conversation_id,
    std::u16string_view default_title,
    const base::flat_set<tabs::TabHandle>& allowed_write_tabs,
    tabs::TabCollectionHandle& group_handle,
    base::flat_set<tabs::TabHandle>& standalone_tabs) {
  if (is_syncing_ || !profile_) {
    return false;
  }
  base::AutoReset<bool> syncing(&is_syncing_, true);

  bool changed = false;

  // If a previously created tab group has been completely destroyed (for
  // example, all its tabs were closed or ungrouped), clear the stale handle so
  // a newly added write tab can create a fresh group.
  if (group_handle != tabs::TabCollectionHandle::Null() &&
      group_handle.Get() == nullptr) {
    group_handle = tabs::TabCollectionHandle::Null();
    changed = true;
  }

  // Prune any standalone tabs no longer permitted by the active write set.
  if (base::EraseIf(standalone_tabs, [&](tabs::TabHandle tab) {
        return tab == tabs::TabHandle::Null() ||
               !allowed_write_tabs.contains(tab);
      }) > 0) {
    changed = true;
  }

  ConversationKey key(extension_id, std::string(conversation_id));
  if (allowed_write_tabs.empty()) {
    processed_tabs_.erase(key);
    return changed;
  }

  // Snapshot candidate tabs and prune revoked handles from `processed_tabs_`
  // before mutating any TabStripModel.
  std::vector<tabs::TabHandle> pending_tabs;
  {
    auto it = processed_tabs_.find(key);
    if (it != processed_tabs_.end()) {
      base::EraseIf(it->second, [&](tabs::TabHandle tab) {
        return !allowed_write_tabs.contains(tab);
      });
    }
    pending_tabs.reserve(allowed_write_tabs.size());
    for (tabs::TabHandle tab_handle : allowed_write_tabs) {
      if (it == processed_tabs_.end() || !it->second.contains(tab_handle)) {
        pending_tabs.push_back(tab_handle);
      }
    }
  }
  if (pending_tabs.empty()) {
    return changed;
  }

  // Ensure the entry exists before the loop so observer-driven
  // Clear*State() calls during TabStripModel mutations are detected cleanly
  // without holding a dangling reference into the flat_map.
  processed_tabs_[key];

  for (tabs::TabHandle tab_handle : pending_tabs) {
    auto processed_it = processed_tabs_.find(key);
    if (processed_it == processed_tabs_.end()) {
      break;
    }
    processed_it->second.insert(tab_handle);

    tabs::TabInterface* tab = tab_handle.Get();
    if (!tab) {
      continue;
    }

    // Re-resolve the conversation's live group before each tab mutation because
    // a preceding iteration may have created it or observers may have acted.
    std::optional<LiveTabGroup> live_group =
        ResolveLiveTabGroup(profile_, group_handle);
    if (live_group && tab->GetGroup() == live_group->group->id()) {
      if (standalone_tabs.erase(tab_handle) > 0) {
        changed = true;
      }
      continue;
    }

    if (!CanPullTabIntoGroup(profile_, tab, group_handle)) {
      if (standalone_tabs.insert(tab_handle).second) {
        changed = true;
      }
      continue;
    }

    if (PullTabIntoGroup(tab, default_title, live_group, group_handle)) {
      changed = true;
    }
    if (standalone_tabs.erase(tab_handle) > 0) {
      changed = true;
    }
  }

  return changed;
}

void AgentTabGroupCoordinator::ClearConversationState(
    const extensions::ExtensionId& extension_id,
    std::string_view conversation_id) {
  processed_tabs_.erase(
      ConversationKey(extension_id, std::string(conversation_id)));
}

void AgentTabGroupCoordinator::ClearAgentState(
    const extensions::ExtensionId& extension_id) {
  base::EraseIf(processed_tabs_, [&](const auto& entry) {
    return entry.first.first == extension_id;
  });
}

void AgentTabGroupCoordinator::ClearAllState() {
  processed_tabs_.clear();
}

}  // namespace agents
