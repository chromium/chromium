// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/policy/core/browser/cloud/user_cloud_management_status_fetcher.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/base64.h"
#include "base/command_line.h"
#include "base/containers/span.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/memory/scoped_refptr.h"
#include "base/strings/string_view_util.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/gtest_util.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_command_line.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/test/test_simple_task_runner.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "components/policy/core/browser/signin/profile_separation_policies.h"
#include "components/policy/core/common/cloud/cloud_policy_constants.h"
#include "components/policy/core/common/cloud/device_management_service.h"
#include "components/policy/core/common/cloud/mock_device_management_service.h"
#include "components/policy/core/common/cloud/test/policy_builder.h"
#include "components/policy/core/common/features.h"
#include "components/policy/core/common/policy_switches.h"
#include "components/policy/proto/cloud_policy.pb.h"
#include "components/policy/proto/device_management_backend.pb.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/base/oauth_consumer_id.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/signin/public/identity_manager/identity_test_utils.h"
#include "crypto/keypair.h"
#include "crypto/sign.h"
#include "google_apis/gaia/core_account_id.h"
#include "google_apis/gaia/gaia_id.h"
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
constexpr char kKeySignatureVerificationHistogram[] =
    "Enterprise.KeySignatureVerification";
constexpr char kPolicyUserVerificationHistogram[] =
    "Enterprise.PolicyUserVerification";

struct FetchTestResult {
  std::optional<UserManagementStatus> status;
  ProfileSeparationPolicies policies;
};

void PopulateTestProfileSeparationPolicies(
    enterprise_management::CloudPolicySettings& settings) {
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
}

void ExpectPopulatedProfileSeparationPolicies(
    const ProfileSeparationPolicies& policies) {
#if !BUILDFLAG(IS_CHROMEOS) && !BUILDFLAG(IS_IOS)
  EXPECT_EQ(policies.profile_separation_settings(),
            std::optional<int>(ProfileSeparationSettings::ENFORCED));
#endif
#if !BUILDFLAG(IS_CHROMEOS)
  EXPECT_EQ(
      policies.profile_separation_data_migration_settings(),
      std::optional<int>(ProfileSeparationDataMigrationSettings::USER_OPT_OUT));
#endif
#if !BUILDFLAG(IS_IOS)
  EXPECT_EQ(policies.managed_accounts_signin_restrictions(),
            std::optional<std::string>("strict"));
#endif
}

enterprise_management::DeviceManagementResponse MakeStatusResponse(
    bool is_account_managed = true,
    bool is_chrome_profile_management_enabled = true,
    std::optional<enterprise_management::PolicyFetchResponse>
        policy_fetch_response = std::nullopt) {
  enterprise_management::DeviceManagementResponse response;
  auto* status_response =
      response.mutable_user_management_status_and_policies_response();
  status_response->set_is_account_managed(is_account_managed);
  status_response->set_is_chrome_profile_management_enabled(
      is_chrome_profile_management_enabled);
  if (policy_fetch_response.has_value()) {
    *status_response->mutable_policy_fetch_response() =
        std::move(*policy_fetch_response);
  }
  return response;
}

std::unique_ptr<UserPolicyBuilder> CreateSignedPolicyBuilder(
    const AccountInfo& account_info,
    bool populate_policies = true) {
  auto builder = std::make_unique<UserPolicyBuilder>();
  builder->SetDefaultNewSigningKey();
  builder->UnsetSigningKey();
  builder->SetSignatureType(
      enterprise_management::PolicyFetchRequest::SHA256_RSA);
  auto& policy_data = builder->policy_data();
  policy_data.set_policy_type(dm_protocol::GetChromeUserPolicyType());
  policy_data.set_username(account_info.GetEmail());
  policy_data.set_gaia_id(account_info.GetGaiaId().ToString());
  policy_data.clear_request_token();
  policy_data.set_device_id("");
  policy_data.clear_settings_entity_id();
  if (populate_policies) {
    PopulateTestProfileSeparationPolicies(builder->payload());
  }
  return builder;
}

enterprise_management::PolicyFetchResponse BuildSignedPolicyFetchResponse(
    UserPolicyBuilder& builder) {
  builder.Build();
  enterprise_management::PolicyFetchResponse policy_fetch_response =
      builder.policy();
  policy_fetch_response
      .clear_new_public_key_verification_signature_deprecated();
  return policy_fetch_response;
}

