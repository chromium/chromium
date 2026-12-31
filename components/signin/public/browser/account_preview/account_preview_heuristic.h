// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_SIGNIN_PUBLIC_BROWSER_ACCOUNT_PREVIEW_ACCOUNT_PREVIEW_HEURISTIC_H_
#define COMPONENTS_SIGNIN_PUBLIC_BROWSER_ACCOUNT_PREVIEW_ACCOUNT_PREVIEW_HEURISTIC_H_

#include <optional>

#include "base/containers/flat_map.h"
#include "base/containers/span.h"
#include "base/dcheck_is_on.h"
#include "base/memory/raw_ptr.h"
#include "components/signin/public/base/signin_buildflags.h"
#include "components/signin/public/browser/account_preview/account_preview_data.h"
#include "components/signin/public/browser/account_preview/account_preview_service.h"
#include "components/sync/base/data_type.h"
#include "google_apis/gaia/gaia_id.h"

#if DCHECK_IS_ON()
#include <string>
#endif

namespace signin {

// Returns the supported sync data types in default priority order (used for
// tie-breaking in preferred data type computation and fallback ordering in UI
// count summaries).
base::span<const syncer::DataType> GetPreferredDataTypePriorityOrder();

// Computes the preview preference (preferred data types and device form factor)
// for a single account preview data.
std::optional<AccountPreviewService::AccountPreviewPreference>
ComputeAccountPreviewPreference(const GaiaId& gaia_id,
                                const AccountPreviewData& data);

// Input context needed by the heuristic to evaluate an account.
struct AccountPreviewHeuristicContext {
  GaiaId gaia_id;
#if DCHECK_IS_ON()
  // Stored when `DCHECK_IS_ON()` is enabled to identify the account in a
  // debugger.
  std::string email;
#endif
  raw_ptr<const AccountPreviewData> preview_data = nullptr;
  bool is_primary = false;
  bool is_managed = false;
  bool is_child = false;
  bool is_external_app_primary = false;
  bool is_signed_in_on_other_profile = false;

  // Returns whether this is a regular consumer account (i.e. not managed and
  // not a child account).
  bool is_regular_account() const { return !is_managed && !is_child; }

  bool has_other_devices() const {
    return preview_data && !preview_data->devices.empty();
  }
};

// Reasons why an account was selected as the preferred account for sign-in
// promo.
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
//
// LINT.IfChange(AccountPreviewSelectionReason)
enum class AccountPreviewSelectionReason {
  // No account was selected (e.g. empty accounts list or missing default
  // account preview data).
  kNoSelection = 0,
  // Priority 1: Default account is not a regular account (managed or child).
  kNonRegularDefault = 1,
  // Priority 2: An external app primary (AGA) regular account was selected.
  kExternalAppPrimary = 2,
  // Priority 3: Regular accounts were compared based on sync data score.
  kSyncDataScore = 3,
  // No account was selected because the preferred candidate account is already
  // signed in on another profile.
  kNoSelectionSignedInOnOtherProfile = 4,

  kMaxValue = kNoSelectionSignedInOnOtherProfile,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/signin/enums.xml:AccountPreviewSelectionReason)

// Result of evaluating the heuristic to select the preferred account for
// sign-in promo.
struct AccountPreviewSelectionResult {
  // The computed preference for the selected account, or std::nullopt if no
  // account was selected.
  std::optional<AccountPreviewService::AccountPreviewPreference> preference;

  // The GaiaId of the selected account, or std::nullopt if none.
  std::optional<GaiaId> selected_account;

  // The reason why this account was selected.
  AccountPreviewSelectionReason selection_reason =
      AccountPreviewSelectionReason::kNoSelection;

