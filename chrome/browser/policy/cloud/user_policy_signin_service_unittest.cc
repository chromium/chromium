// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <utility>

#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/mock_callback.h"
#include "base/test/scoped_command_line.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/enterprise/groups/enterprise_groups_handler_factory.h"
#include "chrome/browser/enterprise/remote_commands/user_remote_commands_service_factory.h"
#include "chrome/browser/policy/chrome_browser_policy_connector.h"
#include "chrome/browser/policy/cloud/user_policy_signin_service_factory.h"
#include "chrome/browser/policy/device_management_service_configuration.h"
#include "chrome/browser/prefs/browser_prefs.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_attributes_entry.h"
#include "chrome/browser/profiles/profile_attributes_init_params.h"
#include "chrome/browser/profiles/profile_attributes_storage.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/signin/chrome_signin_client_factory.h"
#include "chrome/browser/signin/identity_test_environment_profile_adaptor.h"
#include "chrome/browser/signin/signin_util.h"
#include "chrome/browser/signin/test_signin_client_builder.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/base/testing_profile_manager.h"
#include "components/account_id/account_id.h"
#include "components/enterprise/browser/groups/enterprise_groups_handler.h"
#include "components/enterprise/browser/groups/groups_features.h"
#include "components/policy/core/browser/browser_policy_connector.h"
#include "components/policy/core/common/cloud/cloud_external_data_manager.h"
#include "components/policy/core/common/cloud/cloud_policy_constants.h"
#include "components/policy/core/common/cloud/cloud_policy_core.h"
#include "components/policy/core/common/cloud/cloud_policy_refresh_scheduler.h"
#include "components/policy/core/common/cloud/mock_device_management_service.h"
#include "components/policy/core/common/cloud/mock_user_cloud_policy_store.h"
#include "components/policy/core/common/cloud/test/policy_builder.h"
#include "components/policy/core/common/cloud/user_cloud_policy_manager.h"
#include "components/policy/core/common/cloud/user_cloud_policy_store.h"
#include "components/policy/core/common/features.h"
#include "components/policy/core/common/policy_pref_names.h"
#include "components/policy/core/common/policy_switches.h"
#include "components/policy/core/common/schema_registry.h"
#include "components/prefs/pref_service.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/sync_preferences/testing_pref_service_syncable.h"
#include "content/public/browser/browser_context.h"
#include "content/public/test/browser_task_environment.h"
#include "extensions/buildflags/buildflags.h"
#include "google_apis/gaia/gaia_constants.h"
#include "google_apis/gaia/gaia_urls.h"
#include "google_apis/gaia/google_service_auth_error.h"
#include "net/base/net_errors.h"
#include "net/http/http_status_code.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "services/network/public/cpp/weak_wrapper_shared_url_loader_factory.h"
#include "services/network/test/test_network_connection_tracker.h"
#include "services/network/test/test_url_loader_factory.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(IS_ANDROID)
#include "chrome/browser/policy/cloud/user_policy_signin_service_mobile.h"
#include "components/signin/public/base/signin_prefs.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "google_apis/gaia/gaia_id.h"
#else
#include "chrome/browser/policy/cloud/user_policy_signin_service.h"
#endif

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
#include "chrome/browser/enterprise/util/managed_browser_utils.h"
#include "components/device_signals/core/browser/pref_names.h"
#include "components/signin/public/base/signin_metrics.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/primary_account_mutator.h"
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

namespace em = enterprise_management;

using testing::_;
using testing::AnyNumber;
using testing::DoAll;
using testing::Mock;
using testing::Return;
using testing::SaveArg;

namespace policy {

namespace {

constexpr char kTestUser[] = "testuser@test.com";

constexpr char kHostedDomainResponse[] = R"(
    {
      "hd": "test.com"
    })";

std::unique_ptr<UserCloudPolicyManager> BuildCloudPolicyManager() {
  auto store = std::make_unique<MockUserCloudPolicyStore>(
      dm_protocol::GetChromeUserPolicyType());
  EXPECT_CALL(*store, Load()).Times(AnyNumber());

  std::unique_ptr<MockUserCloudPolicyStore> extension_install_store;
#if BUILDFLAG(ENABLE_EXTENSIONS)
  extension_install_store = std::make_unique<MockUserCloudPolicyStore>(
      dm_protocol::kChromeExtensionInstallUserCloudPolicyType);
  EXPECT_CALL(*extension_install_store, Load()).Times(AnyNumber());
#endif

  return std::make_unique<UserCloudPolicyManager>(
      std::move(store), std::move(extension_install_store), base::FilePath(),
      /*cloud_external_data_manager=*/nullptr,
      base::SingleThreadTaskRunner::GetCurrentDefault(),
      network::TestNetworkConnectionTracker::CreateGetter());
}

class UserPolicySigninServiceTest : public testing::Test {
 public:
  UserPolicySigninServiceTest()
      : task_environment_(content::BrowserTaskEnvironment::IO_MAINLOOP),
        test_account_id_(AccountId::FromUserEmailGaiaId(
            kTestUser,
            signin::GetTestGaiaIdForEmail(kTestUser))),
        register_completed_(false) {
    scoped_feature_list_.InitWithFeatures(
        {enterprise_commands::kUserRemoteCommands,
         enterprise_groups::kEnterpriseGroupsExperiments},
        {});
  }

  MOCK_METHOD1(OnPolicyRefresh, void(bool));

  void OnRegisterCompleted(
      const std::string& dm_token,
      const std::string& client_id,
      const std::vector<std::string>& user_affiliation_ids) {
    register_completed_ = true;
    dm_token_ = dm_token;
    client_id_ = client_id;
    user_affiliation_ids_ = user_affiliation_ids;
  }

  void SigninToChrome() {
    identity_test_env()->MakePrimaryAccountAvailable(
        kTestUser, signin::ConsentLevel::kSignin);
  }

  void RegisterPolicyClientWithCallback(UserPolicySigninService* service) {
    UserPolicySigninServiceBase::PolicyRegistrationCallback callback =
        base::BindOnce(&UserPolicySigninServiceTest::OnRegisterCompleted,
                       base::Unretained(this));
    AccountInfo account_info =
        identity_test_env()
            ->identity_manager()
            ->FindExtendedAccountInfoByEmailAddress(kTestUser);

    CHECK(!account_info.IsEmpty());
    service->RegisterForPolicyWithAccountId(
        kTestUser, account_info.GetAccountId(),
        /*is_registration_for_management_consistency_check=*/false,
        std::move(callback));
    ASSERT_TRUE(IsRequestActive());
  }

  void SetUp() override {
    device_management_service_.ScheduleInitialization(0);
    base::RunLoop().RunUntilIdle();

    UserPolicySigninServiceFactory::SetDeviceManagementServiceForTesting(
        &device_management_service_);

    TestingBrowserProcess::GetGlobal()->SetSharedURLLoaderFactory(
        test_url_loader_factory_.GetSafeWeakWrapper());

    g_browser_process->browser_policy_connector()->Init(
        TestingBrowserProcess::GetGlobal()->local_state(),
        test_url_loader_factory_.GetSafeWeakWrapper());

    // Create a testing profile with cloud-policy-on-signin enabled, and bring
    // up a UserCloudPolicyManager with a MockUserCloudPolicyStore.
    std::unique_ptr<sync_preferences::TestingPrefServiceSyncable> prefs(
        new sync_preferences::TestingPrefServiceSyncable());
    RegisterUserProfilePrefs(prefs->registry());

    TestingProfile::Builder builder;
    builder.SetPrefService(
        std::unique_ptr<sync_preferences::PrefServiceSyncable>(
            std::move(prefs)));
    builder.AddTestingFactory(
        ChromeSigninClientFactory::GetInstance(),
        base::BindRepeating(&signin::BuildTestSigninClient));
    builder.SetUserCloudPolicyManager(BuildCloudPolicyManager());
    profile_ = IdentityTestEnvironmentProfileAdaptor::
        CreateProfileForIdentityTestEnvironment(builder);

    UserPolicySigninServiceFactory::GetForProfile(profile_.get())
        ->set_profile_can_be_managed_for_testing(true);
    identity_test_env_adaptor_ =
        std::make_unique<IdentityTestEnvironmentProfileAdaptor>(profile_.get());
    enterprise_groups_profile_handler_ =
        enterprise_groups::EnterpriseGroupsProfileHandlerFactory::GetForProfile(
            profile_.get());

    manager_ = profile_->GetUserCloudPolicyManager();
    DCHECK(manager_);
    manager_->Init(&schema_registry_);
    mock_store_ =
        static_cast<MockUserCloudPolicyStore*>(manager_->core()->store());
    DCHECK(mock_store_);
    AddProfile();

    Mock::VerifyAndClearExpectations(mock_store_);
  }

  void TearDown() override {
    UserPolicySigninServiceFactory::SetDeviceManagementServiceForTesting(NULL);

    // Free the profile before we clear out the browser prefs.
    enterprise_groups_profile_handler_ = nullptr;
    identity_test_env_adaptor_.reset();
    profile_.reset();
    base::RunLoop run_loop;
    run_loop.RunUntilIdle();
  }

  virtual void AddProfile() {
    // For this test, the user should not be signed in yet.
    DCHECK(!identity_test_env()->identity_manager()->HasPrimaryAccount(
        signin::ConsentLevel::kSignin));

    // Initializing UserPolicySigninService while the user is not signed in
    // should result in the store being cleared to remove any lingering policy.
    EXPECT_CALL(*mock_store_, Clear());

    // Let the SigninService know that the profile has been created.
    UserPolicySigninServiceFactory::GetForProfile(profile_.get())
        ->OnProfileReady(profile_.get());
  }

  bool IsRequestActive() {
    if (identity_test_env()->IsAccessTokenRequestPending()) {
      return true;
    }
    return test_url_loader_factory_.NumPending() > 0;
  }

  void MakeOAuthTokenFetchSucceed() {
    ASSERT_TRUE(IsRequestActive());
    identity_test_env()
        ->WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
            "access_token", base::Time::Now());
  }

