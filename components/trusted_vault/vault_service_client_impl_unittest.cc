// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/trusted_vault/vault_service_client_impl.h"

#include <cstddef>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "base/functional/callback_helpers.h"
#include "base/memory/scoped_refptr.h"
#include "base/test/mock_callback.h"
#include "base/test/protobuf_matchers.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "components/signin/public/identity_manager/access_token_info.h"
#include "components/trusted_vault/proto/recovery_key_store.pb.h"
#include "components/trusted_vault/test/fake_trusted_vault_access_token_fetcher.h"
#include "components/trusted_vault/trusted_vault_access_token_fetcher.h"
#include "components/trusted_vault/trusted_vault_request.h"
#include "components/trusted_vault/vault_service_client.h"
#include "google_apis/gaia/core_account_id.h"
#include "net/base/net_errors.h"
#include "net/http/http_status_code.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/cpp/url_loader_completion_status.h"
#include "services/network/public/cpp/weak_wrapper_shared_url_loader_factory.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "services/network/test/test_url_loader_factory.h"
#include "services/network/test/test_utils.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace trusted_vault {

namespace {

using testing::Eq;
using testing::NotNull;
using ResponseMatchFlags = network::TestURLLoaderFactory::ResponseMatchFlags;

using UpdateVaultFuture =
    base::test::TestFuture<TrustedVaultRequest::HttpStatus>;
using ListVaultsFuture =
    base::test::TestFuture<base::expected<std::vector<trusted_vault_pb::Vault>,
                                          TrustedVaultRequest::HttpStatus>>;

constexpr char kBackendPublicKey1[] = "backend-public-key-1";
constexpr char kVaultHandle1[] = "vault-handle-1";

class VaultServiceClientImplTest : public testing::Test {
 protected:
  static constexpr char kUpdateVaultUrl[] =
      "https://cryptauthvault.googleapis.com/v1/vaults/0?alt=proto";
  static constexpr char kListVaultsUrl[] =
      "https://cryptauthvault.googleapis.com/v1/vaults";

  VaultServiceClientImplTest() = default;
  ~VaultServiceClientImplTest() override = default;

  VaultServiceClient& client() { return *client_; }

  std::unique_ptr<VaultServiceClientImpl> CreateClientWithAccessTokenError(
      TrustedVaultAccessTokenFetcher::FetchingError fetching_error) {
    return std::make_unique<VaultServiceClientImpl>(
        test_url_loader_factory_.GetSafeWeakWrapper()->Clone(),
        std::make_unique<FakeTrustedVaultAccessTokenFetcher>(
            base::unexpected(fetching_error)));
  }

  trusted_vault_pb::Vault MakeRequest() {
    static constexpr char kPasskeysApplicationKeyName[] =
        "security_domain_member_key_encrypted_locally";
    trusted_vault_pb::Vault vault;
    vault.add_application_keys()->set_key_name(kPasskeysApplicationKeyName);
    vault.mutable_chrome_os_metadata()->set_device_id("test device id");
    return vault;
  }

  bool SimulateResponse(std::string_view url,
                        net::HttpStatusCode response_http_code,
                        std::string_view content = "") {
    return test_url_loader_factory_.SimulateResponseForPendingRequest(
        url, content, response_http_code,
        static_cast<ResponseMatchFlags>(ResponseMatchFlags::kUrlMatchPrefix |
                                        ResponseMatchFlags::kWaitForRequest));
  }

  bool SimulateNetworkError(std::string_view url, net::Error error) {
    return test_url_loader_factory_.SimulateResponseForPendingRequest(
        GURL(url), network::URLLoaderCompletionStatus(error),
        network::mojom::URLResponseHead::New(),
        /*content=*/"",
        static_cast<ResponseMatchFlags>(ResponseMatchFlags::kUrlMatchPrefix |
                                        ResponseMatchFlags::kWaitForRequest));
  }

  network::TestURLLoaderFactory::PendingRequest* GetPendingHTTPRequest() {
    test_url_loader_factory_.WaitForRequest(
        GURL(""), ResponseMatchFlags::kUrlMatchPrefix);
    EXPECT_EQ(test_url_loader_factory_.pending_requests()->size(), 1u);
    if (test_url_loader_factory_.pending_requests()->size() != 1u) {
      return nullptr;
    }
    return test_url_loader_factory_.GetPendingRequest(/*index=*/0);
  }

