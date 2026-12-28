// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/signin/internal/identity_manager/fake_profile_oauth2_token_service_delegate.h"

#include <algorithm>
#include <list>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "base/containers/span.h"
#include "base/feature_list.h"
#include "base/strings/strcat.h"
#include "build/build_config.h"
#include "components/signin/internal/identity_manager/profile_oauth2_token_service.h"
#include "components/signin/public/base/signin_buildflags.h"
#include "components/signin/public/base/signin_switches.h"
#include "google_apis/gaia/gaia_access_token_fetcher.h"
#include "google_apis/gaia/gaia_constants.h"

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
#include "components/signin/public/base/session_binding_utils.h"
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

FakeProfileOAuth2TokenServiceDelegate::FakeProfileOAuth2TokenServiceDelegate()
    : ProfileOAuth2TokenServiceDelegate(/*use_backoff=*/true),
      shared_factory_(test_url_loader_factory_.GetSafeWeakWrapper()) {}

FakeProfileOAuth2TokenServiceDelegate::
    ~FakeProfileOAuth2TokenServiceDelegate() = default;

std::unique_ptr<OAuth2AccessTokenFetcher>
FakeProfileOAuth2TokenServiceDelegate::CreateAccessTokenFetcher(
    const CoreAccountId& account_id,
    scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory,
    OAuth2AccessTokenConsumer* consumer,
    const std::string& token_binding_challenge) {
  auto it = refresh_tokens_.find(account_id);
  CHECK(it != refresh_tokens_.end());
  return GaiaAccessTokenFetcher::
      CreateExchangeRefreshTokenForAccessTokenInstance(
          consumer, url_loader_factory, it->second);
}

#if BUILDFLAG(IS_IOS)
void FakeProfileOAuth2TokenServiceDelegate::GetRefreshTokenFromDevice(
    const CoreAccountId& account_id,
    const OAuth2AccessTokenManager::ScopeSet& scopes,
    signin::AccessTokenFetcher::TokenCallback callback) {
  std::move(callback).Run(GoogleServiceAuthError::AuthErrorNone(),
                          signin::AccessTokenInfo(GetRefreshToken(account_id),
                                                  base::Time(), std::string()));
}
#endif

bool FakeProfileOAuth2TokenServiceDelegate::RefreshTokenIsAvailable(
    const CoreAccountId& account_id) const {
  return !GetRefreshToken(account_id).empty();
}

#if BUILDFLAG(IS_IOS)
bool FakeProfileOAuth2TokenServiceDelegate::RefreshTokenIsAvailableOnDevice(
    const CoreAccountId& account_id) const {
  if (device_account_ids_.has_value()) {
    return std::ranges::contains(*device_account_ids_, account_id);
  }
  return RefreshTokenIsAvailable(account_id);
}
#endif  //  BUILDFLAG(IS_IOS)

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
bool FakeProfileOAuth2TokenServiceDelegate::GenerateBindingKeyRegistrationToken(
    base::span<const crypto::sign::SignatureKind> supported_algorithms,
    std::string_view auth_code,
    base::OnceCallback<void(
        std::optional<signin::BindingKeyRegistrationTokenResult>)> callback) {
  if (!is_token_binding_registration_enabled_) {
    return false;
  }
  pending_token_binding_callbacks_[std::string(auth_code)] =
      std::move(callback);
  return true;
}

void FakeProfileOAuth2TokenServiceDelegate::EnableTokenBindingRegistration() {
  is_token_binding_registration_enabled_ = true;
}

void FakeProfileOAuth2TokenServiceDelegate::
    IssueTokenBindingRegistrationTokenForAuthCode(
        std::string_view auth_code,
        std::optional<signin::BindingKeyRegistrationTokenResult> result) {
  auto it = pending_token_binding_callbacks_.find(std::string(auth_code));
  CHECK(it != pending_token_binding_callbacks_.end());
  auto callback = std::move(it->second);
  pending_token_binding_callbacks_.erase(it);

  std::move(callback).Run(std::move(result));
}

