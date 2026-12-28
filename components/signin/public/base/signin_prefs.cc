// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/signin/public/base/signin_prefs.h"

#include <string>
#include <utility>

#include "base/check.h"
#include "base/check_op.h"
#include "base/types/pass_key.h"
#include "base/values.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/pref_service.h"
#include "components/signin/public/base/gaia_id_hash.h"
#include "components/signin/public/base/signin_pref_names.h"
#include "components/signin/public/base/signin_prefs_accessor.h"
#include "components/signin/public/base/signin_prefs_keys.h"
#include "google_apis/gaia/gaia_id.h"

namespace {

// The next unassigned ID for account metrics.
constexpr char kAccountMetricsNextUnassignedId[] =
    "signin.account_metrics_next_unassigned_id";

base::span<const std::string_view> GetCrossDevicePromoSurfaceParents(
    SigninPrefs::CrossDevicePromoSurface surface) {
  switch (surface) {
    case SigninPrefs::CrossDevicePromoSurface::kHistory:
      return signin::internal::kCrossDeviceHistoryPromoParents;
    case SigninPrefs::CrossDevicePromoSurface::kBookmarkSave:
      return signin::internal::kCrossDeviceBookmarkSavePromoParents;
    case SigninPrefs::CrossDevicePromoSurface::kPasswordSave:
      return signin::internal::kCrossDevicePasswordSavePromoParents;
    case SigninPrefs::CrossDevicePromoSurface::kAddressSave:
      return signin::internal::kCrossDeviceAddressSavePromoParents;
    case SigninPrefs::CrossDevicePromoSurface::kPaymentSave:
      return signin::internal::kCrossDevicePaymentSavePromoParents;
  }
}

}  // namespace

SigninPrefs::SigninPrefs(PrefService& pref_service)
    : pref_service_(pref_service),
      accessor_(pref_service, base::PassKey<SigninPrefs>()) {}

SigninPrefs::~SigninPrefs() = default;

void SigninPrefs::RegisterProfilePrefs(PrefRegistrySimple* registry) {
  SigninPrefsAccessor::RegisterProfilePrefs(registry,
                                            base::PassKey<SigninPrefs>());
  registry->RegisterIntegerPref(prefs::kHistorySyncSuccessiveDeclineCount, 0);
  registry->RegisterInt64Pref(prefs::kHistorySyncLastDeclinedTimestamp, 0);
  registry->RegisterIntegerPref(kAccountMetricsNextUnassignedId, 0);
}

void SigninPrefs::MigrateObsoleteSigninPrefs() {
  accessor_.MigrateObsoleteAccountPrefs();
  accessor_.MigrateObsoleteMultipleAccountsPrefs();
}

bool SigninPrefs::HasAccountPrefs(const GaiaId& gaia_id) const {
  return accessor_.HasAccountPrefs(gaia_id);
}

size_t SigninPrefs::RemoveAllAccountPrefsExcept(
    const base::flat_set<GaiaId>& gaia_ids_to_keep) {
  return accessor_.RemoveAllAccountPrefsExcept(gaia_ids_to_keep);
}

// static
void SigninPrefs::ObserveSigninPrefsChanges(PrefChangeRegistrar& registrar,
                                            base::RepeatingClosure callback) {
  SigninPrefsAccessor::ObserveChanges(registrar, std::move(callback),
                                      base::PassKey<SigninPrefs>());
}

void SigninPrefs::SetChromeSigninInterceptionUserChoice(
    const GaiaId& gaia_id,
    ChromeSigninUserChoice user_choice) {
  // TODO(crbug.com/570362906): Audit callers (such as `PeopleHandler` and
  // `ProcessDiceHeaderDelegateImpl`) so they never pass an empty `GaiaId`, and
  // then enforce `CHECK(!gaia_id.empty())` uniformly via `SigninPrefsAccessor`.
  if (gaia_id.empty() ||
      GetChromeSigninInterceptionUserChoice(gaia_id) == user_choice) {
    return;
  }
  accessor_.SetIntPref(gaia_id,
                       signin::internal::kChromeSigninInterceptionUserChoice,
                       static_cast<int>(user_choice));
}

ChromeSigninUserChoice SigninPrefs::GetChromeSigninInterceptionUserChoice(
    const GaiaId& gaia_id) const {
  // TODO(crbug.com/570362906): Disallow empty `gaia_id` once callers are fixed;
  // see `SetChromeSigninInterceptionUserChoice`.
  if (gaia_id.empty()) {
    return ChromeSigninUserChoice::kNoChoice;
  }
  // No value default to 0 -> `ChromeSigninUserChoice::kNoChoice`.
  return static_cast<ChromeSigninUserChoice>(accessor_.GetIntPref(
      gaia_id, signin::internal::kChromeSigninInterceptionUserChoice));
}

