// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/signin/public/browser/account_preview/account_preview_heuristic.h"

#include <algorithm>
#include <array>
#include <optional>
#include <utility>
#include <vector>

#include "base/check_op.h"
#include "base/containers/span.h"
#include "base/feature_list.h"
#include "base/memory/raw_ptr.h"
#include "base/notreached.h"
#include "build/build_config.h"
#include "components/signin/public/base/signin_buildflags.h"
#include "components/signin/public/base/signin_switches.h"
#include "components/signin/public/browser/account_preview/account_preview_service.h"
#include "components/sync/base/data_type.h"
#include "components/sync/protocol/sync_enums.pb.h"

namespace signin {

namespace {

// Maximum primary account sync data score at or above which account switching
// is never offered.
constexpr int kSwitchingPrimaryScoreUpperLimit = 6;

// Upper bound for the low primary account sync data score bracket (0 to 2),
// where the secondary account score must exceed `primary_score`.
constexpr int kSwitchingLowPrimaryScoreThreshold = 2;

// Threshold values for quartile classification of sync data counts.
struct SyncDataTypeThresholds {
  size_t q1 = 0;
  size_t median = 0;
  size_t q3 = 0;

  SyncDataQuartile GetQuartileForCount(size_t count) const {
    if (count == 0) {
      return SyncDataQuartile::kZero;
    }
    if (count >= q3) {
      return SyncDataQuartile::kAboveQ3;
    }
    if (count >= median) {
      return SyncDataQuartile::kMedianToQ3;
    }
    if (count >= q1) {
      return SyncDataQuartile::kQ1ToMedian;
    }
    return SyncDataQuartile::kBelowQ1;
  }
};

std::pair<syncer::DataType, SyncDataTypeThresholds> GetDataTypeThresholdEntry(
    syncer::DataType type) {
  switch (type) {
    case syncer::PASSWORDS:
      return {syncer::PASSWORDS,
              {.q1 = switches::kPasswordsQ1Threshold.Get(),
               .median = switches::kPasswordsMedianThreshold.Get(),
               .q3 = switches::kPasswordsQ3Threshold.Get()}};
    case syncer::BOOKMARKS:
      return {syncer::BOOKMARKS,
              {.q1 = switches::kBookmarksQ1Threshold.Get(),
               .median = switches::kBookmarksMedianThreshold.Get(),
               .q3 = switches::kBookmarksQ3Threshold.Get()}};
    case syncer::AUTOFILL:
      return {syncer::AUTOFILL,
              {.q1 = switches::kAutofillQ1Threshold.Get(),
               .median = switches::kAutofillMedianThreshold.Get(),
               .q3 = switches::kAutofillQ3Threshold.Get()}};
    case syncer::AUTOFILL_WALLET_METADATA:
      return {syncer::AUTOFILL_WALLET_METADATA,
              {.q1 = switches::kAutofillWalletMetadataQ1Threshold.Get(),
               .median = switches::kAutofillWalletMetadataMedianThreshold.Get(),
               .q3 = switches::kAutofillWalletMetadataQ3Threshold.Get()}};
    case syncer::READING_LIST:
      return {syncer::READING_LIST,
              {.q1 = switches::kReadingListQ1Threshold.Get(),
               .median = switches::kReadingListMedianThreshold.Get(),
               .q3 = switches::kReadingListQ3Threshold.Get()}};
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
    case syncer::EXTENSIONS:
      return {syncer::EXTENSIONS,
              {.q1 = switches::kExtensionsQ1Threshold.Get(),
               .median = switches::kExtensionsMedianThreshold.Get(),
               .q3 = switches::kExtensionsQ3Threshold.Get()}};
#endif
    default:
      NOTREACHED();
  }
}

// Returns the list of sync data types and their respective thresholds used for
// quartile classification when computing sync data score.
const auto& GetScoreDataTypeThresholds() {
  static const auto kScoreDataTypeThresholds =
      std::to_array<std::pair<syncer::DataType, SyncDataTypeThresholds>>({
          GetDataTypeThresholdEntry(syncer::PASSWORDS),
          GetDataTypeThresholdEntry(syncer::BOOKMARKS),
          GetDataTypeThresholdEntry(syncer::AUTOFILL),
          GetDataTypeThresholdEntry(syncer::AUTOFILL_WALLET_METADATA),
      });
  return kScoreDataTypeThresholds;
}

constexpr auto kPreferredDataTypePriorityOrder =
    std::to_array<syncer::DataType>({
        syncer::PASSWORDS,
        syncer::BOOKMARKS,
        syncer::AUTOFILL,
        syncer::AUTOFILL_WALLET_METADATA,
        syncer::READING_LIST,
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
        syncer::EXTENSIONS,
#endif
    });

// Returns the list of all relevant sync data types and their respective
// thresholds for quartile classification when determining preferred data
// types for string personalization.
const auto& GetPreferredDataTypeThresholds() {
  static const auto kPreferredDataTypeThresholds = [] {
    std::array<std::pair<syncer::DataType, SyncDataTypeThresholds>,
               kPreferredDataTypePriorityOrder.size()>
        thresholds;
    std::ranges::transform(kPreferredDataTypePriorityOrder, thresholds.begin(),
                           &GetDataTypeThresholdEntry);
    return thresholds;
  }();
  return kPreferredDataTypeThresholds;
}

std::vector<PreferredDataTypeInfo> ExtractPreferredDataTypes(
    const AccountPreviewData& data) {
  struct DataTypeCandidate {
    syncer::DataType type = syncer::DataType::UNSPECIFIED;
    SyncDataQuartile quartile = SyncDataQuartile::kZero;
    double median_ratio = 0.;
  };

  // Extract data types with counts and calculate median ratios.
  std::vector<DataTypeCandidate> candidates;
  for (const auto& [type, thresholds] : GetPreferredDataTypeThresholds()) {
    auto it = data.counts.find(type);
    if (it != data.counts.end() && it->second > 0) {
      size_t count = it->second;
      CHECK_GT(thresholds.median, 0u);
      double ratio = static_cast<double>(count) / thresholds.median;
      candidates.push_back({
          .type = type,
          .quartile = thresholds.GetQuartileForCount(count),
          .median_ratio = ratio,
      });
    }
  }

  // Sort by the most relevant data types, relatives to their median count.
  // In case tie breakers, keeping the order of the original array for priority.
  std::stable_sort(candidates.begin(), candidates.end(),
                   [](const DataTypeCandidate& a, const DataTypeCandidate& b) {
                     return a.median_ratio > b.median_ratio;
                   });

  std::vector<PreferredDataTypeInfo> result;
  result.reserve(candidates.size());
  for (const auto& candidate : candidates) {
    result.push_back({
        .data_type = candidate.type,
        .quartile = candidate.quartile,
    });
  }
  return result;
}

PreferredDeviceInfo ExtractPreferredOtherDevice(
    const AccountPreviewData& data) {
  const DevicePreview* most_recent_device = nullptr;
  for (const auto& device : data.devices) {
    if (device.form_factor ==
        sync_pb::SyncEnums_DeviceFormFactor_DEVICE_FORM_FACTOR_UNSPECIFIED) {
      continue;
    }
    if (!most_recent_device ||
        device.last_updated > most_recent_device->last_updated) {
      most_recent_device = &device;
    }
  }

  if (!most_recent_device) {
    return {};
  }

  return PreferredDeviceInfo{
      .form_factor = most_recent_device->form_factor,
      .enabled_data_types = most_recent_device->interested_data_types,
  };
}

// This function is needed as `SyncDataQuartileToValue()` should only be used
// for persisting information, and not comparing score, since the value of the
// enum may not represent its semantic meaning of magnitude.
// The score uses powers of 2 (exponential) to give higher importance to higher
// quartiles.
int GetQuartileScore(SyncDataQuartile quartile) {
  switch (quartile) {
    case SyncDataQuartile::kZero:
      return 0;
    case SyncDataQuartile::kBelowQ1:
      return 1;
    case SyncDataQuartile::kQ1ToMedian:
      return 2;
    case SyncDataQuartile::kMedianToQ3:
      return 4;
    case SyncDataQuartile::kAboveQ3:
      return 8;
  }
  NOTREACHED();
}

// Holds the total sync data score and individual quartile counts for an
// account. In case of equal scores (ties), the count of higher quartiles is
// used as a tie-breaker.
struct SyncDataScore {
  int total_score = 0;
  size_t q4_count = 0;
  size_t q3_count = 0;
  size_t q2_count = 0;
  size_t q1_count = 0;

