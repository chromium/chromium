// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/policy/core/browser/cloud/user_cloud_management_status_fetcher.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/functional/callback_helpers.h"
#include "base/test/bind.h"
#include "base/test/gtest_util.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "components/policy/core/browser/signin/profile_separation_policies.h"
#include "components/policy/core/common/cloud/cloud_policy_constants.h"
#include "components/policy/core/common/cloud/device_management_service.h"
#include "components/policy/core/common/cloud/mock_device_management_service.h"
#include "components/policy/core/common/features.h"
#include "components/policy/proto/cloud_policy.pb.h"
#include "components/policy/proto/device_management_backend.pb.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/base/oauth_consumer_id.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "google_apis/gaia/core_account_id.h"
#include "google_apis/gaia/google_service_auth_error.h"
#include "net/base/net_errors.h"
#include "net/http/http_status_code.h"
#include "services/network/public/cpp/weak_wrapper_shared_url_loader_factory.h"
#include "services/network/test/test_url_loader_factory.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace policy {

namespace {

const char kTestEmail[] = "test@example.com";
const char kTestAccessToken[] = "test_access_token";

// Most tests use the signin interceptor caller. See
// `RecordsHistogramsForProfileManagementDisclaimer` for the other caller.
constexpr UserCloudManagementStatusFetcher::Caller kTestCaller =
    UserCloudManagementStatusFetcher::Caller::kSigninInterceptor;

constexpr char kResultHistogram[] =
    "Enterprise.UserCloudManagementStatusFetcher.SigninInterceptor.Result";
constexpr char kDmServerStatusHistogram[] =
    "Enterprise.UserCloudManagementStatusFetcher.SigninInterceptor."
    "DmServerStatus";
constexpr char kLatencyHistogram[] =
    "Enterprise.UserCloudManagementStatusFetcher.SigninInterceptor.Latency";
constexpr char kPolicyParseResultHistogram[] =
    "Enterprise.UserCloudManagementStatusFetcher.SigninInterceptor."
    "PolicyParseResult";

struct FetchTestResult {
  std::optional<UserManagementStatus> status;
  ProfileSeparationPolicies policies;
};

class UserCloudManagementStatusFetcherTestBase : public testing::Test {
 public:
  explicit UserCloudManagementStatusFetcherTestBase(
      bool sign_in_primary_account = true)
      : task_environment_(base::test::TaskEnvironment::TimeSource::MOCK_TIME),
        account_id_(sign_in_primary_account
                        ? identity_test_env_
                              .MakePrimaryAccountAvailable(
                                  kTestEmail,
                                  signin::ConsentLevel::kSignin)
                              .GetAccountId()
                        : identity_test_env_.MakeAccountAvailable(kTestEmail)
                              .GetAccountId()) {
    scoped_feature_list_.InitAndEnableFeature(
        policy::features::kMigrateSecureConnectApiToDmServer);
    service_.ScheduleInitialization(0);
    task_environment_.FastForwardBy(base::TimeDelta());
  }

  FetchTestResult FetchSync(
      bool should_fetch_policies,
      UserCloudManagementStatusFetcher::Caller caller = kTestCaller) {
    FetchTestResult result;
    UserCloudManagementStatusFetcher::FetchStatusAndPolicies(
        caller, &service_, test_url_loader_factory_.GetSafeWeakWrapper(),
        identity_test_env_.identity_manager(), account_id_,
        should_fetch_policies,
        base::BindLambdaForTesting(
            [&](std::optional<UserManagementStatus> status,
                ProfileSeparationPolicies policies) {
              result.status = std::move(status);
              result.policies = std::move(policies);
            }));
    RespondWithAccessToken();
    return result;
  }

  void RespondWithAccessToken() {
    identity_test_env_.WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
        kTestAccessToken, base::Time::Now() + base::Hours(1));
    task_environment_.RunUntilIdle();
  }

  void RespondWithAuthError() {
    identity_test_env_.WaitForAccessTokenRequestIfNecessaryAndRespondWithError(
        GoogleServiceAuthError::FromServiceError("auth error"));
  }

  // Expects a successful fetch with the given policy parse result.
  void ExpectSuccessWithPolicyParseResult(
      UserCloudPolicyParseResult parse_result) {
    histogram_tester_.ExpectUniqueSample(
        kResultHistogram, UserCloudManagementStatusFetchResult::kSuccess, 1);
    histogram_tester_.ExpectUniqueSample(kPolicyParseResultHistogram,
                                         parse_result, 1);
  }