  void MakeOAuthTokenFetchFail() {
    ASSERT_TRUE(identity_test_env()->IsAccessTokenRequestPending());
    identity_test_env()
        ->WaitForAccessTokenRequestIfNecessaryAndRespondWithError(
            GoogleServiceAuthError::FromServiceError("fail"));
  }

  void ReportHostedDomainStatus(bool is_hosted_domain) {
    ASSERT_TRUE(IsRequestActive());
    ASSERT_TRUE(test_url_loader_factory_.SimulateResponseForPendingRequest(
        GaiaUrls::GetInstance()->oauth_user_info_url().spec(),
        is_hosted_domain ? kHostedDomainResponse : "{}"));
  }

  void TestSuccessfulSignin() {
    UserPolicySigninService* signin_service =
        UserPolicySigninServiceFactory::GetForProfile(profile_.get());
    EXPECT_CALL(*this, OnPolicyRefresh(true)).Times(0);

    SigninToChrome();
    RegisterPolicyClientWithCallback(signin_service);

    // Mimic successful oauth token fetch.
    MakeOAuthTokenFetchSucceed();

    // When the user is from a hosted domain, this should kick off client
    // registration.
    DeviceManagementService::JobConfiguration::JobType job_type =
        DeviceManagementService::JobConfiguration::TYPE_INVALID;
    DeviceManagementService::JobForTesting job;
    EXPECT_CALL(job_creation_handler_, OnJobCreation)
        .WillOnce(DoAll(device_management_service_.CaptureJobType(&job_type),
                        SaveArg<0>(&job)));

    // Now mimic the user being a hosted domain - this should cause a Register()
    // call.
    ReportHostedDomainStatus(true);

    // Should have no more outstanding requests.
    ASSERT_FALSE(IsRequestActive());
    Mock::VerifyAndClearExpectations(this);
    ASSERT_TRUE(job.IsActive());
    EXPECT_EQ(DeviceManagementService::JobConfiguration::TYPE_REGISTRATION,
              job_type);

    std::string expected_dm_token = "dm_token";
    std::string expected_user_affiliation_id = "affiliation_id";
    em::DeviceManagementResponse dm_response;
    auto* register_response = dm_response.mutable_register_response();
    register_response->set_device_management_token(expected_dm_token);
    register_response->set_enrollment_type(
        em::DeviceRegisterResponse::ENTERPRISE);
    register_response->add_user_affiliation_ids(expected_user_affiliation_id);
    device_management_service_.SendJobOKNow(&job, dm_response);

    EXPECT_TRUE(register_completed_);
    EXPECT_EQ(dm_token_, expected_dm_token);
    std::vector<std::string> expected_user_affiliation_ids = {
        expected_user_affiliation_id};
    EXPECT_EQ(user_affiliation_ids_, expected_user_affiliation_ids);
  }

  signin::IdentityTestEnvironment* identity_test_env() {
    return identity_test_env_adaptor_->identity_test_env();
  }

 protected:
  std::unique_ptr<TestingProfile> profile_;
  std::unique_ptr<IdentityTestEnvironmentProfileAdaptor>
      identity_test_env_adaptor_;
  raw_ptr<MockUserCloudPolicyStore, DanglingUntriaged> mock_store_ =
      nullptr;  // Not owned.
  SchemaRegistry schema_registry_;
  raw_ptr<UserCloudPolicyManager, DanglingUntriaged> manager_ =
      nullptr;  // Not owned.
  raw_ptr<EnterpriseGroupsProfileHandler> enterprise_groups_profile_handler_ =
      nullptr;

  // BrowserPolicyConnector and UrlFetcherFactory want to initialize and free
  // various components asynchronously via tasks, so create fake threads here.
  content::BrowserTaskEnvironment task_environment_;

  // Used in conjunction with OnRegisterCompleted() to test client registration
  // callbacks.
  std::string dm_token_;
  std::string client_id_;
  std::vector<std::string> user_affiliation_ids_;

  // AccountId for the test user.
  AccountId test_account_id_;

  // True if OnRegisterCompleted() was called.
  bool register_completed_;

  base::HistogramTester histogram_tester_;

  testing::StrictMock<MockJobCreationHandler> job_creation_handler_;
  FakeDeviceManagementService device_management_service_{
      &job_creation_handler_};

  network::TestURLLoaderFactory test_url_loader_factory_;

  base::test::ScopedFeatureList scoped_feature_list_;
};

class UserPolicySigninServiceSignedInTest : public UserPolicySigninServiceTest {
 public:
  void AddProfile() override {
    // UserCloudPolicyManager should not be initialized.
    ASSERT_FALSE(manager_->core()->service());

    // Set the user as signed in.
    identity_test_env()->SetPrimaryAccount(kTestUser,
                                           signin::ConsentLevel::kSignin);

    // Let the SigninService know that the profile has been created.
    UserPolicySigninServiceFactory::GetForProfile(profile_.get())
        ->OnProfileReady(profile_.get());
  }
};

TEST_F(UserPolicySigninServiceTest, InitWhileSignedOut) {
  // Make sure user is not signed in.
  ASSERT_FALSE(identity_test_env()->identity_manager()->HasPrimaryAccount(
      signin::ConsentLevel::kSignin));

  // UserCloudPolicyManager should not be initialized.
  ASSERT_FALSE(manager_->core()->service());
  EXPECT_FALSE(manager_->ArePoliciesRequired());

  // Enterprise groups handler should not be observing the policy fetching.
  EXPECT_FALSE(enterprise_groups_profile_handler_->IsObserving());
}

// TODO(crbug.com/40831734): Extend the test coverage by merging tests from
// ios/chrome/browser/policy/cloud/user_policy_signin_service_unittest.mm here.

#if !BUILDFLAG(IS_ANDROID)
TEST_F(UserPolicySigninServiceTest, InitRefreshTokenAvailableBeforeSignin) {
  // Make sure user is not signed in.
  ASSERT_FALSE(identity_test_env()->identity_manager()->HasPrimaryAccount(
      signin::ConsentLevel::kSignin));

  // No oauth access token yet, so client registration should be deferred.
  ASSERT_FALSE(IsRequestActive());

  // Make oauth token available.
  identity_test_env()->MakeAccountAvailable(kTestUser);

  // Not signed in yet, so client registration should be deferred.
  ASSERT_FALSE(IsRequestActive());

  // Sign in to Chrome.
  identity_test_env()->SetPrimaryAccount(kTestUser,
                                         signin::ConsentLevel::kSignin);

  // Complete initialization of the store.
  mock_store_->NotifyStoreLoaded();

  // Client registration should be in progress since we now have an oauth token
  // for the authenticated account id.
  EXPECT_EQ(mock_store_->signin_account_id(), test_account_id_);
  ASSERT_TRUE(IsRequestActive());
  EXPECT_TRUE(manager_->ArePoliciesRequired());
}
#endif  // !BUILDFLAG(IS_ANDROID)

// TODO(joaodasilva): these tests rely on issuing the OAuth2 login refresh
// token after signin. Revisit this after figuring how to handle that on
// Android.
#if !BUILDFLAG(IS_ANDROID)

TEST_F(UserPolicySigninServiceSignedInTest, InitWhileSignedIn) {
  // UserCloudPolicyManager should be initialized.
  ASSERT_TRUE(manager_->core()->service());
  ASSERT_TRUE(enterprise_groups_profile_handler_->IsObserving());

  // Complete initialization of the store.
  mock_store_->NotifyStoreLoaded();

  // No oauth access token yet, so client registration should be deferred.
  ASSERT_FALSE(IsRequestActive());

  // Make oauth token available.
  identity_test_env()->SetRefreshTokenForPrimaryAccount();

  // Client registration should be in progress since we now have an oauth token.
  EXPECT_EQ(mock_store_->signin_account_id(), test_account_id_);
  ASSERT_TRUE(IsRequestActive());
  EXPECT_TRUE(manager_->ArePoliciesRequired());
  EXPECT_TRUE(enterprise_groups_profile_handler_->IsObserving());
}

TEST_F(UserPolicySigninServiceSignedInTest, InitWhileSignedInOAuthError) {
  // UserCloudPolicyManager should be initialized.
  ASSERT_TRUE(manager_->core()->service());
  ASSERT_TRUE(enterprise_groups_profile_handler_->IsObserving());

  // Complete initialization of the store.
  mock_store_->NotifyStoreLoaded();

  // No oauth access token yet, so client registration should be deferred.
  ASSERT_FALSE(IsRequestActive());

  // Make oauth token available.
  identity_test_env()->SetRefreshTokenForPrimaryAccount();

  // Client registration should be in progress since we now have an oauth token.
  ASSERT_TRUE(IsRequestActive());

  // Now fail the access token fetch.
  GoogleServiceAuthError error =
      GoogleServiceAuthError::FromInvalidGaiaCredentialsReason(
          GoogleServiceAuthError::InvalidGaiaCredentialsReason::UNKNOWN);
  identity_test_env()->WaitForAccessTokenRequestIfNecessaryAndRespondWithError(
      error);
  ASSERT_FALSE(IsRequestActive());
  EXPECT_TRUE(manager_->ArePoliciesRequired());
  EXPECT_TRUE(enterprise_groups_profile_handler_->IsObserving());
}

TEST_F(UserPolicySigninServiceTest, SignInAfterInit) {
  // UserCloudPolicyManager should not be initialized since there is no
  // signed-in user.
  ASSERT_FALSE(manager_->core()->service());
  ASSERT_FALSE(enterprise_groups_profile_handler_->IsObserving());

  // Now sign in the user.
  identity_test_env()->SetPrimaryAccount(kTestUser,
                                         signin::ConsentLevel::kSignin);

  // Complete initialization of the store.
  mock_store_->NotifyStoreLoaded();

  // Make oauth token available.
  identity_test_env()->SetRefreshTokenForPrimaryAccount();

  // UserCloudPolicyManager should be initialized.
  EXPECT_EQ(mock_store_->signin_account_id(), test_account_id_);
  ASSERT_TRUE(manager_->core()->service());
  EXPECT_TRUE(enterprise_groups_profile_handler_->IsObserving());

  // Client registration should be in progress since we have an oauth token.
  ASSERT_TRUE(IsRequestActive());
  EXPECT_TRUE(manager_->ArePoliciesRequired());
}

