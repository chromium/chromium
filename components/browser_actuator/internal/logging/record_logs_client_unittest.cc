// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/browser_actuator/internal/logging/record_logs_client.h"

#include <cstddef>
#include <memory>
#include <string>
#include <vector>

#include "base/memory/scoped_refptr.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "components/browser_actuator/internal/features.h"
#include "components/browser_actuator/public/features.h"
#include "components/browser_actuator/public/proto/browser_actuator_flow.pb.h"
#include "components/browser_actuator/public/proto/logging_service.pb.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "google_apis/gaia/core_account_id.h"
#include "google_apis/gaia/google_service_auth_error.h"
#include "net/base/net_errors.h"
#include "net/http/http_request_headers.h"
#include "net/http/http_status_code.h"
#include "net/traffic_annotation/network_traffic_annotation_test_helper.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "services/network/public/cpp/url_loader_completion_status.h"
#include "services/network/public/cpp/weak_wrapper_shared_url_loader_factory.h"
#include "services/network/public/mojom/fetch_api.mojom-shared.h"
#include "services/network/test/test_url_loader_factory.h"
#include "services/network/test/test_utils.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace browser_actuator {
namespace {

constexpr char kEndpoint[] = "https://example.com/v1:recordLogs?alt=proto";

RecordLogsRequest MakeTestRequest() {
  RecordLogsRequest request;
  request.set_request_id("req-1");
  request.set_session_id("session-1");
  request.set_chrome_version("153.0.0.0");
  request.set_task_id(42);
  auto* flow = request.add_flows();
  auto* step = flow->add_steps();
  step->set_type(BrowserActuatorFlow::Step::ACTUATION_TURN_FLOW_START);
  return request;
}

class RecordLogsClientTest
    : public testing::Test,
      public signin::IdentityManager::DiagnosticsObserver {
 protected:
  explicit RecordLogsClientTest(
      base::test::TaskEnvironment::TimeSource time_source =
          base::test::TaskEnvironment::TimeSource::SYSTEM_TIME)
      : task_environment_(time_source),
        identity_test_env_(&test_url_loader_factory_) {
    test_shared_loader_factory_ =
        base::MakeRefCounted<network::WeakWrapperSharedURLLoaderFactory>(
            &test_url_loader_factory_);

    test_url_loader_factory_.SetInterceptor(base::BindLambdaForTesting(
        [this](const network::ResourceRequest& request) {
          requests_.push_back(request);
        }));

    identity_test_env_.identity_manager()->AddDiagnosticsObserver(this);
    identity_test_env_.MakePrimaryAccountAvailable(
        "test@example.com", signin::ConsentLevel::kSignin);
    identity_test_env_.SetAutomaticIssueOfAccessTokens(true);
  }

  ~RecordLogsClientTest() override {
    identity_test_env_.identity_manager()->RemoveDiagnosticsObserver(this);
  }

  // signin::IdentityManager::DiagnosticsObserver:
  void OnAccessTokenRemovedFromCache(const CoreAccountId& account_id,
                                     const signin::ScopeSet& scopes) override {
    removed_token_account_ids_.push_back(account_id);
  }

  base::test::TaskEnvironment task_environment_;
  network::TestURLLoaderFactory test_url_loader_factory_;
  std::vector<network::ResourceRequest> requests_;
  std::vector<CoreAccountId> removed_token_account_ids_;
  scoped_refptr<network::SharedURLLoaderFactory> test_shared_loader_factory_;
  signin::IdentityTestEnvironment identity_test_env_;
};

class RecordLogsClient4xxTest : public RecordLogsClientTest,
                                public testing::WithParamInterface<int> {};

class RecordLogsClientMockTimeTest : public RecordLogsClientTest {
 protected:
  RecordLogsClientMockTimeTest()
      : RecordLogsClientTest(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}
};

struct ScopedPendingCapFeature {
  ScopedPendingCapFeature() {
    feature_list.InitAndEnableFeatureWithParameters(
        kBrowserActuatorFlowLogging,
        {{kFlowLoggingMaxPendingRequests.name, "2"}});
  }
  base::test::ScopedFeatureList feature_list;
};

class RecordLogsClientPendingCapTest : private ScopedPendingCapFeature,
                                       public RecordLogsClientTest {};

TEST_F(RecordLogsClientTest, SendsAuthorizedProtoPost) {
  RecordLogsClient client(test_shared_loader_factory_,
                          identity_test_env_.identity_manager(),
                          GURL(kEndpoint), TRAFFIC_ANNOTATION_FOR_TESTS);
  test_url_loader_factory_.AddResponse(kEndpoint, "", net::HTTP_OK);

  RecordLogsRequest input = MakeTestRequest();
  base::test::TestFuture<int> future;
  client.RecordLogs(input, future.GetCallback());

  EXPECT_EQ(net::HTTP_OK, future.Get());
  ASSERT_EQ(1u, requests_.size());

  const auto& request = requests_[0];
  EXPECT_EQ(kEndpoint, request.url.spec());
  EXPECT_EQ(net::HttpRequestHeaders::kPostMethod, request.method);
  EXPECT_TRUE(
      request.headers.HasHeader(net::HttpRequestHeaders::kAuthorization));
  EXPECT_EQ("application/x-protobuf",
            request.headers.GetHeader(net::HttpRequestHeaders::kContentType));

  RecordLogsRequest sent_proto;
  ASSERT_TRUE(sent_proto.ParseFromString(network::GetUploadData(request)));
  EXPECT_EQ(input.SerializeAsString(), sent_proto.SerializeAsString());
}

TEST_F(RecordLogsClientTest, OmitsCredentialsAndErrorsOnRedirect) {
  RecordLogsClient client(test_shared_loader_factory_,
                          identity_test_env_.identity_manager(),
                          GURL(kEndpoint), TRAFFIC_ANNOTATION_FOR_TESTS);
  test_url_loader_factory_.AddResponse(kEndpoint, "", net::HTTP_OK);

  base::test::TestFuture<int> future;
  client.RecordLogs(MakeTestRequest(), future.GetCallback());

  EXPECT_EQ(net::HTTP_OK, future.Get());
  ASSERT_EQ(1u, requests_.size());
  EXPECT_EQ(network::mojom::CredentialsMode::kOmit,
            requests_[0].credentials_mode);
  EXPECT_EQ(network::mojom::RedirectMode::kError, requests_[0].redirect_mode);
}

TEST_F(RecordLogsClientTest, Retries5xx) {
  base::HistogramTester histogram_tester;
  RecordLogsClient client(test_shared_loader_factory_,
                          identity_test_env_.identity_manager(),
                          GURL(kEndpoint), TRAFFIC_ANNOTATION_FOR_TESTS);
  test_url_loader_factory_.AddResponse(kEndpoint, "Unavailable",
                                       net::HTTP_SERVICE_UNAVAILABLE);

  base::test::TestFuture<int> future;
  client.RecordLogs(MakeTestRequest(), future.GetCallback());

  EXPECT_EQ(net::HTTP_SERVICE_UNAVAILABLE, future.Get());
  // 1 initial attempt + 3 retries on 5xx.
  EXPECT_EQ(4u, requests_.size());
  histogram_tester.ExpectUniqueSample("Browser.Actuator.FlowLogging.HttpStatus",
                                      net::HTTP_SERVICE_UNAVAILABLE, 1);
  histogram_tester.ExpectUniqueSample("Browser.Actuator.FlowLogging.DropReason",
                                      FlowLoggingDropReason::kHttp5xx, 1);
}

TEST_P(RecordLogsClient4xxTest, Drops4xxWithoutRetry) {
  const int status_code = GetParam();
  base::HistogramTester histogram_tester;
  RecordLogsClient client(test_shared_loader_factory_,
                          identity_test_env_.identity_manager(),
                          GURL(kEndpoint), TRAFFIC_ANNOTATION_FOR_TESTS);
  test_url_loader_factory_.AddResponse(
      kEndpoint, "Error", static_cast<net::HttpStatusCode>(status_code));

  base::test::TestFuture<int> future;
  client.RecordLogs(MakeTestRequest(), future.GetCallback());

  EXPECT_EQ(status_code, future.Get());
  EXPECT_EQ(1u, requests_.size());
  histogram_tester.ExpectUniqueSample("Browser.Actuator.FlowLogging.HttpStatus",
                                      status_code, 1);
  histogram_tester.ExpectUniqueSample("Browser.Actuator.FlowLogging.DropReason",
                                      FlowLoggingDropReason::kHttp4xx, 1);
}

INSTANTIATE_TEST_SUITE_P(ClientErrors,
                         RecordLogsClient4xxTest,
                         testing::Values(net::HTTP_BAD_REQUEST,
                                         net::HTTP_FORBIDDEN,
                                         net::HTTP_NOT_FOUND,
                                         net::HTTP_TOO_MANY_REQUESTS));

TEST_F(RecordLogsClientTest, EvictsTokenAndRetriesOnceOn401) {
  identity_test_env_.SetAutomaticIssueOfAccessTokens(false);
  RecordLogsClient client(test_shared_loader_factory_,
                          identity_test_env_.identity_manager(),
                          GURL(kEndpoint), TRAFFIC_ANNOTATION_FOR_TESTS);

  const RecordLogsRequest input = MakeTestRequest();
  base::test::TestFuture<int> future;
  client.RecordLogs(input, future.GetCallback());

  identity_test_env_.WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
      "stale_token", base::Time::Now() + base::Hours(1));
  ASSERT_TRUE(
      base::test::RunUntil([this]() { return requests_.size() == 1u; }));
  EXPECT_EQ("Bearer stale_token", requests_[0].headers.GetHeader(
                                      net::HttpRequestHeaders::kAuthorization));

