// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_SIGNIN_PUBLIC_BROWSER_GOOGLE_WEB_ACCOUNT_ALIGNMENT_RECORDER_H_
#define COMPONENTS_SIGNIN_PUBLIC_BROWSER_GOOGLE_WEB_ACCOUNT_ALIGNMENT_RECORDER_H_

#include <memory>
#include <optional>

#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "base/time/time.h"
#include "components/signin/core/browser/account_preview_data_service.h"
#include "components/signin/public/base/signin_buildflags.h"
#include "components/signin/public/base/signin_prefs.h"
#include "components/signin/public/identity_manager/identity_manager.h"

static_assert(BUILDFLAG(ENABLE_DICE_SUPPORT));

class GaiaId;
class GURL;
class PrefRegistrySimple;
class PrefService;

namespace metrics {
class ProfileMetricsService;
}  // namespace metrics

namespace signin {

class PersistentRepeatingTimer;

// Which signed-in account had the most active UTC days on Google domain URLs
// over the last 28 days.
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(GoogleWebMostActiveAccount)
enum class GoogleWebMostActiveAccount {
  kNoUsage = 0,
  kPrimaryAccount = 1,
  kSwitchingCandidate = 2,
  kOtherAccount = 3,
  kMaxValue = kOtherAccount,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/signin/enums.xml:GoogleWebMostActiveAccount)

// Tracks active UTC days per Google account on Google domain HTTPS URLs over a
// rolling 28-day window to inform account switching decisions. Stores coarse
// per-day bitmasks locally in `SigninPrefs` (per account) and profile prefs
// (for unparameterized non-Search signal coverage), and emits daily aggregate
// UMA histograms via `ProfileMetricsService`.
class GoogleWebAccountAlignmentRecorder : public IdentityManager::Observer {
 public:
  // Maximum time to wait for an in-flight `AccountPreviewDataService` batch
  // refresh (e.g., a cold-startup periodic refresh that clears the stored
  // switching candidate pref while fetching) before emitting daily UMA without
  // a switching candidate.
  static constexpr base::TimeDelta kSwitchingCandidateFetchTimeout =
      base::Seconds(30);

  // `account_preview_data_service` may be null when the preview service is
  // unavailable. `before_emit_callback` is invoked right before daily metrics
  // are emitted (when a primary account is signed in) so embedders can sweep
  // currently visible tabs.
  GoogleWebAccountAlignmentRecorder(
      PrefService& pref_service,
      IdentityManager& identity_manager,
      AccountPreviewDataService* account_preview_data_service,
      const metrics::ProfileMetricsService& profile_metrics_service,
      base::RepeatingClosure before_emit_callback = base::DoNothing());

  GoogleWebAccountAlignmentRecorder(const GoogleWebAccountAlignmentRecorder&) =
      delete;
  GoogleWebAccountAlignmentRecorder& operator=(
      const GoogleWebAccountAlignmentRecorder&) = delete;

  ~GoogleWebAccountAlignmentRecorder() override;

  static void RegisterProfilePrefs(PrefRegistrySimple* registry);

  void RecordUrlInteraction(const GURL& url);

  int GetActiveDaysLast28Days(const GaiaId& gaia_id) const;

  int GetUnparameterizedNonSearchActiveDaysLast28Days() const;

  void Shutdown();

 private:
  struct AlignmentSnapshot {
    GoogleWebMostActiveAccount most_active_account =
        GoogleWebMostActiveAccount::kNoUsage;
    int primary_active_days = 0;
    std::optional<int> switching_candidate_active_days;
    int unparameterized_non_search_active_days = 0;
  };

  // IdentityManager::Observer:
  void OnPrimaryAccountChanged(
      const PrimaryAccountChangeEvent& event_details) override;
  void OnRefreshTokensLoaded() override;
  void OnIdentityManagerShutdown(IdentityManager* identity_manager) override;

  void MaybeStartDailyMetricsTimer();
  void StopDailyMetricsTimer();
  int GetActiveDaysLast28Days(const GaiaId& gaia_id, base::Time now) const;
  int GetUnparameterizedNonSearchActiveDaysLast28Days(base::Time now) const;
  void RecordAccountActiveDay(const GaiaId& gaia_id, base::Time now);
  void RecordUnparameterizedActiveDay(base::Time now);
  AlignmentSnapshot BuildAlignmentSnapshot(
      base::Time now,
      std::optional<AccountPreviewDataService::AccountPreviewPreference>
          switching_candidate) const;
  void EmitDailyMetrics();
  void OnSwitchingCandidateReadyForEmission(
      std::optional<AccountPreviewDataService::AccountPreviewPreference>
          switching_candidate);

  const raw_ref<PrefService> pref_service_;
  SigninPrefs signin_prefs_;
  const raw_ref<IdentityManager> identity_manager_;
  raw_ptr<AccountPreviewDataService> account_preview_data_service_;
  const raw_ref<const metrics::ProfileMetricsService> profile_metrics_service_;
  base::RepeatingClosure before_emit_callback_;

  base::ScopedObservation<IdentityManager, IdentityManager::Observer>
      identity_manager_observation_{this};

  std::unique_ptr<PersistentRepeatingTimer> daily_metrics_timer_;
  base::WeakPtrFactory<GoogleWebAccountAlignmentRecorder> weak_ptr_factory_{
      this};
};

}  // namespace signin

#endif  // COMPONENTS_SIGNIN_PUBLIC_BROWSER_GOOGLE_WEB_ACCOUNT_ALIGNMENT_RECORDER_H_
