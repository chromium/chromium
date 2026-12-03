// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ash/login/demo_mode/demo_login_controller.h"

#include <memory>
#include <string>
#include <utility>

#include "ash/constants/ash_features.h"
#include "ash/constants/ash_pref_names.h"
#include "ash/metrics/demo_session_metrics_recorder.h"
#include "base/files/file_path.h"
#include "base/logging.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/metrics/user_metrics.h"
#include "base/run_loop.h"
#include "base/strings/stringprintf.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/metrics/user_action_tester.h"
#include "base/test/mock_callback.h"
#include "base/test/mock_log.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/ash/login/existing_user_controller.h"
#include "chrome/browser/ash/policy/core/browser_policy_connector_ash.h"
#include "chrome/browser/ash/settings/device_settings_service.h"
#include "chrome/browser/ash/settings/scoped_cros_settings_test_helper.h"
#include "chrome/browser/ash/settings/scoped_test_device_settings_service.h"
#include "chrome/browser/ash/settings/scoped_testing_cros_settings.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/browser_process_platform_part.h"
#include "chrome/browser/global_features.h"
#include "chrome/browser/ui/ash/login/mock_login_display_host.h"
#include "chrome/browser/ui/ash/login/user_adding_screen.h"
#include "chrome/test/base/browser_process_platform_part_test_api_chromeos.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chromeos/ash/components/dbus/dbus_thread_manager.h"
#include "chromeos/ash/components/dbus/session_manager/fake_session_manager_client.h"
#include "chromeos/ash/components/demo_mode/utils/demo_session_utils.h"
#include "chromeos/ash/components/install_attributes/stub_install_attributes.h"
#include "chromeos/ash/components/policy/device_local_account/device_local_account_type.h"
#include "chromeos/ash/components/settings/cros_settings_names.h"
#include "chromeos/ash/components/system/fake_statistics_provider.h"
#include "chromeos/dbus/power/fake_power_manager_client.h"
#include "chromeos/dbus/power/power_policy_controller.h"
#include "components/account_id/account_id.h"
#include "components/component_updater/ash/fake_component_manager_ash.h"
#include "components/metrics/metrics_service.h"
#include "components/metrics/metrics_state_manager.h"
#include "components/metrics/test/test_enabled_state_provider.h"
#include "components/metrics/test/test_metrics_service_client.h"
#include "components/policy/core/common/cloud/cloud_policy_constants.h"
#include "components/policy/core/common/cloud/mock_cloud_policy_client.h"
#include "components/policy/core/common/cloud/mock_cloud_policy_manager.h"
#include "components/policy/core/common/cloud/mock_cloud_policy_service.h"
#include "components/policy/core/common/cloud/mock_cloud_policy_store.h"
#include "components/prefs/pref_service.h"
#include "components/session_manager/core/fake_session_manager_delegate.h"
#include "components/session_manager/core/session_manager.h"
#include "components/user_manager/fake_user_manager_delegate.h"
#include "components/user_manager/multi_user/multi_user_sign_in_policy_controller.h"
#include "components/user_manager/scoped_user_manager.h"
#include "components/user_manager/test_helper.h"
#include "components/user_manager/user_manager.h"
#include "components/user_manager/user_manager_impl.h"
#include "content/public/test/browser_task_environment.h"
#include "google_apis/gaia/gaia_id.h"
#include "google_apis/google_api_keys.h"
#include "net/base/url_util.h"
#include "net/http/http_status_code.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "services/network/public/cpp/weak_wrapper_shared_url_loader_factory.h"
#include "services/network/test/test_url_loader_factory.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace ash {

namespace {
constexpr char kValidGaiaCreds[] =
    R"({
      "username":"example@gmail.com",
      "obfuscatedGaiaId":"%s",
      "authorizationCode":"abc"
    })";

constexpr char kInValidGaiaCreds[] =
    R"({
      "username":"example@gmail.com",
      "gaia_id":"123"
    })";

constexpr char kServerError[] =
    R"({
        "error": {
          "code": 500,
           "message": "Internal error encountered.",
           "status": "INTERNAL",
           "detail":[]
          }
    })";

constexpr char kSetupDemoAccountFailedRetriableResponse[] =
    R"({
      "retryDetails":{},
      "status":{
        "code":8
      }
    })";

constexpr char kSetupDemoAccountUrl[] =
    "https://demomode-pa.googleapis.com/v1/accounts";

constexpr char kCleanUpDemoAccountUrl[] =
    "https://demomode-pa.googleapis.com/v1/accounts:remove";

constexpr char kApiKeyParam[] = "key";

constexpr char kPublicAccountUserId[] = "public_session_user@localhost";

constexpr GaiaId::Literal kTestGaiaId("123");
constexpr char kTestEmail[] = "example@gmail.com";
constexpr char kSessionId[] = "session_id";

constexpr char kSetupDemoAccountRequestResultHistogram[] =
    "DemoMode.SignedIn.Request.SetupResult";
constexpr char kCleanupDemoAccountRequestResultHistogram[] =
    "DemoMode.SignedIn.Request.CleanupResult";

constexpr base::TimeDelta kConnectPolicyManagerTimeout = base::Seconds(5);

constexpr char kCloudPolicyConnectionTimeoutAction[] =
    "DemoMode.CloudPolicyConnectionTimeout";

}  // namespace

class DemoLoginControllerTest : public testing::Test {
 protected:
  ash::MockLoginDisplayHost& login_display_host() {
    return mock_login_display_host_;
  }

