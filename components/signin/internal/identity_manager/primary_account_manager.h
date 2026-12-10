// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
//
// The PrimaryAccountManager encapsulates some functionality tracking
// which account is the primary one.
//
// **NOTE** on semantics of PrimaryAccountManager:
//
// Once a signin is successful, the username becomes "established" and will not
// be cleared until a SignOut operation is performed (persists across
// restarts). Until that happens, the primary account manager can still be used
// to refresh credentials, but changing the username is not permitted.
//
// On ChromeOS signout is not possible, so that functionality is if-def'd out on
// that platform.

#ifndef COMPONENTS_SIGNIN_INTERNAL_IDENTITY_MANAGER_PRIMARY_ACCOUNT_MANAGER_H_
#define COMPONENTS_SIGNIN_INTERNAL_IDENTITY_MANAGER_PRIMARY_ACCOUNT_MANAGER_H_

#include <optional>
#include <string>
#include <utility>
#include <variant>

#include "base/feature_list.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/observer_list.h"
#include "base/observer_list_types.h"
#include "base/scoped_observation.h"
#include "build/build_config.h"
#include "components/signin/internal/identity_manager/profile_oauth2_token_service_observer.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/base/signin_buildflags.h"
#include "components/signin/public/base/signin_client.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/primary_account_change_event.h"

class AccountTrackerService;
class PrefRegistrySimple;
class ProfileOAuth2TokenService;

namespace metrics {
class ProfileMetricsService;
}  // namespace metrics

namespace signin_metrics {
enum class ProfileSignout;
}  // namespace signin_metrics

class PrimaryAccountManager : public ProfileOAuth2TokenServiceObserver {
 public:
  class Observer : public base::CheckedObserver {
   public:
    // Called when there is a change in the primary account or in the consent
    // level for the primary account.
    virtual void OnPrimaryAccountChanged(
        const signin::PrimaryAccountChangeEvent& event_details) = 0;

#if BUILDFLAG(IS_IOS)
    // Called once the batch of primary account changes ended.
    // This method is also called for each single primary account event, when
    // there is no batch.
    // See `StartBatchOfPrimaryAccountChanges()`.
    virtual void OnEndBatchOfPrimaryAccountChanges() = 0;
#endif  // BUILDFLAG(IS_IOS)
  };

  // Used to remove accounts from the token service and the account tracker.
  enum class RemoveAccountsOption {
#if !BUILDFLAG(IS_ANDROID)
    // Do not remove accounts.
    kKeepAllAccounts = 0,
#endif  // !BUILDFLAG(IS_ANDROID)
    // Remove all the accounts.
    kRemoveAllAccounts = 1,
    // Remove the primary account, but keep the accounts in the
    // `IdentityManager`.
    kKeepAllAccountsAndClearPrimary = 2,
  };

  // Enum for histogram 'Signin.PAMInitialize.PrimaryAccountInfoState'.
  //
  // These values are persisted to logs. Entries should not be renumbered and
  // numeric values should never be reused.
  //
  // LINT.IfChange(InitializeAccountInfoState)
  enum class InitializeAccountInfoState {
    kAccountInfoAvailable = 0,
    kEmptyAccountInfo_RestoreFailedNotSyncConsented = 1,
    kEmptyAccountInfo_RestoreFailedNoLastSyncGaiaId = 2,
    kEmptyAccountInfo_RestoreFailedNoLastSyncEmail = 3,
    kEmptyAccountInfo_RestoreFailedAccountIdDontMatch = 4,
    // kEmptyAccountInfo_RestoreFailedAsRestoreFeatureIsDisabled = 5, // no
    // longer used, related feature flag has been removed
    kEmptyAccountInfo_RestoreSuccessFromLastSyncInfo = 6,
    kMaxValue = kEmptyAccountInfo_RestoreSuccessFromLastSyncInfo,
  };
  // LINT.ThenChange(//tools/metrics/histograms/metadata/signin/enums.xml:PAMInitializePrimaryAccountInfoState)

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  // LINT.IfChange(ExplicitSigninDatatypeMigrationState)
  // Enum for histogram 'Signin.ExplicitSigninDatatypeMigration'.
  //
  // These values are persisted to logs. Entries should not be renumbered and
  // numeric values should never be reused.
  enum class ExplicitSigninDatatypeMigrationState {
    kSignedIn = 0,  // Baseline.
    kSignedInWithExplicitBookmarks = 1,
    kSignedInWithExplicitExtensions = 2,

    kMaxValue = kSignedInWithExplicitExtensions,
  };
  // LINT.ThenChange(//tools/metrics/histograms/metadata/signin/enums.xml:ExplicitSigninDatatypeMigrationState)
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

  PrimaryAccountManager(
      SigninClient* client,
      ProfileOAuth2TokenService* token_service,
      AccountTrackerService* account_tracker_service,
      metrics::ProfileMetricsService* profile_metrics_service);

  PrimaryAccountManager(const PrimaryAccountManager&) = delete;
  PrimaryAccountManager& operator=(const PrimaryAccountManager&) = delete;

