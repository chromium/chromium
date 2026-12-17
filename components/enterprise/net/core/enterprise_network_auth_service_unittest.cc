// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/enterprise/net/core/enterprise_network_auth_service.h"

#include <memory>
#include <optional>
#include <string>

#include "base/functional/callback_helpers.h"
#include "base/scoped_observation.h"
#include "base/strings/string_util.h"
#include "base/test/bind.h"
#include "base/test/gtest_util.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/mock_callback.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "build/build_config.h"
#include "components/enterprise/browser/identifiers/profile_id_service.h"
#include "components/enterprise/net/core/auth_scope_metadata.h"
#include "components/enterprise/net/core/features.h"
#include "components/enterprise/net/core/scoped_extra_allowed_domains_for_testing.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/testing_pref_service.h"
#include "components/signin/public/base/signin_metrics.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/signin/public/identity_manager/primary_account_mutator.h"
#include "components/version_info/channel.h"
#include "google_apis/gaia/gaia_constants.h"
#include "google_apis/gaia/google_service_auth_error.h"
#include "net/base/scheme_host_port_matcher.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "services/network/public/cpp/weak_wrapper_shared_url_loader_factory.h"
#include "services/network/test/test_url_loader_factory.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace enterprise_net {

namespace {

constexpr char kTestOAuthToken[] = "test_access_token_123";
constexpr char kTestHistogramName[] = "Enterprise.NetworkAuth.TokenFetchError";
constexpr char kTestSuccessLatencyHistogram[] =
    "Enterprise.NetworkAuth.TokenFetchLatency.Success";
constexpr char kTestFailureLatencyHistogram[] =
    "Enterprise.NetworkAuth.TokenFetchLatency.Failure";
constexpr char kTestDestinationUrl[] = "https://example.com";

class EnterpriseNetworkAuthServiceTest : public testing::Test {
 public:
  EnterpriseNetworkAuthServiceTest() {
    pref_service_.registry()->RegisterStringPref("intl.accept_languages",
                                                 "en-US,en;q=0.9");
  }

  void SetUp() override {
    scoped_allowed_domains_ =
        std::make_unique<ScopedExtraAllowedDomainsForTesting>(
            std::vector<std::string>{"example.com"});
  }

 protected:
  std::unique_ptr<EnterpriseNetworkAuthService> CreateAuthService(
      EnterpriseNetworkAuthService::GetURLLoaderFactoryCallback
          url_loader_factory_callback = base::NullCallback()) {
    return std::make_unique<EnterpriseNetworkAuthService>(
        identity_test_env_.identity_manager(), &pref_service_,
        &profile_id_service_, version_info::Channel::UNKNOWN,
        std::move(url_loader_factory_callback));
  }

  void SetUpManagedPrimaryAccount(
      const std::string& email = "user@managed.com") {
    AccountInfo account_info = identity_test_env_.MakePrimaryAccountAvailable(
        email, signin::ConsentLevel::kSignin);
    identity_test_env_.SimulateSuccessfulFetchOfAccountInfo(
        account_info.GetAccountId(), account_info.GetEmail(),
        account_info.GetGaiaId(), "managed.com", "Full Name", "Given Name",
        "en-US", "picture_url");
  }

  // Synchronously fetches an access token for immediate precondition checks
  // (e.g. unsupported scope, inapplicable server) where no async network fetch
  // is started.
  AccessTokenResult FetchAccessTokenSyncFailure(
      EnterpriseNetworkAuthService& service,
      AuthScope scope,
      std::optional<GURL> destination_url = std::nullopt) {
    base::test::TestFuture<AccessTokenResult> future;
    service.FetchAccessToken(
        scope, destination_url.value_or(GURL(kTestDestinationUrl)),
        future.GetCallback());
    return future.Take();
  }

  // Initiates an async access token request and mocks a successful token
  // response.
  AccessTokenResult FetchAccessTokenAsyncSuccess(
      EnterpriseNetworkAuthService& service,
      AuthScope scope,
      const std::string& token,
      std::optional<GURL> destination_url = std::nullopt) {
    base::test::TestFuture<AccessTokenResult> future;
    service.FetchAccessToken(
        scope, destination_url.value_or(GURL(kTestDestinationUrl)),
        future.GetCallback());
    identity_test_env_.WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
        token, base::Time::Max());
    return future.Take();
  }

  // Initiates an async access token request and mocks a GAIA error response.
  AccessTokenResult FetchAccessTokenAsyncFailure(
      EnterpriseNetworkAuthService& service,
      AuthScope scope,
      const GoogleServiceAuthError& error,
      std::optional<GURL> destination_url = std::nullopt) {
    base::test::TestFuture<AccessTokenResult> future;
    service.FetchAccessToken(
        scope, destination_url.value_or(GURL(kTestDestinationUrl)),
        future.GetCallback());
    identity_test_env_.WaitForAccessTokenRequestIfNecessaryAndRespondWithError(
        error);
    return future.Take();
  }

  void StartPendingManagedStatusFetch(
      EnterpriseNetworkAuthService& service,
      base::test::TestFuture<AccessTokenResult>& future) {
    service.FetchAccessToken(AuthScope::kCloudSecureGateway,
                             GURL(kTestDestinationUrl), future.GetCallback());
    EXPECT_EQ(1u, service.GetPendingTokenFetchCountForTesting());
  }

  void ExpectPendingFetchFailure(
      EnterpriseNetworkAuthService& service,
      base::test::TestFuture<AccessTokenResult>& future,
      base::HistogramTester& histogram_tester,
      TokenFetchError expected_error,
      std::optional<base::TimeDelta> expected_latency = std::nullopt) {
    ASSERT_TRUE(future.IsReady());
    AccessTokenResult result = future.Take();
    EXPECT_EQ(0u, service.GetPendingTokenFetchCountForTesting());
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(expected_error, result.error());
    histogram_tester.ExpectUniqueSample(kTestHistogramName, expected_error, 1);
    if (expected_latency.has_value()) {
      histogram_tester.ExpectUniqueTimeSample(kTestFailureLatencyHistogram,
                                              *expected_latency, 1);
      histogram_tester.ExpectTotalCount(kTestSuccessLatencyHistogram, 0);
    }
  }

  void SetPersistentAuthError(
      const CoreAccountId& account_id,
      GoogleServiceAuthError::InvalidGaiaCredentialsReason reason =
          GoogleServiceAuthError::InvalidGaiaCredentialsReason::
              CREDENTIALS_REJECTED_BY_SERVER) {
    identity_test_env_.UpdatePersistentErrorOfRefreshTokenForAccount(
        account_id,
        GoogleServiceAuthError::FromInvalidGaiaCredentialsReason(reason));
  }

  void ClearPersistentAuthError(const CoreAccountId& account_id) {
    identity_test_env_.UpdatePersistentErrorOfRefreshTokenForAccount(
        account_id, GoogleServiceAuthError::AuthErrorNone());
  }

  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  signin::IdentityTestEnvironment identity_test_env_;
  TestingPrefServiceSimple pref_service_;
  enterprise::ProfileIdService profile_id_service_{"test_profile_id"};
  std::unique_ptr<ScopedExtraAllowedDomainsForTesting> scoped_allowed_domains_;
};

TEST_F(EnterpriseNetworkAuthServiceTest, SuccessfulAccessTokenFetch) {
  base::HistogramTester histogram_tester;
  SetUpManagedPrimaryAccount();

  EnterpriseNetworkAuthService auth_service(
      identity_test_env_.identity_manager(), &pref_service_,
      &profile_id_service_, version_info::Channel::UNKNOWN);

  AccessTokenResult fetched_result = FetchAccessTokenAsyncSuccess(
      auth_service, AuthScope::kCloudSecureGateway, kTestOAuthToken);

  ASSERT_TRUE(fetched_result.has_value());
  EXPECT_EQ(kTestOAuthToken, *fetched_result);
  histogram_tester.ExpectBucketCount(kTestHistogramName, kNoErrorForMetrics, 1);
  histogram_tester.ExpectTotalCount(kTestSuccessLatencyHistogram, 1);
  histogram_tester.ExpectTotalCount(kTestFailureLatencyHistogram, 0);
}

TEST_F(EnterpriseNetworkAuthServiceTest, ConcurrentAccessTokenFetches) {
  SetUpManagedPrimaryAccount();

  EnterpriseNetworkAuthService auth_service(
      identity_test_env_.identity_manager(), &pref_service_,
      &profile_id_service_, version_info::Channel::UNKNOWN);

  base::MockCallback<EnterpriseNetworkAuthService::AccessTokenCallback>
      callback1;
  base::MockCallback<EnterpriseNetworkAuthService::AccessTokenCallback>
      callback2;

  EXPECT_CALL(callback1, Run(AccessTokenResult(kTestOAuthToken)));
  EXPECT_CALL(callback2, Run(AccessTokenResult(kTestOAuthToken)));

  GURL destination_url(kTestDestinationUrl);
  auth_service.FetchAccessToken(AuthScope::kCloudSecureGateway, destination_url,
                                callback1.Get());
  auth_service.FetchAccessToken(AuthScope::kCloudSecureGateway, destination_url,
                                callback2.Get());

  identity_test_env_.WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
      kTestOAuthToken, base::Time::Max());
}

