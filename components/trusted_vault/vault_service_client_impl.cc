// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/trusted_vault/vault_service_client_impl.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/memory/scoped_refptr.h"
#include "base/sequence_checker.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "components/trusted_vault/proto/recovery_key_store.pb.h"
#include "components/trusted_vault/trusted_vault_access_token_fetcher.h"
#include "components/trusted_vault/trusted_vault_request.h"
#include "components/trusted_vault/vault_service_client.h"
#include "google_apis/gaia/core_account_id.h"
#include "net/base/url_util.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "url/gurl.h"

namespace trusted_vault {

namespace {

void ProcessUpdateVaultResponse(
    VaultServiceClient::UpdateVaultCallback callback,
    TrustedVaultRequest::HttpStatus http_status,
    const std::string& response_body) {
  std::move(callback).Run(http_status);
}

// Represents a paginated request to the listVaults RPC endpoint.
class ListVaultsRequest : public VaultServiceClient::Request {
 public:
  ListVaultsRequest(
      const CoreAccountId& account_id,
      scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory,
      std::unique_ptr<TrustedVaultAccessTokenFetcher> access_token_fetcher,
      TrustedVaultRequest::RecordFetchStatusCallback
          record_fetch_status_callback,
      VaultServiceClient::ListVaultsCallback callback)
      : account_id_(account_id),
        url_loader_factory_(std::move(url_loader_factory)),
        access_token_fetcher_(std::move(access_token_fetcher)),
        record_fetch_status_callback_(std::move(record_fetch_status_callback)),
        callback_(std::move(callback)) {
    StartOrContinueRequest();
  }

 private:
  void StartOrContinueRequest(
      std::optional<std::string_view> next_page_token = std::nullopt) {
    static constexpr char kListVaultsUrl[] =
        "https://cryptauthvault.googleapis.com/v1/"
        "vaults?use_case=13&challenge_not_required=1";
    GURL request_url(kListVaultsUrl);
    request_ = std::make_unique<TrustedVaultRequest>(
        account_id_, TrustedVaultRequest::HttpMethod::kGet,
        next_page_token ? net::AppendQueryParameter(request_url, "page_token",
                                                    *next_page_token)
                        : request_url,
        /*serialized_request_proto=*/std::nullopt,
        /*max_retry_duration=*/base::Seconds(0), url_loader_factory_,
        access_token_fetcher_->Clone(), record_fetch_status_callback_,
        /*retry_on_network_change=*/true);

    // Unretained: this object owns `request_`. When `request_` is deleted, so
    // is the `SimpleURLLoader` and thus any callback is canceled.
    request_->FetchAccessTokenAndSendRequest(base::BindOnce(
        &ListVaultsRequest::ProcessResponse, base::Unretained(this)));
  }

  void ProcessResponse(TrustedVaultRequest::HttpStatus http_status,
                       const std::string& response_body) {
    if (http_status != TrustedVaultRequest::HttpStatus::kSuccess) {
      std::move(callback_).Run(base::unexpected(http_status));
      return;
    }
    trusted_vault_pb::ListVaultsResponse response;
    if (!response.ParseFromString(response_body)) {
      std::move(callback_).Run(
          base::unexpected(TrustedVaultRequest::HttpStatus::kOtherError));
      return;
    }
    for (trusted_vault_pb::Vault& vault : *response.mutable_vaults()) {
      vaults_.push_back(std::move(vault));
    }
    if (!response.next_page_token().empty()) {
      StartOrContinueRequest(response.next_page_token());
      return;
    }
    std::move(callback_).Run(std::move(vaults_));
  }

  const CoreAccountId account_id_;
  const scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory_;
  const std::unique_ptr<TrustedVaultAccessTokenFetcher> access_token_fetcher_;
  const TrustedVaultRequest::RecordFetchStatusCallback
      record_fetch_status_callback_;
  VaultServiceClient::ListVaultsCallback callback_;
  std::vector<trusted_vault_pb::Vault> vaults_;
  std::unique_ptr<TrustedVaultRequest> request_;
};

}  // namespace

VaultServiceClientImpl::VaultServiceClientImpl(
    std::unique_ptr<network::PendingSharedURLLoaderFactory>
        pending_url_loader_factory,
    std::unique_ptr<TrustedVaultAccessTokenFetcher> access_token_fetcher)
    : pending_url_loader_factory_(std::move(pending_url_loader_factory)),
      access_token_fetcher_(std::move(access_token_fetcher)) {
  DETACH_FROM_SEQUENCE(sequence_checker_);
  CHECK(pending_url_loader_factory_);
  CHECK(access_token_fetcher_);
}

VaultServiceClientImpl::~VaultServiceClientImpl() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
}

std::unique_ptr<VaultServiceClient::Request>
VaultServiceClientImpl::UpdateVault(
    const CoreAccountId& account_id,
    const trusted_vault_pb::Vault& vault,
    TrustedVaultRequest::RecordFetchStatusCallback record_fetch_status_callback,
    UpdateVaultCallback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(callback);
  // The "/0" suffix is required but ignored.
  static constexpr char kUpdateVaultUrl[] =
      "https://cryptauthvault.googleapis.com/v1/vaults/0";
  auto request = std::make_unique<TrustedVaultRequest>(
      account_id, TrustedVaultRequest::HttpMethod::kPatch,
      GURL(kUpdateVaultUrl), vault.SerializeAsString(),
      /*max_retry_duration=*/base::Seconds(0), GetOrCreateURLLoaderFactory(),
      access_token_fetcher_->Clone(), std::move(record_fetch_status_callback),
      /*retry_on_network_change=*/false);
  request->FetchAccessTokenAndSendRequest(
      base::BindOnce(&ProcessUpdateVaultResponse, std::move(callback)));
  return request;
}

std::unique_ptr<VaultServiceClient::Request> VaultServiceClientImpl::ListVaults(
    const CoreAccountId& account_id,
    TrustedVaultRequest::RecordFetchStatusCallback record_fetch_status_callback,
    ListVaultsCallback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(callback);
  return std::make_unique<ListVaultsRequest>(
      account_id, GetOrCreateURLLoaderFactory(), access_token_fetcher_->Clone(),
      std::move(record_fetch_status_callback), std::move(callback));
}

const scoped_refptr<network::SharedURLLoaderFactory>&
VaultServiceClientImpl::GetOrCreateURLLoaderFactory() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!url_loader_factory_) {
    CHECK(pending_url_loader_factory_);
    url_loader_factory_ = network::SharedURLLoaderFactory::Create(
        std::move(pending_url_loader_factory_));
  }
  return url_loader_factory_;
}

}  // namespace trusted_vault
