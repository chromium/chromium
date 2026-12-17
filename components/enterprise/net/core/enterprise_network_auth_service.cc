// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/enterprise/net/core/enterprise_network_auth_service.h"

#include <map>
#include <string_view>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/logging.h"
#include "base/metrics/histogram_functions.h"
#include "base/notreached.h"
#include "base/time/time.h"
#include "components/enterprise/browser/identifiers/profile_id_service.h"
#include "components/enterprise/net/core/auth_scope_metadata.h"
#include "components/enterprise/net/core/features.h"
#include "components/enterprise/net/core/proxy_bypass_url_loader_factory.h"
#include "components/enterprise/net/core/utils.h"
#include "components/prefs/pref_service.h"
#include "components/signin/public/identity_manager/access_token_fetcher.h"
#include "components/signin/public/identity_manager/access_token_info.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/account_managed_status_finder.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/tribool.h"
#include "google_apis/gaia/core_account_id.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "url/gurl.h"

namespace enterprise_net {

namespace {

// Maps a GoogleServiceAuthError to the corresponding TokenFetchError.
// Retriable cases are marked as kTransientError, while permanent failures
// return their specific enum state.
TokenFetchError GoogleServiceAuthErrorToTokenFetchError(
    const GoogleServiceAuthError& error) {
  switch (error.state()) {
    case GoogleServiceAuthError::CONNECTION_FAILED:
    case GoogleServiceAuthError::SERVICE_UNAVAILABLE:
      return TokenFetchError::kTransientError;
    case GoogleServiceAuthError::ACCOUNT_NOT_FOUND:
      return TokenFetchError::kNoPrimaryAccount;
    case GoogleServiceAuthError::INVALID_GAIA_CREDENTIALS:
      return TokenFetchError::kInvalidCredentials;
    case GoogleServiceAuthError::REQUEST_CANCELED:
      return TokenFetchError::kCanceled;
    default:
      return TokenFetchError::kAuthError;
  }
}

// Helper to record Enterprise.NetworkAuth.TokenFetch* histogram metrics and run
// the result callback from a single centralized location.
void RecordResultAndRunCallback(
    EnterpriseNetworkAuthService::AccessTokenCallback callback,
    AccessTokenResult result,
    base::TimeTicks start_time) {
  TokenFetchError error_for_metrics =
      result.has_value() ? kNoErrorForMetrics : result.error();
  base::UmaHistogramEnumeration("Enterprise.NetworkAuth.TokenFetchError",
                                error_for_metrics);
  base::UmaHistogramMediumTimes(
      result.has_value() ? "Enterprise.NetworkAuth.TokenFetchLatency.Success"
                         : "Enterprise.NetworkAuth.TokenFetchLatency.Failure",
      base::TimeTicks::Now() - start_time);
  std::move(callback).Run(std::move(result));
}

void CancelPendingTokenFetchCallbacks(
    std::vector<std::pair<EnterpriseNetworkAuthService::AccessTokenCallback,
                          base::TimeTicks>> canceled) {
  for (auto& [callback, start_time] : canceled) {
    RecordResultAndRunCallback(std::move(callback),
                               base::unexpected(TokenFetchError::kCanceled),
                               start_time);
  }
}

// Creates an immediate-mode `AccessTokenFetcher` for `account_id`, using
// `url_loader_factory` when supplied or `IdentityManager`'s default factory
// when null (platforms without a custom `GetURLLoaderFactoryCallback`).
std::unique_ptr<signin::AccessTokenFetcher> CreateAccessTokenFetcher(
    signin::IdentityManager* identity_manager,
    const CoreAccountId& account_id,
    signin::OAuthConsumerId consumer_id,
    scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory,
    signin::AccessTokenFetcher::TokenCallback callback) {
  if (url_loader_factory) {
    return identity_manager->CreateAccessTokenFetcherForAccount(
        account_id, consumer_id, std::move(url_loader_factory),
        std::move(callback), signin::AccessTokenFetcher::Mode::kImmediate);
  }
  return identity_manager->CreateAccessTokenFetcherForAccount(
      account_id, consumer_id, std::move(callback),
      signin::AccessTokenFetcher::Mode::kImmediate);
}

}  // namespace

std::string_view TokenFetchErrorToString(TokenFetchError error) {
  switch (error) {
    case TokenFetchError::kNoPrimaryAccount:
      return "no_primary_account";
    case TokenFetchError::kUnmanagedUser:
      return "unmanaged_user";
    case TokenFetchError::kUnsupportedScope:
      return "unsupported_scope";
    case TokenFetchError::kInvalidCredentials:
      return "invalid_credentials";
    case TokenFetchError::kTransientError:
      return "transient_error";
    case TokenFetchError::kAuthError:
      return "auth_error";
    case TokenFetchError::kCanceled:
      return "canceled";
    case TokenFetchError::kInapplicableServer:
      return "inapplicable_server";
    case TokenFetchError::kTimeout:
      return "timeout";
  }
}

EnterpriseNetworkAuthService::PendingManagedStatusCheck::
    PendingManagedStatusCheck() = default;
EnterpriseNetworkAuthService::PendingManagedStatusCheck::
    PendingManagedStatusCheck(
        std::unique_ptr<signin::AccountManagedStatusFinder> finder,
        signin::OAuthConsumerId consumer_id,
        AccessTokenCallback callback,
        base::TimeTicks start_time)
    : finder(std::move(finder)),
      consumer_id(consumer_id),
      callback(std::move(callback)),
      start_time(start_time) {}
EnterpriseNetworkAuthService::PendingManagedStatusCheck::
    PendingManagedStatusCheck(PendingManagedStatusCheck&&) noexcept = default;
EnterpriseNetworkAuthService::PendingManagedStatusCheck&
EnterpriseNetworkAuthService::PendingManagedStatusCheck::operator=(
    PendingManagedStatusCheck&&) noexcept = default;
EnterpriseNetworkAuthService::PendingManagedStatusCheck::
    ~PendingManagedStatusCheck() = default;

EnterpriseNetworkAuthService::PendingTokenFetch::PendingTokenFetch() = default;
EnterpriseNetworkAuthService::PendingTokenFetch::PendingTokenFetch(
    std::unique_ptr<signin::AccessTokenFetcher> fetcher,
    CoreAccountId account_id,
    AccessTokenCallback callback,
    base::TimeTicks start_time)
    : fetcher(std::move(fetcher)),
      account_id(std::move(account_id)),
      callback(std::move(callback)),
      start_time(start_time) {}
EnterpriseNetworkAuthService::PendingTokenFetch::~PendingTokenFetch() = default;

EnterpriseNetworkAuthService::EnterpriseNetworkAuthService()
    : channel_(version_info::Channel::UNKNOWN) {}

EnterpriseNetworkAuthService::EnterpriseNetworkAuthService(
    signin::IdentityManager* identity_manager,
    PrefService* pref_service,
    enterprise::ProfileIdService* profile_id_service,
    version_info::Channel channel,
    GetURLLoaderFactoryCallback url_loader_factory_callback,
    bool is_isolated_mode)
    : identity_manager_(identity_manager),
      pref_service_(pref_service),
      profile_id_service_(profile_id_service),
      channel_(channel),
      url_loader_factory_callback_(std::move(url_loader_factory_callback)),
      is_isolated_mode_(is_isolated_mode) {
  CHECK(identity_manager_);
  CHECK(pref_service_);
  CHECK(profile_id_service_);
  if (identity_manager_->AreRefreshTokensLoaded()) {
    primary_account_in_persistent_error_ = HasPrimaryAccountPersistentError();
  }
  identity_manager_observation_.Observe(identity_manager_);
}

EnterpriseNetworkAuthService::~EnterpriseNetworkAuthService() = default;

bool EnterpriseNetworkAuthService::HasPrimaryAccountPersistentError() const {
  if (!identity_manager_) {
    return false;
  }
  const CoreAccountId primary_account_id =
      identity_manager_->GetPrimaryAccountId(signin::ConsentLevel::kSignin);
  return !primary_account_id.empty() &&
         identity_manager_->HasAccountWithRefreshTokenInPersistentErrorState(
             primary_account_id);
}

void EnterpriseNetworkAuthService::AddObserver(Observer* observer) {
  observers_.AddObserver(observer);
}

void EnterpriseNetworkAuthService::RemoveObserver(Observer* observer) {
  observers_.RemoveObserver(observer);
}

void EnterpriseNetworkAuthService::OnPrimaryAccountChanged(
    const signin::PrimaryAccountChangeEvent& event_details) {
  if (event_details.GetEventTypeFor(signin::ConsentLevel::kSignin) ==
      signin::PrimaryAccountChangeEvent::Type::kNone) {
    return;
  }
  primary_account_in_persistent_error_ =
      identity_manager_->AreRefreshTokensLoaded() &&
      HasPrimaryAccountPersistentError();
  managed_status_timed_out_account_id_.reset();
  // Detach and destroy pending fetchers before notifying observers so old
  // fetches cannot complete against the new account, while invoking their
  // cancellation callbacks after observers enter account-flush state (so
  // canceled PvD fetchers do not trigger premature unpauses or duplicate
  // flushes, and synchronous post-flush refreshes stay untouched).
  PendingTokenFetchCallbacks canceled = TakePendingTokenFetchCallbacks();
  base::WeakPtr<EnterpriseNetworkAuthService> weak_this =
      weak_factory_.GetWeakPtr();
  for (auto& observer : observers_) {
    observer.OnAccountStateChanged(
        AccountStateChangeReason::kPrimaryAccountChanged);
    if (!weak_this) {
      break;
    }
  }
  CancelPendingTokenFetchCallbacks(std::move(canceled));
}

void EnterpriseNetworkAuthService::OnRefreshTokenUpdatedForAccount(
    const CoreAccountInfo& account_info) {
  if (!identity_manager_ ||
      account_info != identity_manager_->GetPrimaryAccountInfo(
                          signin::ConsentLevel::kSignin) ||
      identity_manager_->HasAccountWithRefreshTokenInPersistentErrorState(
          account_info.account_id)) {
    return;
  }
  primary_account_in_persistent_error_ = false;
  for (auto& observer : observers_) {
    observer.OnAccountStateChanged(
        AccountStateChangeReason::kCredentialsOrMetadataUpdated);
  }
}

void EnterpriseNetworkAuthService::OnErrorStateOfRefreshTokenUpdatedForAccount(
    const CoreAccountInfo& account_info,
    const GoogleServiceAuthError& error,
    signin_metrics::SourceForRefreshTokenOperation token_operation_source) {
  if (!identity_manager_ || !identity_manager_->AreRefreshTokensLoaded() ||
      account_info != identity_manager_->GetPrimaryAccountInfo(
                          signin::ConsentLevel::kSignin)) {
    return;
  }
  if (error.state() == GoogleServiceAuthError::NONE) {
    primary_account_in_persistent_error_ = false;
    for (auto& observer : observers_) {
      observer.OnAccountStateChanged(
          AccountStateChangeReason::kCredentialsOrMetadataUpdated);
    }
    return;
  }
  if (error.IsPersistentError() &&
      !std::exchange(primary_account_in_persistent_error_, true)) {
    for (auto& observer : observers_) {
      observer.OnAccountStateChanged(
          AccountStateChangeReason::kCredentialsInvalidated);
    }
  }
}

void EnterpriseNetworkAuthService::OnRefreshTokensLoaded() {
  primary_account_in_persistent_error_ = HasPrimaryAccountPersistentError();
  for (auto& observer : observers_) {
    observer.OnAccountStateChanged(
        AccountStateChangeReason::kCredentialsOrMetadataUpdated);
  }
}

void EnterpriseNetworkAuthService::OnExtendedAccountInfoUpdated(
    const AccountInfo& info) {
  if (!managed_status_timed_out_account_id_.has_value() ||
      info.GetAccountId() != *managed_status_timed_out_account_id_ ||
      info.IsManaged() == signin::Tribool::kUnknown) {
    return;
  }

  if (!identity_manager_ || !identity_manager_->AreRefreshTokensLoaded()) {
    return;
  }

  // `EnterpriseNetworkAuthService` registers with `IdentityManager` before
  // `AccountManagedStatusFinder`. If a check for this account is already in
  // flight, let that finder handle the update instead of triggering a parallel
  // refresh and duplicate token fetch.
  for (base::IDMap<std::unique_ptr<PendingManagedStatusCheck>>::iterator it(
           &pending_status_checks_);
       !it.IsAtEnd(); it.Advance()) {
    if (it.GetCurrentValue()->finder &&
        it.GetCurrentValue()->finder->GetAccountInfo().account_id ==
            info.GetAccountId()) {
      return;
    }
  }

  managed_status_timed_out_account_id_.reset();
  if (info.GetAccountId() ==
      identity_manager_->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin)
          .account_id) {
    for (auto& observer : observers_) {
      observer.OnAccountStateChanged(
          AccountStateChangeReason::kCredentialsOrMetadataUpdated);
    }
  }
}

