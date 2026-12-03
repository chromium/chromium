// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/policy/model/cloud/user_policy_signin_service.h"

#import <cstdint>
#import <memory>
#import <utility>

#import "base/files/file_path.h"
#import "base/functional/bind.h"
#import "base/memory/raw_ptr.h"
#import "base/run_loop.h"
#import "base/task/single_thread_task_runner.h"
#import "base/test/bind.h"
#import "base/test/scoped_feature_list.h"
#import "base/time/time.h"
#import "components/enterprise/browser/groups/enterprise_groups_handler.h"
#import "components/enterprise/browser/groups/groups_features.h"
#import "components/policy/core/browser/browser_policy_connector.h"
#import "components/policy/core/browser/cloud/user_policy_signin_service_util.h"
#import "components/policy/core/common/cloud/cloud_external_data_manager.h"
#import "components/policy/core/common/cloud/cloud_policy_constants.h"
#import "components/policy/core/common/cloud/cloud_policy_store.h"
#import "components/policy/core/common/cloud/mock_device_management_service.h"
#import "components/policy/core/common/cloud/mock_user_cloud_policy_store.h"
#import "components/policy/core/common/cloud/user_cloud_policy_manager.h"
#import "components/policy/core/common/policy_pref_names.h"
#import "components/policy/core/common/schema_registry.h"
#import "components/prefs/pref_service.h"
#import "components/signin/public/base/consent_level.h"
#import "components/signin/public/identity_manager/identity_test_environment.h"
#import "google_apis/gaia/gaia_constants.h"
#import "google_apis/gaia/gaia_urls.h"
#import "google_apis/gaia/google_service_auth_error.h"
#import "ios/chrome/browser/enterprise/identifiers/profile_id_service_factory_ios.h"
#import "ios/chrome/browser/policy/model/browser_policy_connector_ios.h"
#import "ios/chrome/browser/policy/model/cloud/user_policy_constants.h"
#import "ios/chrome/browser/policy/model/cloud/user_policy_signin_service_factory.h"
#import "ios/chrome/browser/policy/model/device_management_service_configuration_ios.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/chrome/test/testing_application_context.h"
#import "ios/web/public/test/web_task_environment.h"
#import "net/base/net_errors.h"
#import "net/http/http_status_code.h"
#import "services/network/public/cpp/weak_wrapper_shared_url_loader_factory.h"
#import "services/network/test/test_network_connection_tracker.h"
#import "services/network/test/test_url_loader_factory.h"
#import "testing/gmock/include/gmock/gmock.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"

using testing::_;
using testing::AnyNumber;
using testing::Mock;
using testing::SaveArg;

namespace policy {

constexpr char kManagedTestUser[] = "testuser@test.com";

constexpr char kUnmanagedTestUser[] = "testuser@gmail.com";

constexpr char kHostedDomainResponse[] = R"(
    {
      "hd": "test.com"
    })";

constexpr char kDmToken[] = "dm_token";

constexpr char kUserAffiliationId[] = "user-affiliation-id";

// Builds and returns a UserCloudPolicyManager for testing.
std::unique_ptr<UserCloudPolicyManager> BuildCloudPolicyManager() {
  auto store = std::make_unique<MockUserCloudPolicyStore>(
      dm_protocol::GetChromeUserPolicyType());
  EXPECT_CALL(*store, Load()).Times(AnyNumber());

  return std::make_unique<UserCloudPolicyManager>(
      std::move(store), /*extension_install_store=*/nullptr, base::FilePath(),
      /*cloud_external_data_manager=*/nullptr,
      base::SingleThreadTaskRunner::GetCurrentDefault(),
      network::TestNetworkConnectionTracker::CreateGetter());
}

class UserPolicySigninServiceTest : public PlatformTest {
 public:
  UserPolicySigninServiceTest()
      : test_account_id_(AccountId::FromUserEmailGaiaId(
            kManagedTestUser,
            signin::GetTestGaiaIdForEmail(kManagedTestUser))),
        register_completed_(false) {
    scoped_feature_list_.InitAndEnableFeature(
        enterprise_groups::kEnterpriseGroupsExperiments);
  }

  MOCK_METHOD1(OnPolicyRefresh, void(bool));

  // Called when the user policy registration is completed.
  void OnRegisterCompleted(
      const std::string& dm_token,
      const std::string& client_id,
      const std::vector<std::string>& user_affiliation_ids) {
    register_completed_ = true;
    dm_token_ = dm_token;
    client_id_ = client_id;
    user_affiliation_ids_ = user_affiliation_ids;
  }

