// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/signin/public/browser/account_preview_metrics_recorder.h"

#include <algorithm>
#include <array>
#include <optional>
#include <string>
#include <string_view>

#include "base/check.h"
#include "base/feature_list.h"
#include "base/notreached.h"
#include "base/numerics/safe_conversions.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/time/time.h"
#include "components/metrics/profile_metrics_service.h"
#include "components/prefs/pref_service.h"
#include "components/signin/public/base/signin_buildflags.h"
#include "components/signin/public/base/signin_metrics.h"
#include "components/signin/public/base/signin_pref_names.h"
#include "components/signin/public/base/signin_prefs.h"
#include "components/signin/public/base/signin_switches.h"
#include "components/signin/public/browser/account_metrics_id_allocator.h"
#include "components/signin/public/browser/account_preview_data.h"
#include "components/signin/public/browser/account_preview_heuristic.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/sync/base/data_type.h"

namespace signin {

namespace {

enum class CountScale { k100, k1000, k10000, k100000 };

std::optional<CountScale> GetScaleForDataType(syncer::DataType type) {
  switch (type) {
    case syncer::AUTOFILL:
      return CountScale::k100000;
    case syncer::BOOKMARKS:
      return CountScale::k100000;
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
    case syncer::EXTENSIONS:
      return CountScale::k100;
#endif
    case syncer::PASSWORDS:
      return CountScale::k10000;
    case syncer::READING_LIST:
      return CountScale::k1000;
    case syncer::AUTOFILL_WALLET_METADATA:
      return CountScale::k100;
    default:
      break;
  }

  if (!base::FeatureList::IsEnabled(
          switches::kEnableAccountPreviewDataFetchOptimizations) ||
      !switches::kAccountPreviewDataReducedTypes.Get()) {
    switch (type) {
      case syncer::APPS:
        return CountScale::k100;
      case syncer::AUTOFILL_WALLET_CREDENTIAL:
        return CountScale::k100;
#if !BUILDFLAG(ENABLE_DICE_SUPPORT)
      case syncer::EXTENSIONS:
        return CountScale::k100;
#endif
      case syncer::PREFERENCES:
        return CountScale::k1000;
      case syncer::SESSIONS:
        return CountScale::k10000;
      case syncer::THEMES:
        return CountScale::k100;
      case syncer::DEVICE_INFO:
        return CountScale::k1000;
      default:
        break;
    }
  }

  return std::nullopt;
}

// LINT.IfChange(GetBlessedAccountStatusSuffix)
std::string_view GetBlessedAccountStatusSuffix(
    AccountPreviewMetricsRecorder::BlessedAccountStatus status) {
  switch (status) {
    case AccountPreviewMetricsRecorder::BlessedAccountStatus::kBlessedAccount:
      return "BlessedAccount";
    case AccountPreviewMetricsRecorder::BlessedAccountStatus::
        kOtherAccountWithBlessedAvailable:
      return "OtherAccountWithBlessedAvailable";
    case AccountPreviewMetricsRecorder::BlessedAccountStatus::kNoBlessedAccount:
      return "NoBlessedAccount";
    case AccountPreviewMetricsRecorder::BlessedAccountStatus::kSingleAccount:
      return "SingleAccount";
  }
  NOTREACHED();
}
// LINT.ThenChange(//tools/metrics/histograms/metadata/signin/histograms.xml:BlessedAccountStatus)

AccountPreviewMetricsRecorder::BlessedAccountDailyState
ClassifyDailyBlessedAccountState(
    base::span<const AccountPreviewHeuristicContext> contexts,
    const CoreAccountInfo& primary_account,
    const AccountPreviewSelectionResult& selection_result,
    const AccountSwitchingSelectionResult& switching_result,
    bool is_primary_in_auth_error) {
  using State = AccountPreviewMetricsRecorder::BlessedAccountDailyState;
  CHECK(!contexts.empty());
  if (contexts.size() == 1) {
    return State::kSingleAccount;
  }
  if (is_primary_in_auth_error) {
    return State::kPrimaryAccountInAuthError;
  }
  if (std::ranges::any_of(contexts, [](const auto& context) {
        return context.is_regular_account() && !context.preview_data;
      })) {
    return State::kIncompleteData;
  }

  const bool is_signed_in = !primary_account.IsEmpty();
  if (is_signed_in && switching_result.selected_account.has_value()) {
    return State::kOtherAccountWithSwitchingEligible;
  }

  if (!selection_result.selected_account.has_value() ||
      selection_result.selection_reason ==
          AccountPreviewSelectionReason::kNonRegularDefault) {
    return State::kNoBlessedAccount;
  }

  const GaiaId& current_gaia_id =
      is_signed_in ? primary_account.gaia : contexts[0].gaia_id;
  return current_gaia_id == *selection_result.selected_account
             ? State::kBlessedAccount
             : State::kOtherAccountWithBlessedAvailable;
}

}  // namespace

AccountPreviewMetricsRecorder::AccountPreviewMetricsRecorder(
    PrefService& pref_service,
    const IdentityManager& identity_manager,
    const metrics::ProfileMetricsService& profile_metrics_service)
    : pref_service_(pref_service),
      signin_prefs_(pref_service),
      identity_manager_(identity_manager),
      profile_metrics_service_(profile_metrics_service) {}

AccountPreviewMetricsRecorder::~AccountPreviewMetricsRecorder() = default;

void AccountPreviewMetricsRecorder::RecordMetrics(
    const GaiaId& gaia_id,
    const AccountPreviewData& data) {
  AccountInfo account_info =
      identity_manager_->FindExtendedAccountInfoByGaiaId(gaia_id);
  if (account_info.IsEmpty()) {
    return;
  }

  std::optional<int> allocated_account_index =
      GetOrAllocateAccountMetricsId(signin_prefs_, gaia_id);
  if (!allocated_account_index || *allocated_account_index >= 5) {
    return;
  }
  int account_index = *allocated_account_index;
  std::string account_suffix = ".Account" + base::NumberToString(account_index);

  bool is_primary = identity_manager_->GetPrimaryAccountId(
                        ConsentLevel::kSignin) == account_info.GetAccountId();
  // TODO(crbug.com/510760810): Add HasOtherDevices metric once the network
  // response parsing is implemented.

  if (account_info.IsManaged() != Tribool::kUnknown) {
    profile_metrics_service_->UmaHistogramBoolean(
        base::StrCat(
            {"Signin.SmartAccountSelection.OnSyncPreviewFetched.IsManaged",
             account_suffix}),
        account_info.IsManaged() == Tribool::kTrue);
  }
  if (account_info.IsChildAccount() != Tribool::kUnknown) {
    profile_metrics_service_->UmaHistogramBoolean(
        base::StrCat(
            {"Signin.SmartAccountSelection.OnSyncPreviewFetched.IsSupervised",
             account_suffix}),
        account_info.IsChildAccount() == Tribool::kTrue);
  }
  profile_metrics_service_->UmaHistogramBoolean(
      base::StrCat(
          {"Signin.SmartAccountSelection.OnSyncPreviewFetched.IsPrimary",
           account_suffix}),
      is_primary);

  for (const auto& [type, count] : data.counts) {
    std::optional<CountScale> scale = GetScaleForDataType(type);
    if (!scale.has_value()) {
      continue;
    }
    std::string base_name =
        base::StrCat({"Signin.SmartAccountSelection.OnSyncPreviewFetched.",
                      syncer::DataTypeToHistogramSuffix(type), account_suffix});
    int sample_count = base::saturated_cast<int>(count);
    switch (*scale) {
      case CountScale::k100:
        profile_metrics_service_->UmaHistogramCounts100(base_name,
                                                        sample_count);
        break;
      case CountScale::k1000:
        profile_metrics_service_->UmaHistogramCounts1000(base_name,
                                                         sample_count);
        break;
      case CountScale::k10000:
        profile_metrics_service_->UmaHistogramCounts10000(base_name,
                                                          sample_count);
        break;
      case CountScale::k100000:
        profile_metrics_service_->UmaHistogramCounts100000(base_name,
                                                           sample_count);
        break;
    }
  }
}

void AccountPreviewMetricsRecorder::RecordSelectionHeuristicResult(
    base::span<const AccountPreviewHeuristicContext> accounts,
    const AccountPreviewSelectionResult& selection_result) {
  base::Time last_recorded = pref_service_->GetTime(
      prefs::kAccountPreviewSelectionHeuristicScoresLastRecordedPref);
  base::Time now = base::Time::Now();
  if (!last_recorded.is_null() && now >= last_recorded &&
      (now - last_recorded) < base::Days(1)) {
    return;
  }

  profile_metrics_service_->UmaHistogramEnumeration(
      "Signin.SelectionHeuristic.Reason", selection_result.selection_reason);

  const CoreAccountInfo primary_account =
      identity_manager_->GetPrimaryAccountInfo(ConsentLevel::kSignin);

  if (selection_result.selection_reason ==
      AccountPreviewSelectionReason::kExternalAppPrimary) {
    CHECK(selection_result.selected_account.has_value());
    // Scores are not computed in this case, so count the regular accounts with
    // preview data, which are the accounts that would have been scored.
    const size_t regular_account_count =
        std::ranges::count_if(accounts, [](const auto& account) {
          return account.is_regular_account() && account.preview_data;
        });
    RecordIsPrimaryDifferentFromPreferred(
        primary_account, *selection_result.selected_account,
        ".ExternalAppPrimary",
        regular_account_count > 1 ? ".MultipleAccounts" : ".SingleAccount");
  }

  if (selection_result.selection_reason !=
      AccountPreviewSelectionReason::kSyncDataScore) {
    pref_service_->SetTime(
        prefs::kAccountPreviewSelectionHeuristicScoresLastRecordedPref, now);
    return;
  }
  CHECK(selection_result.selected_account.has_value());

  std::string_view count_suffix = selection_result.account_scores.size() > 1
                                      ? ".MultipleAccounts"
                                      : ".SingleAccount";

  const GaiaId& preferred_gaia_id = *selection_result.selected_account;
  auto pref_score_it = selection_result.account_scores.find(preferred_gaia_id);
  CHECK(pref_score_it != selection_result.account_scores.end());
  profile_metrics_service_->UmaHistogramCounts100(
      base::StrCat(
          {"Signin.SelectionHeuristicScore.PreferredAccount", count_suffix}),
      pref_score_it->second);

  RecordIsPrimaryDifferentFromPreferred(primary_account, preferred_gaia_id,
                                        /*reason_suffix=*/"", count_suffix);

  const bool has_primary_account = !primary_account.IsEmpty();
  if (has_primary_account) {
    auto primary_score_it =
        selection_result.account_scores.find(primary_account.gaia);
    if (primary_score_it != selection_result.account_scores.end()) {
      profile_metrics_service_->UmaHistogramCounts100(
          base::StrCat(
              {"Signin.SelectionHeuristicScore.PrimaryAccount", count_suffix}),
          primary_score_it->second);
    }
  }

  std::optional<int> max_other_score;
  for (const auto& account : accounts) {
    if (account.gaia_id == preferred_gaia_id) {
      continue;
    }
    if (has_primary_account && account.gaia_id == primary_account.gaia) {
      continue;
    }
    if (!account.is_regular_account() || !account.preview_data) {
      continue;
    }
    auto score_it = selection_result.account_scores.find(account.gaia_id);
    CHECK(score_it != selection_result.account_scores.end());
    max_other_score = max_other_score.has_value()
                          ? std::max(*max_other_score, score_it->second)
                          : score_it->second;
  }

  if (max_other_score.has_value()) {
    profile_metrics_service_->UmaHistogramCounts100(
        "Signin.SelectionHeuristicScore.OtherAccount", *max_other_score);
  }

  pref_service_->SetTime(
      prefs::kAccountPreviewSelectionHeuristicScoresLastRecordedPref, now);
}

void AccountPreviewMetricsRecorder::RecordIsPrimaryDifferentFromPreferred(
    const CoreAccountInfo& primary_account,
    const GaiaId& preferred_gaia_id,
    std::string_view reason_suffix,
    std::string_view count_suffix) {
  if (primary_account.IsEmpty()) {
    return;
  }
  profile_metrics_service_->UmaHistogramBoolean(
      base::StrCat(
          {"Signin.SelectionHeuristicScore.IsPrimaryDifferentFromPreferred",
           reason_suffix, count_suffix}),
      primary_account.gaia != preferred_gaia_id);
}

void AccountPreviewMetricsRecorder::RecordSwitchingHeuristicResult(
    const AccountSwitchingSelectionResult& switching_result) {
  base::Time last_recorded = pref_service_->GetTime(
      prefs::kAccountPreviewSwitchingHeuristicLastRecordedPref);
  base::Time now = base::Time::Now();
  if (!last_recorded.is_null() && now >= last_recorded &&
      (now - last_recorded) < base::Days(1)) {
    return;
  }

  profile_metrics_service_->UmaHistogramEnumeration(
      "Signin.SwitchingHeuristic.WouldShowPromo2", switching_result.outcome);

  pref_service_->SetTime(
      prefs::kAccountPreviewSwitchingHeuristicLastRecordedPref, now);
}

void AccountPreviewMetricsRecorder::RecordBlessedAccountStatus(
    BlessedAccountStatus status,
    signin_metrics::AccessPoint access_point) const {
  profile_metrics_service_->UmaHistogramEnumeration(
      base::StrCat({"Signin.BlessedAccount.SigninStatus.",
                    GetBlessedAccountStatusSuffix(status)}),
      access_point);
}

void AccountPreviewMetricsRecorder::RecordDailyBlessedAccountState(
    base::span<const AccountPreviewHeuristicContext> contexts,
    const AccountPreviewSelectionResult& selection_result,
    const AccountSwitchingSelectionResult& switching_result) {
  if (contexts.empty()) {
    return;
  }

  // Slightly under a day so a periodic (24h) refresh that completes a bit
  // faster than the previous one still records.
  static constexpr base::TimeDelta kDailyStateMinInterval = base::Hours(23);
  base::Time last_recorded =
      pref_service_->GetTime(prefs::kAccountPreviewDailyStateLastRecordedPref);
  base::Time now = base::Time::Now();
  if (!last_recorded.is_null() && now >= last_recorded &&
      (now - last_recorded) < kDailyStateMinInterval) {
    return;
  }

  const CoreAccountInfo primary_account =
      identity_manager_->GetPrimaryAccountInfo(ConsentLevel::kSignin);
  const bool is_primary_in_auth_error =
      !primary_account.IsEmpty() &&
      identity_manager_->HasAccountWithRefreshTokenInPersistentErrorState(
          primary_account.account_id);
  const std::string_view signin_state =
      primary_account.IsEmpty() ? "SignedOut" : "SignedIn";
  profile_metrics_service_->UmaHistogramEnumeration(
      base::StrCat({"Signin.BlessedAccount.DailyState.", signin_state}),
      ClassifyDailyBlessedAccountState(contexts, primary_account,
                                       selection_result, switching_result,
                                       is_primary_in_auth_error));

  pref_service_->SetTime(prefs::kAccountPreviewDailyStateLastRecordedPref, now);
}

}  // namespace signin
