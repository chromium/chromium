// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/tabs/tab_strip_api/tab_strip_model_impl/tab_strip_model_adapter_impl.h"

#include <memory>
#include <optional>
#include <utility>
#include <variant>
#include <vector>

#include "base/check_op.h"
#include "base/types/expected_macros.h"
#include "base/types/pass_key.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_group_model.h"
#include "chrome/browser/ui/tabs/tab_strip_api/tab_strip_model_impl/converters/tab_converters.h"
#include "chrome/browser/ui/tabs/tab_strip_api/tab_strip_model_impl/tree_builder/mojo_tree_builder.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model_delegate.h"
#include "chrome/browser/ui/web_applications/web_app_tabbed_utils.h"
#include "components/browser_apis/tab_strip/types/tab_states.h"
#include "components/split_tabs/split_update_type.h"
#include "components/tab_groups/tab_group_id.h"
#include "components/tab_groups/tab_group_visual_data.h"
#include "components/tabs/public/split_tab_collection.h"
#include "components/tabs/public/split_tab_data.h"
#include "components/tabs/public/tab_collection.h"
#include "components/tabs/public/tab_group.h"
#include "components/tabs/public/tab_group_tab_collection.h"
#include "components/tabs/public/tab_interface.h"
#include "components/tabs/public/tab_strip_collection.h"
#include "content/public/browser/web_contents.h"
#include "ui/gfx/range/range.h"

namespace tabs_api {

namespace {

// Counts leaf tabs within `collection` excluding `moved_tab` and any subtree
// rooted at `moved_collection`.
size_t CountNonMovedTabs(const tabs::TabCollection* collection,
                         const tabs::TabInterface* moved_tab,
                         const tabs::TabCollection* moved_collection) {
  if (!collection || collection == moved_collection) {
    return 0;
  }
  size_t count = collection->TabCountRecursive();
  if (moved_tab && collection->GetIndexOfTabRecursive(moved_tab).has_value()) {
    CHECK_GT(count, 0u);
    --count;
  } else if (moved_collection) {
    const tabs::TabCollection* curr = moved_collection->GetParentCollection();
    while (curr) {
      if (curr == collection) {
        const size_t moved_count = moved_collection->TabCountRecursive();
        CHECK_GE(count, moved_count);
        count -= moved_count;
        break;
      }
      curr = curr->GetParentCollection();
    }
  }
  return count;
}

size_t CountNonMovedTabsInChild(const tabs::Child& child,
                                const tabs::TabInterface* moved_tab,
                                const tabs::TabCollection* moved_collection) {
  if (const auto* tab = std::get_if<tabs::ScopedTab>(&child)) {
    return (tab->get() == moved_tab) ? 0 : 1;
  }
  const auto& sub_collection =
      std::get<std::unique_ptr<tabs::TabCollection>>(child);
  return CountNonMovedTabs(sub_collection.get(), moved_tab, moved_collection);
}

// Walks `current` in pre-order to compute the flat TabStripModel index (with
// the moved node excluded, matching TabCollection::FindMovePositionRecursive)
// corresponding to direct child index `target_child_index` inside
// `target_collection`. Returns std::nullopt if `target_collection` is not
// under `current` or `target_child_index` exceeds the remaining direct child
// count of `target_collection`.
std::optional<int> ResolveTargetModelIndexRecursive(
    const tabs::TabCollection* current,
    const tabs::TabCollection* target_collection,
    size_t target_child_index,
    const tabs::TabInterface* moved_tab,
    const tabs::TabCollection* moved_collection,
    size_t& running_model_index) {
  if (current == target_collection) {
    size_t remaining_children_seen = 0;
    for (const tabs::Child& child : current->GetChildren()) {
      const size_t child_tabs =
          CountNonMovedTabsInChild(child, moved_tab, moved_collection);
      if (child_tabs == 0) {
        continue;
      }
      if (remaining_children_seen == target_child_index) {
        return static_cast<int>(running_model_index);
      }
      running_model_index += child_tabs;
      ++remaining_children_seen;
    }
    if (remaining_children_seen == target_child_index) {
      return static_cast<int>(running_model_index);
    }
    return std::nullopt;
  }

  for (const tabs::Child& child : current->GetChildren()) {
    if (const auto* tab = std::get_if<tabs::ScopedTab>(&child)) {
      if (tab->get() != moved_tab) {
        ++running_model_index;
      }
    } else {
      const tabs::TabCollection* sub =
          std::get<std::unique_ptr<tabs::TabCollection>>(child).get();
      if (sub == moved_collection) {
        continue;
      }
      if (auto resolved = ResolveTargetModelIndexRecursive(
              sub, target_collection, target_child_index, moved_tab,
              moved_collection, running_model_index);
          resolved.has_value()) {
        return resolved;
      }
    }
  }
  return std::nullopt;
}

std::optional<int> ResolveTargetModelIndex(
    const tabs::TabCollection* root,
    const tabs::TabCollection* target_collection,
    size_t target_child_index,
    const tabs::TabInterface* moved_tab,
    const tabs::TabCollection* moved_collection) {
  size_t running_model_index = 0;
  return ResolveTargetModelIndexRecursive(
      root, target_collection, target_child_index, moved_tab, moved_collection,
      running_model_index);
}

}  // namespace

TabStripModelAdapterImpl::TabStripModelAdapterImpl(
    TabStripModel* tab_strip_model,
    std::string window_id,
    BrowserWindowInterface* browser_window_interface)
    : tab_strip_model_(tab_strip_model),
      window_id_(std::move(window_id)),
      browser_window_interface_(browser_window_interface) {}

TabStripModelAdapterImpl::~TabStripModelAdapterImpl() = default;

void TabStripModelAdapterImpl::SetTabUnderlineStateProvider(
    TabUnderlineStateProvider provider) {
  underline_state_provider_ = std::move(provider);
}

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
  auto subtree = MojoTreeBuilder(tab_strip_model_, window_id_, this)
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
  tabs::TabInterface* tab = handle.Get();
  CHECK(tab != nullptr);
  TabUnderlineState underline_state =
      underline_state_provider_ ? underline_state_provider_.Run(handle)
                                : TabUnderlineState();
  return converters::ComputeTabStates(
      tab_strip_model_, tab, browser_window_interface_, underline_state);
}

