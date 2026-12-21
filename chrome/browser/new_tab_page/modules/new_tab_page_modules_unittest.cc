// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/new_tab_page/modules/new_tab_page_modules.h"

#include <algorithm>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/command_line.h"
#include "base/no_destructor.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/launchpad/features.h"
#include "chrome/browser/new_tab_page/modules/modules_constants.h"
#include "chrome/browser/new_tab_page/modules/modules_switches.h"
#include "chrome/browser/new_tab_page/modules/new_tab_page_modules.h"
#include "chrome/browser/new_tab_page/modules/test_support.h"
#include "chrome/browser/personal_context/personal_context_service_factory.h"
#include "chrome/browser/signin/chrome_signin_client_factory.h"
#include "chrome/browser/signin/chrome_signin_client_test_util.h"
#include "chrome/browser/signin/identity_test_environment_profile_adaptor.h"
#include "chrome/browser/sync/sync_service_factory.h"
#include "chrome/common/pref_names.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/testing_profile.h"
#include "components/prefs/pref_service.h"
#include "components/search/ntp_features.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/sync/test/test_sync_service.h"
#include "components/sync_preferences/testing_pref_service_syncable.h"
#include "content/public/test/browser_task_environment.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "services/network/public/cpp/weak_wrapper_shared_url_loader_factory.h"
#include "services/network/test/test_url_loader_factory.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace {

std::unique_ptr<KeyedService> CreateTestSyncService(
    content::BrowserContext* context) {
  auto sync_service = std::make_unique<syncer::TestSyncService>();
  sync_service->SetLocalSyncEnabled(true);
  return sync_service;
}

std::unique_ptr<TestingProfile> MakeTestingProfile(
    network::TestURLLoaderFactory& url_loader_factory) {
  TestingProfile::Builder profile_builder;
  profile_builder.SetSharedURLLoaderFactory(
      base::MakeRefCounted<network::WeakWrapperSharedURLLoaderFactory>(
          &url_loader_factory));
  profile_builder.AddTestingFactory(
      SyncServiceFactory::GetInstance(),
      base::BindRepeating(&CreateTestSyncService));
  profile_builder.AddTestingFactory(
      ChromeSigninClientFactory::GetInstance(),
      base::BindRepeating(&BuildChromeSigninClientWithURLLoader,
                          &url_loader_factory));
  profile_builder.AddTestingFactory(
      PersonalContextServiceFactory::GetInstance(),
      PersonalContextServiceFactory::GetDefaultFactory());
  return IdentityTestEnvironmentProfileAdaptor::
      CreateProfileForIdentityTestEnvironment(profile_builder);
}

const char kSampleUserEmail[] = "user@gmail.com";
const std::vector<ntp::ModuleIdDetail>& GetSampleModules() {
  static const base::NoDestructor<std::vector<ntp::ModuleIdDetail>> modules(
      std::vector<ntp::ModuleIdDetail>{
          {ntp_modules::kDriveModuleId, IDS_NTP_MODULES_DRIVE_NAME}});
  return *modules;
}

bool HasModuleId(const std::vector<ntp::ModuleIdDetail>& module_id_details,
                 std::string_view module_id) {
  return std::ranges::any_of(module_id_details,
                             [module_id](const ntp::ModuleIdDetail& detail) {
                               return detail.id_ == module_id;
                             });
}

constexpr bool IsDriveSupportedOnOs() {
#if BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_ANDROID)
  return false;
#else
  return true;
#endif
}

constexpr bool IsChromeShortcutsSupportedOnOs() {
#if BUILDFLAG(IS_ANDROID)
  return false;
#else
  return true;
#endif
}

constexpr bool IsTabGroupsSupportedOnOs() {
#if BUILDFLAG(IS_ANDROID)
  return false;
#else
  return true;
#endif
}

}  // namespace

class NewTabPageModulesTest : public testing::Test {
 public:
  NewTabPageModulesTest() {
    profile_ = MakeTestingProfile(test_url_loader_factory_);
    identity_test_environment_profile_adaptor_ =
        std::make_unique<IdentityTestEnvironmentProfileAdaptor>(profile_.get());
    identity_test_env().SetTestURLLoaderFactory(&test_url_loader_factory_);
  }

  TestingProfile& profile() { return *profile_; }
  signin::IdentityTestEnvironment& identity_test_env() {
    return *identity_test_environment_profile_adaptor_->identity_test_env();
  }

 private:
  // Must be on Chrome_UIThread.
  content::BrowserTaskEnvironment task_environment_;
  network::TestURLLoaderFactory test_url_loader_factory_;
  std::unique_ptr<TestingProfile> profile_;
  std::unique_ptr<IdentityTestEnvironmentProfileAdaptor>
      identity_test_environment_profile_adaptor_;
};