TEST_F(UserPolicySigninServiceTest, SignInWithNonEnterpriseUser) {
  // UserCloudPolicyManager should not be initialized since there is no
  // signed-in user.
  ASSERT_FALSE(manager_->core()->service());
  ASSERT_FALSE(enterprise_groups_profile_handler_->IsObserving());

  // Now sign in a non-enterprise user (gmail.com domain).
  identity_test_env()->SetPrimaryAccount("non_enterprise_user@gmail.com",
                                         signin::ConsentLevel::kSignin);

  // Complete initialization of the store.
  mock_store_->NotifyStoreLoaded();

  // Make oauth token available.
  identity_test_env()->SetRefreshTokenForPrimaryAccount();

  // UserCloudPolicyManager should not be initialized and there should be no
  // DMToken request active.
  ASSERT_TRUE(!manager_->core()->service());
  EXPECT_FALSE(enterprise_groups_profile_handler_->IsObserving());
  ASSERT_FALSE(IsRequestActive());
  EXPECT_FALSE(manager_->ArePoliciesRequired());
}

TEST_F(UserPolicySigninServiceTest, UnregisteredClient) {
  // UserCloudPolicyManager should not be initialized since there is no
  // signed-in user.
  ASSERT_FALSE(manager_->core()->service());

  // Now sign in the user.
  identity_test_env()->SetPrimaryAccount(kTestUser,
                                         signin::ConsentLevel::kSignin);

  // Make oauth token available.
  identity_test_env()->SetRefreshTokenForPrimaryAccount();

  // UserCloudPolicyManager should be initialized.
  EXPECT_EQ(mock_store_->signin_account_id(), test_account_id_);
  ASSERT_TRUE(manager_->core()->service());

  // Client registration should not be in progress since the store is not
  // yet initialized.
  ASSERT_FALSE(IsRequestActive());

  // Complete initialization of the store with no policy (unregistered client).
  mock_store_->NotifyStoreLoaded();

  // Client registration should be in progress since we have an oauth token.
  ASSERT_TRUE(IsRequestActive());
  EXPECT_TRUE(manager_->ArePoliciesRequired());

  histogram_tester_.ExpectUniqueSample(
      kRegisterCloudPolicyServiceHistogramName,
      RegisterCloudPolicyServiceEvent::kRegistrationWithGaia, 1);
}

TEST_F(UserPolicySigninServiceTest, RegisteredClient) {
  // UserCloudPolicyManager should not be initialized since there is no
  // signed-in user.
  ASSERT_FALSE(manager_->core()->service());

  // Now sign in the user.
  identity_test_env()->SetPrimaryAccount(kTestUser,
                                         signin::ConsentLevel::kSignin);

  // Make oauth token available.
  identity_test_env()->SetRefreshTokenForPrimaryAccount();

  // UserCloudPolicyManager should be initialized.
  EXPECT_EQ(mock_store_->signin_account_id(), test_account_id_);
  ASSERT_TRUE(manager_->core()->service());

  // Client registration should not be in progress since the store is not
  // yet initialized.
  ASSERT_FALSE(manager_->IsClientRegistered());
  ASSERT_FALSE(IsRequestActive());

  auto data = std::make_unique<enterprise_management::PolicyData>();
  data->set_request_token("fake token");
  data->set_device_id("fake client id");
  data->set_cec_enabled(true);
  data->set_command_invalidation_topic("fake-topic");
  mock_store_->set_policy_data_for_testing(std::move(data));

  // Since there is a signed-in user expect a policy fetch to be started to
  // refresh the policy for the user.
  DeviceManagementService::JobConfiguration::JobType job_type_1 =
      DeviceManagementService::JobConfiguration::TYPE_INVALID;
  DeviceManagementService::JobConfiguration::JobType job_type_2 =
      DeviceManagementService::JobConfiguration::TYPE_INVALID;
  DeviceManagementService::JobForTesting job;
  EXPECT_CALL(job_creation_handler_, OnJobCreation)
      .Times(2)
      .WillOnce(DoAll(device_management_service_.CaptureJobType(&job_type_1),
                      SaveArg<0>(&job)))
      .WillOnce(DoAll(device_management_service_.CaptureJobType(&job_type_2),
                      SaveArg<0>(&job)));

  // Complete initialization of the store.
  mock_store_->NotifyStoreLoaded();

  // Client registration should not be in progress since the client should be
  // already registered.
  ASSERT_TRUE(manager_->IsClientRegistered());
  ASSERT_FALSE(IsRequestActive());
  EXPECT_EQ(DeviceManagementService::JobConfiguration::TYPE_REMOTE_COMMANDS,
            job_type_1);
  EXPECT_EQ(DeviceManagementService::JobConfiguration::TYPE_POLICY_FETCH,
            job_type_2);

  histogram_tester_.ExpectUniqueSample(
      kRegisterCloudPolicyServiceHistogramName,
      RegisterCloudPolicyServiceEvent::kNoRegistration, 1);
}

// Tests that the explicit policy registration can coexist with registration
// triggered by sign-in.
TEST_F(UserPolicySigninServiceTest,
       InitializeForSignedInUserWhileRegisteringForPolicy) {
  UserPolicySigninService* signin_service =
      UserPolicySigninServiceFactory::GetForProfile(profile_.get());

  SigninToChrome();
  // UserCloudPolicyManager should be initialized.
  EXPECT_EQ(mock_store_->signin_account_id(), test_account_id_);
  ASSERT_TRUE(manager_->core()->service());
  ASSERT_TRUE(manager_->core()->client());
  ASSERT_FALSE(manager_->IsClientRegistered());
  // Complete initialization of the store.
  mock_store_->NotifyStoreLoaded();
  // New access token request has been sent.
  ASSERT_TRUE(IsRequestActive());

  // Start registration process in a temporary client.
  RegisterPolicyClientWithCallback(signin_service);
  // Complete several registration steps.
  MakeOAuthTokenFetchSucceed();
  DeviceManagementService::JobForTesting job;
  EXPECT_CALL(job_creation_handler_, OnJobCreation).WillOnce(SaveArg<0>(&job));
  ReportHostedDomainStatus(true);
  ASSERT_FALSE(IsRequestActive());
  Mock::VerifyAndClearExpectations(&job_creation_handler_);
  ASSERT_TRUE(job.IsActive());
  EXPECT_FALSE(register_completed_);

  // Complete registration in the temporary client.
  em::DeviceManagementResponse registration_response;
  std::string expected_dm_token = "dm_token";
  registration_response.mutable_register_response()
      ->set_device_management_token(expected_dm_token);
  registration_response.mutable_register_response()->set_enrollment_type(
      em::DeviceRegisterResponse::ENTERPRISE);
  device_management_service_.SendJobOKNow(&job, registration_response);
  EXPECT_TRUE(register_completed_);
  EXPECT_EQ(dm_token_, expected_dm_token);
}

// Tests that the explicit policy registration can coexist with registration
// triggered by sign-in.
TEST_F(UserPolicySigninServiceTest,
       RegisterForPolicyWhileInitializingForSignedInUser) {
  UserPolicySigninService* signin_service =
      UserPolicySigninServiceFactory::GetForProfile(profile_.get());

  // Register a primary account now. This should trigger UserCloudPolicyManager
  // initialization.
  identity_test_env()->MakePrimaryAccountAvailable(
      kTestUser, signin::ConsentLevel::kSignin);
  // UserCloudPolicyManager should be initialized.
  EXPECT_EQ(mock_store_->signin_account_id(), test_account_id_);
  ASSERT_TRUE(manager_->core()->service());
  ASSERT_TRUE(manager_->core()->client());
  ASSERT_FALSE(manager_->IsClientRegistered());
  // Complete initialization of the store.
  mock_store_->NotifyStoreLoaded();
  // New access token request has been sent.
  ASSERT_TRUE(IsRequestActive());
  // Mimic successful oauth token fetch.
  MakeOAuthTokenFetchSucceed();
  // Request is not active because UserPolicySigninService doesn't use
  // `test_url_loader_factory_`.
  ASSERT_FALSE(IsRequestActive());
  Mock::VerifyAndClearExpectations(this);

  // Start and complete registration in a temporary client.
  RegisterPolicyClientWithCallback(signin_service);
  EXPECT_FALSE(register_completed_);
  ASSERT_TRUE(IsRequestActive());
  MakeOAuthTokenFetchSucceed();
  DeviceManagementService::JobForTesting job;
  EXPECT_CALL(job_creation_handler_, OnJobCreation).WillOnce(SaveArg<0>(&job));
  ReportHostedDomainStatus(true);
  ASSERT_FALSE(IsRequestActive());
  Mock::VerifyAndClearExpectations(&job_creation_handler_);
  ASSERT_TRUE(job.IsActive());
  em::DeviceManagementResponse registration_response;
  std::string expected_dm_token = "dm_token";
  registration_response.mutable_register_response()
      ->set_device_management_token(expected_dm_token);
  registration_response.mutable_register_response()->set_enrollment_type(
      em::DeviceRegisterResponse::ENTERPRISE);
  device_management_service_.SendJobOKNow(&job, registration_response);
  EXPECT_TRUE(register_completed_);
  EXPECT_EQ(dm_token_, expected_dm_token);
}