  DemoLoginController* GetDemoLoginController() {
    return existing_user_controller_->GetDemoLoginControllerForTest();
  }

  void SetUp() override {
    features_.InitAndEnableFeature(features::kDemoModeSignIn);

    settings_helper_.InstallAttributes()->SetDemoMode();
    ASSERT_TRUE(
        user_manager::TestHelper(user_manager_.Get())
            .AddPublicAccountUser(policy::GenerateDeviceLocalAccountUserId(
                kPublicAccountUserId,
                policy::DeviceLocalAccountType::kPublicSession)));
    // Emulate managed device.
    user_manager_->SetOwnerId(EmptyAccountId());
    settings_helper_.ReplaceDeviceSettingsProviderWithStub();

    chromeos::PowerManagerClient::InitializeFake();
    chromeos::PowerPolicyController::Initialize(
        chromeos::FakePowerManagerClient::Get());
    std::ignore = chromeos::PowerPolicyController::Get();

    base::DictValue account;
    account.Set(kAccountsPrefDeviceLocalAccountsKeyId, kPublicAccountUserId);
    account.Set(
        kAccountsPrefDeviceLocalAccountsKeyType,
        static_cast<int>(policy::DeviceLocalAccountType::kPublicSession));
    base::ListValue accounts;
    accounts.Append(std::move(account));
    settings_helper_.Set(kAccountsPrefDeviceLocalAccounts,
                         base::Value(std::move(accounts)));

    auth_events_recorder_ = ash::AuthEventsRecorder::CreateForTesting();

    TestingBrowserProcess::GetGlobal()->SetSharedURLLoaderFactory(
        test_url_loader_factory_.GetSafeWeakWrapper());

    // Needed by `UserAddingScreen`.
    browser_process_platform_part_test_api_.InitializeComponentManager(
        base::MakeRefCounted<component_updater::FakeComponentManagerAsh>());
    base::SetRecordActionTaskRunner(
        task_environment_.GetMainThreadTaskRunner());
    metrics_state_manager_ = metrics::MetricsStateManager::Create(
        TestingBrowserProcess::GetGlobal()->local_state(),
        &metrics_enabled_state_provider_,
        /*backup_registry_key=*/std::wstring(),
        /*user_data_dir=*/base::FilePath());
    metrics_service_ = std::make_unique<metrics::MetricsService>(
        metrics_state_manager_.get(), &metrics_service_client_,
        TestingBrowserProcess::GetGlobal()->local_state());
    TestingBrowserProcess::GetGlobal()->SetMetricsService(
        metrics_service_.get());
    multi_user_sign_in_policy_controller_ =
        std::make_unique<user_manager::MultiUserSignInPolicyController>(
            TestingBrowserProcess::GetGlobal()->local_state(),
            user_manager_.Get());
    TestingBrowserProcess::GetGlobal()
        ->platform_part()
        ->InitializeDeviceRestrictionScheduleController();

    // Needed by `ExistingUserController::DeviceSettingsChanged()`.
    user_adding_screen_ = std::make_unique<UserAddingScreen>(
        TestingBrowserProcess::GetGlobal()->local_state(),
        TestingBrowserProcess::GetGlobal()->metrics_service(),
        TestingBrowserProcess::GetGlobal()
            ->GetFeatures()
            ->application_locale_storage(),
        TestingBrowserProcess::GetGlobal()->shared_url_loader_factory(),
        TestingBrowserProcess::GetGlobal()
            ->platform_part()
            ->browser_policy_connector_ash(),
        TestingBrowserProcess::GetGlobal()
            ->platform_part()
            ->component_manager_ash(),
        TestingBrowserProcess::GetGlobal()
            ->platform_part()
            ->device_restriction_schedule_controller(),
        multi_user_sign_in_policy_controller_.get(),
        TestingBrowserProcess::GetGlobal()->platform_part()->GetSystemClock());
    existing_user_controller_ = std::make_unique<ExistingUserController>(
        TestingBrowserProcess::GetGlobal()->local_state(),
        TestingBrowserProcess::GetGlobal()
            ->GetFeatures()
            ->application_locale_storage(),
        TestingBrowserProcess::GetGlobal()->shared_url_loader_factory(),
        TestingBrowserProcess::GetGlobal()
            ->platform_part()
            ->browser_policy_connector_ash());

    system::StatisticsProvider::SetTestProvider(&statistics_provider_);

    ExpectGetExistingController();
  }

  void TearDown() override {
    existing_user_controller_.reset();
    user_adding_screen_.reset();
    TestingBrowserProcess::GetGlobal()->platform_part()->DestroySystemClock();
    TestingBrowserProcess::GetGlobal()
        ->platform_part()
        ->ShutdownDeviceRestrictionScheduleController();
    multi_user_sign_in_policy_controller_.reset();
    TestingBrowserProcess::GetGlobal()->SetMetricsService(nullptr);
    metrics_service_.reset();
    metrics_state_manager_.reset();
    browser_process_platform_part_test_api_.ShutdownComponentManager();
    TestingBrowserProcess::GetGlobal()->SetSharedURLLoaderFactory(nullptr);
    chromeos::PowerPolicyController::Shutdown();
    chromeos::PowerManagerClient::Shutdown();
  }

  // This will trigger `ExistingUserController:ConfigureAutoLogin` since the
  // `ExistingUserController` subscribe these settings.
  void ConfigureAutoLoginSetting() {
    settings_helper()->SetString(kAccountsPrefDeviceLocalAccountAutoLoginId,
                                 kPublicAccountUserId);
    settings_helper()->SetInteger(kAccountsPrefDeviceLocalAccountAutoLoginDelay,
                                  0);
  }