bool FakeProfileOAuth2TokenServiceDelegate::IsRefreshTokenBoundToKey(
    const CoreAccountId& account_id) const {
  auto it = wrapped_binding_keys_.find(account_id);
  return it != wrapped_binding_keys_.end() && !it->second.empty();
}

std::vector<uint8_t>
FakeProfileOAuth2TokenServiceDelegate::GetWrappedBindingKey(
    const CoreAccountId& account_id) const {
  auto it = wrapped_binding_keys_.find(account_id);
  return it != wrapped_binding_keys_.end() ? it->second
                                           : std::vector<uint8_t>();
}

bool FakeProfileOAuth2TokenServiceDelegate::IsRefreshTokenBoundToMtls(
    const CoreAccountId& account_id) const {
  auto it = mtls_token_bindings_.find(account_id);
  return it != mtls_token_bindings_.end() && it->second &&
         base::FeatureList::IsEnabled(switches::kEnableMtlsTokenBinding);
}

bool FakeProfileOAuth2TokenServiceDelegate::AllBoundTokensShareSameBindingKey()
    const {
  const std::vector<uint8_t>* first_non_empty_key = nullptr;
  for (const auto& account_id_and_key : wrapped_binding_keys_) {
    if (account_id_and_key.second.empty()) {
      continue;
    }
    if (!first_non_empty_key) {
      first_non_empty_key = &account_id_and_key.second;
      continue;
    }
    if (account_id_and_key.second != *first_non_empty_key) {
      return false;
    }
  }
  return true;
}

void FakeProfileOAuth2TokenServiceDelegate::
    GenerateRefreshTokenBindingKeyAssertionForMultilogin(
        const CoreAccountId& account_id,
        std::string_view challenge,
        std::string_view ephemeral_public_key,
        TokenBindingHelper::GenerateAssertionCallback callback) {
  std::move(callback).Run(base::StrCat({challenge, ".signed"}));
}

void FakeProfileOAuth2TokenServiceDelegate::AddBindingKeyToService(
    base::span<const uint8_t> wrapped_binding_key) {}
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

std::string FakeProfileOAuth2TokenServiceDelegate::GetRefreshToken(
    const CoreAccountId& account_id) const {
  auto it = refresh_tokens_.find(account_id);
  if (it != refresh_tokens_.end()) {
    return it->second;
  }
  return std::string();
}

std::vector<CoreAccountId> FakeProfileOAuth2TokenServiceDelegate::GetAccounts()
    const {
  std::vector<CoreAccountId> account_ids;
  for (const auto& account_id : account_ids_) {
    account_ids.push_back(account_id);
  }
  return account_ids;
}

#if BUILDFLAG(IS_IOS)
std::vector<AccountInfo>
FakeProfileOAuth2TokenServiceDelegate::GetAccountsOnDevice() const {
  std::vector<AccountInfo> accounts;
  auto append_account = [&accounts](const CoreAccountId& account_id) {
    CoreAccountInfo core_account_info;
    core_account_info.account_id = account_id;
    core_account_info.gaia = GaiaId(account_id.ToString());
    accounts.push_back(AccountInfo::Builder(core_account_info).Build());
  };
  if (device_account_ids_.has_value()) {
    for (const auto& account_id : *device_account_ids_) {
      append_account(account_id);
    }
  } else {
    for (const auto& account_id : account_ids_) {
      append_account(account_id);
    }
  }
  return accounts;
}

void FakeProfileOAuth2TokenServiceDelegate::SetAccountsOnDeviceForTesting(
    std::vector<CoreAccountId> account_ids) {
  device_account_ids_ = std::move(account_ids);
  FireAccountsOnDeviceChanged();
}
#endif  // BUILDFLAG(IS_IOS)

void FakeProfileOAuth2TokenServiceDelegate::RevokeAllCredentialsInternal(
    signin_metrics::SourceForRefreshTokenOperation source) {
  std::vector<CoreAccountId> account_ids = GetAccounts();
  if (account_ids.empty()) {
    return;
  }

  // Use `ScopedBatchChange` so that `OnEndBatchOfRefreshTokenStateChanges()` is
  // fired only once, like in production.
  ScopedBatchChange batch(this);
  for (const auto& account : account_ids) {
    RevokeCredentials(account, source);
  }
}

