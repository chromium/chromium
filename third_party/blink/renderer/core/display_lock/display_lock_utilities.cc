// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/display_lock/display_lock_utilities.h"

#include "base/feature_list.h"
#include "third_party/blink/public/mojom/use_counter/metrics/web_feature.mojom-blink.h"
#include "third_party/blink/renderer/core/accessibility/ax_object_cache.h"
#include "third_party/blink/renderer/core/css/style_engine.h"
#include "third_party/blink/renderer/core/display_lock/display_lock_context.h"
#include "third_party/blink/renderer/core/display_lock/display_lock_document_state.h"
#include "third_party/blink/renderer/core/dom/element.h"
#include "third_party/blink/renderer/core/dom/flat_tree_traversal.h"
#include "third_party/blink/renderer/core/dom/node.h"
#include "third_party/blink/renderer/core/dom/pseudo_element.h"
#include "third_party/blink/renderer/core/dom/scroll_marker_group_pseudo_element.h"
#include "third_party/blink/renderer/core/dom/scroll_marker_pseudo_element.h"
#include "third_party/blink/renderer/core/dom/slot_assignment_engine.h"
#include "third_party/blink/renderer/core/dom/slot_assignment_recalc_forbidden_scope.h"
#include "third_party/blink/renderer/core/dom/text.h"
#include "third_party/blink/renderer/core/editing/editing_boundary.h"
#include "third_party/blink/renderer/core/editing/editing_utilities.h"
#include "third_party/blink/renderer/core/fragment_directive/text_fragment_anchor.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/frame/local_frame_view.h"
#include "third_party/blink/renderer/core/html/canvas/html_canvas_element.h"
#include "third_party/blink/renderer/core/html/html_details_element.h"
#include "third_party/blink/renderer/core/inspector/inspector_trace_events.h"
#include "third_party/blink/renderer/core/layout/layout_embedded_content.h"
#include "third_party/blink/renderer/core/layout/layout_shift_tracker.h"
#include "third_party/blink/renderer/core/layout/layout_view.h"
#include "third_party/blink/renderer/core/speculation_rules/document_speculation_rules.h"
#include "third_party/blink/renderer/platform/bindings/script_forbidden_scope.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_hash_set.h"
#include "third_party/blink/renderer/platform/heap/member.h"
#include "third_party/blink/renderer/platform/runtime_enabled_features.h"

namespace blink {

DisplayLockUtilities::LockCheckMemoizationScope*
    DisplayLockUtilities::memoizer_ = nullptr;

namespace {

template <class Traversal = FlatTreeTraversal>
class AncestorTraversal {
  STACK_ALLOCATED();

 public:
  class Iterator {
    STACK_ALLOCATED();

   public:
    explicit Iterator(const Node* start)
        : current_node_(const_cast<Node*>(start)) {}

    bool operator==(const Iterator& other) const {
      return other.current_node_ == current_node_;
    }
    Iterator& operator++() {
      auto* element = DynamicTo<Element>(current_node_);
      if (element && element->IsScrollMarkerPseudoElement()) {
        current_node_ = static_cast<ScrollMarkerPseudoElement*>(element)
                            ->ScrollMarkerGroup();
      } else if (element && (element->IsScrollMarkerGroupPseudoElement() ||
                             element->IsScrollButtonPseudoElement() ||
                             element->IsInterestButtonPseudoElement())) {
        // ::scroll-marker-group, ::scroll-button, and ::interest-button are
        // laid out as siblings of their originating element rather than as
        // descendants, so the originating element's display lock does not
        // affect them. Skip past the originating element when traversing
        // ancestors.
        Element* originating = element->parentElement();
        current_node_ = originating ? Traversal::Parent(*originating) : nullptr;
      } else {
        current_node_ = Traversal::Parent(*current_node_);
      }
      return *this;
    }

    Node& operator*() const {
      CHECK(current_node_);
      return *current_node_;
    }

   private:
    Node* current_node_;
  };

  explicit AncestorTraversal(const Node* start, bool inclusive = false)
      : iterator_(start) {
    if (!inclusive) {
      ++iterator_;
    }
  }

  Iterator begin() { return iterator_; }
  Iterator end() { return Iterator(nullptr); }

