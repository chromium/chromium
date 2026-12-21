// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/user_manager/user_manager.h"

#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "ash/constants/ash_pref_names.h"
#include "ash/constants/ash_switches.h"
#include "base/auto_reset.h"
#include "base/command_line.h"
#include "base/files/scoped_temp_dir.h"
#include "base/run_loop.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/values.h"
#include "chrome/browser/ash/login/users/avatar/user_image_manager_impl.h"
#include "chrome/browser/ash/login/users/avatar/user_image_manager_registry.h"
#include "chrome/browser/ash/login/users/policy_user_manager_controller.h"
#include "chrome/browser/ash/login/users/user_manager_delegate_impl.h"
#include "chrome/browser/ash/policy/core/device_local_account.h"
#include "chrome/browser/ash/profiles/profile_helper.h"
#include "chrome/browser/ash/settings/scoped_cros_settings_test_helper.h"
#include "chrome/browser/profiles/profile_test_util.h"
#include "chrome/test/base/fake_profile_manager.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chromeos/ash/components/cryptohome/cryptohome_parameters.h"
#include "chromeos/ash/components/dbus/concierge/concierge_client.h"
#include "chromeos/ash/components/dbus/userdataauth/fake_userdataauth_client.h"
#include "chromeos/ash/components/dbus/userdataauth/userdataauth_client.h"
#include "chromeos/ash/components/policy/device_local_account/device_local_account_type.h"
#include "chromeos/ash/components/settings/cros_settings_names.h"
#include "chromeos/ash/components/settings/cros_settings_provider.h"
#include "chromeos/ash/components/system/fake_statistics_provider.h"
#include "components/account_id/account_id.h"
#include "components/account_id/account_id_literal.h"
#include "components/prefs/pref_change_registrar.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/testing_pref_service.h"
#include "components/user_manager/known_user.h"
#include "components/user_manager/scoped_user_manager.h"
#include "components/user_manager/test_helper.h"
#include "components/user_manager/user.h"
#include "components/user_manager/user_manager_impl.h"
#include "components/user_manager/user_manager_pref_names.h"
#include "components/user_manager/user_names.h"
#include "content/public/common/content_switches.h"
#include "content/public/test/browser_task_environment.h"
#include "extensions/common/features/feature_session_type.h"
#include "extensions/common/mojom/feature_session_type.mojom.h"
#include "google_apis/gaia/gaia_id.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace ash {

namespace {

constexpr char kDeviceLocalAccountId[] = "device_local_account";
constexpr char kOwnerEmail[] = "owner@example.com";

constexpr AccountId::Literal kOwnerAccountId =
    AccountId::Literal::FromUserEmailGaiaId(kOwnerEmail,
                                            GaiaId::Literal("1234567890"));
constexpr AccountId::Literal kAccountId0 =
    AccountId::Literal::FromUserEmailGaiaId("user0@example.com",
                                            GaiaId::Literal("0123456789"));
constexpr AccountId::Literal kAccountId1 =
    AccountId::Literal::FromUserEmailGaiaId("user1@example.com",
                                            GaiaId::Literal("9012345678"));
constexpr AccountId::Literal kAccountId2 =
    AccountId::Literal::FromUserEmailGaiaId("user2@example.com",
                                            GaiaId::Literal("8901234567"));
constexpr AccountId::Literal kAccountId3 =
    AccountId::Literal::FromUserEmailGaiaId("user3@example.com",
                                            GaiaId::Literal("7890123456"));
constexpr AccountId::Literal kAccountId4 =
    AccountId::Literal::FromUserEmailGaiaId("user4@example.com",
                                            GaiaId::Literal("6789012345"));

AccountId CreateDeviceLocalAccountId(const std::string& account_id,
                                     policy::DeviceLocalAccountType type) {
  return AccountId::FromUserEmail(
      policy::GenerateDeviceLocalAccountUserId(account_id, type));
}

}  // namespace

class UserManagerObserverTest : public user_manager::UserManager::Observer {
 public:
  UserManagerObserverTest() = default;

  UserManagerObserverTest(const UserManagerObserverTest&) = delete;
  UserManagerObserverTest& operator=(const UserManagerObserverTest&) = delete;

  ~UserManagerObserverTest() override = default;

  // user_manager::UserManager::Observer:
  void OnUserToBeRemoved(const AccountId& account_id) override {
    ++on_user_to_be_removed_call_count_;
    expected_account_id_ = account_id;
  }

  // user_manager::UserManager::Observer:
  void OnUserRemoved(const AccountId& account_id,
                     user_manager::UserRemovalReason reason) override {
    ++on_user_removed_call_count_;
    EXPECT_EQ(expected_account_id_, account_id);
  }

  int OnUserToBeRemovedCallCount() { return on_user_to_be_removed_call_count_; }

  int OnUserRemovedCallCount() { return on_user_removed_call_count_; }

  void ResetCallCounts() {
    on_user_to_be_removed_call_count_ = 0;
    on_user_removed_call_count_ = 0;
  }

 private:
  AccountId expected_account_id_;
  int on_user_to_be_removed_call_count_ = 0;
  int on_user_removed_call_count_ = 0;
};

class UserManagerTest : public testing::Test {
 public:
  UserManagerTest() {
    session_type_ = extensions::ScopedCurrentFeatureSessionType(
        extensions::GetCurrentFeatureSessionType());
  }

 protected:
  void SetUp() override {
    base::CommandLine& command_line = *base::CommandLine::ForCurrentProcess();
    command_line.AppendSwitch(::switches::kTestType);
    command_line.AppendSwitch(switches::kIgnoreUserProfileMappingForTests);

    UserDataAuthClient::InitializeFake();

    settings_helper_.ReplaceDeviceSettingsProviderWithStub();

    // Populate the stub DeviceSettingsProvider with valid values.
    SetDeviceSettings(/* ephemeral_users_enabled= */ false, /* owner= */ "");

    // Instantiate ProfileHelper.
    ash::ProfileHelper::Get();

    ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());
    TestingBrowserProcess::GetGlobal()->SetProfileManager(
        std::make_unique<FakeProfileManager>(temp_dir_.GetPath()));

    ResetUserManager();