 protected:
  base::HistogramTester histogram_tester_;
  base::test::TaskEnvironment task_environment_;
  base::test::ScopedFeatureList scoped_feature_list_;
  signin::IdentityTestEnvironment identity_test_env_;
  network::TestURLLoaderFactory test_url_loader_factory_;
  testing::StrictMock<MockJobCreationHandler> job_creation_handler_;
  FakeDeviceManagementService service_{&job_creation_handler_};
  CoreAccountId account_id_;
};

// Parameterized by whether to fetch policies.
class UserCloudManagementStatusFetcherLifecycleTest
    : public UserCloudManagementStatusFetcherTestBase,
      public testing::WithParamInterface<bool> {
 public:
  bool IncludePolicies() const { return GetParam(); }

  void Fetch(base::OnceCallback<void(FetchTestResult)> callback) {
    UserCloudManagementStatusFetcher::FetchStatusAndPolicies(
        kTestCaller, &service_, test_url_loader_factory_.GetSafeWeakWrapper(),
        identity_test_env_.identity_manager(), account_id_, IncludePolicies(),
        base::BindOnce(
            [](base::OnceCallback<void(FetchTestResult)> callback,
               std::optional<UserManagementStatus> status,
               ProfileSeparationPolicies policies) {
              std::move(callback).Run(
                  FetchTestResult{std::move(status), std::move(policies)});
            },
            std::move(callback)));
  }

  // Creates a caller-owned fetcher, to be started with `Start()`.
  std::unique_ptr<UserCloudManagementStatusFetcher> CreateFetcher() {
    return std::make_unique<UserCloudManagementStatusFetcher>(
        kTestCaller, &service_, test_url_loader_factory_.GetSafeWeakWrapper(),
        IncludePolicies());
  }
};

INSTANTIATE_TEST_SUITE_P(All,
                         UserCloudManagementStatusFetcherLifecycleTest,
                         testing::Bool());

TEST_P(UserCloudManagementStatusFetcherLifecycleTest, Failure_Timeout) {
  bool callback_called = false;
  std::optional<UserManagementStatus> result_status;
  Fetch(base::BindLambdaForTesting([&](FetchTestResult result) {
    callback_called = true;
    result_status = std::move(result.status);
  }));

  // Fast forward past the 10.0s timeout.
  task_environment_.FastForwardBy(base::Seconds(11));

  EXPECT_TRUE(callback_called);
  EXPECT_FALSE(result_status.has_value());
  histogram_tester_.ExpectUniqueSample(
      kResultHistogram, UserCloudManagementStatusFetchResult::kTimeout, 1);
  histogram_tester_.ExpectTotalCount(kLatencyHistogram, 0);
}

TEST_P(UserCloudManagementStatusFetcherLifecycleTest,
       Failure_ConfigurableTimeout) {
  base::test::ScopedFeatureList custom_feature_list;
  custom_feature_list.InitAndEnableFeatureWithParameters(
      features::kMigrateSecureConnectApiToDmServer, {{"fetch_timeout", "5s"}});

  bool callback_called = false;
  std::optional<UserManagementStatus> result_status;
  Fetch(base::BindLambdaForTesting([&](FetchTestResult result) {
    callback_called = true;
    result_status = std::move(result.status);
  }));

  // Fast forward past the overridden 5.0s timeout.
  task_environment_.FastForwardBy(base::Seconds(6));

  EXPECT_TRUE(callback_called);
  EXPECT_FALSE(result_status.has_value());
  histogram_tester_.ExpectUniqueSample(
      kResultHistogram, UserCloudManagementStatusFetchResult::kTimeout, 1);
}

TEST_P(UserCloudManagementStatusFetcherLifecycleTest, Failure_AuthError) {
  bool callback_called = false;
  std::optional<UserManagementStatus> result_status;
  Fetch(base::BindLambdaForTesting([&](FetchTestResult result) {
    callback_called = true;
    result_status = std::move(result.status);
  }));

  RespondWithAuthError();

  EXPECT_TRUE(callback_called);
  EXPECT_FALSE(result_status.has_value());
  histogram_tester_.ExpectUniqueSample(
      kResultHistogram, UserCloudManagementStatusFetchResult::kAccessTokenError,
      1);
  histogram_tester_.ExpectTotalCount(kDmServerStatusHistogram, 0);
}

