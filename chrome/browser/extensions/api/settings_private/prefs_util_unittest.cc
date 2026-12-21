// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/extensions/api/settings_private/prefs_util.h"

#include <optional>

#include "base/memory/raw_ptr.h"
#include "base/test/scoped_feature_list.h"
#include "base/values.h"
#include "chrome/browser/extensions/api/settings_private/prefs_util_enums.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/pref_names.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/base/testing_profile_manager.h"
#include "components/prefs/pref_service.h"
#include "components/proxy_config/proxy_config_pref_names.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "ash/constants/ash_features.h"
#include "ash/constants/ash_pref_names.h"
#include "chrome/browser/ash/child_accounts/parent_access_code/parent_access_service.h"
#include "chrome/browser/ash/login/users/profile_user_manager_controller.h"
#include "chrome/browser/ash/login/users/scoped_account_id_annotator.h"
#include "chrome/browser/ash/settings/scoped_cros_settings_test_helper.h"
#include "chrome/browser/policy/profile_policy_connector.h"
#include "chromeos/ash/components/browser_context_helper/browser_context_helper.h"
#include "chromeos/ash/components/browser_context_helper/browser_context_types.h"
#include "chromeos/ash/components/install_attributes/install_attributes.h"
#include "chromeos/ash/components/install_attributes/stub_install_attributes.h"
#include "chromeos/ash/components/policy/device_local_account/device_local_account_type.h"
#include "components/account_id/account_id.h"
#include "components/prefs/testing_pref_service.h"
#include "components/session_manager/test/user_session_test_environment.h"
#include "components/user_manager/user.h"
#include "components/user_manager/user_manager.h"
#include "components/user_manager/user_names.h"
#include "google_apis/gaia/gaia_id.h"
#endif

namespace extensions {

#if BUILDFLAG(IS_CHROMEOS)
namespace {

constexpr char kTestDohTemplate[] = "https://doh.example/dns-query{?dns}";

}  // namespace
#endif  // BUILDFLAG(IS_CHROMEOS)

class PrefsUtilTest : public testing::Test {
 public:
  PrefsUtilTest() : profile_manager_(TestingBrowserProcess::GetGlobal()) {}

  void SetUp() override {
    ASSERT_TRUE(profile_manager_.SetUp());
    profile_ = profile_manager_.CreateTestingProfile("test_profile");
    prefs_util_ = std::make_unique<PrefsUtil>(profile_);
  }

  void TearDown() override {
    prefs_util_.reset();
    profile_ = nullptr;
  }

