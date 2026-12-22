// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ash/login/lock/screen_locker.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "ash/constants/ash_features.h"
#include "ash/login/test_login_screen.h"
#include "ash/public/cpp/login_screen_model.h"
#include "ash/public/cpp/login_types.h"
#include "base/check.h"
#include "base/check_deref.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/ptr_util.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_auto_reset.h"
#include "base/metrics/user_metrics.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "chrome/browser/ash/certificate_provider/certificate_provider_service.h"
#include "chrome/browser/ash/certificate_provider/certificate_provider_service_factory.h"
#include "chrome/browser/ash/login/lock/screen_locker_controller.h"
#include "chrome/browser/ash/login/quick_unlock/pin_backend.h"
#include "chrome/browser/ash/login/quick_unlock/pin_storage_prefs.h"
#include "chrome/browser/ash/login/quick_unlock/quick_unlock_factory.h"
#include "chrome/browser/ash/login/quick_unlock/quick_unlock_storage.h"
#include "chrome/browser/ash/login/session/user_session_manager.h"
#include "chrome/browser/ash/login/users/fake_chrome_user_manager.h"
#include "chrome/browser/ash/profiles/profile_helper.h"
#include "chrome/browser/ash/settings/scoped_test_device_settings_service.h"
#include "chrome/browser/ash/settings/scoped_testing_cros_settings.h"
#include "chrome/browser/ash/system/system_clock.h"
#include "chrome/browser/global_features.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/ui/ash/assistant/assistant_browser_delegate_impl.h"
#include "chrome/browser/ui/ash/login/login_screen_client_impl.h"
#include "chrome/browser/ui/ash/login/user_adding_screen.h"
#include "chrome/browser/ui/ash/session/session_controller_client_impl.h"
#include "chrome/browser/ui/ash/session/test_session_controller.h"
#include "chrome/common/chrome_constants.h"
#include "chrome/test/base/browser_process_platform_part_test_api_chromeos.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/base/testing_profile_manager.h"
#include "chromeos/ash/components/cryptohome/system_salt_getter.h"
#include "chromeos/ash/components/dbus/biod/biod_client.h"
#include "chromeos/ash/components/dbus/concierge/concierge_client.h"
#include "chromeos/ash/components/dbus/session_manager/session_manager_client.h"
#include "chromeos/ash/components/dbus/userdataauth/cryptohome_misc_client.h"
#include "chromeos/ash/components/dbus/userdataauth/userdataauth_client.h"
#include "chromeos/ash/components/install_attributes/stub_install_attributes.h"
#include "chromeos/ash/components/login/auth/auth_status_consumer.h"
#include "chromeos/ash/components/login/auth/public/auth_failure.h"
#include "chromeos/ash/components/login/auth/public/key.h"
#include "chromeos/ash/components/login/auth/public/user_context.h"
#include "chromeos/ash/components/login/auth/stub_authenticator.h"
#include "chromeos/ash/components/login/login_state/login_state.h"
#include "chromeos/ash/components/login/session/session_termination_manager.h"
#include "chromeos/ash/components/system/fake_statistics_provider.h"
#include "chromeos/dbus/tpm_manager/tpm_manager_client.h"
#include "components/account_id/account_id.h"
#include "components/component_updater/ash/fake_component_manager_ash.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/metrics/metrics_service.h"
#include "components/metrics/metrics_state_manager.h"
#include "components/metrics/startup_visibility.h"
#include "components/metrics/test/test_enabled_state_provider.h"
#include "components/metrics/test/test_metrics_service_client.h"
#include "components/prefs/pref_service.h"
#include "components/session_manager/core/fake_session_manager_delegate.h"
#include "components/session_manager/core/session_manager.h"
#include "components/user_manager/multi_user/multi_user_sign_in_policy_controller.h"
#include "components/user_manager/scoped_user_manager.h"
#include "components/variations/service/test_variations_service.h"
#include "content/public/test/browser_task_environment.h"
#include "device/bluetooth/dbus/bluez_dbus_manager.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "services/network/public/cpp/weak_wrapper_shared_url_loader_factory.h"
#include "services/network/test/test_url_loader_factory.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/ime/ash/mock_input_method_manager_impl.h"
#include "ui/base/ime/ash/scoped_input_method_manager_for_testing.h"