TEST_P(UserCloudManagementStatusFetcherLifecycleTest, Failure_DMServerError) {
  EXPECT_CALL(job_creation_handler_, OnJobCreation(testing::_))
      .WillOnce(
          service_.SendJobResponseAsync(net::ERR_FAILED, 500, std::string()));

  bool callback_called = false;
  std::optional<UserManagementStatus> result_status;
  Fetch(base::BindLambdaForTesting([&](FetchTestResult result) {
    callback_called = true;
    result_status = std::move(result.status);
  }));

  RespondWithAccessToken();

  EXPECT_TRUE(callback_called);
  EXPECT_FALSE(result_status.has_value());
  histogram_tester_.ExpectUniqueSample(
      kResultHistogram, UserCloudManagementStatusFetchResult::kDmServerError,
      1);
  histogram_tester_.ExpectUniqueSample(kDmServerStatusHistogram,
                                       DM_STATUS_REQUEST_FAILED, 1);
  histogram_tester_.ExpectTotalCount(kPolicyParseResultHistogram, 0);
}

TEST_P(UserCloudManagementStatusFetcherLifecycleTest, Failure_MissingResponse) {
  // A successful DMServer response without a
  // `user_management_status_and_policies_response`.
  EXPECT_CALL(job_creation_handler_, OnJobCreation(testing::_))
      .WillOnce(service_.SendJobOKAsync(
          enterprise_management::DeviceManagementResponse()));

  bool callback_called = false;
  std::optional<UserManagementStatus> result_status;
  Fetch(base::BindLambdaForTesting([&](FetchTestResult result) {
    callback_called = true;
    result_status = std::move(result.status);
  }));

  RespondWithAccessToken();

  EXPECT_TRUE(callback_called);
  EXPECT_FALSE(result_status.has_value());
  histogram_tester_.ExpectUniqueSample(
      kResultHistogram, UserCloudManagementStatusFetchResult::kMissingResponse,
      1);
  histogram_tester_.ExpectTotalCount(kDmServerStatusHistogram, 0);
}

TEST_P(UserCloudManagementStatusFetcherLifecycleTest,
       DestroyedDuringAccessTokenFetch_CallbackNeverRuns) {
  bool callback_called = false;
  auto fetcher = CreateFetcher();
  fetcher->Start(
      identity_test_env_.identity_manager(), account_id_,
      base::BindLambdaForTesting(
          [&](std::optional<UserManagementStatus> status,
              ProfileSeparationPolicies policies) { callback_called = true; }));

  fetcher.reset();
  // Fast forward past the 10.0s timeout.
  task_environment_.FastForwardBy(base::Seconds(11));

  EXPECT_FALSE(callback_called);
  histogram_tester_.ExpectUniqueSample(
      kResultHistogram, UserCloudManagementStatusFetchResult::kCancelled, 1);
}

TEST_P(UserCloudManagementStatusFetcherLifecycleTest,
       DestroyedDuringDMServerRequest_CallbackNeverRuns) {
  // The DMServer job is created but never answered.
  EXPECT_CALL(job_creation_handler_, OnJobCreation(testing::_));

  bool callback_called = false;
  auto fetcher = CreateFetcher();
  fetcher->Start(
      identity_test_env_.identity_manager(), account_id_,
      base::BindLambdaForTesting(
          [&](std::optional<UserManagementStatus> status,
              ProfileSeparationPolicies policies) { callback_called = true; }));
  RespondWithAccessToken();
  testing::Mock::VerifyAndClearExpectations(&job_creation_handler_);

  fetcher.reset();
  // Fast forward past the 10.0s timeout.
  task_environment_.FastForwardBy(base::Seconds(11));

  EXPECT_FALSE(callback_called);
  histogram_tester_.ExpectUniqueSample(
      kResultHistogram, UserCloudManagementStatusFetchResult::kCancelled, 1);
}

// A fetcher that is created but never started records nothing.
TEST_P(UserCloudManagementStatusFetcherLifecycleTest,
       DestroyedBeforeStart_RecordsNothing) {
  CreateFetcher().reset();
  histogram_tester_.ExpectTotalCount(kResultHistogram, 0);
}

TEST_P(UserCloudManagementStatusFetcherLifecycleTest,
       StartWithNullCallbackCrashes) {
  auto fetcher = CreateFetcher();
  EXPECT_CHECK_DEATH(fetcher->Start(
      identity_test_env_.identity_manager(), account_id_,
      UserCloudManagementStatusFetcher::FetchStatusAndPoliciesCallback()));
}