  void SetUpPolicyClient(std::string dm_token = "fake-dm-token",
                         std::string client_id = "fake-client-id") {
    std::unique_ptr<policy::MockCloudPolicyStore> store =
        std::make_unique<policy::MockCloudPolicyStore>(
            policy::dm_protocol::GetChromeUserPolicyType());
    std::unique_ptr<policy::MockCloudPolicyStore> extension_install_store =
        std::make_unique<policy::MockCloudPolicyStore>(
            policy::dm_protocol::kChromeExtensionInstallUserCloudPolicyType);
    std::unique_ptr<policy::MockCloudPolicyClient> cloud_policy_client =
        std::make_unique<policy::MockCloudPolicyClient>();
    policy::CloudPolicyClient* client_ptr = cloud_policy_client.get();
    auto service = std::make_unique<policy::MockCloudPolicyService>(
        client_ptr, store.get());

    cloud_policy_client->SetDMToken(dm_token);
    cloud_policy_client->client_id_ = client_id;

    cloud_policy_manager_ = std::make_unique<policy::MockCloudPolicyManager>(
        std::move(store), std::move(extension_install_store),
        task_environment_.GetMainThreadTaskRunner());
    cloud_policy_manager_->core()->ConnectForTesting(
        std::move(service), std::move(cloud_policy_client));

    GetDemoLoginController()->SetDeviceCloudPolicyManagerForTesting(
        cloud_policy_manager_.get());
  }

  GURL GetSetupUrl() {
    return net::AppendQueryParameter(GURL(kSetupDemoAccountUrl), kApiKeyParam,
                                     google_apis::GetAPIKey());
  }

  GURL GetCleanUpUrl() {
    return net::AppendQueryParameter(GURL(kCleanUpDemoAccountUrl), kApiKeyParam,
                                     google_apis::GetAPIKey());
  }

  // Mock a setup response return provided `gaia_id`. Verify that setup request
  // gets triggered and the login is successful.
  void MockSuccessSetupResponseAndVerifyLogin(const GaiaId& gaia_id) {
    // Mock a setup request will be success.
    test_url_loader_factory_.AddResponse(
        GetSetupUrl().spec(),
        base::StringPrintf(kValidGaiaCreds, gaia_id.ToString()));
    // Expect login if after clean up success.
    base::RunLoop loop;
    EXPECT_CALL(login_display_host(), CompleteLogin)
        .Times(1)
        .WillOnce([&](const UserContext& user_context) {
          const auto device_id = user_context.GetDeviceId();
          EXPECT_FALSE(device_id.empty());
          EXPECT_EQ(g_browser_process->local_state()->GetString(
                        prefs::kDemoModeSessionIdentifier),
                    device_id);
          EXPECT_EQ(GaiaId(g_browser_process->local_state()->GetString(
                        prefs::kDemoAccountGaiaId)),
                    gaia_id);

          loop.Quit();
        });
    loop.Run();

    EXPECT_TRUE(CrosSettings::Get()->IsUserAllowlisted(
        kTestEmail, nullptr, std::optional<user_manager::UserType>()));
  }

  void ExpectGetExistingController() {
    EXPECT_CALL(login_display_host(), GetExistingUserController())
        .WillRepeatedly(testing::Return(existing_user_controller_.get()));
  }

  ScopedCrosSettingsTestHelper* settings_helper() { return &settings_helper_; }
  ExistingUserController* existing_user_controller() {
    return existing_user_controller_.get();
  }

  void AppendTestUserToUserList() {
    EXPECT_EQ(1U, user_manager_->GetPersistedUsers().size());
    ASSERT_TRUE(user_manager::TestHelper(user_manager_.Get())
                    .AddRegularUser(AccountId::FromUserEmailGaiaId(
                        kTestEmail, kTestGaiaId)));
    // Expect 2 users: test user with `kTestGaiaId` and public account user.
    EXPECT_EQ(2U, user_manager_->GetPersistedUsers().size());
  }

  void ExpectOnlyDeviceLocalAccountInUserList() {
    const auto user_list = user_manager_->GetPersistedUsers();
    EXPECT_EQ(1U, user_list.size());
    EXPECT_TRUE(user_list[0]->IsDeviceLocalAccount());
  }

  base::HistogramTester histogram_tester_;
  network::TestURLLoaderFactory test_url_loader_factory_;

 private:
  base::test::ScopedFeatureList features_;
  content::BrowserTaskEnvironment task_environment_;
  BrowserProcessPlatformPartTestApi browser_process_platform_part_test_api_{
      TestingBrowserProcess::GetGlobal()->platform_part()};
  metrics::TestEnabledStateProvider metrics_enabled_state_provider_{
      /*consent=*/false, /*enabled=*/false};
  metrics::TestMetricsServiceClient metrics_service_client_;
  std::unique_ptr<metrics::MetricsStateManager> metrics_state_manager_;
  std::unique_ptr<metrics::MetricsService> metrics_service_;

  testing::NiceMock<ash::MockLoginDisplayHost> mock_login_display_host_;
  system::FakeStatisticsProvider statistics_provider_;