 protected:
  content::BrowserTaskEnvironment task_environment_;
  TestingProfileManager profile_manager_;
  raw_ptr<TestingProfile> profile_;
  std::unique_ptr<PrefsUtil> prefs_util_;
};

TEST_F(PrefsUtilTest, GetAllowlistedPref) {
  profile_->GetPrefs()->SetBoolean(::prefs::kShowHomeButton, true);

  std::optional<api::settings_private::PrefObject> pref =
      prefs_util_->GetPref(::prefs::kShowHomeButton);
  ASSERT_TRUE(pref.has_value());
  EXPECT_EQ(pref->key, ::prefs::kShowHomeButton);
  EXPECT_EQ(pref->type, api::settings_private::PrefType::kBoolean);
  ASSERT_TRUE(pref->value);
  EXPECT_TRUE(pref->value->is_bool());
  EXPECT_TRUE(pref->value->GetBool());
}

TEST_F(PrefsUtilTest, SetAllowlistedPref) {
  base::Value value(true);
  EXPECT_EQ(prefs_util_->SetPref(::prefs::kShowHomeButton, &value),
            settings_private::SetPrefResult::SUCCESS);
  EXPECT_TRUE(profile_->GetPrefs()->GetBoolean(::prefs::kShowHomeButton));

  base::Value value2(false);
  EXPECT_EQ(prefs_util_->SetPref(::prefs::kShowHomeButton, &value2),
            settings_private::SetPrefResult::SUCCESS);
  EXPECT_FALSE(profile_->GetPrefs()->GetBoolean(::prefs::kShowHomeButton));
}

TEST_F(PrefsUtilTest, GetNonAllowlistedPref) {
  std::optional<api::settings_private::PrefObject> pref =
      prefs_util_->GetPref("non_allowlisted_pref");
  EXPECT_FALSE(pref.has_value());
}

TEST_F(PrefsUtilTest, SetNonAllowlistedPref) {
  base::Value value(true);
  EXPECT_EQ(prefs_util_->SetPref("non_allowlisted_pref", &value),
            settings_private::SetPrefResult::PREF_NOT_FOUND);
}

TEST_F(PrefsUtilTest, SetPrefTypeMismatch) {
  const base::Value value("invalid");
  for (const char* pref_name : {
           ::prefs::kRestoreOnStartup,        // Integer
           ::prefs::kShowHomeButton,          // Boolean
           ::prefs::kURLsToRestoreOnStartup,  // List
           proxy_config::prefs::kProxy,       // Dictionary
       }) {
    SCOPED_TRACE(pref_name);
    const PrefService::Preference* pref =
        profile_->GetPrefs()->FindPreference(pref_name);
    ASSERT_TRUE(pref);
    const base::Value original_value = pref->GetValue()->Clone();
    EXPECT_EQ(prefs_util_->SetPref(pref_name, &value),
              settings_private::SetPrefResult::PREF_TYPE_MISMATCH);
    EXPECT_EQ(*pref->GetValue(), original_value);
  }
}

// Regression test for http://crash/browse?q=reportid=%273b8cc7a091742d56%27.
TEST_F(PrefsUtilTest, SetPref_FixesUpValidUrl) {
  base::Value value("example.com");
  EXPECT_EQ(prefs_util_->SetPref(::prefs::kHomePage, &value),
            settings_private::SetPrefResult::SUCCESS);
  EXPECT_EQ(profile_->GetPrefs()->GetString(::prefs::kHomePage),
            "http://example.com/");
}

// Regression test for http://crash/browse?q=reportid=%273b8cc7a091742d56%27.
TEST_F(PrefsUtilTest, SetPref_FixesUpInvalidUrl) {
  base::Value value("http://%");  // Invalid URL
  EXPECT_EQ(prefs_util_->SetPref(::prefs::kHomePage, &value),
            settings_private::SetPrefResult::SUCCESS);
  EXPECT_EQ(profile_->GetPrefs()->GetString(::prefs::kHomePage), "");
}

TEST_F(PrefsUtilTest, GlicPrefsAllowlisted) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(features::kGlic);
  glic::GlicEnabling::ScopedBypassEnablementChecksForTesting scoped_glic_bypass;

  std::optional<api::settings_private::PrefObject> pref =
      prefs_util_->GetPref(glic::prefs::kGlicHotkeyGlobalScopeEnabled);
  ASSERT_TRUE(pref.has_value());
  EXPECT_EQ(pref->key, glic::prefs::kGlicHotkeyGlobalScopeEnabled);
  EXPECT_EQ(pref->type, api::settings_private::PrefType::kBoolean);
}