TEST_F(NewTabPageModulesTest, MakeModuleIdDetails_PopulatesStructCorrectly) {
  base::test::ScopedFeatureList features;
  profile().GetTestingPrefService()->SetManagedPref(
      prefs::kNtpSharepointModuleVisible, base::Value(true));
  features.InitWithFeatures(
      /*enabled_features=*/{ntp_features::kNtpMicrosoftAuthenticationModule,
                            ntp_features::kNtpSharepointModule,
                            ntp_features::kNtpMostRelevantTabResumptionModule},
      /*disabled_features=*/{ntp_features::kNtpWidgetPlatform});
  identity_test_env().SetCookieAccounts(
      {{kSampleUserEmail, signin::GetTestGaiaIdForEmail(kSampleUserEmail)}});

  const std::vector<ntp::ModuleIdDetail> module_id_details =
      ntp::MakeModuleIdDetails(/*is_managed_profile=*/false,
                               /*profile=*/&profile());
  EXPECT_EQ(3u, module_id_details.size());
  const auto& microsoft_files_details = module_id_details[0];
  EXPECT_EQ(ntp_modules::kMicrosoftFilesModuleId, microsoft_files_details.id_);
  EXPECT_EQ(IDS_NTP_MODULES_MICROSOFT_FILES_NAME,
            microsoft_files_details.name_message_id_);
  EXPECT_EQ(std::nullopt, microsoft_files_details.description_message_id_);
  const auto& microsoft_auth_details = module_id_details[1];
  EXPECT_EQ(ntp_modules::kMicrosoftAuthenticationModuleId,
            microsoft_auth_details.id_);
  EXPECT_EQ(IDS_NTP_MODULES_MICROSOFT_AUTHENTICATION_NAME,
            microsoft_auth_details.name_message_id_);
  EXPECT_EQ(IDS_NTP_MICROSOFT_AUTHENTICATION_SIDE_PANEL_DESCRIPTION,
            microsoft_auth_details.description_message_id_);
  const auto& tab_resumption_details = module_id_details[2];
  EXPECT_EQ(ntp_modules::kMostRelevantTabResumptionModuleId,
            tab_resumption_details.id_);
  EXPECT_EQ(IDS_NTP_MODULES_MOST_RELEVANT_TAB_RESUMPTION_TITLE,
            tab_resumption_details.name_message_id_);
  EXPECT_EQ(std::nullopt, tab_resumption_details.description_message_id_);
}

TEST_F(NewTabPageModulesTest,
       MakeModuleIdDetails_WidgetPlatformPopulatesStructCorrectly) {
  base::test::ScopedFeatureList features;
  features.InitWithFeatures(
      /*enabled_features=*/{ntp_features::kNtpWidgetPlatform,
                            launchpad::features::kLaunchpad},
      /*disabled_features=*/{ntp_features::kNtpMostRelevantTabResumptionModule,
                             ntp_features::kNtpTabGroupsModule});
  identity_test_env().SetCookieAccounts(
      {{kSampleUserEmail, signin::GetTestGaiaIdForEmail(kSampleUserEmail)}});

  const std::vector<ntp::ModuleIdDetail> module_id_details =
      ntp::MakeModuleIdDetails(/*is_managed_profile=*/false,
                               /*profile=*/&profile());
  const size_t expected_size = 5u + (IsDriveSupportedOnOs() ? 1u : 0u) +
                               (IsChromeShortcutsSupportedOnOs() ? 1u : 0u) +
                               (IsTabGroupsSupportedOnOs() ? 1u : 0u);
  ASSERT_EQ(expected_size, module_id_details.size());
  size_t index = 0;
  const auto& calendar_details = module_id_details[index++];
  EXPECT_EQ(ntp_modules::kGoogleCalendarModuleId, calendar_details.id_);
  EXPECT_EQ(IDS_NTP_MODULES_GOOGLE_CALENDAR_TITLE,
            calendar_details.name_message_id_);
  EXPECT_EQ(std::nullopt, calendar_details.description_message_id_);
  if (IsDriveSupportedOnOs()) {
    const auto& drive_details = module_id_details[index++];
    EXPECT_EQ(ntp_modules::kDriveModuleId, drive_details.id_);
    EXPECT_EQ(IDS_NTP_MODULES_DRIVE_NAME, drive_details.name_message_id_);
    EXPECT_EQ(std::nullopt, drive_details.description_message_id_);
  }
  const auto& tab_resumption_details = module_id_details[index++];
  EXPECT_EQ(ntp_modules::kMostRelevantTabResumptionModuleId,
            tab_resumption_details.id_);
  EXPECT_EQ(IDS_NTP_MODULES_MOST_RELEVANT_TAB_RESUMPTION_TITLE,
            tab_resumption_details.name_message_id_);
  EXPECT_EQ(std::nullopt, tab_resumption_details.description_message_id_);
  const auto& launchpad_details = module_id_details[index++];
  EXPECT_EQ(ntp_modules::kLaunchpadModuleId, launchpad_details.id_);
  EXPECT_EQ(IDS_NTP_MODULES_LAUNCHPAD_TITLE,
            launchpad_details.name_message_id_);
  EXPECT_EQ(std::nullopt, launchpad_details.description_message_id_);
  const auto& recently_closed_details = module_id_details[index++];
  EXPECT_EQ(ntp_modules::kRecentlyClosedModuleId, recently_closed_details.id_);
  EXPECT_EQ(IDS_NTP_WIDGET_RECENTLY_CLOSED_TITLE,
            recently_closed_details.name_message_id_);
  EXPECT_EQ(std::nullopt, recently_closed_details.description_message_id_);
  if (IsChromeShortcutsSupportedOnOs()) {
    const auto& chrome_shortcuts_details = module_id_details[index++];
    EXPECT_EQ(ntp_modules::kChromeShortcutsModuleId,
              chrome_shortcuts_details.id_);
    EXPECT_EQ(IDS_NTP_MODULES_CHROME_SHORTCUTS_TITLE,
              chrome_shortcuts_details.name_message_id_);
    EXPECT_EQ(std::nullopt, chrome_shortcuts_details.description_message_id_);
  }
  if (IsTabGroupsSupportedOnOs()) {
    const auto& tab_groups_details = module_id_details[index++];
    EXPECT_EQ(ntp_modules::kTabGroupsModuleId, tab_groups_details.id_);
    EXPECT_EQ(IDS_NTP_MODULES_TAB_GROUPS_TITLE,
              tab_groups_details.name_message_id_);
    EXPECT_EQ(std::nullopt, tab_groups_details.description_message_id_);
  }
  const auto& open_windows_details = module_id_details[index++];
  EXPECT_EQ(ntp_modules::kOpenWindowsModuleId, open_windows_details.id_);
  EXPECT_EQ(IDS_NTP_WIDGET_OPEN_WINDOWS_TITLE,
            open_windows_details.name_message_id_);
  EXPECT_EQ(std::nullopt, open_windows_details.description_message_id_);
}

