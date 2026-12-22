// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_TRUSTED_VAULT_SECURITY_DOMAIN_SERVICE_CLIENT_IMPL_H_
#define COMPONENTS_TRUSTED_VAULT_SECURITY_DOMAIN_SERVICE_CLIENT_IMPL_H_

#include <cstdint>
#include <memory>
#include <optional>
#include <set>
#include <string_view>

#include "base/containers/span.h"
#include "base/memory/scoped_refptr.h"
#include "base/sequence_checker.h"
#include "base/time/time.h"
#include "components/trusted_vault/proto/vault.pb.h"
#include "components/trusted_vault/security_domain_service_client.h"
#include "components/trusted_vault/trusted_vault_request.h"
#include "url/gurl.h"

struct CoreAccountId;

namespace network {
class PendingSharedURLLoaderFactory;
class SharedURLLoaderFactory;
}  // namespace network

namespace trusted_vault {

enum class SecurityDomainId;
class TrustedVaultAccessTokenFetcher;

// Production implementation of `SecurityDomainServiceClient` using
// `TrustedVaultRequest` over `SharedURLLoaderFactory`.
// May be created on one sequence (e.g. the UI thread) and must be used and
// destroyed on a single sequence (e.g. the trusted vault backend sequence or
// the UI thread).
class SecurityDomainServiceClientImpl : public SecurityDomainServiceClient {
 public:
  // `trusted_vault_service_url` must be valid. `pending_url_loader_factory` and
  // `access_token_fetcher` must not be null.
  SecurityDomainServiceClientImpl(
      const GURL& trusted_vault_service_url,
      std::unique_ptr<network::PendingSharedURLLoaderFactory>
          pending_url_loader_factory,
      std::unique_ptr<TrustedVaultAccessTokenFetcher> access_token_fetcher);
  SecurityDomainServiceClientImpl(const SecurityDomainServiceClientImpl&) =
      delete;
  SecurityDomainServiceClientImpl& operator=(
      const SecurityDomainServiceClientImpl&) = delete;
  ~SecurityDomainServiceClientImpl() override;

  // SecurityDomainServiceClient:
  std::unique_ptr<Request> JoinSecurityDomains(
      const CoreAccountId& account_id,
      SecurityDomainId security_domain,
      const trusted_vault_pb::JoinSecurityDomainsRequest& request,
      base::TimeDelta max_retry_duration,
      TrustedVaultRequest::RecordFetchStatusCallback
          record_fetch_status_callback,
      JoinSecurityDomainsCallback callback) override;

  std::unique_ptr<Request> GetSecurityDomainMember(
      const CoreAccountId& account_id,
      base::span<const uint8_t> public_key_bytes,
      TrustedVaultRequest::RecordFetchStatusCallback
          record_fetch_status_callback,
      GetSecurityDomainMemberCallback callback) override;

  std::unique_ptr<Request> GetSecurityDomain(
      const CoreAccountId& account_id,
      SecurityDomainId security_domain,
      TrustedVaultRequest::RecordFetchStatusCallback
          record_fetch_status_callback,
      GetSecurityDomainCallback callback) override;

  std::unique_ptr<Request> ListSecurityDomainMembers(
      const CoreAccountId& account_id,
      SecurityDomainId security_domain,
      std::set<trusted_vault_pb::SecurityDomainMember_MemberType>
          recovery_factor_filter,
      bool force_strong_read,
      base::TimeDelta max_retry_duration,
      TrustedVaultRequest::RecordFetchStatusCallback
          record_fetch_status_callback,
      ListSecurityDomainMembersPageCallback page_callback,
      ListSecurityDomainMembersCallback completion_callback) override;

  std::unique_ptr<Request> GetCurrentGaiaPasswordEncryptionKeyData(
      const CoreAccountId& account_id,
      TrustedVaultRequest::RecordFetchStatusCallback
          record_fetch_status_callback,
      GetCurrentGaiaPasswordEncryptionKeyDataCallback callback) override;

  std::unique_ptr<Request> RotateSharedKey(
      const CoreAccountId& account_id,
      SecurityDomainId security_domain,
      const trusted_vault_pb::RotateSharedKeyRequest& request,
      base::TimeDelta max_retry_duration,
      TrustedVaultRequest::RecordFetchStatusCallback
          record_fetch_status_callback,
      RotateSharedKeyCallback callback) override;

  std::unique_ptr<Request> ListProductKeys(
      const CoreAccountId& account_id,
      std::optional<std::string_view> product_name,
      base::TimeDelta max_retry_duration,
      TrustedVaultRequest::RecordFetchStatusCallback
          record_fetch_status_callback,
      ListProductKeysCallback callback) override;

  std::unique_ptr<Request> StoreProductKey(
      const CoreAccountId& account_id,
      const trusted_vault_pb::StoreProductKeyRequest& request,
      TrustedVaultRequest::RecordFetchStatusCallback
          record_fetch_status_callback,
      StoreProductKeyCallback callback) override;

 private:
  // `SharedURLLoaderFactory` is created lazily so it binds to the sequence on
  // which requests are made rather than the constructor's sequence.
  const scoped_refptr<network::SharedURLLoaderFactory>&
  GetOrCreateURLLoaderFactory();

  std::unique_ptr<network::PendingSharedURLLoaderFactory>
      pending_url_loader_factory_;
  const std::unique_ptr<TrustedVaultAccessTokenFetcher> access_token_fetcher_;

  // Instantiated upon first need using `pending_url_loader_factory_`.
  scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory_;

  const GURL trusted_vault_service_url_;
  SEQUENCE_CHECKER(sequence_checker_);
};

}  // namespace trusted_vault

#endif  // COMPONENTS_TRUSTED_VAULT_SECURITY_DOMAIN_SERVICE_CLIENT_IMPL_H_