#if BUILDFLAG(IS_CHROMEOS)
TEST_F(PrefsUtilTest, ChildUserTimezoneRequiresParentApproval) {
  ash::test::UserSessionTestEnvironment user_session_test_environment(
      TestingBrowserProcess::GetGlobal()->local_state());
  ash::ProfileUserManagerController profile_user_manager_controller(
      profile_manager_.profile_manager(), user_manager::UserManager::Get());
  ash::parent_access::ParentAccessService parent_access_service(
      TestingBrowserProcess::GetGlobal()->local_state());

  const AccountId account_id =
      AccountId::FromUserEmailGaiaId("child@example.com", GaiaId("12345"));
  ASSERT_TRUE(user_session_test_environment.AddChildUser(account_id));
  user_session_test_environment.LogIn(account_id);

  ash::ScopedAccountIdAnnotator annotator(profile_manager_.profile_manager(),
                                          account_id);
  TestingProfile* child_profile = profile_manager_.CreateTestingProfile(
      std::string(account_id.GetUserEmail()));
  {
    PrefsUtil child_prefs_util(child_profile);

    base::Value timezone_1("America/Los_Angeles");
    EXPECT_EQ(child_prefs_util.SetPref(ash::prefs::kUserTimezone, &timezone_1),
              settings_private::SetPrefResult::PREF_NOT_MODIFIABLE);

    parent_access_service.SetTimezoneChangeApproved(account_id, true);
    EXPECT_EQ(child_prefs_util.SetPref(ash::prefs::kUserTimezone, &timezone_1),
              settings_private::SetPrefResult::SUCCESS);
    EXPECT_EQ(child_profile->GetPrefs()->GetString(ash::prefs::kUserTimezone),
              "America/Los_Angeles");

    parent_access_service.SetTimezoneChangeApproved(account_id, false);
    base::Value timezone_2("Asia/Tokyo");
    EXPECT_EQ(child_prefs_util.SetPref(ash::prefs::kUserTimezone, &timezone_2),
              settings_private::SetPrefResult::PREF_NOT_MODIFIABLE);
    EXPECT_EQ(child_profile->GetPrefs()->GetString(ash::prefs::kUserTimezone),
              "America/Los_Angeles");
  }

  profile_manager_.DeleteTestingProfile(std::string(account_id.GetUserEmail()));
}

// A managed user's secure DNS write is not stored in `local_state`, even when
// only the mode is set by policy.
TEST_F(PrefsUtilTest, ManagedUserSecureDnsWriteNotStoredInLocalState) {
  profile_->GetProfilePolicyConnector()->OverrideIsManagedForTesting(true);
  TestingPrefServiceSimple* local_state =
      TestingBrowserProcess::GetGlobal()->GetTestingLocalState();
  local_state->SetManagedPref(::prefs::kDnsOverHttpsMode, base::Value("off"));

  base::Value templates(kTestDohTemplate);
  EXPECT_EQ(prefs_util_->SetPref(::prefs::kDnsOverHttpsTemplates, &templates),
            settings_private::SetPrefResult::PREF_NOT_MODIFIABLE);
  EXPECT_FALSE(local_state->GetUserPrefValue(::prefs::kDnsOverHttpsTemplates));
  EXPECT_FALSE(
      profile_->GetPrefs()->GetUserPrefValue(::prefs::kDnsOverHttpsTemplates));
}

// Managed users without a secure DNS policy (e.g. Family Link) read the secure
// DNS prefs from `local_state`, but can't write them there.
TEST_F(PrefsUtilTest, ManagedUserWithoutDohPolicyUsesLocalStateReadOnly) {
  profile_->GetProfilePolicyConnector()->OverrideIsManagedForTesting(true);
  PrefService* local_state = TestingBrowserProcess::GetGlobal()->local_state();
  ASSERT_FALSE(local_state->IsManagedPreference(::prefs::kDnsOverHttpsMode));
  local_state->SetString(::prefs::kDnsOverHttpsMode, "automatic");
  profile_->GetPrefs()->SetString(::prefs::kDnsOverHttpsMode, "off");

  std::optional<api::settings_private::PrefObject> pref =
      prefs_util_->GetPref(::prefs::kDnsOverHttpsMode);
  ASSERT_TRUE(pref.has_value());
  ASSERT_TRUE(pref->value);
  EXPECT_EQ(pref->value->GetString(), "automatic");

  base::Value mode("secure");
  base::Value templates(kTestDohTemplate);
  EXPECT_EQ(prefs_util_->SetPref(::prefs::kDnsOverHttpsMode, &mode),
            settings_private::SetPrefResult::PREF_NOT_MODIFIABLE);
  EXPECT_EQ(prefs_util_->SetPref(::prefs::kDnsOverHttpsTemplates, &templates),
            settings_private::SetPrefResult::PREF_NOT_MODIFIABLE);
  EXPECT_EQ(local_state->GetString(::prefs::kDnsOverHttpsMode), "automatic");
  EXPECT_FALSE(local_state->GetUserPrefValue(::prefs::kDnsOverHttpsTemplates));
}

