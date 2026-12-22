// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/tabs/tab_strip_api/tab_strip_model_impl/tab_strip_model_adapter_impl.h"

#include "base/notimplemented.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_group_model.h"
#include "chrome/browser/ui/tabs/tab_strip_api/tab_strip_model_impl/converters/tab_converters.h"
#include "chrome/browser/ui/tabs/tab_strip_api/tab_strip_model_impl/tree_builder/mojo_tree_builder.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model_delegate.h"
#include "components/browser_apis/tab_strip/types/tab_states.h"
#include "components/split_tabs/split_update_type.h"
#include "components/tab_groups/tab_group_id.h"
#include "components/tab_groups/tab_group_visual_data.h"
#include "components/tabs/public/split_tab_collection.h"
#include "components/tabs/public/tab_collection.h"
#include "components/tabs/public/tab_group.h"
#include "components/tabs/public/tab_group_tab_collection.h"
#include "components/tabs/public/tab_interface.h"
#include "components/tabs/public/tab_strip_collection.h"
#include "content/public/browser/web_contents.h"

namespace tabs_api {

TabStripModelAdapterImpl::TabStripModelAdapterImpl(
    TabStripModel* tab_strip_model,
    std::string window_id)
    : tab_strip_model_(tab_strip_model), window_id_(window_id) {}

TabStripModelAdapterImpl::~TabStripModelAdapterImpl() = default;

void TabStripModelAdapterImpl::AddModelObserver(
    TabStripModelObserver* tab_strip_model_observer) {
  tab_strip_model_->AddObserver(tab_strip_model_observer);
}

void TabStripModelAdapterImpl::RemoveModelObserver(
    TabStripModelObserver* observer) {
  tab_strip_model_->RemoveObserver(observer);
}

void TabStripModelAdapterImpl::AddCollectionObserver(
    tabs::TabCollectionObserver* collection_observer) {
  tab_strip_model_->Root()->AddObserver(collection_observer);
}

void TabStripModelAdapterImpl::RemoveCollectionObserver(
    tabs::TabCollectionObserver* collection_observer) {
  tab_strip_model_->Root()->RemoveObserver(collection_observer);
}

mojom::ContainerPtr TabStripModelAdapterImpl::GetCollectionSubtree(
    tabs::TabCollection::Handle collection_handle) const {
  auto subtree = MojoTreeBuilder(tab_strip_model_, window_id_)
                     .BuildSubtree(collection_handle);
  if (subtree && subtree->data && subtree->data->is_tab_strip()) {
    subtree->data->get_tab_strip()->is_closing = is_closing_all_;
  }
  return subtree;
}

std::vector<tabs::TabHandle> TabStripModelAdapterImpl::GetTabs() const {
  std::vector<tabs::TabHandle> tabs;
  for (auto* tab : *tab_strip_model_) {
    tabs.push_back(tab->GetHandle());
  }
  return tabs;
}

types::TabStates TabStripModelAdapterImpl::GetTabStates(
    tabs::TabHandle handle) const {
  CHECK(handle.Get() != nullptr);
  return {
      .is_active = handle.Get()->IsActivated(),
      .is_selected = handle.Get()->IsSelected(),
  };
}

const ui::ColorProvider& TabStripModelAdapterImpl::GetColorProvider() const {
  content::WebContents* active_contents =
      tab_strip_model_->GetActiveWebContents();
  CHECK(active_contents);
  return active_contents->GetColorProvider();
}

void TabStripModelAdapterImpl::CloseTab(size_t tab_index) {
  if (!tab_strip_model_->ContainsIndex(tab_index)) {
    return;
  }

  tabs::TabInterface* tab = tab_strip_model_->GetTabAtIndex(tab_index);
  CHECK(tab);
  tab_strip_model_->delegate()->CloseTab(tab, CloseTabSource::kFromNonUIEvent);
}

void TabStripModelAdapterImpl::CloseTabGroup(
    const tab_groups::TabGroupId& group_id) {
  tab_strip_model_->CloseAllTabsInGroup(group_id);
}

std::optional<int> TabStripModelAdapterImpl::GetIndexForHandle(
    tabs::TabHandle tab_handle) const {
  auto idx = tab_strip_model_->GetIndexOfTab(tab_handle.Get());
  return idx != TabStripModel::kNoTab ? std::make_optional(idx) : std::nullopt;
}

void TabStripModelAdapterImpl::ActivateTab(size_t index) {
  tab_strip_model_->ActivateTabAt(index);
}

base::expected<void, mojo_base::mojom::ErrorPtr>
TabStripModelAdapterImpl::MoveTab(tabs::TabHandle tab,
                                  const Position& position) {
  auto maybe_index = GetIndexForHandle(tab);
  CHECK(maybe_index.has_value());
  auto index = maybe_index.value();

  NodeId parent_id;
  if (position.path().components().empty()) {
    parent_id =
        NodeId::FromTabCollectionHandle(GetUnpinnedTabsCollectionHandle());
  } else {
    parent_id = position.path().components().back();
  }

  std::optional<tabs::TabCollectionHandle> collection_handle =
      parent_id.ToTabCollectionHandle();
  CHECK(collection_handle.has_value());
  const tabs::TabCollection* collection = collection_handle.value().Get();
  const bool to_pinned =
      (collection->type() == tabs::TabCollection::Type::PINNED);
  if (to_pinned != tab.Get()->IsPinned()) {
    // Modify the start position if tab has been moved from pinned to
    // unpinned or vice versa.
    index = tab_strip_model_->SetTabPinned(index, to_pinned);
  }

  // Calculate the absolute index based on the collection type.
  int to_position = 0;
  std::optional<tab_groups::TabGroupId> to_group;
  switch (collection->type()) {
    case tabs::TabCollection::Type::PINNED:
      // For the pinned collection, the index is absolute from the start.
      to_position = position.index();
      break;

    case tabs::TabCollection::Type::GROUP: {
      to_group = FindGroupIdFor(*collection_handle);
      CHECK(to_group.has_value());
      const TabGroup* group =
          tab_strip_model_->group_model()->GetTabGroup(*to_group);
      CHECK(group);
      to_position = group->ListTabs().start() + position.index();
      break;
    }
    case tabs::TabCollection::Type::UNPINNED:
      to_position =
          tab_strip_model_->IndexOfFirstNonPinnedTab() + position.index();
      break;
    // Callers can not move a Tab within TabStrip and SplitTab collections. This
    // should return an error to the client.
    case tabs::TabCollection::Type::TABSTRIP:
    case tabs::TabCollection::Type::SPLIT:
      NOTIMPLEMENTED();
      return base::unexpected(mojo_base::mojom::Error::New(
          mojo_base::mojom::Code::kInvalidArgument, "unsupported move target"));
  }

  tab_strip_model_->MoveWebContentsAt(index, to_position,
                                      /*select_after_move=*/false, to_group);
  return base::ok();
}

base::expected<void, mojo_base::mojom::ErrorPtr>
TabStripModelAdapterImpl::MoveCollection(const NodeId& id,
                                         const Position& position) {
  std::optional<tabs::TabCollectionHandle> collection_handle =
      id.ToTabCollectionHandle();
  CHECK(collection_handle.has_value());

  const tabs::TabCollection* collection = collection_handle.value().Get();
  CHECK(collection);

  switch (collection->type()) {
    case tabs::TabCollection::Type::GROUP: {
      std::optional<const tab_groups::TabGroupId> group_id =
          FindGroupIdFor(collection_handle.value());
      // Invalid group id is a user supplied data and should result in API
      // failure.
      CHECK(group_id.has_value());
      const int to_position =
          tab_strip_model_->IndexOfFirstNonPinnedTab() + position.index();
      tab_strip_model_->MoveGroupTo(group_id.value(), to_position);
      break;
    }
    case tabs::TabCollection::Type::SPLIT: {
      const tabs::SplitTabCollection* split_collection =
          static_cast<const tabs::SplitTabCollection*>(collection);
      const split_tabs::SplitTabId split_id = split_collection->GetSplitTabId();
      const int to_position =
          tab_strip_model_->IndexOfFirstNonPinnedTab() + position.index();
      // Currently only moves within the unpinned collection.
      tab_strip_model_->MoveSplitTo(split_id, to_position, false /* pinned */,
                                    std::nullopt);
      break;
    }
    case tabs::TabCollection::Type::PINNED:
    case tabs::TabCollection::Type::UNPINNED:
    case tabs::TabCollection::Type::TABSTRIP:
      NOTIMPLEMENTED();
      return base::unexpected(
          mojo_base::mojom::Error::New(mojo_base::mojom::Code::kInvalidArgument,
                                       "unsupported collection move"));
  }
  return base::ok();
}

tabs_api::mojom::ContainerPtr TabStripModelAdapterImpl::GetTabStripTopology(
    tabs::TabCollection::Handle root) const {
  auto topology = MojoTreeBuilder(tab_strip_model_, window_id_).Build(root);
  if (topology && !topology->children.empty() && topology->children[0]->data &&
      topology->children[0]->data->is_tab_strip()) {
    topology->children[0]->data->get_tab_strip()->is_closing = is_closing_all_;
  }
  return topology;
}

std::optional<const tab_groups::TabGroupId>
TabStripModelAdapterImpl::FindGroupIdFor(
    const tabs::TabCollection::Handle& collection_handle) const {
  return tab_strip_model_->FindGroupIdFor(
      collection_handle, base::PassKey<TabStripModelAdapterImpl>());
}

void TabStripModelAdapterImpl::UpdateTabGroupVisuals(
    const tab_groups::TabGroupId& group,
    const tab_groups::TabGroupVisualData& visual_data) {
  tab_strip_model_->ChangeTabGroupVisuals(group, visual_data,
                                          false /*is_customized*/);
}

void TabStripModelAdapterImpl::SetTabSelection(
    const std::vector<tabs::TabHandle>& handles_to_select,
    tabs::TabHandle to_activate) {
  // TODO: we should have input validation to ensure that all handles can be
  // exchanged to indices.
  auto active_index = GetIndexForHandle(to_activate);
  CHECK(active_index.has_value());

  std::vector<size_t> tab_indices;
  for (auto& handle : handles_to_select) {
    auto index = GetIndexForHandle(handle);
    CHECK(index.has_value());
    tab_indices.push_back(index.value());
  }

  ui::ListSelectionModel selection;
  for (auto& tab_index : tab_indices) {
    selection.AddIndexToSelection(tab_index);
  }
  selection.set_active(active_index.value());

  tab_strip_model_->SetSelectionFromModel(selection);
}

std::optional<tab_groups::TabGroupId>
TabStripModelAdapterImpl::GetTabGroupForTab(int index) const {
  return tab_strip_model_->GetTabGroupForTab(index);
}

tabs::TabCollectionHandle
TabStripModelAdapterImpl::GetCollectionHandleForTabGroupId(
    tab_groups::TabGroupId group_id) const {
  const TabGroup* tab_group =
      tab_strip_model_->group_model()->GetTabGroup(group_id);
  return tab_group->GetCollectionHandle();
}

tabs::TabCollectionHandle
TabStripModelAdapterImpl::GetCollectionHandleForSplitTabId(
    split_tabs::SplitTabId split_id) const {
  split_tabs::SplitTabData* split_data =
      tab_strip_model_->GetSplitData(split_id);
  return split_data->GetCollectionHandle();
}

tabs_api::Position TabStripModelAdapterImpl::GetPositionForAbsoluteIndex(
    int absolute_index) const {
  const auto tab_group_id = GetTabGroupForTab(absolute_index);
  int relative_index =
      absolute_index - tab_strip_model_->IndexOfFirstNonPinnedTab();
  tabs::TabCollectionHandle parent_handle = GetUnpinnedTabsCollectionHandle();

  if (absolute_index < tab_strip_model_->IndexOfFirstNonPinnedTab()) {
    relative_index = absolute_index;
    parent_handle = GetPinnedTabsCollectionHandle();
  } else if (tab_group_id.has_value()) {
    const TabGroup* tab_group =
        tab_strip_model_->group_model()->GetTabGroup(tab_group_id.value());
    relative_index = absolute_index - tab_group->ListTabs().start();
    parent_handle = GetCollectionHandleForTabGroupId(tab_group_id.value());
  }

  return tabs_api::Position(relative_index,
                            GetPathForCollection(parent_handle));
}

tabs_api::Path TabStripModelAdapterImpl::GetPathForCollection(
    tabs::TabCollectionHandle collection_handle) const {
  std::vector<tabs_api::NodeId> components;
  components.push_back(NodeId::FromWindowId(window_id_));

  // Traversal is bottom-up (child -> root), but the path requires a top-down
  // representation (root -> child).
  std::vector<tabs_api::NodeId> collection_components;
  const tabs::TabCollection* curr = collection_handle.Get();
  while (curr) {
    collection_components.push_back(
        NodeId::FromTabCollectionHandle(curr->GetHandle()));
    curr = curr->GetParentCollection();
  }
  std::reverse(collection_components.begin(), collection_components.end());
  components.insert(components.end(),
                    std::make_move_iterator(collection_components.begin()),
                    std::make_move_iterator(collection_components.end()));

  return tabs_api::Path(std::move(components));
}

InsertionParams TabStripModelAdapterImpl::CalculateInsertionParams(
    const std::optional<tabs_api::Position>& pos) const {
  tabs_api::InsertionParams params;
  if (pos.has_value()) {
    params.index = pos->index();
    NodeId parent_id;
    if (pos->path().components().empty()) {
      parent_id =
          NodeId::FromTabCollectionHandle(GetUnpinnedTabsCollectionHandle());
    } else {
      parent_id = pos->path().components().back();
    }
    if (parent_id ==
        NodeId::FromTabCollectionHandle(GetPinnedTabsCollectionHandle())) {
      params.pinned = true;
    } else {
      std::optional<tabs::TabCollectionHandle> collection_handle =
          parent_id.ToTabCollectionHandle();
      if (collection_handle.has_value()) {
        params.group_id = FindGroupIdFor(collection_handle.value());
      }
    }
  }

  return params;
}

base::expected<void, mojo_base::mojom::ErrorPtr>
TabStripModelAdapterImpl::ReplaceTabInSplit(tabs::TabHandle tab_to_replace,
                                            int tab_to_insert_index) {
  tab_strip_model_->UpdateTabInSplit(
      tab_to_replace,
      tab_strip_model_->GetTabAtIndex(tab_to_insert_index)->GetHandle(),
      split_tabs::SplitUpdateType::kReplace);
  return base::ok();
}

const tabs::TabCollection* TabStripModelAdapterImpl::GetRoot() const {
  return tab_strip_model_->Root();
}

tabs::TabCollectionHandle
TabStripModelAdapterImpl::GetPinnedTabsCollectionHandle() const {
  return tab_strip_model_->GetPinnedTabsCollectionHandle(
      base::PassKey<TabStripModelAdapterImpl>());
}

tabs::TabCollectionHandle
TabStripModelAdapterImpl::GetUnpinnedTabsCollectionHandle() const {
  return tab_strip_model_->GetUnpinnedTabsCollectionHandle(
      base::PassKey<TabStripModelAdapterImpl>());
}

std::string TabStripModelAdapterImpl::GetWindowId() const {
  return window_id_;
}

}  // namespace tabs_api
