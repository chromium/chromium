// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_TRUSTED_VAULT_VAULT_SERVICE_CLIENT_IMPL_H_
#define COMPONENTS_TRUSTED_VAULT_VAULT_SERVICE_CLIENT_IMPL_H_

#include <memory>

#include "base/memory/scoped_refptr.h"
#include "base/sequence_checker.h"
#include "components/trusted_vault/trusted_vault_request.h"
#include "components/trusted_vault/vault_service_client.h"

struct CoreAccountId;

namespace network {
class PendingSharedURLLoaderFactory;
class SharedURLLoaderFactory;
}  // namespace network

namespace trusted_vault_pb {
class Vault;
}  // namespace trusted_vault_pb

namespace trusted_vault {

class TrustedVaultAccessTokenFetcher;

// Production implementation of `VaultServiceClient` using `TrustedVaultRequest`
// over `SharedURLLoaderFactory`.
// May be constructed on the UI thread and used/destroyed on the target
// sequence.
class VaultServiceClientImpl : public VaultServiceClient {
 public:
  // `pending_url_loader_factory` and `access_token_fetcher` must not be null.
  VaultServiceClientImpl(
      std::unique_ptr<network::PendingSharedURLLoaderFactory>
          pending_url_loader_factory,
      std::unique_ptr<TrustedVaultAccessTokenFetcher> access_token_fetcher);

  VaultServiceClientImpl(const VaultServiceClientImpl&) = delete;
  VaultServiceClientImpl& operator=(const VaultServiceClientImpl&) = delete;
  ~VaultServiceClientImpl() override;

  // VaultServiceClient:
  std::unique_ptr<Request> UpdateVault(
      const CoreAccountId& account_id,
      const trusted_vault_pb::Vault& vault,
      TrustedVaultRequest::RecordFetchStatusCallback
          record_fetch_status_callback,
      UpdateVaultCallback callback) override;
  std::unique_ptr<Request> ListVaults(
      const CoreAccountId& account_id,
      TrustedVaultRequest::RecordFetchStatusCallback
          record_fetch_status_callback,
      ListVaultsCallback callback) override;

 private:
  // `SharedURLLoaderFactory` is created lazily so this class can be constructed
  // on the UI thread and used on the target sequence.
  const scoped_refptr<network::SharedURLLoaderFactory>&
  GetOrCreateURLLoaderFactory();

  std::unique_ptr<network::PendingSharedURLLoaderFactory>
      pending_url_loader_factory_;
  const std::unique_ptr<TrustedVaultAccessTokenFetcher> access_token_fetcher_;
  scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory_;

  SEQUENCE_CHECKER(sequence_checker_);
};

}  // namespace trusted_vault

#endif  // COMPONENTS_TRUSTED_VAULT_VAULT_SERVICE_CLIENT_IMPL_H_