TEST_F(PrefsUtilTest, ManagedUserSecureDnsWriteKillSwitchOff) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      ash::features::kKeepUserSecureDnsOutOfLocalState);
  profile_->GetProfilePolicyConnector()->OverrideIsManagedForTesting(true);
  PrefService* local_state = TestingBrowserProcess::GetGlobal()->local_state();

  base::Value templates(kTestDohTemplate);
  EXPECT_EQ(prefs_util_->SetPref(::prefs::kDnsOverHttpsTemplates, &templates),
            settings_private::SetPrefResult::SUCCESS);
  EXPECT_EQ(local_state->GetString(::prefs::kDnsOverHttpsTemplates),
            kTestDohTemplate);
}

TEST_F(PrefsUtilTest, UnmanagedUserSecureDnsWriteStaysInProfile) {
  PrefService* local_state = TestingBrowserProcess::GetGlobal()->local_state();

  base::Value templates(kTestDohTemplate);
  EXPECT_EQ(prefs_util_->SetPref(::prefs::kDnsOverHttpsTemplates, &templates),
            settings_private::SetPrefResult::SUCCESS);

  EXPECT_EQ(profile_->GetPrefs()->GetString(::prefs::kDnsOverHttpsTemplates),
            kTestDohTemplate);
  EXPECT_FALSE(local_state->GetUserPrefValue(::prefs::kDnsOverHttpsTemplates));
}

// Policy-only secure DNS identifier prefs are not exposed via settingsPrivate.
TEST_F(PrefsUtilTest, SecureDnsIdentifierPrefsNotAllowlisted) {
  PrefService* local_state = TestingBrowserProcess::GetGlobal()->local_state();

  EXPECT_FALSE(prefs_util_->GetPref(ash::prefs::kDnsOverHttpsSalt).has_value());
  EXPECT_FALSE(
      prefs_util_->GetPref(ash::prefs::kDnsOverHttpsTemplatesWithIdentifiers)
          .has_value());

  base::Value salt("testsalt");
  base::Value templates(kTestDohTemplate);
  EXPECT_EQ(prefs_util_->SetPref(ash::prefs::kDnsOverHttpsSalt, &salt),
            settings_private::SetPrefResult::PREF_NOT_FOUND);
  EXPECT_EQ(prefs_util_->SetPref(
                ash::prefs::kDnsOverHttpsTemplatesWithIdentifiers, &templates),
            settings_private::SetPrefResult::PREF_NOT_FOUND);
  EXPECT_FALSE(local_state->GetUserPrefValue(ash::prefs::kDnsOverHttpsSalt));
  EXPECT_FALSE(local_state->GetUserPrefValue(
      ash::prefs::kDnsOverHttpsTemplatesWithIdentifiers));
}

namespace {

settings_private::SetPrefResult SetBoolPrefAs(Profile* profile,
                                              const char* pref_name,
                                              bool value) {
  PrefsUtil prefs_util(profile);
  base::Value pref_value(value);
  return prefs_util.SetPref(pref_name, &pref_value);
}

}  // namespace

// Regression tests: the device-global Local State prefs behind the PCIe
// peripheral data access protection and the SkyVault "local user files"
// policy must not be writable through settingsPrivate from Guest, Managed
// Guest, Kiosk, Child, Incognito/OTR, or secondary profiles, nor, for the PCIe
// pref, from a regular user on a consumer device where the owner-signed
// CrosSetting is authoritative.
class PrefsUtilDeviceGlobalLocalStateTest : public PrefsUtilTest {
 protected:
  static constexpr const char* kPciePref =
      ash::prefs::kLocalStateDevicePeripheralDataAccessEnabled;
  static constexpr const char* kLocalFilesPref =
      ash::prefs::kLocalUserFilesAllowed;

  PrefService* local_state() {
    return TestingBrowserProcess::GetGlobal()->local_state();
  }

