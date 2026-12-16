// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_SPECULATION_RULES_SPECULATION_CANDIDATE_ENACTOR_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_SPECULATION_RULES_SPECULATION_CANDIDATE_ENACTOR_H_

#include "third_party/blink/public/mojom/speculation_rules/speculation_rules.mojom-blink-forward.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_vector.h"
#include "third_party/blink/renderer/platform/heap/forward.h"
#include "third_party/blink/renderer/platform/heap/member.h"
#include "third_party/blink/renderer/platform/wtf/allocator/allocator.h"
#include "third_party/blink/renderer/platform/wtf/hash_map.h"
#include "third_party/blink/renderer/platform/wtf/text/string_hash.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"
#include "third_party/blink/renderer/platform/wtf/vector.h"
#include "third_party/blink/renderer/platform/wtf/wtf_size_t.h"

namespace blink {

class KURL;
class SpeculationCandidate;

// Tracks speculation candidates sent to the browser, records which candidates
// have been activated for the SpeculationMeasurement API
// (`performance.getSpeculations()`), and enacts matching non-immediate
// candidates in response to renderer-side interaction heuristics.
class SpeculationCandidateEnactor {
  DISALLOW_NEW();

 public:
  SpeculationCandidateEnactor();
  ~SpeculationCandidateEnactor();
  SpeculationCandidateEnactor(const SpeculationCandidateEnactor&) = delete;
  SpeculationCandidateEnactor& operator=(const SpeculationCandidateEnactor&) =
      delete;

  // Returns all speculation candidates ever sent to the browser process.
  // Candidates are accumulated and never removed.
  const HeapVector<Member<SpeculationCandidate>>& sent_candidates() const {
    return sent_candidates_;
  }

  // Returns the speculation candidates the renderer has actually activated: a
  // superset-free view of what was prefetched/prerendered, rather than merely
  // proposed. Contains immediate-eagerness candidates (enacted as soon as they
  // are sent) plus non-immediate candidates enacted by the renderer-side
  // link-selection heuristics (pointerdown/hover/viewport).
  const HeapVector<Member<SpeculationCandidate>>& activated_candidates() const {
    return activated_candidates_;
  }

  // Records newly sent candidates (and immediate activations) for the
  // SpeculationMeasurement API, and refreshes the active candidate set used by
  // renderer-driven heuristic enactment.
  void RecordSentCandidates(
      const HeapVector<Member<SpeculationCandidate>>& candidates);

  // Renderer-driven enactment. Each returns whether a candidate was enacted,
  // which the caller reports to the browser so that it doesn't handle the same
  // interaction as well. `host` may be null (in which case nothing is enacted
  // and `false` is returned) and is not retained beyond the call.
  // For `OnHoverHeuristic`, `triggered_eagerness` must not be
  // `mojom::blink::SpeculationEagerness::kImmediate`. For
  // `OnViewportHeuristic`, `triggered_eagerness` must be
  // `mojom::blink::SpeculationEagerness::kModerate` or
  // `mojom::blink::SpeculationEagerness::kEager`.
  [[nodiscard]] bool OnPointerDownHeuristic(
      const KURL& url,
      mojom::blink::SpeculationHost* host);
  [[nodiscard]] bool OnHoverHeuristic(
      const KURL& url,
      mojom::blink::SpeculationEagerness triggered_eagerness,
      mojom::blink::SpeculationHost* host);
  [[nodiscard]] bool OnViewportHeuristic(
      const KURL& url,
      mojom::blink::SpeculationEagerness triggered_eagerness,
      mojom::blink::SpeculationHost* host);

  void Trace(Visitor*) const;

 private:
  // Shared implementation for the renderer-driven heuristics above: asks `host`
  // to enact every active candidate whose URL matches `url` (exact or
  // No-Vary-Search) and whose eagerness is in `eagernesses`, attributing the
  // enactment to `heuristic`. `host` may be null (returns `false`) and is not
  // retained beyond the call. `eagernesses` must not contain
  // `mojom::blink::SpeculationEagerness::kImmediate`. Returns whether any
  // candidate was enacted.
  [[nodiscard]] bool EnactMatchingCandidates(
      const KURL& url,
      const Vector<mojom::blink::SpeculationEagerness>& eagernesses,
      mojom::blink::SpeculationHeuristic heuristic,
      mojom::blink::SpeculationHost* host);

  // Records `candidate` as activated for the SpeculationMeasurement API,
  // deduplicating against already-recorded candidates.
  void MarkCandidateActivated(SpeculationCandidate* candidate);

  // Stores the current speculation candidates for the
  // SpeculationMeasurement API. These are populated when candidates are
  // sent to the browser and represent what the page has requested via
  // speculation rules.
  HeapVector<Member<SpeculationCandidate>> sent_candidates_;

  // Subset of `sent_candidates_` that the renderer has actually activated
  // (immediate candidates + heuristic-enacted candidates). See
  // activated_candidates(). Deduplicated the same way as `sent_candidates_`.
  HeapVector<Member<SpeculationCandidate>> activated_candidates_;

  // Stores the active speculation candidates from the most recent
  // RecordSentCandidates() call, and indexes them by each candidate's URL with
  // the query and fragment removed. An exact or No-Vary-Search match requires
  // an identical scheme/host/port/path, so EnactMatchingCandidates only has to
  // look at the bucket for the interaction URL instead of scanning every
  // candidate. Rebuilt on each candidate update so removed rule sets or links
  // are no longer considered for enactment.
  HeapVector<Member<SpeculationCandidate>> current_candidates_;
  HashMap<String, Vector<wtf_size_t>> current_candidates_by_match_key_;
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_SPECULATION_RULES_SPECULATION_CANDIDATE_ENACTOR_H_
