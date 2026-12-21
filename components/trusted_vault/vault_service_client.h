// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_TRUSTED_VAULT_VAULT_SERVICE_CLIENT_H_
#define COMPONENTS_TRUSTED_VAULT_VAULT_SERVICE_CLIENT_H_

#include <memory>
#include <vector>

#include "base/functional/callback_forward.h"
#include "base/types/expected.h"
#include "components/trusted_vault/trusted_vault_connection.h"
#include "components/trusted_vault/trusted_vault_request.h"

struct CoreAccountId;

namespace trusted_vault_pb {
class Vault;
}  // namespace trusted_vault_pb

namespace trusted_vault {

// Low-level client interface for the CryptAuth Vault Service
// (cryptauthvault.googleapis.com) REST API.
// Exposes 1:1 methods for Vault Service wire-protobuf endpoints, handling HTTP
// transport, OAuth token fetching, pagination, and wire-protobuf
// serialization/parsing.
class VaultServiceClient {
 public:
  // Opaque handle representing an in-flight request; destroying it cancels the
  // request. Guaranteed to remain an alias for
  // `TrustedVaultConnection::Request` so callers such as
  // `RecoveryKeyStoreConnectionImpl` can return it directly.
  using Request = TrustedVaultConnection::Request;
  using UpdateVaultCallback =
      base::OnceCallback<void(TrustedVaultRequest::HttpStatus)>;
  // On failure, the error is a non-`kSuccess`
  // `TrustedVaultRequest::HttpStatus`.
  using ListVaultsCallback = base::OnceCallback<void(
      base::expected<std::vector<trusted_vault_pb::Vault>,
                     TrustedVaultRequest::HttpStatus>)>;

  VaultServiceClient() = default;
  VaultServiceClient(const VaultServiceClient&) = delete;
  VaultServiceClient& operator=(const VaultServiceClient&) = delete;
  virtual ~VaultServiceClient() = default;

  // Updates a vault resource for `account_id` via PATCH /v1/vaults/0.
  // `record_fetch_status_callback`, if non-null, is invoked with the HTTP
  // status code and net error of each underlying HTTP request. `callback` must
  // not be null.
  [[nodiscard]] virtual std::unique_ptr<Request> UpdateVault(
      const CoreAccountId& account_id,
      const trusted_vault_pb::Vault& vault,
      TrustedVaultRequest::RecordFetchStatusCallback
          record_fetch_status_callback,
      UpdateVaultCallback callback) = 0;

  // Lists vaults for `account_id` via GET /v1/vaults, following pagination
  // tokens. `record_fetch_status_callback`, if non-null, is invoked with the
  // HTTP status code and net error of each underlying HTTP request (once per
  // page). `callback` must not be null.
  [[nodiscard]] virtual std::unique_ptr<Request> ListVaults(
      const CoreAccountId& account_id,
      TrustedVaultRequest::RecordFetchStatusCallback
          record_fetch_status_callback,
      ListVaultsCallback callback) = 0;
};

}  // namespace trusted_vault

#endif  // COMPONENTS_TRUSTED_VAULT_VAULT_SERVICE_CLIENT_H_
