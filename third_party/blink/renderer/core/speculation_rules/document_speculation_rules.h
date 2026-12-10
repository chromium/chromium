// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_SPECULATION_RULES_DOCUMENT_SPECULATION_RULES_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_SPECULATION_RULES_DOCUMENT_SPECULATION_RULES_H_

#include "third_party/blink/public/mojom/speculation_rules/speculation_rules.mojom-blink.h"
#include "third_party/blink/renderer/core/core_export.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/speculation_rules/speculation_rule_set.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_vector.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/mojo/heap_mojo_remote.h"
#include "third_party/blink/renderer/platform/supplementable.h"
#include "third_party/blink/renderer/platform/wtf/hash_map.h"

namespace blink {

class HTMLAnchorElementBase;
class SpeculationCandidate;
class SpeculationRuleLoader;

// This corresponds to the document's list of speculation rule sets.
//
// Updates are pushed asynchronously.
class CORE_EXPORT DocumentSpeculationRules final
    : public GarbageCollected<DocumentSpeculationRules>,
      public Supplement<Document> {
 public:
  static const char kSupplementName[];

  static DocumentSpeculationRules& From(Document&);
  static DocumentSpeculationRules* FromIfExists(Document&);

  explicit DocumentSpeculationRules(Document&);

  const HeapVector<Member<SpeculationRuleSet>>& rule_sets() const {
    return rule_sets_;
  }

  // Appends a newly added rule set.
  void AddRuleSet(SpeculationRuleSet*);

  // Removes a rule set from consideration.
  void RemoveRuleSet(SpeculationRuleSet*);

  void AddSpeculationRuleLoader(SpeculationRuleLoader*);
  void RemoveSpeculationRuleLoader(SpeculationRuleLoader*);

  void LinkInserted(HTMLAnchorElementBase* link);
  void LinkRemoved(HTMLAnchorElementBase* link);
  void HrefAttributeChanged(HTMLAnchorElementBase* link,
                            const AtomicString& old_value,
                            const AtomicString& new_value);
  void ReferrerPolicyAttributeChanged(HTMLAnchorElementBase* link);
  void RelAttributeChanged(HTMLAnchorElementBase* link);
  void TargetAttributeChanged(HTMLAnchorElementBase* link);
  void DocumentReferrerPolicyChanged();
  void DocumentBaseURLChanged();
  void DocumentBaseTargetChanged();
  void LinkMatchedSelectorsUpdated(HTMLAnchorElementBase* link);
  void LinkGainedOrLostComputedStyle(HTMLAnchorElementBase* link);
  void DocumentStyleUpdated();
  void ChildStyleRecalcBlocked(Element* root);
  void DisplayLockedRootsForceUpdateEnded(
      const HeapVector<Member<Element>>& roots);
  void DidStyleChildren(Element* root);
  void DisplayLockedElementDisconnected(Element* root);

  void DocumentRestoredFromBFCache();

  const HeapVector<Member<StyleRule>>& selectors() { return selectors_; }

  // Returns the "moderate_viewport_heuristics" author overrides from the first
  // rule set that specifies them, or nullopt if none do. There is intentionally
  // no conflict resolution between rule sets: the first match wins.
  std::optional<ModerateViewportHeuristicsParams>
  GetModerateViewportHeuristicsParams() const;

  // Returns all speculation candidates ever sent to the browser process.
  // Candidates are accumulated and never removed.
  // Used by performance.getSpeculations() to expose navigation data.
  const HeapVector<Member<SpeculationCandidate>>& sent_candidates() const {
    return sent_candidates_;
  }

  // Returns the speculation candidates the renderer has actually activated: a
  // superset-free view of what was prefetched/prerendered, rather than merely
  // proposed. Contains immediate-eagerness candidates (enacted as soon as they
  // are sent) plus non-immediate candidates enacted by the renderer-side
  // link-selection heuristics (pointerdown/hover/viewport). Used by
  // performance.getSpeculations() to report the enacted navigation set.
  const HeapVector<Member<SpeculationCandidate>>& activated_candidates() const {
    return activated_candidates_;
  }

  // Renderer-driven enactment. Each returns whether a candidate was enacted,
  // which the caller reports to the browser so that it doesn't handle the same
  // interaction as well.
  [[nodiscard]] bool OnPointerDownHeuristic(const KURL& url);
  [[nodiscard]] bool OnHoverHeuristic(
      const KURL& url,
      mojom::blink::SpeculationEagerness triggered_eagerness);
  [[nodiscard]] bool OnViewportHeuristic(
      const KURL& url,
      mojom::blink::SpeculationEagerness triggered_eagerness);

  // Requests a future call to UpdateSpeculationCandidates, if none is yet
  // scheduled.
  void QueueUpdateSpeculationCandidates(bool force_style_update = false);

  void FlushMojoMessageForTesting();

  void Trace(Visitor*) const override;

 private:
  // Retrieves a valid proxy to the speculation host in the browser.
  // May be null if the execution context does not exist.
  mojom::blink::SpeculationHost* GetHost();

  // Shared implementation for the renderer-driven heuristics above: asks the
  // browser to enact every sent candidate whose URL equals `url` and whose
  // eagerness is in `eagernesses`, attributing the enactment to `heuristic`.
  // Returns whether any candidate was enacted.
  [[nodiscard]] bool EnactMatchingCandidates(
      const KURL& url,
      const Vector<mojom::blink::SpeculationEagerness>& eagernesses,
      mojom::blink::SpeculationHeuristic heuristic);

  // Records `candidate` as activated for the SpeculationMeasurement API,
  // deduplicating against already-recorded candidates.
  void MarkCandidateActivated(SpeculationCandidate* candidate);

  // Executes in a microtask after QueueUpdateSpeculationCandidates.
  void UpdateSpeculationCandidatesMicrotask();

  // Pushes the current speculation candidates to the browser, immediately.
  // Can be entered either through `UpdateSpeculationCandidatesMicrotask` or
  // `DocumentStyleUpdated`.
  void UpdateSpeculationCandidates();

  // Appends candidates populated from list rules (rules with explicit "urls")
  // across all rule sets.
  void AddListBasedSpeculationCandidates(
      HeapVector<Member<SpeculationCandidate>>& candidates);

  // Appends all candidates populated from links in the document (based on
  // document rules in all the rule sets).
  void AddLinkBasedSpeculationCandidates(
      HeapVector<Member<SpeculationCandidate>>& candidates);

  // Appends candidates for a single eligible `link` matching document rules
  // across `rule_sets_`.
  void MatchLinkAgainstRuleSets(
      HTMLAnchorElementBase& link,
      const KURL& href_url,
      HeapVector<Member<SpeculationCandidate>>& out_candidates);

  // Returns true if `link` (with `href_url`) has a valid HTTP-family URL, a
  // computed style, and is not under a display-locked ancestor.
  bool IsLinkEligibleForSpeculation(const HTMLAnchorElementBase& link,
                                    const KURL& href_url) const;

  // Records newly sent candidates (and immediate activations) for the
  // SpeculationMeasurement API and renderer-driven heuristic enactment.
  void RecordSentCandidates(
      const HeapVector<Member<SpeculationCandidate>>& candidates);

  // Initializes link tracking by adding all links in the document (in
  // shadow-including tree order) to |pending_links_|.
  void InitializeIfNecessary();

  // Helper methods that are used to deal with link/document attribute changes
  // that could invalidate the list of speculation candidates.
  void LinkAttributeChanged(HTMLAnchorElementBase* link);
  void DocumentPropertyChanged();

  // Helper methods to modify |matched_links_|, |unmatched_links_|, and
  // |pending_links_|.
  void AddLink(HTMLAnchorElementBase* link);
  void RemoveLink(HTMLAnchorElementBase* link);
  void InvalidateLink(HTMLAnchorElementBase* link);
  void InvalidateAllLinks();

  // Updates whether display-locked |root| blocks child style recalc in
  // |elements_blocking_child_style_recalc_| and traverses its flat-tree
  // descendants (skipping nested elements already blocking child style recalc)
  // to add or remove descendant links in |stale_links_|, invalidating changed
  // links.
  void SetChildStyleRecalcBlocked(Element* root, bool blocked);

  // Populates |selectors_| and notifies the StyleEngine.
  void UpdateSelectors();

  // Called when LCP is predicted.
  void OnLCPPredicted(const Element* lcp_candidate);

  // Tracks when the next update to speculation candidates is scheduled to
  // occur. See `SetPendingUpdateState` for details.
  enum class PendingUpdateState : uint8_t {
    kNoUpdate = 0,

    // A microtask to run `UpdateSpeculationCandidatesMicrotask` is queued.
    // It does not need a forced style update.
    kMicrotaskQueued,

    // Candidates should be updated the next time the style engine updates
    // style.
    kOnNextStyleUpdate,

    // A microtask to run `UpdateSpeculationCandidatesMicrotask` is queued.
    // It must update style when it does so.
    kMicrotaskQueuedWithForcedStyleUpdate,
  };
  friend std::ostream& operator<<(std::ostream&, const PendingUpdateState&);
  void SetPendingUpdateState(PendingUpdateState state);
  bool IsMicrotaskQueued() const {
    return pending_update_state_ == PendingUpdateState::kMicrotaskQueued ||
           pending_update_state_ ==
               PendingUpdateState::kMicrotaskQueuedWithForcedStyleUpdate;
  }

  HeapVector<Member<SpeculationRuleSet>> rule_sets_;
  HeapMojoRemote<mojom::blink::SpeculationHost> host_;
  HeapHashSet<Member<SpeculationRuleLoader>> speculation_rule_loaders_;

  // The following data structures together keep track of all the links in
  // the document. |matched_links_| contains links that match at least one
  // document rule, and also caches a list of speculation candidates created for
  // that link. |unmatched_links_| are links that are known to not match any
  // document rules. |pending_links_| are links that haven't been matched
  // against all the document rules yet.
  // TODO(crbug.com/1371522): Consider removing |unmatched_links_| and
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

  // Collects every CSS selector from every CSS selector document rule predicate
  // in this document's speculation rules.
  HeapVector<Member<StyleRule>> selectors_;

  bool initialized_ = false;
  PendingUpdateState pending_update_state_ = PendingUpdateState::kNoUpdate;

  // Set to true if the EventHandlerRegistry has recorded this object's need to
  // observe pointer events.
  // TODO(crbug.com/1425870): This can be deleted when/if these discrete events
  // are no longer filtered by default.
  bool wants_pointer_events_ = false;

  // Stores the current speculation candidates for the
  // SpeculationMeasurement API. These are populated when candidates are
  // sent to the browser and represent what the page has requested via
  // speculation rules.
  HeapVector<Member<SpeculationCandidate>> sent_candidates_;

  // Subset of `sent_candidates_` that the renderer has actually activated
  // (immediate candidates + heuristic-enacted candidates). See
  // activated_candidates(). Deduplicated the same way as `sent_candidates_`.
  HeapVector<Member<SpeculationCandidate>> activated_candidates_;

  // Indexes `sent_candidates_` by each candidate's URL with the query and
  // fragment removed. An exact or No-Vary-Search match requires an identical
  // scheme/host/port/path, so EnactMatchingCandidates only has to look at the
  // bucket for the interaction URL instead of scanning every candidate. The
  // stored indices stay valid because `sent_candidates_` is append-only.
  HashMap<String, Vector<wtf_size_t>> sent_candidates_by_match_key_;
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_SPECULATION_RULES_DOCUMENT_SPECULATION_RULES_H_