TEST_F(EnterpriseNetworkAuthServiceTest,
       MultipleRequestsWithMixedSuccessAndFailure) {
  SetUpManagedPrimaryAccount();

  EnterpriseNetworkAuthService auth_service(
      identity_test_env_.identity_manager(), &pref_service_,
      &profile_id_service_, version_info::Channel::UNKNOWN);

  EXPECT_EQ(0u, auth_service.GetPendingTokenFetchCountForTesting());

  // 1st request: Success
  AccessTokenResult result1 = FetchAccessTokenAsyncSuccess(
      auth_service, AuthScope::kCloudSecureGateway, "token_1");
  ASSERT_TRUE(result1.has_value());
  EXPECT_EQ("token_1", *result1);
  EXPECT_EQ(0u, auth_service.GetPendingTokenFetchCountForTesting());

  // 2nd request: Failure (Transient network error)
  AccessTokenResult result2 = FetchAccessTokenAsyncFailure(
      auth_service, AuthScope::kCloudSecureGateway,
      GoogleServiceAuthError::FromConnectionError(net::ERR_FAILED));
  ASSERT_FALSE(result2.has_value());
  EXPECT_EQ(TokenFetchError::kTransientError, result2.error());
  EXPECT_EQ(0u, auth_service.GetPendingTokenFetchCountForTesting());

  // 3rd request: Success
  AccessTokenResult result3 = FetchAccessTokenAsyncSuccess(
      auth_service, AuthScope::kCloudSecureGateway, "token_3");
  ASSERT_TRUE(result3.has_value());
  EXPECT_EQ("token_3", *result3);
  EXPECT_EQ(0u, auth_service.GetPendingTokenFetchCountForTesting());

  // In the end the service should be clean.
  EXPECT_EQ(0u, auth_service.GetPendingTokenFetchCountForTesting());
}

TEST_F(EnterpriseNetworkAuthServiceTest, CancelPendingFetchesOnShutdown) {
  SetUpManagedPrimaryAccount();

  auto verify_cancels_on = [&](auto trigger) {
    base::HistogramTester histogram_tester;
    std::unique_ptr<EnterpriseNetworkAuthService> auth_service =
        CreateAuthService();

    base::test::TestFuture<AccessTokenResult> future;
    auth_service->FetchAccessToken(AuthScope::kCloudSecureGateway,
                                   GURL(kTestDestinationUrl),
                                   future.GetCallback());
    EXPECT_EQ(1u, auth_service->GetPendingTokenFetchCountForTesting());

    task_environment_.AdvanceClock(base::Milliseconds(45));
    trigger(*auth_service);

    AccessTokenResult result = future.Take();
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(TokenFetchError::kCanceled, result.error());
    EXPECT_EQ(0u, auth_service->GetPendingTokenFetchCountForTesting());
    histogram_tester.ExpectBucketCount(kTestHistogramName,
                                       TokenFetchError::kCanceled, 1);
    histogram_tester.ExpectUniqueTimeSample(kTestFailureLatencyHistogram,
                                            base::Milliseconds(45), 1);
    histogram_tester.ExpectTotalCount(kTestSuccessLatencyHistogram, 0);
  };

  verify_cancels_on(
      [](EnterpriseNetworkAuthService& service) { service.Shutdown(); });
  verify_cancels_on([&](EnterpriseNetworkAuthService& service) {
    service.OnIdentityManagerShutdown(identity_test_env_.identity_manager());
  });
}

TEST_F(EnterpriseNetworkAuthServiceTest, MapsGoogleServiceAuthErrors) {
  SetUpManagedPrimaryAccount();

  EnterpriseNetworkAuthService auth_service(
      identity_test_env_.identity_manager(), &pref_service_,
      &profile_id_service_, version_info::Channel::UNKNOWN);

  const struct {
    GoogleServiceAuthError auth_error;
    TokenFetchError expected_error;
  } kTestCases[] = {
      {GoogleServiceAuthError::FromConnectionError(net::ERR_FAILED),
       TokenFetchError::kTransientError},
      {GoogleServiceAuthError::FromServiceUnavailable(""),
       TokenFetchError::kTransientError},
      {GoogleServiceAuthError::FromInvalidGaiaCredentialsReason(
           GoogleServiceAuthError::InvalidGaiaCredentialsReason::UNKNOWN),
       TokenFetchError::kInvalidCredentials},
      // With a signed-in primary account and loaded refresh tokens,
      // `ACCOUNT_NOT_FOUND` maps to `kInvalidCredentials` (not
      // `kNoPrimaryAccount`) so cached routes are not evicted.
      {GoogleServiceAuthError::CreateAccountNotFound(),
       TokenFetchError::kInvalidCredentials},
  };

  for (const auto& test_case : kTestCases) {
    base::HistogramTester histogram_tester;
    AccessTokenResult result = FetchAccessTokenAsyncFailure(
        auth_service, AuthScope::kCloudSecureGateway, test_case.auth_error);
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(test_case.expected_error, result.error());
    histogram_tester.ExpectBucketCount(kTestHistogramName,
                                       test_case.expected_error, 1);
    histogram_tester.ExpectTotalCount(kTestFailureLatencyHistogram, 1);
    histogram_tester.ExpectTotalCount(kTestSuccessLatencyHistogram, 0);
  }
}

TEST_F(EnterpriseNetworkAuthServiceTest,
       UnsupportedScopeReturnsUnsupportedScopeError) {
  base::HistogramTester histogram_tester;
  SetUpManagedPrimaryAccount();

  EnterpriseNetworkAuthService auth_service(
      identity_test_env_.identity_manager(), &pref_service_,
      &profile_id_service_, version_info::Channel::UNKNOWN);

  AccessTokenResult result =
      FetchAccessTokenSyncFailure(auth_service, AuthScope::kNone);

  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(TokenFetchError::kUnsupportedScope, result.error());
  histogram_tester.ExpectBucketCount(kTestHistogramName,
                                     TokenFetchError::kUnsupportedScope, 1);
  histogram_tester.ExpectTotalCount(kTestFailureLatencyHistogram, 1);
  histogram_tester.ExpectTotalCount(kTestSuccessLatencyHistogram, 0);
}

TEST_F(EnterpriseNetworkAuthServiceTest,
       NoPrimaryAccountReturnsNoPrimaryAccountError) {
  base::HistogramTester histogram_tester;
  EnterpriseNetworkAuthService auth_service(
      identity_test_env_.identity_manager(), &pref_service_,
      &profile_id_service_, version_info::Channel::UNKNOWN);

  AccessTokenResult result =
      FetchAccessTokenSyncFailure(auth_service, AuthScope::kCloudSecureGateway);

  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(TokenFetchError::kNoPrimaryAccount, result.error());
  histogram_tester.ExpectBucketCount(kTestHistogramName,
                                     TokenFetchError::kNoPrimaryAccount, 1);
  histogram_tester.ExpectTotalCount(kTestFailureLatencyHistogram, 1);
  histogram_tester.ExpectTotalCount(kTestSuccessLatencyHistogram, 0);
}

TEST_F(EnterpriseNetworkAuthServiceTest,
       UnmanagedUserReturnsUnmanagedUserError) {
  base::HistogramTester histogram_tester;
  AccountInfo account_info = identity_test_env_.MakePrimaryAccountAvailable(
      "user@gmail.com", signin::ConsentLevel::kSignin);

  EnterpriseNetworkAuthService auth_service(
      identity_test_env_.identity_manager(), &pref_service_,
      &profile_id_service_, version_info::Channel::UNKNOWN);

  AccessTokenResult result =
      FetchAccessTokenSyncFailure(auth_service, AuthScope::kCloudSecureGateway);

  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(TokenFetchError::kUnmanagedUser, result.error());
  histogram_tester.ExpectBucketCount(kTestHistogramName,
                                     TokenFetchError::kUnmanagedUser, 1);
  histogram_tester.ExpectTotalCount(kTestFailureLatencyHistogram, 1);
  histogram_tester.ExpectTotalCount(kTestSuccessLatencyHistogram, 0);
}