TEST_F(NewTabPageModulesTest, MakeModuleIdDetails_CalendarParamDisabled) {
  base::test::ScopedFeatureList features;
  features.InitWithFeaturesAndParameters(
      /*enabled_features=*/
      {{ntp_features::kNtpWidgetPlatform,
        {{ntp_features::kNtpWidgetPlatformCalendarParam.name, "false"}}},
       {launchpad::features::kLaunchpad, {}}},
      /*disabled_features=*/ntp::ComputeDisabledFeaturesList(
          ntp::kAllModuleFeatures, {ntp_features::kNtpWidgetPlatform}));
  identity_test_env().SetCookieAccounts(
      {{kSampleUserEmail, signin::GetTestGaiaIdForEmail(kSampleUserEmail)}});

  const std::vector<ntp::ModuleIdDetail> module_id_details =
      ntp::MakeModuleIdDetails(/*is_managed_profile=*/false,
                               /*profile=*/&profile());
  EXPECT_FALSE(
      HasModuleId(module_id_details, ntp_modules::kGoogleCalendarModuleId));
  EXPECT_EQ(IsDriveSupportedOnOs(),
            HasModuleId(module_id_details, ntp_modules::kDriveModuleId));
  EXPECT_TRUE(HasModuleId(module_id_details,
                          ntp_modules::kMostRelevantTabResumptionModuleId));
  EXPECT_TRUE(HasModuleId(module_id_details, ntp_modules::kLaunchpadModuleId));
  EXPECT_TRUE(
      HasModuleId(module_id_details, ntp_modules::kRecentlyClosedModuleId));
}

TEST_F(NewTabPageModulesTest, MakeModuleIdDetails_DriveParamDisabled) {
  base::test::ScopedFeatureList features;
  features.InitWithFeaturesAndParameters(
      /*enabled_features=*/
      {{ntp_features::kNtpWidgetPlatform,
        {{ntp_features::kNtpWidgetPlatformDriveParam.name, "false"}}},
       {launchpad::features::kLaunchpad, {}}},
      /*disabled_features=*/ntp::ComputeDisabledFeaturesList(
          ntp::kAllModuleFeatures, {ntp_features::kNtpWidgetPlatform}));
  identity_test_env().SetCookieAccounts(
      {{kSampleUserEmail, signin::GetTestGaiaIdForEmail(kSampleUserEmail)}});

  const std::vector<ntp::ModuleIdDetail> module_id_details =
      ntp::MakeModuleIdDetails(/*is_managed_profile=*/true,
                               /*profile=*/&profile());
  EXPECT_TRUE(
      HasModuleId(module_id_details, ntp_modules::kGoogleCalendarModuleId));
  EXPECT_FALSE(HasModuleId(module_id_details, ntp_modules::kDriveModuleId));
  EXPECT_TRUE(HasModuleId(module_id_details,
                          ntp_modules::kMostRelevantTabResumptionModuleId));
  EXPECT_TRUE(
      HasModuleId(module_id_details, ntp_modules::kRecentlyClosedModuleId));
}

TEST_F(NewTabPageModulesTest, MakeModuleIdDetails_ConsumerDriveParamEnabled) {
  base::test::ScopedFeatureList features;
  features.InitWithFeaturesAndParameters(
      /*enabled_features=*/
      {{ntp_features::kNtpWidgetPlatform,
        {{ntp_features::kNtpWidgetPlatformDriveParam.name, "false"},
         {ntp_features::kNtpWidgetPlatformConsumerDriveParam.name, "true"}}}},
      /*disabled_features=*/ntp::ComputeDisabledFeaturesList(
          ntp::kAllModuleFeatures, {ntp_features::kNtpWidgetPlatform}));

  const std::vector<ntp::ModuleIdDetail> unmanaged_details =
      ntp::MakeModuleIdDetails(/*is_managed_profile=*/false,
                               /*profile=*/&profile());
  EXPECT_EQ(IsDriveSupportedOnOs(),
            HasModuleId(unmanaged_details, ntp_modules::kDriveModuleId));
  if (IsDriveSupportedOnOs()) {
    auto it = std::ranges::find(unmanaged_details, ntp_modules::kDriveModuleId,
                                &ntp::ModuleIdDetail::id_);
    ASSERT_NE(it, unmanaged_details.end());
    EXPECT_EQ(IDS_NTP_MODULES_DRIVE_NAME, it->name_message_id_);
    EXPECT_EQ(std::nullopt, it->description_message_id_);
  }

  const std::vector<ntp::ModuleIdDetail> managed_details =
      ntp::MakeModuleIdDetails(/*is_managed_profile=*/true,
                               /*profile=*/&profile());
  EXPECT_FALSE(HasModuleId(managed_details, ntp_modules::kDriveModuleId));
}

