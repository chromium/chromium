// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_CONTEXTUAL_CUEING_FEATURES_H_
#define CHROME_BROWSER_CONTEXTUAL_CUEING_FEATURES_H_

#include "base/feature_list.h"
#include "base/metrics/field_trial_params.h"
#include "base/time/time.h"

namespace contextual_cueing {

// Callers should check `IsContextualCueingV2Enabled()` instead of
// `base::FeatureList::IsEnabled(kContextualCueingV2)`.
BASE_DECLARE_FEATURE(kContextualCueingV2);
BASE_DECLARE_FEATURE(kContextualCueingV2EnforceAgeRestriction);

// Returns whether contextual cueing V2 is enabled.
bool IsContextualCueingV2Enabled();

// When enabled, a target returning true for OverridesUcbScoring() will bypass
// the standard UCB scoring and automatically win the cue evaluation.
BASE_DECLARE_FEATURE(kContextualCueingV2AllowOverridingUcbScoring);

extern const base::FeatureParam<double> kEduClassifierThreshold;
extern const base::FeatureParam<double> kShoppingClassifierThreshold;
extern const base::FeatureParam<double> kTravelClassifierThreshold;

// If true, discard shopping PDFs from being eligible for cues.
extern const base::FeatureParam<bool> kDiscardShoppingPdfs;
extern const base::FeatureParam<int> kMaxNumBackgroundTabs;
extern const base::FeatureParam<int> kMaxNumHistoricalTabs;
extern const base::FeatureParam<base::TimeDelta> kHistoricalTabsTimeWindow;

// If true, disable the cue backoff logic.
extern const base::FeatureParam<bool> kDisableCueBackoff;

// The minimum number of page loads that must occur between nudges.
extern const base::FeatureParam<int> kMinPageCountBetweenNudges;
// The minimum amount of time that must pass between nudges.
extern const base::FeatureParam<base::TimeDelta> kMinTimeBetweenNudges;

// A hard cap limiting the number of cues shown to a user over a certain
// duration. The cue can only be shown `kCueCapCount` times for every
// duration of `kCueCapTime`, regardless of whether the cue was dismissed,
// ignored, or clicked on.
extern const base::FeatureParam<base::TimeDelta> kCueCapTime;
extern const base::FeatureParam<int> kCueCapCount;

// The same hard cap limits per origin. ie., x cues per y hours per origin.
extern const base::FeatureParam<base::TimeDelta> kCueCapTimePerOrigin;
extern const base::FeatureParam<int> kCueCapCountPerOrigin;

// Limit on how many recently visited origins should be kept track of. This is
// used to implement nudge constraints per-origin per 24 hour period.
extern const base::FeatureParam<int> kVisitedOriginsLimit;

// The amount of time to wait when a nudge is dismissed following the
// exponential back off rule. The amount of time to back off each time is
// computed as: min(`kMaxDismissBackoffTime`,
//                  `kDismissBackoffTime` *
//                      (`kDismissBackoffMultiplierBase` ^ dismissCount)).
extern const base::FeatureParam<base::TimeDelta> kDismissBackoffTime;
extern const base::FeatureParam<double> kDismissBackoffMultiplierBase;
extern const base::FeatureParam<base::TimeDelta> kMaxDismissBackoffTime;

// The amount of time to wait when a nudge is clicked on.
extern const base::FeatureParam<base::TimeDelta> kClickBackoffTime;

// If true, uses private AI to generate cues.
extern const base::FeatureParam<bool> kUsePrivateAi;

// Timeout for waiting for PageContentAnnotations to arrive.
extern const base::FeatureParam<base::TimeDelta> kAnnotationTimeout;

// UCB scorer hyperparameters for the V2 multi-source path.
// See UCBHyperparameters in ucb_scorer.h for field semantics.
extern const base::FeatureParam<double> kUcbExplorationWeight;
extern const base::FeatureParam<double> kUcbAlpha;
extern const base::FeatureParam<double> kUcbBeta;
extern const base::FeatureParam<double> kUcbGamma;
extern const base::FeatureParam<int> kUcbMaxExploreImpressions;

// When enabled, UCB winner selection enforces a baseline score threshold
// (control/dummy arm) so candidates with poor UCB scores are suppressed instead
// of always winning when eligible alone, with probabilistic re-exploration so
// suppressed arms are not permanently banned.
BASE_DECLARE_FEATURE(kContextualCueingV2UcbControlArm);
// Minimum UCB score required for the highest-scoring eligible candidate to win
// without re-exploration. Note: cold-start score at 0 total impressions is
// beta / gamma (0.5 by default), so thresholds above that suppress brand-new
// users on their first eligible page load.
extern const base::FeatureParam<double> kUcbControlArmBaselineThreshold;
// Probability in [0.0, 1.0] of showing the highest-scoring suppressed candidate
// when all eligible candidates fall below `kUcbControlArmBaselineThreshold`.
extern const base::FeatureParam<double> kUcbControlArmReexploreProbability;

// The help center article link.
extern const base::FeatureParam<std::string> kHelpCenterArticleLink;

// Visibility mode for the tab list.
enum class TabListVisibility {
  kNever = 0,
  kAlways = 1,
  kOnlyIfMultiple = 2,
};
extern const base::FeatureParam<TabListVisibility> kTabListVisibility;

// If true, show the cue even if the tab is shown in split view.
extern const base::FeatureParam<bool> kShouldShowCueInSplitView;

// If true, logs telemetry events to the Private Insights Service.
extern const base::FeatureParam<bool> kEnablePrivateInsightsLogging;

// The timeout before an anchored message cue downgrades to a suggestion chip.
extern const base::FeatureParam<base::TimeDelta> kAnchoredMessageTimeout;

// Caps for active-tab WebMCP script tools attached to ContextualCueingRequest.
extern const base::FeatureParam<int> kMaxNumScriptTools;
extern const base::FeatureParam<int> kMaxScriptToolNameLength;
extern const base::FeatureParam<int> kMaxScriptToolDescriptionLength;

// Happiness Tracking Survey (HaTS) feature for contextual cueing dismissals.
BASE_DECLARE_FEATURE(kHappinessTrackingSurveysForContextualCueingDismissed);

}  // namespace contextual_cueing

#endif  // CHROME_BROWSER_CONTEXTUAL_CUEING_FEATURES_H_