void SigninPrefs::SetAccountMetricsId(const GaiaId& gaia_id, int id) {
  accessor_.SetIntPref(gaia_id, signin::internal::kAccountMetricsId, id);
}

std::optional<int> SigninPrefs::GetAccountMetricsId(
    const GaiaId& gaia_id) const {
  return accessor_.MaybeGetIntPref(gaia_id,
                                    signin::internal::kAccountMetricsId);
}

void SigninPrefs::SetAccountMetricsIdCapped(const GaiaId& gaia_id) {
  accessor_.SetBooleanPref(gaia_id,
                            signin::internal::kAccountMetricsIdIsCapped, true);
}

bool SigninPrefs::IsAccountMetricsIdCapped(const GaiaId& gaia_id) const {
  return accessor_.GetBooleanPref(gaia_id,
                                   signin::internal::kAccountMetricsIdIsCapped);
}

int SigninPrefs::GetNextAccountMetricsUnassignedId() const {
  return pref_service_->GetInteger(kAccountMetricsNextUnassignedId);
}

void SigninPrefs::SetNextAccountMetricsUnassignedId(int id) {
  pref_service_->SetInteger(kAccountMetricsNextUnassignedId, id);
}

void SigninPrefs::SetChromeLastSigninTime(const GaiaId& gaia_id,
                                          base::Time last_signin_time) {
  accessor_.SetTimePref(gaia_id, signin::internal::kChromeLastSigninTime,
                        last_signin_time);
}

void SigninPrefs::ClearAllChromeLastSigninTime() {
  accessor_.ClearPrefForAllAccounts(signin::internal::kChromeLastSigninTime);
}

std::optional<base::Time> SigninPrefs::GetChromeLastSigninTime(
    const GaiaId& gaia_id) const {
  return accessor_.GetTimePref(gaia_id,
                               signin::internal::kChromeLastSigninTime);
}

void SigninPrefs::SetChromeLastSignoutTime(const GaiaId& gaia_id,
                                           base::Time last_signout_time) {
  accessor_.SetTimePref(gaia_id, signin::internal::kChromeLastSignoutTime,
                         last_signout_time);
}

std::optional<base::Time> SigninPrefs::GetChromeLastSignoutTime(
    const GaiaId& gaia_id) const {
  return accessor_.GetTimePref(gaia_id,
                                signin::internal::kChromeLastSignoutTime);
}

void SigninPrefs::SetChromeSigninInterceptionLastBubbleDeclineTime(
    const GaiaId& gaia_id,
    base::Time last_decline_time) {
  accessor_.SetTimePref(
      gaia_id, signin::internal::kChromeSigninInterceptionLastBubbleDeclineTime,
      last_decline_time);
}

void SigninPrefs::ClearChromeSigninInterceptionLastBubbleDeclineTime(
    const GaiaId& gaia_id) {
  accessor_.ClearPref(
      gaia_id,
      signin::internal::kChromeSigninInterceptionLastBubbleDeclineTime);
}

std::optional<base::Time>
SigninPrefs::GetChromeSigninInterceptionLastBubbleDeclineTime(
    const GaiaId& gaia_id) const {
  return accessor_.GetTimePref(
      gaia_id,
      signin::internal::kChromeSigninInterceptionLastBubbleDeclineTime);
}

int SigninPrefs::IncrementChromeSigninBubbleRepromptCount(
    const GaiaId& gaia_id) {
  return accessor_.IncrementIntPref(
      gaia_id, signin::internal::kChromeSigninInterceptionRepromptCount);
}

int SigninPrefs::GetChromeSigninBubbleRepromptCount(
    const GaiaId& gaia_id) const {
  return accessor_.GetIntPref(
      gaia_id, signin::internal::kChromeSigninInterceptionRepromptCount);
}

void SigninPrefs::ClearChromeSigninBubbleRepromptCount(const GaiaId& gaia_id) {
  accessor_.ClearPref(
      gaia_id, signin::internal::kChromeSigninInterceptionRepromptCount);
}

int SigninPrefs::IncrementChromeSigninInterceptionDismissCount(
    const GaiaId& gaia_id) {
  return accessor_.IncrementIntPref(
      gaia_id, signin::internal::kChromeSigninInterceptionDismissCount);
}

int SigninPrefs::GetChromeSigninInterceptionDismissCount(
    const GaiaId& gaia_id) const {
  return accessor_.GetIntPref(
      gaia_id, signin::internal::kChromeSigninInterceptionDismissCount);
}

void SigninPrefs::IncrementPasswordSigninPromoImpressionCount(
    const GaiaId& gaia_id) {
  accessor_.IncrementIntPref(gaia_id,
                             signin::internal::kPasswordSignInPromoShownCount);
}

