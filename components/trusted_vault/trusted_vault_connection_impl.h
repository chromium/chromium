// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_TRUSTED_VAULT_TRUSTED_VAULT_CONNECTION_IMPL_H_
#define COMPONENTS_TRUSTED_VAULT_TRUSTED_VAULT_CONNECTION_IMPL_H_

#include <cstdint>
#include <memory>
#include <set>
#include <string_view>
#include <vector>

#include "base/containers/span.h"
#include "base/time/time.h"
#include "components/trusted_vault/securebox.h"
#include "components/trusted_vault/trusted_vault_connection.h"

class GURL;

namespace network {
class PendingSharedURLLoaderFactory;
}  // namespace network

namespace trusted_vault {

enum class SecurityDomainId;
class SecurityDomainServiceClient;
class TrustedVaultAccessTokenFetcher;
struct TrustedVaultKeyAndVersion;
enum class TrustedVaultURLFetchReasonForUMA;

// This class is created on UI thread and used/destroyed on trusted vault
// backend thread.
class TrustedVaultConnectionImpl : public TrustedVaultConnection {
 public:
  using JoinSecurityDomainsCallback =
      base::OnceCallback<void(TrustedVaultRegistrationStatus,
                              int /*last_key_version=*/)>;

  // Specifies how long JoinSecurityDomainRequest could be delayed due to
  // retries in case of transient errors. Exposed for testing.
  static constexpr base::TimeDelta kMaxJoinSecurityDomainRetryDuration =
      base::Hours(1);
  // Specifies how long each underlying HTTP request made during
  // `RotateSharedKeyRequest` could be delayed due to retries in case of
  // transient errors. Exposed for testing.
  static constexpr base::TimeDelta kMaxKeyRotationRetryDuration =
      base::Seconds(10);

  // `security_domain_service_client` must not be null.
  // When `allow_silent_security_domain_creation` is false (default) and
  // `kTrustedVaultClearLocalStateOnReset` is enabled,
  // `RegisterAuthenticationFactor()` rejects calls without known positive key
  // versions (> 0) to prevent accidentally creating a new security domain.
  explicit TrustedVaultConnectionImpl(
      std::unique_ptr<SecurityDomainServiceClient>
          security_domain_service_client,
      bool allow_silent_security_domain_creation = false);
  TrustedVaultConnectionImpl(
      const GURL& trusted_vault_service_url,
      std::unique_ptr<network::PendingSharedURLLoaderFactory>
          pending_url_loader_factory,
      std::unique_ptr<TrustedVaultAccessTokenFetcher> access_token_fetcher,
      bool allow_silent_security_domain_creation = false);

  TrustedVaultConnectionImpl(const TrustedVaultConnectionImpl& other) = delete;
  TrustedVaultConnectionImpl& operator=(
      const TrustedVaultConnectionImpl& other) = delete;
  ~TrustedVaultConnectionImpl() override;

  // TrustedVaultConnection:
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

 private:
  std::unique_ptr<Request> SendJoinSecurityDomainsRequest(
      const CoreAccountInfo& account_info,
      SecurityDomainId security_domain,
      const MemberKeysSource& member_keys_source,
      const SecureBoxPublicKey& authentication_factor_public_key,
      AuthenticationFactorTypeAndRegistrationParams
          authentication_factor_type_and_registration_params,
      base::TimeDelta max_retry_duration,
      TrustedVaultURLFetchReasonForUMA uma_reason,
      JoinSecurityDomainsCallback callback);

  const std::unique_ptr<SecurityDomainServiceClient>
      security_domain_service_client_;
  const bool allow_silent_security_domain_creation_;
};

}  // namespace trusted_vault

#endif  // COMPONENTS_TRUSTED_VAULT_TRUSTED_VAULT_CONNECTION_IMPL_H_
