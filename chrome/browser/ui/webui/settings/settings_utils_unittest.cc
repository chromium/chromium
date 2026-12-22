// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/settings/settings_utils.h"

#include <memory>
#include <optional>
#include <string>

#include "base/command_line.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/test/scoped_command_line.h"
#include "base/test/scoped_feature_list.h"
#include "build/branding_buildflags.h"
#include "build/build_config.h"
#include "chrome/browser/autofill/personal_data_manager_factory.h"
#include "chrome/browser/contextual_cueing/features.h"
#include "chrome/browser/enterprise/browser_management/management_identity.h"
#include "chrome/browser/enterprise/util/managed_browser_utils.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_provider.h"
#include "chrome/browser/glic/public/provider_features.h"
#include "chrome/browser/glic/test_support/scoped_glic_provider_override.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/browser/signin/identity_test_environment_profile_adaptor.h"
#include "chrome/browser/sync/sync_service_factory.h"
#include "chrome/browser/sync/sync_ui_util.h"
#include "chrome/browser/universal_optout/universal_optout_service_factory.h"
#include "chrome/browser/voice/features.h"
#include "chrome/common/chrome_features.h"
#include "chrome/grit/branded_strings.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/base/testing_profile_manager.h"
#include "components/autofill/core/browser/data_manager/payments/test_payments_data_manager.h"
#include "components/autofill/core/browser/data_manager/test_personal_data_manager.h"
#include "components/autofill/core/browser/test_utils/autofill_test_util.h"
#include "components/autofill/core/common/autofill_features.h"
#include "components/autofill/core/common/autofill_payments_features.h"
#include "components/autofill/core/common/autofill_prefs.h"
#include "components/metrics/metrics_state_manager.h"
#include "components/metrics/startup_visibility.h"
#include "components/metrics/test/test_enabled_state_provider.h"
#include "components/optimization_guide/core/optimization_guide_features.h"
#include "components/permissions/features.h"
#include "components/prefs/pref_service.h"
#include "components/search_engines/template_url.h"
#include "components/search_engines/template_url_data.h"
#include "components/search_engines/template_url_service.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/base/signin_buildflags.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/skills/features.h"
#include "components/strings/grit/components_strings.h"
#include "components/subresource_filter/core/browser/subresource_filter_features.h"
#include "components/subscription_eligibility/subscription_eligibility_prefs.h"
#include "components/sync/test/test_sync_service.h"
#include "components/universal_optout/features.h"
#include "components/universal_optout/prefs.h"
#include "components/variations/service/test_variations_service.h"
#include "components/wallet/core/common/wallet_features.h"
#include "content/public/common/content_features.h"
#include "content/public/common/content_switches.h"
#include "content/public/test/browser_task_environment.h"
#include "device/vr/buildflags/buildflags.h"
#include "media/base/media_switches.h"
#include "services/device/public/cpp/device_features.h"
#include "services/network/public/cpp/features.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/public_buildflags.h"
#include "ui/base/l10n/l10n_util.h"
#include "url/gurl.h"

#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
#include "chrome/browser/ui/webui/settings/on_device_ai_settings_handler.h"
#endif

#if !BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/profiles/profile_shortcut_manager.h"
#endif

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
#include "chrome/browser/profiles/profile_attributes_entry.h"
#include "chrome/browser/profiles/profile_attributes_storage.h"
#include "components/signin/public/identity_manager/account_info.h"
#endif

#if BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/ash/login/users/fake_chrome_user_manager.h"
#include "components/account_id/account_id.h"
#include "components/user_manager/user_manager.h"
#endif

#if BUILDFLAG(IS_WIN)
#include "chrome/browser/ui/ui_features.h"
#include "chrome/common/pref_names.h"
#include "chrome/install_static/test/scoped_install_details.h"
#include "device/fido/public/features.h"
#include "device/fido/win/fake_webauthn_api.h"
#include "device/fido/win/webauthn_api.h"
#endif

#if BUILDFLAG(ENABLE_OPENXR)
#include "device/vr/public/cpp/features.h"
#endif

namespace settings_utils {

#if BUILDFLAG(IS_CHROMEOS)
TEST(SettingsUtilsTest, IsGuest) {
  content::BrowserTaskEnvironment task_environment;
  TestingProfile profile;
  EXPECT_FALSE(IsGuest(&profile));

  auto* user_manager = static_cast<ash::FakeChromeUserManager*>(
      user_manager::UserManager::Get());
  user_manager->LoginUser(user_manager->AddGuestUser()->GetAccountId());
  EXPECT_TRUE(IsGuest(&profile));
}

TEST(SettingsUtilsTest, IsGuestForManagedGuestSession) {
  content::BrowserTaskEnvironment task_environment;
  TestingProfile profile;
  auto* user_manager = static_cast<ash::FakeChromeUserManager*>(
      user_manager::UserManager::Get());

  const AccountId account_id = AccountId::FromUserEmail("mgs@example.com");
  user_manager->AddPublicAccountUser(account_id);
  user_manager->LoginUser(account_id);
  EXPECT_TRUE(IsGuest(&profile));
}
#else
TEST(SettingsUtilsTest, IsGuest) {
  content::BrowserTaskEnvironment task_environment;
  TestingProfile profile;
  EXPECT_FALSE(IsGuest(&profile));

  profile.SetGuestSession(true);
  EXPECT_TRUE(IsGuest(&profile));
}
#endif

#if BUILDFLAG(IS_WIN)
// The native Windows WebAuthn UI replaces the subpage when that API is
// available and enabled.
TEST(SettingsUtilsTest, IsSecurityKeysSubpageEnabled) {
  base::test::ScopedFeatureList feature_list{device::kWebAuthUseNativeWinApi};
  device::FakeWinWebAuthnApi fake_api;
  device::WinWebAuthnApi::ScopedOverride api_override(&fake_api);

  fake_api.set_available(/*available=*/false);
  EXPECT_TRUE(IsSecurityKeysSubpageEnabled());

  fake_api.set_available(/*available=*/true);
  EXPECT_FALSE(IsSecurityKeysSubpageEnabled());
}

TEST(SettingsUtilsTest, IsSecurityKeysSubpageEnabledWithoutNativeWinApi) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(device::kWebAuthUseNativeWinApi);
  device::FakeWinWebAuthnApi fake_api;
  device::WinWebAuthnApi::ScopedOverride api_override(&fake_api);

