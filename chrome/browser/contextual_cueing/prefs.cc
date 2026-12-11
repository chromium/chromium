// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/contextual_cueing/prefs.h"

#include <algorithm>

#include "base/notreached.h"
#include "base/numerics/clamped_math.h"
#include "base/strings/strcat.h"
#include "base/strings/string_util.h"
#include "chrome/browser/contextual_cueing/cue_target.h"
#include "components/contextual_cueing/ucb_scorer.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/pref_service.h"

namespace contextual_cueing::prefs {

namespace {

// Legacy unified Glic UCB pref keys, replaced by per-vertical keys
// ("glicedu" / "glicshopping"). Deprecated 12/2026.
constexpr char kLegacyGlicImpressionsPref[] =
    "contextual_cueing.ucb.glic.impressions";
constexpr char kLegacyGlicClicksPref[] = "contextual_cueing.ucb.glic.clicks";
constexpr char kLegacyGlicDismissalsPref[] =
    "contextual_cueing.ucb.glic.dismissals";

// Returns a stable lowercase pref-name prefix for a given UCB target key.
// Format: "contextual_cueing.ucb.<target_name>."
// Uses GetName() so the key is stable regardless of enum integer values.
std::string PrefPrefix(UcbTargetKey key) {
  return base::StrCat(
      {"contextual_cueing.ucb.", base::ToLowerASCII(GetName(key)), "."});
}

std::string GetDismissSurveyShownPrefName(
    ContextualCueSurveyCategory category) {
  switch (category) {
    case ContextualCueSurveyCategory::kUnknown:
      NOTREACHED();
    case ContextualCueSurveyCategory::kEducation:
      return "contextual_cueing.hats.edu.dismiss_survey_shown";
    case ContextualCueSurveyCategory::kShopping:
      return "contextual_cueing.hats.shopping.dismiss_survey_shown";
    case ContextualCueSurveyCategory::kIndigo:
      return "contextual_cueing.hats.indigo.dismiss_survey_shown";
    case ContextualCueSurveyCategory::kTravel:
      return "contextual_cueing.hats.travel.dismiss_survey_shown";
  }
}

}  // namespace

std::string GetImpressionsPrefName(UcbTargetKey key) {
  return PrefPrefix(key) + "impressions";
}

std::string GetClicksPrefName(UcbTargetKey key) {
  return PrefPrefix(key) + "clicks";
}

std::string GetDismissalsPrefName(UcbTargetKey key) {
  return PrefPrefix(key) + "dismissals";
}

bool HasDismissSurveyBeenShown(PrefService* pref_service,
                               ContextualCueSurveyCategory category) {
  return pref_service &&
         pref_service->GetBoolean(GetDismissSurveyShownPrefName(category));
}

void SetDismissSurveyShown(PrefService* pref_service,
                           ContextualCueSurveyCategory category) {
  if (pref_service) {
    pref_service->SetBoolean(GetDismissSurveyShownPrefName(category), true);
  }
}

void RegisterProfilePrefs(PrefRegistrySimple* registry) {
  // Register prefs for all UcbTargetKeys. kTestSource is included to prevent
  // fatal DCHECKs when tests using a real Profile trigger a test cue.
  for (int i = 0; i <= static_cast<int>(UcbTargetKey::kMaxValue); ++i) {
    UcbTargetKey key = static_cast<UcbTargetKey>(i);
    registry->RegisterIntegerPref(GetImpressionsPrefName(key), 0);
    registry->RegisterIntegerPref(GetClicksPrefName(key), 0);
    registry->RegisterIntegerPref(GetDismissalsPrefName(key), 0);
  }

  for (int i = 0; i <= static_cast<int>(ContextualCueSurveyCategory::kMaxValue);
       ++i) {
    ContextualCueSurveyCategory category =
        static_cast<ContextualCueSurveyCategory>(i);
    if (category == ContextualCueSurveyCategory::kUnknown) {
      continue;
    }
    registry->RegisterBooleanPref(GetDismissSurveyShownPrefName(category),
                                  false);
  }

  // Deprecated prefs registered for migration. Deprecated 12/2026.
  registry->RegisterIntegerPref(kLegacyGlicImpressionsPref, 0);
  registry->RegisterIntegerPref(kLegacyGlicClicksPref, 0);
  registry->RegisterIntegerPref(kLegacyGlicDismissalsPref, 0);
}

void MigrateObsoleteProfilePrefs(PrefService* pref_service) {
  if (!pref_service) {
    return;
  }

  // Read via GetInteger() rather than GetUserPrefValue() so corrupted
  // non-integer JSON entries safely fall back to 0 instead of triggering
  // DUMP_WILL_BE_NOTREACHED(), and clear all legacy keys unconditionally.
  const int legacy_impressions =
      std::max(0, pref_service->GetInteger(kLegacyGlicImpressionsPref));
  const int legacy_clicks =
      std::max(0, pref_service->GetInteger(kLegacyGlicClicksPref));
  const int legacy_dismissals =
      std::max(0, pref_service->GetInteger(kLegacyGlicDismissalsPref));

  if (legacy_impressions > 0 || legacy_clicks > 0 || legacy_dismissals > 0) {
    TargetStats shopping_stats =
        GetTargetStatsFromPrefs(pref_service, UcbTargetKey::kGlicShopping);
    shopping_stats.impressions =
        base::ClampAdd(shopping_stats.impressions, legacy_impressions);
    shopping_stats.clicks =
        base::ClampAdd(shopping_stats.clicks, legacy_clicks);
    shopping_stats.dismissals =
        base::ClampAdd(shopping_stats.dismissals, legacy_dismissals);
    SetTargetStatsInPrefs(pref_service, UcbTargetKey::kGlicShopping,
                          shopping_stats);
  }

  pref_service->ClearPref(kLegacyGlicImpressionsPref);
  pref_service->ClearPref(kLegacyGlicClicksPref);
  pref_service->ClearPref(kLegacyGlicDismissalsPref);
}

TargetStats GetTargetStatsFromPrefs(PrefService* pref_service,
                                    UcbTargetKey key) {
  TargetStats stats;
  if (!pref_service) {
    return stats;
  }
  stats.impressions =
      std::max(0, pref_service->GetInteger(GetImpressionsPrefName(key)));
  stats.clicks = std::max(0, pref_service->GetInteger(GetClicksPrefName(key)));
  stats.dismissals =
      std::max(0, pref_service->GetInteger(GetDismissalsPrefName(key)));
  return stats;
}

void SetTargetStatsInPrefs(PrefService* pref_service,
                           UcbTargetKey key,
                           const TargetStats& stats) {
  if (!pref_service) {
    return;
  }
  pref_service->SetInteger(GetImpressionsPrefName(key), stats.impressions);
  pref_service->SetInteger(GetClicksPrefName(key), stats.clicks);
  pref_service->SetInteger(GetDismissalsPrefName(key), stats.dismissals);
}

}  // namespace contextual_cueing::prefs
