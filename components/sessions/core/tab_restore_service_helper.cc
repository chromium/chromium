// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/sessions/core/tab_restore_service_helper.h"

#include <inttypes.h>
#include <stddef.h>

#include <algorithm>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/auto_reset.h"
#include "base/check_op.h"
#include "base/functional/function_ref.h"
#include "base/metrics/histogram_functions.h"
#include "base/notreached.h"
#include "base/observer_list.h"
#include "base/strings/stringprintf.h"
#include "base/task/single_thread_task_runner.h"
#include "base/time/time.h"
#include "base/trace_event/memory_dump_manager.h"
#include "base/trace_event/memory_usage_estimator.h"
#include "base/trace_event/process_memory_dump.h"
#include "components/sessions/core/live_tab.h"
#include "components/sessions/core/live_tab_context.h"
#include "components/sessions/core/serialized_navigation_entry.h"
#include "components/sessions/core/session_constants.h"
#include "components/sessions/core/session_id.h"
#include "components/sessions/core/session_types.h"
#include "components/sessions/core/tab_restore_service.h"
#include "components/sessions/core/tab_restore_service_client.h"
#include "components/sessions/core/tab_restore_service_observer.h"
#include "components/sessions/core/tab_restore_types.h"
#include "components/split_tabs/split_tab_id.h"
#include "components/split_tabs/split_tab_visual_data.h"
#include "components/tab_groups/tab_group_id.h"
#include "components/tab_groups/tab_group_visual_data.h"
#include "components/web_distiller/core/url_constants.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/base/mojom/window_show_state.mojom.h"

namespace sessions {
namespace {

using RestoreStatus = TabRestoreService::RestoreResult::Status;

void MaybeAddSplit(std::map<split_tabs::SplitTabId,
                            std::unique_ptr<tab_restore::Split>>& split_tabs,
                   const tab_restore::Tab& tab) {
  if (tab.split_id.has_value() && !split_tabs.contains(*tab.split_id)) {
    split_tabs.emplace(*tab.split_id, tab_restore::Split::FromTab(tab));
  }
}

void MaybeAddGroup(std::map<tab_groups::TabGroupId,
                            std::unique_ptr<tab_restore::Group>>& tab_groups,
                   const tab_restore::Tab& tab) {
  if (tab.group.has_value() && !tab_groups.contains(*tab.group)) {
    tab_groups.emplace(*tab.group, tab_restore::Group::FromTab(tab));
  }
}

bool MatchesId(const tab_restore::Entry& entry, SessionID id) {
  return entry.id == id || entry.original_id == id;
}

bool EntryContainsId(const tab_restore::Entry& entry, SessionID id) {
  if (MatchesId(entry, id)) {
    return true;
  }

  auto matches_ptr = [id](const auto& ptr) { return MatchesId(*ptr, id); };
  auto matches_pair = [id](const auto& pair) {
    return MatchesId(*pair.second, id);
  };

  switch (entry.type) {
    case tab_restore::Type::TAB:
      return false;
    case tab_restore::Type::WINDOW: {
      const auto& window = static_cast<const tab_restore::Window&>(entry);
      return std::ranges::any_of(window.tabs, matches_ptr) ||
             std::ranges::any_of(window.tab_groups, matches_pair) ||
             std::ranges::any_of(window.split_tabs, matches_pair);
    }
    case tab_restore::Type::GROUP: {
      const auto& group = static_cast<const tab_restore::Group&>(entry);
      return std::ranges::any_of(group.tabs, matches_ptr) ||
             std::ranges::any_of(group.split_tabs, matches_pair);
    }
    case tab_restore::Type::SPLIT: {
      const auto& split = static_cast<const tab_restore::Split&>(entry);
      return std::ranges::any_of(split.tabs, matches_ptr);
    }
  }
  NOTREACHED();
}

// Specifies what entries are added.
enum class AddBehavior {
  // Adds the current entry, and entries preceeding it.
  kCurrentAndPreceedingEntries,

