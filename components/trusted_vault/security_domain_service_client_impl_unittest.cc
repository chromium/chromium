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
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/scoped_refptr.h"
#include "base/strings/strcat.h"
#include "base/test/bind.h"
#include "base/test/mock_callback.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "components/signin/public/identity_manager/access_token_info.h"
#include "components/trusted_vault/proto/vault.pb.h"
#include "components/trusted_vault/security_domain_service_client.h"
#include "components/trusted_vault/standalone_trusted_vault_server_constants.h"
#include "components/trusted_vault/test/fake_trusted_vault_access_token_fetcher.h"
#include "components/trusted_vault/trusted_vault_access_token_fetcher.h"
#include "components/trusted_vault/trusted_vault_request.h"
#include "components/trusted_vault/trusted_vault_server_constants.h"
#include "google_apis/gaia/core_account_id.h"
#include "net/base/net_errors.h"
#include "net/http/http_request_headers.h"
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
using testing::Optional;
using testing::SizeIs;
using ResponseMatchFlags = network::TestURLLoaderFactory::ResponseMatchFlags;

using JoinSecurityDomainsFuture = base::test::TestFuture<
    base::expected<SecurityDomainServiceClient::JoinSecurityDomainsResult,
                   TrustedVaultRequest::HttpStatus>>;
using GetMemberFuture = base::test::TestFuture<
    base::expected<trusted_vault_pb::SecurityDomainMember,
                   TrustedVaultRequest::HttpStatus>>;
using GetDomainFuture =
    base::test::TestFuture<base::expected<trusted_vault_pb::SecurityDomain,
                                          TrustedVaultRequest::HttpStatus>>;
using GetGaiaPasswordKeyFuture = base::test::TestFuture<base::expected<
    trusted_vault_pb::GetCurrentGaiaPasswordEncryptionKeyDataResponse,
    TrustedVaultRequest::HttpStatus>>;
using RotateSharedKeyFuture = base::test::TestFuture<
    base::expected<trusted_vault_pb::RotateSharedKeyResponse,
                   TrustedVaultRequest::HttpStatus>>;
using ListProductKeysFuture = base::test::TestFuture<
    base::expected<trusted_vault_pb::ListProductKeysResponse,
                   TrustedVaultRequest::HttpStatus>>;
using StoreProductKeyFuture = base::test::TestFuture<
    base::expected<trusted_vault_pb::StoreProductKeyResponse,
                   TrustedVaultRequest::HttpStatus>>;

constexpr char kAccessToken[] = "access_token";

signin::AccessTokenInfo MakeAccessTokenInfo(const std::string& access_token) {
  return signin::AccessTokenInfo(
      access_token,
      /*expiration_time_param=*/base::Time::Now() + base::Hours(1),
      /*id_token=*/std::string());
}

trusted_vault_pb::JoinSecurityDomainsResponse MakeJoinSecurityDomainsResponse(
    SecurityDomainId security_domain_id,
    int current_epoch) {
  trusted_vault_pb::JoinSecurityDomainsResponse response;
  trusted_vault_pb::SecurityDomain* security_domain =
      response.mutable_security_domain();
  security_domain->set_name(GetSecurityDomainPath(security_domain_id));
  security_domain->set_current_epoch(current_epoch);
  return response;
}

SecurityDomainServiceClient::ListSecurityDomainMembersPageCallback
AcceptAllPages() {
  return base::BindRepeating(
      [](const trusted_vault_pb::ListSecurityDomainMembersResponse&) {
        return true;
      });
}

