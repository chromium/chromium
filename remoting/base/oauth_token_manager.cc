// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/base/oauth_token_manager.h"

#include <algorithm>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/containers/queue.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/logging.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "google_apis/gaia/gaia_oauth_client.h"
#include "google_apis/google_api_keys.h"
#include "remoting/base/oauth_token_info.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"

namespace remoting {

namespace {

// Maximum number of retries on network/500 errors.
constexpr int kMaxRetries = 3;

}  // namespace

OAuthTokenManager::Credentials::Credentials(std::string_view login,
                                            std::string_view refresh_token,
                                            bool is_service_account)
    : login(login),
      refresh_token(refresh_token),
      is_service_account(is_service_account) {}
OAuthTokenManager::Credentials::Credentials(const Credentials&) = default;
OAuthTokenManager::Credentials& OAuthTokenManager::Credentials::operator=(
    const Credentials&) = default;
OAuthTokenManager::Credentials::Credentials(Credentials&&) noexcept = default;
OAuthTokenManager::Credentials& OAuthTokenManager::Credentials::operator=(
    Credentials&&) = default;
OAuthTokenManager::Credentials::~Credentials() = default;

// Per-scope cache and Gaia refresh state. Each ScopeKey owns its own
// GaiaOAuthClient and timeout timer so distinct scopes refresh concurrently
// without head-of-line blocking and isolate per-scope OAuth/network errors.
class OAuthTokenManager::ScopeState final
    : public gaia::GaiaOAuthClient::Delegate {
 public:
  ScopeState(raw_ref<const Credentials> credentials,
             scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory,
             ScopeKey scopes)
      : credentials_(credentials),
        url_loader_factory_(std::move(url_loader_factory)),
        scopes_(std::move(scopes)),
        gaia_oauth_client_(
            std::make_unique<gaia::GaiaOAuthClient>(url_loader_factory_)) {}

  ScopeState(const ScopeState&) = delete;
  ScopeState& operator=(const ScopeState&) = delete;

  ~ScopeState() override { DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_); }

  void CallWithToken(OAuthTokenGetter::TokenCallback on_access_token) {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

    if (IsResponsePending()) {
      pending_callbacks_.push(std::move(on_access_token));
      return;
    }

    const bool need_new_auth_token =
        access_token_expiry_time_.is_null() ||
        base::Time::Now() >= access_token_expiry_time_ ||
        (!credentials_->is_service_account && !email_verified_);
    if (need_new_auth_token) {
      pending_callbacks_.push(std::move(on_access_token));
      RefreshAccessToken();
      return;
    }

    CHECK(pending_callbacks_.empty());
    std::move(on_access_token)
        .Run(OAuthTokenGetter::SUCCESS,
             OAuthTokenInfo(access_token_, credentials_->login));
  }

  void InvalidateCache() {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    access_token_.clear();
    access_token_expiry_time_ = base::Time();
  }

 private:
  // gaia::GaiaOAuthClient::Delegate overrides.
  void OnRefreshTokenResponse(const std::string& access_token,
                              int expires_in_seconds) override {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    VLOG(1) << "Received OAuth access token.";

    // Refresh cached tokens this long before their reported expiration.
    static constexpr base::TimeDelta kTokenUpdateTimeBeforeExpiry =
        base::Seconds(120);

    const base::Time expiry_time = base::Time::Now() +
                                   base::Seconds(expires_in_seconds) -
                                   kTokenUpdateTimeBeforeExpiry;

    if (!credentials_->is_service_account && !email_verified_) {
      pending_access_token_ = access_token;
      pending_access_token_expiry_time_ = expiry_time;
      gaia_oauth_client_->GetUserEmail(access_token, kMaxRetries, this);
    } else {
      access_token_ = access_token;
      access_token_expiry_time_ = expiry_time;
      NotifyTokenCallbacks(OAuthTokenGetter::SUCCESS,
                           OAuthTokenInfo(access_token_, credentials_->login));
    }
  }

  void OnGetUserEmailResponse(const std::string& user_email) override {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    VLOG(1) << "Received user email.";

    if (user_email != credentials_->login) {
      LOG(ERROR) << "OAuth token and email address do not refer to the same "
                    "account.";
      OnOAuthError();
      return;
    }

    email_verified_ = true;
    access_token_ = std::move(pending_access_token_);
    pending_access_token_.clear();
    access_token_expiry_time_ = pending_access_token_expiry_time_;
    pending_access_token_expiry_time_ = base::Time();
    NotifyTokenCallbacks(OAuthTokenGetter::SUCCESS,
                         OAuthTokenInfo(access_token_, credentials_->login));
  }