  test_url_loader_factory_.SimulateResponseForPendingRequest(
      kEndpoint, "Unauthorized", net::HTTP_UNAUTHORIZED);
  EXPECT_EQ(1u, removed_token_account_ids_.size());

  identity_test_env_.WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
      "fresh_token", base::Time::Now() + base::Hours(1));
  ASSERT_TRUE(
      base::test::RunUntil([this]() { return requests_.size() == 2u; }));
  EXPECT_EQ("Bearer fresh_token", requests_[1].headers.GetHeader(
                                      net::HttpRequestHeaders::kAuthorization));
  RecordLogsRequest retried_proto;
  ASSERT_TRUE(
      retried_proto.ParseFromString(network::GetUploadData(requests_[1])));
  EXPECT_EQ(input.SerializeAsString(), retried_proto.SerializeAsString());

  test_url_loader_factory_.SimulateResponseForPendingRequest(kEndpoint, "",
                                                             net::HTTP_OK);
  EXPECT_EQ(net::HTTP_OK, future.Get());
}

TEST_F(RecordLogsClientTest, StopsAfterSingleRetryOnRepeated401) {
  base::HistogramTester histogram_tester;
  identity_test_env_.SetAutomaticIssueOfAccessTokens(false);
  RecordLogsClient client(test_shared_loader_factory_,
                          identity_test_env_.identity_manager(),
                          GURL(kEndpoint), TRAFFIC_ANNOTATION_FOR_TESTS);

  base::test::TestFuture<int> future;
  client.RecordLogs(MakeTestRequest(), future.GetCallback());

  identity_test_env_.WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
      "first_token", base::Time::Now() + base::Hours(1));
  ASSERT_TRUE(
      base::test::RunUntil([this]() { return requests_.size() == 1u; }));
  test_url_loader_factory_.SimulateResponseForPendingRequest(
      kEndpoint, "Unauthorized", net::HTTP_UNAUTHORIZED);

  identity_test_env_.WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
      "second_token", base::Time::Now() + base::Hours(1));
  ASSERT_TRUE(
      base::test::RunUntil([this]() { return requests_.size() == 2u; }));
  test_url_loader_factory_.SimulateResponseForPendingRequest(
      kEndpoint, "Unauthorized", net::HTTP_UNAUTHORIZED);

  EXPECT_EQ(net::HTTP_UNAUTHORIZED, future.Get());
  EXPECT_EQ(2u, requests_.size());
  EXPECT_EQ(2u, removed_token_account_ids_.size());
  histogram_tester.ExpectUniqueSample("Browser.Actuator.FlowLogging.DropReason",
                                      FlowLoggingDropReason::kHttp4xx, 1);
}

