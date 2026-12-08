// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/enterprise/util/managed_browser_utils.h"

#include <memory>
#include <tuple>
#include <utility>
#include <vector>

#include "base/memory/raw_ptr.h"
#include "base/test/scoped_feature_list.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/content_settings/host_content_settings_map_factory.h"
#include "chrome/browser/enterprise/browser_management/management_service_factory.h"
#include "chrome/common/pref_names.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/base/testing_profile_manager.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/content_settings/core/common/pref_names.h"
#include "components/policy/core/common/management/management_service.h"
#include "components/policy/core/common/management/scoped_management_service_override_for_testing.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/testing_pref_service.h"
#include "content/public/test/browser_task_environment.h"
#include "net/base/host_port_pair.h"
#include "net/cert/x509_certificate.h"
#include "net/ssl/client_cert_identity_test_util.h"
#include "net/test/cert_test_util.h"
#include "net/test/test_data_directory.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

#if !BUILDFLAG(IS_ANDROID)
#include "base/test/bind.h"
#include "chrome/browser/enterprise/connectors/device_trust/device_trust_connector_service_factory.h"
#include "chrome/browser/enterprise/signals/user_permission_service_factory.h"
#include "components/device_signals/core/browser/user_permission_service.h"
#include "components/enterprise/device_trust/core/device_trust_connector_service.h"
#include "components/keyed_service/core/keyed_service.h"
#endif  // !BUILDFLAG(IS_ANDROID)

#if !BUILDFLAG(IS_CHROMEOS)
#include "components/policy/core/browser/browser_policy_connector_base.h"
#include "components/policy/core/common/mock_configuration_policy_provider.h"
#include "components/policy/core/common/policy_map.h"
#include "components/policy/core/common/policy_types.h"
#endif  // !BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) || \
    BUILDFLAG(IS_CHROMEOS)
#include "components/device_signals/core/browser/pref_names.h"
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) ||
        // BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN)
#include "chrome/browser/ui/ui_features.h"
#endif  // BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN)
#if BUILDFLAG(IS_ANDROID)
#include "base/strings/utf_string_conversions.h"
#include "base/test/gtest_util.h"
#include "base/test/with_feature_override.h"
#include "chrome/browser/flags/android/chrome_feature_list.h"
#include "chrome/browser/profiles/profile_attributes_entry.h"
#include "chrome/browser/profiles/profile_attributes_storage.h"
#include "chrome/browser/signin/identity_test_environment_profile_adaptor.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/base/signin_prefs.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "google_apis/gaia/gaia_id.h"
#endif  // BUILDFLAG(IS_ANDROID)

using testing::UnorderedElementsAre;

namespace {
const char kRequestingUrl[] = "https://www.example.com";

// A GMock matcher that checks whether the
// `std::unique_ptr<net::ClientCertIdentity>` argument has the certificate
// that's equal to the expected `scoped_refptr<net::X509Certificate>`.
MATCHER_P(CertEq, expected_cert, "") {
  return arg->certificate()->EqualsExcludingChain(expected_cert.get());
}

}  // namespace

TEST(ManagedBrowserUtils, NoPolicies) {
  content::BrowserTaskEnvironment task_environment;
  TestingProfile profile;
  EXPECT_FALSE(enterprise_util::IsBrowserManaged(&profile));
}

TEST(ManagedBrowserUtils, HasManagedConnector) {
  content::BrowserTaskEnvironment task_environment;
  TestingProfile::Builder builder;
  builder.OverridePolicyConnectorIsManagedForTesting(true);

  std::unique_ptr<TestingProfile> profile = builder.Build();
  EXPECT_TRUE(enterprise_util::IsBrowserManaged(profile.get()));
}

TEST(ManagedBrowserUtils, GetRequestingUrl) {
  GURL expected("https://hostname:1234");
  net::HostPortPair host_port_pair("hostname", 1234);
  EXPECT_EQ(expected, enterprise_util::GetRequestingUrl(host_port_pair));
}

#if !BUILDFLAG(IS_CHROMEOS)
class ManagedBrowserUtilsTest : public testing::Test {
 protected:
  void SetUp() override {
    mock_provider_ =
        std::make_unique<policy::MockConfigurationPolicyProvider>();
    mock_provider_->Init();
    policy::BrowserPolicyConnectorBase::SetPolicyProviderForTesting(
        mock_provider_.get());
    ASSERT_TRUE(profile_manager_.SetUp());
    profile_ = profile_manager_.CreateTestingProfile("profile_name");
  }

  void TearDown() override {
    mock_provider_->Shutdown();
    policy::BrowserPolicyConnectorBase::SetPolicyProviderForTesting(nullptr);
  }

  TestingProfile* profile() { return profile_; }

  content::BrowserTaskEnvironment task_environment_;
  std::unique_ptr<policy::MockConfigurationPolicyProvider> mock_provider_;
  TestingProfileManager profile_manager_{TestingBrowserProcess::GetGlobal()};
  raw_ptr<TestingProfile> profile_;
};