  // The fixture's TestingProfile already installed a StubInstallAttributes
  // (through ScopedCrosSettingsTestHelper); switch its mode in place.
  void SetEnrolled(bool enrolled) {
    ash::StubInstallAttributes* install_attributes =
        profile_->ScopedCrosSettingsTestHelper()->InstallAttributes();
    ASSERT_NE(install_attributes, nullptr);
    if (enrolled) {
      install_attributes->SetCloudManaged("example.com", "device-id");
    } else {
      install_attributes->SetConsumerOwned();
    }
    ASSERT_EQ(ash::InstallAttributes::Get()->IsEnterpriseManaged(), enrolled);
  }

  void ExpectCannotWriteDeviceGlobalPrefs(Profile* profile) {
    ASSERT_FALSE(local_state()->GetBoolean(kPciePref));
    ASSERT_TRUE(local_state()->GetBoolean(kLocalFilesPref));

    EXPECT_EQ(SetBoolPrefAs(profile, kPciePref, true),
              settings_private::SetPrefResult::PREF_NOT_MODIFIABLE);
    EXPECT_EQ(SetBoolPrefAs(profile, kLocalFilesPref, false),
              settings_private::SetPrefResult::PREF_NOT_MODIFIABLE);
    EXPECT_FALSE(local_state()->GetBoolean(kPciePref));
    EXPECT_TRUE(local_state()->GetBoolean(kLocalFilesPref));
  }

  void RunGuestSessionCase(bool enrolled) {
    ASSERT_NO_FATAL_FAILURE(SetEnrolled(enrolled));
    ash::test::UserSessionTestEnvironment user_session_test_environment(
        local_state());
    ash::ProfileUserManagerController profile_user_manager_controller(
        profile_manager_.profile_manager(), user_manager::UserManager::Get());
    ASSERT_TRUE(user_session_test_environment.AddGuestUser());
    user_session_test_environment.LogIn(user_manager::GuestAccountId());
    ash::ScopedAccountIdAnnotator annotator(profile_manager_.profile_manager(),
                                            user_manager::GuestAccountId());
    TestingProfile* guest_profile = profile_manager_.CreateGuestProfile();
    // chrome://os-settings in a Guest session runs on the off-the-record
    // guest profile.
    Profile* guest_session_profile =
        guest_profile->GetPrimaryOTRProfile(/*create_if_needed=*/true);
    ASSERT_TRUE(guest_session_profile->IsGuestSession());

    ExpectCannotWriteDeviceGlobalPrefs(guest_session_profile);

    profile_manager_.DeleteGuestProfile();
  }

  void RunRegularUserCase(
      bool enrolled,
      settings_private::SetPrefResult expected_pcie_result) {
    ASSERT_NO_FATAL_FAILURE(SetEnrolled(enrolled));
    ash::test::UserSessionTestEnvironment user_session_test_environment(
        local_state());
    ash::ProfileUserManagerController profile_user_manager_controller(
        profile_manager_.profile_manager(), user_manager::UserManager::Get());
    const AccountId account_id =
        AccountId::FromUserEmailGaiaId("user@example.com", GaiaId("54321"));
    ASSERT_TRUE(user_session_test_environment.AddRegularUser(account_id));
    user_session_test_environment.LogIn(account_id);
    ash::ScopedAccountIdAnnotator annotator(profile_manager_.profile_manager(),
                                            account_id);
    TestingProfile* profile = profile_manager_.CreateTestingProfile(
        std::string(account_id.GetUserEmail()));

    ASSERT_FALSE(local_state()->GetBoolean(kPciePref));
    ASSERT_TRUE(local_state()->GetBoolean(kLocalFilesPref));

    EXPECT_EQ(SetBoolPrefAs(profile, kPciePref, true), expected_pcie_result);
    EXPECT_EQ(local_state()->GetBoolean(kPciePref),
              expected_pcie_result == settings_private::SetPrefResult::SUCCESS);
    // The policy mirror is never user-writable, whoever asks.
    EXPECT_EQ(SetBoolPrefAs(profile, kLocalFilesPref, false),
              settings_private::SetPrefResult::PREF_NOT_MODIFIABLE);
    EXPECT_TRUE(local_state()->GetBoolean(kLocalFilesPref));

    local_state()->ClearPref(kPciePref);
    profile_manager_.DeleteTestingProfile(
        std::string(account_id.GetUserEmail()));
  }
};