  // Registers the `kManagedTestUser` for user policy.
  void RegisterPolicyClientWithCallback(UserPolicySigninService* service,
                                        const AccountInfo& account_info) {
    UserPolicySigninServiceBase::PolicyRegistrationCallback callback =
        base::BindOnce(&UserPolicySigninServiceTest::OnRegisterCompleted,
                       base::Unretained(this));
    service->RegisterForPolicyWithAccountId(
        kManagedTestUser, account_info.GetAccountId(),
        /*is_registration_for_management_consistency_check=*/false,
        std::move(callback));
    ASSERT_TRUE(IsRequestActive());
  }

  void SetUp() override {
    device_management_service_.ScheduleInitialization(0);
    base::RunLoop().RunUntilIdle();
    BrowserPolicyConnector::SetDeviceManagementServiceForTesting(
        &device_management_service_);

    pref_service_ = TestingApplicationContext::GetGlobal()->GetLocalState();
    TestingApplicationContext::GetGlobal()->GetBrowserPolicyConnector()->Init(
        pref_service_,
        TestingApplicationContext::GetGlobal()->GetSharedURLLoaderFactory());

    TestProfileIOS::Builder builder;
    builder.SetUserCloudPolicyManager(BuildCloudPolicyManager());
    builder.SetSharedURLLoaderFactory(
        test_url_loader_factory_.GetSafeWeakWrapper());
    profile_ = std::move(builder).Build();

    manager_ = profile_->GetUserCloudPolicyManager();
    DCHECK(manager_);
    manager_->Init(&schema_registry_);
    mock_store_ =
        static_cast<MockUserCloudPolicyStore*>(manager_->core()->store());
    DCHECK(mock_store_);
    enterprise_groups_profile_handler_ =
        std::make_unique<EnterpriseGroupsProfileHandler>(
            manager_->core(), pref_service_, profile_->GetProfileName());

    // Verify that the UserCloudPolicyManager core services aren't initialized
    // before creating the user policy service.
    ASSERT_FALSE(manager_->core()->service());
  }

  void TearDown() override {
    if (user_policy_signin_service_) {
      user_policy_signin_service_->Shutdown();
    }
    user_policy_signin_service_.reset();
    manager_->Shutdown();
    enterprise_groups_profile_handler_->Shutdown();
    enterprise_groups_profile_handler_.reset();

    BrowserPolicyConnector::SetDeviceManagementServiceForTesting(nullptr);

    mock_store_ = nullptr;
    manager_ = nullptr;
    profile_.reset();
    TestingApplicationContext::GetGlobal()
        ->GetBrowserPolicyConnector()
        ->Shutdown();
    base::RunLoop run_loop;
    run_loop.RunUntilIdle();
  }

  // Returns true if there is at least one request that is currently pending in
  // the URL loader.
  bool IsRequestActive() {
    if (identity_test_env()->IsAccessTokenRequestPending()) {
      return true;
    }
    return test_url_loader_factory_.NumPending() > 0;
  }