const ui::ColorProvider& TabStripModelAdapterImpl::GetColorProvider() const {
  return converters::ResolveColorProvider(browser_window_interface_,
                                          tab_strip_model_);
}

float TabStripModelAdapterImpl::GetDeviceScaleFactor() const {
  return converters::ResolveDeviceScaleFactor(browser_window_interface_,
                                              tab_strip_model_);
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
  if (!maybe_index.has_value()) {
    return base::unexpected(mojo_base::mojom::Error::New(
        mojo_base::mojom::Code::kNotFound, "tab not found"));
  }
  int index = maybe_index.value();

  if (web_app::IsPinnedHomeTab(tab_strip_model_, index)) {
    return base::unexpected(
        mojo_base::mojom::Error::New(mojo_base::mojom::Code::kInvalidArgument,
                                     "cannot move pinned home tab"));
  }

  if (tab.Get()->IsSplit()) {
    return base::unexpected(mojo_base::mojom::Error::New(
        mojo_base::mojom::Code::kInvalidArgument,
        "cannot move individual tab in a split; move the split collection "
        "instead"));
  }

  ASSIGN_OR_RETURN(const tabs::TabCollection* target_collection,
                   ResolveTargetCollection(position));
  ASSIGN_OR_RETURN(const MoveDestination destination,
                   ResolveMoveDestination(target_collection));

  std::optional<int> to_position = ResolveTargetModelIndex(
      tab_strip_model_->Root(), target_collection, position.index(), tab.Get(),
      /*moved_collection=*/nullptr);
  if (!to_position.has_value()) {
    return base::unexpected(mojo_base::mojom::Error::New(
        mojo_base::mojom::Code::kInvalidArgument,
        "position out of range for target collection"));
  }

  if (web_app::HasPinnedHomeTab(tab_strip_model_) && *to_position == 0) {
    return base::unexpected(
        mojo_base::mojom::Error::New(mojo_base::mojom::Code::kInvalidArgument,
                                     "cannot move tab before pinned home tab"));
  }

  if (tab_strip_model_
          ->MoveBreaksSplitContiguity(index, /*length=*/1, *to_position,
                                      base::PassKey<TabStripModelAdapterImpl>())
          .has_value()) {
    return base::unexpected(
        mojo_base::mojom::Error::New(mojo_base::mojom::Code::kInvalidArgument,
                                     "move breaks split contiguity"));
  }

  tab_strip_model_->MoveTabWithProperties(
      index, *to_position, /*select_after_move=*/false, destination.to_group,
      destination.to_pinned, base::PassKey<TabStripModelAdapterImpl>());
  return base::ok();
}

