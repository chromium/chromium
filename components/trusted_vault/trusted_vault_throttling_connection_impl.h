// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_TRUSTED_VAULT_TRUSTED_VAULT_THROTTLING_CONNECTION_IMPL_H_
#define COMPONENTS_TRUSTED_VAULT_TRUSTED_VAULT_THROTTLING_CONNECTION_IMPL_H_

#include <cstdint>
#include <memory>
#include <string_view>
#include <vector>

#include "base/containers/span.h"
#include "base/time/clock.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/trusted_vault/standalone_trusted_vault_storage.h"
#include "components/trusted_vault/trusted_vault_access_token_fetcher.h"
#include "components/trusted_vault/trusted_vault_connection.h"
#include "components/trusted_vault/trusted_vault_throttling_connection.h"

namespace trusted_vault {

enum class SecurityDomainId;
struct TrustedVaultKeyAndVersion;

class TrustedVaultThrottlingConnectionImpl
    : public TrustedVaultThrottlingConnection {
 public:
  // `storage` is guaranteed to outlive this object.
  TrustedVaultThrottlingConnectionImpl(
      std::unique_ptr<TrustedVaultConnection> delegate,
      ConnectionThrottlingStorage* storage);

  TrustedVaultThrottlingConnectionImpl(
      const TrustedVaultThrottlingConnectionImpl& other) = delete;
  TrustedVaultThrottlingConnectionImpl& operator=(
      const TrustedVaultThrottlingConnectionImpl& other) = delete;
  ~TrustedVaultThrottlingConnectionImpl() override;

  bool AreRequestsThrottled(const CoreAccountInfo& account_info,
                            SecurityDomainId domain) override;
  void RecordFailedRequestForThrottling(const CoreAccountInfo& account_info,
                                        SecurityDomainId domain) override;

  std::unique_ptr<Request> RegisterAuthenticationFactor(
      const CoreAccountInfo& account_info,
      SecurityDomainId security_domain,
      const MemberKeysSource& member_keys_source,
      const SecureBoxPublicKey& authentication_factor_public_key,
      AuthenticationFactorTypeAndRegistrationParams
          authentication_factor_type_and_registration_params,
      RegisterAuthenticationFactorCallback callback) override;

  std::unique_ptr<Request> RegisterLocalDeviceWithoutKeys(
      const CoreAccountInfo& account_info,
      SecurityDomainId security_domain,
      const SecureBoxPublicKey& device_public_key,
      RegisterAuthenticationFactorCallback callback) override;

  std::unique_ptr<Request> ReregisterLocalDevice(
      const CoreAccountInfo& account_info,
      SecurityDomainId security_domain,
      const std::vector<TrustedVaultKeyAndVersion>& trusted_vault_keys,
      const SecureBoxPublicKey& device_public_key,
      RegisterAuthenticationFactorCallback callback) override;

  std::unique_ptr<Request> DownloadNewKeys(
      const CoreAccountInfo& account_info,
      SecurityDomainId security_domain,
      const std::vector<TrustedVaultKeyAndVersion>& known_trusted_vault_keys,
      std::unique_ptr<SecureBoxKeyPair> device_key_pair,
      DownloadNewKeysCallback callback) override;

  std::unique_ptr<Request> DownloadSecurityDomainState(
      const CoreAccountInfo& account_info,
      SecurityDomainId security_domain,
      DownloadSecurityDomainStateCallback callback) override;

  std::unique_ptr<Request> DownloadGaiaPasswordPublicKey(
      const CoreAccountInfo& account_info,
      DownloadGaiaPasswordPublicKeyCallback callback) override;

  std::unique_ptr<Request> RotateSharedKey(
      const CoreAccountInfo& account_info,
      SecurityDomainId security_domain,
      const TrustedVaultKeyAndVersion& last_trusted_vault_key_and_version,
      const std::vector<uint8_t>& new_trusted_vault_key,
      RotateSharedKeyCallback callback) override;

  std::unique_ptr<TrustedVaultConnection::Request>
  DownloadAuthenticationFactorsRegistrationState(
      const CoreAccountInfo& account_info,
      SecurityDomainId security_domain,
      DownloadAuthenticationFactorsRegistrationStateCallback callback,
      base::RepeatingClosure keep_alive_callback) override;

  std::unique_ptr<Request> DownloadAuthenticationFactorsRegistrationState(
      const CoreAccountInfo& account_info,
      SecurityDomainId security_domain,
      std::set<trusted_vault_pb::SecurityDomainMember_MemberType>
          recovery_factor_filter,
      bool force_strong_read,
      DownloadAuthenticationFactorsRegistrationStateCallback callback,
      base::RepeatingClosure keep_alive_callback) override;

  std::unique_ptr<Request> DownloadProductKeys(
      const CoreAccountInfo& account_info,
      std::string_view product_name,
      const std::vector<TrustedVaultKeyAndVersion>& domain_keys,
      DownloadProductKeysCallback callback) override;

  std::unique_ptr<Request> UploadProductKey(
      const CoreAccountInfo& account_info,
      std::string_view product_name,
      const TrustedVaultKeyAndVersion& wrapping_domain_key,
      base::span<const uint8_t> product_key,
      UploadProductKeyCallback callback) override;

  // Specifies how long requests shouldn't be retried after encountering
  // transient error. Note, that this doesn't affect requests related to
  // degraded recoverability.
  // Exposed for testing.
  static constexpr base::TimeDelta kThrottlingDuration = base::Days(1);

  static std::unique_ptr<TrustedVaultThrottlingConnectionImpl> CreateForTesting(
      std::unique_ptr<TrustedVaultConnection> delegate,
      ConnectionThrottlingStorage* storage,
      raw_ptr<base::Clock> clock);

 private:
  TrustedVaultThrottlingConnectionImpl(
      std::unique_ptr<TrustedVaultConnection> delegate,
      ConnectionThrottlingStorage* storage,
      raw_ptr<base::Clock> clock);

  const std::unique_ptr<TrustedVaultConnection> delegate_;
  const raw_ptr<ConnectionThrottlingStorage> storage_;

  // Used to determine current time, set to base::DefaultClock in prod and can
  // be overridden in tests.
  const raw_ptr<base::Clock> clock_;
};

}  // namespace trusted_vault

#endif  // COMPONENTS_TRUSTED_VAULT_TRUSTED_VAULT_THROTTLING_CONNECTION_IMPL_H_
