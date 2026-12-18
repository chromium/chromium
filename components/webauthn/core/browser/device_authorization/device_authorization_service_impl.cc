// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/webauthn/core/browser/device_authorization/device_authorization_service_impl.h"

#include <algorithm>
#include <cstdint>
#include <utility>

#include "base/check.h"
#include "base/containers/flat_set.h"
#include "base/functional/bind.h"
#include "base/logging.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/accounts_in_cookie_jar_info.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/primary_account_change_event.h"
#include "components/webauthn/core/browser/device_authorization/device_authorization_features.h"
#include "components/webauthn/core/browser/passkey_model.h"
#include "google_apis/gaia/gaia_auth_util.h"
#include "google_apis/gaia/gaia_id.h"
#include "google_apis/gaia/google_service_auth_error.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"

namespace webauthn {
namespace {

// Returns whether `keys` contain a key for each of `required_versions`.
bool CoversKeyVersions(const DeviceAuthorizationKeys& keys,
                       const base::flat_set<int32_t>& required_versions) {
  base::flat_set<int32_t> versions;
  for (const DeviceAuthorizationKey& key : keys.keys()) {
    versions.insert(key.version());
  }
  return std::ranges::includes(versions, required_versions);
}

}  // namespace

DeviceAuthorizationServiceImpl::DeviceAuthorizationServiceImpl(
    signin::IdentityManager* identity_manager,
    PasskeyModel* passkey_model,
    scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory,
    std::unique_ptr<DeviceAuthorizationClient> client,
    version_info::Channel channel)
    : identity_manager_(identity_manager),
      passkey_model_(passkey_model),
      url_loader_factory_(std::move(url_loader_factory)),
      client_(std::move(client)),
      fetcher_(std::make_unique<DeviceAuthorizationKeysFetcher>(channel)) {
  CHECK(identity_manager_);
  CHECK(passkey_model_);
  CHECK(url_loader_factory_);
  CHECK(client_);
  CHECK(fetcher_);
  identity_manager_observation_.Observe(identity_manager_);
  UpdateAccountsInCookieJar(identity_manager_->GetAccountsInCookieJar());
}

DeviceAuthorizationServiceImpl::~DeviceAuthorizationServiceImpl() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
}

void DeviceAuthorizationServiceImpl::Shutdown() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  identity_manager_observation_.Reset();
  // Reset `identity_manager_` first, so that pending callbacks cannot start a
  // new fetch.
  identity_manager_ = nullptr;
  CancelPendingFetch();
  fetcher_.reset();
  client_.reset();
  passkey_model_ = nullptr;
  url_loader_factory_.reset();
}

void DeviceAuthorizationServiceImpl::GetOrFetchKeys(
    FetchDeviceAuthKeysCallback callback) {
  FetchKeysImpl(/*reauth_proof_token=*/std::nullopt, std::move(callback));
}

void DeviceAuthorizationServiceImpl::FetchKeysWithReAuthToken(
    std::string reauth_proof_token,
    FetchDeviceAuthKeysCallback callback) {
  CHECK(!reauth_proof_token.empty());
  FetchKeysImpl(std::move(reauth_proof_token), std::move(callback));
}

void DeviceAuthorizationServiceImpl::OnPrimaryAccountChanged(
    const signin::PrimaryAccountChangeEvent& event_details) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  const GaiaId& previous_gaia_id =
      event_details.GetPreviousState().primary_account.gaia;
  const GaiaId& current_gaia_id =
      event_details.GetCurrentState().primary_account.gaia;
  if (pending_gaia_id_.has_value() && *pending_gaia_id_ != current_gaia_id) {
    CancelPendingFetch();
  }

  if (identity_manager_ && !previous_gaia_id.empty() &&
      previous_gaia_id != current_gaia_id) {
    UpdateAccountsInCookieJar(identity_manager_->GetAccountsInCookieJar());
  }
}