TEST_P(UserCloudManagementStatusFetcherLifecycleTest,
       CallbackCanDestroyFetcher) {
  EXPECT_CALL(job_creation_handler_, OnJobCreation(testing::_))
      .WillOnce(
          service_.SendJobResponseAsync(net::ERR_FAILED, 500, std::string()));

  bool callback_called = false;
  auto fetcher = CreateFetcher();
  fetcher->Start(
      identity_test_env_.identity_manager(), account_id_,
      base::BindLambdaForTesting([&](std::optional<UserManagementStatus> status,
                                     ProfileSeparationPolicies policies) {
        callback_called = true;
        EXPECT_FALSE(status.has_value());
        // Destroying the fetcher from its own callback must be
        // safe.
        fetcher.reset();
      }));
  RespondWithAccessToken();

  EXPECT_TRUE(callback_called);
  EXPECT_FALSE(fetcher);
  // The fetcher is destroyed after completion: no `kCancelled` sample.
  histogram_tester_.ExpectUniqueSample(
      kResultHistogram, UserCloudManagementStatusFetchResult::kDmServerError,
      1);
}

using UserCloudManagementStatusFetcherParsingTest =
    UserCloudManagementStatusFetcherTestBase;

TEST_F(UserCloudManagementStatusFetcherParsingTest,
       StatusFetcher_SuccessfulResponse_Managed) {
  enterprise_management::DeviceManagementResponse response;
  auto* status_response =
      response.mutable_user_management_status_and_policies_response();
  status_response->set_is_account_managed(true);
  status_response->set_is_chrome_profile_management_enabled(true);

  EXPECT_CALL(job_creation_handler_, OnJobCreation(testing::_))
      .WillOnce(service_.SendJobOKAsync(response));

  FetchTestResult result = FetchSync(/*should_fetch_policies=*/false);

  ASSERT_TRUE(result.status.has_value());
  EXPECT_TRUE(result.status->is_account_managed);
  EXPECT_TRUE(result.status->is_chrome_profile_management_enabled);
  EXPECT_TRUE(result.status->CanBeSubjectedToEnterprisePolicies());
  EXPECT_TRUE(result.policies.Empty());
  histogram_tester_.ExpectUniqueSample(
      kResultHistogram, UserCloudManagementStatusFetchResult::kSuccess, 1);
  histogram_tester_.ExpectTotalCount(kLatencyHistogram, 1);
  // Policies were not requested.
  histogram_tester_.ExpectTotalCount(kPolicyParseResultHistogram, 0);
}

TEST_F(UserCloudManagementStatusFetcherParsingTest,
       StatusFetcher_SuccessfulResponse_Unmanaged) {
  enterprise_management::DeviceManagementResponse response;
  auto* status_response =
      response.mutable_user_management_status_and_policies_response();
  status_response->set_is_account_managed(false);
  status_response->set_is_chrome_profile_management_enabled(false);

  EXPECT_CALL(job_creation_handler_, OnJobCreation(testing::_))
      .WillOnce(service_.SendJobOKAsync(response));

  FetchTestResult result = FetchSync(/*should_fetch_policies=*/false);

  ASSERT_TRUE(result.status.has_value());
  EXPECT_FALSE(result.status->is_account_managed);
  EXPECT_FALSE(result.status->is_chrome_profile_management_enabled);
  EXPECT_FALSE(result.status->CanBeSubjectedToEnterprisePolicies());
  EXPECT_TRUE(result.policies.Empty());
  histogram_tester_.ExpectUniqueSample(
      kResultHistogram, UserCloudManagementStatusFetchResult::kSuccess, 1);
  histogram_tester_.ExpectTotalCount(kLatencyHistogram, 1);
  // Policies were not requested.
  histogram_tester_.ExpectTotalCount(kPolicyParseResultHistogram, 0);
}

