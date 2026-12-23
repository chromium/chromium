// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/trusted_vault/recovery_key_store_connection.h"

#include <memory>
#include <string_view>
#include <utility>
#include <vector>

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/test/gmock_move_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/mock_callback.h"
#include "base/test/protobuf_matchers.h"
#include "base/test/simple_test_clock.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/types/expected.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/trusted_vault/proto/recovery_key_store.pb.h"
#include "components/trusted_vault/proto_string_bytes_conversion.h"
#include "components/trusted_vault/recovery_key_store_connection_impl.h"
#include "components/trusted_vault/test/mock_vault_service_client.h"
#include "components/trusted_vault/test/recovery_key_store_certificate_test_util.h"
#include "components/trusted_vault/trusted_vault_histograms.h"
#include "components/trusted_vault/trusted_vault_request.h"
#include "components/trusted_vault/vault_service_client.h"
#include "google_apis/gaia/core_account_id.h"
#include "google_apis/gaia/gaia_id.h"
#include "net/base/net_errors.h"
#include "net/http/http_status_code.h"
#include "services/network/public/cpp/url_loader_completion_status.h"
#include "services/network/public/cpp/weak_wrapper_shared_url_loader_factory.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "services/network/test/test_url_loader_factory.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace trusted_vault {

namespace {

using base::test::EqualsProto;
using testing::_;
using testing::Eq;
using testing::NotNull;
using ResponseMatchFlags = network::TestURLLoaderFactory::ResponseMatchFlags;

using UpdateRecoveryKeyStoreFuture =
    base::test::TestFuture<RecoveryKeyStoreStatus>;
using ListVaultsFuture = base::test::TestFuture<
    base::expected<std::vector<RecoveryKeyStoreEntry>, RecoveryKeyStoreStatus>>;
using FetchCertCallback = base::MockCallback<
    RecoveryKeyStoreConnection::FetchRecoveryKeyStoreCertificatesCallback>;
using FetchCertFuture = base::test::TestFuture<
    base::expected<RecoveryKeyStoreCertificate,
                   RecoveryKeyStoreCertificateFetchStatus>>;

struct HttpStatusErrorCase {
  TrustedVaultRequest::HttpStatus http_status;
  RecoveryKeyStoreStatus expected_status;
};

constexpr HttpStatusErrorCase kHttpStatusErrorCases[] = {
    {TrustedVaultRequest::HttpStatus::kBadRequest,
     RecoveryKeyStoreStatus::kOtherError},
    {TrustedVaultRequest::HttpStatus::kNotFound,
     RecoveryKeyStoreStatus::kOtherError},
    {TrustedVaultRequest::HttpStatus::kConflict,
     RecoveryKeyStoreStatus::kOtherError},
    {TrustedVaultRequest::HttpStatus::kOtherError,
     RecoveryKeyStoreStatus::kOtherError},
    {TrustedVaultRequest::HttpStatus::kNetworkError,
     RecoveryKeyStoreStatus::kNetworkError},
    {TrustedVaultRequest::HttpStatus::kPersistentAccessTokenFetchError,
     RecoveryKeyStoreStatus::kPersistentAccessTokenFetchError},
    {TrustedVaultRequest::HttpStatus::kTransientAccessTokenFetchError,
     RecoveryKeyStoreStatus::kTransientAccessTokenFetchError},
    {TrustedVaultRequest::HttpStatus::
         kPrimaryAccountChangeAccessTokenFetchError,
     RecoveryKeyStoreStatus::kPrimaryAccountChangeAccessTokenFetchError},
};

CoreAccountInfo MakeAccountInfo() {
  CoreAccountInfo account_info;
  account_info.gaia = GaiaId("test-gaia-id");
  account_info.account_id = CoreAccountId::FromGaiaId(account_info.gaia);
  return account_info;
}

class RecoveryKeyStoreConnectionImplTest : public testing::Test {
 protected:
  static constexpr char kRecoveryKeyStoreCertFileUrl[] =
      "https://www.gstatic.com/cryptauthvault/v0/cert.xml";
  static constexpr char kRecoveryKeyStoreSigFileUrl[] =
      "https://www.gstatic.com/cryptauthvault/v0/cert.sig.xml";