void DeviceAuthorizationServiceImpl::OnAccountsInCookieUpdated(
    const signin::AccountsInCookieJarInfo& accounts_in_cookie_jar_info,
    const GoogleServiceAuthError& error) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (error != GoogleServiceAuthError::AuthErrorNone()) {
    return;
  }
  UpdateAccountsInCookieJar(accounts_in_cookie_jar_info);
}

void DeviceAuthorizationServiceImpl::OnAccountsCookieDeletedByUserAction() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  UpdateAccountsInCookieJar(signin::AccountsInCookieJarInfo(
      /*accounts_are_fresh=*/true, /*accounts=*/{}));
}

void DeviceAuthorizationServiceImpl::OnIdentityManagerShutdown(
    signin::IdentityManager* identity_manager) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  identity_manager_observation_.Reset();
  // Reset `identity_manager_` first, so that pending callbacks cannot start a
  // new fetch.
  identity_manager_ = nullptr;
  CancelPendingFetch();
}

void DeviceAuthorizationServiceImpl::FetchKeysImpl(
    std::optional<std::string> reauth_proof_token,
    FetchDeviceAuthKeysCallback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(callback);

  if (!identity_manager_ ||
      !identity_manager_->HasPrimaryAccount(signin::ConsentLevel::kSignin)) {
    std::move(callback).Run(DeviceAuthFetchResult{});
    return;
  }

  const GaiaId gaia_id =
      identity_manager_->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin)
          .gaia;

  // Another observer of the primary account change may call into this service
  // before `OnPrimaryAccountChanged()` was dispatched to it.
  if (pending_gaia_id_.has_value() && *pending_gaia_id_ != gaia_id) {
    CancelPendingFetch();
  }

  pending_callbacks_.push_back(std::move(callback));

  // There is already an in-flight fetch for `gaia_id`. The callback was
  // cached above and will be notified when the in-flight fetch completes.
  // TODO(crbug.com/405036154): The ReAuth proof token of a request that joins
  // an in-flight fetch is dropped, so the caller may get `re_auth_params`
  // again, which can lead to a ReAuth UI loop.
  if (pending_gaia_id_.has_value()) {
    return;
  }
  pending_gaia_id_ = gaia_id;

  if (!reauth_proof_token.has_value()) {
    client_->GetCachedKeys(
        gaia_id,
        base::BindOnce(&DeviceAuthorizationServiceImpl::OnCachedKeysFetched,
                       weak_ptr_factory_.GetWeakPtr(), gaia_id));
    return;
  }

  sync_pb::GetDeviceAuthorizationKeyRequest request;
  request.set_reauth_proof_token(*std::move(reauth_proof_token));

  client_->PopulatePlatformData(
      gaia_id, std::move(request),
      base::BindOnce(&DeviceAuthorizationServiceImpl::OnPlatformDataPopulated,
                     weak_ptr_factory_.GetWeakPtr(), gaia_id));
}

void DeviceAuthorizationServiceImpl::OnCachedKeysFetched(
    const GaiaId& gaia_id,
    std::optional<CachedDeviceAuthorizationKeys> cached_keys) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (cached_keys.has_value() &&
      cached_keys->cache_version() ==
          features::kDeviceAuthorizationKeyCacheVersion.Get() &&
      cached_keys->keys().keys_size() > 0 &&
      CoversKeyVersions(cached_keys->keys(),
                        passkey_model_->GetDeviceAuthorizationKeyVersions())) {
    NotifyPendingCallbacks(DeviceAuthFetchResult{cached_keys->keys()});
    return;
  }

  client_->PopulatePlatformData(
      gaia_id, sync_pb::GetDeviceAuthorizationKeyRequest{},
      base::BindOnce(&DeviceAuthorizationServiceImpl::OnPlatformDataPopulated,
                     weak_ptr_factory_.GetWeakPtr(), gaia_id));
}