TEST_F(UserCloudManagementStatusFetcherParsingTest,
       PoliciesFetcher_SuccessfulResponse_WithPolicies) {
  enterprise_management::CloudPolicySettings settings;
#if !BUILDFLAG(IS_CHROMEOS) && !BUILDFLAG(IS_IOS)
  settings.mutable_subproto1()->mutable_profileseparationsettings()->set_value(
      ProfileSeparationSettings::ENFORCED);
#endif
#if !BUILDFLAG(IS_CHROMEOS)
  settings.mutable_subproto1()
      ->mutable_profileseparationdatamigrationsettings()
      ->set_value(ProfileSeparationDataMigrationSettings::USER_OPT_OUT);
#endif
#if !BUILDFLAG(IS_IOS)
  settings.mutable_managedaccountssigninrestriction()->set_value("strict");
#endif

  enterprise_management::PolicyData policy_data;
  ASSERT_TRUE(settings.SerializeToString(policy_data.mutable_policy_value()));

  enterprise_management::DeviceManagementResponse response;
  auto* status_response =
      response.mutable_user_management_status_and_policies_response();
  status_response->set_is_account_managed(true);
  status_response->set_is_chrome_profile_management_enabled(true);
  ASSERT_TRUE(policy_data.SerializeToString(
      status_response->mutable_policy_fetch_response()->mutable_policy_data()));

  EXPECT_CALL(job_creation_handler_, OnJobCreation(testing::_))
      .WillOnce(service_.SendJobOKAsync(response));

  FetchTestResult result = FetchSync(/*should_fetch_policies=*/true);

  ASSERT_TRUE(result.status.has_value());
  EXPECT_TRUE(result.status->is_account_managed);
  EXPECT_TRUE(result.status->is_chrome_profile_management_enabled);

#if !BUILDFLAG(IS_CHROMEOS) && !BUILDFLAG(IS_IOS)
  EXPECT_EQ(result.policies.profile_separation_settings(),
            std::optional<int>(ProfileSeparationSettings::ENFORCED));
#endif
#if !BUILDFLAG(IS_CHROMEOS)
  EXPECT_EQ(
      result.policies.profile_separation_data_migration_settings(),
      std::optional<int>(ProfileSeparationDataMigrationSettings::USER_OPT_OUT));
#endif
#if !BUILDFLAG(IS_IOS)
  EXPECT_EQ(result.policies.managed_accounts_signin_restrictions(),
            std::optional<std::string>("strict"));
#endif
  ExpectSuccessWithPolicyParseResult(UserCloudPolicyParseResult::kSuccess);
}

TEST_F(UserCloudManagementStatusFetcherParsingTest,
       PoliciesFetcher_IgnoresRecommendedPolicies) {
  enterprise_management::CloudPolicySettings settings;
#if !BUILDFLAG(IS_CHROMEOS) && !BUILDFLAG(IS_IOS)
  auto* separation_proto =
      settings.mutable_subproto1()->mutable_profileseparationsettings();
  separation_proto->set_value(ProfileSeparationSettings::ENFORCED);
  separation_proto->mutable_policy_options()->set_mode(
      enterprise_management::PolicyOptions::RECOMMENDED);
#endif
#if !BUILDFLAG(IS_CHROMEOS)
  auto* migration_proto =
      settings.mutable_subproto1()
          ->mutable_profileseparationdatamigrationsettings();
  migration_proto->set_value(
      ProfileSeparationDataMigrationSettings::USER_OPT_OUT);
  migration_proto->mutable_policy_options()->set_mode(
      enterprise_management::PolicyOptions::RECOMMENDED);
#endif
#if !BUILDFLAG(IS_IOS)
  auto* restriction_proto = settings.mutable_managedaccountssigninrestriction();
  restriction_proto->set_value("strict");
  restriction_proto->mutable_policy_options()->set_mode(
      enterprise_management::PolicyOptions::RECOMMENDED);
#endif

  enterprise_management::PolicyData policy_data;
  ASSERT_TRUE(settings.SerializeToString(policy_data.mutable_policy_value()));

  enterprise_management::DeviceManagementResponse response;
  auto* status_response =
      response.mutable_user_management_status_and_policies_response();
  status_response->set_is_account_managed(true);
  status_response->set_is_chrome_profile_management_enabled(true);
  ASSERT_TRUE(policy_data.SerializeToString(
      status_response->mutable_policy_fetch_response()->mutable_policy_data()));

  EXPECT_CALL(job_creation_handler_, OnJobCreation(testing::_))
      .WillOnce(service_.SendJobOKAsync(response));

  FetchTestResult result = FetchSync(/*should_fetch_policies=*/true);

  ASSERT_TRUE(result.status.has_value());
  EXPECT_TRUE(result.policies.Empty());
  ExpectSuccessWithPolicyParseResult(UserCloudPolicyParseResult::kSuccess);
}