TEST_F(ManagedBrowserUtilsTest, HasMachineLevelPolicies) {
  policy::PolicyMap map;
  map.Set("test-policy", policy::POLICY_LEVEL_MANDATORY,
          policy::POLICY_SCOPE_USER, policy::POLICY_SOURCE_PLATFORM,
          base::Value("hello"), nullptr);
  mock_provider_->UpdateChromePolicy(map);

  EXPECT_TRUE(enterprise_util::IsBrowserManaged(profile()));
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN)
TEST_F(ManagedBrowserUtilsTest, WorkProfileDefaultLabel) {
  // Ensure enterprise badging can be shown.
  std::u16string work_label = u"Work";

  {
    enterprise_util::SetUserAcceptedAccountManagement(profile(), true);
    policy::ScopedManagementServiceOverrideForTesting platform_management(
        policy::ManagementServiceFactory::GetForProfile(profile()),
        policy::EnterpriseManagementAuthority::CLOUD);
    EXPECT_EQ(enterprise_util::GetEnterpriseLabel(profile()), work_label);
  }

  {
    enterprise_util::SetUserAcceptedAccountManagement(profile(), false);
    policy::ScopedManagementServiceOverrideForTesting platform_management(
        policy::ManagementServiceFactory::GetForProfile(profile()),
        policy::EnterpriseManagementAuthority::CLOUD);
    EXPECT_NE(enterprise_util::GetEnterpriseLabel(profile()), work_label);
  }

  {
    enterprise_util::SetUserAcceptedAccountManagement(profile(), true);
    policy::ScopedManagementServiceOverrideForTesting platform_management(
        policy::ManagementServiceFactory::GetForProfile(profile()),
        policy::EnterpriseManagementAuthority::NONE);
    EXPECT_NE(enterprise_util::GetEnterpriseLabel(profile()), work_label);
  }

  {
    enterprise_util::SetUserAcceptedAccountManagement(profile(), false);
    EXPECT_NE(enterprise_util::GetEnterpriseLabel(profile()), work_label);
  }
}

TEST_F(ManagedBrowserUtilsTest, DefaultLabelDisabledbyPolicy) {
  profile()->GetPrefs()->SetInteger(
      prefs::kEnterpriseProfileBadgeToolbarSettings, 1);
  enterprise_util::SetUserAcceptedAccountManagement(profile(), true);
  policy::ScopedManagementServiceOverrideForTesting platform_management(
      policy::ManagementServiceFactory::GetForProfile(profile()),
      policy::EnterpriseManagementAuthority::CLOUD);

  // There should be no text because the policy fully disables badging.
  EXPECT_EQ(enterprise_util::GetEnterpriseLabel(profile()), std::u16string());
}

TEST_F(ManagedBrowserUtilsTest, CustomLabelDisabledbyPolicy) {
  profile()->GetPrefs()->SetString(prefs::kEnterpriseCustomLabelForProfile,
                                   "Custom Label");
  profile()->GetPrefs()->SetInteger(
      prefs::kEnterpriseProfileBadgeToolbarSettings, 1);
  enterprise_util::SetUserAcceptedAccountManagement(profile(), true);
  policy::ScopedManagementServiceOverrideForTesting platform_management(
      policy::ManagementServiceFactory::GetForProfile(profile()),
      policy::EnterpriseManagementAuthority::CLOUD);

  // There should be no label because the policy fully disables badging.
  EXPECT_EQ(enterprise_util::GetEnterpriseLabel(profile()), std::u16string());
}

TEST_F(ManagedBrowserUtilsTest, CustomLabelTruncated) {
  profile()->GetPrefs()->SetString(prefs::kEnterpriseCustomLabelForProfile,
                                   "Custom Label Can Be Max 16 Characters");
  enterprise_util::SetUserAcceptedAccountManagement(profile(), true);
  policy::ScopedManagementServiceOverrideForTesting platform_management(
      policy::ManagementServiceFactory::GetForProfile(profile()),
      policy::EnterpriseManagementAuthority::CLOUD);

  EXPECT_EQ(enterprise_util::GetEnterpriseLabel(profile()),
            u"Custom Label Can Be Max 16 Characters");
  // The text should be truncated to 16 characters followed by ellipsis.
  EXPECT_EQ(enterprise_util::GetEnterpriseLabel(profile(), true),
            u"Custom Label Can…");
}

class EnterpriseProfileBadgingTest : public testing::Test,
                                     public testing::WithParamInterface<bool> {
 public:
  void SetUp() override {
    ASSERT_TRUE(profile_manager_.SetUp());
    profile_ = profile_manager_.CreateTestingProfile("profile_name");
    enterprise_util::SetUserAcceptedAccountManagement(profile_,
                                                      managed_profile());
    if (managed_profile()) {
      scoped_browser_management_ =
          std::make_unique<policy::ScopedManagementServiceOverrideForTesting>(
              policy::ManagementServiceFactory::GetForProfile(profile_),
              policy::EnterpriseManagementAuthority::CLOUD);
    }
  }

  void TearDown() override {
    scoped_browser_management_.reset();
    profile_ = nullptr;
    profile_manager_.DeleteAllTestingProfiles();
  }

  TestingProfile* profile() { return profile_; }
  bool managed_profile() { return GetParam(); }

 private:
  content::BrowserTaskEnvironment task_environment_;
  TestingProfileManager profile_manager_{TestingBrowserProcess::GetGlobal()};
  raw_ptr<TestingProfile> profile_ = nullptr;
  std::unique_ptr<policy::ScopedManagementServiceOverrideForTesting>
      scoped_browser_management_;
};

TEST_P(EnterpriseProfileBadgingTest, CanShowEnterpriseBadging) {
  // When no custom policy is set, the visibility of each of the avatar badging
  // and profile menu badging depends on whether the profile is managed and if
  // each feature controlling the default behaviour is enabled.
  EXPECT_EQ(enterprise_util::CanShowEnterpriseBadgingForAvatar(profile()),
            managed_profile());
  EXPECT_EQ(enterprise_util::CanShowEnterpriseBadgingForMenu(profile()),
            managed_profile());

  profile()->GetPrefs()->SetString(prefs::kEnterpriseCustomLabelForProfile,
                                   "some_label");
  EXPECT_EQ(enterprise_util::CanShowEnterpriseBadgingForAvatar(profile()),
            managed_profile());

  profile()->GetPrefs()->SetString(prefs::kEnterpriseLogoUrlForProfile,
                                   "some_url");
  EXPECT_EQ(enterprise_util::CanShowEnterpriseBadgingForMenu(profile()),
            managed_profile());
}