namespace ash {
namespace {

constexpr char kFakeUsername[] = "testemail@example.com";

std::unique_ptr<KeyedService> CreateCertificateProviderService(
    content::BrowserContext* context) {
  return std::make_unique<chromeos::CertificateProviderService>();
}

class CountingStubAuthenticator : public StubAuthenticator {
 public:
  CountingStubAuthenticator(AuthStatusConsumer* consumer,
                            const UserContext& expected_user_context)
      : StubAuthenticator(consumer, expected_user_context) {}

  void AuthenticateToUnlock(
      bool ephemeral,
      std::unique_ptr<UserContext> user_context) override {
    ++unlock_attempts_;
    StubAuthenticator::AuthenticateToUnlock(ephemeral, std::move(user_context));
  }

  int unlock_attempts() const { return unlock_attempts_; }

 protected:
  ~CountingStubAuthenticator() override = default;

 private:
  int unlock_attempts_ = 0;
};

class RecordingAuthStatusConsumer : public AuthStatusConsumer {
 public:
  void OnAuthFailure(const AuthFailure& error) override {
    last_failure_ = error.reason();
  }
  void OnAuthSuccess(const UserContext& user_context) override {
    ++success_count_;
  }

  std::optional<AuthFailure::FailureReason> last_failure() const {
    return last_failure_;
  }
  int success_count() const { return success_count_; }

 private:
  std::optional<AuthFailure::FailureReason> last_failure_;
  int success_count_ = 0;
};

class ScreenLockerUnitTest : public testing::Test {
 public:
  ScreenLockerUnitTest() = default;

  ScreenLockerUnitTest(const ScreenLockerUnitTest&) = delete;
  ScreenLockerUnitTest& operator=(const ScreenLockerUnitTest&) = delete;

  ~ScreenLockerUnitTest() override = default;