  RecoveryKeyStoreConnectionImplTest() {
    clock_.SetNow(test_certs::kValidCertificateDate);
    auto mock_vault_client =
        std::make_unique<testing::StrictMock<MockVaultServiceClient>>();
    mock_vault_service_client_ = mock_vault_client.get();
    connection_ = std::make_unique<RecoveryKeyStoreConnectionImpl>(
        test_url_loader_factory_.GetSafeWeakWrapper()->Clone(),
        std::move(mock_vault_client));
  }
  ~RecoveryKeyStoreConnectionImplTest() override = default;

  RecoveryKeyStoreConnection* connection() { return connection_.get(); }

  MockVaultServiceClient& mock_vault_service_client() {
    return *mock_vault_service_client_;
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

  bool SimulateNetworkError(std::string_view url, net::Error err) {
    return test_url_loader_factory_.SimulateResponseForPendingRequest(
        GURL(url), network::URLLoaderCompletionStatus(err),
        network::mojom::URLResponseHead::New(),
        /*content=*/"",
        static_cast<ResponseMatchFlags>(ResponseMatchFlags::kUrlMatchPrefix |
                                        ResponseMatchFlags::kWaitForRequest));
  }

  base::test::SingleThreadTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};

  network::TestURLLoaderFactory test_url_loader_factory_;

  std::unique_ptr<RecoveryKeyStoreConnection> connection_;
  raw_ptr<MockVaultServiceClient> mock_vault_service_client_ = nullptr;

