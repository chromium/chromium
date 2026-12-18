// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/accessibility/ax_tree.h"

#include <stddef.h>

#include <algorithm>
#include <functional>
#include <iterator>
#include <numeric>
#include <tuple>
#include <utility>

#include "base/auto_reset.h"
#include "base/check_deref.h"
#include "base/check_op.h"
#include "base/command_line.h"
#include "base/containers/adapters.h"
#include "base/containers/map_util.h"
#include "base/containers/span.h"
#include "base/debug/crash_logging.h"
#include "base/logging.h"
#include "base/memory/ptr_util.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/metrics/histogram_functions.h"
#include "base/metrics/histogram_macros.h"
#include "base/no_destructor.h"
#include "base/notreached.h"
#include "base/observer_list.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/timer/elapsed_timer.h"
#include "components/crash/core/common/crash_key.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_map.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_set.h"
#include "ui/accessibility/accessibility_features.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/accessibility/ax_event.h"
#include "ui/accessibility/ax_node.h"
#include "ui/accessibility/ax_node_id_forward.h"
#include "ui/accessibility/ax_node_position.h"
#include "ui/accessibility/ax_role_properties.h"
#include "ui/accessibility/ax_selection.h"
#include "ui/accessibility/ax_table_info.h"
#include "ui/accessibility/ax_tree_observer.h"
#include "ui/gfx/geometry/transform.h"

#define ACCESSIBILITY_TREE_UNSERIALIZE_ERROR_HISTOGRAM(enum_value) \
  base::UmaHistogramEnumeration(                                   \
      "Accessibility.Reliability.Tree.UnserializeError", enum_value)

namespace ui {

namespace {

// This is the list of reverse relations that are computed.
// This purposely does not include relations such as kRadioGroupIds where
// the reverse relation is not interesting to consumers.
constexpr ax::mojom::IntListAttribute kReverseRelationIntListAttributes[] = {
    ax::mojom::IntListAttribute::kControlsIds,
    ax::mojom::IntListAttribute::kDetailsIds,
    ax::mojom::IntListAttribute::kDescribedbyIds,
    ax::mojom::IntListAttribute::kErrormessageIds,
    ax::mojom::IntListAttribute::kFlowtoIds,
    ax::mojom::IntListAttribute::kLabelledbyIds};
constexpr ax::mojom::IntAttribute kReverseRelationIntAttributes[] = {
    ax::mojom::IntAttribute::kActivedescendantId};

std::string TreeToStringHelper(const AXNode* node,
                               int indent,
                               bool verbose,
                               int& max_items) {
  if (!node || max_items == 0) {
    return "";
  }

  std::string str = base::StrCat(
      {std::string(2 * indent, ' '), node->data().ToString(verbose), "\n"});

  if (max_items > 0 && --max_items == 0) {
    return str;
  }

  return std::accumulate(
      node->children().cbegin(), node->children().cend(), std::move(str),
      [indent, verbose, &max_items](std::string str,
                                   const AXNode* child) mutable {
        str.append(TreeToStringHelper(child, indent + 1, verbose, max_items));
        return str;
      });
}

// Return a formatted, indented, string representation of the tree, with each
// node on its own line.
// To stringify the entire tree, pass in max_items = -1.
// This method is used to help diagnose inconsistent tree states. Limiting the
// max number of items avoids out of memory errors and excessive logging.
constexpr int kMaxItemsToStringify = 200;

std::string TreeToString(const AXNode* node,
                         int indent,
                         bool verbose,
                         int max_items = kMaxItemsToStringify) {
  return TreeToStringHelper(node, indent, verbose, max_items);
}

// Given two vectors of <K, V> key, value pairs representing an "old" vs "new"
// state, or "before" vs "after", calls a callback function for each key that
// changed value. Note that if an attribute is removed, that will result in
// a call to the callback with the value changing from the previous value to
// |empty_value|, and similarly when an attribute is added.
template <typename C, typename V, typename F>
void CallIfAttributeValuesChanged(const C& old_pairs,
                                  const C& new_pairs,
                                  const V& empty_value,
                                  F callback) {
  for (auto old_it = old_pairs.begin(), new_it = new_pairs.begin(),
            old_end = old_pairs.end(), new_end = new_pairs.end();
       old_it != old_end || new_it != new_end;) {
    // If we reached the end of one of the vectors.
    if (old_it == old_end) {
      const auto& [new_key, new_value] = *new_it;
      if (new_value != empty_value) {
        callback(new_key, empty_value, new_value);
      }
      ++new_it;
      continue;
    }
    if (new_it == new_end) {
      const auto& [old_key, old_value] = *old_it;
      if (old_value != empty_value) {
        callback(old_key, old_value, empty_value);
      }
      ++old_it;
      continue;
    }

    const auto& [old_key, old_value] = *old_it;
    const auto& [new_key, new_value] = *new_it;
    if (old_key == new_key) {
      if (old_value != new_value) {
        callback(old_key, old_value, new_value);
      }
      ++old_it;
      ++new_it;
    } else if (old_key < new_key) {
      // This means `new_pairs` has no key for `old_key`.
      if (old_value != empty_value) {
        callback(old_key, old_value, empty_value);
      }
      ++old_it;
    } else {
      // This means `old_pairs` has no key for `new_key`.
      if (new_value != empty_value) {
        callback(new_key, empty_value, new_value);
      }
      ++new_it;
    }
  }
}

template <typename EnumType, typename CallbackType>
void CallIfAttributeValuesChanged(const ui::AXBitset<EnumType>& old_attributes,
                                  const ui::AXBitset<EnumType>& new_attributes,
                                  bool value_if_unset,
                                  CallbackType callback) {
  // `old_values` and `new_values` will contain:
  //   - The actual T/F value for explicitly set attributes.
  //   - '0' for attributes that were not set.
  uint64_t old_values =
      old_attributes.GetValues() & old_attributes.GetSetBits();
  uint64_t new_values =
      new_attributes.GetValues() & new_attributes.GetSetBits();

  // If `value_if_unset` is true, it means any attribute *not* in `set_bits_`
  // should be treated as having the value 'true'.
  if (value_if_unset) {
    old_values |= ~old_attributes.GetSetBits();
    new_values |= ~new_attributes.GetSetBits();
  }

  // `changes` will have a '1' at each bit position where the old and new values
  // differ.
  uint64_t changes = old_values ^ new_values;
  while (changes) {
    // Get the index of the least significant '1' bit in `changes`.
    // This is an attribute that has changed its effective value.
    uint64_t index = std::countr_zero(changes);
    uint64_t mask = 1ULL << index;

    // Extract the effective old and new value for this specific attribute.
    bool effective_old_value = static_cast<bool>(old_values & mask);
    bool effective_new_value = static_cast<bool>(new_values & mask);

    CHECK_NE(effective_old_value, effective_new_value,
             base::NotFatalUntil::M163);
    EnumType attr = static_cast<EnumType>(index);
    callback(attr, effective_old_value, effective_new_value);

    // Clear the processed differing bit from `changes` to find the next one.
    changes &= changes - 1;
  }
}

bool IsCollapsed(const AXNode* node) {
  return node && node->HasState(ax::mojom::State::kCollapsed);
}

// `AXComputedNodeData` includes the contents of child trees, so a change to a
// child tree also invalidates its host node and all of that node's ancestors.
void ClearComputedNodeDataCrossingTreeBoundary(AXNode* node) {
  for (; node; node = node->GetParentCrossingTreeBoundary()) {
    node->ClearComputedNodeData();
  }
}

}  // namespace

// static
bool AXTree::is_focused_node_always_unignored_ = false;

// This object is used to track structure changes that will occur for a specific
// AXID. This includes how many times we expect that a node with a specific AXID
// will be created and/or destroyed, and how many times a subtree rooted at AXID
// expects to be destroyed during an AXTreeUpdate.
//
// An AXTreeUpdate is a serialized representation of an atomic change to an
// AXTree. See also |AXTreeUpdate| which documents the nature and invariants
// required to atomically update the AXTree.
//
// The reason that we must track these counts, and the reason these are counts
// rather than a bool/flag is because an AXTreeUpdate may contain multiple
// AXNodeData updates for a given AXID. A common way that this occurs is when
// multiple AXTreeUpdates are merged together, combining their AXNodeData list.
// Additionally AXIDs may be reused after being removed from the tree,
// most notably when "reparenting" a node. A "reparent" occurs when an AXID is
// first destroyed from the tree then created again in the same AXTreeUpdate,
// which may also occur multiple times with merged updates.
//
// We need to accumulate these counts for 3 reasons :
//   1. To determine what structure changes *will* occur before applying
//      updates to the tree so that we can notify observers of structure changes
//      when the tree is still in a stable and unchanged state.
//   2. Capture any errors *before* applying updates to the tree structure
//      due to the order of (or lack of) AXNodeData entries in the update
//      so we can abort a bad update instead of applying it partway.
//   3. To validate that the expectations we accumulate actually match
//      updates that are applied to the tree.
//
// To reiterate the invariants that this structure is taking a dependency on
// from |AXTreeUpdate|, suppose that the next AXNodeData to be applied is
// |node|. The following invariants must hold:
// 1. Either
//   a) |node.id| is already in the tree, or
//   b) the tree is empty, and
//      |node| is the new root of the tree, and
//      |node.role| == kRootWebArea.
// 2. Every child id in |node.child_ids| must either be already a child
//        of this node, or a new id not previously in the tree. It is not
//        allowed to "reparent" a child to this node without first removing
//        that child from its previous parent.
// 3. When a new id appears in |node.child_ids|, the tree should create a
//        new uninitialized placeholder node for it immediately. That
//        placeholder must be updated within the same AXTreeUpdate, otherwise
//        it's a fatal error. This guarantees the tree is always complete
//        before or after an AXTreeUpdate.
struct PendingStructureChanges {
  explicit PendingStructureChanges(const AXNode* node)
      : destroy_subtree_count(0),
        destroy_node_count(0),
        create_node_count(0),
        // This tracks whether the node previously existed on construction.
        node_exists(!!node),
        parent_node_id((node && node->parent())
                           ? std::make_optional<AXNodeID>(node->parent()->id())
                           : std::nullopt),
        last_known_data(node ? &node->data() : nullptr) {}

  // Returns true if this node has any changes remaining.
  // This includes pending subtree or node destruction, and node creation.
  bool DoesNodeExpectAnyStructureChanges() const {
    return DoesNodeExpectSubtreeWillBeDestroyed() ||
           DoesNodeExpectNodeWillBeDestroyed() ||
           DoesNodeExpectNodeWillBeCreated();
  }

  // Returns true if there are any pending changes that require destroying
  // this node or its subtree.
  bool DoesNodeExpectSubtreeOrNodeWillBeDestroyed() const {
    return DoesNodeExpectSubtreeWillBeDestroyed() ||
           DoesNodeExpectNodeWillBeDestroyed();
  }

  // Returns true if the subtree rooted at this node needs to be destroyed
  // during the update, but this may not be the next action that needs to be
  // performed on the node.
  bool DoesNodeExpectSubtreeWillBeDestroyed() const {
    return destroy_subtree_count;
  }

  // Returns true if this node needs to be destroyed during the update, but this
  // may not be the next action that needs to be performed on the node.
  bool DoesNodeExpectNodeWillBeDestroyed() const { return destroy_node_count; }

  // Returns true if this node needs to be created during the update, but this
  // may not be the next action that needs to be performed on the node.
  bool DoesNodeExpectNodeWillBeCreated() const { return create_node_count; }

  // Returns true if this node would exist in the tree as of the last pending
  // update that was processed, and the node has not been provided node data.
  bool NeedsLastKnownData() const { return node_exists && !last_known_data; }

  // Keep track of the number of times the subtree rooted at this node
  // will be destroyed.
  // An example of when this count may be larger than 1 is if updates were
  // merged together. A subtree may be [created,] destroyed, created, and
  // destroyed again within the same |AXTreeUpdate|. The important takeaway here
  // is that an update may request destruction of a subtree rooted at an
  // AXID more than once, not that a specific subtree is being destroyed
  // more than once.
  int32_t destroy_subtree_count = 0;

  // Keep track of the number of times this node will be destroyed.
  // An example of when this count may be larger than 1 is if updates were
  // merged together. A node may be [created,] destroyed, created, and destroyed
  // again within the same |AXTreeUpdate|. The important takeaway here is that
  // an AXID may request destruction more than once, not that a specific node
  // is being destroyed more than once.
  int32_t destroy_node_count = 0;

  // Keep track of the number of times this node will be created.
  // An example of when this count may be larger than 1 is if updates were
  // merged together. A node may be [destroyed,] created, destroyed, and created
  // again within the same |AXTreeUpdate|. The important takeaway here is that
  // an AXID may request creation more than once, not that a specific node is
  // being created more than once.
  int32_t create_node_count = 0;

  // Keep track of whether this node exists in the tree as of the last pending
  // update that was processed.
  //
  // This value gets set to true whenever a node will be created and to false
  // whenever a node will be destroyed or cleared via node_id_to_clear.
  bool node_exists;

  // Keep track of whether this node has already been notified via
  // `OnNodeDataWillChange` during this update.
  bool notified_attributes_will_change = false;

  // Keep track of the parent id for this node as of the last pending
  // update that was processed.
  std::optional<AXNodeID> parent_node_id;

  // Keep track of the last known node data for this node.
  // This will be null either when a node does not exist in the tree, or
  // when the node is new and has not been initialized with node data yet.
  // This is needed to determine what children have changed between pending
  // updates.
  raw_ptr<const AXNodeData> last_known_data;
};

// Represents the different states when computing PendingStructureChanges
// required for tree Unserialize.
enum class AXTreePendingStructureStatus {
  // PendingStructureChanges have not begun computation.
  kNotStarted,
  // PendingStructureChanges are currently being computed.
  kComputing,
  // All PendingStructureChanges have successfully been computed.
  kComplete,
  // An error occurred when computing pending changes.
  kFailed,
};

// Intermediate state to keep track of during a tree update.
struct AXTreeUpdateState {
  AXTreeUpdateState(const AXTree& tree, const AXTreeUpdate& pending_tree_update)
      : pending_tree_update(pending_tree_update), tree(tree) {
    // Allocate space to hold one item per node plus a little slop.
    node_id_to_pending_data.reserve(pending_tree_update.nodes.size() + 10);
  }

  // Returns whether this update creates a node marked by |node_id|.
  bool IsCreatedNode(AXNodeID node_id) const {
    return new_node_ids.contains(node_id);
  }

  // Returns whether this update creates |node|.
  bool IsCreatedNode(const AXNode* node) const {
    return IsCreatedNode(node->id());
  }

  // Returns whether this update reparents |node|.
  bool IsReparentedNode(const AXNode* node) const {
    DCHECK_EQ(AXTreePendingStructureStatus::kComplete, pending_update_status)
        << "This method should not be called before pending changes have "
           "finished computing.";
    return IsReparentedNode(node->id());
  }

  // Returns whether this update reparents the node represented by `node_data`.
  bool IsReparentedNode(const AXNodeID node_id) const {
    return reparenting_node_ids.contains(node_id);
  }

  // Returns true if the node should exist in the tree, and does not have node
  // data set.
  //
  // The node should exist if it previously existed in the tree (and isn't
  // marked for destruction), will be created, or will be re-created after being
  // cleared via node_id_to_clear. There may be no node data set if the node
  // wasn't in the tree previously, it will be destroyed, or it was cleared via
  // node_id_to_clear.
  //
  // Together, a true return value indicates the node will be either created or
  // re-created but has yet to have a pointer to node data set.
  bool NeedsLastKnownData(AXNodeID node_id) const {
    DCHECK_EQ(AXTreePendingStructureStatus::kComputing, pending_update_status)
        << "This method should only be called while computing pending changes, "
           "before updates are made to the tree.";
    const PendingStructureChanges* data = GetPendingStructureChanges(node_id);
    return data && data->NeedsLastKnownData();
  }

  // Returns the parent node id for the pending node.
  std::optional<AXNodeID> GetParentIdForPendingNode(AXNodeID node_id) {
    DCHECK_EQ(AXTreePendingStructureStatus::kComputing, pending_update_status)
        << "This method should only be called while computing pending changes, "
           "before updates are made to the tree.";
    // Copy `parent_node_id` before calling `ShouldPendingNodeExistInTree()`,
    // which may insert into `node_id_to_pending_data` and rehash the map.
    std::optional<AXNodeID> parent_node_id =
        GetOrCreatePendingStructureChanges(node_id)->parent_node_id;
    CHECK(!parent_node_id || ShouldPendingNodeExistInTree(*parent_node_id),
          base::NotFatalUntil::M163);
    return parent_node_id;
  }

  // Returns true if this node should exist in the tree.
  bool ShouldPendingNodeExistInTree(AXNodeID node_id) {
    DCHECK_EQ(AXTreePendingStructureStatus::kComputing, pending_update_status)
        << "This method should only be called while computing pending changes, "
           "before updates are made to the tree.";
    return GetOrCreatePendingStructureChanges(node_id)->node_exists;
  }

  // Returns the last known node data for a pending node.
  const AXNodeData& GetLastKnownPendingNodeData(AXNodeID node_id) const {
    DCHECK_EQ(AXTreePendingStructureStatus::kComputing, pending_update_status)
        << "This method should only be called while computing pending changes, "
           "before updates are made to the tree.";
    static base::NoDestructor<AXNodeData> empty_data;
    const PendingStructureChanges* data = GetPendingStructureChanges(node_id);
    return (data && data->last_known_data) ? *data->last_known_data
                                           : *empty_data;
  }

  // Clear the last known pending data for |node_id|.
  void ClearLastKnownPendingNodeData(AXNodeID node_id) {
    DCHECK_EQ(AXTreePendingStructureStatus::kComputing, pending_update_status)
        << "This method should only be called while computing pending changes, "
           "before updates are made to the tree.";
    GetOrCreatePendingStructureChanges(node_id)->last_known_data = nullptr;
  }