TEST_F(UserCloudManagementStatusFetcherParsingTest,
       PoliciesFetcher_EmptyPolicyValueSucceedsWithEmptyPolicies) {
  enterprise_management::PolicyData policy_data;
  policy_data.set_policy_value("");

  enterprise_management::DeviceManagementResponse response;
  auto* status_response =
      response.mutable_user_management_status_and_policies_response();
  status_response->set_is_account_managed(true);
  status_response->set_is_chrome_profile_management_enabled(true);
  ASSERT_TRUE(policy_data.SerializeToString(
      status_response->mutable_policy_fetch_response()->mutable_policy_data()));

  EXPECT_CALL(job_creation_handler_, OnJobCreation(testing::_))
      .WillOnce(service_.SendJobOKAsync(response));

  FetchTestResult result = FetchSync(/*should_fetch_policies=*/true);

  ASSERT_TRUE(result.status.has_value());
  EXPECT_EQ(result.policies, ProfileSeparationPolicies());
  ExpectSuccessWithPolicyParseResult(UserCloudPolicyParseResult::kSuccess);
}

TEST_F(UserCloudManagementStatusFetcherParsingTest,
       PoliciesFetcher_PolicyFetchResponseErrorCodeReturnsEmptyPolicies) {
  enterprise_management::DeviceManagementResponse response;
  auto* status_response =
      response.mutable_user_management_status_and_policies_response();
  status_response->set_is_account_managed(true);
  status_response->set_is_chrome_profile_management_enabled(true);
  status_response->mutable_policy_fetch_response()->set_error_code(
      net::HTTP_INTERNAL_SERVER_ERROR);

  EXPECT_CALL(job_creation_handler_, OnJobCreation(testing::_))
      .WillOnce(service_.SendJobOKAsync(response));

  FetchTestResult result = FetchSync(/*should_fetch_policies=*/true);

  ASSERT_TRUE(result.status.has_value());
  EXPECT_TRUE(result.status->is_account_managed);
  EXPECT_TRUE(result.policies.Empty());
  ExpectSuccessWithPolicyParseResult(
      UserCloudPolicyParseResult::kResponseError);
}

TEST_F(UserCloudManagementStatusFetcherParsingTest,
       PoliciesFetcher_PolicyFetchResponseErrorMessageReturnsEmptyPolicies) {
  enterprise_management::DeviceManagementResponse response;
  auto* status_response =
      response.mutable_user_management_status_and_policies_response();
  status_response->set_is_account_managed(true);
  status_response->set_is_chrome_profile_management_enabled(true);
  status_response->mutable_policy_fetch_response()->set_error_message(
      "Policy fetch failed");

  EXPECT_CALL(job_creation_handler_, OnJobCreation(testing::_))
      .WillOnce(service_.SendJobOKAsync(response));

  FetchTestResult result = FetchSync(/*should_fetch_policies=*/true);

  ASSERT_TRUE(result.status.has_value());
  EXPECT_TRUE(result.status->is_account_managed);
  EXPECT_TRUE(result.policies.Empty());
  ExpectSuccessWithPolicyParseResult(
      UserCloudPolicyParseResult::kResponseError);
}

TEST_F(UserCloudManagementStatusFetcherParsingTest,
       PoliciesFetcher_MissingPolicyValueReturnsEmptyPolicies) {
  enterprise_management::PolicyData policy_data;
  policy_data.set_policy_type(dm_protocol::GetChromeUserPolicyType());

  enterprise_management::DeviceManagementResponse response;
  auto* status_response =
      response.mutable_user_management_status_and_policies_response();
  status_response->set_is_account_managed(true);
  status_response->set_is_chrome_profile_management_enabled(true);
  ASSERT_TRUE(policy_data.SerializeToString(
      status_response->mutable_policy_fetch_response()->mutable_policy_data()));

  EXPECT_CALL(job_creation_handler_, OnJobCreation(testing::_))
      .WillOnce(service_.SendJobOKAsync(response));

  FetchTestResult result = FetchSync(/*should_fetch_policies=*/true);

  ASSERT_TRUE(result.status.has_value());
  EXPECT_TRUE(result.status->is_account_managed);
  EXPECT_TRUE(result.policies.Empty());
  ExpectSuccessWithPolicyParseResult(
      UserCloudPolicyParseResult::kMissingPolicyValue);
}

