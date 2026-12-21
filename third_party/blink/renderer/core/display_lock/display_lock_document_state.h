// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_DISPLAY_LOCK_DISPLAY_LOCK_DOCUMENT_STATE_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_DISPLAY_LOCK_DISPLAY_LOCK_DOCUMENT_STATE_H_

#include <cstddef>
#include <utility>

#include "base/auto_reset.h"
#include "third_party/blink/renderer/core/core_export.h"
#include "third_party/blink/renderer/core/display_lock/display_lock_utilities.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_hash_set.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_vector.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/heap/member.h"

namespace blink {

class DisplayLockContext;
class Document;
class Element;
class IntersectionObserver;
class IntersectionObserverEntry;

// This class is responsible for keeping document level state for the display
// locking feature.
class CORE_EXPORT DisplayLockDocumentState final
    : public GarbageCollected<DisplayLockDocumentState> {
 public:
  explicit DisplayLockDocumentState(Document* document);

  // GC.
  void Trace(Visitor*) const;

  // Registers a display lock context with the state. This is used to force all
  // activatable locks.
  void AddDisplayLockContext(DisplayLockContext*);
  void RemoveDisplayLockContext(DisplayLockContext*);
  int DisplayLockCount() const;
  int FocusedDisplayLockCount() const;
  int DescendantIsViewTransitionElementDisplayLockCount() const;

  // Returns true while `ValidationLoopScope` is validating pending display
  // locks against their `LayoutObject`s.
  bool InContainmentValidation() const { return in_containment_validation_; }

  // Returns true while inside a retry pass triggered by `ValidationLoopScope`.
  bool InContainmentValidationRetry() const {
    return containment_validation_retry_count_ > 0;
  }

  // Drives a style/layout retry loop around post-rebuild or post-layout
  // display-lock containment validation for a document, tracking
  // validation/retry state on `DisplayLockDocumentState` and enforcing a
  // conservative iteration bound.
  class CORE_EXPORT ValidationLoopScope {
    STACK_ALLOCATED();

   public:
    explicit ValidationLoopScope(Document& document);
    ValidationLoopScope(const ValidationLoopScope&) = delete;
    ValidationLoopScope& operator=(const ValidationLoopScope&) = delete;
    ~ValidationLoopScope();

    // Validates pending display locks (scoped to strict flat-tree descendants
    // of `interleaving_root` when non-null). Returns true if another
    // style/layout pass is needed, or false if validation is complete.
    bool ValidateAndContinue(Element* interleaving_root = nullptr);

   private:
    bool ValidatePendingDisplayLocks(Element* interleaving_root);

    Document& document_;
    size_t iterations_ = 0;
    const bool enabled_ = false;
    bool is_retrying_ = false;
  };

  // Bookkeeping: the count of all locked display locks.
  void AddLockedDisplayLock();
  void RemoveLockedDisplayLock();
  int LockedDisplayLockCount() const;

  // Bookkeeping: the count of all locked display locks which block all
  // activation (i.e. content-visibility: hidden locks).
  void IncrementDisplayLockBlockingAllActivation();
  void DecrementDisplayLockBlockingAllActivation();
  int DisplayLockBlockingAllActivationCount() const;

  // Register the given element for intersection observation. Used for detecting
  // viewport intersections for content-visibility: auto locks.
  void RegisterDisplayLockActivationObservation(Element*);
  void UnregisterDisplayLockActivationObservation(Element*);

  // Returns true if we have activatable locks.
  // This compares LockedDisplayLockCount() and
  // DisplayLockBlockingAllActivationCount().
  bool HasActivatableLocks() const;

  // Returns true if activatable content-visibility: auto locks (if `is_auto`)
  // or other activatable locks, e.g. hidden=until-found and closed <details>
  // (if not `is_auto`), are forced.
  bool ActivatableDisplayLocksForced(bool is_auto) const;

  // Notifications for elements entering/exiting top layer, or updating
  // ancestor locks after node moves.
  void ElementAddedToTopLayer(Element*);
  void ElementRemovedFromTopLayer(Element*);
  void UpdateTopLayerElementAncestorLocks();
  void UpdateFocusInclusiveAncestorLocks();

  // Returns true if node moves need to update display-lock ancestor state
  // (for top-layer elements, focus, or active view transitions).
  bool NeedsNodeMoveUpdate() const;

  // Updates display-lock ancestor state (top-layer, focus, and view
  // transitions) after flat-tree node moves once slot assignments are clean.
  void ProcessFlatTreeMovedNodes();

  // Returns true if flat-tree traversal for display-lock updates must be
  // deferred because slot assignment recalc is already in progress or
  // forbidden while dirty.
  bool ShouldDeferFlatTreeTraversal() const;

  // Suppresses re-entrant ElementRemovedFromTopLayer() handling while
  // detaching top-layer layout trees (which clears ::backdrop pseudos before
  // clearing computed style on the originating element).
  base::AutoReset<bool> ScopedDetachingTopLayerElements() {
    return base::AutoReset<bool>(&detaching_top_layer_elements_, true);
  }

  class CORE_EXPORT ScopedForceActivatableDisplayLocks {
    STACK_ALLOCATED();

   public:
    ScopedForceActivatableDisplayLocks();
    ScopedForceActivatableDisplayLocks(ScopedForceActivatableDisplayLocks&&);
    ScopedForceActivatableDisplayLocks& operator=(
        ScopedForceActivatableDisplayLocks&&) = delete;
    ~ScopedForceActivatableDisplayLocks();

    // Transfers the locks held by `other` into this scope, leaving `other`
    // empty.
    void Add(ScopedForceActivatableDisplayLocks&& other);

   private:
    friend DisplayLockDocumentState;
    ScopedForceActivatableDisplayLocks(DisplayLockDocumentState*,
                                       bool include_auto_locks);

    // A forced document state and whether content-visibility: auto locks are
    // forced for it.
    using StateAndIncludeAutoLocks =
        std::pair<Member<DisplayLockDocumentState>, bool>;

    // Inline capacity 1 handles the common single-document case on the stack,
    // while multi-frame callers can merge additional states via `Add()`.
    // Elements use `Member` so Oilpan traces the backing buffer if the vector
    // spills to the heap (while the scope itself stays `STACK_ALLOCATED()` for
    // deterministic RAII destruction).
    HeapVector<StateAndIncludeAutoLocks, 1> states_;
  };

  // Forces activatable locks while the returned scope is alive. If
  // `include_auto_locks` is false, content-visibility: auto locks are not
  // forced, and locks nested inside them stay locked.
  ScopedForceActivatableDisplayLocks GetScopedForceActivatableLocks(
      bool include_auto_locks = true);

  // Notify the display locks that selection was removed.
  void NotifySelectionRemoved();

  // Notify the display locks that view transition pseudo-elements have
  // changed.
  void NotifyViewTransitionPseudoTreeChanged();

  // This is called when the forced scope is created or destroyed in
  // |ScopedForcedUpdate::Impl|. This is used to ensure that we can create new
  // locks that are immediately forced by the existing forced scope.
  //
  // Consider the situation A -> B -> C, where C is the child node which is the
  // target of the forced lock (the parameter passed here), and B is its parent
  // and A is its grandparent. Suppose that A and B have locks, but since style
  // was blocked by A, B's lock has not been created yet. When we force the
  // update from C we call `NotifyNodeForced()`, and A's lock is forced by the
  // given |ScopedForcedUpdate::Impl|. Then we process the style and while
  // processing B's style, we find that there is a new lock there. This lock
  // needs to be forced immediately, since it is in the ancestor chain of C.
  // This is done by calling `ForceLockIfNeeded()` below, which adds B's scope
  // to the chain. At the end of the scope, everything is un-forced and
  // `EndNodeForcedScope()` is called to clean up state.
  //
  // Note that there can only be one scope created at a time, so we don't keep
  // track of more than one of these scopes. This is enforced by private access
  // modifier + friends, as well as DCHECKs.
  void BeginNodeForcedScope(
      const Node* node,
      bool self_was_forced,
      DisplayLockUtilities::ScopedForcedUpdate::Impl* chain);
  void BeginRangeForcedScope(
      const Range* range,
      DisplayLockUtilities::ScopedForcedUpdate::Impl* chain);
  void EndForcedScope(DisplayLockUtilities::ScopedForcedUpdate::Impl* chain);
  bool HasForcedScopes() const {
    return forced_node_infos_.size() > 0 || forced_range_infos_.size() > 0;
  }

  // This is called to make sure that any of the currently forced locks allow at
  // least the specified phase for updates. This is used when a scope is
  // created, for example, to update StyleAndLayoutTree, but then is upgraded to
  // update Layout instead.
  void EnsureMinimumForcedPhase(DisplayLockContext::ForcedPhase phase);

  // Forces the lock on the given element, if it isn't yet forced but appears on
  // the ancestor chain for the forced element (which was set via
  // `BeginNodeForcedScope()`).
  void ForceLockIfNeeded(Element*);

  class ForcedNodeInfo {
    DISALLOW_NEW();
   public:
    ForcedNodeInfo(const Node* node,
                   bool self_forced,
                   DisplayLockUtilities::ScopedForcedUpdate::Impl* chain)
        : chain_(chain), node_(node), self_forced_(self_forced) {}

    void ForceLockIfNeeded(Element* new_locked_element);
    DisplayLockUtilities::ScopedForcedUpdate::Impl* Chain() const {
      return chain_.Get();
    }

    void Trace(Visitor* visitor) const {
      visitor->Trace(chain_);
      visitor->Trace(node_);
    }

   private:
    Member<DisplayLockUtilities::ScopedForcedUpdate::Impl> chain_;
    Member<const Node> node_;
    bool self_forced_;
  };

  class ForcedRangeInfo {
    DISALLOW_NEW();

   public:
    ForcedRangeInfo(const Range* range,
                    DisplayLockUtilities::ScopedForcedUpdate::Impl* chain)
        : chain_(chain), range_(range) {}

    void ForceLockIfNeeded(Element* new_locked_element);
    DisplayLockUtilities::ScopedForcedUpdate::Impl* Chain() const {
      return chain_.Get();
    }

    void Trace(Visitor* visitor) const {
      visitor->Trace(chain_);
      visitor->Trace(range_);
    }

   private:
    Member<DisplayLockUtilities::ScopedForcedUpdate::Impl> chain_;
    Member<const Range> range_;
  };

  void NotifyPrintingOrPreviewChanged();

  base::TimeTicks GetLockUpdateTimestamp();

  static constexpr float kViewportMarginPercentage = 150.f;

  void IssueForcedRenderWarning(Element*);

 private:
  friend class DisplayLockContext;
  friend class DisplayLockContextTest;

  // Bookkeeping for display lock contexts whose `SubtreeHasFocus()` or
  // `DescendantIsViewTransitionElement()` is true. Restricted to
  // `DisplayLockContext` so membership stays in lockstep with
  // `RenderAffectingState`.
  void AddFocusedDisplayLockContext(DisplayLockContext*);
  void RemoveFocusedDisplayLockContext(DisplayLockContext*);
  void AddViewTransitionDisplayLockContext(DisplayLockContext*);
  void RemoveViewTransitionDisplayLockContext(DisplayLockContext*);

  // Tracks display locks whose containment eligibility needs validation after
  // layout tree building completes.
  void AddPendingContainmentValidation(DisplayLockContext*);
  void RemovePendingContainmentValidation(DisplayLockContext*);
  bool HasPendingContainmentValidation() const {
    return !pending_containment_validation_contexts_.empty();
  }
  HeapVector<Member<DisplayLockContext>> TakePendingContainmentValidation();
#if DCHECK_IS_ON()
  void VerifyDisplayLockContextBookkeeping() const;
#endif

  IntersectionObserver& EnsureIntersectionObserver();

  void ProcessDisplayLockActivationObservation(
      const HeapVector<Member<IntersectionObserverEntry>>&);

  void ScheduleAnimation();

  // Returns true while style recalc, layout tree rebuild, or layout is active.
  bool IsInStyleOrLayout() const;

  // Returns true when top-layer display-lock updates must wait for the next
  // lifecycle start instead of traversing the flat tree, unlocking unrelated
  // locks, or detaching layout trees mid-update.
  bool ShouldDeferTopLayerUpdate() const;

  // Schedules a deferred top-layer check on every registered display lock.
  void ScheduleTopLayerChecks();

  // Mark element's ancestor contexts as having a top layer element. If
  // `contexts_with_top_layer` is non-null, inserts each marked ancestor
  // context into it. Returns true if at least one ancestor context is locked.
  bool MarkAncestorContextsHaveTopLayerElement(
      Element*,
      HeapHashSet<Member<DisplayLockContext>>* contexts_with_top_layer =
          nullptr);

  Member<Document> document_;

  Member<IntersectionObserver> intersection_observer_ = nullptr;
  HeapHashSet<WeakMember<DisplayLockContext>> display_lock_contexts_;
  // Subset of `display_lock_contexts_` containing every live context in this
  // document whose `SubtreeHasFocus()` is true (regardless of lock state). Both
  // sets hold `WeakMember` so garbage-collected contexts are removed atomically
  // from both.
  HeapHashSet<WeakMember<DisplayLockContext>> focused_display_lock_contexts_;
  // Subset of `display_lock_contexts_` containing every live context in this
  // document where a descendant participates in a ViewTransition (i.e.
  // `kDescendantIsViewTransitionElement` is set, regardless of lock state).
  // Holds `WeakMember` so garbage-collected contexts are removed atomically
  // alongside `display_lock_contexts_`.
  HeapHashSet<WeakMember<DisplayLockContext>>
      view_transition_display_lock_contexts_;
  HeapHashSet<WeakMember<DisplayLockContext>>
      pending_containment_validation_contexts_;

  // Contains all of the currently forced node infos, each of which represents
  // the node that caused the scope to be created.
  HeapVector<ForcedNodeInfo> forced_node_infos_;
  HeapVector<ForcedRangeInfo> forced_range_infos_;

  int locked_display_lock_count_ = 0;
  int display_lock_blocking_all_activation_count_ = 0;

  // If greater than 0, then activatable locks other than content-visibility:
  // auto ones are forced.
  int non_auto_display_locks_forced_ = 0;
  // If greater than 0, then content-visibility: auto locks are forced.
  int auto_display_locks_forced_ = 0;

  bool printing_ = false;
  bool detaching_top_layer_elements_ = false;
  bool in_containment_validation_ = false;
  int containment_validation_retry_count_ = 0;

  base::TimeTicks last_lock_update_timestamp_ = base::TimeTicks();

  unsigned forced_render_warnings_ = 0;
};

}  // namespace blink

// This ensures |blink::DisplayLockDocumentState::ForcedNodeInfo| does not touch
// other on-heap objects in its destructor and so it can be cleared with memset.
// This is needed to allocate it in HeapVector directly.
WTF_ALLOW_CLEAR_UNUSED_SLOTS_WITH_MEM_FUNCTIONS(
    blink::DisplayLockDocumentState::ForcedNodeInfo)
WTF_ALLOW_CLEAR_UNUSED_SLOTS_WITH_MEM_FUNCTIONS(
    blink::DisplayLockDocumentState::ForcedRangeInfo)

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_DISPLAY_LOCK_DISPLAY_LOCK_DOCUMENT_STATE_H_