TEST_F(NewTabPageModulesTest, MakeModuleIdDetails_ConsumerDriveParamDisabled) {
  base::test::ScopedFeatureList features;
  features.InitWithFeaturesAndParameters(
      /*enabled_features=*/
      {{ntp_features::kNtpWidgetPlatform,
        {{ntp_features::kNtpWidgetPlatformConsumerDriveParam.name, "false"}}}},
      /*disabled_features=*/ntp::ComputeDisabledFeaturesList(
          ntp::kAllModuleFeatures, {ntp_features::kNtpWidgetPlatform}));

  const std::vector<ntp::ModuleIdDetail> unmanaged_details =
      ntp::MakeModuleIdDetails(/*is_managed_profile=*/false,
                               /*profile=*/&profile());
  EXPECT_FALSE(HasModuleId(unmanaged_details, ntp_modules::kDriveModuleId));

  const std::vector<ntp::ModuleIdDetail> managed_details =
      ntp::MakeModuleIdDetails(/*is_managed_profile=*/true,
                               /*profile=*/&profile());
  EXPECT_EQ(IsDriveSupportedOnOs(),
            HasModuleId(managed_details, ntp_modules::kDriveModuleId));
}

TEST_F(NewTabPageModulesTest, MakeModuleIdDetails_TabResumptionParamDisabled) {
  base::test::ScopedFeatureList features;
  features.InitWithFeaturesAndParameters(
      /*enabled_features=*/
      {{ntp_features::kNtpWidgetPlatform,
        {{ntp_features::kNtpWidgetPlatformTabResumptionParam.name, "false"}}},
       {launchpad::features::kLaunchpad, {}}},
      /*disabled_features=*/ntp::ComputeDisabledFeaturesList(
          ntp::kAllModuleFeatures, {ntp_features::kNtpWidgetPlatform}));
  identity_test_env().SetCookieAccounts(
      {{kSampleUserEmail, signin::GetTestGaiaIdForEmail(kSampleUserEmail)}});

  const std::vector<ntp::ModuleIdDetail> module_id_details =
      ntp::MakeModuleIdDetails(/*is_managed_profile=*/false,
                               /*profile=*/&profile());
  EXPECT_TRUE(
      HasModuleId(module_id_details, ntp_modules::kGoogleCalendarModuleId));
  EXPECT_EQ(IsDriveSupportedOnOs(),
            HasModuleId(module_id_details, ntp_modules::kDriveModuleId));
  EXPECT_FALSE(HasModuleId(module_id_details,
                           ntp_modules::kMostRelevantTabResumptionModuleId));
  EXPECT_TRUE(HasModuleId(module_id_details, ntp_modules::kLaunchpadModuleId));
  EXPECT_TRUE(
      HasModuleId(module_id_details, ntp_modules::kRecentlyClosedModuleId));
}

TEST_F(NewTabPageModulesTest, MakeModuleIdDetails_OnlyPopulatesEnabledModules) {
  identity_test_env().SetCookieAccounts(
      {{kSampleUserEmail, signin::GetTestGaiaIdForEmail(kSampleUserEmail)}});
  const std::vector<base::test::FeatureRef>& some_module_features = {
      ntp_features::kNtpTabGroupsModule,
      ntp_features::kNtpMostRelevantTabResumptionModule};
  for (auto& feature : some_module_features) {
    base::test::ScopedFeatureList features;
    features.InitWithFeatures(
        /*enabled_features=*/{feature},
        /*disabled_features=*/ntp::ComputeDisabledFeaturesList(
            some_module_features, {feature}));

    const std::vector<ntp::ModuleIdDetail> module_id_details =
        ntp::MakeModuleIdDetails(/*is_managed_profile=*/false,
                                 /*profile=*/&profile());
    ASSERT_EQ(1u, module_id_details.size());
  }
}

TEST_F(NewTabPageModulesTest, MakeModuleIdDetails_LaunchpadParamDisabled) {
  base::test::ScopedFeatureList features;
  features.InitWithFeaturesAndParameters(
      /*enabled_features=*/
      {{ntp_features::kNtpWidgetPlatform,
        {{ntp_features::kNtpWidgetPlatformLaunchpadParam.name, "false"}}},
       {launchpad::features::kLaunchpad, {}}},
      /*disabled_features=*/ntp::ComputeDisabledFeaturesList(
          ntp::kAllModuleFeatures, {ntp_features::kNtpWidgetPlatform}));
  identity_test_env().SetCookieAccounts(
      {{kSampleUserEmail, signin::GetTestGaiaIdForEmail(kSampleUserEmail)}});

  const std::vector<ntp::ModuleIdDetail> module_id_details =
      ntp::MakeModuleIdDetails(/*is_managed_profile=*/false,
                               /*profile=*/&profile());
  EXPECT_TRUE(
      HasModuleId(module_id_details, ntp_modules::kGoogleCalendarModuleId));
  EXPECT_EQ(IsDriveSupportedOnOs(),
            HasModuleId(module_id_details, ntp_modules::kDriveModuleId));
  EXPECT_TRUE(HasModuleId(module_id_details,
                          ntp_modules::kMostRelevantTabResumptionModuleId));
  EXPECT_FALSE(HasModuleId(module_id_details, ntp_modules::kLaunchpadModuleId));
  EXPECT_TRUE(
      HasModuleId(module_id_details, ntp_modules::kRecentlyClosedModuleId));
  EXPECT_EQ(
      IsChromeShortcutsSupportedOnOs(),
      HasModuleId(module_id_details, ntp_modules::kChromeShortcutsModuleId));
}

TEST_F(NewTabPageModulesTest, MakeModuleIdDetails_ChromeShortcutsSignedOut) {
  base::test::ScopedFeatureList features;
  const std::vector<base::test::FeatureRef>& enabled_features = {
      ntp_features::kNtpWidgetPlatform};
  features.InitWithFeatures(
      /*enabled_features=*/enabled_features,
      /*disabled_features=*/ntp::ComputeDisabledFeaturesList(
          ntp::kAllModuleFeatures, enabled_features));

  const std::vector<ntp::ModuleIdDetail> module_id_details =
      ntp::MakeModuleIdDetails(/*is_managed_profile=*/false,
                               /*profile=*/&profile());
  EXPECT_EQ(
      IsChromeShortcutsSupportedOnOs(),
      HasModuleId(module_id_details, ntp_modules::kChromeShortcutsModuleId));
}

