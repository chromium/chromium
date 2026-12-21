// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/display_lock/display_lock_document_state.h"

#include "base/check.h"
#include "base/check_op.h"
#include "base/trace_event/trace_event.h"
#include "third_party/blink/renderer/core/css/style_change_reason.h"
#include "third_party/blink/renderer/core/css/style_engine.h"
#include "third_party/blink/renderer/core/display_lock/display_lock_context.h"
#include "third_party/blink/renderer/core/display_lock/display_lock_utilities.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/element.h"
#include "third_party/blink/renderer/core/dom/flat_tree_traversal.h"
#include "third_party/blink/renderer/core/dom/range.h"
#include "third_party/blink/renderer/core/dom/slot_assignment_recalc_forbidden_scope.h"
#include "third_party/blink/renderer/core/dom/slot_assignment_recalc_in_progress_scope.h"
#include "third_party/blink/renderer/core/frame/local_frame_view.h"
#include "third_party/blink/renderer/core/frame/web_feature.h"
#include "third_party/blink/renderer/core/inspector/console_message.h"
#include "third_party/blink/renderer/core/intersection_observer/intersection_observer.h"
#include "third_party/blink/renderer/core/intersection_observer/intersection_observer_entry.h"
#include "third_party/blink/renderer/core/layout/layout_block.h"
#include "third_party/blink/renderer/core/style/computed_style.h"
#include "third_party/blink/renderer/core/view_transition/view_transition_utils.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_hash_set.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_vector.h"
#include "third_party/blink/renderer/platform/heap/member.h"
#include "third_party/blink/renderer/platform/runtime_enabled_features.h"

namespace {

const char kForcedRendering[] =
    "Rendering was performed in a subtree hidden by content-visibility.";
const char kForcedRenderingMax[] =
    "Rendering was performed in a subtree hidden by content-visibility. "
    "Further messages will be suppressed.";
constexpr unsigned kMaxConsoleMessages = 500;

}  // namespace