TEST_P(EnterpriseProfileBadgingTest,
       CanNotShowEnterpriseBadgingForPrimaryOTRProfile) {
  Profile* primary_otr =
      profile()->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  // Profile badging should always return false in incognito.
  EXPECT_FALSE(enterprise_util::CanShowEnterpriseBadgingForAvatar(primary_otr));
  EXPECT_FALSE(enterprise_util::CanShowEnterpriseBadgingForMenu(primary_otr));
}

TEST_P(EnterpriseProfileBadgingTest,
       CanNotShowEnterpriseBadgingForNonPrimaryOTRProfile) {
  profile()->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  Profile* secondary_incognito = profile()->GetOffTheRecordProfile(
      Profile::OTRProfileID::CreateUnique("Test:NonPrimaryOTRProfile"),
      /*create_if_needed=*/true);
  // Profile badging should always return false in incognito.
  EXPECT_FALSE(
      enterprise_util::CanShowEnterpriseBadgingForAvatar(secondary_incognito));
  EXPECT_FALSE(
      enterprise_util::CanShowEnterpriseBadgingForMenu(secondary_incognito));
}

INSTANTIATE_TEST_SUITE_P(, EnterpriseProfileBadgingTest, testing::Bool());

class EnterpriseBrowserBadgingTest
    : public testing::Test,
      public testing::WithParamInterface<std::tuple<bool, bool>> {
 public:
  EnterpriseBrowserBadgingTest() {
    if (policies_feature_enabled()) {
      scoped_feature_list_.InitAndEnableFeature(
          features::kNTPFooterBadgingPolicies);
    } else {
      scoped_feature_list_.InitAndDisableFeature(
          features::kNTPFooterBadgingPolicies);
    }
  }

  void SetUp() override {
    ASSERT_TRUE(profile_manager_.SetUp());
    profile_ = profile_manager_.CreateTestingProfile("profile_name");
    scoped_browser_management_ =
        std::make_unique<policy::ScopedManagementServiceOverrideForTesting>(
            policy::ManagementServiceFactory::GetForProfile(profile_),
            managed_browser()
                ? policy::EnterpriseManagementAuthority::CLOUD_DOMAIN
                : policy::EnterpriseManagementAuthority::NONE);
  }

  void TearDown() override {
    scoped_browser_management_.reset();
    profile_ = nullptr;
    profile_manager_.DeleteAllTestingProfiles();
  }

  TestingProfile* profile() { return profile_; }
  bool policies_feature_enabled() { return std::get<0>(GetParam()); }
  bool managed_browser() { return std::get<1>(GetParam()); }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
  content::BrowserTaskEnvironment task_environment_;
  TestingProfileManager profile_manager_{TestingBrowserProcess::GetGlobal()};
  raw_ptr<TestingProfile> profile_ = nullptr;
  std::unique_ptr<policy::ScopedManagementServiceOverrideForTesting>
      scoped_browser_management_;
};

TEST_P(EnterpriseBrowserBadgingTest, CanShowEnterpriseBadgingForNTPFooter) {
  // When no custom policy is set, the visibility of the management notice in
  // the NTP footer depends on whether the browser is managed and if the feature
  // controlling the default behaviour is enabled.
  EXPECT_EQ(enterprise_util::CanShowEnterpriseBadgingForNTPFooter(profile()),
            managed_browser());

  g_browser_process->local_state()->SetString(
      prefs::kEnterpriseCustomLabelForBrowser, "some_label");
  EXPECT_EQ(enterprise_util::CanShowEnterpriseBadgingForNTPFooter(profile()),
            managed_browser());

  g_browser_process->local_state()->SetString(
      prefs::kEnterpriseCustomLabelForBrowser, "");
  g_browser_process->local_state()->SetString(
      prefs::kEnterpriseLogoUrlForBrowser, "some_url");
  EXPECT_EQ(enterprise_util::CanShowEnterpriseBadgingForNTPFooter(profile()),
            managed_browser());
}