TEST_F(NewTabPageModulesTest,
       MakeModuleIdDetails_ChromeShortcutsParamDisabled) {
  base::test::ScopedFeatureList features;
  features.InitWithFeaturesAndParameters(
      /*enabled_features=*/
      {{ntp_features::kNtpWidgetPlatform,
        {{ntp_features::kNtpWidgetPlatformChromeShortcutsParam.name, "false"}}},
       {launchpad::features::kLaunchpad, {}}},
      /*disabled_features=*/ntp::ComputeDisabledFeaturesList(
          ntp::kAllModuleFeatures, {ntp_features::kNtpWidgetPlatform}));
  identity_test_env().SetCookieAccounts(
      {{kSampleUserEmail, signin::GetTestGaiaIdForEmail(kSampleUserEmail)}});

  const std::vector<ntp::ModuleIdDetail> module_id_details =
      ntp::MakeModuleIdDetails(/*is_managed_profile=*/false,
                               /*profile=*/&profile());
  EXPECT_FALSE(
      HasModuleId(module_id_details, ntp_modules::kChromeShortcutsModuleId));
  EXPECT_TRUE(HasModuleId(module_id_details, ntp_modules::kLaunchpadModuleId));
}

TEST_F(NewTabPageModulesTest, MakeModuleIdDetails_LaunchpadSignedOut) {
  base::test::ScopedFeatureList features;
  const std::vector<base::test::FeatureRef>& enabled_features = {
      ntp_features::kNtpWidgetPlatform, launchpad::features::kLaunchpad};
  features.InitWithFeatures(
      /*enabled_features=*/enabled_features,
      /*disabled_features=*/ntp::ComputeDisabledFeaturesList(
          ntp::kAllModuleFeatures, enabled_features));

  const std::vector<ntp::ModuleIdDetail> module_id_details =
      ntp::MakeModuleIdDetails(/*is_managed_profile=*/false,
                               /*profile=*/&profile());
  EXPECT_FALSE(HasModuleId(module_id_details, ntp_modules::kLaunchpadModuleId));
}

TEST_F(NewTabPageModulesTest, MakeModuleIdDetails_LaunchpadServiceUnavailable) {
  base::test::ScopedFeatureList features;
  const std::vector<base::test::FeatureRef>& enabled_features = {
      ntp_features::kNtpWidgetPlatform};
  std::vector<base::test::FeatureRef> disabled_features =
      ntp::ComputeDisabledFeaturesList(ntp::kAllModuleFeatures,
                                       enabled_features);
  disabled_features.push_back(launchpad::features::kLaunchpad);
  features.InitWithFeatures(
      /*enabled_features=*/enabled_features,
      /*disabled_features=*/disabled_features);
  identity_test_env().SetCookieAccounts(
      {{kSampleUserEmail, signin::GetTestGaiaIdForEmail(kSampleUserEmail)}});

  const std::vector<ntp::ModuleIdDetail> module_id_details =
      ntp::MakeModuleIdDetails(/*is_managed_profile=*/false,
                               /*profile=*/&profile());
  EXPECT_FALSE(HasModuleId(module_id_details, ntp_modules::kLaunchpadModuleId));
}

TEST_F(NewTabPageModulesTest, MakeModuleIdDetails_LaunchpadManagedAccount) {
  base::test::ScopedFeatureList features;
  const std::vector<base::test::FeatureRef>& enabled_features = {
      ntp_features::kNtpWidgetPlatform, launchpad::features::kLaunchpad};
  features.InitWithFeatures(
      /*enabled_features=*/enabled_features,
      /*disabled_features=*/ntp::ComputeDisabledFeaturesList(
          ntp::kAllModuleFeatures, enabled_features));
  identity_test_env().SetCookieAccounts(
      {{kSampleUserEmail, signin::GetTestGaiaIdForEmail(kSampleUserEmail)}});

  const std::vector<ntp::ModuleIdDetail> module_id_details =
      ntp::MakeModuleIdDetails(/*is_managed_profile=*/true,
                               /*profile=*/&profile());
  EXPECT_TRUE(
      HasModuleId(module_id_details, ntp_modules::kGoogleCalendarModuleId));
  EXPECT_EQ(IsDriveSupportedOnOs(),
            HasModuleId(module_id_details, ntp_modules::kDriveModuleId));
  EXPECT_TRUE(HasModuleId(module_id_details,
                          ntp_modules::kMostRelevantTabResumptionModuleId));
  EXPECT_FALSE(HasModuleId(module_id_details, ntp_modules::kLaunchpadModuleId));
  EXPECT_TRUE(
      HasModuleId(module_id_details, ntp_modules::kRecentlyClosedModuleId));
}

TEST_F(NewTabPageModulesTest, MakeModuleIdDetails_WithDriveModule) {
  base::test::ScopedFeatureList features;
  const std::vector<base::test::FeatureRef>& enabled_features = {
      ntp_features::kNtpDriveModule};
  features.InitWithFeatures(
      /*enabled_features=*/enabled_features,
      /*disabled_features=*/ntp::ComputeDisabledFeaturesList(
          ntp::kAllModuleFeatures, enabled_features));
  identity_test_env().SetCookieAccounts(
      {{kSampleUserEmail, signin::GetTestGaiaIdForEmail(kSampleUserEmail)}});

  const std::vector<ntp::ModuleIdDetail> module_id_details =
      ntp::MakeModuleIdDetails(/*is_managed_profile=*/true,
                               /*profile=*/&profile());
  ASSERT_EQ(1u, module_id_details.size());
}

