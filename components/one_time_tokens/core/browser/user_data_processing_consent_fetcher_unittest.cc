// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/one_time_tokens/core/browser/user_data_processing_consent_fetcher.h"

#include <memory>
#include <optional>
#include <utility>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/run_loop.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "components/one_time_tokens/core/browser/fetch_user_data_processing_consent_response.pb.h"
#include "components/one_time_tokens/core/browser/user_data_processing_consent_states.h"
#include "components/one_time_tokens/core/common/one_time_token_features.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "google_apis/gaia/google_service_auth_error.h"
#include "net/base/net_errors.h"
#include "net/http/http_status_code.h"
#include "services/network/public/cpp/url_loader_completion_status.h"
#include "services/network/public/cpp/weak_wrapper_shared_url_loader_factory.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "services/network/test/test_url_loader_factory.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace one_time_tokens {

namespace {

constexpr char kConsentEndpointUrl[] =
    "https://onetimetoken.pa.googleapis.com/v1/"
    "onetimetokens:fetchUserDataProcessingConsent?alt=proto";
constexpr char kAuthLatencyHistogram[] =
    "OneTimeTokens.Backend.FetchUserDataProcessingConsent.AuthLatency";
constexpr char kNetworkLatencyHistogram[] =
    "OneTimeTokens.Backend.FetchUserDataProcessingConsent.NetworkLatency";
constexpr char kSuccessHistogram[] =
    "OneTimeTokens.Backend.FetchUserDataProcessingConsent.Success";
constexpr char kSuccessLatencyHistogram[] =
    "OneTimeTokens.Backend.FetchUserDataProcessingConsent.SuccessLatency";
constexpr char kErrorLatencyHistogram[] =
    "OneTimeTokens.Backend.FetchUserDataProcessingConsent.ErrorLatency";
constexpr char kErrorCodeHistogram[] =
    "OneTimeTokens.Backend.FetchUserDataProcessingConsent.ErrorCode";
constexpr char kHttpResponseOrErrorCodeHistogram[] =
    "OneTimeTokens.Backend.FetchUserDataProcessingConsent."
    "HttpResponseOrErrorCode";

}  // namespace

class UserDataProcessingConsentFetcherTest : public testing::Test {
 public:
  UserDataProcessingConsentFetcherTest()
      : fetcher_(test_url_loader_factory_.GetSafeWeakWrapper(),
                 *identity_test_env_.identity_manager()) {}

  void SetUp() override {
    identity_test_env_.MakePrimaryAccountAvailable(
        "test@example.com", signin::ConsentLevel::kSignin);
  }

 protected:
  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  base::HistogramTester histogram_tester_;
  network::TestURLLoaderFactory test_url_loader_factory_;
  signin::IdentityTestEnvironment identity_test_env_;
  UserDataProcessingConsentFetcher fetcher_;
};

TEST_F(UserDataProcessingConsentFetcherTest, FetchSuccess) {
  base::test::TestFuture<std::optional<UserDataProcessingConsentStates>> future;
  fetcher_.Start(future.GetCallback());

  task_environment_.FastForwardBy(base::Milliseconds(100));
  identity_test_env_.WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
      "access_token", base::Time::Now() + base::Hours(1));

  ::google::internal::chrome::passwords::onetimetoken::v1::
      FetchUserDataProcessingConsentResponse response;
  response.set_comms_apps(::google::internal::chrome::passwords::onetimetoken::
                              v1::USER_DATA_PROCESSING_CONSENT_STATE_ENABLED);
  response.set_google_apps(::google::internal::chrome::passwords::onetimetoken::
                               v1::USER_DATA_PROCESSING_CONSENT_STATE_DISABLED);

  task_environment_.FastForwardBy(base::Milliseconds(250));
  test_url_loader_factory_.AddResponse(kConsentEndpointUrl,
                                       response.SerializeAsString());

  std::optional<UserDataProcessingConsentStates> result = future.Get();
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result->comms_apps, ConsentState::kEnabled);
  EXPECT_EQ(result->google_apps, ConsentState::kDisabled);

  histogram_tester_.ExpectUniqueTimeSample(kAuthLatencyHistogram,
                                           base::Milliseconds(100), 1);
  histogram_tester_.ExpectUniqueTimeSample(kNetworkLatencyHistogram,
                                           base::Milliseconds(250), 1);
  histogram_tester_.ExpectUniqueSample(kHttpResponseOrErrorCodeHistogram,
                                       net::HTTP_OK, 1);
  histogram_tester_.ExpectUniqueSample(kSuccessHistogram, true, 1);
  histogram_tester_.ExpectUniqueTimeSample(kSuccessLatencyHistogram,
                                           base::Milliseconds(350), 1);
  histogram_tester_.ExpectTotalCount(kErrorLatencyHistogram, 0);
  histogram_tester_.ExpectTotalCount(kErrorCodeHistogram, 0);
}