    ConciergeClient::InitializeFake(/*fake_cicerone_client=*/nullptr);
  }

  void TearDown() override {
    user_image_manager_registry_.reset();
    if (user_manager_) {
      user_manager_->Destroy();
    }

    TestingBrowserProcess::GetGlobal()->SetProfileManager(nullptr);

    base::RunLoop().RunUntilIdle();
    ConciergeClient::Shutdown();

    UserDataAuthClient::Shutdown();
  }

  bool IsEphemeralAccountId(const AccountId& account_id) const {
    return user_manager_->IsEphemeralAccountId(account_id);
  }

  void SetEphemeralModeConfig(
      user_manager::UserManager::EphemeralModeConfig ephemeral_mode_config) {
    user_manager_->SetEphemeralModeConfig(std::move(ephemeral_mode_config));
  }

  AccountId GetUserManagerOwnerId() const {
    return user_manager_->GetOwnerAccountId();
  }

  void SetUserManagerOwnerId(const AccountId& owner_account_id) {
    user_manager_->SetOwnerId(owner_account_id);
  }

  void ResetUserManager() {
    // Initialize the UserManager singleton to a fresh UserManager instance.
    user_image_manager_registry_.reset();
    policy_user_manager_controller_.reset();
    if (user_manager_) {
      user_manager_->Destroy();
      user_manager_.reset();
    }
    user_manager_ = std::make_unique<user_manager::UserManagerImpl>(
        std::make_unique<UserManagerDelegateImpl>(),
        TestingBrowserProcess::GetGlobal()->local_state());
    policy_user_manager_controller_ =
        std::make_unique<PolicyUserManagerController>(
            user_manager_.get(), ash::CrosSettings::Get(),
            DeviceSettingsService::Get(),
            /*minimum_version_policy_handler=*/nullptr,
            /*device_local_account_policy_service=*/nullptr);
    user_image_manager_registry_ =
        std::make_unique<ash::UserImageManagerRegistry>(
            TestingBrowserProcess::GetGlobal()->local_state(),
            TestingBrowserProcess::GetGlobal()->shared_url_loader_factory(),
            user_manager_.get());
    // Initialize `UserManager` after `UserImageManagerRegistry` creation to
    // follow initialization order in
    // `BrowserProcessPlatformPart::InitializeUserManager()`
    user_manager_->Initialize();

    // PolicyUserManagerController ctor posts a task to reload policies.
    // Also ensure that all existing ongoing user manager tasks are completed.
    task_environment_.RunUntilIdle();
  }

  void SetDeviceSettings(bool ephemeral_users_enabled,
                         const std::string& owner) {
    settings_helper_.SetBoolean(kAccountsPrefEphemeralUsersEnabled,
                                ephemeral_users_enabled);
    settings_helper_.SetString(kDeviceOwner, owner);
  }

  void SetMaxUserProfilesDeviceSetting(int max_users) {
    settings_helper_.SetInteger(kAccountsPrefDeviceMaxUserProfiles, max_users);
  }

  void SetKioskAccountPrefs(
      policy::DeviceLocalAccount::EphemeralMode ephemeral_mode,
      const std::string& account_id = kDeviceLocalAccountId,
      int type = static_cast<int>(policy::DeviceLocalAccountType::kKioskApp)) {
    settings_helper_.Set(
        kAccountsPrefDeviceLocalAccounts,
        base::Value(base::ListValue().Append(
            base::DictValue()
                .Set(kAccountsPrefDeviceLocalAccountsKeyId, account_id)
                .Set(kAccountsPrefDeviceLocalAccountsKeyType, type)
                .Set(kAccountsPrefDeviceLocalAccountsKeyEphemeralMode,
                     static_cast<int>(ephemeral_mode))
                .Set(kAccountsPrefDeviceLocalAccountsKeyKioskAppId, ""))));
  }

  // Should be used to setup device local accounts of `TYPE_PUBLIC_SESSION`.
  void SetDeviceLocalPublicAccount(
      const std::string& account_id,
      policy::DeviceLocalAccountType type,
      policy::DeviceLocalAccount::EphemeralMode ephemeral_mode) {
    settings_helper_.Set(
        kAccountsPrefDeviceLocalAccounts,
        base::Value(base::ListValue().Append(
            base::DictValue()
                .Set(kAccountsPrefDeviceLocalAccountsKeyId, account_id)
                .Set(kAccountsPrefDeviceLocalAccountsKeyType,
                     static_cast<int>(type))
                .Set(kAccountsPrefDeviceLocalAccountsKeyEphemeralMode,
                     static_cast<int>(ephemeral_mode)))));
  }

  void SetUpArcKioskAccountPersistentPrefs() {
    const std::string email =
        std::string("test@") + user_manager::kArcKioskDomain;

    SetKioskAccountPrefs(policy::DeviceLocalAccount::EphemeralMode::kDisable,
                         /* account_id= */ email, /* type=kArcKiosk */ 2);
    TestingBrowserProcess::GetGlobal()->local_state()->Set(
        user_manager::prefs::kDeviceLocalAccountsWithSavedData,
        base::Value(base::ListValue().Append(email)));
    user_manager::KnownUser(TestingBrowserProcess::GetGlobal()->local_state())
        .SaveKnownUser(
            AccountId::FromUserEmailGaiaId(email, GaiaId("fake_gaia_id")));
  }

  size_t GetArcKioskAccountsWithSavedDataCount() {
    return TestingBrowserProcess::GetGlobal()
        ->local_state()
        ->GetList(user_manager::prefs::kDeviceLocalAccountsWithSavedData)
        .size();
  }

  size_t GetKnownUsersCount() {
    return user_manager::KnownUser(
               TestingBrowserProcess::GetGlobal()->local_state())
        .GetKnownAccountIds()
        .size();
  }

  void RetrieveTrustedDevicePolicies() {
    policy_user_manager_controller_->RetrieveTrustedDevicePolicies();
  }

 protected:
  const AccountId kiosk_account_id_ =
      CreateDeviceLocalAccountId(kDeviceLocalAccountId,
                                 policy::DeviceLocalAccountType::kKioskApp);

  // The call chain
  // - `ProfileRequiresPolicyUnknown`
  // - `UserManagerImpl::UserLoggedIn()`
  // - `UserManagerImpl::NotifyOnLogin()`
  // - `UserSessionManager::InitNonKioskExtensionFeaturesSessionType()`
  // calls
  // `extensions::SetCurrentFeatureSessionType(FeatureSessionType::kRegular)`
  //
  // |session_type_| is used to capture the original session type during |SetUp|
  // and set it back to what it was during |TearDown|.
  std::unique_ptr<base::AutoReset<extensions::mojom::FeatureSessionType>>
      session_type_;

  content::BrowserTaskEnvironment task_environment_;
  system::ScopedFakeStatisticsProvider fake_statistics_provider_;

  ScopedCrosSettingsTestHelper settings_helper_;

  std::unique_ptr<user_manager::UserManagerImpl> user_manager_;
  std::unique_ptr<PolicyUserManagerController> policy_user_manager_controller_;
  std::unique_ptr<ash::UserImageManagerRegistry> user_image_manager_registry_;
  base::ScopedTempDir temp_dir_;
  base::AutoReset<bool> skip_default_user_image_download_ =
      UserImageManagerImpl::SkipDefaultUserImageDownloadForTesting();
  base::AutoReset<bool> skip_profile_image_download_ =
      UserImageManagerImpl::SkipProfileImageDownloadForTesting();
};

TEST_F(UserManagerTest, RetrieveTrustedDevicePolicies) {
  SetEphemeralModeConfig(user_manager::UserManager::EphemeralModeConfig(
      /* included_by_default= */ true,
      /* include_list= */ std::vector<AccountId>{},
      /* exclude_list= */ std::vector<AccountId>{}));
  SetUserManagerOwnerId(EmptyAccountId());

  SetDeviceSettings(
      /* ephemeral_users_enabled= */ false,
      /* owner= */ kOwnerEmail);
  RetrieveTrustedDevicePolicies();

  EXPECT_FALSE(IsEphemeralAccountId(EmptyAccountId()));

  EXPECT_EQ(GetUserManagerOwnerId(), kOwnerAccountId);
}