void DeviceAuthorizationServiceImpl::OnPlatformDataPopulated(
    const GaiaId& gaia_id,
    sync_pb::GetDeviceAuthorizationKeyRequest request) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  fetcher_->FetchDeviceAuthorizationKeys(
      std::move(request), url_loader_factory_, identity_manager_,
      base::BindOnce(&DeviceAuthorizationServiceImpl::OnFetchCompleted,
                     weak_ptr_factory_.GetWeakPtr(), gaia_id));
}

void DeviceAuthorizationServiceImpl::OnFetchCompleted(
    const GaiaId& gaia_id,
    base::expected<sync_pb::GetDeviceAuthorizationKeyResponse,
                   DeviceAuthorizationKeysFetcher::Error> response) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!response.has_value()) {
    NotifyPendingCallbacks(DeviceAuthFetchResult{});
    return;
  }

  if (response->has_device_authorization_keys()) {
    if (response->device_authorization_keys().keys().empty()) {
      NotifyPendingCallbacks(DeviceAuthFetchResult{});
      return;
    }

    if (!CoversKeyVersions(
            response->device_authorization_keys(),
            passkey_model_->GetDeviceAuthorizationKeyVersions())) {
      DVLOG(1) << "Fetched keys miss a version required by stored passkeys.";
    }

    DeviceAuthorizationKeys keys = response->device_authorization_keys();
    CachedDeviceAuthorizationKeys cached_keys;
    cached_keys.set_cache_version(
        features::kDeviceAuthorizationKeyCacheVersion.Get());
    *cached_keys.mutable_keys() = keys;
    client_->StoreKeys(
        gaia_id, cached_keys,
        base::BindOnce(&DeviceAuthorizationServiceImpl::OnKeysStored,
                       weak_ptr_factory_.GetWeakPtr(), std::move(keys)));
    return;
  }

  if (response->has_re_auth_params()) {
    NotifyPendingCallbacks(DeviceAuthFetchResult{response->re_auth_params()});
    return;
  }

  NotifyPendingCallbacks(DeviceAuthFetchResult{});
}

void DeviceAuthorizationServiceImpl::OnKeysStored(DeviceAuthorizationKeys keys,
                                                  bool success) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!success) {
    NotifyPendingCallbacks(DeviceAuthFetchResult{});
    return;
  }

  NotifyPendingCallbacks(DeviceAuthFetchResult{std::move(keys)});
}

void DeviceAuthorizationServiceImpl::CancelPendingFetch() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  weak_ptr_factory_.InvalidateWeakPtrs();
  fetcher_->Cancel();
  NotifyPendingCallbacks(DeviceAuthFetchResult{});
}

void DeviceAuthorizationServiceImpl::NotifyPendingCallbacks(
    const DeviceAuthFetchResult& result) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // Reset the state before running the callbacks, as they may start a new
  // fetch.
  pending_gaia_id_.reset();
  std::vector<FetchDeviceAuthKeysCallback> callbacks =
      std::exchange(pending_callbacks_, {});
  for (FetchDeviceAuthKeysCallback& callback : callbacks) {
    std::move(callback).Run(result);
  }
}

void DeviceAuthorizationServiceImpl::UpdateAccountsInCookieJar(
    const signin::AccountsInCookieJarInfo& accounts_in_cookie_jar_info) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!identity_manager_ || !client_ ||
      !accounts_in_cookie_jar_info.AreAccountsFresh()) {
    return;
  }

  base::flat_set<GaiaId> active_gaia_ids;
  for (const gaia::ListedAccount& account :
       accounts_in_cookie_jar_info.GetAllAccounts()) {
    if (!account.gaia_id.empty()) {
      active_gaia_ids.insert(account.gaia_id);
    }
  }
  const CoreAccountInfo primary_account =
      identity_manager_->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin);
  if (!primary_account.gaia.empty()) {
    active_gaia_ids.insert(primary_account.gaia);
  }

  client_->RetainKeysForAccounts(active_gaia_ids);
}

}  // namespace webauthn
