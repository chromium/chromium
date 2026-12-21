// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/ash/settings/pages/privacy/peripheral_data_access_handler.h"

#include <memory>
#include <optional>
#include <string>

#include "ash/constants/ash_pref_names.h"
#include "base/values.h"
#include "chrome/browser/ash/login/test/chrome_user_session_test_environment_delegate.h"
#include "chrome/browser/ash/settings/scoped_testing_cros_settings.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chromeos/ash/components/browser_context_helper/browser_context_helper.h"
#include "chromeos/ash/components/install_attributes/stub_install_attributes.h"
#include "chromeos/ash/components/policy/device_local_account/device_local_account_type.h"
#include "components/account_id/account_id.h"
#include "components/account_id/account_id_literal.h"
#include "components/prefs/testing_pref_service.h"
#include "components/session_manager/test/user_session_test_environment.h"
#include "components/user_manager/user.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_web_ui.h"
#include "google_apis/gaia/gaia_id.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace ash::settings {

namespace {

constexpr auto kPrimaryAccountId =
    AccountId::Literal::FromUserEmailGaiaId("primary@example.com",
                                            GaiaId::Literal("11111"));
constexpr auto kSecondaryAccountId =
    AccountId::Literal::FromUserEmailGaiaId("secondary@example.com",
                                            GaiaId::Literal("22222"));

constexpr char kLocalStatePrefName[] =
    "settings.local_state_device_pci_data_access_enabled";
constexpr char kCrosSettingPrefName[] =
    "cros.device.peripheral_data_access_enabled";

class TestPeripheralDataAccessHandler : public PeripheralDataAccessHandler {
 public:
  TestPeripheralDataAccessHandler(PrefService* local_state,
                                  Profile* profile,
                                  content::WebUI* web_ui)
      : PeripheralDataAccessHandler(local_state, profile) {
    set_web_ui(web_ui);
  }
  ~TestPeripheralDataAccessHandler() override = default;
};

}  // namespace

class PeripheralDataAccessHandlerTest : public testing::Test {
 public:
  void SetUp() override {
    auto* browser_process = TestingBrowserProcess::GetGlobal();
    user_session_test_environment_ =
        std::make_unique<test::UserSessionTestEnvironment>(
            browser_process->local_state(),
            std::make_unique<test::ChromeUserSessionTestEnvironmentDelegate>(
                browser_process));
  }

  void TearDown() override {
    user_session_test_environment_.reset();
    install_attributes_.reset();
  }

 protected:
  TestingPrefServiceSimple* local_state() {
    return TestingBrowserProcess::GetGlobal()->GetTestingLocalState();
  }

  test::UserSessionTestEnvironment& user_session_test_environment() {
    return *user_session_test_environment_;
  }

  void SetEnrolled(bool enrolled) {
    if (enrolled) {
      install_attributes_.emplace(StubInstallAttributes::CreateCloudManaged(
          "example.com", "device-id"));
    } else {
      install_attributes_.emplace(StubInstallAttributes::CreateConsumerOwned());
    }
  }

  Profile* GetProfile(const AccountId& account_id) {
    return Profile::FromBrowserContext(
        BrowserContextHelper::Get()->GetBrowserContextByAccountId(account_id));
  }

  base::DictValue GetPolicyStateFor(Profile* profile) {
    content::TestWebUI web_ui;
    TestPeripheralDataAccessHandler handler(local_state(), profile, &web_ui);
    handler.RegisterMessages();
    base::ListValue args;
    args.Append("callback-id");
    web_ui.HandleReceivedMessage("getPolicyState", args);
    EXPECT_EQ(1u, web_ui.call_data().size());
    if (web_ui.call_data().empty()) {
      return {};
    }
    const content::TestWebUI::CallData& data = *web_ui.call_data().back();
    EXPECT_EQ("cr.webUIResponse", data.function_name());
    EXPECT_EQ("callback-id", data.arg1()->GetString());
    EXPECT_TRUE(data.arg2()->GetBool());
    return data.arg3()->GetDict().Clone();
  }

 private:
  content::BrowserTaskEnvironment task_environment_;
  ScopedTestingCrosSettings cros_settings_;
  std::optional<ScopedStubInstallAttributes> install_attributes_;
  std::unique_ptr<test::UserSessionTestEnvironment>
      user_session_test_environment_;
};