int SigninPrefs::GetPasswordSigninPromoImpressionCount(
    const GaiaId& gaia_id) const {
  return accessor_.GetIntPref(gaia_id,
                              signin::internal::kPasswordSignInPromoShownCount);
}

void SigninPrefs::IncrementAddressSigninPromoImpressionCount(
    const GaiaId& gaia_id) {
  accessor_.IncrementIntPref(gaia_id,
                             signin::internal::kAddressSignInPromoShownCount);
}

int SigninPrefs::GetAddressSigninPromoImpressionCount(
    const GaiaId& gaia_id) const {
  return accessor_.GetIntPref(gaia_id,
                              signin::internal::kAddressSignInPromoShownCount);
}

void SigninPrefs::IncrementBookmarkSigninPromoImpressionCount(
    const GaiaId& gaia_id) {
  accessor_.IncrementIntPref(gaia_id,
                             signin::internal::kBookmarkSignInPromoShownCount);
}

int SigninPrefs::GetBookmarkSigninPromoImpressionCount(
    const GaiaId& gaia_id) const {
  return accessor_.GetIntPref(gaia_id,
                              signin::internal::kBookmarkSignInPromoShownCount);
}

void SigninPrefs::IncrementBookmarkManagerSigninPromoImpressionCount(
    const GaiaId& gaia_id) {
  accessor_.IncrementIntPref(
      gaia_id, signin::internal::kBookmarkManagerSignInPromoShownCount);
}

int SigninPrefs::GetBookmarkManagerSigninPromoImpressionCount(
    const GaiaId& gaia_id) const {
  return accessor_.GetIntPref(
      gaia_id, signin::internal::kBookmarkManagerSignInPromoShownCount);
}

void SigninPrefs::IncrementBookmarkManagerSigninPromoDismissCount(
    const GaiaId& gaia_id) {
  accessor_.IncrementIntPref(
      gaia_id, signin::internal::kBookmarkManagerSignInPromoDismissCount);
}

int SigninPrefs::GetBookmarkManagerSigninPromoDismissCount(
    const GaiaId& gaia_id) const {
  return accessor_.GetIntPref(
      gaia_id, signin::internal::kBookmarkManagerSignInPromoDismissCount);
}

void SigninPrefs::IncrementSearchAIModeSigninPromoImpressionCount(
    const GaiaId& gaia_id) {
  accessor_.IncrementIntPref(
      gaia_id, signin::internal::kSearchAIModeSignInPromoShownCount);
}

int SigninPrefs::GetSearchAIModeSigninPromoImpressionCount(
    const GaiaId& gaia_id) const {
  return accessor_.GetIntPref(
      gaia_id, signin::internal::kSearchAIModeSignInPromoShownCount);
}

void SigninPrefs::IncrementAutofillSigninPromoDismissCount(
    const GaiaId& gaia_id) {
  accessor_.IncrementIntPref(
      gaia_id, signin::internal::kAutofillSignInPromoDismissCount);
}

int SigninPrefs::GetAutofillSigninPromoDismissCount(
    const GaiaId& gaia_id) const {
  return accessor_.GetIntPref(
      gaia_id, signin::internal::kAutofillSignInPromoDismissCount);
}

void SigninPrefs::IncrementSearchAIModeSigninPromoDismissCount(
    const GaiaId& gaia_id) {
  accessor_.IncrementIntPref(
      gaia_id, signin::internal::kSearchAIModeSignInPromoDismissCount);
}

int SigninPrefs::GetSearchAIModeSigninPromoDismissCount(
    const GaiaId& gaia_id) const {
  return accessor_.GetIntPref(
      gaia_id, signin::internal::kSearchAIModeSignInPromoDismissCount);
}

void SigninPrefs::SetExtensionsExplicitBrowserSignin(const GaiaId& gaia_id,
                                                     bool enabled) {
  accessor_.SetBooleanPref(
      gaia_id, signin::internal::kExtensionsExplicitBrowserSigninEnabled,
      enabled);
}

bool SigninPrefs::GetExtensionsExplicitBrowserSignin(
    const GaiaId& gaia_id) const {
  return accessor_.GetBooleanPref(
      gaia_id, signin::internal::kExtensionsExplicitBrowserSigninEnabled);
}

void SigninPrefs::SetBookmarksExplicitBrowserSignin(const GaiaId& gaia_id,
                                                    bool enabled) {
  accessor_.SetBooleanPref(
      gaia_id, signin::internal::kBookmarksExplicitBrowserSigninEnabled,
      enabled);
}

bool SigninPrefs::GetBookmarksExplicitBrowserSignin(
    const GaiaId& gaia_id) const {
  return accessor_.GetBooleanPref(
      gaia_id, signin::internal::kBookmarksExplicitBrowserSigninEnabled);
}

