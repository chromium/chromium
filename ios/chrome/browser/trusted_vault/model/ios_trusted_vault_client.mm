// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/trusted_vault/model/ios_trusted_vault_client.h"

#import <algorithm>
#import <optional>
#import <utility>
#import <vector>

#import "base/feature_list.h"
#import "base/functional/bind.h"
#import "base/functional/callback.h"
#import "base/functional/callback_helpers.h"
#import "base/location.h"
#import "base/notimplemented.h"
#import "base/task/sequenced_task_runner.h"
#import "components/signin/public/identity_manager/account_info.h"
#import "components/trusted_vault/features.h"
#import "components/trusted_vault/trusted_vault_key_and_version.h"
#import "components/trusted_vault/trusted_vault_server_constants.h"
#import "ios/chrome/browser/signin/model/chrome_account_manager_service.h"
#import "ios/chrome/browser/signin/model/trusted_vault/trusted_vault_client_backend.h"
#import "services/network/public/cpp/shared_url_loader_factory.h"

namespace {

void SortByVersionAndRunCallback(
    base::OnceCallback<void(
        const std::vector<trusted_vault::TrustedVaultKeyAndVersion>&)> callback,
    const std::vector<trusted_vault::TrustedVaultKeyAndVersion>& keys) {
  // Key management on iOS is delegated to an external library, so sort
  // defensively to uphold the `TrustedVaultClient::FetchKeys()` ordering
  // contract.
  if (std::ranges::is_sorted(
          keys, {}, &trusted_vault::TrustedVaultKeyAndVersion::version)) {
    std::move(callback).Run(keys);
    return;
  }
  std::vector<trusted_vault::TrustedVaultKeyAndVersion> sorted_keys = keys;
  std::ranges::stable_sort(sorted_keys, {},
                           &trusted_vault::TrustedVaultKeyAndVersion::version);
  std::move(callback).Run(sorted_keys);
}

// Adapts `TrustedVaultClientBackend::GetIsEnrolled()` results to
// `TrustedVaultClient::IsEnrolled()`. Maps `std::nullopt` (unknown/error) to
// `Staleness::kUnknown` with `false`, and confirmed results to
// `Staleness::kFresh`.
void ForwardIsEnrolledResult(
    base::OnceCallback<void(bool, trusted_vault::TrustedVaultClient::Staleness)>
        callback,
    std::optional<bool> is_enrolled) {
  if (!is_enrolled.has_value()) {
    std::move(callback).Run(
        false, trusted_vault::TrustedVaultClient::Staleness::kUnknown);
    return;
  }
  std::move(callback).Run(*is_enrolled,
                          trusted_vault::TrustedVaultClient::Staleness::kFresh);
}

}  // namespace

IOSTrustedVaultClient::IOSTrustedVaultClient(
    ChromeAccountManagerService* account_manager_service,
    signin::IdentityManager* identity_manager,
    TrustedVaultClientBackend* trusted_vault_client_backend,
    scoped_refptr<network::SharedURLLoaderFactory> shared_url_loader_factory,
    trusted_vault::SecurityDomainId security_domain_id)
    : account_manager_service_(account_manager_service),
      backend_(trusted_vault_client_backend),
      security_domain_id_(security_domain_id) {
  DCHECK(account_manager_service_);
  DCHECK(backend_);
}

IOSTrustedVaultClient::~IOSTrustedVaultClient() = default;

void IOSTrustedVaultClient::AddObserver(Observer* observer) {
  backend_->AddObserver(observer, security_domain_id_);
}

void IOSTrustedVaultClient::RemoveObserver(Observer* observer) {
  backend_->RemoveObserver(observer, security_domain_id_);
}