  fake_api.set_available(/*available=*/false);
  EXPECT_TRUE(IsSecurityKeysSubpageEnabled());

  fake_api.set_available(/*available=*/true);
  EXPECT_TRUE(IsSecurityKeysSubpageEnabled());
}
#else
TEST(SettingsUtilsTest, IsSecurityKeysSubpageEnabled) {
  EXPECT_TRUE(IsSecurityKeysSubpageEnabled());
}
#endif

// A profile that already turned the opt-out on keeps seeing its controls.
// Without a VariationsService there is no UniversalOptOutService, so the
// profile isn't eligible and only the pref can show them.
TEST(SettingsUtilsTest, ShouldShowUniversalOptOutSettings) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {universal_optout::features::kUniversalOptOut,
       universal_optout::features::kUniversalOptOutSettings},
      {});
  content::BrowserTaskEnvironment task_environment;
  TestingProfile profile;
  ASSERT_FALSE(profile.GetPrefs()->GetBoolean(
      universal_optout::prefs::kUniversalOptOutEnabled));
  ASSERT_EQ(
      nullptr,
      universal_optout::UniversalOptOutServiceFactory::GetForProfile(&profile));
  EXPECT_FALSE(ShouldShowUniversalOptOutSettings(&profile));

  profile.GetPrefs()->SetBoolean(
      universal_optout::prefs::kUniversalOptOutEnabled, true);
  EXPECT_TRUE(ShouldShowUniversalOptOutSettings(&profile));
}

TEST(SettingsUtilsTest, ShouldShowUniversalOptOutSettingsForEligibleProfile) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {universal_optout::features::kUniversalOptOut,
       universal_optout::features::kUniversalOptOutSettings},
      {});
  content::BrowserTaskEnvironment task_environment;
  // The profile only gets a UniversalOptOutService when the browser process
  // has a VariationsService.
  TestingBrowserProcess* browser_process = TestingBrowserProcess::GetGlobal();
  metrics::TestEnabledStateProvider enabled_state_provider(/*consent=*/false,
                                                           /*enabled=*/false);
  std::unique_ptr<metrics::MetricsStateManager> metrics_state_manager =
      metrics::MetricsStateManager::Create(
          browser_process->local_state(), &enabled_state_provider,
          /*backup_registry_key=*/std::wstring(),
          /*user_data_dir=*/base::FilePath(),
          metrics::StartupVisibility::kUnknown);
  variations::TestVariationsService variations_service(
      browser_process->local_state(), metrics_state_manager.get());
  browser_process->SetVariationsService(&variations_service);

  TestingProfile profile;
  EXPECT_NE(
      nullptr,
      universal_optout::UniversalOptOutServiceFactory::GetForProfile(&profile));
  EXPECT_FALSE(ShouldShowUniversalOptOutSettings(&profile));

  profile.GetPrefs()->SetBoolean(
      universal_optout::prefs::kUniversalOptOutEligible, true);
  EXPECT_TRUE(ShouldShowUniversalOptOutSettings(&profile));

  // The browser process outlives `variations_service`.
  browser_process->SetVariationsService(nullptr);
}

TEST(SettingsUtilsTest, ShouldShowUniversalOptOutSettingsWithoutFeature) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {universal_optout::features::kUniversalOptOut},
      {universal_optout::features::kUniversalOptOutSettings});
  content::BrowserTaskEnvironment task_environment;
  TestingProfile profile;
  profile.GetPrefs()->SetBoolean(
      universal_optout::prefs::kUniversalOptOutEnabled, true);

  EXPECT_FALSE(ShouldShowUniversalOptOutSettings(&profile));
}

TEST(SettingsUtilsTest, ShouldShowUniversalOptOutSettingsWithoutOptOutFeature) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {universal_optout::features::kUniversalOptOutSettings},
      {universal_optout::features::kUniversalOptOut});
  content::BrowserTaskEnvironment task_environment;
  TestingProfile profile;
  profile.GetPrefs()->SetBoolean(
      universal_optout::prefs::kUniversalOptOutEnabled, true);

  EXPECT_FALSE(ShouldShowUniversalOptOutSettings(&profile));
}

// `device::features::IsHandTrackingEnabled()` is only true in builds with
// OpenXR.
#if BUILDFLAG(ENABLE_OPENXR)
TEST(SettingsUtilsTest, IsHandTrackingContentSettingEnabled) {
  base::test::ScopedFeatureList feature_list(device::features::kOpenXR);
  EXPECT_TRUE(IsHandTrackingContentSettingEnabled());
}

TEST(SettingsUtilsTest, IsHandTrackingContentSettingEnabledWithoutFeature) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(device::features::kOpenXR);
  EXPECT_FALSE(IsHandTrackingContentSettingEnabled());
}
#endif

TEST(SettingsUtilsTest, IsLocalNetworkAccessSettingEnabled) {
  base::test::ScopedFeatureList feature_list(
      network::features::kLocalNetworkAccessChecks);
  EXPECT_TRUE(IsLocalNetworkAccessSettingEnabled());
}

// In warn-only mode Local Network Access checks never prompt, so there is no
// site setting to show.
TEST(SettingsUtilsTest, IsLocalNetworkAccessSettingEnabledWithWarnOnlyChecks) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      network::features::kLocalNetworkAccessChecks,
      {{network::features::kLocalNetworkAccessChecksWarn.name, "true"}});
  EXPECT_FALSE(IsLocalNetworkAccessSettingEnabled());
}

TEST(SettingsUtilsTest, IsLocalNetworkAccessSettingEnabledWithoutChecks) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      network::features::kLocalNetworkAccessChecks);
  EXPECT_FALSE(IsLocalNetworkAccessSettingEnabled());
}

#if BUILDFLAG(ENABLE_SMART_CARD)
// A regular `TestingProfile` can have Isolated Web Apps on ChromeOS.
TEST(SettingsUtilsTest, IsSmartCardReadersContentSettingEnabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {blink::features::kSmartCard, features::kIsolatedWebApps}, {});
  content::BrowserTaskEnvironment task_environment;
  TestingProfile profile;
  EXPECT_TRUE(IsSmartCardReadersContentSettingEnabled(&profile));
}