  // Makes the oauth token fetch that is pending a success.
  void MakeOAuthTokenFetchSucceed() {
    ASSERT_TRUE(IsRequestActive());
    identity_test_env()
        ->WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
            "access_token", base::Time::Now());
  }

  // Makes the oauth token fetch that is pending a failure.
  void MakeOAuthTokenFetchFail() {
    ASSERT_TRUE(identity_test_env()->IsAccessTokenRequestPending());
    identity_test_env()
        ->WaitForAccessTokenRequestIfNecessaryAndRespondWithError(
            GoogleServiceAuthError::FromServiceError("fail"));
  }

  // Makes the user info request respond with the hosted domain info. Set
  // `is_hosted_domain` to true to fill hosted domain info in the response. The
  // response will be empty is set to false.
  void ReportHostedDomainStatus(bool is_hosted_domain) {
    ASSERT_TRUE(IsRequestActive());
    ASSERT_TRUE(test_url_loader_factory_.SimulateResponseForPendingRequest(
        GaiaUrls::GetInstance()->oauth_user_info_url().spec(),
        is_hosted_domain ? kHostedDomainResponse : "{}"));
  }

  // Simulates the flow that registrates an account for user policy.
  void RegisterForPolicyAndSignin() {
    EXPECT_CALL(*this, OnPolicyRefresh(true)).Times(0);
    // Sign in to Chrome.
    AccountInfo account_info = identity_test_env()->MakePrimaryAccountAvailable(
        kManagedTestUser, signin::ConsentLevel::kSignin);
    RegisterPolicyClientWithCallback(user_policy_signin_service_.get(),
                                     account_info);

    DoPendingRegistration(/*with_dm_token=*/true,
                          /*with_oauth_token_success=*/true);

    EXPECT_TRUE(register_completed_);
    EXPECT_EQ(dm_token_, kDmToken);
    std::vector<std::string> expected_user_affiliation_ids = {
        kUserAffiliationId};
    EXPECT_EQ(user_affiliation_ids_, expected_user_affiliation_ids);
  }

  signin::IdentityTestEnvironment* identity_test_env() {
    return &identity_test_env_;
  }

  // Initialize the UserPolicySigninService by creating the instance of the
  // service that is hold by `user_policy_signin_service_`.
  void InitUserPolicySigninService() {
    user_policy_signin_service_ = std::make_unique<UserPolicySigninService>(
        profile_->GetPrefs(), pref_service_,
        enterprise::ProfileIdServiceFactoryIOS::GetForProfile(profile_.get()),
        &device_management_service_, profile_->GetUserCloudPolicyManager(),
        identity_test_env_.identity_manager(),
        enterprise_groups_profile_handler_.get(),
        profile_->GetSharedURLLoaderFactory());
  }

  // Sets `policy_prefs::kLastPolicyCheckTime` on `prefs` to one hour ago and
  // returns the serialized timestamp value.
  int64_t SetRecentLastPolicyCheckTime(PrefService* prefs) {
    const int64_t check_time = (base::Time::Now() - base::Hours(1))
                                   .ToDeltaSinceWindowsEpoch()
                                   .InMicroseconds();
    prefs->SetInt64(policy_prefs::kLastPolicyCheckTime, check_time);
    return check_time;
  }

  // Does and complete the registration job that was queued and that is
  // currently pending.
  void DoPendingRegistration(bool with_dm_token,
                             bool with_oauth_token_success) {
    if (with_oauth_token_success) {
      MakeOAuthTokenFetchSucceed();
    } else {
      MakeOAuthTokenFetchFail();
      ASSERT_FALSE(IsRequestActive());
      return;
    }

    // When the user is from a hosted domain, this should kick off client
    // registration.
    DeviceManagementService::JobConfiguration::JobType job_type =
        DeviceManagementService::JobConfiguration::TYPE_INVALID;
    DeviceManagementService::JobForTesting job;
    EXPECT_CALL(job_creation_handler_, OnJobCreation)
        .WillOnce(DoAll(device_management_service_.CaptureJobType(&job_type),
                        SaveArg<0>(&job)));

    // Mimic the user being a hosted domain - this should cause a Register()
    // call.
    ReportHostedDomainStatus(true);

    // Should have no more outstanding requests.
    ASSERT_FALSE(IsRequestActive());
    Mock::VerifyAndClearExpectations(this);
    ASSERT_TRUE(job.IsActive());
    EXPECT_EQ(DeviceManagementService::JobConfiguration::TYPE_REGISTRATION,
              job_type);

    enterprise_management::DeviceManagementResponse dm_response;
    if (with_dm_token) {
      auto* register_response = dm_response.mutable_register_response();
      register_response->set_device_management_token(kDmToken);
      register_response->set_enrollment_type(
          enterprise_management::DeviceRegisterResponse::ENTERPRISE);
      register_response->add_user_affiliation_ids(kUserAffiliationId);
    }
    device_management_service_.SendJobOKNow(&job, dm_response);
  }

 protected:
  web::WebTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  raw_ptr<PrefService> pref_service_;

  std::unique_ptr<TestProfileIOS> profile_;
  raw_ptr<MockUserCloudPolicyStore> mock_store_ = nullptr;  // Not owned.
  SchemaRegistry schema_registry_;
  raw_ptr<UserCloudPolicyManager> manager_ = nullptr;  // Not owned.

  // Used in conjunction with OnRegisterCompleted() to test client registration
  // callbacks.
  std::string dm_token_;
  std::string client_id_;
  std::vector<std::string> user_affiliation_ids_;

  // AccountId for the test user.
  AccountId test_account_id_;

  // True if OnRegisterCompleted() was called.
  bool register_completed_;

  testing::StrictMock<MockJobCreationHandler> job_creation_handler_;
  FakeDeviceManagementService device_management_service_{
      &job_creation_handler_};
  std::unique_ptr<EnterpriseGroupsProfileHandler>
      enterprise_groups_profile_handler_;

  network::TestURLLoaderFactory test_url_loader_factory_;
  signin::IdentityTestEnvironment identity_test_env_;
  std::unique_ptr<UserPolicySigninService> user_policy_signin_service_;
  base::test::ScopedFeatureList scoped_feature_list_;
};