  // Update the last known pending node data for |node_data.id|.
  void SetLastKnownPendingNodeData(const AXNodeData* node_data) {
    DCHECK_EQ(AXTreePendingStructureStatus::kComputing, pending_update_status)
        << "This method should only be called while computing pending changes, "
           "before updates are made to the tree.";
    GetOrCreatePendingStructureChanges(node_data->id)->last_known_data =
        node_data;
  }

  // Returns the number of times the update is expected to destroy a
  // subtree rooted at |node_id|.
  int32_t GetPendingDestroySubtreeCount(AXNodeID node_id) const {
    DCHECK_EQ(AXTreePendingStructureStatus::kComplete, pending_update_status)
        << "This method should not be called before pending changes have "
           "finished computing.";
    if (const PendingStructureChanges* data =
            GetPendingStructureChanges(node_id)) {
      return data->destroy_subtree_count;
    }
    return 0;
  }

  // Increments the number of times the update is expected to
  // destroy a subtree rooted at |node_id|.
  // Returns true on success, false on failure when the node will not exist.
  bool IncrementPendingDestroySubtreeCount(AXNodeID node_id) {
    DCHECK_EQ(AXTreePendingStructureStatus::kComputing, pending_update_status)
        << "This method should only be called while computing pending changes, "
           "before updates are made to the tree.";
    PendingStructureChanges* data = GetOrCreatePendingStructureChanges(node_id);
    if (!data->node_exists)
      return false;

    ++data->destroy_subtree_count;
    return true;
  }

  // Decrements the number of times the update is expected to
  // destroy a subtree rooted at |node_id|.
  void DecrementPendingDestroySubtreeCount(AXNodeID node_id) {
    DCHECK_EQ(AXTreePendingStructureStatus::kComplete, pending_update_status)
        << "This method should not be called before pending changes have "
           "finished computing.";
    if (PendingStructureChanges* data = GetPendingStructureChanges(node_id)) {
      CHECK_GT(data->destroy_subtree_count, 0, base::NotFatalUntil::M163);
      --data->destroy_subtree_count;
    }
  }

  // Returns the number of times the update is expected to destroy
  // a node with |node_id|.
  int32_t GetPendingDestroyNodeCount(AXNodeID node_id) const {
    DCHECK_EQ(AXTreePendingStructureStatus::kComplete, pending_update_status)
        << "This method should not be called before pending changes have "
           "finished computing.";
    if (const PendingStructureChanges* data =
            GetPendingStructureChanges(node_id)) {
      return data->destroy_node_count;
    }
    return 0;
  }

  // Increments the number of times the update is expected to
  // destroy a node with |node_id|.
  // Returns true on success, false on failure when the node will not exist.
  bool IncrementPendingDestroyNodeCount(AXNodeID node_id) {
    DCHECK_EQ(AXTreePendingStructureStatus::kComputing, pending_update_status)
        << "This method should only be called while computing pending changes, "
           "before updates are made to the tree.";
    PendingStructureChanges* data = GetOrCreatePendingStructureChanges(node_id);
    if (!data->node_exists)
      return false;

    ++data->destroy_node_count;
    data->node_exists = false;
    data->last_known_data = nullptr;
    data->parent_node_id = std::nullopt;
    if (pending_root_id == node_id)
      pending_root_id = std::nullopt;

    // This node may have been flagged for reparenting previously. It is now
    // deleted (possibly again).
    reparenting_node_ids.erase(node_id);
    deleting_node_ids.insert(node_id);

    return true;
  }

  // Decrements the number of times the update is expected to
  // destroy a node with |node_id|.
  void DecrementPendingDestroyNodeCount(AXNodeID node_id) {
    DCHECK_EQ(AXTreePendingStructureStatus::kComplete, pending_update_status)
        << "This method should not be called before pending changes have "
           "finished computing.";
    if (PendingStructureChanges* data = GetPendingStructureChanges(node_id)) {
      CHECK_GT(data->destroy_node_count, 0, base::NotFatalUntil::M163);
      --data->destroy_node_count;
    }
  }

  // Returns the number of times the update is expected to create
  // a node with |node_id|.
  int32_t GetPendingCreateNodeCount(AXNodeID node_id) const {
    DCHECK_EQ(AXTreePendingStructureStatus::kComplete, pending_update_status)
        << "This method should not be called before pending changes have "
           "finished computing.";
    if (const PendingStructureChanges* data =
            GetPendingStructureChanges(node_id)) {
      return data->create_node_count;
    }
    return 0;
  }

  // Increments the number of times the update is expected to
  // create a node with |node_id|.
  // Returns true on success, false on failure when the node will already exist.
  bool IncrementPendingCreateNodeCount(AXNodeID node_id,
                                       std::optional<AXNodeID> parent_node_id) {
    DCHECK_EQ(AXTreePendingStructureStatus::kComputing, pending_update_status)
        << "This method should only be called while computing pending changes, "
           "before updates are made to the tree.";
    PendingStructureChanges* data = GetOrCreatePendingStructureChanges(node_id);
    if (data->node_exists)
      return false;

    ++data->create_node_count;
    data->node_exists = true;
    data->parent_node_id = parent_node_id;

    if (data->destroy_node_count > 0) {
      // This node was destroyed by a previous update. This means a reparenting.
      reparenting_node_ids.insert(node_id);

      // This also means the node isn't going to be deleted after all.
      deleting_node_ids.erase(node_id);
    }

    return true;
  }

  // Decrements the number of times the update is expected to
  // create a node with |node_id|.
  void DecrementPendingCreateNodeCount(AXNodeID node_id) {
    DCHECK_EQ(AXTreePendingStructureStatus::kComplete, pending_update_status)
        << "This method should not be called before pending changes have "
           "finished computing.";
    if (PendingStructureChanges* data = GetPendingStructureChanges(node_id)) {
      CHECK_GT(data->create_node_count, 0, base::NotFatalUntil::M163);
      --data->create_node_count;
    }
  }

  // Returns true if this node's updated data in conjunction with the updated
  // tree data indicate that the node will need to invalidate any of its cached
  // values, such as the number of its unignored children.
  // TODO(accessibility) Can we use ignored_state_changed_ids here?
  bool HasIgnoredChanged(const AXNodeData& new_data) const {
    DCHECK_EQ(AXTreePendingStructureStatus::kComputing, pending_update_status)
        << "This method should only be called while computing pending changes, "
           "before updates are made to the tree.";
    const AXNodeData& old_data = GetLastKnownPendingNodeData(new_data.id);
    return AXTree::ComputeNodeIsIgnored(
               old_tree_data ? &old_tree_data.value() : nullptr, old_data) !=
           AXTree::ComputeNodeIsIgnored(
               new_tree_data ? &new_tree_data.value() : nullptr, new_data);
  }

  // Returns whether this update must invalidate the unignored cached
  // values for |node_id|.
  bool InvalidatesUnignoredCachedValues(AXNodeID node_id) const {
    return invalidate_unignored_cached_values_ids.contains(node_id);
  }

  // Ordinary edits invalidate scopes on the changed nodes' ancestor paths.
  // Reparenting can also affect old paths, and a focus change can expose an
  // ignored node without any node update. Selection offsets alone cannot.
  bool RequiresTreeWideWordCacheInvalidation() const {
    if (root_will_be_created ||
        pending_tree_update->node_id_to_clear != kInvalidAXNodeID ||
        !reparenting_node_ids.empty()) {
      return true;
    }
    return new_tree_data &&
           (old_tree_data->tree_id != new_tree_data->tree_id ||
            old_tree_data->parent_tree_id != new_tree_data->parent_tree_id ||
            old_tree_data->focused_tree_id != new_tree_data->focused_tree_id ||
            old_tree_data->focus_id != new_tree_data->focus_id);
  }

  // Adds the parent of |node_id| to the list of nodes to invalidate unignored
  // cached values.
  void InvalidateParentNodeUnignoredCacheValues(AXNodeID node_id) {
    DCHECK_EQ(AXTreePendingStructureStatus::kComputing, pending_update_status)
        << "This method should only be called while computing pending changes, "
           "before updates are made to the tree.";
    std::optional<AXNodeID> parent_node_id = GetParentIdForPendingNode(node_id);
    if (parent_node_id) {
      invalidate_unignored_cached_values_ids.insert(*parent_node_id);
    }
  }

  // Marks `node_id` as notified for `OnNodeDataWillChange` and returns true if
  // this is the first time for this update.
  bool MarkAttributesWillChangeNotified(AXNodeID node_id) {
    DCHECK_EQ(AXTreePendingStructureStatus::kComplete, pending_update_status)
        << "This method should not be called before pending changes have "
           "finished computing.";
    PendingStructureChanges* data = GetPendingStructureChanges(node_id);
    CHECK(data);
    if (data->notified_attributes_will_change) {
      return false;
    }
    data->notified_attributes_will_change = true;
    return true;
  }

  // Moves `node`'s `AXNodeData` into `old_node_id_to_data` if none is already
  // held.
  void SaveOldDataForNode(AXNode* node) {
    auto [iter, inserted] = old_node_id_to_data.try_emplace(node->id());
    if (inserted) {
      iter->second = node->TakeData();
    }
  }

  // Indicates the status for calculating what changes will occur during
  // an update before the update applies changes.
  AXTreePendingStructureStatus pending_update_status =
      AXTreePendingStructureStatus::kNotStarted;

  // Keeps track of the existing tree's root node id when calculating what
  // changes will occur during an update before the update applies changes.
  std::optional<AXNodeID> pending_root_id;

  // Keeps track of whether the root node will need to be created as a new node.
  // This may occur either when the root node does not exist before applying
  // updates to the tree (new tree), or if the root is the |node_id_to_clear|
  // and will be destroyed before applying AXNodeData updates to the tree.
  bool root_will_be_created = false;

  // During an update, this keeps track of all node IDs that have been
  // implicitly referenced as part of this update, but haven't been updated yet.
  // It's an error if there are any pending nodes at the end of Unserialize.
  absl::flat_hash_set<AXNodeID> pending_node_ids;

  // Keeps track of nodes whose cached unignored child count, or unignored
  // index in parent may have changed, and must be updated.
  absl::flat_hash_set<AXNodeID> invalidate_unignored_cached_values_ids;

  // Keeps track of nodes that have changed their node data or their ignored
  // state.
  absl::flat_hash_set<AXNodeID> node_data_changed_ids;

  // Keeps track of any nodes that are changing their ignored state.
  absl::flat_hash_set<AXNodeID> ignored_state_changed_ids;

  // Keeps track of new nodes created during this update.
  absl::flat_hash_set<AXNodeID> new_node_ids;

  // Nodes expected to be deleted.
  absl::flat_hash_set<AXNodeID> deleting_node_ids;

  // Nodes expected to be reparented.
  absl::flat_hash_set<AXNodeID> reparenting_node_ids;

  // Maps between a node id and its pending update information.
  absl::flat_hash_map<AXNodeID, PendingStructureChanges>
      node_id_to_pending_data;

  // Maps between a node id and the data it owned before being updated.
  // We need to keep this around in order to correctly fire post-update events.
  absl::flat_hash_map<AXNodeID, AXNodeData> old_node_id_to_data;

  // Reusable scratch buffers for child ID deduplication/diffing in
  // `ComputePendingChangesToNode()` and `DeleteOldChildren()`, avoiding
  // per-node `base::flat_set` / `std::vector` heap allocations.
  std::vector<AXNodeID> scratch_new_child_ids;
  std::vector<AXNodeID> scratch_old_child_ids;
  std::vector<AXNodeID> scratch_diff_child_ids;

  // Node IDs from `pending_tree_update->nodes` captured before `UpdateNode()`
  // potentially moves individual `AXNodeData` entries out of the update.
  std::vector<AXNodeID> updated_node_ids;

  // True once at least one `AXNodeData` entry has been moved out of
  // `pending_tree_update->nodes` during `Unserialize(AXTreeUpdate&&)`.
  bool moved_nodes_from_update = false;

  // Optional copy of the old tree data, only populated when the tree data will
  // need to be updated.
  std::optional<AXTreeData> old_tree_data;

  // Optional copy of the updated tree data, used when calculating what changes
  // will occur during an update before the update applies changes.
  std::optional<AXTreeData> new_tree_data;

  // Keep track of the pending tree update to help create useful error messages.
  // TODO(crbug.com/40736019) Revert this once we have the crash data we need
  // (crrev.com/c/2892259).
  const raw_ref<const AXTreeUpdate> pending_tree_update;

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_WIN)
  bool should_clear_extra_announcement_nodes = false;
#endif  // BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_WIN)

 private:
  PendingStructureChanges* GetPendingStructureChanges(AXNodeID node_id) {
    auto iter = node_id_to_pending_data.find(node_id);
    return (iter != node_id_to_pending_data.end()) ? &iter->second : nullptr;
  }

  const PendingStructureChanges* GetPendingStructureChanges(
      AXNodeID node_id) const {
    auto iter = node_id_to_pending_data.find(node_id);
    return (iter != node_id_to_pending_data.cend()) ? &iter->second : nullptr;
  }

  PendingStructureChanges* GetOrCreatePendingStructureChanges(
      AXNodeID node_id) {
    auto iter = node_id_to_pending_data.find(node_id);
    if (iter != node_id_to_pending_data.end()) {
      return &iter->second;
    }
    auto [inserted_iter, inserted] =
        node_id_to_pending_data.try_emplace(node_id, tree->GetFromId(node_id));
    return &inserted_iter->second;
  }

  // We need to hold onto a reference to the AXTree so that we can
  // lazily initialize |PendingStructureChanges| objects.
  const raw_ref<const AXTree> tree;
};

struct AXTree::OrderedSetContent {
  explicit OrderedSetContent(const AXNode* ordered_set = nullptr)
      : ordered_set_(ordered_set) {}
  ~OrderedSetContent() = default;

  OrderedSetContent(const OrderedSetContent&) = delete;
  OrderedSetContent(OrderedSetContent&&) noexcept = default;
  OrderedSetContent& operator=(const OrderedSetContent&) = delete;
  OrderedSetContent& operator=(OrderedSetContent&&) noexcept = default;

  std::vector<raw_ptr<const AXNode, DanglingUntriaged>> set_items_;

  // Some ordered set items may not be associated with an ordered set.
  raw_ptr<const AXNode> ordered_set_;
};

struct AXTree::OrderedSetItemsMap {
  OrderedSetItemsMap() = default;
  ~OrderedSetItemsMap() = default;

  // Check if a particular hierarchical level exists in this map.
  bool HierarchicalLevelExists(std::optional<int> level) {
    if (items_map_.find(level) == items_map_.end())
      return false;
    return true;
  }

  // Add the OrderedSetContent to the corresponding hierarchical level in the
  // map.
  void Add(std::optional<int> level, OrderedSetContent ordered_set_content) {
    items_map_[level].push_back(std::move(ordered_set_content));
  }

  // Add an ordered set item to the OrderedSetItemsMap given its hierarchical
  // level. We always want to append the item to the last OrderedSetContent of
  // that hierarchical level, due to the following:
  //   - The last OrderedSetContent on any level of the items map is in progress
  //     of being populated.
  //   - All other OrderedSetContent other than the last one on a level
  //     represents a complete ordered set and should not be modified.
  void AddItemToBack(std::optional<int> level, const AXNode* item) {
    auto iter = items_map_.find(level);
    if (iter == items_map_.end()) {
      return;  // Level does not exist.
    }
    std::vector<OrderedSetContent>& sets_list = iter->second;
    if (!sets_list.empty()) {
      OrderedSetContent& ordered_set_content = sets_list.back();
      ordered_set_content.set_items_.push_back(item);
    }
  }

  // Retrieve the first OrderedSetContent of the OrderedSetItemsMap.
  OrderedSetContent* GetFirstOrderedSetContent() {
    if (items_map_.empty())
      return nullptr;

    std::vector<OrderedSetContent>& sets_list = items_map_.begin()->second;
    if (sets_list.empty())
      return nullptr;

    return &(sets_list.front());
  }

  // Clears all the content in the map.
  void Clear() { items_map_.clear(); }

  // Maps a hierarchical level to a list of OrderedSetContent.
  std::map<std::optional<int32_t>, std::vector<OrderedSetContent>> items_map_;
};

// static
void AXTree::SetFocusedNodeShouldNeverBeIgnored() {
  is_focused_node_always_unignored_ = true;
}

// static
bool AXTree::MightBeIgnoredChildTreeHost(const AXNodeData& node_data) {
  // `ComputeNodeIsIgnored` reads the focus as well, but the focus can only
  // make a node unignored. This test is thus never false for a node that
  // `AXNode::IsIgnored` reports as ignored.
  return node_data.HasStringAttribute(
             ax::mojom::StringAttribute::kChildTreeId) &&
         (node_data.HasState(ax::mojom::State::kIgnored) ||
          node_data.role == ax::mojom::Role::kNone ||
          node_data.role == ax::mojom::Role::kRowGroup);
}

// static
bool AXTree::ComputeNodeIsIgnored(const AXTreeData* optional_tree_data,
                                  const AXNodeData& node_data) {
  // A node with an ARIA presentational role (role="none") should also be
  // ignored.
  bool is_ignored = node_data.HasState(ax::mojom::State::kIgnored) ||
                    node_data.role == ax::mojom::Role::kNone;

  // Exception: We should never ignore focused nodes otherwise users of
  // assistive software might be unable to interact with the webpage.
  //
  // TODO(nektar): This check is erroneous: It's missing a check of
  // focused_tree_id. Fix after updating `AXNode::IsFocusedInThisTree`.
  if (is_focused_node_always_unignored_ && is_ignored && optional_tree_data &&
      optional_tree_data->focus_id != kInvalidAXNodeID &&
      node_data.id == optional_tree_data->focus_id) {
    // If the focus has moved to or away from this node, it can also flip the
    // ignored state, provided that the node's data has the ignored state in the
    // first place. In all other cases, focus cannot affect the ignored state.
    is_ignored = false;
  }

  return is_ignored;
}