// Only Isolated Web Apps can use smart card readers.
TEST(SettingsUtilsTest,
     IsSmartCardReadersContentSettingEnabledWithoutIsolatedWebApps) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({blink::features::kSmartCard},
                                {features::kIsolatedWebApps});
  content::BrowserTaskEnvironment task_environment;
  TestingProfile profile;
  EXPECT_FALSE(IsSmartCardReadersContentSettingEnabled(&profile));
}

TEST(SettingsUtilsTest, IsSmartCardReadersContentSettingEnabledWithoutFeature) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({features::kIsolatedWebApps},
                                {blink::features::kSmartCard});
  content::BrowserTaskEnvironment task_environment;
  TestingProfile profile;
  EXPECT_FALSE(IsSmartCardReadersContentSettingEnabled(&profile));
}
#endif

TEST(SettingsUtilsTest, IsAdsContentSettingEnabled) {
  base::test::ScopedFeatureList feature_list(
      subresource_filter::kSafeBrowsingSubresourceFilter);
  EXPECT_TRUE(IsAdsContentSettingEnabled());
}

TEST(SettingsUtilsTest, IsAdsContentSettingEnabledWithoutFeature) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      subresource_filter::kSafeBrowsingSubresourceFilter);
  EXPECT_FALSE(IsAdsContentSettingEnabled());
}

TEST(SettingsUtilsTest, IsBlockAutoplayContentSettingEnabled) {
  base::test::ScopedFeatureList feature_list(media::kAutoplayDisableSettings);
  EXPECT_TRUE(IsBlockAutoplayContentSettingEnabled());
}

TEST(SettingsUtilsTest, IsBlockAutoplayContentSettingEnabledWithoutFeature) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(media::kAutoplayDisableSettings);
  EXPECT_FALSE(IsBlockAutoplayContentSettingEnabled());
}

TEST(SettingsUtilsTest, IsPaymentHandlerContentSettingEnabled) {
  base::test::ScopedFeatureList feature_list(
      features::kServiceWorkerPaymentApps);
  EXPECT_TRUE(IsPaymentHandlerContentSettingEnabled());
}

TEST(SettingsUtilsTest, IsPaymentHandlerContentSettingEnabledWithoutFeature) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(features::kServiceWorkerPaymentApps);
  EXPECT_FALSE(IsPaymentHandlerContentSettingEnabled());
}

TEST(SettingsUtilsTest, IsFederatedIdentityApiContentSettingEnabled) {
  base::test::ScopedFeatureList feature_list(features::kFedCm);
  EXPECT_TRUE(IsFederatedIdentityApiContentSettingEnabled());
}

TEST(SettingsUtilsTest,
     IsFederatedIdentityApiContentSettingEnabledWithoutFeature) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(features::kFedCm);
  EXPECT_FALSE(IsFederatedIdentityApiContentSettingEnabled());
}

TEST(SettingsUtilsTest, AreExperimentalWebPlatformFeaturesEnabled) {
  base::test::ScopedCommandLine command_line;
  ASSERT_FALSE(AreExperimentalWebPlatformFeaturesEnabled());

  command_line.GetProcessCommandLine()->AppendSwitch(
      switches::kEnableExperimentalWebPlatformFeatures);
  EXPECT_TRUE(AreExperimentalWebPlatformFeaturesEnabled());
}

TEST(SettingsUtilsTest, IsBluetoothDevicesContentSettingEnabled) {
  base::test::ScopedFeatureList feature_list(
      features::kWebBluetoothNewPermissionsBackend);
  EXPECT_TRUE(IsBluetoothDevicesContentSettingEnabled());
}

TEST(SettingsUtilsTest, IsBluetoothDevicesContentSettingEnabledWithoutFeature) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      features::kWebBluetoothNewPermissionsBackend);
  EXPECT_FALSE(IsBluetoothDevicesContentSettingEnabled());
}

TEST(SettingsUtilsTest, IsCapturedSurfaceControlContentSettingEnabled) {
  base::test::ScopedFeatureList feature_list(
      blink::features::kCapturedSurfaceControl);
  EXPECT_TRUE(IsCapturedSurfaceControlContentSettingEnabled());
}

TEST(SettingsUtilsTest,
     IsCapturedSurfaceControlContentSettingEnabledWithoutFeature) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(blink::features::kCapturedSurfaceControl);
  EXPECT_FALSE(IsCapturedSurfaceControlContentSettingEnabled());
}

TEST(SettingsUtilsTest, IsKeyboardLockContentSettingEnabled) {
  base::test::ScopedFeatureList feature_list(
      permissions::features::kKeyboardLockPrompt);
  EXPECT_TRUE(IsKeyboardLockContentSettingEnabled());
}

TEST(SettingsUtilsTest, IsKeyboardLockContentSettingEnabledWithoutFeature) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      permissions::features::kKeyboardLockPrompt);
  EXPECT_FALSE(IsKeyboardLockContentSettingEnabled());
}

TEST(SettingsUtilsTest, IsWebAppInstallationContentSettingEnabled) {
  base::test::ScopedFeatureList feature_list(
      blink::features::kWebAppInstallation);
  EXPECT_TRUE(IsWebAppInstallationContentSettingEnabled());
}

TEST(SettingsUtilsTest,
     IsWebAppInstallationContentSettingEnabledWithoutFeature) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(blink::features::kWebAppInstallation);
  EXPECT_FALSE(IsWebAppInstallationContentSettingEnabled());
}

#if BUILDFLAG(IS_CHROMEOS)
TEST(SettingsUtilsTest, IsWebPrintingContentSettingEnabled) {
  base::test::ScopedFeatureList feature_list(features::kIsolatedWebApps);
  content::BrowserTaskEnvironment task_environment;
  TestingProfile profile;
  EXPECT_TRUE(IsWebPrintingContentSettingEnabled(&profile));
}

// Only Isolated Web Apps can use advanced printer features.
TEST(SettingsUtilsTest, IsWebPrintingContentSettingEnabledWithoutFeature) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(features::kIsolatedWebApps);
  content::BrowserTaskEnvironment task_environment;
  TestingProfile profile;
  EXPECT_FALSE(IsWebPrintingContentSettingEnabled(&profile));
}
#endif

TEST(SettingsUtilsTest, GetSensorsSiteSettingTitleId) {
  base::test::ScopedFeatureList feature_list(
      features::kGenericSensorExtraClasses);
  EXPECT_EQ(IDS_SITE_SETTINGS_TYPE_MOTION_AND_LIGHT_SENSORS,
            GetSensorsSiteSettingTitleId());
}