TEST_F(NewTabPageModulesTest, MakeModuleIdDetails_Managed) {
  base::test::ScopedFeatureList features;
  const std::vector<base::test::FeatureRef>& enabled_features = {
      ntp_features::kNtpCalendarModule};
  features.InitWithFeatures(
      /*enabled_features=*/enabled_features,
      /*disabled_features=*/ntp::ComputeDisabledFeaturesList(
          ntp::kAllModuleFeatures, enabled_features));
  identity_test_env().SetCookieAccounts(
      {{kSampleUserEmail, signin::GetTestGaiaIdForEmail(kSampleUserEmail)}});

  const std::vector<ntp::ModuleIdDetail> module_id_details =
      ntp::MakeModuleIdDetails(/*is_managed_profile=*/true,
                               /*profile=*/&profile());
  ASSERT_EQ(1u, module_id_details.size());
}

TEST_F(NewTabPageModulesTest, MakeModuleIdDetails_NotManaged) {
  base::test::ScopedFeatureList features;
  const std::vector<base::test::FeatureRef>& enabled_features = {
      ntp_features::kNtpCalendarModule};
  features.InitWithFeatures(
      /*enabled_features=*/enabled_features,
      /*disabled_features=*/ntp::ComputeDisabledFeaturesList(
          ntp::kAllModuleFeatures, enabled_features));

  const std::vector<ntp::ModuleIdDetail> module_id_details =
      ntp::MakeModuleIdDetails(/*is_managed_profile=*/false,
                               /*profile=*/&profile());
  ASSERT_EQ(0u, module_id_details.size());
}

#if !defined(OFFICIAL_BUILD)
TEST_F(NewTabPageModulesTest, MakeModuleIdDetails_DummyModules) {
  base::test::ScopedFeatureList features;
  features.InitWithFeatures(
      /*enabled_features=*/{ntp_features::kNtpDummyModules},
      /*disabled_features=*/ntp::kAllModuleFeatures);

  const std::vector<ntp::ModuleIdDetail> module_id_details =
      ntp::MakeModuleIdDetails(/*is_managed_profile=*/false,
                               /*profile=*/&profile());
  ASSERT_EQ(1u, module_id_details.size());
}
#endif

TEST_F(NewTabPageModulesTest, HasModulesEnabled) {
  identity_test_env().SetCookieAccounts(
      {{kSampleUserEmail, signin::GetTestGaiaIdForEmail(kSampleUserEmail)}});
  ASSERT_TRUE(ntp::HasModulesEnabled(GetSampleModules(),
                                     identity_test_env().identity_manager()));
}

TEST_F(NewTabPageModulesTest, MakeModuleIdDetails_MicrosoftCards) {
  profile().GetTestingPrefService()->SetManagedPref(
      prefs::kNtpSharepointModuleVisible, base::Value(true));
  profile().GetTestingPrefService()->SetManagedPref(
      prefs::kNtpOutlookModuleVisible, base::Value(true));
  base::test::ScopedFeatureList features;
  const std::vector<base::test::FeatureRef>& enabled_features = {
      ntp_features::kNtpMicrosoftAuthenticationModule,
      ntp_features::kNtpSharepointModule,
      ntp_features::kNtpOutlookCalendarModule,
  };
  features.InitWithFeatures(
      /*enabled_features=*/enabled_features,
      /*disabled_features=*/ntp::ComputeDisabledFeaturesList(
          ntp::kAllModuleFeatures, enabled_features));

  const std::vector<ntp::ModuleIdDetail> module_id_details =
      ntp::MakeModuleIdDetails(/*is_managed_profile=*/true,
                               /*profile=*/&profile());
  ASSERT_EQ(3u, module_id_details.size());
}

TEST_F(NewTabPageModulesTest,
       MakeModuleIdDetails_MicrosoftCardsSharepointOnly) {
  profile().GetTestingPrefService()->SetManagedPref(
      prefs::kNtpSharepointModuleVisible, base::Value(true));
  base::test::ScopedFeatureList features;
  const std::vector<base::test::FeatureRef>& enabled_features = {
      ntp_features::kNtpMicrosoftAuthenticationModule,
      ntp_features::kNtpSharepointModule,
      ntp_features::kNtpOutlookCalendarModule,
  };
  features.InitWithFeatures(
      /*enabled_features=*/enabled_features,
      /*disabled_features=*/ntp::ComputeDisabledFeaturesList(
          ntp::kAllModuleFeatures, enabled_features));

  const std::vector<ntp::ModuleIdDetail> module_id_details =
      ntp::MakeModuleIdDetails(/*is_managed_profile=*/true,
                               /*profile=*/&profile());
  ASSERT_EQ(2u, module_id_details.size());
}

TEST_F(NewTabPageModulesTest, MakeModuleIdDetails_MicrosoftCardsOutlookOnly) {
  profile().GetTestingPrefService()->SetManagedPref(
      prefs::kNtpOutlookModuleVisible, base::Value(true));
  base::test::ScopedFeatureList features;
  const std::vector<base::test::FeatureRef>& enabled_features = {
      ntp_features::kNtpMicrosoftAuthenticationModule,
      ntp_features::kNtpSharepointModule,
      ntp_features::kNtpOutlookCalendarModule,
  };
  features.InitWithFeatures(
      /*enabled_features=*/enabled_features,
      /*disabled_features=*/ntp::ComputeDisabledFeaturesList(
          ntp::kAllModuleFeatures, enabled_features));

  const std::vector<ntp::ModuleIdDetail> module_id_details =
      ntp::MakeModuleIdDetails(/*is_managed_profile=*/true,
                               /*profile=*/&profile());
  ASSERT_EQ(2u, module_id_details.size());
}