  // Calculated sync data scores for evaluated accounts when `selection_reason`
  // is `kSyncDataScore`, mapped by GaiaId. Empty if score computation was not
  // performed (e.g. Priority 1 or 2 matched).
  base::flat_map<GaiaId, int> account_scores;
};

// Evaluates the heuristic across all candidate accounts in the profile to
// select the preferred account when offering signed-out users to sign in.
// The first account in the list (`accounts[0]`) must be the default account
// (i.e. the candidate account that would be promoted by default in the absence
// of account previews, as determined by
// `signin::GetAccountsInDefaultOrder()`).
//
// Priorities:
// 1. If the default account is not a regular account, it is selected.
// 2. If an AGA (external app primary) account exists, it is selected.
// 3. Otherwise, compare sync data between all regular accounts. Select the best
//    account. Ties are broken in favor of the earlier account in the list
//    (favoring the default account).
//
// If the selected preferred account is already signed in on another profile
// (`is_signed_in_on_other_profile`), it is disregarded and no account is
// selected (`kNoSelectionSignedInOnOtherProfile`).
//
// Returns a result with `preference = std::nullopt` and
// `selected_account = std::nullopt` if no valid candidate is found or
// `accounts` is empty.
AccountPreviewSelectionResult ComputePreferredAccountForSignin(
    base::span<const AccountPreviewHeuristicContext> accounts);

// Outcomes of evaluating the heuristic to select a secondary account for
// account switching promo.
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
//
// LINT.IfChange(AccountSwitchingSelectionOutcome)
enum class AccountSwitchingSelectionOutcome {
  // Promo would be shown: Primary account has a low base score (0 to 2), and
  // the best secondary account exceeds `primary_score`.
  kWouldShowLowPrimaryScore = 0,
  // Promo would be shown: Primary account has a medium base score (3 to 5), and
  // the best secondary account exceeds `2 * primary_score`.
  kWouldShowDoubledPrimaryScore = 1,
  // Promo would not be shown: Primary account has a base score < 6, but the
  // best secondary account does not meet the required score threshold.
  kWouldNotShowSecondaryDoesNotMeetThreshold = 2,
  // Promo would not be shown: Primary account base score is >= 6 (cutoff).
  kWouldNotShowPrimaryExceedsUpperLimit = 3,
  // Promo would not be shown: Primary account is not a regular account
  // (managed or child).
  kWouldNotShowNonRegularPrimaryAccount = 4,
  // Promo would not be shown: No regular secondary account is available to
  // switch to (all secondary accounts are managed or child).
  kWouldNotShowNoRegularSecondaryAccount = 5,
  // Promo would not be shown: Primary account is an external app primary (AGA)
  // account.
  kWouldNotShowExternalAppPrimaryAccount = 6,
  // Promo would not be shown: Preconditions not met (fewer than 2 accounts).
  kWouldNotShowNotEnoughAccounts = 7,
  // Promo would not be shown: No primary account exists.
  kWouldNotShowNoPrimaryAccount = 8,
  // Promo would not be shown: No regular secondary account is signed in to
  // another device (`has_other_devices()` is false).
  kWouldNotShowNoSecondaryWithOtherDevices = 9,
  // Promo would not be shown: Preview data is missing (e.g. fetch failed) for
  // the primary account.
  kWouldNotShowPrimaryMissingPreviewData = 10,
  // Promo would not be shown: Preview data is missing (e.g. fetch failed) for
  // all regular secondary accounts.
  kWouldNotShowSecondaryMissingPreviewData = 11,
  // Promo would not be shown: Primary account is signed in to another device
  // (`has_other_devices()` is true).
  kWouldNotShowPrimaryHasOtherDevices = 12,
  // Promo would not be shown: The best secondary account is already signed in
  // on another profile.
  kWouldNotShowSecondarySignedInOnOtherProfile = 13,

  kMaxValue = kWouldNotShowSecondarySignedInOnOtherProfile,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/signin/enums.xml:AccountSwitchingSelectionOutcome)

// Result of evaluating the heuristic to select a secondary account for
// switching promo.
struct AccountSwitchingSelectionResult {
  // The computed preference for the selected switching account (if an account
  // was selected).
  std::optional<AccountPreviewService::AccountPreviewPreference> preference;

