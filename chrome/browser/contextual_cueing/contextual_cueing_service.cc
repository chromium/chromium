// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/contextual_cueing/contextual_cueing_service.h"

#include <algorithm>
#include <cmath>
#include <utility>

#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/numerics/clamped_math.h"
#include "base/rand_util.h"
#include "base/strings/string_util.h"
#include "base/time/time.h"
#include "chrome/browser/contextual_cueing/cue_target.h"
#include "chrome/browser/contextual_cueing/features.h"
#include "chrome/browser/contextual_cueing/prefs.h"
#include "components/contextual_cueing/contextual_cueing_enums.h"
#include "components/contextual_cueing/nudge_cap_tracker.h"
#include "components/contextual_cueing/ucb_scorer.h"
#include "components/prefs/pref_service.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/contextual_cueing/internals/contextual_cueing_internals.mojom.h"
#endif

namespace {

const contextual_cueing::TargetStats kEmptyStats;

contextual_cueing::UCBHyperparameters GetUcbHyperparameters() {
  return contextual_cueing::UCBHyperparameters{
      .c = contextual_cueing::kUcbExplorationWeight.Get(),
      .alpha = contextual_cueing::kUcbAlpha.Get(),
      .beta = contextual_cueing::kUcbBeta.Get(),
      .gamma = contextual_cueing::kUcbGamma.Get(),
      .max_explore_impressions =
          contextual_cueing::kUcbMaxExploreImpressions.Get(),
  };
}

}  // namespace

namespace contextual_cueing {

ContextualCueSurveyCategory GetSurveyCategory(CueTargetType cue_type,
                                              const std::string& cuj) {
  if (cue_type == CueTargetType::kIndigo) {
    return ContextualCueSurveyCategory::kIndigo;
  }

  if (cue_type == CueTargetType::kGlic) {
    std::string cuj_upper = base::ToUpperASCII(cuj);
    if (cuj_upper.find("SHOP") != std::string::npos) {
      return ContextualCueSurveyCategory::kShopping;
    }
    if (cuj_upper.find("LEARN") != std::string::npos ||
        cuj_upper.find("QUIZ") != std::string::npos) {
      return ContextualCueSurveyCategory::kEducation;
    }
    if (cuj_upper.find("TRAVEL") != std::string::npos) {
      return ContextualCueSurveyCategory::kTravel;
    }
  }

  return ContextualCueSurveyCategory::kUnknown;
}

std::string GetSurveyCujName(const std::string& cuj) {
  if (base::EqualsCaseInsensitiveASCII(cuj, "Indigo")) {
    return "TRY_ON_YOU";
  }
  return cuj;
}

ContextualCueingService::ContextualCueingService(PrefService* profile_prefs)
    : recent_nudge_tracker_(kCueCapCount.Get(), kCueCapTime.Get()),
      recent_visited_origins_(kVisitedOriginsLimit.Get()),
      rand_double_generator_(base::BindRepeating(&base::RandDouble)),
      profile_prefs_(profile_prefs) {
  CHECK(profile_prefs_);
  // Restore per-target UCB stats from the persisted prefs so UCB scoring
  // carries historical signal across browser restarts.
  for (int i = 0; i <= static_cast<int>(UcbTargetKey::kMaxValue); ++i) {
    UcbTargetKey key = static_cast<UcbTargetKey>(i);
    TargetStats stats = prefs::GetTargetStatsFromPrefs(profile_prefs_, key);
    // Only store stats if there has been some activity, to save memory.
    if (stats.impressions > 0 || stats.clicks > 0 || stats.dismissals > 0) {
      target_stats_[key] = stats;
    }
  }
}
ContextualCueingService::~ContextualCueingService() = default;

void ContextualCueingService::WriteStatsToPref(UcbTargetKey key) {
  auto it = target_stats_.find(key);
  CHECK(it != target_stats_.end(), base::NotFatalUntil::M161);
  if (it == target_stats_.end()) {
    return;
  }
  prefs::SetTargetStatsInPrefs(profile_prefs_, key, it->second);
}

void ContextualCueingService::ReportPageLoad() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (remaining_quiet_loads_) {
    remaining_quiet_loads_--;
  }
}