  void OnOAuthError() override {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    LOG(ERROR) << "OAuth: invalid credentials or scope.";

    access_token_.clear();
    access_token_expiry_time_ = base::Time();
    email_verified_ = false;
    // Recreate GaiaOAuthClient because its HTTP 400/401 path invokes
    // OnOAuthError() without resetting its internal request_type_.
    gaia_oauth_client_ =
        std::make_unique<gaia::GaiaOAuthClient>(url_loader_factory_);

    NotifyTokenCallbacks(OAuthTokenGetter::AUTH_ERROR, OAuthTokenInfo());
  }

  void OnNetworkError(int response_code) override {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    LOG(ERROR) << "Network error when trying to update OAuth token: "
               << response_code;
    NotifyTokenCallbacks(OAuthTokenGetter::NETWORK_ERROR, OAuthTokenInfo());
  }

  void RefreshAccessToken() {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    CHECK(!IsResponsePending());
    VLOG(1) << "Refreshing OAuth access token.";

    // Max time to wait for a Gaia response before failing with NETWORK_ERROR.
    static constexpr base::TimeDelta kResponseTimeoutDuration =
        base::Seconds(30);

    google_apis::OAuth2Client oauth2_client =
        credentials_->is_service_account ? google_apis::CLIENT_REMOTING_HOST
                                         : google_apis::CLIENT_REMOTING;

    gaia::OAuthClientInfo client_info = {
        google_apis::GetOAuth2ClientID(oauth2_client),
        google_apis::GetOAuth2ClientSecret(oauth2_client),
        /*redirect_uri=*/""};

    response_timeout_timer_.Start(FROM_HERE, kResponseTimeoutDuration, this,
                                  &ScopeState::OnResponseTimeout);
    gaia_oauth_client_->RefreshToken(client_info, credentials_->refresh_token,
                                     scopes_, kMaxRetries, this);
  }

  bool IsResponsePending() const {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    return response_timeout_timer_.IsRunning();
  }

  void OnResponseTimeout() {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    LOG(ERROR) << "GaiaOAuthClient response timeout.";
    gaia_oauth_client_ =
        std::make_unique<gaia::GaiaOAuthClient>(url_loader_factory_);
    NotifyTokenCallbacks(OAuthTokenGetter::NETWORK_ERROR, OAuthTokenInfo());
  }

  void NotifyTokenCallbacks(OAuthTokenGetter::Status status,
                            const OAuthTokenInfo& token_info) {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    response_timeout_timer_.Stop();
    pending_access_token_.clear();
    pending_access_token_expiry_time_ = base::Time();

    base::queue<OAuthTokenGetter::TokenCallback> callbacks;
    callbacks.swap(pending_callbacks_);

    // Defensively copy `token_info` and check `weak_this` between invocations
    // in case a callback destroys OAuthTokenManager (and thus `this`).
    OAuthTokenInfo token_info_copy = token_info;
    base::WeakPtr<ScopeState> weak_this = weak_factory_.GetWeakPtr();
    while (!callbacks.empty()) {
      std::move(callbacks.front()).Run(status, token_info_copy);
      callbacks.pop();
      if (!weak_this) {
        return;
      }
    }
  }

  const raw_ref<const Credentials> credentials_;
  scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory_;
  ScopeKey scopes_;
  std::unique_ptr<gaia::GaiaOAuthClient> gaia_oauth_client_;

  bool email_verified_ = false;
  std::string access_token_;
  base::Time access_token_expiry_time_;
  std::string pending_access_token_;
  base::Time pending_access_token_expiry_time_;
  base::queue<OAuthTokenGetter::TokenCallback> pending_callbacks_;
  base::OneShotTimer response_timeout_timer_;

  SEQUENCE_CHECKER(sequence_checker_);
  base::WeakPtrFactory<ScopeState> weak_factory_{this};
};

class OAuthTokenManager::ScopedTokenGetter final : public OAuthTokenGetter {
 public:
  ScopedTokenGetter(base::WeakPtr<OAuthTokenManager> manager, ScopeKey scopes)
      : manager_(std::move(manager)), scopes_(std::move(scopes)) {}

  ScopedTokenGetter(const ScopedTokenGetter&) = delete;
  ScopedTokenGetter& operator=(const ScopedTokenGetter&) = delete;

  ~ScopedTokenGetter() override {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  }

