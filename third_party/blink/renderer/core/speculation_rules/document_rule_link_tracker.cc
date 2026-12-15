// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/speculation_rules/document_rule_link_tracker.h"

#include <utility>

#include "base/check.h"
#include "base/check_op.h"
#include "third_party/blink/renderer/core/display_lock/display_lock_utilities.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/element.h"
#include "third_party/blink/renderer/core/dom/flat_tree_traversal.h"
#include "third_party/blink/renderer/core/dom/node.h"
#include "third_party/blink/renderer/core/dom/shadow_including_tree_order_traversal.h"
#include "third_party/blink/renderer/core/html/html_anchor_element.h"
#include "third_party/blink/renderer/core/html/html_area_element.h"
#include "third_party/blink/renderer/core/html/html_image_element.h"
#include "third_party/blink/renderer/core/html_names.h"
#include "third_party/blink/renderer/core/speculation_rules/speculation_candidate.h"
#include "third_party/blink/renderer/core/style/computed_style.h"
#include "third_party/blink/renderer/platform/bindings/script_forbidden_scope.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_hash_set.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_vector.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/heap/member.h"
#include "third_party/blink/renderer/platform/heap/visitor.h"
#include "third_party/blink/renderer/platform/weborigin/kurl.h"
#include "third_party/blink/renderer/platform/wtf/casting.h"
#include "third_party/blink/renderer/platform/wtf/text/atomic_string.h"