// Tests that `IsEphemeralAccountId(account_id)` returns false when `account_id`
// is a device owner account id.
TEST_F(UserManagerTest, IsEphemeralAccountIdFalseForOwnerAccountId) {
  EXPECT_FALSE(IsEphemeralAccountId(kOwnerAccountId));

  SetDeviceSettings(
      /* ephemeral_users_enabled= */ true,
      /* owner= */ kOwnerEmail);
  RetrieveTrustedDevicePolicies();

  EXPECT_FALSE(IsEphemeralAccountId(kOwnerAccountId));
}

// Tests that `IsEphemeralAccountId(account_id)` returns true when `account_id`
// is a guest account id.
TEST_F(UserManagerTest, IsEphemeralAccountIdTrueForGuestAccountId) {
  EXPECT_TRUE(IsEphemeralAccountId(user_manager::GuestAccountId()));

  SetDeviceSettings(
      /* ephemeral_users_enabled= */ false,
      /* owner= */ kOwnerEmail);
  RetrieveTrustedDevicePolicies();

  EXPECT_TRUE(IsEphemeralAccountId(user_manager::GuestAccountId()));
}

// Tests that `IsEphemeralAccountId(account_id)` returns false when `account_id`
// is a stub account id.
TEST_F(UserManagerTest, IsEphemeralAccountIdFalseForStubAccountId) {
  EXPECT_FALSE(IsEphemeralAccountId(user_manager::StubAccountId()));

  SetDeviceSettings(
      /* ephemeral_users_enabled= */ true,
      /* owner= */ kOwnerEmail);
  RetrieveTrustedDevicePolicies();

  EXPECT_FALSE(IsEphemeralAccountId(user_manager::StubAccountId()));
}

// Tests that `IsEphemeralAccountId(account_id)` returns true when `account_id`
// is a public account id.
TEST_F(UserManagerTest, IsEphemeralAccountIdTrueForPublicAccountId) {
  // Set all ephemeral related policies to `false` to make sure that policies
  // don't affect ephemeral mode of the public account.
  SetDeviceSettings(
      /* ephemeral_users_enabled= */ false,
      /* owner= */ kOwnerEmail);
  SetDeviceLocalPublicAccount(
      kDeviceLocalAccountId, policy::DeviceLocalAccountType::kPublicSession,
      policy::DeviceLocalAccount::EphemeralMode::kDisable);
  RetrieveTrustedDevicePolicies();

  const AccountId public_accout_id = CreateDeviceLocalAccountId(
      kDeviceLocalAccountId, policy::DeviceLocalAccountType::kPublicSession);
  EXPECT_TRUE(IsEphemeralAccountId(public_accout_id));
}

// Tests that `UserManager` correctly parses device-wide ephemeral users policy
// by calling `IsEphemeralAccountId(account_id)` function.
TEST_F(UserManagerTest, IsEphemeralAccountIdUsesEphemeralUsersEnabledPolicy) {
  EXPECT_FALSE(IsEphemeralAccountId(EmptyAccountId()));

  SetDeviceSettings(
      /* ephemeral_users_enabled= */ true,
      /* owner= */ kOwnerEmail);
  RetrieveTrustedDevicePolicies();

  EXPECT_TRUE(IsEphemeralAccountId(EmptyAccountId()));
}

// Tests that `UserManager` correctly parses device-local accounts with
// ephemeral mode equals to `kFollowDeviceWidePolicy` by calling
// `IsEphemeralAccountId(account_id)` function.
TEST_F(UserManagerTest,
       IsEphemeralAccountIdRespectsFollowDeviceWidePolicyEphemeralMode) {
  EXPECT_FALSE(IsEphemeralAccountId(kiosk_account_id_));

  SetDeviceSettings(
      /* ephemeral_users_enabled= */ true,
      /* owner= */ kOwnerEmail);
  SetKioskAccountPrefs(
      policy::DeviceLocalAccount::EphemeralMode::kFollowDeviceWidePolicy);
  RetrieveTrustedDevicePolicies();
  EXPECT_TRUE(IsEphemeralAccountId(kiosk_account_id_));

  SetDeviceSettings(
      /* ephemeral_users_enabled= */ false,
      /* owner= */ kOwnerEmail);
  RetrieveTrustedDevicePolicies();
  EXPECT_FALSE(IsEphemeralAccountId(kiosk_account_id_));
}

// Tests that `UserManager` correctly parses device-local accounts with
// ephemeral mode equals to `kUnset` by calling
// `IsEphemeralAccountId(account_id)` function.
TEST_F(UserManagerTest, IsEphemeralAccountIdRespectsUnsetEphemeralMode) {
  EXPECT_FALSE(IsEphemeralAccountId(kiosk_account_id_));

  SetDeviceSettings(
      /* ephemeral_users_enabled= */ true,
      /* owner= */ kOwnerEmail);
  SetKioskAccountPrefs(policy::DeviceLocalAccount::EphemeralMode::kUnset);
  RetrieveTrustedDevicePolicies();
  EXPECT_TRUE(IsEphemeralAccountId(kiosk_account_id_));

  SetDeviceSettings(
      /* ephemeral_users_enabled= */ false,
      /* owner= */ kOwnerEmail);
  RetrieveTrustedDevicePolicies();
  EXPECT_FALSE(IsEphemeralAccountId(kiosk_account_id_));
}

// Tests that `UserManager` correctly parses device-local accounts with
// ephemeral mode equals to `kDisable` by calling
// `IsEphemeralAccountId(account_id)` function.
TEST_F(UserManagerTest, IsEphemeralAccountIdRespectsDisableEphemeralMode) {
  EXPECT_FALSE(IsEphemeralAccountId(kiosk_account_id_));

  SetDeviceSettings(
      /* ephemeral_users_enabled= */ true,
      /* owner= */ kOwnerEmail);
  SetKioskAccountPrefs(policy::DeviceLocalAccount::EphemeralMode::kDisable);
  RetrieveTrustedDevicePolicies();

  EXPECT_TRUE(IsEphemeralAccountId(EmptyAccountId()));
  EXPECT_FALSE(IsEphemeralAccountId(kiosk_account_id_));
}

// Tests that `UserManager` correctly parses device-local accounts with
// ephemeral mode equals to `kEnable` by calling
// `IsEphemeralAccountId(account_id)` function.
TEST_F(UserManagerTest, IsEphemeralAccountIdRespectsEnableEphemeralMode) {
  EXPECT_FALSE(IsEphemeralAccountId(kiosk_account_id_));

  SetDeviceSettings(
      /* ephemeral_users_enabled= */ false,
      /* owner= */ kOwnerEmail);
  SetKioskAccountPrefs(policy::DeviceLocalAccount::EphemeralMode::kEnable);
  RetrieveTrustedDevicePolicies();

  EXPECT_FALSE(IsEphemeralAccountId(EmptyAccountId()));
  EXPECT_TRUE(IsEphemeralAccountId(kiosk_account_id_));
}

