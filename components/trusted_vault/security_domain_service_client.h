// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_TRUSTED_VAULT_SECURITY_DOMAIN_SERVICE_CLIENT_H_
#define COMPONENTS_TRUSTED_VAULT_SECURITY_DOMAIN_SERVICE_CLIENT_H_

#include <cstdint>
#include <memory>
#include <optional>
#include <set>
#include <string_view>

#include "base/containers/span.h"
#include "base/functional/callback_forward.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "components/trusted_vault/proto/vault.pb.h"
#include "components/trusted_vault/trusted_vault_connection.h"
#include "components/trusted_vault/trusted_vault_request.h"

struct CoreAccountId;

namespace trusted_vault {

enum class SecurityDomainId;

// Low-level client interface for the Security Domain Service (SDS) REST API.
// Exposes 1:1 methods for SDS wire-protobuf endpoints, handling HTTP transport,
// OAuth token fetching, pagination, and wire-protobuf serialization/parsing.
// For callbacks returning `base::expected<...,
// TrustedVaultRequest::HttpStatus>`, the error is never
// `TrustedVaultRequest::HttpStatus::kSuccess`. Every RPC also takes a
// `record_fetch_status_callback` which, if non-null, is invoked with the HTTP
// status code and net error of each underlying HTTP request (once per
// attempt/page). Result/page callbacks passed to RPC methods must not be null.
class SecurityDomainServiceClient {
 public:
  // Opaque handle representing an in-flight request; destroying it cancels the
  // request. Guaranteed to remain an alias for
  // `TrustedVaultConnection::Request` so callers such as
  // `TrustedVaultConnectionImpl` can return it directly.
  using Request = TrustedVaultConnection::Request;

  // Result of a `JoinSecurityDomains` RPC. `already_exists` is set to `true`
  // when the member is already registered and the server returned an HTTP 409
  // conflict containing a `JoinSecurityDomainsErrorDetail` with
  // `already_exists_response`.
  struct JoinSecurityDomainsResult {
    trusted_vault_pb::JoinSecurityDomainsResponse response;
    bool already_exists = false;
  };

  using JoinSecurityDomainsCallback =
      base::OnceCallback<void(base::expected<JoinSecurityDomainsResult,
                                             TrustedVaultRequest::HttpStatus>)>;
  using GetSecurityDomainMemberCallback = base::OnceCallback<void(
      base::expected<trusted_vault_pb::SecurityDomainMember,
                     TrustedVaultRequest::HttpStatus>)>;
  using GetSecurityDomainCallback =
      base::OnceCallback<void(base::expected<trusted_vault_pb::SecurityDomain,
                                             TrustedVaultRequest::HttpStatus>)>;
  // Called for each page of members returned by `ListSecurityDomainMembers`.
  // Returning `false` aborts pagination immediately without fetching remaining
  // pages or invoking `ListSecurityDomainMembersCallback`.
  using ListSecurityDomainMembersPageCallback = base::RepeatingCallback<bool(
      const trusted_vault_pb::ListSecurityDomainMembersResponse&)>;
  using ListSecurityDomainMembersCallback =
      base::OnceCallback<void(TrustedVaultRequest::HttpStatus)>;
  using GetCurrentGaiaPasswordEncryptionKeyDataCallback =
      base::OnceCallback<void(
          base::expected<
              trusted_vault_pb::GetCurrentGaiaPasswordEncryptionKeyDataResponse,
              TrustedVaultRequest::HttpStatus>)>;
  using RotateSharedKeyCallback = base::OnceCallback<void(
      base::expected<trusted_vault_pb::RotateSharedKeyResponse,
                     TrustedVaultRequest::HttpStatus>)>;
  using ListProductKeysCallback = base::OnceCallback<void(
      base::expected<trusted_vault_pb::ListProductKeysResponse,
                     TrustedVaultRequest::HttpStatus>)>;
  using StoreProductKeyCallback = base::OnceCallback<void(
      base::expected<trusted_vault_pb::StoreProductKeyResponse,
                     TrustedVaultRequest::HttpStatus>)>;

  SecurityDomainServiceClient() = default;
  SecurityDomainServiceClient(const SecurityDomainServiceClient&) = delete;
  SecurityDomainServiceClient& operator=(const SecurityDomainServiceClient&) =
      delete;
  virtual ~SecurityDomainServiceClient() = default;

