// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_TRUSTED_VAULT_TEST_MOCK_TRUSTED_VAULT_THROTTLING_CONNECTION_H_
#define COMPONENTS_TRUSTED_VAULT_TEST_MOCK_TRUSTED_VAULT_THROTTLING_CONNECTION_H_

#include <cstdint>
#include <memory>
#include <string_view>
#include <vector>

#include "base/containers/span.h"
#include "base/functional/callback.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/trusted_vault/securebox.h"
#include "components/trusted_vault/trusted_vault_throttling_connection.h"
#include "testing/gmock/include/gmock/gmock.h"

namespace trusted_vault {

struct TrustedVaultKeyAndVersion;

class MockTrustedVaultThrottlingConnection
    : public TrustedVaultThrottlingConnection {
 public:
  MockTrustedVaultThrottlingConnection();
  ~MockTrustedVaultThrottlingConnection() override;
  MOCK_METHOD(std::unique_ptr<Request>,
              RegisterAuthenticationFactor,
              (const CoreAccountInfo& account_info,
               SecurityDomainId security_domain,
               const MemberKeysSource& member_keys_source,
               const SecureBoxPublicKey& authentication_factor_public_key,
               AuthenticationFactorTypeAndRegistrationParams
                   authentication_factor_type_and_registration_params,
               RegisterAuthenticationFactorCallback callback),
              (override));
  MOCK_METHOD(std::unique_ptr<Request>,
              RegisterLocalDeviceWithoutKeys,
              (const CoreAccountInfo& account_info,
               SecurityDomainId security_domain,
               const SecureBoxPublicKey& device_public_key,
               RegisterAuthenticationFactorCallback callback),
              (override));
  MOCK_METHOD(std::unique_ptr<Request>,
              ReregisterLocalDevice,
              (const CoreAccountInfo& account_info,
               SecurityDomainId security_domain,
               const std::vector<TrustedVaultKeyAndVersion>& trusted_vault_keys,
               const SecureBoxPublicKey& device_public_key,
               RegisterAuthenticationFactorCallback callback),
              (override));
  MOCK_METHOD(
      std::unique_ptr<Request>,
      DownloadNewKeys,
      (const CoreAccountInfo& account_info,
       SecurityDomainId security_domain,
       const std::vector<TrustedVaultKeyAndVersion>& known_trusted_vault_keys,
       std::unique_ptr<SecureBoxKeyPair> device_key_pair,
       DownloadNewKeysCallback callback),
      (override));
  MOCK_METHOD(std::unique_ptr<Request>,
              DownloadSecurityDomainState,
              (const CoreAccountInfo& account_info,
               SecurityDomainId security_domain,
               DownloadSecurityDomainStateCallback callback),
              (override));
  MOCK_METHOD(std::unique_ptr<Request>,
              DownloadGaiaPasswordPublicKey,
              (const CoreAccountInfo& account_info,
               DownloadGaiaPasswordPublicKeyCallback callback),
              (override));
  MOCK_METHOD(
      std::unique_ptr<Request>,
      RotateSharedKey,
      (const CoreAccountInfo& account_info,
       SecurityDomainId security_domain,
       const TrustedVaultKeyAndVersion& last_trusted_vault_key_and_version,
       const std::vector<uint8_t>& new_trusted_vault_key,
       RotateSharedKeyCallback callback),
      (override));
  MOCK_METHOD(std::unique_ptr<Request>,
              DownloadAuthenticationFactorsRegistrationState,
              (const CoreAccountInfo& account_info,
               SecurityDomainId security_domain,
               DownloadAuthenticationFactorsRegistrationStateCallback callback,
               base::RepeatingClosure keep_alive_callback),
              (override));
  MOCK_METHOD(std::unique_ptr<Request>,
              DownloadAuthenticationFactorsRegistrationState,
              (const CoreAccountInfo& account_info,
               SecurityDomainId security_domain,
               std::set<trusted_vault_pb::SecurityDomainMember_MemberType>
                   recovery_factor_filter,
               bool force_strong_read,
               DownloadAuthenticationFactorsRegistrationStateCallback callback,
               base::RepeatingClosure keep_alive_callback),
              (override));
  MOCK_METHOD(std::unique_ptr<Request>,
              DownloadProductKeys,
              (const CoreAccountInfo& account_info,
               std::string_view product_name,
               const std::vector<TrustedVaultKeyAndVersion>& domain_keys,
               DownloadProductKeysCallback callback),
              (override));
  MOCK_METHOD(std::unique_ptr<Request>,
              UploadProductKey,
              (const CoreAccountInfo& account_info,
               std::string_view product_name,
               const TrustedVaultKeyAndVersion& wrapping_domain_key,
               base::span<const uint8_t> product_key,
               UploadProductKeyCallback callback),
              (override));
  MOCK_METHOD(bool,
              AreRequestsThrottled,
              (const CoreAccountInfo& account_info, SecurityDomainId domain),
              (override));
  MOCK_METHOD(void,
              RecordFailedRequestForThrottling,
              (const CoreAccountInfo& account_info, SecurityDomainId domain),
              (override));
};

}  // namespace trusted_vault

#endif  // COMPONENTS_TRUSTED_VAULT_TEST_MOCK_TRUSTED_VAULT_THROTTLING_CONNECTION_H_