  // Dependencies for `ExistingUserController`:
  FakeSessionManagerClient fake_session_manager_client_;
  ScopedCrosSettingsTestHelper settings_helper_;
  user_manager::ScopedUserManager user_manager_{
      std::make_unique<user_manager::UserManagerImpl>(
          std::make_unique<user_manager::FakeUserManagerDelegate>(),
          TestingBrowserProcess::GetGlobal()->local_state())};
  session_manager::SessionManager session_manager_{
      std::make_unique<session_manager::FakeSessionManagerDelegate>()};
  std::unique_ptr<user_manager::MultiUserSignInPolicyController>
      multi_user_sign_in_policy_controller_;
  std::unique_ptr<UserAddingScreen> user_adding_screen_;
  std::unique_ptr<ExistingUserController> existing_user_controller_;

  // Required for `user_manager::UserList`:
  std::unique_ptr<ash::AuthEventsRecorder> auth_events_recorder_;

  std::unique_ptr<policy::MockCloudPolicyManager> cloud_policy_manager_;
};

TEST_F(DemoLoginControllerTest, OnSetupDemoAccountSuccessFirstTime) {
  SetUpPolicyClient();
  const GaiaId gaia_id(kTestGaiaId);
  test_url_loader_factory_.AddResponse(
      GetSetupUrl().spec(),
      base::StringPrintf(kValidGaiaCreds, gaia_id.ToString()));
  EXPECT_TRUE(g_browser_process->local_state()
                  ->GetString(prefs::kDemoModeSessionIdentifier)
                  .empty());
  base::RunLoop loop;
  EXPECT_CALL(login_display_host(), CompleteLogin)
      .Times(1)
      .WillOnce([&](const UserContext& user_context) {
        const auto device_id = user_context.GetDeviceId();
        EXPECT_FALSE(device_id.empty());
        EXPECT_EQ(g_browser_process->local_state()->GetString(
                      prefs::kDemoModeSessionIdentifier),
                  device_id);
        EXPECT_EQ(GaiaId(g_browser_process->local_state()->GetString(
                      prefs::kDemoAccountGaiaId)),
                  gaia_id);
        EXPECT_EQ(
            DemoSessionMetricsRecorder::GetCurrentSessionTypeForTesting(),
            DemoSessionMetricsRecorder::SessionType::kSignedInDemoSession);
        loop.Quit();
      });

  // Verify demo account login gets triggered by `ExistingUserController`.
  ConfigureAutoLoginSetting();
  // For first time setup demo account, no clean up get triggered.
  ASSERT_FALSE(test_url_loader_factory_.IsPending(GetCleanUpUrl().spec()));
  loop.Run();
}

TEST_F(DemoLoginControllerTest, InValidGaia) {
  SetUpPolicyClient();
  test_url_loader_factory_.AddResponse(GetSetupUrl().spec(), kInValidGaiaCreds);

  EXPECT_CALL(login_display_host(), CompleteLogin).Times(0);
  base::RunLoop loop;
  GetDemoLoginController()->SetSetupRequestCallbackForTesting(
      base::BindLambdaForTesting([&]() {
        // Expect the setup request to fail by checking metrics.
        histogram_tester_.ExpectTotalCount(
            kSetupDemoAccountRequestResultHistogram, 1);
        histogram_tester_.ExpectBucketCount(
            kSetupDemoAccountRequestResultHistogram,
            DemoSessionMetricsRecorder::DemoAccountRequestResultCode::
                kInvalidCreds,
            1);
        EXPECT_EQ(DemoSessionMetricsRecorder::GetCurrentSessionTypeForTesting(),
                  DemoSessionMetricsRecorder::SessionType::kFallbackMGS);
        loop.Quit();
      }));
  // Verify demo account login gets triggered by `ExistingUserController`.
  ConfigureAutoLoginSetting();
  loop.Run();
}

TEST_F(DemoLoginControllerTest,
       SetupDemoAccountCannotObtainDMTokenAndClientID) {
  SetUpPolicyClient();
  // In unit tests, there is no real cloud policy manager and
  // `policy_connector_ash->GetDeviceCloudPolicyManager()` is null. We remove
  // the fake one here so `DemoLoginController::GetDeviceIntegrity()` cannot
  // find any policy managers, and it will return failure (an empty
  // base::DictValue), causing the request to fail.
  GetDemoLoginController()->SetDeviceCloudPolicyManagerForTesting(nullptr);

  // Verify demo account login gets triggered by `ExistingUserController`.
  ConfigureAutoLoginSetting();

  // Expect the setup request to fail by checking metrics.
  histogram_tester_.ExpectTotalCount(kSetupDemoAccountRequestResultHistogram,
                                     1);
  histogram_tester_.ExpectBucketCount(
      kSetupDemoAccountRequestResultHistogram,
      DemoSessionMetricsRecorder::DemoAccountRequestResultCode::
          kCloudPolicyNotConnected,
      1);
}

TEST_F(DemoLoginControllerTest, SetupDemoAccountEmptyDMToken) {
  // Set up the policy client again with an empty DM Token.
  SetUpPolicyClient("", "fake-client-id");

  // Verify demo account login gets triggered by `ExistingUserController`.
  ConfigureAutoLoginSetting();

  // Expect the setup request to fail by checking metrics.
  histogram_tester_.ExpectTotalCount(kSetupDemoAccountRequestResultHistogram,
                                     1);
  histogram_tester_.ExpectBucketCount(
      kSetupDemoAccountRequestResultHistogram,
      DemoSessionMetricsRecorder::DemoAccountRequestResultCode::kEmptyDMToken,
      1);
}

