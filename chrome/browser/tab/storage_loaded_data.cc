// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/tab/storage_loaded_data.h"

#include <cstddef>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/logging.h"
#include "base/memory/ptr_util.h"
#include "base/notimplemented.h"
#include "chrome/browser/tab/protocol/children.pb.h"
#include "chrome/browser/tab/protocol/tab_state.pb.h"
#include "chrome/browser/tab/protocol/tab_strip_collection_state.pb.h"
#include "chrome/browser/tab/restore_entity_tracker.h"
#include "chrome/browser/tab/storage_loading_context.h"
#include "chrome/browser/tab/tab_group_collection_data.h"
#include "chrome/browser/tab/tab_state_storage_database.h"
#include "chrome/browser/tab/tab_state_storage_service.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_map.h"

namespace tabs {

namespace {

// Strip + Pinned/Unpinned + TabGroup + Split + Tab = 5 levels.
constexpr int kMaxTreeHeight = 5;

// Performs a recursive in-order traversal of the tree rooted at
// `current_node_storage_id` in `children_map`. Tabs are drained from
// `loaded_tabs_map` and added to `sorted_tabs` in the order they are
// encountered during the traversal. The height of the tree is small
// so there is no risk of stack overflow from recursing.
void SortTabsInOrder(
    StorageId current_node_storage_id,
    std::optional<StorageId> active_tab_storage_id,
    const absl::flat_hash_map<StorageId, std::vector<StorageId>>& children_map,
    absl::flat_hash_map<StorageId, tabs_pb::TabState>& loaded_tabs_map,
    std::vector<tabs_pb::TabState>& sorted_tabs,
    std::optional<int>& active_tab_index,
    StorageLoadingContext* context,
    int depth = 0) {
  if (depth > kMaxTreeHeight) {
    context->AddWarning(StorageLoadWarningCode::kTreeTooDeepError,
                        "Tree is too tall, possible cycle?");
    return;
  }
  const auto it = children_map.find(current_node_storage_id);
  if (it != children_map.end()) {
    for (const auto& child_id : it->second) {
      SortTabsInOrder(child_id, active_tab_storage_id, children_map,
                      loaded_tabs_map, sorted_tabs, active_tab_index, context,
                      depth + 1);
    }
  } else {
    auto tab_it = loaded_tabs_map.find(current_node_storage_id);
    // TODO(crbug.com/460490530): DCHECK that we found a tab otherwise we have
    // collections that are missing their child tabs. Also consider emitting
    // a metric for this.
    if (tab_it != loaded_tabs_map.end()) {
      if (active_tab_storage_id.has_value() &&
          active_tab_storage_id.value() == current_node_storage_id) {
        active_tab_index = sorted_tabs.size();
      }
      sorted_tabs.emplace_back(std::move(tab_it->second));
      loaded_tabs_map.erase(tab_it);
    }
  }
}

std::vector<uint8_t> SerializeChildren(base::span<const StorageId> children) {
  tabs_pb::Children children_proto;
  for (const auto& child_id : children) {
    StorageIdToTokenProto(child_id, children_proto.add_storage_id());
  }
  std::vector<uint8_t> serialized_children(children_proto.ByteSizeLong());
  children_proto.SerializeToArray(serialized_children.data(),
                                  serialized_children.size());
  return serialized_children;
}

}  // namespace

StorageLoadedData::Builder::Builder(
    std::string_view window_tag,
    bool is_off_the_record,
    std::unique_ptr<RestoreEntityTracker> tracker)
    : window_tag_(window_tag),
      is_off_the_record_(is_off_the_record),
      tracker_(std::move(tracker)),
      context_(/*defer_uma=*/true) {
  tracker_->SetLoadingContext(&context_);
}

StorageLoadedData::Builder::~Builder() = default;

StorageLoadedData::Builder::Builder(Builder&&) = default;
StorageLoadedData::Builder& StorageLoadedData::Builder::operator=(Builder&&) =
    default;

void StorageLoadedData::Builder::AddNode(
    StorageId id,
    TabStorageType type,
    base::span<const uint8_t> payload,
    std::optional<base::span<const uint8_t>> children,
    base::PassKey<TabStateStorageDatabase> passkey) {
  if (type == TabStorageType::kTab) {
    tabs_pb::TabState tab_state;
    if (tab_state.ParseFromArray(payload.data(), payload.size())) {
      tracker_->RegisterTab(id, tab_state, passkey);
      loaded_tabs_map_.emplace(id, std::move(tab_state));
    } else {
      context_.AddWarning(StorageLoadWarningCode::kParseError,
                          "Failed to parse tab state for id: " + id.ToString());
    }
    return;
  }

  CHECK(children.has_value(), base::NotFatalUntil::M163);
  std::optional<tabs_pb::Children> children_proto =
      ParseChildren(id, *children, children_map_);
  if (!children_proto.has_value()) {
    return;
  }

  std::optional<base::Token> collection_specific_id;
  if (type == TabStorageType::kTabStrip) {
    if (root_storage_id_.has_value()) {
      context_.AddWarning(
          StorageLoadWarningCode::kMultipleUniqueNodesError,
          "Multiple root nodes for window tag in the database.");
      return;
    }
    root_storage_id_ = id;
    tabs_pb::TabStripCollectionState tab_strip_state;
    if (tab_strip_state.ParseFromArray(payload.data(), payload.size())) {
      if (tab_strip_state.has_active_tab_storage_id()) {
        active_tab_storage_id_ =
            StorageIdFromTokenProto(tab_strip_state.active_tab_storage_id());
      }
    } else {
      context_.AddWarning(
          StorageLoadWarningCode::kParseError,
          "Failed to parse tab strip state for id: " + id.ToString());
    }
  } else if (type == TabStorageType::kGroup) {
    tabs_pb::TabGroupCollectionState group_state;
    if (group_state.ParseFromArray(payload.data(), payload.size())) {
      loaded_groups_.emplace_back(
          std::make_unique<TabGroupCollectionData>(group_state));
      collection_specific_id = loaded_groups_.back()->tab_group_id_;
    } else {
      context_.AddWarning(
          StorageLoadWarningCode::kParseError,
          "Failed to parse group state for id: " + id.ToString());
    }
  } else if (type == TabStorageType::kSplit) {
    // TODO(crbug.com/485306544): Add support for split collections once they
    // are supported on Android.
    NOTIMPLEMENTED();
  }
  tracker_->RegisterCollection(id, type, *children_proto,
                               collection_specific_id, passkey);
}

void StorageLoadedData::Builder::AddDivergentNode(
    StorageId id,
    TabStorageType type,
    std::optional<base::span<const uint8_t>> children,
    base::PassKey<TabStateStorageDatabase> passkey) {
  CHECK(children.has_value(), base::NotFatalUntil::M163);
  std::optional<tabs_pb::Children> children_proto =
      ParseChildren(id, *children, divergent_children_map_);
  if (!children_proto.has_value()) {
    return;
  }
}

void StorageLoadedData::Builder::AddWarning(
    StorageLoadWarningCode code,
    std::string message,
    base::PassKey<TabStateStorageDatabase>) {
  context_.AddWarning(code, std::move(message));
}

void StorageLoadedData::Builder::Reset(
    base::PassKey<TabStateStorageDatabase> passkey) {
  loaded_tabs_map_.clear();
  children_map_.clear();
  divergent_children_map_.clear();
  loaded_groups_.clear();
  root_storage_id_.reset();
  active_tab_storage_id_.reset();
  context_.Reset(passkey);
  tracker_->Reset(passkey);
}

void StorageLoadedData::Builder::ReconcileDivergentNodes(
    TabStateStorageDatabase* database) {
  if (divergent_children_map_.empty() || !database) {
    return;
  }

  // Collect all children that are part of any divergent vector.
  absl::flat_hash_set<StorageId> all_divergent_children;
  for (const auto& [id, children] : divergent_children_map_) {
    for (const auto& child_id : children) {
      all_divergent_children.insert(child_id);
    }
  }

  absl::flat_hash_set<StorageId> deleted_nodes = BuildDeletedNodesSet();

  TabStateStorageDatabase::OpenTransaction* transaction =
      database->CreateTransaction();
  for (auto& [id, divergent_children] : divergent_children_map_) {
    std::vector<StorageId> reconciled_children;

    auto canonical_it = children_map_.find(id);
    if (canonical_it != children_map_.end()) {
      const std::vector<StorageId>& canonical_children = canonical_it->second;
      absl::flat_hash_map<StorageId, size_t> canonical_index;
      if (!divergent_children.empty()) {
        canonical_index.reserve(canonical_children.size());
        for (size_t i = 0; i < canonical_children.size(); ++i) {
          canonical_index.emplace(canonical_children[i], i);
        }
      }

      // Merge un-restored canonical children (not in any divergent vector and
      // not deleted) into the divergent list: before emitting a divergent child
      // that appears in this parent's canonical list at index `c`, first emit
      // all pending un-restored canonical children with index < `c`. Divergent
      // children not in this parent's canonical list (e.g. newly created or
      // moved in) do not flush pending canonical children.
      reconciled_children.reserve(divergent_children.size() +
                                  canonical_children.size());
      size_t next_canonical_idx = 0;
      auto emit_pending_before = [&](size_t limit) {
        while (next_canonical_idx < limit) {
          const StorageId& canonical_child =
              canonical_children[next_canonical_idx++];
          if (!all_divergent_children.contains(canonical_child) &&
              !deleted_nodes.contains(canonical_child)) {
            reconciled_children.push_back(canonical_child);
          }
        }
      };

      for (const auto& divergent_child : divergent_children) {
        if (auto idx_it = canonical_index.find(divergent_child);
            idx_it != canonical_index.end()) {
          emit_pending_before(idx_it->second);
        }
        reconciled_children.push_back(divergent_child);
      }
      emit_pending_before(canonical_children.size());
    } else {
      reconciled_children = std::move(divergent_children);
    }

    // The reconciled children vector is now canonical. Save it to the database.
    if (transaction && !transaction->HasFailed() &&
        !database->SaveNodeChildren(transaction, id,
                                    SerializeChildren(reconciled_children))) {
      transaction->MarkFailed();
    }

    children_map_[id] = std::move(reconciled_children);
  }

  // Filter canonical collections that had no divergent entry of their own
  // (e.g., an un-restored tab group whose child tab was restored out-of-order
  // into the unpinned collection or deleted mid-restore).
  for (auto& [id, canonical_children] : children_map_) {
    if (divergent_children_map_.contains(id)) {
      continue;
    }

    std::vector<StorageId> filtered_children;
    filtered_children.reserve(canonical_children.size());
    for (const auto& canonical_child : canonical_children) {
      if (!all_divergent_children.contains(canonical_child) &&
          !deleted_nodes.contains(canonical_child)) {
        filtered_children.push_back(canonical_child);
      }
    }

    if (filtered_children.size() == canonical_children.size()) {
      continue;
    }

    if (transaction && !transaction->HasFailed() &&
        !database->SaveNodeChildren(transaction, id,
                                    SerializeChildren(filtered_children))) {
      transaction->MarkFailed();
    }
    canonical_children = std::move(filtered_children);
  }

  // Clear the divergent window from the database now that we have reconciled
  // the divergent data.
  if (transaction) {
    if (!transaction->HasFailed() &&
        !database->ClearDivergentNodesForWindow(transaction, window_tag_,
                                                is_off_the_record_)) {
      transaction->MarkFailed();
    }

    database->CloseTransaction(transaction);
  }
}

absl::flat_hash_set<StorageId>
StorageLoadedData::Builder::BuildDeletedNodesSet() {
  absl::flat_hash_set<StorageId> deleted_nodes;
  for (const auto& [_, children] : children_map_) {
    for (const auto& child_id : children) {
      if (!children_map_.contains(child_id) &&
          !loaded_tabs_map_.contains(child_id)) {
        deleted_nodes.insert(child_id);
      }
    }
  }
  return deleted_nodes;
}

std::optional<tabs_pb::Children> StorageLoadedData::Builder::ParseChildren(
    StorageId id,
    base::span<const uint8_t> children_payload,
    absl::flat_hash_map<StorageId, std::vector<StorageId>>& children_map) {
  tabs_pb::Children children_proto;
  if (!children_proto.ParseFromArray(children_payload.data(),
                                     children_payload.size())) {
    context_.AddWarning(StorageLoadWarningCode::kParseError,
                        "Failed to parse children for id: " + id.ToString());
    return std::nullopt;
  }

  std::vector<StorageId> storage_ids_vector;
  storage_ids_vector.reserve(children_proto.storage_id_size());
  for (const tabs_pb::Token& child_id : children_proto.storage_id()) {
    storage_ids_vector.push_back(StorageIdFromTokenProto(child_id));
  }
  children_map.emplace(id, std::move(storage_ids_vector));

  return std::move(children_proto);
}

std::unique_ptr<StorageLoadedData> StorageLoadedData::Builder::Build(
    base::PassKey<TabStateStorageDatabase> passkey,
    TabStateStorageDatabase* database) {
  ReconcileDivergentNodes(database);

  std::vector<tabs_pb::TabState> loaded_tabs;
  loaded_tabs.reserve(loaded_tabs_map_.size());
  std::optional<int> active_tab_index;

  // TODO(crbug.com/460490530): Change this to a DCHECK once we've worked out
  // why this is sometimes not present.
  if (root_storage_id_.has_value()) {
    SortTabsInOrder(root_storage_id_.value(), active_tab_storage_id_,
                    children_map_, loaded_tabs_map_, loaded_tabs,
                    active_tab_index, &context_);
  }
  if (!loaded_tabs_map_.empty()) {
    if (root_storage_id_.has_value()) {
      context_.AddWarning(
          StorageLoadWarningCode::kOrphanedTabs,
          "Tabs present that are not reachable from the root node.");
    } else {
      context_.AddWarning(StorageLoadWarningCode::kMissingRootNodeWithTabs,
                          "Root node missing but tabs are present.");
    }
    // Drain any remaining unreachable tabs in arbitrary order. When
    // `root_storage_id_` is absent, `active_tab_storage_id_` is unset so
    // `active_tab_index` remains `std::nullopt`.
    for (auto& [storage_id, tab] : loaded_tabs_map_) {
      if (!active_tab_index.has_value() && active_tab_storage_id_.has_value() &&
          active_tab_storage_id_.value() == storage_id) {
        active_tab_index = loaded_tabs.size();
      }
      loaded_tabs.emplace_back(std::move(tab));
    }
    loaded_tabs_map_.clear();
  }

  // TODO(crbug.com/460490530): CHECK that every tab row was found in the
  // child traversal. Otherwise we've got an inconsistent state and cleanup
  // may be necessary.

  StorageLoadedData* result = new StorageLoadedData(
      window_tag_, is_off_the_record_, std::move(loaded_tabs),
      std::move(loaded_groups_), std::move(tracker_), active_tab_index,
      std::move(context_));
  return base::WrapUnique(result);
}

StorageLoadedData::StorageLoadedData(
    std::string_view window_tag,
    bool is_off_the_record,
    std::vector<tabs_pb::TabState> loaded_tabs,
    std::vector<std::unique_ptr<TabGroupCollectionData>> loaded_groups,
    std::unique_ptr<RestoreEntityTracker> tracker,
    std::optional<int> active_tab_index,
    StorageLoadingContext context)
    : window_tag_(window_tag),
      is_off_the_record_(is_off_the_record),
      loaded_tabs_(std::move(loaded_tabs)),
      loaded_groups_(std::move(loaded_groups)),
      tracker_(std::move(tracker)),
      active_tab_index_(active_tab_index),
      context_(std::move(context)) {
  // Re-assign context, since it was moved.
  tracker_->SetLoadingContext(&context_);
  context_.CommitWarnings(base::PassKey<StorageLoadedData>());
}

StorageLoadedData::~StorageLoadedData() = default;

RestoreEntityTracker* StorageLoadedData::GetTracker() const {
  return tracker_.get();
}

std::vector<tabs_pb::TabState>& StorageLoadedData::GetLoadedTabs() {
  return loaded_tabs_;
}

std::vector<std::unique_ptr<TabGroupCollectionData>>&
StorageLoadedData::GetLoadedGroups() {
  return loaded_groups_;
}

std::optional<int> StorageLoadedData::GetActiveTabIndex() const {
  return active_tab_index_;
}

const StorageLoadingContext& StorageLoadedData::GetLoadingContext() const {
  return context_;
}

const std::string& StorageLoadedData::GetWindowTag() const {
  return window_tag_;
}

bool StorageLoadedData::IsOffTheRecord() const {
  return is_off_the_record_;
}

void StorageLoadedData::NotifyNodeRejected(StorageId node) {
  observers_.Notify(&Observer::OnNodeRejected, node);
}

void StorageLoadedData::RegisterObserver(Observer* observer) {
  observers_.AddObserver(observer);
}

void StorageLoadedData::UnregisterObserver(Observer* observer) {
  observers_.RemoveObserver(observer);
}

}  // namespace tabs