TEST_F(PrefsUtilDeviceGlobalLocalStateTest,
       GuestSessionCannotWriteDeviceGlobalPrefsOnConsumerDevice) {
  RunGuestSessionCase(/*enrolled=*/false);
}

TEST_F(PrefsUtilDeviceGlobalLocalStateTest,
       GuestSessionCannotWriteDeviceGlobalPrefsOnEnrolledDevice) {
  RunGuestSessionCase(/*enrolled=*/true);
}

TEST_F(PrefsUtilDeviceGlobalLocalStateTest,
       RegularUserCannotWritePeripheralDataAccessPrefOnConsumerDevice) {
  RunRegularUserCase(/*enrolled=*/false,
                     settings_private::SetPrefResult::PREF_NOT_MODIFIABLE);
}

TEST_F(PrefsUtilDeviceGlobalLocalStateTest,
       RegularUserCanWritePeripheralDataAccessPrefOnEnrolledDevice) {
  RunRegularUserCase(/*enrolled=*/true,
                     settings_private::SetPrefResult::SUCCESS);
}

TEST_F(PrefsUtilDeviceGlobalLocalStateTest,
       IncognitoProfileCannotWriteDeviceGlobalPrefsOnEnrolledDevice) {
  ASSERT_NO_FATAL_FAILURE(SetEnrolled(/*enrolled=*/true));
  ash::test::UserSessionTestEnvironment user_session_test_environment(
      local_state());
  ash::ProfileUserManagerController profile_user_manager_controller(
      profile_manager_.profile_manager(), user_manager::UserManager::Get());
  const AccountId account_id =
      AccountId::FromUserEmailGaiaId("user@example.com", GaiaId("54321"));
  ASSERT_TRUE(user_session_test_environment.AddRegularUser(account_id));
  user_session_test_environment.LogIn(account_id);
  ash::ScopedAccountIdAnnotator annotator(profile_manager_.profile_manager(),
                                          account_id);
  TestingProfile* profile = profile_manager_.CreateTestingProfile(
      std::string(account_id.GetUserEmail()));
  Profile* incognito_profile =
      profile->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  ASSERT_TRUE(incognito_profile->IsIncognitoProfile());

  ExpectCannotWriteDeviceGlobalPrefs(incognito_profile);

  profile_manager_.DeleteTestingProfile(std::string(account_id.GetUserEmail()));
}

TEST_F(PrefsUtilDeviceGlobalLocalStateTest,
       NonUserProfileCannotWriteDeviceGlobalPrefsOnEnrolledDevice) {
  ASSERT_NO_FATAL_FAILURE(SetEnrolled(/*enrolled=*/true));
  ash::test::UserSessionTestEnvironment user_session_test_environment(
      local_state());
  ash::ProfileUserManagerController profile_user_manager_controller(
      profile_manager_.profile_manager(), user_manager::UserManager::Get());
  TestingProfile* signin_profile =
      profile_manager_.CreateTestingProfile(ash::kSigninBrowserContextBaseName);
  ASSERT_NE(signin_profile, nullptr);
  ASSERT_TRUE(signin_profile->IsRegularProfile());
  ASSERT_FALSE(ash::IsUserBrowserContext(signin_profile));
  ASSERT_EQ(
      ash::BrowserContextHelper::Get()->GetUserByBrowserContext(signin_profile),
      nullptr);

  ExpectCannotWriteDeviceGlobalPrefs(signin_profile);

  profile_manager_.DeleteTestingProfile(ash::kSigninBrowserContextBaseName);
}

