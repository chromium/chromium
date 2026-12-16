// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/sync/service/sync_session_durations_metrics_recorder.h"

#include <string>

#include "base/check.h"
#include "base/check_deref.h"
#include "base/feature_list.h"
#include "base/logging.h"
#include "base/metrics/histogram_functions.h"
#include "base/notreached.h"
#include "base/time/time.h"
#include "components/metrics/profile_metrics_service.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/identity_manager/accounts_in_cookie_jar_info.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/sync/base/features.h"
#include "components/sync/service/sync_service.h"

namespace syncer {

namespace {

base::TimeDelta SubtractInactiveTime(base::TimeDelta total_length,
                                     base::TimeDelta inactive_time) {
  // Subtract any time the user was inactive from our session length. If this
  // ends up giving the session negative length, which can happen if the feature
  // state changed after the user became inactive, log the length as 0.
  base::TimeDelta session_length = total_length - inactive_time;
  if (session_length.is_negative()) {
    session_length = base::TimeDelta();
  }
  return session_length;
}

void LogDuration(const std::string& histogram_suffix,
                 base::TimeDelta session_length,
                 metrics::ProfileMetricsService& profile_metrics_service) {
  DVLOG(1) << "Logging Session.TotalDuration*." << histogram_suffix << " of "
           << session_length;
  // Log the 1-day long session duration histograms.
  profile_metrics_service.UmaHistogramCustomTimes(
      "Session.TotalDurationMax1Day." + histogram_suffix, session_length,
      base::Milliseconds(1), base::Hours(24), 50);

  // Log the legacy 1-hour long histogram.
  // TODO(crbug.com/40859574): Remove these histograms once they are no
  // longer used to generate the sign-in and sync usage dashboards.
  base::UmaHistogramLongTimes("Session.TotalDuration." + histogram_suffix,
                              session_length);
}

}  // namespace

SyncSessionDurationsMetricsRecorder::SyncSessionDurationsMetricsRecorder(
    SyncService* sync_service,
    signin::IdentityManager* identity_manager,
    metrics::ProfileMetricsService* profile_metrics_service)
    : sync_service_(sync_service),
      identity_manager_(identity_manager),
      history_sync_recorder_(sync_service, profile_metrics_service),
      profile_metrics_service_(CHECK_DEREF(profile_metrics_service)) {
  // `sync_service` can be null if sync is disabled by a command line flag.
  if (sync_service_) {
    sync_observation_.Observe(sync_service_.get());
  }
  identity_manager_observation_.Observe(identity_manager_.get());

  // Since this is created after the profile itself is created, we need to
  // handle the initial state.
  signin_status_ = DetermineBrowserSigninStatus();
  sync_status_ = DetermineSyncStatus();

  // Check if we already know the signed in cookies. This will trigger a fetch
  // if we don't have them yet.
  signin::AccountsInCookieJarInfo accounts_in_cookie_jar_info =
      identity_manager_->GetAccountsInCookieJar();
  if (accounts_in_cookie_jar_info.AreAccountsFresh()) {
    OnAccountsInCookieUpdated(accounts_in_cookie_jar_info,
                              GoogleServiceAuthError::AuthErrorNone());
  }

  DVLOG(1) << "Ready to track Session.TotalDuration metrics";
}

SyncSessionDurationsMetricsRecorder::~SyncSessionDurationsMetricsRecorder() {
  DCHECK(!total_session_timer_) << "Missing a call to OnSessionEnded().";
  sync_observation_.Reset();
  DCHECK(identity_manager_observation_.IsObserving());
  identity_manager_observation_.Reset();
}

SyncSessionDurationsMetricsRecorder::SigninStatus
SyncSessionDurationsMetricsRecorder::GetSigninStatus() const {
  return ToSigninStatus(signin_status_);
}

bool SyncSessionDurationsMetricsRecorder::IsSyncing() const {
  return signin_status_ == InternalSigninStatus::kSignedIn &&
         sync_status_ == FeatureState::ON;
}

void SyncSessionDurationsMetricsRecorder::OnSessionStarted(
    base::TimeTicks session_start) {
  DVLOG(1) << "Session start";
  total_session_timer_.emplace();
  signin_session_timer_.emplace();
  sync_account_session_timer_.emplace();

  history_sync_recorder_.OnSessionStarted();
}

void SyncSessionDurationsMetricsRecorder::OnSessionEnded(
    base::TimeDelta session_length) {
  DVLOG(1) << "Session end";

  history_sync_recorder_.OnSessionEnded(session_length);

  if (!total_session_timer_) {
    // If there was no active session, just ignore this call.
    return;
  }

  if (session_length.is_zero()) {
    // During Profile teardown, this method is called with a `session_length`
    // of zero.
    session_length = total_session_timer_->Elapsed();
  }

  base::TimeDelta total_session_time = total_session_timer_->Elapsed();
  base::TimeDelta signin_session_time = signin_session_timer_->Elapsed();
  base::TimeDelta sync_account_session_time_ =
      sync_account_session_timer_->Elapsed();
  total_session_timer_.reset();
  signin_session_timer_.reset();
  sync_account_session_timer_.reset();

  base::TimeDelta total_inactivity_time = total_session_time - session_length;
  LogSigninDuration(
      SubtractInactiveTime(signin_session_time, total_inactivity_time));
  LogSyncAndAccountDuration(
      SubtractInactiveTime(sync_account_session_time_, total_inactivity_time));
}

void SyncSessionDurationsMetricsRecorder::OnAccountsInCookieUpdated(
    const signin::AccountsInCookieJarInfo& accounts_in_cookie_jar_info,
    const GoogleServiceAuthError& error) {
  DVLOG(1) << "Cookie state change. accounts: "
           << accounts_in_cookie_jar_info
                  .GetPotentiallyInvalidSignedInAccounts()
                  .size()
           << " fresh: " << accounts_in_cookie_jar_info.AreAccountsFresh()
           << " err: " << error.ToString();

  if (error.state() != GoogleServiceAuthError::NONE) {
    // Return early if there's an error. This should only happen if there's an
    // actual error getting the account list. If there are any auth errors with
    // the tokens, those accounts will be moved to signed out accounts in
    // AccountsInCookieJarInfo.
    return;
  }

  DCHECK(accounts_in_cookie_jar_info.AreAccountsFresh());
  FeatureState new_cookie_signin_status =
      DetermineCookieSigninStatus(accounts_in_cookie_jar_info);
  if (cookie_signin_status_ != FeatureState::UNKNOWN &&
      new_cookie_signin_status != cookie_signin_status_ &&
      signin_session_timer_) {
    LogSigninDuration(signin_session_timer_->Elapsed());
    signin_session_timer_.emplace();
  }
  cookie_signin_status_ = new_cookie_signin_status;
}

void SyncSessionDurationsMetricsRecorder::OnIdentityManagerShutdown(
    signin::IdentityManager* identity_manager) {
  CHECK_EQ(identity_manager, identity_manager_);
  identity_manager_observation_.Reset();
}

void SyncSessionDurationsMetricsRecorder::OnStateChanged(SyncService* sync) {
  DVLOG(1) << "Sync state change";
  HandleSyncAndAccountChange();
}

void SyncSessionDurationsMetricsRecorder::OnSyncShutdown(SyncService* sync) {
  // Unreachable, since the service owning this instance is Shutdown() before
  // the SyncService.
  NOTREACHED();
}

void SyncSessionDurationsMetricsRecorder::OnPrimaryAccountChanged(
    const signin::PrimaryAccountChangeEvent& event) {
  DVLOG(1) << __func__;
  HandleSyncAndAccountChange();
}

void SyncSessionDurationsMetricsRecorder::OnRefreshTokenUpdatedForAccount(
    const CoreAccountInfo& account_info) {
  DVLOG(1) << __func__;
  HandleSyncAndAccountChange();
}

void SyncSessionDurationsMetricsRecorder::OnRefreshTokenRemovedForAccount(
    const CoreAccountId& account_id) {
  DVLOG(1) << __func__;
  HandleSyncAndAccountChange();
}

void SyncSessionDurationsMetricsRecorder::OnRefreshTokensLoaded() {
  DVLOG(1) << __func__;
  HandleSyncAndAccountChange();
}

void SyncSessionDurationsMetricsRecorder::
    OnErrorStateOfRefreshTokenUpdatedForAccount(
        const CoreAccountInfo& account_info,
        const GoogleServiceAuthError& error,
        signin_metrics::SourceForRefreshTokenOperation token_operation_source) {
  DVLOG(1) << __func__;
  HandleSyncAndAccountChange();
}

bool SyncSessionDurationsMetricsRecorder::ShouldLogUpdate(
    FeatureState new_sync_status,
    InternalSigninStatus new_signin_status) const {
  bool sync_status_changed = new_sync_status != sync_status_;
  bool signin_status_changed = new_signin_status != signin_status_;
  bool status_changed = sync_status_changed || signin_status_changed;
  // Do not log transitions out of an unknown state, so startup time while the
  // sync engine or refresh tokens load is attributed to the resolved state
  // (rather than resetting `sync_account_session_timer_`).
  bool was_unknown = sync_status_ == FeatureState::UNKNOWN ||
                     signin_status_ == InternalSigninStatus::kTokensNotLoaded;
  return sync_account_session_timer_ && status_changed && !was_unknown;
}

void SyncSessionDurationsMetricsRecorder::UpdateSyncAndAccountStatus(
    FeatureState new_sync_status,
    InternalSigninStatus new_signin_status) {
  DVLOG(1) << "UpdateSyncAndAccountStatus:" << " new_sync_status: "
           << static_cast<int>(new_sync_status)
           << " new_signin_status: " << static_cast<int>(new_signin_status);

  if (ShouldLogUpdate(new_sync_status, new_signin_status)) {
    LogSyncAndAccountDuration(sync_account_session_timer_->Elapsed());
    sync_account_session_timer_.emplace();
  }
  sync_status_ = new_sync_status;
  signin_status_ = new_signin_status;
}

void SyncSessionDurationsMetricsRecorder::HandleSyncAndAccountChange() {
  UpdateSyncAndAccountStatus(DetermineSyncStatus(),
                             DetermineBrowserSigninStatus());
}

// static
SyncSessionDurationsMetricsRecorder::SigninStatus
SyncSessionDurationsMetricsRecorder::ToSigninStatus(
    InternalSigninStatus status) {
  switch (status) {
    case InternalSigninStatus::kSignedIn:
      return SigninStatus::kSignedIn;
    case InternalSigninStatus::kSignedInWithError:
      return SigninStatus::kSignedInWithError;
    case InternalSigninStatus::kSignedOut:
      return SigninStatus::kSignedOut;
    case InternalSigninStatus::kTokensNotLoaded:
      CHECK(base::FeatureList::IsEnabled(
          kSyncSessionDurationsWaitForRefreshTokens));
      return SigninStatus::kSignedIn;
  }
}

// static
constexpr int SyncSessionDurationsMetricsRecorder::GetFeatureStates(
    SigninStatus signin_status,
    FeatureState sync_status) {
  return 100 * static_cast<int>(signin_status) + static_cast<int>(sync_status);
}

void SyncSessionDurationsMetricsRecorder::LogSigninDuration(
    base::TimeDelta session_length) {
  FeatureState cookie_status_to_log = cookie_signin_status_;
  if (cookie_status_to_log == FeatureState::UNKNOWN) {
    base::UmaHistogramLongTimes(
        "Signin.SessionWithCookieSigninStatusUnknown.Duration", session_length);
    // Compute the cookie signin status even if the accounts in the cookie jar
    // are stale. This ensures that we log the last known cookie signin status
    // for short-lived sessions.
    cookie_status_to_log = DetermineCookieSigninStatus(
        identity_manager_->GetCachedAccountsInCookieJar());
  }

  switch (cookie_status_to_log) {
    case FeatureState::ON:
      LogDuration("WithAccount", session_length,
                  profile_metrics_service_.get());
      break;
    case FeatureState::OFF:
      LogDuration("WithoutAccount", session_length,
                  profile_metrics_service_.get());
      break;
    case FeatureState::UNKNOWN:
      NOTREACHED() << "cookie_status_to_log should be ON or OFF.";
  }
}

void SyncSessionDurationsMetricsRecorder::LogSyncAndAccountDuration(
    base::TimeDelta session_length) {
  const SigninStatus signin_status_to_log = ToSigninStatus(signin_status_);
  switch (GetFeatureStates(signin_status_to_log, sync_status_)) {
    case GetFeatureStates(SigninStatus::kSignedIn, FeatureState::ON):
      LogDuration("OptedInToSyncWithAccount", session_length,
                  profile_metrics_service_.get());
      break;
    case GetFeatureStates(SigninStatus::kSignedIn, FeatureState::UNKNOWN):
      // Sync engine not initialized yet, default to it being off.
      [[fallthrough]];
    case GetFeatureStates(SigninStatus::kSignedIn, FeatureState::OFF):
      LogDuration("NotOptedInToSyncWithAccount", session_length,
                  profile_metrics_service_.get());
      break;
    case GetFeatureStates(SigninStatus::kSignedInWithError, FeatureState::ON):
      LogDuration("OptedInToSyncWithoutAccount", session_length,
                  profile_metrics_service_.get());
      break;
    case GetFeatureStates(SigninStatus::kSignedInWithError,
                          FeatureState::UNKNOWN):
      // Sync engine not initialized yet, default to it being off.
    case GetFeatureStates(SigninStatus::kSignedInWithError, FeatureState::OFF):
      LogDuration("NotOptedInToSyncWithAccountInAuthError", session_length,
                  profile_metrics_service_.get());
      break;
    case GetFeatureStates(SigninStatus::kSignedOut, FeatureState::UNKNOWN):
      // Sync engine not initialized yet, default to it being off.
    case GetFeatureStates(SigninStatus::kSignedOut, FeatureState::OFF):
      LogDuration("NotOptedInToSyncWithoutAccount", session_length,
                  profile_metrics_service_.get());
      break;
    case GetFeatureStates(SigninStatus::kSignedOut, FeatureState::ON):
      // This state cannot happen in production, but does happen in tests.
      break;
    default:
      NOTREACHED() << "Unexpected feature states: "
                   << GetFeatureStates(signin_status_to_log, sync_status_);
  }
}

SyncSessionDurationsMetricsRecorder::FeatureState
SyncSessionDurationsMetricsRecorder::DetermineCookieSigninStatus(
    const signin::AccountsInCookieJarInfo& accounts_in_cookie_jar_info) const {
  return accounts_in_cookie_jar_info.GetPotentiallyInvalidSignedInAccounts()
                 .empty()
             ? FeatureState::OFF
             : FeatureState::ON;
}

SyncSessionDurationsMetricsRecorder::InternalSigninStatus
SyncSessionDurationsMetricsRecorder::DetermineBrowserSigninStatus() const {
  if (!identity_manager_->HasPrimaryAccount(signin::ConsentLevel::kSignin)) {
    return InternalSigninStatus::kSignedOut;
  }

  if (!identity_manager_->AreRefreshTokensLoaded() &&
      base::FeatureList::IsEnabled(kSyncSessionDurationsWaitForRefreshTokens)) {
    return InternalSigninStatus::kTokensNotLoaded;
  }

  CoreAccountId primary_account_id =
      identity_manager_->GetPrimaryAccountId(signin::ConsentLevel::kSignin);
  return (identity_manager_->HasAccountWithRefreshToken(primary_account_id) &&
          !identity_manager_->HasAccountWithRefreshTokenInPersistentErrorState(
              primary_account_id))
             ? InternalSigninStatus::kSignedIn
             : InternalSigninStatus::kSignedInWithError;
}

SyncSessionDurationsMetricsRecorder::FeatureState
SyncSessionDurationsMetricsRecorder::DetermineSyncStatus() const {
  // TODO(crbug.com/40066949): Simplify once kSync becomes unreachable or is
  // deleted from the codebase. See ConsentLevel::kSync documentation for
  // details.
  if (!sync_service_ || !sync_service_->CanSyncFeatureStart()) {
    return FeatureState::OFF;
  }

  if (sync_service_->GetTransportState() ==
      SyncService::TransportState::PAUSED) {
    // Sync is considered to be ON even when paused.
    return FeatureState::ON;
  }

  if (sync_service_->IsSyncFeatureActive() &&
      sync_service_->HasCompletedSyncCycle()) {
    return FeatureState::ON;
  }

  // This branch corresponds to the case when the sync engine is initializing.
  //
  // The sync state may already be set to ON/OFF if updated previously. Return
  // the current sync status.
  //
  // Note: It is possible for `sync_status_` to be ON/OFF at this point. This
  // corresponds to sync state transitions that can happen if a turns sync on
  // or off. For example if during browser startup there is no signed-in user,
  /// then `sync_state_` is OFF. When the user turns on Sync, the sync state
  // is essentially unknown for a while - the current implementation keeps
  // previous `sync_state_`.
  return sync_status_;
}

}  // namespace syncer