  ~PrimaryAccountManager() override;

  // Registers per-profile prefs.
  static void RegisterProfilePrefs(PrefRegistrySimple* registry);

  // Registers per-install prefs.
  static void RegisterPrefs(PrefRegistrySimple* registry);

  // Returns whether the user's primary account is available. If consent is
  // |ConsentLevel::kSync| then true implies that the user has blessed this
  // account for sync.
  bool HasPrimaryAccount(signin::ConsentLevel consent_level) const;

  // Provides access to the core information of the user's primary account.
  // The primary account may or may not be blessed with the sync consent.
  // Returns an empty struct if no such info is available, either because there
  // is no primary account yet or because the user signed out or the |consent|
  // level required |ConsentLevel::kSync| was not granted.
  // Returns a non-empty struct if the primary account exists and was granted
  // the required consent level.
  CoreAccountInfo GetPrimaryAccountInfo(
      signin::ConsentLevel consent_level) const;

  // Provides access to the account ID of the user's primary account. Simple
  // convenience wrapper over GetPrimaryAccountInfo().account_id.
  CoreAccountId GetPrimaryAccountId(signin::ConsentLevel consent_level) const;

  // Sets the primary account with the required consent level. Changing the
  // primary account to a different account without clearing it first via
  // `ClearPrimaryAccount()` or `RemovePrimaryAccountButKeepTokens()` is not
  // allowed. Upgrading an existing primary account from
  // `ConsentLevel::kSignin` to `ConsentLevel::kSync` is permitted.
  // `prefs_committed_callback` is called once the primary account preferences
  // are written to the persistent storage.
  void SetPrimaryAccountInfo(
      const CoreAccountInfo& account_info,
      signin::ConsentLevel consent_level,
      signin_metrics::AccessPoint access_point,
      base::OnceClosure prefs_committed_callback = base::NullCallback());

  // Updates the primary account information from AccountTrackerService.
  void UpdatePrimaryAccountInfo();

  // Signout API surfaces (not supported on ChromeOS, where signout is not
  // permitted).
#if !BUILDFLAG(IS_CHROMEOS)
  // Clears the primary account, erasing all keys associated with the primary
  // account (also cancels all auth in progress).
  // It removes all accounts from the identity manager by revoking all refresh
  // tokens.
  void ClearPrimaryAccount(
      signin_metrics::ProfileSignout signout_source_metric);
  // Clears the primary account, erasing all keys associated with the primary
  // account (also cancels all auth in progress).
  // It keeps all accounts in the identity manager.
  void RemovePrimaryAccountButKeepTokens(
      signin_metrics::ProfileSignout signout_source_metric);

#endif  // !BUILDFLAG(IS_CHROMEOS)

#if !BUILDFLAG(IS_ANDROID)
  // Rovokes the sync consent but leaves the primary account and the rest of
  // the accounts untouched.
  void RevokeSyncConsent(signin_metrics::ProfileSignout signout_source_metric);
#endif  // !BUILDFLAG(IS_ANDROID)

  // Returns true while `OnPrimaryAccountChanged()` notifications are being
  // dispatched to the `SigninClient` and observers. The primary account state
  // must not be mutated during that time, as it would cause nested
  // notifications and observers would see inconsistent states.
  bool IsCallingPrimaryAccountObservers() const;

#if BUILDFLAG(IS_IOS)
  // Returns whether a batch of primary account changes is in progress.
  // Note: Primary account change batching is intended to be used for account
  // switching only (a sign-out followed by a sign-in to a different account),
  // and metrics recording relies on this assumption.
  // See `StartBatchOfPrimaryAccountChanges()` and
  // `Observer::OnEndBatchOfPrimaryAccountChanges()`.
  bool IsBatchOfPrimaryAccountChangesInProgress() const;

  // Starts a batch of primary account changes.
  // `OnEndBatchOfPrimaryAccountChanges()` is not sent on
  // `OnPrimaryAccountChanged()` while the batch is running, and is sent when
  // the returned `ScopedClosureRunner` is destructed.
  // Note: This method is intended to be used for account switching only (a
  // sign-out followed by a sign-in to a different account). Metrics recording
  // relies on this assumption, so do not use it for other purposes without
  // updating metrics recording (e.g. by passing a batching reason).
  // See `Observer::OnEndBatchOfPrimaryAccountChanges()`.
  base::ScopedClosureRunner StartBatchOfPrimaryAccountChanges();
#endif  // BUILDFLAG(IS_IOS)

  // Adds and removes observers.
  void AddObserver(Observer* observer);
  void RemoveObserver(Observer* observer);

 private:
  class ScopedPrefCommit;

  // The primary account information. The account may or may not be consented
  // for Sync.
  struct PrimaryAccount {
    const CoreAccountInfo account_info;
    const bool consented_to_sync;
    PrimaryAccount(const CoreAccountInfo& account_info, bool consented_to_sync);
  };

  // Prepares the primary account and consented preferences before loading them.
  void PrepareToLoadPrefs();