TEST_F(NewTabPageModulesTest, MakeModuleIdDetails_MicrosoftCardsDisabled) {
  base::test::ScopedFeatureList features;
  features.InitWithFeatures(
      /*enabled_features=*/{},
      /*disabled_features=*/ntp::ComputeDisabledFeaturesList(
          ntp::kAllModuleFeatures, {}));

  const std::vector<ntp::ModuleIdDetail> module_id_details =
      ntp::MakeModuleIdDetails(/*is_managed_profile=*/true,
                               /*profile=*/&profile());
  ASSERT_EQ(0u, module_id_details.size());
}

TEST_F(NewTabPageModulesTest, MakeModuleIdDetails_RecentlyClosedWidgetEnabled) {
  base::test::ScopedFeatureList features;
  features.InitWithFeatures(
      /*enabled_features=*/{ntp_features::kNtpWidgetPlatform},
      /*disabled_features=*/ntp::ComputeDisabledFeaturesList(
          ntp::kAllModuleFeatures, {ntp_features::kNtpWidgetPlatform}));

  const std::vector<ntp::ModuleIdDetail> module_id_details =
      ntp::MakeModuleIdDetails(/*is_managed_profile=*/false,
                               /*profile=*/&profile());
  const auto it = std::ranges::find_if(
      module_id_details, [](const ntp::ModuleIdDetail& detail) {
        return detail.id_ == ntp_modules::kRecentlyClosedModuleId;
      });
  ASSERT_NE(it, module_id_details.end());
  EXPECT_EQ(IDS_NTP_WIDGET_RECENTLY_CLOSED_TITLE, it->name_message_id_);
  EXPECT_EQ(std::nullopt, it->description_message_id_);
}

TEST_F(NewTabPageModulesTest,
       MakeModuleIdDetails_RecentlyClosedWidgetDisabled) {
  {
    base::test::ScopedFeatureList features;
    features.InitWithFeaturesAndParameters(
        /*enabled_features=*/{{ntp_features::kNtpWidgetPlatform,
                               {{ntp_features::kNtpRecentlyClosedWidgetParam
                                     .name,
                                 "false"}}}},
        /*disabled_features=*/ntp::ComputeDisabledFeaturesList(
            ntp::kAllModuleFeatures, {ntp_features::kNtpWidgetPlatform}));
    const std::vector<ntp::ModuleIdDetail> module_id_details =
        ntp::MakeModuleIdDetails(/*is_managed_profile=*/false,
                                 /*profile=*/&profile());
    EXPECT_FALSE(
        HasModuleId(module_id_details, ntp_modules::kRecentlyClosedModuleId));
  }
  {
    base::test::ScopedFeatureList features;
    features.InitWithFeatures(/*enabled_features=*/{}, ntp::kAllModuleFeatures);
    EXPECT_TRUE(ntp::MakeModuleIdDetails(/*is_managed_profile=*/false,
                                         /*profile=*/&profile())
                    .empty());
  }
}

TEST_F(NewTabPageModulesTest, MakeModuleIdDetails_OpenWindowsWidgetEnabled) {
  base::test::ScopedFeatureList features;
  features.InitWithFeatures(
      /*enabled_features=*/{ntp_features::kNtpWidgetPlatform},
      /*disabled_features=*/ntp::ComputeDisabledFeaturesList(
          ntp::kAllModuleFeatures, {ntp_features::kNtpWidgetPlatform}));

  const std::vector<ntp::ModuleIdDetail> module_id_details =
      ntp::MakeModuleIdDetails(/*is_managed_profile=*/false,
                               /*profile=*/&profile());
  const auto it = std::ranges::find_if(
      module_id_details, [](const ntp::ModuleIdDetail& detail) {
        return detail.id_ == ntp_modules::kOpenWindowsModuleId;
      });
  ASSERT_NE(it, module_id_details.end());
  EXPECT_EQ(IDS_NTP_WIDGET_OPEN_WINDOWS_TITLE, it->name_message_id_);
  EXPECT_EQ(std::nullopt, it->description_message_id_);
}

TEST_F(NewTabPageModulesTest, MakeModuleIdDetails_OpenWindowsWidgetDisabled) {
  {
    base::test::ScopedFeatureList features;
    features.InitWithFeaturesAndParameters(
        /*enabled_features=*/
        {{ntp_features::kNtpWidgetPlatform,
          {{ntp_features::kNtpWidgetPlatformOpenWindowsParam.name, "false"}}}},
        /*disabled_features=*/ntp::ComputeDisabledFeaturesList(
            ntp::kAllModuleFeatures, {ntp_features::kNtpWidgetPlatform}));
    const std::vector<ntp::ModuleIdDetail> module_id_details =
        ntp::MakeModuleIdDetails(/*is_managed_profile=*/false,
                                 /*profile=*/&profile());
    EXPECT_FALSE(
        HasModuleId(module_id_details, ntp_modules::kOpenWindowsModuleId));
  }
  {
    base::test::ScopedFeatureList features;
    features.InitWithFeatures(/*enabled_features=*/{}, ntp::kAllModuleFeatures);
    EXPECT_TRUE(ntp::MakeModuleIdDetails(/*is_managed_profile=*/false,
                                         /*profile=*/&profile())
                    .empty());
  }
}

