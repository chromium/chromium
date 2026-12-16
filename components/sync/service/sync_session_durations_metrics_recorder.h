// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_SYNC_SERVICE_SYNC_SESSION_DURATIONS_METRICS_RECORDER_H_
#define COMPONENTS_SYNC_SERVICE_SYNC_SESSION_DURATIONS_METRICS_RECORDER_H_

#include <memory>
#include <optional>

#include "base/memory/raw_ptr.h"
#include "base/scoped_observation.h"
#include "base/timer/elapsed_timer.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/sync/service/history_sync_session_durations_metrics_recorder.h"
#include "components/sync/service/sync_service.h"
#include "components/sync/service/sync_service_observer.h"

namespace metrics {
class ProfileMetricsService;
}

namespace syncer {

// Tracks the active browsing time that the user spends signed in and/or syncing
// as fraction of their total browsing time.
class SyncSessionDurationsMetricsRecorder
    : public syncer::SyncServiceObserver,
      public signin::IdentityManager::Observer {
 public:
  enum class SigninStatus { kSignedIn, kSignedInWithError, kSignedOut };

  // Callers must ensure that the parameters outlive this object.
  SyncSessionDurationsMetricsRecorder(
      SyncService* sync_service,
      signin::IdentityManager* identity_manager,
      metrics::ProfileMetricsService* profile_metrics_service);

  SyncSessionDurationsMetricsRecorder(
      const SyncSessionDurationsMetricsRecorder&) = delete;
  SyncSessionDurationsMetricsRecorder& operator=(
      const SyncSessionDurationsMetricsRecorder&) = delete;

  ~SyncSessionDurationsMetricsRecorder() override;

  // Returns whether the user is signed in. When
  // `kSyncSessionDurationsWaitForRefreshTokens` is enabled and a primary
  // account exists whose refresh tokens have not finished loading yet, defaults
  // to `SigninStatus::kSignedIn`.
  SigninStatus GetSigninStatus() const;

  // Returns whether the user is syncing.
  // Note: this is not the same as `sync_status_`.
  // `sync_status_` says ON (kind of like saying "yes, syncing") even if
  // syncing is paused because the user signed out (i.e., the account is in an
  // error state).  IsSyncing() returns false in those cases.
  bool IsSyncing() const;

  // Informs this service that a session started at `session_start` time.
  void OnSessionStarted(base::TimeTicks session_start);
  void OnSessionEnded(base::TimeDelta session_length);

  // syncer::SyncServiceObserver:
  void OnStateChanged(syncer::SyncService* sync) override;
  void OnSyncShutdown(syncer::SyncService* sync) override;

  // IdentityManager::Observer:
  void OnPrimaryAccountChanged(
      const signin::PrimaryAccountChangeEvent& event) override;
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
  void OnAccountsInCookieUpdated(
      const signin::AccountsInCookieJarInfo& accounts_in_cookie_jar_info,
      const GoogleServiceAuthError& error) override;
  void OnIdentityManagerShutdown(
      signin::IdentityManager* identity_manager) override;

 private:
  // The state the feature is in. The state starts as UNKNOWN. After it moves
  // out of UNKNOWN, it can alternate between OFF and ON.
  enum class FeatureState { UNKNOWN, OFF, ON };

  // Internal browser sign-in state. Same as `SigninStatus` with an extra state
  // `kTokensNotLoaded` for a primary account whose refresh tokens have not
  // finished loading yet.
  enum class InternalSigninStatus {
    kTokensNotLoaded,
    kSignedIn,
    kSignedInWithError,
    kSignedOut,
  };

  // Translates `InternalSigninStatus` to `SigninStatus`.
  static SigninStatus ToSigninStatus(InternalSigninStatus status);

  // Helper function for pattern matching on the product of two enums.
  static constexpr int GetFeatureStates(SigninStatus signin_status,
                                        FeatureState sync_status);

  void LogSigninDuration(base::TimeDelta session_length);

  void LogSyncAndAccountDuration(base::TimeDelta session_length);

  bool ShouldLogUpdate(FeatureState new_sync_status,
                       InternalSigninStatus new_signin_status) const;

  void UpdateSyncAndAccountStatus(FeatureState new_sync_status,
                                  InternalSigninStatus new_signin_status);

  void HandleSyncAndAccountChange();

  // Determines the cookie signin status.
  FeatureState DetermineCookieSigninStatus(
      const signin::AccountsInCookieJarInfo& accounts_in_cookie_jar_info) const;

  // Determines the internal browser signin status.
  InternalSigninStatus DetermineBrowserSigninStatus() const;

  // Determines the sync status.
  FeatureState DetermineSyncStatus() const;

  const raw_ptr<SyncService> sync_service_;
  const raw_ptr<signin::IdentityManager> identity_manager_;

  HistorySyncSessionDurationsMetricsRecorder history_sync_recorder_;

  base::ScopedObservation<syncer::SyncService, syncer::SyncServiceObserver>
      sync_observation_{this};
  base::ScopedObservation<signin::IdentityManager,
                          signin::IdentityManager::Observer>
      identity_manager_observation_{this};

  // Tracks the elapsed active session time while the browser is open. The timer
  // is absent if there's no active session.
  std::optional<base::ElapsedTimer> total_session_timer_;

  // Whether there is a signed in account in Gaia cookies.
  FeatureState cookie_signin_status_ = FeatureState::UNKNOWN;
  // Tracks the elapsed active session time in the current signin status. The
  // timer is absent if there's no active session.
  std::optional<base::ElapsedTimer> signin_session_timer_;

  // Whether Chrome currently has a primary account and whether its refresh
  // token is loaded and valid.
  InternalSigninStatus signin_status_ = InternalSigninStatus::kTokensNotLoaded;
  // Whether or not sync is currently active. Sync is considered to be ON even
  // when paused.
  FeatureState sync_status_ = FeatureState::UNKNOWN;
  // Tracks the elapsed active session time in the current sync and account
  // status. The timer is absent if there's no active session.
  std::optional<base::ElapsedTimer> sync_account_session_timer_;

  const base::raw_ref<metrics::ProfileMetricsService> profile_metrics_service_;
};

}  // namespace syncer

#endif  // COMPONENTS_SYNC_SERVICE_SYNC_SESSION_DURATIONS_METRICS_RECORDER_H_
