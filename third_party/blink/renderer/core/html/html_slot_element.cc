/*
 * Copyright (C) 2015 Google Inc. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are
 * met:
 *
 *     * Redistributions of source code must retain the above copyright
 * notice, this list of conditions and the following disclaimer.
 *     * Redistributions in binary form must reproduce the above
 * copyright notice, this list of conditions and the following disclaimer
 * in the documentation and/or other materials provided with the
 * distribution.
 *     * Neither the name of Google Inc. nor the names of its
 * contributors may be used to endorse or promote products derived from
 * this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
 * "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
 * LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
 * A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
 * OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
 * SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
 * LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
 * DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
 * THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "third_party/blink/renderer/core/html/html_slot_element.h"

#include <algorithm>
#include <ranges>

#include "base/check.h"
#include "base/no_destructor.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_assigned_nodes_options.h"
#include "third_party/blink/renderer/core/css/style_change_reason.h"
#include "third_party/blink/renderer/core/css/style_engine.h"
#include "third_party/blink/renderer/core/dom/events/event.h"
#include "third_party/blink/renderer/core/dom/flat_tree_node_data.h"
#include "third_party/blink/renderer/core/dom/mutation_observer.h"
#include "third_party/blink/renderer/core/dom/node_traversal.h"
#include "third_party/blink/renderer/core/dom/shadow_root.h"
#include "third_party/blink/renderer/core/dom/slot_assignment.h"
#include "third_party/blink/renderer/core/dom/slot_assignment_recalc_in_progress_scope.h"
#include "third_party/blink/renderer/core/dom/text.h"
#include "third_party/blink/renderer/core/dom/whitespace_attacher.h"
#include "third_party/blink/renderer/core/frame/web_feature.h"
#include "third_party/blink/renderer/core/html_names.h"
#include "third_party/blink/renderer/core/layout/layout_object.h"
#include "third_party/blink/renderer/core/probe/core_probes.h"
#include "third_party/blink/renderer/core/style/computed_style.h"
#include "third_party/blink/renderer/platform/instrumentation/use_counter.h"
#include "third_party/blink/renderer/platform/runtime_enabled_features.h"
#include "third_party/blink/renderer/platform/wtf/wtf.h"

namespace blink {

namespace {
constexpr wtf_size_t kLCSTableSizeLimit = 16;

// Returns the LayoutObject that assigned children of `slot` are parented under
// (either `slot`'s own LayoutObject or, for a display:contents slot, its
// nearest layout-bearing flat-tree ancestor), without triggering slot
// assignment recalc.
LayoutObject* LayoutContainerForSlotChildren(const HTMLSlotElement& slot) {
  for (const Element* current = &slot; current;
       current = current->IsChildOfShadowHost()
                     ? current->AssignedSlotWithoutRecalc()
                     : current->ParentOrShadowHostElement()) {
    if (LayoutObject* layout_object = current->GetLayoutObject()) {
      return layout_object;
    }
    if (!current->HasDisplayContentsStyle()) {
      return nullptr;
    }
  }
  return nullptr;
}

}  // namespace

HTMLSlotElement::HTMLSlotElement(Document& document)
    : HTMLElement(html_names::kSlotTag, document) {
  UseCounter::Count(document, WebFeature::kHTMLSlotElement);
}

// static
AtomicString HTMLSlotElement::NormalizeSlotName(const AtomicString& name) {
  return (name.IsNull() || name.empty()) ? g_empty_atom : name;
}

const HeapVector<Member<Node>>& HTMLSlotElement::AssignedNodes() const {
  if (!SupportsAssignment()) {
    CHECK(assigned_nodes_.empty());
    return assigned_nodes_;
  }
  ShadowRoot* root = ContainingShadowRoot();
  if (!root->HasSlotAssignment()) {
    CHECK(assigned_nodes_.empty());
    return assigned_nodes_;
  }
  SlotAssignmentRecalcInProgressScope::ReportViolationIf(
      SlotAssignmentRecalcInProgressScope::IsFlatTreeTraversalForbidden(),
      SlotAssignmentInvariant::kNoFlatTreeAccessWhileForbidden);
  root->GetSlotAssignment().RecalcAssignment();
  return assigned_nodes_;
}

namespace {

HeapVector<Member<Node>> CollectFlattenedAssignedNodes(
    const HTMLSlotElement& slot) {
  DCHECK(slot.SupportsAssignment());

  // Copy the array - code inside the loop can modify assigned nodes.
  const HeapVector<Member<Node>> assigned_nodes = slot.AssignedNodes();
  HeapVector<Member<Node>> nodes;
  if (assigned_nodes.empty()) {
    // Fallback contents.
    for (auto& child : NodeTraversal::ChildrenOf(slot)) {
      if (!child.IsSlotable())
        continue;
      if (auto* child_slot = ToHTMLSlotElementIfSupportsAssignmentOrNull(child))
        nodes.append_range(CollectFlattenedAssignedNodes(*child_slot));
      else
        nodes.push_back(child);
    }
  } else {
    for (auto& node : assigned_nodes) {
      DCHECK(node->IsSlotable());
      if (auto* assigned_node_slot =
              ToHTMLSlotElementIfSupportsAssignmentOrNull(*node))
        nodes.append_range(CollectFlattenedAssignedNodes(*assigned_node_slot));
      else
        nodes.push_back(node);
    }
  }
  return nodes;
}

}  // namespace

bool HTMLSlotElement::HasFlattenedAssignedNodesNoRecalc() const {
  if (!SupportsAssignment()) {
    DCHECK(assigned_nodes_.empty());
    return false;
  }

  auto has_flattened = [](const Node& node) -> bool {
    if (auto* slot = ToHTMLSlotElementIfSupportsAssignmentOrNull(node)) {
      return slot->HasFlattenedAssignedNodesNoRecalc();
    }
    return true;
  };

  if (assigned_nodes_.empty()) {
    for (auto& child : NodeTraversal::ChildrenOf(*this)) {
      if (child.IsSlotable() && has_flattened(child)) {
        return true;
      }
    }
    return false;
  }

  for (auto& node : assigned_nodes_) {
    DCHECK(node->IsSlotable());
    if (has_flattened(*node)) {
      return true;
    }
  }
  return false;
}

const HeapVector<Member<Node>> HTMLSlotElement::FlattenedAssignedNodes() {
  if (!SupportsAssignment()) {
    DCHECK(assigned_nodes_.empty());
    return assigned_nodes_;
  }
  return CollectFlattenedAssignedNodes(*this);
}

const HeapVector<Member<Node>> HTMLSlotElement::AssignedNodesForBinding(
    const AssignedNodesOptions* options) {
  if (options->hasFlatten() && options->flatten())
    return FlattenedAssignedNodes();
  return AssignedNodes();
}

const HeapVector<Member<Element>> HTMLSlotElement::AssignedElementsForBinding(
    const AssignedNodesOptions* options) {
  HeapVector<Member<Element>> elements;
  for (auto& node : AssignedNodesForBinding(options)) {
    if (auto* element = DynamicTo<Element>(node.Get()))
      elements.push_back(*element);
  }
  return elements;
}

void HTMLSlotElement::assign(HeapVector<Member<V8UnionElementOrText>>& js_nodes,
                             ExceptionState&) {
  UseCounter::Count(GetDocument(), WebFeature::kSlotAssignNode);
  if (js_nodes.empty() && manually_assigned_nodes_.empty())
    return;

  HeapVector<Member<Node>> nodes;
  for (V8UnionElementOrText* union_node : js_nodes) {
    Node* node = nullptr;
    switch (union_node->GetContentType()) {
      case V8UnionElementOrText::ContentType::kText:
        node = union_node->GetAsText();
        break;
      case V8UnionElementOrText::ContentType::kElement:
        node = union_node->GetAsElement();
        break;
    }
    nodes.push_back(*node);
  }
  Assign(nodes);
}

void HTMLSlotElement::Assign(const HeapVector<Member<Node>>& nodes) {
  if (nodes.empty() && manually_assigned_nodes_.empty())
    return;

  // A slottable's manual slot assignment on Node (`ManuallyAssignedSlot()`)
  // tracks imperative author slot assignment via `HTMLSlotElement.assign()`.
  // User-agent shadow roots (`<details>`, `<select>`, `<optgroup>`) use
  // `SetManuallyAssignedNodesForRecalc()` during `ManuallyAssignSlots()`
  // instead. If `Assign()` is called on a user-agent slot, it must not
  // overwrite or clear an author `<slot>`'s manual assignment for a node.
  const bool is_user_agent_slot = IsInUserAgentShadowRoot();

  bool updated = false;
  HeapHashSet<Member<HTMLSlotElement>> changed_slots;
  HeapLinkedHashSet<WeakMember<Node>> added_nodes;
  for (Node* node : nodes) {
    added_nodes.insert(node);
    if (!is_user_agent_slot) {
      if (auto* previous_slot = node->ManuallyAssignedSlot()) {
        if (previous_slot == this) {
          continue;
        }
        previous_slot->manually_assigned_nodes_.erase(node);
        if (previous_slot->SupportsAssignment()) {
          changed_slots.insert(previous_slot);
        }
      }
      updated = true;
      node->SetManuallyAssignedSlot(this);
    } else if (!manually_assigned_nodes_.Contains(node)) {
      updated = true;
    }
  }

  static_assert(std::ranges::sized_range<decltype(added_nodes)>);
  static_assert(std::ranges::sized_range<decltype(manually_assigned_nodes_)>);
  updated =
      updated || !std::ranges::equal(added_nodes, manually_assigned_nodes_);

  ShadowRoot* shadow_root = ContainingShadowRoot();
  if (updated) {
    if (!is_user_agent_slot) {
      for (Node* node : manually_assigned_nodes_) {
        if (!added_nodes.Contains(node)) {
          node->SetManuallyAssignedSlot(nullptr);
        }
      }
    }
    manually_assigned_nodes_.Swap(added_nodes);
    // The slot might not be located in a shadow root yet.
    if (shadow_root) {
      SetShadowRootNeedsAssignmentRecalc();
      changed_slots.insert(this);
    }
  }

  if (!changed_slots.empty()) {
    if (shadow_root) {
      for (HTMLSlotElement& slot :
           Traversal<HTMLSlotElement>::DescendantsOf(*shadow_root)) {
        if (changed_slots.Take(&slot)) {
          slot.DidSlotChange(SlotChangeType::kSignalSlotChangeEvent);
        }
      }
    }
    // A previous slot may belong to a different shadow tree than `this`, or
    // `this` may not be in a shadow tree at all. Such slots are not reached
    // by the traversal above; signal them here.
    for (HTMLSlotElement* slot : changed_slots) {
      slot->DidSlotChange(SlotChangeType::kSignalSlotChangeEvent);
    }
  }
}

void HTMLSlotElement::Assign(Node* node) {
  VectorOf<Node> nodes;
  if (node) {
    nodes.push_back(node);
  }
  Assign(nodes);
}

void HTMLSlotElement::SetManuallyAssignedNodesForRecalc(
    const HeapVector<Member<Node>>& nodes) {
  DCHECK(IsInUserAgentShadowRoot());
  DCHECK(ContainingShadowRoot()->IsManualSlotting());
  HeapLinkedHashSet<WeakMember<Node>> new_nodes;
  for (Node* node : nodes) {
    new_nodes.insert(node);
  }
  static_assert(std::ranges::sized_range<decltype(new_nodes)>);
  static_assert(std::ranges::sized_range<decltype(manually_assigned_nodes_)>);
  bool changed = !std::ranges::equal(new_nodes, manually_assigned_nodes_);
  if (!changed) {
    return;
  }
  manually_assigned_nodes_.Swap(new_nodes);
  has_slotted_invalidation_pending_ = true;
}

void HTMLSlotElement::SetManuallyAssignedNodesForRecalc(Node* node) {
  VectorOf<Node> nodes;
  if (node) {
    nodes.push_back(node);
  }
  SetManuallyAssignedNodesForRecalc(nodes);
}

void HTMLSlotElement::AppendAssignedNode(Node& host_child) {
  DCHECK(host_child.IsSlotable());
  assigned_nodes_.push_back(&host_child);
}

void HTMLSlotElement::ClearAssignedNodes() {
  assigned_nodes_.clear();
}

void HTMLSlotElement::ClearAssignedNodesAndFlatTreeChildren() {
  const bool should_mark_for_subtree_recalc = IsInAtomicMoveSubtree();
  for (Node* node : assigned_nodes_) {
    if (FlatTreeNodeData* data = node->GetFlatTreeNodeData();
        data && data->AssignedSlot() == this) {
      data->Clear();
      // Atomic moves retain ComputedStyle on assigned nodes while clearing
      // their slot here. Mark them for subtree recalc so reassignment to
      // another slot applies any changes blocked by an ancestor display lock.
      if (should_mark_for_subtree_recalc) {
        if (auto* element = DynamicTo<Element>(node);
            element && element->GetComputedStyle()) {
          element->SetNeedsStyleRecalc(
              kSubtreeStyleChange, StyleChangeReasonForTracing::Create(
                                       style_change_reason::kFlatTreeChange));
        }
      }
    }
  }
  ClearAssignedNodes();
  flat_tree_children_.clear();
  fallback_children_changed_ = true;
}

void HTMLSlotElement::UpdateFlatTreeNodeDataForAssignedNodes(
    SlotRecalcSideEffects& side_effects) {
  Node* previous = nullptr;
  for (auto& current : assigned_nodes_) {
    bool mark_parent_slot_changed = false;
    if (FlatTreeNodeData* node_data = current->GetFlatTreeNodeData()) {
      // This invalidation is covering the case where the node did not
      // change assignment, but between the assignment recalcs:
      //
      // 1. The node was removed from the host.
      // 2. The node was inserted into a different parent.
      // 3. The node was then re-inserted into the original host.
      //
      // In this case the AssignedSlot() and ComputedStyle and were cleared,
      // which means the node still needs to be marked for style recalc, but
      // the diffing in RecalcFlatTreeChildren() can not detect this.
      mark_parent_slot_changed = !node_data->AssignedSlot();
    }
    FlatTreeNodeData& flat_tree_node_data = current->EnsureFlatTreeNodeData();
    flat_tree_node_data.SetAssignedSlot(this);
    flat_tree_node_data.SetPreviousInAssignedNodes(previous);
    if (previous) {
      DCHECK(previous->GetFlatTreeNodeData());
      previous->GetFlatTreeNodeData()->SetNextInAssignedNodes(current);
    }
    previous = current;
    if (mark_parent_slot_changed) {
      side_effects.nodes_needing_parent_slot_changed.insert(current);
    }
  }
  if (previous) {
    DCHECK(previous->GetFlatTreeNodeData());
    previous->GetFlatTreeNodeData()->SetNextInAssignedNodes(nullptr);
  }
}

void HTMLSlotElement::MarkAssignedNodesForDisplayLockDetachCheck() {
  // If an assigned node is now under a display locked subtree and its layout is
  // in 'forced reattach' mode, it means that this node potentially changed
  // slots into a display locked subtree.  We would normally update its layout
  // tree during a layout tree update phase, but that is skipped in display
  // locked subtrees. In order to avoid a corrupt layout tree as a result, we
  // need to detach the node's layout tree.  We don't know authoritatively
  // whether this slot is in a display-locked subtree until style recalc, so we
  // register the assigned nodes to be reexamined at that time.
  StyleEngine& style_engine = GetDocument().GetStyleEngine();
  for (auto& current : assigned_nodes_) {
    if (current->GetForceReattachLayoutTree()) {
      style_engine.AddFlatTreeMovedNode(*current);
    }
  }
}

void HTMLSlotElement::RecalcFlatTreeChildren(
    SlotRecalcSideEffects& side_effects) {
  DCHECK(SupportsAssignment());

  if (!side_effects.initialized) {
    side_effects.initialized = true;
    CHECK(side_effects.old_flat_tree_children.empty());
    side_effects.old_flat_tree_children.swap(flat_tree_children_);
    side_effects.old_children_were_fallback = flat_tree_children_are_fallback_;
  } else {
    flat_tree_children_.clear();
  }

  const bool new_children_are_fallback = assigned_nodes_.empty();
  if (new_children_are_fallback) {
    // Use children as fallback
    for (auto& child : NodeTraversal::ChildrenOf(*this)) {
      if (child.IsSlotable()) {
        flat_tree_children_.push_back(child);
      }
    }
  } else {
    // Fallback nodes are detached by ApplyRecalcSideEffects().
    flat_tree_children_ = assigned_nodes_;
  }

  const bool switched_between_assignment_and_fallback =
      flat_tree_children_are_fallback_ != new_children_are_fallback;
  flat_tree_children_are_fallback_ = new_children_are_fallback;
  // Children of a slot with assigned nodes are inactive fallback content, and
  // must not have layout objects. They were detached when the slot switched
  // to assigned nodes, so they only need to be detached again if they may
  // have been attached since then (see fallback_children_changed_).
  side_effects.detach_fallback_children =
      !new_children_are_fallback &&
      (side_effects.detach_fallback_children ||
       switched_between_assignment_and_fallback || fallback_children_changed_);
  fallback_children_changed_ = false;
}

void HTMLSlotElement::DidRecalcAssignedNodes(
    SlotRecalcSideEffects& side_effects) {
  UpdateFlatTreeNodeDataForAssignedNodes(side_effects);
  RecalcFlatTreeChildren(side_effects);
}

void HTMLSlotElement::ApplyRecalcSideEffects(
    const SlotRecalcSideEffects& side_effects,
    bool display_locked_subtree) {
  if (has_slotted_invalidation_pending_) {
    has_slotted_invalidation_pending_ = false;
    PseudoStateChanged(CSSSelector::kPseudoHasSlotted);
  }
  Element* host = OwnerShadowHost();
  for (Node* node : side_effects.nodes_needing_parent_slot_changed) {
    if (node->parentNode() == host &&
        node->AssignedSlotWithoutRecalc() == this) {
      node->ParentSlotChanged();
    }
  }
  if (side_effects.detach_fallback_children &&
      !flat_tree_children_are_fallback_) {
    for (auto& child : NodeTraversal::ChildrenOf(*this)) {
      // Detach fallback nodes. Host children which are no longer slotted are
      // detached by SlotAssignment.
      if (child.IsSlotable()) {
        child.RemovedFromFlatTree();
      }
    }
  }
  const bool switched_between_assignment_and_fallback =
      side_effects.old_children_were_fallback !=
      flat_tree_children_are_fallback_;
  NotifySlottedNodesOfFlatTreeChange(side_effects.old_flat_tree_children,
                                     flat_tree_children_,
                                     switched_between_assignment_and_fallback);
  if (display_locked_subtree) {
    MarkAssignedNodesForDisplayLockDetachCheck();
  }
}

void HTMLSlotElement::DispatchSlotChangeEvent() {
  DCHECK(!IsInUserAgentShadowRoot() ||
         ContainingShadowRoot()->IsNamedSlotting());
  Event* event = Event::CreateBubble(event_type_names::kSlotchange);
  event->SetTarget(this);
  DispatchScopedEvent(*event);
}

AtomicString HTMLSlotElement::GetName() const {
  return NormalizeSlotName(FastGetAttribute(html_names::kNameAttr));
}

void HTMLSlotElement::AttachLayoutTreeForSlotChildren(AttachContext& context) {
  // Defensive copy to prevent UAF from sync recalc. See crbug.com/520167277.
  const HeapVector<Member<Node>> flat_tree_children = flat_tree_children_;
  for (Node* child : flat_tree_children) {
    child->AttachLayoutTree(context);
  }
}

void HTMLSlotElement::DetachLayoutTree(DetachReason reason) {
  DetachReason assigned_reason = reason;
  if (reason == DetachReason::kAtomicMove &&
      GetDocument().StatePreservingAtomicMoveBetweenTrees()) {
    DCHECK(RuntimeEnabledFeatures::MoveBeforeEagerDetachLayoutTreeEnabled());
    Element* host = OwnerShadowHost();
    if (host && !host->IsInAtomicMoveSubtree()) {
      // Moving a <slot> out of a shadow tree whose host is staying behind
      // removes its assigned nodes from the flat tree, so detach them as a full
      // removal rather than preserving state. Slots inside a moved nested
      // shadow host move together with their assigned nodes, so preserve state
      // with `kAtomicMove`.
      assigned_reason = DetachReason::kRemove;
    }
  }
  DetachAssignedNodesLayoutTree(assigned_reason);
  HTMLElement::DetachLayoutTree(reason);
}

void HTMLSlotElement::DetachAssignedNodesLayoutTree(DetachReason reason) {
  if (SupportsAssignment()) {
    auto* host = OwnerShadowHost();
    // Defensive copy to prevent UAF from sync recalc. See crbug.com/497830330.
    const HeapVector<Member<Node>> flat_tree_children = assigned_nodes_;
    for (auto& node : flat_tree_children) {
      // Don't detach the assigned node if the node is no longer a child of the
      // host.
      //
      // 1. It's no long a direct flat-tree child of this slot.
      // 2. It was already detached when removed from the host.
      // 3. It might already have been inserted in a different part of the DOM,
      //    or a new document tree and been attached.
      // 4. It might have been marked style-dirty in its new location and
      //    calling DetachLayoutTree here would have incorrectly cleared those
      //    dirty bits.
      if (host == node->parentNode()) {
        node->DetachLayoutTree(reason);
      }
    }
    // If pass 1 ran lazily without pass 2 yet, nodes that were previously
    // assigned to this slot may still have layout objects parented under this
    // slot's LayoutObject. Detach them before this slot's LayoutObject is
    // destroyed.
    if (ShadowRoot* root = ContainingShadowRoot();
        root && root->HasSlotAssignment()) {
      if (const SlotRecalcSideEffects* side_effects =
              root->GetSlotAssignment().PendingSideEffectsForSlot(*this);
          side_effects && !side_effects->old_children_were_fallback) {
        const HeapVector<Member<Node>> old_assigned =
            side_effects->old_flat_tree_children;
        for (auto& node : old_assigned) {
          if (host == node->parentNode()) {
            node->DetachLayoutTree(reason);
          }
        }
      }
    }
    // If `assigned_nodes_` was cleared during a state-preserving move (for
    // example, moving the host while slot assignment was dirty, or moving this
    // slot within the same shadow tree), unassigned light-DOM children of
    // `host` may still have LayoutObjects parented under this slot's
    // LayoutObject (or, for a display:contents slot, under its nearest layout
    // ancestor). Check that layout-tree parenting relationship explicitly
    // before detaching so unrelated children under other slots/wrappers are
    // left untouched. For display:contents children (which have no
    // LayoutObject of their own, though their descendants may even on
    // reattach), detach unconditionally rather than
    // walking their descendants. Note that if two display:contents slots share
    // the same layout container and both lost their `assigned_nodes_`, this
    // can also detach unassigned children from the sibling slot, which is safe.
    if (assigned_nodes_.empty() && host) {
      if (LayoutObject* slot_layout_container =
              LayoutContainerForSlotChildren(*this)) {
        for (Node& child : NodeTraversal::ChildrenOf(*host)) {
          if (!child.IsSlotable() || child.AssignedSlotWithoutRecalc() ||
              child.GetDocument() != GetDocument()) {
            continue;
          }
          const auto* child_element = DynamicTo<Element>(child);
          const bool has_display_contents =
              child_element && child_element->HasDisplayContentsStyle();
          const LayoutObject* child_layout_object = child.GetLayoutObject();
          if (has_display_contents ||
              (child_layout_object &&
               child_layout_object->IsDescendantOf(slot_layout_container))) {
            child.DetachLayoutTree(reason);
          }
        }
      }
    }
  }
}

void HTMLSlotElement::RebuildDistributedChildrenLayoutTrees(
    WhitespaceAttacher& whitespace_attacher) {
  DCHECK(SupportsAssignment());

  // This loop traverses the nodes from right to left for the same reason as the
  // one described in ContainerNode::RebuildChildrenLayoutTrees().
  // Defensive copy to prevent UAF from sync recalc. See crbug.com/520167277.
  const HeapVector<Member<Node>> flat_tree_children = flat_tree_children_;
  for (const auto& child : std::views::reverse(flat_tree_children)) {
    RebuildLayoutTreeForChild(child, whitespace_attacher);
  }
}

void HTMLSlotElement::AttributeChanged(
    const AttributeModificationParams& params) {
  if (params.name == html_names::kNameAttr) {
    if (ShadowRoot* root = ContainingShadowRoot()) {
      if (params.old_value != params.new_value) {
        root->GetSlotAssignment().DidRenameSlot(
            NormalizeSlotName(params.old_value), *this);
      }
    }
  }
  HTMLElement::AttributeChanged(params);
}

// When the result of `SupportsAssignment()` changes, the behavior of a
// <slot> element for ancestors with dir=auto changes.
void HTMLSlotElement::UpdateDirAutoAncestorsForSupportsAssignmentChange() {
  if (SelfOrAncestorHasDirAutoAttribute()) {
    UpdateAncestorWithDirAuto(UpdateAncestorTraversal::ExcludeSelf);
  }
}

Node::InsertionNotificationRequest HTMLSlotElement::InsertedInto(
    ContainerNode& insertion_point) {
  HTMLElement::InsertedInto(insertion_point);
  UpdateDirAutoAncestorsForSupportsAssignmentChange();
  if (SupportsAssignment()) {
    ShadowRoot* root = ContainingShadowRoot();
    DCHECK(root);
    if (root == insertion_point.ContainingShadowRoot()) {
      // This slot is inserted into the same tree of |insertion_point|
      root->DidAddSlot(*this);
    } else if (insertion_point.isConnected() &&
               root->NeedsSlotAssignmentRecalc()) {
      // Even when a slot and its containing shadow root is removed together
      // and inserted together again, the slot's cached assigned nodes can be
      // stale if the NeedsSlotAssignmentRecalc flag is set, and it may cause
      // infinite recursion in DetachLayoutTree() when one of the stale node
      // is a shadow-including ancestor of this slot by making a circular
      // reference. Clear the cache here to avoid the situation.
      // See http://crbug.com/849599 for details.
      ClearAssignedNodesAndFlatTreeChildren();
    }
  }
  return kInsertionDone;
}

void HTMLSlotElement::RemovedFrom(ContainerNode& insertion_point) {
  // `removedFrom` is called after the node is removed from the tree.
  // That means:
  // 1. If this slot is still in a tree scope, it means the slot has been in a
  //    shadow tree. An inclusive shadow-including ancestor of the shadow host
  //    was originally removed from its parent. See slot s2 below.
  // 2. Or (this slot is not in a tree scope), this slot's inclusive
  //    ancestor was orginally removed from its parent (== insertion point).
  //    This slot and the originally removed node was in the same tree before
  //    removal. See slot s1 below.

  // For example, given the following trees, (srN: = shadow root, sN: = slot)
  // a
  // |- b --sr1
  // |- c   |--d
  //           |- e-----sr2
  //              |- s1 |--f
  //                    |--s2

  // If we call 'e.remove()', then:
  // - For slot s1, s1.removedFrom(d) is called.
  // - For slot s2, s2.removedFrom(d) is called.

  // ContainingShadowRoot() is okay to use here because 1) It doesn't use
  // kIsInShadowTreeFlag flag, and 2) TreeScope has been already updated for the
  // slot.
  if (ShadowRoot* shadow_root = ContainingShadowRoot()) {
    // In this case, the shadow host (or its shadow-inclusive ancestor) was
    // removed originally. In the above example, (this slot == s2) and
    // (shadow_root == sr2). The shadow tree (sr2)'s structure didn't change at
    // all.
    if (shadow_root->NeedsSlotAssignmentRecalc()) {
      // Clear |assigned_nodes_| here, so that the referenced node can get
      // garbage collected if they no longer needed. See also InsertedInto()'s
      // comment for cases that stale |assigned_nodes| can be problematic.
      ClearAssignedNodesAndFlatTreeChildren();
    } else {
      // We don't need to clear |assigned_nodes_| here. That's an important
      // optimization.
    }
  } else if (insertion_point.IsInShadowTree()) {
    // This slot was in a shadow tree and got disconnected from the shadow tree.
    // In the above example, (this slot == s1), (insertion point == d)
    // and (insertion_point->ContainingShadowRoot == sr1).
    insertion_point.ContainingShadowRoot()->GetSlotAssignment().DidRemoveSlot(
        *this);
    ClearAssignedNodesAndFlatTreeChildren();
  } else {
    DCHECK(assigned_nodes_.empty());
  }

  UpdateDirAutoAncestorsForSupportsAssignmentChange();
  HTMLElement::RemovedFrom(insertion_point);
}

void HTMLSlotElement::RecalcStyleForSlotChildren(
    const StyleRecalcChange change,
    const StyleRecalcContext& style_recalc_context) {
  // Defensive copy to prevent UAF from sync recalc. See crbug.com/520167277.
  const HeapVector<Member<Node>> flat_tree_children = flat_tree_children_;
  for (auto& node : flat_tree_children) {
    if (!change.TraverseChild(*node))
      continue;
    if (auto* element = DynamicTo<Element>(node.Get()))
      element->RecalcStyle(change, style_recalc_context);
    else if (auto* text_node = DynamicTo<Text>(node.Get()))
      text_node->RecalcTextStyle(change);
  }
}

void HTMLSlotElement::NotifySlottedNodesOfFlatTreeChangeByDynamicProgramming(
    const HeapVector<Member<Node>>& old_slotted,
    const HeapVector<Member<Node>>& new_slotted) {
  // Use dynamic programming to minimize the number of nodes being reattached.
  using LCSTable =
      Vector<LCSArray<wtf_size_t, kLCSTableSizeLimit>, kLCSTableSizeLimit>;
  using Backtrack = std::pair<wtf_size_t, wtf_size_t>;
  using BacktrackTable =
      Vector<LCSArray<Backtrack, kLCSTableSizeLimit>, kLCSTableSizeLimit>;

  DCHECK(IsMainThread());
  static base::NoDestructor<LCSTable> lcs_table(kLCSTableSizeLimit);
  static base::NoDestructor<BacktrackTable> backtrack_table(kLCSTableSizeLimit);

  FillLongestCommonSubsequenceDynamicProgrammingTable(
      old_slotted, new_slotted, *lcs_table, *backtrack_table);

  wtf_size_t r = old_slotted.size();
  wtf_size_t c = new_slotted.size();
  while (r > 0 && c > 0) {
    Backtrack backtrack = (*backtrack_table)[r][c];
    if (backtrack == std::make_pair(r - 1, c - 1)) {
      DCHECK_EQ(old_slotted[r - 1], new_slotted[c - 1]);
    } else if (backtrack == std::make_pair(r, c - 1)) {
      new_slotted[c - 1]->ParentSlotChanged();
    }
    std::tie(r, c) = backtrack;
  }
  if (c > 0) {
    for (wtf_size_t i = 0; i < c; ++i)
      new_slotted[i]->ParentSlotChanged();
  }
}

void HTMLSlotElement::NotifySlottedNodesOfFlatTreeChange(
    const HeapVector<Member<Node>>& old_slotted,
    const HeapVector<Member<Node>>& new_slotted,
    bool switched_between_assignment_and_fallback) {
  // If we previously used fallback content but now use assigned nodes, or
  // vice versa, then all nodes need to be notified.
  if (switched_between_assignment_and_fallback) {
    probe::DidPerformSlotDistribution(this);
    for (const auto& node : new_slotted) {
      node->ParentSlotChanged();
    }
    return;
  }

  if (old_slotted == new_slotted)
    return;
  probe::DidPerformSlotDistribution(this);

  // It is very important to minimize the number of reattaching nodes in
  // |new_assigned_nodes| here. The following *works*, in terms of the
  // correctness of the rendering,
  //
  // for (auto& node: new_slotted) {
  //   node->ParentSlotChanged();
  // }
  //
  // However, reattaching all ndoes is not good in terms of performance.
  // Reattach is very expensive operation.
  //
  // A possible approach is: Find the Longest Commons Subsequence (LCS) between
  // |old_slotted| and |new_slotted|, and reattach nodes in |new_slotted| which
  // LCS does not include.
  //
  // Note that a relative order between nodes which are not reattached should be
  // preserved in old and new. For example,
  //
  // - old: [1, 4, 2, 3]
  // - new: [3, 1, 2]
  //
  // This case, we must reattach 3 here, as the best possible solution.  If we
  // don't reattach 3, 3's LayoutObject will have an invalid next sibling
  // pointer.  We don't have any chance to update their sibling pointers (3's
  // next and 1's previous).  Sibling pointers between 1 and 2 are correctly
  // updated when we reattach 4, which is done in another code path.
  if (old_slotted.size() + 1 > kLCSTableSizeLimit ||
      new_slotted.size() + 1 > kLCSTableSizeLimit) {
    // Since DP takes O(N^2), we don't use DP if the size is larger than the
    // pre-defined limit.
    NotifySlottedNodesOfFlatTreeChangeNaive(old_slotted, new_slotted);
  } else {
    NotifySlottedNodesOfFlatTreeChangeByDynamicProgramming(old_slotted,
                                                           new_slotted);
  }
}

void HTMLSlotElement::DidSlotChangeAfterRemovedFromShadowTree() {
  DCHECK(!ContainingShadowRoot());
  EnqueueSlotChangeEvent();
  CheckSlotChange(SlotChangeType::kNestedSlotChange);
}

void HTMLSlotElement::DidSlotChangeAfterRenaming() {
  DCHECK(SupportsAssignment());
  EnqueueSlotChangeEvent();
  SetShadowRootNeedsAssignmentRecalc();
  CheckSlotChange(SlotChangeType::kNestedSlotChange);
}

void HTMLSlotElement::NotifySlottedNodesOfFlatTreeChangeNaive(
    const HeapVector<Member<Node>>& old_assigned_nodes,
    const HeapVector<Member<Node>>& new_assigned_nodes) {
  // Use O(N) naive greedy algorithm to find a *suboptimal* longest common
  // subsequence (LCS), and reattach nodes which are not in suboptimal LCS.  We
  // run a greedy algorithm twice in both directions (scan forward and scan
  // backward), and use the better result.  Though this greedy algorithm is not
  // perfect, it works well in some common cases, such as:

  // Inserting a node:
  // old assigned nodes: [a, b ...., z]
  // new assigned nodes: [a, b ...., z, A]
  // => The algorithm reattaches only node |A|.

  // Removing a node:
  // - old assigned nodes: [a, b, ..., m, n, o, ..., z]
  // - new assigned nodes: [a, b, ..., m, o, ... , z]
  // => The algorithm does not reattach any node.

  // Moving a node:
  // - old assigned nodes: [a, b, ..., z]
  // - new assigned nodes: [b, ..., z, a]
  // => The algorithm reattaches only node |a|.

  // Swapping the first node and the last node
  // - old assigned nodes: [a, b, ..., y, z]
  // - new assigned nodes: [z, b, ..., y, a]
  // => Ideally, we should reattach only |a| and |z|, however, the algorithm
  // does not work well here, reattaching [a, b, ...., y] (or [b, ... y, z]).
  // We could reconsider to support this case if a compelling case arises.

  // TODO(hayato): Consider to write an unit test for the algorithm.  We
  // probably want to make the algorithm templatized so we can test it
  // easily.  Like, Vec<T> greedy_suboptimal_lcs(Vec<T> old, Vec<T> new)

  HeapHashMap<Member<Node>, wtf_size_t> old_index_map;
  for (wtf_size_t i = 0; i < old_assigned_nodes.size(); ++i) {
    old_index_map.insert(old_assigned_nodes[i], i);
  }

  // Scan forward
  HeapVector<Member<Node>> forward_result;

  wtf_size_t i = 0;
  wtf_size_t j = 0;

  while (i < old_assigned_nodes.size() && j < new_assigned_nodes.size()) {
    auto& new_node = new_assigned_nodes[j];
    if (old_assigned_nodes[i] == new_node) {
      ++i;
      ++j;
      continue;
    }
    if (auto it = old_index_map.find(new_node);
        it != old_index_map.end()) {
      wtf_size_t old_index = it->value;
      if (old_index > i) {
        i = old_index + 1;
        ++j;
        continue;
      }
    }
    forward_result.push_back(new_node);
    ++j;
  }

  for (; j < new_assigned_nodes.size(); ++j) {
    forward_result.push_back(new_assigned_nodes[j]);
  }

  // Scan backward
  HeapVector<Member<Node>> backward_result;

  i = old_assigned_nodes.size();
  j = new_assigned_nodes.size();

  while (i > 0 && j > 0) {
    auto& new_node = new_assigned_nodes[j - 1];
    if (old_assigned_nodes[i - 1] == new_node) {
      --i;
      --j;
      continue;
    }
    if (auto it = old_index_map.find(new_node);
        it != old_index_map.end()) {
      wtf_size_t old_index = it->value;
      if (old_index < i - 1) {
        i = old_index;
        --j;
        continue;
      }
    }
    backward_result.push_back(new_node);
    --j;
  }

  for (; j > 0; --j) {
    backward_result.push_back(new_assigned_nodes[j - 1]);
  }

  // Reattach nodes
  if (forward_result.size() <= backward_result.size()) {
    for (auto& node : forward_result) {
      node->ParentSlotChanged();
    }
  } else {
    for (auto& node : backward_result) {
      node->ParentSlotChanged();
    }
  }
}

void HTMLSlotElement::SetShadowRootNeedsAssignmentRecalc() {
  DCHECK(ContainingShadowRoot());
  ContainingShadowRoot()->SetNeedsAssignmentRecalc();
}

void HTMLSlotElement::DidSlotChange(SlotChangeType slot_change_type) {
  DCHECK(SupportsAssignment());
  PseudoStateChanged(CSSSelector::kPseudoHasSlotted);
  if (slot_change_type == SlotChangeType::kSignalSlotChangeEvent) {
    EnqueueSlotChangeEvent();
  }
  if (slot_change_type != SlotChangeType::kNestedSlotChange) {
    SetShadowRootNeedsAssignmentRecalc();
  }
  // Propagate to any enclosing slot so it can invalidate :has-slotted.
  CheckSlotChange(SlotChangeType::kNestedSlotChange);
}

void HTMLSlotElement::CheckFallbackAfterInsertedIntoShadowTree() {
  DCHECK(SupportsAssignment());
  if (HasSlotableChild()) {
    // Call DidSlotChange() on `this` (using kSuppressSlotChangeEvent) because
    // this slot's own shadow root needs assignment recalc to populate its
    // fallback flat tree children, even though per DOM Standard no slotchange
    // event should be dispatched. DidSlotChange() will still propagate
    // kNestedSlotChange to any enclosing slot.
    DidSlotChange(SlotChangeType::kSuppressSlotChangeEvent);
  }
}

void HTMLSlotElement::CheckFallbackAfterRemovedFromShadowTree() {
  if (HasSlotableChild()) {
    // Since a slot was removed from a shadow tree, we don't need to dirty its
    // old shadow tree, but any enclosing slot still needs :has-slotted
    // invalidation.
    CheckSlotChange(SlotChangeType::kNestedSlotChange);
  }
}

bool HTMLSlotElement::HasSlotableChild() const {
  for (auto& child : NodeTraversal::ChildrenOf(*this)) {
    if (child.IsSlotable())
      return true;
  }
  return false;
}

void HTMLSlotElement::EnqueueSlotChangeEvent() {
  // TODO(kochi): This suppresses slotchange event on user-agent shadows that
  // don't support name based slot assignment, but could be improved further by
  // not running change detection logic in
  // SlotAssignment::Did{Add,Remove}SlotInternal etc., although naive skipping
  // turned out breaking fallback content handling.
  if (IsInUserAgentShadowRoot() && !ContainingShadowRoot()->IsNamedSlotting())
    return;
  if (slotchange_event_enqueued_)
    return;
  MutationObserver::EnqueueSlotChange(*this);
  slotchange_event_enqueued_ = true;
}

bool HTMLSlotElement::HasAssignedNodesSlow() const {
  ShadowRoot* root = ContainingShadowRoot();
  DCHECK(root) << "This should only be called on slots inside a shadow tree";
  if (!root->HasSlotAssignment()) {
    return false;
  }
  SlotAssignment& assignment = root->GetSlotAssignment();
  if (assignment.FindSlotByName(GetName()) != this)
    return false;
  return assignment.FindHostChildBySlotName(GetName());
}

void HTMLSlotElement::ChildrenChanged(const ChildrenChange& change) {
  HTMLElement::ChildrenChanged(change);
  fallback_children_changed_ = true;
  if (SupportsAssignment())
    SetShadowRootNeedsAssignmentRecalc();
}

bool HTMLSlotElement::CalculateAndAdjustAutoDirectionality() {
  if (SupportsAssignment() &&
      ContainingShadowRoot()->NeedsSlotAssignmentRecalc()) {
    // It might not be safe to do an auto directionality update right now
    // since it might run RecalcAssignment at a bad time; we should wait until
    // RecalcAssignment runs.  RecalcAssignment needs to update directionality
    // anyway, so we don't need to invalidate anything.

    // This dependency on NeedsAssignmentRecalc() is a little bit ugly, but it
    // seems far less problematic than other solutions.
    return false;
  }
  return HTMLElement::CalculateAndAdjustAutoDirectionality();
}

void HTMLSlotElement::Trace(Visitor* visitor) const {
  visitor->Trace(assigned_nodes_);
  visitor->Trace(flat_tree_children_);
  visitor->Trace(manually_assigned_nodes_);
  HTMLElement::Trace(visitor);
}

}  // namespace blink