// This test covers b/293320330.
// User manager should contain kiosk account, but `kRegularUsersPref` local
// state should not have kiosk account.
TEST_F(UserManagerTest, DoNotSaveKioskAccountsToKRegularUsersPref) {
  SetKioskAccountPrefs(policy::DeviceLocalAccount::EphemeralMode::kEnable);
  user_manager::UserManager::Get()->UserLoggedIn(
      kiosk_account_id_,
      user_manager::TestHelper::GetFakeUsernameHash(kiosk_account_id_));
  ResetUserManager();
  ASSERT_TRUE(user_manager::TestHelper(user_manager::UserManager::Get())
                  .AddRegularUser(kAccountId0));
  user_manager::UserManager::Get()->UserLoggedIn(
      kAccountId0, user_manager::TestHelper::GetFakeUsernameHash(kAccountId0));
  ResetUserManager();

  EXPECT_EQ(1U, TestingBrowserProcess::GetGlobal()
                    ->local_state()
                    ->GetList(user_manager::prefs::kRegularUsersPref)
                    .size());
  EXPECT_EQ(2U, user_manager::UserManager::Get()->GetPersistedUsers().size());

  SetDeviceSettings(
      /* ephemeral_users_enabled= */ true,
      /* owner= */ kOwnerEmail);
  RetrieveTrustedDevicePolicies();

  EXPECT_TRUE(TestingBrowserProcess::GetGlobal()
                  ->local_state()
                  ->GetList(user_manager::prefs::kRegularUsersPref)
                  .empty());
  EXPECT_EQ(1U, user_manager::UserManager::Get()->GetPersistedUsers().size());
}

TEST_F(UserManagerTest, RemoveUser) {
  // Create owner account and login in.
  ASSERT_TRUE(user_manager::TestHelper(user_manager_.get())
                  .AddRegularUser(kOwnerAccountId));
  user_manager_->UserLoggedIn(
      kOwnerAccountId,
      user_manager::TestHelper::GetFakeUsernameHash(kOwnerAccountId));

  // Recreate the user manager to log out all accounts.
  ResetUserManager();

  // Create non-owner account  and login in.
  ASSERT_TRUE(user_manager::TestHelper(user_manager_.get())
                  .AddRegularUser(kAccountId0));
  user_manager_->UserLoggedIn(
      kAccountId0, user_manager::TestHelper::GetFakeUsernameHash(kAccountId0));
  // Log-in owner account.
  user_manager_->UserLoggedIn(
      kOwnerAccountId,
      user_manager::TestHelper::GetFakeUsernameHash(kOwnerAccountId));

  ASSERT_EQ(2U, user_manager_->GetPersistedUsers().size());

  // Removing logged-in account is unacceptable.
  user_manager_->RemoveUser(kAccountId0,
                            user_manager::UserRemovalReason::UNKNOWN);
  EXPECT_EQ(2U, user_manager_->GetPersistedUsers().size());

  // Recreate the user manager to log out all accounts.
  ResetUserManager();

  UserManagerObserverTest observer_test;
  base::ScopedObservation<user_manager::UserManager,
                          user_manager::UserManager::Observer>
      observation{&observer_test};
  observation.Observe(user_manager_.get());
  ASSERT_EQ(2U, user_manager_->GetPersistedUsers().size());
  ASSERT_EQ(0U, user_manager_->GetLoggedInUsers().size());

  // Get a pointer to the user that will be removed.
  user_manager::User* user_to_remove = nullptr;
  for (user_manager::User* user : user_manager_->GetPersistedUsers()) {
    if (user->GetAccountId() == kAccountId0) {
      user_to_remove = user;
      break;
    }
  }
  ASSERT_TRUE(user_to_remove);
  ASSERT_EQ(kAccountId0, user_to_remove->GetAccountId());

  // Pass the account id of the user to be removed from the user list to verify
  // that a reference to the account id will not be used after user removal.
  user_manager_->RemoveUser(kAccountId0,
                            user_manager::UserRemovalReason::UNKNOWN);
  EXPECT_EQ(1, observer_test.OnUserToBeRemovedCallCount());
  EXPECT_EQ(1, observer_test.OnUserRemovedCallCount());
  EXPECT_EQ(1U, user_manager_->GetPersistedUsers().size());

  // Removing owner account is unacceptable.
  observer_test.ResetCallCounts();
  user_manager_->RemoveUser(kOwnerAccountId,
                            user_manager::UserRemovalReason::UNKNOWN);
  EXPECT_EQ(0, observer_test.OnUserToBeRemovedCallCount());
  EXPECT_EQ(0, observer_test.OnUserRemovedCallCount());
  EXPECT_EQ(1U, user_manager_->GetPersistedUsers().size());
}

// The user who logs in while the removal waits for the owner to be determined
// must not be removed.
TEST_F(UserManagerTest, RemoveUserLoggedInWhileWaitingForOwner) {
  ASSERT_TRUE(user_manager::TestHelper(user_manager_.get())
                  .AddRegularUser(kOwnerAccountId));
  ASSERT_TRUE(user_manager::TestHelper(user_manager_.get())
                  .AddRegularUser(kAccountId0));

  // Recreate the user manager without the owner determined.
  settings_helper_.SetTrustedStatus(
      CrosSettingsProvider::TEMPORARILY_UNTRUSTED);
  ResetUserManager();
  ASSERT_EQ(2U, user_manager_->GetPersistedUsers().size());

  UserManagerObserverTest observer_test;
  base::ScopedObservation<user_manager::UserManager,
                          user_manager::UserManager::Observer>
      observation{&observer_test};
  observation.Observe(user_manager_.get());

  // The removal waits for the owner to be determined.
  user_manager_->RemoveUser(kAccountId0,
                            user_manager::UserRemovalReason::UNKNOWN);
  EXPECT_EQ(0, observer_test.OnUserRemovedCallCount());

  user_manager_->UserLoggedIn(
      kAccountId0, user_manager::TestHelper::GetFakeUsernameHash(kAccountId0));
  SetUserManagerOwnerId(kOwnerAccountId);

  EXPECT_EQ(0, observer_test.OnUserRemovedCallCount());
  const user_manager::User* user = user_manager_->FindUser(kAccountId0);
  ASSERT_TRUE(user);
  EXPECT_TRUE(user->is_logged_in());
  EXPECT_EQ(2U, user_manager_->GetPersistedUsers().size());
}