// Tests that the user policy manager isn't initialized when initializing the
// user policy service with a signed-out user.
TEST_F(UserPolicySigninServiceTest, DontRegister_BecauseUserSignedOut) {
  // Verify that the user isn't signed in before starting the user policy
  // service.
  ASSERT_FALSE(identity_test_env()->identity_manager()->HasPrimaryAccount(
      signin::ConsentLevel::kSignin));

  // Initialize UserPolicySigninService without a signed-in account which should
  // result in shutting down the manager.
  EXPECT_CALL(*mock_store_, Clear());
  InitUserPolicySigninService();
  Mock::VerifyAndClearExpectations(mock_store_);

  // Expect that the UserCloudPolicyManager isn't initialized because the user
  // wasn't signed in, hence not eligible for user policy.
  EXPECT_FALSE(manager_->core()->service());
  EXPECT_FALSE(enterprise_groups_profile_handler_->IsObserving());
}

// Tests that the user policy manager isn't initialized when initializing the
// user policy service with a user that is signed in with an unmanaged account
// that is not eligible for user policy.
TEST_F(UserPolicySigninServiceTest, DontRegister_BecauseUnmanagedAccount) {
  // Set the user as signed in with an unmanaged account.
  AccountInfo account_info =
      identity_test_env()->MakeAccountAvailable(kUnmanagedTestUser);
  identity_test_env()->SetPrimaryAccount(kUnmanagedTestUser,
                                         signin::ConsentLevel::kSignin);

  // Initialize the UserPolicySigninService with a signed-in account that is
  // unmanaged which should result in shutting down the manager.
  InitUserPolicySigninService();

  // Expect that the UserCloudPolicyManager isn't initialized because the user
  // was using an unmanaged account, hence not eligible for user policy.
  EXPECT_FALSE(manager_->core()->service());
  EXPECT_FALSE(enterprise_groups_profile_handler_->IsObserving());
}

// Tests that the registration for user policy and the initialization of the
// user policy manager is done when the user is signed in.
TEST_F(UserPolicySigninServiceTest, RegisterAndInitializeManager_AtInit) {
  // Set the user as signed in.
  AccountInfo account_info =
      identity_test_env()->MakeAccountAvailable(kManagedTestUser);
  identity_test_env()->SetPrimaryAccount(kManagedTestUser,
                                         signin::ConsentLevel::kSignin);

  // Mark the store as loaded to allow registration during the initialization of
  // the user policy service.
  mock_store_->NotifyStoreLoaded();

  // Initialize the UserPolicySigninService while the user is signed in and is
  // eligible for user policy. This will kick off the asynchronous registration
  // process.
  InitUserPolicySigninService();

  // Run the delayed task to start the registration by fast forwarding the task
  // runner clock.
  task_environment_.FastForwardBy(
      GetTryRegistrationDelayFromPrefs(profile_->GetPrefs()));

  // Do the pending registration that was queued in the initialization of the
  // service.
  DoPendingRegistration(/*with_dm_token=*/true,
                        /*with_oauth_token_success=*/true);
  // Verify that the client is registered after the initialization.
  ASSERT_TRUE(manager_->core()->client()->is_registered());

  // Expect the UserCloudPolicyManager to be initialized when creating the
  // service because the user is signed in and eligible for user policy.
  EXPECT_EQ(mock_store_->signin_account_id(), test_account_id_);
  ASSERT_TRUE(manager_->core()->service());
  EXPECT_TRUE(enterprise_groups_profile_handler_->IsObserving());

  // Expect sign-out to clear the policy from the store and shutdown the
  // UserCloudPolicyManager.
  EXPECT_CALL(*mock_store_, Clear());
  identity_test_env()->ClearPrimaryAccount();
  ASSERT_FALSE(manager_->core()->service());
  EXPECT_FALSE(enterprise_groups_profile_handler_->IsObserving());
}