TEST_F(UserDataProcessingConsentFetcherTest, FetchNetworkError) {
  base::test::TestFuture<std::optional<UserDataProcessingConsentStates>> future;
  fetcher_.Start(future.GetCallback());

  task_environment_.FastForwardBy(base::Milliseconds(80));
  identity_test_env_.WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
      "access_token", base::Time::Now() + base::Hours(1));

  task_environment_.FastForwardBy(base::Milliseconds(150));
  test_url_loader_factory_.AddResponse(
      GURL(kConsentEndpointUrl), network::mojom::URLResponseHead::New(), "",
      network::URLLoaderCompletionStatus(net::ERR_FAILED));

  std::optional<UserDataProcessingConsentStates> result = future.Get();
  EXPECT_FALSE(result.has_value());

  histogram_tester_.ExpectUniqueTimeSample(kAuthLatencyHistogram,
                                           base::Milliseconds(80), 1);
  histogram_tester_.ExpectUniqueTimeSample(kNetworkLatencyHistogram,
                                           base::Milliseconds(150), 1);
  histogram_tester_.ExpectUniqueSample(kHttpResponseOrErrorCodeHistogram,
                                       net::ERR_FAILED, 1);
  histogram_tester_.ExpectUniqueSample(kSuccessHistogram, false, 1);
  histogram_tester_.ExpectTotalCount(kSuccessLatencyHistogram, 0);
  histogram_tester_.ExpectUniqueTimeSample(kErrorLatencyHistogram,
                                           base::Milliseconds(230), 1);
  histogram_tester_.ExpectUniqueSample(
      kErrorCodeHistogram,
      UserDataProcessingConsentFetcherErrorCode::kNetworkError, 1);
}

TEST_F(UserDataProcessingConsentFetcherTest, FetchMissingHttpHeaders) {
  base::test::TestFuture<std::optional<UserDataProcessingConsentStates>> future;
  fetcher_.Start(future.GetCallback());

  identity_test_env_.WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
      "access_token", base::Time::Now() + base::Hours(1));

  test_url_loader_factory_.AddResponse(
      GURL(kConsentEndpointUrl), network::mojom::URLResponseHead::New(), "",
      network::URLLoaderCompletionStatus(net::OK));

  std::optional<UserDataProcessingConsentStates> result = future.Get();
  EXPECT_FALSE(result.has_value());

  histogram_tester_.ExpectUniqueSample(kHttpResponseOrErrorCodeHistogram,
                                       net::ERR_FAILED, 1);
  histogram_tester_.ExpectUniqueSample(kSuccessHistogram, false, 1);
  histogram_tester_.ExpectUniqueSample(
      kErrorCodeHistogram,
      UserDataProcessingConsentFetcherErrorCode::kNetworkError, 1);
}

TEST_F(UserDataProcessingConsentFetcherTest, FetchAccessTokenError) {
  base::test::TestFuture<std::optional<UserDataProcessingConsentStates>> future;
  fetcher_.Start(future.GetCallback());

  task_environment_.FastForwardBy(base::Milliseconds(120));
  identity_test_env_.WaitForAccessTokenRequestIfNecessaryAndRespondWithError(
      GoogleServiceAuthError::FromConnectionError(net::ERR_FAILED));

  std::optional<UserDataProcessingConsentStates> result = future.Get();
  EXPECT_FALSE(result.has_value());

  histogram_tester_.ExpectUniqueTimeSample(kAuthLatencyHistogram,
                                           base::Milliseconds(120), 1);
  histogram_tester_.ExpectTotalCount(kNetworkLatencyHistogram, 0);
  histogram_tester_.ExpectTotalCount(kHttpResponseOrErrorCodeHistogram, 0);
  histogram_tester_.ExpectUniqueSample(kSuccessHistogram, false, 1);
  histogram_tester_.ExpectTotalCount(kSuccessLatencyHistogram, 0);
  histogram_tester_.ExpectUniqueTimeSample(kErrorLatencyHistogram,
                                           base::Milliseconds(120), 1);
  histogram_tester_.ExpectUniqueSample(
      kErrorCodeHistogram,
      UserDataProcessingConsentFetcherErrorCode::kAuthError, 1);
}