#if BUILDFLAG(IS_ANDROID)
void SigninPrefs::SetDeviceSignalsPermanentConsentReceived(
    const GaiaId& gaia_id,
    bool received) {
  accessor_.SetBooleanPref(
      gaia_id, signin::internal::kDeviceSignalsPermanentConsentReceived,
      received);
}

bool SigninPrefs::GetDeviceSignalsPermanentConsentReceived(
    const GaiaId& gaia_id) const {
  return accessor_.GetBooleanPref(
      gaia_id, signin::internal::kDeviceSignalsPermanentConsentReceived);
}
#endif  // BUILDFLAG(IS_ANDROID)

void SigninPrefs::SetPolicyDisclaimerLastRegistrationFailureTime(
    const GaiaId& gaia_id,
    base::Time last_registration_failure_time) {
  accessor_.SetTimePref(
      gaia_id, signin::internal::kPolicyDisclaimerLastRegistrationFailureTime,
      last_registration_failure_time);
}

void SigninPrefs::ClearPolicyDisclaimerLastRegistrationFailureTime(
    const GaiaId& gaia_id) {
  accessor_.ClearPref(
      gaia_id, signin::internal::kPolicyDisclaimerLastRegistrationFailureTime);
}

void SigninPrefs::SetSearchAIModeSigninPromoLastImpressionTime(
    const GaiaId& gaia_id,
    base::Time last_impression_time) {
  accessor_.SetTimePref(
      gaia_id, signin::internal::kSearchAIModeSignInPromoLastImpressionTime,
      last_impression_time);
}

std::optional<base::Time>
SigninPrefs::GetSearchAIModeSigninPromoLastImpressionTime(
    const GaiaId& gaia_id) const {
  return accessor_.GetTimePref(
      gaia_id, signin::internal::kSearchAIModeSignInPromoLastImpressionTime);
}

std::optional<base::Time>
SigninPrefs::GetPolicyDisclaimerLastRegistrationFailureTime(
    const GaiaId& gaia_id) const {
  return accessor_.GetTimePref(
      gaia_id, signin::internal::kPolicyDisclaimerLastRegistrationFailureTime);
}

int SigninPrefs::GetHistoryPageHistorySyncPromoShownCount(
    const GaiaId& gaia_id) const {
  return accessor_.GetIntPref(
      gaia_id, signin::internal::kHistoryPageHistorySyncPromoShownCount);
}

void SigninPrefs::IncrementHistoryPageHistorySyncPromoShownCount(
    const GaiaId& gaia_id) {
  accessor_.IncrementIntPref(
      gaia_id, signin::internal::kHistoryPageHistorySyncPromoShownCount);
}

std::optional<base::Time>
SigninPrefs::GetHistoryPageHistorySyncPromoLastDismissedTimestamp(
    const GaiaId& gaia_id) const {
  return accessor_.GetTimePref(
      gaia_id,
      signin::internal::kHistoryPageHistorySyncPromoLastDismissedTimestamp);
}

void SigninPrefs::SetHistoryPageHistorySyncPromoLastDismissedTimestamp(
    const GaiaId& gaia_id,
    base::Time last_dismissed_timestamp) {
  accessor_.SetTimePref(
      gaia_id,
      signin::internal::kHistoryPageHistorySyncPromoLastDismissedTimestamp,
      last_dismissed_timestamp);
}

bool SigninPrefs::GetHistoryPageHistorySyncPromoShownAfterDismissal(
    const GaiaId& gaia_id) const {
  return accessor_.GetBooleanPref(
      gaia_id,
      signin::internal::kHistoryPageHistorySyncPromoShownAfterDismissal);
}

void SigninPrefs::SetHistoryPageHistorySyncPromoShownAfterDismissal(
    const GaiaId& gaia_id) {
  accessor_.SetBooleanPref(
      gaia_id,
      signin::internal::kHistoryPageHistorySyncPromoShownAfterDismissal, true);
}

void SigninPrefs::IncrementBookmarkBatchUploadPromoDismissCountWithLastTime(
    const GaiaId& gaia_id) {
  accessor_.IncrementIntPref(
      gaia_id, signin::internal::kBookmarkBatchUploadPromoDismissCount);
  accessor_.SetTimePref(
      gaia_id, signin::internal::kBookmarkBatchUploadPromoLastDismissTime,
      base::Time::Now());
}

std::pair<int, std::optional<base::Time>>
SigninPrefs::GetBookmarkBatchUploadPromoDismissCountWithLastTime(
    const GaiaId& gaia_id) {
  return {
      accessor_.GetIntPref(
          gaia_id, signin::internal::kBookmarkBatchUploadPromoDismissCount),
      accessor_.GetTimePref(
          gaia_id, signin::internal::kBookmarkBatchUploadPromoLastDismissTime)};
}