TEST_F(DemoLoginControllerTest, SetupDemoAccountEmptyClientID) {
  // Set up the policy client again with an empty Client ID.
  SetUpPolicyClient("fake-dm-token", "");

  // Verify demo account login gets triggered by `ExistingUserController`.
  ConfigureAutoLoginSetting();

  // Expect the setup request to fail by checking metrics.
  histogram_tester_.ExpectTotalCount(kSetupDemoAccountRequestResultHistogram,
                                     1);
  histogram_tester_.ExpectBucketCount(
      kSetupDemoAccountRequestResultHistogram,
      DemoSessionMetricsRecorder::DemoAccountRequestResultCode::kEmptyClientID,
      1);
  EXPECT_EQ(DemoSessionMetricsRecorder::GetCurrentSessionTypeForTesting(),
            DemoSessionMetricsRecorder::SessionType::kFallbackMGS);
}

TEST_F(DemoLoginControllerTest, ServerCleanupSuccess) {
  SetUpPolicyClient();
  AppendTestUserToUserList();
  auto* local_state = g_browser_process->local_state();
  local_state->SetString(prefs::kDemoAccountGaiaId, kTestGaiaId.ToString());
  local_state->SetString(prefs::kDemoModeSessionIdentifier, kSessionId);

  // Verify demo account login gets triggered by `ExistingUserController`.
  ConfigureAutoLoginSetting();

  // Verify the request was sent.
  ASSERT_TRUE(test_url_loader_factory_.IsPending(GetCleanUpUrl().spec()));
  test_url_loader_factory_.AddResponse(GetCleanUpUrl().spec(), "{}");

  base::RunLoop loop;
  GetDemoLoginController()->SetCleanupRequestCallbackForTesting(
      base::BindLambdaForTesting([&]() {
        // Expect the prefs to be cleared upon the cleanup success.
        EXPECT_TRUE(local_state->GetString(prefs::kDemoAccountGaiaId).empty());
        EXPECT_TRUE(
            local_state->GetString(prefs::kDemoModeSessionIdentifier).empty());
        loop.Quit();
      }));
  loop.Run();

  MockSuccessSetupResponseAndVerifyLogin(GaiaId("234"));
  const auto new_session_id =
      local_state->GetString(prefs::kDemoModeSessionIdentifier);
  EXPECT_NE(new_session_id, kSessionId);

  // Expect the cleanup request to succeed by checking metrics.
  histogram_tester_.ExpectTotalCount(kCleanupDemoAccountRequestResultHistogram,
                                     1);
  histogram_tester_.ExpectBucketCount(
      kCleanupDemoAccountRequestResultHistogram,
      DemoSessionMetricsRecorder::DemoAccountRequestResultCode::kSuccess, 1);

  ExpectOnlyDeviceLocalAccountInUserList();
}

TEST_F(DemoLoginControllerTest, ServerCleanupFailed) {
  SetUpPolicyClient();
  AppendTestUserToUserList();
  auto* local_state = g_browser_process->local_state();
  local_state->SetString(prefs::kDemoAccountGaiaId, kTestGaiaId.ToString());
  local_state->SetString(prefs::kDemoModeSessionIdentifier, kSessionId);
  test_url_loader_factory_.AddResponse(GetCleanUpUrl().spec(), "{}",
                                       net::HTTP_UNAUTHORIZED);
  base::RunLoop loop;
  GetDemoLoginController()->SetCleanupRequestCallbackForTesting(
      base::BindLambdaForTesting([&]() {
        // Expect the cleanup request to fail by checking metrics.
        histogram_tester_.ExpectTotalCount(
            kCleanupDemoAccountRequestResultHistogram, 1);
        histogram_tester_.ExpectBucketCount(
            kCleanupDemoAccountRequestResultHistogram,
            DemoSessionMetricsRecorder::DemoAccountRequestResultCode::
                kRequestFailed,
            1);

        // Expect the prefs to persist upon the cleanup failure.
        EXPECT_EQ(local_state->GetString(prefs::kDemoAccountGaiaId),
                  kTestGaiaId.ToString());
        EXPECT_EQ(local_state->GetString(prefs::kDemoModeSessionIdentifier),
                  kSessionId);
        loop.Quit();
      }));
  // Verify demo account login gets triggered by `ExistingUserController`.
  ConfigureAutoLoginSetting();
  loop.Run();

  // Verify login:
  MockSuccessSetupResponseAndVerifyLogin(GaiaId("234"));

  const auto new_session_id =
      local_state->GetString(prefs::kDemoModeSessionIdentifier);
  EXPECT_NE(new_session_id, kSessionId);

  // Expect the test account to be removed from local even if the server cleanup
  // failed.
  ExpectOnlyDeviceLocalAccountInUserList();
}