// Tests that `FetchPolicyForSignedInUser()` can be called in the middle of a
// client registration.
TEST_F(UserPolicySigninServiceTest,
       FetchPolicyForSignedInUserWhileUnregisteredClient) {
  identity_test_env()->MakePrimaryAccountAvailable(
      kTestUser, signin::ConsentLevel::kSignin);

  // UserCloudPolicyManager should be initialized.
  EXPECT_EQ(mock_store_->signin_account_id(), test_account_id_);
  ASSERT_TRUE(manager_->core()->service());
  ASSERT_FALSE(manager_->IsClientRegistered());
  // Client registration should not be in progress since the store is not
  // yet initialized.
  ASSERT_FALSE(IsRequestActive());

  // `FetchPolicyForSignedInUser()` will notify the callback after the client
  // registers and fetches policies.
  UserPolicySigninService* signin_service =
      UserPolicySigninServiceFactory::GetForProfile(profile_.get());
  network::TestURLLoaderFactory fetch_policy_url_loader_factory;
  base::test::TestFuture<bool> future;
  signin_service->FetchPolicyForSignedInUser(
      test_account_id_, "dm_token", "client-id", std::vector<std::string>(),
      fetch_policy_url_loader_factory.GetSafeWeakWrapper(),
      future.GetCallback());
  EXPECT_TRUE(mock_store_->dm_token().empty());
  EXPECT_TRUE(mock_store_->client_id().empty());

  // Complete the store initialization with the registration info.
  auto data = std::make_unique<enterprise_management::PolicyData>();
  data->set_request_token("fake token");
  data->set_device_id("fake client id");
  data->set_cec_enabled(true);
  data->set_command_invalidation_topic("fake-topic");
  mock_store_->set_policy_data_for_testing(std::move(data));

  // Since there is a signed-in user expect a policy fetch to be started to
  // refresh the policy for the user.
  DeviceManagementService::JobConfiguration::JobType job_type_1 =
      DeviceManagementService::JobConfiguration::TYPE_INVALID;
  DeviceManagementService::JobConfiguration::JobType job_type_2 =
      DeviceManagementService::JobConfiguration::TYPE_INVALID;
  DeviceManagementService::JobForTesting job;
  EXPECT_CALL(job_creation_handler_, OnJobCreation)
      .WillOnce(DoAll(device_management_service_.CaptureJobType(&job_type_1),
                      SaveArg<0>(&job)))
      .WillOnce(DoAll(device_management_service_.CaptureJobType(&job_type_2),
                      SaveArg<0>(&job)));
  // A task to trigger policy fetch should have been posted to the task queue.

  mock_store_->NotifyStoreLoaded();
  // The client should be registered and its registration propagated to the
  // store.
  ASSERT_TRUE(manager_->IsClientRegistered());
  EXPECT_EQ("fake token", mock_store_->dm_token());
  EXPECT_EQ("fake client id", mock_store_->client_id());

  base::RunLoop().RunUntilIdle();
  Mock::VerifyAndClearExpectations(&job_creation_handler_);
  EXPECT_EQ(DeviceManagementService::JobConfiguration::TYPE_REMOTE_COMMANDS,
            job_type_1);
  EXPECT_EQ(DeviceManagementService::JobConfiguration::TYPE_POLICY_FETCH,
            job_type_2);

  EXPECT_CALL(*mock_store_, Store(_));
  // Complete the policy fetch request.
  em::DeviceManagementResponse policy_fetch_response;
  UserPolicyBuilder policy_builder;
  policy_builder.Build();
  policy_fetch_response.mutable_policy_response()->add_responses()->CopyFrom(
      policy_builder.policy());
  device_management_service_.SendJobOKNow(&job, policy_fetch_response);
  // The callback isn't called until `Store()` completes.
  ASSERT_FALSE(future.IsReady());
  Mock::VerifyAndClearExpectations(mock_store_);

  mock_store_->NotifyStoreLoaded();
  // `FetchPolicyForSignedInUser()` callback should be executed.
  ASSERT_TRUE(future.IsReady());
  EXPECT_TRUE(future.Get());
}

#endif  // !BUILDFLAG(IS_ANDROID)

TEST_F(UserPolicySigninServiceSignedInTest, SignOutAfterInit) {
  // UserCloudPolicyManager should be initialized.
  EXPECT_EQ(mock_store_->signin_account_id(), test_account_id_);
  ASSERT_TRUE(manager_->core()->service());
  ASSERT_TRUE(enterprise_groups_profile_handler_->IsObserving());

  // Signing out will clear the policy from the store.
  EXPECT_CALL(*mock_store_, Clear());

  // Now sign out.
  identity_test_env()->ClearPrimaryAccount();

  // UserCloudPolicyManager should be shut down.
  ASSERT_FALSE(manager_->core()->service());
  EXPECT_FALSE(enterprise_groups_profile_handler_->IsObserving());
}

TEST_F(UserPolicySigninServiceSignedInTest,
       RefreshSchedulerTracksProfilePrefAndIgnoresLocalState) {
  CloudPolicyRefreshScheduler* scheduler =
      manager_->core()->refresh_scheduler();
  ASSERT_TRUE(scheduler);
  EXPECT_EQ(scheduler->GetActualRefreshDelay(),
            CloudPolicyRefreshScheduler::kDefaultRefreshDelayMs);

  PrefService* profile_prefs = profile_->GetPrefs();
  PrefService* local_state = TestingBrowserProcess::GetGlobal()->local_state();
  ASSERT_TRUE(
      profile_prefs->FindPreference(policy_prefs::kUserPolicyRefreshRate));
  ASSERT_TRUE(
      local_state->FindPreference(policy_prefs::kUserPolicyRefreshRate));

  // Changes to `local_state` must be ignored.
  constexpr int kLocalStateRefreshRateMs = 5400000;
  local_state->SetInteger(policy_prefs::kUserPolicyRefreshRate,
                          kLocalStateRefreshRateMs);
  EXPECT_EQ(scheduler->GetActualRefreshDelay(),
            CloudPolicyRefreshScheduler::kDefaultRefreshDelayMs);

  // Changes to profile prefs must update the refresh scheduler.
  constexpr int kProfileRefreshRateMs = 3600000;
  profile_prefs->SetInteger(policy_prefs::kUserPolicyRefreshRate,
                            kProfileRefreshRateMs);
  EXPECT_EQ(scheduler->GetActualRefreshDelay(), kProfileRefreshRateMs);

  // Subsequent `local_state` changes remain ignored while profile pref updates
  // continue to propagate.
  constexpr int kUpdatedLocalStateRefreshRateMs = 9000000;
  local_state->SetInteger(policy_prefs::kUserPolicyRefreshRate,
                          kUpdatedLocalStateRefreshRateMs);
  EXPECT_EQ(scheduler->GetActualRefreshDelay(), kProfileRefreshRateMs);

  constexpr int kUpdatedProfileRefreshRateMs = 7200000;
  profile_prefs->SetInteger(policy_prefs::kUserPolicyRefreshRate,
                            kUpdatedProfileRefreshRateMs);
  EXPECT_EQ(scheduler->GetActualRefreshDelay(), kUpdatedProfileRefreshRateMs);
}

TEST_F(UserPolicySigninServiceTest, RegisterPolicyClientOAuthFailure) {
  UserPolicySigninService* signin_service =
      UserPolicySigninServiceFactory::GetForProfile(profile_.get());
  SigninToChrome();
  RegisterPolicyClientWithCallback(signin_service);
  Mock::VerifyAndClearExpectations(this);

  ASSERT_TRUE(IsRequestActive());
  EXPECT_FALSE(register_completed_);

  // Cause the access token fetch to fail - callback should be invoked.
  MakeOAuthTokenFetchFail();

  EXPECT_TRUE(register_completed_);
  EXPECT_TRUE(dm_token_.empty());
  ASSERT_FALSE(IsRequestActive());
}

TEST_F(UserPolicySigninServiceTest, RegisterPolicyClientNonHostedDomain) {
  UserPolicySigninService* signin_service =
      UserPolicySigninServiceFactory::GetForProfile(profile_.get());
  SigninToChrome();
  RegisterPolicyClientWithCallback(signin_service);

  ASSERT_TRUE(IsRequestActive());

  // Cause the access token request to succeed.
  MakeOAuthTokenFetchSucceed();

  // Should be a follow-up fetch to check the hosted-domain status.
  ASSERT_TRUE(IsRequestActive());
  Mock::VerifyAndClearExpectations(this);

  EXPECT_FALSE(register_completed_);

  // Report that the user is not on a hosted domain - callback should be
  // invoked reporting a failed fetch.
  ReportHostedDomainStatus(false);

  // Since this is not a hosted domain, we should not issue a request for a
  // DMToken.
  EXPECT_TRUE(register_completed_);
  EXPECT_TRUE(dm_token_.empty());
  ASSERT_FALSE(IsRequestActive());
}

TEST_F(UserPolicySigninServiceTest, RegisterPolicyClientFailedRegistration) {
  UserPolicySigninService* signin_service =
      UserPolicySigninServiceFactory::GetForProfile(profile_.get());
  SigninToChrome();
  RegisterPolicyClientWithCallback(signin_service);

  // Mimic successful oauth token fetch.
  MakeOAuthTokenFetchSucceed();
  EXPECT_FALSE(register_completed_);

  // When the user is from a hosted domain, this should kick off client
  // registration.
  DeviceManagementService::JobConfiguration::JobType job_type =
      DeviceManagementService::JobConfiguration::TYPE_INVALID;
  DeviceManagementService::JobForTesting job;
  EXPECT_CALL(job_creation_handler_, OnJobCreation)
      .WillOnce(DoAll(device_management_service_.CaptureJobType(&job_type),
                      SaveArg<0>(&job)));

  // Now mimic the user being a hosted domain - this should cause a Register()
  // call.
  ReportHostedDomainStatus(true);

  // Should have no more outstanding requests.
  ASSERT_FALSE(IsRequestActive());
  Mock::VerifyAndClearExpectations(&job_creation_handler_);
  ASSERT_TRUE(job.IsActive());
  EXPECT_EQ(DeviceManagementService::JobConfiguration::TYPE_REGISTRATION,
            job_type);
  EXPECT_FALSE(register_completed_);

  // Make client registration fail (hosted domain user that is not managed).
  device_management_service_.SendJobResponseNow(
      &job, net::OK, DeviceManagementService::kDeviceManagementNotAllowed,
      em::DeviceManagementResponse());

  EXPECT_TRUE(register_completed_);
  EXPECT_TRUE(dm_token_.empty());
}