TEST_F(NewTabPageModulesTest, MakeModuleIdDetails_TabGroupsParamDisabled) {
  base::test::ScopedFeatureList features;
  features.InitWithFeaturesAndParameters(
      /*enabled_features=*/
      {{ntp_features::kNtpWidgetPlatform,
        {{ntp_features::kNtpWidgetPlatformTabGroupsParam.name, "false"}}},
       {launchpad::features::kLaunchpad, {}}},
      /*disabled_features=*/ntp::ComputeDisabledFeaturesList(
          ntp::kAllModuleFeatures, {ntp_features::kNtpWidgetPlatform}));
  identity_test_env().SetCookieAccounts(
      {{kSampleUserEmail, signin::GetTestGaiaIdForEmail(kSampleUserEmail)}});

  const std::vector<ntp::ModuleIdDetail> module_id_details =
      ntp::MakeModuleIdDetails(/*is_managed_profile=*/false,
                               /*profile=*/&profile());
  EXPECT_FALSE(HasModuleId(module_id_details, ntp_modules::kTabGroupsModuleId));
  EXPECT_TRUE(HasModuleId(module_id_details, ntp_modules::kLaunchpadModuleId));
}

TEST_F(
    NewTabPageModulesTest,
    MakeModuleIdDetails_WidgetPlatformFallsBackToLegacyWhenModulesVisibleManaged) {
  base::test::ScopedFeatureList features;
  features.InitWithFeaturesAndParameters(
      /*enabled_features=*/
      {{ntp_features::kNtpWidgetPlatform,
        {{ntp_features::kNtpWidgetPlatformTabGroupsParam.name, "false"}}},
       {ntp_features::kNtpTabGroupsModule, {}}},
      /*disabled_features=*/ntp::ComputeDisabledFeaturesList(
          ntp::kAllModuleFeatures, {ntp_features::kNtpWidgetPlatform,
                                    ntp_features::kNtpTabGroupsModule}));

  // With `prefs::kNtpModulesVisible` unmanaged, widget platform widgets are
  // returned instead of legacy modules.
  const std::vector<ntp::ModuleIdDetail> widget_details =
      ntp::MakeModuleIdDetails(/*is_managed_profile=*/false,
                               /*profile=*/&profile());
  EXPECT_TRUE(
      HasModuleId(widget_details, ntp_modules::kGoogleCalendarModuleId));
  EXPECT_TRUE(
      HasModuleId(widget_details, ntp_modules::kRecentlyClosedModuleId));
  EXPECT_FALSE(HasModuleId(widget_details, ntp_modules::kTabGroupsModuleId));

  // When `prefs::kNtpModulesVisible` is managed by policy (false or true),
  // widget platform is disabled and legacy modules are returned instead.
  profile().GetTestingPrefService()->SetManagedPref(prefs::kNtpModulesVisible,
                                                    base::Value(false));
  const std::vector<ntp::ModuleIdDetail> managed_false_details =
      ntp::MakeModuleIdDetails(/*is_managed_profile=*/false,
                               /*profile=*/&profile());
  ASSERT_EQ(1u, managed_false_details.size());
  EXPECT_EQ(ntp_modules::kTabGroupsModuleId, managed_false_details[0].id_);

  profile().GetTestingPrefService()->SetManagedPref(prefs::kNtpModulesVisible,
                                                    base::Value(true));
  const std::vector<ntp::ModuleIdDetail> managed_true_details =
      ntp::MakeModuleIdDetails(/*is_managed_profile=*/false,
                               /*profile=*/&profile());
  ASSERT_EQ(1u, managed_true_details.size());
  EXPECT_EQ(ntp_modules::kTabGroupsModuleId, managed_true_details[0].id_);

  // Removing the managed policy restores widget platform widgets.
  profile().GetTestingPrefService()->RemoveManagedPref(
      prefs::kNtpModulesVisible);
  const std::vector<ntp::ModuleIdDetail> unmanaged_details =
      ntp::MakeModuleIdDetails(/*is_managed_profile=*/false,
                               /*profile=*/&profile());
  EXPECT_TRUE(
      HasModuleId(unmanaged_details, ntp_modules::kGoogleCalendarModuleId));
  EXPECT_TRUE(
      HasModuleId(unmanaged_details, ntp_modules::kRecentlyClosedModuleId));
  EXPECT_FALSE(HasModuleId(unmanaged_details, ntp_modules::kTabGroupsModuleId));
}

TEST_F(NewTabPageModulesTest,
       MakeLegacyModuleIds_IgnoresWidgetPlatformWidgets) {
  base::test::ScopedFeatureList features;
  const std::vector<base::test::FeatureRef> enabled_features = {
      ntp_features::kNtpMostRelevantTabResumptionModule,
      ntp_features::kNtpTabGroupsModule,
      ntp_features::kNtpWidgetPlatform,
      launchpad::features::kLaunchpad,
  };
  features.InitWithFeatures(enabled_features,
                            ntp::ComputeDisabledFeaturesList(
                                ntp::kAllModuleFeatures, enabled_features));
  identity_test_env().SetCookieAccounts(
      {{kSampleUserEmail, signin::GetTestGaiaIdForEmail(kSampleUserEmail)}});

  // Even when `kNtpWidgetPlatform` enables Calendar, Drive, and Launchpad in
  // `MakeModuleIdDetails()`, `MakeLegacyModuleIds()` returns only the profile's
  // enabled legacy modules.
  EXPECT_EQ(
      ntp::MakeLegacyModuleIds(/*is_managed_profile=*/false,
                               /*profile=*/&profile()),
      (std::vector<std::string>{ntp_modules::kMostRelevantTabResumptionModuleId,
                                ntp_modules::kTabGroupsModuleId}));
}