TEST_P(EnterpriseBrowserBadgingTest, GetManagementNoticeStateForNTPFooter) {
  if (!managed_browser()) {
    EXPECT_EQ(enterprise_util::GetManagementNoticeStateForNTPFooter(profile()),
              enterprise_util::BrowserManagementNoticeState::kNotApplicable);
    return;
  }

  // Default state: no policy or user setting is specified yet.
  enterprise_util::BrowserManagementNoticeState expected_state =
      enterprise_util::BrowserManagementNoticeState::kEnabled;
  EXPECT_EQ(enterprise_util::GetManagementNoticeStateForNTPFooter(profile()),
            expected_state);

  // Notice is disabled by policy.
  g_browser_process->local_state()->SetBoolean(
      prefs::kNTPFooterManagementNoticeEnabled, false);
  EXPECT_EQ(enterprise_util::GetManagementNoticeStateForNTPFooter(profile()),
            enterprise_util::BrowserManagementNoticeState::kNotApplicable);
  g_browser_process->local_state()->SetBoolean(
      prefs::kNTPFooterManagementNoticeEnabled, true);

  // Footer is disabled by user pref.
  profile()->GetPrefs()->SetBoolean(prefs::kNtpFooterVisible, false);
  expected_state = enterprise_util::BrowserManagementNoticeState::kDisabled;
  EXPECT_EQ(enterprise_util::GetManagementNoticeStateForNTPFooter(profile()),
            expected_state);
  profile()->GetPrefs()->SetBoolean(prefs::kNtpFooterVisible, true);

  // Footer has a custom label.
  g_browser_process->local_state()->SetString(
      prefs::kEnterpriseCustomLabelForBrowser, "some_label");
  expected_state =
      policies_feature_enabled()
          ? enterprise_util::BrowserManagementNoticeState::kEnabledByPolicy
          : enterprise_util::BrowserManagementNoticeState::kEnabled;
  EXPECT_EQ(enterprise_util::GetManagementNoticeStateForNTPFooter(profile()),
            expected_state);

  // Footer with custom policy and footer hidden by user pref.
  profile()->GetPrefs()->SetBoolean(prefs::kNtpFooterVisible, false);
  expected_state =
      policies_feature_enabled()
          ? enterprise_util::BrowserManagementNoticeState::kEnabledByPolicy
          : enterprise_util::BrowserManagementNoticeState::kDisabled;
  EXPECT_EQ(enterprise_util::GetManagementNoticeStateForNTPFooter(profile()),
            expected_state);
  profile()->GetPrefs()->SetBoolean(prefs::kNtpFooterVisible, true);
  g_browser_process->local_state()->SetString(
      prefs::kEnterpriseCustomLabelForBrowser, "");

  // Footer with custom policy and footer enabled by user pref.
  g_browser_process->local_state()->SetString(
      prefs::kEnterpriseLogoUrlForBrowser, "some_url");
  expected_state =
      policies_feature_enabled()
          ? enterprise_util::BrowserManagementNoticeState::kEnabledByPolicy
          : enterprise_util::BrowserManagementNoticeState::kEnabled;
  EXPECT_EQ(enterprise_util::GetManagementNoticeStateForNTPFooter(profile()),
            expected_state);
}

INSTANTIATE_TEST_SUITE_P(,
                         EnterpriseBrowserBadgingTest,
                         testing::Combine(testing::Bool(), testing::Bool()));
#endif

#if !BUILDFLAG(IS_ANDROID)
TEST(ManagedBrowserUtilsLocalStateTest, IsMachinePolicyPref) {
  content::BrowserTaskEnvironment task_environment;
  EXPECT_FALSE(enterprise_util::IsMachinePolicyPref(
      prefs::kManagedAutoSelectCertificateForUrls));

  constexpr char kAutoSelectCertificateValue[] = R"({
    "pattern": "https://foo.com",
    "filter": {
      "ISSUER": {
        "O": "Chrome",
        "OU": "Chrome Org Unit",
        "CN": "Chrome Common Name"
      }
    }
  })";
  base::ListValue list;
  list.Append(kAutoSelectCertificateValue);

  TestingPrefServiceSimple* local_state =
      TestingBrowserProcess::GetGlobal()->GetTestingLocalState();
  local_state->SetRecommendedPref(prefs::kManagedAutoSelectCertificateForUrls,
                                  base::Value(list.Clone()));
  EXPECT_FALSE(enterprise_util::IsMachinePolicyPref(
      prefs::kManagedAutoSelectCertificateForUrls));

  local_state->SetManagedPref(prefs::kManagedAutoSelectCertificateForUrls,
                              base::Value(std::move(list)));
  EXPECT_TRUE(enterprise_util::IsMachinePolicyPref(
      prefs::kManagedAutoSelectCertificateForUrls));
}

class ManagedBrowserUtilsDeviceSignalsTest : public testing::Test {
 public:
  void SetUp() override {
    ASSERT_TRUE(profile_manager_.SetUp());
    profile_ = profile_manager_.CreateTestingProfile("profile_name");
    // `TestingProfile` doesn't create a `DeviceTrustConnectorService` by
    // default.
    enterprise_connectors::DeviceTrustConnectorServiceFactory::GetInstance()
        ->SetTestingFactory(
            profile_,
            base::BindLambdaForTesting([](content::BrowserContext* context)
                                           -> std::unique_ptr<KeyedService> {
              return std::make_unique<
                  enterprise_connectors::DeviceTrustConnectorService>(
                  Profile::FromBrowserContext(context)->GetPrefs());
            }));
  }

  void TearDown() override {
    profile_ = nullptr;
    profile_manager_.DeleteAllTestingProfiles();
  }

  TestingProfile* profile() { return profile_; }

 private:
  content::BrowserTaskEnvironment task_environment_;
  TestingProfileManager profile_manager_{TestingBrowserProcess::GetGlobal()};
  raw_ptr<TestingProfile> profile_ = nullptr;
};

TEST_F(ManagedBrowserUtilsDeviceSignalsTest,
       UserAcceptedAccountManagementSharesDeviceSignals) {
  auto* user_permission_service =
      enterprise_signals::UserPermissionServiceFactory::GetForProfile(
          profile());
  ASSERT_TRUE(user_permission_service);

  ASSERT_FALSE(user_permission_service->HasUserConsented());
  ASSERT_FALSE(enterprise_util::UserAcceptedAccountManagement(profile()));

  // User has not consented to anything.
  enterprise_util::SetUserAcceptedAccountManagement(profile(), false);
  ASSERT_FALSE(enterprise_util::UserAcceptedAccountManagement(profile()));
  ASSERT_FALSE(user_permission_service->HasUserConsented());

  // User has consented to sharing signals for the lifetime of the profile.
  enterprise_util::SetUserAcceptedAccountManagement(profile(), true);
  ASSERT_TRUE(enterprise_util::UserAcceptedAccountManagement(profile()));
  ASSERT_TRUE(user_permission_service->HasUserConsented());
}

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) || \
    BUILDFLAG(IS_CHROMEOS)