void EnterpriseNetworkAuthService::OnIdentityManagerShutdown(
    signin::IdentityManager* identity_manager) {
  identity_manager_observation_.Reset();
  managed_status_timed_out_account_id_.reset();
  ClearPendingTokenFetches();
}

void EnterpriseNetworkAuthService::Shutdown() {
  identity_manager_observation_.Reset();
  if (url_loader_factory_callback_) {
    // Release any bound state (e.g., `Profile` `base::WeakPtr`) while keeping
    // the callback non-null so late post-shutdown calls cancel instead of
    // falling back to `IdentityManager`'s default factory.
    url_loader_factory_callback_ = base::BindRepeating(
        []() -> scoped_refptr<network::SharedURLLoaderFactory> {
          return nullptr;
        });
  }
  managed_status_timed_out_account_id_.reset();
  observers_.Clear();
  ClearPendingTokenFetches();
}

void EnterpriseNetworkAuthService::FetchAccessToken(
    AuthScope scope,
    const GURL& destination_url,
    AccessTokenCallback callback) {
  const base::TimeTicks start_time = base::TimeTicks::Now();
  std::optional<signin::OAuthConsumerId> consumer_id =
      GetOAuthConsumerIdForScope(scope);
  if (!consumer_id.has_value()) {
    RecordResultAndRunCallback(
        std::move(callback),
        base::unexpected(TokenFetchError::kUnsupportedScope), start_time);
    return;
  }

  if (!IsDestinationAllowedForScope(scope, destination_url, channel_)) {
    RecordResultAndRunCallback(
        std::move(callback),
        base::unexpected(TokenFetchError::kInapplicableServer), start_time);
    return;
  }

  CoreAccountInfo primary_account =
      identity_manager_->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin);
  if (primary_account.IsEmpty()) {
    RecordResultAndRunCallback(
        std::move(callback),
        base::unexpected(TokenFetchError::kNoPrimaryAccount), start_time);
    return;
  }

  if (identity_manager_->HasAccountWithRefreshTokenInPersistentErrorState(
          primary_account.account_id)) {
    RecordResultAndRunCallback(
        std::move(callback),
        base::unexpected(TokenFetchError::kInvalidCredentials), start_time);
    return;
  }

  auto pending_check = std::make_unique<PendingManagedStatusCheck>();
  pending_check->consumer_id = *consumer_id;
  pending_check->callback = std::move(callback);
  pending_check->start_time = start_time;

  int check_id = pending_status_checks_.Add(std::move(pending_check));

  const base::TimeDelta status_timeout = GetAccountManagedStatusTimeout();
  auto finder = std::make_unique<signin::AccountManagedStatusFinder>(
      identity_manager_, primary_account,
      base::BindOnce(&EnterpriseNetworkAuthService::OnManagedStatusChecked,
                     weak_factory_.GetWeakPtr(), check_id),
      status_timeout);

  PendingManagedStatusCheck* check = pending_status_checks_.Lookup(check_id);
  check->finder = std::move(finder);

  // Synchronous case.
  if (check->finder->GetOutcome() !=
      signin::AccountManagedStatusFinderOutcome::kPending) {
    OnManagedStatusChecked(check_id);
  }
}