#if !BUILDFLAG(IS_CHROMEOS)
TEST_F(RecordLogsClientTest, DoesNotRetry401AfterAccountSwitch) {
  identity_test_env_.SetAutomaticIssueOfAccessTokens(false);
  const CoreAccountId initial_account_id =
      identity_test_env_.identity_manager()->GetPrimaryAccountId(
          signin::ConsentLevel::kSignin);

  RecordLogsClient client(test_shared_loader_factory_,
                          identity_test_env_.identity_manager(),
                          GURL(kEndpoint), TRAFFIC_ANNOTATION_FOR_TESTS);

  base::test::TestFuture<int> future;
  client.RecordLogs(MakeTestRequest(), future.GetCallback());

  identity_test_env_.WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
      "account1_token", base::Time::Now() + base::Hours(1));
  ASSERT_TRUE(
      base::test::RunUntil([this]() { return requests_.size() == 1u; }));

  identity_test_env_.ClearPrimaryAccount();
  const AccountInfo new_account =
      identity_test_env_.MakePrimaryAccountAvailable(
          "other@example.com", signin::ConsentLevel::kSignin);
  ASSERT_NE(initial_account_id, new_account.GetAccountId());

  test_url_loader_factory_.SimulateResponseForPendingRequest(
      kEndpoint, "Unauthorized", net::HTTP_UNAUTHORIZED);

  EXPECT_EQ(net::HTTP_UNAUTHORIZED, future.Get());
  EXPECT_EQ(1u, requests_.size());
  ASSERT_EQ(1u, removed_token_account_ids_.size());
  EXPECT_EQ(initial_account_id, removed_token_account_ids_[0]);
}