TEST_F(UserDataProcessingConsentFetcherTest,
       FetchUndefinedAndUnknownConsentStates) {
  base::test::TestFuture<std::optional<UserDataProcessingConsentStates>> future;
  fetcher_.Start(future.GetCallback());

  identity_test_env_.WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
      "access_token", base::Time::Now() + base::Hours(1));

  ::google::internal::chrome::passwords::onetimetoken::v1::
      FetchUserDataProcessingConsentResponse response;
  response.set_comms_apps(::google::internal::chrome::passwords::onetimetoken::
                              v1::USER_DATA_PROCESSING_CONSENT_STATE_UNDEFINED);
  response.set_google_apps(::google::internal::chrome::passwords::onetimetoken::
                               v1::USER_DATA_PROCESSING_CONSENT_STATE_UNKNOWN);

  test_url_loader_factory_.AddResponse(kConsentEndpointUrl,
                                       response.SerializeAsString());

  std::optional<UserDataProcessingConsentStates> result = future.Get();
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result->comms_apps, ConsentState::kUndefined);
  EXPECT_EQ(result->google_apps, ConsentState::kUnknown);

  histogram_tester_.ExpectUniqueSample(kHttpResponseOrErrorCodeHistogram,
                                       net::HTTP_OK, 1);
  histogram_tester_.ExpectUniqueSample(kSuccessHistogram, true, 1);
  histogram_tester_.ExpectTotalCount(kErrorCodeHistogram, 0);
}

TEST_F(UserDataProcessingConsentFetcherTest, FetchInvalidResponseBody) {
  base::test::TestFuture<std::optional<UserDataProcessingConsentStates>> future;
  fetcher_.Start(future.GetCallback());

  task_environment_.FastForwardBy(base::Milliseconds(60));
  identity_test_env_.WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
      "access_token", base::Time::Now() + base::Hours(1));

  // Respond with invalid (non-protobuf) body.
  task_environment_.FastForwardBy(base::Milliseconds(140));
  test_url_loader_factory_.AddResponse(kConsentEndpointUrl,
                                       "not a valid proto");

  std::optional<UserDataProcessingConsentStates> result = future.Get();
  EXPECT_FALSE(result.has_value());

  histogram_tester_.ExpectUniqueTimeSample(kAuthLatencyHistogram,
                                           base::Milliseconds(60), 1);
  histogram_tester_.ExpectUniqueTimeSample(kNetworkLatencyHistogram,
                                           base::Milliseconds(140), 1);
  histogram_tester_.ExpectUniqueSample(kHttpResponseOrErrorCodeHistogram,
                                       net::HTTP_OK, 1);
  histogram_tester_.ExpectUniqueSample(kSuccessHistogram, false, 1);
  histogram_tester_.ExpectTotalCount(kSuccessLatencyHistogram, 0);
  histogram_tester_.ExpectUniqueTimeSample(kErrorLatencyHistogram,
                                           base::Milliseconds(200), 1);
  histogram_tester_.ExpectUniqueSample(
      kErrorCodeHistogram,
      UserDataProcessingConsentFetcherErrorCode::kResponseParseError, 1);
}

TEST_F(UserDataProcessingConsentFetcherTest, FetchTimeout) {
  base::test::TestFuture<std::optional<UserDataProcessingConsentStates>> future;
  fetcher_.Start(future.GetCallback());

  task_environment_.FastForwardBy(base::Milliseconds(100));
  identity_test_env_.WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
      "access_token", base::Time::Now() + base::Hours(1));

  task_environment_.FastForwardBy(base::Seconds(3));
  EXPECT_TRUE(future.IsReady());

  std::optional<UserDataProcessingConsentStates> result = future.Get();
  EXPECT_FALSE(result.has_value());

  histogram_tester_.ExpectUniqueTimeSample(kAuthLatencyHistogram,
                                           base::Milliseconds(100), 1);
  histogram_tester_.ExpectUniqueTimeSample(kNetworkLatencyHistogram,
                                           base::Seconds(3), 1);
  histogram_tester_.ExpectUniqueSample(kHttpResponseOrErrorCodeHistogram,
                                       net::ERR_TIMED_OUT, 1);
  histogram_tester_.ExpectUniqueSample(kSuccessHistogram, false, 1);
  histogram_tester_.ExpectTotalCount(kSuccessLatencyHistogram, 0);
  histogram_tester_.ExpectUniqueTimeSample(kErrorLatencyHistogram,
                                           base::Milliseconds(3100), 1);
  histogram_tester_.ExpectUniqueSample(
      kErrorCodeHistogram,
      UserDataProcessingConsentFetcherErrorCode::kNetworkError, 1);
}

