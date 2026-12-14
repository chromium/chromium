// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/dom/slot_assignment.h"

#include <ranges>

#include "third_party/blink/renderer/core/accessibility/ax_object_cache.h"
#include "third_party/blink/renderer/core/css/style_change_reason.h"
#include "third_party/blink/renderer/core/display_lock/display_lock_document_state.h"
#include "third_party/blink/renderer/core/display_lock/display_lock_utilities.h"
#include "third_party/blink/renderer/core/dom/element_traversal.h"
#include "third_party/blink/renderer/core/dom/node.h"
#include "third_party/blink/renderer/core/dom/node_traversal.h"
#include "third_party/blink/renderer/core/dom/shadow_root.h"
#include "third_party/blink/renderer/core/dom/slot_assignment_engine.h"
#include "third_party/blink/renderer/core/dom/slot_assignment_recalc_forbidden_scope.h"
#include "third_party/blink/renderer/core/dom/slot_assignment_recalc_in_progress_scope.h"
#include "third_party/blink/renderer/core/html/forms/html_opt_group_element.h"
#include "third_party/blink/renderer/core/html/forms/html_select_element.h"
#include "third_party/blink/renderer/core/html/html_details_element.h"
#include "third_party/blink/renderer/core/html/html_slot_element.h"
#include "third_party/blink/renderer/core/inspector/console_message.h"
#include "third_party/blink/renderer/core/paint/paint_layer.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_hash_map.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_linked_hash_set.h"

