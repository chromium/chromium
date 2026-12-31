// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_SIGNIN_PUBLIC_BROWSER_ACCOUNT_PREVIEW_ACCOUNT_PREVIEW_METRICS_RECORDER_H_
#define COMPONENTS_SIGNIN_PUBLIC_BROWSER_ACCOUNT_PREVIEW_ACCOUNT_PREVIEW_METRICS_RECORDER_H_

#include <optional>
#include <string_view>

#include "base/containers/span.h"
#include "base/memory/raw_ref.h"
#include "components/signin/public/base/signin_metrics.h"
#include "components/signin/public/base/signin_prefs.h"
#include "google_apis/gaia/gaia_id.h"

class PrefService;
struct CoreAccountInfo;

namespace metrics {
class ProfileMetricsService;
}

namespace signin {

class IdentityManager;
struct AccountPreviewData;
struct AccountPreviewHeuristicContext;
struct AccountPreviewSelectionResult;
struct AccountSwitchingSelectionResult;

class AccountPreviewMetricsRecorder {
 public:
  // How the new primary account compares to the selection heuristic's
  // recommended ("blessed") account. Used as a histogram suffix.
  enum class BlessedAccountStatus {
    kBlessedAccount,
    kOtherAccountWithBlessedAvailable,
    kNoBlessedAccount,
    kSingleAccount,
  };

  // Daily state of a profile relative to the account preview heuristics'
  // recommended ("blessed") account.
  // These values are persisted to logs. Entries should not be renumbered and
  // numeric values should never be reused.
  //
  // LINT.IfChange(BlessedAccountDailyState)
  enum class BlessedAccountDailyState {
    kSingleAccount = 0,
    kNoBlessedAccount = 1,
    kBlessedAccount = 2,
    kOtherAccountWithBlessedAvailable = 3,
    // Recorded for SignedIn profiles only, when the switching heuristic would
    // offer an account switching promo.
    kOtherAccountWithSwitchingEligible = 4,
    // Preview data is missing for a regular account of a multi-account
    // profile (e.g. after a failed fetch), so the heuristics are unreliable.
    kIncompleteData = 5,
    // Recorded for SignedIn profiles only, when the primary account of a
    // multi-account profile is in a persistent auth error and cannot be
    // fetched.
    kPrimaryAccountInAuthError = 6,

    kMaxValue = kPrimaryAccountInAuthError,
  };
  // LINT.ThenChange(//tools/metrics/histograms/metadata/signin/enums.xml:BlessedAccountDailyState)

  AccountPreviewMetricsRecorder(
      PrefService& pref_service,
      const IdentityManager& identity_manager,
      const metrics::ProfileMetricsService& profile_metrics_service);

  AccountPreviewMetricsRecorder(const AccountPreviewMetricsRecorder&) = delete;
  AccountPreviewMetricsRecorder& operator=(
      const AccountPreviewMetricsRecorder&) = delete;

  ~AccountPreviewMetricsRecorder();

  void RecordMetrics(const GaiaId& gaia_id, const AccountPreviewData& data);

  void RecordSelectionHeuristicResult(
      base::span<const AccountPreviewHeuristicContext> accounts,
      const AccountPreviewSelectionResult& selection_result);

  void RecordSwitchingHeuristicResult(
      const AccountSwitchingSelectionResult& switching_result);

  // Records `access_point` in Signin.BlessedAccount.SigninStatus.{Status}.
  void RecordBlessedAccountStatus(
      BlessedAccountStatus status,
      signin_metrics::AccessPoint access_point) const;

  // Records Signin.BlessedAccount.DailyState.{SignedIn,SignedOut} at most once
  // per day when `contexts` is non-empty.
  void RecordDailyBlessedAccountState(
      base::span<const AccountPreviewHeuristicContext> contexts,
      const AccountPreviewSelectionResult& selection_result,
      const AccountSwitchingSelectionResult& switching_result);

 private:
  // Records Signin.SelectionHeuristicScore.IsPrimaryDifferentFromPreferred
  // with `reason_suffix` and `count_suffix`, if `primary_account` is set.
  void RecordIsPrimaryDifferentFromPreferred(
      const CoreAccountInfo& primary_account,
      const GaiaId& preferred_gaia_id,
      std::string_view reason_suffix,
      std::string_view count_suffix);

  raw_ref<PrefService> pref_service_;
  SigninPrefs signin_prefs_;
  raw_ref<const IdentityManager> identity_manager_;
  raw_ref<const metrics::ProfileMetricsService> profile_metrics_service_;
};

}  // namespace signin

#endif  // COMPONENTS_SIGNIN_PUBLIC_BROWSER_ACCOUNT_PREVIEW_ACCOUNT_PREVIEW_METRICS_RECORDER_H_