TEST_F(UserCloudManagementStatusFetcherParsingTest,
       PoliciesFetcher_EmptyPolicyDataReturnsEmptyPolicies) {
  enterprise_management::DeviceManagementResponse response;
  auto* status_response =
      response.mutable_user_management_status_and_policies_response();
  status_response->set_is_account_managed(true);
  status_response->set_is_chrome_profile_management_enabled(true);
  status_response->mutable_policy_fetch_response()->set_policy_data("");

  EXPECT_CALL(job_creation_handler_, OnJobCreation(testing::_))
      .WillOnce(service_.SendJobOKAsync(response));

  FetchTestResult result = FetchSync(/*should_fetch_policies=*/true);

  ASSERT_TRUE(result.status.has_value());
  EXPECT_TRUE(result.status->is_account_managed);
  EXPECT_TRUE(result.policies.Empty());
  ExpectSuccessWithPolicyParseResult(
      UserCloudPolicyParseResult::kMissingPolicyValue);
}

TEST_F(UserCloudManagementStatusFetcherParsingTest,
       PoliciesFetcher_CorruptedPolicyDataReturnsEmptyPolicies) {
  enterprise_management::DeviceManagementResponse response;
  auto* status_response =
      response.mutable_user_management_status_and_policies_response();
  status_response->set_is_account_managed(true);
  status_response->set_is_chrome_profile_management_enabled(true);
  status_response->mutable_policy_fetch_response()->set_policy_data(
      "corrupted_binary_proto_payload");

  EXPECT_CALL(job_creation_handler_, OnJobCreation(testing::_))
      .WillOnce(service_.SendJobOKAsync(response));

  FetchTestResult result = FetchSync(/*should_fetch_policies=*/true);

  ASSERT_TRUE(result.status.has_value());
  EXPECT_TRUE(result.status->is_account_managed);
  EXPECT_TRUE(result.policies.Empty());
  ExpectSuccessWithPolicyParseResult(
      UserCloudPolicyParseResult::kPolicyDataParseError);
}

TEST_F(UserCloudManagementStatusFetcherParsingTest,
       PoliciesFetcher_CorruptedPolicyValueReturnsEmptyPolicies) {
  enterprise_management::PolicyData policy_data;
  policy_data.set_policy_value("corrupted_cloud_policy_settings");

  enterprise_management::DeviceManagementResponse response;
  auto* status_response =
      response.mutable_user_management_status_and_policies_response();
  status_response->set_is_account_managed(true);
  status_response->set_is_chrome_profile_management_enabled(true);
  ASSERT_TRUE(policy_data.SerializeToString(
      status_response->mutable_policy_fetch_response()->mutable_policy_data()));

  EXPECT_CALL(job_creation_handler_, OnJobCreation(testing::_))
      .WillOnce(service_.SendJobOKAsync(response));

  FetchTestResult result = FetchSync(/*should_fetch_policies=*/true);

  ASSERT_TRUE(result.status.has_value());
  EXPECT_TRUE(result.status->is_account_managed);
  EXPECT_TRUE(result.policies.Empty());
  ExpectSuccessWithPolicyParseResult(
      UserCloudPolicyParseResult::kCloudPolicySettingsParseError);
}

TEST_F(UserCloudManagementStatusFetcherParsingTest,
       PoliciesFetcher_SuccessfulResponse_WithoutPolicies) {
  enterprise_management::DeviceManagementResponse response;
  auto* status_response =
      response.mutable_user_management_status_and_policies_response();
  status_response->set_is_account_managed(true);
  status_response->set_is_chrome_profile_management_enabled(true);

  EXPECT_CALL(job_creation_handler_, OnJobCreation(testing::_))
      .WillOnce(service_.SendJobOKAsync(response));

  FetchTestResult result = FetchSync(/*should_fetch_policies=*/true);

  ASSERT_TRUE(result.status.has_value());
  EXPECT_TRUE(result.status->is_account_managed);
  EXPECT_TRUE(result.policies.Empty());
  ExpectSuccessWithPolicyParseResult(
      UserCloudPolicyParseResult::kNoPolicyFetchResponse);
}

TEST_F(UserCloudManagementStatusFetcherParsingTest,
       DisabledFeatureFlagCrashes) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      policy::features::kMigrateSecureConnectApiToDmServer);

  EXPECT_CHECK_DEATH(UserCloudManagementStatusFetcher::FetchStatusAndPolicies(
      kTestCaller, &service_, test_url_loader_factory_.GetSafeWeakWrapper(),
      identity_test_env_.identity_manager(), account_id_,
      /*should_fetch_policies=*/false, base::DoNothing()));
}