TEST_F(ManagedBrowserUtilsDeviceSignalsTest,
       RevokingAccountManagementClearsDeviceSignalsConsent) {
  auto* user_permission_service =
      enterprise_signals::UserPermissionServiceFactory::GetForProfile(
          profile());
  ASSERT_TRUE(user_permission_service);

  enterprise_util::SetUserAcceptedAccountManagement(profile(), true);
  profile()->GetPrefs()->SetBoolean(
      device_signals::prefs::kDeviceSignalsConsentReceived, true);

  ASSERT_TRUE(enterprise_util::UserAcceptedAccountManagement(profile()));
  ASSERT_TRUE(profile()->GetPrefs()->GetBoolean(
      device_signals::prefs::kDeviceSignalsPermanentConsentReceived));
  ASSERT_TRUE(profile()->GetPrefs()->GetBoolean(
      device_signals::prefs::kDeviceSignalsConsentReceived));
  ASSERT_TRUE(user_permission_service->HasUserConsented());

  enterprise_util::SetUserAcceptedAccountManagement(profile(), false);

  EXPECT_FALSE(enterprise_util::UserAcceptedAccountManagement(profile()));
  EXPECT_FALSE(profile()->GetPrefs()->GetBoolean(
      device_signals::prefs::kDeviceSignalsPermanentConsentReceived));
  EXPECT_FALSE(profile()->GetPrefs()->GetBoolean(
      device_signals::prefs::kDeviceSignalsConsentReceived));
  EXPECT_FALSE(profile()->GetPrefs()->HasPrefPath(
      device_signals::prefs::kDeviceSignalsPermanentConsentReceived));
  EXPECT_FALSE(profile()->GetPrefs()->HasPrefPath(
      device_signals::prefs::kDeviceSignalsConsentReceived));
  EXPECT_FALSE(user_permission_service->HasUserConsented());
}
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) ||
        // BUILDFLAG(IS_CHROMEOS)
#endif  // !BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_ANDROID)
class ManagedBrowserUtilsAndroidTest : public testing::Test {
 protected:
  TestingProfile* profile() { return &profile_; }

  content::BrowserTaskEnvironment task_environment_;
  TestingProfile profile_;
};

TEST_F(ManagedBrowserUtilsAndroidTest,
       UserAcceptedAccountManagementAndroid_DefaultsToFalse) {
  EXPECT_FALSE(enterprise_util::UserAcceptedAccountManagementAndroid(
      profile(), GaiaId("gaia_id")));
}

TEST_F(ManagedBrowserUtilsAndroidTest,
       SetUserAcceptedAccountManagementAndroid) {
  const GaiaId gaia_id("gaia_id");

  enterprise_util::SetUserAcceptedAccountManagementAndroid(profile(), gaia_id,
                                                           true);
  EXPECT_TRUE(enterprise_util::UserAcceptedAccountManagementAndroid(profile(),
                                                                    gaia_id));

  enterprise_util::SetUserAcceptedAccountManagementAndroid(profile(), gaia_id,
                                                           false);
  EXPECT_FALSE(enterprise_util::UserAcceptedAccountManagementAndroid(profile(),
                                                                     gaia_id));
}

TEST_F(ManagedBrowserUtilsAndroidTest,
       SetUserAcceptedAccountManagementAndroid_IsPerAccount) {
  const GaiaId accepted_gaia_id("accepted");
  const GaiaId other_gaia_id("other");

  enterprise_util::SetUserAcceptedAccountManagementAndroid(
      profile(), accepted_gaia_id, true);

  EXPECT_TRUE(enterprise_util::UserAcceptedAccountManagementAndroid(
      profile(), accepted_gaia_id));
  EXPECT_FALSE(enterprise_util::UserAcceptedAccountManagementAndroid(
      profile(), other_gaia_id));
}

TEST_F(ManagedBrowserUtilsAndroidTest,
       SetUserAcceptedAccountManagementAndroid_SharesDeviceSignalsConsentBit) {
  const GaiaId gaia_id("gaia_id");
  SigninPrefs signin_prefs(*profile()->GetPrefs());

  // Accepting management records the device signals consent.
  enterprise_util::SetUserAcceptedAccountManagementAndroid(profile(), gaia_id,
                                                           true);
  EXPECT_TRUE(signin_prefs.GetDeviceSignalsPermanentConsentReceived(gaia_id));

  // And the device signals consent is reflected as management acceptance.
  signin_prefs.SetDeviceSignalsPermanentConsentReceived(gaia_id, false);
  EXPECT_FALSE(enterprise_util::UserAcceptedAccountManagementAndroid(profile(),
                                                                     gaia_id));
}

// Tests for `ProfileCanBeManaged()` on Android. Unlike the fixture above, this
// one registers a `TestingProfileManager` (`ProfileCanBeManaged()` bails out
// early without one) and an `IdentityTestEnvironment` so a primary account can
// be set.
class ManagedBrowserUtilsProfileCanBeManagedAndroidTest
    : public base::test::WithFeatureOverride,
      public testing::Test {
 protected:
  ManagedBrowserUtilsProfileCanBeManagedAndroidTest()
      : base::test::WithFeatureOverride(
            chrome::android::kAndroidNewManagementNotice) {}

  void SetUp() override {
    ASSERT_TRUE(profile_manager_.SetUp());
    profile_ = profile_manager_.CreateTestingProfile(
        "profile_name", IdentityTestEnvironmentProfileAdaptor::
                            GetIdentityTestEnvironmentFactories());
    identity_test_env_adaptor_ =
        std::make_unique<IdentityTestEnvironmentProfileAdaptor>(profile_);
  }

  void TearDown() override {
    identity_test_env_adaptor_.reset();
    profile_ = nullptr;
    profile_manager_.DeleteAllTestingProfiles();
  }

  TestingProfile* profile() { return profile_; }

  signin::IdentityTestEnvironment* identity_test_env() {
    return identity_test_env_adaptor_->identity_test_env();
  }

  ProfileAttributesEntry* GetProfileAttributesEntry() {
    return profile_manager_.profile_attributes_storage()
        ->GetProfileAttributesWithPath(profile_->GetPath());
  }

  // Signs in with `ConsentLevel::kSignin` and mirrors the sign-in state onto
  // the `ProfileAttributesEntry`, which is what the legacy (profile-attribute
  // based) implementation of `ProfileCanBeManaged()` consults.
  AccountInfo SignIn() {
    AccountInfo account = identity_test_env()->MakePrimaryAccountAvailable(
        "user@example.com", signin::ConsentLevel::kSignin);
    GetProfileAttributesEntry()->SetAuthInfo(
        account.GetGaiaId(), base::UTF8ToUTF16(account.GetEmail()),
        /*is_consented_primary_account=*/false);
    return account;
  }

  content::BrowserTaskEnvironment task_environment_;
  TestingProfileManager profile_manager_{TestingBrowserProcess::GetGlobal()};
  raw_ptr<TestingProfile> profile_ = nullptr;
  std::unique_ptr<IdentityTestEnvironmentProfileAdaptor>
      identity_test_env_adaptor_;
};