void SigninPrefs::SetBatchUploadLastUploadRemainingLocalDataCount(
    const GaiaId& gaia_id,
    int count) {
  accessor_.SetIntPref(
      gaia_id, signin::internal::kBatchUploadLastUploadRemainingLocalDataCount,
      count);
}

std::optional<int> SigninPrefs::GetBatchUploadLastUploadRemainingLocalDataCount(
    const GaiaId& gaia_id) const {
  return accessor_.MaybeGetIntPref(
      gaia_id, signin::internal::kBatchUploadLastUploadRemainingLocalDataCount);
}

void SigninPrefs::SetAccountSwitchingTag(const GaiaId& gaia_id,
                                         AccountSwitchingTag tag,
                                         base::Time switch_time) {
  CHECK_NE(tag, AccountSwitchingTag::kNone);
  CHECK(!switch_time.is_null());
  accessor_.SetIntPref(gaia_id, signin::internal::kAccountSwitchingTag,
                       static_cast<int>(tag));
  accessor_.SetTimePref(gaia_id, signin::internal::kAccountSwitchingTime,
                        switch_time);
}

SigninPrefs::AccountSwitchingTag SigninPrefs::GetAccountSwitchingTag(
    const GaiaId& gaia_id) const {
  int value =
      accessor_.GetIntPref(gaia_id, signin::internal::kAccountSwitchingTag);
  if (value < 0 || value > static_cast<int>(AccountSwitchingTag::kMaxValue)) {
    return AccountSwitchingTag::kNone;
  }
  return static_cast<AccountSwitchingTag>(value);
}

std::optional<base::Time> SigninPrefs::GetAccountSwitchingTime(
    const GaiaId& gaia_id) const {
  return accessor_.GetTimePref(gaia_id,
                               signin::internal::kAccountSwitchingTime);
}

void SigninPrefs::SetAccountSwitchingSourceAccountHash(
    const GaiaId& gaia_id,
    const signin::GaiaIdHash& source_account_hash) {
  CHECK(source_account_hash.IsValid());
  accessor_.SetStringPref(gaia_id,
                          signin::internal::kAccountSwitchingSourceAccountHash,
                          source_account_hash.ToBase64());
}

std::optional<GaiaId> SigninPrefs::FindAccountSwitchedFrom(
    const signin::GaiaIdHash& source_account_hash) const {
  if (!source_account_hash.IsValid()) {
    return std::nullopt;
  }
  const std::string target_hash = source_account_hash.ToBase64();
  for (const auto [key, value] : accessor_.GetAccountPrefsDict()) {
    if (key.empty()) {
      continue;
    }
    const base::DictValue* account_dict = value.GetIfDict();
    if (!account_dict) {
      continue;
    }
    if (account_dict->FindStr(
            signin::internal::kAccountSwitchingSourceAccountHash) !=
        target_hash) {
      continue;
    }
    const GaiaId gaia_id(key);
    // Ignore a stray hash on an untagged or invalid entry.
    if (GetAccountSwitchingTag(gaia_id) == AccountSwitchingTag::kNone) {
      continue;
    }
    return gaia_id;
  }
  return std::nullopt;
}

void SigninPrefs::ClearAllAccountSwitchingTags() {
  accessor_.ClearPrefForAllAccounts(signin::internal::kAccountSwitchingTag);
  accessor_.ClearPrefForAllAccounts(signin::internal::kAccountSwitchingTime);
  accessor_.ClearPrefForAllAccounts(
      signin::internal::kAccountSwitchingSourceAccountHash);
}

int SigninPrefs::GetGoogleWebActiveDaysBitmask(const GaiaId& gaia_id) const {
  return accessor_.GetIntPref(gaia_id,
                              signin::internal::kGoogleWebActiveDaysBitmask);
}

std::optional<base::Time> SigninPrefs::GetGoogleWebLastActiveDay(
    const GaiaId& gaia_id) const {
  return accessor_.GetTimePref(gaia_id,
                               signin::internal::kGoogleWebLastActiveDay);
}

void SigninPrefs::SetGoogleWebActiveDays(const GaiaId& gaia_id,
                                         int active_days_bitmask,
                                         base::Time last_active_day) {
  CHECK(!last_active_day.is_null());
  accessor_.SetIntPref(gaia_id, signin::internal::kGoogleWebActiveDaysBitmask,
                       active_days_bitmask);
  accessor_.SetTimePref(gaia_id, signin::internal::kGoogleWebLastActiveDay,
                        last_active_day);
}