TEST(SettingsUtilsTest, GetSensorsSiteSettingTitleIdWithoutExtraClasses) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(features::kGenericSensorExtraClasses);
  EXPECT_EQ(IDS_SITE_SETTINGS_TYPE_MOTION_SENSORS,
            GetSensorsSiteSettingTitleId());
}

TEST(SettingsUtilsTest, FixupAndValidateStartupPage) {
  EXPECT_FALSE(FixupAndValidateStartupPage(std::string(), nullptr));
  EXPECT_FALSE(FixupAndValidateStartupPage("   ", nullptr));
  EXPECT_FALSE(FixupAndValidateStartupPage("^&*@)^)", nullptr));
  EXPECT_FALSE(FixupAndValidateStartupPage("chrome://quit", nullptr));

  EXPECT_TRUE(FixupAndValidateStartupPage("facebook.com", nullptr));
  EXPECT_TRUE(FixupAndValidateStartupPage("http://reddit.com", nullptr));
  EXPECT_TRUE(FixupAndValidateStartupPage("https://google.com", nullptr));
  EXPECT_TRUE(FixupAndValidateStartupPage("chrome://apps", nullptr));

  GURL fixed_url;
  EXPECT_TRUE(FixupAndValidateStartupPage("about:settings", &fixed_url));
  EXPECT_EQ("chrome://settings/", fixed_url.spec());
}

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
TEST(SettingsUtilsTest, IsSigninAvailable) {
  content::BrowserTaskEnvironment task_environment;
  TestingProfileManager profile_manager(TestingBrowserProcess::GetGlobal());
  ASSERT_TRUE(profile_manager.SetUp());
  TestingProfile* profile = profile_manager.CreateTestingProfile("p1");
  EXPECT_TRUE(IsSigninAvailable(profile));

  ProfileAttributesEntry* entry =
      profile_manager.profile_attributes_storage()
          ->GetProfileAttributesWithPath(profile->GetPath());
  ASSERT_NE(nullptr, entry);
  entry->SetProfileManagementEnrollmentToken("enrollment-token");
  EXPECT_FALSE(IsSigninAvailable(profile));
}
#else
TEST(SettingsUtilsTest, IsSigninAvailable) {
  content::BrowserTaskEnvironment task_environment;
  TestingProfile profile;
  EXPECT_FALSE(IsSigninAvailable(&profile));
}
#endif

TEST(SettingsUtilsTest, ShouldShowSearchAggregatorSuggest) {
  content::BrowserTaskEnvironment task_environment;
  TestingProfile profile;
  EXPECT_FALSE(ShouldShowSearchAggregatorSuggest(&profile));

  TemplateURLServiceFactory::GetInstance()->SetTestingFactoryAndUse(
      &profile,
      base::BindRepeating(&TemplateURLServiceFactory::BuildInstanceFor));
  TemplateURLService* service =
      TemplateURLServiceFactory::GetForProfile(&profile);
  ASSERT_NE(nullptr, service);
  EXPECT_FALSE(ShouldShowSearchAggregatorSuggest(&profile));

  TemplateURLData data;
  data.SetShortName(u"Org");
  data.SetKeyword(u"org");
  data.SetURL("https://org.example/search?q={searchTerms}");
  data.policy_origin = TemplateURLData::PolicyOrigin::kSearchAggregator;
  service->Add(std::make_unique<TemplateURL>(data));
  EXPECT_TRUE(ShouldShowSearchAggregatorSuggest(&profile));
}

TEST(SettingsUtilsTest, GetSyncStatusLabelsForPeopleSettings) {
  content::BrowserTaskEnvironment task_environment;
  TestingProfile::Builder builder;
  builder.AddTestingFactories(IdentityTestEnvironmentProfileAdaptor::
                                  GetIdentityTestEnvironmentFactories());
  builder.AddTestingFactory(
      SyncServiceFactory::GetInstance(),
      base::BindRepeating(
          [](content::BrowserContext*) -> std::unique_ptr<KeyedService> {
            return std::make_unique<syncer::TestSyncService>();
          }));
  std::unique_ptr<TestingProfile> profile = builder.Build();
  IdentityTestEnvironmentProfileAdaptor identity_adaptor(profile.get());
  auto* sync_service = static_cast<syncer::TestSyncService*>(
      SyncServiceFactory::GetForProfile(profile.get()));

  // Without Sync consent, kSignInNeedsUpdate is not treated as an error.
  identity_adaptor.identity_test_env()->MakePrimaryAccountAvailable(
      "user@example.com", signin::ConsentLevel::kSignin);
  sync_service->SetPersistentAuthError();
  EXPECT_NE(SyncStatusActionType::kReauthenticate,
            GetSyncStatusLabelsForPeopleSettings(profile.get()).action_type);

  // With Sync consent, kSignInNeedsUpdate reports the reauth error.
  identity_adaptor.identity_test_env()->MakePrimaryAccountAvailable(
      "user@example.com", signin::ConsentLevel::kSync);
  sync_service->SetSignedIn(signin::ConsentLevel::kSync);
  sync_service->SetPersistentAuthError();
  EXPECT_EQ(SyncStatusActionType::kReauthenticate,
            GetSyncStatusLabelsForPeopleSettings(profile.get()).action_type);
}

TEST(SettingsUtilsTest, GetManagedAccountDomain) {
  content::BrowserTaskEnvironment task_environment;
  TestingProfileManager profile_manager(TestingBrowserProcess::GetGlobal());
  ASSERT_TRUE(profile_manager.SetUp());
  TestingProfile* profile = profile_manager.CreateTestingProfile(
      "p1", IdentityTestEnvironmentProfileAdaptor::
                GetIdentityTestEnvironmentFactories());
  IdentityTestEnvironmentProfileAdaptor identity_adaptor(profile);

  // Signed out: no domain.
  EXPECT_EQ(std::nullopt, GetManagedAccountDomain(profile));

  // Signed in without accepting account management: no domain.
  identity_adaptor.identity_test_env()->MakePrimaryAccountAvailable(
      "user@example.com", signin::ConsentLevel::kSignin);
  EXPECT_EQ(std::nullopt, GetManagedAccountDomain(profile));

  // Accepting account management exposes the account's domain.
  enterprise_util::SetUserAcceptedAccountManagement(profile, true);
  EXPECT_EQ(std::optional<std::string>("example.com"),
            GetManagedAccountDomain(profile));

  enterprise_util::SetUserAcceptedAccountManagement(profile, false);
  EXPECT_EQ(std::nullopt, GetManagedAccountDomain(profile));

  // Off-the-record profiles have no IdentityManager.
  Profile* otr_profile =
      profile->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  EXPECT_EQ(std::nullopt, GetManagedAccountDomain(otr_profile));
}