// static
bool AXTree::ComputeNodeIsIgnoredChanged(
    const AXTreeData* optional_old_tree_data,
    const AXNodeData& old_node_data,
    const AXTreeData* optional_new_tree_data,
    const AXNodeData& new_node_data) {
  // We should not notify observers of an ignored state change if the node was
  // invisible and continues to be invisible after the update. Also, we should
  // not notify observers if the node has flipped its invisible state from
  // invisible to visible or vice versa. This is because when invisibility
  // changes, the entire subtree is being inserted or removed. For example if
  // the "hidden" CSS property is deleted from a list item, its ignored state
  // will change but the change would be due to the list item becoming visible
  // and thereby adding a whole subtree of nodes, including a list marker and
  // possibly some static text. This situation arises because hidden nodes are
  // included in the internal accessibility tree, but they are marked as
  // ignored.
  //
  // TODO(nektar): This should be dealt with by fixing AXEventGenerator or
  // individual platforms.
  const bool old_node_is_ignored =
      ComputeNodeIsIgnored(optional_old_tree_data, old_node_data);
  const bool new_node_is_ignored =
      ComputeNodeIsIgnored(optional_new_tree_data, new_node_data);
  return old_node_is_ignored != new_node_is_ignored;
}

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_WIN)
ExtraAnnouncementNodes::ExtraAnnouncementNodes(AXNode* root) {
  assertive_node_ = CreateNode("assertive", root);
  polite_node_ = CreateNode("polite", root);
}

ExtraAnnouncementNodes::~ExtraAnnouncementNodes() {
  assertive_node_.reset();
  polite_node_.reset();
}

std::unique_ptr<AXNode> ExtraAnnouncementNodes::CreateNode(
    const std::string& live_status,
    AXNode* root) {
  AXNodeData data;

  // Use a negative number so as not to conflict with positive-numbered node IDs
  // from tree sources.
  data.id = root->tree()->GetNextNegativeInternalNodeId();
  data.role = ax::mojom::Role::kTextField;
  data.AddStringAttribute(ax::mojom::StringAttribute::kContainerLiveStatus,
                          live_status);

  const auto count = (live_status == "assertive")
                         ? ExtraAnnouncementNodes::kHighPriorityIndex
                         : ExtraAnnouncementNodes::kNormalPriorityIndex;
  auto node = std::make_unique<AXNode>(
      /*tree=*/root->tree(), /*parent=*/root, /*id=*/data.id,
      /*index_in_parent=*/count + root->GetChildCount(),
      /*unignored_index_in_parent=*/count + root->GetUnignoredChildCount());
  node->SetData(data);
  return node;
}
#endif  // BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_WIN)

AXTree::AXTree() = default;

AXTree::AXTree(const AXTreeUpdate& initial_state) {
  CHECK(Unserialize(initial_state)) << error();
}

AXTree::~AXTree() {
  Destroy();

  CHECK(observers_.empty());
}

void AXTree::AddObserver(AXTreeObserver* observer) {
  observers_.AddObserver(observer);
}

bool AXTree::HasObserver(AXTreeObserver* observer) {
  return observers_.HasObserver(observer);
}

void AXTree::RemoveObserver(AXTreeObserver* observer) {
  observers_.RemoveObserver(observer);
}

const AXTreeID& AXTree::GetAXTreeID() const {
  return data().tree_id;
}

const AXTreeData& AXTree::data() const {
  return data_;
}

void AXTree::SetBlinkWordBoundarySource(bool enabled) {
  if (blink_word_boundary_source_ != enabled) {
    MarkAllWordBoundaryCachesDirty();
    blink_word_boundary_source_ = enabled;
  }
}

void AXTree::MarkAllWordBoundaryCachesDirty() {
  // Each scope refreshes independently. A single dirty bit can't be cleared
  // after the first lookup. Advancing the generation marks all older caches
  // stale without walking the tree or keeping a list of scope roots.
  ++word_boundary_cache_generation_;
}

std::optional<uint64_t> AXTree::GetWordBoundaryCacheGeneration() const {
  if (!blink_word_boundary_source_ ||
      !features::IsAccessibilityBrowserContextualWordBoundariesEnabled()) {
    return std::nullopt;
  }
  return word_boundary_cache_generation_;
}

AXNode* AXTree::GetFromId(AXNodeID id) const {
  if (id == kInvalidAXNodeID) {
    return nullptr;
  }
  auto iter = id_map_.find(id);
  return iter != id_map_.end() ? iter->second.get() : nullptr;
}

void AXTree::Destroy() {
  base::ElapsedThreadTimer timer;
#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_WIN)
  ClearExtraAnnouncementNodes();
#endif  // BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_WIN)

  table_info_map_.clear();
  if (!root_)
    return;

#if DCHECK_IS_ON()
  is_destroyed_ = true;
#endif

  absl::flat_hash_set<AXNodeID> deleting_node_ids;
  RecursivelyNotifyNodeWillBeDeletedForTreeTeardown(*root_, deleting_node_ids);

  observers_.Notify(&AXTreeObserver::OnAtomicUpdateStarting, this,
                    deleting_node_ids, absl::flat_hash_set<AXNodeID>{});

  {
    ScopedTreeUpdateInProgressStateSetter tree_update_in_progress(*this);
    // ExtractAsDangling clears the underlying pointer and returns another
    // raw_ptr instance that is allowed to dangle.
    DestroyNodeAndSubtree(root_.ExtractAsDangling(), nullptr);
  }  // tree_update_in_progress.

  UMA_HISTOGRAM_CUSTOM_TIMES("Accessibility.Performance.AXTree.Destroy2",
                             timer.Elapsed(), base::Microseconds(1),
                             base::Seconds(1), 50);
}

void AXTree::UpdateDataForTesting(const AXTreeData& new_data) {
  if (data_ == new_data)
    return;

  AXTreeUpdate update;
  update.has_tree_data = true;
  update.tree_data = new_data;
  Unserialize(update);
}

gfx::RectF AXTree::RelativeToTreeBoundsInternal(const AXNode* node,
                                                gfx::RectF bounds,
                                                bool* offscreen,
                                                bool clip_bounds,
                                                bool skip_container_offset,
                                                bool allow_recursion) const {
  // If |bounds| is uninitialized, which is not the same as empty,
  // start with the node bounds.
  if (bounds.width() == 0 && bounds.height() == 0) {
    bounds = node->data().relative_bounds.bounds;

    // If the node bounds is empty (either width or height is zero),
    // try to compute good bounds from the children.
    // If a tree update is in progress, skip this step as children may be in a
    // bad state.
    if (bounds.IsEmpty() && !GetTreeUpdateInProgressState() &&
        allow_recursion) {
      for (AXNode* child : node->children()) {
        gfx::RectF child_bounds = RelativeToTreeBoundsInternal(
            child, gfx::RectF(), /*offscreen=*/nullptr, clip_bounds,
            skip_container_offset,
            /*allow_recursion=*/false);
        bounds.Union(child_bounds);
      }
      if (bounds.width() > 0 && bounds.height() > 0) {
        return bounds;
      }
    }
  } else if (!skip_container_offset) {
    bounds.Offset(node->data().relative_bounds.bounds.x(),
                  node->data().relative_bounds.bounds.y());
  }

  const AXNode* original_node = node;
  while (node != nullptr) {
    if (node->data().relative_bounds.transform)
      bounds = node->data().relative_bounds.transform->MapRect(bounds);
    // Apply any transforms and offsets for each node and then walk up to
    // its offset container. If no offset container is specified, coordinates
    // are relative to the root node.
    const AXNode* container =
        GetFromId(node->data().relative_bounds.offset_container_id);
    if (!container && container != root())
      container = root();
    if (!container || container == node || skip_container_offset)
      break;

    gfx::RectF container_bounds = container->data().relative_bounds.bounds;
    bounds.Offset(container_bounds.x(), container_bounds.y());

    if (container->HasIntAttribute(ax::mojom::IntAttribute::kScrollX) &&
        container->HasIntAttribute(ax::mojom::IntAttribute::kScrollY)) {
      int scroll_x =
          container->GetIntAttribute(ax::mojom::IntAttribute::kScrollX);
      int scroll_y =
          container->GetIntAttribute(ax::mojom::IntAttribute::kScrollY);
      bounds.Offset(-scroll_x, -scroll_y);
    }

    // Get the intersection between the bounds and the container.
    gfx::RectF intersection = bounds;
    intersection.Intersect(container_bounds);

    // Calculate the clipped bounds to determine offscreen state.
    gfx::RectF clipped = bounds;
    // If this node has the kClipsChildren attribute set, clip the rect to fit.
    if (container->GetBoolAttribute(ax::mojom::BoolAttribute::kClipsChildren)) {
      if (!intersection.IsEmpty()) {
        // We can simply clip it to the container.
        clipped = intersection;
      } else {
        // Totally offscreen. Find the nearest edge or corner.
        // Make the minimum dimension 1 instead of 0.
        if (clipped.x() >= container_bounds.width()) {
          clipped.set_x(container_bounds.right() - 1);
          clipped.set_width(1);
        } else if (clipped.x() + clipped.width() <= 0) {
          clipped.set_x(container_bounds.x());
          clipped.set_width(1);
        }
        if (clipped.y() >= container_bounds.height()) {
          clipped.set_y(container_bounds.bottom() - 1);
          clipped.set_height(1);
        } else if (clipped.y() + clipped.height() <= 0) {
          clipped.set_y(container_bounds.y());
          clipped.set_height(1);
        }
      }
    }

    if (clip_bounds)
      bounds = clipped;

    if (container->GetBoolAttribute(ax::mojom::BoolAttribute::kClipsChildren) &&
        intersection.IsEmpty() && !clipped.IsEmpty()) {
      // If it is offscreen with respect to its parent, and the node itself is
      // not empty, label it offscreen.
      // Here we are extending the definition of offscreen to include elements
      // that are clipped by their parents in addition to those clipped by
      // the rootWebArea.
      // No need to update |offscreen| if |intersection| is not empty, because
      // it should be false by default.
      if (offscreen != nullptr)
        *offscreen |= true;
    }

    node = container;
  }

  // If we don't have any size yet, try to adjust the bounds to fill the
  // nearest ancestor that does have bounds.
  //
  // The rationale is that it's not useful to the user for an object to
  // have no width or height and it's probably a bug; it's better to
  // reflect the bounds of the nearest ancestor rather than a 0x0 box.
  // Tag this node as 'offscreen' because it has no true size, just a
  // size inherited from the ancestor.
  if (bounds.width() == 0 && bounds.height() == 0) {
    const AXNode* ancestor = original_node->parent();
    gfx::RectF ancestor_bounds;
    while (ancestor) {
      ancestor_bounds = ancestor->data().relative_bounds.bounds;
      if (ancestor_bounds.width() > 0 || ancestor_bounds.height() > 0)
        break;
      ancestor = ancestor->parent();
    }

    if (ancestor && allow_recursion) {
      bool ignore_offscreen = false;
      ancestor_bounds = RelativeToTreeBoundsInternal(
          ancestor, gfx::RectF(), &ignore_offscreen, clip_bounds,
          skip_container_offset,
          /* allow_recursion = */ false);

      gfx::RectF original_bounds = original_node->data().relative_bounds.bounds;
      if (original_bounds.x() == 0 && original_bounds.y() == 0) {
        bounds = ancestor_bounds;
      } else {
        bounds.set_width(std::max(0.0f, ancestor_bounds.right() - bounds.x()));
        bounds.set_height(
            std::max(0.0f, ancestor_bounds.bottom() - bounds.y()));
      }
      if (offscreen != nullptr)
        *offscreen |= true;
    }
  }

  return bounds;
}

gfx::RectF AXTree::RelativeToTreeBounds(const AXNode* node,
                                        gfx::RectF bounds,
                                        bool* offscreen,
                                        bool clip_bounds,
                                        bool skip_container_offset) const {
  bool allow_recursion = true;
  return RelativeToTreeBoundsInternal(node, bounds, offscreen, clip_bounds,
                                      skip_container_offset, allow_recursion);
}

gfx::RectF AXTree::GetTreeBounds(const AXNode* node,
                                 bool* offscreen,
                                 bool clip_bounds) const {
  return RelativeToTreeBounds(node, gfx::RectF(), offscreen, clip_bounds);
}

std::set<AXNodeID> AXTree::GetReverseRelations(ax::mojom::IntAttribute attr,
                                               AXNodeID dst_id) const {
  CHECK(IsNodeIdIntAttribute(attr), base::NotFatalUntil::M163);

  // Conceptually, this is the "const" version of:
  //   return int_reverse_relations_[attr][dst_id];
  const auto& attr_relations = int_reverse_relations_.find(attr);
  if (attr_relations != int_reverse_relations_.end()) {
    const auto& result = attr_relations->second.find(dst_id);
    if (result != attr_relations->second.end())
      return result->second;
  }
  return std::set<AXNodeID>();
}

std::set<AXNodeID> AXTree::GetReverseRelations(ax::mojom::IntListAttribute attr,
                                               AXNodeID dst_id) const {
  CHECK(IsNodeIdIntListAttribute(attr), base::NotFatalUntil::M163);

  // Conceptually, this is the "const" version of:
  //   return intlist_reverse_relations_[attr][dst_id];
  const auto& attr_relations = intlist_reverse_relations_.find(attr);
  if (attr_relations != intlist_reverse_relations_.end()) {
    const auto& result = attr_relations->second.find(dst_id);
    if (result != attr_relations->second.end())
      return result->second;
  }
  return std::set<AXNodeID>();
}

std::set<AXNodeID> AXTree::GetNodeIdsForChildTreeId(
    AXTreeID child_tree_id) const {
  // Conceptually, this is the "const" version of:
  //   return child_tree_id_reverse_map_[child_tree_id];
  const auto& result = child_tree_id_reverse_map_.find(child_tree_id);
  if (result != child_tree_id_reverse_map_.end())
    return result->second;
  return std::set<AXNodeID>();
}

const std::set<AXTreeID> AXTree::GetAllChildTreeIds() const {
  std::set<AXTreeID> result;
  for (const auto& [child_tree_id, _] : child_tree_id_reverse_map_) {
    result.insert(child_tree_id);
  }
  return result;
}

bool AXTree::Unserialize(const AXTreeUpdate& update) {
  return UnserializeImpl(update, /*mutable_update=*/nullptr);
}

bool AXTree::Unserialize(AXTreeUpdate&& update) {
  return UnserializeImpl(update, &update);
}

bool AXTree::UnserializeImpl(const AXTreeUpdate& update,
                             AXTreeUpdate* mutable_update) {
  CHECK(!mutable_update || mutable_update == &update);
#if AX_FAIL_FAST_BUILD() && !defined(FUZZING_BUILD_MODE_UNSAFE_FOR_PRODUCTION)
  for (const auto& new_data : update.nodes)
    CHECK(new_data.id != kInvalidAXNodeID)
        << "AXTreeUpdate contains invalid node: " << update.ToString();
  if (update.tree_data.tree_id != AXTreeIDUnknown() &&
      data_.tree_id != AXTreeIDUnknown()) {
    CHECK_EQ(update.tree_data.tree_id, data_.tree_id)
        << "Tree id mismatch between tree update and this tree.";
  }
#endif  // AX_FAIL_FAST_BUILD()

#if DCHECK_IS_ON()
  ++unserialize_count_;
  DCHECK(!is_destroyed_) << "Attempt to unserialize on a destroyed tree: #"
                         << unserialize_count_ << " on "
                         << update.ToString(true).substr(0, 1000);
#endif

  AXEvent event_data;
  event_data.event_from = update.event_from;
  event_data.event_from_action = update.event_from_action;
  event_data.event_intents = update.event_intents;
  base::AutoReset<raw_ptr<const AXEvent>> reset_event_data(&event_data_,
                                                           &event_data);

  AXTreeUpdateState update_state(*this, update);
  const AXNodeID old_root_id = root_ ? root_->id() : kInvalidAXNodeID;
  if (old_root_id == kInvalidAXNodeID && update.root_id == kInvalidAXNodeID &&
      (!update.has_tree_data || !update.nodes.empty())) {
    // This tree has not yet been initialized (no root). If the update does not
    // have a root id, it must be trying to apply a tree data update. For
    // example, RenderFrameHostImpl::UpdateAXTreeData. With invalid root ids on
    // the update and in this tree, we never would expect the update to contain
    // node data.
#if defined(FUZZING_BUILD_MODE_UNSAFE_FOR_PRODUCTION)
    return false;
#elif DCHECK_IS_ON()
    DCHECK(false)
        << "Tree must have already a valid root or update must have a "
           "valid root: update #"
        << unserialize_count_ << " with update:\n"
        << update.ToString(true).substr(0, 1000);
#else
    RecordError(update_state, "Tree or update must have a valid root.",
                /* is_fatal = */ false);
    DUMP_WILL_BE_NOTREACHED();
    return false;
#endif
  }
  // Accumulates the work that will be required to update the AXTree.
  // This allows us to notify observers of structure changes when the
  // tree is still in a stable and unchanged state.
  if (!ComputePendingChanges(update, &update_state))
    return false;

  // Log unserialize perf after early returns.
  SCOPED_UMA_HISTOGRAM_TIMER_MICROS(
      "Accessibility.Performance.Tree.Unserialize2");

  // Notify observers of subtrees and nodes that are about to be destroyed or
  // reparented, this must be done before applying any updates to the tree.
  for (const auto& [node_id, data] : update_state.node_id_to_pending_data) {
    if (data.DoesNodeExpectSubtreeOrNodeWillBeDestroyed()) {
      if (AXNode* node = GetFromId(node_id)) {
        if (data.DoesNodeExpectSubtreeWillBeDestroyed()) {
          NotifySubtreeWillBeReparentedOrDeleted(node, &update_state);
        }
        if (data.DoesNodeExpectNodeWillBeDestroyed()) {
          NotifyNodeWillBeReparentedOrDeleted(*node, update_state);
        }
      }
    }
  }

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_WIN)
  if (update_state.should_clear_extra_announcement_nodes &&
      extra_announcement_nodes_) {
    // Notify observers and record both generated IDs for deletion before
    // OnAtomicUpdateStarting so platform wrappers are erased before reset.
    AXNode& assertive_node = extra_announcement_nodes_->AssertiveNode();
    AXNode& polite_node = extra_announcement_nodes_->PoliteNode();
    observers_.Notify(&AXTreeObserver::OnNodeWillBeDeleted, this,
                      &assertive_node);
    observers_.Notify(&AXTreeObserver::OnNodeWillBeDeleted, this, &polite_node);
    update_state.deleting_node_ids.insert(assertive_node.id());
    update_state.deleting_node_ids.insert(polite_node.id());
  }