namespace blink {

DocumentRuleLinkTracker::DocumentRuleLinkTracker(const Document& document) {
  for (Node& node :
       ShadowIncludingTreeOrderTraversal::DescendantsOf(document)) {
    if (!node.IsLink()) {
      continue;
    }
    if (auto* anchor = DynamicTo<HTMLAnchorElementBase>(node)) {
      pending_links_.insert(anchor);
    }
  }
}

void DocumentRuleLinkTracker::AddLink(HTMLAnchorElementBase* link) {
  DCHECK(link->IsLink());
  DCHECK(!unmatched_links_.Contains(link));
  DCHECK(!matched_links_.Contains(link));
  DCHECK(!pending_links_.Contains(link));
  DCHECK(!stale_links_.Contains(link));

  pending_links_.insert(link);
  // We don't check LockedAncestorPreventingStyle here because this
  // function can be called during node insertion (InsertedInto), at which point
  // slot assignment recalculation is forbidden. The check for display-locked
  // ancestors is done later in CollectCandidates when we actually process the
  // links.
}

void DocumentRuleLinkTracker::RemoveLink(HTMLAnchorElementBase* link) {
  stale_links_.erase(link);

  if (auto it = matched_links_.find(link); it != matched_links_.end()) {
    matched_links_.erase(it);
    DCHECK(!unmatched_links_.Contains(link));
    DCHECK(!pending_links_.Contains(link));
    return;
  }
  // TODO(crbug.com/1371522): Removing a link that doesn't match anything isn't
  // going to change the candidate list, we could skip calling
  // QueueUpdateSpeculationCandidates in this scenario.
  if (auto it = unmatched_links_.find(link); it != unmatched_links_.end()) {
    unmatched_links_.erase(it);
    DCHECK(!pending_links_.Contains(link));
    return;
  }
  auto it = pending_links_.find(link);
  CHECK(it != pending_links_.end());
  pending_links_.erase(it);
}

void DocumentRuleLinkTracker::HrefAttributeChanged(
    HTMLAnchorElementBase* link,
    const AtomicString& old_value,
    const AtomicString& new_value) {
  DCHECK_NE(old_value, new_value);
  DCHECK(link->isConnected());

  if (old_value.IsNull()) {
    AddLink(link);
  } else if (new_value.IsNull()) {
    RemoveLink(link);
  } else {
    InvalidateLink(link);
  }
}

void DocumentRuleLinkTracker::InvalidateLink(HTMLAnchorElementBase* link) {
  pending_links_.insert(link);
  if (auto it = matched_links_.find(link); it != matched_links_.end()) {
    matched_links_.erase(it);
    DCHECK(!unmatched_links_.Contains(link));
    return;
  }
  unmatched_links_.erase(link);
}

void DocumentRuleLinkTracker::InvalidateAllLinks() {
  for (const auto& it : matched_links_) {
    pending_links_.insert(it.key);
  }
  matched_links_.clear();

  for (HTMLAnchorElementBase* link : unmatched_links_) {
    pending_links_.insert(link);
  }
  unmatched_links_.clear();
}

bool DocumentRuleLinkTracker::ChildStyleRecalcBlocked(Element* root) {
  return SetChildStyleRecalcBlocked(root, /*blocked=*/true);
}

bool DocumentRuleLinkTracker::DidStyleChildren(Element* root) {
  return SetChildStyleRecalcBlocked(root, /*blocked=*/false);
}

bool DocumentRuleLinkTracker::DisplayLockedRootsForceUpdateEnded(
    const HeapVector<Member<Element>>& roots) {
  // During force update, the links under display-locked roots can be styled
  // and removed from stale_links_. These links shall be added back to
  // stale_links_ when the force update ends. To avoid repeatedly traversing
  // through all the child nodes of these roots, we remove the roots from
  // elements_blocking_child_style_recalc_ and then add them back.
  for (Element* root : roots) {
    elements_blocking_child_style_recalc_.erase(root);
  }
  bool needs_update = false;
  for (Element* root : roots) {
    if (!root->isConnected()) {
      continue;
    }

    if (ChildStyleRecalcBlocked(root)) {
      needs_update = true;
    }
  }
  return needs_update;
}

void DocumentRuleLinkTracker::DisplayLockedElementDisconnected(Element* root) {
  elements_blocking_child_style_recalc_.erase(root);
  // Note: We don't queue an update or invalidate any links here because
  // `root`'s children will also be disconnected shortly after this.
}

void DocumentRuleLinkTracker::CollectCandidates(
    bool has_rule_sets,
    MatchLinkCallback match_link,
    HeapVector<Member<SpeculationCandidate>>& out_candidates) {
  // Match all pending links against the current document rules.
  if (!pending_links_.empty()) {
    HeapHashSet<Member<HTMLAnchorElementBase>> pending_links;
    pending_links_.swap(pending_links);

    for (HTMLAnchorElementBase* link : pending_links) {
      if (!has_rule_sets) {
        unmatched_links_.insert(link);
        continue;
      }

      const KURL href_url = link->HrefURL();
      if (!IsLinkEligibleForSpeculation(*link, href_url)) {
        unmatched_links_.insert(link);
        continue;
      }

      HeapVector<Member<SpeculationCandidate>> link_candidates;
      match_link(*link, href_url, link_candidates);

      if (!link_candidates.empty()) {
        matched_links_.Set(
            link,
            MakeGarbageCollected<GCedHeapVector<Member<SpeculationCandidate>>>(
                std::move(link_candidates)));
      } else {
        unmatched_links_.insert(link);
      }
    }
  }

  for (const auto& it : matched_links_) {
    out_candidates.append_range(*it.value);
  }
}

void DocumentRuleLinkTracker::Trace(Visitor* visitor) const {
  visitor->Trace(matched_links_);
  visitor->Trace(unmatched_links_);
  visitor->Trace(pending_links_);
  visitor->Trace(stale_links_);
  visitor->Trace(elements_blocking_child_style_recalc_);
}

bool DocumentRuleLinkTracker::IsLinkEligibleForSpeculation(
    const HTMLAnchorElementBase& link,
    const KURL& href_url) const {
  if (!href_url.ProtocolIsInHttpFamily() ||
      href_url.PotentiallyDanglingMarkup()) {
    return false;
  }

  // We exclude links that don't have a ComputedStyle stored (or have
  // a ComputedStyle only because EnsureComputedStyle was called, and
  // otherwise wouldn't). This corresponds to links that are not in
  // the flat tree or links with a "display: none" inclusive-ancestor.
  if (ComputedStyle::IsNullOrEnsured(link.GetComputedStyle())) {
    return false;
  }

  // A default-styled <area> has no box of its own. Judge it by the
  // <img> that uses its <map> instead.
  if (const auto* area = DynamicTo<HTMLAreaElement>(link);
      area && !area->GetLayoutObject()) {
    const HTMLImageElement* image = area->ImageElement();
    if (!image || ComputedStyle::IsNullOrEnsured(image->GetComputedStyle())) {
      return false;
    }
  }

  // Links with display locked ancestors can have a stale
  // ComputedStyle, i.e. a ComputedStyle that wasn't updated during a
  // style update because the element isn't currently being rendered,
  // but is not discarded either. We ignore these links as well.
  // We also check LockedAncestorPreventingStyle here
  // because stale_links_ may not be populated for newly inserted links
  // (AddLink doesn't check for locked ancestors to avoid triggering
  // slot assignment during node insertion).
  if (stale_links_.Contains(&link) ||
      DisplayLockUtilities::LockedAncestorPreventingStyle(link)) {
    return false;
  }

  return true;
}

bool DocumentRuleLinkTracker::SetChildStyleRecalcBlocked(Element* root,
                                                         bool blocked) {
  CHECK(!root->GetDocument().IsSlotAssignmentDirty());
  ScriptForbiddenScope forbid_script;

  const bool root_state_changed =
      blocked
          ? elements_blocking_child_style_recalc_.insert(root).is_new_entry
          : static_cast<bool>(elements_blocking_child_style_recalc_.Take(root));
  if (!root_state_changed) {
    return false;
  }

  bool queue_update = false;

  Node* node = FlatTreeTraversal::Next(*root, root);
  while (node) {
    if (node->IsLink() && (node->HasTagName(html_names::kATag) ||
                           node->HasTagName(html_names::kAreaTag))) {
      HTMLAnchorElementBase* anchor = To<HTMLAnchorElementBase>(node);
      const bool changed = blocked
                               ? stale_links_.insert(anchor).is_new_entry
                               : static_cast<bool>(stale_links_.Take(anchor));
      if (changed) {
        InvalidateLink(anchor);
        queue_update = true;
      }
    }

    // If `node` is an element that is already marked as blocking child style
    // recalc, we don't need to traverse its subtree (all of its children should
    // already be accounted for).
    if (auto* element = DynamicTo<Element>(node);
        element && elements_blocking_child_style_recalc_.Contains(element)) {
      node = FlatTreeTraversal::NextSkippingChildren(*node, root);
      continue;
    }

    node = FlatTreeTraversal::Next(*node, root);
  }

  return queue_update;
}

}  // namespace blink
