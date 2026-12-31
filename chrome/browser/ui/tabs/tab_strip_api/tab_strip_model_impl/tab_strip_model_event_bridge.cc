// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/tabs/tab_strip_api/tab_strip_model_impl/tab_strip_model_event_bridge.h"

#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "base/functional/bind.h"
#include "base/notimplemented.h"
#include "chrome/browser/tab_list/tab_removed_reason.h"
#include "chrome/browser/ui/tabs/tab_change_type.h"
#include "chrome/browser/ui/tabs/tab_strip_api/tab_strip_model_impl/converters/event_transformation.h"
#include "chrome/browser/ui/tabs/tab_strip_api/tab_strip_model_impl/tab_data_event_bridge.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/web_applications/web_app_tabbed_utils.h"
#include "components/browser_apis/tab_strip/tab_strip_api_events.mojom.h"
#include "components/browser_apis/tab_strip/types/path.h"
#include "components/split_tabs/split_tab_id.h"
#include "components/tabs/public/tab_collection.h"
#include "components/tabs/public/tab_interface.h"

namespace tabs_api::tab_strip_model {

namespace {

events::Event CloneEvent(const events::Event& event) {
  return std::visit([](const auto& e) -> events::Event { return e.Clone(); },
                    event);
}

}  // namespace

class TabStripModelEventBridge::ScopedEventBatch {
 public:
  explicit ScopedEventBatch(TabStripModelEventBridge& bridge)
      : bridge_(bridge) {
    ++bridge_->event_batch_depth_;
  }
  ScopedEventBatch(const ScopedEventBatch&) = delete;
  ScopedEventBatch& operator=(const ScopedEventBatch&) = delete;
  ~ScopedEventBatch() {
    --bridge_->event_batch_depth_;
    if (bridge_->event_batch_depth_ == 0 &&
        !bridge_->batching_unsplit_removal_) {
      bridge_->FlushPendingEvents();
    }
  }