#endif  // BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_WIN)

  // Notify observers of nodes that are about to change their ignored state or
  // their data. This must be done before applying any updates to the tree. This
  // is iterating in reverse order so that we only notify once per node id, and
  // so that we only notify the initial node data against the final node data,
  // unless the node is a new root.
  size_t existing_nodes_to_update = 0;
  for (const auto& new_data : update_state.pending_tree_update->nodes) {
    const bool is_new_root =
        update_state.root_will_be_created && new_data.id == update.root_id;
    if (is_new_root) {
      continue;
    }

    AXNode* node = GetFromId(new_data.id);
    if (node) {
      ++existing_nodes_to_update;
    }

    // For performance, skip text deletion/insertion events on ignored nodes.
    if (node && !new_data.IsIgnored() && !node->data().IsIgnored() &&
        update_state.MarkAttributesWillChangeNotified(new_data.id)) {
      if (new_data.HasIntListAttribute(
              ax::mojom::IntListAttribute::kTextOperationStartOffsets)) {
        CHECK(new_data.HasIntListAttribute(
                  ax::mojom::IntListAttribute::kTextOperationStartOffsets),
              base::NotFatalUntil::M163);
        CHECK(new_data.HasIntListAttribute(
                  ax::mojom::IntListAttribute::kTextOperationEndOffsets),
              base::NotFatalUntil::M163);
        CHECK(new_data.HasIntListAttribute(
                  ax::mojom::IntListAttribute::kTextOperationStartAnchorIds),
              base::NotFatalUntil::M163);
        CHECK(new_data.HasIntListAttribute(
                  ax::mojom::IntListAttribute::kTextOperationEndAnchorIds),
              base::NotFatalUntil::M163);
        CHECK(new_data.HasIntListAttribute(
                  ax::mojom::IntListAttribute::kTextOperations),
              base::NotFatalUntil::M163);
        observers_.Notify(&AXTreeObserver::OnTextDeletionOrInsertion, *node,
                          new_data);
      }
      NotifyNodeAttributesWillChange(
          node, update_state,
          update_state.old_tree_data ? &update_state.old_tree_data.value()
                                     : nullptr,
          node->data(),
          update_state.new_tree_data ? &update_state.new_tree_data.value()
                                     : nullptr,
          new_data);
    }
  }

  // Notify observers of nodes about to change their ignored state.
  for (AXNodeID id : update_state.ignored_state_changed_ids) {
    AXNode* node = GetFromId(id);
    if (node) {
      bool will_be_ignored = !node->IsIgnored();
      // Don't fire ignored state change when the parent is also changing to
      // the same ignored state.
      bool is_root_of_ignored_change =
          !node->parent() ||
          !update_state.ignored_state_changed_ids.contains(
              node->parent()->id()) ||
          node->IsIgnored() != node->parent()->IsIgnored();
      observers_.Notify(&AXTreeObserver::OnIgnoredWillChange, this, node,
                        will_be_ignored, is_root_of_ignored_change);
    }
  }

  observers_.Notify(&AXTreeObserver::OnAtomicUpdateStarting, this,
                    update_state.deleting_node_ids,
                    update_state.reparenting_node_ids);

  // Old-state observers can still populate the cache up to this point.
  if (blink_word_boundary_source_ &&
      update_state.RequiresTreeWideWordCacheInvalidation()) {
    MarkAllWordBoundaryCachesDirty();
  }

  // Now that we have finished sending events for changes that will  happen,
  // set update state to true. |tree_update_in_progress_| gets set back to
  // false whenever this function exits.
  std::vector<AXTreeObserver::Change> changes;
  {
    ScopedTreeUpdateInProgressStateSetter tree_update_in_progress(*this);

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_WIN)
    // Reset extra announcement nodes before node_id_to_clear or UpdateNode can
    // free the previous root, keeping their parent pointers valid throughout.
    if (update_state.should_clear_extra_announcement_nodes &&
        extra_announcement_nodes_) {
      extra_announcement_nodes_.reset();
    }
#endif  // BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_WIN)

    // Update the tree data. Do not call `UpdateDataForTesting` since this
    // method should be used only for testing, but importantly, we want to defer
    // the `OnTreeDataChanged` event until after the tree has finished updating.
    if (update_state.new_tree_data)
      data_ = update.tree_data;

    // Pre-reserve inline `AXNodeData` slots before `node_id_to_clear` (which
    // may save old data for reparented nodes via `DestroyNodeAndSubtree()`) and
    // `UpdateNode()` run. Cap by unique pending node count to avoid
    // over-reserving on merged updates with duplicate node IDs.
    const size_t old_data_reserve_count = std::min(
        existing_nodes_to_update, update_state.node_id_to_pending_data.size());
    if (old_data_reserve_count > 0) {
      update_state.old_node_id_to_data.reserve(old_data_reserve_count);
    }

    // Handle |node_id_to_clear| before applying ordinary node updates.
    // We distinguish between updating the root, e.g. changing its children or
    // some of its attributes, or replacing the root completely. If the root is
    // being updated, update.node_id_to_clear should hold the current root's ID.
    // Otherwise if the root is being replaced, update.root_id should hold the
    // ID of the new root.
    bool root_updated = false;
    if (update.node_id_to_clear != kInvalidAXNodeID) {
      AXNodeID node_id_to_clear = GetNodeIdToClear(update);
      if (AXNode* cleared_node = GetFromId(node_id_to_clear)) {
        CHECK(root_, base::NotFatalUntil::M163);
        if (cleared_node == root_) {
          // Only destroy the root if the root was replaced and not if it's
          // simply updated. To figure out if the root was simply updated, we
          // compare the ID of the new root with the existing root ID.
          if (update.root_id != old_root_id) {
            // Clear root_ before calling DestroySubtree so that root_ doesn't
            // ever point to an invalid node.
            AXNode* old_root = root_;
            root_ = nullptr;
            DestroySubtree(old_root, &update_state);
          } else {
            // If the root has simply been updated, we treat it like an update
            // to any other node.
            root_updated = true;
          }
        }

        // If the tree doesn't exists any more because the root has just been
        // replaced, there is nothing more to clear.
        if (root_) {
          for (AXNode* child : cleared_node->children()) {
            DestroySubtree(child, &update_state);
          }
          std::vector<raw_ptr<AXNode, DanglingUntriaged>> children;
          cleared_node->SwapChildren(&children);
          update_state.pending_node_ids.insert(cleared_node->id());
        }
      }
    }

    CHECK_EQ(update.root_id != kInvalidAXNodeID && !GetFromId(update.root_id),
             update_state.root_will_be_created, base::NotFatalUntil::M163);

    // Update all of the nodes in the update.
    const size_t update_nodes_count =
        update_state.pending_tree_update->nodes.size();
    update_state.node_data_changed_ids.reserve(update_nodes_count);
    update_state.updated_node_ids.reserve(update_nodes_count);
    for (size_t i = 0; i < update_nodes_count; ++i) {
      const AXNodeData& updated_node_data =
          update_state.pending_tree_update->nodes[i];
      AXNodeData* mutable_node_data =
          mutable_update ? &mutable_update->nodes[i] : nullptr;
      update_state.updated_node_ids.push_back(updated_node_data.id);
      const bool is_new_root = update_state.root_will_be_created &&
                               updated_node_data.id == update.root_id;
      if (!UpdateNode(updated_node_data, mutable_node_data, is_new_root,
                      &update_state)) {
        return false;
      }
    }

    if (!root_) {
      ACCESSIBILITY_TREE_UNSERIALIZE_ERROR_HISTOGRAM(
          AXTreeUnserializeError::kNoRoot);
      RecordError(update_state, "Tree has no root.", false);
      return false;
    }

    if (!ValidatePendingChangesComplete(update_state))
      return false;

    changes.reserve(update_nodes_count);

    // Look for changes to nodes that are a descendant of a table,
    // and invalidate their table info if so.  We have to walk up the
    // ancestry of every node that was updated potentially, so keep track of
    // ids that were checked to eliminate duplicate work.
    if (!table_info_map_.empty()) {
      absl::flat_hash_set<AXNodeID> table_ids_checked;
      table_ids_checked.reserve(update_nodes_count);
      for (AXNodeID node_id : update_state.updated_node_ids) {
        AXNode* node = GetFromId(node_id);
        while (node) {
          if (!table_ids_checked.insert(node->id()).second) {
            break;
          }
          // Remove any table infos.
          if (AXTableInfo* info =
                  base::FindPtrOrNull(table_info_map_, node->id())) {
            info->Invalidate();
#if defined(AX_EXTRA_MAC_NODES)
            // It will emit children changed notification on mac to make sure
            // that extra mac accessibles are recreated.
            changes.emplace_back(node, AXTreeObserver::NODE_CHANGED);
#endif
          }
          node = node->parent();
        }
      }
    }

    // Clears |node_set_size_pos_in_set_info_map_|
    node_set_size_pos_in_set_info_map_.clear();

    // A set to track which nodes have already been added to |changes|, so that
    // nodes aren't added twice.
    absl::flat_hash_set<AXNodeID> visited_observer_changes;
    visited_observer_changes.reserve(update_nodes_count);

    for (AXNodeID updated_node_id : update_state.updated_node_ids) {
      AXNode* node = GetFromId(updated_node_id);
      if (!node || !visited_observer_changes.emplace(updated_node_id).second) {
        continue;
      }

      bool is_new_node = update_state.IsCreatedNode(node);
      bool is_reparented_node = update_state.IsReparentedNode(node);

      AXTreeObserver::ChangeType change = AXTreeObserver::NODE_CHANGED;
      if (is_new_node) {
        if (is_reparented_node) {
          // A reparented subtree is any new node whose parent either doesn't
          // exist, or whose parent is not new.
          // Note that we also need to check for the special case when we update
          // the root without replacing it.
          bool is_subtree = !node->parent() ||
                            !update_state.IsCreatedNode(node->parent()) ||
                            (node->parent() == root_ && root_updated);
          change = is_subtree ? AXTreeObserver::SUBTREE_REPARENTED
                              : AXTreeObserver::NODE_REPARENTED;
        } else {
          // A new subtree is any new node whose parent is either not new, or
          // whose parent happens to be new only because it has been reparented.
          // Note that we also need to check for the special case when we update
          // the root without replacing it.
          bool is_subtree =
              !node->parent() || !update_state.IsCreatedNode(node->parent()) ||
              update_state.IsReparentedNode(node->parent()->id()) ||
              (node->parent() == root_ && root_updated);
          change = is_subtree ? AXTreeObserver::SUBTREE_CREATED
                              : AXTreeObserver::NODE_CREATED;
        }
      }
      changes.emplace_back(node, change);
    }

    // Clear cached information in `AXComputedNodeData` for every node that has
    // been changed in any way, including because of changes to one of its
    // descendants.
    if (!update_state.node_data_changed_ids.empty()) {
      absl::flat_hash_set<AXNodeID> cleared_computed_node_data_ids;
      cleared_computed_node_data_ids.reserve(
          update_state.node_data_changed_ids.size());
      for (AXNodeID node_id : update_state.node_data_changed_ids) {
        for (AXNode* node = GetFromId(node_id); node; node = node->parent()) {
          if (!cleared_computed_node_data_ids.insert(node->id()).second) {
            break;
          }
          node->ClearComputedNodeData();
        }
      }
    }

    // Update the unignored cached values as necessary, ensuring that we only
    // update once for each unignored node.
    // If the node is ignored, we must update from an unignored ancestor.
    // TODO(alexs) Look into removing this loop and adding unignored ancestors
    // at the same place we add ids to updated_unignored_cached_values_ids.
    if (!update_state.invalidate_unignored_cached_values_ids.empty()) {
      absl::flat_hash_set<AXNodeID> updated_unignored_cached_values_ids;
      updated_unignored_cached_values_ids.reserve(
          update_state.invalidate_unignored_cached_values_ids.size());
      for (AXNodeID node_id :
           update_state.invalidate_unignored_cached_values_ids) {
        AXNode* unignored_ancestor = GetUnignoredAncestorFromId(node_id);
        if (unignored_ancestor &&
            updated_unignored_cached_values_ids.insert(unignored_ancestor->id())
                .second) {
          unignored_ancestor->UpdateUnignoredCachedValues();
          // If the node was ignored, then it's unignored ancestor need to be
          // considered part of the changed node list, allowing properties such
          // as hypertext to be recomputed.
          if (unignored_ancestor->id() != node_id &&
              visited_observer_changes.emplace(unignored_ancestor->id())
                  .second) {
            changes.emplace_back(unignored_ancestor,
                                 AXTreeObserver::NODE_CHANGED);
          }
        }
      }
    }
  }  // tree_update_in_progress.

  if (!update_state.node_data_changed_ids.empty()) {
    ClearComputedNodeDataCrossingTreeBoundary(
        root_->GetParentCrossingTreeBoundary());
  }

  if (update_state.old_tree_data) {
    DCHECK(update.has_tree_data)
        << "If `UpdateState::old_tree_data` exists, then there must be a "
           "request to update the tree data.";

    // Now that the tree is stable and its nodes have been updated, notify if
    // the tree data changed. We must do this after updating nodes in case the
    // root has been replaced, so observers have the most up-to-date
    // information.
    observers_.Notify(&AXTreeObserver::OnTreeDataChanged, this,
                      *update_state.old_tree_data, data_);
  }

  // Now that the unignored cached values are up to date, notify observers of
  // new nodes in the tree. This is done before notifications of deleted nodes,
  // because deleting nodes can cause events to be fired, which will need to
  // access the root, and therefore the BrowserAccessibilityManager needs to be
  // aware of any newly created root as soon as possible.
  for (AXNodeID node_id : update_state.new_node_ids) {
    AXNode* node = GetFromId(node_id);
    if (node) {
      NotifyNodeHasBeenReparentedOrCreated(node, &update_state);
    }
  }

  // Now that the unignored cached values are up to date, notify observers of
  // the nodes that were deleted from the tree but not reparented.
  for (AXNodeID node_id : update_state.deleting_node_ids) {
    NotifyNodeHasBeenDeleted(node_id);
  }

  // Now that the unignored cached values are up to date, notify observers of
  // node changes.
  for (AXNodeID changed_id : update_state.node_data_changed_ids) {
    AXNode* node = GetFromId(changed_id);
    CHECK(node, base::NotFatalUntil::M163);

    // If the node exists and is in the old data map, then the node data
    // may have changed unless this is a new root.
    const bool is_new_root =
        update_state.root_will_be_created && changed_id == update.root_id;
    if (!is_new_root) {
      auto it = update_state.old_node_id_to_data.find(changed_id);
      if (it != update_state.old_node_id_to_data.end()) {
        NotifyNodeAttributesHaveBeenChanged(
            node, update_state,
            update_state.old_tree_data ? &update_state.old_tree_data.value()
                                       : nullptr,
            it->second,
            update_state.new_tree_data ? &update_state.new_tree_data.value()
                                       : nullptr,
            node->data());
      }
    }

    // |OnNodeChanged| should be fired for all nodes that have been updated.
    observers_.Notify(&AXTreeObserver::OnNodeChanged, this, node);
  }

  observers_.Notify(&AXTreeObserver::OnAtomicUpdateFinished, this,
                    root_->id() != old_root_id, changes);

#if AX_FAIL_FAST_BUILD()
  CheckTreeConsistency(update);
#endif

  return true;
}

#if AX_FAIL_FAST_BUILD()
void AXTree::CheckTreeConsistency(const AXTreeUpdate& update) {
  // Return early if no expected node count was supplied.
  if (!update.tree_checks || !update.tree_checks->node_count) {
    return;
  }

  // Return early if the expected node count matches the node ids mapped.
  if (update.tree_checks->node_count == id_map_.size()) {
    return;
  }

  CHECK(root_);
  std::ostringstream msg;
  msg << "After a tree update, there is a tree inconsistency.\n"
      << "\n* Number of ids mapped: " << id_map_.size()
      << "\n* Serializer's node count: " << update.tree_checks->node_count
      << "\n* Slow nodes count: " << root_->GetSubtreeCount()
      << "\n* AXTreeUpdate: " << TreeToString(root_, 0, /*verbose*/ false);

  NOTREACHED() << msg.str();
}
#endif  // AX_FAIL_FAST_BUILD()

AXTableInfo* AXTree::GetTableInfo(const AXNode* const_table_node) const {
  CHECK(!GetTreeUpdateInProgressState(), base::NotFatalUntil::M163);

  CHECK(const_table_node, base::NotFatalUntil::M163);
  if (!const_table_node->IsTable() ||
      const_table_node->IsInvisibleOrIgnored()) {
    return nullptr;
  }

  // Note: the const_casts are here because we want this function to be able
  // to be called from a const virtual function on AXNode. AXTableInfo is
  // computed on demand and cached, but that's an implementation detail
  // we want to hide from users of this API.
  AXNode* table_node = const_cast<AXNode*>(const_table_node);
  AXTree* tree = const_cast<AXTree*>(this);

  auto [cached, inserted] =
      table_info_map_.try_emplace(table_node->id(), nullptr);
  if (!inserted) {
    // Get existing table info, and update if invalid because the
    // tree has changed since the last time we accessed it.
    AXTableInfo* table_info = cached->second.get();
    if (!table_info->valid()) {
      if (!table_info->Update()) {
        // If Update() returned false, this is no longer a valid table.
        // Remove it from the map.
        table_info_map_.erase(cached);
        return nullptr;
      }
    }
    return table_info;
  }

  AXTableInfo* table_info = AXTableInfo::Create(tree, table_node);
  CHECK(table_info, base::NotFatalUntil::M163);
  cached->second.reset(table_info);

  return table_info;
}

std::string AXTree::ToString(bool verbose) const {
  return "AXTree" + data_.ToString() + "\n" + TreeToString(root_, 0, verbose);
}