void EnterpriseNetworkAuthService::InvalidateAccessToken(
    AuthScope scope,
    const std::string& access_token) {
  if (access_token.empty() || !identity_manager_ ||
      !identity_manager_observation_.IsObserving()) {
    return;
  }

  std::optional<signin::OAuthConsumerId> consumer_id =
      GetOAuthConsumerIdForScope(scope);
  if (!consumer_id.has_value()) {
    return;
  }

  const CoreAccountId primary_account_id =
      identity_manager_->GetPrimaryAccountId(signin::ConsentLevel::kSignin);
  if (primary_account_id.empty()) {
    return;
  }

  identity_manager_->RemoveAccessTokenFromCache(primary_account_id,
                                                *consumer_id, access_token);
}

net::HttpRequestHeaders EnterpriseNetworkAuthService::ResolveExtraHeaders(
    const std::vector<ProxyExtraHeader>& extra_headers) const {
  std::string profile_id;
  if (profile_id_service_) {
    std::optional<std::string> pid = profile_id_service_->GetProfileId();
    if (pid.has_value()) {
      profile_id = *pid;
    }
  }
  std::string accept_languages;
  // "intl.accept_languages" is Chrome's standard pref containing HTTP
  // Accept-Language formatted string (e.g. "en-US,en;q=0.9").
  if (pref_service_ && pref_service_->FindPreference("intl.accept_languages")) {
    accept_languages = pref_service_->GetString("intl.accept_languages");
  }
  return enterprise_net::ResolveExtraHeadersWithValues(
      extra_headers, profile_id, accept_languages, is_isolated_mode_);
}