TEST(SettingsUtilsTest, IsSyncPassphraseRequiredForSettings) {
  syncer::TestSyncService sync_service;
  syncer::TestSyncUserSettings* user_settings = sync_service.GetUserSettings();

  EXPECT_FALSE(IsSyncPassphraseRequiredForSettings(user_settings));

  // Passphrase required before initial sync setup completes stays false.
  user_settings->SetPassphraseRequired();
  user_settings->ClearInitialSyncFeatureSetupComplete();
  EXPECT_FALSE(IsSyncPassphraseRequiredForSettings(user_settings));

  // Once initial sync setup is complete, passphrase is required.
  user_settings->SetInitialSyncFeatureSetupComplete();
  EXPECT_TRUE(IsSyncPassphraseRequiredForSettings(user_settings));
}

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
TEST(SettingsUtilsTest, GetChromeSigninUserChoiceAccount) {
  content::BrowserTaskEnvironment task_environment;
  std::unique_ptr<TestingProfile> profile =
      IdentityTestEnvironmentProfileAdaptor::
          CreateProfileForIdentityTestEnvironment();
  IdentityTestEnvironmentProfileAdaptor identity_adaptor(profile.get());

  EXPECT_TRUE(GetChromeSigninUserChoiceAccount(profile.get()).IsEmpty());

  identity_adaptor.identity_test_env()->MakePrimaryAccountAvailable(
      "user@example.com", signin::ConsentLevel::kSignin);
  const AccountInfo account = GetChromeSigninUserChoiceAccount(profile.get());
  EXPECT_FALSE(account.IsEmpty());
  EXPECT_EQ("user@example.com", account.GetEmail());

  // Off-the-record profiles have no IdentityManager.
  Profile* otr_profile =
      profile->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  EXPECT_TRUE(GetChromeSigninUserChoiceAccount(otr_profile).IsEmpty());
}
#endif

#if !BUILDFLAG(IS_CHROMEOS)
namespace {

class FakeProfileShortcutManager : public ProfileShortcutManager {
 public:
  explicit FakeProfileShortcutManager(bool can_create)
      : can_create_(can_create) {}
  ~FakeProfileShortcutManager() override = default;

  void CreateOrUpdateProfileIcon(const base::FilePath& profile_path) override {}
  void CreateProfileShortcut(const base::FilePath& profile_path) override {}
  void RemoveProfileShortcuts(const base::FilePath& profile_path) override {}
  void HasProfileShortcuts(const base::FilePath& profile_path,
                           base::OnceCallback<void(bool)> callback) override {}
  void GetShortcutProperties(const base::FilePath& profile_path,
                             base::CommandLine* command_line,
                             std::wstring* name,
                             base::FilePath* icon_path) override {}
  bool CanCreateProfileShortcut(const base::FilePath& profile_path) override {
    return can_create_;
  }

  void set_can_create(bool can_create) { can_create_ = can_create; }

 private:
  bool can_create_;
};

}  // namespace

TEST(SettingsUtilsTest, IsProfileShortcutSettingVisible) {
  content::BrowserTaskEnvironment task_environment;
  TestingProfileManager profile_manager(TestingBrowserProcess::GetGlobal());
  ASSERT_TRUE(profile_manager.SetUp());
  TestingProfile* profile = profile_manager.CreateTestingProfile("p1");

  // Hidden without a ProfileShortcutManager.
  EXPECT_FALSE(IsProfileShortcutSettingVisible(profile));

  auto shortcut_manager =
      std::make_unique<FakeProfileShortcutManager>(/*can_create=*/true);
  FakeProfileShortcutManager* raw_shortcut_manager = shortcut_manager.get();
  profile_manager.profile_manager()->SetProfileShortcutManagerForTesting(
      std::move(shortcut_manager));

  // Hidden with only one profile.
  EXPECT_FALSE(IsProfileShortcutSettingVisible(profile));

  // Shown once a second profile exists and shortcuts can be created.
  profile_manager.CreateTestingProfile("p2");
  EXPECT_TRUE(IsProfileShortcutSettingVisible(profile));

  // Hidden when CanCreateProfileShortcut() returns false.
  raw_shortcut_manager->set_can_create(false);
  EXPECT_FALSE(IsProfileShortcutSettingVisible(profile));

  // Hidden again once the second profile is removed.
  raw_shortcut_manager->set_can_create(true);
  profile_manager.DeleteTestingProfile("p2");
  EXPECT_FALSE(IsProfileShortcutSettingVisible(profile));
}
#endif

TEST(SettingsUtilsTest, GetAiSettingsSection) {
  content::BrowserTaskEnvironment task_environment;

  {
    glic::ScopedGlicProviderOverride override(glic::GlicProvider::kGemini);
    TestingProfile profile;
    EXPECT_EQ("", GetAiSettingsSection(
                      &profile, /*should_show_glic_settings_page=*/false));
    EXPECT_EQ("gemini", GetAiSettingsSection(
                            &profile, /*should_show_glic_settings_page=*/true));
  }
  {
    glic::ScopedGlicProviderOverride override(
        glic::GlicProvider::kGeminiEnterprise);
    TestingProfile profile;
    EXPECT_EQ("geminiEnterprise",
              GetAiSettingsSection(&profile,
                                   /*should_show_glic_settings_page=*/true));
  }
}