void FakeProfileOAuth2TokenServiceDelegate::LoadCredentialsInternal(
    const CoreAccountId& primary_account_id) {
  set_load_credentials_state(
      signin::LoadCredentialsState::LOAD_CREDENTIALS_FINISHED_WITH_SUCCESS);
  FireRefreshTokensLoaded();
}

void FakeProfileOAuth2TokenServiceDelegate::UpdateCredentialsInternal(
    const CoreAccountId& account_id,
    const std::string& refresh_token,
    const signin::TokenBindingInfo& token_binding_info) {
  IssueRefreshTokenForUser(account_id, refresh_token, token_binding_info);
}

void FakeProfileOAuth2TokenServiceDelegate::IssueRefreshTokenForUser(
    const CoreAccountId& account_id,
    const std::string& token,
    const signin::TokenBindingInfo& token_binding_info) {
  if (token.empty()) {
    std::erase(account_ids_, account_id);
    refresh_tokens_.erase(account_id);
    wrapped_binding_keys_.erase(account_id);
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
    mtls_token_bindings_.erase(account_id);
#endif
    ClearAuthError(account_id);
    FireRefreshTokenRevoked(account_id);
  } else {
    // Look for the account ID in the list, and if it is not present append it.
    if (std::ranges::find(account_ids_, account_id) == account_ids_.end()) {
      account_ids_.push_back(account_id);
    }
    refresh_tokens_[account_id] = token;
    wrapped_binding_keys_[account_id] = token_binding_info.wrapped_binding_key;
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
    mtls_token_bindings_[account_id] = token_binding_info.mtls_token_binding;
#endif
    // If the token is a special "invalid" value, then that means the token was
    // rejected by the client and is thus not valid. So set the appropriate
    // error in that case. This logic is essentially duplicated from
    // MutableProfileOAuth2TokenServiceDelegate.
    GoogleServiceAuthError error =
        token == GaiaConstants::kInvalidRefreshToken
            ? GoogleServiceAuthError::FromInvalidGaiaCredentialsReason(
                  GoogleServiceAuthError::InvalidGaiaCredentialsReason::
                      CREDENTIALS_REJECTED_BY_CLIENT)
            : GoogleServiceAuthError::AuthErrorNone();

    UpdateAuthError(account_id, error,
                    /*fire_auth_error_changed=*/false);

    FireRefreshTokenAvailable(account_id);
  }
#if BUILDFLAG(IS_IOS)
  FireAccountsOnDeviceChanged();
#endif  // BUILDFLAG(IS_IOS)
}

void FakeProfileOAuth2TokenServiceDelegate::RevokeCredentialsInternal(
    const CoreAccountId& account_id) {
  IssueRefreshTokenForUser(account_id, std::string(),
                           signin::TokenBindingInfo());
}

void FakeProfileOAuth2TokenServiceDelegate::ExtractCredentialsInternal(
    ProfileOAuth2TokenService* to_service,
    const CoreAccountId& account_id) {
  auto it = refresh_tokens_.find(account_id);
  CHECK(it != refresh_tokens_.end());
  to_service->GetDelegate()->UpdateCredentials(account_id, it->second);
  RevokeCredentials(account_id);
}

scoped_refptr<network::SharedURLLoaderFactory>
FakeProfileOAuth2TokenServiceDelegate::GetURLLoaderFactory() const {
  return shared_factory_;
}

FakeProfileOAuth2TokenServiceDelegate* FakeProfileOAuth2TokenServiceDelegate::
    AsFakeProfileOAuth2TokenServiceDelegateForTesting() {
  return this;
}

bool FakeProfileOAuth2TokenServiceDelegate::FixAccountErrorIfPossible() {
  return fix_account_if_possible_ ? fix_account_if_possible_.Run() : false;
}

#if BUILDFLAG(IS_ANDROID)
jni_zero::ScopedJavaLocalRef<JProfileOAuth2TokenServiceDelegate>
FakeProfileOAuth2TokenServiceDelegate::GetJavaObject() {
  return nullptr;
}
#endif