  void SetUp() override {
    session_manager_ = std::make_unique<session_manager::SessionManager>(
        std::make_unique<session_manager::FakeSessionManagerDelegate>());
    ConciergeClient::InitializeFake(/*fake_cicerone_client=*/nullptr);
    BiodClient::InitializeFake();
    chromeos::TpmManagerClient::InitializeFake();
    CryptohomeMiscClient::InitializeFake();
    UserDataAuthClient::InitializeFake();
    SessionManagerClient::InitializeFake();

    // MojoSystemInfoDispatcher dependency:
    bluez::BluezDBusManager::GetSetterForTesting();

    // Initialize SessionControllerClientImpl and dependencies:
    LoginState::Initialize();

    TestingBrowserProcess::GetGlobal()->SetSharedURLLoaderFactory(
        test_url_loader_factory_.GetSafeWeakWrapper());
    // Needed by `UserAddingScreen`.
    browser_process_platform_part_test_api_.InitializeComponentManager(
        base::MakeRefCounted<component_updater::FakeComponentManagerAsh>());
    PrefService* local_state =
        TestingBrowserProcess::GetGlobal()->local_state();
    metrics_state_manager_ = metrics::MetricsStateManager::Create(
        local_state, &metrics_enabled_state_provider_,
        /*backup_registry_key=*/std::wstring(),
        /*user_data_dir=*/base::FilePath(),
        metrics::StartupVisibility::kUnknown);
    // Needed by `UserAddingScreen`.
    base::SetRecordActionTaskRunner(
        task_environment_.GetMainThreadTaskRunner());
    metrics_service_ = std::make_unique<metrics::MetricsService>(
        metrics_state_manager_.get(), &metrics_service_client_, local_state);
    TestingBrowserProcess::GetGlobal()->SetMetricsService(
        metrics_service_.get());
    test_variations_service_ =
        std::make_unique<variations::TestVariationsService>(
            local_state, metrics_state_manager_.get());
    // Required by `ChromeTranslateClient` when `WebContents` is created.
    test_variations_service_->OverrideStoredPermanentCountry("zz");
    TestingBrowserProcess::GetGlobal()->SetVariationsService(
        test_variations_service_.get());

    fake_user_manager_.Reset(std::make_unique<ash::FakeChromeUserManager>());
    session_manager_->OnUserManagerCreated(fake_user_manager_.Get());
    multi_user_sign_in_policy_controller_ =
        std::make_unique<user_manager::MultiUserSignInPolicyController>(
            TestingBrowserProcess::GetGlobal()->local_state(),
            fake_user_manager_.Get());
    system_clock_ = std::make_unique<ash::system::SystemClock>();
    user_session_manager_ = std::make_unique<UserSessionManager>(
        TestingBrowserProcess::GetGlobal()->local_state(),
        TestingBrowserProcess::GetGlobal()
            ->GetFeatures()
            ->application_locale_storage(),
        TestingBrowserProcess::GetGlobal()->shared_url_loader_factory(),
        TestingBrowserProcess::GetGlobal()
            ->platform_part()
            ->browser_policy_connector_ash(),
        TestingBrowserProcess::GetGlobal()
            ->platform_part()
            ->component_manager_ash());

    quick_unlock::PinBackend::Initialize(
        TestingBrowserProcess::GetGlobal()->local_state());

    testing_profile_manager_ = std::make_unique<TestingProfileManager>(
        TestingBrowserProcess::GetGlobal());
    ASSERT_TRUE(testing_profile_manager_->SetUp());

    // Set up certificate provider service for the signin profile.
    chromeos::CertificateProviderServiceFactory::GetInstance()
        ->SetTestingFactory(
            testing_profile_manager_->CreateTestingProfile(
                chrome::kInitialProfile),
            base::BindRepeating(&CreateCertificateProviderService));

    user_profile_ = testing_profile_manager_->CreateTestingProfile(
        test_account_id_.GetUserEmail());

    session_controller_client_ = std::make_unique<SessionControllerClientImpl>(
        CHECK_DEREF(TestingBrowserProcess::GetGlobal()->local_state()),
        TestingBrowserProcess::GetGlobal()->variations_service());
    session_controller_client_->Init();

    login_screen_client_ = std::make_unique<LoginScreenClientImpl>(
        TestingBrowserProcess::GetGlobal()->local_state());

    // Initialize AssistantBrowserDelegate:
    assistant_delegate_ = std::make_unique<AssistantBrowserDelegateImpl>();

    input_method_manager_.emplace();

    // Initialize ScreenLocker dependencies:
    SystemSaltGetter::Initialize();
    TestingBrowserProcess::GetGlobal()
        ->platform_part()
        ->InitializeDeviceRestrictionScheduleController();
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
        multi_user_sign_in_policy_controller_.get(), system_clock_.get());
    screen_locker_controller_ = std::make_unique<ScreenLockerController>(
        TestingBrowserProcess::GetGlobal()->local_state(),
        TestingBrowserProcess::GetGlobal()
            ->GetFeatures()
            ->application_locale_storage(),
        TestingBrowserProcess::GetGlobal()->shared_url_loader_factory(),
        TestingBrowserProcess::GetGlobal()
            ->platform_part()
            ->browser_policy_connector_ash(),
        SessionManagerClient::Get(), &session_termination_manager_,
        session_manager_.get(), fake_user_manager_.Get(),
        user_adding_screen_.get(), multi_user_sign_in_policy_controller_.get(),
        system_clock_.get());
  }