TEST_F(EnterpriseNetworkAuthServiceTest,
       PersistentErrorStateReturnsInvalidCredentials) {
  base::HistogramTester histogram_tester;
  SetUpManagedPrimaryAccount();
  CoreAccountInfo primary_account =
      identity_test_env_.identity_manager()->GetPrimaryAccountInfo(
          signin::ConsentLevel::kSignin);
  identity_test_env_.UpdatePersistentErrorOfRefreshTokenForAccount(
      primary_account.account_id,
      GoogleServiceAuthError::FromInvalidGaiaCredentialsReason(
          GoogleServiceAuthError::InvalidGaiaCredentialsReason::UNKNOWN));

  EnterpriseNetworkAuthService auth_service(
      identity_test_env_.identity_manager(), &pref_service_,
      &profile_id_service_, version_info::Channel::UNKNOWN);

  AccessTokenResult result =
      FetchAccessTokenSyncFailure(auth_service, AuthScope::kCloudSecureGateway);

  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(TokenFetchError::kInvalidCredentials, result.error());
  histogram_tester.ExpectBucketCount(kTestHistogramName,
                                     TokenFetchError::kInvalidCredentials, 1);
  histogram_tester.ExpectTotalCount(kTestFailureLatencyHistogram, 1);
  histogram_tester.ExpectTotalCount(kTestSuccessLatencyHistogram, 0);
}

TEST_F(EnterpriseNetworkAuthServiceTest,
       PendingAccountManagedStatusFinderResolvesAsync) {
  base::HistogramTester histogram_tester;
  AccountInfo account_info = identity_test_env_.MakePrimaryAccountAvailable(
      "user@custom-domain.com", signin::ConsentLevel::kSignin);

  EnterpriseNetworkAuthService auth_service(
      identity_test_env_.identity_manager(), &pref_service_,
      &profile_id_service_, version_info::Channel::UNKNOWN);

  base::MockCallback<EnterpriseNetworkAuthService::AccessTokenCallback>
      mock_callback;
  EXPECT_CALL(mock_callback, Run(AccessTokenResult(kTestOAuthToken)));

  auth_service.FetchAccessToken(AuthScope::kCloudSecureGateway,
                                GURL(kTestDestinationUrl), mock_callback.Get());

  EXPECT_EQ(1u, auth_service.GetPendingTokenFetchCountForTesting());

  task_environment_.AdvanceClock(base::Milliseconds(35));
  // Simulate extended account info update confirming managed status.
  identity_test_env_.SimulateSuccessfulFetchOfAccountInfo(
      account_info.GetAccountId(), account_info.GetEmail(),
      account_info.GetGaiaId(), "custom-domain.com", "Full Name", "Given Name",
      "en-US", "picture_url");

  task_environment_.AdvanceClock(base::Milliseconds(65));
  identity_test_env_.WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
      kTestOAuthToken, base::Time::Max());

  histogram_tester.ExpectBucketCount(kTestHistogramName, kNoErrorForMetrics, 1);
  histogram_tester.ExpectUniqueTimeSample(kTestSuccessLatencyHistogram,
                                          base::Milliseconds(100), 1);
  histogram_tester.ExpectTotalCount(kTestFailureLatencyHistogram, 0);
}

TEST_F(EnterpriseNetworkAuthServiceTest,
       PendingAccountManagedStatusFinderTimesOutAndRespectsCustomParam) {
  EXPECT_STREQ("account_managed_status_timeout",
               kAccountManagedStatusTimeout.name);

  identity_test_env_.MakePrimaryAccountAvailable("user@custom-domain.com",
                                                 signin::ConsentLevel::kSignin);
  std::unique_ptr<EnterpriseNetworkAuthService> auth_service =
      CreateAuthService();

  // Case 1: Default timeout boundary and latency histogram.
  {
    base::HistogramTester histogram_tester;
    base::test::TestFuture<AccessTokenResult> future;
    StartPendingManagedStatusFetch(*auth_service, future);

    const base::TimeDelta timeout = GetAccountManagedStatusTimeout();
    task_environment_.FastForwardBy(timeout - base::Milliseconds(1));
    EXPECT_FALSE(future.IsReady());
    EXPECT_EQ(1u, auth_service->GetPendingTokenFetchCountForTesting());

    task_environment_.FastForwardBy(base::Milliseconds(1));
    ExpectPendingFetchFailure(*auth_service, future, histogram_tester,
                              TokenFetchError::kTransientError, timeout);
  }

  // Case 2: Custom `account_managed_status_timeout` feature param override.
  {
    base::test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitAndEnableFeatureWithParameters(
        kEnableDynamicRouteFetching,
        {{kAccountManagedStatusTimeout.name, "3s"}});

    base::HistogramTester histogram_tester;
    base::test::TestFuture<AccessTokenResult> future;
    StartPendingManagedStatusFetch(*auth_service, future);

    task_environment_.FastForwardBy(base::Seconds(2));
    EXPECT_FALSE(future.IsReady());

    task_environment_.FastForwardBy(base::Seconds(1));
    ExpectPendingFetchFailure(*auth_service, future, histogram_tester,
                              TokenFetchError::kTransientError,
                              base::Seconds(3));
  }
}

TEST_F(EnterpriseNetworkAuthServiceTest,
       PendingAccountManagedStatusFinderTimesOutBeforeTokensLoaded) {
  AccountInfo account_info = identity_test_env_.MakePrimaryAccountAvailable(
      "user@custom-domain.com", signin::ConsentLevel::kSignin);
  identity_test_env_.ResetToAccountsNotYetLoadedFromDiskState();
  std::unique_ptr<EnterpriseNetworkAuthService> auth_service =
      CreateAuthService();

  // Case 1: Without a persistent auth error, timing out before refresh tokens
  // finish loading yields `kTransientError`.
  {
    base::HistogramTester histogram_tester;
    base::test::TestFuture<AccessTokenResult> future;
    StartPendingManagedStatusFetch(*auth_service, future);

    task_environment_.FastForwardBy(GetAccountManagedStatusTimeout());
    ExpectPendingFetchFailure(*auth_service, future, histogram_tester,
                              TokenFetchError::kTransientError);
  }

  // Case 2: Updating a persistent auth error while refresh tokens are not yet
  // loaded leaves `AccountManagedStatusFinder` pending until its timeout fires,
  // which maps to `kInvalidCredentials`.
  {
    base::HistogramTester histogram_tester;
    base::test::TestFuture<AccessTokenResult> future;
    StartPendingManagedStatusFetch(*auth_service, future);

    identity_test_env_.UpdatePersistentErrorOfRefreshTokenForAccount(
        account_info.GetAccountId(),
        GoogleServiceAuthError::FromInvalidGaiaCredentialsReason(
            GoogleServiceAuthError::InvalidGaiaCredentialsReason::
                CREDENTIALS_REJECTED_BY_SERVER));
    EXPECT_FALSE(future.IsReady());

    task_environment_.FastForwardBy(GetAccountManagedStatusTimeout());
    ExpectPendingFetchFailure(*auth_service, future, histogram_tester,
                              TokenFetchError::kInvalidCredentials);
  }
}

TEST_F(
    EnterpriseNetworkAuthServiceTest,
    PendingAccountManagedStatusFinderPersistentAuthErrorReturnsInvalidCredentials) {
  base::HistogramTester histogram_tester;
  AccountInfo account_info = identity_test_env_.MakePrimaryAccountAvailable(
      "user@custom-domain.com", signin::ConsentLevel::kSignin);
  std::unique_ptr<EnterpriseNetworkAuthService> auth_service =
      CreateAuthService();

  base::test::TestFuture<AccessTokenResult> future;
  StartPendingManagedStatusFetch(*auth_service, future);

  identity_test_env_.UpdatePersistentErrorOfRefreshTokenForAccount(
      account_info.GetAccountId(),
      GoogleServiceAuthError::FromInvalidGaiaCredentialsReason(
          GoogleServiceAuthError::InvalidGaiaCredentialsReason::
              CREDENTIALS_REJECTED_BY_SERVER));

  ExpectPendingFetchFailure(*auth_service, future, histogram_tester,
                            TokenFetchError::kInvalidCredentials);
}

TEST_F(EnterpriseNetworkAuthServiceTest,
       PendingAccountManagedStatusFinderRefreshTokenRemovedReturnsAuthError) {
  base::HistogramTester histogram_tester;
  AccountInfo account_info = identity_test_env_.MakePrimaryAccountAvailable(
      "user@custom-domain.com", signin::ConsentLevel::kSignin);
  std::unique_ptr<EnterpriseNetworkAuthService> auth_service =
      CreateAuthService();

  base::test::TestFuture<AccessTokenResult> future;
  StartPendingManagedStatusFetch(*auth_service, future);

  identity_test_env_.RemoveRefreshTokenForAccount(account_info.GetAccountId());

  ExpectPendingFetchFailure(*auth_service, future, histogram_tester,
                            TokenFetchError::kAuthError);
}

