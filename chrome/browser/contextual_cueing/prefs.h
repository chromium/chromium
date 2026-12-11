// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_CONTEXTUAL_CUEING_PREFS_H_
#define CHROME_BROWSER_CONTEXTUAL_CUEING_PREFS_H_

#include <string>

#include "chrome/browser/contextual_cueing/cue_target.h"

class PrefRegistrySimple;
class PrefService;

namespace contextual_cueing {

struct TargetStats;

enum class ChromeSuggestionsSettingsValue {
  kEnabled = 0,
  kDisabled = 1,
};

enum class ContextualCueSurveyCategory {
  kUnknown = 0,
  kEducation = 1,
  kShopping = 2,
  kIndigo = 3,
  kTravel = 4,
  kMaxValue = kTravel,
};

namespace prefs {

// Per-target UCB interaction counters, persisted across restarts.
// Pref names are derived at runtime via the helpers below, keyed by the
// stable GetName() string for each UcbTargetKey (not the enum integer value).
// Each UcbTargetKey gets three integer prefs: impressions, clicks, dismissals.
// E.g. for kGlicShopping (GetName = "GlicShopping"):
//   "contextual_cueing.ucb.glicshopping.impressions"  -- impression count
//   "contextual_cueing.ucb.glicshopping.clicks"       -- click count
//   "contextual_cueing.ucb.glicshopping.dismissals"   -- dismissal count

// Returns the pref name for the impression count for `key`.
std::string GetImpressionsPrefName(UcbTargetKey key);

// Returns the pref name for the click count for `key`.
std::string GetClicksPrefName(UcbTargetKey key);

// Returns the pref name for the dismissal count for `key`.
std::string GetDismissalsPrefName(UcbTargetKey key);

// Returns whether the HaTS dismiss survey has been shown for |category|.
bool HasDismissSurveyBeenShown(PrefService* pref_service,
                               ContextualCueSurveyCategory category);

// Marks that the HaTS dismiss survey has been shown for |category|.
void SetDismissSurveyShown(PrefService* pref_service,
                           ContextualCueSurveyCategory category);

// Registers all per-target UCB stat prefs, HaTS shown prefs, and deprecated
// UCB prefs retained for migration. Called by browser prefs registration and
// optionally by tests that need pref-backed persistence.
void RegisterProfilePrefs(PrefRegistrySimple* registry);

// Migrates legacy "contextual_cueing.ucb.glic.*" prefs to
// "contextual_cueing.ucb.glicshopping.*" and clears the legacy keys.
// `pref_service` may be null, in which case this is a no-op.
void MigrateObsoleteProfilePrefs(PrefService* pref_service);

// Retrieves per-target UCB stats from prefs.
TargetStats GetTargetStatsFromPrefs(PrefService* pref_service,
                                    UcbTargetKey key);

// Saves per-target UCB stats to prefs.
void SetTargetStatsInPrefs(PrefService* pref_service,
                           UcbTargetKey key,
                           const TargetStats& stats);

}  // namespace prefs
}  // namespace contextual_cueing

#endif  // CHROME_BROWSER_CONTEXTUAL_CUEING_PREFS_H_