  void TearDown() override {
    authenticator_reset_.reset();
    counting_authenticator_.reset();
    screen_locker_controller_.reset();
    user_adding_screen_.reset();
    TestingBrowserProcess::GetGlobal()
        ->platform_part()
        ->ShutdownDeviceRestrictionScheduleController();
    assistant_delegate_.reset();
    user_session_manager_->Shutdown();

    login_screen_client_.reset();
    session_controller_client_.reset();

    user_profile_ = nullptr;
    testing_profile_manager_.reset();

    // Destroy `user_session_manager_` before `input_method_manager_` because
    // `UserSessionManager` caches `InputMethodManager::State` instances that
    // hold a `raw_ptr` to `MockInputMethodManager`.
    user_session_manager_.reset();
    input_method_manager_.reset();
    session_manager_.reset();
    system_clock_.reset();
    multi_user_sign_in_policy_controller_.reset();
    fake_user_manager_.Reset();
    base::RunLoop().RunUntilIdle();

    TestingBrowserProcess::GetGlobal()->SetVariationsService(nullptr);
    test_variations_service_.reset();
    TestingBrowserProcess::GetGlobal()->SetMetricsService(nullptr);
    metrics_service_.reset();
    metrics_state_manager_.reset();
    browser_process_platform_part_test_api_.ShutdownComponentManager();
    TestingBrowserProcess::GetGlobal()->SetSharedURLLoaderFactory(nullptr);

    LoginState::Shutdown();
    SessionManagerClient::Shutdown();
    bluez::BluezDBusManager::Shutdown();
    UserDataAuthClient::Shutdown();
    CryptohomeMiscClient::Shutdown();
    chromeos::TpmManagerClient::Shutdown();
    BiodClient::Shutdown();
    ConciergeClient::Shutdown();
    SystemSaltGetter::Shutdown();

    // TODO(crbug.com/498416395): We should refactor PinBackend and
    // shutdown/destroy it in the reverse order of initialization.
    quick_unlock::PinBackend::Shutdown();
  }

  void CreateSessionForUser(bool is_public_account) {
    ASSERT_FALSE(user_manager::UserManager::Get()->GetPrimaryUser());
    user_manager::User* user = nullptr;
    if (is_public_account) {
      user = fake_user_manager_->AddPublicAccountUser(test_account_id_);
    } else {
      user = fake_user_manager_->AddUser(test_account_id_);
    }
    auto* session_manager = session_manager::SessionManager::Get();
    session_manager->CreateSession(user->GetAccountId(),
                                   user->GetAccountId().GetUserEmail(),
                                   /*new_user=*/false,
                                   /*has_active_session=*/false);
    auto* primary_user = user_manager::UserManager::Get()->GetPrimaryUser();
    ASSERT_TRUE(primary_user);
    ProfileHelper::Get()->SetUserToProfileMappingForTesting(primary_user,
                                                            user_profile_);
    fake_user_manager_->SimulateUserProfileLoad(test_account_id_);
    session_manager->NotifyUserProfileLoaded(test_account_id_);

    ASSERT_TRUE(ProfileManager::GetActiveUserProfile() == user_profile_);
  }

  // Creates a regular user session with `pin` configured in prefs, locks the
  // screen, and installs a `CountingStubAuthenticator` expecting `password`.
  void LockSessionWithPinAndPassword(const std::string& pin,
                                     const std::string& password) {
    CreateSessionForUser(/*is_public_account=*/false);

    const user_manager::User* user =
        fake_user_manager_->FindUser(test_account_id_);
    ASSERT_TRUE(user);
    quick_unlock::QuickUnlockStorage* quick_unlock_storage =
        quick_unlock::QuickUnlockFactory::GetForUser(user);
    ASSERT_TRUE(quick_unlock_storage);
    quick_unlock_storage->MarkStrongAuth();
    quick_unlock_storage->pin_storage_prefs()->SetPin(pin);

    ScreenLockerController::Get().ShowLockScreen();
    ASSERT_TRUE(base::test::RunUntil([] {
      ScreenLocker* locker = ScreenLockerController::Get().screen_locker();
      return locker && locker->locked();
    }));
    ScreenLocker* screen_locker = ScreenLockerController::Get().screen_locker();
    ASSERT_TRUE(screen_locker);

    UserContext expected_password_context(*user);
    expected_password_context.SetKey(Key(password));
    counting_authenticator_ = base::MakeRefCounted<CountingStubAuthenticator>(
        screen_locker, expected_password_context);
    authenticator_reset_.emplace(
        screen_locker->SetAuthenticatorsForTesting(counting_authenticator_));
  }

