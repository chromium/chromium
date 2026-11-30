// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/signin/core/browser/account_preview_data_service.h"

#include <algorithm>
#include <optional>
#include <vector>

#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/pref_service.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/base/signin_pref_names.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/identity_utils.h"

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
void AccountPreviewDataService::RegisterProfilePrefs(
    PrefRegistrySimple* registry) {
  registry->RegisterListPref(prefs::kAccountPreviewDataLastFetchAccounts);
  registry->RegisterTimePref(prefs::kAccountPreviewDataLastUpdatePref,
                             base::Time());
  registry->RegisterDictionaryPref(prefs::kAccountPreviewPreference);
  registry->RegisterDictionaryPref(prefs::kAccountPreviewSwitchingPreference);
  registry->RegisterIntegerPref(prefs::kAccountPreviewNonPeriodicFetchCountPref,
                                0);
  registry->RegisterTimePref(prefs::kAccountPreviewDataLast429TimePref,
                             base::Time());
  registry->RegisterTimePref(
      prefs::kAccountPreviewSelectionHeuristicScoresLastRecordedPref,
      base::Time());
  registry->RegisterTimePref(
      prefs::kAccountPreviewSwitchingHeuristicLastRecordedPref, base::Time());
#if BUILDFLAG(IS_ANDROID)
  registry->RegisterDictionaryPref(prefs::kAccountPreviewExternalAppAccount);
#endif
}

std::vector<AccountInfo> GetOrderedAccountsForDisplay(
    const IdentityManager& identity_manager,
    const AccountPreviewDataService* account_preview_data_service,
    const PrefService* local_state) {
  std::vector<AccountInfo> accounts =
      GetOrderedAccountsForDisplay(&identity_manager, local_state);
  if (!account_preview_data_service ||
      identity_manager.HasPrimaryAccount(ConsentLevel::kSignin)) {
    return accounts;
  }

  std::optional<AccountPreviewDataService::AccountPreviewPreference>
      preferred_preference =
          account_preview_data_service->GetPreferredAccountForSignin();
  if (!preferred_preference.has_value()) {
    return accounts;
  }

  auto it = std::ranges::find(accounts, preferred_preference->gaia_id,
                              &AccountInfo::GetGaiaId);
  if (it != accounts.end()) {
    // Rotate the subrange [begin, it + 1) so the preferred account at `it`
    // moves to the front while preserving the relative order of all other
    // accounts.
    std::rotate(accounts.begin(), it, it + 1);
  }

  return accounts;
}

}  // namespace signin