// Tests that registration is still possible after the manager was shutdown
// because of sign-out.
TEST_F(UserPolicySigninServiceTest, RegisterAndInitializeManager_AfterSignOut) {
  // Explicitly forcing this call is necessary for the clearing of the primary
  // account to result in the account being fully removed in this testing
  // context.
  identity_test_env()->EnableRemovalOfExtendedAccountInfo();

  // Set the user as signed in.
  AccountInfo account_info =
      identity_test_env()->MakeAccountAvailable(kManagedTestUser);
  identity_test_env()->SetPrimaryAccount(kManagedTestUser,
                                         signin::ConsentLevel::kSignin);

  // Mark the store as loaded to allow registration during the initialization of
  // the user policy service.
  mock_store_->NotifyStoreLoaded();

  // Initialize the UserPolicySigninService while the user is signed in and is
  // eligible for user policy. This will kick off the asynchronous registration
  // process.
  InitUserPolicySigninService();

  // Register.
  task_environment_.FastForwardBy(
      GetTryRegistrationDelayFromPrefs(profile_->GetPrefs()));
  DoPendingRegistration(/*with_dm_token=*/true,
                        /*with_oauth_token_success=*/true);
  ASSERT_TRUE(manager_->core()->client()->is_registered());

  // Expect the UserCloudPolicyManager to be initialized when creating the
  // service because the user is signed in and eligible for user policy.
  EXPECT_EQ(mock_store_->signin_account_id(), test_account_id_);
  ASSERT_TRUE(manager_->core()->service());

  // Sign out. This should shutdown the manager and clear the policy data store.
  EXPECT_CALL(*mock_store_, Clear());
  identity_test_env()->ClearPrimaryAccount();
  ASSERT_FALSE(manager_->core()->service());

  // Verify the registration can still be done.
  RegisterForPolicyAndSignin();
  EXPECT_TRUE(register_completed_);
  EXPECT_EQ(dm_token_, kDmToken);
}

// Tests that registration errors can be handled.
TEST_F(UserPolicySigninServiceTest, CanHandleError_Register) {
  // Explicitly forcing this call is necessary for the clearing of the primary
  // account to result in the account being fully removed in this testing
  // context.
  identity_test_env()->EnableRemovalOfExtendedAccountInfo();

  // Set the user as signed in.
  AccountInfo account_info =
      identity_test_env()->MakeAccountAvailable(kManagedTestUser);
  identity_test_env()->SetPrimaryAccount(kManagedTestUser,
                                         signin::ConsentLevel::kSignin);

  // Mark the store as loaded to allow registration during the initialization of
  // the user policy service.
  mock_store_->NotifyStoreLoaded();

  // Initialize the UserPolicySigninService while the user is signed in and is
  // eligible for user policy. This will kick off the asynchronous registration
  // process.
  InitUserPolicySigninService();

  // Register with failure.
  task_environment_.FastForwardBy(
      GetTryRegistrationDelayFromPrefs(profile_->GetPrefs()));
  DoPendingRegistration(/*with_dm_token=*/false,
                        /*with_oauth_token_success=*/true);

  // Verify that the client doesn't declare itself as registered.
  ASSERT_FALSE(manager_->core()->client()->is_registered());

  // The manager should still be initialized despite the failed registration.
  EXPECT_EQ(mock_store_->signin_account_id(), test_account_id_);
  ASSERT_TRUE(manager_->core()->service());
}

// Tests that oauth token errors can be handled.
TEST_F(UserPolicySigninServiceTest, CanHandleError_OauthToken) {
  // Explicitly forcing this call is necessary for the clearing of the primary
  // account to result in the account being fully removed in this testing
  // context.
  identity_test_env()->EnableRemovalOfExtendedAccountInfo();

  // Set the user as signed in.
  AccountInfo account_info =
      identity_test_env()->MakeAccountAvailable(kManagedTestUser);
  identity_test_env()->SetPrimaryAccount(kManagedTestUser,
                                         signin::ConsentLevel::kSignin);

  // Mark the store as loaded to allow registration during the initialization of
  // the user policy service.
  mock_store_->NotifyStoreLoaded();

  // Initialize the UserPolicySigninService while the user is signed in and is
  // eligible for user policy. This will kick off the asynchronous registration
  // process.
  InitUserPolicySigninService();

  // Register with failure.
  task_environment_.FastForwardBy(
      GetTryRegistrationDelayFromPrefs(profile_->GetPrefs()));
  DoPendingRegistration(/*with_dm_token=*/true,
                        /*with_oauth_token_success=*/false);

  // Verify that the client doesn't declare itself as registered.
  ASSERT_FALSE(manager_->core()->client()->is_registered());

  // The manager should still be initialized despite the failed registration.
  EXPECT_EQ(mock_store_->signin_account_id(), test_account_id_);
  ASSERT_TRUE(manager_->core()->service());
}