  bool AuthenticateWithPin(const std::string& pin) {
    const user_manager::User* user =
        fake_user_manager_->FindUser(test_account_id_);
    CHECK(user);
    ScreenLocker* screen_locker = ScreenLockerController::Get().screen_locker();
    CHECK(screen_locker);

    auto pin_context = std::make_unique<UserContext>(*user);
    pin_context->SetKey(Key(pin));
    pin_context->SetIsUsingPin(true);
    base::test::TestFuture<bool> auth_result;
    screen_locker->Authenticate(std::move(pin_context),
                                auth_result.GetCallback());
    return auth_result.Get();
  }

 protected:
  const AccountId test_account_id_ = AccountId::FromUserEmail(kFakeUsername);

  // Needed for main loop and posting async tasks.
  content::BrowserTaskEnvironment task_environment_;

  network::TestURLLoaderFactory test_url_loader_factory_;
  BrowserProcessPlatformPartTestApi browser_process_platform_part_test_api_{
      TestingBrowserProcess::GetGlobal()->platform_part()};
  metrics::TestEnabledStateProvider metrics_enabled_state_provider_{
      /*consent=*/false, /*enabled=*/false};
  metrics::TestMetricsServiceClient metrics_service_client_;
  std::unique_ptr<metrics::MetricsStateManager> metrics_state_manager_;
  std::unique_ptr<metrics::MetricsService> metrics_service_;
  std::unique_ptr<variations::TestVariationsService> test_variations_service_;

  // * MojoSystemInfoDispatcher dependencies:
  ScopedTestingCrosSettings scoped_testing_cros_settings_;
  system::ScopedFakeStatisticsProvider fake_statictics_provider_;
  // * UserSelectionScreen dependencies:
  ScopedStubInstallAttributes test_install_attributes_;

  // * SessionControllerClientImpl dependencies:
  user_manager::TypedScopedUserManager<ash::FakeChromeUserManager>
      fake_user_manager_;
  std::unique_ptr<session_manager::SessionManager> session_manager_;
  std::unique_ptr<UserSessionManager> user_session_manager_;
  std::unique_ptr<TestingProfileManager> testing_profile_manager_;
  raw_ptr<TestingProfile> user_profile_ = nullptr;
  std::unique_ptr<user_manager::MultiUserSignInPolicyController>
      multi_user_sign_in_policy_controller_;
  std::unique_ptr<ash::system::SystemClock> system_clock_;

  // ScreenLocker dependencies:
  // * LoginScreenClientImpl dependencies:
  TestLoginScreen test_login_screen_;
  std::unique_ptr<LoginScreenClientImpl> login_screen_client_;