TEST_F(UserManagerTest, RemoveRegularUsersExceptOwnerFromList) {
  ASSERT_TRUE(user_manager::TestHelper(user_manager::UserManager::Get())
                  .AddRegularUser(kOwnerAccountId));
  user_manager::UserManager::Get()->UserLoggedIn(
      kOwnerAccountId,
      user_manager::TestHelper::GetFakeUsernameHash(kOwnerAccountId));
  ResetUserManager();
  ASSERT_TRUE(user_manager::TestHelper(user_manager::UserManager::Get())
                  .AddRegularUser(kAccountId0));
  user_manager::UserManager::Get()->UserLoggedIn(
      kAccountId0, user_manager::TestHelper::GetFakeUsernameHash(kAccountId0));
  ResetUserManager();
  ASSERT_TRUE(user_manager::TestHelper(user_manager::UserManager::Get())
                  .AddRegularUser(kAccountId1));
  user_manager::UserManager::Get()->UserLoggedIn(
      kAccountId1, user_manager::TestHelper::GetFakeUsernameHash(kAccountId1));
  ResetUserManager();

  SetKioskAccountPrefs(policy::DeviceLocalAccount::EphemeralMode::kEnable);
  user_manager::UserManager::Get()->UserLoggedIn(
      kiosk_account_id_,
      user_manager::TestHelper::GetFakeUsernameHash(kiosk_account_id_));
  ResetUserManager();

  const user_manager::UserList* users =
      &user_manager::UserManager::Get()->GetPersistedUsers();
  ASSERT_EQ(4U, users->size());
  EXPECT_EQ((*users)[0]->GetAccountId(), kiosk_account_id_);
  EXPECT_EQ((*users)[1]->GetAccountId(), kAccountId1);
  EXPECT_EQ((*users)[2]->GetAccountId(), kAccountId0);
  EXPECT_EQ((*users)[3]->GetAccountId(), kOwnerAccountId);

  SetDeviceSettings(
      /* ephemeral_users_enabled= */ true,
      /* owner= */ kOwnerEmail);
  RetrieveTrustedDevicePolicies();

  users = &user_manager::UserManager::Get()->GetPersistedUsers();
  EXPECT_EQ(2U, users->size());
  // Kiosk is not a regular user and is not removed.
  EXPECT_EQ((*users)[0]->GetAccountId(), kiosk_account_id_);
  EXPECT_EQ((*users)[1]->GetAccountId(), kOwnerAccountId);
}

TEST_F(UserManagerTest, RegularUserLoggedInAsEphemeral) {
  SetDeviceSettings(
      /* ephemeral_users_enabled= */ true,
      /* owner= */ kOwnerEmail);
  RetrieveTrustedDevicePolicies();

  ASSERT_TRUE(user_manager::TestHelper(user_manager::UserManager::Get())
                  .AddRegularUser(kOwnerAccountId));
  user_manager::UserManager::Get()->UserLoggedIn(
      kOwnerAccountId,
      user_manager::TestHelper::GetFakeUsernameHash(kOwnerAccountId));
  ResetUserManager();
  ASSERT_TRUE(user_manager::TestHelper(user_manager::UserManager::Get())
                  .AddRegularUser(kAccountId0));
  user_manager::UserManager::Get()->UserLoggedIn(
      kAccountId0, user_manager::TestHelper::GetFakeUsernameHash(kAccountId0));
  ResetUserManager();

  const user_manager::UserList* users =
      &user_manager::UserManager::Get()->GetPersistedUsers();
  EXPECT_EQ(1U, users->size());
  EXPECT_EQ((*users)[0]->GetAccountId(), kOwnerAccountId);
}

TEST_F(UserManagerTest, ScreenLockAvailability) {
  // Log in the user and create the profile.
  ASSERT_TRUE(user_manager::TestHelper(user_manager::UserManager::Get())
                  .AddRegularUser(kOwnerAccountId));
  user_manager::UserManager::Get()->UserLoggedIn(
      kOwnerAccountId,
      user_manager::TestHelper::GetFakeUsernameHash(kOwnerAccountId));

  TestingPrefServiceSimple prefs;
  user_manager::UserManagerImpl::RegisterProfilePrefs(prefs.registry());
  // To simplify the dependency, register the pref directly.
  // In production, this is registered in ash::PowerPrefs.
  prefs.registry()->RegisterBooleanPref(prefs::kAllowScreenLock, true);

  user_manager::UserManager::Get()->OnUserProfileCreated(kOwnerAccountId,
                                                         &prefs);

  // Verify that the user is allowed to lock the screen.
  EXPECT_TRUE(user_manager::UserManager::Get()->GetActiveUser()->CanLock());
  EXPECT_EQ(1U, user_manager::UserManager::Get()->GetUnlockUsers().size());

  // The user is not allowed to lock the screen.
  prefs.SetBoolean(prefs::kAllowScreenLock, false);
  EXPECT_FALSE(user_manager::UserManager::Get()->GetActiveUser()->CanLock());
  EXPECT_EQ(0U, user_manager::UserManager::Get()->GetUnlockUsers().size());

  user_manager::UserManager::Get()->OnUserProfileWillBeDestroyed(
      kOwnerAccountId);
}

TEST_F(UserManagerTest, ProfileRequiresPolicyUnknown) {
  ASSERT_TRUE(user_manager::TestHelper(user_manager::UserManager::Get())
                  .AddRegularUser(kOwnerAccountId));
  user_manager::UserManager::Get()->UserLoggedIn(
      kOwnerAccountId,
      user_manager::TestHelper::GetFakeUsernameHash(kOwnerAccountId));
  user_manager::KnownUser known_user(
      TestingBrowserProcess::GetGlobal()->local_state());
  EXPECT_EQ(user_manager::ProfileRequiresPolicy::kUnknown,
            known_user.GetProfileRequiresPolicy(kOwnerAccountId));
  ResetUserManager();
}

// Test that |RecordOwner| can save owner email into local state and
// |GetOwnerEmail| can retrieve it.
TEST_F(UserManagerTest, RecordOwner) {
  // Initially `GetOwnerEmail` should return a nullopt.
  std::optional<std::string> owner =
      user_manager::UserManager::Get()->GetOwnerEmail();
  EXPECT_FALSE(owner.has_value());

  // Save a user as an owner.
  user_manager::UserManager::Get()->RecordOwner(
      AccountId::FromUserEmail(kOwnerEmail));

  // Now `GetOwnerEmail` should return the email of the user above.
  owner = user_manager::UserManager::Get()->GetOwnerEmail();
  ASSERT_TRUE(owner.has_value());
  EXPECT_EQ(owner.value(), kOwnerEmail);
}

TEST_F(UserManagerTest, RemoveDeprecatedArcKioskAccountOnStartUpByDefault) {
  base::HistogramTester histogram_tester;
  SetUpArcKioskAccountPersistentPrefs();

  ResetUserManager();

  EXPECT_EQ(0U, GetArcKioskAccountsWithSavedDataCount());
  EXPECT_EQ(0U, GetKnownUsersCount());
  histogram_tester.ExpectTotalCount(
      user_manager::UserManagerImpl::kDeprecatedArcKioskUsersHistogramName, 1);
  histogram_tester.ExpectBucketCount(
      user_manager::UserManagerImpl::kDeprecatedArcKioskUsersHistogramName,
      user_manager::UserManagerImpl::DeprecatedArcKioskUserStatus::kDeleted,
      /* expected_count= */ 1);
}