// Tests that the delayed registration task is cancelled when the service is
// shut down.
TEST_F(UserPolicySigninServiceTest, IgnorePendingRegistrationAfterShutdown) {
  // Explicitly forcing this call is necessary for the clearing of the primary
  // account to result in the account being fully removed in this testing
  // context.
  identity_test_env()->EnableRemovalOfExtendedAccountInfo();

  // Set the user as signed in.
  AccountInfo account_info =
      identity_test_env()->MakeAccountAvailable(kManagedTestUser);
  identity_test_env()->SetPrimaryAccount(kManagedTestUser,
                                         signin::ConsentLevel::kSignin);

  // Mark the store as loaded to allow registration during the initialization of
  // the user policy service.
  mock_store_->NotifyStoreLoaded();

  // Initialize the UserPolicySigninService while the user is signed in and is
  // eligible for user policy. This will kick off the asynchronous registration
  // process.
  InitUserPolicySigninService();

  // Expect the UserCloudPolicyManager to be initialized when creating the
  // service because the user is signed in and eligible for user policy.
  EXPECT_EQ(mock_store_->signin_account_id(), test_account_id_);
  ASSERT_TRUE(manager_->core()->service());

  // Sign out and verify that the manager is shutdown.
  EXPECT_CALL(*mock_store_, Clear());
  identity_test_env()->ClearPrimaryAccount();
  ASSERT_FALSE(manager_->core()->service());

  // Fast forward to reach the delay that would normally trigger
  // RegisterCloudPolicyService().
  task_environment_.FastForwardBy(
      GetTryRegistrationDelayFromPrefs(profile_->GetPrefs()));

  // Verify that no registration takes place because the task was cancelled.
  EXPECT_FALSE(IsRequestActive());
}

// Tests that registration starts right away when the policy cache fails to
// load, even if the last registration attempt was recent.
TEST_F(UserPolicySigninServiceTest, RegisterImmediately_WhenCacheLoadFails) {
  identity_test_env()->MakePrimaryAccountAvailable(
      kManagedTestUser, signin::ConsentLevel::kSignin);
  const int64_t last_check_time =
      SetRecentLastPolicyCheckTime(profile_->GetPrefs());
  ASSERT_GE(GetTryRegistrationDelayFromPrefs(profile_->GetPrefs()),
            base::Hours(23));

  // Initialize the service while the policy cache is still loading.
  InitUserPolicySigninService();
  ASSERT_TRUE(manager_->core()->service());
  EXPECT_FALSE(IsRequestActive());

  // Registration starts as soon as the cache fails to load, without advancing
  // the clock.
  mock_store_->status_ = CloudPolicyStore::STATUS_LOAD_ERROR;
  mock_store_->NotifyStoreError();
  EXPECT_TRUE(IsRequestActive());
  EXPECT_GT(profile_->GetPrefs()->GetInt64(policy_prefs::kLastPolicyCheckTime),
            last_check_time);

  DoPendingRegistration(/*with_dm_token=*/true,
                        /*with_oauth_token_success=*/true);
  EXPECT_TRUE(manager_->core()->client()->is_registered());
}

// Tests that the registration delay still applies when the policy cache loads
// successfully, even if it holds no policy.
TEST_F(UserPolicySigninServiceTest, DelayRegistration_WhenCacheLoadSucceeds) {
  identity_test_env()->MakePrimaryAccountAvailable(
      kManagedTestUser, signin::ConsentLevel::kSignin);
  SetRecentLastPolicyCheckTime(profile_->GetPrefs());
  const base::TimeDelta delay =
      GetTryRegistrationDelayFromPrefs(profile_->GetPrefs());
  ASSERT_GE(delay, base::Hours(23));

  mock_store_->NotifyStoreLoaded();
  InitUserPolicySigninService();
  EXPECT_FALSE(IsRequestActive());

  task_environment_.FastForwardBy(base::Hours(1));
  EXPECT_FALSE(IsRequestActive());

  // Registration starts once the delay has elapsed.
  task_environment_.FastForwardBy(delay - base::Hours(1));
  EXPECT_TRUE(IsRequestActive());

  DoPendingRegistration(/*with_dm_token=*/true,
                        /*with_oauth_token_success=*/true);
  EXPECT_TRUE(manager_->core()->client()->is_registered());
}

}  // namespace policy