void SigninPrefs::IncrementAvatarButtonHistorySyncPromoShownCount(
    const GaiaId& gaia_id) {
  accessor_.IncrementIntPref(
      gaia_id, signin::internal::kAvatarButtonHistorySyncPromoShownCount,
      signin::internal::kAvatarButtonPromoParents);
}

int SigninPrefs::GetAvatarButtonHistorySyncPromoShownCount(
    const GaiaId& gaia_id) const {
  return accessor_.GetIntPref(
      gaia_id, signin::internal::kAvatarButtonHistorySyncPromoShownCount,
      signin::internal::kAvatarButtonPromoParents);
}

void SigninPrefs::IncrementAvatarButtonHistorySyncPromoUsedCount(
    const GaiaId& gaia_id) {
  accessor_.IncrementIntPref(
      gaia_id, signin::internal::kAvatarButtonHistorySyncPromoUsedCount,
      signin::internal::kAvatarButtonPromoParents);
}

int SigninPrefs::GetAvatarButtonHistorySyncPromoUsedCount(
    const GaiaId& gaia_id) const {
  return accessor_.GetIntPref(
      gaia_id, signin::internal::kAvatarButtonHistorySyncPromoUsedCount,
      signin::internal::kAvatarButtonPromoParents);
}

void SigninPrefs::IncrementAvatarButtonBatchUploadPromoShownCount(
    const GaiaId& gaia_id) {
  accessor_.IncrementIntPref(
      gaia_id, signin::internal::kAvatarButtonBatchUploadPromoShownCount,
      signin::internal::kAvatarButtonPromoParents);
}

int SigninPrefs::GetAvatarButtonBatchUploadPromoShownCount(
    const GaiaId& gaia_id) const {
  return accessor_.GetIntPref(
      gaia_id, signin::internal::kAvatarButtonBatchUploadPromoShownCount,
      signin::internal::kAvatarButtonPromoParents);
}

void SigninPrefs::IncrementAvatarButtonBatchUploadPromoUsedCount(
    const GaiaId& gaia_id) {
  accessor_.IncrementIntPref(
      gaia_id, signin::internal::kAvatarButtonBatchUploadPromoUsedCount,
      signin::internal::kAvatarButtonPromoParents);
}

int SigninPrefs::GetAvatarButtonBatchUploadPromoUsedCount(
    const GaiaId& gaia_id) const {
  return accessor_.GetIntPref(
      gaia_id, signin::internal::kAvatarButtonBatchUploadPromoUsedCount,
      signin::internal::kAvatarButtonPromoParents);
}

void SigninPrefs::IncrementAvatarButtonBatchUploadBookmarkPromoShownCount(
    const GaiaId& gaia_id) {
  accessor_.IncrementIntPref(
      gaia_id,
      signin::internal::kAvatarButtonBatchUploadBookmarkPromoShownCount,
      signin::internal::kAvatarButtonPromoParents);
}

int SigninPrefs::GetAvatarButtonBatchUploadBookmarkPromoShownCount(
    const GaiaId& gaia_id) const {
  return accessor_.GetIntPref(
      gaia_id,
      signin::internal::kAvatarButtonBatchUploadBookmarkPromoShownCount,
      signin::internal::kAvatarButtonPromoParents);
}

void SigninPrefs::IncrementAvatarButtonBatchUploadBookmarkPromoUsedCount(
    const GaiaId& gaia_id) {
  accessor_.IncrementIntPref(
      gaia_id, signin::internal::kAvatarButtonBatchUploadBookmarkPromoUsedCount,
      signin::internal::kAvatarButtonPromoParents);
}

int SigninPrefs::GetAvatarButtonBatchUploadBookmarkPromoUsedCount(
    const GaiaId& gaia_id) const {
  return accessor_.GetIntPref(
      gaia_id, signin::internal::kAvatarButtonBatchUploadBookmarkPromoUsedCount,
      signin::internal::kAvatarButtonPromoParents);
}

void SigninPrefs::
    IncrementAvatarButtonBatchUploadWindows10DepreciationPromoShownCount(
        const GaiaId& gaia_id) {
  accessor_.IncrementIntPref(
      gaia_id,
      signin::internal::
          kAvatarButtonBatchUploadWindows10DepreciationPromoShownCount,
      signin::internal::kAvatarButtonPromoParents);
}

int SigninPrefs::GetAvatarButtonBatchUploadWindows10DepreciationPromoShownCount(
    const GaiaId& gaia_id) const {
  return accessor_.GetIntPref(
      gaia_id,
      signin::internal::
          kAvatarButtonBatchUploadWindows10DepreciationPromoShownCount,
      signin::internal::kAvatarButtonPromoParents);
}