EnterpriseNetworkAuthService::PendingTokenFetchCallbacks
EnterpriseNetworkAuthService::TakePendingTokenFetchCallbacks() {
  // Drain callbacks and clear both maps before invoking callbacks so a
  // re-entrant `FetchAccessToken()` or service destruction cannot mutate or
  // invalidate an active `IDMap` iterator; `Clear()` also destroys each
  // `PendingTokenFetch`, stopping its `timeout_timer` automatically.
  PendingTokenFetchCallbacks canceled;
  for (base::IDMap<std::unique_ptr<PendingManagedStatusCheck>>::iterator it(
           &pending_status_checks_);
       !it.IsAtEnd(); it.Advance()) {
    canceled.emplace_back(std::move(it.GetCurrentValue()->callback),
                          it.GetCurrentValue()->start_time);
  }
  pending_status_checks_.Clear();

  for (base::IDMap<std::unique_ptr<PendingTokenFetch>>::iterator it(
           &access_token_fetchers_);
       !it.IsAtEnd(); it.Advance()) {
    canceled.emplace_back(std::move(it.GetCurrentValue()->callback),
                          it.GetCurrentValue()->start_time);
  }
  access_token_fetchers_.Clear();
  return canceled;
}

void EnterpriseNetworkAuthService::ClearPendingTokenFetches() {
  CancelPendingTokenFetchCallbacks(TakePendingTokenFetchCallbacks());
}