TEST_P(ManagedBrowserUtilsProfileCanBeManagedAndroidTest, NullProfile) {
  EXPECT_FALSE(enterprise_util::ProfileCanBeManaged(nullptr));
}

TEST_P(ManagedBrowserUtilsProfileCanBeManagedAndroidTest, NotSignedIn) {
  EXPECT_FALSE(enterprise_util::ProfileCanBeManaged(profile()));
}

TEST_P(ManagedBrowserUtilsProfileCanBeManagedAndroidTest,
       SignedInWithoutAcceptingManagement) {
  SignIn();
  EXPECT_FALSE(enterprise_util::ProfileCanBeManaged(profile()));
}

TEST_P(ManagedBrowserUtilsProfileCanBeManagedAndroidTest,
       SignedInAndAcceptedManagementPerAccount) {
  AccountInfo account = SignIn();
  enterprise_util::SetUserAcceptedAccountManagementAndroid(
      profile(), account.GetGaiaId(), /*accepted=*/true);

  // The per-account bit is only consulted by the new implementation.
  EXPECT_EQ(enterprise_util::ProfileCanBeManaged(profile()),
            IsParamFeatureEnabled());
}

TEST_P(ManagedBrowserUtilsProfileCanBeManagedAndroidTest,
       SignedInAndAcceptedManagementOnProfileAttributes) {
  SignIn();
  GetProfileAttributesEntry()->SetUserAcceptedAccountManagement(true);

  // The profile attribute is only consulted by the legacy implementation.
  EXPECT_EQ(enterprise_util::ProfileCanBeManaged(profile()),
            !IsParamFeatureEnabled());
}

TEST_P(ManagedBrowserUtilsProfileCanBeManagedAndroidTest,
       AcceptedManagementForOtherAccount) {
  SignIn();
  enterprise_util::SetUserAcceptedAccountManagementAndroid(
      profile(), GaiaId("other_account"), /*accepted=*/true);
  EXPECT_FALSE(enterprise_util::ProfileCanBeManaged(profile()));
}

TEST_P(ManagedBrowserUtilsProfileCanBeManagedAndroidTest,
       PerAccountAcceptanceSurvivesSignOut) {
  if (!IsParamFeatureEnabled()) {
    GTEST_SKIP() << "Per-account acceptance is only used with the feature.";
  }

  AccountInfo account = SignIn();
  enterprise_util::SetUserAcceptedAccountManagementAndroid(
      profile(), account.GetGaiaId(), /*accepted=*/true);
  ASSERT_TRUE(enterprise_util::ProfileCanBeManaged(profile()));

  // Without a primary account the profile can never be managed.
  identity_test_env()->ClearPrimaryAccount();
  EXPECT_FALSE(enterprise_util::ProfileCanBeManaged(profile()));

  // Signing back in with the same account restores manageability since the
  // per-account bit is not cleared on sign-out.
  SignIn();
  EXPECT_TRUE(enterprise_util::ProfileCanBeManaged(profile()));
}

INSTANTIATE_FEATURE_OVERRIDE_TEST_SUITE(
    ManagedBrowserUtilsProfileCanBeManagedAndroidTest);
#endif  // BUILDFLAG(IS_ANDROID)

class AutoSelectCertificateTest : public testing::Test {
 protected:
  void SetUp() override {
    client_1_ =
        net::ImportCertFromFile(net::GetTestCertsDirectory(), "client_1.pem");
    ASSERT_TRUE(client_1_);
    client_2_ =
        net::ImportCertFromFile(net::GetTestCertsDirectory(), "client_2.pem");
    ASSERT_TRUE(client_2_);

    profile_manager_ = std::make_unique<TestingProfileManager>(
        TestingBrowserProcess::GetGlobal());
    ASSERT_TRUE(profile_manager_->SetUp());

    profile_ = profile_manager_->CreateTestingProfile("TestProfile");
  }

  void TearDown() override {
    HostContentSettingsMap* m =
        HostContentSettingsMapFactory::GetForProfile(profile());
    m->ClearSettingsForOneType(ContentSettingsType::AUTO_SELECT_CERTIFICATE);
  }

  net::ClientCertIdentityList GetDefaultClientCertList() const {
    return net::FakeClientCertIdentityListFromCertificateList(
        {client_1_, client_2_});
  }