TEST_F(DemoLoginControllerTest, CleanupSuccessSetupFailure) {
  SetUpPolicyClient();
  // Add the test account locally. We expect it to be removed at the end of the
  // test.
  AppendTestUserToUserList();

  // Set the prefs. We expect them to be cleared upon the cleanup success at the
  // end of the test.
  auto* local_state = g_browser_process->local_state();
  local_state->SetString(prefs::kDemoAccountGaiaId, kTestGaiaId.ToString());
  local_state->SetString(prefs::kDemoModeSessionIdentifier, kSessionId);

  // Verify that the demo account login gets triggered by
  // `ExistingUserController`.
  ConfigureAutoLoginSetting();

  // Verify the cleanup request was sent.
  ASSERT_TRUE(test_url_loader_factory_.IsPending(GetCleanUpUrl().spec()));
  test_url_loader_factory_.AddResponse(GetCleanUpUrl().spec(), "{}");

  // Customize the setup response so it will fail due to kInValidGaiaCreds.
  test_url_loader_factory_.AddResponse(GetSetupUrl().spec(), kInValidGaiaCreds);
  EXPECT_CALL(login_display_host(), CompleteLogin).Times(0);

  base::RunLoop loop;
  GetDemoLoginController()->SetSetupRequestCallbackForTesting(
      base::BindLambdaForTesting([&]() { loop.Quit(); }));
  loop.Run();

  // Expect the previous cleanup request to succeed by checking metrics.
  histogram_tester_.ExpectTotalCount(kCleanupDemoAccountRequestResultHistogram,
                                     1);
  histogram_tester_.ExpectBucketCount(
      kCleanupDemoAccountRequestResultHistogram,
      DemoSessionMetricsRecorder::DemoAccountRequestResultCode::kSuccess, 1);

  // Expect the prefs to be cleared after the cleanup success followed by a
  // setup request failure.
  EXPECT_TRUE(local_state->GetString(prefs::kDemoAccountGaiaId).empty());
  EXPECT_TRUE(
      local_state->GetString(prefs::kDemoModeSessionIdentifier).empty());

  // Expect the setup request failure by checking metrics.
  histogram_tester_.ExpectTotalCount(kSetupDemoAccountRequestResultHistogram,
                                     1);
  histogram_tester_.ExpectBucketCount(
      kSetupDemoAccountRequestResultHistogram,
      DemoSessionMetricsRecorder::DemoAccountRequestResultCode::kInvalidCreds,
      1);
  EXPECT_EQ(DemoSessionMetricsRecorder::GetCurrentSessionTypeForTesting(),
            DemoSessionMetricsRecorder::SessionType::kFallbackMGS);

  // Expect the test account to be removed locally.
  ExpectOnlyDeviceLocalAccountInUserList();
}

TEST_F(DemoLoginControllerTest,
       CleanupDemoAccountCannotObtainDMTokenAndClientID) {
  SetUpPolicyClient();
  // In unit tests, there is no real cloud policy manager and
  // `policy_connector_ash->GetDeviceCloudPolicyManager()` is null. We remove
  // the fake one here so `DemoLoginController::GetDeviceIdentifier()` cannot
  // find any policy managers, and it will return failure and cause the request
  // to fail.
  GetDemoLoginController()->SetDeviceCloudPolicyManagerForTesting(nullptr);

  AppendTestUserToUserList();
  auto* local_state = g_browser_process->local_state();
  local_state->SetString(prefs::kDemoAccountGaiaId, kTestGaiaId.ToString());
  local_state->SetString(prefs::kDemoModeSessionIdentifier, kSessionId);

  // Verify demo account login gets triggered by `ExistingUserController`.
  ConfigureAutoLoginSetting();

  // Expect the test account to be removed even if the cleanup failed.
  ExpectOnlyDeviceLocalAccountInUserList();

  // Expect the cleanup request to fail by checking metrics.
  histogram_tester_.ExpectTotalCount(kCleanupDemoAccountRequestResultHistogram,
                                     1);
  histogram_tester_.ExpectBucketCount(
      kCleanupDemoAccountRequestResultHistogram,
      DemoSessionMetricsRecorder::DemoAccountRequestResultCode::
          kCloudPolicyNotConnected,
      1);

  // Right after the account cleanup failed, it'll try to set up the demo
  // account regardless of the cleanup result. However, it's still
  // unable to obtain the DM Token and the Client ID, so it will fail again and
  // fall back to MGS. Therefore, we expect the auto login managed guest session
  // to start.
  EXPECT_TRUE(existing_user_controller()->IsAutoLoginTimerRunningForTesting());
  // Also expect the setup request to fail for the same reason by checking
  // metrics.
  histogram_tester_.ExpectTotalCount(kSetupDemoAccountRequestResultHistogram,
                                     1);
  histogram_tester_.ExpectBucketCount(
      kSetupDemoAccountRequestResultHistogram,
      DemoSessionMetricsRecorder::DemoAccountRequestResultCode::
          kCloudPolicyNotConnected,
      1);
}

TEST_F(DemoLoginControllerTest, CleanupDemoAccountEmptyDMToken) {
  // Set up the policy client again with an empty DM Token.
  SetUpPolicyClient("", "fake-client-id");

  AppendTestUserToUserList();
  auto* local_state = g_browser_process->local_state();
  local_state->SetString(prefs::kDemoAccountGaiaId, kTestGaiaId.ToString());
  local_state->SetString(prefs::kDemoModeSessionIdentifier, kSessionId);

  // Verify demo account login gets triggered by `ExistingUserController`.
  ConfigureAutoLoginSetting();

  // Expect the test account to be removed even if the cleanup failed.
  ExpectOnlyDeviceLocalAccountInUserList();

  // Expect the cleanup request to fail by checking metrics.
  histogram_tester_.ExpectTotalCount(kCleanupDemoAccountRequestResultHistogram,
                                     1);
  histogram_tester_.ExpectBucketCount(
      kCleanupDemoAccountRequestResultHistogram,
      DemoSessionMetricsRecorder::DemoAccountRequestResultCode::kEmptyDMToken,
      1);

  // Right after the account cleanup failed, it'll try to set up the demo
  // account regardless of the cleanup result. However, it'll get an empty DM
  // Token again, so it will fail again and fall back to MGS. Therefore, we
  // expect the auto login managed guest session to start.
  EXPECT_TRUE(existing_user_controller()->IsAutoLoginTimerRunningForTesting());
  // Also expect the setup request to fail for the same reason by checking
  // metrics.
  histogram_tester_.ExpectTotalCount(kSetupDemoAccountRequestResultHistogram,
                                     1);
  histogram_tester_.ExpectBucketCount(
      kSetupDemoAccountRequestResultHistogram,
      DemoSessionMetricsRecorder::DemoAccountRequestResultCode::kEmptyDMToken,
      1);
}