void EnterpriseNetworkAuthService::StartAccessTokenFetch(
    signin::OAuthConsumerId consumer_id,
    AccessTokenCallback callback,
    base::TimeTicks start_time) {
  const CoreAccountId primary_account_id =
      identity_manager_->GetPrimaryAccountId(signin::ConsentLevel::kSignin);
  if (primary_account_id.empty()) {
    RecordResultAndRunCallback(
        std::move(callback),
        base::unexpected(TokenFetchError::kNoPrimaryAccount), start_time);
    return;
  }

  scoped_refptr<network::SharedURLLoaderFactory> proxy_bypass_factory;
  if (url_loader_factory_callback_) {
    scoped_refptr<network::SharedURLLoaderFactory> base_factory =
        url_loader_factory_callback_.Run();
    if (!base_factory) {
      RecordResultAndRunCallback(std::move(callback),
                                 base::unexpected(TokenFetchError::kCanceled),
                                 start_time);
      return;
    }
    proxy_bypass_factory = base::MakeRefCounted<ProxyBypassURLLoaderFactory>(
        std::move(base_factory));
  }

  auto pending_fetch = std::make_unique<PendingTokenFetch>(
      /*fetcher=*/nullptr, primary_account_id, std::move(callback), start_time);
  PendingTokenFetch* pending_fetch_ptr = pending_fetch.get();
  int fetch_id = access_token_fetchers_.Add(std::move(pending_fetch));

  base::WeakPtr<EnterpriseNetworkAuthService> weak_this =
      weak_factory_.GetWeakPtr();
  std::unique_ptr<signin::AccessTokenFetcher> token_fetcher =
      CreateAccessTokenFetcher(
          identity_manager_, primary_account_id, consumer_id,
          std::move(proxy_bypass_factory),
          base::BindOnce(&EnterpriseNetworkAuthService::OnAccessTokenFetched,
                         weak_this, fetch_id));

  // `CreateAccessTokenFetcher()` starts the fetch immediately and may invoke
  // the callback synchronously, removing `fetch_id` or destroying `this`.
  if (weak_this &&
      access_token_fetchers_.Lookup(fetch_id) == pending_fetch_ptr) {
    pending_fetch_ptr->fetcher = std::move(token_fetcher);
    pending_fetch_ptr->timeout_timer.Start(
        FROM_HERE, GetAccessTokenFetchTimeout(),
        base::BindOnce(&EnterpriseNetworkAuthService::OnAccessTokenFetchTimeout,
                       weak_this, fetch_id));
  }
}

