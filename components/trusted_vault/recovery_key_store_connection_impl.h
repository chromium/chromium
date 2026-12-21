// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_TRUSTED_VAULT_RECOVERY_KEY_STORE_CONNECTION_IMPL_H_
#define COMPONENTS_TRUSTED_VAULT_RECOVERY_KEY_STORE_CONNECTION_IMPL_H_

#include <memory>

#include "base/memory/scoped_refptr.h"
#include "components/trusted_vault/recovery_key_store_connection.h"

struct CoreAccountInfo;

namespace base {
class Clock;
}

namespace network {
class PendingSharedURLLoaderFactory;
class SharedURLLoaderFactory;
}  // namespace network

namespace trusted_vault {

class TrustedVaultAccessTokenFetcher;
class VaultServiceClient;

// Production implementation of `RecoveryKeyStoreConnection`. Delegates Vault
// RPCs to `VaultServiceClient` and fetches XML certificate chains directly.
class RecoveryKeyStoreConnectionImpl : public RecoveryKeyStoreConnection {
 public:
  // `pending_url_loader_factory` and `vault_service_client` must not be null.
  RecoveryKeyStoreConnectionImpl(
      std::unique_ptr<network::PendingSharedURLLoaderFactory>
          pending_url_loader_factory,
      std::unique_ptr<VaultServiceClient> vault_service_client);
  // TODO(crbug.com/465649495): Remove this transitional overload once callers
  // and unit tests pass `VaultServiceClient` directly.
  RecoveryKeyStoreConnectionImpl(
      std::unique_ptr<network::PendingSharedURLLoaderFactory>
          pending_url_loader_factory,
      std::unique_ptr<TrustedVaultAccessTokenFetcher> access_token_fetcher);
  RecoveryKeyStoreConnectionImpl(const RecoveryKeyStoreConnectionImpl&) =
      delete;
  RecoveryKeyStoreConnectionImpl& operator=(
      const RecoveryKeyStoreConnectionImpl&) = delete;
  ~RecoveryKeyStoreConnectionImpl() override;

  // RecoveryKeyStoreConnection:
  std::unique_ptr<Request> UpdateRecoveryKeyStore(
      const CoreAccountInfo& account_info,
      const trusted_vault_pb::Vault& request,
      UpdateRecoveryKeyStoreCallback callback) override;
  std::unique_ptr<Request> ListRecoveryKeyStores(
      const CoreAccountInfo& account_info,
      ListRecoveryKeyStoresCallback callback) override;
  std::unique_ptr<Request> FetchRecoveryKeyStoreCertificates(
      base::Clock* clock,
      FetchRecoveryKeyStoreCertificatesCallback callback) override;

 private:
  RecoveryKeyStoreConnectionImpl(
      scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory,
      std::unique_ptr<TrustedVaultAccessTokenFetcher> access_token_fetcher);

  scoped_refptr<network::SharedURLLoaderFactory> URLLoaderFactory();

  std::unique_ptr<network::PendingSharedURLLoaderFactory>
      pending_url_loader_factory_;
  scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory_;
  const std::unique_ptr<VaultServiceClient> vault_service_client_;
};

}  // namespace trusted_vault

#endif  // COMPONENTS_TRUSTED_VAULT_RECOVERY_KEY_STORE_CONNECTION_IMPL_H_