TEST_F(DemoLoginControllerTest, CleanupDemoAccountEmptyClientID) {
  // Set up the policy client again with an empty Client ID..
  SetUpPolicyClient("fake-dm-token", "");

  AppendTestUserToUserList();
  auto* local_state = g_browser_process->local_state();
  local_state->SetString(prefs::kDemoAccountGaiaId, kTestGaiaId.ToString());
  local_state->SetString(prefs::kDemoModeSessionIdentifier, kSessionId);

  // Verify demo account login gets triggered by `ExistingUserController`.
  ConfigureAutoLoginSetting();

  // Expect the test account to be removed even if the cleanup failed.
  ExpectOnlyDeviceLocalAccountInUserList();

  // Expect the cleanup request to fail by checking metrics.
  histogram_tester_.ExpectTotalCount(kCleanupDemoAccountRequestResultHistogram,
                                     1);
  histogram_tester_.ExpectBucketCount(
      kCleanupDemoAccountRequestResultHistogram,
      DemoSessionMetricsRecorder::DemoAccountRequestResultCode::kEmptyClientID,
      1);

  // Right after the account cleanup failed, it'll try to set up the demo
  // account regardless of the cleanup result. However, it'll get an empty
  // Client ID again, so it will fail again and fall back to MGS. Therefore, we
  // expect the auto login managed guest session to start.
  EXPECT_TRUE(existing_user_controller()->IsAutoLoginTimerRunningForTesting());
  // Also expect the setup request to fail for the same reason by checking
  // metrics.
  histogram_tester_.ExpectTotalCount(kSetupDemoAccountRequestResultHistogram,
                                     1);
  histogram_tester_.ExpectBucketCount(
      kSetupDemoAccountRequestResultHistogram,
      DemoSessionMetricsRecorder::DemoAccountRequestResultCode::kEmptyClientID,
      1);
  EXPECT_EQ(DemoSessionMetricsRecorder::GetCurrentSessionTypeForTesting(),
            DemoSessionMetricsRecorder::SessionType::kFallbackMGS);
}

TEST_F(DemoLoginControllerTest, FallbackToMGS) {
  SetUpPolicyClient();
  // Mock setup failed by returning invalid credential.
  test_url_loader_factory_.AddResponse(GetSetupUrl().spec(), kInValidGaiaCreds);

  EXPECT_CALL(login_display_host(), CompleteLogin).Times(0);

  base::RunLoop loop;
  GetDemoLoginController()->SetSetupRequestCallbackForTesting(
      base::BindLambdaForTesting([&]() {
        // Expect the setup request to fail by checking metrics.
        histogram_tester_.ExpectTotalCount(
            kSetupDemoAccountRequestResultHistogram, 1);
        histogram_tester_.ExpectBucketCount(
            kSetupDemoAccountRequestResultHistogram,
            DemoSessionMetricsRecorder::DemoAccountRequestResultCode::
                kInvalidCreds,
            1);
        EXPECT_EQ(DemoSessionMetricsRecorder::GetCurrentSessionTypeForTesting(),
                  DemoSessionMetricsRecorder::SessionType::kFallbackMGS);
        loop.Quit();
      }));
  // Verify demo account login gets triggered by `ExistingUserController`.
  ConfigureAutoLoginSetting();
  loop.Run();

  // Expect auto login managed guest session to start.
  EXPECT_TRUE(existing_user_controller()->IsAutoLoginTimerRunningForTesting());
}

TEST_F(DemoLoginControllerTest, LogServerError) {
  SetUpPolicyClient();
  // Mock setup failed by returning server error.
  test_url_loader_factory_.AddResponse(GetSetupUrl().spec(), kServerError,
                                       net::HTTP_INTERNAL_SERVER_ERROR);
  base::test::MockLog log;
  EXPECT_CALL(
      log,
      Log(::logging::LOGGING_ERROR, testing::_, testing::_, testing::_,
          testing::HasSubstr("Setup response error: error code: 500; message: "
                             "Internal error encountered.; status: INTERNAL.")))
      .Times(1);
  EXPECT_CALL(login_display_host(), CompleteLogin).Times(0);

  base::RunLoop loop;
  GetDemoLoginController()->SetSetupRequestCallbackForTesting(
      base::BindLambdaForTesting([&]() {
        // Expect the setup request to fail by checking metrics.
        histogram_tester_.ExpectTotalCount(
            kSetupDemoAccountRequestResultHistogram, 1);
        histogram_tester_.ExpectBucketCount(
            kSetupDemoAccountRequestResultHistogram,
            DemoSessionMetricsRecorder::DemoAccountRequestResultCode::
                kRequestFailed,
            1);
        loop.Quit();
        log.StartCapturingLogs();
      }));
  // Trigger auto sign in:
  ConfigureAutoLoginSetting();
  loop.Run();
}