namespace blink {

namespace {

bool IsOutsideInterleavingRoot(const Element& element,
                               const Element* interleaving_root) {
  return interleaving_root &&
         (&element == interleaving_root ||
          !FlatTreeTraversal::ContainsIncludingPseudoElement(*interleaving_root,
                                                             element));
}

}  // namespace

DisplayLockDocumentState::DisplayLockDocumentState(Document* document)
    : document_(document) {}

void DisplayLockDocumentState::Trace(Visitor* visitor) const {
  visitor->Trace(document_);
  visitor->Trace(intersection_observer_);
  visitor->Trace(display_lock_contexts_);
  visitor->Trace(focused_display_lock_contexts_);
  visitor->Trace(view_transition_display_lock_contexts_);
  visitor->Trace(pending_containment_validation_contexts_);
  visitor->Trace(forced_node_infos_);
  visitor->Trace(forced_range_infos_);
}

void DisplayLockDocumentState::AddDisplayLockContext(
    DisplayLockContext* context) {
  CHECK(context);
  auto result = display_lock_contexts_.insert(context);
  CHECK(result.is_new_entry);
  if (context->SubtreeHasFocus()) {
    auto focused_result = focused_display_lock_contexts_.insert(context);
    CHECK(focused_result.is_new_entry);
  } else {
    CHECK(!focused_display_lock_contexts_.Contains(context));
  }
  if (context->DescendantIsViewTransitionElement()) {
    auto vt_result = view_transition_display_lock_contexts_.insert(context);
    CHECK(vt_result.is_new_entry);
  } else {
    CHECK(!view_transition_display_lock_contexts_.Contains(context));
  }
  context->SetShouldUnlockAutoForPrint(printing_);
}

void DisplayLockDocumentState::RemoveDisplayLockContext(
    DisplayLockContext* context) {
  CHECK(context);
  auto it = display_lock_contexts_.find(context);
  CHECK(it != display_lock_contexts_.end());
  display_lock_contexts_.erase(it);

  auto focused_it = focused_display_lock_contexts_.find(context);
  CHECK_EQ(focused_it != focused_display_lock_contexts_.end(),
           context->SubtreeHasFocus());
  if (focused_it != focused_display_lock_contexts_.end()) {
    focused_display_lock_contexts_.erase(focused_it);
  }
  auto vt_it = view_transition_display_lock_contexts_.find(context);
  CHECK_EQ(vt_it != view_transition_display_lock_contexts_.end(),
           context->DescendantIsViewTransitionElement());
  if (vt_it != view_transition_display_lock_contexts_.end()) {
    view_transition_display_lock_contexts_.erase(vt_it);
  }
  pending_containment_validation_contexts_.erase(context);
}

void DisplayLockDocumentState::AddPendingContainmentValidation(
    DisplayLockContext* context) {
  pending_containment_validation_contexts_.insert(context);
}

void DisplayLockDocumentState::RemovePendingContainmentValidation(
    DisplayLockContext* context) {
  pending_containment_validation_contexts_.erase(context);
}

HeapVector<Member<DisplayLockContext>>
DisplayLockDocumentState::TakePendingContainmentValidation() {
  HeapVector<Member<DisplayLockContext>> pending_contexts(
      pending_containment_validation_contexts_);
  pending_containment_validation_contexts_.clear();
  return pending_contexts;
}

void DisplayLockDocumentState::AddFocusedDisplayLockContext(
    DisplayLockContext* context) {
  CHECK(context);
  CHECK(context->SubtreeHasFocus());
  CHECK(display_lock_contexts_.Contains(context));
  auto result = focused_display_lock_contexts_.insert(context);
  CHECK(result.is_new_entry);
}

void DisplayLockDocumentState::RemoveFocusedDisplayLockContext(
    DisplayLockContext* context) {
  CHECK(context);
  CHECK(!context->SubtreeHasFocus());
  CHECK(display_lock_contexts_.Contains(context));
  auto it = focused_display_lock_contexts_.find(context);
  CHECK(it != focused_display_lock_contexts_.end());
  focused_display_lock_contexts_.erase(it);
}

void DisplayLockDocumentState::AddViewTransitionDisplayLockContext(
    DisplayLockContext* context) {
  CHECK(context);
  CHECK(context->DescendantIsViewTransitionElement());
  CHECK(display_lock_contexts_.Contains(context));
  auto result = view_transition_display_lock_contexts_.insert(context);
  CHECK(result.is_new_entry);
}

void DisplayLockDocumentState::RemoveViewTransitionDisplayLockContext(
    DisplayLockContext* context) {
  CHECK(context);
  CHECK(!context->DescendantIsViewTransitionElement());
  CHECK(display_lock_contexts_.Contains(context));
  auto it = view_transition_display_lock_contexts_.find(context);
  CHECK(it != view_transition_display_lock_contexts_.end());
  view_transition_display_lock_contexts_.erase(it);
}

#if DCHECK_IS_ON()
void DisplayLockDocumentState::VerifyDisplayLockContextBookkeeping() const {
  wtf_size_t focused_count = 0;
  wtf_size_t view_transition_count = 0;
  for (DisplayLockContext* context : display_lock_contexts_) {
    DCHECK(context);
    DCHECK_EQ(focused_display_lock_contexts_.Contains(context),
              context->SubtreeHasFocus());
    if (context->SubtreeHasFocus()) {
      ++focused_count;
    }
    DCHECK_EQ(view_transition_display_lock_contexts_.Contains(context),
              context->DescendantIsViewTransitionElement());
    if (context->DescendantIsViewTransitionElement()) {
      ++view_transition_count;
    }
  }
  DCHECK_EQ(focused_display_lock_contexts_.size(), focused_count);
  DCHECK_EQ(view_transition_display_lock_contexts_.size(),
            view_transition_count);
}
#endif

int DisplayLockDocumentState::DisplayLockCount() const {
  return display_lock_contexts_.size();
}

int DisplayLockDocumentState::FocusedDisplayLockCount() const {
  return focused_display_lock_contexts_.size();
}

int DisplayLockDocumentState::
    DescendantIsViewTransitionElementDisplayLockCount() const {
  return view_transition_display_lock_contexts_.size();
}

void DisplayLockDocumentState::AddLockedDisplayLock() {
  TRACE_COUNTER_ID1(TRACE_DISABLED_BY_DEFAULT("blink.debug.display_lock"),
                    "LockedDisplayLockCount", TRACE_ID_LOCAL(this),
                    locked_display_lock_count_);
  ++locked_display_lock_count_;
  last_lock_update_timestamp_ = base::TimeTicks::Now();
}

void DisplayLockDocumentState::RemoveLockedDisplayLock() {
  DCHECK(locked_display_lock_count_);
  --locked_display_lock_count_;
  last_lock_update_timestamp_ = base::TimeTicks::Now();
  TRACE_COUNTER_ID1(TRACE_DISABLED_BY_DEFAULT("blink.debug.display_lock"),
                    "LockedDisplayLockCount", TRACE_ID_LOCAL(this),
                    locked_display_lock_count_);
}

int DisplayLockDocumentState::LockedDisplayLockCount() const {
  return locked_display_lock_count_;
}

void DisplayLockDocumentState::IncrementDisplayLockBlockingAllActivation() {
  ++display_lock_blocking_all_activation_count_;
}

void DisplayLockDocumentState::DecrementDisplayLockBlockingAllActivation() {
  DCHECK(display_lock_blocking_all_activation_count_);
  --display_lock_blocking_all_activation_count_;
}

int DisplayLockDocumentState::DisplayLockBlockingAllActivationCount() const {
  return display_lock_blocking_all_activation_count_;
}

base::TimeTicks DisplayLockDocumentState::GetLockUpdateTimestamp() {
  return last_lock_update_timestamp_;
}

void DisplayLockDocumentState::RegisterDisplayLockActivationObservation(
    Element* element) {
  EnsureIntersectionObserver().observe(element);
}

void DisplayLockDocumentState::UnregisterDisplayLockActivationObservation(
    Element* element) {
  EnsureIntersectionObserver().unobserve(element);
}

IntersectionObserver& DisplayLockDocumentState::EnsureIntersectionObserver() {
  if (!intersection_observer_) {
    // Use kDeliverDuringPostLayoutSteps method, since we will either notify the
    // display lock synchronously and re-run layout, or delay delivering the
    // signal to the display lock context until the next frame's rAF callbacks
    // have run. This means for the duration of the idle time that follows, we
    // should always have clean layout.
    //
    // Note that we use 150% margin (on the viewport) so that we get the
    // observation before the element enters the viewport.
    //
    // Paint containment requires using the overflow clip edge. To do otherwise
    // results in overflow-clip-margin not being painted in certain scenarios.
    intersection_observer_ = IntersectionObserver::Create(
        *document_,
        BindRepeating(
            &DisplayLockDocumentState::ProcessDisplayLockActivationObservation,
            WrapWeakPersistent(this)),
        LocalFrameMetricsAggregator::kDisplayLockIntersectionObserver,
        IntersectionObserver::Params{
            .margin = {Length::Percent(kViewportMarginPercentage)},
            .margin_target = IntersectionObserver::kApplyMarginToTarget,
            .thresholds = {std::numeric_limits<float>::min()},
            .behavior = IntersectionObserver::kDeliverDuringPostLayoutSteps,
            .use_overflow_clip_edge = true,
        });
  }
  return *intersection_observer_;
}

void DisplayLockDocumentState::ProcessDisplayLockActivationObservation(
    const HeapVector<Member<IntersectionObserverEntry>>& entries) {
  DCHECK(document_);
  DCHECK(document_->View());
  bool had_asynchronous_notifications = false;
  for (auto& entry : entries) {
    auto* context = entry->target()->GetDisplayLockContext();
    DCHECK(context);
    if (context->HadAnyViewportIntersectionNotifications()) {
      if (entry->isIntersecting()) {
        document_->View()->EnqueueStartOfLifecycleTask(
            BindOnce(&DisplayLockContext::NotifyIsIntersectingViewport,
                     WrapWeakPersistent(context)));
      } else {
        document_->View()->EnqueueStartOfLifecycleTask(
            BindOnce(&DisplayLockContext::NotifyIsNotIntersectingViewport,
                     WrapWeakPersistent(context)));
      }
      had_asynchronous_notifications = true;
    } else {
      if (entry->isIntersecting())
        context->NotifyIsIntersectingViewport();
      else
        context->NotifyIsNotIntersectingViewport();
    }
  }

  // If we had any asynchronous notifications, they would be delivered before
  // the next lifecycle. Ensure to schedule a frame so that this process
  // happens.
  if (had_asynchronous_notifications) {
    // Note that since we're processing this from within the lifecycle, post a
    // task to schedule a new frame (direct call would be ignored inside a
    // lifecycle).
    document_->GetTaskRunner(TaskType::kInternalFrameLifecycleControl)
        ->PostTask(FROM_HERE,
                   BindOnce(&DisplayLockDocumentState::ScheduleAnimation,
                            WrapWeakPersistent(this)));
  }
}

void DisplayLockDocumentState::ScheduleAnimation() {
  if (document_ && document_->View())
    document_->View()->ScheduleAnimation();
}

DisplayLockDocumentState::ScopedForceActivatableDisplayLocks
DisplayLockDocumentState::GetScopedForceActivatableLocks(
    bool include_auto_locks) {
  return ScopedForceActivatableDisplayLocks(this, include_auto_locks);
}

bool DisplayLockDocumentState::HasActivatableLocks() const {
  return LockedDisplayLockCount() != DisplayLockBlockingAllActivationCount();
}

bool DisplayLockDocumentState::ActivatableDisplayLocksForced(
    bool is_auto) const {
  return is_auto ? auto_display_locks_forced_ > 0
                 : non_auto_display_locks_forced_ > 0;
}

bool DisplayLockDocumentState::ShouldDeferFlatTreeTraversal() const {
  // During DOM removal, ShadowRoot::RemovedFrom() can remove a dirty shadow
  // root from the document's slot assignment recalc set before descendants are
  // removed, so IsSlotAssignmentDirty() may already be false while walking the
  // flat tree would still trigger a forbidden slot assignment recalc.
  return SlotAssignmentRecalcInProgressScope::IsActive() ||
         (SlotAssignmentRecalcForbiddenScope::IsForbidden() &&
          (document_->IsSlotAssignmentDirty() ||
           document_->GetStyleEngine().InDOMRemoval()));
}

bool DisplayLockDocumentState::IsInStyleOrLayout() const {
  return document_->InStyleRecalc() ||
         document_->GetStyleEngine().InRebuildLayoutTree() ||
         (document_->View() && document_->View()->IsInPerformLayout());
}

bool DisplayLockDocumentState::ShouldDeferTopLayerUpdate() const {
  return ShouldDeferFlatTreeTraversal() || IsInStyleOrLayout();
}

void DisplayLockDocumentState::ScheduleTopLayerChecks() {
  if (display_lock_contexts_.empty()) {
    return;
  }
  for (auto context : display_lock_contexts_) {
    // If making every DisplayLockContext check whether its in the top layer
    // is too slow, then we could actually repeat
    // MarkAncestorContextsHaveTopLayerElement in the next frame instead.
    context->ScheduleTopLayerCheck();
  }
  // DisplayLockContext::ScheduleTopLayerCheck() calls
  // PageAnimator::ScheduleVisualUpdate(), which drops requests while a
  // lifecycle update for painting is active. Schedule directly on the view
  // when deferring during style or layout so WillStartLifecycleUpdate() runs
  // on the next frame.
  if (IsInStyleOrLayout()) {
    ScheduleAnimation();
  }
}

bool DisplayLockDocumentState::NeedsNodeMoveUpdate() const {
  return !display_lock_contexts_.empty() &&
         (!document_->TopLayerElements().empty() ||
          document_->FocusedElement() ||
          !focused_display_lock_contexts_.empty() ||
          ViewTransitionUtils::HasAnyActiveTransition(*document_) ||
          !view_transition_display_lock_contexts_.empty());
}

void DisplayLockDocumentState::ProcessFlatTreeMovedNodes() {
  if (!document_->TopLayerElements().empty()) {
    // Flat-tree moves via moveBefore() or slot reassignment keep open
    // popovers/dialogs in the top layer without calling
    // ElementAddedToTopLayer() or ElementRemovedFromTopLayer(). Recompute which
    // display locks have top-layer descendants now that slot assignments are
    // clean. This must happen even if no locks are currently locked (so
    // unlocked locks update SubtreeHasTopLayerElement()) and before checking
    // LockedAncestorPreventingStyle() (as a moved top-layer descendant unlocks
    // an off-screen content-visibility:auto ancestor).
    UpdateTopLayerElementAncestorLocks();
  }
  UpdateFocusInclusiveAncestorLocks();
  // Moving a node in the flat tree (moveBefore() or slot reassignment) can
  // change which display locks have a view-transition participant below them,
  // without any notification from the view transition itself. Recompute the
  // ancestor flags now, before style recalc, so that a lock's state does not
  // change mid-recalc (crbug.com/591883275).
  NotifyViewTransitionPseudoTreeChanged();
}

void DisplayLockDocumentState::ElementAddedToTopLayer(Element* element) {
  // ::backdrop is added to the top layer alongside or after its originating
  // element, which already owns top-layer display-lock state. Updating locks
  // when ::backdrop is created during style recalc would mutate unrelated locks
  // while `CanDirtyStyle()` is false.
  if (display_lock_contexts_.empty() || element->IsBackdropPseudoElement()) {
    return;
  }

  if (ShouldDeferTopLayerUpdate()) {
    ScheduleTopLayerChecks();
    return;
  }

  // MarkAncestorContextsHaveTopLayerElement walks up from the element
  // and notifies ancestor locks, but does not notify the element's own
  // lock. If the top layer element itself has a content-visibility:auto
  // lock, notify it as well.
  if (auto* context = element->GetDisplayLockContext()) {
    context->NotifyHasTopLayerElement();
  }

  if (MarkAncestorContextsHaveTopLayerElement(element)) {
    auto detaching_scope = ScopedDetachingTopLayerElements();
    StyleEngine& style_engine = document_->GetStyleEngine();
    std::optional<StyleEngine::DetachLayoutTreeScope> detach_scope;
    if (!document_->InStyleRecalc() && !style_engine.InDetachLayoutTree()) {
      detach_scope.emplace(style_engine);
    }
    element->DetachLayoutTree();
    style_engine.UpdateStyleRecalcRootAfterDetach();
  }
}

void DisplayLockDocumentState::ElementRemovedFromTopLayer(Element* element) {
  // Suppress re-entrant updates while detaching top-layer layout trees.
  if (detaching_top_layer_elements_) {
    return;
  }
  // ::backdrop is disposed during style recalc and is removed from the top
  // layer before its originating element notifies here. Recomputing locks for
  // ::backdrop would risk unlocking an unrelated lock mid-recalc.
  if (element->IsBackdropPseudoElement()) {
    return;
  }
  UpdateTopLayerElementAncestorLocks();
}

void DisplayLockDocumentState::UpdateTopLayerElementAncestorLocks() {
  if (display_lock_contexts_.empty()) {
    return;
  }
  // When no top-layer elements remain, this only clears flags without walking
  // the flat tree, so we only need to defer flat-tree traversal when elements
  // remain.
  if (IsInStyleOrLayout() || (!document_->TopLayerElements().empty() &&
                              ShouldDeferFlatTreeTraversal())) {
    ScheduleTopLayerChecks();
    return;
  }

  HeapHashSet<Member<DisplayLockContext>> contexts_with_top_layer;
  HeapVector<Member<Element>> elements_to_detach;
  // Make a copy since FlatTreeTraversal in
  // MarkAncestorContextsHaveTopLayerElement() can trigger a pending slot
  // assignment recalc that mutates Document::TopLayerElements().
  HeapVector<Member<Element>> top_layer_elements =
      document_->TopLayerElements();
  for (auto& element : top_layer_elements) {
    // FlatTreeTraversal in a prior iteration can trigger a slot assignment
    // recalc that removes another element from the top layer.
    if (!element->IsInTopLayer()) {
      continue;
    }
    // ::backdrop's originating element is already in `TopLayerElements()` and
    // owns top-layer display-lock state.
    if (element->IsBackdropPseudoElement()) {
      continue;
    }
    if (auto* context = element->GetDisplayLockContext()) {
      contexts_with_top_layer.insert(context);
      context->NotifyHasTopLayerElement();
    }
    if (MarkAncestorContextsHaveTopLayerElement(element.Get(),
                                                &contexts_with_top_layer) &&
        (element->GetLayoutObject() || element->GetComputedStyle())) {
      elements_to_detach.push_back(element.Get());
    }
  }

  for (auto context : display_lock_contexts_) {
    if (!contexts_with_top_layer.Contains(context)) {
      context->ClearHasTopLayerElement();
    }
  }

  if (!elements_to_detach.empty()) {
    auto detaching_scope = ScopedDetachingTopLayerElements();
    StyleEngine& style_engine = document_->GetStyleEngine();
    std::optional<StyleEngine::DetachLayoutTreeScope> detach_scope;
    if (!document_->InStyleRecalc() && !style_engine.InDetachLayoutTree()) {
      detach_scope.emplace(style_engine);
    }
    for (auto& element : elements_to_detach) {
      if (element->IsInTopLayer() &&
          (element->GetLayoutObject() || element->GetComputedStyle())) {
        element->DetachLayoutTree();
        style_engine.UpdateStyleRecalcRootAfterDetach();
      }
    }
  }
}

bool DisplayLockDocumentState::MarkAncestorContextsHaveTopLayerElement(
    Element* element,
    HeapHashSet<Member<DisplayLockContext>>* contexts_with_top_layer) {
  CHECK(!element->IsBackdropPseudoElement());
  if (display_lock_contexts_.empty()) {
    return false;
  }

  bool had_locked_ancestor = false;
  auto* ancestor = element;
  while ((ancestor = FlatTreeTraversal::ParentElement(*ancestor))) {
    if (auto* context = ancestor->GetDisplayLockContext()) {
      if (contexts_with_top_layer) {
        contexts_with_top_layer->insert(context);
      }
      context->NotifyHasTopLayerElement();
      had_locked_ancestor |= context->IsLocked();
    }
  }
  return had_locked_ancestor;
}

void DisplayLockDocumentState::UpdateFocusInclusiveAncestorLocks() {
  if (display_lock_contexts_.empty()) {
    CHECK(focused_display_lock_contexts_.empty());
    return;
  }
  if (ShouldDeferFlatTreeTraversal()) {
    for (DisplayLockContext* context : display_lock_contexts_) {
      context->ScheduleSubtreeChecks();
    }
    return;
  }

  HeapHashSet<Member<DisplayLockContext>> focus_contexts;
  if (Element* focused = document_->FocusedElement();
      focused && focused->isConnected() && document_->View()) {
    DisplayLockUtilities::CollectInclusiveAncestorDisplayLocks(*focused,
                                                               focus_contexts);
  }

  for (DisplayLockContext* context : focus_contexts) {
    context->NotifySubtreeGainedFocus();
  }
  if (!focused_display_lock_contexts_.empty()) {
    HeapVector<Member<DisplayLockContext>> contexts(
        focused_display_lock_contexts_);
    for (DisplayLockContext* context : contexts) {
      CHECK(display_lock_contexts_.Contains(context));
      CHECK(context->SubtreeHasFocus());
      if (!focus_contexts.Contains(context)) {
        context->NotifySubtreeLostFocus();
      }
    }
  }
  CHECK_EQ(focused_display_lock_contexts_.size(), focus_contexts.size());
#if DCHECK_IS_ON()
  VerifyDisplayLockContextBookkeeping();
#endif
}

void DisplayLockDocumentState::NotifyViewTransitionPseudoTreeChanged() {
  if (display_lock_contexts_.empty()) {
    CHECK(view_transition_display_lock_contexts_.empty());
    return;
  }

  // Fast-path when no view transition is active and no display lock has
  // `kDescendantIsViewTransitionElement` set. Checking the tracked set in
  // addition to `HasAnyActiveTransition()` is defensive: if an
  // end-of-transition notification was deferred while slot assignment was
  // dirty, a synchronous style update before the next frame's
  // `WillStartLifecycleUpdate()` still clears stale flags.
  if (!ViewTransitionUtils::HasAnyActiveTransition(*document_) &&
      view_transition_display_lock_contexts_.empty()) {
    return;
  }

  if (ShouldDeferFlatTreeTraversal()) {
    for (DisplayLockContext* context : display_lock_contexts_) {
      context->ScheduleSubtreeChecks();
    }
    return;
  }

  // Keep in sync with
  // DisplayLockContext::DetermineIfDescendantIsViewTransitionElement().
  // A content-visibility: auto display lock should unlock for an active view
  // transition when a participating element of any active transition
  // (document-level or element-scoped) is a strict flat-tree descendant of the
  // lock. When the locked element itself is a participating element, it stays
  // locked.
  //
  // Participants are not discovered inside already-locked subtrees, so this
  // prevents an ancestor lock from locking if its state changes after capture
  // (e.g. scrolling offscreen or gaining content-visibility: auto) and unlocks
  // an ancestor when an active participant moves into a locked subtree via
  // moveBefore() or slot reassignment.
  //
  // TODO(https://github.com/w3c/csswg-drafts/issues/14969): For now, treat all
  // strict flat-tree ancestors (including a scoped transition's scope and its
  // ancestors) as relevant to the user while a capture is active. Revisit if
  // the CSSWG decides locks at or above a scoped transition root should remain
  // locked.
  HeapHashSet<Member<DisplayLockContext>>
      new_view_transition_display_lock_contexts;
  if (document_->View()) {
    ViewTransitionUtils::ForEachTransitioningElement(
        *document_, [&](Element& transitioning_element) {
          for (Element* ancestor =
                   FlatTreeTraversal::ParentElement(transitioning_element);
               ancestor;
               ancestor = FlatTreeTraversal::ParentElement(*ancestor)) {
            if (ancestor->IsPseudoElement()) {
              continue;
            }
            if (auto* context = ancestor->GetDisplayLockContext()) {
              new_view_transition_display_lock_contexts.insert(context);
            }
          }
        });
  }

  HeapVector<Member<DisplayLockContext>> contexts_to_reset;
  for (DisplayLockContext* context : view_transition_display_lock_contexts_) {
    CHECK(display_lock_contexts_.Contains(context));
    CHECK(context->DescendantIsViewTransitionElement());
    if (!new_view_transition_display_lock_contexts.Contains(context)) {
      contexts_to_reset.push_back(context);
    }
  }
  for (DisplayLockContext* context : contexts_to_reset) {
    context->ResetDescendantIsViewTransitionElement();
  }
  for (DisplayLockContext* context :
       new_view_transition_display_lock_contexts) {
    context->SetDescendantIsViewTransitionElement();
  }
  CHECK_EQ(view_transition_display_lock_contexts_.size(),
           new_view_transition_display_lock_contexts.size());
#if DCHECK_IS_ON()
  VerifyDisplayLockContextBookkeeping();
#endif
}

void DisplayLockDocumentState::NotifySelectionRemoved() {
  HeapVector<Member<DisplayLockContext>> contexts(display_lock_contexts_);
  for (auto& context : contexts) {
    context->NotifySubtreeLostSelection();
  }
}

void DisplayLockDocumentState::BeginNodeForcedScope(
    const Node* node,
    bool self_was_forced,
    DisplayLockUtilities::ScopedForcedUpdate::Impl* impl) {
  forced_node_infos_.push_back(ForcedNodeInfo(node, self_was_forced, impl));
}

void DisplayLockDocumentState::BeginRangeForcedScope(
    const Range* range,
    DisplayLockUtilities::ScopedForcedUpdate::Impl* impl) {
  forced_range_infos_.push_back(ForcedRangeInfo(range, impl));
}

void DisplayLockDocumentState::EndForcedScope(
    DisplayLockUtilities::ScopedForcedUpdate::Impl* impl) {
  for (wtf_size_t i = 0; i < forced_node_infos_.size(); ++i) {
    if (forced_node_infos_[i].Chain() == impl) {
      forced_node_infos_.EraseAt(i);
      return;
    }
  }
  for (wtf_size_t i = 0; i < forced_range_infos_.size(); ++i) {
    if (forced_range_infos_[i].Chain() == impl) {
      forced_range_infos_.EraseAt(i);
      return;
    }
  }
  // We should always find a scope to erase.
  NOTREACHED();
}

void DisplayLockDocumentState::EnsureMinimumForcedPhase(
    DisplayLockContext::ForcedPhase phase) {
  for (auto& info : forced_node_infos_)
    info.Chain()->EnsureMinimumForcedPhase(phase);
  for (auto& info : forced_range_infos_)
    info.Chain()->EnsureMinimumForcedPhase(phase);
}

void DisplayLockDocumentState::ForceLockIfNeeded(Element* element) {
  DCHECK(element->GetDisplayLockContext());
  for (ForcedNodeInfo& info : forced_node_infos_)
    info.ForceLockIfNeeded(element);
  for (ForcedRangeInfo& info : forced_range_infos_)
    info.ForceLockIfNeeded(element);
}

void DisplayLockDocumentState::ForcedNodeInfo::ForceLockIfNeeded(
    Element* new_locked_element) {
  // Disconnected nodes cannot be inside a newly locked connected element, and
  // walking their flat-tree ancestors during style recalc can trigger slot
  // assignment recalc on a disconnected dirty shadow root while forbidden.
  if (!node_->isConnected()) {
    return;
  }
  auto ancestor_view = self_forced_
                           ? FlatTreeTraversal::InclusiveAncestorsOf(*node_)
                           : FlatTreeTraversal::AncestorsOf(*node_);
  for (Node& ancestor : ancestor_view) {
    if (new_locked_element == &ancestor) {
      chain_->AddForcedUpdateScopeForContext(
          new_locked_element->GetDisplayLockContext());
      break;
    }
  }
}

void DisplayLockDocumentState::ForcedRangeInfo::ForceLockIfNeeded(
    Element* new_locked_element) {
  // Same as ForcedNodeInfo::ForceLockIfNeeded(): skip disconnected ranges so
  // InclusiveAncestorsOfRange() does not walk flat-tree ancestors of a
  // disconnected dirty shadow root while slot assignment recalc is forbidden.
  if (!range_->FirstNode() || !range_->FirstNode()->isConnected()) {
    return;
  }
  for (Element* element :
       DisplayLockUtilities::InclusiveAncestorsOfRange(*range_)) {
    if (element == new_locked_element) {
      chain_->AddForcedUpdateScopeForContext(
          new_locked_element->GetDisplayLockContext());
    }
  }
}

// ScopedForcedActivatableDisplayLocks implementation -----------
DisplayLockDocumentState::ScopedForceActivatableDisplayLocks::
    ScopedForceActivatableDisplayLocks() = default;

DisplayLockDocumentState::ScopedForceActivatableDisplayLocks::
    ScopedForceActivatableDisplayLocks(DisplayLockDocumentState* state,
                                       bool include_auto_locks) {
  CHECK(state);
  states_.emplace_back(state, include_auto_locks);
  bool is_newly_forced = ++state->non_auto_display_locks_forced_ == 1;
  if (include_auto_locks) {
    is_newly_forced |= ++state->auto_display_locks_forced_ == 1;
  }
  if (is_newly_forced) {
    HeapVector<Member<DisplayLockContext>> contexts(
        state->display_lock_contexts_);
    for (auto& context : contexts) {
      if (context->HasElement()) {
        context->DidForceActivatableDisplayLocks();
      } else {
        // This used to be a DUMP_WILL_BE_NOTREACHED(), but the crash volume was
        // too high. See crbug.com/41494130
        DCHECK(false)
            << "The DisplayLockContext's element has been garbage collected or"
            << " otherwise deleted, but the DisplayLockContext is still alive!"
            << " This shouldn't happen and could cause a crash. See"
            << " crbug.com/1230206";
      }
    }
  }
}

DisplayLockDocumentState::ScopedForceActivatableDisplayLocks::
    ScopedForceActivatableDisplayLocks(
        ScopedForceActivatableDisplayLocks&& other) = default;

void DisplayLockDocumentState::ScopedForceActivatableDisplayLocks::Add(
    ScopedForceActivatableDisplayLocks&& other) {
  CHECK_NE(&other, this);
  states_.append_range(other.states_);
  other.states_.clear();
}

DisplayLockDocumentState::ScopedForceActivatableDisplayLocks::
    ~ScopedForceActivatableDisplayLocks() {
  for (const auto& [state, include_auto_locks] : states_) {
    if (include_auto_locks) {
      CHECK_GT(state->auto_display_locks_forced_, 0);
      --state->auto_display_locks_forced_;
    }
    CHECK_GT(state->non_auto_display_locks_forced_, 0);
    --state->non_auto_display_locks_forced_;
  }
}

DisplayLockDocumentState::ValidationLoopScope::ValidationLoopScope(
    Document& document)
    : document_(document),
      enabled_(
          RuntimeEnabledFeatures::DisplayLockLayoutObjectEligibilityEnabled()) {
  if (!enabled_) {
    return;
  }
  // `ValidationLoopScope` instances may nest (for example, post-layout
  // validation in `LocalFrameView::UpdateStyleAndLayoutInternal()` wraps the
  // per-rebuild loop in `StyleEngine::RecalcStyleAndRebuildLayoutTree()`),
  // but a new scope must never be created re-entrantly while
  // `ValidatePendingDisplayLocks()` is actively running.
  CHECK(!document_.GetDisplayLockDocumentState().InContainmentValidation());
}

DisplayLockDocumentState::ValidationLoopScope::~ValidationLoopScope() {
  if (!enabled_) {
    return;
  }
  CHECK(!is_retrying_)
      << "ValidationLoopScope destroyed while a validation retry is pending";
}

bool DisplayLockDocumentState::ValidationLoopScope::ValidateAndContinue(
    Element* interleaving_root) {
  if (!enabled_) {
    return false;
  }
  DisplayLockDocumentState& state = document_.GetDisplayLockDocumentState();
  CHECK(!state.InContainmentValidation());

  const bool needs_retry =
      document_.IsActive() && ValidatePendingDisplayLocks(interleaving_root);
  if (needs_retry) {
    if (!is_retrying_) {
      ++state.containment_validation_retry_count_;
      is_retrying_ = true;
    }
    // Each retry must resolve at least one `DisplayLockContext`; bound
    // conservatively by `2 * DisplayLockCount() + 1` to guard against an
    // unbounded loop even if a context toggles twice (e.g. via ancestor
    // reattachment).
    const size_t max_iterations =
        static_cast<size_t>(state.DisplayLockCount()) * 2 + 1;
    CHECK_LE(++iterations_, max_iterations);
    return true;
  }

  if (is_retrying_) {
    CHECK_GT(state.containment_validation_retry_count_, 0);
    --state.containment_validation_retry_count_;
    is_retrying_ = false;
  }
  return false;
}

bool DisplayLockDocumentState::ValidationLoopScope::ValidatePendingDisplayLocks(
    Element* interleaving_root) {
  StyleEngine& style_engine = document_.GetStyleEngine();
  CHECK(!style_engine.InRebuildLayoutTree());
  DisplayLockDocumentState& state = document_.GetDisplayLockDocumentState();
  if (!state.HasPendingContainmentValidation() ||
      !RuntimeEnabledFeatures::DisplayLockLayoutObjectEligibilityEnabled()) {
    return false;
  }

  base::AutoReset<bool> validation_scope(&state.in_containment_validation_,
                                         true);

  HeapVector<Member<DisplayLockContext>> pending_contexts =
      state.TakePendingContainmentValidation();
  bool did_dirty_style = false;
  for (DisplayLockContext* context : pending_contexts) {
    Element* element = context->GetElement();
    if (!element) {
      continue;
    }
    if (IsOutsideInterleavingRoot(*element, interleaving_root)) {
      // Defer entries outside `interleaving_root` (for example,
      // `interleaving_root` itself during out-of-flow @position-try recalc, or
      // ::scroll-marker pseudo-elements attached during layout) so the owning
      // or post-layout update validates them later.
      state.AddPendingContainmentValidation(context);
      continue;
    }
    if (context->ValidateContainment()) {
      element->SetNeedsStyleRecalc(kLocalStyleChange,
                                   StyleChangeReasonForTracing::Create(
                                       style_change_reason::kDisplayLock));
      did_dirty_style = true;
    }
  }
  if (!did_dirty_style) {
    return false;
  }
  return style_engine.NeedsStyleRecalc();
}

void DisplayLockDocumentState::NotifyPrintingOrPreviewChanged() {
  bool was_printing = printing_;
  printing_ = document_->IsPrintingOrPaintingPreview();
  if (printing_ == was_printing)
    return;

  HeapVector<Member<DisplayLockContext>> contexts(display_lock_contexts_);
  for (auto& context : contexts) {
    context->SetShouldUnlockAutoForPrint(printing_);
  }
}

void DisplayLockDocumentState::IssueForcedRenderWarning(Element* element) {
  // Note that this is a verbose level message, since it can happen
  // frequently and is not necessarily a problem if the developer is
  // accessing content-visibility: hidden subtrees intentionally.
  if (forced_render_warnings_ < kMaxConsoleMessages) {
    forced_render_warnings_++;
    auto level =
        RuntimeEnabledFeatures::WarnOnContentVisibilityRenderAccessEnabled()
            ? mojom::blink::ConsoleMessageLevel::kWarning
            : mojom::blink::ConsoleMessageLevel::kVerbose;
    element->AddConsoleMessage(
        mojom::blink::ConsoleMessageSource::kJavaScript, level,
        forced_render_warnings_ == kMaxConsoleMessages ? kForcedRenderingMax
                                                       : kForcedRendering);
  }
}

}  // namespace blink