void SigninPrefs::
    IncrementAvatarButtonBatchUploadWindows10DepreciationPromoUsedCount(
        const GaiaId& gaia_id) {
  accessor_.IncrementIntPref(
      gaia_id,
      signin::internal::
          kAvatarButtonBatchUploadWindows10DepreciationPromoUsedCount,
      signin::internal::kAvatarButtonPromoParents);
}

int SigninPrefs::GetAvatarButtonBatchUploadWindows10DepreciationPromoUsedCount(
    const GaiaId& gaia_id) const {
  return accessor_.GetIntPref(
      gaia_id,
      signin::internal::
          kAvatarButtonBatchUploadWindows10DepreciationPromoUsedCount,
      signin::internal::kAvatarButtonPromoParents);
}

void SigninPrefs::IncrementAvatarButtonSigninPromoShownCount(
    const GaiaId& gaia_id) {
  accessor_.IncrementIntPref(
      gaia_id, signin::internal::kAvatarButtonSigninPromoShownCount,
      signin::internal::kAvatarButtonPromoParents);
}

int SigninPrefs::GetAvatarButtonSigninPromoShownCount(
    const GaiaId& gaia_id) const {
  return accessor_.GetIntPref(
      gaia_id, signin::internal::kAvatarButtonSigninPromoShownCount,
      signin::internal::kAvatarButtonPromoParents);
}

void SigninPrefs::IncrementAvatarButtonSigninPromoUsedCount(
    const GaiaId& gaia_id) {
  accessor_.IncrementIntPref(
      gaia_id, signin::internal::kAvatarButtonSigninPromoUsedCount,
      signin::internal::kAvatarButtonPromoParents);
}

int SigninPrefs::GetAvatarButtonSigninPromoUsedCount(
    const GaiaId& gaia_id) const {
  return accessor_.GetIntPref(
      gaia_id, signin::internal::kAvatarButtonSigninPromoUsedCount,
      signin::internal::kAvatarButtonPromoParents);
}

void SigninPrefs::SetAvatarButtonSigninPromoLastShownTime(
    const GaiaId& gaia_id,
    base::Time last_shown_time) {
  accessor_.SetTimePref(
      gaia_id, signin::internal::kAvatarButtonSigninPromoLastShownTime,
      last_shown_time, signin::internal::kAvatarButtonPromoParents);
}

std::optional<base::Time> SigninPrefs::GetAvatarButtonSigninPromoLastShownTime(
    const GaiaId& gaia_id) const {
  return accessor_.GetTimePref(
      gaia_id, signin::internal::kAvatarButtonSigninPromoLastShownTime,
      signin::internal::kAvatarButtonPromoParents);
}

SigninPrefs::CrossDevicePromoState SigninPrefs::GetCrossDevicePromoState(
    const GaiaId& gaia_id,
    CrossDevicePromoSurface surface) const {
  base::span<const std::string_view> parents =
      GetCrossDevicePromoSurfaceParents(surface);
  return {
      .shown_count = accessor_.GetIntPref(
          gaia_id, signin::internal::kCrossDevicePromoShownCountKey, parents),
      .dismissed_count = accessor_.GetIntPref(
          gaia_id, signin::internal::kCrossDevicePromoDismissedCountKey,
          parents),
      .last_dismissed_time = accessor_.GetTimePref(
          gaia_id, signin::internal::kCrossDevicePromoLastDismissedTimeKey,
          parents),
  };
}

void SigninPrefs::SetCrossDevicePromoState(const GaiaId& gaia_id,
                                           CrossDevicePromoSurface surface,
                                           const CrossDevicePromoState& state) {
  base::span<const std::string_view> parents =
      GetCrossDevicePromoSurfaceParents(surface);
  accessor_.SetIntPref(gaia_id,
                       signin::internal::kCrossDevicePromoShownCountKey,
                       state.shown_count, parents);
  accessor_.SetIntPref(gaia_id,
                       signin::internal::kCrossDevicePromoDismissedCountKey,
                       state.dismissed_count, parents);
  if (state.last_dismissed_time.has_value()) {
    accessor_.SetTimePref(
        gaia_id, signin::internal::kCrossDevicePromoLastDismissedTimeKey,
        *state.last_dismissed_time, parents);
  } else {
    accessor_.ClearPref(gaia_id,
                        signin::internal::kCrossDevicePromoLastDismissedTimeKey,
                        parents);
  }
}

int SigninPrefs::IncrementAccountSwitchingPromoShownCount(
    const GaiaId& gaia_id_1,
    const GaiaId& gaia_id_2) {
  return accessor_.IncrementMultipleAccountsIntPref(
      {gaia_id_1, gaia_id_2},
      signin::internal::kAccountSwitchingPromoShownCount);
}