namespace blink {

void SlotAssignment::DidAddSlot(HTMLSlotElement& slot) {
  // Relevant DOM Standard:
  // https://dom.spec.whatwg.org/#concept-node-insert

  // |slot| was already connected to the tree, however, |slot_map_| doesn't
  // reflect the insertion yet.

  ++slot_count_;
  needs_collect_slots_ = true;

  if (owner_->IsManualSlotting()) {
    SetNeedsAssignmentRecalc();
    slot.CheckFallbackAfterInsertedIntoShadowTree();
    return;
  }

  DCHECK(!slot_map_->Contains(slot.GetName()) ||
         GetCachedFirstSlotWithoutAccessingNodeTree(slot.GetName()));
  DidAddSlotInternal(slot);
  // Ensures that TreeOrderedMap has a cache if there is a slot for the name.
  DCHECK(GetCachedFirstSlotWithoutAccessingNodeTree(slot.GetName()));
}

void SlotAssignment::DidRemoveSlot(HTMLSlotElement& slot) {
  // Relevant DOM Standard:
  // https://dom.spec.whatwg.org/#concept-node-remove

  // |slot| was already removed from the tree, however, |slot_map_| doesn't
  // reflect the removal yet.

  DCHECK_GT(slot_count_, 0u);
  --slot_count_;
  needs_collect_slots_ = true;

  if (owner_->IsManualSlotting()) {
    auto& candidates = slot.ManuallyAssignedNodes();
    if (candidates.size()) {
      SetNeedsAssignmentRecalc();
      slot.DidSlotChangeAfterRemovedFromShadowTree();
    }
    return;
  }

  DidRemoveSlotInternal(slot, slot.GetName(), SlotMutationType::kRemoved);
  // Ensures that TreeOrderedMap has a cache if there is a slot for the name.
  DCHECK(!slot_map_->Contains(slot.GetName()) ||
         GetCachedFirstSlotWithoutAccessingNodeTree(slot.GetName()));
}

void SlotAssignment::DidAddSlotInternal(HTMLSlotElement& slot) {
  // There are the following 3 cases for addition:
  //         Before:              After:
  // case 1: []                -> [*slot*]
  // case 2: [old_active, ...] -> [*slot*, old_active, ...]
  // case 3: [old_active, ...] -> [old_active, ..., *slot*, ...]

  // TODO(hayato): Explain the details in README.md file.

  const AtomicString& slot_name = slot.GetName();

  // At this timing, we can't use FindSlotByName because what we are interested
  // in is the first slot *before* |slot| was inserted. Here, |slot| was already
  // connected to the tree. Thus, we can't use on FindBySlotName because
  // it might scan the current tree and return a wrong result.
  HTMLSlotElement* old_active =
      GetCachedFirstSlotWithoutAccessingNodeTree(slot_name);
  DCHECK(!old_active || old_active != slot);

  // This might invalidate the slot_map's cache.
  slot_map_->Add(slot_name, slot);

  // This also ensures that TreeOrderedMap has a cache for the first element.
  HTMLSlotElement* new_active = FindSlotByName(slot_name);
  DCHECK(new_active);
  DCHECK(new_active == slot || new_active == old_active);

  if (new_active == slot) {
    // case 1 or 2
    if (FindHostChildBySlotName(slot_name)) {
      // |slot| got assigned nodes
      slot.DidSlotChange(SlotChangeType::kSignalSlotChangeEvent);
      if (old_active) {
        // case 2
        //  |old_active| lost assigned nodes.
        old_active->DidSlotChange(SlotChangeType::kSignalSlotChangeEvent);
      }
    } else {
      // |slot| is active, but it doesn't have assigned nodes.
      // Fallback might matter.
      slot.CheckFallbackAfterInsertedIntoShadowTree();
    }
  } else {
    // case 3
    slot.CheckFallbackAfterInsertedIntoShadowTree();
  }
}

void SlotAssignment::DidRemoveSlotInternal(
    HTMLSlotElement& slot,
    const AtomicString& slot_name,
    SlotMutationType slot_mutation_type) {
  // There are the following 3 cases for removal:
  //         Before:                            After:
  // case 1: [*slot*]                        -> []
  // case 2: [*slot*, new_active, ...]       -> [new_active, ...]
  // case 3: [new_active, ..., *slot*, ...]  -> [new_active, ...]

  // TODO(hayato): Explain the details in README.md file.

  // At this timing, we can't use FindSlotByName because what we are interested
  // in is the first slot *before* |slot| was removed. Here, |slot| was already
  // disconnected from the tree. Thus, we can't use FindBySlotName because
  // it might scan the current tree and return a wrong result.
  HTMLSlotElement* old_active =
      GetCachedFirstSlotWithoutAccessingNodeTree(slot_name);

  // If we don't have a cached slot for this slot name, then we're
  // likely removing a nested identically named slot, e.g.
  // <slot id=removed><slot></slot</slot>, and this is the inner
  // slot. It has already been removed from the map, so return.
  if (!old_active)
    return;

  slot_map_->Remove(slot_name, slot);
  // This also ensures that TreeOrderedMap has a cache for the first element.
  HTMLSlotElement* new_active = FindSlotByName(slot_name);
  DCHECK(!new_active || new_active != slot);

  if (old_active == slot) {
    // case 1 or 2
    if (FindHostChildBySlotName(slot_name)) {
      // |slot| lost assigned nodes
      if (slot_mutation_type == SlotMutationType::kRemoved) {
        // |slot|'s previously assigned nodes' flat tree node data became
        // dirty. Call SetNeedsAssignmentRecalc() to clear their flat tree
        // node data surely in recalc timing.
        SetNeedsAssignmentRecalc();
        slot.DidSlotChangeAfterRemovedFromShadowTree();
      } else {
        slot.DidSlotChangeAfterRenaming();
      }
      if (new_active) {
        // case 2
        // |new_active| got assigned nodes
        new_active->DidSlotChange(SlotChangeType::kSignalSlotChangeEvent);
      }
    } else {
      // |slot| was active, but it didn't have assigned nodes.
      // Fallback might matter.
      slot.CheckFallbackAfterRemovedFromShadowTree();
    }
  } else {
    // case 3
    slot.CheckFallbackAfterRemovedFromShadowTree();
  }
}

bool SlotAssignment::FindHostChildBySlotName(
    const AtomicString& slot_name) const {
  // TODO(hayato): Avoid traversing children every time.
  for (Node& child : NodeTraversal::ChildrenOf(owner_->host())) {
    if (!child.IsSlotable())
      continue;
    if (child.SlotName() == slot_name)
      return true;
  }
  return false;
}

void SlotAssignment::DidRenameSlot(const AtomicString& old_slot_name,
                                   HTMLSlotElement& slot) {
  // Rename can be thought as "Remove and then Add", except that
  // we don't need to set needs_collect_slots_.
  DCHECK(GetCachedFirstSlotWithoutAccessingNodeTree(old_slot_name));
  DidRemoveSlotInternal(slot, old_slot_name, SlotMutationType::kRenamed);
  DidAddSlotInternal(slot);
  DCHECK(GetCachedFirstSlotWithoutAccessingNodeTree(slot.GetName()));
}

void SlotAssignment::DidChangeHostChildSlotName(const AtomicString& old_value,
                                                const AtomicString& new_value) {
  if (HTMLSlotElement* slot =
          FindSlotByName(HTMLSlotElement::NormalizeSlotName(old_value))) {
    slot->DidSlotChange(SlotChangeType::kSignalSlotChangeEvent);
  }
  if (HTMLSlotElement* slot =
          FindSlotByName(HTMLSlotElement::NormalizeSlotName(new_value))) {
    slot->DidSlotChange(SlotChangeType::kSignalSlotChangeEvent);
  }
}

SlotAssignment::SlotAssignment(ShadowRoot& owner)
    : slot_map_(MakeGarbageCollected<TreeOrderedMap>()),
      owner_(&owner),
      needs_collect_slots_(false),
      slot_count_(0) {
}

void SlotAssignment::SetNeedsAssignmentRecalc() {
  // Recalc side effects must not dirty slot assignment (rule R4 in
  // slot_assignment.h). If this fires anyway, the assignment stays dirty and
  // is picked up by the next recalc.
  SlotAssignmentRecalcInProgressScope::CheckNotActive(
      SlotAssignmentInvariant::kNoAssignmentDirtying);
  needs_assignment_recalc_ = true;
  owner_->GetDocument().GetSlotAssignmentEngine().AddShadowRootNeedingRecalc(
      *owner_);
  if (owner_->isConnected()) {
    owner_->GetDocument().ScheduleLayoutTreeUpdateIfNeeded();
  }
}

// The side effects of recomputing one shadow root's assignment, recorded in
// pass 1 and applied in pass 2. If pass 1 runs multiple times lazily before
// pass 2 runs at the lifecycle boundary, side effects are merged here.
class SlotAssignment::RecalcSideEffects final
    : public GarbageCollected<RecalcSideEffects> {
 public:
  explicit RecalcSideEffects(ShadowRoot& root) : root(&root) {}

  void Trace(Visitor* visitor) const {
    visitor->Trace(root);
    visitor->Trace(slots);
    visitor->Trace(slot_side_effects);
    visitor->Trace(nodes_leaving_display_lock);
  }

  SlotRecalcSideEffects& EnsureSlotSideEffects(HTMLSlotElement& slot) {
    slots.insert(&slot);
    Member<SlotRecalcSideEffects>& entry =
        slot_side_effects.insert(&slot, nullptr).stored_value->value;
    if (!entry) {
      entry = MakeGarbageCollected<SlotRecalcSideEffects>();
    }
    return *entry;
  }

  const SlotRecalcSideEffects* FindSlotSideEffects(
      const HTMLSlotElement& slot) const {
    auto it = slot_side_effects.find(&const_cast<HTMLSlotElement&>(slot));
    return it != slot_side_effects.end() ? it->value.Get() : nullptr;
  }

  Member<ShadowRoot> root;
  // The slots of `root` that were updated during pass 1, in insertion order.
  HeapLinkedHashSet<Member<HTMLSlotElement>> slots;
  HeapHashMap<Member<HTMLSlotElement>, Member<SlotRecalcSideEffects>>
      slot_side_effects;
  // Host children that left a locked or style-blocked slot during pass 1 and
  // need a subtree style recalc if still assigned to a slot in pass 2.
  HeapHashSet<Member<Node>> nodes_leaving_display_lock;
};

namespace {

// Checks rules R4/R6 (no re-entrant recalc) and R5 (no recalc while
// forbidden). Returns false if recalc must bail out due to re-entrancy.
bool CanStartSlotAssignmentRecalc() {
  // Recalc must not re-enter recalc (rules R4 and R6 in slot_assignment.h).
  // Reaching here during recalc means a side effect read a shadow root that
  // is not in the recalc list and is still dirty, or that a side effect
  // dirtied a shadow root. Bail out: a re-entrant recalc would rebuild Slots()
  // while the outer recalc is iterating it. The assignment stays dirty and is
  // picked up by the next recalc.
  if (SlotAssignmentRecalcInProgressScope::ReportViolationIf(
          SlotAssignmentRecalcInProgressScope::IsActive(),
          SlotAssignmentInvariant::kNoReentrantRecalc)) {
    return false;
  }
  // Recalc must not run while the tree is unstable (rule R5 in
  // slot_assignment.h). If reporting is disabled, recalc anyway, as before
  // this was enforced.
  SlotAssignmentRecalcInProgressScope::ReportViolationIf(
      SlotAssignmentRecalcForbiddenScope::IsForbidden(),
      SlotAssignmentInvariant::kNoRecalcWhileForbidden);
  return true;
}

}  // namespace

const SlotRecalcSideEffects* SlotAssignment::PendingSideEffectsForSlot(
    const HTMLSlotElement& slot) const {
  return pending_side_effects_
             ? pending_side_effects_->FindSlotSideEffects(slot)
             : nullptr;
}

void SlotAssignment::RecalcAssignment() {
  if (!needs_assignment_recalc_) {
    return;
  }
  HeapVector<Member<ShadowRoot>> roots =
      owner_->GetDocument()
          .GetSlotAssignmentEngine()
          .CollectShadowRootsToRecalc(*owner_);
  if (roots.empty() || !CanStartSlotAssignmentRecalc()) {
    return;
  }
  SlotAssignmentRecalcInProgressScope recalc_scope;
  ComputeShadowRoots(roots, roots.front()->GetDocument());
}

// static
void SlotAssignment::ComputeShadowRoots(
    const HeapVector<Member<ShadowRoot>>& roots,
    Document& document) {
  DCHECK(SlotAssignmentRecalcInProgressScope::IsActive());
  if (roots.empty()) {
    return;
  }

  // The accessibility cache must be invalidated before pass 1, because the
  // process of invalidation accesses the old flat tree children in order to
  // clean up soon to be stale relationships. Any <slot> within these shadow
  // roots may lose or gain flat tree children during slot reassignment, so
  // call SlotAssignmentWillChange() on all of them.
  if (AXObjectCache* cache = document.ExistingAXObjectCache()) {
    for (const Member<ShadowRoot>& root : roots) {
      for (Member<HTMLSlotElement>& slot : root->GetSlotAssignment().Slots()) {
        cache->SlotAssignmentWillChange(slot);
      }
    }
  }

  // Before pass 1 mutates any AssignedSlot pointers, record connected slots
  // with assigned nodes that are inside a locked or style-blocked display-lock
  // subtree so pass 1 can detect children leaving those slots.
  HeapHashSet<Member<HTMLSlotElement>> slots_in_display_lock;
  if (document.GetDisplayLockDocumentState().DisplayLockCount() > 0) {
    for (const Member<ShadowRoot>& root : roots) {
      if (!root->isConnected()) {
        continue;
      }
      for (const Member<HTMLSlotElement>& slot :
           root->GetSlotAssignment().Slots()) {
        if (slot->HasAssignedNodesNoRecalc() &&
            DisplayLockUtilities::
                HasLockedOrBlockedStyleInclusiveAncestorNoRecalc(*slot)) {
          slots_in_display_lock.insert(slot);
        }
      }
    }
  }

  // Pass 1: compute the assignment of every dirty root in the list, without
  // side effects.
  SlotAssignmentRecalcInProgressScope::ForbidFlatTreeTraversal
      forbid_flat_tree_traversal;
  for (const Member<ShadowRoot>& root : roots) {
    DCHECK_EQ(&root->GetDocument(), &document);
    root->GetSlotAssignment().ComputeAssignment(slots_in_display_lock);
  }
}

// static
void SlotAssignment::RecalcShadowRoots(
    const HeapVector<Member<ShadowRoot>>& roots_needing_recalc,
    const HeapVector<Member<ShadowRoot>>& roots_needing_side_effects) {
  if (roots_needing_recalc.empty() && roots_needing_side_effects.empty()) {
    return;
  }
  if (!CanStartSlotAssignmentRecalc()) {
    return;
  }
  Document& document = !roots_needing_recalc.empty()
                           ? roots_needing_recalc.front()->GetDocument()
                           : roots_needing_side_effects.front()->GetDocument();
  SlotAssignmentRecalcInProgressScope recalc_scope;
  ComputeShadowRoots(roots_needing_recalc, document);

  // Drain all pending side effects before pass 2 runs so that
  // Document::IsSlotAssignmentDirty() is false during pass 2.
  HeapVector<Member<RecalcSideEffects>> pending;
  pending.reserve(roots_needing_recalc.size() +
                  roots_needing_side_effects.size());
  for (const Member<ShadowRoot>& root : roots_needing_recalc) {
    if (RecalcSideEffects* side_effects =
            root->GetSlotAssignment().TakePendingSideEffects()) {
      pending.push_back(side_effects);
    }
  }
  for (const Member<ShadowRoot>& root : roots_needing_side_effects) {
    DCHECK_EQ(&root->GetDocument(), &document);
    if (RecalcSideEffects* side_effects =
            root->GetSlotAssignment().TakePendingSideEffects()) {
      pending.push_back(side_effects);
    }
  }

  // Pass 2: apply the side effects. Every root in the list is clean, so flat
  // tree reads are accurate. A side effect that triggers another recalc is
  // caught by the re-entrancy check above.
  for (Member<RecalcSideEffects>& side_effects : pending) {
    ApplySideEffects(*side_effects, document.ExistingAXObjectCache());
  }
}

void SlotAssignment::ComputeAssignment(
    const HeapHashSet<Member<HTMLSlotElement>>& slots_in_display_lock) {
  // Every root in the recalc list is dirty. Only ComputeAssignment() cleans a
  // root, and only its own, and nested recalc bails out.
  CHECK(needs_assignment_recalc_);
  if (!pending_side_effects_) {
    pending_side_effects_ = MakeGarbageCollected<RecalcSideEffects>(*owner_);
  }
  RecalcSideEffects& side_effects = *pending_side_effects_;

  // Clear the flag first: nothing below may dirty it again.
  needs_assignment_recalc_ = false;

  if (owner_->IsUserAgent() && owner_->IsManualSlotting()) {
    owner_->host().ManuallyAssignSlots();
  }

  HeapVector<Member<HTMLSlotElement>> slots = Slots();
  for (Member<HTMLSlotElement>& slot : slots) {
    slot->WillRecalcAssignedNodes();
  }

  auto RecordIfLeavingDisplayLock = [&](Node& child,
                                        HTMLSlotElement* new_slot) {
    if (slots_in_display_lock.empty()) {
      return;
    }
    if (HTMLSlotElement* old_slot = child.AssignedSlotWithoutRecalc();
        old_slot && old_slot != new_slot &&
        slots_in_display_lock.Contains(old_slot)) {
      side_effects.nodes_leaving_display_lock.insert(&child);
    }
  };

  if (owner_->IsManualSlotting()) {
    // |children_to_clear| starts with the list of all slottable light-dom
    // children of the host. Any of those that aren't slotted during this
    // recalc will then have their flat tree data cleared and detach their
    // layout trees.
    HeapHashSet<Member<Node>> children_to_clear;
    for (Node& child : NodeTraversal::ChildrenOf(owner_->host())) {
      if (!child.IsSlotable()) {
        continue;
      }
      children_to_clear.insert(&child);
    }

    for (Member<HTMLSlotElement>& slot : slots) {
      for (Node* slottable : slot->ManuallyAssignedNodes()) {
        // Some of the manually assigned nodes might have been moved
        // to other trees or documents. In that case, don't assign them
        // here, but also don't remove/invalidate them in the manually
        // assigned nodes list, in case they come back later.
        if (slottable && slottable->IsChildOfShadowHost() &&
            slottable->parentElement() == owner_->host()) {
          RecordIfLeavingDisplayLock(*slottable, slot);
          slot->AppendAssignedNode(*slottable);
          children_to_clear.erase(slottable);
        }
      }
    }

    for (auto& child : children_to_clear) {
      RecordIfLeavingDisplayLock(*child, nullptr);
      child->ClearFlatTreeNodeData();
    }
  } else {
    for (Node& child : NodeTraversal::ChildrenOf(owner_->host())) {
      if (!child.IsSlotable()) {
        continue;
      }

      if (HTMLSlotElement* slot = FindSlotByName(child.SlotName())) {
        RecordIfLeavingDisplayLock(child, slot);
        slot->AppendAssignedNode(child);
      } else {
        RecordIfLeavingDisplayLock(child, nullptr);
        child.ClearFlatTreeNodeData();
      }
    }
  }

  SlotAssignmentEngine& engine =
      owner_->GetDocument().GetSlotAssignmentEngine();
  engine.RemoveShadowRootNeedingRecalc(*owner_);
  engine.AddShadowRootNeedingSideEffects(*owner_);

  for (Member<HTMLSlotElement>& slot : slots) {
    slot->DidRecalcAssignedNodes(side_effects.EnsureSlotSideEffects(*slot));
  }
  // Nothing above (including ManuallyAssignSlots()) may dirty slot
  // assignment.
  CHECK(!needs_assignment_recalc_);
}

SlotAssignment::RecalcSideEffects* SlotAssignment::TakePendingSideEffects() {
  RecalcSideEffects* side_effects = pending_side_effects_.Release();
  if (side_effects) {
    owner_->GetDocument()
        .GetSlotAssignmentEngine()
        .RemoveShadowRootNeedingSideEffects(*owner_);
  }
  return side_effects;
}

// static
void SlotAssignment::ApplySideEffects(RecalcSideEffects& side_effects,
                                      AXObjectCache* cache) {
  ShadowRoot& root = *side_effects.root;
  Element& host = root.host();
  Document& document = root.GetDocument();

  for (Node& child : NodeTraversal::ChildrenOf(host)) {
    if (!child.IsSlotable()) {
      continue;
    }
    if (child.AssignedSlotWithoutRecalc()) {
      // Unassigned children are detached via RemovedFromFlatTree() in the else
      // branch below, which clears their a11y subtree. Slotted children aren't
      // detached here, so explicitly remove their a11y subtree to force
      // recomputation in case they changed slots / flat-tree position.
      if (cache) {
        cache->RemoveSubtree(&child);
      }
    } else {
      child.RemovedFromFlatTree();
    }
  }

  const bool has_display_locks =
      document.GetDisplayLockDocumentState().LockedDisplayLockCount() > 0;
  for (HTMLSlotElement* slot : side_effects.slots) {
    // Skip slots that left this root between pass 1 and pass 2.
    if (slot->ContainingShadowRoot() != &root) {
      continue;
    }
    const SlotRecalcSideEffects* slot_side_effects =
        side_effects.FindSlotSideEffects(*slot);
    DCHECK(slot_side_effects);
    slot->ApplyRecalcSideEffects(*slot_side_effects, has_display_locks);
  }

  for (Node* node : side_effects.nodes_leaving_display_lock) {
    auto* element = DynamicTo<Element>(node);
    if (element && element->parentNode() == &host &&
        element->GetComputedStyle() && element->AssignedSlotWithoutRecalc()) {
      element->SetNeedsStyleRecalc(kSubtreeStyleChange,
                                   StyleChangeReasonForTracing::Create(
                                       style_change_reason::kFlatTreeChange));
    }
  }

  // We need to update any slots with dir=auto for two reasons:
  //  (1) because this recalc might have assigned them different assigned
  //      nodes and changed the result of the dir=auto, or
  //  (2) because an earlier call to the slot's
  //      CalculateAndAdjustAutoDirectionality method was deferred because the
  //      slot needed assignment recalc (which is necessary because some such
  //      calls happen when it's not safe to recalc assignment).
  //
  // This uses FlatTreeTraversal (Element::UpdateDescendantHasDirAutoAttribute),
  // which is allowed in pass 2.
  for (HTMLSlotElement* slot : side_effects.slots) {
    if (slot->ContainingShadowRoot() == &root && slot->HasDirectionAuto()) {
      slot->AdjustDirectionAutoAfterRecalcAssignedNodes();
    }
  }
}

HeapVector<Member<HTMLSlotElement>>& SlotAssignment::Slots() {
  if (needs_collect_slots_)
    CollectSlots();
  return slots_;
}

HTMLSlotElement* SlotAssignment::FindSlot(const Node& node) {
  if (!node.IsSlotable())
    return nullptr;
  return owner_->IsManualSlotting()
             ? FindSlotInManualSlotting(const_cast<Node&>(node))
             : FindSlotByName(node.SlotName());
}

HTMLSlotElement* SlotAssignment::FindSlotByName(
    const AtomicString& slot_name) const {
  return slot_map_->GetSlotByName(slot_name, *owner_);
}

HTMLSlotElement* SlotAssignment::FindSlotInManualSlotting(Node& node) {
  if (!node.IsChildOfShadowHost() || node.parentElement() != owner_->host()) {
    return nullptr;
  }
  // User-agent manual-slotting shadow roots (<details>, <select>, <optgroup>)
  // do not set `node.ManuallyAssignedSlot()` in `HTMLSlotElement::Assign()` so
  // they do not clobber imperative author `slot.assign()` associations. Look
  // up the node directly in the UA slots' `ManuallyAssignedNodes()` sets.
  if (owner_->IsUserAgent()) {
    for (HTMLSlotElement* slot : Slots()) {
      if (slot->ManuallyAssignedNodes().Contains(&node)) {
        return slot;
      }
    }
    return nullptr;
  }
  auto* slot = node.ManuallyAssignedSlot();
  return (slot && slot->ContainingShadowRoot() == owner_) ? slot : nullptr;
}

void SlotAssignment::CollectSlots() {
  DCHECK(needs_collect_slots_);
  slots_.clear();

  slots_.reserve(slot_count_);
  for (HTMLSlotElement& slot :
       Traversal<HTMLSlotElement>::DescendantsOf(*owner_)) {
    slots_.push_back(&slot);
  }
  needs_collect_slots_ = false;
  DCHECK_EQ(slots_.size(), slot_count_);
}

HTMLSlotElement* SlotAssignment::GetCachedFirstSlotWithoutAccessingNodeTree(
    const AtomicString& slot_name) {
  if (Element* slot =
          slot_map_->GetCachedFirstElementWithoutAccessingNodeTree(slot_name)) {
    return To<HTMLSlotElement>(slot);
  }
  return nullptr;
}

void SlotAssignment::Trace(Visitor* visitor) const {
  visitor->Trace(slots_);
  visitor->Trace(slot_map_);
  visitor->Trace(pending_side_effects_);
  visitor->Trace(owner_);
}

}  // namespace blink
