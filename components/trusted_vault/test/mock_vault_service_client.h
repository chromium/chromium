// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_TRUSTED_VAULT_TEST_MOCK_VAULT_SERVICE_CLIENT_H_
#define COMPONENTS_TRUSTED_VAULT_TEST_MOCK_VAULT_SERVICE_CLIENT_H_

#include <memory>

#include "components/trusted_vault/trusted_vault_request.h"
#include "components/trusted_vault/vault_service_client.h"
#include "testing/gmock/include/gmock/gmock.h"

struct CoreAccountId;

namespace trusted_vault_pb {
class Vault;
}  // namespace trusted_vault_pb

namespace trusted_vault {

// Mock implementation of `VaultServiceClient` for testing.
class MockVaultServiceClient : public VaultServiceClient {
 public:
  MockVaultServiceClient();
  MockVaultServiceClient(const MockVaultServiceClient&) = delete;
  MockVaultServiceClient& operator=(const MockVaultServiceClient&) = delete;
  ~MockVaultServiceClient() override;

  // VaultServiceClient:
  MOCK_METHOD(std::unique_ptr<Request>,
              UpdateVault,
              (const CoreAccountId& account_id,
               const trusted_vault_pb::Vault& vault,
               TrustedVaultRequest::RecordFetchStatusCallback
                   record_fetch_status_callback,
               UpdateVaultCallback callback),
              (override));
  MOCK_METHOD(std::unique_ptr<Request>,
              ListVaults,
              (const CoreAccountId& account_id,
               TrustedVaultRequest::RecordFetchStatusCallback
                   record_fetch_status_callback,
               ListVaultsCallback callback),
              (override));
};

}  // namespace trusted_vault

#endif  // COMPONENTS_TRUSTED_VAULT_TEST_MOCK_VAULT_SERVICE_CLIENT_H_