  // The GaiaId of the selected switching account, or std::nullopt if none.
  std::optional<GaiaId> selected_account;

  // The outcome of the switching selection evaluation.
  AccountSwitchingSelectionOutcome outcome =
      AccountSwitchingSelectionOutcome::kWouldNotShowNotEnoughAccounts;
};

// Evaluates the heuristic across all candidate accounts in the profile to
// select a secondary account with more interesting data when offering signed-in
// users to switch accounts.
// `accounts` should be in the platform's default order (as returned by
// `signin::GetAccountsInDefaultOrder()`), where `accounts[0]` is the primary
// account if one exists.
//
// Evaluation order (the first matching condition determines `outcome`):
// 1. A primary account must exist (`accounts[0].is_primary`) -> otherwise
//    `kWouldNotShowNoPrimaryAccount`.
// 2. At least 2 accounts must exist -> otherwise
//    `kWouldNotShowNotEnoughAccounts`.
// 3. Primary account must be a regular account -> otherwise
//    `kWouldNotShowNonRegularPrimaryAccount`.
// 4. Primary account must not be an external app primary (AGA) account ->
//    otherwise `kWouldNotShowExternalAppPrimaryAccount`.
// 5. Primary account must have preview data -> otherwise
//    `kWouldNotShowPrimaryMissingPreviewData`.
// 6. Primary account must not be signed in to another device -> otherwise
//    `kWouldNotShowPrimaryHasOtherDevices`.
// 7. At least one regular secondary account must exist -> otherwise
//    `kWouldNotShowNoRegularSecondaryAccount`.
// 8. At least one regular secondary account must have preview data -> otherwise
//    `kWouldNotShowSecondaryMissingPreviewData`.
// 9. At least one regular secondary account must be signed in to another
//    device -> otherwise `kWouldNotShowNoSecondaryWithOtherDevices`.
// 10. Primary account score must be below 6 -> otherwise
//     `kWouldNotShowPrimaryExceedsUpperLimit`.
// 11. Compare the highest-scoring cross-device regular secondary account (X)
//     against the primary account score (Y):
//     - For Y in {0, 2}: requires X > Y (`kWouldShowLowPrimaryScore`).
//     - For Y in {3, 5}: requires X > 2 * Y (`kWouldShowDoubledPrimaryScore`).
//     - Otherwise, `kWouldNotShowSecondaryDoesNotMeetThreshold`.
// 12. If the winning secondary account is already signed in on another profile
//     (`is_signed_in_on_other_profile`), disregard it and return
//     `kWouldNotShowSecondarySignedInOnOtherProfile`.
AccountSwitchingSelectionResult ComputeAccountSwitchingSelection(
    base::span<const AccountPreviewHeuristicContext> accounts);

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
// Computes the GaiaId of the best cross-device secondary account for switching
// analysis. Uses the same selection rules as
// `ComputeAccountSwitchingSelection()` except that non-regular primary status
// is allowed and the primary account's sync data score is not compared (neither
// the primary score upper limit nor secondary score margin thresholds apply, so
// a cross-device secondary is still returned even when the primary has a higher
// sync data score):
// 1. A primary account must exist (`accounts[0].is_primary`) with at least 2
//    accounts in `accounts`.
// 2. Primary must have preview data and must not be signed in to another
//    device.
// 3. Selects the highest-scoring regular secondary account with preview data
//    that is signed in to another device (ties broken by order in `accounts`).
// 4. Returns `std::nullopt` if the winning secondary is already signed in on
//    another profile.
std::optional<GaiaId> ComputeBestCrossDeviceAccount(
    base::span<const AccountPreviewHeuristicContext> accounts);
#endif

}  // namespace signin

#endif  // COMPONENTS_SIGNIN_PUBLIC_BROWSER_ACCOUNT_PREVIEW_ACCOUNT_PREVIEW_HEURISTIC_H_