void IOSTrustedVaultClient::FetchKeys(
    const CoreAccountInfo& account_info,
    base::OnceCallback<
        void(const std::vector<trusted_vault::TrustedVaultKeyAndVersion>&)>
        callback) {
  id<SystemIdentity> identity = IdentityForAccount(account_info);
  if (!identity) {
    // Preserve `TrustedVaultClient`'s async contract so callers do not receive
    // re-entrant callbacks.
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(
            std::move(callback),
            std::vector<trusted_vault::TrustedVaultKeyAndVersion>()));
    return;
  }
  backend_->FetchKeys(
      identity, security_domain_id_,
      base::BindOnce(&SortByVersionAndRunCallback, std::move(callback)));
}

void IOSTrustedVaultClient::StoreKeys(
    const GaiaId& gaia_id,
    const std::vector<std::vector<uint8_t>>& keys,
    int last_key_version,
    std::optional<trusted_vault::TrustedVaultUserActionTriggerForUMA> trigger) {
  // Not used on iOS.
  NOTREACHED();
}

void IOSTrustedVaultClient::MarkLocalKeysAsStale(
    const CoreAccountInfo& account_info,
    base::OnceCallback<void(bool)> callback) {
  id<SystemIdentity> identity = IdentityForAccount(account_info);
  if (!identity) {
    // Preserve `TrustedVaultClient`'s async contract to avoid re-entrant
    // callbacks.
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(std::move(callback), false));
    return;
  }
  backend_->MarkLocalKeysAsStale(
      identity, security_domain_id_,
      // Since false positives are allowed in the API, always invoke `callback`
      // with true, indicating that something may have changed.
      base::BindOnce(std::move(callback), true));
}

void IOSTrustedVaultClient::GetIsRecoverabilityDegraded(
    const CoreAccountInfo& account_info,
    base::OnceCallback<void(bool)> callback) {
  id<SystemIdentity> identity = IdentityForAccount(account_info);
  if (!identity) {
    // Preserve `TrustedVaultClient`'s async contract to avoid re-entrant
    // callbacks.
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(std::move(callback), false));
    return;
  }
  backend_->GetDegradedRecoverabilityStatus(identity, security_domain_id_,
                                            std::move(callback));
}

void IOSTrustedVaultClient::AddTrustedRecoveryMethod(
    const GaiaId& gaia_id,
    const std::vector<uint8_t>& public_key,
    int method_type_hint,
    base::OnceCallback<void(bool)> callback) {
  // Not used on iOS.
  NOTREACHED();
}

void IOSTrustedVaultClient::IsEnrolled(
    const CoreAccountInfo& account_info,
    base::OnceCallback<void(bool, Staleness)> callback) {
  id<SystemIdentity> identity = IdentityForAccount(account_info);
  if (!identity) {
    // Preserve `TrustedVaultClient`'s async contract so callers do not receive
    // re-entrant callbacks.
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(std::move(callback), false, Staleness::kUnknown));
    return;
  }
  backend_->GetIsEnrolled(
      identity, security_domain_id_,
      base::BindOnce(&ForwardIsEnrolledResult, std::move(callback)));
}

void IOSTrustedVaultClient::CanEnroll(const CoreAccountInfo& account_info,
                                      base::OnceCallback<void(bool)> callback) {
  // TODO(crbug.com/579292060): Implement for iOS.
  NOTIMPLEMENTED();
  std::move(callback).Run(false);
}

void IOSTrustedVaultClient::Enroll(
    const CoreAccountInfo& account_info,
    base::OnceCallback<void(const std::vector<uint8_t>&, int)> callback) {
  // TODO(crbug.com/579292060): Implement for iOS.
  NOTIMPLEMENTED();
  std::move(callback).Run(std::vector<uint8_t>(), -1);
}

void IOSTrustedVaultClient::ClearLocalDataForAccount(
    const CoreAccountInfo& account_info) {
  id<SystemIdentity> identity = IdentityForAccount(account_info);
  if (!identity) {
    return;
  }
  backend_->ClearLocalData(identity, security_domain_id_, base::DoNothing());
}

id<SystemIdentity> IOSTrustedVaultClient::IdentityForAccount(
    const CoreAccountInfo& account_info) {
  return account_manager_service_->GetIdentityWithGaiaID(account_info.gaia);
}