 private:
  Iterator iterator_;
};

// Returns the nearest non-inclusive ancestor of |node| that is display
// locked.
Element* NearestLockedExclusiveAncestor(const Node& node) {
  if (!node.isConnected() ||
      node.GetDocument()
              .GetDisplayLockDocumentState()
              .LockedDisplayLockCount() == 0 ||
      node.IsShadowRoot()) {
    return nullptr;
  }
  // TODO(crbug.com/924550): Once we figure out a more efficient way to
  // determine whether we're inside a locked subtree or not, change this.
  const Node* start_node = &node;
  if (node.IsPseudoElement() &&
      To<PseudoElement>(node).GetPseudoId() == kPseudoIdBackdrop) {
    // ::backdrop is rendered outside of its originating element's layout
    // hierarchy. Therefore, it is not affected by the originating element's
    // display lock.
    start_node = node.parentElement();
  }
  for (Node& ancestor : AncestorTraversal(start_node)) {
    auto* ancestor_element = DynamicTo<Element>(ancestor);
    if (!ancestor_element)
      continue;
    if (auto* context = ancestor_element->GetDisplayLockContext()) {
      if (context->IsLocked())
        return ancestor_element;
    }
  }
  return nullptr;
}

const Element* NearestLockedInclusiveAncestor(const Node& node) {
  auto* element = DynamicTo<Element>(node);
  if (!element)
    return NearestLockedExclusiveAncestor(node);
  if (!node.isConnected() ||
      node.GetDocument()
              .GetDisplayLockDocumentState()
              .LockedDisplayLockCount() == 0 ||
      node.IsShadowRoot()) {
    return nullptr;
  }
  if (auto* context = element->GetDisplayLockContext()) {
    if (context->IsLocked())
      return element;
  }
  return NearestLockedExclusiveAncestor(node);
}

Element* NearestLockedInclusiveAncestor(Node& node) {
  return const_cast<Element*>(
      NearestLockedInclusiveAncestor(static_cast<const Node&>(node)));
}

Element* NearestLockedInclusiveAncestor(const LayoutObject& object) {
  auto* node = object.GetNode();
  auto* ancestor = object.Parent();
  while (ancestor && !node) {
    node = ancestor->GetNode();
    ancestor = ancestor->Parent();
  }
  return node ? NearestLockedInclusiveAncestor(*node) : nullptr;
}

Element* NearestLockedExclusiveAncestor(const LayoutObject& object) {
  if (auto* node = object.GetNode())
    return NearestLockedExclusiveAncestor(*node);
  // Since we now navigate to an ancestor, use the inclusive version.
  if (auto* parent = object.Parent())
    return NearestLockedInclusiveAncestor(*parent);
  return nullptr;
}

// Returns the frame owner node for the frame that contains the given child, if
// one exists. Returns nullptr otherwise.
Node* GetFrameOwnerNode(const Node* child) {
  if (!child || !child->GetDocument().GetFrame() ||
      !child->GetDocument().GetFrame()->OwnerLayoutObject()) {
    return nullptr;
  }
  return child->GetDocument().GetFrame()->OwnerLayoutObject()->GetNode();
}

template <typename Lambda>
Element* LockedAncestorPreventingUpdate(const Node& node,
                                        Lambda update_is_prevented) {
  for (auto* ancestor = NearestLockedExclusiveAncestor(node); ancestor;
       ancestor = NearestLockedExclusiveAncestor(*ancestor)) {
    DCHECK(ancestor->GetDisplayLockContext());
    if (update_is_prevented(ancestor->GetDisplayLockContext()))
      return ancestor;
  }
  return nullptr;
}

template <typename Lambda>
const Element* LockedInclusiveAncestorPreventingUpdate(
    const Node& node,
    Lambda update_is_prevented) {
  if (auto* element = DynamicTo<Element>(node)) {
    if (auto* context = element->GetDisplayLockContext()) {
      if (update_is_prevented(context))
        return element;
    }
  }
  return LockedAncestorPreventingUpdate(node, std::move(update_is_prevented));
}

template <typename Lambda>
Element* LockedAncestorPreventingUpdate(const LayoutObject& object,
                                        Lambda update_is_prevented) {
  if (auto* ancestor = NearestLockedExclusiveAncestor(object)) {
    if (update_is_prevented(ancestor->GetDisplayLockContext()))
      return ancestor;
    return LockedAncestorPreventingUpdate(*ancestor, update_is_prevented);
  }
  return nullptr;
}

template <typename Lambda>
Element* LockedInclusiveAncestorPreventingUpdate(const LayoutObject& object,
                                                 Lambda update_is_prevented) {
  if (auto* ancestor = NearestLockedInclusiveAncestor(object)) {
    if (update_is_prevented(ancestor->GetDisplayLockContext()))
      return ancestor;
    return LockedAncestorPreventingUpdate(*ancestor, update_is_prevented);
  }
  return nullptr;
}

// Walks the flat-tree ancestor chain from |source_node|, crossing frame
// boundaries via the frame owner node, and returns true as soon as |matches|
// accepts a DisplayLockContext on a locked ancestor. Skips flat-tree traversal
// in display-lock-throttled frames and dirty render-throttled frames. When the
// walk reaches the highest local ancestor without a match,
// |out_highest_local_node| receives that ancestor so callers can inspect a
// remote embedder.
template <typename LockPredicate>
bool WalkLockedAncestorsCrossingFrames(
    const Node& source_node,
    IncludeSelfOrNot self,
    LockPredicate matches,
    const Node** out_highest_local_node = nullptr) {
  const Node* node = &source_node;
  const Node* highest_local_node = node;
  bool check_self = (self == kIncludeSelf);
  while (node) {
    LocalFrameView* frame_view = node->GetDocument().View();
    bool skip_frame =
        frame_view && (frame_view->WasThrottledDuringLastLifecycle() ||
                       frame_view->IsDisplayLockThrottled() ||
                       (frame_view->CanThrottleRendering() &&
                        node->GetDocument().IsSlotAssignmentDirty()));
    if (!skip_frame) {
      const Element* locked = check_self
                                  ? NearestLockedInclusiveAncestor(*node)
                                  : NearestLockedExclusiveAncestor(*node);
      for (; locked; locked = NearestLockedExclusiveAncestor(*locked)) {
        if (matches(*locked->GetDisplayLockContext())) {
          return true;
        }
      }
    }
    highest_local_node = node;
    node = GetFrameOwnerNode(node);
    check_self = true;
  }
  if (out_highest_local_node) {
    *out_highest_local_node = highest_local_node;
  }
  return false;
}

}  // namespace

bool DisplayLockUtilities::ActivateFindInPageMatchRangeIfNeeded(
    const EphemeralRangeInFlatTree& range) {
  DCHECK(!range.IsNull());
  DCHECK(!range.IsCollapsed());
  if (!range.GetDocument()
           .GetDisplayLockDocumentState()
           .HasActivatableLocks()) {
    return false;
  }
  // Find-in-page matches can't span multiple block-level elements (because the
  // text will be broken by newlines between blocks), so first we find the
  // block-level element which contains the match.
  // This means we only need to traverse up from one node in the range, in this
  // case we are traversing from the start position of the range.
  Element* enclosing_block =
      EnclosingBlock(range.StartPosition(), kCanCrossEditingBoundary);
  // Note that we don't check the `range.EndPosition()` since we just activate
  // the beginning of the range. In find-in-page cases, the end position is the
  // same since the matches cannot cross block boundaries. However, in
  // scroll-to-text, the range might be different, but we still just activate
  // the beginning of the range. See
  // https://github.com/WICG/display-locking/issues/125 for more details.
  DCHECK(enclosing_block);
  return enclosing_block->ActivateDisplayLockIfNeeded(
      DisplayLockActivationReason::kFindInPage);
}

bool DisplayLockUtilities::NeedsActivationForFindInPage(
    const EphemeralRangeInFlatTree& range) {
  DisplayLockDocumentState& state =
      range.GetDocument().GetDisplayLockDocumentState();
  if (!state.HasActivatableLocks()) {
    return false;
  }

  Element* enclosing_block =
      EnclosingBlock(range.StartPosition(), kCanCrossEditingBoundary);

  HeapVector<Member<Element>> activatable_targets;
  for (Node& ancestor : AncestorTraversal(enclosing_block, true)) {
    auto* ancestor_element = DynamicTo<Element>(ancestor);
    if (!ancestor_element) {
      continue;
    }
    if (auto* context = ancestor_element->GetDisplayLockContext()) {
      if (context->ShouldCommitForActivation(
              DisplayLockActivationReason::kFindInPage)) {
        return true;
      }
    }
  }

  return false;
}

const HeapVector<Member<Element>>
DisplayLockUtilities::ActivatableLockedInclusiveAncestors(
    const Node& node,
    DisplayLockActivationReason reason) {
  HeapVector<Member<Element>> elements_to_activate;
  if (node.GetDocument()
          .GetDisplayLockDocumentState()
          .LockedDisplayLockCount() ==
      node.GetDocument()
          .GetDisplayLockDocumentState()
          .DisplayLockBlockingAllActivationCount())
    return elements_to_activate;

  for (Node& ancestor : AncestorTraversal(&node, true)) {
    auto* ancestor_element = DynamicTo<Element>(ancestor);
    if (!ancestor_element)
      continue;
    if (auto* context = ancestor_element->GetDisplayLockContext()) {
      if (!context->IsLocked())
        continue;
      if (!context->IsActivatable(reason)) {
        // If we find a non-activatable locked ancestor, then we shouldn't
        // activate anything.
        elements_to_activate.clear();
        return elements_to_activate;
      }
      elements_to_activate.push_back(ancestor_element);
    }
  }
  return elements_to_activate;
}

VectorOf<Element> DisplayLockUtilities::InclusiveAncestorsOfRange(
    const Range& range) {
  VectorOf<Element> elements;
  Node* first_node = range.FirstNode();
  if (!first_node) {
    return elements;
  }
  Node* past_last_node = range.PastLastNode();
  HeapHashSet<Member<Element>> seen;
  auto add_if_new = [&](Node& node) {
    if (auto* element = DynamicTo<Element>(node);
        element && seen.insert(element).is_new_entry) {
      elements.push_back(element);
    }
  };
  // Ranges use NodeTraversal::Next to go in between their start and end nodes,
  // and will access the layout information of each of those nodes. In order to
  // ensure that each of these nodes has unlocked layout information, we have to
  // do a scoped unlock for each of those nodes by unlocking all of their flat
  // tree ancestors.
  for (Node* node = first_node; node && node != past_last_node;
       node = NodeTraversal::Next(*node)) {
    if (node->IsChildOfShadowHost()) {
      // This node may be slotted into another place in the flat tree, so we
      // have to do a flat tree parent traversal for it.
      for (Node& ancestor : AncestorTraversal(node, true)) {
        add_if_new(ancestor);
      }
    } else {
      add_if_new(*node);
    }
  }
  for (Node& node : AncestorTraversal(first_node, true)) {
    add_if_new(node);
  }
  return elements;
}

DisplayLockUtilities::ScopedForcedUpdate::Impl::Impl(
    const Range* range,
    DisplayLockContext::ForcedPhase phase,
    bool only_cv_auto,
    bool emit_warnings)
    : node_(range->FirstNode()),
      phase_(phase),
      only_cv_auto_(only_cv_auto),
      emit_warnings_(emit_warnings) {
  if (!node_)
    return;

  // Selection doesn't span frames, so we don't need to worry about including
  // subframes inside the Range or multiple parent frames.
  auto* owner_node = GetFrameOwnerNode(node_);
  if (owner_node)
    parent_frame_impl_ = MakeGarbageCollected<Impl>(owner_node, phase, true);

  range->OwnerDocument().GetDisplayLockDocumentState().BeginRangeForcedScope(
      range, this);

  if (node_->GetDocument()
          .GetDisplayLockDocumentState()
          .LockedDisplayLockCount() == 0)
    return;

  for (Element* element : InclusiveAncestorsOfRange(*range)) {
    if (DisplayLockContext* context = element->GetDisplayLockContext()) {
      ForceDisplayLockIfNeeded(context);
    }
  }
}

DisplayLockUtilities::ScopedForcedUpdate::Impl::Impl(
    const Node* node,
    DisplayLockContext::ForcedPhase phase,
    bool include_self,
    bool only_cv_auto,
    bool emit_warnings)
    : node_(node),
      phase_(phase),
      only_cv_auto_(only_cv_auto),
      emit_warnings_(emit_warnings) {
  if (!node_)
    return;

  auto* owner_node = GetFrameOwnerNode(node);
  if (owner_node)
    parent_frame_impl_ = MakeGarbageCollected<Impl>(owner_node, phase, true);

  node->GetDocument().GetDisplayLockDocumentState().BeginNodeForcedScope(
      node, include_self, this);

  if (node->GetDocument()
          .GetDisplayLockDocumentState()
          .LockedDisplayLockCount() == 0)
    return;

  // We can't do flat tree traversals on shadow roots - they aren't in the flat
  // tree. However, they also can't be DisplayLocked, so just go to their host.
  if (node->IsShadowRoot()) {
    node = node->ParentOrShadowHostNode();
  }

  bool use_inclusive_walk = false;
  if (auto* element = DynamicTo<Element>(node)) {
    auto* context = element->GetDisplayLockContext();
    use_inclusive_walk = context && include_self;
  }

  // TODO(vmpstr): This is somewhat inefficient, since we would pay the cost
  // of traversing the ancestor chain even for nodes that are not in the
  // locked subtree. We need to figure out if there is a supplementary
  // structure that we can use to quickly identify nodes that are in the
  // locked subtree.
  for (Node& ancestor : AncestorTraversal(node, use_inclusive_walk)) {
    auto* ancestor_node = DynamicTo<Element>(ancestor);
    if (!ancestor_node)
      continue;
    if (auto* context = ancestor_node->GetDisplayLockContext()) {
      ForceDisplayLockIfNeeded(context);
    }
  }
}

void DisplayLockUtilities::ScopedForcedUpdate::Impl::EnsureMinimumForcedPhase(
    DisplayLockContext::ForcedPhase phase) {
  // Our `phase_` is already at least as permissive as `phase`.
  if (static_cast<int>(phase_) >= static_cast<int>(phase))
    return;
  for (auto context : forced_context_set_)
    context->UpgradeForcedScope(phase_, phase, emit_warnings_);
  phase_ = phase;
}

void DisplayLockUtilities::ScopedForcedUpdate::Impl::Destroy() {
  if (!node_)
    return;
  node_->GetDocument().GetDisplayLockDocumentState().EndForcedScope(this);
  if (parent_frame_impl_)
    parent_frame_impl_->Destroy();
  HeapVector<Member<Element>> force_updated_roots;
  auto* document_rules =
      DocumentSpeculationRules::FromIfExists(node_->GetDocument());
  for (auto context : forced_context_set_) {
    context->NotifyForcedUpdateScopeEnded(phase_);
    if (document_rules && context->is_locked_) {
      force_updated_roots.emplace_back(context->element_);
    }
  }
  if (document_rules) {
    document_rules->DisplayLockedRootsForceUpdateEnded(force_updated_roots);
  }
}

void DisplayLockUtilities::ScopedForcedUpdate::Impl::
    AddForcedUpdateScopeForContext(DisplayLockContext* context) {
  ForceDisplayLockIfNeeded(context);
}

void DisplayLockUtilities::ScopedForcedUpdate::Impl::ForceDisplayLockIfNeeded(
    DisplayLockContext* context) {
  const bool need_to_force =
      !only_cv_auto_ ||
      context->IsActivatable(DisplayLockActivationReason::kViewport);
  if (need_to_force && forced_context_set_.insert(context).is_new_entry) {
    context->NotifyForcedUpdateScopeStarted(phase_, emit_warnings_);
  }
}

Element*
DisplayLockUtilities::LockedInclusiveAncestorPreventingStyleWithinTreeScope(
    const Node& node) {
  if (!node.isConnected() || node.GetDocument()
                                     .GetDisplayLockDocumentState()
                                     .LockedDisplayLockCount() == 0) {
    return nullptr;
  }

  for (Node& ancestor : AncestorTraversal<NodeTraversal>(&node, true)) {
    DCHECK(ancestor.GetTreeScope() == node.GetTreeScope());
    Element* ancestor_element = DynamicTo<Element>(ancestor);
    if (!ancestor_element)
      continue;
    if (DisplayLockContext* context =
            ancestor_element->GetDisplayLockContext()) {
      if (!context->ShouldStyleChildren())
        return ancestor_element;
    }
  }
  return nullptr;
}

const Element* DisplayLockUtilities::LockedInclusiveAncestorPreventingLayout(
    const Node& node) {
  return LockedInclusiveAncestorPreventingUpdate(
      node, [](DisplayLockContext* context) {
        return !context->ShouldLayoutChildren();
      });
}

const Element* DisplayLockUtilities::LockedInclusiveAncestorPreventingPaint(
    const Node& node) {
  return LockedInclusiveAncestorPreventingUpdate(
      node, [](DisplayLockContext* context) {
        return !context->ShouldPaintChildren();
      });
}

const Element* DisplayLockUtilities::LockedInclusiveAncestorPreventingPaint(
    const LayoutObject& object) {
  return LockedInclusiveAncestorPreventingUpdate(
      object, [](DisplayLockContext* context) {
        return !context->ShouldPaintChildren();
      });
}

Element* DisplayLockUtilities::HighestLockedInclusiveAncestor(
    const Node& node) {
  if (node.IsShadowRoot())
    return nullptr;
  auto* node_ptr = const_cast<Node*>(&node);
  // If the exclusive result exists, then that's higher than this node, so
  // return it.
  if (auto* result = HighestLockedExclusiveAncestor(node))
    return result;

  // Otherwise, we know the node is not in a locked subtree, so the only
  // other possibility is that the node itself is locked.
  auto* element = DynamicTo<Element>(node_ptr);
  if (element && element->GetDisplayLockContext() &&
      element->GetDisplayLockContext()->IsLocked()) {
    return element;
  }
  return nullptr;
}

Element* DisplayLockUtilities::HighestLockedExclusiveAncestor(
    const Node& node) {
  if (node.IsShadowRoot())
    return nullptr;

  Node* parent = FlatTreeTraversal::Parent(node);
  Element* locked_ancestor = nullptr;
  while (parent) {
    auto* locked_candidate = NearestLockedInclusiveAncestor(*parent);
    auto* last_node = parent;
    if (locked_candidate) {
      locked_ancestor = locked_candidate;
      parent = FlatTreeTraversal::Parent(*parent);
    } else {
      parent = nullptr;
    }

    if (!parent)
      parent = GetFrameOwnerNode(last_node);
  }
  return locked_ancestor;
}

bool DisplayLockUtilities::IsInUnlockedOrActivatableSubtree(
    const Node& node,
    DisplayLockActivationReason activation_reason) {
  if (node.GetDocument()
              .GetDisplayLockDocumentState()
              .LockedDisplayLockCount() == 0 ||
      node.IsShadowRoot()) {
    return true;
  }

  if (activation_reason == DisplayLockActivationReason::kAccessibility &&
      memoizer_) {
    return !IsLockedForAccessibility(node);
  }

  for (auto* element = NearestLockedExclusiveAncestor(node); element;
       element = NearestLockedExclusiveAncestor(*element)) {
    if (!element->GetDisplayLockContext()->IsActivatable(activation_reason)) {
      return false;
    }
  }
  return true;
}

bool DisplayLockUtilities::IsLockedForAccessibility(const Node& node) {
  // This is a private helper for accessibility, only called if we have a
  // memoizer.
  DCHECK(memoizer_);

  // Consult the memoizer, if we know the result we can return early.
  auto result = memoizer_->IsNodeLockedForAccessibility(&node);
  if (result)
    return *result;

  // Walk up the ancestor chain checking for locked & non-activatable context.
  // See IsDisplayLockedPreventingPaint for an explanation of memoization.
  const Node* previous_ancestor = &node;
  bool ancestor_is_locked = false;
  for (Node& ancestor : AncestorTraversal(&node)) {
    // Reset ancestor is locked, we may set it again just below.
    ancestor_is_locked = false;

    // If we have a context, check if it's locked and if it's also not
    // activatable for accessibility then we found our answer: `node` is locked
    // for accessibility.
    if (auto* ancestor_element = DynamicTo<Element>(ancestor)) {
      if (auto* context = ancestor_element->GetDisplayLockContext()) {
        ancestor_is_locked = context->IsLocked();
        if (ancestor_is_locked &&
            !context->IsActivatable(
                DisplayLockActivationReason::kAccessibility)) {
          // Other than the node, we also know that previous_ancestor must be
          // locked for accessibility. Record that.
          memoizer_->NotifyLockedForAccessibility(previous_ancestor);
          return true;
        }
      }
    }

    // Since we didn't find the answer above, before continuing the walk consult
    // with the memoizer: it might know the answer.
    result = memoizer_->IsNodeLockedForAccessibility(&ancestor);
    if (result) {
      // Note that if we know the result for current ancestor, then that same
      // result applies for previous_ancestor. This is certainly true for
      // positive -- LockedForAccessibility -- results, but it's also true for
      // negative -- Unlocked -- results if the ancestor itself is not locked.
      if (*result)
        memoizer_->NotifyLockedForAccessibility(previous_ancestor);
      else if (!ancestor_is_locked)
        memoizer_->NotifyUnlocked(previous_ancestor);
      return *result;
    }

    // Update the previous ancestor.
    previous_ancestor = &ancestor;
  }

  // If we reached the end of the loop, then the last node we visited
  // (presumably the root of the flat tree) is not locked.
  memoizer_->NotifyUnlocked(previous_ancestor);
  return false;
}

bool DisplayLockUtilities::IsInLockedSubtreeCrossingFrames(
    const Node& source_node,
    IncludeSelfOrNot self) {
  if (LocalFrameView* frame_view = source_node.GetDocument().View()) {
    if (frame_view->IsDisplayLockThrottled()) {
      return true;
    }
  }
  return WalkLockedAncestorsCrossingFrames(
      source_node, self, [](DisplayLockContext&) { return true; });
}

bool DisplayLockUtilities::
    IsKnownInContentVisibilityHiddenSubtreeCrossingFrames(
        const Node& source_node,
        IncludeSelfOrNot self) {
  // No IsDisplayLockThrottled short-circuit on the source document: that bit
  // is hidden/auto coarse, and this helper must not match auto locks.
  const Node* highest_local_node = nullptr;
  if (WalkLockedAncestorsCrossingFrames(
          source_node, self,
          [](DisplayLockContext& ctx) {
            return ctx.GetState() == EContentVisibility::kHidden;
          },
          &highest_local_node)) {
    return true;
  }
  // Walk ended at the highest local ancestor; a remote embedder replicates
  // only the coarse display-locked bit, so treat any lock there as hidden.
  if (highest_local_node) {
    if (LocalFrameView* view = highest_local_node->GetDocument().View()) {
      return view->IsDisplayLockThrottled();
    }
  }
  return false;
}

void DisplayLockUtilities::ElementLostFocus(Element* element) {
  if (!element) {
    return;
  }
  element->GetDocument()
      .GetDisplayLockDocumentState()
      .UpdateFocusInclusiveAncestorLocks();
}
void DisplayLockUtilities::ElementGainedFocus(Element* element) {
  if (!element) {
    return;
  }
  element->GetDocument()
      .GetDisplayLockDocumentState()
      .UpdateFocusInclusiveAncestorLocks();
}

// static
void DisplayLockUtilities::CollectInclusiveAncestorDisplayLocks(
    const Node& node,
    HeapHashSet<Member<DisplayLockContext>>& out_contexts) {
  for (Node& ancestor : AncestorTraversal(&node, true)) {
    auto* ancestor_element = DynamicTo<Element>(ancestor);
    if (!ancestor_element) {
      continue;
    }
    if (auto* context = ancestor_element->GetDisplayLockContext()) {
      out_contexts.insert(context);
    }
  }
}

// static
bool DisplayLockUtilities::NeedsSelectionChangedUpdate(
    const Document& document) {
  return document.GetDisplayLockDocumentState().DisplayLockCount() > 0;
}

void DisplayLockUtilities::SelectionChanged(
    const EphemeralRangeInFlatTree& old_selection,
    const EphemeralRangeInFlatTree& new_selection) {
  if ((!old_selection.IsNull() && old_selection.GetDocument()
                                          .GetDisplayLockDocumentState()
                                          .DisplayLockCount() == 0) ||
      (!new_selection.IsNull() && new_selection.GetDocument()
                                          .GetDisplayLockDocumentState()
                                          .DisplayLockCount() == 0)) {
    return;
  }

  TRACE_EVENT0("blink", "DisplayLockUtilities::SelectionChanged");

  HeapHashSet<Member<Node>> new_nodes;
  for (Node& node : new_selection.Nodes())
    new_nodes.insert(&node);

  HeapHashSet<Member<DisplayLockContext>> lost_selection_contexts;
  HeapHashSet<Member<DisplayLockContext>> gained_selection_contexts;

  for (Node& node : old_selection.Nodes()) {
    if (auto it = new_nodes.find(&node); it != new_nodes.end()) {
      new_nodes.erase(it);
      continue;
    }
    CollectInclusiveAncestorDisplayLocks(node, lost_selection_contexts);
  }

  for (Node* node : new_nodes) {
    CollectInclusiveAncestorDisplayLocks(*node, gained_selection_contexts);
  }

  for (DisplayLockContext* context : lost_selection_contexts) {
    if (auto it = gained_selection_contexts.find(context);
        it != gained_selection_contexts.end()) {
      gained_selection_contexts.erase(it);
      continue;
    }
    context->NotifySubtreeLostSelection();
  }

  for (DisplayLockContext* context : gained_selection_contexts) {
    context->NotifySubtreeGainedSelection();
  }
}

void DisplayLockUtilities::SelectionRemovedFromDocument(Document& document) {
  document.GetDisplayLockDocumentState().NotifySelectionRemoved();
}

Element* DisplayLockUtilities::LockedAncestorPreventingPaint(
    const LayoutObject& object) {
  return LockedAncestorPreventingUpdate(
      object, [](DisplayLockContext* context) {
        return !context->ShouldPaintChildren();
      });
}

Element* DisplayLockUtilities::LockedAncestorPreventingPaint(const Node& node) {
  return LockedAncestorPreventingUpdate(node, [](DisplayLockContext* context) {
    return !context->ShouldPaintChildren();
  });
}

Element* DisplayLockUtilities::LockedAncestorPreventingPrePaint(
    const LayoutObject& object) {
  auto* result =
      LockedAncestorPreventingUpdate(object, [](DisplayLockContext* context) {
        return !context->ShouldPrePaintChildren();
      });

  if (!result || !IsA<HTMLCanvasElement>(result)) {
    return result;
  }

  // If the locked ancestor preventing pre-paint is a canvas element, then
  // `object` is potentially fallback content. But fallback content is only
  // applicable if accessibility support is enabled.
  if (!result->GetDocument().ExistingAXObjectCache()) {
    return result;
  }

  // If an ancestor of the canvas is also preventing pre-paint, respect that.
  // Otherwise, don't treat this canvas ancestor of fallback content as
  // preventing pre-paint.
  if (auto* parent = result->parentElement()) {
    return LockedAncestorPreventingUpdate(
        *parent, [](DisplayLockContext* context) {
          return !context->ShouldPrePaintChildren();
        });
  }
  return nullptr;
}

Element* DisplayLockUtilities::LockedAncestorPreventingLayout(
    const LayoutObject& object) {
  return LockedAncestorPreventingUpdate(
      object, [](DisplayLockContext* context) {
        return !context->ShouldLayoutChildren();
      });
}

Element* DisplayLockUtilities::LockedAncestorPreventingLayout(
    const Node& node) {
  return LockedAncestorPreventingUpdate(node, [](DisplayLockContext* context) {
    return !context->ShouldLayoutChildren();
  });
}

Element* DisplayLockUtilities::LockedAncestorPreventingStyle(const Node& node) {
  auto prevents_style = [](DisplayLockContext* context) {
    return !context->ShouldStyleChildren();
  };
  if (RuntimeEnabledFeatures::DisplayLockLayoutObjectEligibilityEnabled() &&
      node.IsScrollMarkerPseudoElement()) {
    if (!node.isConnected()) {
      return nullptr;
    }
    // `::scroll-marker` is styled under its originating element rather than
    // `ScrollMarkerGroup()`, which may be null when suppressed or live outside
    // a locked `content-visibility: hidden` ancestor.
    Element* originating = node.parentElement();
    return originating
               ? const_cast<Element*>(LockedInclusiveAncestorPreventingUpdate(
                     *originating, prevents_style))
               : nullptr;
  }
  return LockedAncestorPreventingUpdate(node, prevents_style);
}

#if DCHECK_IS_ON()
bool DisplayLockUtilities::AssertStyleAllowed(const Node& node) {
  if (node.GetDocument()
          .GetSlotAssignmentEngine()
          .HasPendingSlotAssignmentRecalc()) {
    return true;
  }
  return !LockedAncestorPreventingStyle(node);
}
#endif

bool DisplayLockUtilities::PrePaintBlockedInParentFrame(LayoutView* view) {
  auto* owner = view->GetFrameView()->GetFrame().OwnerLayoutObject();
  if (!owner)
    return false;

  auto* element = NearestLockedInclusiveAncestor(*owner);
  while (element) {
    if (!element->GetDisplayLockContext()->ShouldPrePaintChildren())
      return true;
    element = NearestLockedExclusiveAncestor(*element);
  }
  return false;
}

bool DisplayLockUtilities::IsAutoWithoutLayout(const LayoutObject& object) {
  auto* context = object.GetDisplayLockContext();
  if (!context)
    return false;
  return !context->IsLocked() && context->IsAuto() &&
         !context->HadLifecycleUpdateSinceLastUnlock();
}

// static
DisplayLockUtilities::RevealResult
DisplayLockUtilities::RevealAutoExpandableAncestors(const Node& target) {
  DCHECK(target.GetDocument().IsSVGDocument() ||
         !ScriptForbiddenScope::IsScriptForbidden() ||
         !base::FeatureList::IsEnabled(kTextFragmentFallbackInFinalizeAnchor));
  // https://html.spec.whatwg.org/#ancestor-revealing-algorithm
  enum class AncestorType {
    kDetails = 0,
    kHiddenUntilFound = 1,
  };
  HeapVector<std::pair<Member<HTMLElement>, AncestorType>> ancestors_to_reveal;

  for (Node& ancestor : AncestorTraversal<FlatTreeTraversal>(&target, true)) {
    if (HTMLElement* element = DynamicTo<HTMLElement>(ancestor)) {
      if (EqualIgnoringAsciiCase(
              element->FastGetAttribute(html_names::kHiddenAttr),
              keywords::kUntilFound)) {
        ancestors_to_reveal.push_back(
            std::make_pair(element, AncestorType::kHiddenUntilFound));
      }
    }
    if (auto* parent_details =
            DynamicTo<HTMLDetailsElement>(ancestor.parentNode())) {
      if (!parent_details->FastHasAttribute(html_names::kOpenAttr) &&
          parent_details->IsAssignedToContentSlot(ancestor)) {
        ancestors_to_reveal.push_back(
            std::make_pair(parent_details, AncestorType::kDetails));
      }
    }
  }

  RevealResult reveal_result;

  for (auto& reveal_pair : ancestors_to_reveal) {
    if (!reveal_pair.first->isConnected()) {
      return reveal_result;
    }
    if (reveal_pair.second == AncestorType::kHiddenUntilFound) {
      if (!EqualIgnoringAsciiCase(
              reveal_pair.first->FastGetAttribute(html_names::kHiddenAttr),
              keywords::kUntilFound)) {
        return reveal_result;
      }

      reveal_pair.first->DispatchEvent(
          *Event::CreateBubble(event_type_names::kBeforematch));
      if (!reveal_pair.first->isConnected() ||
          !EqualIgnoringAsciiCase(
              reveal_pair.first->FastGetAttribute(html_names::kHiddenAttr),
              keywords::kUntilFound)) {
        return reveal_result;
      }

      reveal_pair.first->removeAttribute(html_names::kHiddenAttr);
      reveal_result.revealed_hidden_until_found = true;
    } else {
      CHECK_EQ(reveal_pair.second, AncestorType::kDetails);
      if (reveal_pair.first->FastHasAttribute(html_names::kOpenAttr)) {
        return reveal_result;
      }
      reveal_pair.first->SetBooleanAttribute(html_names::kOpenAttr, true);
      reveal_result.revealed_details = true;
    }
  }

  return reveal_result;
}

static bool CheckSelf(const Node* node) {
  if (auto* element = DynamicTo<Element>(node)) {
    if (auto* context = element->GetDisplayLockContext()) {
      if (!context->ShouldPaintChildren())
        return true;
    }
  }
  return false;
}

bool DisplayLockUtilities::IsDisplayLockedPreventingPaintUnmemoized(
    const Node& node,
    bool inclusive_check) {
  return inclusive_check
             ? DisplayLockUtilities::LockedInclusiveAncestorPreventingPaint(
                   node)
             : DisplayLockUtilities::LockedAncestorPreventingPaint(node);
}

bool DisplayLockUtilities::IsDisplayLockedPreventingPaint(
    const Node* node,
    bool inclusive_check) {
  // If we have a memoizer, consult with it to see if we already know the
  // result. Otherwise, fallback to get-element versions.
  if (memoizer_) {
    // Consult memoizer with it to see if we already know the
    // result. Otherwise, fallback to get-element versions.
    auto memoized_result = memoizer_->IsNodeLocked(node);
    if (memoized_result) {
      bool final_result =
          *memoized_result || (inclusive_check && CheckSelf(node));
#if DCHECK_IS_ON()
      bool nonmemoized_result =
          IsDisplayLockedPreventingPaintUnmemoized(*node, inclusive_check);
      DCHECK_EQ(final_result, nonmemoized_result)
          << "\nMemoized result did not match non-memoized result for "
          << (inclusive_check ? "inclusive" : "non-inclusive") << " check."
          << "\n* node = " << node
          << "\n* Inclusive ancestor preventing paint: "
          << DisplayLockUtilities::LockedInclusiveAncestorPreventingPaint(*node)
          << "\n* Non-inclusive ancestor preventing paint: "
          << DisplayLockUtilities::LockedAncestorPreventingPaint(*node);
#endif

      // The memoizer can only be used for non-inclusive checks.
      return final_result;
    }
  } else {
    return inclusive_check
               ? DisplayLockUtilities::LockedInclusiveAncestorPreventingPaint(
                     *node)
               : DisplayLockUtilities::LockedAncestorPreventingPaint(*node);
  }

  // Do some sanity checks that we can early-out on.
  if (!node->isConnected() ||
      node->GetDocument()
              .GetDisplayLockDocumentState()
              .LockedDisplayLockCount() == 0 ||
      node->IsShadowRoot()) {
    return false;
  }

  // Compute the result by walking the tree and memoize the result.
  // Handle the inclusive check -- that is, check the node itself. Note that
  // it's important not to memoize that since the memoization consists of
  // ancestor checks only.
  if (inclusive_check && CheckSelf(node))
    return true;

  // Walk up the ancestor chain, and consult with both the memoizer and check
  // directly if we're skipping paint. When we find a result (or finish the
  // loop), then save the last visited ancestor (previous_ancestor) into the
  // memoizer. This ensures that any future calls in the similar subtree would
  // have to check one level less. In turn, this means that if we have many
  // calls, it will eventually only check only a few levels. This also keeps the
  // memoizer cache fairly small.
  const Node* previous_ancestor = node;
  for (Node& ancestor : AncestorTraversal(node)) {
    if (auto* ancestor_element = DynamicTo<Element>(ancestor)) {
      if (auto* context = ancestor_element->GetDisplayLockContext()) {
        // Note that technically we could do a similar approach to
        // IsLockedForAccessibility by recording whether this context is locked
        // but allow paint. However, that situation is not possible since all
        // locked contexts always prevent paint.
        DCHECK(!context->IsLocked() || !context->ShouldPaintChildren());
        if (!context->ShouldPaintChildren()) {
          memoizer_->NotifyLocked(previous_ancestor);
          return true;
        }
      }
    }

    auto result = memoizer_->IsNodeLocked(&ancestor);
    if (result) {
      // Propagate the result to the previous_ancestor as well. Note that if
      // `ancestor` is in an unlocked subtree then `previous_ancestor` must also
      // be in such a subtree because the only way it isn't is if `ancestor` is
      // itself locked, which is checked above.
      if (*result)
        memoizer_->NotifyLocked(previous_ancestor);
      else
        memoizer_->NotifyUnlocked(previous_ancestor);
      return *result;
    }

    // Update previous ancestor!
    previous_ancestor = &ancestor;
  }

  // If we reached the end of the loop, then last node that we visited is not
  // locked.
  memoizer_->NotifyUnlocked(previous_ancestor);
  return false;
}

bool DisplayLockUtilities::IsDisplayLockedPreventingPaint(
    const LayoutObject* object) {
  // If we don't have a memoizer, fall back to the get-element version.
  if (!memoizer_)
    return DisplayLockUtilities::LockedAncestorPreventingPaint(*object);

  bool inclusive_check = false;
  // Find a node to check.
  while (object) {
    if (const auto* node = object->GetNode())
      return IsDisplayLockedPreventingPaint(node, inclusive_check);
    object = object->Parent();
    // If we went to the parent, all future node calls are inclusive.
    inclusive_check = true;
  }
  return false;
}

bool DisplayLockUtilities::IsUnlockedQuickCheck(const Node& node) {
  if (node.GetDocument()
          .GetDisplayLockDocumentState()
          .LockedDisplayLockCount() == 0) {
    return true;
  }
  if (memoizer_) {
    auto result = memoizer_->IsNodeLocked(&node);
    if (result)
      return !*result;
  }
  return false;
}

bool DisplayLockUtilities::IsPotentialStyleRecalcRoot(const Node& node) {
  auto* element = DynamicTo<Element>(node);
  if (!element)
    return false;
  auto* context = element->GetDisplayLockContext();
  if (!context)
    return false;
  if (context->StyleTraversalWasBlocked())
    return true;
  if (!context->ShouldStyleChildren())
    return context->IsElementDirtyForStyleRecalc();
  return false;
}

void DisplayLockUtilities::NotifyStyleWasSkippedForContainer(const Node& node) {
  if (!RuntimeEnabledFeatures::
          DisplayLockPropagateDirtyBitsWhenAllowedEnabled()) {
    return;
  }
  Document& document = node.GetDocument();
  if (!document.GetDisplayLockDocumentState().HasActivatableLocks() ||
      !DisplayLockContext::ShouldAllowStyleForAccessibility(document)) {
    return;
  }
  const StyleEngine& style_engine = document.GetStyleEngine();
  Element* interleaving_root = nullptr;
  if (style_engine.InInterleavedStyleRecalc()) {
    interleaving_root = style_engine.GetInterleavingRecalcRoot();
    // A null interleaving root during interleaved style recalc means the root
    // is a pseudo-element, whose ancestors are already in layout.
    if (!interleaving_root) {
      return;
    }
  }
  SlotAssignmentRecalcForbiddenScope forbid_slot_recalc;
  for (Node& ancestor : FlatTreeTraversal::InclusiveAncestorsOf(node)) {
    if (&ancestor == interleaving_root) {
      break;
    }
    auto* element = DynamicTo<Element>(ancestor);
    if (!element) {
      continue;
    }
    if (DisplayLockContext* context = element->GetDisplayLockContext()) {
      context->NotifyStyleWasSkippedForContainer();
    }
  }
}

// static
bool DisplayLockUtilities::HasLockedOrBlockedStyleInclusiveAncestorNoRecalc(
    const Element& element) {
  if (element.GetDocument().GetDisplayLockDocumentState().DisplayLockCount() ==
      0) {
    return false;
  }
  for (const Element* ancestor = &element; ancestor;
       ancestor = ancestor->FlatTreeParentForChildDirty()) {
    if (const DisplayLockContext* context = ancestor->GetDisplayLockContext()) {
      if (context->IsLocked() || context->StyleTraversalWasBlocked()) {
        return true;
      }
    }
  }
  return false;
}

}  // namespace blink
