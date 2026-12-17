// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_INTELLIGENCE_CONTEXTUAL_CUEING_FEATURES_H_
#define IOS_CHROME_BROWSER_INTELLIGENCE_CONTEXTUAL_CUEING_FEATURES_H_

#include <cstddef>

#import "base/feature_list.h"
#import "base/metrics/field_trial_params.h"
#import "base/time/time.h"

namespace contextual_cueing {

// Feature flag controlling Gemini contextual suggestions cues framework.
BASE_DECLARE_FEATURE(kGeminiContextualSuggestionsCues);

// Returns true if Gemini contextual suggestions cues framework is enabled.
bool IsGeminiContextualSuggestionsCuesEnabled();

// Feature parameter that forces on-device page classification and server model
// execution, and bypasses all contextual cueing frequency caps, backoff
// cooldowns, and Feature Engagement Tracker limits.
extern const char kGeminiContextualSuggestionsCuesIgnoreThresholdsParam[];

// Returns true if contextual cueing thresholds/caps should be ignored and
// on-device classification forced.
bool IsIgnoreContextualCueingThresholdsEnabled();

// Feature flag controlling the UI presentation mode for Gemini contextual
// suggestions cues.
BASE_DECLARE_FEATURE(kGeminiContextualSuggestionsCuesUiMode);

// UI presentation modes for Gemini contextual suggestions cues.
enum class ContextualCueUiMode {
  // Starts with Infobar Message UI and transitions to Omnibox Chip UI after
  // dismissal or consecutive ignores, managed by
  // `ContextualCueingCapTrackerService`.
  kInfobarThenChip = 0,
  // Forces contextual cues to always use Infobar Message UI.
  kInfobarOnly = 1,
  // Forces contextual cues to always use Omnibox Chip UI.
  kOmniboxChipOnly = 2,
};

// Feature parameter for selecting the UI presentation mode in
// `kGeminiContextualSuggestionsCuesUiMode`.
extern const char kGeminiContextualSuggestionsCuesUiModeParam[];

// Returns the configured UI presentation mode for contextual cues.
ContextualCueUiMode GetContextualCueUiMode();

// Feature parameter for enabling on-device category classifier in Gemini
// contextual suggestions cues.
extern const char kGeminiContextualSuggestionsCuesOnDeviceClassifierParam[];

// Returns true if on-device category classifier is enabled for Gemini
// contextual suggestions cues.
bool IsGeminiContextualSuggestionsCuesOnDeviceClassifierEnabled();

// Feature parameter for allowing GPU / Neural Engine execution in Gemini
// contextual suggestions cues.
extern const char kGeminiContextualSuggestionsCuesAllowGpuExecutionParam[];

// Returns true if GPU / Neural Engine execution is allowed for Gemini
// contextual suggestions cues.
bool IsGeminiContextualSuggestionsCuesAllowGpuExecutionEnabled();

// Feature parameter for using Title and URL only (matching Desktop) for
// category classification.
extern const char kGeminiContextualSuggestionsCuesTitleAndUrlOnlyParam[];

// Returns true if category classification should only use Title and URL
// instead of extracting APC and generating passages.
bool IsGeminiContextualSuggestionsCuesTitleAndUrlOnlyEnabled();

// Feature parameter for enabling server model execution in Gemini contextual
// suggestions cues.
extern const char kGeminiContextualSuggestionsCuesServerModelExecutionParam[];

// Returns true if server model execution is enabled for Gemini contextual
// suggestions cues.
bool IsGeminiContextualSuggestionsCuesServerModelExecutionEnabled();

// Category score thresholds (0.0 to 1.0) for on-device page classification.
// Values > 1.0 (e.g. default 2.0 for Education and Travel) disable that
// category unless overridden via Finch.
BASE_DECLARE_FEATURE_PARAM(double, kEducationClassifierThreshold);
BASE_DECLARE_FEATURE_PARAM(double, kShoppingClassifierThreshold);
BASE_DECLARE_FEATURE_PARAM(double, kTravelClassifierThreshold);

// Whether search engine results pages and root homepages are filtered out from
// contextual cue eligibility.
BASE_DECLARE_FEATURE_PARAM(bool, kFilterSearchAndHomepages);

// Global cap: maximum cues shown across all origins within
// `kGlobalCapDuration`.
BASE_DECLARE_FEATURE_PARAM(size_t, kGlobalCapCount);
BASE_DECLARE_FEATURE_PARAM(base::TimeDelta, kGlobalCapDuration);

// Per-origin cap: maximum cues shown per origin within `kOriginCapDuration`.
BASE_DECLARE_FEATURE_PARAM(size_t, kOriginCapCount);
BASE_DECLARE_FEATURE_PARAM(base::TimeDelta, kOriginCapDuration);

// Limit on how many recently visited origins are tracked in the LRU cache for
// per-origin frequency capping.
BASE_DECLARE_FEATURE_PARAM(size_t, kVisitedOriginsLimit);

// Minimum committed page navigations required between showing cues.
BASE_DECLARE_FEATURE_PARAM(size_t, kMinPageCountBetweenNudges);

// Base backoff cooldown, exponential multiplier, and maximum duration applied
// when a cue is shown or ignored without user interaction. Non-positive or
// infinite `kMinTimeBetweenNudges` or `kMaxIgnoreBackoffTime` disables ignore
// backoff.
BASE_DECLARE_FEATURE_PARAM(base::TimeDelta, kMinTimeBetweenNudges);
BASE_DECLARE_FEATURE_PARAM(double, kIgnoreBackoffMultiplierBase);
BASE_DECLARE_FEATURE_PARAM(base::TimeDelta, kMaxIgnoreBackoffTime);

// Base backoff cooldown, exponential multiplier, and maximum duration applied
// after a user explicitly dismisses a cue. Non-positive
// `kBaseDismissBackoffTime` or `kMaxDismissBackoffTime` disables dismiss
// backoff (matching desktop); infinite values also disable it to avoid
// permanent persisted lockouts.
BASE_DECLARE_FEATURE_PARAM(base::TimeDelta, kBaseDismissBackoffTime);
BASE_DECLARE_FEATURE_PARAM(double, kDismissBackoffMultiplierBase);
BASE_DECLARE_FEATURE_PARAM(base::TimeDelta, kMaxDismissBackoffTime);

// Backoff cooldown applied after a user accepts (clicks) a cue. Non-positive or
// infinite values disable click backoff.
BASE_DECLARE_FEATURE_PARAM(base::TimeDelta, kClickBackoffTime);

// Whether all frequency capping and cooldown backoff logic is disabled.
BASE_DECLARE_FEATURE_PARAM(bool, kDisableFrequencyCappingAndBackoff);

// Maximum number of eligible background tabs to include in contextual cue model
// execution requests.
BASE_DECLARE_FEATURE_PARAM(size_t, kMaxBackgroundTabs);

// Maximum number of eligible historical tabs to include in contextual cue model
// execution requests, and the time window to query from history.
BASE_DECLARE_FEATURE_PARAM(size_t, kMaxHistoricalTabs);
BASE_DECLARE_FEATURE_PARAM(base::TimeDelta, kHistoricalTabsTimeWindow);

// Maximum consecutive Message UI impressions ignored without interaction for a
// vertical before permanently switching to Omnibox Chip UI for that vertical.
BASE_DECLARE_FEATURE_PARAM(size_t, kMaxConsecutiveMessageIgnores);

// When true, forces contextual cues to always use Message UI and never switch
// to Omnibox Chip UI.
BASE_DECLARE_FEATURE_PARAM(bool, kForceMessageUiOnly);

// When true, forces contextual cues to always use Omnibox Chip UI and skip
// Message UI.
BASE_DECLARE_FEATURE_PARAM(bool, kForceOmniboxChipUiOnly);

// Whether to use Private AI (`ModelExecutionServiceType::kPrivateAi`) when
// executing contextual cue model requests.
BASE_DECLARE_FEATURE_PARAM(bool, kUsePrivateAi);

// Audience tiers controlling who receives contextual cues. A user is eligible
// when any tier they belong to is enabled. Signed-in users must additionally be
// eligible for Gemini; signed-out users are only reachable through
// `kShowCuesToAllUsers`.
//
// Whether cues are shown to signed-in users who accepted the Gemini consent.
BASE_DECLARE_FEATURE_PARAM(bool, kShowCuesToConsentedUsers);
// Whether cues are shown to every signed-in user eligible for Gemini,
// regardless of consent.
BASE_DECLARE_FEATURE_PARAM(bool, kShowCuesToSignedInUsers);
// Whether cues are shown to every user, including signed-out users.
BASE_DECLARE_FEATURE_PARAM(bool, kShowCuesToAllUsers);

// Whether contextual cue events are logged to the Private Insights service.
// Mirrors desktop `kEnablePrivateInsightsLogging` on `kContextualCueingV2`.
// Logging also needs a `PrivateInsightsService` for the profile, which only
// exists when `kIOSPrivateInsightsService` is enabled.
BASE_DECLARE_FEATURE_PARAM(bool, kEnablePrivateInsightsLogging);

// Returns true if `IsGeminiContextualSuggestionsCuesEnabled()` and
// `kEnablePrivateInsightsLogging` is set. Callers must still handle a null
// `PrivateInsightsService`.
bool IsPrivateInsightsLoggingEnabled();

}  // namespace contextual_cueing

#endif  // IOS_CHROME_BROWSER_INTELLIGENCE_CONTEXTUAL_CUEING_FEATURES_H_