int SigninPrefs::GetAccountSwitchingPromoShownCount(
    const GaiaId& gaia_id_1,
    const GaiaId& gaia_id_2) const {
  return accessor_.GetMultipleAccountsIntPref(
      {gaia_id_1, gaia_id_2},
      signin::internal::kAccountSwitchingPromoShownCount);
}

int SigninPrefs::IncrementAccountSwitchingPromoIgnoreCount(
    const GaiaId& gaia_id_1,
    const GaiaId& gaia_id_2) {
  return accessor_.IncrementMultipleAccountsIntPref(
      {gaia_id_1, gaia_id_2},
      signin::internal::kAccountSwitchingPromoIgnoreCount);
}

int SigninPrefs::GetAccountSwitchingPromoIgnoreCount(
    const GaiaId& gaia_id_1,
    const GaiaId& gaia_id_2) const {
  return accessor_.GetMultipleAccountsIntPref(
      {gaia_id_1, gaia_id_2},
      signin::internal::kAccountSwitchingPromoIgnoreCount);
}

int SigninPrefs::IncrementAccountSwitchingPromoExplicitDismissalCount(
    const GaiaId& gaia_id_1,
    const GaiaId& gaia_id_2) {
  return accessor_.IncrementMultipleAccountsIntPref(
      {gaia_id_1, gaia_id_2},
      signin::internal::kAccountSwitchingPromoExplicitDismissalCount);
}

int SigninPrefs::GetAccountSwitchingPromoExplicitDismissalCount(
    const GaiaId& gaia_id_1,
    const GaiaId& gaia_id_2) const {
  return accessor_.GetMultipleAccountsIntPref(
      {gaia_id_1, gaia_id_2},
      signin::internal::kAccountSwitchingPromoExplicitDismissalCount);
}

void SigninPrefs::SetAccountSwitchingPromoSuppressedBySwitch(
    const GaiaId& gaia_id_1,
    const GaiaId& gaia_id_2) {
  accessor_.SetMultipleAccountsBooleanPref(
      {gaia_id_1, gaia_id_2},
      signin::internal::kAccountSwitchingPromoSuppressedBySwitch, true);
}

bool SigninPrefs::IsAccountSwitchingPromoSuppressedBySwitch(
    const GaiaId& gaia_id_1,
    const GaiaId& gaia_id_2) const {
  return accessor_.GetMultipleAccountsBooleanPref(
      {gaia_id_1, gaia_id_2},
      signin::internal::kAccountSwitchingPromoSuppressedBySwitch);
}

void SigninPrefs::SetAccountSwitchingSwitchBackWindowStartTime(
    const GaiaId& gaia_id_1,
    const GaiaId& gaia_id_2,
    base::Time start_time) {
  accessor_.SetMultipleAccountsTimePref(
      {gaia_id_1, gaia_id_2},
      signin::internal::kAccountSwitchingSwitchBackWindowStartTime, start_time);
}

std::optional<base::Time>
SigninPrefs::GetAccountSwitchingSwitchBackWindowStartTime(
    const GaiaId& gaia_id_1,
    const GaiaId& gaia_id_2) const {
  return accessor_.GetMultipleAccountsTimePref(
      {gaia_id_1, gaia_id_2},
      signin::internal::kAccountSwitchingSwitchBackWindowStartTime);
}

int SigninPrefs::IncrementAccountSwitchingSwitchBackCount(
    const GaiaId& gaia_id_1,
    const GaiaId& gaia_id_2) {
  return accessor_.IncrementMultipleAccountsIntPref(
      {gaia_id_1, gaia_id_2},
      signin::internal::kAccountSwitchingSwitchBackCount);
}

int SigninPrefs::GetAccountSwitchingSwitchBackCount(
    const GaiaId& gaia_id_1,
    const GaiaId& gaia_id_2) const {
  return accessor_.GetMultipleAccountsIntPref(
      {gaia_id_1, gaia_id_2},
      signin::internal::kAccountSwitchingSwitchBackCount);
}

void SigninPrefs::ClearAllAccountSwitchingSwitchBackWindows() {
  accessor_.ClearMultipleAccountsPrefForAllEntries(
      signin::internal::kAccountSwitchingSwitchBackWindowStartTime);
  accessor_.ClearMultipleAccountsPrefForAllEntries(
      signin::internal::kAccountSwitchingSwitchBackCount);
}

void SigninPrefs::SetDeprecatedPrefForTesting(const GaiaId& gaia_id) {
  accessor_.SetDeprecatedPrefForTesting(gaia_id);  // IN-TEST
}

std::optional<int> SigninPrefs::GetDeprecatedPrefForTesting(
    const GaiaId& gaia_id) {
  return accessor_.GetDeprecatedPrefForTesting(gaia_id);  // IN-TEST
}