TEST_F(EnterpriseNetworkAuthServiceTest,
       PendingAccessTokenFetchTimesOutAndRespectsCustomParam) {
  EXPECT_STREQ("access_token_fetch_timeout", kAccessTokenFetchTimeout.name);
  SetUpManagedPrimaryAccount();
  std::unique_ptr<EnterpriseNetworkAuthService> auth_service =
      CreateAuthService();

  // Case 1: Default timeout boundary cancels the underlying token request and
  // records the failure latency histogram.
  {
    base::HistogramTester histogram_tester;
    base::test::TestFuture<AccessTokenResult> future;
    auth_service->FetchAccessToken(AuthScope::kCloudSecureGateway,
                                   GURL(kTestDestinationUrl),
                                   future.GetCallback());
    ASSERT_TRUE(identity_test_env_.IsAccessTokenRequestPending());
    EXPECT_EQ(1u, auth_service->GetPendingTokenFetchCountForTesting());

    const base::TimeDelta timeout = GetAccessTokenFetchTimeout();
    task_environment_.FastForwardBy(timeout - base::Milliseconds(1));
    EXPECT_FALSE(future.IsReady());
    EXPECT_TRUE(identity_test_env_.IsAccessTokenRequestPending());

    task_environment_.FastForwardBy(base::Milliseconds(1));
    ExpectPendingFetchFailure(*auth_service, future, histogram_tester,
                              TokenFetchError::kTimeout, timeout);
    EXPECT_EQ("timeout", TokenFetchErrorToString(TokenFetchError::kTimeout));
    EXPECT_FALSE(identity_test_env_.IsAccessTokenRequestPending());
  }

  // Case 2: Custom `access_token_fetch_timeout` feature param override.
  {
    base::test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitAndEnableFeatureWithParameters(
        kEnableDynamicRouteFetching, {{kAccessTokenFetchTimeout.name, "4s"}});

    base::HistogramTester histogram_tester;
    base::test::TestFuture<AccessTokenResult> future;
    auth_service->FetchAccessToken(AuthScope::kCloudSecureGateway,
                                   GURL(kTestDestinationUrl),
                                   future.GetCallback());
    ASSERT_TRUE(identity_test_env_.IsAccessTokenRequestPending());

    task_environment_.FastForwardBy(base::Seconds(3));
    EXPECT_FALSE(future.IsReady());

    task_environment_.FastForwardBy(base::Seconds(1));
    ExpectPendingFetchFailure(*auth_service, future, histogram_tester,
                              TokenFetchError::kTimeout, base::Seconds(4));
    EXPECT_FALSE(identity_test_env_.IsAccessTokenRequestPending());
  }

  // Case 3: Non-positive param value falls back to the positive default.
  {
    base::test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitAndEnableFeatureWithParameters(
        kEnableDynamicRouteFetching, {{kAccessTokenFetchTimeout.name, "0s"}});
    EXPECT_EQ(base::Seconds(15), GetAccessTokenFetchTimeout());
  }
}

TEST_F(EnterpriseNetworkAuthServiceTest,
       ClearPendingTokenFetchesHandlesReentrantCallbackAndDestruction) {
  SetUpManagedPrimaryAccount();
  std::unique_ptr<EnterpriseNetworkAuthService> auth_service =
      CreateAuthService();

  int callback_count = 0;
  std::optional<AccessTokenResult> first_result;
  std::optional<AccessTokenResult> second_result;
  std::optional<AccessTokenResult> third_result;
  std::optional<AccessTokenResult> reentrant_result;
  auto make_callback = [&](std::optional<AccessTokenResult>& target) {
    return base::BindLambdaForTesting([&](AccessTokenResult result) {
      target = std::move(result);
      int order = ++callback_count;
      if (order == 1) {
        // Re-entrantly start another fetch while cancellation is unwinding.
        auth_service->FetchAccessToken(
            AuthScope::kCloudSecureGateway, GURL(kTestDestinationUrl),
            base::BindLambdaForTesting(
                [&](AccessTokenResult r) { reentrant_result = std::move(r); }));
      } else if (order == 2) {
        // Destroy the service mid-unwind to ensure no subsequent `this`
        // dereference before the remaining callback runs.
        auth_service.reset();
      }
    });
  };
  auth_service->FetchAccessToken(AuthScope::kCloudSecureGateway,
                                 GURL(kTestDestinationUrl),
                                 make_callback(first_result));
  auth_service->FetchAccessToken(AuthScope::kCloudSecureGateway,
                                 GURL(kTestDestinationUrl),
                                 make_callback(second_result));
  auth_service->FetchAccessToken(AuthScope::kCloudSecureGateway,
                                 GURL(kTestDestinationUrl),
                                 make_callback(third_result));

  // Trigger `ClearPendingTokenFetches()` directly while all three fetches
  // remain active in `access_token_fetchers_`.
  auth_service->Shutdown();

  EXPECT_EQ(3, callback_count);
  ASSERT_TRUE(first_result.has_value());
  EXPECT_EQ(base::unexpected(TokenFetchError::kCanceled), *first_result);
  ASSERT_TRUE(second_result.has_value());
  EXPECT_EQ(base::unexpected(TokenFetchError::kCanceled), *second_result);
  ASSERT_TRUE(third_result.has_value());
  EXPECT_EQ(base::unexpected(TokenFetchError::kCanceled), *third_result);
  // The re-entrant fetch was safely inserted into the already-cleared map
  // without invalidating iteration, then dropped when `auth_service` was
  // destroyed on callback 2.
  EXPECT_FALSE(reentrant_result.has_value());
  EXPECT_EQ(nullptr, auth_service);
}

TEST_F(EnterpriseNetworkAuthServiceTest,
       AccessTokenFetchCompletingBeforeTimeoutCancelsTimer) {
  base::HistogramTester histogram_tester;
  SetUpManagedPrimaryAccount();
  std::unique_ptr<EnterpriseNetworkAuthService> auth_service =
      CreateAuthService();

  base::test::TestFuture<AccessTokenResult> future;
  auth_service->FetchAccessToken(AuthScope::kCloudSecureGateway,
                                 GURL(kTestDestinationUrl),
                                 future.GetCallback());
  ASSERT_TRUE(identity_test_env_.IsAccessTokenRequestPending());

  const base::TimeDelta timeout = GetAccessTokenFetchTimeout();
  task_environment_.FastForwardBy(timeout / 2);
  identity_test_env_.WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
      kTestOAuthToken, base::Time::Max());

  AccessTokenResult result = future.Take();
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(kTestOAuthToken, *result);

  // Advancing past the original deadline must not trigger a late timeout.
  task_environment_.FastForwardBy(timeout);
  EXPECT_EQ(0u, auth_service->GetPendingTokenFetchCountForTesting());
  histogram_tester.ExpectUniqueSample(kTestHistogramName, kNoErrorForMetrics,
                                      1);
  histogram_tester.ExpectTotalCount(kTestSuccessLatencyHistogram, 1);
  histogram_tester.ExpectTotalCount(kTestFailureLatencyHistogram, 0);
}

TEST_F(
    EnterpriseNetworkAuthServiceTest,
    PendingAccessTokenFetchTimesOutWithPersistentAuthErrorReturnsInvalidCredentials) {
  base::HistogramTester histogram_tester;
  SetUpManagedPrimaryAccount();
  const CoreAccountId account_id =
      identity_test_env_.identity_manager()->GetPrimaryAccountId(
          signin::ConsentLevel::kSignin);
  std::unique_ptr<EnterpriseNetworkAuthService> auth_service =
      CreateAuthService();

  base::test::TestFuture<AccessTokenResult> future;
  auth_service->FetchAccessToken(AuthScope::kCloudSecureGateway,
                                 GURL(kTestDestinationUrl),
                                 future.GetCallback());
  ASSERT_TRUE(identity_test_env_.IsAccessTokenRequestPending());

  identity_test_env_.UpdatePersistentErrorOfRefreshTokenForAccount(
      account_id, GoogleServiceAuthError::FromInvalidGaiaCredentialsReason(
                      GoogleServiceAuthError::InvalidGaiaCredentialsReason::
                          CREDENTIALS_REJECTED_BY_SERVER));
  EXPECT_FALSE(future.IsReady());

  task_environment_.FastForwardBy(GetAccessTokenFetchTimeout());
  ExpectPendingFetchFailure(*auth_service, future, histogram_tester,
                            TokenFetchError::kInvalidCredentials);
  EXPECT_FALSE(identity_test_env_.IsAccessTokenRequestPending());
}

TEST_F(EnterpriseNetworkAuthServiceTest,
       PendingAccessTokenFetchClearedOnShutdownDoesNotFireTimeout) {
  base::HistogramTester histogram_tester;
  SetUpManagedPrimaryAccount();
  std::unique_ptr<EnterpriseNetworkAuthService> auth_service =
      CreateAuthService();

  base::test::TestFuture<AccessTokenResult> future;
  auth_service->FetchAccessToken(AuthScope::kCloudSecureGateway,
                                 GURL(kTestDestinationUrl),
                                 future.GetCallback());
  ASSERT_TRUE(identity_test_env_.IsAccessTokenRequestPending());

  auth_service->Shutdown();
  ExpectPendingFetchFailure(*auth_service, future, histogram_tester,
                            TokenFetchError::kCanceled);
  EXPECT_FALSE(identity_test_env_.IsAccessTokenRequestPending());

  task_environment_.FastForwardBy(GetAccessTokenFetchTimeout());
  histogram_tester.ExpectUniqueSample(kTestHistogramName,
                                      TokenFetchError::kCanceled, 1);
}