TEST_F(UserDataProcessingConsentFetcherTest, FetchTimeout_CustomFeatureParam) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      features::kGmailOtpRetrievalService,
      {{"user_data_processing_consent_fetch_timeout", "1s"}});

  base::test::TestFuture<std::optional<UserDataProcessingConsentStates>> future;
  fetcher_.Start(future.GetCallback());

  identity_test_env_.WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
      "access_token", base::Time::Now() + base::Hours(1));

  task_environment_.FastForwardBy(base::Milliseconds(900));
  EXPECT_FALSE(future.IsReady());

  task_environment_.FastForwardBy(base::Milliseconds(100));
  EXPECT_TRUE(future.IsReady());
  std::optional<UserDataProcessingConsentStates> result = future.Get();
  EXPECT_FALSE(result.has_value());

  histogram_tester_.ExpectUniqueTimeSample(kNetworkLatencyHistogram,
                                           base::Seconds(1), 1);
  histogram_tester_.ExpectUniqueSample(kHttpResponseOrErrorCodeHistogram,
                                       net::ERR_TIMED_OUT, 1);
  histogram_tester_.ExpectUniqueSample(kSuccessHistogram, false, 1);
  histogram_tester_.ExpectUniqueSample(
      kErrorCodeHistogram,
      UserDataProcessingConsentFetcherErrorCode::kNetworkError, 1);
}

TEST_F(UserDataProcessingConsentFetcherTest,
       DestroyedDuringAuthFetchRecordsNoMetrics) {
  auto fetcher = std::make_unique<UserDataProcessingConsentFetcher>(
      test_url_loader_factory_.GetSafeWeakWrapper(),
      *identity_test_env_.identity_manager());
  fetcher->Start(
      base::BindOnce([](std::optional<UserDataProcessingConsentStates>) {
        FAIL() << "Callback must not run after fetcher destruction.";
      }));

  task_environment_.FastForwardBy(base::Milliseconds(50));
  fetcher.reset();

  histogram_tester_.ExpectTotalCount(kAuthLatencyHistogram, 0);
  histogram_tester_.ExpectTotalCount(kNetworkLatencyHistogram, 0);
  histogram_tester_.ExpectTotalCount(kHttpResponseOrErrorCodeHistogram, 0);
  histogram_tester_.ExpectTotalCount(kSuccessHistogram, 0);
  histogram_tester_.ExpectTotalCount(kSuccessLatencyHistogram, 0);
  histogram_tester_.ExpectTotalCount(kErrorLatencyHistogram, 0);
  histogram_tester_.ExpectTotalCount(kErrorCodeHistogram, 0);
}

TEST_F(UserDataProcessingConsentFetcherTest,
       DestroyedDuringNetworkRequestRecordsOnlyAuthLatency) {
  auto fetcher = std::make_unique<UserDataProcessingConsentFetcher>(
      test_url_loader_factory_.GetSafeWeakWrapper(),
      *identity_test_env_.identity_manager());
  fetcher->Start(
      base::BindOnce([](std::optional<UserDataProcessingConsentStates>) {
        FAIL() << "Callback must not run after fetcher destruction.";
      }));

  task_environment_.FastForwardBy(base::Milliseconds(75));
  identity_test_env_.WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
      "access_token", base::Time::Now() + base::Hours(1));

  task_environment_.FastForwardBy(base::Milliseconds(100));
  fetcher.reset();

  histogram_tester_.ExpectUniqueTimeSample(kAuthLatencyHistogram,
                                           base::Milliseconds(75), 1);
  histogram_tester_.ExpectTotalCount(kNetworkLatencyHistogram, 0);
  histogram_tester_.ExpectTotalCount(kHttpResponseOrErrorCodeHistogram, 0);
  histogram_tester_.ExpectTotalCount(kSuccessHistogram, 0);
  histogram_tester_.ExpectTotalCount(kSuccessLatencyHistogram, 0);
  histogram_tester_.ExpectTotalCount(kErrorLatencyHistogram, 0);
  histogram_tester_.ExpectTotalCount(kErrorCodeHistogram, 0);
}

