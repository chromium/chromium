// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/trusted_vault/standalone_trusted_vault_client.h"

#include <algorithm>
#include <optional>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/notimplemented.h"
#include "base/task/sequenced_task_runner.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/trusted_vault/standalone_trusted_vault_frontend.h"
#include "components/trusted_vault/trusted_vault_key_and_version.h"
#include "components/trusted_vault/trusted_vault_server_constants.h"

namespace trusted_vault {

namespace {

void VerifyKeysSortedAndRun(
    base::OnceCallback<void(const std::vector<TrustedVaultKeyAndVersion>&)> cb,
    const std::vector<TrustedVaultKeyAndVersion>& keys) {
  CHECK(std::ranges::is_sorted(keys, {}, &TrustedVaultKeyAndVersion::version));
  std::move(cb).Run(keys);
}

}  // namespace

StandaloneTrustedVaultClient::StandaloneTrustedVaultClient(
    SecurityDomainId security_domain,
    scoped_refptr<StandaloneTrustedVaultFrontend> frontend)
    : security_domain_(security_domain), frontend_(std::move(frontend)) {
  CHECK(frontend_);
  frontend_->RegisterClient(security_domain_, this);
}

StandaloneTrustedVaultClient::~StandaloneTrustedVaultClient() {
  frontend_->UnregisterClient(security_domain_, this);
}

void StandaloneTrustedVaultClient::AddObserver(Observer* observer) {
  observer_list_.AddObserver(observer);
}

void StandaloneTrustedVaultClient::RemoveObserver(Observer* observer) {
  observer_list_.RemoveObserver(observer);
}

void StandaloneTrustedVaultClient::FetchKeys(
    const CoreAccountInfo& account_info,
    base::OnceCallback<void(const std::vector<TrustedVaultKeyAndVersion>&)>
        cb) {
  frontend_->FetchKeys(account_info, security_domain_,
                       base::BindOnce(&VerifyKeysSortedAndRun, std::move(cb)));
}

void StandaloneTrustedVaultClient::StoreKeys(
    const GaiaId& gaia_id,
    const std::vector<std::vector<uint8_t>>& keys,
    int last_key_version,
    std::optional<TrustedVaultUserActionTriggerForUMA> trigger) {
  frontend_->StoreKeys(gaia_id, security_domain_, keys, last_key_version,
                       trigger);
}

void StandaloneTrustedVaultClient::MarkLocalKeysAsStale(
    const CoreAccountInfo& account_info,
    base::OnceCallback<void(bool)> cb) {
  frontend_->MarkLocalKeysAsStale(account_info, security_domain_,
                                  std::move(cb));
}

void StandaloneTrustedVaultClient::GetIsRecoverabilityDegraded(
    const CoreAccountInfo& account_info,
    base::OnceCallback<void(bool)> cb) {
  frontend_->GetIsRecoverabilityDegraded(account_info, security_domain_,
                                         std::move(cb));
}

void StandaloneTrustedVaultClient::AddTrustedRecoveryMethod(
    const GaiaId& gaia_id,
    const std::vector<uint8_t>& public_key,
    int method_type_hint,
    base::OnceCallback<void(bool)> cb) {
  frontend_->AddTrustedRecoveryMethod(gaia_id, security_domain_, public_key,
                                      method_type_hint, std::move(cb));
}

void StandaloneTrustedVaultClient::IsEnrolled(
    const CoreAccountInfo& account_info,
    base::OnceCallback<void(bool, Staleness)> cb) {
  CHECK(cb);
  // TODO(crbug.com/540854648): Implement for desktop.
  NOTIMPLEMENTED();
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(std::move(cb), false, Staleness::kUnknown));
}

void StandaloneTrustedVaultClient::CanEnroll(
    const CoreAccountInfo& account_info,
    base::OnceCallback<void(bool)> cb) {
  frontend_->CanEnroll(account_info, security_domain_, std::move(cb));
}

void StandaloneTrustedVaultClient::Enroll(
    const CoreAccountInfo& account_info,
    base::OnceCallback<void(const std::vector<uint8_t>&, int)> cb) {
  frontend_->Enroll(account_info, security_domain_, std::move(cb));
}

void StandaloneTrustedVaultClient::ClearLocalDataForAccount(
    const CoreAccountInfo& account_info) {
  frontend_->ClearLocalDataForAccount(account_info, security_domain_);
}

void StandaloneTrustedVaultClient::WaitForIdleForTesting(
    base::OnceClosure cb) const {
  frontend_->WaitForIdleForTesting(std::move(cb));
}

void StandaloneTrustedVaultClient::
    GetLastAddedRecoveryMethodPublicKeyForTesting(
        base::OnceCallback<void(const std::vector<uint8_t>&)> callback) {
  frontend_->GetLastAddedRecoveryMethodPublicKeyForTesting(std::move(callback));
}

void StandaloneTrustedVaultClient::NotifyTrustedVaultKeysChanged(
    std::optional<TrustedVaultUserActionTriggerForUMA> trigger) {
  for (Observer& observer : observer_list_) {
    observer.OnTrustedVaultKeysChanged(trigger);
  }
}

void StandaloneTrustedVaultClient::NotifyRecoverabilityDegradedChanged() {
  for (Observer& observer : observer_list_) {
    observer.OnTrustedVaultRecoverabilityChanged();
  }
}

}  // namespace trusted_vault
