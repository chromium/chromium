// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/signin/public/browser/account_preview/account_preview_service.h"

#include <string>

#include "components/prefs/pref_registry_simple.h"
#include "components/signin/public/base/signin_buildflags.h"
#include "components/signin/public/base/signin_pref_names.h"

namespace signin {

std::optional<SyncDataQuartile> SyncDataQuartileFromValue(int value) {
  if (value < 0 || value > static_cast<int>(SyncDataQuartile::kMaxValue)) {
    return std::nullopt;
  }
  return static_cast<SyncDataQuartile>(value);
}

int SyncDataQuartileToValue(SyncDataQuartile quartile) {
  return static_cast<int>(quartile);
}

// static
void AccountPreviewService::RegisterProfilePrefs(PrefRegistrySimple* registry) {
  registry->RegisterListPref(prefs::kAccountPreviewDataLastFetchAccounts);
  registry->RegisterTimePref(prefs::kAccountPreviewDataLastUpdatePref,
                             base::Time());
  // Privacy review for storing `AccountPreviewPreference` / `GaiaId` in profile
  // prefs: crbug.com/519171084, crbug.com/597528599 (cleared on sign-out,
  // account removal, and periodic refresh).
  registry->RegisterDictionaryPref(prefs::kAccountPreviewPreference);
  registry->RegisterDictionaryPref(prefs::kAccountPreviewSwitchingPreference);
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  registry->RegisterStringPref(prefs::kAccountPreviewBestCrossDeviceAccount,
                               std::string());
#endif
  registry->RegisterIntegerPref(prefs::kAccountPreviewNonPeriodicFetchCountPref,
                                0);
  registry->RegisterTimePref(prefs::kAccountPreviewDataLast429TimePref,
                             base::Time());
  registry->RegisterTimePref(
      prefs::kAccountPreviewSelectionHeuristicScoresLastRecordedPref,
      base::Time());
  registry->RegisterTimePref(
      prefs::kAccountPreviewSwitchingHeuristicLastRecordedPref, base::Time());
  registry->RegisterTimePref(prefs::kAccountPreviewDailyStateLastRecordedPref,
                             base::Time());
#if BUILDFLAG(IS_ANDROID)
  registry->RegisterDictionaryPref(prefs::kAccountPreviewExternalAppAccount);
#endif
}

}  // namespace signin