void ContextualCueingService::OnCueClicked(UcbTargetKey key,
                                           bool record_ucb_stats) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  click_backoff_end_time_ = base::TimeTicks::Now() + kClickBackoffTime.Get();
  dismiss_count_ = 0;
  if (record_ucb_stats) {
    target_stats_[key].clicks = base::ClampAdd(target_stats_[key].clicks, 1);
    WriteStatsToPref(key);
  }
}

void ContextualCueingService::OnCueDismissed(UcbTargetKey key,
                                             bool record_ucb_stats) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  const base::TimeDelta max_backoff = kMaxDismissBackoffTime.Get();
  const base::TimeDelta base_backoff = kDismissBackoffTime.Get();
  const double multiplier = std::pow(
      std::max(0.0, kDismissBackoffMultiplierBase.Get()), dismiss_count_);
  const base::TimeDelta backoff_duration = std::max(
      base::TimeDelta(), std::min(base_backoff * multiplier, max_backoff));
  dismiss_backoff_end_time_ = base::TimeTicks::Now() + backoff_duration;
  dismiss_count_ = base::ClampAdd(dismiss_count_, 1);
  if (record_ucb_stats) {
    target_stats_[key].dismissals =
        base::ClampAdd(target_stats_[key].dismissals, 1);
    WriteStatsToPref(key);
  }
}

void ContextualCueingService::OnCueShown(const GURL& url,
                                         UcbTargetKey key,
                                         bool record_ucb_stats,
                                         CueIntrusiveness intrusiveness) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (intrusiveness == CueIntrusiveness::kLoud) {
    if (kMinPageCountBetweenNudges.Get()) {
      // Let the cue logic be performed the next page after quiet count pages.
      remaining_quiet_loads_ = kMinPageCountBetweenNudges.Get() + 1;
    }
    shown_backoff_end_time_ =
        base::TimeTicks::Now() + kMinTimeBetweenNudges.Get();

    recent_nudge_tracker_.CueingNudgeShown();

    auto origin = url::Origin::Create(url);
    auto origin_iter = recent_visited_origins_.Get(origin);
    if (origin_iter == recent_visited_origins_.end()) {
      origin_iter = recent_visited_origins_.Put(
          origin, NudgeCapTracker(kCueCapCountPerOrigin.Get(),
                                  kCueCapTimePerOrigin.Get()));
    }
    origin_iter->second.CueingNudgeShown();
  }

  if (record_ucb_stats) {
    target_stats_[key].impressions =
        base::ClampAdd(target_stats_[key].impressions, 1);
    WriteStatsToPref(key);
  }
}

#if !BUILDFLAG(IS_ANDROID)
void ContextualCueingService::LogCueShownMetadata(CueLogPtr cue_log) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (cue_log) {
    if (shown_cues_.size() >= kMaxShownCues) {
      shown_cues_.pop_front();
    }
    shown_cues_.push_back(std::move(cue_log));
  }
}
#endif

contextual_cueing::ContextualCueingDecision ContextualCueingService::CanShowCue(
    const GURL& url,
    CueIntrusiveness intrusiveness) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (kDisableCueBackoff.Get()) {
    return ContextualCueingDecision::kSuccess;
  }

  if (intrusiveness == CueIntrusiveness::kQuiet) {
    return ContextualCueingDecision::kSuccess;
  }

  if (dismiss_backoff_end_time_ &&
      (base::TimeTicks::Now() < *dismiss_backoff_end_time_)) {
    return ContextualCueingDecision::kNotEnoughTimeSinceLastDismissal;
  }
  if (click_backoff_end_time_ &&
      (base::TimeTicks::Now() < *click_backoff_end_time_)) {
    return ContextualCueingDecision::kNotEnoughTimeSinceLastClick;
  }

  if (remaining_quiet_loads_ > 0) {
    return ContextualCueingDecision::kNotEnoughPageLoadsSinceLastCue;
  }
  if (shown_backoff_end_time_ &&
      (base::TimeTicks::Now() < *shown_backoff_end_time_)) {
    return ContextualCueingDecision::kNotEnoughTimeSinceLastCue;
  }

  if (!recent_nudge_tracker_.CanShowNudge()) {
    return ContextualCueingDecision::kTooManyCuesShownToTheUser;
  }

  auto origin_iter = recent_visited_origins_.Peek(url::Origin::Create(url));
  if (origin_iter != recent_visited_origins_.end() &&
      !origin_iter->second.CanShowNudge()) {
    return ContextualCueingDecision::kTooManyCuesShownToTheUserForOrigin;
  }

  return ContextualCueingDecision::kSuccess;
}

