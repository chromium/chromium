// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_TRUSTED_VAULT_TEST_MOCK_SECURITY_DOMAIN_SERVICE_CLIENT_H_
#define COMPONENTS_TRUSTED_VAULT_TEST_MOCK_SECURITY_DOMAIN_SERVICE_CLIENT_H_

#include <cstdint>
#include <memory>
#include <optional>
#include <set>
#include <string_view>

#include "base/containers/span.h"
#include "base/time/time.h"
#include "components/trusted_vault/proto/vault.pb.h"
#include "components/trusted_vault/security_domain_service_client.h"
#include "components/trusted_vault/trusted_vault_request.h"
#include "components/trusted_vault/trusted_vault_server_constants.h"
#include "testing/gmock/include/gmock/gmock.h"

struct CoreAccountId;

namespace trusted_vault {

// Mock implementation of `SecurityDomainServiceClient` for testing.
class MockSecurityDomainServiceClient : public SecurityDomainServiceClient {
 public:
  MockSecurityDomainServiceClient();
  MockSecurityDomainServiceClient(const MockSecurityDomainServiceClient&) =
      delete;
  MockSecurityDomainServiceClient& operator=(
      const MockSecurityDomainServiceClient&) = delete;
  ~MockSecurityDomainServiceClient() override;

  // SecurityDomainServiceClient:
  MOCK_METHOD(
      std::unique_ptr<Request>,
      JoinSecurityDomains,
      (const CoreAccountId& account_id,
       SecurityDomainId security_domain,
       const trusted_vault_pb::JoinSecurityDomainsRequest& request_proto,
       base::TimeDelta max_retry_duration,
       TrustedVaultRequest::RecordFetchStatusCallback
           record_fetch_status_callback,
       JoinSecurityDomainsCallback callback),
      (override));
  MOCK_METHOD(std::unique_ptr<Request>,
              GetSecurityDomainMember,
              (const CoreAccountId& account_id,
               base::span<const uint8_t> public_key_bytes,
               TrustedVaultRequest::RecordFetchStatusCallback
                   record_fetch_status_callback,
               GetSecurityDomainMemberCallback callback),
              (override));
  MOCK_METHOD(std::unique_ptr<Request>,
              GetSecurityDomain,
              (const CoreAccountId& account_id,
               SecurityDomainId security_domain,
               TrustedVaultRequest::RecordFetchStatusCallback
                   record_fetch_status_callback,
               GetSecurityDomainCallback callback),
              (override));
  MOCK_METHOD(std::unique_ptr<Request>,
              ListSecurityDomainMembers,
              (const CoreAccountId& account_id,
               SecurityDomainId security_domain,
               std::set<trusted_vault_pb::SecurityDomainMember_MemberType>
                   recovery_factor_filter,
               bool force_strong_read,
               base::TimeDelta max_retry_duration,
               TrustedVaultRequest::RecordFetchStatusCallback
                   record_fetch_status_callback,
               ListSecurityDomainMembersPageCallback page_callback,
               ListSecurityDomainMembersCallback completion_callback),
              (override));
  MOCK_METHOD(std::unique_ptr<Request>,
              GetCurrentGaiaPasswordEncryptionKeyData,
              (const CoreAccountId& account_id,
               TrustedVaultRequest::RecordFetchStatusCallback
                   record_fetch_status_callback,
               GetCurrentGaiaPasswordEncryptionKeyDataCallback callback),
              (override));
  MOCK_METHOD(std::unique_ptr<Request>,
              RotateSharedKey,
              (const CoreAccountId& account_id,
               SecurityDomainId security_domain,
               const trusted_vault_pb::RotateSharedKeyRequest& request_proto,
               base::TimeDelta max_retry_duration,
               TrustedVaultRequest::RecordFetchStatusCallback
                   record_fetch_status_callback,
               RotateSharedKeyCallback callback),
              (override));
  MOCK_METHOD(std::unique_ptr<Request>,
              ListProductKeys,
              (const CoreAccountId& account_id,
               std::optional<std::string_view> product_name,
               base::TimeDelta max_retry_duration,
               TrustedVaultRequest::RecordFetchStatusCallback
                   record_fetch_status_callback,
               ListProductKeysCallback callback),
              (override));
  MOCK_METHOD(std::unique_ptr<Request>,
              StoreProductKey,
              (const CoreAccountId& account_id,
               const trusted_vault_pb::StoreProductKeyRequest& request_proto,
               TrustedVaultRequest::RecordFetchStatusCallback
                   record_fetch_status_callback,
               StoreProductKeyCallback callback),
              (override));
};

}  // namespace trusted_vault

#endif  // COMPONENTS_TRUSTED_VAULT_TEST_MOCK_SECURITY_DOMAIN_SERVICE_CLIENT_H_