TEST_F(PeripheralDataAccessHandlerTest,
       EnrolledDevicePrimaryRegularUserConfigurableUnlessManaged) {
  SetEnrolled(/*enrolled=*/true);
  ASSERT_TRUE(
      user_session_test_environment().AddRegularUser(kPrimaryAccountId));
  user_session_test_environment().LogIn(kPrimaryAccountId);
  Profile* profile = GetProfile(kPrimaryAccountId);

  base::DictValue state = GetPolicyStateFor(profile);
  EXPECT_EQ(kLocalStatePrefName, state.FindStr("prefName"));
  EXPECT_EQ(true, state.FindBool("isUserConfigurable"));

  local_state()->SetManagedPref(
      ash::prefs::kLocalStateDevicePeripheralDataAccessEnabled,
      base::Value(false));
  base::DictValue managed_state = GetPolicyStateFor(profile);
  EXPECT_EQ(kLocalStatePrefName, managed_state.FindStr("prefName"));
  EXPECT_EQ(false, managed_state.FindBool("isUserConfigurable"));
}

TEST_F(PeripheralDataAccessHandlerTest,
       EnrolledDeviceIncognitoProfileNotConfigurable) {
  SetEnrolled(/*enrolled=*/true);
  ASSERT_TRUE(
      user_session_test_environment().AddRegularUser(kPrimaryAccountId));
  user_session_test_environment().LogIn(kPrimaryAccountId);
  Profile* incognito_profile = GetProfile(kPrimaryAccountId)
                                   ->GetPrimaryOTRProfile(
                                       /*create_if_needed=*/true);
  ASSERT_TRUE(incognito_profile->IsIncognitoProfile());

  base::DictValue state = GetPolicyStateFor(incognito_profile);
  EXPECT_EQ(kLocalStatePrefName, state.FindStr("prefName"));
  EXPECT_EQ(false, state.FindBool("isUserConfigurable"));
}

TEST_F(PeripheralDataAccessHandlerTest,
       EnrolledDeviceSecondaryRegularUserNotConfigurable) {
  SetEnrolled(/*enrolled=*/true);
  ASSERT_TRUE(
      user_session_test_environment().AddRegularUser(kPrimaryAccountId));
  ASSERT_TRUE(
      user_session_test_environment().AddRegularUser(kSecondaryAccountId));
  user_session_test_environment().LogIn(kPrimaryAccountId);
  user_session_test_environment().LogIn(kSecondaryAccountId);

  base::DictValue primary_state =
      GetPolicyStateFor(GetProfile(kPrimaryAccountId));
  EXPECT_EQ(kLocalStatePrefName, primary_state.FindStr("prefName"));
  EXPECT_EQ(true, primary_state.FindBool("isUserConfigurable"));

  base::DictValue secondary_state =
      GetPolicyStateFor(GetProfile(kSecondaryAccountId));
  EXPECT_EQ(kLocalStatePrefName, secondary_state.FindStr("prefName"));
  EXPECT_EQ(false, secondary_state.FindBool("isUserConfigurable"));
}

TEST_F(PeripheralDataAccessHandlerTest,
       EnrolledDeviceChildUserNotConfigurable) {
  static constexpr auto kChildAccountId =
      AccountId::Literal::FromUserEmailGaiaId("child@example.com",
                                              GaiaId::Literal("33333"));
  SetEnrolled(/*enrolled=*/true);
  ASSERT_TRUE(user_session_test_environment().AddChildUser(kChildAccountId));
  user_session_test_environment().LogIn(kChildAccountId);

  base::DictValue state = GetPolicyStateFor(GetProfile(kChildAccountId));
  EXPECT_EQ(kLocalStatePrefName, state.FindStr("prefName"));
  EXPECT_EQ(false, state.FindBool("isUserConfigurable"));
}

TEST_F(PeripheralDataAccessHandlerTest,
       EnrolledDeviceKioskUserNotConfigurable) {
  SetEnrolled(/*enrolled=*/true);
  const std::string kiosk_user_id = policy::GenerateDeviceLocalAccountUserId(
      "kiosk", policy::DeviceLocalAccountType::kWebKioskApp);
  user_manager::User* kiosk_user =
      user_session_test_environment().AddKioskWebAppUser(kiosk_user_id);
  ASSERT_NE(kiosk_user, nullptr);
  const AccountId account_id = kiosk_user->GetAccountId();
  user_session_test_environment().LogIn(account_id);

  base::DictValue state = GetPolicyStateFor(GetProfile(account_id));
  EXPECT_EQ(kLocalStatePrefName, state.FindStr("prefName"));
  EXPECT_EQ(false, state.FindBool("isUserConfigurable"));
}