TEST_F(EnterpriseNetworkAuthServiceTest,
       GetExtraHeadersExpandsProfileIdAndPrefs) {
  TestingPrefServiceSimple pref_service;
  pref_service.registry()->RegisterStringPref("intl.accept_languages",
                                              "en-US,ja");

  enterprise::ProfileIdService profile_id_service("test-profile-guid-999");

  EnterpriseNetworkAuthService auth_service(
      identity_test_env_.identity_manager(), &pref_service, &profile_id_service,
      version_info::Channel::UNKNOWN);

  std::vector<ProxyExtraHeader> extra_headers = {
      ProxyExtraHeader("X-Constant-Header", "constant_value",
                       ProxyExtraHeader::HeaderType::kConstant),
      ProxyExtraHeader("X-Constant-Literal-Placeholder", "${profile_id}",
                       ProxyExtraHeader::HeaderType::kConstant),
      ProxyExtraHeader("X-Variable-Profile-Id", "pid-${profile_id}",
                       ProxyExtraHeader::HeaderType::kVariable),
      ProxyExtraHeader("X-Variable-Lang", "${accept_language}",
                       ProxyExtraHeader::HeaderType::kVariable),
      ProxyExtraHeader("X-Variable-Isolated", "${is_isolated_mode}",
                       ProxyExtraHeader::HeaderType::kVariable),
      ProxyExtraHeader("X-Variable-Unsupported", "${unsupported_var}",
                       ProxyExtraHeader::HeaderType::kVariable),
  };

  net::HttpRequestHeaders resolved =
      auth_service.ResolveExtraHeaders(extra_headers);

  std::optional<std::string> val1 = resolved.GetHeader("X-Constant-Header");
  ASSERT_TRUE(val1.has_value());
  EXPECT_EQ("constant_value", *val1);

  std::optional<std::string> val2 =
      resolved.GetHeader("X-Constant-Literal-Placeholder");
  ASSERT_TRUE(val2.has_value());
  EXPECT_EQ("${profile_id}", *val2);

  std::optional<std::string> val3 = resolved.GetHeader("X-Variable-Profile-Id");
  ASSERT_TRUE(val3.has_value());
  EXPECT_EQ("pid-test-profile-guid-999", *val3);

  std::optional<std::string> val4 = resolved.GetHeader("X-Variable-Lang");
  ASSERT_TRUE(val4.has_value());
  EXPECT_EQ("en-US,ja", *val4);

  std::optional<std::string> val5 = resolved.GetHeader("X-Variable-Isolated");
  ASSERT_TRUE(val5.has_value());
  EXPECT_EQ("false", *val5);

  EXPECT_FALSE(resolved.HasHeader("X-Variable-Unsupported"));

  EnterpriseNetworkAuthService isolated_auth_service(
      identity_test_env_.identity_manager(), &pref_service, &profile_id_service,
      version_info::Channel::UNKNOWN, base::NullCallback(),
      /*is_isolated_mode=*/true);
  net::HttpRequestHeaders isolated_resolved =
      isolated_auth_service.ResolveExtraHeaders(extra_headers);
  std::optional<std::string> isolated_val =
      isolated_resolved.GetHeader("X-Variable-Isolated");
  ASSERT_TRUE(isolated_val.has_value());
  EXPECT_EQ("true", *isolated_val);
}

using AccountStateChangeReason =
    EnterpriseNetworkAuthService::AccountStateChangeReason;

class MockNetworkAuthObserver : public EnterpriseNetworkAuthService::Observer {
 public:
  explicit MockNetworkAuthObserver(
      EnterpriseNetworkAuthService* service = nullptr) {
    if (service) {
      observation_.Observe(service);
    }
  }
  ~MockNetworkAuthObserver() override = default;

  void StopObserving() { observation_.Reset(); }

  MOCK_METHOD(void,
              OnAccountStateChanged,
              (AccountStateChangeReason reason),
              (override));

 private:
  base::ScopedObservation<EnterpriseNetworkAuthService,
                          EnterpriseNetworkAuthService::Observer>
      observation_{this};
};

TEST_F(EnterpriseNetworkAuthServiceTest, ObserverNotifiedOnAccountChanges) {
  std::unique_ptr<EnterpriseNetworkAuthService> auth_service =
      CreateAuthService();
  testing::StrictMock<MockNetworkAuthObserver> observer(auth_service.get());

  // Primary account set notifies with `kPrimaryAccountChanged`, and the
  // accompanying refresh token update notifies with
  // `kCredentialsOrMetadataUpdated`.
  EXPECT_CALL(observer, OnAccountStateChanged(
                            AccountStateChangeReason::kPrimaryAccountChanged));
  EXPECT_CALL(observer,
              OnAccountStateChanged(
                  AccountStateChangeReason::kCredentialsOrMetadataUpdated))
      .Times(testing::AnyNumber());
  AccountInfo account_info = identity_test_env_.MakePrimaryAccountAvailable(
      "user@managed.com", signin::ConsentLevel::kSignin);
  testing::Mock::VerifyAndClearExpectations(&observer);

  // Entering a persistent auth error on the primary account notifies with
  // `kCredentialsInvalidated`.
  EXPECT_CALL(observer, OnAccountStateChanged(
                            AccountStateChangeReason::kCredentialsInvalidated));
  SetPersistentAuthError(account_info.GetAccountId());
  testing::Mock::VerifyAndClearExpectations(&observer);

  // Error state resolved for primary account notifies with
  // `kCredentialsOrMetadataUpdated`.
  EXPECT_CALL(observer,
              OnAccountStateChanged(
                  AccountStateChangeReason::kCredentialsOrMetadataUpdated));
  ClearPersistentAuthError(account_info.GetAccountId());
  testing::Mock::VerifyAndClearExpectations(&observer);

  // Routine refresh token update notifies only with
  // `kCredentialsOrMetadataUpdated` (enforced by `StrictMock`).
  EXPECT_CALL(observer,
              OnAccountStateChanged(
                  AccountStateChangeReason::kCredentialsOrMetadataUpdated))
      .Times(testing::AtLeast(1));
  identity_test_env_.SetRefreshTokenForAccount(account_info.GetAccountId());
  testing::Mock::VerifyAndClearExpectations(&observer);

  // Setting an invalid refresh token (e.g. Desktop DICE sign-in pause) emits
  // only `kCredentialsInvalidated` without a spurious
  // `kCredentialsOrMetadataUpdated`.
  EXPECT_CALL(observer, OnAccountStateChanged(
                            AccountStateChangeReason::kCredentialsInvalidated));
  identity_test_env_.SetInvalidRefreshTokenForPrimaryAccount();
  testing::Mock::VerifyAndClearExpectations(&observer);

  // Secondary account actions must NOT notify (enforced by `StrictMock`).
  identity_test_env_.MakeAccountAvailable("other@managed.com");

#if !BUILDFLAG(IS_CHROMEOS)
  // Clearing the primary account notifies with `kPrimaryAccountChanged`.
  EXPECT_CALL(observer, OnAccountStateChanged(
                            AccountStateChangeReason::kPrimaryAccountChanged));
  identity_test_env_.ClearPrimaryAccount();
  testing::Mock::VerifyAndClearExpectations(&observer);
#endif  // !BUILDFLAG(IS_CHROMEOS)

  // After removing observer, events that normally notify observers must NOT
  // notify (enforced by `StrictMock`).
  observer.StopObserving();
  auth_service->OnRefreshTokensLoaded();
}

