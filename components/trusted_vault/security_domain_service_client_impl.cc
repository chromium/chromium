// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/trusted_vault/security_domain_service_client_impl.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>

#include "base/check.h"
#include "base/check_op.h"
#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/sequence_checker.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "components/trusted_vault/proto/vault.pb.h"
#include "components/trusted_vault/security_domain_service_client.h"
#include "components/trusted_vault/standalone_trusted_vault_server_constants.h"
#include "components/trusted_vault/trusted_vault_access_token_fetcher.h"
#include "components/trusted_vault/trusted_vault_request.h"
#include "components/trusted_vault/trusted_vault_server_constants.h"
#include "google_apis/gaia/core_account_id.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "url/gurl.h"

namespace trusted_vault {

namespace {

void ProcessJoinSecurityDomainsResponse(
    SecurityDomainServiceClient::JoinSecurityDomainsCallback callback,
    TrustedVaultRequest::HttpStatus http_status,
    const std::string& response_body) {
  if (http_status == TrustedVaultRequest::HttpStatus::kConflict) {
    trusted_vault_pb::RPCStatus rpc_status;
    if (rpc_status.ParseFromString(response_body)) {
      for (const trusted_vault_pb::Proto3Any& status_detail :
           rpc_status.details()) {
        if (status_detail.type_url() !=
            kJoinSecurityDomainsErrorDetailTypeURL) {
          continue;
        }
        trusted_vault_pb::JoinSecurityDomainsErrorDetail error_detail;
        if (!error_detail.ParseFromString(status_detail.value()) ||
            !error_detail.has_already_exists_response()) {
          break;
        }
        SecurityDomainServiceClient::JoinSecurityDomainsResult result{
            .response =
                std::move(*error_detail.mutable_already_exists_response()),
            .already_exists = true};
        std::move(callback).Run(std::move(result));
        return;
      }
    }
  }

  if (http_status != TrustedVaultRequest::HttpStatus::kSuccess) {
    std::move(callback).Run(base::unexpected(http_status));
    return;
  }

  SecurityDomainServiceClient::JoinSecurityDomainsResult result;
  if (!result.response.ParseFromString(response_body)) {
    std::move(callback).Run(
        base::unexpected(TrustedVaultRequest::HttpStatus::kOtherError));
    return;
  }
  std::move(callback).Run(std::move(result));
}

template <typename ResponseProto>
void ProcessProtoResponse(
    base::OnceCallback<
        void(base::expected<ResponseProto, TrustedVaultRequest::HttpStatus>)>
        callback,
    TrustedVaultRequest::HttpStatus http_status,
    const std::string& response_body) {
  if (http_status != TrustedVaultRequest::HttpStatus::kSuccess) {
    std::move(callback).Run(base::unexpected(http_status));
    return;
  }

  ResponseProto response;
  if (!response.ParseFromString(response_body)) {
    std::move(callback).Run(
        base::unexpected(TrustedVaultRequest::HttpStatus::kOtherError));
    return;
  }
  std::move(callback).Run(std::move(response));
}

class ListSecurityDomainMembersRequest
    : public SecurityDomainServiceClient::Request {
 public:
  ListSecurityDomainMembersRequest(
      SecurityDomainId security_domain,
      const GURL& trusted_vault_service_url,
      std::set<trusted_vault_pb::SecurityDomainMember_MemberType>
          recovery_factor_filter,
      bool force_strong_read,
      base::TimeDelta max_retry_duration,
      const CoreAccountId& account_id,
      scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory,
      std::unique_ptr<TrustedVaultAccessTokenFetcher> access_token_fetcher,
      TrustedVaultRequest::RecordFetchStatusCallback
          record_fetch_status_callback,
      SecurityDomainServiceClient::ListSecurityDomainMembersPageCallback
          page_callback,
      SecurityDomainServiceClient::ListSecurityDomainMembersCallback
          completion_callback)
      : security_domain_(security_domain),
        trusted_vault_service_url_(trusted_vault_service_url),
        recovery_factor_filter_(std::move(recovery_factor_filter)),
        force_strong_read_(force_strong_read),
        max_retry_duration_(max_retry_duration),
        account_id_(account_id),
        url_loader_factory_(std::move(url_loader_factory)),
        access_token_fetcher_(std::move(access_token_fetcher)),
        record_fetch_status_callback_(std::move(record_fetch_status_callback)),
        page_callback_(std::move(page_callback)),
        completion_callback_(std::move(completion_callback)) {
    StartOrContinueRequest(/*next_page_token=*/std::nullopt);
  }

 private:
  void StartOrContinueRequest(std::optional<std::string_view> next_page_token) {
    request_ = std::make_unique<TrustedVaultRequest>(
        account_id_, TrustedVaultRequest::HttpMethod::kGet,
        GetListSecurityDomainMembersURL(
            trusted_vault_service_url_, {security_domain_},
            recovery_factor_filter_, next_page_token, force_strong_read_),
        /*serialized_request_proto=*/std::nullopt, max_retry_duration_,
        url_loader_factory_, access_token_fetcher_->Clone(),
        record_fetch_status_callback_, /*retry_on_network_change=*/true);

    // Unretained: this object owns `request_`. When `request_` is deleted, so
    // is the `SimpleURLLoader` and thus any callback is canceled.
    request_->FetchAccessTokenAndSendRequest(
        base::BindOnce(&ListSecurityDomainMembersRequest::ProcessResponse,
                       base::Unretained(this)));
  }

  void ProcessResponse(TrustedVaultRequest::HttpStatus http_status,
                       const std::string& response_body) {
    if (http_status != TrustedVaultRequest::HttpStatus::kSuccess) {
      std::move(completion_callback_).Run(http_status);
      return;
    }

    trusted_vault_pb::ListSecurityDomainMembersResponse response;
    if (!response.ParseFromString(response_body)) {
      std::move(completion_callback_)
          .Run(TrustedVaultRequest::HttpStatus::kOtherError);
      return;
    }

    base::WeakPtr<ListSecurityDomainMembersRequest> weak_self =
        weak_ptr_factory_.GetWeakPtr();
    if (!page_callback_.Run(response) || !weak_self) {
      return;
    }

    if (!response.next_page_token().empty()) {
      StartOrContinueRequest(response.next_page_token());
      return;
    }

    std::move(completion_callback_)
        .Run(TrustedVaultRequest::HttpStatus::kSuccess);
  }

  const SecurityDomainId security_domain_;
  const GURL trusted_vault_service_url_;
  const std::set<trusted_vault_pb::SecurityDomainMember_MemberType>
      recovery_factor_filter_;
  const bool force_strong_read_;
  const base::TimeDelta max_retry_duration_;
  const CoreAccountId account_id_;
  const scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory_;
  const std::unique_ptr<TrustedVaultAccessTokenFetcher> access_token_fetcher_;
  const TrustedVaultRequest::RecordFetchStatusCallback
      record_fetch_status_callback_;
  SecurityDomainServiceClient::ListSecurityDomainMembersPageCallback
      page_callback_;
  SecurityDomainServiceClient::ListSecurityDomainMembersCallback
      completion_callback_;
  std::unique_ptr<TrustedVaultRequest> request_;
  base::WeakPtrFactory<ListSecurityDomainMembersRequest> weak_ptr_factory_{
      this};
};

}  // namespace

SecurityDomainServiceClientImpl::SecurityDomainServiceClientImpl(
    const GURL& trusted_vault_service_url,
    std::unique_ptr<network::PendingSharedURLLoaderFactory>
        pending_url_loader_factory,
    std::unique_ptr<TrustedVaultAccessTokenFetcher> access_token_fetcher)
    : pending_url_loader_factory_(std::move(pending_url_loader_factory)),
      access_token_fetcher_(std::move(access_token_fetcher)),
      trusted_vault_service_url_(trusted_vault_service_url) {
  DCHECK(trusted_vault_service_url_.is_valid());
  CHECK(pending_url_loader_factory_);
  CHECK(access_token_fetcher_);
  DETACH_FROM_SEQUENCE(sequence_checker_);
}

SecurityDomainServiceClientImpl::~SecurityDomainServiceClientImpl() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
}