TEST_F(UserManagerTest,
       HideDeprecatedArcKioskAccountOnStartUpWhenTheFeatureDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      user_manager::kRemoveDeprecatedArcKioskUsersOnStartup);

  base::HistogramTester histogram_tester;
  SetUpArcKioskAccountPersistentPrefs();

  ResetUserManager();

  EXPECT_EQ(0U, GetArcKioskAccountsWithSavedDataCount());
  // The ARC kiosk user has not been removed, just hidden.
  EXPECT_EQ(1U, GetKnownUsersCount());
  histogram_tester.ExpectTotalCount(
      user_manager::UserManagerImpl::kDeprecatedArcKioskUsersHistogramName, 1);
  histogram_tester.ExpectBucketCount(
      user_manager::UserManagerImpl::kDeprecatedArcKioskUsersHistogramName,
      user_manager::UserManagerImpl::DeprecatedArcKioskUserStatus::kHidden,
      /* expected_count= */ 1);
}

// Test that profile prefs is available for `User` under its profile created
// callback.
TEST_F(UserManagerTest, ProfilePrefs) {
  // Simulates login.
  ASSERT_TRUE(user_manager::TestHelper(user_manager_.get())
                  .AddRegularUser(kAccountId0));
  user_manager_->UserLoggedIn(
      kAccountId0, user_manager::TestHelper::GetFakeUsernameHash(kAccountId0));

  // Adds a profile created callback and verifies profile prefs is available
  // when the callback runs.
  bool callback_called = false;
  user_manager::User* user = user_manager_->GetActiveUser();
  user->AddProfileCreatedObserver(base::BindLambdaForTesting([&]() {
    EXPECT_NE(user->GetProfilePrefs(), nullptr);
    callback_called = true;
  }));

  // Triggers profile created callback.
  TestingPrefServiceSimple prefs;
  user_manager::UserManagerImpl::RegisterProfilePrefs(prefs.registry());
  user_manager_->OnUserProfileCreated(kAccountId0, &prefs);

  // Profile created callback should be called.
  EXPECT_TRUE(callback_called);

  // Cleans up references to `prefs` since it will go out of scope.
  user_manager_->OnUserProfileWillBeDestroyed(kAccountId0);
}

TEST_F(UserManagerTest, EnsureUserRegular) {
  EXPECT_EQ(user_manager_->GetPersistedUsers().size(), 0u);
  EXPECT_FALSE(user_manager_->FindUser(kAccountId0));
  EXPECT_TRUE(user_manager_->EnsureUser(kAccountId0,
                                        user_manager::UserType::kRegular,
                                        /*is_ephemeral=*/false));
  EXPECT_EQ(user_manager_->GetPersistedUsers().size(), 1u);
  EXPECT_TRUE(user_manager_->FindUser(kAccountId0));

  // Calling EnsureUser for the existing user is no-op.
  EXPECT_FALSE(user_manager_->EnsureUser(kAccountId0,
                                         user_manager::UserType::kRegular,
                                         /*is_ephemeral=*/false));
  EXPECT_EQ(user_manager_->GetPersistedUsers().size(), 1u);
}

TEST_F(UserManagerTest, EnsureUserEphemeralRegular) {
  EXPECT_EQ(user_manager_->GetPersistedUsers().size(), 0u);
  EXPECT_FALSE(user_manager_->FindUser(kAccountId0));
  EXPECT_TRUE(user_manager_->EnsureUser(kAccountId0,
                                        user_manager::UserType::kRegular,
                                        /*is_ephemeral=*/true));
  // Ephemeral user should not be listed in persisted list.
  EXPECT_EQ(user_manager_->GetPersistedUsers().size(), 0u);
  EXPECT_TRUE(user_manager_->FindUser(kAccountId0));
}

TEST_F(UserManagerTest, EnsureUserChild) {
  EXPECT_EQ(user_manager_->GetPersistedUsers().size(), 0u);
  EXPECT_FALSE(user_manager_->FindUser(kAccountId0));
  EXPECT_TRUE(user_manager_->EnsureUser(kAccountId0,
                                        user_manager::UserType::kChild,
                                        /*is_ephemeral=*/false));
  EXPECT_EQ(user_manager_->GetPersistedUsers().size(), 1u);
  EXPECT_TRUE(user_manager_->FindUser(kAccountId0));

  // Calling EnsureUser for the existing user is no-op.
  EXPECT_FALSE(user_manager_->EnsureUser(kAccountId0,
                                         user_manager::UserType::kChild,
                                         /*is_ephemeral=*/false));
  EXPECT_EQ(user_manager_->GetPersistedUsers().size(), 1u);
}

TEST_F(UserManagerTest, EnsureUserTypeSwitch) {
  // EnsureUser may switch UserType between kRegular and kChild.
  ASSERT_TRUE(user_manager_->EnsureUser(kAccountId0,
                                        user_manager::UserType::kRegular,
                                        /*is_ephemeral=*/false));
  auto* user = user_manager_->FindUser(kAccountId0);
  ASSERT_TRUE(user);
  EXPECT_EQ(user->GetType(), user_manager::UserType::kRegular);

  // Switch from kRegular to kChild.
  EXPECT_FALSE(user_manager_->EnsureUser(kAccountId0,
                                         user_manager::UserType::kChild,
                                         /*is_ephemeral=*/false));
  EXPECT_EQ(user->GetType(), user_manager::UserType::kChild);

  // Move back from kChild to kRegular.
  EXPECT_FALSE(user_manager_->EnsureUser(kAccountId0,
                                         user_manager::UserType::kRegular,
                                         /*is_ephemeral=*/false));
  EXPECT_EQ(user->GetType(), user_manager::UserType::kRegular);
}

TEST_F(UserManagerTest, EnsureUserGuest) {
  EXPECT_FALSE(user_manager_->FindUser(user_manager::GuestAccountId()));
  EXPECT_TRUE(user_manager_->EnsureUser(user_manager::GuestAccountId(),
                                        user_manager::UserType::kGuest,
                                        /*is_ephemeral=*/false));
  auto* user = user_manager_->FindUser(user_manager::GuestAccountId());
  ASSERT_TRUE(user);
  EXPECT_EQ(user->GetType(), user_manager::UserType::kGuest);

  // Guest user is not in a persisted list.
  EXPECT_EQ(user_manager_->GetPersistedUsers().size(), 0u);
}

TEST_F(UserManagerTest, EnsureUserPublicAccount) {
  EXPECT_FALSE(user_manager_->FindUser(kAccountId0));
  EXPECT_TRUE(user_manager_->EnsureUser(kAccountId0,
                                        user_manager::UserType::kPublicAccount,
                                        /*is_ephemeral=*/false));
  EXPECT_TRUE(user_manager_->FindUser(kAccountId0));

  // Creation of a PublicAccount User happens only when, in the previous
  // chrome process, it's marked as deleted, then Chrome is restarted (e.g.
  // due to crash). In the case, the created user should not be listed in
  // the persisted list.
  EXPECT_EQ(user_manager_->GetPersistedUsers().size(), 0u);
}