TEST_F(UserPolicySigninServiceTest, RegisterPolicyClientSucceeded) {
  UserPolicySigninService* signin_service =
      UserPolicySigninServiceFactory::GetForProfile(profile_.get());
  SigninToChrome();
  RegisterPolicyClientWithCallback(signin_service);

  // Mimic successful oauth token fetch.
  MakeOAuthTokenFetchSucceed();

  // When the user is from a hosted domain, this should kick off client
  // registration.
  DeviceManagementService::JobConfiguration::JobType job_type =
      DeviceManagementService::JobConfiguration::TYPE_INVALID;
  DeviceManagementService::JobForTesting job;
  EXPECT_CALL(job_creation_handler_, OnJobCreation)
      .WillOnce(DoAll(device_management_service_.CaptureJobType(&job_type),
                      SaveArg<0>(&job)));

  // Now mimic the user being a hosted domain - this should cause a Register()
  // call.
  ReportHostedDomainStatus(true);

  // Should have no more outstanding requests.
  ASSERT_FALSE(IsRequestActive());
  Mock::VerifyAndClearExpectations(&job_creation_handler_);
  ASSERT_TRUE(job.IsActive());
  EXPECT_EQ(DeviceManagementService::JobConfiguration::TYPE_REGISTRATION,
            job_type);
  EXPECT_FALSE(register_completed_);

  em::DeviceManagementResponse registration_response;
  std::string expected_dm_token = "dm_token";
  registration_response.mutable_register_response()
      ->set_device_management_token(expected_dm_token);
  registration_response.mutable_register_response()->set_enrollment_type(
      em::DeviceRegisterResponse::ENTERPRISE);
  device_management_service_.SendJobOKNow(&job, registration_response);

  EXPECT_TRUE(register_completed_);
  EXPECT_EQ(dm_token_, expected_dm_token);
}

// Tests `FetchPolicyForSignedInUser()` with no active client.
TEST_F(UserPolicySigninServiceTest, FetchPolicyForSignedInUser) {
  mock_store_->NotifyStoreLoaded();
  identity_test_env()->MakeAccountAvailable(kTestUser);

  // `FetchPolicyForSignedInUser()` will create a new registered client and
  // fetch policies with it.
  DeviceManagementService::JobConfiguration::JobType job_type =
      DeviceManagementService::JobConfiguration::TYPE_INVALID;
  em::DeviceManagementRequest policy_fetch_request;
  DeviceManagementService::JobForTesting job;
  base::MockCallback<CloudPolicyClient::DeviceDMTokenCallback>
      device_dm_token_callback;
  std::string device_dm_token = "device-dm-token";
  std::string user_affiliation_id = "user-affiliation_id";

  EXPECT_CALL(job_creation_handler_, OnJobCreation)
      .WillOnce(DoAll(
          device_management_service_.CaptureJobType(&job_type),
          device_management_service_.CaptureRequest(&policy_fetch_request),
          SaveArg<0>(&job)));
  EXPECT_CALL(device_dm_token_callback,
              Run(::testing::ElementsAre(user_affiliation_id)))
      .WillOnce(Return(device_dm_token));

  UserPolicySigninService* signin_service =
      UserPolicySigninServiceFactory::GetForProfile(profile_.get());
  network::TestURLLoaderFactory fetch_policy_url_loader_factory;
  base::test::TestFuture<bool> future;

  signin_service->SetDeviceDMTokenCallbackForTesting(
      device_dm_token_callback.Get());
  signin_service->FetchPolicyForSignedInUser(
      test_account_id_, "dm_token", "client-id", {user_affiliation_id},
      fetch_policy_url_loader_factory.GetSafeWeakWrapper(),
      future.GetCallback());
  EXPECT_EQ("dm_token", mock_store_->dm_token());
  EXPECT_EQ("client-id", mock_store_->client_id());
  // The client should be registered.
  ASSERT_TRUE(manager_->IsClientRegistered());
  // A task to trigger policy fetch should have been posted to the task queue.
  // Let it execute.
  base::RunLoop().RunUntilIdle();
  Mock::VerifyAndClearExpectations(&job_creation_handler_);
  EXPECT_EQ(DeviceManagementService::JobConfiguration::TYPE_POLICY_FETCH,
            job_type);

  EXPECT_EQ(
      device_dm_token,
      policy_fetch_request.policy_request().requests(0).device_dm_token());

  // Complete the policy fetch request.
  EXPECT_CALL(*mock_store_, Store(_));
  em::DeviceManagementResponse policy_fetch_response;
  UserPolicyBuilder policy_builder;
  policy_builder.Build();
  policy_fetch_response.mutable_policy_response()->add_responses()->CopyFrom(
      policy_builder.policy());
  device_management_service_.SendJobOKNow(&job, policy_fetch_response);
  // The callback isn't called until `Store()` completes.
  ASSERT_FALSE(future.IsReady());
  Mock::VerifyAndClearExpectations(mock_store_);

  mock_store_->NotifyStoreLoaded();
  // `FetchPolicyForSignedInUser()` callback should be executed.
  ASSERT_TRUE(future.IsReady());
  EXPECT_TRUE(future.Get());

  EXPECT_CALL(*mock_store_, Clear());
  signin_service->ShutdownCloudPolicyManager();
  EXPECT_TRUE(mock_store_->dm_token().empty());
  EXPECT_TRUE(mock_store_->client_id().empty());
}

// Runs with `kValidateRegistrationOnInitialPolicyFetch` enabled and disabled.
class UserPolicySigninServiceRegistrationValidationTest
    : public UserPolicySigninServiceTest,
      public testing::WithParamInterface<bool> {
 public:
  UserPolicySigninServiceRegistrationValidationTest() {
    registration_validation_feature_.InitWithFeatureState(
        features::kValidateRegistrationOnInitialPolicyFetch, GetParam());
  }

 private:
  base::test::ScopedFeatureList registration_validation_feature_;
};

TEST_P(UserPolicySigninServiceRegistrationValidationTest,
       FetchPolicyForSignedInUserValidatesRegistration) {
  base::test::ScopedCommandLine scoped_command_line;
  scoped_command_line.GetProcessCommandLine()->AppendSwitchASCII(
      switches::kPolicyVerificationKey,
      PolicyBuilder::GetEncodedPolicyVerificationKey());

  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  const base::FilePath profile_path =
      temp_dir.GetPath().AppendASCII("real_store_profile");
  ASSERT_TRUE(base::CreateDirectory(profile_path));

  auto real_store = UserCloudPolicyStore::Create(
      profile_path, base::SingleThreadTaskRunner::GetCurrentDefault());
  real_store->LoadImmediately();
  UserCloudPolicyStore* store_ptr = real_store.get();
  auto real_manager = std::make_unique<UserCloudPolicyManager>(
      std::move(real_store), /*extension_install_store=*/nullptr,
      base::FilePath(), /*cloud_external_data_manager=*/nullptr,
      base::SingleThreadTaskRunner::GetCurrentDefault(),
      network::TestNetworkConnectionTracker::CreateGetter());

  auto prefs = std::make_unique<sync_preferences::TestingPrefServiceSyncable>();
  RegisterUserProfilePrefs(prefs->registry());

  TestingProfile::Builder builder;
  builder.SetPath(profile_path);
  builder.SetPrefService(std::move(prefs));
  builder.AddTestingFactory(
      ChromeSigninClientFactory::GetInstance(),
      base::BindRepeating(&signin::BuildTestSigninClient));
  builder.SetUserCloudPolicyManager(std::move(real_manager));
  std::unique_ptr<TestingProfile> test_profile =
      IdentityTestEnvironmentProfileAdaptor::
          CreateProfileForIdentityTestEnvironment(builder);
  ASSERT_TRUE(test_profile);

  UserCloudPolicyManager* manager = test_profile->GetUserCloudPolicyManager();
  ASSERT_TRUE(manager);
  manager->Init(&schema_registry_);

  UserPolicySigninService* signin_service =
      UserPolicySigninServiceFactory::GetForProfile(test_profile.get());
  ASSERT_TRUE(signin_service);
  signin_service->set_profile_can_be_managed_for_testing(true);

  const AccountId fake_account_id = PolicyBuilder::GetFakeAccountIdForTesting();
  network::TestURLLoaderFactory fetch_policy_url_loader_factory;

  // First fetch returns a policy with a mismatched DM token; validation must
  // reject it when `kValidateRegistrationOnInitialPolicyFetch` is enabled.
  DeviceManagementService::JobForTesting job1;
  base::test::TestFuture<void> job1_created;
  EXPECT_CALL(job_creation_handler_, OnJobCreation)
      .WillOnce(DoAll(SaveArg<0>(&job1),
                      base::test::RunOnceClosure(job1_created.GetCallback())));
  base::test::TestFuture<bool> mismatch_future;
  signin_service->FetchPolicyForSignedInUser(
      fake_account_id, "expected-dm-token", "expected-client-id",
      /*user_affiliation_ids=*/{},
      fetch_policy_url_loader_factory.GetSafeWeakWrapper(),
      mismatch_future.GetCallback());
  EXPECT_TRUE(job1_created.Wait());
  Mock::VerifyAndClearExpectations(&job_creation_handler_);

  UserPolicyBuilder mismatched_policy;
  mismatched_policy.SetDefaultInitialSigningKey();
  mismatched_policy.policy_data().set_request_token("wrong-dm-token");
  mismatched_policy.policy_data().set_device_id("expected-client-id");
  mismatched_policy.Build();

  em::DeviceManagementResponse mismatch_response;
  mismatch_response.mutable_policy_response()->add_responses()->CopyFrom(
      mismatched_policy.policy());
  device_management_service_.SendJobOKNow(&job1, mismatch_response);
  if (!GetParam()) {
    // With the kill switch off, the mismatched policy is accepted as before.
    EXPECT_TRUE(mismatch_future.Get());
    EXPECT_TRUE(store_ptr->has_policy());
    EXPECT_EQ(CloudPolicyStore::STATUS_OK, store_ptr->status());
    return;
  }
  EXPECT_FALSE(mismatch_future.Get());
  EXPECT_FALSE(store_ptr->has_policy());
  EXPECT_EQ(CloudPolicyStore::STATUS_VALIDATION_ERROR, store_ptr->status());
  EXPECT_EQ(CloudPolicyValidatorBase::VALIDATION_BAD_DM_TOKEN,
            store_ptr->validation_status());

  // Subsequent refresh with matching DM token and client ID succeeds.
  DeviceManagementService::JobForTesting job2;
  base::test::TestFuture<void> job2_created;
  EXPECT_CALL(job_creation_handler_, OnJobCreation)
      .WillOnce(DoAll(SaveArg<0>(&job2),
                      base::test::RunOnceClosure(job2_created.GetCallback())));
  base::test::TestFuture<bool> match_future;
  signin_service->FetchPolicyForSignedInUser(
      fake_account_id, "expected-dm-token", "expected-client-id",
      /*user_affiliation_ids=*/{},
      fetch_policy_url_loader_factory.GetSafeWeakWrapper(),
      match_future.GetCallback());
  EXPECT_TRUE(job2_created.Wait());
  Mock::VerifyAndClearExpectations(&job_creation_handler_);

  UserPolicyBuilder matching_policy;
  matching_policy.SetDefaultInitialSigningKey();
  matching_policy.policy_data().set_request_token("expected-dm-token");
  matching_policy.policy_data().set_device_id("expected-client-id");
  matching_policy.Build();

  em::DeviceManagementResponse match_response;
  match_response.mutable_policy_response()->add_responses()->CopyFrom(
      matching_policy.policy());
  device_management_service_.SendJobOKNow(&job2, match_response);
  EXPECT_TRUE(match_future.Get());
  EXPECT_TRUE(store_ptr->has_policy());
  EXPECT_EQ(CloudPolicyStore::STATUS_OK, store_ptr->status());
}

