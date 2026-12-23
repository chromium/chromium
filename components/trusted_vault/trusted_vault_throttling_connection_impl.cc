// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/trusted_vault/trusted_vault_throttling_connection_impl.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string_view>
#include <utility>
#include <vector>

#include "base/containers/span.h"
#include "base/memory/ptr_util.h"
#include "base/time/clock.h"
#include "base/time/default_clock.h"
#include "components/trusted_vault/proto_time_conversion.h"
#include "components/trusted_vault/securebox.h"
#include "components/trusted_vault/trusted_vault_key_and_version.h"
#include "components/trusted_vault/trusted_vault_server_constants.h"

namespace trusted_vault {

TrustedVaultThrottlingConnectionImpl::TrustedVaultThrottlingConnectionImpl(
    std::unique_ptr<TrustedVaultConnection> delegate,
    ConnectionThrottlingStorage* storage)
    : TrustedVaultThrottlingConnectionImpl(std::move(delegate),
                                           storage,
                                           base::DefaultClock::GetInstance()) {}

TrustedVaultThrottlingConnectionImpl::TrustedVaultThrottlingConnectionImpl(
    std::unique_ptr<TrustedVaultConnection> delegate,
    ConnectionThrottlingStorage* storage,
    raw_ptr<base::Clock> clock)
    : delegate_(std::move(delegate)), storage_(storage), clock_(clock) {
  CHECK(delegate_);
  CHECK(storage_);
  CHECK(clock_);
}

// static
std::unique_ptr<TrustedVaultThrottlingConnectionImpl>
TrustedVaultThrottlingConnectionImpl::CreateForTesting(
    std::unique_ptr<TrustedVaultConnection> delegate,
    ConnectionThrottlingStorage* storage,
    raw_ptr<base::Clock> clock) {
  return base::WrapUnique(new TrustedVaultThrottlingConnectionImpl(
      std::move(delegate), storage, clock));
}

TrustedVaultThrottlingConnectionImpl::~TrustedVaultThrottlingConnectionImpl() =
    default;

bool TrustedVaultThrottlingConnectionImpl::AreRequestsThrottled(
    const CoreAccountInfo& account_info,
    SecurityDomainId domain) {
  const int64_t last_failed_request_millis =
      storage_->GetLastFailedRequestMillis(account_info.gaia, domain);
  if (last_failed_request_millis == 0) {
    // No failed requests recorded yet, so not throttled.
    return false;
  }

  const base::Time current_time = clock_->Now();
  base::Time last_failed_request_time =
      ProtoTimeToTime(last_failed_request_millis);

  // Fix |last_failed_request_time| if it's set to the future.
  if (last_failed_request_time > current_time) {
    // Immediately unthrottle, but don't write new state to the file.
    last_failed_request_time = base::Time();
  }

  return last_failed_request_time + kThrottlingDuration > current_time;
}

void TrustedVaultThrottlingConnectionImpl::RecordFailedRequestForThrottling(
    const CoreAccountInfo& account_info,
    SecurityDomainId domain) {
  storage_->SetLastFailedRequestMillis(account_info.gaia, domain,
                                       TimeToProtoTime(clock_->Now()));
}

std::unique_ptr<TrustedVaultConnection::Request>
TrustedVaultThrottlingConnectionImpl::RegisterAuthenticationFactor(
    const CoreAccountInfo& account_info,
    SecurityDomainId security_domain,
    const MemberKeysSource& member_keys_source,
    const SecureBoxPublicKey& authentication_factor_public_key,
    AuthenticationFactorTypeAndRegistrationParams
        authentication_factor_type_and_registration_params,
    RegisterAuthenticationFactorCallback callback) {
  return delegate_->RegisterAuthenticationFactor(
      account_info, security_domain, member_keys_source,
      authentication_factor_public_key,
      authentication_factor_type_and_registration_params, std::move(callback));
}

std::unique_ptr<TrustedVaultConnection::Request>
TrustedVaultThrottlingConnectionImpl::RegisterLocalDeviceWithoutKeys(
    const CoreAccountInfo& account_info,
    SecurityDomainId security_domain,
    const SecureBoxPublicKey& device_public_key,
    RegisterAuthenticationFactorCallback callback) {
  return delegate_->RegisterLocalDeviceWithoutKeys(
      account_info, security_domain, device_public_key, std::move(callback));
}

std::unique_ptr<TrustedVaultConnection::Request>
TrustedVaultThrottlingConnectionImpl::ReregisterLocalDevice(
    const CoreAccountInfo& account_info,
    SecurityDomainId security_domain,
    const std::vector<TrustedVaultKeyAndVersion>& trusted_vault_keys,
    const SecureBoxPublicKey& device_public_key,
    RegisterAuthenticationFactorCallback callback) {
  return delegate_->ReregisterLocalDevice(account_info, security_domain,
                                          trusted_vault_keys, device_public_key,
                                          std::move(callback));
}

std::unique_ptr<TrustedVaultConnection::Request>
TrustedVaultThrottlingConnectionImpl::DownloadNewKeys(
    const CoreAccountInfo& account_info,
    SecurityDomainId security_domain,
    const std::vector<TrustedVaultKeyAndVersion>& known_trusted_vault_keys,
    std::unique_ptr<SecureBoxKeyPair> device_key_pair,
    DownloadNewKeysCallback callback) {
  return delegate_->DownloadNewKeys(
      account_info, security_domain, known_trusted_vault_keys,
      std::move(device_key_pair), std::move(callback));
}

std::unique_ptr<TrustedVaultConnection::Request>
TrustedVaultThrottlingConnectionImpl::DownloadSecurityDomainState(
    const CoreAccountInfo& account_info,
    SecurityDomainId security_domain,
    DownloadSecurityDomainStateCallback callback) {
  return delegate_->DownloadSecurityDomainState(account_info, security_domain,
                                                std::move(callback));
}

std::unique_ptr<TrustedVaultConnection::Request>
TrustedVaultThrottlingConnectionImpl::DownloadGaiaPasswordPublicKey(
    const CoreAccountInfo& account_info,
    DownloadGaiaPasswordPublicKeyCallback callback) {
  return delegate_->DownloadGaiaPasswordPublicKey(account_info,
                                                  std::move(callback));
}

std::unique_ptr<TrustedVaultConnection::Request>
TrustedVaultThrottlingConnectionImpl::RotateSharedKey(
    const CoreAccountInfo& account_info,
    SecurityDomainId security_domain,
    const TrustedVaultKeyAndVersion& last_trusted_vault_key_and_version,
    const std::vector<uint8_t>& new_trusted_vault_key,
    RotateSharedKeyCallback callback) {
  return delegate_->RotateSharedKey(account_info, security_domain,
                                    last_trusted_vault_key_and_version,
                                    new_trusted_vault_key, std::move(callback));
}

std::unique_ptr<TrustedVaultConnection::Request>
TrustedVaultThrottlingConnectionImpl::
    DownloadAuthenticationFactorsRegistrationState(
        const CoreAccountInfo& account_info,
        SecurityDomainId security_domain,
        DownloadAuthenticationFactorsRegistrationStateCallback callback,
        base::RepeatingClosure keep_alive_callback) {
  return delegate_->DownloadAuthenticationFactorsRegistrationState(
      account_info, security_domain, std::move(callback), keep_alive_callback);
}

std::unique_ptr<TrustedVaultConnection::Request>
TrustedVaultThrottlingConnectionImpl::
    DownloadAuthenticationFactorsRegistrationState(
        const CoreAccountInfo& account_info,
        SecurityDomainId security_domain,
        std::set<trusted_vault_pb::SecurityDomainMember_MemberType>
            recovery_factor_filter,
        bool force_strong_read,
        DownloadAuthenticationFactorsRegistrationStateCallback callback,
        base::RepeatingClosure keep_alive_callback) {
  return delegate_->DownloadAuthenticationFactorsRegistrationState(
      account_info, security_domain, std::move(recovery_factor_filter),
      force_strong_read, std::move(callback), std::move(keep_alive_callback));
}

std::unique_ptr<TrustedVaultConnection::Request>
TrustedVaultThrottlingConnectionImpl::DownloadProductKeys(
    const CoreAccountInfo& account_info,
    std::string_view product_name,
    const std::vector<TrustedVaultKeyAndVersion>& domain_keys,
    DownloadProductKeysCallback callback) {
  return delegate_->DownloadProductKeys(account_info, product_name, domain_keys,
                                        std::move(callback));
}

std::unique_ptr<TrustedVaultConnection::Request>
TrustedVaultThrottlingConnectionImpl::UploadProductKey(
    const CoreAccountInfo& account_info,
    std::string_view product_name,
    const TrustedVaultKeyAndVersion& wrapping_domain_key,
    base::span<const uint8_t> product_key,
    UploadProductKeyCallback callback) {
  return delegate_->UploadProductKey(account_info, product_name,
                                     wrapping_domain_key, product_key,
                                     std::move(callback));
}

}  // namespace trusted_vault