TEST_F(UserManagerTest, MaxUserProfilesPolicyEnforcementOnLoginScreen) {
  const std::vector<AccountId> accounts = {
      kAccountId0, kAccountId1, kAccountId2, kAccountId3, kAccountId4};
  for (const auto& account_id : accounts) {
    ASSERT_TRUE(user_manager::TestHelper(user_manager::UserManager::Get())
                    .AddRegularUser(account_id));
    user_manager::UserManager::Get()->UserLoggedIn(
        account_id, user_manager::TestHelper::GetFakeUsernameHash(account_id));
    ResetUserManager();
  }

  const user_manager::UserList* users =
      &user_manager::UserManager::Get()->GetPersistedUsers();
  ASSERT_EQ(5U, users->size());
  EXPECT_EQ((*users)[0]->GetAccountId(), kAccountId4);
  EXPECT_EQ((*users)[1]->GetAccountId(), kAccountId3);
  EXPECT_EQ((*users)[2]->GetAccountId(), kAccountId2);
  EXPECT_EQ((*users)[3]->GetAccountId(), kAccountId1);
  EXPECT_EQ((*users)[4]->GetAccountId(), kAccountId0);

  // Set policy to allow at most 3 user profiles.
  SetMaxUserProfilesDeviceSetting(3);
  RetrieveTrustedDevicePolicies();

  users = &user_manager::UserManager::Get()->GetPersistedUsers();
  EXPECT_EQ(3U, users->size());
  EXPECT_EQ((*users)[0]->GetAccountId(), kAccountId4);
  EXPECT_EQ((*users)[1]->GetAccountId(), kAccountId3);
  EXPECT_EQ((*users)[2]->GetAccountId(), kAccountId2);
}

TEST_F(UserManagerTest, MaxUserProfilesNotEnforcedDuringSession) {
  // Set policy to allow at most 2 user profiles.
  SetMaxUserProfilesDeviceSetting(2);
  RetrieveTrustedDevicePolicies();

  // User 0 logs in.
  ASSERT_TRUE(user_manager::TestHelper(user_manager::UserManager::Get())
                  .AddRegularUser(kAccountId0));
  user_manager::UserManager::Get()->UserLoggedIn(
      kAccountId0, user_manager::TestHelper::GetFakeUsernameHash(kAccountId0));
  ResetUserManager();

  // User 1 logs in.
  ASSERT_TRUE(user_manager::TestHelper(user_manager::UserManager::Get())
                  .AddRegularUser(kAccountId1));
  user_manager::UserManager::Get()->UserLoggedIn(
      kAccountId1, user_manager::TestHelper::GetFakeUsernameHash(kAccountId1));
  ResetUserManager();

  // User 2 logs in, exceeding the limit.
  ASSERT_TRUE(user_manager::TestHelper(user_manager::UserManager::Get())
                  .AddRegularUser(kAccountId2));
  user_manager::UserManager::Get()->UserLoggedIn(
      kAccountId2, user_manager::TestHelper::GetFakeUsernameHash(kAccountId2));

  // Apply the policy while the session is running: the limit is set on the
  // `UserManager`, but enforcement is skipped because a user is logged in.
  RetrieveTrustedDevicePolicies();

  // Users are not trimmed while a session is running.
  EXPECT_EQ(3U, user_manager::UserManager::Get()->GetPersistedUsers().size());

  // The limit is enforced once back on the login screen. `ResetUserManager()`
  // creates a fresh `UserManager` whose limit is unset - the value lives in
  // CrosSettings and is only pushed into `UserManager` by
  // `RetrieveTrustedDevicePolicies()` - so re-apply the policy explicitly.
  ResetUserManager();
  RetrieveTrustedDevicePolicies();

  const user_manager::UserList& users =
      user_manager::UserManager::Get()->GetPersistedUsers();
  ASSERT_EQ(2U, users.size());
  EXPECT_EQ(users[0]->GetAccountId(), kAccountId2);
  EXPECT_EQ(users[1]->GetAccountId(), kAccountId1);
}

TEST_F(UserManagerTest, MaxUserProfilesPreservesDeviceOwner) {
  SetDeviceSettings(/*ephemeral_users_enabled=*/false,
                    /*owner=*/kOwnerEmail);
  RetrieveTrustedDevicePolicies();

  // Owner logs in first.
  ASSERT_TRUE(user_manager::TestHelper(user_manager::UserManager::Get())
                  .AddRegularUser(kOwnerAccountId));
  user_manager::UserManager::Get()->UserLoggedIn(
      kOwnerAccountId,
      user_manager::TestHelper::GetFakeUsernameHash(kOwnerAccountId));
  ResetUserManager();

  // User 0 logs in.
  ASSERT_TRUE(user_manager::TestHelper(user_manager::UserManager::Get())
                  .AddRegularUser(kAccountId0));
  user_manager::UserManager::Get()->UserLoggedIn(
      kAccountId0, user_manager::TestHelper::GetFakeUsernameHash(kAccountId0));
  ResetUserManager();

  // User 1 logs in.
  ASSERT_TRUE(user_manager::TestHelper(user_manager::UserManager::Get())
                  .AddRegularUser(kAccountId1));
  user_manager::UserManager::Get()->UserLoggedIn(
      kAccountId1, user_manager::TestHelper::GetFakeUsernameHash(kAccountId1));
  ResetUserManager();

  const user_manager::UserList* users =
      &user_manager::UserManager::Get()->GetPersistedUsers();
  ASSERT_EQ(3U, users->size());
  EXPECT_EQ((*users)[0]->GetAccountId(), kAccountId1);
  EXPECT_EQ((*users)[1]->GetAccountId(), kAccountId0);
  EXPECT_EQ((*users)[2]->GetAccountId(), kOwnerAccountId);

  // Set policy to allow at most 2 user profiles.
  SetMaxUserProfilesDeviceSetting(2);
  RetrieveTrustedDevicePolicies();

  users = &user_manager::UserManager::Get()->GetPersistedUsers();
  EXPECT_EQ(2U, users->size());
  // Owner is preserved even though it is the oldest account; User 0 is pruned.
  EXPECT_EQ((*users)[0]->GetAccountId(), kAccountId1);
  EXPECT_EQ((*users)[1]->GetAccountId(), kOwnerAccountId);
}

TEST_F(UserManagerTest, MaxUserProfilesExemptsDeviceLocalAccounts) {
  // Add 2 regular users.
  ASSERT_TRUE(user_manager::TestHelper(user_manager::UserManager::Get())
                  .AddRegularUser(kAccountId0));
  user_manager::UserManager::Get()->UserLoggedIn(
      kAccountId0, user_manager::TestHelper::GetFakeUsernameHash(kAccountId0));
  ResetUserManager();

  ASSERT_TRUE(user_manager::TestHelper(user_manager::UserManager::Get())
                  .AddRegularUser(kAccountId1));
  user_manager::UserManager::Get()->UserLoggedIn(
      kAccountId1, user_manager::TestHelper::GetFakeUsernameHash(kAccountId1));
  ResetUserManager();

  // Add a Kiosk account.
  SetKioskAccountPrefs(policy::DeviceLocalAccount::EphemeralMode::kDisable);
  user_manager::UserManager::Get()->UserLoggedIn(
      kiosk_account_id_,
      user_manager::TestHelper::GetFakeUsernameHash(kiosk_account_id_));
  ResetUserManager();

  const user_manager::UserList* users =
      &user_manager::UserManager::Get()->GetPersistedUsers();
  ASSERT_EQ(3U, users->size());

  // Cap regular profiles at 1.
  SetMaxUserProfilesDeviceSetting(1);
  RetrieveTrustedDevicePolicies();

  users = &user_manager::UserManager::Get()->GetPersistedUsers();
  // 1 Kiosk + 1 regular user remaining (User 0 was pruned).
  EXPECT_EQ(2U, users->size());
  EXPECT_EQ((*users)[0]->GetAccountId(), kiosk_account_id_);
  EXPECT_EQ((*users)[1]->GetAccountId(), kAccountId1);
}