std::unique_ptr<SecurityDomainServiceClient::Request>
SecurityDomainServiceClientImpl::JoinSecurityDomains(
    const CoreAccountId& account_id,
    SecurityDomainId security_domain,
    const trusted_vault_pb::JoinSecurityDomainsRequest& request,
    base::TimeDelta max_retry_duration,
    TrustedVaultRequest::RecordFetchStatusCallback record_fetch_status_callback,
    JoinSecurityDomainsCallback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK_GE(max_retry_duration, base::TimeDelta());
  CHECK(callback);
  auto http_request = std::make_unique<TrustedVaultRequest>(
      account_id, TrustedVaultRequest::HttpMethod::kPost,
      GetJoinSecurityDomainURL(trusted_vault_service_url_, security_domain),
      /*serialized_request_proto=*/request.SerializeAsString(),
      max_retry_duration, GetOrCreateURLLoaderFactory(),
      access_token_fetcher_->Clone(), std::move(record_fetch_status_callback),
      /*retry_on_network_change=*/false);

  http_request->FetchAccessTokenAndSendRequest(
      base::BindOnce(&ProcessJoinSecurityDomainsResponse, std::move(callback)));
  return http_request;
}

std::unique_ptr<SecurityDomainServiceClient::Request>
SecurityDomainServiceClientImpl::GetSecurityDomainMember(
    const CoreAccountId& account_id,
    base::span<const uint8_t> public_key_bytes,
    TrustedVaultRequest::RecordFetchStatusCallback record_fetch_status_callback,
    GetSecurityDomainMemberCallback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(callback);
  auto http_request = std::make_unique<TrustedVaultRequest>(
      account_id, TrustedVaultRequest::HttpMethod::kGet,
      GetGetSecurityDomainMemberURL(trusted_vault_service_url_,
                                    public_key_bytes),
      /*serialized_request_proto=*/std::nullopt,
      /*max_retry_duration=*/base::Seconds(0), GetOrCreateURLLoaderFactory(),
      access_token_fetcher_->Clone(), std::move(record_fetch_status_callback),
      /*retry_on_network_change=*/true);

  http_request->FetchAccessTokenAndSendRequest(base::BindOnce(
      &ProcessProtoResponse<trusted_vault_pb::SecurityDomainMember>,
      std::move(callback)));
  return http_request;
}