TEST(SettingsUtilsTest, GetAiPageVisibilityForceAvailable) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {optimization_guide::features::kAiSettingsPageForceAvailable},
      {contextual_cueing::kContextualCueingV2, features::kIndigo,
       features::kGoogleSearchAiModeWorkspace, voice::kVoiceFeaturesSettings});
  content::BrowserTaskEnvironment task_environment;
  TestingProfile profile;

  const AiPageVisibility visibility =
      GetAiPageVisibility(&profile, /*should_show_glic_settings_page=*/false);
  EXPECT_EQ("", visibility.ai_settings_section);
  EXPECT_TRUE(visibility.show_compose_control);
  EXPECT_TRUE(visibility.show_password_change_control);
  EXPECT_TRUE(visibility.show_ai_suggestions_control);
  EXPECT_TRUE(visibility.show_inline_cue_menu_control);
  EXPECT_TRUE(visibility.show_skills_setting_page);
  EXPECT_TRUE(visibility.show_indigo_control);
  EXPECT_TRUE(visibility.show_google_search_ai_mode_workspace_control);
  EXPECT_TRUE(visibility.show_dictation_control);
  EXPECT_FALSE(visibility.show_dictation_on_device_setting);
  EXPECT_FALSE(visibility.show_dictation_page);
  EXPECT_TRUE(visibility.show_voice_features_page);
  EXPECT_TRUE(visibility.show_ttc_control);
  EXPECT_TRUE(visibility.show_ai_features_section);
  EXPECT_TRUE(visibility.show_ai_page);
}

TEST(SettingsUtilsTest, GetAiPageVisibilityForceAvailableWithVoiceFeatures) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {optimization_guide::features::kAiSettingsPageForceAvailable,
       voice::kVoiceFeaturesSettings},
      {});
  content::BrowserTaskEnvironment task_environment;
  TestingProfile profile;

  const AiPageVisibility visibility =
      GetAiPageVisibility(&profile, /*should_show_glic_settings_page=*/false);
  EXPECT_TRUE(visibility.show_dictation_control);
  EXPECT_FALSE(visibility.show_dictation_page);
  EXPECT_TRUE(visibility.show_voice_features_page);
}

TEST(SettingsUtilsTest, GetAiPageVisibilityFeatureFlags) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {contextual_cueing::kContextualCueingV2, features::kIndigo},
      {optimization_guide::features::kAiSettingsPageForceAvailable,
       features::kGoogleSearchAiModeWorkspace});
  content::BrowserTaskEnvironment task_environment;
  TestingProfile profile;

  const AiPageVisibility visibility =
      GetAiPageVisibility(&profile, /*should_show_glic_settings_page=*/false);
  EXPECT_TRUE(visibility.show_ai_suggestions_control);
  EXPECT_TRUE(visibility.show_indigo_control);
  EXPECT_FALSE(visibility.show_google_search_ai_mode_workspace_control);
  EXPECT_FALSE(visibility.show_inline_cue_menu_control);
  EXPECT_TRUE(visibility.show_ai_features_section);
  EXPECT_TRUE(visibility.show_ai_page);
}

TEST(SettingsUtilsTest, IsAgentsSettingsEnabledDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(features::kAgents);
  content::BrowserTaskEnvironment task_environment;
  TestingProfile profile;

  EXPECT_FALSE(IsAgentsSettingsEnabled(&profile));
}

TEST(SettingsUtilsTest, IsAgentsSettingsEnabledWhenFeatureOn) {
  base::test::ScopedFeatureList feature_list(features::kAgents);
  content::BrowserTaskEnvironment task_environment;
  TestingProfile profile;

  EXPECT_TRUE(IsAgentsSettingsEnabled(&profile));
}

TEST(SettingsUtilsTest, ShouldShowInlineCueMenuControl) {
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatures(
        {features::kGlicSelectionPrompt},
        {optimization_guide::features::kAiSettingsPageForceAvailable});
    content::BrowserTaskEnvironment task_environment;
    glic::ScopedGlicProviderOverride override(glic::GlicProvider::kGemini);
    TestingProfile profile;

    EXPECT_FALSE(ShouldShowInlineCueMenuControl(
        &profile, /*should_show_glic_settings_page=*/false));
    EXPECT_TRUE(ShouldShowInlineCueMenuControl(
        &profile, /*should_show_glic_settings_page=*/true));
  }
  {
    // Gemini Enterprise does not support the inline cue menu control.
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatures(
        {features::kGlicSelectionPrompt},
        {optimization_guide::features::kAiSettingsPageForceAvailable});
    content::BrowserTaskEnvironment task_environment;
    glic::ScopedGlicProviderOverride override(
        glic::GlicProvider::kGeminiEnterprise);
    TestingProfile profile;

    EXPECT_FALSE(ShouldShowInlineCueMenuControl(
        &profile, /*should_show_glic_settings_page=*/true));
  }
  {
    // Selection-prompt flags disabled hides the control even when Glic is on.
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatures(
        {},
        {optimization_guide::features::kAiSettingsPageForceAvailable,
         features::kGlicSelectionPrompt, features::kSmartSelectionInlineCue});
    content::BrowserTaskEnvironment task_environment;
    glic::ScopedGlicProviderOverride override(glic::GlicProvider::kGemini);
    TestingProfile profile;

    EXPECT_FALSE(ShouldShowInlineCueMenuControl(
        &profile, /*should_show_glic_settings_page=*/true));
  }
}

TEST(SettingsUtilsTest, GetAiPageVisibilityWithGlicShown) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {features::kGlicSelectionPrompt},
      {optimization_guide::features::kAiSettingsPageForceAvailable,
       contextual_cueing::kContextualCueingV2, features::kIndigo,
       features::kGoogleSearchAiModeWorkspace});
  content::BrowserTaskEnvironment task_environment;
  glic::ScopedGlicProviderOverride override(glic::GlicProvider::kGemini);
  TestingProfile profile;

  const AiPageVisibility visibility =
      GetAiPageVisibility(&profile, /*should_show_glic_settings_page=*/true);
  EXPECT_EQ("gemini", visibility.ai_settings_section);
  EXPECT_TRUE(visibility.show_inline_cue_menu_control);
  EXPECT_TRUE(visibility.show_ai_features_section);
  EXPECT_TRUE(visibility.show_ai_page);
}