void SetCustomVerificationKey(
    base::test::ScopedCommandLine& scoped_command_line,
    const crypto::keypair::PrivateKey& verification_key) {
  base::CommandLine* command_line = scoped_command_line.GetProcessCommandLine();
  command_line->RemoveSwitch(switches::kPolicyVerificationKey);
  command_line->AppendSwitchASCII(
      switches::kPolicyVerificationKey,
      base::Base64Encode(verification_key.ToSubjectPublicKeyInfo()));
}

void SignCustomKeyVerificationData(
    enterprise_management::PolicyFetchResponse& policy_fetch_response,
    const crypto::keypair::PrivateKey& verification_key,
    const std::string& domain,
    std::optional<int32_t> key_version) {
  enterprise_management::PublicKeyVerificationData verification_data;
  verification_data.set_new_public_key(policy_fetch_response.new_public_key());
  verification_data.set_domain(domain);
  if (key_version.has_value()) {
    verification_data.set_new_public_key_version(*key_version);
  }
  std::string serialized_verification_data;
  ASSERT_TRUE(
      verification_data.SerializeToString(&serialized_verification_data));
  const std::vector<uint8_t> signature =
      crypto::sign::Sign(crypto::sign::RSA_PKCS1_SHA256, verification_key,
                         base::as_byte_span(serialized_verification_data));
  policy_fetch_response.set_new_public_key_verification_data(
      serialized_verification_data);
  policy_fetch_response.set_new_public_key_verification_data_signature(
      base::as_string_view(signature));
}

class UserCloudManagementStatusFetcherTestBase : public testing::Test {
 public:
  explicit UserCloudManagementStatusFetcherTestBase(
      bool sign_in_primary_account = true)
      : task_environment_(base::test::TaskEnvironment::TimeSource::MOCK_TIME),
        account_info_(
            sign_in_primary_account
                ? identity_test_env_.MakePrimaryAccountAvailable(
                      kTestEmail,
                      signin::ConsentLevel::kSignin)
                : identity_test_env_.MakeAccountAvailable(kTestEmail)),
        account_id_(account_info_.GetAccountId()) {
    scoped_command_line_.GetProcessCommandLine()->AppendSwitchASCII(
        switches::kPolicyVerificationKey,
        PolicyBuilder::GetEncodedPolicyVerificationKey());
    scoped_feature_list_.InitAndEnableFeature(
        policy::features::kMigrateSecureConnectApiToDmServer);
    service_.ScheduleInitialization(0);
    task_environment_.FastForwardBy(base::TimeDelta());
  }

  // Creates a caller-owned fetcher, to be started with `Start()`.
  std::unique_ptr<UserCloudManagementStatusFetcher> CreateFetcher(
      bool should_fetch_policies) {
    return std::make_unique<UserCloudManagementStatusFetcher>(
        kTestCaller, &service_, test_url_loader_factory_.GetSafeWeakWrapper(),
        should_fetch_policies);
  }

  FetchTestResult FetchSync(
      bool should_fetch_policies,
      UserCloudManagementStatusFetcher::Caller caller = kTestCaller,
      std::optional<CoreAccountId> account_id = std::nullopt) {
    base::test::TestFuture<std::optional<UserManagementStatus>,
                           ProfileSeparationPolicies>
        future;
    UserCloudManagementStatusFetcher::FetchStatusAndPolicies(
        caller, &service_, test_url_loader_factory_.GetSafeWeakWrapper(),
        identity_test_env_.identity_manager(), account_id.value_or(account_id_),
        should_fetch_policies, future.GetCallback());
    RespondWithAccessToken();
    EXPECT_TRUE(future.Wait());
    auto [status, policies] = future.Take();
    return FetchTestResult{std::move(status), std::move(policies)};
  }

  FetchTestResult FetchWithPolicyResponse(
      enterprise_management::PolicyFetchResponse policy_fetch_response,
      bool should_fetch_policies = true,
      std::optional<CoreAccountId> account_id = std::nullopt) {
    EXPECT_CALL(job_creation_handler_, OnJobCreation(testing::_))
        .WillOnce(service_.SendJobOKAsync(MakeStatusResponse(
            /*is_account_managed=*/true,
            /*is_chrome_profile_management_enabled=*/true,
            std::move(policy_fetch_response))));
    return FetchSync(should_fetch_policies, kTestCaller, account_id);
  }