std::pair<ContextualCueingService::AllowedIntrusivenessResult,
          contextual_cueing::ContextualCueingDecision>
ContextualCueingService::GetAllowedIntrusiveness(const GURL& url) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (auto decision = CanShowCue(url, CueIntrusiveness::kLoud);
      decision == ContextualCueingDecision::kSuccess) {
    return {AllowedIntrusivenessResult::kLoud,
            ContextualCueingDecision::kSuccess};
  } else if (auto quiet_decision = CanShowCue(url, CueIntrusiveness::kQuiet);
             quiet_decision == ContextualCueingDecision::kSuccess) {
    return {AllowedIntrusivenessResult::kQuiet, decision};
  } else {
    return {AllowedIntrusivenessResult::kBlocked, quiet_decision};
  }
}

const TargetStats& ContextualCueingService::GetStatsForTarget(
    UcbTargetKey key) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto it = target_stats_.find(key);
  if (it == target_stats_.end()) {
    return kEmptyStats;
  }
  return it->second;
}

int ContextualCueingService::GetTotalImpressions() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  int total = 0;
  for (const auto& [key, stats] : target_stats_) {
    total = base::ClampAdd(total, stats.impressions);
  }
  return total;
}

double ContextualCueingService::GetUcbScore(UcbTargetKey key) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return CalculateUCBScore(GetStatsForTarget(key), GetTotalImpressions(),
                           GetUcbHyperparameters());
}

std::optional<ContextualCueingService::UcbSelectionResult>
ContextualCueingService::SelectUcbWinner(
    base::span<const UcbTargetKey> candidates) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (candidates.empty()) {
    return std::nullopt;
  }

  const UCBHyperparameters params = GetUcbHyperparameters();
  const int total_impressions = GetTotalImpressions();

  size_t best_index = 0;
  double best_score = CalculateUCBScore(GetStatsForTarget(candidates[0]),
                                        total_impressions, params);
  for (size_t i = 1; i < candidates.size(); ++i) {
    const double score = CalculateUCBScore(GetStatsForTarget(candidates[i]),
                                           total_impressions, params);
    if (score > best_score) {
      best_score = score;
      best_index = i;
    }
  }

  if (!base::FeatureList::IsEnabled(kContextualCueingV2UcbControlArm)) {
    return UcbSelectionResult{.candidate_index = best_index,
                              .score = best_score};
  }

  const double baseline_threshold = kUcbControlArmBaselineThreshold.Get();
  if (best_score >= baseline_threshold) {
    return UcbSelectionResult{.candidate_index = best_index,
                              .score = best_score};
  }

  const double reexplore_probability = kUcbControlArmReexploreProbability.Get();
  if (reexplore_probability <= 0.0) {
    return std::nullopt;
  }
  if (reexplore_probability >= 1.0 ||
      rand_double_generator_.Run() < reexplore_probability) {
    return UcbSelectionResult{.candidate_index = best_index,
                              .score = best_score,
                              .is_reexploration = true};
  }
  return std::nullopt;
}

base::AutoReset<base::RepeatingCallback<double()>>
ContextualCueingService::SetRandDoubleGeneratorForTesting(
    base::RepeatingCallback<double()> generator) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(generator);
  return base::AutoReset<base::RepeatingCallback<double()>>(
      &rand_double_generator_, std::move(generator));
}

}  // namespace contextual_cueing
