// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/input/boundary_event_dispatcher.h"

#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/element.h"
#include "third_party/blink/renderer/core/dom/flat_tree_traversal.h"
#include "third_party/blink/renderer/core/dom/node.h"
#include "third_party/blink/renderer/core/execution_context/execution_context.h"
#include "third_party/blink/renderer/core/frame/frame.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/html/html_frame_owner_element.h"
#include "third_party/blink/renderer/core/input/event_handling_util.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_vector.h"
#include "third_party/blink/renderer/platform/runtime_enabled_features.h"
#include "third_party/blink/renderer/platform/weborigin/security_origin.h"

namespace blink {

namespace {

HTMLFrameOwnerElement* FindFrameOwnerIfNested(
    const Document& possible_outer_document,
    const Document& possible_inner_document) {
  const Frame* possible_outer_frame = possible_outer_document.GetFrame();
  const Frame* possible_inner_frame = possible_inner_document.GetFrame();
  if (!possible_outer_frame || !possible_inner_frame) {
    return nullptr;
  }
  const Frame* child_frame = possible_inner_frame;
  while (child_frame && child_frame->Parent() != possible_outer_frame) {
    child_frame = child_frame->Parent();
  }
  if (!child_frame) {
    return nullptr;
  }
  return DynamicTo<HTMLFrameOwnerElement>(child_frame->Owner());
}

bool AreSameDocumentOrOrigin(const Node& target, const Node& related) {
  if (RuntimeEnabledFeatures::ClearCrossDocumentRelatedTargetEnabled()) {
    return &target.GetDocument() == &related.GetDocument();
  }
  const ExecutionContext* target_context = target.GetExecutionContext();
  const ExecutionContext* related_context = related.GetExecutionContext();
  if (!target_context || !related_context) {
    return false;
  }
  if (target_context == related_context) {
    return true;
  }
  const SecurityOrigin* target_origin = target_context->GetSecurityOrigin();
  const SecurityOrigin* related_origin = related_context->GetSecurityOrigin();
  return target_origin->CanAccess(related_origin) &&
         related_origin->CanAccess(target_origin);
}

void BuildAncestorChain(EventTarget* target,
                        HeapVector<Member<Node>, 20>* ancestors) {
  if (!event_handling_util::IsInDocument(target))
    return;
  Node* target_node = target->ToNode();
  DCHECK(target_node);
  // Index 0 element in the ancestors arrays will be the corresponding
  // target. So the root of their document will be their last element.
  for (Node* node = target_node; node; node = FlatTreeTraversal::Parent(*node))
    ancestors->push_back(node);
}

void BuildAncestorChainsAndFindCommonAncestors(
    EventTarget* exited_target,
    EventTarget* entered_target,
    HeapVector<Member<Node>, 20>* exited_ancestors_out,
    HeapVector<Member<Node>, 20>* entered_ancestors_out,
    wtf_size_t* exited_ancestors_common_parent_index_out,
    wtf_size_t* entered_ancestors_common_parent_index_out) {
  DCHECK(exited_ancestors_out);
  DCHECK(entered_ancestors_out);
  DCHECK(exited_ancestors_common_parent_index_out);
  DCHECK(entered_ancestors_common_parent_index_out);

  BuildAncestorChain(exited_target, exited_ancestors_out);
  BuildAncestorChain(entered_target, entered_ancestors_out);

  *exited_ancestors_common_parent_index_out = exited_ancestors_out->size();
  *entered_ancestors_common_parent_index_out = entered_ancestors_out->size();
  while (*exited_ancestors_common_parent_index_out > 0 &&
         *entered_ancestors_common_parent_index_out > 0) {
    if ((*exited_ancestors_out)[(*exited_ancestors_common_parent_index_out) -
                                1] !=
        (*entered_ancestors_out)[(*entered_ancestors_common_parent_index_out) -
                                 1])
      break;
    (*exited_ancestors_common_parent_index_out)--;
    (*entered_ancestors_common_parent_index_out)--;
  }
}

}  // namespace

// Snapshots an Element and its enclosing shadow-host chain (innermost to
// outermost) before dispatching events. Removing a node from a shadow tree
// resets its TreeScope to the Document, which would stop
// EventPath::AdjustForRelatedTarget() from retargeting it. Resolve() walks
// outermost-to-innermost and falls back to the outermost host whose link broke
// (matching TouchEventManager::ResolveValidTarget()).
//
// TODO(https://crbug.com/597446074): Consider replacing local tracking with a
// closer integration of cached nodes with DOM changes.
class BoundaryEventDispatcher::TrackedElement {
  STACK_ALLOCATED();