  base::test::SingleThreadTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  network::TestURLLoaderFactory test_url_loader_factory_;
  std::unique_ptr<VaultServiceClient> client_ =
      std::make_unique<VaultServiceClientImpl>(
          test_url_loader_factory_.GetSafeWeakWrapper()->Clone(),
          std::make_unique<FakeTrustedVaultAccessTokenFetcher>(
              signin::AccessTokenInfo(
                  "test access token",
                  /*expiration_time_param=*/base::Time::Max(),
                  /*id_token=*/"")));
};

TEST_F(VaultServiceClientImplTest, ShouldUpdateVaultAndHandleSuccess) {
  const trusted_vault_pb::Vault request_proto = MakeRequest();
  base::MockCallback<TrustedVaultRequest::RecordFetchStatusCallback>
      record_fetch_status_callback;
  EXPECT_CALL(record_fetch_status_callback, Run(net::HTTP_OK, net::OK));

  UpdateVaultFuture future;
  std::unique_ptr<VaultServiceClient::Request> request = client().UpdateVault(
      CoreAccountId(), request_proto, record_fetch_status_callback.Get(),
      future.GetCallback());
  ASSERT_THAT(request, NotNull());

  const network::TestURLLoaderFactory::PendingRequest* pending_request =
      GetPendingHTTPRequest();
  ASSERT_THAT(pending_request, NotNull());
  const network::ResourceRequest& resource_request = pending_request->request;
  EXPECT_THAT(resource_request.method, Eq("PATCH"));
  EXPECT_THAT(resource_request.url, Eq(kUpdateVaultUrl));

  trusted_vault_pb::Vault deserialized_body;
  ASSERT_TRUE(deserialized_body.ParseFromString(
      network::GetUploadData(resource_request)));
  EXPECT_THAT(deserialized_body, base::test::EqualsProto(request_proto));

  ASSERT_TRUE(SimulateResponse(kUpdateVaultUrl, net::HTTP_OK));
  EXPECT_EQ(future.Get(), TrustedVaultRequest::HttpStatus::kSuccess);
}

TEST_F(VaultServiceClientImplTest, ShouldHandleUpdateVaultErrors) {
  // HTTP error.
  {
    UpdateVaultFuture future;
    std::unique_ptr<VaultServiceClient::Request> request =
        client().UpdateVault(CoreAccountId(), MakeRequest(), base::DoNothing(),
                             future.GetCallback());
    ASSERT_THAT(request, NotNull());
    ASSERT_TRUE(SimulateResponse(kUpdateVaultUrl, net::HTTP_BAD_REQUEST));
    EXPECT_EQ(future.Get(), TrustedVaultRequest::HttpStatus::kBadRequest);
  }

  // Network error (including network change, which must not auto-retry).
  for (const net::Error net_error :
       {net::ERR_FAILED, net::ERR_NETWORK_CHANGED}) {
    SCOPED_TRACE(net_error);
    UpdateVaultFuture future;
    std::unique_ptr<VaultServiceClient::Request> request =
        client().UpdateVault(CoreAccountId(), MakeRequest(), base::DoNothing(),
                             future.GetCallback());
    ASSERT_THAT(request, NotNull());
    ASSERT_TRUE(SimulateNetworkError(kUpdateVaultUrl, net_error));
    EXPECT_EQ(future.Get(), TrustedVaultRequest::HttpStatus::kNetworkError);
    EXPECT_EQ(test_url_loader_factory_.NumPending(), 0);
  }

  // Access token fetch error.
  {
    std::unique_ptr<VaultServiceClientImpl> error_client =
        CreateClientWithAccessTokenError(
            TrustedVaultAccessTokenFetcher::FetchingError::
                kPersistentAuthError);
    const size_t initial_requests = test_url_loader_factory_.total_requests();
    UpdateVaultFuture future;
    std::unique_ptr<VaultServiceClient::Request> request =
        error_client->UpdateVault(CoreAccountId(), MakeRequest(),
                                  base::DoNothing(), future.GetCallback());
    ASSERT_THAT(request, NotNull());
    EXPECT_EQ(
        future.Get(),
        TrustedVaultRequest::HttpStatus::kPersistentAccessTokenFetchError);
    EXPECT_EQ(test_url_loader_factory_.total_requests(), initial_requests);
  }
}

TEST_F(VaultServiceClientImplTest, ShouldListVaults) {
  ListVaultsFuture future;
  std::unique_ptr<VaultServiceClient::Request> request = client().ListVaults(
      CoreAccountId(), base::DoNothing(), future.GetCallback());
  ASSERT_THAT(request, NotNull());

  trusted_vault_pb::ListVaultsResponse response;
  trusted_vault_pb::Vault* vault = response.add_vaults();
  vault->mutable_vault_parameters()->set_backend_public_key(kBackendPublicKey1);
  vault->mutable_vault_parameters()->set_vault_handle(kVaultHandle1);
  const network::TestURLLoaderFactory::PendingRequest* pending_request =
      GetPendingHTTPRequest();
  ASSERT_THAT(pending_request, NotNull());
  const network::ResourceRequest& url_request = pending_request->request;
  EXPECT_EQ(url_request.method, "GET");
  EXPECT_THAT(
      url_request.url,
      Eq(GURL("https://cryptauthvault.googleapis.com/v1/"
              "vaults?use_case=13&challenge_not_required=1&alt=proto")));
  ASSERT_TRUE(SimulateResponse(kListVaultsUrl, net::HTTP_OK,
                               response.SerializeAsString()));

  base::expected<std::vector<trusted_vault_pb::Vault>,
                 TrustedVaultRequest::HttpStatus>
      result = future.Take();
  ASSERT_TRUE(result.has_value());
  ASSERT_EQ(result->size(), 1u);
  EXPECT_EQ(result->at(0).vault_parameters().backend_public_key(),
            kBackendPublicKey1);
  EXPECT_EQ(result->at(0).vault_parameters().vault_handle(), kVaultHandle1);
}

TEST_F(VaultServiceClientImplTest, ShouldListVaultsWithPagination) {
  static constexpr char kBackendPublicKey2[] = "backend-public-key-2";
  static constexpr char kVaultHandle2[] = "vault-handle-2";

  base::MockCallback<TrustedVaultRequest::RecordFetchStatusCallback>
      record_fetch_status_callback;
  EXPECT_CALL(record_fetch_status_callback, Run(net::HTTP_OK, net::OK))
      .Times(2);

  ListVaultsFuture future;
  std::unique_ptr<VaultServiceClient::Request> request =
      client().ListVaults(CoreAccountId(), record_fetch_status_callback.Get(),
                          future.GetCallback());
  ASSERT_THAT(request, NotNull());
  {
    trusted_vault_pb::ListVaultsResponse response;
    trusted_vault_pb::Vault* vault = response.add_vaults();
    vault->mutable_vault_parameters()->set_backend_public_key(
        kBackendPublicKey1);
    vault->mutable_vault_parameters()->set_vault_handle(kVaultHandle1);
    response.set_next_page_token("next-page-token");
    const network::TestURLLoaderFactory::PendingRequest* pending_request =
        GetPendingHTTPRequest();
    ASSERT_THAT(pending_request, NotNull());
    EXPECT_THAT(
        pending_request->request.url,
        Eq(GURL("https://cryptauthvault.googleapis.com/v1/"
                "vaults?use_case=13&challenge_not_required=1&alt=proto")));
    ASSERT_TRUE(SimulateResponse(kListVaultsUrl, net::HTTP_OK,
                                 response.SerializeAsString()));
    ASSERT_FALSE(future.IsReady());
  }
  {
    trusted_vault_pb::ListVaultsResponse response;
    trusted_vault_pb::Vault* vault = response.add_vaults();
    vault->mutable_vault_parameters()->set_backend_public_key(
        kBackendPublicKey2);
    vault->mutable_vault_parameters()->set_vault_handle(kVaultHandle2);
    const network::TestURLLoaderFactory::PendingRequest* pending_request =
        GetPendingHTTPRequest();
    ASSERT_THAT(pending_request, NotNull());
    EXPECT_THAT(pending_request->request.url,
                Eq(GURL("https://cryptauthvault.googleapis.com/v1/"
                        "vaults?use_case=13&challenge_not_required=1"
                        "&page_token=next-page-token&alt=proto")));
    ASSERT_TRUE(SimulateResponse(kListVaultsUrl, net::HTTP_OK,
                                 response.SerializeAsString()));
  }
  base::expected<std::vector<trusted_vault_pb::Vault>,
                 TrustedVaultRequest::HttpStatus>
      result = future.Take();
  ASSERT_TRUE(result.has_value());
  ASSERT_EQ(result->size(), 2u);
  EXPECT_EQ(result->at(0).vault_parameters().backend_public_key(),
            kBackendPublicKey1);
  EXPECT_EQ(result->at(0).vault_parameters().vault_handle(), kVaultHandle1);
  EXPECT_EQ(result->at(1).vault_parameters().backend_public_key(),
            kBackendPublicKey2);
  EXPECT_EQ(result->at(1).vault_parameters().vault_handle(), kVaultHandle2);
}

TEST_F(VaultServiceClientImplTest, ShouldHandleListVaultsErrors) {
  // First-page HTTP error.
  {
    ListVaultsFuture future;
    std::unique_ptr<VaultServiceClient::Request> request = client().ListVaults(
        CoreAccountId(), base::DoNothing(), future.GetCallback());
    ASSERT_THAT(request, NotNull());
    ASSERT_TRUE(SimulateResponse(kListVaultsUrl, net::HTTP_BAD_REQUEST));
    ASSERT_FALSE(future.Get().has_value());
    EXPECT_EQ(future.Get().error(),
              TrustedVaultRequest::HttpStatus::kBadRequest);
  }

  // Network error.
  {
    ListVaultsFuture future;
    std::unique_ptr<VaultServiceClient::Request> request = client().ListVaults(
        CoreAccountId(), base::DoNothing(), future.GetCallback());
    ASSERT_THAT(request, NotNull());
    ASSERT_TRUE(SimulateNetworkError(kListVaultsUrl, net::ERR_FAILED));
    ASSERT_FALSE(future.Get().has_value());
    EXPECT_EQ(future.Get().error(),
              TrustedVaultRequest::HttpStatus::kNetworkError);
  }

  // Corrupted protobuf response.
  {
    ListVaultsFuture future;
    std::unique_ptr<VaultServiceClient::Request> request = client().ListVaults(
        CoreAccountId(), base::DoNothing(), future.GetCallback());
    ASSERT_THAT(request, NotNull());
    ASSERT_TRUE(
        SimulateResponse(kListVaultsUrl, net::HTTP_OK, "This is not a proto"));
    ASSERT_FALSE(future.Get().has_value());
    EXPECT_EQ(future.Get().error(),
              TrustedVaultRequest::HttpStatus::kOtherError);
  }

  // Second-page failure mid-pagination.
  {
    ListVaultsFuture future;
    std::unique_ptr<VaultServiceClient::Request> request = client().ListVaults(
        CoreAccountId(), base::DoNothing(), future.GetCallback());
    ASSERT_THAT(request, NotNull());

    trusted_vault_pb::ListVaultsResponse page_1;
    page_1.add_vaults()->mutable_vault_parameters()->set_backend_public_key(
        kBackendPublicKey1);
    page_1.set_next_page_token("next-page-token");
    ASSERT_TRUE(SimulateResponse(kListVaultsUrl, net::HTTP_OK,
                                 page_1.SerializeAsString()));
    ASSERT_FALSE(future.IsReady());

    ASSERT_TRUE(
        SimulateResponse(kListVaultsUrl, net::HTTP_INTERNAL_SERVER_ERROR));
    ASSERT_FALSE(future.Get().has_value());
    EXPECT_EQ(future.Get().error(),
              TrustedVaultRequest::HttpStatus::kOtherError);
  }

  // Access token fetch error.
  {
    std::unique_ptr<VaultServiceClientImpl> error_client =
        CreateClientWithAccessTokenError(
            TrustedVaultAccessTokenFetcher::FetchingError::
                kPersistentAuthError);
    const size_t initial_requests = test_url_loader_factory_.total_requests();
    ListVaultsFuture future;
    std::unique_ptr<VaultServiceClient::Request> request =
        error_client->ListVaults(CoreAccountId(), base::DoNothing(),
                                 future.GetCallback());
    ASSERT_THAT(request, NotNull());
    ASSERT_FALSE(future.Get().has_value());
    EXPECT_EQ(
        future.Get().error(),
        TrustedVaultRequest::HttpStatus::kPersistentAccessTokenFetchError);
    EXPECT_EQ(test_url_loader_factory_.total_requests(), initial_requests);
  }
}

TEST_F(VaultServiceClientImplTest, ShouldCancelListVaultsMidPagination) {
  base::MockCallback<VaultServiceClient::ListVaultsCallback> callback;
  EXPECT_CALL(callback, Run).Times(0);

  std::unique_ptr<VaultServiceClient::Request> request =
      client().ListVaults(CoreAccountId(), base::DoNothing(), callback.Get());
  ASSERT_THAT(request, NotNull());

  trusted_vault_pb::ListVaultsResponse page_1;
  page_1.add_vaults()->mutable_vault_parameters()->set_backend_public_key(
      kBackendPublicKey1);
  page_1.set_next_page_token("next-page-token");
  ASSERT_TRUE(SimulateResponse(kListVaultsUrl, net::HTTP_OK,
                               page_1.SerializeAsString()));
  ASSERT_THAT(GetPendingHTTPRequest(), NotNull());

  request.reset();
  EXPECT_EQ(test_url_loader_factory_.NumPending(), 0);
}

}  // namespace

}  // namespace trusted_vault