  // Returns the primary account info to be used during initialization. If the
  // primary account info is not available in the account tracker service, then
  // it attempts to restore.
  std::pair<CoreAccountInfo, InitializeAccountInfoState>
  GetOrRestorePrimaryAccountInfoOnInitialize(const std::string& pref_account_id,
                                             bool pref_consented_to_sync);

  // Sets the primary account id, when the user has consented to sync.
  // If the user has consented for sync with the same account, then this method
  // is a no-op.
  // It is forbidden to call this method if the user has already consented for
  // sync  with a different account (this method will DCHECK in that case).
  // |account_id| must not be empty.
  void SetSyncPrimaryAccountInternal(const CoreAccountInfo& account_info,
                                     ScopedPrefCommit& scoped_pref_commit);

  // Sets |primary_account_info_| and updates the associated preferences.
  void SetPrimaryAccountInternal(const CoreAccountInfo& account_info,
                                 bool consented_to_sync,
                                 ScopedPrefCommit& scoped_pref_commit);

  // Starts the sign out process.
  void StartSignOut(signin_metrics::ProfileSignout signout_source_metric,
                    RemoveAccountsOption remove_option);

  // The sign out process which is started by SigninClient::PreSignOut()
  void OnSignoutDecisionReached(
      signin_metrics::ProfileSignout signout_source_metric,
      RemoveAccountsOption remove_option,
      SigninClient::SignoutDecision signout_decision);

  // Returns the current state of the primary account.
  signin::PrimaryAccountChangeEvent::State GetPrimaryAccountState() const;

  // Fires OnPrimaryAccountChanged() notifications on all observers.
  void FirePrimaryAccountChanged(
      const signin::PrimaryAccountChangeEvent::State& previous_state,
      std::variant<signin_metrics::AccessPoint, signin_metrics::ProfileSignout>
          event_source,
      ScopedPrefCommit& scoped_pref_commit);

  // ProfileOAuth2TokenServiceObserver:
  void OnRefreshTokensLoaded() override;

  // Sets the values for various sign-in prefs based on the sign-in access point
  // and feature enabled states.
  void SetExplicitBrowserSigninPrefs(
      const signin::PrimaryAccountChangeEvent& event_details,
      ScopedPrefCommit& scoped_pref_commit);

  // Returns the primary account. Crashes if it is called before the primary
  // account was initialized.
  const PrimaryAccount& GetPrimaryAccount() const;

#if BUILDFLAG(IS_IOS)
  // Stops the batch of primary account changes. Can only be called by
  // `StartBatchOfPrimaryAccountChanges()`. Only one batch of primary account
  // changes can be started at the same time.
  void BatchOfPrimaryAccountChangesDone();

  // Triggers `OnEndBatchOfPrimaryAccountChanges()` events. A batch of primary
  // account changes should not be in progress when calling this method.
  void FireOnEndBatchOfPrimaryAccountChanges();
#endif  // BUILDFLAG(IS_IOS)

  // The SigninClient instance associated with this object. Must outlive this
  // object.
  raw_ptr<SigninClient> client_;

  // The ProfileOAuth2TokenService instance associated with this object. Must
  // outlive this object.
  raw_ptr<ProfileOAuth2TokenService> token_service_ = nullptr;

  // The AccountTrackerService instance associated with this object. Must
  // outlive this object.
  raw_ptr<AccountTrackerService> account_tracker_service_ = nullptr;

  // Allows per profile metrics to be recorded. Should be used to record metrics
  // of interest instead of regular `base::Uma*()` methods. Must outlive this
  // object.
  raw_ref<metrics::ProfileMetricsService> profile_metrics_service_;

  // The primary account information. The account may or may not be consented
  // for Sync.
  // Must be kept in sync with prefs. Use SetPrimaryAccountInternal() to change
  // this field.
  std::optional<PrimaryAccount> primary_account_;

  // `true` while `OnPrimaryAccountChanged()` notifications are being
  // dispatched. See `IsCallingPrimaryAccountObservers()`.
  bool is_calling_primary_account_observers_ = false;

#if BUILDFLAG(IS_IOS)
  // `true` if there is a batch of primary account changes (an account switch)
  // in progress. See `StartBatchOfPrimaryAccountChanges()`.
  bool batch_of_primary_account_changes_in_progress_ = false;

  // TODO(crbug.com/484371187): Investigate if reentrancy can be removed.
  base::ObserverList<
      Observer,
      false,
      base::ObserverListReentrancyPolicy::kAllowReentrancyUntriaged>
      observers_;
#else
  base::ObserverList<Observer> observers_;
#endif
  base::ScopedObservation<ProfileOAuth2TokenService,
                          ProfileOAuth2TokenServiceObserver>
      token_service_observation_{this};

#if BUILDFLAG(IS_IOS)
  base::WeakPtrFactory<PrimaryAccountManager> weak_factory_{this};
#endif  // BUILDFLAG(IS_IOS)
};

#endif  // COMPONENTS_SIGNIN_INTERNAL_IDENTITY_MANAGER_PRIMARY_ACCOUNT_MANAGER_H_