AXNode* AXTree::CreateNode(AXNode* parent,
                           AXNodeID id,
                           size_t index_in_parent,
                           AXTreeUpdateState* update_state) {
  CHECK(GetTreeUpdateInProgressState(), base::NotFatalUntil::M163);
  // |update_state| must already contain information about all of the expected
  // changes and invalidations to apply. If any of these are missing, observers
  // may not be notified of changes.
  SANITIZER_CHECK(id != kInvalidAXNodeID);
  CHECK(!GetFromId(id), base::NotFatalUntil::M163);
  // TODO(crbug.com/586428406): CHECK-exclusion: Convert to a CHECK once we are
  // confident it won't be triggered.
  DCHECK_GT(update_state->GetPendingCreateNodeCount(id), 0);
  DCHECK(update_state->InvalidatesUnignoredCachedValues(id));
  DCHECK(!parent ||
         update_state->InvalidatesUnignoredCachedValues(parent->id()));
  update_state->DecrementPendingCreateNodeCount(id);
  update_state->new_node_ids.insert(id);
  // If this node is the root, use the given index_in_parent as the unignored
  // index in parent to provide consistency with index_in_parent.
  auto node = std::make_unique<AXNode>(this, parent, id, index_in_parent,
                                       parent ? 0 : index_in_parent);
  auto* node_raw = node.get();
  [[maybe_unused]] bool inserted =
      id_map_.try_emplace(id, std::move(node)).second;
  // There should not have been a node already in the map with the same id.
  CHECK(inserted);
  return node_raw;
}

bool AXTree::ComputePendingChanges(const AXTreeUpdate& update,
                                   AXTreeUpdateState* update_state) {
  DCHECK_EQ(AXTreePendingStructureStatus::kNotStarted,
            update_state->pending_update_status)
      << "Pending changes have already started being computed.";
  update_state->pending_update_status =
      AXTreePendingStructureStatus::kComputing;

  // The ID of the current root is temporarily stored in `update_state`, but
  // reset after all pending updates have been computed in order to avoid stale
  // data hanging around.
  base::AutoReset<std::optional<AXNodeID>> pending_root_id_resetter(
      &update_state->pending_root_id,
      root_ ? std::make_optional<AXNodeID>(root_->id()) : std::nullopt);

  if (update.has_tree_data && data_ != update.tree_data) {
    update_state->old_tree_data = data_;
    update_state->new_tree_data = update.tree_data;
  }

  // We distinguish between updating the root, e.g. changing its children or
  // some of its attributes, or replacing the root completely. If the root is
  // being updated, update.node_id_to_clear should hold the current root's ID.
  // Otherwise if the root is being replaced, update.root_id should hold the ID
  // of the new root.
  if (update.node_id_to_clear != kInvalidAXNodeID) {
    AXNodeID node_id_to_clear = GetNodeIdToClear(update);
    if (AXNode* cleared_node = GetFromId(node_id_to_clear)) {
      CHECK(root_, base::NotFatalUntil::M163);
      if (cleared_node == root_ &&
          update.root_id != update_state->pending_root_id) {
        // Only destroy the root if the root was replaced and not if it's simply
        // updated. To figure out if the root was simply updated, we compare
        // the ID of the new root with the existing root ID.
        MarkSubtreeForDestruction(*update_state->pending_root_id, update_state);
      }

      // If the tree has been marked for destruction because the root will be
      // replaced, there is nothing more to clear.
      if (update_state->ShouldPendingNodeExistInTree(root_->id())) {
        update_state->invalidate_unignored_cached_values_ids.insert(
            cleared_node->id());
        update_state->ClearLastKnownPendingNodeData(cleared_node->id());
        for (AXNode* child : cleared_node->children()) {
          MarkSubtreeForDestruction(child->id(), update_state);
        }
      }
    }
  }

  if (update.root_id != kInvalidAXNodeID) {
    update_state->root_will_be_created =
        !GetFromId(update.root_id) ||
        !update_state->ShouldPendingNodeExistInTree(update.root_id);
  }

  // Populate |update_state| with all of the changes that will be performed
  // on the tree during the update.
  int number_of_inline_textboxes = 0;
#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_WIN)
  bool root_in_update = false;
#endif  // BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_WIN)
  for (const AXNodeData& new_data : update_state->pending_tree_update->nodes) {
    if (new_data.id == kInvalidAXNodeID) {
      RecordError(*update_state, "Node ID is invalid.");
      return false;
    }
#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_WIN)
    if (root_ && new_data.id == root_->id()) {
      root_in_update = true;
    }
#endif  // BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_WIN)
    bool is_new_root =
        update_state->root_will_be_created && new_data.id == update.root_id;
    if (!ComputePendingChangesToNode(new_data, is_new_root, update_state)) {
      update_state->pending_update_status =
          AXTreePendingStructureStatus::kFailed;
      return false;
    }
    if (new_data.role == ax::mojom::Role::kInlineTextBox) {
      number_of_inline_textboxes++;
    }
  }

  if (!update_state->pending_root_id) {
    ACCESSIBILITY_TREE_UNSERIALIZE_ERROR_HISTOGRAM(
        AXTreeUnserializeError::kNoRoot);
    RecordError(*update_state, "Tree has no root.", false);
    update_state->pending_update_status = AXTreePendingStructureStatus::kFailed;
    return false;
  }

  if (update_state->root_will_be_created &&
      *update_state->pending_root_id != update.root_id) {
    ACCESSIBILITY_TREE_UNSERIALIZE_ERROR_HISTOGRAM(
        AXTreeUnserializeError::kNoRoot);
    RecordError(*update_state, "Update did not include new root.", false);
    update_state->pending_update_status = AXTreePendingStructureStatus::kFailed;
    return false;
  }

  // Track the number of inline text boxes for each AXTreeUpdate.
  base::UmaHistogramBoolean("Accessibility.InlineTextBoxes.PresentInUpdate",
                            number_of_inline_textboxes > 0);

  if (number_of_inline_textboxes > 0) {
    base::UmaHistogramCounts1000("Accessibility.InlineTextBoxes.Count",
                                 number_of_inline_textboxes);
  }

  update_state->pending_update_status = AXTreePendingStructureStatus::kComplete;

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_WIN)
  // Compute after pending_update_status is kComplete because
  // GetPendingDestroyNodeCount() checks that pending structure analysis ended.
  // Latch unconditionally so extra announcement nodes created during
  // pre-mutation observer callbacks are still cleared before the old root is
  // freed.
  if (!root_ || update_state->root_will_be_created || root_in_update ||
      update_state->GetPendingDestroyNodeCount(root_->id()) > 0) {
    update_state->should_clear_extra_announcement_nodes = true;
  }
#endif  // BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_WIN)

  return true;
}

AXNodeID AXTree::GetNodeIdToClear(const AXTreeUpdate& update) const {
  // If the incoming tree was initialized with a root with an ID !=
  // `kInitialEmptyDocumentRootNodeID`, the update won't match the tree created
  // by `BrowserAccessibilityManager::GetEmptyDocument`. In this case, the
  // update won't be able to set the right `node_id_to_clear`. If
  // `node_id_to_clear` was set and the update's `root_id` doesn't match the
  // old root ID, we assume that the update meant to replace the root.
  AXNodeID node_id_to_clear = update.node_id_to_clear;
  if (update.root_id == node_id_to_clear && root_ &&
      update.root_id != root_->id() && !GetFromId(node_id_to_clear)) {
    node_id_to_clear = root_->id();
  }
  return node_id_to_clear;
}

bool AXTree::ComputePendingChangesToNode(const AXNodeData& new_data,
                                         bool is_new_root,
                                         AXTreeUpdateState* update_state) {
  // Compare every child's index in parent in the update with the existing
  // index in parent.  If the order has changed, invalidate the cached
  // unignored index in parent.
  size_t j = 0;
  for (auto child_id : new_data.child_ids) {
    if (child_id == kInvalidAXNodeID) {
      RecordError(*update_state, "Child ID is invalid.");
      return false;
    }
    if (const AXNode* node = GetFromId(child_id);
        node && node->GetIndexInParent() != j) {
      update_state->InvalidateParentNodeUnignoredCacheValues(node->id());
    }
    ++j;
  }

  // If the node does not exist in the tree throw an error unless this
  // is the new root and it can be created.
  if (!update_state->ShouldPendingNodeExistInTree(new_data.id)) {
    if (!is_new_root) {
      ACCESSIBILITY_TREE_UNSERIALIZE_ERROR_HISTOGRAM(
          AXTreeUnserializeError::kNotInTree);
      RecordError(
          *update_state,
          base::StrCat({base::NumberToString(new_data.id),
                        " will not be in the tree and is not the new root"}));
      return false;
    }

    // Creation is implicit for new root nodes.
    update_state->IncrementPendingCreateNodeCount(new_data.id, std::nullopt);
    if (update_state->pending_root_id) {
      MarkSubtreeForDestruction(*update_state->pending_root_id, update_state);
    }
    update_state->pending_root_id = new_data.id;
  }

  // Check for duplicate child IDs and validate that a newly created root is not
  // listed as a child. Fast-path the common 0- and 1-child cases to avoid
  // sorting or touching scratch buffers; otherwise reuse
  // `scratch_new_child_ids`.
  std::vector<AXNodeID>& new_child_ids_sorted =
      update_state->scratch_new_child_ids;
  const bool has_multiple_new_children = new_data.child_ids.size() > 1;
  if (has_multiple_new_children) {
    new_child_ids_sorted.assign(new_data.child_ids.begin(),
                                new_data.child_ids.end());
    std::sort(new_child_ids_sorted.begin(), new_child_ids_sorted.end());
    auto unique_end =
        std::unique(new_child_ids_sorted.begin(), new_child_ids_sorted.end());
    if (unique_end != new_child_ids_sorted.end()) {
      const size_t duplicate_count = static_cast<size_t>(
          std::distance(unique_end, new_child_ids_sorted.end()));
      ACCESSIBILITY_TREE_UNSERIALIZE_ERROR_HISTOGRAM(
          AXTreeUnserializeError::kDuplicateChild);
      RecordError(*update_state,
                  base::StrCat({"Node ", base::NumberToString(new_data.id),
                                " has ", base::NumberToString(duplicate_count),
                                " duplicate child ids"}));
      return false;
    }
  }

  // A newly created root node cannot have a parent, so it must not appear in
  // any node's `child_ids`.
  if (update_state->root_will_be_created && !new_data.child_ids.empty()) {
    const AXNodeID pending_root_id = update_state->pending_tree_update->root_id;
    const bool contains_new_root =
        has_multiple_new_children
            ? std::binary_search(new_child_ids_sorted.begin(),
                                 new_child_ids_sorted.end(), pending_root_id)
            : (new_data.child_ids[0] == pending_root_id);
    if (contains_new_root) {
      ACCESSIBILITY_TREE_UNSERIALIZE_ERROR_HISTOGRAM(
          AXTreeUnserializeError::kCreationPendingForChild);
      RecordError(*update_state,
                  base::StrCat({"Node ", base::NumberToString(pending_root_id),
                                " is the new root and cannot be a child"}));
      return false;
    }
  }

  // Get the existing node in the tree.
  AXNode* node = GetFromId(new_data.id);

  // Determine whether `node` was cleared via node_id_to_clear.
  bool cleared_via_node_id_to_clear = false;

  // If the node has no last known data yet then its node data has either been
  // cleared when handling |node_id_to_clear|, or it's a new node.
  // In either case, all children must be created.
  if (update_state->NeedsLastKnownData(new_data.id)) {
    // The node should be either created or re-created (cleared via
    // node_id_to_clear).

    update_state->invalidate_unignored_cached_values_ids.insert(new_data.id);

    // If this node has been cleared via `node_id_to_clear` or is a new node,
    // the last-known parent's unignored cache needs to be updated.
    update_state->InvalidateParentNodeUnignoredCacheValues(new_data.id);

    if (node) {
      // If this node has been cleared via `node_id_to_clear`, `node` should
      // exist already in the tree.
      cleared_via_node_id_to_clear = true;
    }

    const std::vector<AXNodeID>& children_to_create =
        has_multiple_new_children ? new_child_ids_sorted : new_data.child_ids;
    for (AXNodeID child_id : children_to_create) {
      // If a |child_id| is already pending for creation, then it must be a
      // duplicate entry in the tree.
      update_state->invalidate_unignored_cached_values_ids.insert(child_id);
      if (!update_state->IncrementPendingCreateNodeCount(child_id,
                                                         new_data.id)) {
        ACCESSIBILITY_TREE_UNSERIALIZE_ERROR_HISTOGRAM(
            AXTreeUnserializeError::kCreationPendingForChild);
        RecordError(
            *update_state,
            base::StrCat(
                {"Node ", base::NumberToString(child_id),
                 " is already pending for creation, cannot be a new child"}));
        return false;
      }
    }

    update_state->SetLastKnownPendingNodeData(&new_data);

    if (!cleared_via_node_id_to_clear) {
      // This means the node is a newly created one. No need to continue below
      // which diffs old and new data.
      return true;
    }
  }

  // Grab the previous data to compare with the new incoming `new_data`. This
  // codepath does allow for the data to be the same, which would result in a
  // no-op below.
  const AXNodeData& old_data =
      cleared_via_node_id_to_clear
          ?
          // The old data is contained in a pre-existing tree node.
          node->data()
          :
          // The data was saved in a PendingStructureChanges.
          update_state->GetLastKnownPendingNodeData(new_data.id);

  // This computes changes in ignored state.
  AXTreeData* old_tree_data = update_state->old_tree_data
                                  ? &update_state->old_tree_data.value()
                                  : nullptr;
  AXTreeData* new_tree_data = update_state->new_tree_data
                                  ? &update_state->new_tree_data.value()
                                  : nullptr;
  if (ComputeNodeIsIgnoredChanged(old_tree_data, old_data, new_tree_data,
                                  new_data)) {
    update_state->ignored_state_changed_ids.insert(new_data.id);
  }

  if (cleared_via_node_id_to_clear) {
    // Node id to clear already marked descendants for destruction in
    // ComputePendingChanges.
    return true;
  }

  // Fast path: when child IDs are completely unchanged, skip sorting and
  // symmetric-difference computation.
  if (old_data.child_ids == new_data.child_ids) {
    if (update_state->HasIgnoredChanged(new_data)) {
      update_state->invalidate_unignored_cached_values_ids.insert(new_data.id);
      update_state->InvalidateParentNodeUnignoredCacheValues(new_data.id);
    }
    update_state->SetLastKnownPendingNodeData(&new_data);
    return true;
  }

  // Reuse scratch buffers for sorted old/new child IDs and their symmetric
  // difference so per-node diffing performs zero heap allocations once warmed.
  if (!has_multiple_new_children) {
    new_child_ids_sorted.assign(new_data.child_ids.begin(),
                                new_data.child_ids.end());
  }
  std::vector<AXNodeID>& old_child_ids_sorted =
      update_state->scratch_old_child_ids;
  old_child_ids_sorted.assign(old_data.child_ids.begin(),
                              old_data.child_ids.end());
  if (old_child_ids_sorted.size() > 1) {
    std::sort(old_child_ids_sorted.begin(), old_child_ids_sorted.end());
    old_child_ids_sorted.erase(
        std::unique(old_child_ids_sorted.begin(), old_child_ids_sorted.end()),
        old_child_ids_sorted.end());
  }

  std::vector<AXNodeID>& create_or_destroy_ids =
      update_state->scratch_diff_child_ids;
  create_or_destroy_ids.clear();
  std::set_symmetric_difference(
      old_child_ids_sorted.cbegin(), old_child_ids_sorted.cend(),
      new_child_ids_sorted.cbegin(), new_child_ids_sorted.cend(),
      std::back_inserter(create_or_destroy_ids));

  // If the node has changed ignored state or there are any differences in
  // its children, then its unignored cached values must be invalidated.
  if (!create_or_destroy_ids.empty() ||
      update_state->HasIgnoredChanged(new_data)) {
    update_state->invalidate_unignored_cached_values_ids.insert(new_data.id);

    // If this ignored state had changed also invalidate the parent.
    update_state->InvalidateParentNodeUnignoredCacheValues(new_data.id);
  }

  for (AXNodeID child_id : create_or_destroy_ids) {
    if (std::binary_search(new_child_ids_sorted.cbegin(),
                           new_child_ids_sorted.cend(), child_id)) {
      // This is a serious error - nodes should never be reparented without
      // first being removed from the tree. If a node exists in the tree already
      // then adding it to a new parent would mean stealing the node from its
      // old parent which hadn't been updated to reflect the change.
      if (update_state->ShouldPendingNodeExistInTree(child_id)) {
        ACCESSIBILITY_TREE_UNSERIALIZE_ERROR_HISTOGRAM(
            AXTreeUnserializeError::kReparent);
        RecordError(*update_state,
                    base::StrCat({"Node ", base::NumberToString(child_id),
                                  " is not marked for destruction, "
                                  "would be reparented to ",
                                  base::NumberToString(new_data.id)}));
        return false;
      }

      // If a |child_id| is already pending for creation, then it must be a
      // duplicate entry in the tree.
      update_state->invalidate_unignored_cached_values_ids.insert(child_id);
      if (!update_state->IncrementPendingCreateNodeCount(child_id,
                                                         new_data.id)) {
        ACCESSIBILITY_TREE_UNSERIALIZE_ERROR_HISTOGRAM(
            AXTreeUnserializeError::kCreationPendingForChild);
        RecordError(*update_state,
                    base::StrCat({"Node ", base::NumberToString(child_id),
                                  " is already pending for creation, "
                                  "cannot be a new child"}));
        return false;
      }
    } else {
      // If |child_id| does not exist in the new set, then it has
      // been removed from |node|, and the subtree must be deleted.
      MarkSubtreeForDestruction(child_id, update_state);
    }
  }

  update_state->SetLastKnownPendingNodeData(&new_data);
  return true;
}