void EnterpriseNetworkAuthService::OnManagedStatusChecked(int check_id) {
  PendingManagedStatusCheck* pending_check =
      pending_status_checks_.Lookup(check_id);
  if (!pending_check) {
    return;
  }

  signin::OAuthConsumerId consumer_id = pending_check->consumer_id;
  AccessTokenCallback callback = std::move(pending_check->callback);
  base::TimeTicks start_time = pending_check->start_time;
  CoreAccountId account_id = pending_check->finder->GetAccountInfo().account_id;
  signin::AccountManagedStatusFinderOutcome outcome =
      pending_check->finder->GetOutcome();

  pending_status_checks_.Remove(check_id);

  if (outcome != signin::AccountManagedStatusFinderOutcome::kTimeout &&
      managed_status_timed_out_account_id_ == account_id) {
    managed_status_timed_out_account_id_.reset();
  }

  switch (outcome) {
    case signin::AccountManagedStatusFinderOutcome::kEnterprise:
    case signin::AccountManagedStatusFinderOutcome::kEnterpriseGoogleDotCom:
      StartAccessTokenFetch(consumer_id, std::move(callback), start_time);
      return;
    case signin::AccountManagedStatusFinderOutcome::kConsumerGmail:
    case signin::AccountManagedStatusFinderOutcome::kConsumerWellKnown:
    case signin::AccountManagedStatusFinderOutcome::kConsumerNotWellKnown:
      RecordResultAndRunCallback(
          std::move(callback),
          base::unexpected(TokenFetchError::kUnmanagedUser), start_time);
      return;
    case signin::AccountManagedStatusFinderOutcome::kTimeout:
      // `AccountManagedStatusFinder` also reports `kTimeout` when a finite
      // timeout is configured and the account enters a persistent auth error.
      if (identity_manager_ &&
          identity_manager_->HasAccountWithRefreshTokenInPersistentErrorState(
              account_id)) {
        if (managed_status_timed_out_account_id_ == account_id) {
          managed_status_timed_out_account_id_.reset();
        }
        RecordResultAndRunCallback(
            std::move(callback),
            base::unexpected(TokenFetchError::kInvalidCredentials), start_time);
        return;
      }
      managed_status_timed_out_account_id_ = account_id;
      RecordResultAndRunCallback(
          std::move(callback),
          base::unexpected(TokenFetchError::kTransientError), start_time);
      return;
    case signin::AccountManagedStatusFinderOutcome::kError:
      RecordResultAndRunCallback(std::move(callback),
                                 base::unexpected(TokenFetchError::kAuthError),
                                 start_time);
      return;
    case signin::AccountManagedStatusFinderOutcome::kPending:
      // `FetchAccessToken()` checks for `kPending` before invoking this
      // synchronously, and `AccountManagedStatusFinder` only invokes its async
      // callback once a non-pending outcome is determined.
      NOTREACHED();
  }
}