TEST_F(RecordLogsClientTest, DoesNotRetry401AfterSignOut) {
  identity_test_env_.SetAutomaticIssueOfAccessTokens(false);
  const CoreAccountId initial_account_id =
      identity_test_env_.identity_manager()->GetPrimaryAccountId(
          signin::ConsentLevel::kSignin);

  RecordLogsClient client(test_shared_loader_factory_,
                          identity_test_env_.identity_manager(),
                          GURL(kEndpoint), TRAFFIC_ANNOTATION_FOR_TESTS);

  base::test::TestFuture<int> future;
  client.RecordLogs(MakeTestRequest(), future.GetCallback());

  identity_test_env_.WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
      "account1_token", base::Time::Now() + base::Hours(1));
  ASSERT_TRUE(
      base::test::RunUntil([this]() { return requests_.size() == 1u; }));

  identity_test_env_.ClearPrimaryAccount();

  test_url_loader_factory_.SimulateResponseForPendingRequest(
      kEndpoint, "Unauthorized", net::HTTP_UNAUTHORIZED);

  EXPECT_EQ(net::HTTP_UNAUTHORIZED, future.Get());
  EXPECT_EQ(1u, requests_.size());
  ASSERT_EQ(1u, removed_token_account_ids_.size());
  EXPECT_EQ(initial_account_id, removed_token_account_ids_[0]);
}