void AXTree::InvalidateInheritedInlineTextIfNeeded(const AXNodeData& old_data,
                                                   const AXNodeData& new_data) {
  auto only_child_of_static_text = [](const AXNodeData& parent) {
    if (parent.role != ax::mojom::Role::kStaticText ||
        parent.child_ids.size() != 1) {
      return kInvalidAXNodeID;
    }
    return parent.child_ids.front();
  };
  const AXNodeID old_child = only_child_of_static_text(old_data);
  const AXNodeID new_child = only_child_of_static_text(new_data);
  if (old_child == kInvalidAXNodeID && new_child == kInvalidAXNodeID) {
    return;
  }

  constexpr auto kName = ax::mojom::StringAttribute::kName;
  if (old_child == new_child &&
      old_data.GetNameFrom() == new_data.GetNameFrom() &&
      old_data.GetStringAttribute(kName) ==
          new_data.GetStringAttribute(kName)) {
    return;
  }

  // Check the former only child if the parent changed role or added a
  // sibling. If one only child replaced another, the old one is deleted.
  AXNode* child =
      GetFromId(new_child != kInvalidAXNodeID ? new_child : old_child);
  if (child && child->GetRole() == ax::mojom::Role::kInlineTextBox &&
      !child->data().HasStringAttribute(kName)) {
    child->ClearComputedNodeData();
  }
}

bool AXTree::UpdateNode(const AXNodeData& src,
                        AXNodeData* mutable_src,
                        bool is_new_root,
                        AXTreeUpdateState* update_state) {
  CHECK(GetTreeUpdateInProgressState(), base::NotFatalUntil::M163);
  CHECK(!mutable_src || mutable_src == &src);
  // This method updates one node in the tree based on serialized data
  // received in an AXTreeUpdate. See AXTreeUpdate for pre and post
  // conditions.

  // Look up the node by id. If it's not found, then either the root
  // of the tree is being swapped, or we're out of sync with the source
  // and this is a serious error.
  AXNode* node = GetFromId(src.id);
  if (node) {
    // Check safety before replacing root; `UpdateNode` can still reach here if
    // a tree is reused after an earlier failed update left stale `child_ids`.
    if (is_new_root && (node != root_ || node->parent())) {
      ACCESSIBILITY_TREE_UNSERIALIZE_ERROR_HISTOGRAM(
          AXTreeUnserializeError::kCreationPending);
      RecordError(*update_state,
                  base::StrCat({"Node ", base::NumberToString(src.id),
                                " already exists as non-root or child node, "
                                "cannot be the new root"}));
      return false;
    }
    InvalidateInheritedInlineTextIfNeeded(node->data(), src);

    // Node is changing.
    update_state->pending_node_ids.erase(node->id());
    UpdateReverseRelations(node, src);
    if (!update_state->IsCreatedNode(node) ||
        update_state->IsReparentedNode(node)) {
      update_state->SaveOldDataForNode(node);
    }
    if (mutable_src) {
      node->SetData(std::move(*mutable_src));
      update_state->moved_nodes_from_update = true;
    } else {
      node->SetData(src);
    }
  } else {
    // Node is created.
    if (!is_new_root) {
      ACCESSIBILITY_TREE_UNSERIALIZE_ERROR_HISTOGRAM(
          AXTreeUnserializeError::kNotInTree);
      RecordError(*update_state,
                  base::StrCat({base::NumberToString(src.id),
                                " is not in the tree and not the new root"}));
      return false;
    }

    node = CreateNode(nullptr, src.id, 0, update_state);
    UpdateReverseRelations(node, src, /*is_new_node*/ true);
    if (mutable_src) {
      node->SetData(std::move(*mutable_src));
      update_state->moved_nodes_from_update = true;
    } else {
      node->SetData(src);
    }
  }

  // The browser must not trust the renderer to correctly supply the
  // kClipsChildren attribute for rootWebArea nodes. A compromised renderer
  // could omit it to supply out-of-bounds coordinates that bypass clipping,
  // allowing spoofed accessibility focus rings and synthesized taps at
  // arbitrary screen locations. Enforce the attribute unconditionally.
  if (node->data().role == ax::mojom::Role::kRootWebArea &&
      !node->data().GetBoolAttribute(
          ax::mojom::BoolAttribute::kClipsChildren)) {
    AXNodeData enforced_data = node->TakeData();
    enforced_data.AddBoolAttribute(ax::mojom::BoolAttribute::kClipsChildren,
                                   true);
    node->SetData(std::move(enforced_data));
  }

  const AXNodeData& node_data = node->data();

  // If we come across a page breaking object, mark the tree as a paginated root
  if (node_data.GetBoolAttribute(
          ax::mojom::BoolAttribute::kIsPageBreakingObject)) {
    has_pagination_support_ = true;
  }

  update_state->node_data_changed_ids.insert(node->id());

  // Fast path: if existing children already match `node_data.child_ids` in
  // exact order, skip child deletion, vector allocation, and `SwapChildren()`.
  const auto& existing_children = node->children();
  bool children_unchanged =
      existing_children.size() == node_data.child_ids.size();
  if (children_unchanged) {
    for (size_t i = 0; i < existing_children.size(); ++i) {
      if (existing_children[i]->id() != node_data.child_ids[i] ||
          existing_children[i]->index_in_parent() != i) {
        children_unchanged = false;
        break;
      }
    }
  }

  bool success = true;
  if (!children_unchanged) {
    // First, delete nodes that used to be children of this node but aren't
    // anymore.
    DeleteOldChildren(node, node_data.child_ids, update_state);

    // Now build a new children vector, reusing nodes when possible,
    // and swap it in.
    std::vector<raw_ptr<AXNode, DanglingUntriaged>> new_children;
    success = CreateNewChildVector(node, node_data.child_ids, &new_children,
                                   update_state);
    node->SwapChildren(&new_children);
  }

  // Update the root of the tree if needed.
  if (is_new_root) {
    // Make sure root_ always points to something valid or null_, even inside
    // DestroySubtree.
    AXNode* old_root = root_;
    root_ = node;
    if (old_root && old_root != node) {
      // Example of when occurs: the contents of an iframe are replaced.
      DestroySubtree(old_root, update_state);
    }
  }

  return success;
}

void AXTree::NotifySubtreeWillBeReparentedOrDeleted(
    AXNode* node,
    const AXTreeUpdateState* update_state) {
  CHECK(!GetTreeUpdateInProgressState(), base::NotFatalUntil::M163);
  if (node->id() == kInvalidAXNodeID)
    return;

  bool notify_reparented = update_state->IsReparentedNode(node);
  bool notify_removed = !notify_reparented;
  // Don't fire redundant remove notification in the case where the parent
  // will become ignored at the same time.
  if (notify_removed && node->parent() &&
      update_state->ignored_state_changed_ids.contains(node->parent()->id()) &&
      !node->parent()->IsIgnored()) {
    notify_removed = false;
  }

  for (AXTreeObserver& observer : observers_) {
    if (notify_reparented)
      observer.OnSubtreeWillBeReparented(this, node);
    if (notify_removed)
      observer.OnSubtreeWillBeDeleted(this, node);
  }
}

void AXTree::NotifyNodeWillBeReparentedOrDeleted(
    AXNode& node,
    const AXTreeUpdateState& update_state) {
  CHECK(!GetTreeUpdateInProgressState(), base::NotFatalUntil::M163);

  AXNodeID id = node.id();
  if (id == kInvalidAXNodeID)
    return;

  table_info_map_.erase(id);

  bool notify_reparented = update_state.IsReparentedNode(&node);

  for (AXTreeObserver& observer : observers_) {
    if (notify_reparented) {
      observer.OnNodeWillBeReparented(this, &node);
    } else {
      observer.OnNodeWillBeDeleted(this, &node);
    }
  }

  DCHECK(table_info_map_.find(id) == table_info_map_.end())
      << "Table info should never be recreated during node deletion";
}

void AXTree::RecursivelyNotifyNodeWillBeDeletedForTreeTeardown(
    AXNode& node,
    absl::flat_hash_set<AXNodeID>& deleted_nodes) {
  // TODO(crbug.com/366332767): Migrate tree observers to listen for tree
  // teardown by observing AXTreeManager.
  CHECK(!GetTreeUpdateInProgressState(), base::NotFatalUntil::M163);
  if (node.id() == kInvalidAXNodeID) {
    return;
  }

  deleted_nodes.insert(node.id());

  observers_.Notify(&AXTreeObserver::OnNodeWillBeDeleted, this, &node);
  for (ui::AXNode* child : node.children()) {
    RecursivelyNotifyNodeWillBeDeletedForTreeTeardown(CHECK_DEREF(child),
                                                      deleted_nodes);
  }
}

void AXTree::NotifyNodeHasBeenDeleted(AXNodeID node_id) {
  CHECK(!GetTreeUpdateInProgressState(), base::NotFatalUntil::M163);

  if (node_id == kInvalidAXNodeID)
    return;

  observers_.Notify(&AXTreeObserver::OnNodeDeleted, this, node_id);
}

void AXTree::NotifyNodeHasBeenReparentedOrCreated(
    AXNode* node,
    const AXTreeUpdateState* update_state) {
  CHECK(!GetTreeUpdateInProgressState(), base::NotFatalUntil::M163);
  if (node->id() == kInvalidAXNodeID)
    return;

  bool is_reparented = update_state->IsReparentedNode(node);

  if (is_reparented) {
    observers_.Notify(&AXTreeObserver::OnNodeReparented, this, node);
  } else {
    observers_.Notify(&AXTreeObserver::OnNodeCreated, this, node);
  }
}

void AXTree::NotifyChildTreeConnectionChanged(AXNode* node,
                                              AXTree* child_tree) {
  CHECK(node->tree() == this, base::NotFatalUntil::M163);
  MarkAllWordBoundaryCachesDirty();
  ClearComputedNodeDataCrossingTreeBoundary(node);
  observers_.Notify(&AXTreeObserver::OnChildTreeConnectionChanged, node);
}

void AXTree::NotifyNodeAttributesWillChange(
    AXNode* node,
    AXTreeUpdateState& update_state,
    const AXTreeData* optional_old_tree_data,
    const AXNodeData& old_data,
    const AXTreeData* optional_new_tree_data,
    const AXNodeData& new_data) {
  CHECK(!GetTreeUpdateInProgressState(), base::NotFatalUntil::M163);
  if (new_data.id == kInvalidAXNodeID)
    return;

  observers_.Notify(&AXTreeObserver::OnNodeDataWillChange, this, old_data,
                    new_data);
}

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_WIN)
void AXTree::ClearExtraAnnouncementNodes() {
  if (!extra_announcement_nodes_) {
    return;
  }

  for (auto& observer : observers()) {
    observer.OnNodeWillBeDeleted(this,
                                 &extra_announcement_nodes_->AssertiveNode());
    observer.OnNodeWillBeDeleted(this,
                                 &extra_announcement_nodes_->PoliteNode());
  }

  absl::flat_hash_set<AXNodeID> deleted_ids;
  deleted_ids.insert(extra_announcement_nodes_->AssertiveNode().id());
  deleted_ids.insert(extra_announcement_nodes_->PoliteNode().id());

  for (AXTreeObserver& observer : observers()) {
    observer.OnAtomicUpdateStarting(this, deleted_ids,
                                    absl::flat_hash_set<AXNodeID>{});
  }

  {
    ScopedTreeUpdateInProgressStateSetter tree_update_in_progress(*this);
    extra_announcement_nodes_.reset();
  }

  for (const auto& deleted_id : deleted_ids) {
    for (auto& observer : observers()) {
      observer.OnNodeDeleted(this, deleted_id);
    }
  }

  for (auto& observer : observers()) {
    observer.OnAtomicUpdateFinished(
        this, /*root_changed=*/false,
        {{root_, AXTreeObserver::ChangeType::NODE_CHANGED}});
  }
}

void AXTree::CreateExtraAnnouncementNodes() {
  if (extra_announcement_nodes_) {
    return;
  }

  std::vector<AXTreeObserver::Change> changes;
  extra_announcement_nodes_ = std::make_unique<ExtraAnnouncementNodes>(root_);

  {
    ScopedTreeUpdateInProgressStateSetter tree_update_in_progress(*this);
  }

  if (extra_announcement_nodes_) {
    for (auto& observer : observers()) {
      observer.OnNodeCreated(this, &extra_announcement_nodes_->AssertiveNode());
      observer.OnNodeCreated(this, &extra_announcement_nodes_->PoliteNode());
    }
  }

  for (auto& observer : observers()) {
    observer.OnAtomicUpdateFinished(this, /*root_changed=*/false, changes);
  }
}
#endif  // BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_WIN)

void AXTree::NotifyNodeAttributesHaveBeenChanged(
    AXNode* node,
    AXTreeUpdateState& update_state,
    const AXTreeData* optional_old_tree_data,
    const AXNodeData& old_data,
    const AXTreeData* optional_new_tree_data,
    const AXNodeData& new_data) {
  CHECK(!GetTreeUpdateInProgressState(), base::NotFatalUntil::M163);
  CHECK(node, base::NotFatalUntil::M163);
  CHECK(node->id() != kInvalidAXNodeID, base::NotFatalUntil::M163);

  // Do not fire generated events for initial empty document:
  // The initial empty document and changes to it are uninteresting. It is a
  // bit of a hack that may not need to exist in the future
  // TODO(accessibility) Find a way to remove the initial empty document and the
  // need for this special case.
  if (node->GetRole() == ax::mojom::Role::kRootWebArea &&
      old_data.child_ids.empty() && !node->GetParentCrossingTreeBoundary()) {
    return;
  }

  observers_.Notify(&AXTreeObserver::OnNodeDataChanged, this, old_data,
                    new_data);

  if (update_state.ignored_state_changed_ids.contains(new_data.id)) {
    observers_.Notify(&AXTreeObserver::OnIgnoredChanged, this, node,
                      node->IsIgnored());
  }

  // For performance reasons, it is better to skip processing and firing of
  // events related to property changes for ignored nodes.
  if (old_data.IsIgnored() || new_data.IsIgnored()) {
    return;
  }

  if (old_data.role != new_data.role) {
    observers_.Notify(&AXTreeObserver::OnRoleChanged, this, node, old_data.role,
                      new_data.role);
  }

  if (old_data.state != new_data.state) {
    for (int32_t i = static_cast<int32_t>(ax::mojom::State::kNone) + 1;
         i <= static_cast<int32_t>(ax::mojom::State::kMaxValue); ++i) {
      ax::mojom::State state = static_cast<ax::mojom::State>(i);
      // The ignored state has been already handled via `OnIgnoredChanged`.
      if (state == ax::mojom::State::kIgnored)
        continue;

      if (old_data.HasState(state) != new_data.HasState(state)) {
        observers_.Notify(&AXTreeObserver::OnStateChanged, this, node, state,
                          new_data.HasState(state));
      }
    }
  }

  auto string_callback = [this, node](ax::mojom::StringAttribute attr,
                                      const std::string& old_string,
                                      const std::string& new_string) {
    CHECK_NE(old_string, new_string, base::NotFatalUntil::M163);
    observers_.Notify(&AXTreeObserver::OnStringAttributeChanged, this, node,
                      attr, old_string, new_string);
  };
  CallIfAttributeValuesChanged(old_data.string_attributes,
                               new_data.string_attributes, std::string(),
                               string_callback);

  auto bool_callback = [this, node](ax::mojom::BoolAttribute attr,
                                    const bool& old_bool,
                                    const bool& new_bool) {
    CHECK_NE(old_bool, new_bool, base::NotFatalUntil::M163);
    observers_.Notify(&AXTreeObserver::OnBoolAttributeChanged, this, node, attr,
                      new_bool);
  };

  CallIfAttributeValuesChanged(old_data.bool_attributes,
                               new_data.bool_attributes, false, bool_callback);

  auto float_callback = [this, node](ax::mojom::FloatAttribute attr,
                                     const float& old_float,
                                     const float& new_float) {
    CHECK_NE(old_float, new_float, base::NotFatalUntil::M163);
    observers_.Notify(&AXTreeObserver::OnFloatAttributeChanged, this, node,
                      attr, old_float, new_float);
  };
  CallIfAttributeValuesChanged(old_data.float_attributes,
                               new_data.float_attributes, 0.0f, float_callback);

  auto int_callback = [this, node](ax::mojom::IntAttribute attr,
                                   const int& old_int, const int& new_int) {
    CHECK_NE(old_int, new_int, base::NotFatalUntil::M163);
    observers_.Notify(&AXTreeObserver::OnIntAttributeChanged, this, node, attr,
                      old_int, new_int);
  };
  CallIfAttributeValuesChanged(old_data.int_attributes, new_data.int_attributes,
                               0, int_callback);

  auto intlist_callback = [this, node](
                              ax::mojom::IntListAttribute attr,
                              const std::vector<int32_t>& old_intlist,
                              const std::vector<int32_t>& new_intlist) {
    observers_.Notify(&AXTreeObserver::OnIntListAttributeChanged, this, node,
                      attr, old_intlist, new_intlist);
  };
  CallIfAttributeValuesChanged(old_data.intlist_attributes,
                               new_data.intlist_attributes,
                               std::vector<int32_t>(), intlist_callback);

  auto stringlist_callback =
      [this, node](ax::mojom::StringListAttribute attr,
                   const std::vector<std::string>& old_stringlist,
                   const std::vector<std::string>& new_stringlist) {
        observers_.Notify(&AXTreeObserver::OnStringListAttributeChanged, this,
                          node, attr, old_stringlist, new_stringlist);
      };
  CallIfAttributeValuesChanged(old_data.stringlist_attributes,
                               new_data.stringlist_attributes,
                               std::vector<std::string>(), stringlist_callback);
}