base::expected<void, mojo_base::mojom::ErrorPtr>
TabStripModelAdapterImpl::MoveCollection(const NodeId& id,
                                         const Position& position) {
  std::optional<tabs::TabCollectionHandle> collection_handle =
      id.ToTabCollectionHandle();
  if (!collection_handle.has_value()) {
    return base::unexpected(mojo_base::mojom::Error::New(
        mojo_base::mojom::Code::kInvalidArgument, "invalid collection id"));
  }

  const tabs::TabCollection* source_collection = collection_handle->Get();
  if (!source_collection) {
    return base::unexpected(mojo_base::mojom::Error::New(
        mojo_base::mojom::Code::kNotFound, "collection not found"));
  }

  ASSIGN_OR_RETURN(const tabs::TabCollection* target_collection,
                   ResolveTargetCollection(position));
  const tabs::TabCollectionHandle target_handle =
      target_collection->GetHandle();

  switch (source_collection->type()) {
    case tabs::TabCollection::Type::GROUP: {
      std::optional<const tab_groups::TabGroupId> group_id =
          FindGroupIdFor(*collection_handle);
      if (!group_id.has_value()) {
        return base::unexpected(mojo_base::mojom::Error::New(
            mojo_base::mojom::Code::kNotFound, "group not found"));
      }
      // TabGroups can only be direct children of UNPINNED; reject PINNED,
      // nested GROUP, SPLIT, and TABSTRIP targets.
      if (target_collection->type() != tabs::TabCollection::Type::UNPINNED ||
          target_handle != GetUnpinnedTabsCollectionHandle()) {
        return base::unexpected(mojo_base::mojom::Error::New(
            mojo_base::mojom::Code::kInvalidArgument,
            "groups can only be moved within unpinned tabs"));
      }

      std::optional<int> to_position = ResolveTargetModelIndex(
          tab_strip_model_->Root(), target_collection, position.index(),
          /*moved_tab=*/nullptr, source_collection);
      if (!to_position.has_value()) {
        return base::unexpected(mojo_base::mojom::Error::New(
            mojo_base::mojom::Code::kInvalidArgument,
            "position out of range for target collection"));
      }

      // `target_collection` is UNPINNED, so any pinned home tab at index 0
      // precedes `*to_position` (`*to_position >= 1`).

      const TabGroup* group =
          tab_strip_model_->group_model()->GetTabGroup(*group_id);
      CHECK(group);
      const gfx::Range tabs_in_group = group->ListTabs();
      if (tab_strip_model_
              ->MoveBreaksSplitContiguity(
                  static_cast<int>(tabs_in_group.start()),
                  static_cast<int>(tabs_in_group.length()), *to_position,
                  base::PassKey<TabStripModelAdapterImpl>())
              .has_value()) {
        return base::unexpected(mojo_base::mojom::Error::New(
            mojo_base::mojom::Code::kInvalidArgument,
            "move breaks split contiguity"));
      }

      if (tab_strip_model_->IsEphemeralTabGroup(*group_id) &&
          tab_strip_model_->GetFocusedGroup() != *group_id) {
        return base::unexpected(mojo_base::mojom::Error::New(
            mojo_base::mojom::Code::kInvalidArgument,
            "cannot move unfocused ephemeral group"));
      }

      tab_strip_model_->MoveGroupTo(*group_id, *to_position);
      break;
    }
    case tabs::TabCollection::Type::SPLIT: {
      const auto* split_collection =
          static_cast<const tabs::SplitTabCollection*>(source_collection);
      const split_tabs::SplitTabId split_id = split_collection->GetSplitTabId();
      if (!tab_strip_model_->ContainsSplit(split_id)) {
        return base::unexpected(mojo_base::mojom::Error::New(
            mojo_base::mojom::Code::kNotFound, "split tab not found"));
      }
      const split_tabs::SplitTabData* split_data =
          tab_strip_model_->GetSplitData(split_id);
      if (split_data->GetCollectionHandle() != *collection_handle) {
        return base::unexpected(mojo_base::mojom::Error::New(
            mojo_base::mojom::Code::kNotFound, "split tab not found"));
      }

      ASSIGN_OR_RETURN(const MoveDestination destination,
                       ResolveMoveDestination(target_collection));

      std::vector<tabs::TabInterface*> split_tabs = split_data->ListTabs();
      if (split_tabs.empty()) {
        return base::unexpected(mojo_base::mojom::Error::New(
            mojo_base::mojom::Code::kNotFound, "split tab has no tabs"));
      }
      const int start_index = tab_strip_model_->GetIndexOfTab(split_tabs[0]);
      if (start_index == TabStripModel::kNoTab) {
        return base::unexpected(mojo_base::mojom::Error::New(
            mojo_base::mojom::Code::kNotFound, "split tab not found"));
      }
      const int split_length = static_cast<int>(split_tabs.size());

      if (web_app::IsPinnedHomeTab(tab_strip_model_, start_index)) {
        return base::unexpected(mojo_base::mojom::Error::New(
            mojo_base::mojom::Code::kInvalidArgument,
            "cannot move pinned home tab"));
      }

      std::optional<int> to_position = ResolveTargetModelIndex(
          tab_strip_model_->Root(), target_collection, position.index(),
          /*moved_tab=*/nullptr, source_collection);
      if (!to_position.has_value()) {
        return base::unexpected(mojo_base::mojom::Error::New(
            mojo_base::mojom::Code::kInvalidArgument,
            "position out of range for target collection"));
      }

      if (web_app::HasPinnedHomeTab(tab_strip_model_) && *to_position == 0) {
        return base::unexpected(mojo_base::mojom::Error::New(
            mojo_base::mojom::Code::kInvalidArgument,
            "cannot move split before pinned home tab"));
      }

      if (tab_strip_model_
              ->MoveBreaksSplitContiguity(
                  start_index, split_length, *to_position,
                  base::PassKey<TabStripModelAdapterImpl>())
              .has_value()) {
        return base::unexpected(mojo_base::mojom::Error::New(
            mojo_base::mojom::Code::kInvalidArgument,
            "move breaks split contiguity"));
      }

      const bool was_pinned = split_tabs[0]->IsPinned();
      const std::optional<tab_groups::TabGroupId> was_group =
          split_tabs[0]->GetGroup();
      if (start_index == *to_position && was_pinned == destination.to_pinned &&
          was_group == destination.to_group) {
        return base::ok();
      }

      tab_strip_model_->MoveSplitTo(
          split_id, *to_position, destination.to_pinned, destination.to_group);
      break;
    }
    case tabs::TabCollection::Type::PINNED:
    case tabs::TabCollection::Type::UNPINNED:
    case tabs::TabCollection::Type::TABSTRIP:
      return base::unexpected(
          mojo_base::mojom::Error::New(mojo_base::mojom::Code::kInvalidArgument,
                                       "unsupported collection move"));
  }
  return base::ok();
}