  void SetPolicyValueInContentSettings(base::ListValue filters) {
    HostContentSettingsMap* m =
        HostContentSettingsMapFactory::GetForProfile(profile());

    base::DictValue root;
    root.Set("filters", std::move(filters));

    m->SetWebsiteSettingDefaultScope(
        GURL(kRequestingUrl), GURL(),
        ContentSettingsType::AUTO_SELECT_CERTIFICATE,
        base::Value(std::move(root)));
  }

  base::DictValue CreateFilterValue(const std::string& issuer,
                                    const std::string& subject) {
    EXPECT_FALSE(issuer.empty() && subject.empty());

    base::DictValue filter;
    if (!issuer.empty()) {
      filter.Set("ISSUER", base::DictValue().Set("CN", issuer));
    }

    if (!subject.empty()) {
      filter.Set("SUBJECT", base::DictValue().Set("CN", subject));
    }

    return filter;
  }

  TestingProfile* profile() { return profile_; }

  const scoped_refptr<net::X509Certificate>& client_1() { return client_1_; }
  const scoped_refptr<net::X509Certificate>& client_2() { return client_2_; }

 private:
  content::BrowserTaskEnvironment task_environment_;

  scoped_refptr<net::X509Certificate> client_1_;
  scoped_refptr<net::X509Certificate> client_2_;

  raw_ptr<TestingProfile, DanglingUntriaged> profile_;
  std::unique_ptr<TestingProfileManager> profile_manager_;
};

TEST_F(AutoSelectCertificateTest, NoPolicyAppliedReturnsNoMatch) {
  GURL requesting_url(kRequestingUrl);
  net::ClientCertIdentityList client_certs_list = GetDefaultClientCertList();

  enterprise_util::SelectCertificatesResult result =
      enterprise_util::AutoSelectCertificates(profile(), requesting_url,
                                              std::move(client_certs_list));

  EXPECT_TRUE(result.matching_client_certs.empty());
  EXPECT_THAT(result.nonmatching_client_certs,
              UnorderedElementsAre(CertEq(client_1()), CertEq(client_2())));
}

TEST_F(AutoSelectCertificateTest,
       SingleIssuerFilterPolicySelectsFirstCertIfMatching) {
  GURL requesting_url(kRequestingUrl);
  net::ClientCertIdentityList client_certs_list = GetDefaultClientCertList();

  // client_1.pem has "B CA" as its issuer, so set up filters to select it
  base::ListValue filters;
  filters.Append(CreateFilterValue("B CA", ""));

  SetPolicyValueInContentSettings(std::move(filters));

  enterprise_util::SelectCertificatesResult result =
      enterprise_util::AutoSelectCertificates(profile(), requesting_url,
                                              std::move(client_certs_list));

  EXPECT_THAT(result.matching_client_certs,
              UnorderedElementsAre(CertEq(client_1())));
  EXPECT_THAT(result.nonmatching_client_certs,
              UnorderedElementsAre(CertEq(client_2())));
}

TEST_F(AutoSelectCertificateTest,
       SingleIssuerFilterPolicySelectsOtherCertIfMatching) {
  GURL requesting_url(kRequestingUrl);
  net::ClientCertIdentityList client_certs_list = GetDefaultClientCertList();

  // client_2.pem has "E CA" as its issuer, so set up filters to select it
  base::ListValue filters;
  filters.Append(CreateFilterValue("E CA", ""));

  SetPolicyValueInContentSettings(std::move(filters));

  enterprise_util::SelectCertificatesResult result =
      enterprise_util::AutoSelectCertificates(profile(), requesting_url,
                                              std::move(client_certs_list));

  EXPECT_THAT(result.matching_client_certs,
              UnorderedElementsAre(CertEq(client_2())));
  EXPECT_THAT(result.nonmatching_client_certs,
              UnorderedElementsAre(CertEq(client_1())));
}

TEST_F(AutoSelectCertificateTest,
       SingleSubjectFilterPolicySelectsFirstCertIfMatching) {
  GURL requesting_url(kRequestingUrl);
  net::ClientCertIdentityList client_certs_list = GetDefaultClientCertList();

  // client_1.pem has "Client Cert A" as its subject, so set up filters to
  // select it
  base::ListValue filters;
  filters.Append(CreateFilterValue("", "Client Cert A"));

  SetPolicyValueInContentSettings(std::move(filters));

  enterprise_util::SelectCertificatesResult result =
      enterprise_util::AutoSelectCertificates(profile(), requesting_url,
                                              std::move(client_certs_list));

  EXPECT_THAT(result.matching_client_certs,
              UnorderedElementsAre(CertEq(client_1())));
  EXPECT_THAT(result.nonmatching_client_certs,
              UnorderedElementsAre(CertEq(client_2())));
}

TEST_F(AutoSelectCertificateTest,
       SingleSubjectFilterPolicySelectsOtherCertIfMatching) {
  GURL requesting_url(kRequestingUrl);
  net::ClientCertIdentityList client_certs_list = GetDefaultClientCertList();

  // client_2.pem has "Client Cert D" as its subject, so set up filters to
  // select it
  base::ListValue filters;
  filters.Append(CreateFilterValue("", "Client Cert D"));

  SetPolicyValueInContentSettings(std::move(filters));

  enterprise_util::SelectCertificatesResult result =
      enterprise_util::AutoSelectCertificates(profile(), requesting_url,
                                              std::move(client_certs_list));

  EXPECT_THAT(result.matching_client_certs,
              UnorderedElementsAre(CertEq(client_2())));
  EXPECT_THAT(result.nonmatching_client_certs,
              UnorderedElementsAre(CertEq(client_1())));
}