  // Adds entries after the current.
  kEntriesFollowingCurrentEntry,
};

// Adds serialized navigation entries from a LiveTab.
void AddSerializedNavigationEntries(
    LiveTab* live_tab,
    AddBehavior behavior,
    std::vector<SerializedNavigationEntry>& navigations) {
  // It is assumed this is called for back navigations first, at which point the
  // vector should be empty. This is necessary as back navigations are added
  // in reverse order and then the vector is reversed.
  DCHECK(behavior == AddBehavior::kEntriesFollowingCurrentEntry ||
         navigations.empty());
  const int max_index = live_tab->GetEntryCount();
  const int delta =
      (behavior == AddBehavior::kCurrentAndPreceedingEntries) ? -1 : 1;
  int current_index = live_tab->GetCurrentEntryIndex();
  if (behavior == AddBehavior::kEntriesFollowingCurrentEntry) {
    ++current_index;
  }
  int added_count = 0;
  while (current_index >= 0 && current_index < max_index &&
         added_count <= gMaxPersistNavigationCount) {
    SerializedNavigationEntry entry = live_tab->GetEntryAtIndex(current_index);
    current_index += delta;
    // Reader Mode is meant to be considered a "mode" that users can only enter
    // using a button in the omnibox, so it does not show up in recently closed
    // tabs, session sync, or chrome://history. Remove Reader Mode pages from
    // the navigations.
    if (entry.virtual_url().SchemeIs(web_distiller::kWebDistillerScheme)) {
      continue;
    }

    // An entry might have an empty URL (e.g. if it's the initial
    // NavigationEntry). Don't try to persist it, as it is not actually
    // associated with any navigation and will just result in about:blank on
    // session restore.
    if (entry.virtual_url().is_empty()) {
      continue;
    }

    // As this code was identified as doing a lot of allocations, push_back is
    // always used and the vector is reversed for `kCurrentAndPreceedingEntries`
    // when done. Doing this instead of inserting at the beginning results in
    // less memory operations.
    navigations.push_back(std::move(entry));
    ++added_count;
  }
  // Iteration for `kCurrentAndPreceedingEntries` happens in descending order.
  // This results in the entries being added in reverse order. Use
  // std::ranges::reverse() so the entries end up in ascending order.
  if (behavior == AddBehavior::kCurrentAndPreceedingEntries) {
    std::ranges::reverse(navigations);
  }
}

// Collects LiveTabs in `context` grouped by their local TabGroupId.
std::map<tab_groups::TabGroupId, std::vector<LiveTab*>> CollectContextGroupTabs(
    LiveTabContext* context) {
  std::map<tab_groups::TabGroupId, std::vector<LiveTab*>> context_group_tabs;
  for (int i = 0; i < context->GetTabCount(); ++i) {
    if (std::optional<tab_groups::TabGroupId> tab_group =
            context->GetTabGroupForTab(i)) {
      context_group_tabs[*tab_group].push_back(context->GetLiveTabAt(i));
    }
  }
  return context_group_tabs;
}

// Appends the LiveTabs belonging to `saved_group_id` in `context` to
// `live_tabs` (for saved groups that bypassed AddRestoredTab).
void AppendSavedGroupLiveTabs(LiveTabContext* context,
                              const std::optional<base::Uuid>& saved_group_id,
                              std::vector<base::WeakPtr<LiveTab>>& live_tabs) {
  if (!context || !saved_group_id.has_value()) {
    return;
  }
  std::optional<tab_groups::TabGroupId> local_group =
      context->GetGroupIdForSavedGroup(*saved_group_id);
  if (!local_group.has_value()) {
    return;
  }
  for (int i = 0; i < context->GetTabCount(); ++i) {
    if (context->GetTabGroupForTab(i) == *local_group) {
      if (LiveTab* live_tab = context->GetLiveTabAt(i)) {
        live_tabs.push_back(live_tab->GetWeakPtr());
      }
    }
  }
}

// Maps each tab in `expected_tabs` to its restored LiveTab for a saved group
// that bypassed AddRestoredTab, when the restored group size matches.
template <typename TabPtr>
void MapSavedGroupTabsFromContext(
    LiveTabContext* context,
    const std::optional<base::Uuid>& saved_group_id,
    const std::vector<TabPtr>& expected_tabs,
    const std::map<tab_groups::TabGroupId, std::vector<LiveTab*>>&
        context_group_tabs,
    std::map<SessionID, LiveTab*>& restored_tab_map) {
  if (!saved_group_id.has_value()) {
    return;
  }
  std::optional<tab_groups::TabGroupId> target_group =
      context->GetGroupIdForSavedGroup(*saved_group_id);
  if (!target_group.has_value()) {
    return;
  }
  auto group_tabs_it = context_group_tabs.find(*target_group);
  if (group_tabs_it == context_group_tabs.end() ||
      group_tabs_it->second.size() != expected_tabs.size()) {
    return;
  }
  for (size_t i = 0; i < expected_tabs.size(); ++i) {
    restored_tab_map[expected_tabs[i]->id] = group_tabs_it->second[i];
  }
}

// Maps LiveTabs for saved groups in a window that bypassed AddRestoredTab.
void MapSavedGroupTabsToLiveTabs(
    LiveTabContext* context,
    const std::map<tab_groups::TabGroupId, std::unique_ptr<tab_restore::Group>>&
        window_groups,
    const std::map<tab_groups::TabGroupId, std::vector<tab_restore::Tab*>>&
        tabs_by_group,
    std::map<SessionID, LiveTab*>& restored_tab_map) {
  const auto context_group_tabs = CollectContextGroupTabs(context);
  for (const auto& [group_id, group_ptr] : window_groups) {
    auto it = tabs_by_group.find(group_id);
    if (it != tabs_by_group.end()) {
      MapSavedGroupTabsFromContext(context, group_ptr->saved_group_id,
                                   it->second, context_group_tabs,
                                   restored_tab_map);
    }
  }
}

// Reconstructs split views in the given context by matching up restored tabs
// from the provided mappings.
void ReconstructSplits(
    LiveTabContext* context,
    const std::map<split_tabs::SplitTabId,
                   std::vector<raw_ptr<tab_restore::Tab>>>& split_tabs_map,
    const std::map<SessionID, LiveTab*>& restored_tab_map) {
  for (const auto& [split_id, tabs] : split_tabs_map) {
    CHECK(tabs.size() == 2);
    auto leading_it = restored_tab_map.find(tabs[0]->id);
    auto trailing_it = restored_tab_map.find(tabs[1]->id);
    if (leading_it != restored_tab_map.end() &&
        trailing_it != restored_tab_map.end()) {
      const split_tabs::SplitTabVisualData visual_data =
          tabs[0]->split_visual_data.value_or(split_tabs::SplitTabVisualData());

      context->ReconstructSplit(leading_it->second, trailing_it->second,
                                split_id, visual_data);
    }
  }
}

// Applies `update_tab` to every closed Tab (including tabs nested in a Split,
// Group, or Window) and `update_group` to every closed Group (including groups
// nested in a Window). Returns true if any entry was modified.
bool UpdateClosedEntries(
    TabRestoreService::Entries& entries,
    base::FunctionRef<bool(tab_restore::Tab&)> update_tab,
    base::FunctionRef<bool(tab_restore::Group&)> update_group =
        [](tab_restore::Group&) { return false; }) {
  bool modified = false;
  for (std::unique_ptr<tab_restore::Entry>& entry : entries) {
    switch (entry->type) {
      case tab_restore::Type::TAB:
        modified |= update_tab(static_cast<tab_restore::Tab&>(*entry));
        break;
      case tab_restore::Type::SPLIT:
        for (auto& tab : static_cast<tab_restore::Split&>(*entry).tabs) {
          modified |= update_tab(*tab);
        }
        break;
      case tab_restore::Type::GROUP: {
        auto& group = static_cast<tab_restore::Group&>(*entry);
        modified |= update_group(group);
        for (auto& tab : group.tabs) {
          modified |= update_tab(*tab);
        }
        break;
      }
      case tab_restore::Type::WINDOW: {
        auto& window = static_cast<tab_restore::Window&>(*entry);
        for (auto& tab : window.tabs) {
          modified |= update_tab(*tab);
        }
        for (auto& [id, group] : window.tab_groups) {
          modified |= update_group(*group);
        }
        break;
      }
    }
  }
  return modified;
}

// Removes tabs matching `delete_tab` from `tabs`, shifting surviving
// `tabstrip_index` values and adjusting `selected_tab_index` when provided.
// Returns true if `tabs` becomes empty.
bool DeleteFromTabs(std::vector<std::unique_ptr<tab_restore::Tab>>& tabs,
                    base::FunctionRef<bool(tab_restore::Tab*)> delete_tab,
                    int* selected_tab_index = nullptr) {
  std::vector<std::unique_ptr<tab_restore::Tab>> new_tabs;
  int deleted_tabs_count = 0;
  for (size_t i = 0; i < tabs.size(); ++i) {
    std::unique_ptr<tab_restore::Tab>& tab = tabs[i];
    if (delete_tab(tab.get())) {
      if (selected_tab_index && static_cast<int>(i) == *selected_tab_index) {
        *selected_tab_index =
            new_tabs.empty() ? 0 : static_cast<int>(new_tabs.size() - 1);
      }
      ++deleted_tabs_count;
    } else {
      // Adjust indices according to number of deleted tabs.
      if (selected_tab_index && static_cast<int>(i) == *selected_tab_index) {
        *selected_tab_index -= deleted_tabs_count;
      }
      if (tab->tabstrip_index >= 0) {
        DCHECK_GE(tab->tabstrip_index, deleted_tabs_count);
        tab->tabstrip_index -= deleted_tabs_count;
      }
      new_tabs.push_back(std::move(tab));
    }
  }
  tabs = std::move(new_tabs);
  return tabs.empty();
}

void RecordTimeBetweenClosedAndRestored(std::string_view histogram_name,
                                        base::Time time_closed,
                                        base::Time time_restored) {
  if (time_closed != base::Time() &&
      !time_closed.ToDeltaSinceWindowsEpoch().is_zero()) {
    base::UmaHistogramLongTimes(histogram_name, time_restored - time_closed);
  }
}

}  // namespace

// TabRestoreServiceHelper::Observer -------------------------------------------

TabRestoreServiceHelper::Observer::~Observer() = default;

void TabRestoreServiceHelper::Observer::OnClearEntries() {}

void TabRestoreServiceHelper::Observer::OnNavigationEntriesDeleted() {}

void TabRestoreServiceHelper::Observer::OnEntriesModified() {}

void TabRestoreServiceHelper::Observer::OnRestoreEntryById(
    SessionID id,
    Entries::const_iterator removed_entry) {}

void TabRestoreServiceHelper::Observer::OnAddEntry() {}

// TabRestoreServiceHelper -----------------------------------------------------

TabRestoreServiceHelper::TabRestoreServiceHelper(
    TabRestoreService* tab_restore_service,
    TabRestoreServiceClient* client,
    tab_restore::TimeFactory* time_factory)
    : tab_restore_service_(tab_restore_service),
      observer_(nullptr),
      client_(client),
      restoring_(false),
      time_factory_(time_factory) {
  DCHECK(tab_restore_service_);
  base::trace_event::MemoryDumpManager::GetInstance()->RegisterDumpProvider(
      this, "TabRestoreServiceHelper",
      base::SingleThreadTaskRunner::GetCurrentDefault());
}

void TabRestoreServiceHelper::SetHelperObserver(Observer* observer) {
  observer_ = observer;
}

TabRestoreServiceHelper::~TabRestoreServiceHelper() {
  for (auto& observer : observer_list_) {
    observer.TabRestoreServiceDestroyed(tab_restore_service_);
  }
  base::trace_event::MemoryDumpManager::GetInstance()->UnregisterDumpProvider(
      this);
}

void TabRestoreServiceHelper::AddObserver(TabRestoreServiceObserver* observer) {
  observer_list_.AddObserver(observer);
}

void TabRestoreServiceHelper::RemoveObserver(
    TabRestoreServiceObserver* observer) {
  observer_list_.RemoveObserver(observer);
}

std::optional<SessionID> TabRestoreServiceHelper::CreateHistoricalTab(
    LiveTab* live_tab,
    int index) {
  if (restoring_) {
    return std::nullopt;
  }

  // If an entire window or group is being closed than all of the tabs have
  // already been persisted via "BrowserClosing" or "CreateHistoricalGroup".
  // Ignore the subsequent tab closing notifications.
  LiveTabContext* context = client_->FindLiveTabContextForTab(live_tab);
  if (closing_contexts_.find(context) != closing_contexts_.end()) {
    return std::nullopt;
  }
  std::optional<tab_groups::TabGroupId> group =
      context ? context->GetTabGroupForTab(index) : std::nullopt;
  if (group.has_value() &&
      closing_groups_.find(group.value()) != closing_groups_.end()) {
    return std::nullopt;
  }

  // If a split is being closed, prevent individual tab restores from being
  // created.
  SessionID current_tab_id = live_tab->GetSessionID();
  for (const auto& [cached_id, cached_session_ids] : closing_split_tabs_) {
    if (cached_session_ids.contains(current_tab_id)) {
      return std::nullopt;
    }
  }

  // Save the Window as well as the Tab if this is the last tab of an app
  // browser to ensure the tab will reopen in the correct app window.
  if (context && context->GetTabCount() == 1 &&
      !context->GetAppName().empty()) {
    return BrowserClosing(context);
  }

  auto local_tab = std::make_unique<Tab>();
  PopulateTab(local_tab.get(), index, context, live_tab);
  if (local_tab->navigations.empty()) {
    return std::nullopt;
  }

  const SessionID id = local_tab->id;
  if (!AddEntry(std::move(local_tab), /*notify=*/true, /*to_front=*/true)) {
    return std::nullopt;
  }
  return id;
}

std::optional<SessionID> TabRestoreServiceHelper::BrowserClosing(
    LiveTabContext* context) {
  if (restoring_) {
    return std::nullopt;
  }

  closing_contexts_.insert(context);

  auto window = std::make_unique<Window>();
  window->window_type = context->GetWindowType();
  window->selected_tab_index = context->GetSelectedIndex();
  window->timestamp = TimeNow();
  window->app_name = context->GetAppName();
  window->bounds = context->GetRestoredBounds();
  window->show_state = context->GetRestoredState();
  window->workspace = context->GetWorkspace();
  window->user_title = context->GetUserTitle();
  window->extra_data = context->GetExtraDataForWindow();

  for (int tab_index = 0; tab_index < context->GetTabCount(); ++tab_index) {
    auto tab = std::make_unique<Tab>();
    PopulateTab(tab.get(), tab_index, context,
                context->GetLiveTabAt(tab_index));
    if (tab->navigations.empty()) {
      continue;
    }
    tab->browser_id = context->GetSessionID().id();

    MaybeAddGroup(window->tab_groups, *tab);
    MaybeAddSplit(window->split_tabs, *tab);

    if (tab->group.has_value()) {
      MaybeAddSplit(window->tab_groups.at(*tab->group)->split_tabs, *tab);
    }

    window->tabs.push_back(std::move(tab));
  }

  if (window->tabs.empty()) {
    // This can happen in tests.
    return std::nullopt;
  }

  window->selected_tab_index = std::min(
      static_cast<int>(window->tabs.size() - 1), window->selected_tab_index);
  const SessionID id = window->id;
  if (!AddEntry(std::move(window), /*notify=*/true, /*to_front=*/true)) {
    return std::nullopt;
  }
  return id;
}

void TabRestoreServiceHelper::BrowserClosed(LiveTabContext* context) {
  closing_contexts_.erase(context);
}

std::unique_ptr<tab_restore::Group>
TabRestoreServiceHelper::CreateHistoricalGroupImpl(
    LiveTabContext* context,
    const tab_groups::TabGroupId& id) {
  auto group = std::make_unique<Group>();
  group->group_id = id;
  group->saved_group_id = context->GetSavedTabGroupIdForGroup(id);
  group->visual_data = *context->GetVisualDataForGroup(id);
  group->browser_id = context->GetSessionID().id();
  group->timestamp = TimeNow();

  for (int tab_index = 0; tab_index < context->GetTabCount(); ++tab_index) {
    if (context->GetTabGroupForTab(tab_index) == id) {
      auto tab = std::make_unique<Tab>();
      PopulateTab(tab.get(), tab_index, context,
                  context->GetLiveTabAt(tab_index));
      if (!tab->navigations.empty()) {
        tab->browser_id = context->GetSessionID().id();
        MaybeAddSplit(group->split_tabs, *tab);
        group->tabs.push_back(std::move(tab));
      }
    }
  }

  return group;
}

std::optional<SessionID> TabRestoreServiceHelper::CreateHistoricalGroup(
    LiveTabContext* context,
    const tab_groups::TabGroupId& id) {
  if (restoring_ || (context && context->IsEphemeralTabGroup(id))) {
    return std::nullopt;
  }

  closing_groups_.insert(id);

  auto group = CreateHistoricalGroupImpl(context, id);
  if (group->tabs.empty()) {
    return std::nullopt;
  }
  const SessionID group_id = group->id;
  if (!AddEntry(std::move(group), /*notify=*/true, /*to_front=*/true)) {
    return std::nullopt;
  }
  return group_id;
}

void TabRestoreServiceHelper::CreateHistoricalSplit(
    LiveTabContext* context,
    const split_tabs::SplitTabId& id) {
  if (restoring_) {
    return;
  }

  std::vector<std::pair<int, LiveTab*>> split_tabs;
  for (int tab_index = 0; tab_index < context->GetTabCount(); ++tab_index) {
    if (context->GetSplitForTab(tab_index) == id) {
      LiveTab* live_tab = context->GetLiveTabAt(tab_index);
      closing_split_tabs_[id].insert(live_tab->GetSessionID());
      split_tabs.emplace_back(tab_index, live_tab);
    }
  }

  auto split = CreateHistoricalSplitImpl(context, id, split_tabs);

  if (split && split->tabs.size() == 2) {
    bool tab0_valid = ValidateTab(*split->tabs[0]);
    bool tab1_valid = ValidateTab(*split->tabs[1]);

    if (tab0_valid && tab1_valid) {
      AddEntry(std::move(split), true, true);
    } else if (tab0_valid) {
      AddEntry(std::move(split->tabs[0]), true, true);
    } else if (tab1_valid) {
      AddEntry(std::move(split->tabs[1]), true, true);
    } else {
      closing_split_tabs_.erase(id);
    }
  } else {
    // In the case of an error, clear the cache so that the history can proceed
    // normally.
    closing_split_tabs_.erase(id);
  }
}

void TabRestoreServiceHelper::GroupClosed(const tab_groups::TabGroupId& group) {
  UpdateClosedEntries(entries_, [&group](tab_restore::Tab& tab) {
    if (tab.ephemeral_group == group) {
      tab.ephemeral_group = std::nullopt;
      return true;
    }
    return false;
  });
  closing_groups_.erase(group);
}

void TabRestoreServiceHelper::GroupCloseStopped(
    const tab_groups::TabGroupId& group) {
  // TODO(crbug.com/40750891): Delete this function if the group entry was never
  // created, or adjust the group entry here to account for any unclosed tabs.

  closing_groups_.erase(group);
}

void TabRestoreServiceHelper::PromoteEphemeralTabGroup(
    const tab_groups::TabGroupId& group_id,
    const tab_groups::TabGroupVisualData& visual_data) {
  if (UpdateClosedEntries(entries_, [&](tab_restore::Tab& tab) {
        if (tab.ephemeral_group != group_id) {
          return false;
        }
        tab.ephemeral_group = std::nullopt;
        tab.group = group_id;
        tab.group_visual_data = visual_data;
        return true;
      })) {
    NotifyEntriesModified();
  }
}

void TabRestoreServiceHelper::UpdateSavedTabGroupId(
    const tab_groups::TabGroupId& group_id,
    const base::Uuid& saved_group_id) {
  auto update_tab = [&](tab_restore::Tab& tab) {
    if (tab.group != group_id || tab.saved_group_id == saved_group_id) {
      return false;
    }
    tab.saved_group_id = saved_group_id;
    return true;
  };
  auto update_group = [&](tab_restore::Group& group) {
    if (group.group_id != group_id || group.saved_group_id == saved_group_id) {
      return false;
    }
    group.saved_group_id = saved_group_id;
    return true;
  };
  if (UpdateClosedEntries(entries_, update_tab, update_group)) {
    NotifyEntriesModified();
  }
}

void TabRestoreServiceHelper::NotifyEntriesModified() {
  if (observer_) {
    observer_->OnEntriesModified();
  }
  // While restoring, RestoreEntryById() notifies once it has finished.
  if (!restoring_) {
    NotifyEntriesChanged();
  }
}

void TabRestoreServiceHelper::SplitClosed(const split_tabs::SplitTabId& id) {
  closing_split_tabs_.erase(id);
}

void TabRestoreServiceHelper::SplitCloseStopped(
    const split_tabs::SplitTabId& id) {
  closing_split_tabs_.erase(id);
}

std::unique_ptr<tab_restore::Split>
TabRestoreServiceHelper::CreateHistoricalSplitImpl(
    LiveTabContext* context,
    const split_tabs::SplitTabId& id,
    const std::vector<std::pair<int, LiveTab*>>& split_tabs) {
  if (split_tabs.size() != 2) {
    return nullptr;
  }

  auto split = std::make_unique<tab_restore::Split>();
  split->split_id = id;
  split->timestamp = TimeNow();

  const auto* visual_data = context->GetVisualDataForSplit(id);
  if (visual_data) {
    split->visual_data = *visual_data;
  }

  for (const auto& split_tab : split_tabs) {
    auto tab = std::make_unique<Tab>();
    PopulateTab(tab.get(), split_tab.first, context, split_tab.second);
    split->tabs.push_back(std::move(tab));
  }

  return split;
}

void TabRestoreServiceHelper::ClearEntries() {
  if (observer_) {
    observer_->OnClearEntries();
  }
  entries_.clear();
  NotifyEntriesChanged();
}

bool TabRestoreServiceHelper::DeleteFromTab(const DeletionPredicate& predicate,
                                            Tab* tab) {
  CHECK(ValidateTab(*tab));
  std::vector<SerializedNavigationEntry> new_navigations;
  int deleted_navigations_count = 0;
  for (size_t i = 0; i < tab->navigations.size(); i++) {
    SerializedNavigationEntry& navigation = tab->navigations[i];
    if (predicate.Run(navigation)) {
      // If the current navigation is deleted, remove this tab.
      if (static_cast<int>(i) == tab->current_navigation_index) {
        return true;
      }
      deleted_navigations_count++;
    } else {
      // Adjust indices according to number of deleted navigations.
      if (static_cast<int>(i) == tab->current_navigation_index) {
        tab->current_navigation_index -= deleted_navigations_count;
      }
      DCHECK_GE(navigation.index(), deleted_navigations_count);
      navigation.set_index(navigation.index() - deleted_navigations_count);
      new_navigations.push_back(std::move(navigation));
    }
  }
  tab->navigations = std::move(new_navigations);
  CHECK(tab->navigations.empty() || ValidateTab(*tab));
  return tab->navigations.empty();
}

bool TabRestoreServiceHelper::DeleteFromWindow(
    const DeletionPredicate& predicate,
    Window* window) {
  CHECK(ValidateWindow(*window));
  const bool empty = DeleteFromTabs(
      window->tabs,
      [&predicate](Tab* tab) { return DeleteFromTab(predicate, tab); },
      &window->selected_tab_index);
  CHECK(empty || ValidateWindow(*window));
  return empty;
}

bool TabRestoreServiceHelper::DeleteFromGroup(
    const DeletionPredicate& predicate,
    Group* group) {
  return DeleteFromTabs(group->tabs, [&predicate](Tab* tab) {
    return DeleteFromTab(predicate, tab);
  });
}

bool TabRestoreServiceHelper::DeleteFromSplit(
    const DeletionPredicate& predicate,
    Split* split,
    std::unique_ptr<Tab>& remaining_tab) {
  CHECK(ValidateSplit(*split));
  DCHECK_EQ(split->tabs.size(), 2u);
  bool leading_deleted = DeleteFromTab(predicate, split->tabs[0].get());
  bool trailing_deleted = DeleteFromTab(predicate, split->tabs[1].get());

  if (leading_deleted && trailing_deleted) {
    return true;
  }
  if (leading_deleted) {
    remaining_tab = std::move(split->tabs[1]);
  } else if (trailing_deleted) {
    remaining_tab = std::move(split->tabs[0]);
  }
  return false;
}

void TabRestoreServiceHelper::DeleteNavigationEntries(
    const DeletionPredicate& predicate) {
  Entries new_entries;
  for (std::unique_ptr<Entry>& entry : entries_) {
    switch (entry->type) {
      case tab_restore::Type::TAB: {
        Tab* tab = static_cast<Tab*>(entry.get());
        if (!DeleteFromTab(predicate, tab)) {
          new_entries.push_back(std::move(entry));
        }
        break;
      }
      case tab_restore::Type::WINDOW: {
        Window* window = static_cast<Window*>(entry.get());
        if (!DeleteFromWindow(predicate, window)) {
          // If only a single tab is left, just keep the tab.
          if (window->tabs.size() == 1u) {
            new_entries.push_back(std::move(window->tabs.front()));
          } else {
            new_entries.push_back(std::move(entry));
          }
        }
        break;
      }
      case tab_restore::Type::GROUP: {
        Group* group = static_cast<Group*>(entry.get());
        if (!DeleteFromGroup(predicate, group)) {
          new_entries.push_back(std::move(entry));
        }
        break;
      }
      case tab_restore::Type::SPLIT: {
        Split* split = static_cast<Split*>(entry.get());
        std::unique_ptr<Tab> remaining_tab;
        if (!DeleteFromSplit(predicate, split, remaining_tab)) {
          if (remaining_tab) {
            new_entries.push_back(std::move(remaining_tab));
          } else {
            new_entries.push_back(std::move(entry));
          }
        }
        break;
      }
    }
  }
  entries_ = std::move(new_entries);
  if (observer_) {
    observer_->OnNavigationEntriesDeleted();
  }
  NotifyEntriesChanged();
}

const TabRestoreService::Entries& TabRestoreServiceHelper::entries() const {
  return entries_;
}

void TabRestoreServiceHelper::RestoreMostRecentEntry(LiveTabContext* context) {
  if (!entries_.empty()) {
    RestoreEntryById(context, entries_.front()->id,
                     ui::mojom::WindowOpenDisposition::kUnknown);
  }
}

void TabRestoreServiceHelper::RemoveEntryById(SessionID id) {
  auto it = GetEntryIteratorById(id);
  if (it == entries_.end()) {
    return;
  }

  entries_.erase(it);
  NotifyEntriesChanged();
}

void TabRestoreServiceHelper::RemoveLeastRecentlyUsedEntries(
    int num_to_remove) {
  if (num_to_remove <= 0 || entries_.empty()) {
    return;
  }

  size_t count = std::min(entries_.size(), static_cast<size_t>(num_to_remove));
  auto start_it = std::prev(entries_.end(), count);
  entries_.erase(start_it, entries_.end());

  NotifyEntriesChanged();
}

LiveTabContext* TabRestoreServiceHelper::RestoreTabOrGroupFromWindow(
    Window& window,
    SessionID id,
    LiveTabContext* context,
    ui::mojom::WindowOpenDisposition disposition,
    std::vector<base::WeakPtr<LiveTab>>* live_tabs) {
  // 1. Determine if `id` corresponds to a tab. If so, restore the tab.
  bool found_tab_to_delete = false;
  SessionID::id_type restored_tab_browser_id;
  for (size_t tab_i = 0; tab_i < window.tabs.size() && !found_tab_to_delete;
       tab_i++) {
    const Tab& tab = *window.tabs[tab_i];
    if (!MatchesId(tab, id)) {
      continue;
    }

    // Restore the tab.
    restored_tab_browser_id = tab.browser_id;
    LiveTab* restored_tab = nullptr;
    context = RestoreTab(tab, context, disposition,
                         sessions::tab_restore::WINDOW, &restored_tab,
                         /*is_restoring_group_or_window=*/false);
    if (!context) {
      return nullptr;
    }
    if (restored_tab) {
      live_tabs->push_back(restored_tab->GetWeakPtr());
    }

    // Cleanup.
    std::optional<tab_groups::TabGroupId> group_id = tab.group;
    std::optional<split_tabs::SplitTabId> split_id = tab.split_id;
    window.tabs.erase(window.tabs.begin() + tab_i);

    if (group_id.has_value()) {
      auto other_tabs_in_group = std::find_if(
          window.tabs.begin(), window.tabs.end(), [&group_id](const auto& tab) {
            return tab->group.has_value() && tab->group.value() == group_id;
          });

      if (other_tabs_in_group == window.tabs.end()) {
        window.tab_groups.erase(group_id.value());
      }
    }

    if (split_id.has_value()) {
      auto other_tabs_in_split = std::find_if(
          window.tabs.begin(), window.tabs.end(), [&split_id](const auto& t) {
            return t->split_id.has_value() && t->split_id.value() == split_id;
          });

      if (other_tabs_in_split != window.tabs.end()) {
        (*other_tabs_in_split)->split_id = std::nullopt;
        (*other_tabs_in_split)->split_visual_data = std::nullopt;
        window.split_tabs.erase(split_id.value());
      }
    }

    if (!window.tabs.empty()) {
      // Adjust |selected_tab index| to keep the window in a valid state.
      if (static_cast<int>(tab_i) <= window.selected_tab_index) {
        window.selected_tab_index = std::max(0, window.selected_tab_index - 1);
      }
    }

    found_tab_to_delete = true;
  }

  // 2. Determine if `id` corresponds to a group if we haven't restored a tab
  // yet. If so, restore the group.
  if (!found_tab_to_delete) {
    for (auto& group_pair : window.tab_groups) {
      auto& group = group_pair.second;
      if (!MatchesId(*group, id)) {
        continue;
      }

      restored_tab_browser_id = group->browser_id;
      tab_groups::TabGroupId group_id = group->group_id;

      // Restore the grouped tabs that belong to `group_id`.
      LiveTabContext* destination = nullptr;
      const size_t initial_live_tab_count = live_tabs->size();
      for (size_t tab_i = 0; tab_i < window.tabs.size();) {
        const Tab& tab = *window.tabs[tab_i];
        if (!tab.group.has_value() || tab.group.value() != group_id) {
          tab_i++;
          continue;
        }

        // Restore the grouped tab.
        LiveTab* restored_tab = RestoreNextTab(
            tab, context, &destination, disposition, tab_restore::WINDOW,
            /*is_restoring_group_or_window=*/true);
        if (!destination) {
          return nullptr;
        }
        context = destination;
        if (restored_tab) {
          live_tabs->push_back(restored_tab->GetWeakPtr());
        }

        window.tabs.erase(window.tabs.begin() + tab_i);
      }

      if (live_tabs->size() == initial_live_tab_count) {
        AppendSavedGroupLiveTabs(context, group->saved_group_id, *live_tabs);
      }

      // Clean up.
      window.tab_groups.erase(group_id);

      if (!window.tabs.empty()) {
        // Adjust |selected_tab index| to keep the window in a valid state.
        if (window.selected_tab_index >= static_cast<int>(window.tabs.size())) {
          window.selected_tab_index =
              std::max(0, static_cast<int>(window.tabs.size() - 1));
        }
        UpdateTabBrowserIDs(restored_tab_browser_id, context->GetSessionID());
      }

      found_tab_to_delete = true;
      break;
    }
  }

  // 3. Determine if `id` corresponds to a split if we haven't restored a tab or
  // group yet. If so, restore the split.
  if (!found_tab_to_delete) {
    for (auto& split_pair : window.split_tabs) {
      auto& split = split_pair.second;
      if (!MatchesId(*split, id)) {
        continue;
      }

      split_tabs::SplitTabId split_id = split->split_id.value();

      std::vector<std::unique_ptr<Tab>> restored_split_tabs;
      std::map<SessionID, LiveTab*> restored_tab_map;
      std::map<split_tabs::SplitTabId, std::vector<raw_ptr<Tab>>>
          reconstruct_split_tabs;

      // Restore the split tabs that belong to `split_id`.
      LiveTabContext* destination = nullptr;
      for (size_t tab_i = 0; tab_i < window.tabs.size();) {
        const Tab& tab = *window.tabs[tab_i];
        if (!tab.split_id.has_value() || tab.split_id.value() != split_id) {
          tab_i++;
          continue;
        }

        restored_tab_browser_id = tab.browser_id;
        LiveTab* restored_tab = RestoreNextTab(
            tab, context, &destination, disposition, tab_restore::WINDOW,
            /*is_restoring_group_or_window=*/false);
        if (!destination) {
          return nullptr;
        }
        context = destination;
        if (restored_tab) {
          live_tabs->push_back(restored_tab->GetWeakPtr());
          restored_tab_map[tab.id] = restored_tab;
        }

        reconstruct_split_tabs[split_id].push_back(window.tabs[tab_i].get());
        restored_split_tabs.push_back(std::move(window.tabs[tab_i]));
        window.tabs.erase(window.tabs.begin() + tab_i);
      }

      ReconstructSplits(context, reconstruct_split_tabs, restored_tab_map);

      window.split_tabs.erase(split_id);

      if (!window.tabs.empty()) {
        if (window.selected_tab_index >= static_cast<int>(window.tabs.size())) {
          window.selected_tab_index =
              std::max(0, static_cast<int>(window.tabs.size() - 1));
        }
        UpdateTabBrowserIDs(restored_tab_browser_id, context->GetSessionID());
      }

      found_tab_to_delete = true;
      break;
    }
  }

  if (!window.tabs.empty() && found_tab_to_delete) {
    // Update the browser ID of the rest of the tabs in the window so if
    // any one is restored, it goes into the same window as the tab
    // being restored now.
    CHECK(ValidateWindow(window));
    UpdateTabBrowserIDs(restored_tab_browser_id, context->GetSessionID());
  }

  return context;
}

void TabRestoreServiceHelper::UpdateSavedGroupIDsForTabEntries(
    std::vector<std::unique_ptr<tab_restore::Tab>>& tabs,
    const std::map<tab_groups::TabGroupId, base::Uuid>& group_mapping) {
  for (auto& tab : tabs) {
    if (tab->group.has_value()) {
      if (auto it = group_mapping.find(*tab->group);
          it != group_mapping.end()) {
        tab->saved_group_id = it->second;
      }
    }
  }
}

std::map<tab_groups::TabGroupId, base::Uuid>
TabRestoreServiceHelper::CreateLocalSavedGroupIDMapping(
    const std::map<tab_groups::TabGroupId, std::unique_ptr<tab_restore::Group>>&
        groups) {
  std::map<tab_groups::TabGroupId, base::Uuid> group_mapping;

  for (const auto& [group_id, group] : groups) {
    if (group->saved_group_id.has_value()) {
      group_mapping[group_id] = group->saved_group_id.value();
    }
  }

  return group_mapping;
}

TabRestoreService::RestoreResult TabRestoreServiceHelper::RestoreEntryById(
    LiveTabContext* context,
    SessionID id,
    ui::mojom::WindowOpenDisposition disposition) {
  auto entry_iterator = GetEntryIteratorById(id);
  if (entry_iterator == entries_.end()) {
    return {};
  }

  // The restored tabs are tracked with WeakPtrs because restoring involves
  // deletion-capable calls (e.g. showing and activating browser windows) that
  // can synchronously close restored tabs, or even the window they were
  // restored into, before this method returns.
  std::vector<base::WeakPtr<LiveTab>> live_tabs;
  {
    base::AutoReset<bool> restoring_reset(&restoring_, true);
    auto& entry = **entry_iterator;
    const SessionID entry_id = entry.id;

    // Normally an entry's ID should match the ID that is being restored. If it
    // does not, then the entry is a window, group, or group within a window. In
    // these cases either a single tab or an entire group could be restored.
    // Reachable through OS-level menus like Mac > History.
    const bool entry_id_matches_restore_id = MatchesId(entry, id);
    bool remove_entry = entry_id_matches_restore_id;

    // |context| will be NULL in cases where one isn't already available (eg,
    // when invoked on Mac OS X with no windows open). In this case, create a
    // new browser into which we restore the tabs.
    const base::Time timestamp = entry.timestamp;
    const char* timing_histogram = nullptr;
    std::map<base::Uuid, tab_groups::TabGroupVisualData> group_visual_data;
    std::optional<tab_groups::TabGroupId> focused_group_to_restore;
    LiveTabContext* context_with_tab_to_close = nullptr;
    switch (entry.type) {
      case tab_restore::Type::TAB: {
        auto& tab = static_cast<const Tab&>(entry);

        LiveTab* restored_tab = nullptr;
        context =
            RestoreTab(tab, context, disposition, entry.type, &restored_tab,
                       /*is_restoring_group_or_window=*/false);
        if (!context) {
          return {.status = RestoreStatus::kWindowCreationFailed};
        }
        timing_histogram = "TabRestore.Tab.TimeBetweenClosedAndRestored";
        if (restored_tab) {
          live_tabs.push_back(restored_tab->GetWeakPtr());
        }
        break;
      }
      case tab_restore::Type::WINDOW: {
        LiveTabContext* current_context = context;
        auto& window = static_cast<Window&>(entry);
        timing_histogram = "TabRestore.Window.TimeBetweenClosedAndRestored";

        // In cases where restoring from a tab restore entry that was created
        // through session service, or in other cases, the tab objects saved
        // group information may be missing. Add it in before repopulating tabs.
        UpdateSavedGroupIDsForTabEntries(
            window.tabs, CreateLocalSavedGroupIDMapping(window.tab_groups));

        for (const auto& pair : window.tab_groups) {
          if (pair.second->saved_group_id) {
            group_visual_data[pair.second->saved_group_id.value()] =
                pair.second->visual_data;
          }
        }

        // When restoring a window, either the entire window can be restored, or
        // a single tab within it. If the entry's ID matches the one to restore,
        // or the entry corresponds to an application, then the entire window
        // will be restored.
        if (entry_id_matches_restore_id || !window.app_name.empty()) {
          context = client_->CreateLiveTabContext(
              context, window.window_type, window.app_name, window.bounds,
              window.show_state, window.workspace, window.user_title,
              window.extra_data);
          if (!context) {
            return {.status = RestoreStatus::kWindowCreationFailed};
          }

          CHECK(!window.tabs.empty());
          const int selected_tab_index =
              window.selected_tab_index >= 0 &&
                      window.selected_tab_index <
                          static_cast<int>(window.tabs.size())
                  ? window.selected_tab_index
                  : 0;
          const SessionID selected_tab_id = window.tabs[selected_tab_index]->id;

          std::map<SessionID, LiveTab*> restored_tab_map;
          std::map<split_tabs::SplitTabId, std::vector<raw_ptr<Tab>>>
              window_split_tabs;
          std::map<tab_groups::TabGroupId, std::vector<Tab*>> tabs_by_group;
          std::map<tab_groups::TabGroupId, bool> group_had_direct_restore;

          for (const auto& tab : window.tabs) {
            const bool select_tab = tab->id == selected_tab_id;
            LiveTab* restored_tab = context->AddRestoredTab(
                *tab.get(), context->GetTabCount(), select_tab,
                /*restored_from_group_or_window_context=*/true, entry.type);

            if (restored_tab) {
              client_->OnTabRestored(
                  tab->navigations.at(tab->current_navigation_index)
                      .virtual_url());
              live_tabs.push_back(restored_tab->GetWeakPtr());
              restored_tab_map[tab->id] = restored_tab;
              if (tab->group.has_value()) {
                group_had_direct_restore[tab->group.value()] = true;
              }
            }

            if (tab->split_id.has_value()) {
              window_split_tabs[tab->split_id.value()].push_back(tab.get());
            }
            if (tab->group.has_value()) {
              tabs_by_group[tab->group.value()].push_back(tab.get());
            }
          }

          for (const auto& [group_id, group_ptr] : window.tab_groups) {
            if (!group_had_direct_restore[group_id]) {
              AppendSavedGroupLiveTabs(context, group_ptr->saved_group_id,
                                       live_tabs);
            }
          }

          MapSavedGroupTabsToLiveTabs(context, window.tab_groups, tabs_by_group,
                                      restored_tab_map);

          ReconstructSplits(context, window_split_tabs, restored_tab_map);

          // Update all tabs to point to the correct context.
          if (auto browser_id = window.tabs[0]->browser_id) {
            UpdateTabBrowserIDs(browser_id, context->GetSessionID());
          }

          if (std::optional<tab_groups::TabGroupId> focused_group =
                  context->GetInitialFocusedTabGroup()) {
            auto it = window.tab_groups.find(*focused_group);
            if (it != window.tab_groups.end() &&
                it->second->saved_group_id.has_value()) {
              focused_group =
                  context->GetGroupIdForSavedGroup(*it->second->saved_group_id);
            }
            focused_group_to_restore = focused_group;
          }
        } else {
          // Restore a single entry from the window. It could be a single tab,
          // or an entire group.
          context = RestoreTabOrGroupFromWindow(window, id, context,
                                                disposition, &live_tabs);
          if (!context) {
            return {.status = RestoreStatus::kWindowCreationFailed};
          }
          remove_entry = window.tabs.empty();
        }

        if (disposition == ui::mojom::WindowOpenDisposition::kCurrentTab &&
            current_context != context) {
          context_with_tab_to_close = current_context;
        }
        break;
      }
      case tab_restore::Type::GROUP: {
        auto& group = static_cast<Group&>(entry);
        timing_histogram = "TabRestore.Group.TimeBetweenClosedAndRestored";

        // In cases where restoring from a tab restore entry that was created
        // through session service, or in other cases, the tab objects saved
        // group information may be missing. Add it in before repopulating tabs.
        if (group.saved_group_id.has_value()) {
          UpdateSavedGroupIDsForTabEntries(
              group.tabs, {{group.group_id, group.saved_group_id.value()}});
        }

        // When restoring a group, either the entire group can be restored, or a
        // single tab within it. If the entry's ID matches the one to restore,
        // then the entire group will be restored.
        if (entry_id_matches_restore_id) {
          std::map<SessionID, LiveTab*> restored_tab_map;
          std::map<split_tabs::SplitTabId, std::vector<raw_ptr<Tab>>>
              reconstruct_split_tabs;

          // |context| will be NULL in cases where one isn't already available
          // (eg, when invoked on Mac OS X with no windows open). In this case,
          // create a new browser into which we restore the group.
          if (!context ||
              disposition == ui::mojom::WindowOpenDisposition::kNewWindow) {
            context = CreateNormalContext(context);
            if (!context) {
              return {.status = RestoreStatus::kWindowCreationFailed};
            }
          }

          for (const auto& tab : group.tabs) {
            LiveTab* restored_tab = context->AddRestoredTab(
                *tab.get(), context->GetTabCount(),
                group.tabs[0]->id == tab->id,
                /*restored_from_group_or_window_context=*/true, entry.type);
            if (restored_tab) {
              live_tabs.push_back(restored_tab->GetWeakPtr());
              restored_tab_map[tab->id] = restored_tab;
            }
            if (tab->split_id.has_value()) {
              reconstruct_split_tabs[tab->split_id.value()].push_back(
                  tab.get());
            }
          }

          // Because saved tab groups handle the restore process, we need to
          // retrieve the LiveTab pointers from the local tab group.
          if (restored_tab_map.empty() && group.saved_group_id.has_value()) {
            MapSavedGroupTabsFromContext(
                context, group.saved_group_id, group.tabs,
                CollectContextGroupTabs(context), restored_tab_map);
            AppendSavedGroupLiveTabs(context, group.saved_group_id, live_tabs);
          }

          ReconstructSplits(context, reconstruct_split_tabs, restored_tab_map);
        } else {
          // 1. Restore a single tab from the group.
          auto it = std::find_if(group.tabs.begin(), group.tabs.end(),
                                 [id](const std::unique_ptr<Tab>& t) {
                                   return MatchesId(*t, id);
                                 });

          if (it != group.tabs.end()) {
            LiveTab* restored_tab = nullptr;
            context = RestoreTab(**it, context, disposition, entry.type,
                                 &restored_tab,
                                 /*is_restoring_group_or_window=*/false);
            if (!context) {
              return {.status = RestoreStatus::kWindowCreationFailed};
            }
            if (restored_tab) {
              live_tabs.push_back(restored_tab->GetWeakPtr());
            }
            CHECK(ValidateGroup(group));
            group.tabs.erase(it);
          } else {
            // 2. Restore a split view from the group.
            auto destination = RestoreSplitFromGroup(group, id, context,
                                                     disposition, live_tabs);
            if (!destination.has_value()) {
              return {.status = destination.error()};
            }
            context = *destination;
          }

          remove_entry = group.tabs.empty();
        }

        break;
      }
      case tab_restore::Type::SPLIT: {
        auto& split = static_cast<tab_restore::Split&>(entry);
        CHECK(ValidateSplit(split));
        CHECK_EQ(split.tabs.size(), 2u);

        if (entry_id_matches_restore_id) {
          LiveTab* restored_leading_tab = nullptr;
          context = RestoreTab(*split.tabs[0], context, disposition, entry.type,
                               &restored_leading_tab, false);
          if (!context) {
            return {.status = RestoreStatus::kWindowCreationFailed};
          }
          timing_histogram = "TabRestore.Split.TimeBetweenClosedAndRestored";
          if (restored_leading_tab) {
            live_tabs.push_back(restored_leading_tab->GetWeakPtr());
          }

          // Directly restore the trailing tab into the same context as the
          // leading tab to ensure that they remain unified in a single browser
          // window.
          LiveTab* restored_trailing_tab = context->AddRestoredTab(
              *split.tabs[1], context->GetTabCount(), false, false, entry.type);
          if (restored_trailing_tab && !split.tabs[1]->navigations.empty()) {
            int nav_index = std::clamp(
                split.tabs[1]->current_navigation_index, 0,
                static_cast<int>(split.tabs[1]->navigations.size() - 1));
            client_->OnTabRestored(
                split.tabs[1]->navigations.at(nav_index).virtual_url());
            live_tabs.push_back(restored_trailing_tab->GetWeakPtr());
          }

          if (restored_leading_tab && restored_trailing_tab &&
              split.split_id.has_value()) {
            context->ReconstructSplit(
                restored_leading_tab, restored_trailing_tab,
                split.split_id.value(), split.visual_data);
          }

        } else {
          std::unique_ptr<Tab> remaining_tab = RestoreOneTabFromSplit(
              split, id, &context, disposition, entry.type, live_tabs);
          if (!remaining_tab) {
            return {.status = RestoreStatus::kWindowCreationFailed};
          }

          auto split_it = GetEntryIteratorById(entry_id);
          if (split_it != entries_.end()) {
            *split_it = std::move(remaining_tab);
          }
        }

        break;
      }
    }

    // Applying group state or showing the window can re-enter the service.
    // Remove consumed entries first so readers never see an empty container.
    auto removed_entry =
        remove_entry ? GetEntryIteratorById(entry_id) : entries_.end();
    if (observer_) {
      observer_->OnRestoreEntryById(id, removed_entry);
    }
    const bool entry_removed = removed_entry != entries_.end();
    if (entry_removed) {
      entries_.erase(removed_entry);
    }

    for (const auto& [saved_id, visual_data] : group_visual_data) {
      if (auto group_id = context->GetGroupIdForSavedGroup(saved_id)) {
        context->SetVisualDataForGroup(*group_id, visual_data);
      }
    }
    if (focused_group_to_restore) {
      context->SetFocusedTabGroup(*focused_group_to_restore);
    }
    context->ShowBrowserWindow();
    if (context_with_tab_to_close &&
        context_with_tab_to_close->GetActiveLiveTab()) {
      context_with_tab_to_close->CloseTab();
    }

    if (timing_histogram) {
      RecordTimeBetweenClosedAndRestored(timing_histogram, timestamp,
                                         TimeNow());
    }
    if (entry_removed) {
      NotifyEntriesChanged();
    }
  }
  NotifyEntriesChanged();

  TabRestoreService::RestoreResult result{.status = RestoreStatus::kRestored};
  result.restored_tabs.reserve(live_tabs.size());
  for (const base::WeakPtr<LiveTab>& weak_tab : live_tabs) {
    if (weak_tab) {
      result.restored_tabs.push_back(weak_tab.get());
    }
  }
  return result;
}

bool TabRestoreServiceHelper::IsRestoring() const {
  return restoring_;
}

void TabRestoreServiceHelper::NotifyEntriesChanged() {
  for (auto& observer : observer_list_) {
    observer.TabRestoreServiceChanged(tab_restore_service_);
  }
}

void TabRestoreServiceHelper::NotifyLoaded() {
  for (auto& observer : observer_list_) {
    observer.TabRestoreServiceLoaded(tab_restore_service_);
  }
}

bool TabRestoreServiceHelper::AddEntry(std::unique_ptr<Entry> entry,
                                       bool notify,
                                       bool to_front) {
  if (!FilterEntry(*entry) || (entries_.size() >= kMaxEntries && !to_front)) {
    return false;
  }

  if (entry->type == sessions::tab_restore::GROUP) {
    auto& group = static_cast<Group&>(*entry.get());
    if (group.split_tabs.empty()) {
      for (const auto& tab : group.tabs) {
        MaybeAddSplit(group.split_tabs, *tab);
      }
    }
  } else if (entry->type == sessions::tab_restore::WINDOW) {
    auto& window = static_cast<Window&>(*entry.get());
    if (window.tab_groups.empty()) {
      // Creating the mapping here covers the cases where we close a browser
      // window and when restoring the last session on browser startup.
      for (const auto& tab : window.tabs) {
        MaybeAddGroup(window.tab_groups, *tab);
      }
    }
    if (window.split_tabs.empty()) {
      for (const auto& tab : window.tabs) {
        MaybeAddSplit(window.split_tabs, *tab);
      }
    }
  }

  if (to_front) {
    entries_.push_front(std::move(entry));
  } else {
    entries_.push_back(std::move(entry));
  }

  PruneEntries();

  if (notify) {
    NotifyEntriesChanged();
  }

  if (observer_) {
    observer_->OnAddEntry();
  }

  return true;
}

void TabRestoreServiceHelper::PruneEntries() {
  Entries new_entries;

  for (auto& entry : entries_) {
    if (FilterEntry(*entry) && new_entries.size() < kMaxEntries) {
      new_entries.push_back(std::move(entry));
    }
  }

  entries_ = std::move(new_entries);
}

TabRestoreService::Entries::iterator
TabRestoreServiceHelper::GetEntryIteratorById(SessionID id) {
  if (!id.is_valid()) {
    return entries_.end();
  }
  return std::ranges::find_if(entries_, [id](const auto& entry) {
    return EntryContainsId(*entry, id);
  });
}

bool TabRestoreServiceHelper::OnMemoryDump(
    const base::trace_event::MemoryDumpArgs& args,
    base::trace_event::ProcessMemoryDump* pmd) {
  using base::trace_event::MemoryAllocatorDump;

  const char* system_allocator_name =
      base::trace_event::MemoryDumpManager::GetInstance()
          ->system_allocator_pool_name();

  if (entries_.empty()) {
    return true;
  }

  std::string entries_dump_name =
      base::StringPrintf("tab_restore/service_helper_0x%" PRIXPTR "/entries",
                         reinterpret_cast<uintptr_t>(this));
  pmd->CreateAllocatorDump(entries_dump_name)
      ->AddScalar(MemoryAllocatorDump::kNameObjectCount,
                  MemoryAllocatorDump::kUnitsObjects, entries_.size());

  for (const auto& entry : entries_) {
    const char* type_string = "";
    switch (entry->type) {
      case tab_restore::Type::WINDOW:
        type_string = "window";
        break;
      case tab_restore::Type::TAB:
        type_string = "tab";
        break;
      case tab_restore::Type::GROUP:
        type_string = "group";
        break;
      case tab_restore::Type::SPLIT:
        type_string = "split";
        break;
    }

    std::string entry_dump_name = base::StringPrintf(
        "%s/%s_0x%" PRIXPTR, entries_dump_name.c_str(), type_string,
        reinterpret_cast<uintptr_t>(entry.get()));
    auto* entry_dump = pmd->CreateAllocatorDump(entry_dump_name);

    entry_dump->AddScalar(MemoryAllocatorDump::kNameSize,
                          MemoryAllocatorDump::kUnitsBytes,
                          entry->EstimateMemoryUsage());

    auto age = base::Time::Now() - entry->timestamp;
    entry_dump->AddScalar("age", MemoryAllocatorDump::kUnitsObjects,
                          age.InSeconds());

    if (system_allocator_name) {
      pmd->AddSuballocation(entry_dump->guid(), system_allocator_name);
    }
  }

  return true;
}

// static
bool TabRestoreServiceHelper::ValidateEntry(const Entry& entry) {
  switch (entry.type) {
    case tab_restore::Type::TAB:
      return ValidateTab(static_cast<const Tab&>(entry));
    case tab_restore::Type::WINDOW:
      return ValidateWindow(static_cast<const Window&>(entry));
    case tab_restore::Type::GROUP:
      return ValidateGroup(static_cast<const Group&>(entry));
    case tab_restore::Type::SPLIT:
      return ValidateSplit(static_cast<const Split&>(entry));
  }
  NOTREACHED();
}

void TabRestoreServiceHelper::PopulateTab(Tab* tab,
                                          int index,
                                          LiveTabContext* context,
                                          LiveTab* live_tab) {
  tab->current_navigation_index = 0;
  if (!live_tab->IsInitialBlankNavigation() && live_tab->GetEntryCount() > 0) {
    AddSerializedNavigationEntries(
        live_tab, AddBehavior::kCurrentAndPreceedingEntries, tab->navigations);
    if (!tab->navigations.empty()) {
      tab->current_navigation_index =
          static_cast<int>(tab->navigations.size()) - 1;
    }
    AddSerializedNavigationEntries(
        live_tab, AddBehavior::kEntriesFollowingCurrentEntry, tab->navigations);
  }

  tab->timestamp = TimeNow();
  tab->tabstrip_index = index;
  tab->extension_app_id = client_->GetExtensionAppIDForTab(live_tab);
  tab->user_agent_override = live_tab->GetUserAgentOverride();
  tab->platform_data = live_tab->GetPlatformSpecificTabData();

  // Delegate may be NULL during unit tests.
  if (context) {
    tab->browser_id = context->GetSessionID().id();
    tab->pinned = context->IsTabPinned(tab->tabstrip_index);
    tab->split_id = context->GetSplitForTab(tab->tabstrip_index);

    if (tab->split_id.has_value()) {
      const auto* visual_data =
          context->GetVisualDataForSplit(tab->split_id.value());
      if (visual_data) {
        tab->split_visual_data = *visual_data;
      }
    }

    const std::optional<tab_groups::TabGroupId> group =
        context->GetTabGroupForTab(tab->tabstrip_index);
    if (group.has_value()) {
      if (context->IsEphemeralTabGroup(*group)) {
        if (!closing_contexts_.contains(context)) {
          tab->ephemeral_group = group;
        }
      } else {
        tab->group = group;
        tab->saved_group_id = context->GetSavedTabGroupIdForGroup(*group);
        tab->group_visual_data = *context->GetVisualDataForGroup(*group);
      }

      if (tab->group.has_value() || tab->ephemeral_group.has_value()) {
        // Counted rather than derived from the group's first index, which stays
        // correct while the group is non-contiguous, e.g. mid-drag.
        int index_in_group = 0;
        for (int i = 0; i < tab->tabstrip_index; ++i) {
          if (context->GetTabGroupForTab(i) == group) {
            ++index_in_group;
          }
        }
        tab->index_in_group = index_in_group;
      }
    }

    tab->extra_data = context->GetExtraDataForTab(tab->tabstrip_index);
  }
}

LiveTabContext* TabRestoreServiceHelper::CreateNormalContext(
    LiveTabContext* context) {
  return client_->CreateLiveTabContext(
      context, SessionWindow::TYPE_NORMAL, std::string(), gfx::Rect(),
      ui::mojom::WindowShowState::kNormal, std::string(), std::string(),
      std::map<std::string, std::string>());
}

LiveTabContext* TabRestoreServiceHelper::RestoreTab(
    const Tab& tab,
    LiveTabContext* context,
    ui::mojom::WindowOpenDisposition disposition,
    sessions::tab_restore::Type session_restore_type,
    LiveTab** live_tab,
    bool is_restoring_group_or_window) {
  LiveTab* restored_tab;
  if (disposition == ui::mojom::WindowOpenDisposition::kCurrentTab && context) {
    restored_tab = context->ReplaceRestoredTab(tab);
    client_->OnTabRestored(
        tab.navigations.at(tab.current_navigation_index).virtual_url());
  } else {
    // With no explicit disposition, restore to the original browser or
    // recreate it. If creation is rejected, keep the entry for retry rather
    // than silently moving it into the caller's window.
    if (disposition == ui::mojom::WindowOpenDisposition::kUnknown &&
        tab.browser_id) {
      context = client_->FindLiveTabContextWithID(
          SessionID::FromSerializedValue(tab.browser_id));
    }

    // Restore a grouped tab into its original group, even if the group has
    // since been moved to a different context. If the original group doesn't
    // exist any more, fall back to using the tab's original browser.
    const std::optional<tab_groups::TabGroupId> group =
        tab.group.has_value() ? tab.group : tab.ephemeral_group;
    if (group.has_value()) {
      // TODO: This needs to look at the saved id.
      LiveTabContext* group_context =
          client_->FindLiveTabContextWithGroup(group.value());
      if (group_context) {
        context = group_context;
      }
    }

    int tab_index = -1;

    // |context| will be NULL in cases where one isn't already available (eg,
    // when invoked on Mac OS X with no windows open). In this case, create a
    // new browser into which we restore the tabs.
    if (context &&
        disposition != ui::mojom::WindowOpenDisposition::kNewWindow) {
      tab_index = tab.tabstrip_index;
    } else {
      context = CreateNormalContext(context);
      if (!context) {
        return nullptr;
      }
      if (tab.browser_id) {
        UpdateTabBrowserIDs(tab.browser_id, context->GetSessionID());
      }
    }

    restored_tab =
        AddTabToContext(tab, *context, tab_index, disposition,
                        session_restore_type, is_restoring_group_or_window);
  }

  if (live_tab) {
    *live_tab = restored_tab;
  }

  return context;
}

LiveTab* TabRestoreServiceHelper::RestoreNextTab(
    const Tab& tab,
    LiveTabContext* initial_context,
    LiveTabContext** destination,
    ui::mojom::WindowOpenDisposition disposition,
    tab_restore::Type type,
    bool is_restoring_group_or_window) {
  if (*destination) {
    return AddTabToContext(tab, **destination, tab.tabstrip_index, disposition,
                           type, is_restoring_group_or_window);
  }
  LiveTab* restored_tab = nullptr;
  *destination = RestoreTab(tab, initial_context, disposition, type,
                            &restored_tab, is_restoring_group_or_window);
  return restored_tab;
}

LiveTab* TabRestoreServiceHelper::AddTabToContext(
    const Tab& tab,
    LiveTabContext& context,
    int index,
    ui::mojom::WindowOpenDisposition disposition,
    tab_restore::Type type,
    bool is_restoring_group_or_window) {
  if (index < 0 || index > context.GetTabCount() ||
      disposition != ui::mojom::WindowOpenDisposition::kUnknown) {
    index = context.GetTabCount();
  }
  LiveTab* restored_tab = context.AddRestoredTab(
      tab, index,
      disposition != ui::mojom::WindowOpenDisposition::kNewBackgroundTab,
      is_restoring_group_or_window, type);
  client_->OnTabRestored(
      tab.navigations.at(tab.current_navigation_index).virtual_url());
  return restored_tab;
}

std::unique_ptr<tab_restore::Tab>
TabRestoreServiceHelper::RestoreOneTabFromSplit(
    Split& split,
    SessionID id,
    LiveTabContext** context,
    ui::mojom::WindowOpenDisposition disposition,
    tab_restore::Type session_restore_type,
    std::vector<base::WeakPtr<LiveTab>>& live_tabs) {
  for (size_t i = 0; i < split.tabs.size(); i++) {
    const Tab& tab = *split.tabs[i];
    if (MatchesId(tab, id)) {
      LiveTab* restored_tab = nullptr;
      *context =
          RestoreTab(tab, *context, disposition, session_restore_type,
                     &restored_tab, /*is_restoring_group_or_window=*/false);
      if (!*context) {
        return nullptr;
      }
      if (restored_tab) {
        live_tabs.push_back(restored_tab->GetWeakPtr());
      }

      // Extract the remaining tab, remove split association, and return it.
      std::unique_ptr<Tab> remaining_tab = std::move(split.tabs[1 - i]);
      remaining_tab->split_id = std::nullopt;
      remaining_tab->split_visual_data = std::nullopt;
      return remaining_tab;
    }
  }
  return nullptr;
}

base::expected<LiveTabContext*, RestoreStatus>
TabRestoreServiceHelper::RestoreSplitFromGroup(
    Group& group,
    SessionID id,
    LiveTabContext* context,
    ui::mojom::WindowOpenDisposition disposition,
    std::vector<base::WeakPtr<LiveTab>>& live_tabs) {
  for (auto& split_pair : group.split_tabs) {
    auto& split = split_pair.second;
    if (!MatchesId(*split, id)) {
      continue;
    }

    split_tabs::SplitTabId split_id = split->split_id.value();
    std::map<SessionID, LiveTab*> restored_tab_map;
    std::map<split_tabs::SplitTabId, std::vector<raw_ptr<Tab>>>
        reconstruct_split_tabs;

    LiveTabContext* destination = nullptr;
    for (const auto& tab_i : group.tabs) {
      const Tab& tab = *tab_i;
      if (tab.split_id.has_value() && tab.split_id.value() == split_id) {
        // `is_restoring_group_or_window` is false here so that we can perform
        // individual tab restoration while recreating the group.
        LiveTab* restored_tab = RestoreNextTab(
            tab, context, &destination, disposition, tab_restore::GROUP,
            /*is_restoring_group_or_window=*/false);
        if (!destination) {
          return base::unexpected(RestoreStatus::kWindowCreationFailed);
        }
        if (restored_tab) {
          live_tabs.push_back(restored_tab->GetWeakPtr());
          restored_tab_map[tab.id] = restored_tab;
        }
        reconstruct_split_tabs[split_id].push_back(tab_i.get());
      }
    }

    if (!destination) {
      return base::unexpected(RestoreStatus::kEntryNotFound);
    }
    ReconstructSplits(destination, reconstruct_split_tabs, restored_tab_map);

    // Explicitly clear raw_ptrs before deleting the Tab unique_ptrs
    reconstruct_split_tabs.clear();
    group.split_tabs.erase(split_id);

    std::erase_if(group.tabs, [&split_id](const std::unique_ptr<Tab>& t) {
      return t->split_id.has_value() && t->split_id.value() == split_id;
    });

    return destination;
  }
  return base::unexpected(RestoreStatus::kEntryNotFound);
}

bool TabRestoreServiceHelper::ValidateTab(const Tab& tab) {
  return !tab.navigations.empty() &&
         static_cast<size_t>(tab.current_navigation_index) <
             tab.navigations.size();
}

bool TabRestoreServiceHelper::ValidateWindow(const Window& window) {
  if (static_cast<size_t>(window.selected_tab_index) >= window.tabs.size()) {
    return false;
  }

  for (const auto& tab : window.tabs) {
    if (!ValidateTab(*tab)) {
      return false;
    }
  }

  return true;
}

bool TabRestoreServiceHelper::ValidateGroup(const Group& group) {
  for (const auto& tab : group.tabs) {
    if (!ValidateTab(*tab)) {
      return false;
    }
  }

  return true;
}

bool TabRestoreServiceHelper::ValidateSplit(const Split& split) {
  if (split.tabs.size() != 2) {
    return false;
  }
  return split.tabs[0] && split.tabs[1] && ValidateTab(*split.tabs[0]) &&
         ValidateTab(*split.tabs[1]);
}

bool TabRestoreServiceHelper::IsTabInteresting(const Tab& tab) {
  if (tab.navigations.empty()) {
    return false;
  }

  if (tab.navigations.size() > 1) {
    return true;
  }

  return tab.pinned ||
         tab.navigations.at(0).virtual_url() != client_->GetNewTabURL();
}

bool TabRestoreServiceHelper::IsWindowInteresting(const Window& window) {
  if (window.tabs.empty()) {
    return false;
  }

  if (window.tabs.size() > 1) {
    return true;
  }

  return IsTabInteresting(*window.tabs[0]);
}

bool TabRestoreServiceHelper::IsGroupInteresting(const Group& group) {
  return !group.tabs.empty();
}

bool TabRestoreServiceHelper::IsSplitInteresting(const Split& split) {
  if (split.tabs.size() != 2) {
    return false;
  }
  return (split.tabs[0] && IsTabInteresting(*split.tabs[0])) ||
         (split.tabs[1] && IsTabInteresting(*split.tabs[1]));
}

bool TabRestoreServiceHelper::FilterEntry(const Entry& entry) {
  if (!ValidateEntry(entry)) {
    return false;
  }

  switch (entry.type) {
    case tab_restore::Type::TAB:
      return IsTabInteresting(static_cast<const Tab&>(entry));
    case tab_restore::Type::WINDOW:
      return IsWindowInteresting(static_cast<const Window&>(entry));
    case tab_restore::Type::GROUP:
      return IsGroupInteresting(static_cast<const Group&>(entry));
    case tab_restore::Type::SPLIT:
      return IsSplitInteresting(static_cast<const Split&>(entry));
  }
  NOTREACHED();
}

void TabRestoreServiceHelper::UpdateTabBrowserIDs(SessionID::id_type old_id,
                                                  SessionID new_id) {
  for (const auto& entry : entries_) {
    if (entry->type == tab_restore::Type::TAB) {
      auto& tab = static_cast<Tab&>(*entry);
      if (tab.browser_id == old_id) {
        tab.browser_id = new_id.id();
      }
    } else if (entry->type == tab_restore::WINDOW) {
      auto& window = static_cast<Window&>(*entry);
      for (auto& tab : window.tabs) {
        tab->browser_id = new_id.id();
      }

      for (auto& group_pair : window.tab_groups) {
        Group& group = *group_pair.second.get();
        group.browser_id = new_id.id();
      }
    }
  }
}

base::Time TabRestoreServiceHelper::TimeNow() const {
  return time_factory_ ? time_factory_->TimeNow() : base::Time::Now();
}

}  // namespace sessions