 public:
  explicit TrackedElement(Element* element) : element_(element) {
    if (!element_ ||
        !RuntimeEnabledFeatures::RetargetBoundaryEventTargetsEnabled()) {
      return;
    }
    for (Element* host = element_->OwnerShadowHost(); host;
         host = host->OwnerShadowHost()) {
      shadow_hosts_.push_back(host);
    }
  }

  Element* Raw() const { return element_; }

  Element* Resolve() const {
    if (!element_ || shadow_hosts_.empty()) {
      return element_;
    }
    for (wtf_size_t i = shadow_hosts_.size(); i > 0; --i) {
      Element* host = shadow_hosts_[i - 1];
      Element* inner = (i == 1) ? element_ : shadow_hosts_[i - 2].Get();
      if (inner->OwnerShadowHost() != host) {
        return host;
      }
    }
    return element_;
  }

  // Resolves this element for use as `relatedTarget` of an event dispatched at
  // `target`. Also re-checks the document/origin in case an earlier listener
  // adopted either node into another document, since
  // EventPath::AdjustForRelatedTarget() skips retargeting across documents.
  Element* ResolveFor(const Node* target) const {
    Element* resolved = Resolve();
    if (!RuntimeEnabledFeatures::RetargetBoundaryEventTargetsEnabled() ||
        !target || !resolved) {
      return resolved;
    }
    if (RuntimeEnabledFeatures::ClearCrossOriginRelatedTargetEnabled() &&
        !AreSameDocumentOrOrigin(*target, *resolved)) {
      return FindFrameOwnerIfNested(target->GetDocument(),
                                    resolved->GetDocument());
    }
    // Never pass a shadow-tree node across documents even if
    // ClearCrossDocumentRelatedTarget (or ClearCrossOriginRelatedTarget) is
    // disabled, because EventPath::AdjustForRelatedTarget() returns early
    // without retargeting when documents differ.
    if (&target->GetDocument() != &resolved->GetDocument()) {
      while (Element* host = resolved->OwnerShadowHost()) {
        resolved = host;
      }
    }
    return resolved;
  }