std::unique_ptr<SecurityDomainServiceClient::Request>
SecurityDomainServiceClientImpl::GetSecurityDomain(
    const CoreAccountId& account_id,
    SecurityDomainId security_domain,
    TrustedVaultRequest::RecordFetchStatusCallback record_fetch_status_callback,
    GetSecurityDomainCallback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(callback);
  auto http_request = std::make_unique<TrustedVaultRequest>(
      account_id, TrustedVaultRequest::HttpMethod::kGet,
      GetGetSecurityDomainURL(trusted_vault_service_url_, security_domain),
      /*serialized_request_proto=*/std::nullopt,
      /*max_retry_duration=*/base::Seconds(0), GetOrCreateURLLoaderFactory(),
      access_token_fetcher_->Clone(), std::move(record_fetch_status_callback),
      /*retry_on_network_change=*/true);

  http_request->FetchAccessTokenAndSendRequest(
      base::BindOnce(&ProcessProtoResponse<trusted_vault_pb::SecurityDomain>,
                     std::move(callback)));
  return http_request;
}

std::unique_ptr<SecurityDomainServiceClient::Request>
SecurityDomainServiceClientImpl::ListSecurityDomainMembers(
    const CoreAccountId& account_id,
    SecurityDomainId security_domain,
    std::set<trusted_vault_pb::SecurityDomainMember_MemberType>
        recovery_factor_filter,
    bool force_strong_read,
    base::TimeDelta max_retry_duration,
    TrustedVaultRequest::RecordFetchStatusCallback record_fetch_status_callback,
    ListSecurityDomainMembersPageCallback page_callback,
    ListSecurityDomainMembersCallback completion_callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK_GE(max_retry_duration, base::TimeDelta());
  CHECK(page_callback);
  CHECK(completion_callback);
  return std::make_unique<ListSecurityDomainMembersRequest>(
      security_domain, trusted_vault_service_url_,
      std::move(recovery_factor_filter), force_strong_read, max_retry_duration,
      account_id, GetOrCreateURLLoaderFactory(), access_token_fetcher_->Clone(),
      std::move(record_fetch_status_callback), std::move(page_callback),
      std::move(completion_callback));
}

std::unique_ptr<SecurityDomainServiceClient::Request>
SecurityDomainServiceClientImpl::GetCurrentGaiaPasswordEncryptionKeyData(
    const CoreAccountId& account_id,
    TrustedVaultRequest::RecordFetchStatusCallback record_fetch_status_callback,
    GetCurrentGaiaPasswordEncryptionKeyDataCallback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(callback);
  auto http_request = std::make_unique<TrustedVaultRequest>(
      account_id, TrustedVaultRequest::HttpMethod::kGet,
      GetDownloadGaiaPasswordPublicKeyURL(trusted_vault_service_url_),
      /*serialized_request_proto=*/std::nullopt,
      /*max_retry_duration=*/base::Seconds(0), GetOrCreateURLLoaderFactory(),
      access_token_fetcher_->Clone(), std::move(record_fetch_status_callback),
      /*retry_on_network_change=*/true);

  http_request->FetchAccessTokenAndSendRequest(base::BindOnce(
      &ProcessProtoResponse<
          trusted_vault_pb::GetCurrentGaiaPasswordEncryptionKeyDataResponse>,
      std::move(callback)));
  return http_request;
}