INSTANTIATE_TEST_SUITE_P(All,
                         UserPolicySigninServiceRegistrationValidationTest,
                         testing::Bool());

TEST_F(UserPolicySigninServiceTest, SignOutThenSignInAgain) {
  // Explicitly forcing this call is necessary for the clearing of the primary
  // account to result in the account being fully removed in this testing
  // context
  identity_test_env()->EnableRemovalOfExtendedAccountInfo();

  ASSERT_NO_FATAL_FAILURE(TestSuccessfulSignin());

  EXPECT_CALL(*mock_store_, Clear());

  identity_test_env()->ClearPrimaryAccount();
  ASSERT_FALSE(manager_->core()->service());

  // Reset the registration callback state to filter out stale assertions before
  // starting the next sign-in attempt.
  register_completed_ = false;
  dm_token_.clear();
  client_id_.clear();
  user_affiliation_ids_.clear();

  // Now sign in again.
  ASSERT_NO_FATAL_FAILURE(TestSuccessfulSignin());

  histogram_tester_.ExpectTotalCount(kRegisterCloudPolicyServiceHistogramName,
                                     0);
}

TEST_F(UserPolicySigninServiceTest, UpdaterRunsBeforePolicyServiceOnSignIn) {
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());

  TestingProfileManager testing_profile_manager(
      TestingBrowserProcess::GetGlobal());
  ASSERT_TRUE(testing_profile_manager.SetUp(temp_dir.GetPath()));

  const base::FilePath profile_path =
      temp_dir.GetPath().AppendASCII("managed_profile");

  ProfileAttributesStorage* storage =
      &testing_profile_manager.profile_manager()->GetProfileAttributesStorage();
  ProfileAttributesInitParams init_params;
  init_params.profile_path = profile_path;
  init_params.profile_name = u"managed_profile";
  storage->AddProfile(std::move(init_params));
  ProfileAttributesEntry* entry =
      storage->GetProfileAttributesWithPath(profile_path);
  ASSERT_TRUE(entry);

  TestingProfile::TestingFactories testing_factories =
      IdentityTestEnvironmentProfileAdaptor::
          GetIdentityTestEnvironmentFactoriesWithAppendedFactories(
              {TestingProfile::TestingFactory{
                  ChromeSigninClientFactory::GetInstance(),
                  base::BindRepeating(&signin::BuildTestSigninClient)}});

  TestingProfile::Builder builder;
  builder.SetPath(profile_path);
  builder.AddTestingFactories(std::move(testing_factories));
  builder.SetUserCloudPolicyManager(BuildCloudPolicyManager());

  std::unique_ptr<TestingProfile> test_profile = builder.Build();
  ASSERT_TRUE(test_profile);

  UserPolicySigninService* signin_service =
      UserPolicySigninServiceFactory::GetForProfile(test_profile.get());
  ASSERT_TRUE(signin_service);

  signin_service->set_profile_can_be_managed_for_testing(false);
  signin_service->OnProfileReady(test_profile.get());

  IdentityTestEnvironmentProfileAdaptor test_env_adaptor(test_profile.get());
  signin::IdentityTestEnvironment* test_identity_env =
      test_env_adaptor.identity_test_env();

  UserCloudPolicyManager* manager = test_profile->GetUserCloudPolicyManager();
  ASSERT_TRUE(manager);
  manager->Init(&schema_registry_);

  // (a) Observer ordering on sign-in: Set management accepted BEFORE sign-in.
  // At ToT, because UserPolicySigninServiceFactory lacks
  // DependsOn(SigninProfileAttributesUpdaterFactory::GetInstance()),
  // UserPolicySigninService receives OnPrimaryAccountChanged before
  // SigninProfileAttributesUpdater has populated GAIA ID / username on
  // ProfileAttributesEntry, causing ProfileCanBeManaged() to return false
  // and manager->core()->service() to remain null.
  test_identity_env->MakeAccountAvailable(kTestUser);
  entry->SetUserAcceptedAccountManagement(true);
  test_identity_env->SetPrimaryAccount(kTestUser,
                                       signin::ConsentLevel::kSignin);
  EXPECT_TRUE(manager->core()->service());

  // (b) Verify that OnProfileUserManagementAcceptanceChanged ignores
  // notifications for a different profile path.
  // Shut down the manager and reset acceptance to test recovery upon
  // acceptance changes.
  signin_service->ShutdownCloudPolicyManager();
  entry->SetUserAcceptedAccountManagement(false);
  EXPECT_FALSE(manager->core()->service());

  base::FilePath other_profile_path =
      temp_dir.GetPath().AppendASCII("other_profile");
  signin_service->OnProfileUserManagementAcceptanceChanged(other_profile_path);
  EXPECT_FALSE(manager->core()->service());

  // Management acceptance is now granted on this profile.
  signin_service->set_profile_can_be_managed_for_testing(true);

  // A management acceptance notification for a DIFFERENT profile path must be
  // ignored. At ToT, UserPolicySigninService lacks a profile path guard in
  // OnProfileUserManagementAcceptanceChanged, so this incorrectly initializes
  // the policy service.
  signin_service->OnProfileUserManagementAcceptanceChanged(other_profile_path);
  EXPECT_FALSE(manager->core()->service());

  // An acceptance notification for THIS profile path should initialize.
  signin_service->OnProfileUserManagementAcceptanceChanged(
      test_profile->GetPath());
  EXPECT_TRUE(manager->core()->service());
}

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
TEST_F(UserPolicySigninServiceTest, SignOutClearsDeviceSignalsConsentPrefs) {
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());

  TestingProfileManager testing_profile_manager(
      TestingBrowserProcess::GetGlobal());
  ASSERT_TRUE(testing_profile_manager.SetUp(temp_dir.GetPath()));

  const base::FilePath profile_path =
      temp_dir.GetPath().AppendASCII("managed_profile");

  ProfileAttributesStorage* storage =
      &testing_profile_manager.profile_manager()->GetProfileAttributesStorage();
  ProfileAttributesInitParams init_params;
  init_params.profile_path = profile_path;
  init_params.profile_name = u"managed_profile";
  storage->AddProfile(std::move(init_params));
  ProfileAttributesEntry* entry =
      storage->GetProfileAttributesWithPath(profile_path);
  ASSERT_TRUE(entry);

  TestingProfile::TestingFactories testing_factories =
      IdentityTestEnvironmentProfileAdaptor::
          GetIdentityTestEnvironmentFactoriesWithAppendedFactories(
              {TestingProfile::TestingFactory{
                  ChromeSigninClientFactory::GetInstance(),
                  base::BindRepeating(&signin::BuildTestSigninClient)}});

  TestingProfile::Builder builder;
  builder.SetPath(profile_path);
  builder.AddTestingFactories(std::move(testing_factories));
  builder.SetUserCloudPolicyManager(BuildCloudPolicyManager());

  std::unique_ptr<TestingProfile> test_profile = builder.Build();
  ASSERT_TRUE(test_profile);

  UserPolicySigninService* signin_service =
      UserPolicySigninServiceFactory::GetForProfile(test_profile.get());
  ASSERT_TRUE(signin_service);

  UserCloudPolicyManager* manager = test_profile->GetUserCloudPolicyManager();
  ASSERT_TRUE(manager);
  manager->Init(&schema_registry_);
  auto* test_mock_store =
      static_cast<MockUserCloudPolicyStore*>(manager->core()->store());
  ASSERT_TRUE(test_mock_store);

  signin_service->set_profile_can_be_managed_for_testing(false);
  EXPECT_CALL(*test_mock_store, Clear());
  signin_service->OnProfileReady(test_profile.get());
  Mock::VerifyAndClearExpectations(test_mock_store);

  IdentityTestEnvironmentProfileAdaptor test_env_adaptor(test_profile.get());
  signin::IdentityTestEnvironment* test_identity_env =
      test_env_adaptor.identity_test_env();

  test_identity_env->MakePrimaryAccountAvailable(kTestUser,
                                                 signin::ConsentLevel::kSignin);
  enterprise_util::SetUserAcceptedAccountManagement(test_profile.get(), true);
  test_profile->GetPrefs()->SetBoolean(
      device_signals::prefs::kDeviceSignalsConsentReceived, true);

  ASSERT_TRUE(
      enterprise_util::UserAcceptedAccountManagement(test_profile.get()));
  ASSERT_TRUE(test_profile->GetPrefs()->GetBoolean(
      device_signals::prefs::kDeviceSignalsPermanentConsentReceived));
  ASSERT_TRUE(test_profile->GetPrefs()->GetBoolean(
      device_signals::prefs::kDeviceSignalsConsentReceived));

  EXPECT_CALL(*test_mock_store, Clear());
  test_identity_env->ClearPrimaryAccount();

  EXPECT_FALSE(
      enterprise_util::UserAcceptedAccountManagement(test_profile.get()));
  EXPECT_FALSE(test_profile->GetPrefs()->GetBoolean(
      device_signals::prefs::kDeviceSignalsPermanentConsentReceived));
  EXPECT_FALSE(test_profile->GetPrefs()->GetBoolean(
      device_signals::prefs::kDeviceSignalsConsentReceived));
  EXPECT_FALSE(test_profile->GetPrefs()->HasPrefPath(
      device_signals::prefs::kDeviceSignalsPermanentConsentReceived));
  EXPECT_FALSE(test_profile->GetPrefs()->HasPrefPath(
      device_signals::prefs::kDeviceSignalsConsentReceived));
}