TEST_F(DemoLoginControllerTest, SetupDemoAccountErrorRetriable) {
  SetUpPolicyClient();
  test_url_loader_factory_.AddResponse(
      GetSetupUrl().spec(), kSetupDemoAccountFailedRetriableResponse);

  EXPECT_CALL(login_display_host(), CompleteLogin).Times(0);
  base::RunLoop loop;
  GetDemoLoginController()->SetSetupRequestCallbackForTesting(
      base::BindLambdaForTesting([&]() {
        // Expect the setup request to fail by checking metrics.
        histogram_tester_.ExpectTotalCount(
            kSetupDemoAccountRequestResultHistogram, 1);
        histogram_tester_.ExpectBucketCount(
            kSetupDemoAccountRequestResultHistogram,
            DemoSessionMetricsRecorder::DemoAccountRequestResultCode::
                kQuotaExhaustedRetriable,
            1);
        EXPECT_EQ(DemoSessionMetricsRecorder::GetCurrentSessionTypeForTesting(),
                  DemoSessionMetricsRecorder::SessionType::kFallbackMGS);
        loop.Quit();
      }));
  // Verify demo account login gets triggered by `ExistingUserController`.
  ConfigureAutoLoginSetting();
  loop.Run();
  EXPECT_TRUE(demo_mode::GetShouldScheduleLogoutForMGS());
}

// TODO(crbug.com/372771485): Add more request fail test cases.

class DemoLoginControllerCloudPolicyConnectionTest : public testing::Test {
 public:
  // DeviceSettingsService and InstallAttribute should outlive BrowserProcess.
  // In unit tests, TestingBrowserProcess is created before testing::Test and
  // destroyed after it. To meet the lifetime requirements, this fixture uses
  // SetUpTestSuite() as a chance to initialize objects before
  // TestingBrowserProcess is created.
  //
  // WARNING: This depends on the fact that this fixture only has a single test
  // case. Do not add new test cases to this fixture!
  static void SetUpTestSuite() {
    CHECK(!test_device_settings_service_);
    test_device_settings_service_ = new ScopedTestDeviceSettingsService();

    CHECK(!test_install_attributes_);
    test_install_attributes_ = new ScopedStubInstallAttributes();
  }

  // See the comment for SetUpTestSuite() above.
  static void TearDownTestSuite() {
    CHECK(test_install_attributes_);
    delete test_install_attributes_;
    test_install_attributes_ = nullptr;

    CHECK(test_device_settings_service_);
    delete test_device_settings_service_;
    test_device_settings_service_ = nullptr;
  }

  DemoLoginControllerCloudPolicyConnectionTest() {
    features_.InitAndEnableFeature(features::kDemoModeSignIn);
  }
  ~DemoLoginControllerCloudPolicyConnectionTest() override = default;

  void SetUp() override {
    task_environment_.emplace(
        base::test::TaskEnvironment::TimeSource::MOCK_TIME);
    DBusThreadManager::Initialize();
    TestingBrowserProcess::GetGlobal()->SetSharedURLLoaderFactory(
        test_url_loader_factory_.GetSafeWeakWrapper());
    auto* device_cloud_policy_manager_ash = TestingBrowserProcess::GetGlobal()
                                                ->platform_part()
                                                ->browser_policy_connector_ash()
                                                ->GetDeviceCloudPolicyManager();
    ASSERT_TRUE(device_cloud_policy_manager_ash);
    demo_login_controller_ = std::make_unique<DemoLoginController>(
        TestingBrowserProcess::GetGlobal()->local_state(),
        TestingBrowserProcess::GetGlobal()->shared_url_loader_factory(),
        device_cloud_policy_manager_ash,
        base::BindRepeating(&DemoLoginControllerCloudPolicyConnectionTest::
                                MockConfigureAutoLogin,
                            base::Unretained(this)));
  }

  void TearDown() override {
    demo_login_controller_.reset();
    DBusThreadManager::Shutdown();
    task_environment_.reset();
  }

  void MockConfigureAutoLogin() { is_auto_login_trigger_ = true; }

  // These are created before BrowserProcess and destroyed after BrowserProcess.
  static ScopedTestDeviceSettingsService* test_device_settings_service_;
  static ScopedStubInstallAttributes* test_install_attributes_;

  base::test::ScopedFeatureList features_;

  std::optional<content::BrowserTaskEnvironment> task_environment_;
  network::TestURLLoaderFactory test_url_loader_factory_;
  std::unique_ptr<DemoLoginController> demo_login_controller_;
  bool is_auto_login_trigger_ = false;
  base::UserActionTester user_action_tester_;
};

// static
ScopedTestDeviceSettingsService* DemoLoginControllerCloudPolicyConnectionTest::
    test_device_settings_service_ = nullptr;

// static
ScopedStubInstallAttributes*
    DemoLoginControllerCloudPolicyConnectionTest::test_install_attributes_ =
        nullptr;

TEST_F(DemoLoginControllerCloudPolicyConnectionTest,
       ConnectPolicyManagerTimeout) {
  EXPECT_EQ(demo_login_controller_->state(),
            DemoLoginController::State::kLoadingAvailibility);
  task_environment_->FastForwardBy(kConnectPolicyManagerTimeout +
                                   base::Seconds(1));

  // Expect cloud policy manager is disconnected:
  auto* policy_manager = g_browser_process->platform_part()
                             ->browser_policy_connector_ash()
                             ->GetDeviceCloudPolicyManager();
  EXPECT_FALSE(policy_manager->IsConnected());

  // Expect fallback to MGS:
  EXPECT_TRUE(is_auto_login_trigger_);
  EXPECT_EQ(demo_login_controller_->state(),
            DemoLoginController::State::kLoginToMGS);
  EXPECT_EQ(
      user_action_tester_.GetActionCount(kCloudPolicyConnectionTimeoutAction),
      1);
}

// WARNING: Do not add a new test case to
// DemoLoginControllerCloudPolicyConnectionTest. See the comment for
// SetUpTestSuite() for details.

}  // namespace ash