void AXTree::UpdateReverseRelations(AXNode* node,
                                    const AXNodeData& new_data,
                                    bool is_new_node) {
  CHECK(GetTreeUpdateInProgressState(), base::NotFatalUntil::M163);
  const AXNodeData& old_data = node->data();
  // This is the id of the source node, which does not change between the old
  // and the new data.
  int id = node->id();

  for (const auto& attr : kReverseRelationIntAttributes) {
    int32_t old_relation_target_id = old_data.GetIntAttribute(attr);
    int32_t new_relation_target_id = new_data.GetIntAttribute(attr);
    if (is_new_node || old_relation_target_id != new_relation_target_id) {
      auto& map = int_reverse_relations_[attr];
      if (!is_new_node) {
        // Remove stale values from map.
        auto sources_iter = map.find(old_relation_target_id);
        if (sources_iter != map.end()) {
          sources_iter->second.erase(id);
          if (sources_iter->second.empty()) {
            map.erase(sources_iter);
          }
        }
      }
      if (new_relation_target_id != kInvalidAXNodeID) {
        map[new_relation_target_id].insert(id);
      }
    }
  }

  for (const auto& attr : kReverseRelationIntListAttributes) {
    base::span<const int32_t> old_idlist = old_data.GetIntListAttribute(attr);
    base::span<const int32_t> new_idlist = new_data.GetIntListAttribute(attr);
    if (is_new_node || old_idlist != new_idlist) {
      auto& map = intlist_reverse_relations_[attr];
      if (!is_new_node) {
        // Remove stale values from map.
        for (AXNodeID old_relation_target_id : old_idlist) {
          auto sources_iter = map.find(old_relation_target_id);
          if (sources_iter != map.end()) {
            sources_iter->second.erase(id);
            if (sources_iter->second.empty()) {
              map.erase(sources_iter);
            }
          }
        }
      }
      for (AXNodeID new_relation_target_id : new_idlist) {
        map[new_relation_target_id].insert(id);
      }
    }
  }

  // Update the set of nodes that could be ignored and host a child tree. The
  // ignored state and the child tree ID can each change on their own, thus
  // both need a check here. A node that goes away arrives here with empty
  // data, which takes it out of the set.
  if (MightBeIgnoredChildTreeHost(new_data)) {
    ignored_child_tree_host_ids_.insert(id);
  } else if (!is_new_node && MightBeIgnoredChildTreeHost(old_data)) {
    ignored_child_tree_host_ids_.erase(id);
  }

  // Update child tree id reverse map.
  std::optional<AXTreeID> old_tree_id = old_data.GetChildTreeID();
  std::optional<AXTreeID> new_tree_id = new_data.GetChildTreeID();
  if (old_tree_id == new_tree_id) {
    return;
  }

  if (old_tree_id) {
    if (auto it = child_tree_id_reverse_map_.find(*old_tree_id);
        it != child_tree_id_reverse_map_.end()) {
      it->second.erase(id);
      if (it->second.empty()) {
        child_tree_id_reverse_map_.erase(it);
      }
    }
  }
  if (new_tree_id) {
    child_tree_id_reverse_map_[*new_tree_id].insert(id);
  }
}

bool AXTree::ValidatePendingChangesComplete(
    const AXTreeUpdateState& update_state) {
  if (!update_state.pending_node_ids.empty()) {
    ACCESSIBILITY_TREE_UNSERIALIZE_ERROR_HISTOGRAM(
        AXTreeUnserializeError::kPendingNodes);
    std::string error = "Nodes left pending by the update:";
    for (const AXNodeID pending_id : update_state.pending_node_ids) {
      base::StrAppend(&error, {" ", base::NumberToString(pending_id)});
    }
    RecordError(update_state, error);
    return false;
  }

  if (!update_state.node_id_to_pending_data.empty()) {
    std::string destroy_subtree_ids;
    std::string destroy_node_ids;
    std::string create_node_ids;

    bool has_pending_changes = false;
    for (const auto& [pending_id, data] :
         update_state.node_id_to_pending_data) {
      if (data.DoesNodeExpectAnyStructureChanges()) {
        if (data.DoesNodeExpectSubtreeWillBeDestroyed()) {
          base::StrAppend(&destroy_subtree_ids,
                          {" ", base::NumberToString(pending_id)});
        }
        if (data.DoesNodeExpectNodeWillBeDestroyed()) {
          base::StrAppend(&destroy_node_ids,
                          {" ", base::NumberToString(pending_id)});
        }
        if (data.DoesNodeExpectNodeWillBeCreated()) {
          base::StrAppend(&create_node_ids,
                          {" ", base::NumberToString(pending_id)});
        }
        has_pending_changes = true;
      }
    }
    if (has_pending_changes) {
      ACCESSIBILITY_TREE_UNSERIALIZE_ERROR_HISTOGRAM(
          AXTreeUnserializeError::kPendingChanges);
      RecordError(update_state,
                  base::StrCat({"Changes left pending by the update; "
                                "destroy subtrees: ",
                                destroy_subtree_ids,
                                ", destroy nodes: ", destroy_node_ids,
                                ", create nodes: ", create_node_ids}));
    }
    return !has_pending_changes;
  }

  return true;
}

void AXTree::MarkSubtreeForDestruction(AXNodeID node_id,
                                       AXTreeUpdateState* update_state) {
  update_state->IncrementPendingDestroySubtreeCount(node_id);
  MarkNodesForDestructionRecursive(node_id, update_state);
}

void AXTree::MarkNodesForDestructionRecursive(AXNodeID node_id,
                                              AXTreeUpdateState* update_state) {
  // If this subtree has already been marked for destruction, return so
  // we don't walk it again.
  if (!update_state->ShouldPendingNodeExistInTree(node_id))
    return;

  // IncrementPendingDestroyNodeCount clears last_known_data, so capture it now.
  const AXNodeData& last_known_data =
      update_state->GetLastKnownPendingNodeData(node_id);

  update_state->IncrementPendingDestroyNodeCount(node_id);
  for (AXNodeID child_id : last_known_data.child_ids) {
    MarkNodesForDestructionRecursive(child_id, update_state);
  }
}

void AXTree::DestroySubtree(AXNode* node,
                            AXTreeUpdateState* update_state) {
  CHECK(GetTreeUpdateInProgressState(), base::NotFatalUntil::M163);
  // |update_state| must already contain information about all of the expected
  // changes and invalidations to apply. If any of these are missing, observers
  // may not be notified of changes.
  CHECK(update_state, base::NotFatalUntil::M163);
  CHECK_GT(update_state->GetPendingDestroySubtreeCount(node->id()), 0,
           base::NotFatalUntil::M163);
  CHECK(!node->parent() || update_state->InvalidatesUnignoredCachedValues(
                               node->parent()->id()),
        base::NotFatalUntil::M163);
  update_state->DecrementPendingDestroySubtreeCount(node->id());
  DestroyNodeAndSubtree(node, update_state);
}

void AXTree::DestroyNodeAndSubtree(AXNode* node,
                                   AXTreeUpdateState* update_state) {
  AXNodeID id = node->id();

  CHECK(GetTreeUpdateInProgressState(), base::NotFatalUntil::M163);
  CHECK(!update_state || update_state->GetPendingDestroyNodeCount(id) > 0,
        base::NotFatalUntil::M163);

  // Clear out any reverse relations.
  static base::NoDestructor<AXNodeData> empty_data;
  UpdateReverseRelations(node, *empty_data);

  auto iter = id_map_.find(id);
  CHECK(iter != id_map_.end());
  // Ensure `root_` is never a dangling pointer, even though callers are
  // expected to clear or replace `root_` first.
  if (root_ == node) {
    root_ = nullptr;
  }
  std::unique_ptr<AXNode> node_to_delete = std::move(iter->second);
  id_map_.erase(iter);
  node = nullptr;

  if (!update_state) {
    // `update_state` will only be nullptr when destroying the entire tree. This
    // is then our last chance to notify that the nodes were deleted.
    observers_.Notify(&AXTreeObserver::OnNodeDeleted, this, id);
  }

  for (ui::AXNode* child : node_to_delete->children()) {
    DestroyNodeAndSubtree(child, update_state);
  }
  if (update_state) {
    update_state->pending_node_ids.erase(id);
    update_state->DecrementPendingDestroyNodeCount(id);
    update_state->new_node_ids.erase(id);
    update_state->node_data_changed_ids.erase(id);
    if (update_state->IsReparentedNode(node_to_delete.get())) {
      update_state->SaveOldDataForNode(node_to_delete.get());
    }
  }
}

void AXTree::DeleteOldChildren(AXNode* node,
                               const std::vector<AXNodeID>& new_child_ids,
                               AXTreeUpdateState* update_state) {
  CHECK(GetTreeUpdateInProgressState(), base::NotFatalUntil::M163);
  if (node->children().empty()) {
    return;
  }
  if (new_child_ids.empty()) {
    for (AXNode* child : node->children()) {
      DestroySubtree(child, update_state);
    }
    return;
  }
  if (new_child_ids.size() == 1) {
    const AXNodeID kept_child_id = new_child_ids[0];
    for (AXNode* child : node->children()) {
      if (child->id() != kept_child_id) {
        DestroySubtree(child, update_state);
      }
    }
    return;
  }

  // Reuse `scratch_new_child_ids` for sorted child ID lookup so deleting old
  // children does not allocate a `base::flat_set` per node. `DestroySubtree()`
  // does not touch `scratch_new_child_ids`.
  std::vector<AXNodeID>& sorted_new_child_ids =
      update_state->scratch_new_child_ids;
  sorted_new_child_ids.assign(new_child_ids.begin(), new_child_ids.end());
  std::sort(sorted_new_child_ids.begin(), sorted_new_child_ids.end());

  // Delete the old children.
  for (AXNode* child : node->children()) {
    if (!std::binary_search(sorted_new_child_ids.begin(),
                            sorted_new_child_ids.end(), child->id())) {
      DestroySubtree(child, update_state);
    }
  }
}

bool AXTree::CreateNewChildVector(
    AXNode* node,
    const std::vector<AXNodeID>& new_child_ids,
    std::vector<raw_ptr<AXNode, DanglingUntriaged>>* new_children,
    AXTreeUpdateState* update_state) {
  CHECK(GetTreeUpdateInProgressState(), base::NotFatalUntil::M163);
  bool success = true;
  new_children->reserve(new_child_ids.size());
  size_t i = 0;
  for (AXNodeID child_id : new_child_ids) {
    size_t index_in_parent = i++;
    AXNode* child = GetFromId(child_id);
    if (child) {
      if (child->parent() != node) {
        // This is a serious error - nodes should never be reparented.
        // If this case occurs, continue so this node isn't left in an
        // inconsistent state, but return failure at the end.
        if (child->parent()) {
          RecordError(*update_state,
                      base::StrCat({"Node ", base::NumberToString(child->id()),
                                    " reparented from ",
                                    base::NumberToString(child->parent()->id()),
                                    " to ", base::NumberToString(node->id())}));
        } else {
          std::ostringstream error;
          error << "Invalid tree construction: a previous root or orphaned "
                   "node is being reparented."
                << "\n* root_will_be_created = "
                << update_state->root_will_be_created
                << "\n* pending_root_id = "
                << (update_state->pending_root_id
                        ? *update_state->pending_root_id
                        : kInvalidAXNodeID)
                << "\n* new parent = " << *node
                << "\n* old root or orphaned child = " << *child;
          RecordError(*update_state, error.str(), /* fatal */ true);
        }
        success = false;
        continue;
      }
      child->SetIndexInParent(index_in_parent);
    } else {
      child = CreateNode(node, child_id, index_in_parent, update_state);
      update_state->pending_node_ids.insert(child->id());
    }
    new_children->push_back(child);
  }

  return success;
}

AXNode* AXTree::GetUnignoredAncestorFromId(AXNodeID node_id) const {
  AXNode* node = GetFromId(node_id);
  // We can't simply call `AXNode::GetUnignoredParent()` because the node's
  // unignored cached values may be out-of-date.
  while (node && node->IsIgnored())
    node = node->parent();
  return node;
}

AXNodeID AXTree::GetNextNegativeInternalNodeId() {
  AXNodeID return_value = next_negative_internal_node_id_;
  next_negative_internal_node_id_--;
  if (next_negative_internal_node_id_ < kLastGeneratedBrowserNodeID ||
      next_negative_internal_node_id_ > kFirstGeneratedBrowserNodeID) {
    next_negative_internal_node_id_ = kFirstGeneratedBrowserNodeID;
  }
  // Fail on already-claimed node ID.
  CHECK(!GetFromId(return_value));
  return return_value;
}

void AXTree::PopulateOrderedSetItemsMap(
    const AXNode& original_node,
    const AXNode* ordered_set,
    OrderedSetItemsMap* items_map_to_be_populated) const {
  // Ignored nodes are not a part of ordered sets.
  if (original_node.IsIgnored())
    return;

  // Not all ordered set containers support hierarchical level, but their set
  // items may support hierarchical level. For example, container <tree> does
  // not support level, but <treeitem> supports level. For ordered sets like
  // this, the set container (e.g. <tree>) will take on the min of the levels
  // of its direct children(e.g. <treeitem>), if the children's levels are
  // defined.
  std::optional<int> ordered_set_min_level =
      ordered_set->GetHierarchicalLevel();

  for (AXNode::UnignoredChildIterator
           child = ordered_set->UnignoredChildrenBegin(),
           end = ordered_set->UnignoredChildrenEnd();
       child != end; ++child) {
    std::optional<int> child_level = child->GetHierarchicalLevel();
    if (child_level) {
      ordered_set_min_level = ordered_set_min_level
                                  ? std::min(child_level, ordered_set_min_level)
                                  : child_level;
    }
  }

  RecursivelyPopulateOrderedSetItemsMap(original_node, ordered_set, ordered_set,
                                        ordered_set_min_level, std::nullopt,
                                        items_map_to_be_populated);

  // If after RecursivelyPopulateOrderedSetItemsMap() call, the corresponding
  // level (i.e. |ordered_set_min_level|) does not exist in
  // |items_map_to_be_populated|, and |original_node| equals |ordered_set|, we
  // know |original_node| is an empty ordered set and contains no set items.
  // However, |original_node| may still have set size attribute, so we still
  // want to add this empty set (i.e. original_node/ordered_set) to
  // |items_map_to_be_populated|.
  if (&original_node == ordered_set &&
      !items_map_to_be_populated->HierarchicalLevelExists(
          ordered_set_min_level)) {
    items_map_to_be_populated->Add(ordered_set_min_level,
                                   OrderedSetContent(&original_node));
  }
}

void AXTree::RecursivelyPopulateOrderedSetItemsMap(
    const AXNode& original_node,
    const AXNode* ordered_set,
    const AXNode* local_parent,
    std::optional<int> ordered_set_min_level,
    std::optional<int> prev_level,
    OrderedSetItemsMap* items_map_to_be_populated) const {
  // For optimization purpose, we want to only populate set items that are
  // direct descendants of |ordered_set|, since we will only be calculating
  // PosInSet & SetSize of items of that level. So we skip items on deeper
  // levels by stop searching recursively on node |local_parent| that turns out
  // to be an ordered set whose role matches that of |ordered_set|. However,
  // when we encounter a flattened structure such as the following:
  // <div role="tree">
  //   <div role="treeitem" aria-level="1"></div>
  //   <div role="treeitem" aria-level="2"></div>
  //   <div role="treeitem" aria-level="3"></div>
  // </div>
  // This optimization won't apply, we will end up populating items from all
  // levels.
  if (ordered_set->GetRole() == local_parent->GetRole() &&
      ordered_set != local_parent)
    return;

  for (AXNode::UnignoredChildIterator
           itr = local_parent->UnignoredChildrenBegin(),
           end = local_parent->UnignoredChildrenEnd();
       itr != end; ++itr) {
    const AXNode* child = itr.get();

    // Invisible children should not be counted.
    // However, in the collapsed container case (e.g. a combobox), items can
    // still be chosen/navigated. However, the options in these collapsed
    // containers are historically marked invisible. Therefore, in that case,
    // count the invisible items. Only check 3 levels up, as combobox containers
    // are never higher.
    if (child->data().IsInvisible() && !IsCollapsed(local_parent) &&
        !IsCollapsed(local_parent->parent()) &&
        (!local_parent->parent() ||
         !IsCollapsed(local_parent->parent()->parent()))) {
      continue;
    }

    std::optional<int> curr_level = child->GetHierarchicalLevel();

    // Add child to |items_map_to_be_populated| if role matches with the role of
    // |ordered_set|. If role of node is kRadioButton, don't add items of other
    // roles, even if item role matches the role of |ordered_set|.
    if (child->GetRole() == ax::mojom::Role::kComment ||
        (original_node.GetRole() == ax::mojom::Role::kRadioButton &&
         child->GetRole() == ax::mojom::Role::kRadioButton) ||
        (original_node.GetRole() != ax::mojom::Role::kRadioButton &&
         child->SetRoleMatchesItemRole(ordered_set))) {
      // According to WAI-ARIA spec, some ordered set items do not support
      // hierarchical level while its ordered set container does. For example,
      // <tab> does not support level, while <tablist> supports level.
      // https://www.w3.org/WAI/PF/aria/roles#tab
      // https://www.w3.org/WAI/PF/aria/roles#tablist
      // For this special case, when we add set items (e.g. tab) to
      // |items_map_to_be_populated|, set item is placed at the same level as
      // its container (e.g. tablist) in |items_map_to_be_populated|.
      if (!curr_level && child->GetUnignoredParent() == ordered_set) {
        curr_level = ordered_set_min_level;
      }

      // We only add child to |items_map_to_be_populated| if the child set item
      // is at the same hierarchical level as |ordered_set|'s level.
      if (!items_map_to_be_populated->HierarchicalLevelExists(curr_level)) {
        bool use_ordered_set = child->SetRoleMatchesItemRole(ordered_set) &&
                               ordered_set_min_level == curr_level;
        const AXNode* child_ordered_set =
            use_ordered_set ? ordered_set : nullptr;
        items_map_to_be_populated->Add(curr_level,
                                       OrderedSetContent(child_ordered_set));
      }

      items_map_to_be_populated->AddItemToBack(curr_level, child);
    }

    // If |child| is an ignored container for ordered set and should not be used
    // to contribute to |items_map_to_be_populated|, we recurse into |child|'s
    // descendants to populate |items_map_to_be_populated|.
    if (child->IsIgnoredContainerForOrderedSet()) {
      RecursivelyPopulateOrderedSetItemsMap(original_node, ordered_set, child,
                                            ordered_set_min_level, curr_level,
                                            items_map_to_be_populated);
    }

    // If |curr_level| goes up one level from |prev_level|, which indicates
    // the ordered set of |prev_level| is closed, we add a new OrderedSetContent
    // on the previous level of |items_map_to_be_populated| to signify this.
    // Consider the example below:
    // <div role="tree">
    //   <div role="treeitem" aria-level="1"></div>
    //   <!--- set1-level2 -->
    //   <div role="treeitem" aria-level="2"></div>
    //   <div role="treeitem" aria-level="2"></div>  <--|prev_level|
    //   <div role="treeitem" aria-level="1" id="item2-level1">  <--|curr_level|
    //   </div>
    //   <!--- set2-level2 -->
    //   <div role="treeitem" aria-level="2"></div>
    //   <div role="treeitem" aria-level="2"></div>
    // </div>
    // |prev_level| is on the last item of "set1-level2" and |curr_level| is on
    // "item2-level1". Since |curr_level| is up one level from |prev_level|, we
    // already completed adding all items from "set1-level2" to
    // |items_map_to_be_populated|. So we close up "set1-level2" by adding a new
    // OrderedSetContent to level 2. When |curr_level| ends up on the items of
    // "set2-level2" next, it has a fresh new set to be populated.
    if (child->SetRoleMatchesItemRole(ordered_set) && curr_level < prev_level)
      items_map_to_be_populated->Add(prev_level, OrderedSetContent());

    prev_level = curr_level;
  }
}