TEST(SettingsUtilsTest, GetAiPageVisibilityAllDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {}, {
              optimization_guide::features::kAiSettingsPageForceAvailable,
              contextual_cueing::kContextualCueingV2,
              features::kIndigo,
              features::kGoogleSearchAiModeWorkspace,
              features::kSkillsEnabled,
              features::kAgents,
              features::kGlicSelectionPrompt,
              features::kSmartSelectionInlineCue,
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
              features::kOnDeviceModelAdvancedSettings,
#endif
          });
  content::BrowserTaskEnvironment task_environment;
  TestingProfile profile;

  const AiPageVisibility visibility =
      GetAiPageVisibility(&profile, /*should_show_glic_settings_page=*/false);
  EXPECT_EQ("", visibility.ai_settings_section);
  EXPECT_FALSE(visibility.show_inline_cue_menu_control);
  EXPECT_FALSE(visibility.show_skills_setting_page);
  EXPECT_FALSE(visibility.show_agents_settings);
  EXPECT_FALSE(visibility.enable_ai_mode_search_setting);
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
  EXPECT_FALSE(visibility.show_on_device_ai_advanced_settings);
  EXPECT_TRUE(visibility.show_ai_features_section);
  EXPECT_TRUE(visibility.show_ai_page);
#else
  EXPECT_FALSE(visibility.show_ai_features_section);
  EXPECT_FALSE(visibility.show_ai_page);
#endif
}

TEST(SettingsUtilsTest,
     ShouldShowGeminiPersonalContextAndInstructionsLinksDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {}, {features::kGlicPersonalContext, features::kGlicGeminiInstructions});
  content::BrowserTaskEnvironment task_environment;
  TestingProfile profile;

  EXPECT_FALSE(ShouldShowGeminiPersonalContextLink(&profile));
  EXPECT_FALSE(ShouldShowGeminiInstructionsLink(&profile));
}

TEST(SettingsUtilsTest, ShouldShowGeminiInstructionsLinkOnly) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({features::kGlicGeminiInstructions},
                                {features::kGlicPersonalContext});
  content::BrowserTaskEnvironment task_environment;
  TestingProfile profile;

  EXPECT_FALSE(ShouldShowGeminiPersonalContextLink(&profile));
  EXPECT_TRUE(ShouldShowGeminiInstructionsLink(&profile));
}

TEST(SettingsUtilsTest, ShouldShowGeminiPersonalContextLinkBySubscriptionTier) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({features::kGlicPersonalContext},
                                {features::kGlicGeminiInstructions});
  content::BrowserTaskEnvironment task_environment;
  TestingProfile profile;

  // Free tier (default 0) shows Instructions instead of Personal context.
  EXPECT_FALSE(ShouldShowGeminiPersonalContextLink(&profile));
  EXPECT_TRUE(ShouldShowGeminiInstructionsLink(&profile));

  // Paid tier (> 0) swaps to Personal context.
  profile.GetPrefs()->SetInteger(
      subscription_eligibility::prefs::kAiSubscriptionTier, 1);
  EXPECT_TRUE(ShouldShowGeminiPersonalContextLink(&profile));
  EXPECT_FALSE(ShouldShowGeminiInstructionsLink(&profile));
}

TEST(SettingsUtilsTest,
     ShouldShowGeminiPersonalContextTakesPrecedenceOverInstructionsOnPaidTier) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {features::kGlicPersonalContext, features::kGlicGeminiInstructions}, {});
  content::BrowserTaskEnvironment task_environment;
  TestingProfile profile;
  profile.GetPrefs()->SetInteger(
      subscription_eligibility::prefs::kAiSubscriptionTier, 1);

  EXPECT_TRUE(ShouldShowGeminiPersonalContextLink(&profile));
  EXPECT_FALSE(ShouldShowGeminiInstructionsLink(&profile));
}

TEST(SettingsUtilsTest, ShouldShowGlicShakeTrigger) {
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndDisableFeature(features::kGlicShakeTrigger);
    EXPECT_FALSE(ShouldShowGlicShakeTrigger());
  }
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeaturesAndParameters(
        {{features::kGlicShakeTrigger,
          {{features::kGlicShakeTriggerShouldTrigger.name, "false"}}}},
        {});
    EXPECT_FALSE(ShouldShowGlicShakeTrigger());
  }
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeaturesAndParameters(
        {{features::kGlicShakeTrigger,
          {{features::kGlicShakeTriggerShouldTrigger.name, "true"}}}},
        {});
    EXPECT_TRUE(ShouldShowGlicShakeTrigger());
  }
}

TEST(SettingsUtilsTest, GetGeicDeviceManagerDomain) {
  {
    ScopedDeviceManagerForTesting device_manager("example.com");
    EXPECT_EQ(u"example.com", GetGeicDeviceManagerDomain());
  }
  {
    ScopedDeviceManagerForTesting device_manager("");
    EXPECT_EQ(
        l10n_util::GetStringUTF16(IDS_SETTINGS_GEIC_DEFAULT_MANAGEMENT_DOMAIN),
        GetGeicDeviceManagerDomain());
  }
}

TEST(SettingsUtilsTest, IsAutofillGmailOtpFillingDisabled) {
  base::test::ScopedFeatureList feature_list(
      {}, {features::kGlicActorAutofillOneTimePassword,
           autofill::features::kAutofillShowGmailOtpSuggestions});
  EXPECT_FALSE(IsAutofillGmailOtpFillingEnabled());
}

TEST(SettingsUtilsTest, IsAutofillGmailOtpFillingEnabledWithActorFeature) {
  base::test::ScopedFeatureList feature_list(
      {features::kGlicActorAutofillOneTimePassword},
      {autofill::features::kAutofillShowGmailOtpSuggestions});
  EXPECT_TRUE(IsAutofillGmailOtpFillingEnabled());
}

TEST(SettingsUtilsTest, IsAutofillGmailOtpFillingEnabledWithAutofillFeature) {
  base::test::ScopedFeatureList feature_list(
      {autofill::features::kAutofillShowGmailOtpSuggestions},
      {features::kGlicActorAutofillOneTimePassword});
  EXPECT_TRUE(IsAutofillGmailOtpFillingEnabled());
}

TEST(SettingsUtilsTest, IsShoppingIntegrationDisabled) {
  base::test::ScopedFeatureList feature_list(
      {}, {autofill::features::kAutofillAmbientAutofill,
           autofill::features::kAutofillAiWalletShopping});
  EXPECT_FALSE(IsShoppingIntegrationEnabled());
}

TEST(SettingsUtilsTest, IsShoppingIntegrationEnabledWithAmbientAutofill) {
  base::test::ScopedFeatureList feature_list(
      {autofill::features::kAutofillAmbientAutofill},
      {autofill::features::kAutofillAiWalletShopping});
  EXPECT_TRUE(IsShoppingIntegrationEnabled());
}