#if !BUILDFLAG(IS_CHROMEOS)
TEST_F(EnterpriseNetworkAuthServiceTest,
       PrimaryAccountChangeNotifiesObserversBeforeCancelingFetches) {
  identity_test_env_.MakePrimaryAccountAvailable("user1@custom-domain.com",
                                                 signin::ConsentLevel::kSignin);
  std::unique_ptr<EnterpriseNetworkAuthService> auth_service =
      CreateAuthService();

  base::test::TestFuture<AccessTokenResult> old_future;
  StartPendingManagedStatusFetch(*auth_service, old_future);

  testing::StrictMock<MockNetworkAuthObserver> observer(auth_service.get());
  EXPECT_CALL(observer, OnAccountStateChanged(
                            AccountStateChangeReason::kPrimaryAccountChanged))
      .WillOnce([&](AccountStateChangeReason) {
        // Old pending fetchers are already detached, while their cancellation
        // callbacks have not fired yet.
        EXPECT_EQ(0u, auth_service->GetPendingTokenFetchCountForTesting());
        EXPECT_FALSE(old_future.IsReady());
      });

  ASSERT_TRUE(identity_test_env_.identity_manager()
                  ->GetPrimaryAccountMutator()
                  ->RemovePrimaryAccountButKeepTokens(
                      signin_metrics::ProfileSignout::kTest));

  ASSERT_TRUE(old_future.IsReady());
  EXPECT_EQ(base::unexpected(TokenFetchError::kCanceled), old_future.Get());
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

TEST_F(EnterpriseNetworkAuthServiceTest,
       ColdStartInvalidTokenDoesNotEmitCredentialsInvalidated) {
  AccountInfo account_info = identity_test_env_.MakePrimaryAccountAvailable(
      "user@managed.com", signin::ConsentLevel::kSignin);
  identity_test_env_.ResetToAccountsNotYetLoadedFromDiskState();

  std::unique_ptr<EnterpriseNetworkAuthService> auth_service =
      CreateAuthService();
  testing::StrictMock<MockNetworkAuthObserver> observer(auth_service.get());

  // Updating the refresh token error before `OnRefreshTokensLoaded()` fires
  // (as occurs when loading an already-invalid persisted token from disk during
  // startup) must NOT emit `kCredentialsInvalidated` (which would trigger
  // `CloseAllConnections()` during startup). Only `OnRefreshTokensLoaded()`
  // should notify with `kCredentialsOrMetadataUpdated`.
  EXPECT_CALL(observer,
              OnAccountStateChanged(
                  AccountStateChangeReason::kCredentialsOrMetadataUpdated));
  SetPersistentAuthError(account_info.GetAccountId());
  identity_test_env_.ReloadAccountsFromDisk();
  testing::Mock::VerifyAndClearExpectations(&observer);

  // Re-announcing a distinct persistent error while latched reaches
  // `OnErrorStateOfRefreshTokenUpdatedForAccount()` (bypassing
  // `ProfileOAuth2TokenServiceDelegate::UpdateAuthError()`'s equality check)
  // and must be suppressed by `primary_account_in_persistent_error_` (enforced
  // by `StrictMock`).
  SetPersistentAuthError(account_info.GetAccountId(),
                         GoogleServiceAuthError::InvalidGaiaCredentialsReason::
                             CREDENTIALS_REJECTED_BY_CLIENT);

  // Constructing a service after tokens have already loaded with a persistent
  // error must also start latched and suppress duplicate invalidation events.
  {
    std::unique_ptr<EnterpriseNetworkAuthService> late_auth_service =
        CreateAuthService();
    testing::StrictMock<MockNetworkAuthObserver> late_observer(
        late_auth_service.get());
    SetPersistentAuthError(account_info.GetAccountId());
  }

  // Recovering clears the latched error state so a subsequent live
  // invalidation emits `kCredentialsInvalidated` once.
  EXPECT_CALL(observer,
              OnAccountStateChanged(
                  AccountStateChangeReason::kCredentialsOrMetadataUpdated));
  ClearPersistentAuthError(account_info.GetAccountId());
  testing::Mock::VerifyAndClearExpectations(&observer);

  EXPECT_CALL(observer, OnAccountStateChanged(
                            AccountStateChangeReason::kCredentialsInvalidated));
  SetPersistentAuthError(account_info.GetAccountId());
}

TEST_F(EnterpriseNetworkAuthServiceTest,
       SyncConsentOnlyPrimaryAccountChangeDoesNotCancelOrNotify) {
  identity_test_env_.MakePrimaryAccountAvailable("user@custom-domain.com",
                                                 signin::ConsentLevel::kSignin);
  std::unique_ptr<EnterpriseNetworkAuthService> auth_service =
      CreateAuthService();

  base::test::TestFuture<AccessTokenResult> pending_future;
  StartPendingManagedStatusFetch(*auth_service, pending_future);
  ASSERT_EQ(1u, auth_service->GetPendingTokenFetchCountForTesting());

  testing::StrictMock<MockNetworkAuthObserver> observer(auth_service.get());

  // Simulate a `kSync`-only consent change (`kSignin` event type is `kNone`).
  CoreAccountInfo primary_account =
      identity_test_env_.identity_manager()->GetPrimaryAccountInfo(
          signin::ConsentLevel::kSignin);
  signin::PrimaryAccountChangeEvent sync_only_event(
      signin::PrimaryAccountChangeEvent::State(primary_account,
                                               signin::ConsentLevel::kSignin),
      signin::PrimaryAccountChangeEvent::State(primary_account,
                                               signin::ConsentLevel::kSync),
      signin_metrics::AccessPoint::kStartPage);
  ASSERT_EQ(sync_only_event.GetEventTypeFor(signin::ConsentLevel::kSignin),
            signin::PrimaryAccountChangeEvent::Type::kNone);
  auth_service->OnPrimaryAccountChanged(sync_only_event);

  EXPECT_EQ(1u, auth_service->GetPendingTokenFetchCountForTesting());
  EXPECT_FALSE(pending_future.IsReady());
}

TEST_F(
    EnterpriseNetworkAuthServiceTest,
    ExtendedAccountInfoUpdateAfterTimeoutNotifiesObserversOnceWhenManagedStatusKnown) {
  AccountInfo account_info = identity_test_env_.MakePrimaryAccountAvailable(
      "user@custom-domain.com", signin::ConsentLevel::kSignin);
  std::unique_ptr<EnterpriseNetworkAuthService> auth_service =
      CreateAuthService();
  testing::StrictMock<MockNetworkAuthObserver> observer(auth_service.get());

  // Unrelated extended account info updates without a prior timeout must NOT
  // notify observers.
  identity_test_env_.UpdateAccountInfoForAccount(
      AccountInfo::Builder(account_info).SetFullName("Initial Name").Build());

  // Trigger a managed-status timeout.
  base::HistogramTester histogram_tester;
  base::test::TestFuture<AccessTokenResult> future;
  StartPendingManagedStatusFetch(*auth_service, future);
  task_environment_.FastForwardBy(GetAccountManagedStatusTimeout());
  ExpectPendingFetchFailure(*auth_service, future, histogram_tester,
                            TokenFetchError::kTransientError);

  // Metadata-only updates that leave managed status unknown must NOT notify.
  identity_test_env_.UpdateAccountInfoForAccount(
      AccountInfo::Builder(account_info)
          .SetFullName("Still Unknown Managed Status")
          .Build());

  // Populating hosted domain after timeout triggers a single recovery refresh.
  EXPECT_CALL(observer,
              OnAccountStateChanged(
                  AccountStateChangeReason::kCredentialsOrMetadataUpdated));
  identity_test_env_.SimulateSuccessfulFetchOfAccountInfo(
      account_info.GetAccountId(), account_info.GetEmail(),
      account_info.GetGaiaId(), "custom-domain.com", "Full Name", "Given Name",
      "en-US", "picture_url");
  testing::Mock::VerifyAndClearExpectations(&observer);

  // Subsequent extended account info updates must NOT fire again.
  AccountInfo populated_info =
      identity_test_env_.identity_manager()->FindExtendedAccountInfoByAccountId(
          account_info.GetAccountId());
  identity_test_env_.UpdateAccountInfoForAccount(
      AccountInfo::Builder(populated_info)
          .SetFullName("Updated Avatar Or Name")
          .Build());
}

TEST_F(EnterpriseNetworkAuthServiceTest,
       ExtendedAccountInfoUpdateDuringInFlightRetrySkipsObserver) {
  AccountInfo account_info = identity_test_env_.MakePrimaryAccountAvailable(
      "user@custom-domain.com", signin::ConsentLevel::kSignin);
  std::unique_ptr<EnterpriseNetworkAuthService> auth_service =
      CreateAuthService();
  testing::StrictMock<MockNetworkAuthObserver> observer(auth_service.get());

  // Trigger a managed-status timeout so `managed_status_timed_out_account_id_`
  // is armed.
  base::HistogramTester timeout_histograms;
  base::test::TestFuture<AccessTokenResult> first_future;
  StartPendingManagedStatusFetch(*auth_service, first_future);
  task_environment_.FastForwardBy(GetAccountManagedStatusTimeout());
  ExpectPendingFetchFailure(*auth_service, first_future, timeout_histograms,
                            TokenFetchError::kTransientError);

  // Start a retry check and resolve managed status while it is in flight.
  // `OnExtendedAccountInfoUpdated()` must NOT notify observers; only the
  // in-flight finder proceeds to a single access token fetch.
  base::HistogramTester retry_histograms;
  base::test::TestFuture<AccessTokenResult> retry_future;
  StartPendingManagedStatusFetch(*auth_service, retry_future);

  identity_test_env_.SimulateSuccessfulFetchOfAccountInfo(
      account_info.GetAccountId(), account_info.GetEmail(),
      account_info.GetGaiaId(), "custom-domain.com", "Full Name", "Given Name",
      "en-US", "picture_url");

  identity_test_env_.WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
      kTestOAuthToken, base::Time::Max());
  AccessTokenResult retry_result = retry_future.Take();
  ASSERT_TRUE(retry_result.has_value());
  EXPECT_EQ(kTestOAuthToken, retry_result.value());
  retry_histograms.ExpectUniqueSample(kTestHistogramName, kNoErrorForMetrics,
                                      1);
}