TEST_F(UserManagerTest, MaxUserProfilesZeroAndNegativeAllowsUnlimitedUsers) {
  const std::vector<AccountId> accounts = {kAccountId0, kAccountId1,
                                           kAccountId2};
  for (const auto& account_id : accounts) {
    ASSERT_TRUE(user_manager::TestHelper(user_manager::UserManager::Get())
                    .AddRegularUser(account_id));
    user_manager::UserManager::Get()->UserLoggedIn(
        account_id, user_manager::TestHelper::GetFakeUsernameHash(account_id));
    ResetUserManager();
  }

  EXPECT_EQ(3U, user_manager::UserManager::Get()->GetPersistedUsers().size());

  // 0 means unlimited.
  SetMaxUserProfilesDeviceSetting(0);
  RetrieveTrustedDevicePolicies();
  EXPECT_FALSE(
      user_manager::UserManager::Get()->GetMaxUserProfiles().has_value());
  EXPECT_EQ(3U, user_manager::UserManager::Get()->GetPersistedUsers().size());

  // Negative value also means unlimited.
  SetMaxUserProfilesDeviceSetting(-1);
  RetrieveTrustedDevicePolicies();
  EXPECT_FALSE(
      user_manager::UserManager::Get()->GetMaxUserProfiles().has_value());
  EXPECT_EQ(3U, user_manager::UserManager::Get()->GetPersistedUsers().size());
}

TEST_F(UserManagerTest, MaxUserProfilesChildAccountTrimmed) {
  // Add a regular user first.
  ASSERT_TRUE(user_manager::TestHelper(user_manager::UserManager::Get())
                  .AddRegularUser(kAccountId0));
  user_manager::UserManager::Get()->UserLoggedIn(
      kAccountId0, user_manager::TestHelper::GetFakeUsernameHash(kAccountId0));
  ResetUserManager();

  // Add a child user second (more recent).
  ASSERT_TRUE(user_manager::TestHelper(user_manager::UserManager::Get())
                  .AddChildUser(kAccountId1));
  user_manager::UserManager::Get()->UserLoggedIn(
      kAccountId1, user_manager::TestHelper::GetFakeUsernameHash(kAccountId1));
  ResetUserManager();

  EXPECT_EQ(2U, user_manager::UserManager::Get()->GetPersistedUsers().size());

  // Cap at 1 profile. Oldest regular user (User 0) should be pruned, child user
  // (User 1) kept.
  SetMaxUserProfilesDeviceSetting(1);
  RetrieveTrustedDevicePolicies();

  const auto& users = user_manager::UserManager::Get()->GetPersistedUsers();
  EXPECT_EQ(1U, users.size());
  EXPECT_EQ(users[0]->GetAccountId(), kAccountId1);
}

TEST_F(UserManagerTest, MaxUserProfilesPreservesDeviceOwnerWhenLimitIsOne) {
  SetDeviceSettings(/*ephemeral_users_enabled=*/false,
                    /*owner=*/kOwnerEmail);
  RetrieveTrustedDevicePolicies();

  // Owner logs in.
  ASSERT_TRUE(user_manager::TestHelper(user_manager::UserManager::Get())
                  .AddRegularUser(kOwnerAccountId));
  user_manager::UserManager::Get()->UserLoggedIn(
      kOwnerAccountId,
      user_manager::TestHelper::GetFakeUsernameHash(kOwnerAccountId));
  ResetUserManager();

  // User 0 logs in.
  ASSERT_TRUE(user_manager::TestHelper(user_manager::UserManager::Get())
                  .AddRegularUser(kAccountId0));
  user_manager::UserManager::Get()->UserLoggedIn(
      kAccountId0, user_manager::TestHelper::GetFakeUsernameHash(kAccountId0));
  ResetUserManager();

  EXPECT_EQ(2U, user_manager::UserManager::Get()->GetPersistedUsers().size());

  // Cap at 1 profile. The owner cannot be removed, so User 0 is pruned even
  // though it is the most recently used account.
  SetMaxUserProfilesDeviceSetting(1);
  RetrieveTrustedDevicePolicies();

  const user_manager::UserList& users =
      user_manager::UserManager::Get()->GetPersistedUsers();
  ASSERT_EQ(1U, users.size());
  EXPECT_EQ(users[0]->GetAccountId(), kOwnerAccountId);
}

TEST_F(UserManagerTest, SaveAuthPrefsSkipsUnchangedLocalStateUpdate) {
  ASSERT_TRUE(user_manager::TestHelper(user_manager::UserManager::Get())
                  .AddRegularUser(kAccountId0));

  // ScopedDictPrefUpdate notifies PrefChangeRegistrar and marks Local State
  // dirty on destruction even when setting an identical value, so counting
  // pref change notifications verifies whether the update was skipped.
  PrefChangeRegistrar registrar;
  registrar.Init(TestingBrowserProcess::GetGlobal()->local_state());
  int changes = 0;
  auto on_change = base::BindLambdaForTesting([&]() { ++changes; });
  registrar.Add(user_manager::prefs::kUserOAuthTokenStatus, on_change);
  registrar.Add(user_manager::prefs::kUserForceOnlineSignin, on_change);

  // First save writes both missing per-user entries to Local State.
  auto* user_manager = user_manager::UserManager::Get();
  user_manager->SaveUserOAuthStatus(
      kAccountId0, user_manager::User::OAUTH2_TOKEN_STATUS_VALID);
  user_manager->SaveForceOnlineSignin(kAccountId0, false);
  EXPECT_EQ(changes, 2);

  // Saving the same values again (as on repeat logins) should be a no-op.
  user_manager->SaveUserOAuthStatus(
      kAccountId0, user_manager::User::OAUTH2_TOKEN_STATUS_VALID);
  user_manager->SaveForceOnlineSignin(kAccountId0, false);
  EXPECT_EQ(changes, 2);

  // Changing the values should still update Local State.
  user_manager->SaveUserOAuthStatus(
      kAccountId0, user_manager::User::OAUTH2_TOKEN_STATUS_INVALID);
  user_manager->SaveForceOnlineSignin(kAccountId0, true);
  EXPECT_EQ(changes, 4);
}

}  // namespace ash