void EnterpriseNetworkAuthService::OnAccessTokenFetched(
    int fetch_id,
    GoogleServiceAuthError error,
    signin::AccessTokenInfo access_token_info) {
  auto* pending_fetch = access_token_fetchers_.Lookup(fetch_id);
  if (!pending_fetch) {
    return;
  }

  AccessTokenCallback callback = std::move(pending_fetch->callback);
  base::TimeTicks start_time = pending_fetch->start_time;
  access_token_fetchers_.Remove(fetch_id);

  if (error.state() != GoogleServiceAuthError::NONE) {
    TokenFetchError fetch_error;
    if (error.state() == GoogleServiceAuthError::ACCOUNT_NOT_FOUND &&
        identity_manager_ &&
        identity_manager_->HasPrimaryAccount(signin::ConsentLevel::kSignin)) {
      // `kImmediate` token requests can fail with `ACCOUNT_NOT_FOUND` while a
      // primary account is still signed in (e.g. during startup before refresh
      // tokens finish loading from disk, or when the refresh token is missing).
      // Avoid reporting `kNoPrimaryAccount` here so cached routes are not
      // evicted on startup; `OnRefreshTokensLoaded()` triggers a retry once
      // tokens load.
      fetch_error = identity_manager_->AreRefreshTokensLoaded()
                        ? TokenFetchError::kInvalidCredentials
                        : TokenFetchError::kTransientError;
    } else {
      fetch_error = GoogleServiceAuthErrorToTokenFetchError(error);
    }
    RecordResultAndRunCallback(std::move(callback),
                               base::unexpected(fetch_error), start_time);
    return;
  }

  RecordResultAndRunCallback(std::move(callback), access_token_info.token,
                             start_time);
}

void EnterpriseNetworkAuthService::OnAccessTokenFetchTimeout(int fetch_id) {
  PendingTokenFetch* pending_fetch = access_token_fetchers_.Lookup(fetch_id);
  if (!pending_fetch) {
    return;
  }

  CoreAccountId account_id = std::move(pending_fetch->account_id);
  AccessTokenCallback callback = std::move(pending_fetch->callback);
  base::TimeTicks start_time = pending_fetch->start_time;
  // Removing the entry destroys `signin::AccessTokenFetcher`, which detaches
  // `RequestImpl`'s `WeakPtr` and bounds this caller's wait (allowing network
  // unpause). Note: on Desktop/CrOS this does not cancel or remove the shared
  // `OAuth2AccessTokenManager::Fetcher` from `pending_fetchers_`, so retries
  // for the same `(client_id, account_id, scopes)` still attach to an existing
  // stalled fetcher until it settles.
  access_token_fetchers_.Remove(fetch_id);

  TokenFetchError fetch_error =
      (identity_manager_ &&
       identity_manager_->HasAccountWithRefreshTokenInPersistentErrorState(
           account_id))
          ? TokenFetchError::kInvalidCredentials
          : TokenFetchError::kTimeout;
  RecordResultAndRunCallback(std::move(callback), base::unexpected(fetch_error),
                             start_time);
}

}  // namespace enterprise_net