TEST_F(EnterpriseNetworkAuthServiceTest,
       ExtendedAccountInfoUpdateBeforeRefreshTokensLoadedSkipsObserver) {
  AccountInfo account_info = identity_test_env_.MakePrimaryAccountAvailable(
      "user@custom-domain.com", signin::ConsentLevel::kSignin);
  identity_test_env_.ResetToAccountsNotYetLoadedFromDiskState();
  std::unique_ptr<EnterpriseNetworkAuthService> auth_service =
      CreateAuthService();
  testing::StrictMock<MockNetworkAuthObserver> observer(auth_service.get());

  base::HistogramTester timeout_histograms;
  base::test::TestFuture<AccessTokenResult> future;
  StartPendingManagedStatusFetch(*auth_service, future);
  task_environment_.FastForwardBy(GetAccountManagedStatusTimeout());
  ExpectPendingFetchFailure(*auth_service, future, timeout_histograms,
                            TokenFetchError::kTransientError);

  // Updating extended account info before refresh tokens finish loading must
  // NOT trigger a premature observer refresh.
  identity_test_env_.SimulateSuccessfulFetchOfAccountInfo(
      account_info.GetAccountId(), account_info.GetEmail(),
      account_info.GetGaiaId(), "custom-domain.com", "Full Name", "Given Name",
      "en-US", "picture_url");

  // Once refresh tokens finish loading, `OnRefreshTokensLoaded()` notifies
  // observers to retry.
  EXPECT_CALL(observer,
              OnAccountStateChanged(
                  AccountStateChangeReason::kCredentialsOrMetadataUpdated));
  identity_test_env_.ReloadAccountsFromDisk();
}

// Verifies that ScopedExtraAllowedDomainsForTesting dynamically adds test
// domains to the allowed list for the duration of the scope, rejects other
// domains and non-HTTPS schemes, and restores the original allowed list upon
// destruction.
TEST_F(EnterpriseNetworkAuthServiceTest,
       IsDestinationAllowedForScope_ExtraAllowedDomainsForTesting) {
  const GURL kCustomUrl("https://pvd.custom.com");
  EXPECT_FALSE(IsDestinationAllowedForScope(AuthScope::kCloudSecureGateway,
                                            kCustomUrl,
                                            version_info::Channel::STABLE));

  {
    ScopedExtraAllowedDomainsForTesting scoped_domains({"custom.com"});
    EXPECT_TRUE(IsDestinationAllowedForScope(AuthScope::kCloudSecureGateway,
                                             kCustomUrl,
                                             version_info::Channel::STABLE));
    EXPECT_TRUE(IsDestinationAllowedForScope(AuthScope::kCloudSecureGateway,
                                             GURL("https://custom.com"),
                                             version_info::Channel::STABLE));
    EXPECT_TRUE(IsDestinationAllowedForScope(AuthScope::kCloudSecureGateway,
                                             GURL("http://custom.com"),
                                             version_info::Channel::STABLE));
    EXPECT_FALSE(IsDestinationAllowedForScope(AuthScope::kCloudSecureGateway,
                                              GURL("https://other.com"),
                                              version_info::Channel::STABLE));
    EXPECT_FALSE(IsDestinationAllowedForScope(AuthScope::kCloudSecureGateway,
                                              GURL("http://other.com"),
                                              version_info::Channel::STABLE));
  }

  // Restored after going out of scope.
  EXPECT_FALSE(IsDestinationAllowedForScope(AuthScope::kCloudSecureGateway,
                                            kCustomUrl,
                                            version_info::Channel::STABLE));
}

// Verifies that test destinations (e.g. localhost or mock servers) added to
// extra allowed domains are permitted over HTTP.
TEST_F(EnterpriseNetworkAuthServiceTest,
       IsDestinationAllowedForScope_TestDestinationsAllowedOverHttp) {
  ScopedExtraAllowedDomainsForTesting scoped_domains(
      {"127.0.0.1", "localhost"});
  EXPECT_TRUE(IsDestinationAllowedForScope(AuthScope::kCloudSecureGateway,
                                           GURL("http://127.0.0.1:8080/pvd"),
                                           version_info::Channel::STABLE));
  EXPECT_TRUE(IsDestinationAllowedForScope(AuthScope::kCloudSecureGateway,
                                           GURL("http://localhost:8080/pvd"),
                                           version_info::Channel::STABLE));
  // Domains not in extra allowed domains must still be rejected.
  EXPECT_FALSE(IsDestinationAllowedForScope(AuthScope::kCloudSecureGateway,
                                            GURL("http://example.com:8080/pvd"),
                                            version_info::Channel::STABLE));
}

// Verifies that IsDestinationAllowedForScope expands allowed domains via
// comma-separated patterns in kAllowedAuthDomainsParam on Unknown, Canary, and
// Dev channels, and ignores them on Beta and Stable channels.
TEST_F(EnterpriseNetworkAuthServiceTest,
       IsDestinationAllowedForScope_FeatureParamChannelEnforcement) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      kEnableDynamicRouteFetching,
      {{kAllowedAuthDomainsParamName,
        "https://*.custom-domain.com, *.other-domain.org"}});

  const GURL kCustomUrl1("https://pvd.custom-domain.com");
  const GURL kCustomUrl2("https://proxy.other-domain.org");
  const GURL kUnlistedUrl("https://pvd.unlisted-domain.net");

  for (version_info::Channel channel :
       {version_info::Channel::UNKNOWN, version_info::Channel::CANARY,
        version_info::Channel::DEV}) {
    EXPECT_TRUE(IsDestinationAllowedForScope(AuthScope::kCloudSecureGateway,
                                             kCustomUrl1, channel));
    EXPECT_TRUE(IsDestinationAllowedForScope(AuthScope::kCloudSecureGateway,
                                             kCustomUrl2, channel));
    EXPECT_FALSE(IsDestinationAllowedForScope(AuthScope::kCloudSecureGateway,
                                              kUnlistedUrl, channel));
  }

  // Ignored on Beta and Stable channels.
  for (version_info::Channel channel :
       {version_info::Channel::BETA, version_info::Channel::STABLE}) {
    EXPECT_FALSE(IsDestinationAllowedForScope(AuthScope::kCloudSecureGateway,
                                              kCustomUrl1, channel));
    EXPECT_FALSE(IsDestinationAllowedForScope(AuthScope::kCloudSecureGateway,
                                              kCustomUrl2, channel));
  }
}

// Verifies that FetchAccessToken permits custom domains from
// kAllowedAuthDomainsParam on Unknown, Canary, and Dev channels and rejects
// them on Beta and Stable channels.
TEST_F(EnterpriseNetworkAuthServiceTest,
       FetchAccessToken_FeatureParamChannelEnforcement) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      kEnableDynamicRouteFetching,
      {{kAllowedAuthDomainsParamName,
        "https://*.custom-domain.com, *.other-domain.org"}});

  SetUpManagedPrimaryAccount();
  const GURL kCustomUrl1("https://pvd.custom-domain.com");
  const GURL kCustomUrl2("https://proxy.other-domain.org");

  // On Unknown, Canary, and Dev channels, FetchAccessToken for expanded domains
  // succeeds.
  for (version_info::Channel channel :
       {version_info::Channel::UNKNOWN, version_info::Channel::CANARY,
        version_info::Channel::DEV}) {
    EnterpriseNetworkAuthService auth_service(
        identity_test_env_.identity_manager(), &pref_service_,
        &profile_id_service_, channel);
    for (const GURL& url : {kCustomUrl1, kCustomUrl2}) {
      AccessTokenResult result = FetchAccessTokenAsyncSuccess(
          auth_service, AuthScope::kCloudSecureGateway, kTestOAuthToken, url);
      ASSERT_TRUE(result.has_value());
      EXPECT_EQ(kTestOAuthToken, result.value());
    }
  }

  // On Beta and Stable channels, FetchAccessToken for expanded domains fails.
  for (version_info::Channel channel :
       {version_info::Channel::BETA, version_info::Channel::STABLE}) {
    EnterpriseNetworkAuthService auth_service(
        identity_test_env_.identity_manager(), &pref_service_,
        &profile_id_service_, channel);
    for (const GURL& url : {kCustomUrl1, kCustomUrl2}) {
      AccessTokenResult result = FetchAccessTokenSyncFailure(
          auth_service, AuthScope::kCloudSecureGateway, url);
      ASSERT_FALSE(result.has_value());
      EXPECT_EQ(TokenFetchError::kInapplicableServer, result.error());
    }
  }
}

