// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_SIGNIN_PUBLIC_BROWSER_ACCOUNT_PREVIEW_ACCOUNT_PREVIEW_SERVICE_IMPL_H_
#define COMPONENTS_SIGNIN_PUBLIC_BROWSER_ACCOUNT_PREVIEW_ACCOUNT_PREVIEW_SERVICE_IMPL_H_

#include <memory>
#include <optional>
#include <vector>

#include "base/containers/span.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "base/time/time.h"
#include "base/version_info/channel.h"
#include "build/build_config.h"
#include "components/prefs/pref_change_registrar.h"
#include "components/signin/public/base/signin_buildflags.h"
#include "components/signin/public/base/wait_for_network_callback_helper.h"
#include "components/signin/public/browser/account_preview/account_preview_heuristic.h"
#include "components/signin/public/browser/account_preview/account_preview_metrics_recorder.h"
#include "components/signin/public/browser/account_preview/account_preview_service.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "google_apis/gaia/gaia_id.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_map.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_set.h"

class PrefService;
class SigninClient;

namespace network {
class SharedURLLoaderFactory;
}

namespace syncer {
class SyncService;
}

namespace signin {

class PersistentRepeatingTimer;
class AccountPreviewDataFetcher;

// Concrete implementation of AccountPreviewService.
class AccountPreviewServiceImpl : public AccountPreviewService,
                                  public IdentityManager::Observer {
 public:
  // LINT.IfChange(FetchTriggerCause)
  enum class FetchTriggerCause {
    kPeriodicRefresh = 0,
    kRefreshTokenUpdated = 1,
    kRefreshTokenRemoved = 2,
    kRefreshTokenInvalidated = 3,
    kExternalAppAccountUpdated = 4,
    kPrimaryAccountSet = 5,
    kPrimaryAccountCleared = 6,
    kPreferredAccountMissingForAsyncFetch = 7,
    kMaxValue = kPreferredAccountMissingForAsyncFetch,
  };
  // LINT.ThenChange(//tools/metrics/histograms/metadata/signin/enums.xml:AccountPreviewFetchTriggerCause)

  // These values are persisted to logs. Entries should not be renumbered and
  // numeric values should never be reused.
  //
  // LINT.IfChange(AsyncPreferredAccountResult)
  enum class AsyncPreferredAccountResult {
    kCached = 0,
    kFetchedWithResult = 1,
    kFetchedWithoutResult = 2,
    kTimeout = 3,
    kCancelled = 4,
    kMaxValue = kCancelled,
  };
  // LINT.ThenChange(//tools/metrics/histograms/metadata/signin/enums.xml:AccountPreviewAsyncPreferredAccountResult)

  static constexpr base::TimeDelta kPeriodicRefreshInterval = base::Hours(24);

  AccountPreviewServiceImpl(
      SigninClient* signin_client,
      IdentityManager* identity_manager,
      syncer::SyncService* sync_service,
      PrefService* local_state,
      PrefService* profile_prefs,
      scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory,
      std::unique_ptr<WaitForNetworkCallbackHelper> network_delay_helper,
      version_info::Channel channel,
      const metrics::ProfileMetricsService* profile_metrics_service);

  AccountPreviewServiceImpl(const AccountPreviewServiceImpl&) = delete;
  AccountPreviewServiceImpl& operator=(const AccountPreviewServiceImpl&) =
      delete;

  ~AccountPreviewServiceImpl() override;

  // AccountPreviewService implementation:
  std::optional<AccountPreviewPreference> GetPreferredAccountForSignin()
      const override;
  std::optional<AccountPreviewPreference> GetPreferredAccountForSwitching()
      const override;
  void GetPreferredAccountForSwitchingWhenReady(
      base::OnceCallback<void(std::optional<AccountPreviewPreference>)>
          callback,
      base::TimeDelta timeout) override;
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  void GetBestCrossDeviceAccountWhenReady(
      base::OnceCallback<void(std::optional<GaiaId>)> callback,
      base::TimeDelta timeout) override;
#endif
  void GetPreviewPreferenceForAccount(
      const GaiaId& gaia_id,
      base::OnceCallback<void(std::optional<AccountPreviewPreference>)>
          callback) override;
  void GetPreviewDataForAccount(
      const GaiaId& gaia_id,
      base::OnceCallback<void(std::optional<AccountPreviewData>)> callback)
      override;
#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
  void GetPreferredAccountForSigninAsync(
      base::OnceCallback<void(std::optional<AccountPreviewPreference>)>
          callback,
      base::TimeDelta timeout) override;
#endif

  // Retrieves the cached preview data. Exposed specifically for testing.
  // Note: This may not be available if the browser restarted and no fetch has
  // happened, which may wait until the timer is activated.
  std::optional<AccountPreviewData> GetAccountPreviewData(
      const GaiaId& gaia_id) const;

#if BUILDFLAG(IS_ANDROID)
  void UpdateExternalAppAccount(
      const std::optional<std::string>& email) override;

  std::optional<GaiaId> GetExternalAppAccountForTesting() const;
#endif

  bool HasActiveFetcherForTesting(const GaiaId& gaia_id) const;
  AccountPreviewDataFetcher* GetFetcherForTesting(const GaiaId& gaia_id) const;

  bool IsRateLimitedForTesting() const { return IsRateLimited(); }

  void SetFetchCompleteCallbackForTesting(base::OnceClosure callback);
  void SetAllDataAvailableCallbackForTesting(base::OnceClosure callback);

  // IdentityManager::Observer implementation:
  void OnPrimaryAccountChanged(
      const PrimaryAccountChangeEvent& event_details) override;
  void OnRefreshTokenUpdatedForAccount(
      const CoreAccountInfo& account_info) override;
  void OnRefreshTokenRemovedForAccount(
      const CoreAccountId& account_id) override;
  void OnRefreshTokensLoaded() override;
  void OnErrorStateOfRefreshTokenUpdatedForAccount(
      const CoreAccountInfo& account_info,
      const GoogleServiceAuthError& error,
      signin_metrics::SourceForRefreshTokenOperation token_operation_source)
      override;
  void OnIdentityManagerShutdown(IdentityManager* identity_manager) override;

 private:
  bool IsRateLimited() const;
  bool IsBatchFetchInProgress() const;
  void RefreshAllAccountPreviewData();
  void EnsureAllAccountsFetched(FetchTriggerCause cause);
  void FetchAccountPreviewData(const GaiaId& gaia_id);
  void StartFetch(const GaiaId& gaia_id);
  void MaybePreconnectSockets();
  void OnSingleFetchCompleted(const GaiaId& gaia_id,
                              std::optional<AccountPreviewData> data,
                              bool hit_429);
  std::vector<CoreAccountInfo> GetAccountsWithValidRefreshTokens() const;
  void RefreshAccountIdToGaiaIdMapping();
  bool HaveAccountsMutatedSinceLastFetch(
      const std::vector<CoreAccountInfo>& accounts) const;
  void RecordAccountsUsedForLastFetch();
  void OnAllFetchesCompleted(bool should_reset_periodic_timer);
  void OnAllAccountsFetchCanceled();
  void FinalizeAllAccountsFetch(bool fetch_completed);
  bool IsSigninAllowed() const;
  void OnSigninAllowedPrefChanged();
  void CreateAndStartRepeatingTimer();
  void ResetTimer();
  std::vector<AccountPreviewHeuristicContext> GetHeuristicContexts() const;
  AccountPreviewSelectionResult ComputeAndStorePreferredAccount(
      base::span<const AccountPreviewHeuristicContext> contexts);
  AccountSwitchingSelectionResult ComputeAndStoreSwitchingAccount(
      base::span<const AccountPreviewHeuristicContext> contexts);

  // Records blessed account status for a newly set primary account. Must run
  // before the preferred account is recomputed.
  void MaybeRecordBlessedAccountStatus(
      const PrimaryAccountChangeEvent& event_details);

  std::optional<CoreAccountId> GetValidAccountIdForSingleRequest(
      const GaiaId& gaia_id) const;
  std::optional<AccountPreviewPreference>
  FindMatchingStoredPreviewPreferenceForAccount(const GaiaId& gaia_id) const;
  void EnqueueSinglePreviewDataRequest(
      const CoreAccountId& account_id,
      const GaiaId& gaia_id,
      base::OnceCallback<void(std::optional<AccountPreviewData>)> callback);

  void NotifyBatchBarrierOnFetchCompleted(const GaiaId& gaia_id);
  void MaybeNotifySinglePendingRequests(const GaiaId& gaia_id);
  void ClearAllSinglePendingRequests();

  // Clears in-memory cache, in-flight fetchers, stored preferred account
  // pref for `gaia_id`, and `account_id` from mapping. May trigger a batch
  // fetch request if `gaia_id` was the preferred account.
  void ProcessAccountRemoval(const CoreAccountId& account_id,
                             const GaiaId& gaia_id,
                             FetchTriggerCause trigger_cause);

  void ClearMemoryData();
  void ClearStoredResults();
  void ClearAllDataAndResults();

  std::optional<AccountPreviewPreference> ReadPreferredAccountFromPrefs() const;
  // Writing `std::nullopt` as `preference` clears the pref.
  void WritePreferredAccountToPrefs(
      std::optional<AccountPreviewPreference> preference);
  std::optional<AccountPreviewPreference> ReadSwitchingAccountFromPrefs() const;
  // Writing `std::nullopt` as `preference` clears the pref.
  void WriteSwitchingAccountToPrefs(
      std::optional<AccountPreviewPreference> preference);
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  std::optional<GaiaId> ReadBestCrossDeviceAccountFromPrefs() const;
  // Writing `std::nullopt` as `gaia_id` clears the pref.
  void WriteBestCrossDeviceAccountToPrefs(std::optional<GaiaId> gaia_id);
#endif

#if BUILDFLAG(IS_ANDROID)
  std::optional<GaiaId> ReadExternalAppAccountFromPrefs() const;
  void WriteExternalAppAccountToPrefs(const GaiaId& gaia_id,
                                      base::Time timestamp);
  void ClearExternalAppAccount();
  void CleanUpExternalAppAccountIfExpired();
  void CleanUpExternalAppAccountIfNotOnDevice();
#endif

  raw_ptr<SigninClient> signin_client_ = nullptr;
  raw_ptr<IdentityManager> identity_manager_ = nullptr;
  raw_ptr<syncer::SyncService> sync_service_ = nullptr;
  raw_ptr<PrefService> local_state_ = nullptr;
  raw_ptr<PrefService> profile_prefs_ = nullptr;
  scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory_;
  std::unique_ptr<WaitForNetworkCallbackHelper> network_delay_helper_;
  const version_info::Channel channel_;
  AccountPreviewMetricsRecorder metrics_recorder_;

  std::unique_ptr<PersistentRepeatingTimer> repeating_timer_;
  base::OnceClosure deferred_fetch_on_loaded_tokens_callback_;
#if BUILDFLAG(IS_ANDROID)
  base::OnceClosure deferred_external_app_account_update_callback_;
#endif

  base::OnceClosure fetch_complete_callback_for_testing_;
  base::OnceClosure all_data_available_callback_for_testing_;

  absl::flat_hash_map<GaiaId, AccountPreviewData, GaiaId::Hash> cached_data_;
  absl::flat_hash_map<GaiaId,
                      std::unique_ptr<AccountPreviewDataFetcher>,
                      GaiaId::Hash>
      active_fetchers_;
  // Used to track single account requests - originating from
  // `GetPreviewDataForAccount()` or `GetPreviewPreferenceForAccount()`.
  absl::flat_hash_map<
      GaiaId,
      std::vector<base::OnceCallback<void(std::optional<AccountPreviewData>)>>,
      GaiaId::Hash>
      single_pending_requests_;
  // Used to track batch requests - originating from any source that requires
  // to compute the overall preferred account.
  absl::flat_hash_set<GaiaId, GaiaId::Hash> batch_gaia_ids_;
  base::RepeatingClosure all_accounts_fetched_barrier_;

  // Mapping used to look up gaia_id based on account_id, used when an account
  // is removed.
  absl::flat_hash_map<CoreAccountId, GaiaId> account_id_to_gaia_id_;

  // True if `OnPrimaryAccountChanged()` was called with `kSet` before the
  // primary account refresh token was available.
  bool waiting_for_primary_account_token_ = false;

  PrefChangeRegistrar pref_change_registrar_;
#if BUILDFLAG(IS_IOS)
  PrefChangeRegistrar local_state_pref_change_registrar_;
#endif
  base::ScopedObservation<IdentityManager, IdentityManager::Observer>
      identity_manager_observation_{this};

  struct PendingPreferenceRequest;

  void OnPendingSwitchingAccountRequestTimedOut(
      PendingPreferenceRequest* request);
  void ResolvePendingSwitchingAccountRequests(
      std::optional<AccountPreviewPreference> preference);
  // Requests originating from `GetPreferredAccountForSwitchingWhenReady()` that
  // wait for an in-flight batch fetch to finish computing the switching
  // account.
  std::vector<std::unique_ptr<PendingPreferenceRequest>>
      pending_switching_account_requests_;

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  struct PendingBestCrossDeviceAccountRequest;

  void OnPendingBestCrossDeviceAccountRequestTimedOut(
      PendingBestCrossDeviceAccountRequest* request);
  void ResolvePendingBestCrossDeviceAccountRequests(
      std::optional<GaiaId> gaia_id);
  // Requests originating from `GetBestCrossDeviceAccountWhenReady()` that wait
  // for an in-flight batch fetch to finish computing the best cross-device
  // account.
  std::vector<std::unique_ptr<PendingBestCrossDeviceAccountRequest>>
      pending_best_cross_device_account_requests_;
#endif

#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
  // Called when a preferred account request times out.
  void OnPendingPreferredAccountRequestTimedOut(
      PendingPreferenceRequest* request);
  void ResolvePendingPreferredAccountRequests(
      std::optional<AccountPreviewPreference> preference,
      AsyncPreferredAccountResult result);
  // Requests originating from `GetPreferredAccountForSigninAsync()` that
  // wait for the preferred account computation to complete.
  std::vector<std::unique_ptr<PendingPreferenceRequest>>
      pending_preferred_account_requests_;
#endif

  base::WeakPtrFactory<AccountPreviewServiceImpl> weak_ptr_factory_{this};
};

}  // namespace signin

#endif  // COMPONENTS_SIGNIN_PUBLIC_BROWSER_ACCOUNT_PREVIEW_ACCOUNT_PREVIEW_SERVICE_IMPL_H_