TEST_F(UserPolicySigninServiceTest,
       SignOutClearsDeviceSignalsConsentPrefsWithoutProfileManager) {
  ASSERT_FALSE(g_browser_process->profile_manager());

  SigninToChrome();
  profile_->GetPrefs()->SetBoolean(
      device_signals::prefs::kDeviceSignalsPermanentConsentReceived, true);
  profile_->GetPrefs()->SetBoolean(
      device_signals::prefs::kDeviceSignalsConsentReceived, true);

  ASSERT_TRUE(profile_->GetPrefs()->GetBoolean(
      device_signals::prefs::kDeviceSignalsPermanentConsentReceived));
  ASSERT_TRUE(profile_->GetPrefs()->GetBoolean(
      device_signals::prefs::kDeviceSignalsConsentReceived));

  EXPECT_CALL(*mock_store_, Clear());
  identity_test_env()->ClearPrimaryAccount();

  EXPECT_FALSE(profile_->GetPrefs()->GetBoolean(
      device_signals::prefs::kDeviceSignalsPermanentConsentReceived));
  EXPECT_FALSE(profile_->GetPrefs()->GetBoolean(
      device_signals::prefs::kDeviceSignalsConsentReceived));
  EXPECT_FALSE(profile_->GetPrefs()->HasPrefPath(
      device_signals::prefs::kDeviceSignalsPermanentConsentReceived));
  EXPECT_FALSE(profile_->GetPrefs()->HasPrefPath(
      device_signals::prefs::kDeviceSignalsConsentReceived));
}

TEST_F(UserPolicySigninServiceTest,
       PrimaryAccountSwitchWithoutSignOutClearsDeviceSignalsConsentPrefs) {
  TestingProfileManager testing_profile_manager(
      TestingBrowserProcess::GetGlobal());
  ASSERT_TRUE(testing_profile_manager.SetUp());
  ProfileAttributesStorage* storage =
      testing_profile_manager.profile_attributes_storage();
  ASSERT_TRUE(storage);

  base::FilePath profile_path =
      testing_profile_manager.profiles_dir().AppendASCII("switch_profile");
  ProfileAttributesInitParams init_params;
  init_params.profile_path = profile_path;
  init_params.profile_name = u"switch_profile";
  storage->AddProfile(std::move(init_params));

  TestingProfile::TestingFactories testing_factories =
      IdentityTestEnvironmentProfileAdaptor::
          GetIdentityTestEnvironmentFactoriesWithAppendedFactories(
              {TestingProfile::TestingFactory{
                  ChromeSigninClientFactory::GetInstance(),
                  base::BindRepeating(&signin::BuildTestSigninClient)}});

  TestingProfile::Builder builder;
  builder.SetPath(profile_path);
  builder.AddTestingFactories(std::move(testing_factories));
  builder.SetUserCloudPolicyManager(BuildCloudPolicyManager());

  std::unique_ptr<TestingProfile> test_profile = builder.Build();
  ASSERT_TRUE(test_profile);

  UserPolicySigninService* signin_service =
      UserPolicySigninServiceFactory::GetForProfile(test_profile.get());
  ASSERT_TRUE(signin_service);

  UserCloudPolicyManager* manager = test_profile->GetUserCloudPolicyManager();
  ASSERT_TRUE(manager);
  manager->Init(&schema_registry_);
  auto* test_mock_store =
      static_cast<MockUserCloudPolicyStore*>(manager->core()->store());
  ASSERT_TRUE(test_mock_store);

  signin_service->set_profile_can_be_managed_for_testing(false);
  EXPECT_CALL(*test_mock_store, Clear());
  signin_service->OnProfileReady(test_profile.get());
  Mock::VerifyAndClearExpectations(test_mock_store);

  IdentityTestEnvironmentProfileAdaptor test_env_adaptor(test_profile.get());
  signin::IdentityTestEnvironment* test_identity_env =
      test_env_adaptor.identity_test_env();

  // Simulate a legacy syncing user who granted device signals consent without
  // accepting account management, then revoked Sync consent (staying at
  // `ConsentLevel::kSignin`).
  test_identity_env->MakePrimaryAccountAvailable(kTestUser,
                                                 signin::ConsentLevel::kSync);
  test_profile->GetPrefs()->SetBoolean(
      device_signals::prefs::kDeviceSignalsPermanentConsentReceived, true);
  test_profile->GetPrefs()->SetBoolean(
      device_signals::prefs::kDeviceSignalsConsentReceived, true);
  ASSERT_FALSE(
      enterprise_util::UserAcceptedAccountManagement(test_profile.get()));

  // Revoking Sync consent keeps the same primary account and must not clear
  // its consent prefs.
  test_identity_env->RevokeSyncConsent();
  EXPECT_TRUE(test_profile->GetPrefs()->GetBoolean(
      device_signals::prefs::kDeviceSignalsPermanentConsentReceived));
  EXPECT_TRUE(test_profile->GetPrefs()->GetBoolean(
      device_signals::prefs::kDeviceSignalsConsentReceived));

  AccountInfo second_account =
      test_identity_env->MakeAccountAvailable("second_user@example.com");

  // Switching directly to a different primary account without a sign-out event
  // must shut down cloud policy and clear both consent prefs.
  EXPECT_CALL(*test_mock_store, Clear());
  EXPECT_EQ(test_identity_env->identity_manager()
                ->GetPrimaryAccountMutator()
                ->SetPrimaryAccount(second_account.GetAccountId(),
                                    signin::ConsentLevel::kSignin,
                                    signin_metrics::AccessPoint::kWebSignin),
            signin::PrimaryAccountMutator::PrimaryAccountError::kNoError);

  EXPECT_EQ(test_identity_env->identity_manager()->GetPrimaryAccountId(
                signin::ConsentLevel::kSignin),
            second_account.GetAccountId());
  EXPECT_FALSE(test_profile->GetPrefs()->GetBoolean(
      device_signals::prefs::kDeviceSignalsPermanentConsentReceived));
  EXPECT_FALSE(test_profile->GetPrefs()->GetBoolean(
      device_signals::prefs::kDeviceSignalsConsentReceived));
  EXPECT_FALSE(test_profile->GetPrefs()->HasPrefPath(
      device_signals::prefs::kDeviceSignalsPermanentConsentReceived));
  EXPECT_FALSE(test_profile->GetPrefs()->HasPrefPath(
      device_signals::prefs::kDeviceSignalsConsentReceived));
}
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

#if BUILDFLAG(IS_ANDROID)
class StoreLoadObserver : public CloudPolicyStore::Observer {
 public:
  explicit StoreLoadObserver(base::RepeatingClosure quit_closure)
      : quit_closure_(std::move(quit_closure)) {}
  void OnStoreLoaded(CloudPolicyStore* store) override { quit_closure_.Run(); }
  void OnStoreError(CloudPolicyStore* store) override { quit_closure_.Run(); }

 private:
  base::RepeatingClosure quit_closure_;
};

TEST_F(UserPolicySigninServiceTest, CanApplyPoliciesMetricOnSignIn) {
  UserPolicySigninService* signin_service =
      UserPolicySigninServiceFactory::GetForProfile(profile_.get());

  // Disable testing override.
  signin_service->set_profile_can_be_managed_for_testing(false);

  // Seed the account as managed.
  AccountInfo account_info =
      identity_test_env()->MakeAccountAvailable(kTestUser);
  AccountInfo::Builder builder(account_info);
  builder.SetHostedDomain("test.com");
  identity_test_env()->UpdateAccountInfoForAccount(builder.Build());

  base::HistogramTester tester;

  // Sign in. This should trigger OnPrimaryAccountChanged -> CanApplyPolicies.
  identity_test_env()->SetPrimaryAccount(kTestUser,
                                         signin::ConsentLevel::kSignin);

  // Since ProfileCanBeManaged will return false (no profile manager or not set
  // up), we expect the metric to be logged as false.
  tester.ExpectUniqueSample(
      "Enterprise.CloudPolicy.ProfileCanBeManagedForManagedUser", false, 1);
}