TEST_F(AutoSelectCertificateTest, IssuerNotMatchingDoesntSelectCerts) {
  GURL requesting_url(kRequestingUrl);
  net::ClientCertIdentityList client_certs_list = GetDefaultClientCertList();

  base::ListValue filters;
  filters.Append(CreateFilterValue("Bad Issuer", "Client Cert D"));

  SetPolicyValueInContentSettings(std::move(filters));

  enterprise_util::SelectCertificatesResult result =
      enterprise_util::AutoSelectCertificates(profile(), requesting_url,
                                              std::move(client_certs_list));

  EXPECT_TRUE(result.matching_client_certs.empty());
  EXPECT_THAT(result.nonmatching_client_certs,
              UnorderedElementsAre(CertEq(client_1()), CertEq(client_2())));
}

TEST_F(AutoSelectCertificateTest, SubjectNotMatchingDoesntSelectCerts) {
  GURL requesting_url(kRequestingUrl);
  net::ClientCertIdentityList client_certs_list = GetDefaultClientCertList();

  base::ListValue filters;
  filters.Append(CreateFilterValue("E CA", "Bad Subject"));

  SetPolicyValueInContentSettings(std::move(filters));

  enterprise_util::SelectCertificatesResult result =
      enterprise_util::AutoSelectCertificates(profile(), requesting_url,
                                              std::move(client_certs_list));

  EXPECT_TRUE(result.matching_client_certs.empty());
  EXPECT_THAT(result.nonmatching_client_certs,
              UnorderedElementsAre(CertEq(client_1()), CertEq(client_2())));
}

TEST_F(AutoSelectCertificateTest, MatchingCertOnDifferentUrlDoesntSelectCerts) {
  GURL requesting_url("http://other.domain.example.com");
  net::ClientCertIdentityList client_certs_list = GetDefaultClientCertList();

  base::ListValue filters;
  filters.Append(CreateFilterValue("E CA", ""));

  SetPolicyValueInContentSettings(std::move(filters));

  enterprise_util::SelectCertificatesResult result =
      enterprise_util::AutoSelectCertificates(profile(), requesting_url,
                                              std::move(client_certs_list));

  EXPECT_TRUE(result.matching_client_certs.empty());
  EXPECT_THAT(result.nonmatching_client_certs,
              UnorderedElementsAre(CertEq(client_1()), CertEq(client_2())));
}

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) || \
    BUILDFLAG(IS_CHROMEOS)
TEST(ManagedBrowserUtils,
     SetUserAcceptedAccountManagementClearsDeviceSignalsConsentPrefs) {
  content::BrowserTaskEnvironment task_environment;
  TestingProfileManager profile_manager(TestingBrowserProcess::GetGlobal());
  ASSERT_TRUE(profile_manager.SetUp());

  TestingProfile* profile =
      profile_manager.CreateTestingProfile("profile_name");
  ASSERT_TRUE(profile);

  enterprise_util::SetUserAcceptedAccountManagement(profile, true);
  ASSERT_TRUE(enterprise_util::UserAcceptedAccountManagement(profile));
  ASSERT_TRUE(profile->GetPrefs()->GetBoolean(
      device_signals::prefs::kDeviceSignalsPermanentConsentReceived));

  profile->GetPrefs()->SetBoolean(
      device_signals::prefs::kDeviceSignalsConsentReceived, true);
  ASSERT_TRUE(profile->GetPrefs()->GetBoolean(
      device_signals::prefs::kDeviceSignalsConsentReceived));

  enterprise_util::SetUserAcceptedAccountManagement(profile, false);

  EXPECT_FALSE(enterprise_util::UserAcceptedAccountManagement(profile));
  EXPECT_FALSE(profile->GetPrefs()->GetBoolean(
      device_signals::prefs::kDeviceSignalsPermanentConsentReceived));
  EXPECT_FALSE(profile->GetPrefs()->GetBoolean(
      device_signals::prefs::kDeviceSignalsConsentReceived));
  EXPECT_FALSE(profile->GetPrefs()->HasPrefPath(
      device_signals::prefs::kDeviceSignalsPermanentConsentReceived));
  EXPECT_FALSE(profile->GetPrefs()->HasPrefPath(
      device_signals::prefs::kDeviceSignalsConsentReceived));

  // Passing a null profile is a safe no-op.
  enterprise_util::SetUserAcceptedAccountManagement(/*profile=*/nullptr, false);
}

TEST(ManagedBrowserUtils,
     SetUserAcceptedAccountManagementUpdatesConsentPrefsWithoutProfileManager) {
  content::BrowserTaskEnvironment task_environment;
  ASSERT_FALSE(TestingBrowserProcess::GetGlobal()->profile_manager());

  TestingProfile profile;
  enterprise_util::SetUserAcceptedAccountManagement(&profile, true);
  EXPECT_TRUE(profile.GetPrefs()->GetBoolean(
      device_signals::prefs::kDeviceSignalsPermanentConsentReceived));

  profile.GetPrefs()->SetBoolean(
      device_signals::prefs::kDeviceSignalsConsentReceived, true);
  ASSERT_TRUE(profile.GetPrefs()->GetBoolean(
      device_signals::prefs::kDeviceSignalsConsentReceived));

  enterprise_util::SetUserAcceptedAccountManagement(&profile, false);

  EXPECT_FALSE(profile.GetPrefs()->GetBoolean(
      device_signals::prefs::kDeviceSignalsPermanentConsentReceived));
  EXPECT_FALSE(profile.GetPrefs()->GetBoolean(
      device_signals::prefs::kDeviceSignalsConsentReceived));
  EXPECT_FALSE(profile.GetPrefs()->HasPrefPath(
      device_signals::prefs::kDeviceSignalsPermanentConsentReceived));
  EXPECT_FALSE(profile.GetPrefs()->HasPrefPath(
      device_signals::prefs::kDeviceSignalsConsentReceived));
}
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) ||
        // BUILDFLAG(IS_CHROMEOS)