TEST_F(PrefsUtilDeviceGlobalLocalStateTest,
       KioskUserCannotWriteDeviceGlobalPrefsOnEnrolledDevice) {
  ASSERT_NO_FATAL_FAILURE(SetEnrolled(/*enrolled=*/true));
  ash::test::UserSessionTestEnvironment user_session_test_environment(
      local_state());
  ash::ProfileUserManagerController profile_user_manager_controller(
      profile_manager_.profile_manager(), user_manager::UserManager::Get());
  const std::string kiosk_user_id = policy::GenerateDeviceLocalAccountUserId(
      "kiosk", policy::DeviceLocalAccountType::kWebKioskApp);
  user_manager::User* kiosk_user =
      user_session_test_environment.AddKioskWebAppUser(kiosk_user_id);
  ASSERT_NE(kiosk_user, nullptr);
  const AccountId account_id = kiosk_user->GetAccountId();
  user_session_test_environment.LogIn(account_id);
  ash::ScopedAccountIdAnnotator annotator(profile_manager_.profile_manager(),
                                          account_id);
  TestingProfile* kiosk_profile = profile_manager_.CreateTestingProfile(
      std::string(account_id.GetUserEmail()));

  ExpectCannotWriteDeviceGlobalPrefs(kiosk_profile);

  profile_manager_.DeleteTestingProfile(std::string(account_id.GetUserEmail()));
}

TEST_F(PrefsUtilDeviceGlobalLocalStateTest,
       ChildUserCannotWriteDeviceGlobalPrefsOnEnrolledDevice) {
  ASSERT_NO_FATAL_FAILURE(SetEnrolled(/*enrolled=*/true));
  ash::test::UserSessionTestEnvironment user_session_test_environment(
      local_state());
  ash::ProfileUserManagerController profile_user_manager_controller(
      profile_manager_.profile_manager(), user_manager::UserManager::Get());
  const AccountId account_id =
      AccountId::FromUserEmailGaiaId("child@example.com", GaiaId("67890"));
  ASSERT_TRUE(user_session_test_environment.AddChildUser(account_id));
  user_session_test_environment.LogIn(account_id);
  ash::ScopedAccountIdAnnotator annotator(profile_manager_.profile_manager(),
                                          account_id);
  TestingProfile* child_profile = profile_manager_.CreateTestingProfile(
      std::string(account_id.GetUserEmail()));

  ExpectCannotWriteDeviceGlobalPrefs(child_profile);

  profile_manager_.DeleteTestingProfile(std::string(account_id.GetUserEmail()));
}

TEST_F(PrefsUtilDeviceGlobalLocalStateTest,
       ManagedGuestCannotWriteDeviceGlobalPrefsOnEnrolledDevice) {
  ASSERT_NO_FATAL_FAILURE(SetEnrolled(/*enrolled=*/true));
  ash::test::UserSessionTestEnvironment user_session_test_environment(
      local_state());
  ash::ProfileUserManagerController profile_user_manager_controller(
      profile_manager_.profile_manager(), user_manager::UserManager::Get());
  const std::string mgs_user_id = policy::GenerateDeviceLocalAccountUserId(
      "mgs", policy::DeviceLocalAccountType::kPublicSession);
  user_manager::User* mgs_user =
      user_session_test_environment.AddPublicAccountUser(mgs_user_id);
  ASSERT_NE(mgs_user, nullptr);
  const AccountId account_id = mgs_user->GetAccountId();
  user_session_test_environment.LogIn(account_id);
  ash::ScopedAccountIdAnnotator annotator(profile_manager_.profile_manager(),
                                          account_id);
  TestingProfile* mgs_profile = profile_manager_.CreateTestingProfile(
      std::string(account_id.GetUserEmail()));

  ExpectCannotWriteDeviceGlobalPrefs(mgs_profile);

  profile_manager_.DeleteTestingProfile(std::string(account_id.GetUserEmail()));
}