TEST(SettingsUtilsTest, IsShoppingIntegrationEnabledWithWalletShopping) {
  base::test::ScopedFeatureList feature_list(
      {autofill::features::kAutofillAiWalletShopping},
      {autofill::features::kAutofillAmbientAutofill});
  EXPECT_TRUE(IsShoppingIntegrationEnabled());
}

TEST(SettingsUtilsTest, IsUserEligibleForWalletablePassDetection) {
  base::test::ScopedFeatureList feature_list(
      wallet::features::kWalletablePassDetection);
  content::BrowserTaskEnvironment task_environment;
  std::unique_ptr<TestingProfile> profile =
      IdentityTestEnvironmentProfileAdaptor::
          CreateProfileForIdentityTestEnvironment();
  IdentityTestEnvironmentProfileAdaptor identity_adaptor(profile.get());

  // Signed out: ineligible even with the feature enabled.
  EXPECT_FALSE(IsUserEligibleForWalletablePassDetection(profile.get()));

  // Signed in with no VariationsService (empty country passes the allowlist).
  identity_adaptor.identity_test_env()->MakePrimaryAccountAvailable(
      "user@gmail.com", signin::ConsentLevel::kSignin);
  EXPECT_TRUE(IsUserEligibleForWalletablePassDetection(profile.get()));
}

TEST(SettingsUtilsTest,
     IsUserEligibleForWalletablePassDetectionWithoutFeature) {
  base::test::ScopedFeatureList feature_list(
      {}, {wallet::features::kWalletablePassDetection});
  content::BrowserTaskEnvironment task_environment;
  std::unique_ptr<TestingProfile> profile =
      IdentityTestEnvironmentProfileAdaptor::
          CreateProfileForIdentityTestEnvironment();
  IdentityTestEnvironmentProfileAdaptor identity_adaptor(profile.get());
  identity_adaptor.identity_test_env()->MakePrimaryAccountAvailable(
      "user@gmail.com", signin::ConsentLevel::kSignin);

  EXPECT_FALSE(IsUserEligibleForWalletablePassDetection(profile.get()));
}

TEST(SettingsUtilsTest, ShouldShowPayOverTimeSettingsFromSeenPref) {
  base::test::ScopedFeatureList feature_list(
      autofill::features::kAutofillEnableBuyNowPayLater);
  content::BrowserTaskEnvironment task_environment;
  TestingProfile profile;
  EXPECT_FALSE(ShouldShowPayOverTimeSettings(&profile));

  profile.GetPrefs()->SetBoolean(autofill::prefs::kAutofillHasSeenBnpl, true);
  EXPECT_TRUE(ShouldShowPayOverTimeSettings(&profile));
}

TEST(SettingsUtilsTest, ShouldShowPayOverTimeSettingsWithoutFeature) {
  base::test::ScopedFeatureList feature_list(
      {}, {autofill::features::kAutofillEnableBuyNowPayLater});
  content::BrowserTaskEnvironment task_environment;
  TestingProfile profile;
  profile.GetPrefs()->SetBoolean(autofill::prefs::kAutofillHasSeenBnpl, true);

  EXPECT_FALSE(ShouldShowPayOverTimeSettings(&profile));
}

TEST(SettingsUtilsTest, ShouldShowPayOverTimeSettingsWithLinkedIssuer) {
  base::test::ScopedFeatureList feature_list(
      autofill::features::kAutofillEnableBuyNowPayLater);
  content::BrowserTaskEnvironment task_environment;
  TestingProfile::Builder builder;
  builder.AddTestingFactory(
      autofill::PersonalDataManagerFactory::GetInstance(),
      base::BindRepeating([](content::BrowserContext* context)
                              -> std::unique_ptr<KeyedService> {
        auto pdm = std::make_unique<autofill::TestPersonalDataManager>();
        pdm->SetPrefService(Profile::FromBrowserContext(context)->GetPrefs());
        return pdm;
      }));
  std::unique_ptr<TestingProfile> profile = builder.Build();
  auto* pdm = static_cast<autofill::TestPersonalDataManager*>(
      autofill::PersonalDataManagerFactory::GetForBrowserContext(
          profile.get()));
  ASSERT_NE(nullptr, pdm);
  EXPECT_FALSE(ShouldShowPayOverTimeSettings(profile.get()));

  pdm->test_payments_data_manager().AddBnplIssuer(
      autofill::test::GetTestLinkedBnplIssuer());
  EXPECT_TRUE(ShouldShowPayOverTimeSettings(profile.get()));
}

#if BUILDFLAG(IS_WIN)
TEST(SettingsUtilsTest,
     ShouldShowProcessIsolationSettingRequiresSystemInstall) {
  install_static::ScopedInstallDetails install_details(/*system_level=*/false);
  base::test::ScopedFeatureList feature_list(
      features::kProcessIsolationSettings);
  PrefService* local_state = TestingBrowserProcess::GetGlobal()->local_state();
  local_state->SetBoolean(prefs::kProcessIsolationEnabled, true);

  EXPECT_FALSE(ShouldShowProcessIsolationSetting());
}

TEST(SettingsUtilsTest, ShouldShowProcessIsolationSettingEnabledByFeature) {
  install_static::ScopedInstallDetails install_details(/*system_level=*/true);
  PrefService* local_state = TestingBrowserProcess::GetGlobal()->local_state();
  local_state->SetBoolean(prefs::kProcessIsolationEnabled, false);

  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndDisableFeature(features::kProcessIsolationSettings);
    EXPECT_FALSE(ShouldShowProcessIsolationSetting());
  }
  {
    base::test::ScopedFeatureList feature_list(
        features::kProcessIsolationSettings);
    EXPECT_TRUE(ShouldShowProcessIsolationSetting());
  }
}

TEST(SettingsUtilsTest, ShouldShowProcessIsolationSettingEnabledByPref) {
  install_static::ScopedInstallDetails install_details(/*system_level=*/true);
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(features::kProcessIsolationSettings);
  PrefService* local_state = TestingBrowserProcess::GetGlobal()->local_state();
  local_state->SetBoolean(prefs::kProcessIsolationEnabled, false);
  EXPECT_FALSE(ShouldShowProcessIsolationSetting());

  local_state->SetBoolean(prefs::kProcessIsolationEnabled, true);
  EXPECT_TRUE(ShouldShowProcessIsolationSetting());
}
#endif

}  // namespace settings_utils