  base::SimpleTestClock clock_;
};

TEST_F(RecoveryKeyStoreConnectionImplTest,
       ShouldUpdateRecoveryKeyStoreAndHandleSuccess) {
  base::HistogramTester histogram_tester;
  const CoreAccountInfo account_info = MakeAccountInfo();
  const trusted_vault_pb::Vault request_proto = MakeRequest();

  TrustedVaultRequest::RecordFetchStatusCallback record_fetch_status_callback;
  VaultServiceClient::UpdateVaultCallback vault_callback;
  EXPECT_CALL(mock_vault_service_client(),
              UpdateVault(Eq(account_info.account_id),
                          EqualsProto(request_proto), _, _))
      .WillOnce([&](const CoreAccountId&, const trusted_vault_pb::Vault&,
                    TrustedVaultRequest::RecordFetchStatusCallback
                        fetch_status_callback,
                    VaultServiceClient::UpdateVaultCallback callback) {
        record_fetch_status_callback = std::move(fetch_status_callback);
        vault_callback = std::move(callback);
        return std::make_unique<VaultServiceClient::Request>();
      });

  UpdateRecoveryKeyStoreFuture future;
  std::unique_ptr<RecoveryKeyStoreConnection::Request> request =
      connection()->UpdateRecoveryKeyStore(account_info, request_proto,
                                           future.GetCallback());
  ASSERT_THAT(request, NotNull());
  ASSERT_FALSE(future.IsReady());
  ASSERT_TRUE(record_fetch_status_callback);
  ASSERT_TRUE(vault_callback);

  record_fetch_status_callback.Run(net::HTTP_OK, net::OK);
  std::move(vault_callback).Run(TrustedVaultRequest::HttpStatus::kSuccess);
  EXPECT_EQ(future.Get(), RecoveryKeyStoreStatus::kSuccess);
  histogram_tester.ExpectUniqueSample(
      "TrustedVault.RecoveryKeyStoreURLFetchResponse", net::HTTP_OK, 1);
  histogram_tester.ExpectUniqueSample(
      "TrustedVault.RecoveryKeyStoreURLFetchResponse.UpdateRecoveryKeyStore",
      net::HTTP_OK, 1);
}

TEST_F(RecoveryKeyStoreConnectionImplTest,
       ShouldHandleErrorsDuringUpdateRecoveryKeyStore) {
  for (const HttpStatusErrorCase& error_case : kHttpStatusErrorCases) {
    SCOPED_TRACE(testing::Message()
                 << "http_status=" << static_cast<int>(error_case.http_status));
    VaultServiceClient::UpdateVaultCallback vault_callback;
    EXPECT_CALL(mock_vault_service_client(), UpdateVault)
        .WillOnce(MoveArgAndReturn<3>(
            &vault_callback, std::make_unique<VaultServiceClient::Request>()));

    UpdateRecoveryKeyStoreFuture future;
    std::unique_ptr<RecoveryKeyStoreConnection::Request> request =
        connection()->UpdateRecoveryKeyStore(MakeAccountInfo(), MakeRequest(),
                                             future.GetCallback());
    ASSERT_THAT(request, NotNull());
    ASSERT_TRUE(vault_callback);

    std::move(vault_callback).Run(error_case.http_status);
    EXPECT_EQ(future.Get(), error_case.expected_status);
    testing::Mock::VerifyAndClearExpectations(&mock_vault_service_client());
  }
}

TEST_F(RecoveryKeyStoreConnectionImplTest, ShouldListVaults) {
  static constexpr char kBackendPublicKey1[] = "backend-public-key-1";
  static constexpr char kVaultHandle1[] = "vault-handle-1";
  static constexpr char kBackendPublicKey2[] = "backend-public-key-2";
  static constexpr char kVaultHandle2[] = "vault-handle-2";

  base::HistogramTester histogram_tester;
  const CoreAccountInfo account_info = MakeAccountInfo();
  TrustedVaultRequest::RecordFetchStatusCallback record_fetch_status_callback;
  VaultServiceClient::ListVaultsCallback vault_callback;
  EXPECT_CALL(mock_vault_service_client(),
              ListVaults(Eq(account_info.account_id), _, _))
      .WillOnce([&](const CoreAccountId&,
                    TrustedVaultRequest::RecordFetchStatusCallback
                        fetch_status_callback,
                    VaultServiceClient::ListVaultsCallback callback) {
        record_fetch_status_callback = std::move(fetch_status_callback);
        vault_callback = std::move(callback);
        return std::make_unique<VaultServiceClient::Request>();
      });

  ListVaultsFuture future;
  std::unique_ptr<RecoveryKeyStoreConnection::Request> request =
      connection()->ListRecoveryKeyStores(account_info, future.GetCallback());
  ASSERT_THAT(request, NotNull());
  ASSERT_FALSE(future.IsReady());
  ASSERT_TRUE(record_fetch_status_callback);
  ASSERT_TRUE(vault_callback);

  trusted_vault_pb::Vault vault1;
  vault1.mutable_vault_parameters()->set_backend_public_key(kBackendPublicKey1);
  vault1.mutable_vault_parameters()->set_vault_handle(kVaultHandle1);

  trusted_vault_pb::Vault vault2;
  vault2.mutable_vault_parameters()->set_backend_public_key(kBackendPublicKey2);
  vault2.mutable_vault_parameters()->set_vault_handle(kVaultHandle2);

  record_fetch_status_callback.Run(net::HTTP_OK, net::OK);
  std::move(vault_callback)
      .Run(std::vector<trusted_vault_pb::Vault>{vault1, vault2});

  base::expected<std::vector<RecoveryKeyStoreEntry>, RecoveryKeyStoreStatus>
      result = future.Take();
  ASSERT_TRUE(result.has_value());
  ASSERT_EQ(result->size(), 2u);
  EXPECT_EQ(result->at(0).backend_public_key,
            ProtoStringToBytes(kBackendPublicKey1));
  EXPECT_EQ(result->at(0).vault_handle, ProtoStringToBytes(kVaultHandle1));
  EXPECT_EQ(result->at(1).backend_public_key,
            ProtoStringToBytes(kBackendPublicKey2));
  EXPECT_EQ(result->at(1).vault_handle, ProtoStringToBytes(kVaultHandle2));
  histogram_tester.ExpectUniqueSample(
      "TrustedVault.RecoveryKeyStoreURLFetchResponse", net::HTTP_OK, 1);
  histogram_tester.ExpectUniqueSample(
      "TrustedVault.RecoveryKeyStoreURLFetchResponse.ListRecoveryKeyStores",
      net::HTTP_OK, 1);
}

TEST_F(RecoveryKeyStoreConnectionImplTest, ShouldHandleErrorsDuringListVaults) {
  for (const HttpStatusErrorCase& error_case : kHttpStatusErrorCases) {
    SCOPED_TRACE(testing::Message()
                 << "http_status=" << static_cast<int>(error_case.http_status));
    VaultServiceClient::ListVaultsCallback vault_callback;
    EXPECT_CALL(mock_vault_service_client(), ListVaults)
        .WillOnce(MoveArgAndReturn<2>(
            &vault_callback, std::make_unique<VaultServiceClient::Request>()));

    ListVaultsFuture future;
    std::unique_ptr<RecoveryKeyStoreConnection::Request> request =
        connection()->ListRecoveryKeyStores(MakeAccountInfo(),
                                            future.GetCallback());
    ASSERT_THAT(request, NotNull());
    ASSERT_TRUE(vault_callback);

    std::move(vault_callback).Run(base::unexpected(error_case.http_status));
    ASSERT_FALSE(future.Get().has_value());
    EXPECT_EQ(future.Get().error(), error_case.expected_status);
    testing::Mock::VerifyAndClearExpectations(&mock_vault_service_client());
  }
}

TEST_F(RecoveryKeyStoreConnectionImplTest,
       ShouldHandleNetworkErrorDuringFetch) {
  for (const std::string_view error_url :
       {kRecoveryKeyStoreSigFileUrl, kRecoveryKeyStoreCertFileUrl}) {
    base::HistogramTester histogram_tester;
    FetchCertCallback callback;
    std::unique_ptr<RecoveryKeyStoreConnection::Request> request =
        connection()->FetchRecoveryKeyStoreCertificates(&clock_,
                                                        callback.Get());
    ASSERT_THAT(request, NotNull());
    EXPECT_CALL(callback,
                Run(Eq(base::unexpected(
                    RecoveryKeyStoreCertificateFetchStatus::kNetworkError))));
    SimulateNetworkError(error_url, net::ERR_FAILED);
    histogram_tester.ExpectUniqueSample(
        "TrustedVault.RecoveryKeyStoreCertificatesFetchStatus",
        RecoveryKeyStoreCertificatesFetchStatusForUMA::kNetworkError, 1);
  }
}

TEST_F(RecoveryKeyStoreConnectionImplTest,
       ShouldHandleParseErrorDuringFetchCerts) {
  base::HistogramTester histogram_tester;
  FetchCertCallback callback;
  std::unique_ptr<RecoveryKeyStoreConnection::Request> request =
      connection()->FetchRecoveryKeyStoreCertificates(&clock_, callback.Get());
  ASSERT_THAT(request, NotNull());
  EXPECT_CALL(callback,
              Run(Eq(base::unexpected(
                  RecoveryKeyStoreCertificateFetchStatus::kParseError))));
  SimulateResponse(kRecoveryKeyStoreCertFileUrl, net::HTTP_OK,
                   "This is not a certificate file");
  SimulateResponse(kRecoveryKeyStoreSigFileUrl, net::HTTP_OK,
                   test_certs::kSigXml);
  histogram_tester.ExpectUniqueSample(
      "TrustedVault.RecoveryKeyStoreCertificatesFetchStatus",
      RecoveryKeyStoreCertificatesFetchStatusForUMA::kParseError, 1);
}

TEST_F(RecoveryKeyStoreConnectionImplTest, ShouldFetchAndParseCertificates) {
  base::HistogramTester histogram_tester;
  FetchCertFuture future;
  std::unique_ptr<RecoveryKeyStoreConnection::Request> request =
      connection()->FetchRecoveryKeyStoreCertificates(&clock_,
                                                      future.GetCallback());
  SimulateResponse(kRecoveryKeyStoreCertFileUrl, net::HTTP_OK,
                   test_certs::kCertXml);
  SimulateResponse(kRecoveryKeyStoreSigFileUrl, net::HTTP_OK,
                   test_certs::kSigXml);
  base::expected<RecoveryKeyStoreCertificate,
                 RecoveryKeyStoreCertificateFetchStatus>
      result = future.Take();
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result->endpoint_public_keys().size(), 3u);
  histogram_tester.ExpectUniqueSample(
      "TrustedVault.RecoveryKeyStoreCertificatesFetchStatus",
      RecoveryKeyStoreCertificatesFetchStatusForUMA::kSuccess, 1);
}

}  // namespace

}  // namespace trusted_vault