  ScopedTestDeviceSettingsService device_settings_service_;
  TestSessionController test_session_controller_;
  std::unique_ptr<SessionControllerClientImpl> session_controller_client_;
  std::unique_ptr<AssistantBrowserDelegateImpl> assistant_delegate_;
  SessionTerminationManager session_termination_manager_;
  std::optional<input_method::ScopedInputMethodManagerForTesting<
      input_method::MockInputMethodManagerImpl>>
      input_method_manager_;
  std::unique_ptr<UserAddingScreen> user_adding_screen_;
  std::unique_ptr<ScreenLockerController> screen_locker_controller_;
  scoped_refptr<CountingStubAuthenticator> counting_authenticator_;
  std::optional<base::WeakAutoReset<ScreenLocker, scoped_refptr<Authenticator>>>
      authenticator_reset_;
};

// Chrome notifies Ash when screen is locked. Ash is responsible for suspending
// the device.
TEST_F(ScreenLockerUnitTest, VerifyAshIsNotifiedOfScreenLocked) {
  CreateSessionForUser(/*is_public_account=*/false);
  EXPECT_EQ(0, test_session_controller_.lock_animation_complete_call_count());

  // Show the lock screen.
  ScreenLockerController::Get().ShowLockScreen();
  base::RunLoop().RunUntilIdle();
  ASSERT_TRUE(ScreenLockerController::Get().screen_locker());
  EXPECT_TRUE(ScreenLockerController::Get().screen_locker()->locked());
  EXPECT_EQ(1, test_session_controller_.lock_animation_complete_call_count());

  // Hide the lock screen.
  ScreenLockerController::Get().HideLockScreen();
  // Needed to perform internal cleanup scheduled in HideLockScreen()
  base::RunLoop().RunUntilIdle();
  EXPECT_FALSE(ScreenLockerController::Get().screen_locker());
}

// Tests that `GetUsersToShow()` returns a list with one user when the user is
// regular.
TEST_F(ScreenLockerUnitTest, GetUsersToShowRegular) {
  CreateSessionForUser(/*is_public_account=*/false);

  ScreenLockerController::Get().ShowLockScreen();
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(
      ScreenLockerController::Get().screen_locker()->GetUsersToShow().size(),
      1u);
  ScreenLockerController::Get().HideLockScreen();
  // Needed to perform internal cleanup scheduled in HideLockScreen()
  base::RunLoop().RunUntilIdle();
}

// Tests that `GetUsersToShow()` returns an empty list when the user is a
// Managed Guest Session.
TEST_F(ScreenLockerUnitTest, GetUsersToShowPublicAccount) {
  CreateSessionForUser(/*is_public_account=*/true);

  ScreenLockerController::Get().ShowLockScreen();
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(
      ScreenLockerController::Get().screen_locker()->GetUsersToShow().empty());
  ScreenLockerController::Get().HideLockScreen();
  // Needed to perform internal cleanup scheduled in HideLockScreen()
  base::RunLoop().RunUntilIdle();
}

// Regression test for b/513495366: a failed Lock Screen PIN attempt must fail
// directly and never fall back to password authentication via `Authenticator`.
TEST_F(ScreenLockerUnitTest, WrongPinDoesNotFallBackToPassword) {
  constexpr char kPassword[] = "654321";
  constexpr char kPin[] = "123456";

  ASSERT_NO_FATAL_FAILURE(LockSessionWithPinAndPassword(kPin, kPassword));
  ScreenLocker* screen_locker = ScreenLockerController::Get().screen_locker();
  RecordingAuthStatusConsumer status_consumer;
  auto consumer_reset =
      screen_locker->SetLoginStatusConsumerForTesting(&status_consumer);
  base::HistogramTester histogram_tester;

  // Submit the user's password as a PIN. Without a PIN->password fallback,
  // this must fail without invoking password authentication.
  ASSERT_FALSE(AuthenticateWithPin(kPassword));
  EXPECT_EQ(counting_authenticator_->unlock_attempts(), 0);
  EXPECT_EQ(status_consumer.last_failure(), AuthFailure::UNLOCK_FAILED);
  EXPECT_EQ(status_consumer.success_count(), 0);
  EXPECT_TRUE(screen_locker->locked());
  // ScreenLocker::UnlockType::AUTH_PIN == 1.
  histogram_tester.ExpectUniqueSample("ScreenLocker.AuthenticationFailure",
                                      /*AUTH_PIN=*/1, 1);

  // Submitting the correct PIN still unlocks without invoking password auth.
  EXPECT_TRUE(AuthenticateWithPin(kPin));
  EXPECT_EQ(counting_authenticator_->unlock_attempts(), 0);
  EXPECT_EQ(status_consumer.success_count(), 1);
  EXPECT_TRUE(base::test::RunUntil(
      [] { return !ScreenLockerController::Get().screen_locker(); }));
}

// Verifies the Finch kill-switch restores legacy PIN-to-password fallback when
// `kScreenLockerDisablePinToPasswordFallback` is disabled.
TEST_F(ScreenLockerUnitTest,
       WrongPinFallsBackToPasswordWhenKillSwitchDisabled) {
  constexpr char kPassword[] = "654321";
  constexpr char kPin[] = "123456";

  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      features::kScreenLockerDisablePinToPasswordFallback);

  ASSERT_NO_FATAL_FAILURE(LockSessionWithPinAndPassword(kPin, kPassword));

  EXPECT_TRUE(AuthenticateWithPin(kPassword));
  EXPECT_EQ(counting_authenticator_->unlock_attempts(), 1);
  EXPECT_TRUE(base::test::RunUntil(
      [] { return !ScreenLockerController::Get().screen_locker(); }));
}

}  // namespace
}  // namespace ash