  void CallWithToken(TokenCallback on_access_token) override {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    if (!manager_) {
      return;
    }
    manager_->CallWithToken(
        scopes_,
        base::BindOnce(&ScopedTokenGetter::OnTokenReceived,
                       weak_factory_.GetWeakPtr(), std::move(on_access_token)));
  }

  void InvalidateCache() override {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    if (manager_) {
      manager_->InvalidateCache(scopes_);
    }
  }

  base::WeakPtr<OAuthTokenGetter> GetWeakPtr() override {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    return weak_factory_.GetWeakPtr();
  }

 private:
  void OnTokenReceived(TokenCallback on_access_token,
                       Status status,
                       const OAuthTokenInfo& token_info) {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    std::move(on_access_token).Run(status, token_info);
  }

  base::WeakPtr<OAuthTokenManager> manager_;
  ScopeKey scopes_;

  SEQUENCE_CHECKER(sequence_checker_);
  base::WeakPtrFactory<ScopedTokenGetter> weak_factory_{this};
};

OAuthTokenManager::OAuthTokenManager(
    Credentials credentials,
    scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory)
    : credentials_(std::move(credentials)),
      url_loader_factory_(std::move(url_loader_factory)) {
  CHECK(url_loader_factory_);
  CHECK(!credentials_.login.empty());
  CHECK(!credentials_.refresh_token.empty());
}

OAuthTokenManager::~OAuthTokenManager() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
}

std::unique_ptr<OAuthTokenGetter> OAuthTokenManager::CreateTokenGetter(
    std::vector<std::string> scopes) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  ScopeKey canonical_scopes = CanonicalizeScopes(std::move(scopes));
  CHECK(credentials_.is_service_account || canonical_scopes.empty());
  return std::make_unique<ScopedTokenGetter>(weak_factory_.GetWeakPtr(),
                                             std::move(canonical_scopes));
}

// static
OAuthTokenManager::ScopeKey OAuthTokenManager::CanonicalizeScopes(
    std::vector<std::string> scopes) {
  for (const auto& scope : scopes) {
    CHECK(!scope.empty());
  }
  std::ranges::sort(scopes);
  auto [first, last] = std::ranges::unique(scopes);
  scopes.erase(first, last);
  return scopes;
}

OAuthTokenManager::ScopeState& OAuthTokenManager::GetOrCreateScopeState(
    const ScopeKey& scopes) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto [it, inserted] = scope_states_.try_emplace(scopes, nullptr);
  if (inserted) {
    it->second = std::make_unique<ScopeState>(raw_ref(credentials_),
                                              url_loader_factory_, scopes);
  }
  return *it->second;
}

void OAuthTokenManager::CallWithToken(
    const ScopeKey& scopes,
    OAuthTokenGetter::TokenCallback on_access_token) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  GetOrCreateScopeState(scopes).CallWithToken(std::move(on_access_token));
}

void OAuthTokenManager::InvalidateCache(const ScopeKey& scopes) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (auto it = scope_states_.find(scopes); it != scope_states_.end()) {
    it->second->InvalidateCache();
  }
}

OAuthTokenGetterImpl::OAuthTokenGetterImpl(
    std::unique_ptr<OAuthAuthorizationCredentials> authorization_credentials,
    scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory,
    bool auto_refresh) {
  if (authorization_credentials && !authorization_credentials->login.empty() &&
      !authorization_credentials->refresh_token.empty()) {
    manager_ = std::make_unique<OAuthTokenManager>(
        OAuthTokenManager::Credentials(
            authorization_credentials->login,
            authorization_credentials->refresh_token,
            authorization_credentials->is_service_account),
        std::move(url_loader_factory));
    token_getter_ = manager_->CreateTokenGetter(
        std::move(authorization_credentials->scopes));
  }
}

OAuthTokenGetterImpl::~OAuthTokenGetterImpl() = default;

void OAuthTokenGetterImpl::CallWithToken(
    OAuthTokenGetter::TokenCallback on_access_token) {
  if (!token_getter_) {
    std::move(on_access_token).Run(AUTH_ERROR, OAuthTokenInfo());
    return;
  }
  token_getter_->CallWithToken(std::move(on_access_token));
}

void OAuthTokenGetterImpl::InvalidateCache() {
  if (token_getter_) {
    token_getter_->InvalidateCache();
  }
}

base::WeakPtr<OAuthTokenGetter> OAuthTokenGetterImpl::GetWeakPtr() {
  return weak_factory_.GetWeakPtr();
}

}  // namespace remoting
