// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/speculation_rules/document_rule_link_tracker.h"

#include <utility>

#include "base/check.h"
#include "base/check_op.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/node.h"
#include "third_party/blink/renderer/core/dom/shadow_including_tree_order_traversal.h"
#include "third_party/blink/renderer/core/html/html_anchor_element.h"
#include "third_party/blink/renderer/core/speculation_rules/speculation_candidate.h"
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

  pending_links_.insert(link);
  // We don't check LockedAncestorPreventingStyle here because this
  // function can be called during node insertion (InsertedInto), at which point
  // slot assignment recalculation is forbidden. The check for display-locked
  // ancestors is done later in CollectCandidates when we actually process the
  // links.
}

void DocumentRuleLinkTracker::RemoveLink(HTMLAnchorElementBase* link) {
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
}

}  // namespace blink