TEST_F(PeripheralDataAccessHandlerTest,
       EnrolledDeviceGuestUserNotConfigurable) {
  SetEnrolled(/*enrolled=*/true);
  user_manager::User* guest_user =
      user_session_test_environment().AddGuestUser();
  ASSERT_NE(guest_user, nullptr);
  const AccountId account_id = guest_user->GetAccountId();
  user_session_test_environment().LogIn(account_id);
  Profile* guest_profile = GetProfile(account_id);
  ASSERT_NE(guest_profile, nullptr);
  ASSERT_TRUE(guest_profile->IsGuestSession());
  ASSERT_TRUE(guest_profile->IsOffTheRecord());

  base::DictValue state = GetPolicyStateFor(guest_profile);
  EXPECT_EQ(kLocalStatePrefName, state.FindStr("prefName"));
  EXPECT_EQ(false, state.FindBool("isUserConfigurable"));
}

TEST_F(PeripheralDataAccessHandlerTest,
       EnrolledDeviceManagedGuestUserNotConfigurable) {
  SetEnrolled(/*enrolled=*/true);
  const std::string mgs_user_id = policy::GenerateDeviceLocalAccountUserId(
      "mgs", policy::DeviceLocalAccountType::kPublicSession);
  user_manager::User* mgs_user =
      user_session_test_environment().AddPublicAccountUser(mgs_user_id);
  ASSERT_NE(mgs_user, nullptr);
  const AccountId account_id = mgs_user->GetAccountId();
  user_session_test_environment().LogIn(account_id);

  base::DictValue state = GetPolicyStateFor(GetProfile(account_id));
  EXPECT_EQ(kLocalStatePrefName, state.FindStr("prefName"));
  EXPECT_EQ(false, state.FindBool("isUserConfigurable"));
}

TEST_F(PeripheralDataAccessHandlerTest,
       ConsumerDeviceRegularUserConfigurableUnlessManaged) {
  SetEnrolled(/*enrolled=*/false);
  ASSERT_TRUE(
      user_session_test_environment().AddRegularUser(kPrimaryAccountId));
  user_session_test_environment().LogIn(kPrimaryAccountId);
  Profile* profile = GetProfile(kPrimaryAccountId);

  base::DictValue state = GetPolicyStateFor(profile);
  EXPECT_EQ(kCrosSettingPrefName, state.FindStr("prefName"));
  EXPECT_EQ(true, state.FindBool("isUserConfigurable"));

  local_state()->SetManagedPref(
      ash::prefs::kLocalStateDevicePeripheralDataAccessEnabled,
      base::Value(false));
  base::DictValue managed_state = GetPolicyStateFor(profile);
  EXPECT_EQ(kCrosSettingPrefName, managed_state.FindStr("prefName"));
  EXPECT_EQ(false, managed_state.FindBool("isUserConfigurable"));
}

// Pins the existing consumer-branch behavior where secondary users are still
// reported as configurable even though `OwnerSettingsServiceAsh` rejects
// non-owner writes. This documents a known gap rather than desired long-term
// behavior.
TEST_F(PeripheralDataAccessHandlerTest,
       ConsumerDeviceSecondaryRegularUserIsConfigurable) {
  SetEnrolled(/*enrolled=*/false);
  ASSERT_TRUE(
      user_session_test_environment().AddRegularUser(kPrimaryAccountId));
  ASSERT_TRUE(
      user_session_test_environment().AddRegularUser(kSecondaryAccountId));
  user_session_test_environment().LogIn(kPrimaryAccountId);
  user_session_test_environment().LogIn(kSecondaryAccountId);

  base::DictValue secondary_state =
      GetPolicyStateFor(GetProfile(kSecondaryAccountId));
  EXPECT_EQ(kCrosSettingPrefName, secondary_state.FindStr("prefName"));
  EXPECT_EQ(true, secondary_state.FindBool("isUserConfigurable"));
}

TEST_F(PeripheralDataAccessHandlerTest,
       ConsumerDeviceGuestUserNotConfigurable) {
  SetEnrolled(/*enrolled=*/false);
  user_manager::User* guest_user =
      user_session_test_environment().AddGuestUser();
  ASSERT_NE(guest_user, nullptr);
  const AccountId account_id = guest_user->GetAccountId();
  user_session_test_environment().LogIn(account_id);
  Profile* guest_profile = GetProfile(account_id);
  ASSERT_NE(guest_profile, nullptr);
  ASSERT_TRUE(guest_profile->IsGuestSession());
  ASSERT_TRUE(guest_profile->IsOffTheRecord());

  base::DictValue state = GetPolicyStateFor(guest_profile);
  EXPECT_EQ(kCrosSettingPrefName, state.FindStr("prefName"));
  EXPECT_EQ(false, state.FindBool("isUserConfigurable"));
}

}  // namespace ash::settings