  // Sends a `JoinSecurityDomains` request for `account_id` and
  // `security_domain`. `max_retry_duration` must be non-negative and specifies
  // how long the request can be delayed due to retries on transient errors
  // (`base::Seconds(0)` disables retries). Succeeds with `already_exists =
  // true` when the server returns an HTTP 409 conflict containing a
  // `JoinSecurityDomainsErrorDetail` with `already_exists_response`; for other
  // HTTP 409 responses, returns `TrustedVaultRequest::HttpStatus::kConflict`.
  [[nodiscard]] virtual std::unique_ptr<Request> JoinSecurityDomains(
      const CoreAccountId& account_id,
      SecurityDomainId security_domain,
      const trusted_vault_pb::JoinSecurityDomainsRequest& request,
      base::TimeDelta max_retry_duration,
      TrustedVaultRequest::RecordFetchStatusCallback
          record_fetch_status_callback,
      JoinSecurityDomainsCallback callback) = 0;

  // Fetches the `SecurityDomainMember` identified by `public_key_bytes` for
  // `account_id`.
  [[nodiscard]] virtual std::unique_ptr<Request> GetSecurityDomainMember(
      const CoreAccountId& account_id,
      base::span<const uint8_t> public_key_bytes,
      TrustedVaultRequest::RecordFetchStatusCallback
          record_fetch_status_callback,
      GetSecurityDomainMemberCallback callback) = 0;

  // Fetches the `SecurityDomain` resource for `account_id` and
  // `security_domain`.
  [[nodiscard]] virtual std::unique_ptr<Request> GetSecurityDomain(
      const CoreAccountId& account_id,
      SecurityDomainId security_domain,
      TrustedVaultRequest::RecordFetchStatusCallback
          record_fetch_status_callback,
      GetSecurityDomainCallback callback) = 0;

  // Lists members in `security_domain` for `account_id`, optionally filtered to
  // member types in `recovery_factor_filter` (empty means no filter).
  // `force_strong_read` requests strongly consistent reads from the server.
  // `max_retry_duration` must be non-negative and specifies how long each page
  // request can be delayed due to retries on transient errors
  // (`base::Seconds(0)` disables retries). Invokes `page_callback` for each
  // page and `completion_callback` once all pages are fetched or on error
  // (unless `page_callback` returns `false`).
  [[nodiscard]] virtual std::unique_ptr<Request> ListSecurityDomainMembers(
      const CoreAccountId& account_id,
      SecurityDomainId security_domain,
      std::set<trusted_vault_pb::SecurityDomainMember_MemberType>
          recovery_factor_filter,
      bool force_strong_read,
      base::TimeDelta max_retry_duration,
      TrustedVaultRequest::RecordFetchStatusCallback
          record_fetch_status_callback,
      ListSecurityDomainMembersPageCallback page_callback,
      ListSecurityDomainMembersCallback completion_callback) = 0;

  // Fetches the current Gaia password encryption key data for `account_id`.
  [[nodiscard]] virtual std::unique_ptr<Request>
  GetCurrentGaiaPasswordEncryptionKeyData(
      const CoreAccountId& account_id,
      TrustedVaultRequest::RecordFetchStatusCallback
          record_fetch_status_callback,
      GetCurrentGaiaPasswordEncryptionKeyDataCallback callback) = 0;

  // Sends a `RotateSharedKey` request to rotate the shared key for `account_id`
  // and `security_domain`. `max_retry_duration` must be non-negative and
  // specifies how long the request can be delayed due to retries on transient
  // errors (`base::Seconds(0)` disables retries).
  [[nodiscard]] virtual std::unique_ptr<Request> RotateSharedKey(
      const CoreAccountId& account_id,
      SecurityDomainId security_domain,
      const trusted_vault_pb::RotateSharedKeyRequest& request,
      base::TimeDelta max_retry_duration,
      TrustedVaultRequest::RecordFetchStatusCallback
          record_fetch_status_callback,
      RotateSharedKeyCallback callback) = 0;

  // Lists wrapped product keys for `account_id`, optionally filtered to
  // `product_name` (if set, must be non-empty). `max_retry_duration` must be
  // non-negative and specifies how long the request can be delayed due to
  // retries on transient errors (`base::Seconds(0)` disables retries).
  [[nodiscard]] virtual std::unique_ptr<Request> ListProductKeys(
      const CoreAccountId& account_id,
      std::optional<std::string_view> product_name,
      base::TimeDelta max_retry_duration,
      TrustedVaultRequest::RecordFetchStatusCallback
          record_fetch_status_callback,
      ListProductKeysCallback callback) = 0;

  // Stores a wrapped product key for `account_id`. Does not automatically retry
  // on transient network errors because `StoreProductKey` is not idempotent:
  // each committed call allocates a new product key epoch.
  [[nodiscard]] virtual std::unique_ptr<Request> StoreProductKey(
      const CoreAccountId& account_id,
      const trusted_vault_pb::StoreProductKeyRequest& request,
      TrustedVaultRequest::RecordFetchStatusCallback
          record_fetch_status_callback,
      StoreProductKeyCallback callback) = 0;
};

}  // namespace trusted_vault

#endif  // COMPONENTS_TRUSTED_VAULT_SECURITY_DOMAIN_SERVICE_CLIENT_H_