tabs_api::mojom::ContainerPtr TabStripModelAdapterImpl::GetTabStripTopology(
    tabs::TabCollection::Handle root) const {
  auto topology =
      MojoTreeBuilder(tab_strip_model_, window_id_, this).Build(root);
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

base::expected<const tabs::TabCollection*, mojo_base::mojom::ErrorPtr>
TabStripModelAdapterImpl::ResolveTargetCollection(
    const Position& position) const {
  NodeId parent_id =
      position.path().components().empty()
          ? NodeId::FromTabCollectionHandle(GetUnpinnedTabsCollectionHandle())
          : position.path().components().back();

  std::optional<tabs::TabCollectionHandle> collection_handle =
      parent_id.ToTabCollectionHandle();
  if (!collection_handle.has_value()) {
    return base::unexpected(mojo_base::mojom::Error::New(
        mojo_base::mojom::Code::kInvalidArgument, "invalid move target path"));
  }

  const tabs::TabCollection* collection = collection_handle->Get();
  if (!collection) {
    return base::unexpected(mojo_base::mojom::Error::New(
        mojo_base::mojom::Code::kNotFound, "move target collection not found"));
  }

  return collection;
}

base::expected<TabStripModelAdapterImpl::MoveDestination,
               mojo_base::mojom::ErrorPtr>
TabStripModelAdapterImpl::ResolveMoveDestination(
    const tabs::TabCollection* target_collection) const {
  const tabs::TabCollectionHandle target_handle =
      target_collection->GetHandle();
  MoveDestination destination;
  switch (target_collection->type()) {
    case tabs::TabCollection::Type::PINNED:
      if (target_handle != GetPinnedTabsCollectionHandle()) {
        return base::unexpected(mojo_base::mojom::Error::New(
            mojo_base::mojom::Code::kInvalidArgument,
            "target pinned collection does not belong to this tab strip"));
      }
      destination.to_pinned = true;
      return destination;

    case tabs::TabCollection::Type::UNPINNED:
      if (target_handle != GetUnpinnedTabsCollectionHandle()) {
        return base::unexpected(mojo_base::mojom::Error::New(
            mojo_base::mojom::Code::kInvalidArgument,
            "target unpinned collection does not belong to this tab strip"));
      }
      return destination;

    case tabs::TabCollection::Type::GROUP:
      destination.to_group = FindGroupIdFor(target_handle);
      if (!destination.to_group.has_value()) {
        return base::unexpected(mojo_base::mojom::Error::New(
            mojo_base::mojom::Code::kNotFound, "target group not found"));
      }
      return destination;

    // Callers cannot move a Tab or SplitTab directly into TabStrip or SplitTab
    // collections.
    case tabs::TabCollection::Type::TABSTRIP:
    case tabs::TabCollection::Type::SPLIT:
      return base::unexpected(mojo_base::mojom::Error::New(
          mojo_base::mojom::Code::kInvalidArgument, "unsupported move target"));
  }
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