 private:
  raw_ref<TabStripModelEventBridge> bridge_;
};

TabStripModelEventBridge::TabStripModelEventBridge(
    TabStripModelAdapterImpl& tab_strip_model_adapter)
    : tab_strip_model_adapter_(tab_strip_model_adapter),
      tab_data_event_bridge_(std::make_unique<TabDataEventBridge>(
          tab_strip_model_adapter,
          base::BindRepeating(&TabStripModelEventBridge::MaybeNotify,
                              base::Unretained(this)))) {
  tab_strip_model_adapter_->AddModelObserver(this);
  tab_strip_model_adapter_->AddCollectionObserver(this);
}

TabStripModelEventBridge::~TabStripModelEventBridge() {
  tab_data_event_bridge_.reset();
  tab_strip_model_adapter_->RemoveModelObserver(this);
  tab_strip_model_adapter_->RemoveCollectionObserver(this);
  pending_events_.clear();
  pending_unsplit_splits_.clear();
  batching_unsplit_removal_ = false;
  event_batch_depth_ = 0;
  tab_strip_model_adapter_->SetClosingAll(false);
}

void TabStripModelEventBridge::AddObserver(events::EventObserver* observer) {
  observers_.AddObserver(observer);
}

void TabStripModelEventBridge::RemoveObserver(events::EventObserver* observer) {
  observers_.RemoveObserver(observer);
}

TabUnderlineState TabStripModelEventBridge::GetTabUnderlineState(
    tabs::TabHandle tab) const {
  return tab_data_event_bridge_->GetTabUnderlineState(tab);
}

glic::TabUnderlineController::UiDelegate*
TabStripModelEventBridge::GetTabUnderlineUiDelegateForTesting(
    tabs::TabHandle tab) const {
  return tab_data_event_bridge_->GetTabUnderlineUiDelegateForTesting(tab);
}

void TabStripModelEventBridge::MaybeNotify(mojom::OnDataChangedEventPtr event) {
  if (event) {
    Notify(std::move(event));
  }
}

void TabStripModelEventBridge::Notify(events::Event event) {
  if (batching_unsplit_removal_ || event_batch_depth_ > 0) {
    pending_events_.push_back(std::move(event));
    return;
  }
  for (auto& observer : observers_) {
    observer.OnEvent(CloneEvent(event));
  }
}

void TabStripModelEventBridge::Notify(std::vector<events::Event> events) {
  if (events.empty()) {
    return;
  }
  ScopedEventBatch batch(*this);
  for (auto& event : events) {
    Notify(std::move(event));
  }
}

void TabStripModelEventBridge::FlushPendingEvents() {
  std::vector<events::Event> batch = std::move(pending_events_);
  pending_events_.clear();
  if (batch.empty()) {
    return;
  }
  if (batch.size() == 1) {
    for (auto& observer : observers_) {
      observer.OnEvent(CloneEvent(batch[0]));
    }
    return;
  }
  for (auto& observer : observers_) {
    std::vector<events::Event> cloned;
    cloned.reserve(batch.size());
    for (const auto& event : batch) {
      cloned.push_back(CloneEvent(event));
    }
    observer.OnEvents(std::move(cloned));
  }
}

void TabStripModelEventBridge::OnChildrenAdded(
    const tabs::TabCollection::Position& position,
    const tabs::TabCollectionNodes& handles,
    bool insert_from_detached) {
  ScopedEventBatch batch(*this);
  int added_tab_count = 0;
  for (const auto& handle : handles) {
    if (const auto* tab_handle_ptr = std::get_if<tabs::TabHandle>(&handle)) {
      if (!tab_handle_ptr->Get()) {
        continue;
      }
      ++added_tab_count;
      tab_data_event_bridge_->ObserveTab(*tab_handle_ptr);
      Notify(events::ToEvent(*tab_handle_ptr, position,
                             *tab_strip_model_adapter_));
    } else if (const auto* collection_handle_ptr =
                   std::get_if<tabs::TabCollectionHandle>(&handle)) {
      const tabs::TabCollection* collection = collection_handle_ptr->Get();
      if (!collection) {
        continue;
      }
      if (insert_from_detached) {
        added_tab_count += static_cast<int>(collection->TabCountRecursive());
        tab_data_event_bridge_->ObserveCollectionTabs(*collection_handle_ptr);
      }
      Notify(events::ToEvent(
          *collection_handle_ptr, position, *tab_strip_model_adapter_,
          insert_from_detached ? tab_strip_model_adapter_->GetCollectionSubtree(
                                     *collection_handle_ptr)
                               : nullptr));
    }
  }
  const TabStripModel* tab_strip_model =
      tab_strip_model_adapter_->tab_strip_model();
  const int prev_count = tab_strip_model->count() - added_tab_count;
  // In a tabbed web app, a pinned home tab is closable only while it is the
  // sole tab (count == 1). Refresh its `can_close` flag when count grows
  // past 1.
  if (prev_count == 1 && tab_strip_model->count() > 1 &&
      web_app::HasPinnedHomeTab(tab_strip_model)) {
    MaybeNotify(events::ToCanCloseChangedEvent(
        *tab_strip_model_adapter_,
        tab_strip_model->GetTabAtIndex(0)->GetHandle()));
  }
}

void TabStripModelEventBridge::OnChildrenRemoved(
    const tabs::TabCollection::Position& position,
    const tabs::TabCollectionNodes& handles,
    bool remove_for_detach) {
  std::vector<events::ClosedNodeInfo> closed_collections;
  const mojom::NodeCloseReason reason = remove_for_detach
                                            ? mojom::NodeCloseReason::kDetached
                                            : mojom::NodeCloseReason::kClosed;
  for (const auto& handle : handles) {
    // We only forward TabCollectionHandles because tab removal events do not
    // bubble up to the root when their parent collection is detached from the
    // tree (e.g. closing the last tab in a group removes the group first).
    // Tab removals are instead handled via OnTabStripModelChanged.
    if (const auto* collection_handle =
            std::get_if<tabs::TabCollectionHandle>(&handle)) {
      pending_unsplit_splits_.erase(*collection_handle);
      closed_collections.push_back({*collection_handle, reason});
    }
  }
  if (!closed_collections.empty()) {
    Notify(events::ToEvent(closed_collections));
  }
}

void TabStripModelEventBridge::OnChildMoved(
    const tabs::TabCollection::Position& to_position,
    const NodeData& node_data) {
  ScopedEventBatch batch(*this);
  const tabs::TabCollection::Position& from_position = node_data.position;
  const tabs::TabCollection::NodeHandle node_handle = node_data.handle;
  auto it = pending_unsplit_splits_.find(from_position.parent_handle);
  std::optional<Path> from_path_override;
  if (it != pending_unsplit_splits_.end()) {
    from_path_override = it->second;
  }

  Notify(events::ToEvent(to_position, from_position, node_handle,
                         *tab_strip_model_adapter_,
                         std::move(from_path_override)));

  // Moves into/out of groups or splits and reorders within a split affect
  // tabs::GetAccessibleTabLabel() (group title, Left/Right or Top/Bottom view).
  if (const auto* tab_handle = std::get_if<tabs::TabHandle>(&node_handle)) {
    tab_data_event_bridge_->MaybeNotifyAccessibleNameChanged(*tab_handle);
    if (const tabs::TabCollection* to_parent = to_position.parent_handle.Get();
        to_parent && to_parent->type() == tabs::TabCollection::Type::SPLIT) {
      tab_data_event_bridge_->NotifyCollectionAccessibleNamesChanged(
          to_parent, /*exclude=*/*tab_handle);
    }
  } else if (const auto* collection_handle =
                 std::get_if<tabs::TabCollectionHandle>(&node_handle)) {
    tab_data_event_bridge_->NotifyCollectionAccessibleNamesChanged(
        collection_handle->Get());
  }
}

void TabStripModelEventBridge::OnTabWillBeRemoved(tabs::TabHandle tab) {
  tabs::TabInterface* tab_ptr = tab.Get();
  if (!tab_ptr) {
    return;
  }
  const std::optional<split_tabs::SplitTabId> split_id = tab_ptr->GetSplit();
  if (!split_id.has_value()) {
    return;
  }
  const tabs::TabCollectionHandle split_handle =
      tab_strip_model_adapter_->GetCollectionHandleForSplitTabId(
          split_id.value());
  const tabs::TabCollection* split_collection = split_handle.Get();
  if (split_collection &&
      split_collection->type() == tabs::TabCollection::Type::SPLIT &&
      split_collection->TabCountRecursive() == 2) {
    pending_unsplit_splits_.emplace(
        split_handle,
        tab_strip_model_adapter_->GetPathForCollection(split_handle));
    batching_unsplit_removal_ = true;
  }
}

void TabStripModelEventBridge::OnTabStripModelChanged(
    TabStripModel* tab_strip_model,
    const TabStripModelChange& change,
    const TabStripSelectionChange& selection) {
  ScopedEventBatch batch(*this);
  if (change.type() == TabStripModelChange::Type::kRemoved) {
    pending_unsplit_splits_.clear();
    const TabStripModelChange::Remove* remove = change.GetRemove();
    std::vector<events::ClosedNodeInfo> removed_nodes;
    removed_nodes.reserve(remove->contents.size());
    for (const auto& contents : remove->contents) {
      const tabs::TabHandle handle = contents.tab->GetHandle();
      tab_data_event_bridge_->UnobserveTab(handle);
      const mojom::NodeCloseReason reason =
          TabRemoveReasonUtils::WillDeleteTab(contents.remove_reason)
              ? mojom::NodeCloseReason::kClosed
              : mojom::NodeCloseReason::kDetached;
      removed_nodes.push_back({handle, reason});
    }
    if (!removed_nodes.empty()) {
      Notify(events::ToEvent(removed_nodes));
    }
    // When closing tabs leaves a tabbed web app's pinned home tab as the sole
    // remaining tab, its `can_close` flag flips back to true.
    if (!tab_strip_model_adapter_->IsClosingAll() &&
        tab_strip_model->count() == 1 &&
        web_app::HasPinnedHomeTab(tab_strip_model)) {
      MaybeNotify(events::ToCanCloseChangedEvent(
          *tab_strip_model_adapter_,
          tab_strip_model->GetTabAtIndex(0)->GetHandle()));
    }
  }
  // Avoid listening to add and move changes as this is handled by the
  // TabCollection observation methods.
  if (change.type() == TabStripModelChange::Type::kReplaced) {
    const TabStripModelChange::Replace* replace = change.GetReplace();
    if (replace->tab) {
      tab_data_event_bridge_->HandleTabReplaced(replace->tab->GetHandle());
    }
  }

  if (selection.active_tab_changed() || selection.selection_changed()) {
    Notify(events::ToEvent(selection, *tab_strip_model_adapter_));
  }

  if (change.type() == TabStripModelChange::Type::kRemoved &&
      batching_unsplit_removal_) {
    batching_unsplit_removal_ = false;
    pending_unsplit_splits_.clear();
  }
}

void TabStripModelEventBridge::OnTabChanged(tabs::TabHandle tab,
                                            TabChangeType change_type) {
  if (change_type == TabChangeType::kResourceUsageOnly) {
    tab_data_event_bridge_->MaybeNotifyAccessibleNameChanged(tab);
  }
}

void TabStripModelEventBridge::OnTabBlockedStateChanged(tabs::TabHandle tab) {}

void TabStripModelEventBridge::OnTabGroupChanged(const TabGroupChange& change) {
  if (change.type == TabGroupChange::Type::kEditorOpened) {
    NOTIMPLEMENTED();
    return;
  }

  if (change.type == TabGroupChange::Type::kVisualsChanged) {
    ScopedEventBatch batch(*this);
    Notify(events::ToEvent(change, *tab_strip_model_adapter_));
    tab_data_event_bridge_->NotifyCollectionAccessibleNamesChanged(
        tab_strip_model_adapter_->GetCollectionHandleForTabGroupId(change.group)
            .Get());
    return;
  }
}

void TabStripModelEventBridge::OnSplitTabChanged(const SplitTabChange& change) {
  if (change.type == SplitTabChange::Type::kVisualsChanged) {
    ScopedEventBatch batch(*this);
    Notify(events::ToEvent(change, *tab_strip_model_adapter_));
    tab_data_event_bridge_->NotifyCollectionAccessibleNamesChanged(
        tab_strip_model_adapter_
            ->GetCollectionHandleForSplitTabId(change.split_id)
            .Get());
  }
}

void TabStripModelEventBridge::WillCloseAllTabs(
    TabStripModel* tab_strip_model) {
  if (tab_strip_model_adapter_->IsClosingAll()) {
    return;
  }
  tab_strip_model_adapter_->SetClosingAll(true);
  Notify(events::ToTabStripChangedEvent(*tab_strip_model_adapter_,
                                        /*is_closing=*/true));
}

void TabStripModelEventBridge::CloseAllTabsStopped(
    TabStripModel* tab_strip_model,
    CloseAllStoppedReason reason) {
  if (!tab_strip_model_adapter_->IsClosingAll()) {
    return;
  }
  ScopedEventBatch batch(*this);
  tab_strip_model_adapter_->SetClosingAll(false);
  Notify(events::ToTabStripChangedEvent(*tab_strip_model_adapter_,
                                        /*is_closing=*/false));
  // If close-all removed other tabs and was canceled leaving only a tabbed web
  // app's pinned home tab, kRemoved suppressed its `can_close` update while
  // IsClosingAll() was true.
  if (reason == kCloseAllCanceled && tab_strip_model->count() == 1 &&
      web_app::HasPinnedHomeTab(tab_strip_model)) {
    MaybeNotify(events::ToCanCloseChangedEvent(
        *tab_strip_model_adapter_,
        tab_strip_model->GetTabAtIndex(0)->GetHandle()));
  }
}

void TabStripModelEventBridge::NotifyFaviconsChanged(
    bool default_favicons_only) {
  Notify(events::ToFaviconChangedEvents(*tab_strip_model_adapter_,
                                        default_favicons_only));
}

}  // namespace tabs_api::tab_strip_model