TEST_F(UserPolicySigninServiceTest,
       AcceptanceRecoveryAndClientErrorsClearCheckTimeAndRegisterImmediately) {
  UserPolicySigninService* signin_service =
      UserPolicySigninServiceFactory::GetForProfile(profile_.get());
  ASSERT_TRUE(signin_service);

  // Sign in to establish primary account for policy application.
  SigninToChrome();

  // Set a non-zero last policy check time to simulate a previous check/delay.
  profile_->GetPrefs()->SetInt64(
      policy_prefs::kLastPolicyCheckTime,
      base::Time::Now().ToDeltaSinceWindowsEpoch().InMicroseconds());
  EXPECT_NE(0,
            profile_->GetPrefs()->GetInt64(policy_prefs::kLastPolicyCheckTime));

  // (1) When policy manager is shut down (e.g. sign-out or recovery reset),
  // kLastPolicyCheckTime should be cleared so future registrations aren't
  // delayed.
  signin_service->ShutdownCloudPolicyManager();
  EXPECT_EQ(0,
            profile_->GetPrefs()->GetInt64(policy_prefs::kLastPolicyCheckTime));
  EXPECT_FALSE(manager_->core()->service());

  // (2) When management acceptance is gained, kLastPolicyCheckTime should also
  // be cleared to allow immediate registration without waiting for backoff.
  profile_->GetPrefs()->SetInt64(
      policy_prefs::kLastPolicyCheckTime,
      base::Time::Now().ToDeltaSinceWindowsEpoch().InMicroseconds());
  signin_service->OnProfileUserManagementAcceptanceChanged(profile_->GetPath());
  EXPECT_EQ(0,
            profile_->GetPrefs()->GetInt64(policy_prefs::kLastPolicyCheckTime));
  EXPECT_TRUE(manager_->core()->service());

  // (3) When store load fails with a non-OK status (STATUS_LOAD_ERROR),
  // kLastPolicyCheckTime should be cleared and registration triggered
  // immediately (which updates kLastPolicyCheckTime to Now).
  const int64_t initial_check_time = (base::Time::Now() - base::Hours(1))
                                         .ToDeltaSinceWindowsEpoch()
                                         .InMicroseconds();
  profile_->GetPrefs()->SetInt64(policy_prefs::kLastPolicyCheckTime,
                                 initial_check_time);
  mock_store_->status_ = CloudPolicyStore::STATUS_LOAD_ERROR;
  mock_store_->NotifyStoreError();
  EXPECT_GT(profile_->GetPrefs()->GetInt64(policy_prefs::kLastPolicyCheckTime),
            initial_check_time);
  EXPECT_TRUE(IsRequestActive());
}

TEST_F(UserPolicySigninServiceTest,
       CorruptPolicyCacheTriggersImmediateRegistration) {
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());

  base::FilePath profile_path = temp_dir.GetPath().AppendASCII("test_profile");
  ASSERT_TRUE(base::CreateDirectory(profile_path));
  base::FilePath policy_dir = profile_path.AppendASCII("User Policy");
  ASSERT_TRUE(base::CreateDirectory(policy_dir));
  base::FilePath policy_file = policy_dir.AppendASCII("Policy");
  base::FilePath key_file = policy_dir.AppendASCII("Key");

  // Create a policy cache file that can't be parsed, so that loading it fails
  // with STATUS_LOAD_ERROR.
  ASSERT_TRUE(base::WriteFile(policy_file, "bogus_data"));

  // Build a UserCloudPolicyStore backed by this policy file.
  auto real_store = std::make_unique<UserCloudPolicyStore>(
      policy_file, key_file, dm_protocol::GetChromeUserPolicyType(),
      base::SingleThreadTaskRunner::GetCurrentDefault());

  auto real_manager = std::make_unique<UserCloudPolicyManager>(
      std::move(real_store), nullptr, base::FilePath(), nullptr,
      base::SingleThreadTaskRunner::GetCurrentDefault(),
      network::TestNetworkConnectionTracker::CreateGetter());

  auto prefs = std::make_unique<sync_preferences::TestingPrefServiceSyncable>();
  RegisterUserProfilePrefs(prefs->registry());

  TestingProfile::TestingFactories testing_factories =
      IdentityTestEnvironmentProfileAdaptor::
          GetIdentityTestEnvironmentFactoriesWithAppendedFactories(
              {TestingProfile::TestingFactory{
                  ChromeSigninClientFactory::GetInstance(),
                  base::BindRepeating(&signin::BuildTestSigninClient)}});

  TestingProfile::Builder builder;
  builder.SetPath(profile_path);
  builder.SetPrefService(std::move(prefs));
  builder.AddTestingFactories(std::move(testing_factories));
  builder.SetUserCloudPolicyManager(std::move(real_manager));

  std::unique_ptr<TestingProfile> test_profile =
      IdentityTestEnvironmentProfileAdaptor::
          CreateProfileForIdentityTestEnvironment(builder);
  ASSERT_TRUE(test_profile);

  UserPolicySigninService* signin_service =
      UserPolicySigninServiceFactory::GetForProfile(test_profile.get());
  ASSERT_TRUE(signin_service);
  signin_service->set_profile_can_be_managed_for_testing(true);

  IdentityTestEnvironmentProfileAdaptor test_env_adaptor(test_profile.get());
  signin::IdentityTestEnvironment* test_identity_env =
      test_env_adaptor.identity_test_env();

  UserCloudPolicyManager* manager = test_profile->GetUserCloudPolicyManager();
  ASSERT_TRUE(manager);
  manager->Init(&schema_registry_);

  // Pre-populate kLastPolicyCheckTime to simulate a past check.
  const int64_t initial_check_time = (base::Time::Now() - base::Hours(1))
                                         .ToDeltaSinceWindowsEpoch()
                                         .InMicroseconds();
  test_profile->GetPrefs()->SetInt64(policy_prefs::kLastPolicyCheckTime,
                                     initial_check_time);
  EXPECT_NE(0, test_profile->GetPrefs()->GetInt64(
                   policy_prefs::kLastPolicyCheckTime));

  // Sign in to Chrome.
  test_identity_env->MakePrimaryAccountAvailable(kTestUser,
                                                 signin::ConsentLevel::kSignin);
  test_identity_env->SetRefreshTokenForPrimaryAccount();
  signin_service->OnProfileReady(test_profile.get());
  ASSERT_TRUE(manager->core()->service());

  // Wait for the policy store load to complete.
  base::test::TestFuture<void> store_done;
  StoreLoadObserver store_observer(store_done.GetRepeatingCallback());
  manager->core()->store()->AddObserver(&store_observer);
  if (manager->core()->store()->is_initialized()) {
    store_done.SetValue();
  } else {
    EXPECT_TRUE(store_done.Wait());
  }
  manager->core()->store()->RemoveObserver(&store_observer);
  EXPECT_EQ(CloudPolicyStore::STATUS_LOAD_ERROR,
            manager->core()->store()->status());

  // On store load error, registration is triggered immediately, which updates
  // kLastPolicyCheckTime to current time.
  EXPECT_GT(
      test_profile->GetPrefs()->GetInt64(policy_prefs::kLastPolicyCheckTime),
      initial_check_time);
  // Furthermore, registration request should be immediately active.
  EXPECT_TRUE(
      test_env_adaptor.identity_test_env()->IsAccessTokenRequestPending() ||
      test_url_loader_factory_.NumPending() > 0);
}

TEST_F(UserPolicySigninServiceTest,
       SignOutPreservesPerAccountDeviceSignalsConsent) {
  TestingProfileManager testing_profile_manager(
      TestingBrowserProcess::GetGlobal());
  ASSERT_TRUE(testing_profile_manager.SetUp());
  ASSERT_TRUE(g_browser_process->profile_manager());

  std::unique_ptr<UserCloudPolicyManager> cloud_policy_manager =
      BuildCloudPolicyManager();
  auto* test_mock_store = static_cast<MockUserCloudPolicyStore*>(
      cloud_policy_manager->core()->store());

  TestingProfile::Builder builder;
  builder.SetProfileName("test_profile");
  builder.AddTestingFactories(
      IdentityTestEnvironmentProfileAdaptor::
          GetIdentityTestEnvironmentFactoriesWithAppendedFactories(
              {TestingProfile::TestingFactory{
                  ChromeSigninClientFactory::GetInstance(),
                  base::BindRepeating(&signin::BuildTestSigninClient)}}));
  builder.SetUserCloudPolicyManager(std::move(cloud_policy_manager));

  EXPECT_CALL(*test_mock_store, Clear());
  TestingProfile* test_profile = testing_profile_manager.CreateTestingProfile(
      std::move(builder), u"test_profile", 0);
  ASSERT_TRUE(test_profile);
  test_profile->GetUserCloudPolicyManager()->Init(&schema_registry_);
  Mock::VerifyAndClearExpectations(test_mock_store);

  IdentityTestEnvironmentProfileAdaptor test_env_adaptor(test_profile);
  signin::IdentityTestEnvironment* test_identity_env =
      test_env_adaptor.identity_test_env();

  ProfileAttributesEntry* entry =
      testing_profile_manager.profile_attributes_storage()
          ->GetProfileAttributesWithPath(test_profile->GetPath());
  ASSERT_TRUE(entry);

  test_identity_env->MakePrimaryAccountAvailable(kTestUser,
                                                 signin::ConsentLevel::kSignin);
  const GaiaId gaia_id =
      test_identity_env->identity_manager()
          ->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin)
          .gaia;
  ASSERT_FALSE(gaia_id.empty());

  entry->SetUserAcceptedAccountManagement(true);
  ASSERT_TRUE(entry->UserAcceptedAccountManagement());

  SigninPrefs(*test_profile->GetPrefs())
      .SetDeviceSignalsPermanentConsentReceived(gaia_id, true);
  ASSERT_TRUE(SigninPrefs(*test_profile->GetPrefs())
                  .GetDeviceSignalsPermanentConsentReceived(gaia_id));

  EXPECT_CALL(*test_mock_store, Clear());
  test_identity_env->ClearPrimaryAccount();

  EXPECT_FALSE(entry->UserAcceptedAccountManagement());
  EXPECT_TRUE(SigninPrefs(*test_profile->GetPrefs())
                  .GetDeviceSignalsPermanentConsentReceived(gaia_id));
}
#endif  // BUILDFLAG(IS_ANDROID)

}  // namespace

}  // namespace policy