 private:
  Element* element_;
  HeapVector<Member<Element>, 4> shadow_hosts_;
};

void BoundaryEventDispatcher::SendBoundaryEvents(
    Element* exited_target,
    bool original_exited_target_removed,
    Element* entered_target) {
  if (exited_target == entered_target && !original_exited_target_removed) {
    return;
  }

  TrackedElement tracked_exited(exited_target);
  TrackedElement tracked_entered(entered_target);

  // An Element must never be exposed to a cross-document (or
  // cross-origin, depending on flags) Document through `relatedTarget`
  // (e.g. the touch pointer stream is owned by the local-root frame's
  // PointerEventManager, which hit-tests through every same-process child
  // frame).
  // When the documents have an inner/outer relationship in the frame hierarchy,
  // the event in the outer document uses the frame owner (e.g. iframe) element
  // that lives in that document as its relatedTarget. In other cases (e.g. for
  // the event in the inner document, or sibling/cousin frames), the related
  // target is null.
  if (RuntimeEnabledFeatures::ClearCrossOriginRelatedTargetEnabled() &&
      exited_target && entered_target &&
      !AreSameDocumentOrOrigin(*exited_target, *entered_target)) {
    TrackedElement exited_related_target(FindFrameOwnerIfNested(
        exited_target->GetDocument(), entered_target->GetDocument()));
    TrackedElement entered_related_target(FindFrameOwnerIfNested(
        entered_target->GetDocument(), exited_target->GetDocument()));
    SendBoundaryEventsSameOrigin(tracked_exited, original_exited_target_removed,
                                 exited_related_target);
    SendBoundaryEventsSameOrigin(entered_related_target,
                                 /*original_exited_target_removed=*/false,
                                 tracked_entered);
    return;
  }

  SendBoundaryEventsSameOrigin(tracked_exited, original_exited_target_removed,
                               tracked_entered);
}

void BoundaryEventDispatcher::SendBoundaryEventsSameOrigin(
    const TrackedElement& exited_target,
    bool original_exited_target_removed,
    const TrackedElement& entered_target) {
  if (exited_target.Raw() == entered_target.Raw() &&
      !original_exited_target_removed) {
    return;
  }

  // Dispatch out event
  Element* current_exited = exited_target.Resolve();
  if (event_handling_util::IsInDocument(current_exited) &&
      !original_exited_target_removed) {
    Element* related_entered = entered_target.ResolveFor(current_exited);
    if (current_exited != related_entered) {
      Dispatch(current_exited, related_entered, out_event_, false);
    }
  }

  // Create lists of all exited/entered ancestors, locate the common ancestor
  // Based on httparchive, in more than 97% cases the depth of DOM is less
  // than 20.
  HeapVector<Member<Node>, 20> exited_ancestors;
  HeapVector<Member<Node>, 20> entered_ancestors;
  wtf_size_t exited_ancestors_common_parent_index = 0;
  wtf_size_t entered_ancestors_common_parent_index = 0;

  // A note on mouseenter and mouseleave: These are non-bubbling events, and
  // they are dispatched if there is a capturing event handler on an ancestor or
  // a normal event handler on the element itself. This special handling is
  // necessary to avoid O(n^2) capturing event handler checks.
  //
  // Note, however, that this optimization can possibly cause some
  // unanswered/missing/redundant mouseenter or mouseleave events in certain
  // contrived eventhandling scenarios, e.g., when:
  // - the mouseleave handler for a node sets the only
  //   capturing-mouseleave-listener in its ancestor, or
  // - DOM mods in any mouseenter/mouseleave handler changes the common ancestor
  //   of exited & entered nodes, etc.
  // We think the spec specifies a "frozen" state to avoid such corner cases
  // (check the discussion on "candidate event listeners" at
  // http://www.w3.org/TR/uievents), but our code below preserves one such
  // behavior from past only to match Firefox and IE behavior.
  //
  // TODO(mustaq): Confirm spec conformance, double-check with other browsers.
  // See https://crbug.com/1501368.

  BuildAncestorChainsAndFindCommonAncestors(
      exited_target.Resolve(), entered_target.Resolve(), &exited_ancestors,
      &entered_ancestors, &exited_ancestors_common_parent_index,
      &entered_ancestors_common_parent_index);

  bool exited_node_has_capturing_ancestor = false;
  for (wtf_size_t j = 0; j < exited_ancestors.size(); j++) {
    if (exited_ancestors[j]->HasCapturingEventListeners(leave_event_)) {
      exited_node_has_capturing_ancestor = true;
      break;
    }
  }

  // Dispatch leave events, in child-to-parent order.
  for (wtf_size_t j = 0; j < exited_ancestors_common_parent_index; j++) {
    Dispatch(exited_ancestors[j],
             entered_target.ResolveFor(exited_ancestors[j]), leave_event_,
             !exited_node_has_capturing_ancestor);
  }

  // Dispatch over event. Skip if resolution collapsed two distinct targets to
  // the same node (e.g. a shadow child removed while moving to its own host),
  // because EventPath::ShrinkForRelatedTarget() does not suppress an event
  // whose target and relatedTarget share the same TreeScope.
  Element* current_entered = entered_target.Resolve();
  if (event_handling_util::IsInDocument(current_entered)) {
    Element* related_exited = exited_target.ResolveFor(current_entered);
    if (current_entered != related_exited ||
        exited_target.Raw() == entered_target.Raw()) {
      Dispatch(current_entered, related_exited, over_event_, false);
    }
  }

  // Defer locating capturing enter listener until /after/ dispatching the leave
  // events because the leave handlers might set a capturing enter handler.
  bool entered_node_has_capturing_ancestor = false;
  for (wtf_size_t i = 0; i < entered_ancestors.size(); i++) {
    if (entered_ancestors[i]->HasCapturingEventListeners(enter_event_)) {
      entered_node_has_capturing_ancestor = true;
      break;
    }
  }

  // Dispatch enter events, in parent-to-child order.
  for (wtf_size_t i = entered_ancestors_common_parent_index; i > 0; i--) {
    Dispatch(entered_ancestors[i - 1],
             exited_target.ResolveFor(entered_ancestors[i - 1]), enter_event_,
             !entered_node_has_capturing_ancestor);
  }
}

}  // namespace blink
