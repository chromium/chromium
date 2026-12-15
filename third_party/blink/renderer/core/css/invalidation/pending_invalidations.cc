// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/css/invalidation/pending_invalidations.h"

#include "third_party/blink/renderer/core/css/invalidation/invalidation_set.h"
#include "third_party/blink/renderer/core/css/invalidation/style_invalidator.h"
#include "third_party/blink/renderer/core/css/style_change_reason.h"
#include "third_party/blink/renderer/core/css/style_engine.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/element.h"
#include "third_party/blink/renderer/core/dom/element_traversal.h"
#include "third_party/blink/renderer/core/dom/shadow_root.h"
#include "third_party/blink/renderer/core/html/html_slot_element.h"
#include "third_party/blink/renderer/core/inspector/inspector_trace_events.h"
#include "third_party/blink/renderer/core/inspector/invalidation_set_to_selector_map.h"

namespace blink {

void PendingInvalidations::ScheduleInvalidationSetsForNode(
    const InvalidationLists& invalidation_lists,
    ContainerNode& node) {
  DCHECK(node.InActiveDocument());
  DCHECK(!node.GetDocument().InStyleRecalc());
  bool requires_descendant_invalidation = false;

  // Note that this must happen outside of the "< kSubtreeStyleChange" branch
  // below, because nth-pseudo invalidation affects siblings.
  for (auto& invalidation_set : invalidation_lists.descendants) {
    if (invalidation_set->InvalidatesNth()) {
      PossiblyScheduleNthPseudoInvalidations(node);
      break;
    }
  }

  if (node.GetStyleChangeType() < kSubtreeStyleChange) {
    // In addition to scheduling invalidation sets, we may immediately call
    // SetNeedsStyleRecalc(), so make sure we're set up to trace invalidations
    // if necessary.
    InvalidationSetToSelectorMap::StartOrStopTrackingIfNeeded(
        node.GetTreeScope(), node.GetDocument().GetStyleEngine());

    for (auto& invalidation_set : invalidation_lists.descendants) {
      if (invalidation_set->WholeSubtreeInvalid()) {
        auto* shadow_root = DynamicTo<ShadowRoot>(node);
        auto* subtree_root = shadow_root ? &shadow_root->host() : &node;
        if (subtree_root->IsElementNode()) {
          TRACE_STYLE_INVALIDATOR_INVALIDATION_SET(
              To<Element>(*subtree_root), kInvalidationSetInvalidatesSubtree,
              *invalidation_set);
        }
        subtree_root->SetNeedsStyleRecalc(
            kSubtreeStyleChange, StyleChangeReasonForTracing::Create(
                                     style_change_reason::kRelatedStyleRule));
        requires_descendant_invalidation = false;
        break;
      }

      if (invalidation_set->InvalidatesSelf() && node.IsElementNode()) {
        TRACE_STYLE_INVALIDATOR_INVALIDATION_SET(
            To<Element>(node), kInvalidationSetInvalidatesSelf,
            *invalidation_set);
        node.SetNeedsStyleRecalc(kLocalStyleChange,
                                 StyleChangeReasonForTracing::Create(
                                     style_change_reason::kRelatedStyleRule));
      }

      if (!invalidation_set->IsEmpty()) {
        requires_descendant_invalidation = true;
      }
    }
    // No need to schedule descendant invalidations on display:none elements.
    if (requires_descendant_invalidation && node.IsElementNode() &&
        !To<Element>(node).GetComputedStyle()) {
      requires_descendant_invalidation = false;
    }
  }

  if (!requires_descendant_invalidation &&
      invalidation_lists.siblings.empty()) {
    return;
  }

  // For SiblingInvalidationSets we can skip scheduling if there is no
  // nextSibling() to invalidate, but NthInvalidationSets are scheduled on the
  // parent node which may not have a sibling.
  bool nth_only = !node.nextSibling();
  bool requires_sibling_invalidation = false;
  // Defer EnsurePendingInvalidations until we know at least one set will be
  // added. Otherwise the node gets a map entry without
  // NeedsStyleInvalidation being set, which prevents cleanup on DOM removal
  // and causes a leak. See https://crbug.com/40257823.
  NodeInvalidationSets* pending_invalidations = nullptr;
  for (auto& invalidation_set : invalidation_lists.siblings) {
    if (nth_only && !invalidation_set->IsNthSiblingInvalidationSet()) {
      continue;
    }
    if (!pending_invalidations) {
      pending_invalidations = &EnsurePendingInvalidations(node);
    }
    if (pending_invalidations->Siblings().Contains(invalidation_set)) {
      continue;
    }
    if (invalidation_set->InvalidatesNth()) {
      PossiblyScheduleNthPseudoInvalidations(node);
    }
    pending_invalidations->Siblings().push_back(invalidation_set);
    requires_sibling_invalidation = true;
  }

  if (requires_sibling_invalidation || requires_descendant_invalidation) {
    node.SetNeedsStyleInvalidation();
  }

  if (!requires_descendant_invalidation) {
    return;
  }

  if (!pending_invalidations) {
    pending_invalidations = &EnsurePendingInvalidations(node);
  }
  for (auto& invalidation_set : invalidation_lists.descendants) {
    DCHECK(!invalidation_set->WholeSubtreeInvalid());
    if (invalidation_set->IsEmpty()) {
      continue;
    }
    if (pending_invalidations->Descendants().Contains(invalidation_set)) {
      continue;
    }
    pending_invalidations->Descendants().push_back(invalidation_set);
  }
}

void PendingInvalidations::ScheduleSiblingInvalidationsAsDescendants(
    const InvalidationLists& invalidation_lists,
    ContainerNode& scheduling_parent) {
  DCHECK(invalidation_lists.descendants.empty());

  if (invalidation_lists.siblings.empty()) {
    return;
  }

  NodeInvalidationSets& pending_invalidations =
      EnsurePendingInvalidations(scheduling_parent);

  scheduling_parent.SetNeedsStyleInvalidation();

  Element* subtree_root = DynamicTo<Element>(scheduling_parent);
  if (!subtree_root) {
    subtree_root = &To<ShadowRoot>(scheduling_parent).host();
  }

  // In addition to scheduling invalidation sets, we may immediately call
  // SetNeedsStyleRecalc(), so make sure we're set up to trace invalidations
  // if necessary.
  InvalidationSetToSelectorMap::StartOrStopTrackingIfNeeded(
      scheduling_parent.GetTreeScope(),
      scheduling_parent.GetDocument().GetStyleEngine());

  for (auto& invalidation_set : invalidation_lists.siblings) {
    DescendantInvalidationSet* descendants =
        To<SiblingInvalidationSet>(*invalidation_set).SiblingDescendants();
    bool whole_subtree_invalid = false;
    if (invalidation_set->WholeSubtreeInvalid()) {
      TRACE_STYLE_INVALIDATOR_INVALIDATION_SET(
          *subtree_root, kInvalidationSetInvalidatesSubtree, *invalidation_set);
      whole_subtree_invalid = true;
    } else if (descendants && descendants->WholeSubtreeInvalid()) {
      TRACE_STYLE_INVALIDATOR_INVALIDATION_SET(
          *subtree_root, kInvalidationSetInvalidatesSubtree, *descendants);
      whole_subtree_invalid = true;
    }
    if (whole_subtree_invalid) {
      subtree_root->SetNeedsStyleRecalc(
          kSubtreeStyleChange, StyleChangeReasonForTracing::Create(
                                   style_change_reason::kRelatedStyleRule));
      return;
    }

    if (invalidation_set->InvalidatesSelf() &&
        !pending_invalidations.Descendants().Contains(invalidation_set)) {
      pending_invalidations.Descendants().push_back(invalidation_set);
    }

    if (descendants &&
        !pending_invalidations.Descendants().Contains(descendants)) {
      pending_invalidations.Descendants().push_back(descendants);
    }
  }
}

void PendingInvalidations::RescheduleSiblingInvalidationsAsDescendants(
    Element& element) {
  auto* parent = element.parentNode();
  DCHECK(parent);
  if (parent->IsDocumentNode()) {
    return;
  }
  auto pending_invalidations_iterator =
      pending_invalidation_map_.find(&element);
  if (pending_invalidations_iterator == pending_invalidation_map_.end() ||
      pending_invalidations_iterator->value->Siblings().empty()) {
    return;
  }
  NodeInvalidationSets& pending_invalidations =
      *pending_invalidations_iterator->value;

  InvalidationLists invalidation_lists;
  for (const auto& invalidation_set : pending_invalidations.Siblings()) {
    invalidation_lists.descendants.push_back(invalidation_set);
    if (DescendantInvalidationSet* descendants =
            To<SiblingInvalidationSet>(*invalidation_set)
                .SiblingDescendants()) {
      invalidation_lists.descendants.push_back(descendants);
    }
  }
  ScheduleInvalidationSetsForNode(invalidation_lists, *parent);
}

void PendingInvalidations::ClearInvalidation(ContainerNode& node) {
  DCHECK(node.NeedsStyleInvalidation());
  pending_invalidation_map_.erase(&node);
  node.ClearNeedsStyleInvalidation();
}

NodeInvalidationSets& PendingInvalidations::EnsurePendingInvalidations(
    ContainerNode& node) {
  auto it = pending_invalidation_map_.find(&node);
  if (it != pending_invalidation_map_.end()) {
    return *it->value;
  }
  PendingInvalidationMap::AddResult add_result =
      pending_invalidation_map_.insert(
          &node, MakeGarbageCollected<NodeInvalidationSets>());
  return *add_result.stored_value->value;
}

}  // namespace blink