TEST_F(RecordLogsClientTest, RejectsWithoutPrimaryAccount) {
  base::HistogramTester histogram_tester;
  identity_test_env_.ClearPrimaryAccount();

  RecordLogsClient client(test_shared_loader_factory_,
                          identity_test_env_.identity_manager(),
                          GURL(kEndpoint), TRAFFIC_ANNOTATION_FOR_TESTS);

  base::test::TestFuture<int> future;
  client.RecordLogs(MakeTestRequest(), future.GetCallback());
  EXPECT_FALSE(future.IsReady());

  EXPECT_EQ(-1, future.Get());
  EXPECT_TRUE(requests_.empty());
  histogram_tester.ExpectUniqueSample("Browser.Actuator.FlowLogging.DropReason",
                                      FlowLoggingDropReason::kNoAccount, 1);
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

TEST_F(RecordLogsClientTest, RejectsUntrustworthyEndpoint) {
  base::HistogramTester histogram_tester;
  RecordLogsClient client(test_shared_loader_factory_,
                          identity_test_env_.identity_manager(),
                          GURL("http://example.com/v1:recordLogs?alt=proto"),
                          TRAFFIC_ANNOTATION_FOR_TESTS);

  base::test::TestFuture<int> future;
  client.RecordLogs(MakeTestRequest(), future.GetCallback());
  EXPECT_FALSE(future.IsReady());

  EXPECT_EQ(-1, future.Get());
  EXPECT_TRUE(requests_.empty());
  histogram_tester.ExpectUniqueSample("Browser.Actuator.FlowLogging.DropReason",
                                      FlowLoggingDropReason::kInvalidEndpoint,
                                      1);
}

TEST_F(RecordLogsClientPendingCapTest, RejectsAtPendingCap) {
  base::HistogramTester histogram_tester;

  RecordLogsClient client(test_shared_loader_factory_,
                          identity_test_env_.identity_manager(),
                          GURL(kEndpoint), TRAFFIC_ANNOTATION_FOR_TESTS);

  base::test::TestFuture<int> f1;
  base::test::TestFuture<int> f2;
  base::test::TestFuture<int> f3;
  client.RecordLogs(MakeTestRequest(), f1.GetCallback());
  client.RecordLogs(MakeTestRequest(), f2.GetCallback());
  client.RecordLogs(MakeTestRequest(), f3.GetCallback());

  EXPECT_EQ(-1, f3.Get());
  ASSERT_TRUE(
      base::test::RunUntil([this]() { return requests_.size() == 2u; }));
  histogram_tester.ExpectUniqueSample("Browser.Actuator.FlowLogging.DropReason",
                                      FlowLoggingDropReason::kQueueFull, 1);

  test_url_loader_factory_.SimulateResponseForPendingRequest(kEndpoint, "",
                                                             net::HTTP_OK);
  EXPECT_EQ(net::HTTP_OK, f1.Get());

  base::test::TestFuture<int> f4;
  client.RecordLogs(MakeTestRequest(), f4.GetCallback());
  EXPECT_TRUE(
      base::test::RunUntil([this]() { return requests_.size() == 3u; }));
}

TEST_F(RecordLogsClientTest, FailsWhenAccessTokenFetchFails) {
  base::HistogramTester histogram_tester;
  identity_test_env_.SetAutomaticIssueOfAccessTokens(false);

  RecordLogsClient client(test_shared_loader_factory_,
                          identity_test_env_.identity_manager(),
                          GURL(kEndpoint), TRAFFIC_ANNOTATION_FOR_TESTS);

  base::test::TestFuture<int> future;
  client.RecordLogs(MakeTestRequest(), future.GetCallback());
  identity_test_env_.WaitForAccessTokenRequestIfNecessaryAndRespondWithError(
      GoogleServiceAuthError::FromServiceError(""));

  EXPECT_EQ(-1, future.Get());
  EXPECT_TRUE(requests_.empty());
  EXPECT_EQ(0u, client.GetPendingRequestsCountForTesting());
  histogram_tester.ExpectUniqueSample("Browser.Actuator.FlowLogging.DropReason",
                                      FlowLoggingDropReason::kAuthFailed, 1);
}

#if !BUILDFLAG(IS_CHROMEOS)
TEST_F(RecordLogsClientTest, FailsWhenPrimaryAccountSwitchesDuringTokenFetch) {
  base::HistogramTester histogram_tester;
  identity_test_env_.SetAutomaticIssueOfAccessTokens(false);
  const CoreAccountId initial_account_id =
      identity_test_env_.identity_manager()->GetPrimaryAccountId(
          signin::ConsentLevel::kSignin);

  RecordLogsClient client(test_shared_loader_factory_,
                          identity_test_env_.identity_manager(),
                          GURL(kEndpoint), TRAFFIC_ANNOTATION_FOR_TESTS);

  base::test::TestFuture<int> future;
  client.RecordLogs(MakeTestRequest(), future.GetCallback());

  identity_test_env_.ClearPrimaryAccount();
  const AccountInfo new_account =
      identity_test_env_.MakePrimaryAccountAvailable(
          "other@example.com", signin::ConsentLevel::kSignin);
  ASSERT_NE(initial_account_id, new_account.GetAccountId());

  identity_test_env_.WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
      "stale_account_token", base::Time::Now() + base::Hours(1));

  EXPECT_EQ(-1, future.Get());
  EXPECT_TRUE(requests_.empty());
  EXPECT_EQ(0u, client.GetPendingRequestsCountForTesting());
  histogram_tester.ExpectUniqueSample("Browser.Actuator.FlowLogging.DropReason",
                                      FlowLoggingDropReason::kAuthFailed, 1);
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

TEST_F(RecordLogsClientTest, CancelPendingRequestsDropsCallbacks) {
  base::HistogramTester histogram_tester;
  RecordLogsClient client(test_shared_loader_factory_,
                          identity_test_env_.identity_manager(),
                          GURL(kEndpoint), TRAFFIC_ANNOTATION_FOR_TESTS);

  base::test::TestFuture<int> f1;
  base::test::TestFuture<int> f2;
  client.RecordLogs(MakeTestRequest(), f1.GetCallback());
  client.RecordLogs(MakeTestRequest(), f2.GetCallback());
  ASSERT_EQ(2u, client.GetPendingRequestsCountForTesting());
  ASSERT_TRUE(
      base::test::RunUntil([this]() { return requests_.size() == 2u; }));

  client.CancelPendingRequests();

  EXPECT_EQ(0u, client.GetPendingRequestsCountForTesting());
  EXPECT_FALSE(f1.IsReady());
  EXPECT_FALSE(f2.IsReady());
  histogram_tester.ExpectTotalCount(
      "Browser.Actuator.FlowLogging.UploadLatency", 0);
  histogram_tester.ExpectTotalCount("Browser.Actuator.FlowLogging.HttpStatus",
                                    0);
  histogram_tester.ExpectTotalCount("Browser.Actuator.FlowLogging.DropReason",
                                    0);
}

TEST_F(RecordLogsClientTest, DestructionCancelsInFlightRequest) {
  base::HistogramTester histogram_tester;
  auto client = std::make_unique<RecordLogsClient>(
      test_shared_loader_factory_, identity_test_env_.identity_manager(),
      GURL(kEndpoint), TRAFFIC_ANNOTATION_FOR_TESTS);

  base::test::TestFuture<int> future;
  client->RecordLogs(MakeTestRequest(), future.GetCallback());
  ASSERT_TRUE(
      base::test::RunUntil([this]() { return requests_.size() == 1u; }));

  client.reset();

  EXPECT_FALSE(future.IsReady());
  histogram_tester.ExpectTotalCount(
      "Browser.Actuator.FlowLogging.UploadLatency", 0);
  histogram_tester.ExpectTotalCount("Browser.Actuator.FlowLogging.HttpStatus",
                                    0);
  histogram_tester.ExpectTotalCount("Browser.Actuator.FlowLogging.DropReason",
                                    0);
}

TEST_F(RecordLogsClientTest, DestructionDropsPreDispatchRejectionCallback) {
  auto client = std::make_unique<RecordLogsClient>(
      test_shared_loader_factory_, identity_test_env_.identity_manager(),
      GURL("http://example.com/v1:recordLogs?alt=proto"),
      TRAFFIC_ANNOTATION_FOR_TESTS);

  base::test::TestFuture<int> future;
  client->RecordLogs(MakeTestRequest(), future.GetCallback());
  client.reset();

  task_environment_.RunUntilIdle();
  EXPECT_FALSE(future.IsReady());
}

TEST_F(RecordLogsClientTest, CallbackCanSafelyDeleteClient) {
  auto client = std::make_unique<RecordLogsClient>(
      test_shared_loader_factory_, identity_test_env_.identity_manager(),
      GURL(kEndpoint), TRAFFIC_ANNOTATION_FOR_TESTS);
  test_url_loader_factory_.AddResponse(kEndpoint, "", net::HTTP_OK);

  int received_status = 0;
  client->RecordLogs(MakeTestRequest(),
                     base::BindLambdaForTesting([&](int status) {
                       received_status = status;
                       client.reset();
                     }));

  EXPECT_TRUE(base::test::RunUntil([&]() { return client == nullptr; }));
  EXPECT_EQ(net::HTTP_OK, received_status);
}

TEST_F(RecordLogsClientMockTimeTest, TimesOut) {
  base::HistogramTester histogram_tester;
  RecordLogsClient client(test_shared_loader_factory_,
                          identity_test_env_.identity_manager(),
                          GURL(kEndpoint), TRAFFIC_ANNOTATION_FOR_TESTS);

  base::test::TestFuture<int> future;
  client.RecordLogs(MakeTestRequest(), future.GetCallback());
  ASSERT_TRUE(
      base::test::RunUntil([this]() { return requests_.size() == 1u; }));

  task_environment_.FastForwardBy(kFlowLoggingUploadTimeout.Get() +
                                  base::Seconds(1));

  EXPECT_EQ(-1, future.Get());
  EXPECT_EQ(0u, client.GetPendingRequestsCountForTesting());
  histogram_tester.ExpectUniqueSample("Browser.Actuator.FlowLogging.DropReason",
                                      FlowLoggingDropReason::kTimeout, 1);
  histogram_tester.ExpectTotalCount("Browser.Actuator.FlowLogging.HttpStatus",
                                    0);
}

TEST_F(RecordLogsClientTest, RecordsPayloadSizeLatencyAndStatusUma) {
  base::HistogramTester histogram_tester;
  RecordLogsClient client(test_shared_loader_factory_,
                          identity_test_env_.identity_manager(),
                          GURL(kEndpoint), TRAFFIC_ANNOTATION_FOR_TESTS);
  test_url_loader_factory_.AddResponse(kEndpoint, "", net::HTTP_OK);

  RecordLogsRequest request = MakeTestRequest();
  const size_t expected_size = request.ByteSizeLong();

  base::test::TestFuture<int> future;
  client.RecordLogs(request, future.GetCallback());

  EXPECT_EQ(net::HTTP_OK, future.Get());
  histogram_tester.ExpectUniqueSample(
      "Browser.Actuator.FlowLogging.PayloadSize", expected_size, 1);
  histogram_tester.ExpectTotalCount(
      "Browser.Actuator.FlowLogging.UploadLatency", 1);
  histogram_tester.ExpectUniqueSample("Browser.Actuator.FlowLogging.HttpStatus",
                                      net::HTTP_OK, 1);
  histogram_tester.ExpectTotalCount("Browser.Actuator.FlowLogging.DropReason",
                                    0);
}

TEST_F(RecordLogsClientTest, GetRecordLogsEndpointAppendsAltProto) {
  const GURL endpoint = GetRecordLogsEndpoint();
  EXPECT_TRUE(endpoint.is_valid());
  EXPECT_EQ("https", endpoint.scheme());
  EXPECT_EQ("/v1:recordLogs", endpoint.path());
  EXPECT_EQ("alt=proto", endpoint.query());
}

TEST_F(RecordLogsClientTest,
       FailsWhenNetworkErrorOccursAfterReceivingHttpOkHeaders) {
  base::HistogramTester histogram_tester;
  RecordLogsClient client(test_shared_loader_factory_,
                          identity_test_env_.identity_manager(),
                          GURL(kEndpoint), TRAFFIC_ANNOTATION_FOR_TESTS);
  test_url_loader_factory_.AddResponse(
      GURL(kEndpoint), network::CreateURLResponseHead(net::HTTP_OK),
      /*content=*/"",
      network::URLLoaderCompletionStatus(net::ERR_CONNECTION_RESET),
      network::TestURLLoaderFactory::Redirects(),
      network::TestURLLoaderFactory::kSendHeadersOnNetworkError);

  base::test::TestFuture<int> future;
  client.RecordLogs(MakeTestRequest(), future.GetCallback());

  EXPECT_EQ(-1, future.Get());
  histogram_tester.ExpectUniqueSample("Browser.Actuator.FlowLogging.DropReason",
                                      FlowLoggingDropReason::kNetworkError, 1);
  histogram_tester.ExpectTotalCount("Browser.Actuator.FlowLogging.HttpStatus",
                                    0);
}

TEST_F(RecordLogsClientTest, RejectsWithNullUrlLoaderFactory) {
  base::HistogramTester histogram_tester;
  RecordLogsClient client(/*url_loader_factory=*/nullptr,
                          identity_test_env_.identity_manager(),
                          GURL(kEndpoint), TRAFFIC_ANNOTATION_FOR_TESTS);

  base::test::TestFuture<int> future;
  client.RecordLogs(MakeTestRequest(), future.GetCallback());
  EXPECT_FALSE(future.IsReady());

  EXPECT_EQ(-1, future.Get());
  EXPECT_TRUE(requests_.empty());
  histogram_tester.ExpectUniqueSample("Browser.Actuator.FlowLogging.DropReason",
                                      FlowLoggingDropReason::kInvalidEndpoint,
                                      1);
}

TEST_F(RecordLogsClientTest, GetFlowLoggingTrafficAnnotationHasHashCode) {
  EXPECT_NE(0, GetFlowLoggingTrafficAnnotation().unique_id_hash_code);
}

}  // namespace
}  // namespace browser_actuator