class SecurityDomainServiceClientImplTest
    : public testing::TestWithParam<SecurityDomainId> {
 public:
  SecurityDomainServiceClientImplTest() = default;
  ~SecurityDomainServiceClientImplTest() override = default;

  SecurityDomainId security_domain() const { return GetParam(); }

  SecurityDomainServiceClientImpl& client() {
    if (!client_) {
      client_ = std::make_unique<SecurityDomainServiceClientImpl>(
          kTestURL, test_url_loader_factory_.GetSafeWeakWrapper()->Clone(),
          std::make_unique<FakeTrustedVaultAccessTokenFetcher>(
              MakeAccessTokenInfo(kAccessToken)));
    }
    return *client_;
  }

  std::unique_ptr<SecurityDomainServiceClientImpl>
  CreateClientWithAccessTokenError(
      TrustedVaultAccessTokenFetcher::FetchingError fetching_error) {
    return std::make_unique<SecurityDomainServiceClientImpl>(
        kTestURL, test_url_loader_factory_.GetSafeWeakWrapper()->Clone(),
        std::make_unique<FakeTrustedVaultAccessTokenFetcher>(
            base::unexpected(fetching_error)));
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

  const network::TestURLLoaderFactory::PendingRequest* ExpectPendingRequest(
      std::string_view expected_method,
      const GURL& expected_url) {
    const network::TestURLLoaderFactory::PendingRequest* pending_request =
        GetPendingHTTPRequest();
    if (!pending_request) {
      return nullptr;
    }
    EXPECT_THAT(pending_request->request.method, Eq(expected_method));
    EXPECT_THAT(pending_request->request.headers.GetHeader(
                    net::HttpRequestHeaders::kAuthorization),
                Optional(Eq(base::StrCat({"Bearer ", kAccessToken}))));
    EXPECT_THAT(pending_request->request.url, Eq(expected_url));
    return pending_request;
  }

  bool RespondToRequest(const GURL& request_url,
                        net::HttpStatusCode response_http_code,
                        const std::string& response_content = "") {
    return test_url_loader_factory_.SimulateResponseForPendingRequest(
        request_url.spec(), response_content, response_http_code,
        ResponseMatchFlags::kWaitForRequest);
  }

  bool SimulateNetworkError(const GURL& request_url,
                            net::Error net_error = net::ERR_FAILED) {
    return test_url_loader_factory_.SimulateResponseForPendingRequest(
        request_url, network::URLLoaderCompletionStatus(net_error),
        /*response_head=*/network::mojom::URLResponseHead::New(),
        /*content=*/std::string(), ResponseMatchFlags::kWaitForRequest);
  }

  bool RespondToListMembers(
      const std::set<trusted_vault_pb::SecurityDomainMember_MemberType>&
          recovery_factor_filter,
      bool force_strong_read,
      std::optional<std::string_view> next_page_token,
      net::HttpStatusCode response_http_code,
      const std::string& response_body = "") {
    return RespondToRequest(
        GetFullListSecurityDomainMembersURLForTesting(
            kTestURL, {security_domain()}, recovery_factor_filter,
            next_page_token, force_strong_read),
        response_http_code, response_body);
  }

  network::TestURLLoaderFactory& test_url_loader_factory() {
    return test_url_loader_factory_;
  }

  base::test::SingleThreadTaskEnvironment& task_environment() {
    return task_environment_;
  }

  const GURL kTestURL = GURL("https://test.com/test/");
  const std::vector<uint8_t> kTestPublicKeyBytes = {1, 2, 3, 4};

 private:
  base::test::SingleThreadTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  network::TestURLLoaderFactory test_url_loader_factory_;
  std::unique_ptr<SecurityDomainServiceClientImpl> client_;
};

INSTANTIATE_TEST_SUITE_P(ForSecurityDomain,
                         SecurityDomainServiceClientImplTest,
                         testing::ValuesIn(kAllSecurityDomainIdValues.begin(),
                                           kAllSecurityDomainIdValues.end()));

TEST_P(SecurityDomainServiceClientImplTest, JoinSecurityDomainsSuccess) {
  const GURL join_url =
      GetFullJoinSecurityDomainsURLForTesting(kTestURL, security_domain());
  trusted_vault_pb::JoinSecurityDomainsRequest request_proto;
  request_proto.mutable_security_domain()->set_name(
      GetSecurityDomainPath(security_domain()));
  request_proto.mutable_security_domain_member()->set_member_type(
      trusted_vault_pb::SecurityDomainMember::MEMBER_TYPE_PHYSICAL_DEVICE);

  base::MockCallback<TrustedVaultRequest::RecordFetchStatusCallback>
      record_fetch_status_callback;
  EXPECT_CALL(record_fetch_status_callback, Run(net::HTTP_OK, net::OK));

  JoinSecurityDomainsFuture future;
  std::unique_ptr<SecurityDomainServiceClient::Request> request =
      client().JoinSecurityDomains(
          CoreAccountId(), security_domain(), request_proto, base::Seconds(0),
          record_fetch_status_callback.Get(), future.GetCallback());
  ASSERT_THAT(request, NotNull());

  const network::TestURLLoaderFactory::PendingRequest* pending_request =
      ExpectPendingRequest("POST", join_url);
  ASSERT_THAT(pending_request, NotNull());

  trusted_vault_pb::JoinSecurityDomainsRequest deserialized_body;
  ASSERT_TRUE(deserialized_body.ParseFromString(
      network::GetUploadData(pending_request->request)));
  EXPECT_THAT(deserialized_body.security_domain().name(),
              Eq(GetSecurityDomainPath(security_domain())));
  EXPECT_THAT(
      deserialized_body.security_domain_member().member_type(),
      Eq(trusted_vault_pb::SecurityDomainMember::MEMBER_TYPE_PHYSICAL_DEVICE));

  ASSERT_TRUE(RespondToRequest(
      join_url, net::HTTP_OK,
      MakeJoinSecurityDomainsResponse(security_domain(), /*current_epoch=*/42)
          .SerializeAsString()));

  ASSERT_TRUE(future.Get().has_value());
  EXPECT_FALSE(future.Get()->already_exists);
  EXPECT_THAT(future.Get()->response.security_domain().current_epoch(), Eq(42));
}

TEST_P(SecurityDomainServiceClientImplTest, JoinSecurityDomainsConflictUnpack) {
  const GURL join_url =
      GetFullJoinSecurityDomainsURLForTesting(kTestURL, security_domain());
  trusted_vault_pb::JoinSecurityDomainsRequest request_proto;

  // An unrelated Proto3Any detail preceding a valid
  // JoinSecurityDomainsErrorDetail should be skipped cleanly.
  trusted_vault_pb::JoinSecurityDomainsErrorDetail error_detail;
  *error_detail.mutable_already_exists_response() =
      MakeJoinSecurityDomainsResponse(security_domain(), /*current_epoch=*/100);
  trusted_vault_pb::RPCStatus status_proto;
  trusted_vault_pb::Proto3Any* unrelated_detail = status_proto.add_details();
  unrelated_detail->set_type_url("type.googleapis.com/unrelated.Type");
  unrelated_detail->set_value("ignored");
  trusted_vault_pb::Proto3Any* status_detail = status_proto.add_details();
  status_detail->set_type_url(kJoinSecurityDomainsErrorDetailTypeURL);
  status_detail->set_value(error_detail.SerializeAsString());

  JoinSecurityDomainsFuture future;
  std::unique_ptr<SecurityDomainServiceClient::Request> request =
      client().JoinSecurityDomains(CoreAccountId(), security_domain(),
                                   request_proto, base::Seconds(0),
                                   base::DoNothing(), future.GetCallback());
  ASSERT_THAT(request, NotNull());

  ASSERT_TRUE(RespondToRequest(join_url, net::HTTP_CONFLICT,
                               status_proto.SerializeAsString()));

  ASSERT_TRUE(future.Get().has_value());
  EXPECT_TRUE(future.Get()->already_exists);
  EXPECT_THAT(future.Get()->response.security_domain().current_epoch(),
              Eq(100));
}

TEST_P(SecurityDomainServiceClientImplTest,
       JoinSecurityDomainsConflictEdgeCases) {
  const GURL join_url =
      GetFullJoinSecurityDomainsURLForTesting(kTestURL, security_domain());
  trusted_vault_pb::JoinSecurityDomainsRequest request_proto;

  // Empty HTTP 409 body, unparsable RPCStatus, and matching type_url with
  // unparsable detail or missing `already_exists_response` should all return
  // `kConflict`.
  trusted_vault_pb::RPCStatus bad_detail_status;
  trusted_vault_pb::Proto3Any* bad_detail = bad_detail_status.add_details();
  bad_detail->set_type_url(kJoinSecurityDomainsErrorDetailTypeURL);
  bad_detail->set_value("not_a_valid_detail_proto");

  trusted_vault_pb::RPCStatus empty_detail_status;
  trusted_vault_pb::Proto3Any* empty_detail = empty_detail_status.add_details();
  empty_detail->set_type_url(kJoinSecurityDomainsErrorDetailTypeURL);
  empty_detail->set_value(
      trusted_vault_pb::JoinSecurityDomainsErrorDetail().SerializeAsString());

  struct ConflictCase {
    const char* label;
    std::string body;
  };
  const ConflictCase kConflictCases[] = {
      {"empty_body", ""},
      {"invalid_rpc_status", "not_a_valid_rpc_status"},
      {"invalid_detail_proto", bad_detail_status.SerializeAsString()},
      {"empty_detail_proto", empty_detail_status.SerializeAsString()},
  };

  for (const ConflictCase& conflict_case : kConflictCases) {
    SCOPED_TRACE(conflict_case.label);
    JoinSecurityDomainsFuture future;
    std::unique_ptr<SecurityDomainServiceClient::Request> request =
        client().JoinSecurityDomains(CoreAccountId(), security_domain(),
                                     request_proto, base::Seconds(0),
                                     base::DoNothing(), future.GetCallback());
    ASSERT_THAT(request, NotNull());

    ASSERT_TRUE(
        RespondToRequest(join_url, net::HTTP_CONFLICT, conflict_case.body));
    ASSERT_FALSE(future.Get().has_value());
    EXPECT_THAT(future.Get().error(),
                Eq(TrustedVaultRequest::HttpStatus::kConflict));
  }
}

TEST_P(SecurityDomainServiceClientImplTest, JoinSecurityDomainsErrors) {
  const GURL join_url =
      GetFullJoinSecurityDomainsURLForTesting(kTestURL, security_domain());

  struct ErrorCase {
    net::HttpStatusCode http_code;
    std::string body;
    TrustedVaultRequest::HttpStatus expected_status;
  };
  const ErrorCase kCases[] = {
      {net::HTTP_OK, "corrupted_proto",
       TrustedVaultRequest::HttpStatus::kOtherError},
      {net::HTTP_INTERNAL_SERVER_ERROR, "",
       TrustedVaultRequest::HttpStatus::kOtherError},
      {net::HTTP_NOT_FOUND, "", TrustedVaultRequest::HttpStatus::kNotFound},
      {net::HTTP_BAD_REQUEST, "", TrustedVaultRequest::HttpStatus::kBadRequest},
  };

  for (const ErrorCase& error_case : kCases) {
    SCOPED_TRACE(testing::Message() << "http_code=" << error_case.http_code);
    JoinSecurityDomainsFuture future;
    std::unique_ptr<SecurityDomainServiceClient::Request> request =
        client().JoinSecurityDomains(
            CoreAccountId(), security_domain(),
            trusted_vault_pb::JoinSecurityDomainsRequest(), base::Seconds(0),
            base::DoNothing(), future.GetCallback());
    ASSERT_THAT(request, NotNull());
    ASSERT_TRUE(
        RespondToRequest(join_url, error_case.http_code, error_case.body));
    ASSERT_FALSE(future.Get().has_value());
    EXPECT_THAT(future.Get().error(), Eq(error_case.expected_status));
  }
}

TEST_P(SecurityDomainServiceClientImplTest, JoinSecurityDomainsRetries) {
  const GURL join_url =
      GetFullJoinSecurityDomainsURLForTesting(kTestURL, security_domain());

  // Transient network errors retry within `max_retry_duration` and invoke
  // `record_fetch_status_callback` for each attempt.
  base::MockCallback<TrustedVaultRequest::RecordFetchStatusCallback>
      record_fetch_status_callback;
  EXPECT_CALL(record_fetch_status_callback,
              Run(/*http_status=*/0, net::ERR_FAILED));
  EXPECT_CALL(record_fetch_status_callback, Run(net::HTTP_OK, net::OK));

  JoinSecurityDomainsFuture retry_future;
  std::unique_ptr<SecurityDomainServiceClient::Request> request =
      client().JoinSecurityDomains(
          CoreAccountId(), security_domain(),
          trusted_vault_pb::JoinSecurityDomainsRequest(),
          /*max_retry_duration=*/base::Minutes(1),
          record_fetch_status_callback.Get(), retry_future.GetCallback());
  ASSERT_THAT(request, NotNull());
  ASSERT_TRUE(SimulateNetworkError(join_url));
  ASSERT_FALSE(retry_future.IsReady());

  task_environment().FastForwardBy(base::Seconds(15));
  ASSERT_TRUE(RespondToRequest(
      join_url, net::HTTP_OK,
      MakeJoinSecurityDomainsResponse(security_domain(), /*current_epoch=*/7)
          .SerializeAsString()));
  ASSERT_TRUE(retry_future.Get().has_value());
  EXPECT_THAT(retry_future.Get()->response.security_domain().current_epoch(),
              Eq(7));

  // `max_retry_duration = 0` disables retries so transient network errors
  // (including `net::ERR_NETWORK_CHANGED`) fail immediately.
  for (net::Error net_error : {net::ERR_FAILED, net::ERR_NETWORK_CHANGED}) {
    JoinSecurityDomainsFuture no_retry_future;
    request = client().JoinSecurityDomains(
        CoreAccountId(), security_domain(),
        trusted_vault_pb::JoinSecurityDomainsRequest(),
        /*max_retry_duration=*/base::Seconds(0), base::DoNothing(),
        no_retry_future.GetCallback());
    ASSERT_THAT(request, NotNull());
    ASSERT_TRUE(SimulateNetworkError(join_url, net_error));
    ASSERT_FALSE(no_retry_future.Get().has_value());
    EXPECT_THAT(no_retry_future.Get().error(),
                Eq(TrustedVaultRequest::HttpStatus::kNetworkError));
    EXPECT_EQ(test_url_loader_factory().NumPending(), 0);
  }
}

TEST_P(SecurityDomainServiceClientImplTest,
       JoinSecurityDomainsAccessTokenError) {
  struct AccessTokenErrorCase {
    TrustedVaultAccessTokenFetcher::FetchingError fetching_error;
    TrustedVaultRequest::HttpStatus expected_status;
  };
  constexpr AccessTokenErrorCase kCases[] = {
      {TrustedVaultAccessTokenFetcher::FetchingError::kPersistentAuthError,
       TrustedVaultRequest::HttpStatus::kPersistentAccessTokenFetchError},
      {TrustedVaultAccessTokenFetcher::FetchingError::kTransientAuthError,
       TrustedVaultRequest::HttpStatus::kTransientAccessTokenFetchError},
      {TrustedVaultAccessTokenFetcher::FetchingError::kNotPrimaryAccount,
       TrustedVaultRequest::HttpStatus::
           kPrimaryAccountChangeAccessTokenFetchError},
  };

  for (const AccessTokenErrorCase& error_case : kCases) {
    SCOPED_TRACE(testing::Message()
                 << "fetching_error="
                 << static_cast<int>(error_case.fetching_error));
    std::unique_ptr<SecurityDomainServiceClientImpl> error_client =
        CreateClientWithAccessTokenError(error_case.fetching_error);
    JoinSecurityDomainsFuture future;
    std::unique_ptr<SecurityDomainServiceClient::Request> request =
        error_client->JoinSecurityDomains(
            CoreAccountId(), security_domain(),
            trusted_vault_pb::JoinSecurityDomainsRequest(), base::Seconds(0),
            base::DoNothing(), future.GetCallback());
    ASSERT_THAT(request, NotNull());
    ASSERT_FALSE(future.Get().has_value());
    EXPECT_THAT(future.Get().error(), Eq(error_case.expected_status));
    EXPECT_EQ(test_url_loader_factory().total_requests(), 0u);
  }
}

TEST_P(SecurityDomainServiceClientImplTest, JoinSecurityDomainsCancellation) {
  base::MockCallback<SecurityDomainServiceClient::JoinSecurityDomainsCallback>
      callback;
  EXPECT_CALL(callback, Run).Times(0);

  std::unique_ptr<SecurityDomainServiceClient::Request> request =
      client().JoinSecurityDomains(
          CoreAccountId(), security_domain(),
          trusted_vault_pb::JoinSecurityDomainsRequest(), base::Seconds(0),
          base::DoNothing(), callback.Get());
  ASSERT_THAT(request, NotNull());
  ASSERT_THAT(GetPendingHTTPRequest(), NotNull());

  request.reset();
  EXPECT_EQ(test_url_loader_factory().NumPending(), 0);
}

TEST_P(SecurityDomainServiceClientImplTest, GetSecurityDomainMemberSuccess) {
  const GURL member_url = GetFullGetSecurityDomainMemberURLForTesting(
      kTestURL, kTestPublicKeyBytes);
  trusted_vault_pb::SecurityDomainMember expected_member;
  expected_member.set_name("users/me/members/test_member");

  base::MockCallback<TrustedVaultRequest::RecordFetchStatusCallback>
      record_fetch_status_callback;
  EXPECT_CALL(record_fetch_status_callback, Run(net::HTTP_OK, net::OK));

  GetMemberFuture future;
  std::unique_ptr<SecurityDomainServiceClient::Request> request =
      client().GetSecurityDomainMember(CoreAccountId(), kTestPublicKeyBytes,
                                       record_fetch_status_callback.Get(),
                                       future.GetCallback());
  ASSERT_THAT(request, NotNull());

  ASSERT_THAT(ExpectPendingRequest("GET", member_url), NotNull());

  ASSERT_TRUE(RespondToRequest(member_url, net::HTTP_OK,
                               expected_member.SerializeAsString()));
  ASSERT_TRUE(future.Get().has_value());
  EXPECT_THAT(future.Get()->name(), Eq("users/me/members/test_member"));
}

TEST_P(SecurityDomainServiceClientImplTest, GetSecurityDomainMemberErrors) {
  const GURL member_url = GetFullGetSecurityDomainMemberURLForTesting(
      kTestURL, kTestPublicKeyBytes);

  // Corrupted proto, HTTP error, and non-retried network error.
  GetMemberFuture corrupt_future;
  std::unique_ptr<SecurityDomainServiceClient::Request> request =
      client().GetSecurityDomainMember(CoreAccountId(), kTestPublicKeyBytes,
                                       base::DoNothing(),
                                       corrupt_future.GetCallback());
  ASSERT_TRUE(RespondToRequest(member_url, net::HTTP_OK, "corrupted_proto"));
  ASSERT_FALSE(corrupt_future.Get().has_value());
  EXPECT_THAT(corrupt_future.Get().error(),
              Eq(TrustedVaultRequest::HttpStatus::kOtherError));

  GetMemberFuture not_found_future;
  request = client().GetSecurityDomainMember(
      CoreAccountId(), kTestPublicKeyBytes, base::DoNothing(),
      not_found_future.GetCallback());
  ASSERT_TRUE(RespondToRequest(member_url, net::HTTP_NOT_FOUND));
  ASSERT_FALSE(not_found_future.Get().has_value());
  EXPECT_THAT(not_found_future.Get().error(),
              Eq(TrustedVaultRequest::HttpStatus::kNotFound));

  GetMemberFuture net_error_future;
  request = client().GetSecurityDomainMember(
      CoreAccountId(), kTestPublicKeyBytes, base::DoNothing(),
      net_error_future.GetCallback());
  ASSERT_TRUE(SimulateNetworkError(member_url));
  ASSERT_FALSE(net_error_future.Get().has_value());
  EXPECT_THAT(net_error_future.Get().error(),
              Eq(TrustedVaultRequest::HttpStatus::kNetworkError));
}

TEST_P(SecurityDomainServiceClientImplTest, GetSecurityDomainSuccess) {
  const GURL domain_url =
      GetFullGetSecurityDomainURLForTesting(kTestURL, security_domain());
  trusted_vault_pb::SecurityDomain domain_proto;
  domain_proto.set_name(GetSecurityDomainPath(security_domain()));
  domain_proto.mutable_security_domain_details()
      ->mutable_sync_details()
      ->set_degraded_recoverability(true);

  base::MockCallback<TrustedVaultRequest::RecordFetchStatusCallback>
      record_fetch_status_callback;
  EXPECT_CALL(record_fetch_status_callback, Run(net::HTTP_OK, net::OK));

  GetDomainFuture future;
  std::unique_ptr<SecurityDomainServiceClient::Request> request =
      client().GetSecurityDomain(CoreAccountId(), security_domain(),
                                 record_fetch_status_callback.Get(),
                                 future.GetCallback());
  ASSERT_THAT(request, NotNull());

  ASSERT_THAT(ExpectPendingRequest("GET", domain_url), NotNull());

  ASSERT_TRUE(RespondToRequest(domain_url, net::HTTP_OK,
                               domain_proto.SerializeAsString()));
  ASSERT_TRUE(future.Get().has_value());
  EXPECT_TRUE(future.Get()
                  ->security_domain_details()
                  .sync_details()
                  .degraded_recoverability());
}

TEST_P(SecurityDomainServiceClientImplTest, GetSecurityDomainErrors) {
  const GURL domain_url =
      GetFullGetSecurityDomainURLForTesting(kTestURL, security_domain());

  GetDomainFuture error_future;
  std::unique_ptr<SecurityDomainServiceClient::Request> request =
      client().GetSecurityDomain(CoreAccountId(), security_domain(),
                                 base::DoNothing(), error_future.GetCallback());
  ASSERT_TRUE(RespondToRequest(domain_url, net::HTTP_INTERNAL_SERVER_ERROR));
  ASSERT_FALSE(error_future.Get().has_value());
  EXPECT_THAT(error_future.Get().error(),
              Eq(TrustedVaultRequest::HttpStatus::kOtherError));
}

TEST_P(SecurityDomainServiceClientImplTest,
       ListSecurityDomainMembersPaginationAndFilter) {
  const std::set<trusted_vault_pb::SecurityDomainMember_MemberType> kFilter = {
      trusted_vault_pb::SecurityDomainMember::MEMBER_TYPE_PHYSICAL_DEVICE};

  base::MockCallback<TrustedVaultRequest::RecordFetchStatusCallback>
      record_fetch_status_callback;
  EXPECT_CALL(record_fetch_status_callback, Run(net::HTTP_OK, net::OK))
      .Times(2);

  std::vector<trusted_vault_pb::SecurityDomainMember> received_members;
  base::test::TestFuture<TrustedVaultRequest::HttpStatus> future;
  std::unique_ptr<SecurityDomainServiceClient::Request> request =
      client().ListSecurityDomainMembers(
          CoreAccountId(), security_domain(), kFilter,
          /*force_strong_read=*/false, /*max_retry_duration=*/base::Seconds(0),
          record_fetch_status_callback.Get(),
          base::BindLambdaForTesting(
              [&](const trusted_vault_pb::ListSecurityDomainMembersResponse&
                      page) {
                for (const trusted_vault_pb::SecurityDomainMember& member :
                     page.security_domain_members()) {
                  received_members.push_back(member);
                }
                return true;
              }),
          future.GetCallback());
  ASSERT_THAT(request, NotNull());

  ASSERT_THAT(
      ExpectPendingRequest("GET", GetFullListSecurityDomainMembersURLForTesting(
                                      kTestURL, {security_domain()}, kFilter,
                                      /*next_page_token=*/std::nullopt,
                                      /*force_strong_read=*/false)),
      NotNull());

  // Page 1 with next_page_token = "page_2".
  trusted_vault_pb::ListSecurityDomainMembersResponse page_1;
  page_1.add_security_domain_members()->set_name("member_1");
  page_1.set_next_page_token("page_2");
  ASSERT_TRUE(RespondToListMembers(kFilter, /*force_strong_read=*/false,
                                   /*next_page_token=*/std::nullopt,
                                   net::HTTP_OK, page_1.SerializeAsString()));
  EXPECT_FALSE(future.IsReady());
  ASSERT_THAT(received_members, SizeIs(1));

  // Page 2 (final page).
  trusted_vault_pb::ListSecurityDomainMembersResponse page_2;
  page_2.add_security_domain_members()->set_name("member_2");
  ASSERT_TRUE(RespondToListMembers(kFilter, /*force_strong_read=*/false,
                                   /*next_page_token=*/"page_2", net::HTTP_OK,
                                   page_2.SerializeAsString()));

  EXPECT_THAT(future.Get(), Eq(TrustedVaultRequest::HttpStatus::kSuccess));
  ASSERT_THAT(received_members, SizeIs(2));
  EXPECT_THAT(received_members.at(0).name(), Eq("member_1"));
  EXPECT_THAT(received_members.at(1).name(), Eq("member_2"));
}

TEST_P(SecurityDomainServiceClientImplTest,
       ListSecurityDomainMembersForceStrongReadAndRetry) {
  const GURL strong_read_url = GetFullListSecurityDomainMembersURLForTesting(
      kTestURL, {security_domain()}, /*member_filter=*/{},
      /*next_page_token=*/std::nullopt, /*force_strong_read=*/true);

  trusted_vault_pb::ListSecurityDomainMembersResponse page;
  page.add_security_domain_members()->set_name("member_1");

  // Transient network error retries when `max_retry_duration` is non-zero and
  // sets the strong-read query parameter.
  base::test::TestFuture<TrustedVaultRequest::HttpStatus> retry_future;
  std::unique_ptr<SecurityDomainServiceClient::Request> request =
      client().ListSecurityDomainMembers(
          CoreAccountId(), security_domain(), /*recovery_factor_filter=*/{},
          /*force_strong_read=*/true, /*max_retry_duration=*/base::Minutes(1),
          base::DoNothing(), AcceptAllPages(), retry_future.GetCallback());
  ASSERT_THAT(request, NotNull());
  ASSERT_TRUE(SimulateNetworkError(strong_read_url));
  EXPECT_FALSE(retry_future.IsReady());

  task_environment().FastForwardBy(base::Seconds(15));
  ASSERT_TRUE(RespondToRequest(strong_read_url, net::HTTP_OK,
                               page.SerializeAsString()));
  EXPECT_THAT(retry_future.Get(),
              Eq(TrustedVaultRequest::HttpStatus::kSuccess));

  // `max_retry_duration = 0` fails immediately without retrying.
  base::test::TestFuture<TrustedVaultRequest::HttpStatus> no_retry_future;
  request = client().ListSecurityDomainMembers(
      CoreAccountId(), security_domain(), /*recovery_factor_filter=*/{},
      /*force_strong_read=*/true, /*max_retry_duration=*/base::Seconds(0),
      base::DoNothing(), AcceptAllPages(), no_retry_future.GetCallback());
  ASSERT_THAT(request, NotNull());
  ASSERT_TRUE(SimulateNetworkError(strong_read_url));
  EXPECT_THAT(no_retry_future.Get(),
              Eq(TrustedVaultRequest::HttpStatus::kNetworkError));
}

TEST_P(SecurityDomainServiceClientImplTest,
       ListSecurityDomainMembersEarlyAbortFromPageCallback) {
  base::MockCallback<
      SecurityDomainServiceClient::ListSecurityDomainMembersCallback>
      completion_callback;
  EXPECT_CALL(completion_callback, Run).Times(0);

  trusted_vault_pb::ListSecurityDomainMembersResponse page_1;
  page_1.add_security_domain_members()->set_name("member_1");
  page_1.set_next_page_token("page_2");

  // Returning false stops pagination without sending page 2 or calling
  // `completion_callback`.
  base::MockCallback<
      SecurityDomainServiceClient::ListSecurityDomainMembersPageCallback>
      page_callback;
  EXPECT_CALL(page_callback, Run).WillOnce(testing::Return(false));
  std::unique_ptr<SecurityDomainServiceClient::Request> request =
      client().ListSecurityDomainMembers(
          CoreAccountId(), security_domain(), /*recovery_factor_filter=*/{},
          /*force_strong_read=*/true, /*max_retry_duration=*/base::Seconds(0),
          base::DoNothing(), page_callback.Get(), completion_callback.Get());
  ASSERT_THAT(request, NotNull());
  ASSERT_TRUE(RespondToListMembers({}, /*force_strong_read=*/true,
                                   /*next_page_token=*/std::nullopt,
                                   net::HTTP_OK, page_1.SerializeAsString()));
  EXPECT_EQ(test_url_loader_factory().NumPending(), 0);

  // Destroying `request` synchronously inside `page_callback` stops safely
  // without UAF.
  request = client().ListSecurityDomainMembers(
      CoreAccountId(), security_domain(), /*recovery_factor_filter=*/{},
      /*force_strong_read=*/true, /*max_retry_duration=*/base::Seconds(0),
      base::DoNothing(),
      base::BindLambdaForTesting(
          [&](const trusted_vault_pb::ListSecurityDomainMembersResponse&) {
            request.reset();
            return true;
          }),
      completion_callback.Get());
  ASSERT_THAT(request, NotNull());
  ASSERT_TRUE(RespondToListMembers({}, /*force_strong_read=*/true,
                                   /*next_page_token=*/std::nullopt,
                                   net::HTTP_OK, page_1.SerializeAsString()));
  EXPECT_EQ(request, nullptr);
  EXPECT_EQ(test_url_loader_factory().NumPending(), 0);
}

TEST_P(SecurityDomainServiceClientImplTest,
       ListSecurityDomainMembersCancelMidPagination) {
  base::MockCallback<
      SecurityDomainServiceClient::ListSecurityDomainMembersCallback>
      completion_callback;
  EXPECT_CALL(completion_callback, Run).Times(0);

  std::unique_ptr<SecurityDomainServiceClient::Request> request =
      client().ListSecurityDomainMembers(
          CoreAccountId(), security_domain(), /*recovery_factor_filter=*/{},
          /*force_strong_read=*/false, /*max_retry_duration=*/base::Seconds(0),
          base::DoNothing(), AcceptAllPages(), completion_callback.Get());
  ASSERT_THAT(request, NotNull());

  trusted_vault_pb::ListSecurityDomainMembersResponse page_1;
  page_1.add_security_domain_members()->set_name("member_1");
  page_1.set_next_page_token("page_2");
  ASSERT_TRUE(RespondToListMembers({}, /*force_strong_read=*/false,
                                   /*next_page_token=*/std::nullopt,
                                   net::HTTP_OK, page_1.SerializeAsString()));
  ASSERT_THAT(GetPendingHTTPRequest(), NotNull());

  request.reset();
  EXPECT_EQ(test_url_loader_factory().NumPending(), 0);
}

TEST_P(SecurityDomainServiceClientImplTest, ListSecurityDomainMembersErrors) {
  // First-page HTTP error.
  base::test::TestFuture<TrustedVaultRequest::HttpStatus> error_future;
  std::unique_ptr<SecurityDomainServiceClient::Request> request =
      client().ListSecurityDomainMembers(
          CoreAccountId(), security_domain(), /*recovery_factor_filter=*/{},
          /*force_strong_read=*/false, /*max_retry_duration=*/base::Seconds(0),
          base::DoNothing(), AcceptAllPages(), error_future.GetCallback());
  ASSERT_THAT(request, NotNull());
  ASSERT_TRUE(RespondToListMembers({}, /*force_strong_read=*/false,
                                   /*next_page_token=*/std::nullopt,
                                   net::HTTP_INTERNAL_SERVER_ERROR));
  EXPECT_THAT(error_future.Get(),
              Eq(TrustedVaultRequest::HttpStatus::kOtherError));

  // Second-page HTTP failure during pagination.
  base::test::TestFuture<TrustedVaultRequest::HttpStatus> page_2_error_future;
  request = client().ListSecurityDomainMembers(
      CoreAccountId(), security_domain(), /*recovery_factor_filter=*/{},
      /*force_strong_read=*/false, /*max_retry_duration=*/base::Seconds(0),
      base::DoNothing(), AcceptAllPages(), page_2_error_future.GetCallback());
  ASSERT_THAT(request, NotNull());
  trusted_vault_pb::ListSecurityDomainMembersResponse page_1;
  page_1.add_security_domain_members()->set_name("member_1");
  page_1.set_next_page_token("page_2");
  ASSERT_TRUE(RespondToListMembers({}, /*force_strong_read=*/false,
                                   /*next_page_token=*/std::nullopt,
                                   net::HTTP_OK, page_1.SerializeAsString()));
  EXPECT_FALSE(page_2_error_future.IsReady());
  ASSERT_TRUE(RespondToListMembers({}, /*force_strong_read=*/false,
                                   /*next_page_token=*/"page_2",
                                   net::HTTP_INTERNAL_SERVER_ERROR));
  EXPECT_THAT(page_2_error_future.Get(),
              Eq(TrustedVaultRequest::HttpStatus::kOtherError));

  // Invalid protobuf response.
  base::test::TestFuture<TrustedVaultRequest::HttpStatus> parse_error_future;
  request = client().ListSecurityDomainMembers(
      CoreAccountId(), security_domain(), /*recovery_factor_filter=*/{},
      /*force_strong_read=*/false, /*max_retry_duration=*/base::Seconds(0),
      base::DoNothing(), AcceptAllPages(), parse_error_future.GetCallback());
  ASSERT_THAT(request, NotNull());
  ASSERT_TRUE(RespondToListMembers({}, /*force_strong_read=*/false,
                                   /*next_page_token=*/std::nullopt,
                                   net::HTTP_OK, "not a valid protobuf"));
  EXPECT_THAT(parse_error_future.Get(),
              Eq(TrustedVaultRequest::HttpStatus::kOtherError));
}

TEST_P(SecurityDomainServiceClientImplTest,
       GetCurrentGaiaPasswordEncryptionKeyDataSuccess) {
  const GURL key_data_url =
      GetFullDownloadGaiaPasswordPublicKeyURLForTesting(kTestURL);
  trusted_vault_pb::GetCurrentGaiaPasswordEncryptionKeyDataResponse response;
  response.mutable_current_gaia_password_encryption_key_data()->set_public_key(
      "test_public_key_bytes");

  base::MockCallback<TrustedVaultRequest::RecordFetchStatusCallback>
      record_fetch_status_callback;
  EXPECT_CALL(record_fetch_status_callback, Run(net::HTTP_OK, net::OK));

  GetGaiaPasswordKeyFuture future;
  std::unique_ptr<SecurityDomainServiceClient::Request> request =
      client().GetCurrentGaiaPasswordEncryptionKeyData(
          CoreAccountId(), record_fetch_status_callback.Get(),
          future.GetCallback());
  ASSERT_THAT(request, NotNull());

  ASSERT_THAT(ExpectPendingRequest("GET", key_data_url), NotNull());

  ASSERT_TRUE(RespondToRequest(key_data_url, net::HTTP_OK,
                               response.SerializeAsString()));
  ASSERT_TRUE(future.Get().has_value());
  EXPECT_THAT(
      future.Get()->current_gaia_password_encryption_key_data().public_key(),
      Eq("test_public_key_bytes"));
}

TEST_P(SecurityDomainServiceClientImplTest,
       GetCurrentGaiaPasswordEncryptionKeyDataErrors) {
  const GURL key_data_url =
      GetFullDownloadGaiaPasswordPublicKeyURLForTesting(kTestURL);

  GetGaiaPasswordKeyFuture error_future;
  std::unique_ptr<SecurityDomainServiceClient::Request> request =
      client().GetCurrentGaiaPasswordEncryptionKeyData(
          CoreAccountId(), base::DoNothing(), error_future.GetCallback());
  ASSERT_TRUE(RespondToRequest(key_data_url, net::HTTP_INTERNAL_SERVER_ERROR));
  ASSERT_FALSE(error_future.Get().has_value());
  EXPECT_THAT(error_future.Get().error(),
              Eq(TrustedVaultRequest::HttpStatus::kOtherError));
}

TEST_P(SecurityDomainServiceClientImplTest, RotateSharedKeySuccess) {
  const GURL rotate_url =
      GetFullRotateSharedKeyURLForTesting(kTestURL, security_domain());
  trusted_vault_pb::RotateSharedKeyRequest request_proto;
  request_proto.set_security_domain("test_security_domain");

  trusted_vault_pb::RotateSharedKeyResponse response_proto;
  response_proto.set_new_epoch(123);

  base::MockCallback<TrustedVaultRequest::RecordFetchStatusCallback>
      record_fetch_status_callback;
  EXPECT_CALL(record_fetch_status_callback, Run(net::HTTP_OK, net::OK));

  RotateSharedKeyFuture future;
  std::unique_ptr<SecurityDomainServiceClient::Request> request =
      client().RotateSharedKey(
          CoreAccountId(), security_domain(), request_proto, base::Seconds(0),
          record_fetch_status_callback.Get(), future.GetCallback());
  ASSERT_THAT(request, NotNull());

  const network::TestURLLoaderFactory::PendingRequest* pending_request =
      ExpectPendingRequest("POST", rotate_url);
  ASSERT_THAT(pending_request, NotNull());

  trusted_vault_pb::RotateSharedKeyRequest deserialized_body;
  ASSERT_TRUE(deserialized_body.ParseFromString(
      network::GetUploadData(pending_request->request)));
  EXPECT_THAT(deserialized_body.security_domain(), Eq("test_security_domain"));

  ASSERT_TRUE(RespondToRequest(rotate_url, net::HTTP_OK,
                               response_proto.SerializeAsString()));
  ASSERT_TRUE(future.Get().has_value());
  EXPECT_THAT(future.Get()->new_epoch(), Eq(123));
}

TEST_P(SecurityDomainServiceClientImplTest, RotateSharedKeyRetries) {
  const GURL rotate_url =
      GetFullRotateSharedKeyURLForTesting(kTestURL, security_domain());
  trusted_vault_pb::RotateSharedKeyRequest request_proto;
  request_proto.set_security_domain("test_security_domain");

  trusted_vault_pb::RotateSharedKeyResponse response_proto;
  response_proto.set_new_epoch(123);

  // Transient network errors retry within `max_retry_duration`.
  RotateSharedKeyFuture retry_future;
  std::unique_ptr<SecurityDomainServiceClient::Request> request =
      client().RotateSharedKey(CoreAccountId(), security_domain(),
                               request_proto,
                               /*max_retry_duration=*/base::Minutes(1),
                               base::DoNothing(), retry_future.GetCallback());
  ASSERT_THAT(request, NotNull());
  ASSERT_TRUE(SimulateNetworkError(rotate_url));
  ASSERT_FALSE(retry_future.IsReady());
  task_environment().FastForwardBy(base::Seconds(15));
  ASSERT_TRUE(RespondToRequest(rotate_url, net::HTTP_OK,
                               response_proto.SerializeAsString()));
  ASSERT_TRUE(retry_future.Get().has_value());
  EXPECT_THAT(retry_future.Get()->new_epoch(), Eq(123));
}

TEST_P(SecurityDomainServiceClientImplTest, RotateSharedKeyErrors) {
  const GURL rotate_url =
      GetFullRotateSharedKeyURLForTesting(kTestURL, security_domain());
  trusted_vault_pb::RotateSharedKeyRequest request_proto;
  request_proto.set_security_domain("test_security_domain");

  // HTTP conflict error and corrupted proto response.
  RotateSharedKeyFuture conflict_future;
  std::unique_ptr<SecurityDomainServiceClient::Request> request =
      client().RotateSharedKey(
          CoreAccountId(), security_domain(), request_proto, base::Seconds(0),
          base::DoNothing(), conflict_future.GetCallback());
  ASSERT_TRUE(RespondToRequest(rotate_url, net::HTTP_CONFLICT));
  ASSERT_FALSE(conflict_future.Get().has_value());
  EXPECT_THAT(conflict_future.Get().error(),
              Eq(TrustedVaultRequest::HttpStatus::kConflict));

  RotateSharedKeyFuture corrupt_future;
  request = client().RotateSharedKey(
      CoreAccountId(), security_domain(), request_proto, base::Seconds(0),
      base::DoNothing(), corrupt_future.GetCallback());
  ASSERT_TRUE(
      RespondToRequest(rotate_url, net::HTTP_OK, "corrupted_proto_bytes"));
  ASSERT_FALSE(corrupt_future.Get().has_value());
  EXPECT_THAT(corrupt_future.Get().error(),
              Eq(TrustedVaultRequest::HttpStatus::kOtherError));

  // `net::ERR_NETWORK_CHANGED` does not trigger automatic retries when
  // `max_retry_duration = 0`.
  RotateSharedKeyFuture network_change_future;
  request = client().RotateSharedKey(
      CoreAccountId(), security_domain(), request_proto, base::Seconds(0),
      base::DoNothing(), network_change_future.GetCallback());
  ASSERT_TRUE(SimulateNetworkError(rotate_url, net::ERR_NETWORK_CHANGED));
  ASSERT_FALSE(network_change_future.Get().has_value());
  EXPECT_THAT(network_change_future.Get().error(),
              Eq(TrustedVaultRequest::HttpStatus::kNetworkError));
  EXPECT_EQ(test_url_loader_factory().NumPending(), 0);
}

TEST_P(SecurityDomainServiceClientImplTest, ListProductKeys) {
  constexpr char kProductName[] = "test_product";
  const GURL filtered_url =
      GetFullListProductKeysURLForTesting(kTestURL, kProductName);

  trusted_vault_pb::ListProductKeysResponse response_proto;
  trusted_vault_pb::WrappedProductKeysByProductName* by_product =
      response_proto.add_wrapped_product_keys();
  by_product->set_product_name(kProductName);
  trusted_vault_pb::WrappedProductKey* key =
      by_product->add_wrapped_product_keys();
  key->set_wrapped_product_key_material("wrapped_key_bytes");
  key->set_shared_key_epoch(5);
  key->set_product_key_epoch(12);

  base::MockCallback<TrustedVaultRequest::RecordFetchStatusCallback>
      record_fetch_status_callback;
  EXPECT_CALL(record_fetch_status_callback, Run(net::HTTP_OK, net::OK));

  ListProductKeysFuture future;
  std::unique_ptr<SecurityDomainServiceClient::Request> request =
      client().ListProductKeys(CoreAccountId(), kProductName, base::Seconds(0),
                               record_fetch_status_callback.Get(),
                               future.GetCallback());
  ASSERT_THAT(request, NotNull());

  ASSERT_THAT(ExpectPendingRequest("GET", filtered_url), NotNull());
  ASSERT_TRUE(RespondToRequest(filtered_url, net::HTTP_OK,
                               response_proto.SerializeAsString()));
  ASSERT_TRUE(future.Get().has_value());
  ASSERT_THAT(future.Get()->wrapped_product_keys(), SizeIs(1));
  EXPECT_THAT(future.Get()->wrapped_product_keys(0).product_name(),
              Eq(kProductName));
  ASSERT_THAT(future.Get()->wrapped_product_keys(0).wrapped_product_keys(),
              SizeIs(1));
  const trusted_vault_pb::WrappedProductKey& returned_key =
      future.Get()->wrapped_product_keys(0).wrapped_product_keys(0);
  EXPECT_THAT(returned_key.wrapped_product_key_material(),
              Eq("wrapped_key_bytes"));
  EXPECT_THAT(returned_key.shared_key_epoch(), Eq(5));
  EXPECT_THAT(returned_key.product_key_epoch(), Eq(12));

  // Unfiltered request omits `key_filter.product_name`.
  const GURL unfiltered_url =
      GetFullListProductKeysURLForTesting(kTestURL, std::nullopt);
  ListProductKeysFuture unfiltered_future;
  request = client().ListProductKeys(CoreAccountId(), std::nullopt,
                                     base::Seconds(0), base::DoNothing(),
                                     unfiltered_future.GetCallback());
  ASSERT_THAT(request, NotNull());
  ASSERT_THAT(ExpectPendingRequest("GET", unfiltered_url), NotNull());
  ASSERT_TRUE(RespondToRequest(
      unfiltered_url, net::HTTP_OK,
      trusted_vault_pb::ListProductKeysResponse().SerializeAsString()));
  ASSERT_TRUE(unfiltered_future.Get().has_value());
  EXPECT_TRUE(unfiltered_future.Get()->wrapped_product_keys().empty());
}

TEST_P(SecurityDomainServiceClientImplTest, ListProductKeysErrors) {
  constexpr char kProductName[] = "test_product";
  const GURL list_url =
      GetFullListProductKeysURLForTesting(kTestURL, kProductName);

  struct ErrorCase {
    const char* label;
    net::HttpStatusCode http_code;
    std::string body;
    TrustedVaultRequest::HttpStatus expected_status;
  };
  const ErrorCase kCases[] = {
      {"corrupted_proto", net::HTTP_OK, "corrupted_proto_bytes",
       TrustedVaultRequest::HttpStatus::kOtherError},
      {"bad_request", net::HTTP_BAD_REQUEST, "",
       TrustedVaultRequest::HttpStatus::kBadRequest},
      {"not_found", net::HTTP_NOT_FOUND, "",
       TrustedVaultRequest::HttpStatus::kNotFound},
      {"server_error", net::HTTP_INTERNAL_SERVER_ERROR, "",
       TrustedVaultRequest::HttpStatus::kOtherError},
  };

  for (const ErrorCase& error_case : kCases) {
    SCOPED_TRACE(error_case.label);
    ListProductKeysFuture future;
    std::unique_ptr<SecurityDomainServiceClient::Request> request =
        client().ListProductKeys(CoreAccountId(), kProductName,
                                 base::Seconds(0), base::DoNothing(),
                                 future.GetCallback());
    ASSERT_THAT(request, NotNull());
    ASSERT_TRUE(
        RespondToRequest(list_url, error_case.http_code, error_case.body));
    ASSERT_FALSE(future.Get().has_value());
    EXPECT_THAT(future.Get().error(), Eq(error_case.expected_status));
  }

  // Destroying the request cancels it without running the callback.
  base::MockCallback<SecurityDomainServiceClient::ListProductKeysCallback>
      cancelled_callback;
  EXPECT_CALL(cancelled_callback, Run).Times(0);
  std::unique_ptr<SecurityDomainServiceClient::Request> request =
      client().ListProductKeys(CoreAccountId(), kProductName, base::Seconds(0),
                               base::DoNothing(), cancelled_callback.Get());
  ASSERT_THAT(request, NotNull());
  ASSERT_THAT(GetPendingHTTPRequest(), NotNull());
  request.reset();
  EXPECT_EQ(test_url_loader_factory().NumPending(), 0);
}

TEST_P(SecurityDomainServiceClientImplTest, ListProductKeysRetries) {
  constexpr char kProductName[] = "test_product";
  const GURL list_url =
      GetFullListProductKeysURLForTesting(kTestURL, kProductName);

  // Transient network errors retry within `max_retry_duration`.
  base::MockCallback<TrustedVaultRequest::RecordFetchStatusCallback>
      record_fetch_status_callback;
  EXPECT_CALL(record_fetch_status_callback,
              Run(/*http_status=*/0, net::ERR_FAILED));
  EXPECT_CALL(record_fetch_status_callback, Run(net::HTTP_OK, net::OK));

  ListProductKeysFuture retry_future;
  std::unique_ptr<SecurityDomainServiceClient::Request> request =
      client().ListProductKeys(CoreAccountId(), kProductName,
                               /*max_retry_duration=*/base::Minutes(1),
                               record_fetch_status_callback.Get(),
                               retry_future.GetCallback());
  ASSERT_THAT(request, NotNull());
  ASSERT_TRUE(SimulateNetworkError(list_url));
  EXPECT_FALSE(retry_future.IsReady());

  task_environment().FastForwardBy(base::Seconds(15));
  ASSERT_TRUE(RespondToRequest(
      list_url, net::HTTP_OK,
      trusted_vault_pb::ListProductKeysResponse().SerializeAsString()));
  EXPECT_TRUE(retry_future.Get().has_value());

  // `max_retry_duration = 0` disables retries.
  ListProductKeysFuture no_retry_future;
  request = client().ListProductKeys(CoreAccountId(), kProductName,
                                     base::Seconds(0), base::DoNothing(),
                                     no_retry_future.GetCallback());
  ASSERT_THAT(request, NotNull());
  ASSERT_TRUE(SimulateNetworkError(list_url));
  ASSERT_FALSE(no_retry_future.Get().has_value());
  EXPECT_THAT(no_retry_future.Get().error(),
              Eq(TrustedVaultRequest::HttpStatus::kNetworkError));
}

TEST_P(SecurityDomainServiceClientImplTest, StoreProductKeySuccess) {
  const GURL store_url = GetFullStoreProductKeyURLForTesting(kTestURL);
  trusted_vault_pb::StoreProductKeyRequest request_proto;
  request_proto.set_product_name("test_product");
  request_proto.set_wrapped_product_key_material("wrapped_key_bytes");
  request_proto.set_shared_key_epoch(5);

  trusted_vault_pb::StoreProductKeyResponse response_proto;
  response_proto.set_new_product_key_epoch(42);

  base::MockCallback<TrustedVaultRequest::RecordFetchStatusCallback>
      record_fetch_status_callback;
  EXPECT_CALL(record_fetch_status_callback, Run(net::HTTP_OK, net::OK));

  StoreProductKeyFuture future;
  std::unique_ptr<SecurityDomainServiceClient::Request> request =
      client().StoreProductKey(CoreAccountId(), request_proto,
                               record_fetch_status_callback.Get(),
                               future.GetCallback());
  ASSERT_THAT(request, NotNull());

  const network::TestURLLoaderFactory::PendingRequest* pending_request =
      ExpectPendingRequest("POST", store_url);
  ASSERT_THAT(pending_request, NotNull());

  trusted_vault_pb::StoreProductKeyRequest deserialized_body;
  ASSERT_TRUE(deserialized_body.ParseFromString(
      network::GetUploadData(pending_request->request)));
  EXPECT_THAT(deserialized_body.product_name(), Eq("test_product"));
  EXPECT_THAT(deserialized_body.wrapped_product_key_material(),
              Eq("wrapped_key_bytes"));
  EXPECT_THAT(deserialized_body.shared_key_epoch(), Eq(5));

  ASSERT_TRUE(RespondToRequest(store_url, net::HTTP_OK,
                               response_proto.SerializeAsString()));
  ASSERT_TRUE(future.Get().has_value());
  EXPECT_THAT(future.Get()->new_product_key_epoch(), Eq(42));
}

TEST_P(SecurityDomainServiceClientImplTest, StoreProductKeyErrors) {
  const GURL store_url = GetFullStoreProductKeyURLForTesting(kTestURL);
  trusted_vault_pb::StoreProductKeyRequest request_proto;
  request_proto.set_product_name("test_product");
  request_proto.set_wrapped_product_key_material("wrapped_key_bytes");
  request_proto.set_shared_key_epoch(5);

  // HTTP 400 (`FAILED_PRECONDITION` / `INVALID_ARGUMENT`), HTTP 500, corrupted
  // proto, and non-retried network error.
  StoreProductKeyFuture bad_request_future;
  std::unique_ptr<SecurityDomainServiceClient::Request> request =
      client().StoreProductKey(CoreAccountId(), request_proto,
                               base::DoNothing(),
                               bad_request_future.GetCallback());
  ASSERT_TRUE(RespondToRequest(store_url, net::HTTP_BAD_REQUEST));
  ASSERT_FALSE(bad_request_future.Get().has_value());
  EXPECT_THAT(bad_request_future.Get().error(),
              Eq(TrustedVaultRequest::HttpStatus::kBadRequest));

  StoreProductKeyFuture server_error_future;
  request = client().StoreProductKey(CoreAccountId(), request_proto,
                                     base::DoNothing(),
                                     server_error_future.GetCallback());
  ASSERT_TRUE(RespondToRequest(store_url, net::HTTP_INTERNAL_SERVER_ERROR));
  ASSERT_FALSE(server_error_future.Get().has_value());
  EXPECT_THAT(server_error_future.Get().error(),
              Eq(TrustedVaultRequest::HttpStatus::kOtherError));

  StoreProductKeyFuture corrupt_future;
  request =
      client().StoreProductKey(CoreAccountId(), request_proto,
                               base::DoNothing(), corrupt_future.GetCallback());
  ASSERT_TRUE(
      RespondToRequest(store_url, net::HTTP_OK, "corrupted_proto_bytes"));
  ASSERT_FALSE(corrupt_future.Get().has_value());
  EXPECT_THAT(corrupt_future.Get().error(),
              Eq(TrustedVaultRequest::HttpStatus::kOtherError));

  // Transient network errors (including `net::ERR_NETWORK_CHANGED`) fail
  // immediately without retrying because `StoreProductKey` is not idempotent.
  for (net::Error net_error : {net::ERR_FAILED, net::ERR_NETWORK_CHANGED}) {
    StoreProductKeyFuture no_retry_future;
    request = client().StoreProductKey(CoreAccountId(), request_proto,
                                       base::DoNothing(),
                                       no_retry_future.GetCallback());
    ASSERT_TRUE(SimulateNetworkError(store_url, net_error));
    ASSERT_FALSE(no_retry_future.Get().has_value());
    EXPECT_THAT(no_retry_future.Get().error(),
                Eq(TrustedVaultRequest::HttpStatus::kNetworkError));
    EXPECT_EQ(test_url_loader_factory().NumPending(), 0);
  }

  // Destroying the request cancels it without running the callback.
  base::MockCallback<SecurityDomainServiceClient::StoreProductKeyCallback>
      cancelled_callback;
  EXPECT_CALL(cancelled_callback, Run).Times(0);
  request =
      client().StoreProductKey(CoreAccountId(), request_proto,
                               base::DoNothing(), cancelled_callback.Get());
  ASSERT_THAT(request, NotNull());
  ASSERT_THAT(GetPendingHTTPRequest(), NotNull());
  request.reset();
  EXPECT_EQ(test_url_loader_factory().NumPending(), 0);
}

}  // namespace

}  // namespace trusted_vault