// Verifies that FetchAccessToken rejects destination servers not matching the
// allowed domains for the scope with TokenFetchError::kInapplicableServer.
TEST_F(EnterpriseNetworkAuthServiceTest,
       FetchAccessToken_InapplicableServerRejected) {
  base::HistogramTester histogram_tester;
  SetUpManagedPrimaryAccount();

  EnterpriseNetworkAuthService auth_service(
      identity_test_env_.identity_manager(), &pref_service_,
      &profile_id_service_, version_info::Channel::UNKNOWN);

  AccessTokenResult result =
      FetchAccessTokenSyncFailure(auth_service, AuthScope::kCloudSecureGateway,
                                  GURL("https://untrusted-server.com"));

  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(TokenFetchError::kInapplicableServer, result.error());
  histogram_tester.ExpectUniqueSample(kTestHistogramName,
                                      TokenFetchError::kInapplicableServer, 1);
}

// Verifies that FetchAccessToken rejects invalid destination URLs with
// TokenFetchError::kInapplicableServer.
TEST_F(EnterpriseNetworkAuthServiceTest,
       FetchAccessToken_InvalidDestinationUrlRejected) {
  base::HistogramTester histogram_tester;
  SetUpManagedPrimaryAccount();

  EnterpriseNetworkAuthService auth_service(
      identity_test_env_.identity_manager(), &pref_service_,
      &profile_id_service_, version_info::Channel::UNKNOWN);

  AccessTokenResult result = FetchAccessTokenSyncFailure(
      auth_service, AuthScope::kCloudSecureGateway, GURL("invalid_url"));

  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(TokenFetchError::kInapplicableServer, result.error());
  histogram_tester.ExpectUniqueSample(kTestHistogramName,
                                      TokenFetchError::kInapplicableServer, 1);
}

TEST_F(EnterpriseNetworkAuthServiceTest,
       FetchAccessToken_UsesURLLoaderFactoryCallbackAndCancelsOnNullFactory) {
  SetUpManagedPrimaryAccount();
  network::TestURLLoaderFactory test_url_loader_factory;

  // First call returns a valid `SharedURLLoaderFactory`; second returns
  // `nullptr` (simulating profile shutdown) and must cancel rather than
  // falling back to `IdentityManager`'s default factory.
  base::MockCallback<EnterpriseNetworkAuthService::GetURLLoaderFactoryCallback>
      factory_callback;
  EXPECT_CALL(factory_callback, Run())
      .WillOnce(testing::Return(test_url_loader_factory.GetSafeWeakWrapper()))
      .WillOnce(testing::Return(nullptr));

  std::unique_ptr<EnterpriseNetworkAuthService> auth_service =
      CreateAuthService(factory_callback.Get());

  AccessTokenResult valid_result = FetchAccessTokenAsyncSuccess(
      *auth_service, AuthScope::kCloudSecureGateway, "token_with_factory");
  ASSERT_TRUE(valid_result.has_value());
  EXPECT_EQ("token_with_factory", *valid_result);

  base::HistogramTester histogram_tester;
  AccessTokenResult null_factory_result = FetchAccessTokenSyncFailure(
      *auth_service, AuthScope::kCloudSecureGateway);
  ASSERT_FALSE(null_factory_result.has_value());
  EXPECT_EQ(TokenFetchError::kCanceled, null_factory_result.error());
  EXPECT_FALSE(identity_test_env_.IsAccessTokenRequestPending());
  histogram_tester.ExpectUniqueSample(kTestHistogramName,
                                      TokenFetchError::kCanceled, 1);

  // `Shutdown()` swaps `url_loader_factory_callback_` to a null-returning
  // callback so late calls still cancel without invoking `factory_callback` or
  // falling back to `IdentityManager`'s default factory.
  auth_service->Shutdown();
  AccessTokenResult post_shutdown_result = FetchAccessTokenSyncFailure(
      *auth_service, AuthScope::kCloudSecureGateway);
  ASSERT_FALSE(post_shutdown_result.has_value());
  EXPECT_EQ(TokenFetchError::kCanceled, post_shutdown_result.error());
  EXPECT_FALSE(identity_test_env_.IsAccessTokenRequestPending());
  histogram_tester.ExpectUniqueSample(kTestHistogramName,
                                      TokenFetchError::kCanceled, 2);
}

TEST_F(EnterpriseNetworkAuthServiceTest,
       AccountNotFoundWithPrimaryAccountDoesNotReportNoPrimaryAccount) {
  SetUpManagedPrimaryAccount();
  std::unique_ptr<EnterpriseNetworkAuthService> auth_service =
      CreateAuthService();

  // Case 1: Primary account exists and refresh tokens are already loaded ->
  // `ACCOUNT_NOT_FOUND` reports `kInvalidCredentials` (not `kNoPrimaryAccount`)
  // so active cached routes are not evicted.
  {
    base::HistogramTester histogram_tester;
    AccessTokenResult result = FetchAccessTokenAsyncFailure(
        *auth_service, AuthScope::kCloudSecureGateway,
        GoogleServiceAuthError::CreateAccountNotFound());
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(TokenFetchError::kInvalidCredentials, result.error());
    histogram_tester.ExpectUniqueSample(
        kTestHistogramName, TokenFetchError::kInvalidCredentials, 1);
  }

  // Case 2: Primary account exists while refresh tokens are not loaded ->
  // `ACCOUNT_NOT_FOUND` reports `kTransientError` so cached routes stay intact
  // until `OnRefreshTokensLoaded()` triggers a refresh.
  {
    base::HistogramTester histogram_tester;
    base::test::TestFuture<AccessTokenResult> future;
    auth_service->FetchAccessToken(AuthScope::kCloudSecureGateway,
                                   GURL(kTestDestinationUrl),
                                   future.GetCallback());
    ASSERT_TRUE(identity_test_env_.IsAccessTokenRequestPending());
    identity_test_env_.ResetToAccountsNotYetLoadedFromDiskState();
    ASSERT_FALSE(
        identity_test_env_.identity_manager()->AreRefreshTokensLoaded());
    identity_test_env_.WaitForAccessTokenRequestIfNecessaryAndRespondWithError(
        GoogleServiceAuthError::CreateAccountNotFound());
    AccessTokenResult result = future.Take();
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(TokenFetchError::kTransientError, result.error());
    histogram_tester.ExpectUniqueSample(kTestHistogramName,
                                        TokenFetchError::kTransientError, 1);
  }
}

class MockIdentityDiagnosticsObserver
    : public signin::IdentityManager::DiagnosticsObserver {
 public:
  explicit MockIdentityDiagnosticsObserver(
      signin::IdentityManager* identity_manager) {
    observation_.Observe(identity_manager);
  }
  ~MockIdentityDiagnosticsObserver() override = default;

  MOCK_METHOD(void,
              OnAccessTokenRemovedFromCache,
              (const CoreAccountId& account_id, const signin::ScopeSet& scopes),
              (override));

 private:
  base::ScopedObservation<signin::IdentityManager,
                          signin::IdentityManager::DiagnosticsObserver>
      observation_{this};
};

TEST_F(EnterpriseNetworkAuthServiceTest,
       InvalidateAccessTokenRemovesFromCacheAndIgnoresInvalidInputs) {
  MockIdentityDiagnosticsObserver diagnostics_observer(
      identity_test_env_.identity_manager());
  std::unique_ptr<EnterpriseNetworkAuthService> auth_service =
      CreateAuthService();

  // No primary account -> no-op.
  EXPECT_CALL(diagnostics_observer,
              OnAccessTokenRemovedFromCache(testing::_, testing::_))
      .Times(0);
  auth_service->InvalidateAccessToken(AuthScope::kCloudSecureGateway,
                                      kTestOAuthToken);

  SetUpManagedPrimaryAccount();
  const CoreAccountId primary_account_id =
      identity_test_env_.identity_manager()->GetPrimaryAccountId(
          signin::ConsentLevel::kSignin);

  // Empty token or unsupported scope -> no-op.
  auth_service->InvalidateAccessToken(AuthScope::kCloudSecureGateway, "");
  auth_service->InvalidateAccessToken(AuthScope::kNone, kTestOAuthToken);
  testing::Mock::VerifyAndClearExpectations(&diagnostics_observer);

  // Valid scope + non-empty token -> removes from IdentityManager cache.
  const signin::ScopeSet expected_scopes = {
      GaiaConstants::kSecureGatewayOAuth2Scope};
  EXPECT_CALL(diagnostics_observer, OnAccessTokenRemovedFromCache(
                                        primary_account_id, expected_scopes))
      .Times(1);
  auth_service->InvalidateAccessToken(AuthScope::kCloudSecureGateway,
                                      kTestOAuthToken);
  testing::Mock::VerifyAndClearExpectations(&diagnostics_observer);

  // After Shutdown(), invalidation is a safe no-op.
  auth_service->Shutdown();
  EXPECT_CALL(diagnostics_observer,
              OnAccessTokenRemovedFromCache(testing::_, testing::_))
      .Times(0);
  auth_service->InvalidateAccessToken(AuthScope::kCloudSecureGateway,
                                      kTestOAuthToken);
}

}  // namespace
}  // namespace enterprise_net