// Given an ordered_set, compute pos_in_set and set_size for all of its items
// and store values in cache.
// Ordered_set should never be nullptr.
void AXTree::ComputeSetSizePosInSetAndCache(const AXNode& node,
                                            const AXNode* ordered_set) {
  CHECK(ordered_set, base::NotFatalUntil::M163);

  // Set items role::kComment and role::kDisclosureTriangleGrouped and
  // role::kRadioButton are special cases and do not necessarily need to be
  // contained in an ordered set.
  if (node.GetRole() != ax::mojom::Role::kComment &&
      node.GetRole() != ax::mojom::Role::kDisclosureTriangle &&
      node.GetRole() != ax::mojom::Role::kDisclosureTriangleGrouped &&
      node.GetRole() != ax::mojom::Role::kRadioButton &&
      !node.SetRoleMatchesItemRole(ordered_set) && !node.IsOrderedSet()) {
    return;
  }

  // Find all items within ordered_set and add to |items_map_to_be_populated|.
  OrderedSetItemsMap items_map_to_be_populated;
  PopulateOrderedSetItemsMap(node, ordered_set, &items_map_to_be_populated);

  // If ordered_set role is kComboBoxSelect and it wraps a kMenuListPopUp, then
  // we would like it to inherit the SetSize from the kMenuListPopUp it wraps.
  // To do this, we treat the kMenuListPopUp as the ordered_set and eventually
  // assign its SetSize value to the kComboBoxSelect.
  if (node.GetRole() == ax::mojom::Role::kComboBoxSelect &&
      node.GetUnignoredChildCount() > 0) {
    // kPopUpButtons are only allowed to contain one kMenuListPopUp.
    // The single element is guaranteed to be a kMenuListPopUp because that is
    // the only item role that matches the ordered set role of kPopUpButton.
    // Please see AXNode::SetRoleMatchesItemRole for more details.
    OrderedSetContent* set_content =
        items_map_to_be_populated.GetFirstOrderedSetContent();
    if (set_content && set_content->set_items_.size() == 1) {
      const AXNode* menu_list_popup = set_content->set_items_.front();
      if (menu_list_popup->GetRole() == ax::mojom::Role::kMenuListPopup) {
        items_map_to_be_populated.Clear();
        PopulateOrderedSetItemsMap(node, menu_list_popup,
                                   &items_map_to_be_populated);
        set_content = items_map_to_be_populated.GetFirstOrderedSetContent();
        // Replace |set_content|'s ordered set container with |node|
        // (Role::kPopUpButton), which acts as the set container for nodes with
        // Role::kMenuListOptions (children of |menu_list_popup|).
        if (set_content)
          set_content->ordered_set_ = &node;
      }
    }
  }

  // Iterate over all items from OrderedSetItemsMap to compute and cache each
  // ordered set item's PosInSet and SetSize and corresponding ordered set
  // container's SetSize.
  for (const auto& [_, sets_list] : items_map_to_be_populated.items_map_) {
    for (const OrderedSetContent& ordered_set_content : sets_list) {
      ComputeSetSizePosInSetAndCacheHelper(ordered_set_content);
    }
  }
}

void AXTree::ComputeSetSizePosInSetAndCacheHelper(
    const OrderedSetContent& ordered_set_content) {
  // Keep track of number of items in the set.
  int32_t num_elements = 0;
  // Keep track of largest ordered set item's |aria-setsize| attribute value.
  int32_t max_item_set_size_from_attribute = 0;

  for (const AXNode* item : ordered_set_content.set_items_) {
    // |item|'s PosInSet value is the maximum of accumulated number of
    // elements count and the value from its |aria-posinset| attribute.
    int32_t pos_in_set_value =
        std::max(num_elements + 1,
                 item->GetIntAttribute(ax::mojom::IntAttribute::kPosInSet));

    // For |item| that has defined hierarchical level and |aria-posinset|
    // attribute, the attribute value takes precedence.
    // Note: According to WAI-ARIA spec, items that support
    // |aria-posinset| do not necessarily support hierarchical level.
    if (item->GetHierarchicalLevel() &&
        item->HasIntAttribute(ax::mojom::IntAttribute::kPosInSet))
      pos_in_set_value =
          item->GetIntAttribute(ax::mojom::IntAttribute::kPosInSet);

    num_elements = pos_in_set_value;

    // Cache computed PosInSet value for |item|.
    auto& item_info = node_set_size_pos_in_set_info_map_[item->id()];
    item_info = NodeSetSizePosInSetInfo();
    item_info.pos_in_set = pos_in_set_value;

    // Track the largest set size for this OrderedSetContent.
    max_item_set_size_from_attribute =
        std::max(max_item_set_size_from_attribute,
                 item->GetIntAttribute(ax::mojom::IntAttribute::kSetSize));
  }  // End of iterating over each item in |ordered_set_content|.

  // The SetSize of an ordered set (and all of its items) is the maximum of
  // the following values:
  // 1. The number of elements in the ordered set.
  // 2. The largest item set size from |aria-setsize| attribute.
  // 3. The ordered set container's |aria-setsize| attribute value.
  int32_t set_size_value =
      std::max(num_elements, max_item_set_size_from_attribute);

  // Cache the hierarchical level and set size of |ordered_set_content|'s set
  // container, if the container exists.
  if (const AXNode* ordered_set = ordered_set_content.ordered_set_) {
    set_size_value = std::max(
        set_size_value,
        ordered_set->GetIntAttribute(ax::mojom::IntAttribute::kSetSize));

    // Cache |ordered_set|'s hierarchical level.
    std::optional<int> ordered_set_level = ordered_set->GetHierarchicalLevel();
    auto [item_iter, inserted] =
        node_set_size_pos_in_set_info_map_.try_emplace(ordered_set->id());
    if (inserted ||
        item_iter->second.lowest_hierarchical_level > ordered_set_level) {
      item_iter->second.lowest_hierarchical_level = ordered_set_level;
    }
    // Cache |ordered_set|'s set size.
    item_iter->second.set_size = set_size_value;
  }

  // Cache the set size of |ordered_set_content|'s set items.
  for (const AXNode* item : ordered_set_content.set_items_) {
    // If item's hierarchical level and |aria-setsize| attribute are specified,
    // the item's |aria-setsize| value takes precedence.
    if (item->GetHierarchicalLevel() &&
        item->HasIntAttribute(ax::mojom::IntAttribute::kSetSize))
      node_set_size_pos_in_set_info_map_[item->id()].set_size =
          item->GetIntAttribute(ax::mojom::IntAttribute::kSetSize);
    else
      node_set_size_pos_in_set_info_map_[item->id()].set_size = set_size_value;
  }  // End of iterating over each item in |ordered_set_content|.
}

std::optional<int> AXTree::GetPosInSet(const AXNode& node) {
  if (node.IsIgnored()) {
    return std::nullopt;
  }

  if (node.GetRole() == ax::mojom::Role::kRadioButton &&
      !node.HasIntAttribute(ax::mojom::IntAttribute::kPosInSet) &&
      node.HasIntListAttribute(ax::mojom::IntListAttribute::kRadioGroupIds)) {
    base::span<const int32_t> ids =
        node.GetIntListAttribute(ax::mojom::IntListAttribute::kRadioGroupIds);
    for (size_t i = 0; i < ids.size(); ++i) {
      if (ids[i] == node.id()) {
        return static_cast<int>(i + 1);
      }
    }
  }

  if ((node.GetRole() == ax::mojom::Role::kComboBoxSelect ||
       node.GetRole() == ax::mojom::Role::kPopUpButton) &&
      node.GetUnignoredChildCount() == 0 &&
      node.HasIntAttribute(ax::mojom::IntAttribute::kPosInSet)) {
    return node.GetIntAttribute(ax::mojom::IntAttribute::kPosInSet);
  }

  if (node_set_size_pos_in_set_info_map_.find(node.id()) !=
      node_set_size_pos_in_set_info_map_.end()) {
    // If item's id is in the cache, return stored PosInSet value.
    return node_set_size_pos_in_set_info_map_[node.id()].pos_in_set;
  }

  if (GetTreeUpdateInProgressState())
    return std::nullopt;

  // Only allow this to be called on nodes that can hold PosInSet values,
  // which are defined in the ARIA spec.
  if (!node.IsOrderedSetItem()) {
    return std::nullopt;
  }

  const AXNode* ordered_set = node.GetOrderedSet();
  if (!ordered_set)
    return std::nullopt;

  ComputeSetSizePosInSetAndCache(node, ordered_set);
  std::optional<int> pos_in_set =
      node_set_size_pos_in_set_info_map_[node.id()].pos_in_set;
  if (pos_in_set.has_value() && pos_in_set.value() < 1)
    return std::nullopt;

  return pos_in_set;
}

std::optional<int> AXTree::GetSetSize(const AXNode& node) {
  if (node.IsIgnored()) {
    return std::nullopt;
  };

  if (node.GetRole() == ax::mojom::Role::kRadioButton &&
      !node.HasIntAttribute(ax::mojom::IntAttribute::kSetSize) &&
      node.HasIntListAttribute(ax::mojom::IntListAttribute::kRadioGroupIds)) {
    return static_cast<int>(
        node.GetIntListAttribute(ax::mojom::IntListAttribute::kRadioGroupIds)
            .size());
  }

  if ((node.GetRole() == ax::mojom::Role::kComboBoxSelect ||
       node.GetRole() == ax::mojom::Role::kPopUpButton) &&
      node.GetUnignoredChildCount() == 0 &&
      node.HasIntAttribute(ax::mojom::IntAttribute::kSetSize)) {
    return node.GetIntAttribute(ax::mojom::IntAttribute::kSetSize);
  }

  if (node_set_size_pos_in_set_info_map_.find(node.id()) !=
      node_set_size_pos_in_set_info_map_.end()) {
    // If item's id is in the cache, return stored SetSize value.
    return node_set_size_pos_in_set_info_map_[node.id()].set_size;
  }

  if (GetTreeUpdateInProgressState())
    return std::nullopt;

  // Only allow this to be called on nodes that can hold SetSize values, which
  // are defined in the ARIA spec. However, we allow set-like items to receive
  // SetSize values for internal purposes.
  if ((!node.IsOrderedSetItem() && !node.IsOrderedSet()) ||
      node.IsEmbeddedGroup()) {
    return std::nullopt;
  }

  // If |node| is an ordered set item-like, find its outerlying ordered set.
  // Otherwise, |node| is the ordered set.
  const AXNode* ordered_set = &node;
  if (node.IsOrderedSetItem())
    ordered_set = node.GetOrderedSet();

  if (!ordered_set)
    return std::nullopt;

  // For popup buttons that control a single element, inherit the controlled
  // item's SetSize. Skip this block if the popup button controls itself.
  if (node.GetRole() == ax::mojom::Role::kPopUpButton ||
      node.GetRole() == ax::mojom::Role::kComboBoxSelect) {
    const auto& controls_ids =
        node.GetIntListAttribute(ax::mojom::IntListAttribute::kControlsIds);
    if (controls_ids.size() == 1 && GetFromId(controls_ids[0]) &&
        controls_ids[0] != node.id()) {
      const AXNode& controlled_item = *GetFromId(controls_ids[0]);

      std::optional<int> controlled_item_set_size = GetSetSize(controlled_item);
      node_set_size_pos_in_set_info_map_[node.id()].set_size =
          controlled_item_set_size;
      return controlled_item_set_size;
    }

    // We want screen readers to announce buttons that pop up a menulist as
    // pop up buttons. That means exposing their role to kPopUpButton. But
    // for elements with the kPopUpButton role that aren't linked
    // to their popups (via aria-controls), the set size calculation returns 0.
    // <menulist>s aren't linked to their invoker buttons, and we don't want the
    // invoker buttons to have a setsize anyway, so just return null here,
    // making the <menulist>-invoking buttons have a setsize property at all.
    // Unlinked explicit popup buttons get caught here too, but exposing no
    // setsize for <button aria-haspopup="menu">button</button> seems fine.
    if (node.GetRole() == ax::mojom::Role::kPopUpButton) {
      node_set_size_pos_in_set_info_map_[node.id()].set_size = std::nullopt;
      return std::nullopt;
    }
  }

  // Compute, cache, then return.
  ComputeSetSizePosInSetAndCache(node, ordered_set);
  std::optional<int> set_size =
      node_set_size_pos_in_set_info_map_[node.id()].set_size;
  if (set_size.has_value() && set_size.value() < 0)
    return std::nullopt;

  return set_size;
}

AXSelection AXTree::GetSelection() const {
  // TODO(accessibility): do not create a selection object every time it's
  // requested. Either switch AXSelection to getters that computes selection
  // data upon request or provide an invalidation mechanism.
  return AXSelection(*this);
}

AXSelection AXTree::GetUnignoredSelection() const {
  return GetSelection().ToUnignoredSelection();
}

bool AXTree::GetTreeUpdateInProgressState() const {
  return tree_update_in_progress_;
}

void AXTree::SetTreeUpdateInProgressState(bool set_tree_update_value) {
  tree_update_in_progress_ = set_tree_update_value;
}

bool AXTree::HasPaginationSupport() const {
  return has_pagination_support_;
}

void AXTree::NotifyTreeManagerWillBeRemoved(AXTreeID previous_tree_id) {
  if (previous_tree_id == AXTreeIDUnknown())
    return;

  observers_.Notify(&AXTreeObserver::OnTreeManagerWillBeRemoved,
                    previous_tree_id);
}

void AXTree::RecordError(const AXTreeUpdateState& update_state,
                         std::string new_error,
                         bool is_fatal) {
  // Aggregate error with previous errors.
  if (!error_.empty())
    error_ = error_ + "\n";  // Add visual separation between errors.
  error_ = error_ + new_error;

#if defined(FUZZING_BUILD_MODE_UNSAFE_FOR_PRODUCTION)
  // Suppress fatal error logging in builds that target fuzzing, as fuzzers
  // generate invalid trees by design to shake out bugs.
  is_fatal = false;
#elif AX_FAIL_FAST_BUILD()
  // In fast-failing-builds, crash immediately with a full message, otherwise
  // rely on UnrecoverableAccessibilityError(), which will not crash until
  // multiple errors occur.
  // TODO(accessibility) Make AXTree errors fatal in Canary and Dev builds, as
  // they indicate fundamental problems in part of the engine. They are much
  // less frequent than in the past -- it should not be highimpact on users.
  is_fatal = true;
#endif

  std::string tree_str = TreeToString(root_, 0, false);
  std::string tree_update_str = update_state.pending_tree_update
                                    ->ToString(
                                        /*verbose=*/false)
                                    .substr(0, 1000);

  std::ostringstream verbose_error;
  verbose_error << new_error << "\n** Pending tree update **\n"
                << tree_update_str;
  if (update_state.moved_nodes_from_update &&
      !update_state.updated_node_ids.empty()) {
    // Entries in `pending_tree_update->nodes` may have been moved from by
    // `Unserialize(AXTreeUpdate&&)` before this error occurred; include the
    // applied node IDs here while keeping the `ax_tree_update` crash key
    // header intact.
    if (!tree_update_str.empty() && tree_update_str.back() != '\n') {
      verbose_error << "\n";
    }
    verbose_error << "** Updated node IDs **\n[";
    const size_t limit =
        std::min<size_t>(update_state.updated_node_ids.size(), 64);
    for (size_t i = 0; i < limit; ++i) {
      if (i > 0) {
        verbose_error << ",";
      }
      verbose_error << update_state.updated_node_ids[i];
    }
    if (update_state.updated_node_ids.size() > limit) {
      verbose_error << ",...(" << update_state.updated_node_ids.size()
                    << " total)";
    }
    verbose_error << "]\n";
  }
  verbose_error << "** Root **\n"
                << root() << "\n** AXTreeData **\n"
                << data_.ToString() + "\n** AXTree **\n"
                << tree_str.substr(0, 2000);

  LOG_IF(FATAL, is_fatal) << verbose_error.str();

  // If this is the first error, will dump without crashing in
  // RenderFrameHostImpl::AccessibilityFatalError().
  static auto* const ax_tree_error_key = base::debug::AllocateCrashKeyString(
      "ax_tree_error", base::debug::CrashKeySize::Size256);
  static auto* const ax_tree_update_key = base::debug::AllocateCrashKeyString(
      "ax_tree_update", base::debug::CrashKeySize::Size256);
  static auto* const ax_tree_key = base::debug::AllocateCrashKeyString(
      "ax_tree", base::debug::CrashKeySize::Size256);
  static auto* const ax_tree_data_key = base::debug::AllocateCrashKeyString(
      "ax_tree_data", base::debug::CrashKeySize::Size256);

  // Log additional crash keys so we can debug bad tree updates.
  base::debug::SetCrashKeyString(ax_tree_error_key, new_error);
  base::debug::SetCrashKeyString(ax_tree_update_key, tree_update_str);
  base::debug::SetCrashKeyString(ax_tree_key, tree_str);
  base::debug::SetCrashKeyString(ax_tree_data_key, data_.ToString());
  LOG(ERROR) << verbose_error.str();
}

}  // namespace ui