TEST_F(PrefsUtilDeviceGlobalLocalStateTest,
       SecondaryRegularUserCannotWriteDeviceGlobalPrefsOnEnrolledDevice) {
  ASSERT_NO_FATAL_FAILURE(SetEnrolled(/*enrolled=*/true));
  ash::test::UserSessionTestEnvironment user_session_test_environment(
      local_state());
  ash::ProfileUserManagerController profile_user_manager_controller(
      profile_manager_.profile_manager(), user_manager::UserManager::Get());
  const AccountId primary_id =
      AccountId::FromUserEmailGaiaId("primary@example.com", GaiaId("11111"));
  const AccountId secondary_id =
      AccountId::FromUserEmailGaiaId("secondary@example.com", GaiaId("22222"));
  ASSERT_TRUE(user_session_test_environment.AddRegularUser(primary_id));
  ASSERT_TRUE(user_session_test_environment.AddRegularUser(secondary_id));

  user_session_test_environment.LogIn(primary_id);
  TestingProfile* primary_profile = nullptr;
  {
    ash::ScopedAccountIdAnnotator annotator(profile_manager_.profile_manager(),
                                            primary_id);
    primary_profile = profile_manager_.CreateTestingProfile(
        std::string(primary_id.GetUserEmail()));
  }

  user_session_test_environment.LogIn(secondary_id);
  TestingProfile* secondary_profile = nullptr;
  {
    ash::ScopedAccountIdAnnotator annotator(profile_manager_.profile_manager(),
                                            secondary_id);
    secondary_profile = profile_manager_.CreateTestingProfile(
        std::string(secondary_id.GetUserEmail()));
  }

  ExpectCannotWriteDeviceGlobalPrefs(secondary_profile);

  // Confirm the UI metadata indicates the primary user controls the PCIe pref
  // for secondary users when unmanaged, while policy still takes precedence
  // when managed.
  {
    PrefsUtil secondary_prefs_util(secondary_profile);
    std::optional<api::settings_private::PrefObject> secondary_pref =
        secondary_prefs_util.GetPref(kPciePref);
    ASSERT_TRUE(secondary_pref.has_value());
    EXPECT_EQ(secondary_pref->controlled_by,
              api::settings_private::ControlledBy::kPrimaryUser);
    EXPECT_EQ(secondary_pref->enforcement,
              api::settings_private::Enforcement::kEnforced);
    EXPECT_EQ(secondary_pref->controlled_by_name, primary_id.GetUserEmail());

    TestingPrefServiceSimple* testing_local_state =
        TestingBrowserProcess::GetGlobal()->GetTestingLocalState();
    testing_local_state->SetManagedPref(kPciePref, base::Value(false));
    std::optional<api::settings_private::PrefObject> managed_secondary_pref =
        secondary_prefs_util.GetPref(kPciePref);
    ASSERT_TRUE(managed_secondary_pref.has_value());
    EXPECT_EQ(managed_secondary_pref->controlled_by,
              api::settings_private::ControlledBy::kUserPolicy);
    EXPECT_EQ(managed_secondary_pref->enforcement,
              api::settings_private::Enforcement::kEnforced);
    testing_local_state->RemoveManagedPref(kPciePref);
  }

  // Confirm the primary user in the same multi-profile session sees no
  // primary-user restriction and can still write the PCIe pref while the
  // policy mirror remains read-only.
  {
    PrefsUtil primary_prefs_util(primary_profile);
    std::optional<api::settings_private::PrefObject> primary_pref =
        primary_prefs_util.GetPref(kPciePref);
    ASSERT_TRUE(primary_pref.has_value());
    EXPECT_EQ(primary_pref->controlled_by,
              api::settings_private::ControlledBy::kNone);
    EXPECT_EQ(primary_pref->enforcement,
              api::settings_private::Enforcement::kNone);
  }
  EXPECT_EQ(SetBoolPrefAs(primary_profile, kPciePref, true),
            settings_private::SetPrefResult::SUCCESS);
  EXPECT_TRUE(local_state()->GetBoolean(kPciePref));
  EXPECT_EQ(SetBoolPrefAs(primary_profile, kLocalFilesPref, false),
            settings_private::SetPrefResult::PREF_NOT_MODIFIABLE);
  EXPECT_TRUE(local_state()->GetBoolean(kLocalFilesPref));

  local_state()->ClearPref(kPciePref);
  profile_manager_.DeleteTestingProfile(
      std::string(secondary_id.GetUserEmail()));
  profile_manager_.DeleteTestingProfile(std::string(primary_id.GetUserEmail()));
}
#endif  // BUILDFLAG(IS_CHROMEOS)

}  // namespace extensions