TEST_F(UserCloudManagementStatusFetcherParsingTest,
       FetchStatusAndPoliciesWithNullCallbackCrashes) {
  EXPECT_CHECK_DEATH(UserCloudManagementStatusFetcher::FetchStatusAndPolicies(
      kTestCaller, &service_, test_url_loader_factory_.GetSafeWeakWrapper(),
      identity_test_env_.identity_manager(), account_id_,
      /*should_fetch_policies=*/false,
      UserCloudManagementStatusFetcher::FetchStatusAndPoliciesCallback()));
}

// Histograms are recorded per caller.
TEST_F(UserCloudManagementStatusFetcherParsingTest,
       RecordsHistogramsForProfileManagementDisclaimer) {
  enterprise_management::DeviceManagementResponse response;
  auto* status_response =
      response.mutable_user_management_status_and_policies_response();
  status_response->set_is_account_managed(true);
  status_response->set_is_chrome_profile_management_enabled(true);

  EXPECT_CALL(job_creation_handler_, OnJobCreation(testing::_))
      .WillOnce(service_.SendJobOKAsync(response));

  FetchTestResult result = FetchSync(
      /*should_fetch_policies=*/true,
      UserCloudManagementStatusFetcher::Caller::kProfileManagementDisclaimer);

  ASSERT_TRUE(result.status.has_value());
  histogram_tester_.ExpectUniqueSample(
      "Enterprise.UserCloudManagementStatusFetcher."
      "ProfileManagementDisclaimer.Result",
      UserCloudManagementStatusFetchResult::kSuccess, 1);
  histogram_tester_.ExpectTotalCount(
      "Enterprise.UserCloudManagementStatusFetcher."
      "ProfileManagementDisclaimer.Latency",
      1);
  histogram_tester_.ExpectUniqueSample(
      "Enterprise.UserCloudManagementStatusFetcher."
      "ProfileManagementDisclaimer.PolicyParseResult",
      UserCloudPolicyParseResult::kNoPolicyFetchResponse, 1);
  // Nothing is recorded for the other caller.
  histogram_tester_.ExpectTotalCount(kResultHistogram, 0);
  histogram_tester_.ExpectTotalCount(kLatencyHistogram, 0);
  histogram_tester_.ExpectTotalCount(kPolicyParseResultHistogram, 0);
}

class UserCloudManagementStatusFetcherUnsignedInTest
    : public UserCloudManagementStatusFetcherTestBase {
 public:
  UserCloudManagementStatusFetcherUnsignedInTest()
      : UserCloudManagementStatusFetcherTestBase(
            /*sign_in_primary_account=*/false) {}
};

TEST_F(UserCloudManagementStatusFetcherUnsignedInTest,
       FetchSucceedsWithoutPrimaryAccount) {
  ASSERT_FALSE(identity_test_env_.identity_manager()->HasPrimaryAccount(
      signin::ConsentLevel::kSignin));

  enterprise_management::DeviceManagementResponse response;
  auto* status_response =
      response.mutable_user_management_status_and_policies_response();
  status_response->set_is_account_managed(true);
  status_response->set_is_chrome_profile_management_enabled(true);

  EXPECT_CALL(job_creation_handler_, OnJobCreation(testing::_))
      .WillOnce(service_.SendJobOKAsync(response));

  base::test::TestFuture<std::optional<UserManagementStatus>,
                         ProfileSeparationPolicies>
      future;
  UserCloudManagementStatusFetcher::FetchStatusAndPolicies(
      kTestCaller, &service_, test_url_loader_factory_.GetSafeWeakWrapper(),
      identity_test_env_.identity_manager(), account_id_,
      /*should_fetch_policies=*/false, future.GetCallback());

  identity_test_env_
      .WaitForAccessTokenRequestIfNecessaryAndRespondWithTokenForConsumerId(
          kTestAccessToken, base::Time::Now() + base::Hours(1),
          signin::OAuthConsumerId::kUserCloudManagementStatusFetcher);

  ASSERT_TRUE(future.Wait());
  auto [status, policies] = future.Take();
  ASSERT_TRUE(status.has_value());
  EXPECT_TRUE(status->is_account_managed);
  EXPECT_TRUE(status->is_chrome_profile_management_enabled);
  EXPECT_TRUE(policies.Empty());
  histogram_tester_.ExpectUniqueSample(
      "Signin.AccessTokenFetch.Success",
      signin::OAuthConsumerId::kUserCloudManagementStatusFetcher, 1);
  histogram_tester_.ExpectUniqueSample(
      kResultHistogram, UserCloudManagementStatusFetchResult::kSuccess, 1);
}

}  // namespace

}  // namespace policy