  std::unique_ptr<UserCloudManagementStatusFetcher>
  StartFetcherWithPausedValidation(
      scoped_refptr<base::TestSimpleTaskRunner> validation_runner,
      UserCloudManagementStatusFetcher::FetchStatusAndPoliciesCallback
          callback) {
    base::test::TestFuture<DeviceManagementService::JobForTesting> job_future;
    EXPECT_CALL(job_creation_handler_, OnJobCreation(testing::_))
        .WillOnce(
            [&job_future](const DeviceManagementService::JobForTesting& job) {
              job_future.SetValue(job);
            });

    auto fetcher = CreateFetcher(/*should_fetch_policies=*/true);
    fetcher->SetValidationTaskRunnerForTesting(validation_runner);
    fetcher->Start(identity_test_env_.identity_manager(), account_id_,
                   std::move(callback));
    RespondWithAccessToken();
    EXPECT_TRUE(job_future.Wait());
    DeviceManagementService::JobForTesting job = job_future.Take();

    std::unique_ptr<UserPolicyBuilder> builder =
        CreateSignedPolicyBuilder(account_info_);
    service_.SendJobOKNow(
        &job, MakeStatusResponse(/*is_account_managed=*/true,
                                 /*is_chrome_profile_management_enabled=*/true,
                                 BuildSignedPolicyFetchResponse(*builder)));
    EXPECT_TRUE(validation_runner->HasPendingTask());
    return fetcher;
  }

