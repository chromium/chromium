// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_SPECULATION_RULES_DOCUMENT_RULE_LINK_TRACKER_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_SPECULATION_RULES_DOCUMENT_RULE_LINK_TRACKER_H_

#include "base/functional/function_ref.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_hash_map.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_hash_set.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_vector.h"
#include "third_party/blink/renderer/platform/heap/forward.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/heap/member.h"

namespace blink {

class AtomicString;
class Document;
class Element;
class HTMLAnchorElementBase;
class KURL;
class SpeculationCandidate;

// Tracks connected links in a Document for document-rule speculation matching,
// caches per-link speculation candidates until invalidated, tracks links whose
// ComputedStyle is stale under display locks, and evaluates per-link
// eligibility when collecting candidates.
class DocumentRuleLinkTracker final
    : public GarbageCollected<DocumentRuleLinkTracker> {
 public:
  // Invoked for each eligible pending link during `CollectCandidates()`.
  // Implementations should append any candidates generated for `link` to
  // `out_candidates` (leaving `out_candidates` empty if `link` matches no
  // rules) and must not reentrantly mutate the tracker.
  using MatchLinkCallback = base::FunctionRef<void(
      HTMLAnchorElementBase& link,
      const KURL& href_url,
      HeapVector<Member<SpeculationCandidate>>& out_candidates)>;

  // Initializes tracking for all links currently connected in `document` as
  // pending evaluation.
  explicit DocumentRuleLinkTracker(const Document& document);
  DocumentRuleLinkTracker(const DocumentRuleLinkTracker&) = delete;
  DocumentRuleLinkTracker& operator=(const DocumentRuleLinkTracker&) = delete;

  // Tracks a connected, untracked, non-null `link` (`link->IsLink()` must be
  // true) for evaluation on the next `CollectCandidates()` call.
  void AddLink(HTMLAnchorElementBase* link);

  // Stops tracking a currently tracked, non-null `link`.
  void RemoveLink(HTMLAnchorElementBase* link);

  // Updates tracking for a connected, non-null `link` whose `href` attribute
  // changed (`old_value != new_value`): adds, removes, or invalidates it.
  void HrefAttributeChanged(HTMLAnchorElementBase* link,
                            const AtomicString& old_value,
                            const AtomicString& new_value);

  // Marks a non-null `link` as needing re-evaluation on the next
  // `CollectCandidates()` call.
  void InvalidateLink(HTMLAnchorElementBase* link);

  // Marks all tracked links as needing re-evaluation on the next
  // `CollectCandidates()` call.
  void InvalidateAllLinks();

  // Display-lock tracking hooks (`root` and elements in `roots` must be
  // non-null). Returns true if speculation candidates should be scheduled for
  // re-evaluation.
  [[nodiscard]] bool ChildStyleRecalcBlocked(Element* root);
  [[nodiscard]] bool DidStyleChildren(Element* root);
  [[nodiscard]] bool DisplayLockedRootsForceUpdateEnded(
      const HeapVector<Member<Element>>& roots);

  // Stops tracking a display-locked `root` (`root` must be non-null) when it is
  // disconnected from the document.
  void DisplayLockedElementDisconnected(Element* root);

  // Evaluates all eligible pending links via `match_link` (when `has_rule_sets`
  // is true), caches the resulting candidates, and appends all matched
  // candidates to `out_candidates`.
  void CollectCandidates(
      bool has_rule_sets,
      MatchLinkCallback match_link,
      HeapVector<Member<SpeculationCandidate>>& out_candidates);

  void Trace(Visitor*) const;

 private:
  // Returns true if `link` (with `href_url`) is eligible to generate document
  // rule speculation candidates based on URL validity, ComputedStyle, and
  // display-lock state.
  bool IsLinkEligibleForSpeculation(const HTMLAnchorElementBase& link,
                                    const KURL& href_url) const;

  // Updates display-lock staleness for `root`'s descendant links and
  // invalidates any whose staleness changed. Returns true if any link's
  // staleness changed.
  [[nodiscard]] bool SetChildStyleRecalcBlocked(Element* root, bool blocked);

  // The following data structures together keep track of all the links in
  // the document. `matched_links_` contains links that match at least one
  // document rule, and also caches a list of speculation candidates created for
  // that link. `unmatched_links_` are links that are known to not match any
  // document rules. `pending_links_` are links that haven't been matched
  // against all the document rules yet.
  //
  // TODO(crbug.com/1371522): Consider removing `unmatched_links_` and
  // re-traverse the document to find all links when a new ruleset is
  // added/removed.
  HeapHashMap<Member<HTMLAnchorElementBase>,
              Member<GCedHeapVector<Member<SpeculationCandidate>>>>
      matched_links_;
  HeapHashSet<Member<HTMLAnchorElementBase>> unmatched_links_;
  HeapHashSet<Member<HTMLAnchorElementBase>> pending_links_;

  // Links with ComputedStyle that wasn't updated after the most recent style
  // update (due to having a display-locked ancestor).
  HeapHashSet<Member<const HTMLAnchorElementBase>> stale_links_;
  HeapHashSet<Member<Element>> elements_blocking_child_style_recalc_;
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_SPECULATION_RULES_DOCUMENT_RULE_LINK_TRACKER_H_