  auto operator<=>(const SyncDataScore&) const = default;
};

// The Account Score is computed as the sum of each data type quartile score.
// The Quartile score is an exponential mapping of the quartile to an integer
// value (powers of 2), check `GetQuartileScore()`.
// In case of ties, the counts of higher quartiles break the tie.
SyncDataScore CalculateSyncDataScore(const AccountPreviewData& data) {
  SyncDataScore score;
  for (const auto& [type, thresholds] : GetScoreDataTypeThresholds()) {
    auto it = data.counts.find(type);
    if (it != data.counts.end()) {
      SyncDataQuartile quartile = thresholds.GetQuartileForCount(it->second);
      score.total_score += GetQuartileScore(quartile);
      switch (quartile) {
        case SyncDataQuartile::kZero:
          break;
        case SyncDataQuartile::kBelowQ1:
          score.q1_count++;
          break;
        case SyncDataQuartile::kQ1ToMedian:
          score.q2_count++;
          break;
        case SyncDataQuartile::kMedianToQ3:
          score.q3_count++;
          break;
        case SyncDataQuartile::kAboveQ3:
          score.q4_count++;
          break;
      }
    }
  }
  return score;
}

bool HasEqualOrMoreSyncData(const AccountPreviewData& candidate,
                            const AccountPreviewData& base) {
  return CalculateSyncDataScore(candidate) >= CalculateSyncDataScore(base);
}

bool HasStrictlyMoreSyncData(const AccountPreviewData& candidate,
                             const AccountPreviewData& base) {
  return CalculateSyncDataScore(candidate) > CalculateSyncDataScore(base);
}

bool IsCandidatePreferredOverCurrentBest(
    const AccountPreviewHeuristicContext& candidate,
    const AccountPreviewHeuristicContext& current_best) {
  CHECK(candidate.is_regular_account());
  CHECK(current_best.is_regular_account());

  bool candidate_cross_device = candidate.has_other_devices();
  bool best_cross_device = current_best.has_other_devices();

  // Candidate is cross-device, Current Best is single-device.
  if (candidate_cross_device && !best_cross_device) {
    return HasEqualOrMoreSyncData(*candidate.preview_data,
                                  *current_best.preview_data);
  }

  // Candidate is cross-device, Current Best is cross-device.
  if (candidate_cross_device && best_cross_device) {
    return HasStrictlyMoreSyncData(*candidate.preview_data,
                                   *current_best.preview_data);
  }

  // Candidate is single-device, Current Best is single-device.
  if (!candidate_cross_device && !best_cross_device) {
    return HasStrictlyMoreSyncData(*candidate.preview_data,
                                   *current_best.preview_data);
  }

  // Candidate is single-device, Current Best is cross-device.
  return false;
}

struct SigninCandidateSelection {
  raw_ptr<const AccountPreviewHeuristicContext> candidate = nullptr;
  AccountPreviewSelectionReason selection_reason =
      AccountPreviewSelectionReason::kNoSelection;
  base::flat_map<GaiaId, int> account_scores;
};

SigninCandidateSelection SelectPreferredCandidateForSignin(
    base::span<const AccountPreviewHeuristicContext> accounts) {
  if (accounts.empty() || !accounts[0].preview_data) {
    return {};
  }

  // The first account in the list (`accounts[0]`) is the default account (the
  // account that would be promoted by default in the absence of previews).
  // Priority 1: If the default account is not a regular account, select it.
  const AccountPreviewHeuristicContext& default_account = accounts[0];
  if (!default_account.is_regular_account()) {
    return {
        .candidate = &default_account,
        .selection_reason = AccountPreviewSelectionReason::kNonRegularDefault,
    };
  }

  // Priority 2: If an AGA (external app primary) account exists, select it.
  for (const auto& account : accounts) {
    if (account.preview_data && account.is_external_app_primary &&
        account.is_regular_account()) {
      return {
          .candidate = &account,
          .selection_reason =
              AccountPreviewSelectionReason::kExternalAppPrimary,
      };
    }
  }

  // Priority 3: Compare sync data between all regular accounts.
  base::flat_map<GaiaId, int> account_scores;
  const AccountPreviewHeuristicContext* best_candidate = &default_account;
  for (const auto& account : accounts) {
    if (!account.preview_data || !account.is_regular_account()) {
      continue;
    }
    account_scores[account.gaia_id] =
        CalculateSyncDataScore(*account.preview_data).total_score;
    if (IsCandidatePreferredOverCurrentBest(account, *best_candidate)) {
      best_candidate = &account;
    }
  }
  return {
      .candidate = best_candidate,
      .selection_reason = AccountPreviewSelectionReason::kSyncDataScore,
      .account_scores = std::move(account_scores),
  };
}

struct RegularSecondarySearchResult {
  bool has_regular_secondary = false;
  bool has_regular_secondary_with_preview_data = false;
  raw_ptr<const AccountPreviewHeuristicContext> best_secondary = nullptr;
  SyncDataScore best_secondary_score;
};

RegularSecondarySearchResult FindBestCrossDeviceRegularSecondary(
    base::span<const AccountPreviewHeuristicContext> secondaries) {
  RegularSecondarySearchResult result;
  for (const auto& account : secondaries) {
    if (!account.is_regular_account()) {
      continue;
    }
    result.has_regular_secondary = true;
    if (!account.preview_data) {
      continue;
    }
    result.has_regular_secondary_with_preview_data = true;
    if (!account.has_other_devices()) {
      continue;
    }
    SyncDataScore score = CalculateSyncDataScore(*account.preview_data);
    if (!result.best_secondary || score > result.best_secondary_score) {
      result.best_secondary = &account;
      result.best_secondary_score = score;
    }
  }
  return result;
}

struct SwitchingCandidateSelection {
  raw_ptr<const AccountPreviewHeuristicContext> candidate = nullptr;
  AccountSwitchingSelectionOutcome outcome =
      AccountSwitchingSelectionOutcome::kWouldNotShowNotEnoughAccounts;
};

SwitchingCandidateSelection SelectPreferredCandidateForSwitching(
    base::span<const AccountPreviewHeuristicContext> accounts) {
  if (accounts.empty() || !accounts[0].is_primary) {
    return {
        .outcome =
            AccountSwitchingSelectionOutcome::kWouldNotShowNoPrimaryAccount,
    };
  }

  if (accounts.size() < 2) {
    return {
        .outcome =
            AccountSwitchingSelectionOutcome::kWouldNotShowNotEnoughAccounts,
    };
  }

  // The first account in the list (`accounts[0]`) is the primary account.
  const AccountPreviewHeuristicContext& primary_account = accounts[0];
  if (!primary_account.is_regular_account()) {
    return {
        .outcome = AccountSwitchingSelectionOutcome::
            kWouldNotShowNonRegularPrimaryAccount,
    };
  }

  if (primary_account.is_external_app_primary) {
    return {
        .outcome = AccountSwitchingSelectionOutcome::
            kWouldNotShowExternalAppPrimaryAccount,
    };
  }

  if (!primary_account.preview_data) {
    return {
        .outcome = AccountSwitchingSelectionOutcome::
            kWouldNotShowPrimaryMissingPreviewData,
    };
  }

  if (primary_account.has_other_devices()) {
    return {
        .outcome = AccountSwitchingSelectionOutcome::
            kWouldNotShowPrimaryHasOtherDevices,
    };
  }

  RegularSecondarySearchResult secondary_search =
      FindBestCrossDeviceRegularSecondary(accounts.subspan(1u));

  if (!secondary_search.has_regular_secondary) {
    return {
        .outcome = AccountSwitchingSelectionOutcome::
            kWouldNotShowNoRegularSecondaryAccount,
    };
  }

  if (!secondary_search.has_regular_secondary_with_preview_data) {
    return {
        .outcome = AccountSwitchingSelectionOutcome::
            kWouldNotShowSecondaryMissingPreviewData,
    };
  }

  if (!secondary_search.best_secondary) {
    return {
        .outcome = AccountSwitchingSelectionOutcome::
            kWouldNotShowNoSecondaryWithOtherDevices,
    };
  }

  const AccountPreviewHeuristicContext* best_secondary =
      secondary_search.best_secondary;

  const int primary_score =
      CalculateSyncDataScore(*primary_account.preview_data).total_score;
  const int secondary_score = secondary_search.best_secondary_score.total_score;

  if (primary_score >= kSwitchingPrimaryScoreUpperLimit) {
    return {
        .outcome = AccountSwitchingSelectionOutcome::
            kWouldNotShowPrimaryExceedsUpperLimit,
    };
  }

  // For primary score Y in {0, 2}, secondary score X must satisfy X > Y.
  // For primary score Y in {3, 5}, secondary score X must satisfy X > 2 * Y.
  if (primary_score <= kSwitchingLowPrimaryScoreThreshold) {
    if (secondary_score > primary_score) {
      return {
          .candidate = best_secondary,
          .outcome =
              AccountSwitchingSelectionOutcome::kWouldShowLowPrimaryScore,
      };
    }
  } else {
    CHECK_LT(primary_score, kSwitchingPrimaryScoreUpperLimit);
    if (secondary_score > 2 * primary_score) {
      return {
          .candidate = best_secondary,
          .outcome =
              AccountSwitchingSelectionOutcome::kWouldShowDoubledPrimaryScore,
      };
    }
  }

  return {
      .outcome = AccountSwitchingSelectionOutcome::
          kWouldNotShowSecondaryDoesNotMeetThreshold,
  };
}

}  // namespace

base::span<const syncer::DataType> GetPreferredDataTypePriorityOrder() {
  return kPreferredDataTypePriorityOrder;
}

std::optional<AccountPreviewService::AccountPreviewPreference>
ComputeAccountPreviewPreference(const GaiaId& gaia_id,
                                const AccountPreviewData& data) {
  AccountPreviewService::AccountPreviewPreference preference;
  preference.gaia_id = gaia_id;
  preference.preferred_data_types = ExtractPreferredDataTypes(data);
  preference.other_device_info = ExtractPreferredOtherDevice(data);
  return preference;
}

AccountPreviewSelectionResult ComputePreferredAccountForSignin(
    base::span<const AccountPreviewHeuristicContext> accounts) {
  SigninCandidateSelection selection =
      SelectPreferredCandidateForSignin(accounts);
  if (!selection.candidate) {
    return {.selection_reason = selection.selection_reason};
  }

  if (selection.candidate->is_signed_in_on_other_profile) {
    return {
        .selection_reason =
            AccountPreviewSelectionReason::kNoSelectionSignedInOnOtherProfile,
    };
  }

  return {
      .preference = ComputeAccountPreviewPreference(
          selection.candidate->gaia_id, *selection.candidate->preview_data),
      .selected_account = selection.candidate->gaia_id,
      .selection_reason = selection.selection_reason,
      .account_scores = std::move(selection.account_scores),
  };
}

AccountSwitchingSelectionResult ComputeAccountSwitchingSelection(
    base::span<const AccountPreviewHeuristicContext> accounts) {
  SwitchingCandidateSelection selection =
      SelectPreferredCandidateForSwitching(accounts);
  if (!selection.candidate) {
    return {.outcome = selection.outcome};
  }

  if (selection.candidate->is_signed_in_on_other_profile) {
    return {
        .outcome = AccountSwitchingSelectionOutcome::
            kWouldNotShowSecondarySignedInOnOtherProfile,
    };
  }

  return {
      .preference = ComputeAccountPreviewPreference(
          selection.candidate->gaia_id, *selection.candidate->preview_data),
      .selected_account = selection.candidate->gaia_id,
      .outcome = selection.outcome,
  };
}

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
std::optional<GaiaId> ComputeBestCrossDeviceAccount(
    base::span<const AccountPreviewHeuristicContext> accounts) {
  if (accounts.size() < 2 || !accounts[0].is_primary) {
    return std::nullopt;
  }

  const AccountPreviewHeuristicContext& primary_account = accounts[0];
  if (!primary_account.preview_data || primary_account.has_other_devices()) {
    return std::nullopt;
  }

  // Unlike `ComputeAccountSwitchingSelection()`, the primary account's sync
  // data score is intentionally not compared here: a cross-device secondary is
  // returned even if the primary account has a higher sync data score.
  const AccountPreviewHeuristicContext* best_secondary =
      FindBestCrossDeviceRegularSecondary(accounts.subspan(1u)).best_secondary;
  if (!best_secondary || best_secondary->is_signed_in_on_other_profile) {
    return std::nullopt;
  }

  return best_secondary->gaia_id;
}
#endif

}  // namespace signin
