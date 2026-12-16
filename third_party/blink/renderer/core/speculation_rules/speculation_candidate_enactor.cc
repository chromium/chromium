// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/speculation_rules/speculation_candidate_enactor.h"

#include <algorithm>
#include <utility>

#include "base/check.h"
#include "base/containers/to_vector.h"
#include "base/feature_list.h"
#include "base/notreached.h"
#include "net/http/http_no_vary_search_data.h"
#include "services/network/public/mojom/no_vary_search.mojom-blink.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/mojom/speculation_rules/speculation_rules.mojom-blink.h"
#include "third_party/blink/renderer/core/speculation_rules/speculation_candidate.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_vector.h"
#include "third_party/blink/renderer/platform/heap/member.h"
#include "third_party/blink/renderer/platform/heap/visitor.h"
#include "third_party/blink/renderer/platform/weborigin/kurl.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"
#include "third_party/blink/renderer/platform/wtf/vector.h"
#include "third_party/blink/renderer/platform/wtf/wtf_size_t.h"
#include "url/gurl.h"

namespace blink {

namespace {

// Converts a blink-variant No-Vary-Search hint into net's matcher type. This
// mirrors content's no_vary_search::ParseHttpNoVarySearchDataFromMojom for the
// blink mojom variant.
net::HttpNoVarySearchData ToNetNoVarySearch(
    const network::mojom::blink::NoVarySearchPtr& nvs) {
  const network::mojom::blink::SearchParamsVariancePtr& variance =
      nvs->search_variance;
  auto to_utf8 = [](const String& param) { return param.Utf8(); };
  if (variance->is_vary_params()) {
    return net::HttpNoVarySearchData::CreateFromVaryParams(
        base::ToVector(variance->get_vary_params(), to_utf8),
        nvs->vary_on_key_order);
  }
  return net::HttpNoVarySearchData::CreateFromNoVaryParams(
      base::ToVector(variance->get_no_vary_params(), to_utf8),
      nvs->vary_on_key_order);
}

// Returns true if `candidate` should be enacted for an interaction on
// `interaction_url`: either an exact URL match, or a No-Vary-Search-hint
// match (the candidate declares that the differing query params don't vary
// the response). Mirrors PreloadingDecider's exact +
// EnumerateNoVarySearchMatchedCandidates matching.
bool CandidateMatchesInteractionUrl(const KURL& interaction_url,
                                    const SpeculationCandidate& candidate) {
  if (candidate.url() == interaction_url) {
    return true;
  }
  const network::mojom::blink::NoVarySearchPtr& hint =
      candidate.no_vary_search();
  if (!hint) {
    return false;
  }
  return ToNetNoVarySearch(hint).AreEquivalent(GURL(interaction_url),
                                               GURL(candidate.url()));
}

// Key that buckets candidates by the parts an exact or No-Vary-Search match
// requires to be identical: scheme, host, port and path. Only the query may
// differ under No-Vary-Search, so stripping the query and fragment yields a key
// shared by every candidate that could match a given interaction URL.
String CandidateUrlMatchKey(const KURL& url) {
  KURL key = url;
  key.SetQuery(String());
  key.RemoveFragmentIdentifier();
  return key.GetString();
}

}  // namespace

SpeculationCandidateEnactor::SpeculationCandidateEnactor() = default;
SpeculationCandidateEnactor::~SpeculationCandidateEnactor() = default;

void SpeculationCandidateEnactor::RecordSentCandidates(
    const HeapVector<Member<SpeculationCandidate>>& candidates) {
  // Accumulate candidates for the SpeculationMeasurement API.
  // Candidates are never removed.
  for (SpeculationCandidate* candidate : candidates) {
    bool already_tracked =
        std::ranges::any_of(sent_candidates_, [&](const auto& existing) {
          return existing->IsSimilarFromAuthorPerspective(*candidate);
        });
    if (!already_tracked) {
      sent_candidates_.push_back(candidate);
    }
    // Immediate-eagerness candidates are activated by the browser as soon as
    // they are sent, so the renderer records them as activated immediately.
    // Non-immediate candidates become activated later, when a renderer-side
    // heuristic enacts them (see EnactMatchingCandidates).
    if (candidate->eagerness() ==
        mojom::blink::SpeculationEagerness::kImmediate) {
      MarkCandidateActivated(candidate);
    }
  }

  // Rebuild the active candidate list and index for EnactMatchingCandidates so
  // removed rule sets or links are no longer considered for enactment.
  current_candidates_ = candidates;
  current_candidates_by_match_key_.clear();
  for (wtf_size_t i = 0; i < current_candidates_.size(); ++i) {
    current_candidates_by_match_key_
        .insert(CandidateUrlMatchKey(current_candidates_[i]->url()),
                Vector<wtf_size_t>())
        .stored_value->value.push_back(i);
  }
}

bool SpeculationCandidateEnactor::OnPointerDownHeuristic(
    const KURL& url,
    mojom::blink::SpeculationHost* host) {
  // Mirrors PreloadingDecider::BehaviorConfig::pointer_down_eagerness_.
  Vector<mojom::blink::SpeculationEagerness> eagernesses = {
      mojom::blink::SpeculationEagerness::kConservative,
      mojom::blink::SpeculationEagerness::kModerate};
  if (base::FeatureList::IsEnabled(features::kPreloadingEagerHoverHeuristics)) {
    eagernesses.push_back(mojom::blink::SpeculationEagerness::kEager);
  }
  return EnactMatchingCandidates(
      url, eagernesses, mojom::blink::SpeculationHeuristic::kPointerDown, host);
}

bool SpeculationCandidateEnactor::OnHoverHeuristic(
    const KURL& url,
    mojom::blink::SpeculationEagerness triggered_eagerness,
    mojom::blink::SpeculationHost* host) {
  // A hover that reaches the `triggered_eagerness` dwell threshold enacts only
  // candidates registered at exactly that eagerness, matching
  // PreloadingDecider::OnPointerHover (which excludes all other eagerness
  // levels for a given hover event).
  return EnactMatchingCandidates(
      url, {triggered_eagerness},
      mojom::blink::SpeculationHeuristic::kPointerHover, host);
}

bool SpeculationCandidateEnactor::OnViewportHeuristic(
    const KURL& url,
    mojom::blink::SpeculationEagerness triggered_eagerness,
    mojom::blink::SpeculationHost* host) {
  using mojom::blink::SpeculationEagerness;
  using mojom::blink::SpeculationHeuristic;

  // The moderate/eager viewport heuristics each enact candidates at exactly
  // their eagerness (matching PreloadingDecider's kModerateViewportHeuristic /
  // kEagerViewportHeuristic predictors).
  SpeculationHeuristic heuristic;
  switch (triggered_eagerness) {
    case SpeculationEagerness::kModerate:
      heuristic = SpeculationHeuristic::kViewportModerate;
      break;
    case SpeculationEagerness::kEager:
      heuristic = SpeculationHeuristic::kViewportEager;
      break;
    case SpeculationEagerness::kConservative:
    case SpeculationEagerness::kImmediate:
      // Viewport heuristics are only triggered for `kModerate` and `kEager`
      // (by `AnchorElementInteractionTracker`). `kImmediate` candidates are
      // enacted when sent, and `kConservative` has no viewport heuristic.
      NOTREACHED();
  }
  return EnactMatchingCandidates(url, {triggered_eagerness}, heuristic, host);
}

bool SpeculationCandidateEnactor::EnactMatchingCandidates(
    const KURL& url,
    const Vector<mojom::blink::SpeculationEagerness>& eagernesses,
    mojom::blink::SpeculationHeuristic heuristic,
    mojom::blink::SpeculationHost* host) {
  // `immediate` candidates are enacted when candidates are updated, not via
  // these interaction heuristics, so callers never pass `immediate` here.
  CHECK(!eagernesses.Contains(mojom::blink::SpeculationEagerness::kImmediate));

  if (!host) {
    return false;
  }
  // A heuristic can match several candidates for the same URL (e.g. a
  // `conservative` and a `moderate` rule, both enacted on pointerdown). Enact
  // just one candidate per action, merging the tags of every matching
  // candidate into it (mirroring the browser's
  // GetMergedSpeculationTagsFromSuitableCandidates). Enacting them separately
  // would let the browser dedupe the later attempts and drop their tags.
  struct Enactment {
    mojom::blink::SpeculationAction action;
    wtf_size_t representative;  // Index into `current_candidates_`.
    Vector<String> tags;        // Union of matching candidates' tags.
  };
  // Only candidates that share the interaction URL's scheme/host/port/path can
  // match, so consult that bucket rather than scanning every active candidate.
  auto candidates_bucket =
      current_candidates_by_match_key_.find(CandidateUrlMatchKey(url));
  if (candidates_bucket == current_candidates_by_match_key_.end()) {
    return false;
  }

  Vector<Enactment> enactments;

  for (wtf_size_t i : candidates_bucket->value) {
    const SpeculationCandidate& candidate = *current_candidates_[i];
    if (!eagernesses.Contains(candidate.eagerness()) ||
        !CandidateMatchesInteractionUrl(url, candidate)) {
      continue;
    }
    auto it =
        std::ranges::find(enactments, candidate.action(), &Enactment::action);
    if (it == enactments.end()) {
      enactments.push_back(Enactment{candidate.action(), i, candidate.tags()});
      continue;
    }
    // Merge this candidate's tags into the action's enactment.
    for (const String& tag : candidate.tags()) {
      if (!it->tags.Contains(tag)) {
        it->tags.push_back(tag);
      }
    }
  }

  for (Enactment& enactment : enactments) {
    SpeculationCandidate* candidate =
        current_candidates_[enactment.representative];
    mojom::blink::SpeculationCandidatePtr mojom_candidate =
        candidate->ToMojom();
    mojom_candidate->tags = std::move(enactment.tags);
    host->EnactCandidate(std::move(mojom_candidate), heuristic);
    MarkCandidateActivated(candidate);
  }
  return !enactments.empty();
}

void SpeculationCandidateEnactor::MarkCandidateActivated(
    SpeculationCandidate* candidate) {
  const bool already_activated =
      std::ranges::any_of(activated_candidates_, [&](const auto& existing) {
        return existing->IsSimilarFromAuthorPerspective(*candidate);
      });
  if (!already_activated) {
    activated_candidates_.push_back(candidate);
  }
}

void SpeculationCandidateEnactor::Trace(Visitor* visitor) const {
  visitor->Trace(sent_candidates_);
  visitor->Trace(activated_candidates_);
  visitor->Trace(current_candidates_);
}

}  // namespace blink