std::unique_ptr<SecurityDomainServiceClient::Request>
SecurityDomainServiceClientImpl::RotateSharedKey(
    const CoreAccountId& account_id,
    SecurityDomainId security_domain,
    const trusted_vault_pb::RotateSharedKeyRequest& request,
    base::TimeDelta max_retry_duration,
    TrustedVaultRequest::RecordFetchStatusCallback record_fetch_status_callback,
    RotateSharedKeyCallback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK_GE(max_retry_duration, base::TimeDelta());
  CHECK(callback);
  auto http_request = std::make_unique<TrustedVaultRequest>(
      account_id, TrustedVaultRequest::HttpMethod::kPost,
      GetRotateSharedKeyURL(trusted_vault_service_url_, security_domain),
      /*serialized_request_proto=*/request.SerializeAsString(),
      max_retry_duration, GetOrCreateURLLoaderFactory(),
      access_token_fetcher_->Clone(), std::move(record_fetch_status_callback),
      /*retry_on_network_change=*/false);

  http_request->FetchAccessTokenAndSendRequest(base::BindOnce(
      &ProcessProtoResponse<trusted_vault_pb::RotateSharedKeyResponse>,
      std::move(callback)));
  return http_request;
}

std::unique_ptr<SecurityDomainServiceClient::Request>
SecurityDomainServiceClientImpl::ListProductKeys(
    const CoreAccountId& account_id,
    std::optional<std::string_view> product_name,
    base::TimeDelta max_retry_duration,
    TrustedVaultRequest::RecordFetchStatusCallback record_fetch_status_callback,
    ListProductKeysCallback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(!product_name.has_value() || !product_name->empty());
  CHECK_GE(max_retry_duration, base::TimeDelta());
  CHECK(callback);
  auto http_request = std::make_unique<TrustedVaultRequest>(
      account_id, TrustedVaultRequest::HttpMethod::kGet,
      GetListProductKeysURL(trusted_vault_service_url_, product_name),
      /*serialized_request_proto=*/std::nullopt, max_retry_duration,
      GetOrCreateURLLoaderFactory(), access_token_fetcher_->Clone(),
      std::move(record_fetch_status_callback),
      /*retry_on_network_change=*/true);

  http_request->FetchAccessTokenAndSendRequest(base::BindOnce(
      &ProcessProtoResponse<trusted_vault_pb::ListProductKeysResponse>,
      std::move(callback)));
  return http_request;
}

std::unique_ptr<SecurityDomainServiceClient::Request>
SecurityDomainServiceClientImpl::StoreProductKey(
    const CoreAccountId& account_id,
    const trusted_vault_pb::StoreProductKeyRequest& request,
    TrustedVaultRequest::RecordFetchStatusCallback record_fetch_status_callback,
    StoreProductKeyCallback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(callback);
  auto http_request = std::make_unique<TrustedVaultRequest>(
      account_id, TrustedVaultRequest::HttpMethod::kPost,
      GetStoreProductKeyURL(trusted_vault_service_url_),
      /*serialized_request_proto=*/request.SerializeAsString(),
      /*max_retry_duration=*/base::Seconds(0), GetOrCreateURLLoaderFactory(),
      access_token_fetcher_->Clone(), std::move(record_fetch_status_callback),
      /*retry_on_network_change=*/false);

  http_request->FetchAccessTokenAndSendRequest(base::BindOnce(
      &ProcessProtoResponse<trusted_vault_pb::StoreProductKeyResponse>,
      std::move(callback)));
  return http_request;
}

const scoped_refptr<network::SharedURLLoaderFactory>&
SecurityDomainServiceClientImpl::GetOrCreateURLLoaderFactory() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!url_loader_factory_) {
    CHECK(pending_url_loader_factory_);
    url_loader_factory_ = network::SharedURLLoaderFactory::Create(
        std::move(pending_url_loader_factory_));
  }
  return url_loader_factory_;
}

}  // namespace trusted_vault
