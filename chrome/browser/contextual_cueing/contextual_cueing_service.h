// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_CONTEXTUAL_CUEING_CONTEXTUAL_CUEING_SERVICE_H_
#define CHROME_BROWSER_CONTEXTUAL_CUEING_CONTEXTUAL_CUEING_SERVICE_H_

#include <optional>
#include <string>

#include "base/auto_reset.h"
#include "base/containers/circular_deque.h"
#include "base/containers/lru_cache.h"
#include "base/containers/span.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/sequence_checker.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/contextual_cueing/cue_target.h"
#include "components/contextual_cueing/nudge_cap_tracker.h"
#include "components/contextual_cueing/ucb_scorer.h"
#include "components/keyed_service/core/keyed_service.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_map.h"
#include "url/gurl.h"
#include "url/origin.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/contextual_cueing/internals/contextual_cueing_internals.mojom.h"
#endif

class PrefService;

namespace contextual_cueing {

enum class ContextualCueingDecision;
enum class ContextualCueSurveyCategory;

// Determines the HaTS survey category for a given cue target type and CUJ.
ContextualCueSurveyCategory GetSurveyCategory(CueTargetType cue_type,
                                              const std::string& cuj);

// Returns the sanitized CUJ name to log in the HaTS survey metadata, converting
// internal code names (e.g. "Indigo") to external identifiers.
std::string GetSurveyCujName(const std::string& cuj);

class ContextualCueingService : public KeyedService {
 public:
  static constexpr size_t kMaxShownCues = 20;

  explicit ContextualCueingService(PrefService* pref_service);
  ~ContextualCueingService() override;

  // Reports a page load occurred. This is used to keep track of quiet
  // page loads requirement after a cueing UI is shown.
  void ReportPageLoad();

  enum class AllowedIntrusivenessResult {
    kLoud,
    kQuiet,
    kBlocked,
  };

  // Called when the user clicks the cue action button.
  void OnCueClicked(UcbTargetKey key, bool record_ucb_stats);

  // Called when the user dismisses the cue.
  void OnCueDismissed(UcbTargetKey key, bool record_ucb_stats);

  // Called when the cue is shown to the user.
  void OnCueShown(const GURL& url,
                  UcbTargetKey key,
                  bool record_ucb_stats,
                  CueIntrusiveness intrusiveness = CueIntrusiveness::kLoud);

  // Returns true if a nudge can be shown at the specified intrusiveness level.
  ContextualCueingDecision CanShowCue(
      const GURL& url,
      CueIntrusiveness intrusiveness = CueIntrusiveness::kLoud) const;

  // Returns the highest allowed intrusiveness tier and the associated decision.
  std::pair<AllowedIntrusivenessResult, ContextualCueingDecision>
  GetAllowedIntrusiveness(const GURL& url) const;

  struct UcbSelectionResult {
    size_t candidate_index = 0;
    double score = 0.0;
    // True when all eligible candidates scored below the UCB control-arm
    // baseline threshold and this candidate was selected via probabilistic
    // re-exploration.
    bool is_reexploration = false;
  };
  // Returns the UCB score for the given target key, incorporating per-target
  // interaction stats and UCB hyperparameters from Finch.
  double GetUcbScore(UcbTargetKey key) const;

  // Evaluates `candidates` via UCB scoring and selects the winning candidate.
  // Preserves `candidates` order when UCB scores are equal. When
  // `kContextualCueingV2UcbControlArm` is enabled and all candidates score
  // below `kUcbControlArmBaselineThreshold`, returns std::nullopt unless
  // probabilistic re-exploration (`kUcbControlArmReexploreProbability`) selects
  // the highest-scoring suppressed candidate. Also returns std::nullopt if
  // `candidates` is empty.
  std::optional<UcbSelectionResult> SelectUcbWinner(
      base::span<const UcbTargetKey> candidates) const;

  // Overrides the uniform random generator in [0.0, 1.0) used for probabilistic
  // UCB re-exploration for the lifetime of the returned AutoReset. `generator`
  // must be non-null, and `this` must outlive the returned AutoReset.
  [[nodiscard]] base::AutoReset<base::RepeatingCallback<double()>>
  SetRandDoubleGeneratorForTesting(base::RepeatingCallback<double()> generator);
  // Returns the per-target interaction stats for the given target key.
  const TargetStats& GetStatsForTarget(UcbTargetKey key) const;

  // Returns the total number of impressions across all targets.
  int GetTotalImpressions() const;

#if !BUILDFLAG(IS_ANDROID)
  using CueLogPtr = contextual_cueing_internals::mojom::CueLogPtr;

  // Logs metadata for a cue shown to the user for WebUI debugging.
  void LogCueShownMetadata(CueLogPtr cue_log);

  // Returns the list of shown cues for WebUI debugging.
  const base::circular_deque<CueLogPtr>& shown_cues() const {
    return shown_cues_;
  }
#endif

 private:
  // A counter for how many subsequent page load events will be prevented from
  // showing a nudge. This is to limit the frequency at which consecutive page
  // loads can trigger nudges.
  size_t remaining_quiet_loads_ = 0;

  // The end of the backoff period triggered by the last shown nudge.
  std::optional<base::TimeTicks> shown_backoff_end_time_;

  // Number of times the cueing nudge has been dismissed (i.e. closed by the
  // user). This count resets to 0 if nudge is clicked on by the user.
  int dismiss_count_ = 0;

  // The end of the backoff period triggered by the last dismissed nudge.
  std::optional<base::TimeTicks> dismiss_backoff_end_time_;

  // The end of the backoff period triggered by the last clicked nudge.
  std::optional<base::TimeTicks> click_backoff_end_time_;

  // Tracker to limit the number of nudges shown over a certain duration.
  NudgeCapTracker recent_nudge_tracker_;

  // Maintains the recently visited origins along with their nudge cap tracking.
  base::LRUCache<url::Origin, NudgeCapTracker> recent_visited_origins_;

  // Per-target interaction stats used by the UCB scorer.
  absl::flat_hash_map<UcbTargetKey, TargetStats> target_stats_;

  // Generates a uniform random double in [0.0, 1.0) for probabilistic
  // re-exploration of suppressed UCB arms. Overridable in tests.
  base::RepeatingCallback<double()> rand_double_generator_;

  // Writes the stats for `key` to the profile prefs.
  void WriteStatsToPref(UcbTargetKey key);

  // Not owned. Guaranteed to outlive this service (profile lifetime).
  const raw_ptr<PrefService> profile_prefs_;

  SEQUENCE_CHECKER(sequence_checker_);

#if !BUILDFLAG(IS_ANDROID)
  base::circular_deque<CueLogPtr> shown_cues_;
#endif
};

}  // namespace contextual_cueing

#endif  // CHROME_BROWSER_CONTEXTUAL_CUEING_CONTEXTUAL_CUEING_SERVICE_H_
