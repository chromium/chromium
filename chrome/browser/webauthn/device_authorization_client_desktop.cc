// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/webauthn/device_authorization_client_desktop.h"

#include <utility>
#include <vector>

#include "base/check.h"
#include "base/check_deref.h"
#include "base/containers/flat_set.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/memory/scoped_refptr.h"
#include "base/sequence_checker.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/task_traits.h"
#include "base/task/thread_pool.h"
#include "chrome/browser/webauthn/device_authorization_storage_desktop.h"
#include "components/os_crypt/async/browser/os_crypt_async.h"
#include "components/os_crypt/async/common/encryptor.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/trusted_vault/trusted_vault_client.h"
#include "components/trusted_vault/trusted_vault_key_and_version.h"
#include "components/trusted_vault/trusted_vault_server_constants.h"
#include "components/webauthn/core/browser/device_authorization/device_authorization_types.h"
#include "components/webauthn/core/browser/device_authorization/proto/device_authorization_key.pb.h"
#include "components/webauthn/core/browser/device_authorization/proto/device_authorization_local_storage.pb.h"
#include "google_apis/gaia/gaia_id.h"

namespace webauthn {

DeviceAuthorizationClientDesktop::DeviceAuthorizationClientDesktop(
    const base::FilePath& profile_path,
    os_crypt_async::OSCryptAsync* os_crypt_async,
    signin::IdentityManager* identity_manager,
    trusted_vault::TrustedVaultClient* passkeys_trusted_vault_client)
    : identity_manager_(CHECK_DEREF(identity_manager)),
      passkeys_trusted_vault_client_(passkeys_trusted_vault_client) {
  CHECK(os_crypt_async);
  os_crypt_async->GetInstance(
      base::BindOnce(&DeviceAuthorizationClientDesktop::OnEncryptorReceived,
                     weak_ptr_factory_.GetWeakPtr(),
                     profile_path.Append(kDeviceAuthorizationKeysFileName)));
}

DeviceAuthorizationClientDesktop::~DeviceAuthorizationClientDesktop() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
}

void DeviceAuthorizationClientDesktop::GetCachedKeys(
    const GaiaId& gaia_id,
    GetCachedKeysCallback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(callback);
  if (!storage_) {
    pending_tasks_.push_back(base::BindOnce(
        &DeviceAuthorizationClientDesktop::GetCachedKeys,
        weak_ptr_factory_.GetWeakPtr(), gaia_id, std::move(callback)));
    return;
  }
  storage_.AsyncCall(&DeviceAuthorizationStorageDesktop::GetCachedKeys)
      .WithArgs(gaia_id)
      .Then(std::move(callback));
}

void DeviceAuthorizationClientDesktop::StoreKeys(
    const GaiaId& gaia_id,
    const CachedDeviceAuthorizationKeys& keys,
    StoreKeysCallback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(callback);
  if (!storage_) {
    pending_tasks_.push_back(base::BindOnce(
        &DeviceAuthorizationClientDesktop::StoreKeys,
        weak_ptr_factory_.GetWeakPtr(), gaia_id, keys, std::move(callback)));
    return;
  }
  storage_.AsyncCall(&DeviceAuthorizationStorageDesktop::StoreKeys)
      .WithArgs(gaia_id, keys)
      .Then(std::move(callback));
}

void DeviceAuthorizationClientDesktop::PopulatePlatformData(
    const GaiaId& gaia_id,
    sync_pb::GetDeviceAuthorizationKeyRequest request,
    PopulatePlatformDataCallback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(callback);
  if (!passkeys_trusted_vault_client_) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(std::move(callback), std::move(request)));
    return;
  }

  const CoreAccountInfo account_info =
      identity_manager_->FindExtendedAccountInfoByGaiaId(gaia_id)
          .GetCoreAccountInfo();
  if (account_info.IsEmpty()) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(std::move(callback), std::move(request)));
    return;
  }

  passkeys_trusted_vault_client_->FetchKeys(
      account_info,
      base::BindOnce(
          &DeviceAuthorizationClientDesktop::OnPasskeyTrustedVaultKeysFetched,
          weak_ptr_factory_.GetWeakPtr(), std::move(request),
          std::move(callback)));
}

void DeviceAuthorizationClientDesktop::RetainKeysForAccounts(
    const base::flat_set<GaiaId>& active_gaia_ids) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!storage_) {
    pending_tasks_.push_back(
        base::BindOnce(&DeviceAuthorizationClientDesktop::RetainKeysForAccounts,
                       weak_ptr_factory_.GetWeakPtr(), active_gaia_ids));
    return;
  }
  storage_.AsyncCall(&DeviceAuthorizationStorageDesktop::RetainKeysForAccounts)
      .WithArgs(active_gaia_ids);
}

void DeviceAuthorizationClientDesktop::OnEncryptorReceived(
    base::FilePath file_path,
    scoped_refptr<os_crypt_async::Encryptor> encryptor) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(encryptor);
  storage_.emplace(base::ThreadPool::CreateSequencedTaskRunner(
                       {base::MayBlock(), base::TaskPriority::USER_VISIBLE,
                        base::TaskShutdownBehavior::SKIP_ON_SHUTDOWN}),
                   std::move(file_path), std::move(encryptor));
  for (base::OnceClosure& task : std::exchange(pending_tasks_, {})) {
    std::move(task).Run();
  }
}

void DeviceAuthorizationClientDesktop::OnPasskeyTrustedVaultKeysFetched(
    sync_pb::GetDeviceAuthorizationKeyRequest request,
    PopulatePlatformDataCallback callback,
    const std::vector<trusted_vault::TrustedVaultKeyAndVersion>& keys) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  TrustedVaultKeyAvailability* availability =
      request.add_trusted_vault_key_availability();
  availability->set_security_domain(trusted_vault::kPasskeysSecurityDomainName);
  availability->set_key_available(!keys.empty());
  std::move(callback).Run(std::move(request));
}

}  // namespace webauthn