TEST_F(UserDataProcessingConsentFetcherTest,
       CallbackDestroyingFetcherRecordsMetricsSafely) {
  auto fetcher = std::make_unique<UserDataProcessingConsentFetcher>(
      test_url_loader_factory_.GetSafeWeakWrapper(),
      *identity_test_env_.identity_manager());

  base::RunLoop run_loop;
  bool callback_invoked = false;
  fetcher->Start(base::BindOnce(
      [](std::unique_ptr<UserDataProcessingConsentFetcher>* fetcher_ptr,
         bool* invoked, base::OnceClosure quit_closure,
         std::optional<UserDataProcessingConsentStates> result) {
        *invoked = true;
        EXPECT_TRUE(result.has_value());
        fetcher_ptr->reset();
        std::move(quit_closure).Run();
      },
      &fetcher, &callback_invoked, run_loop.QuitClosure()));

  task_environment_.FastForwardBy(base::Milliseconds(40));
  identity_test_env_.WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
      "access_token", base::Time::Now() + base::Hours(1));

  ::google::internal::chrome::passwords::onetimetoken::v1::
      FetchUserDataProcessingConsentResponse response;
  response.set_comms_apps(::google::internal::chrome::passwords::onetimetoken::
                              v1::USER_DATA_PROCESSING_CONSENT_STATE_ENABLED);
  response.set_google_apps(::google::internal::chrome::passwords::onetimetoken::
                               v1::USER_DATA_PROCESSING_CONSENT_STATE_ENABLED);

  task_environment_.FastForwardBy(base::Milliseconds(90));
  test_url_loader_factory_.AddResponse(kConsentEndpointUrl,
                                       response.SerializeAsString());
  run_loop.Run();

  EXPECT_TRUE(callback_invoked);
  EXPECT_EQ(fetcher, nullptr);
  histogram_tester_.ExpectUniqueTimeSample(kAuthLatencyHistogram,
                                           base::Milliseconds(40), 1);
  histogram_tester_.ExpectUniqueTimeSample(kNetworkLatencyHistogram,
                                           base::Milliseconds(90), 1);
  histogram_tester_.ExpectUniqueSample(kHttpResponseOrErrorCodeHistogram,
                                       net::HTTP_OK, 1);
  histogram_tester_.ExpectUniqueSample(kSuccessHistogram, true, 1);
  histogram_tester_.ExpectUniqueTimeSample(kSuccessLatencyHistogram,
                                           base::Milliseconds(130), 1);
}

class UserDataProcessingConsentFetcherTestHttpError
    : public UserDataProcessingConsentFetcherTest,
      public testing::WithParamInterface<net::HttpStatusCode> {};

TEST_P(UserDataProcessingConsentFetcherTestHttpError, RecordsHttpErrorCode) {
  const net::HttpStatusCode http_status = GetParam();
  base::test::TestFuture<std::optional<UserDataProcessingConsentStates>> future;
  fetcher_.Start(future.GetCallback());

  task_environment_.FastForwardBy(base::Milliseconds(50));
  identity_test_env_.WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
      "access_token", base::Time::Now() + base::Hours(1));

  task_environment_.FastForwardBy(base::Milliseconds(150));
  test_url_loader_factory_.AddResponse(kConsentEndpointUrl, "", http_status);

  std::optional<UserDataProcessingConsentStates> result = future.Get();
  EXPECT_FALSE(result.has_value());

  histogram_tester_.ExpectUniqueTimeSample(kAuthLatencyHistogram,
                                           base::Milliseconds(50), 1);
  histogram_tester_.ExpectUniqueTimeSample(kNetworkLatencyHistogram,
                                           base::Milliseconds(150), 1);
  histogram_tester_.ExpectUniqueSample(kHttpResponseOrErrorCodeHistogram,
                                       http_status, 1);
  histogram_tester_.ExpectUniqueSample(kSuccessHistogram, false, 1);
  histogram_tester_.ExpectTotalCount(kSuccessLatencyHistogram, 0);
  histogram_tester_.ExpectUniqueTimeSample(kErrorLatencyHistogram,
                                           base::Milliseconds(200), 1);
  histogram_tester_.ExpectUniqueSample(
      kErrorCodeHistogram,
      UserDataProcessingConsentFetcherErrorCode::kHttpError, 1);
}

INSTANTIATE_TEST_SUITE_P(All,
                         UserDataProcessingConsentFetcherTestHttpError,
                         testing::Values(net::HTTP_NO_CONTENT,
                                         net::HTTP_BAD_REQUEST,
                                         net::HTTP_UNAUTHORIZED,
                                         net::HTTP_FORBIDDEN,
                                         net::HTTP_NOT_FOUND,
                                         net::HTTP_TOO_MANY_REQUESTS,
                                         net::HTTP_INTERNAL_SERVER_ERROR,
                                         net::HTTP_SERVICE_UNAVAILABLE));

}  // namespace one_time_tokens