  void FlushValidationRunner(
      scoped_refptr<base::TestSimpleTaskRunner> validation_runner) {
    validation_runner->RunPendingTasks();
    base::test::TestFuture<void> barrier;
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, barrier.GetCallback());
    ASSERT_TRUE(barrier.Wait());
  }

  void RespondWithAccessToken() {
    identity_test_env_.WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
        kTestAccessToken, base::Time::Now() + base::Hours(1));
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

  void ExpectSuccessWithPolicies(
      const std::optional<UserManagementStatus>& status,
      const ProfileSeparationPolicies& policies) {
    ASSERT_TRUE(status.has_value());
    EXPECT_TRUE(status->is_account_managed);
    EXPECT_TRUE(status->is_chrome_profile_management_enabled);
    ExpectPopulatedProfileSeparationPolicies(policies);
    ExpectSuccessWithPolicyParseResult(UserCloudPolicyParseResult::kSuccess);
  }

 protected:
  base::HistogramTester histogram_tester_;
  base::test::ScopedCommandLine scoped_command_line_;
  base::test::TaskEnvironment task_environment_;
  base::test::ScopedFeatureList scoped_feature_list_;
  signin::IdentityTestEnvironment identity_test_env_;
  network::TestURLLoaderFactory test_url_loader_factory_;
  testing::StrictMock<MockJobCreationHandler> job_creation_handler_;
  FakeDeviceManagementService service_{&job_creation_handler_};
  AccountInfo account_info_;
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

  std::unique_ptr<UserCloudManagementStatusFetcher> CreateFetcher() {
    return UserCloudManagementStatusFetcherTestBase::CreateFetcher(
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

  base::test::TestFuture<FetchTestResult> future;
  Fetch(future.GetCallback());

  RespondWithAccessToken();

  ASSERT_TRUE(future.Wait());
  const FetchTestResult& result = future.Get();
  EXPECT_FALSE(result.status.has_value());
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

  base::test::TestFuture<FetchTestResult> future;
  Fetch(future.GetCallback());

  RespondWithAccessToken();

  ASSERT_TRUE(future.Wait());
  const FetchTestResult& result = future.Get();
  EXPECT_FALSE(result.status.has_value());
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
  base::test::TestFuture<void> job_created;
  EXPECT_CALL(job_creation_handler_, OnJobCreation(testing::_))
      .WillOnce([&](const DeviceManagementService::JobForTesting&) {
        job_created.SetValue();
      });

  bool callback_called = false;
  auto fetcher = CreateFetcher();
  fetcher->Start(
      identity_test_env_.identity_manager(), account_id_,
      base::BindLambdaForTesting(
          [&](std::optional<UserManagementStatus> status,
              ProfileSeparationPolicies policies) { callback_called = true; }));
  RespondWithAccessToken();
  ASSERT_TRUE(job_created.Wait());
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

  base::test::TestFuture<void> callback_done;
  auto fetcher = CreateFetcher();
  fetcher->Start(
      identity_test_env_.identity_manager(), account_id_,
      base::BindLambdaForTesting([&](std::optional<UserManagementStatus> status,
                                     ProfileSeparationPolicies policies) {
        EXPECT_FALSE(status.has_value());
        // Destroying the fetcher from its own callback must be safe.
        fetcher.reset();
        callback_done.SetValue();
      }));
  RespondWithAccessToken();
  ASSERT_TRUE(callback_done.Wait());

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
  std::unique_ptr<UserPolicyBuilder> builder =
      CreateSignedPolicyBuilder(account_info_);

  FetchTestResult result =
      FetchWithPolicyResponse(BuildSignedPolicyFetchResponse(*builder));

  ExpectSuccessWithPolicies(result.status, result.policies);
  histogram_tester_.ExpectUniqueSample(kKeySignatureVerificationHistogram, 0,
                                       1);
  histogram_tester_.ExpectUniqueSample(kPolicyUserVerificationHistogram, 1, 1);
}

TEST_F(UserCloudManagementStatusFetcherParsingTest,
       PoliciesFetcher_IgnoresRecommendedPolicies) {
  std::unique_ptr<UserPolicyBuilder> builder =
      CreateSignedPolicyBuilder(account_info_, /*populate_policies=*/false);
  enterprise_management::CloudPolicySettings& settings = builder->payload();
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

  FetchTestResult result =
      FetchWithPolicyResponse(BuildSignedPolicyFetchResponse(*builder));

  ASSERT_TRUE(result.status.has_value());
  EXPECT_TRUE(result.policies.Empty());
  ExpectSuccessWithPolicyParseResult(UserCloudPolicyParseResult::kSuccess);
}

TEST_F(UserCloudManagementStatusFetcherParsingTest,
       PoliciesFetcher_EmptyPolicyValueSucceedsWithEmptyPolicies) {
  std::unique_ptr<UserPolicyBuilder> builder =
      CreateSignedPolicyBuilder(account_info_, /*populate_policies=*/false);
  builder->clear_payload();
  builder->policy_data().set_policy_value("");

  FetchTestResult result =
      FetchWithPolicyResponse(BuildSignedPolicyFetchResponse(*builder));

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
  std::unique_ptr<UserPolicyBuilder> builder =
      CreateSignedPolicyBuilder(account_info_, /*populate_policies=*/false);
  builder->clear_payload();
  builder->policy_data().clear_policy_value();

  FetchTestResult result =
      FetchWithPolicyResponse(BuildSignedPolicyFetchResponse(*builder));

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
      UserCloudPolicyParseResult::kValidationBadInitialSignature);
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
  std::unique_ptr<UserPolicyBuilder> builder =
      CreateSignedPolicyBuilder(account_info_, /*populate_policies=*/false);
  builder->clear_payload();
  builder->policy_data().set_policy_value("corrupted_cloud_policy_settings");

  FetchTestResult result =
      FetchWithPolicyResponse(BuildSignedPolicyFetchResponse(*builder));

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

enum class ValidationFailureCase {
  kTamperedSignature,
  kSha1SignatureType,
  kUnsetSignatureType,
  kInvalidKeyVerificationSignature,
  kDeprecatedVerificationSignatureOnly,
  kMissingKeyVersion,
  kNegativeKeyVersion,
  kRealVerificationKeyRejectsTestKey,
  kKeyVerificationDomainMismatch,
  kWrongPolicyType,
  kWrongGaiaId,
  kMissingUsername,
  kMalformedUsernameEmptyLocalPart,
  kMissingGaiaIdWrongUsername,
  kMissingTimestamp,
};

class UserCloudManagementStatusFetcherValidationTest
    : public UserCloudManagementStatusFetcherTestBase,
      public testing::WithParamInterface<ValidationFailureCase> {
 public:
  ValidationFailureCase TestCase() const { return GetParam(); }
};

TEST_P(UserCloudManagementStatusFetcherValidationTest, RejectsInvalidPolicy) {
  base::test::ScopedCommandLine custom_command_line;
  std::unique_ptr<UserPolicyBuilder> builder =
      CreateSignedPolicyBuilder(account_info_);
  enterprise_management::PolicyFetchResponse policy_fetch_response;
  UserCloudPolicyParseResult expected_result =
      UserCloudPolicyParseResult::kValidationBadKeyVerificationSignature;
  bool needs_build = true;

  auto sign_with_custom_key =
      [&custom_command_line, &builder, &policy_fetch_response, &needs_build](
          const std::string& domain, std::optional<int32_t> key_version) {
        const crypto::keypair::PrivateKey verification_key =
            PolicyBuilder::CreateTestSigningKey();
        SetCustomVerificationKey(custom_command_line, verification_key);
        policy_fetch_response = BuildSignedPolicyFetchResponse(*builder);
        needs_build = false;
        ASSERT_NO_FATAL_FAILURE(SignCustomKeyVerificationData(
            policy_fetch_response, verification_key, domain, key_version));
      };

  switch (TestCase()) {
    case ValidationFailureCase::kTamperedSignature:
      policy_fetch_response = BuildSignedPolicyFetchResponse(*builder);
      policy_fetch_response.set_policy_data_signature("tampered_signature");
      needs_build = false;
      expected_result =
          UserCloudPolicyParseResult::kValidationBadInitialSignature;
      break;
    case ValidationFailureCase::kSha1SignatureType:
      builder->SetSignatureType(
          enterprise_management::PolicyFetchRequest::SHA1_RSA);
      expected_result =
          UserCloudPolicyParseResult::kValidationBadInitialSignature;
      break;
    case ValidationFailureCase::kUnsetSignatureType:
      builder->SetSignatureType(
          enterprise_management::PolicyFetchRequest::SHA1_RSA);
      policy_fetch_response = BuildSignedPolicyFetchResponse(*builder);
      policy_fetch_response.clear_policy_data_signature_type();
      needs_build = false;
      expected_result =
          UserCloudPolicyParseResult::kValidationBadInitialSignature;
      break;
    case ValidationFailureCase::kInvalidKeyVerificationSignature:
      policy_fetch_response = BuildSignedPolicyFetchResponse(*builder);
      policy_fetch_response.set_new_public_key_verification_data_signature(
          "tampered_key_verification_signature");
      needs_build = false;
      break;
    case ValidationFailureCase::kDeprecatedVerificationSignatureOnly:
      builder->Build();
      policy_fetch_response = builder->policy();
      ASSERT_TRUE(policy_fetch_response
                      .has_new_public_key_verification_signature_deprecated());
      policy_fetch_response.clear_new_public_key_verification_data();
      policy_fetch_response.clear_new_public_key_verification_data_signature();
      needs_build = false;
      break;
    case ValidationFailureCase::kMissingKeyVersion:
      ASSERT_NO_FATAL_FAILURE(
          sign_with_custom_key(PolicyBuilder::kFakeDomain, std::nullopt));
      break;
    case ValidationFailureCase::kNegativeKeyVersion:
      ASSERT_NO_FATAL_FAILURE(
          sign_with_custom_key(PolicyBuilder::kFakeDomain, -1));
      break;
    case ValidationFailureCase::kRealVerificationKeyRejectsTestKey:
      custom_command_line.GetProcessCommandLine()->RemoveSwitch(
          switches::kPolicyVerificationKey);
      break;
    case ValidationFailureCase::kKeyVerificationDomainMismatch:
      builder->policy_data().set_username("test@other-domain.com");
      break;
    case ValidationFailureCase::kWrongPolicyType:
      builder->policy_data().set_policy_type(
          dm_protocol::kChromeMachineLevelUserCloudPolicyType);
      expected_result = UserCloudPolicyParseResult::kValidationWrongPolicyType;
      break;
    case ValidationFailureCase::kWrongGaiaId:
      builder->policy_data().set_username("other@example.com");
      builder->policy_data().set_gaia_id("9999999999");
      expected_result = UserCloudPolicyParseResult::kValidationBadUser;
      break;
    case ValidationFailureCase::kMissingUsername:
      builder->policy_data().clear_username();
      ASSERT_NO_FATAL_FAILURE(sign_with_custom_key("", 1));
      expected_result = UserCloudPolicyParseResult::kValidationBadUser;
      break;
    case ValidationFailureCase::kMalformedUsernameEmptyLocalPart:
      builder->policy_data().set_username("@example.com");
      expected_result = UserCloudPolicyParseResult::kValidationBadUser;
      break;
    case ValidationFailureCase::kMissingGaiaIdWrongUsername:
      builder->policy_data().clear_gaia_id();
      builder->policy_data().set_username("other@example.com");
      expected_result = UserCloudPolicyParseResult::kValidationBadUser;
      break;
    case ValidationFailureCase::kMissingTimestamp:
      builder->policy_data().clear_timestamp();
      expected_result = UserCloudPolicyParseResult::kValidationBadTimestamp;
      break;
  }

  if (needs_build) {
    policy_fetch_response = BuildSignedPolicyFetchResponse(*builder);
  }
  FetchTestResult result =
      FetchWithPolicyResponse(std::move(policy_fetch_response));

  ASSERT_TRUE(result.status.has_value());
  EXPECT_TRUE(result.status->is_account_managed);
  EXPECT_TRUE(result.policies.Empty());
  ExpectSuccessWithPolicyParseResult(expected_result);
}

INSTANTIATE_TEST_SUITE_P(
    All,
    UserCloudManagementStatusFetcherValidationTest,
    testing::Values(ValidationFailureCase::kTamperedSignature,
                    ValidationFailureCase::kSha1SignatureType,
                    ValidationFailureCase::kUnsetSignatureType,
                    ValidationFailureCase::kInvalidKeyVerificationSignature,
                    ValidationFailureCase::kDeprecatedVerificationSignatureOnly,
                    ValidationFailureCase::kMissingKeyVersion,
                    ValidationFailureCase::kNegativeKeyVersion,
                    ValidationFailureCase::kRealVerificationKeyRejectsTestKey,
                    ValidationFailureCase::kKeyVerificationDomainMismatch,
                    ValidationFailureCase::kWrongPolicyType,
                    ValidationFailureCase::kWrongGaiaId,
                    ValidationFailureCase::kMissingUsername,
                    ValidationFailureCase::kMalformedUsernameEmptyLocalPart,
                    ValidationFailureCase::kMissingGaiaIdWrongUsername,
                    ValidationFailureCase::kMissingTimestamp));

TEST_F(UserCloudManagementStatusFetcherParsingTest,
       PoliciesFetcher_ZeroKeyVersionInVerificationDataAccepted) {
  base::test::ScopedCommandLine custom_command_line;
  const crypto::keypair::PrivateKey verification_key =
      PolicyBuilder::CreateTestSigningKey();
  SetCustomVerificationKey(custom_command_line, verification_key);

  std::unique_ptr<UserPolicyBuilder> builder =
      CreateSignedPolicyBuilder(account_info_);
  enterprise_management::PolicyFetchResponse policy_fetch_response =
      BuildSignedPolicyFetchResponse(*builder);
  ASSERT_NO_FATAL_FAILURE(SignCustomKeyVerificationData(
      policy_fetch_response, verification_key, PolicyBuilder::kFakeDomain, 0));

  FetchTestResult result =
      FetchWithPolicyResponse(std::move(policy_fetch_response));

  ExpectSuccessWithPolicies(result.status, result.policies);
}

TEST_F(UserCloudManagementStatusFetcherParsingTest,
       PoliciesFetcher_MissingGaiaIdFallsBackToCanonicalEmail) {
  std::unique_ptr<UserPolicyBuilder> builder =
      CreateSignedPolicyBuilder(account_info_);
  builder->policy_data().clear_gaia_id();
  builder->policy_data().set_username("TEST@EXAMPLE.COM");

  FetchTestResult result =
      FetchWithPolicyResponse(BuildSignedPolicyFetchResponse(*builder));

  ExpectSuccessWithPolicies(result.status, result.policies);
}

TEST_F(UserCloudManagementStatusFetcherParsingTest,
       PoliciesFetcher_DomainAliasSucceedsViaGaiaIdMatch) {
  const AccountInfo alias_account =
      identity_test_env_.MakeAccountAvailable("test@alias.com");
  std::unique_ptr<UserPolicyBuilder> builder =
      CreateSignedPolicyBuilder(account_info_);
  builder->policy_data().set_gaia_id(alias_account.GetGaiaId().ToString());

  FetchTestResult result = FetchWithPolicyResponse(
      BuildSignedPolicyFetchResponse(*builder),
      /*should_fetch_policies=*/true, alias_account.GetAccountId());

  ExpectSuccessWithPolicies(result.status, result.policies);
}

TEST_F(UserCloudManagementStatusFetcherParsingTest,
       PoliciesFetcher_MalformedAccountEmailFailsClosed) {
  std::unique_ptr<UserPolicyBuilder> builder =
      CreateSignedPolicyBuilder(account_info_);
  const enterprise_management::PolicyFetchResponse signed_response =
      BuildSignedPolicyFetchResponse(*builder);

  for (const char* bad_email : {"user@", "no_at_sign"}) {
    SCOPED_TRACE(bad_email);
    base::HistogramTester local_histogram_tester;
    const AccountInfo bad_account =
        identity_test_env_.MakeAccountAvailable(bad_email);
    FetchTestResult result =
        FetchWithPolicyResponse(signed_response, /*should_fetch_policies=*/true,
                                bad_account.GetAccountId());

    ASSERT_TRUE(result.status.has_value());
    EXPECT_TRUE(result.status->is_account_managed);
    EXPECT_TRUE(result.policies.Empty());
    local_histogram_tester.ExpectUniqueSample(
        kResultHistogram, UserCloudManagementStatusFetchResult::kSuccess, 1);
    local_histogram_tester.ExpectUniqueSample(
        kPolicyParseResultHistogram,
        UserCloudPolicyParseResult::kMissingAccountInfo, 1);
  }
}

TEST_F(UserCloudManagementStatusFetcherParsingTest,
       StatusFetcher_IgnoresPolicyFetchResponseWhenNotRequested) {
  enterprise_management::PolicyFetchResponse unsigned_response;
  unsigned_response.set_policy_data("unsigned_data");

  FetchTestResult result = FetchWithPolicyResponse(
      std::move(unsigned_response), /*should_fetch_policies=*/false);

  ASSERT_TRUE(result.status.has_value());
  EXPECT_TRUE(result.status->is_account_managed);
  EXPECT_TRUE(result.policies.Empty());
  histogram_tester_.ExpectUniqueSample(
      kResultHistogram, UserCloudManagementStatusFetchResult::kSuccess, 1);
  histogram_tester_.ExpectTotalCount(kPolicyParseResultHistogram, 0);
  histogram_tester_.ExpectTotalCount(kKeySignatureVerificationHistogram, 0);
  histogram_tester_.ExpectTotalCount(kPolicyUserVerificationHistogram, 0);
}

TEST_F(UserCloudManagementStatusFetcherParsingTest,
       PoliciesFetcher_WaitsForRefreshTokenAndCapturesAccountInfo) {
  const AccountInfo delayed_account = identity_test_env_.MakeAccountAvailable(
      identity_test_env_.CreateAccountAvailabilityOptionsBuilder()
          .WithoutRefreshToken()
          .Build("delayed@example.com"));
  std::unique_ptr<UserPolicyBuilder> builder =
      CreateSignedPolicyBuilder(delayed_account);

  EXPECT_CALL(job_creation_handler_, OnJobCreation(testing::_))
      .WillOnce(service_.SendJobOKAsync(MakeStatusResponse(
          /*is_account_managed=*/true,
          /*is_chrome_profile_management_enabled=*/true,
          BuildSignedPolicyFetchResponse(*builder))));

  base::test::TestFuture<std::optional<UserManagementStatus>,
                         ProfileSeparationPolicies>
      future;
  UserCloudManagementStatusFetcher::FetchStatusAndPolicies(
      kTestCaller, &service_, test_url_loader_factory_.GetSafeWeakWrapper(),
      identity_test_env_.identity_manager(), delayed_account.GetAccountId(),
      /*should_fetch_policies=*/true, future.GetCallback());

  identity_test_env_.SetRefreshTokenForAccount(delayed_account.GetAccountId());
  RespondWithAccessToken();

  ASSERT_TRUE(future.Wait());
  auto [status, policies] = future.Take();
  ExpectSuccessWithPolicies(status, policies);
}

TEST_F(UserCloudManagementStatusFetcherParsingTest,
       DestroyedDuringPolicyValidation_CallbackNeverRuns) {
  auto validation_runner = base::MakeRefCounted<base::TestSimpleTaskRunner>();
  bool callback_called = false;
  std::unique_ptr<UserCloudManagementStatusFetcher> fetcher =
      StartFetcherWithPausedValidation(
          validation_runner,
          base::BindLambdaForTesting(
              [&callback_called](std::optional<UserManagementStatus> status,
                                 ProfileSeparationPolicies policies) {
                callback_called = true;
              }));

  fetcher.reset();
  ASSERT_NO_FATAL_FAILURE(FlushValidationRunner(validation_runner));

  EXPECT_FALSE(callback_called);
  histogram_tester_.ExpectUniqueSample(
      kResultHistogram, UserCloudManagementStatusFetchResult::kCancelled, 1);
  histogram_tester_.ExpectTotalCount(kPolicyParseResultHistogram, 0);
  histogram_tester_.ExpectTotalCount(kLatencyHistogram, 0);
}

TEST_F(UserCloudManagementStatusFetcherParsingTest,
       TimeoutDuringPolicyValidation_RecordsTimeoutWithoutPolicyParseResult) {
  auto validation_runner = base::MakeRefCounted<base::TestSimpleTaskRunner>();
  int callback_count = 0;
  std::optional<UserManagementStatus> result_status;
  ProfileSeparationPolicies result_policies;
  std::unique_ptr<UserCloudManagementStatusFetcher> fetcher =
      StartFetcherWithPausedValidation(
          validation_runner,
          base::BindLambdaForTesting(
              [&callback_count, &result_status, &result_policies](
                  std::optional<UserManagementStatus> status,
                  ProfileSeparationPolicies policies) {
                ++callback_count;
                result_status = std::move(status);
                result_policies = std::move(policies);
              }));

  task_environment_.FastForwardBy(base::Seconds(11));
  EXPECT_EQ(callback_count, 1);
  EXPECT_FALSE(result_status.has_value());
  EXPECT_TRUE(result_policies.Empty());

  ASSERT_NO_FATAL_FAILURE(FlushValidationRunner(validation_runner));

  EXPECT_EQ(callback_count, 1);
  fetcher.reset();
  histogram_tester_.ExpectUniqueSample(
      kResultHistogram, UserCloudManagementStatusFetchResult::kTimeout, 1);
  histogram_tester_.ExpectTotalCount(kPolicyParseResultHistogram, 0);
  histogram_tester_.ExpectTotalCount(kLatencyHistogram, 0);
}

TEST_F(
    UserCloudManagementStatusFetcherParsingTest,
    IdentityManagerShutdownDuringAccessTokenFetch_FailsCleanlyWithoutDangling) {
  auto local_identity_env = std::make_unique<signin::IdentityTestEnvironment>();
  const AccountInfo local_account = local_identity_env->MakeAccountAvailable(
      local_identity_env->CreateAccountAvailabilityOptionsBuilder()
          .WithoutRefreshToken()
          .Build(kTestEmail));

  base::test::TestFuture<std::optional<UserManagementStatus>,
                         ProfileSeparationPolicies>
      future;
  UserCloudManagementStatusFetcher::FetchStatusAndPolicies(
      kTestCaller, &service_, test_url_loader_factory_.GetSafeWeakWrapper(),
      local_identity_env->identity_manager(), local_account.GetAccountId(),
      /*should_fetch_policies=*/true, future.GetCallback());

  // Destroying `IdentityTestEnvironment` triggers `IdentityManager::Shutdown()`
  // while `AccessTokenFetcher` is waiting for the refresh token, exercising
  // `OnIdentityManagerShutdown()` reentrant cleanup.
  local_identity_env.reset();

  ASSERT_TRUE(future.Wait());
  auto [status, policies] = future.Take();
  EXPECT_FALSE(status.has_value());
  EXPECT_TRUE(policies.Empty());
  histogram_tester_.ExpectUniqueSample(
      kResultHistogram, UserCloudManagementStatusFetchResult::kAccessTokenError,
      1);
}

TEST_F(UserCloudManagementStatusFetcherParsingTest,
       IdentityManagerShutdownDuringDMServerRequest_SucceedsWithoutDangling) {
  auto local_identity_env = std::make_unique<signin::IdentityTestEnvironment>();
  const AccountInfo local_account =
      local_identity_env->MakeAccountAvailable(kTestEmail);

  base::test::TestFuture<DeviceManagementService::JobForTesting> job_future;
  EXPECT_CALL(job_creation_handler_, OnJobCreation(testing::_))
      .WillOnce(
          [&job_future](const DeviceManagementService::JobForTesting& job) {
            job_future.SetValue(job);
          });

  base::test::TestFuture<std::optional<UserManagementStatus>,
                         ProfileSeparationPolicies>
      future;
  UserCloudManagementStatusFetcher::FetchStatusAndPolicies(
      kTestCaller, &service_, test_url_loader_factory_.GetSafeWeakWrapper(),
      local_identity_env->identity_manager(), local_account.GetAccountId(),
      /*should_fetch_policies=*/true, future.GetCallback());

  local_identity_env->WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
      kTestAccessToken, base::Time::Now() + base::Hours(1));
  ASSERT_TRUE(job_future.Wait());
  DeviceManagementService::JobForTesting job = job_future.Take();

  // Destroy `IdentityManager` while the DMServer job is pending.
  local_identity_env.reset();

  std::unique_ptr<UserPolicyBuilder> builder =
      CreateSignedPolicyBuilder(local_account);
  service_.SendJobOKNow(
      &job, MakeStatusResponse(/*is_account_managed=*/true,
                               /*is_chrome_profile_management_enabled=*/true,
                               BuildSignedPolicyFetchResponse(*builder)));

  ASSERT_TRUE(future.Wait());
  auto [status, policies] = future.Take();
  ExpectSuccessWithPolicies(status, policies);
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
