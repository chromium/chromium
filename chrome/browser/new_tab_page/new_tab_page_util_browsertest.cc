// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/new_tab_page/new_tab_page_util.h"

#include <memory>
#include <string>

#include "base/hash/hash.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/time/time_override.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/launchpad/features.h"
#include "chrome/browser/new_tab_page/modules/modules_constants.h"
#include "chrome/browser/new_tab_page/prefs/ntp_pref_names.h"
#include "chrome/browser/optimization_guide/optimization_guide_keyed_service.h"
#include "chrome/browser/optimization_guide/optimization_guide_keyed_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/signin/signin_browser_test_base.h"
#include "chrome/browser/sync/sync_service_factory.h"
#include "chrome/common/pref_names.h"
#include "chrome/test/base/platform_browser_test.h"
#include "chrome/test/base/scoped_browser_locale.h"
#include "chrome/test/base/testing_profile.h"
#include "components/ntp_tiles/features.h"
#include "components/ntp_tiles/tile_type.h"
#include "components/optimization_guide/core/optimization_guide_logger.h"
#include "components/policy/core/browser/browser_policy_connector.h"
#include "components/policy/core/common/mock_configuration_policy_provider.h"
#include "components/policy/core/common/policy_map.h"
#include "components/policy/policy_constants.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/scoped_user_pref_update.h"
#include "components/search/ntp_features.h"
#include "components/signin/public/base/consent_level.h"
#include "components/sync/test/test_sync_service.h"
#include "components/variations/service/variations_service.h"
#include "components/variations/variations_switches.h"
#include "content/public/test/browser_test.h"
#include "testing/gmock/include/gmock/gmock.h"

namespace {

using ::base::Time;
using ::base::TimeDelta;

std::unique_ptr<KeyedService> CreateTestSyncService(
    content::BrowserContext* context) {
  return std::make_unique<syncer::TestSyncService>();
}

const char kSampleUserEmail[] = "user@gmail.com";

// TODO(b:514161985): Enable on Android once enterprise shortcuts are
// implemented there. Only used by the enterprise shortcuts tests below.
#if !BUILDFLAG(IS_ANDROID)
// Sets the NTPShortcuts policy to a single shortcut.
void SetNtpShortcutsPolicy(policy::MockConfigurationPolicyProvider& provider,
                           const std::string& name,
                           const std::string& url) {
  base::DictValue shortcut;
  shortcut.Set("name", name);
  shortcut.Set("url", url);
  base::ListValue shortcuts;
  shortcuts.Append(std::move(shortcut));
  policy::PolicyMap policies;
  policies.Set(policy::key::kNTPShortcuts, policy::POLICY_LEVEL_MANDATORY,
               policy::POLICY_SCOPE_USER, policy::POLICY_SOURCE_PLATFORM,
               base::Value(std::move(shortcuts)), nullptr);
  provider.UpdateChromePolicy(policies);
}
#endif  // !BUILDFLAG(IS_ANDROID)

}  // namespace

class NewTabPageUtilBrowserTest : public SigninBrowserTestBase,
                                  public testing::WithParamInterface<bool> {
 public:
  void SetUp() override {
    policy_provider_.SetDefaultReturns(
        /*is_initialization_complete_return=*/true,
        /*is_first_policy_load_complete_return=*/true);
    policy::BrowserPolicyConnector::SetPolicyProviderForTesting(
        &policy_provider_);
    SigninBrowserTestBase::SetUp();
  }

  void SetUpOnMainThread() override {
    SigninBrowserTestBase::SetUpOnMainThread();
    if (GetParam()) {
      SetAccountsCookiesAndTokens({kSampleUserEmail});
    }
  }

  void SetHistorySync(bool history_sync_enabled) {
    GetTestSyncService()->SetSignedIn(signin::ConsentLevel::kSignin);
    GetTestSyncService()->GetUserSettings()->SetSelectedType(
        syncer::UserSelectableType::kHistory, history_sync_enabled);
  }

  void SetUpCommandLine(base::CommandLine* cmd) override {
    // Disable the field trial testing config as the tests in this file care
    // about whether features are overridden or not.
    cmd->AppendSwitch(variations::switches::kDisableFieldTrialTestingConfig);
    cmd->AppendSwitch(optimization_guide::kDebugLoggingEnabledSwitch);
  }

  OptimizationGuideKeyedService* GetOptimizationGuideKeyedService() {
    return OptimizationGuideKeyedServiceFactory::GetForProfile(GetProfile());
  }

  void CheckInternalsLog(std::string_view message) {
    auto* logger =
        GetOptimizationGuideKeyedService()->GetOptimizationGuideLogger();
    EXPECT_THAT(logger->recent_log_messages_,
                testing::Contains(testing::Field(
                    &OptimizationGuideLogger::LogMessage::message,
                    testing::HasSubstr(message))));
  }

  base::test::ScopedFeatureList& features() { return features_; }
  policy::MockConfigurationPolicyProvider& policy_provider() {
    return policy_provider_;
  }

 private:
  void OnWillCreateBrowserContextServices(
      content::BrowserContext* context) override {
    SigninBrowserTestBase::OnWillCreateBrowserContextServices(context);
    SyncServiceFactory::GetInstance()->SetTestingFactory(
        context, base::BindRepeating(&CreateTestSyncService));
  }

  syncer::TestSyncService* GetTestSyncService() {
    return static_cast<syncer::TestSyncService*>(
        SyncServiceFactory::GetForProfile(GetProfile()));
  }

  base::test::ScopedFeatureList features_;
  testing::NiceMock<policy::MockConfigurationPolicyProvider> policy_provider_;
};

class NewTabPageUtilEnableFlagBrowserTest : public NewTabPageUtilBrowserTest {
 public:
  NewTabPageUtilEnableFlagBrowserTest() {
    features().InitWithFeatures(
        {launchpad::features::kLaunchpad, ntp_features::kNtpChromeCartModule,
         ntp_features::kNtpDriveModule, ntp_features::kNtpCalendarModule,
         ntp_features::kNtpMicrosoftAuthenticationModule,
         ntp_features::kNtpOutlookCalendarModule,
         ntp_features::kNtpSharepointModule, ntp_features::kNtpWidgetPlatform},
        {});
  }
};

class NewTabPageUtilDisableFlagBrowserTest : public NewTabPageUtilBrowserTest {
 public:
  NewTabPageUtilDisableFlagBrowserTest() {
    features().InitWithFeatures(
        {},
        {ntp_features::kNtpChromeCartModule, ntp_features::kNtpDriveModule,
         ntp_features::kNtpCalendarModule,
         ntp_features::kNtpMicrosoftAuthenticationModule,
         ntp_features::kNtpOutlookCalendarModule,
         ntp_features::kNtpSharepointModule, ntp_features::kNtpWidgetPlatform});
  }
};

class NewTabPageUtilWidgetPlatformParamsDisabledBrowserTest
    : public NewTabPageUtilBrowserTest {
 public:
  NewTabPageUtilWidgetPlatformParamsDisabledBrowserTest() {
    features().InitWithFeaturesAndParameters(
        {{launchpad::features::kLaunchpad, {}},
         {ntp_features::kNtpWidgetPlatform,
          {{ntp_features::kNtpWidgetPlatformDriveParam.name, "false"},
           {ntp_features::kNtpWidgetPlatformLaunchpadParam.name, "false"}}}},
        {});
  }
};

IN_PROC_BROWSER_TEST_P(NewTabPageUtilBrowserTest, EnableCartByToT) {
  auto locale = std::make_unique<ScopedBrowserLocale>("en-US");
  g_browser_process->variations_service()->OverrideStoredPermanentCountry("us");
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)
  EXPECT_TRUE(IsCartModuleEnabled());
#else
  EXPECT_FALSE(IsCartModuleEnabled());
#endif
}

IN_PROC_BROWSER_TEST_P(NewTabPageUtilBrowserTest, DisableCartByToT) {
  auto locale = std::make_unique<ScopedBrowserLocale>("en-US");
  g_browser_process->variations_service()->OverrideStoredPermanentCountry("ca");
  EXPECT_FALSE(IsCartModuleEnabled());
}

IN_PROC_BROWSER_TEST_P(NewTabPageUtilEnableFlagBrowserTest, EnableCartByFlag) {
  EXPECT_TRUE(IsCartModuleEnabled());
}

IN_PROC_BROWSER_TEST_P(NewTabPageUtilDisableFlagBrowserTest,
                       DisableCartByFlag) {
  auto locale = std::make_unique<ScopedBrowserLocale>("en-US");
  g_browser_process->variations_service()->OverrideStoredPermanentCountry("us");
  EXPECT_FALSE(IsCartModuleEnabled());
}

IN_PROC_BROWSER_TEST_P(NewTabPageUtilBrowserTest, EnableDriveByToT) {
  SetHistorySync(true);
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
  EXPECT_EQ(
      IsDriveModuleEnabledForProfile(/*is_managed_profile=*/true, GetProfile()),
      GetParam());
  CheckInternalsLog(std::string(ntp_features::kNtpDriveModule.name) +
                    (GetParam() ? " enabled: default feature flag value"
                                : " disabled: not signed in"));
#else
  EXPECT_FALSE(IsDriveModuleEnabledForProfile(/*is_managed_profile=*/true,
                                              GetProfile()));
  CheckInternalsLog(std::string(ntp_features::kNtpDriveModule.name) +
                    " disabled: default feature flag value");
#endif
}

IN_PROC_BROWSER_TEST_P(NewTabPageUtilBrowserTest, Drive_HistorySyncDisabled) {
  SetHistorySync(false);
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
  EXPECT_FALSE(IsDriveModuleEnabledForProfile(/*is_managed_profile=*/true,
                                              GetProfile()));
  CheckInternalsLog(
      std::string(ntp_features::kNtpDriveModule.name) +
      (GetParam() ? " disabled: no history sync" : " disabled: not signed in"));
#else
  EXPECT_FALSE(IsDriveModuleEnabledForProfile(/*is_managed_profile=*/true,
                                              GetProfile()));
  CheckInternalsLog(std::string(ntp_features::kNtpDriveModule.name) +
                    " disabled: default feature flag value");
#endif
}

IN_PROC_BROWSER_TEST_P(NewTabPageUtilEnableFlagBrowserTest, EnableDriveByFlag) {
  EXPECT_EQ(
      IsDriveModuleEnabledForProfile(/*is_managed_profile=*/true, GetProfile()),
      GetParam());
  CheckInternalsLog(std::string(ntp_features::kNtpDriveModule.name) +
                    (GetParam() ? " enabled: feature flag forced on"
                                : " disabled: not signed in"));
}

IN_PROC_BROWSER_TEST_P(NewTabPageUtilDisableFlagBrowserTest,
                       DisableDriveByFlag) {
  EXPECT_FALSE(IsDriveModuleEnabledForProfile(/*is_managed_profile=*/true,
                                              GetProfile()));
  CheckInternalsLog(std::string(ntp_features::kNtpDriveModule.name) +
                    " disabled: feature flag forced off");
}

IN_PROC_BROWSER_TEST_P(NewTabPageUtilEnableFlagBrowserTest, DriveIsNotManaged) {
  EXPECT_FALSE(IsDriveModuleEnabledForProfile(/*is_managed_profile=*/false,
                                              GetProfile()));
  CheckInternalsLog(std::string(ntp_features::kNtpDriveModule.name) +
                    (GetParam() ? " disabled: account not managed"
                                : " disabled: not signed in"));
}

IN_PROC_BROWSER_TEST_P(NewTabPageUtilBrowserTest, DisableDriveWidgetByToT) {
  EXPECT_FALSE(IsDriveWidgetEnabled());
  CheckInternalsLog(std::string(ntp_features::kNtpWidgetPlatform.name) +
                    " disabled: default feature flag value");
}

IN_PROC_BROWSER_TEST_P(NewTabPageUtilEnableFlagBrowserTest,
                       EnableDriveWidgetByFlag) {
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
  EXPECT_TRUE(IsDriveWidgetEnabled());
  CheckInternalsLog(std::string(ntp_features::kNtpWidgetPlatform.name) +
                    " enabled: feature flag forced on");
#else
  EXPECT_FALSE(IsDriveWidgetEnabled());
  CheckInternalsLog(
      std::string(ntp_features::kNtpWidgetPlatformDriveParam.name) +
      " disabled: unsupported os");
#endif
}

IN_PROC_BROWSER_TEST_P(NewTabPageUtilDisableFlagBrowserTest,
                       DisableDriveWidgetByFlag) {
  EXPECT_FALSE(IsDriveWidgetEnabled());
  CheckInternalsLog(std::string(ntp_features::kNtpWidgetPlatform.name) +
                    " disabled: feature flag forced off");
}

IN_PROC_BROWSER_TEST_P(NewTabPageUtilWidgetPlatformParamsDisabledBrowserTest,
                       DisableDriveWidgetWhenParamDisabled) {
  EXPECT_FALSE(IsDriveWidgetEnabled());
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
  CheckInternalsLog(
      std::string(ntp_features::kNtpWidgetPlatformDriveParam.name) +
      " disabled: param disabled");
#else
  CheckInternalsLog(
      std::string(ntp_features::kNtpWidgetPlatformDriveParam.name) +
      " disabled: unsupported os");
#endif
}

IN_PROC_BROWSER_TEST_P(NewTabPageUtilEnableFlagBrowserTest,
                       EnableGoogleCalendarByFlag) {
  EXPECT_EQ(
      IsGoogleCalendarModuleEnabled(/*is_managed_profile=*/true, GetProfile()),
      GetParam());
  CheckInternalsLog(std::string(ntp_features::kNtpCalendarModule.name) +
                    (GetParam() ? " enabled: feature flag forced on"
                                : " disabled: not signed in"));
}

IN_PROC_BROWSER_TEST_P(NewTabPageUtilDisableFlagBrowserTest,
                       DisableGoogleCalendarByFlag) {
  EXPECT_FALSE(
      IsGoogleCalendarModuleEnabled(/*is_managed_profile=*/true, GetProfile()));
  CheckInternalsLog(std::string(ntp_features::kNtpCalendarModule.name) +
                    (GetParam() ? " disabled: feature flag forced off"
                                : " disabled: not signed in"));
}

IN_PROC_BROWSER_TEST_P(NewTabPageUtilEnableFlagBrowserTest,
                       GoogleCalendarIsNotManaged) {
  EXPECT_FALSE(IsGoogleCalendarModuleEnabled(/*is_managed_profile=*/false,
                                             GetProfile()));
  CheckInternalsLog(std::string(ntp_features::kNtpCalendarModule.name) +
                    (GetParam() ? " disabled: account not managed"
                                : " disabled: not signed in"));
}

IN_PROC_BROWSER_TEST_P(NewTabPageUtilBrowserTest, DisableLaunchpadWidgetByToT) {
  EXPECT_FALSE(
      IsLaunchpadWidgetEnabled(/*is_managed_profile=*/false, GetProfile()));
  CheckInternalsLog(
      GetParam()
          ? std::string(ntp_features::kNtpWidgetPlatform.name) +
                " disabled: default feature flag value"
          : std::string(ntp_features::kNtpWidgetPlatformLaunchpadParam.name) +
                " disabled: not signed in");
}

IN_PROC_BROWSER_TEST_P(NewTabPageUtilEnableFlagBrowserTest,
                       EnableLaunchpadWidgetByFlag) {
  EXPECT_EQ(
      IsLaunchpadWidgetEnabled(/*is_managed_profile=*/false, GetProfile()),
      GetParam());
  CheckInternalsLog(
      GetParam()
          ? std::string(ntp_features::kNtpWidgetPlatform.name) +
                " enabled: feature flag forced on"
          : std::string(ntp_features::kNtpWidgetPlatformLaunchpadParam.name) +
                " disabled: not signed in");
}

IN_PROC_BROWSER_TEST_P(NewTabPageUtilDisableFlagBrowserTest,
                       DisableLaunchpadWidgetByFlag) {
  EXPECT_FALSE(
      IsLaunchpadWidgetEnabled(/*is_managed_profile=*/false, GetProfile()));
  CheckInternalsLog(
      GetParam()
          ? std::string(ntp_features::kNtpWidgetPlatform.name) +
                " disabled: feature flag forced off"
          : std::string(ntp_features::kNtpWidgetPlatformLaunchpadParam.name) +
                " disabled: not signed in");
}

IN_PROC_BROWSER_TEST_P(NewTabPageUtilWidgetPlatformParamsDisabledBrowserTest,
                       DisableLaunchpadWidgetWhenParamDisabled) {
  EXPECT_FALSE(
      IsLaunchpadWidgetEnabled(/*is_managed_profile=*/false, GetProfile()));
  CheckInternalsLog(
      std::string(ntp_features::kNtpWidgetPlatformLaunchpadParam.name) +
      (GetParam() ? " disabled: param disabled" : " disabled: not signed in"));
}

IN_PROC_BROWSER_TEST_P(NewTabPageUtilEnableFlagBrowserTest,
                       LaunchpadWidgetIsManaged) {
  EXPECT_FALSE(
      IsLaunchpadWidgetEnabled(/*is_managed_profile=*/true, GetProfile()));
  CheckInternalsLog(
      std::string(ntp_features::kNtpWidgetPlatformLaunchpadParam.name) +
      (GetParam() ? " disabled: managed account" : " disabled: not signed in"));
}

// TODO(b:502297163): Enable on Android once the NTPSharepointCardVisible
// policy is supported there. The policy is not generated for Android.
#if !BUILDFLAG(IS_ANDROID)
IN_PROC_BROWSER_TEST_P(NewTabPageUtilEnableFlagBrowserTest,
                       EnableMicrosoftFilesByFlag) {
  policy::PolicyMap policies;
  policies.Set(policy::key::kNTPSharepointCardVisible,
               policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_USER,
               policy::POLICY_SOURCE_PLATFORM, base::Value(true), nullptr);
  policy_provider().UpdateChromePolicy(policies);
  EXPECT_TRUE(IsMicrosoftFilesModuleEnabledForProfile(GetProfile()));
  CheckInternalsLog(std::string(ntp_features::kNtpSharepointModule.name) +
                    " enabled: feature flag forced on");
}

IN_PROC_BROWSER_TEST_P(NewTabPageUtilDisableFlagBrowserTest,
                       DisableMicrosoftFilesByFlag) {
  policy::PolicyMap policies;
  policies.Set(policy::key::kNTPSharepointCardVisible,
               policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_USER,
               policy::POLICY_SOURCE_PLATFORM, base::Value(true), nullptr);
  policy_provider().UpdateChromePolicy(policies);
  EXPECT_FALSE(IsMicrosoftFilesModuleEnabledForProfile(GetProfile()));
  CheckInternalsLog(std::string(ntp_features::kNtpSharepointModule.name) +
                    " disabled: feature flag forced off");
}
#endif  // !BUILDFLAG(IS_ANDROID)

IN_PROC_BROWSER_TEST_P(NewTabPageUtilEnableFlagBrowserTest,
                       MicrosoftFilesPolicyDisabled) {
  EXPECT_FALSE(IsMicrosoftFilesModuleEnabledForProfile(GetProfile()));
  CheckInternalsLog(std::string(ntp_features::kNtpSharepointModule.name) +
                    " disabled: disabled by policy");
}

// TODO(b:502297163): Enable on Android once the NTPOutlookCardVisible policy
// is supported there. The policy is not generated for Android.
#if !BUILDFLAG(IS_ANDROID)
IN_PROC_BROWSER_TEST_P(NewTabPageUtilEnableFlagBrowserTest,
                       EnableOutlookCalendarByFlag) {
  policy::PolicyMap policies;
  policies.Set(policy::key::kNTPOutlookCardVisible,
               policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_USER,
               policy::POLICY_SOURCE_PLATFORM, base::Value(true), nullptr);
  policy_provider().UpdateChromePolicy(policies);
  EXPECT_TRUE(IsOutlookCalendarModuleEnabledForProfile(GetProfile()));
  CheckInternalsLog(std::string(ntp_features::kNtpOutlookCalendarModule.name) +
                    " enabled: feature flag forced on");
}

IN_PROC_BROWSER_TEST_P(NewTabPageUtilDisableFlagBrowserTest,
                       DisableOutlookCalendarByFlag) {
  policy::PolicyMap policies;
  policies.Set(policy::key::kNTPOutlookCardVisible,
               policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_USER,
               policy::POLICY_SOURCE_PLATFORM, base::Value(true), nullptr);
  policy_provider().UpdateChromePolicy(policies);
  EXPECT_FALSE(IsOutlookCalendarModuleEnabledForProfile(GetProfile()));
  CheckInternalsLog(std::string(ntp_features::kNtpOutlookCalendarModule.name) +
                    " disabled: feature flag forced off");
}
#endif  // !BUILDFLAG(IS_ANDROID)

IN_PROC_BROWSER_TEST_P(NewTabPageUtilEnableFlagBrowserTest,
                       OutlookCalendarPolicyDisabled) {
  EXPECT_FALSE(IsOutlookCalendarModuleEnabledForProfile(GetProfile()));
  CheckInternalsLog(std::string(ntp_features::kNtpOutlookCalendarModule.name) +
                    " disabled: disabled by policy");
}

// TODO(b:514161985): Enable on Android once enterprise shortcuts are
// implemented there. The implementation is compiled out on Android and
// `IsEnterpriseShortcutsEnabled()` always returns false.
#if !BUILDFLAG(IS_ANDROID)
class NewTabPageUtilTileTypesEnterpriseShortcutsBrowserTest
    : public NewTabPageUtilBrowserTest {
 public:
  NewTabPageUtilTileTypesEnterpriseShortcutsBrowserTest() = default;
};

IN_PROC_BROWSER_TEST_P(NewTabPageUtilTileTypesEnterpriseShortcutsBrowserTest,
                       GetEnabledTileTypes) {
  // By default, personal shortcuts are visible (Custom Links).
  EXPECT_EQ(GetEnabledTileTypes(GetProfile()),
            std::set<ntp_tiles::TileType>({ntp_tiles::TileType::kCustomLinks}));

  // Set enterprise shortcuts policy.
  SetNtpShortcutsPolicy(policy_provider(), "work name", "https://work.com/");

  // If enterprise shortcuts are also visible, both should be enabled.
  GetProfile()->GetPrefs()->SetBoolean(
      ntp_prefs::kNtpEnterpriseShortcutsVisible, true);
  EXPECT_EQ(GetEnabledTileTypes(GetProfile()),
            std::set<ntp_tiles::TileType>(
                {ntp_tiles::TileType::kCustomLinks,
                 ntp_tiles::TileType::kEnterpriseShortcuts}));

  // If personal shortcuts are explicitly hidden by the user,
  // only enterprise should remain.
  GetProfile()->GetPrefs()->SetBoolean(ntp_prefs::kNtpPersonalShortcutsVisible,
                                       false);
  EXPECT_EQ(GetEnabledTileTypes(GetProfile()),
            std::set<ntp_tiles::TileType>(
                {ntp_tiles::TileType::kEnterpriseShortcuts}));

  // Remove enterprise shortcuts policy, personal shortcuts should be visible.
  policy_provider().UpdateChromePolicy(policy::PolicyMap());
  EXPECT_EQ(GetEnabledTileTypes(GetProfile()),
            std::set<ntp_tiles::TileType>({ntp_tiles::TileType::kCustomLinks}));
}

INSTANTIATE_TEST_SUITE_P(All,
                         NewTabPageUtilTileTypesEnterpriseShortcutsBrowserTest,
                         testing::Bool());
#endif  // !BUILDFLAG(IS_ANDROID)

class NewTabPageUtilFeatureOptimizationModuleRemovalTest :
  public NewTabPageUtilBrowserTest {
 public:
  NewTabPageUtilFeatureOptimizationModuleRemovalTest() {
    features().InitWithFeatures(
        {ntp_features::kNtpFeatureOptimizationModuleRemoval}, {});
  }
};

IN_PROC_BROWSER_TEST_P(
    NewTabPageUtilFeatureOptimizationModuleRemovalTest,
    DisableModuleAutoRemoval) {
  // Arrange.
  const std::string module_id = ntp_modules::kGoogleCalendarModuleId;

  // Act.
  DisableModuleAutoRemoval(GetProfile(), module_id);

  // Assert.
  const bool actual_value =
      GetProfile()
          ->GetPrefs()
          ->GetDict(ntp_prefs::kNtpModulesAutoRemovalDisabledDict)
          .FindBool(module_id)
          .value_or(false);
  EXPECT_TRUE(actual_value);
}

IN_PROC_BROWSER_TEST_P(NewTabPageUtilFeatureOptimizationModuleRemovalTest,
                       DisableModuleListAutoRemoval) {
  // Arrange.
  const std::vector<std::string> module_ids = {
      ntp_modules::kGoogleCalendarModuleId,
      ntp_modules::kOutlookCalendarModuleId,
      ntp_modules::kDriveModuleId,
  };

  // Act.
  DisableModuleListAutoRemoval(GetProfile(), module_ids);

  // Assert.
  const auto& dict_pref = GetProfile()->GetPrefs()->GetDict(
      ntp_prefs::kNtpModulesAutoRemovalDisabledDict);
  for (const auto& module_id : module_ids) {
    EXPECT_TRUE(dict_pref.FindBool(module_id).value_or(false));
  }
}

class NewTabPageUtilStalenessUpdateBrowserTest
    : public NewTabPageUtilBrowserTest {
 public:
  void SetUpOnMainThread() override {
    NewTabPageUtilBrowserTest::SetUpOnMainThread();
    current_time_ = Time::Now();
    time_override_ = std::make_unique<base::subtle::ScopedTimeClockOverrides>(
        &NewTabPageUtilStalenessUpdateBrowserTest::Now, nullptr, nullptr);
  }

  void TearDownOnMainThread() override {
    time_override_.reset();
    NewTabPageUtilBrowserTest::TearDownOnMainThread();
  }

  void InitMockPrefs() {
    GetProfile()->GetPrefs()->SetTime(ntp_prefs::kNtpLastModuleStalenessUpdate,
                                      Time::Now());
    GetProfile()->GetPrefs()->SetDict(ntp_prefs::kNtpModuleStalenessCountDict,
                                      base::DictValue());
  }

  void InitMockShortcutsPrefs() {
    GetProfile()->GetPrefs()->SetTime(
        ntp_prefs::kNtpLastShortcutsStalenessUpdate, Time::Now());
    GetProfile()->GetPrefs()->SetInteger(ntp_prefs::kNtpShortcutsStalenessCount,
                                         0);
    GetProfile()->GetPrefs()->SetBoolean(ntp_prefs::kNtpShortcutsVisible, true);
    GetProfile()->GetPrefs()->SetBoolean(
        ntp_prefs::kNtpShortcutsAutoRemovalDisabled, false);
  }

  void InitMockModules() {
    loaded_modules = {ntp_modules::kGoogleCalendarModuleId,
                      ntp_modules::kOutlookCalendarModuleId};
  }

  // Advances the mock clock by the given time delta.
  void FastForwardBy(TimeDelta time_delta) { current_time_ += time_delta; }

  std::vector<std::string> GetModules() { return loaded_modules; }

  static Time Now() { return current_time_; }

 protected:
  base::HistogramTester histogram_tester_;

 private:
  static Time current_time_;
  std::vector<std::string> loaded_modules;
  std::unique_ptr<base::subtle::ScopedTimeClockOverrides> time_override_;
};

Time NewTabPageUtilStalenessUpdateBrowserTest::current_time_;

// Parameterized to test for null timestamp and non-null timestamp.
IN_PROC_BROWSER_TEST_P(NewTabPageUtilStalenessUpdateBrowserTest,
                       ShouldUpdateModuleStalenessWithNullTimestamp) {
  // Arrange
  InitMockPrefs();
  InitMockModules();
  const bool is_null_timestamp = GetParam();
  if (is_null_timestamp) {
    GetProfile()->GetPrefs()->SetTime(ntp_prefs::kNtpLastModuleStalenessUpdate,
                                      Time());
  }

  const TimeDelta staleness_threshold =
      ntp_features::kModuleMinStalenessUpdateTimeInterval.Get();
  const TimeDelta time_delta = staleness_threshold + base::Seconds(1);
  const Time initial_time = GetProfile()->GetPrefs()->GetTime(
      ntp_prefs::kNtpLastModuleStalenessUpdate);

  const Time expected_time = initial_time + time_delta;
  const int expected_staleness_count = is_null_timestamp ? 0 : 1;
  const size_t expected_dict_size =
      is_null_timestamp ? 0u : GetModules().size();

  // Act.
  FastForwardBy(time_delta);
  UpdateModulesStaleness(GetProfile(), GetModules());

  // Assert.
  const Time updated_time = GetProfile()->GetPrefs()->GetTime(
      ntp_prefs::kNtpLastModuleStalenessUpdate);
  if (is_null_timestamp) {
    EXPECT_NE(updated_time, initial_time);
  } else {
    EXPECT_EQ(updated_time, expected_time);
  }

  const base::DictValue& updated_dict = GetProfile()->GetPrefs()->GetDict(
      ntp_prefs::kNtpModuleStalenessCountDict);
  EXPECT_EQ(updated_dict.size(), expected_dict_size);
  for (const auto& module_id : GetModules()) {
    std::optional<int> updated_count = updated_dict.FindInt(module_id);
    EXPECT_EQ(updated_count.value_or(0), expected_staleness_count);
  }
}

// Parameterized to test for above and below the staleness update threshold.
IN_PROC_BROWSER_TEST_P(NewTabPageUtilStalenessUpdateBrowserTest,
                       ShouldUpdateModuleStalenessWithThreshold) {
  // Arrange.
  InitMockPrefs();
  InitMockModules();
  const bool is_above_update_threshold = GetParam();

  const TimeDelta staleness_threshold =
      ntp_features::kModuleMinStalenessUpdateTimeInterval.Get();
  const TimeDelta additional_time =
      is_above_update_threshold ? base::Seconds(1) : base::Seconds(-1);
  const TimeDelta time_delta = staleness_threshold + additional_time;
  const Time initial_time = GetProfile()->GetPrefs()->GetTime(
      ntp_prefs::kNtpLastModuleStalenessUpdate);

  const Time expected_time =
      is_above_update_threshold ? initial_time + time_delta : initial_time;
  const int expected_staleness_count = is_above_update_threshold ? 1 : 0;
  const size_t expected_dict_size =
      is_above_update_threshold ? GetModules().size() : 0u;
  const int expected_histogram_count = is_above_update_threshold ? 1 : 0;

  // Act.
  FastForwardBy(time_delta);
  UpdateModulesStaleness(GetProfile(), GetModules());

  // Assert.
  const Time updated_time = GetProfile()->GetPrefs()->GetTime(
      ntp_prefs::kNtpLastModuleStalenessUpdate);
  EXPECT_EQ(updated_time, expected_time);

  const base::DictValue& updated_dict = GetProfile()->GetPrefs()->GetDict(
      ntp_prefs::kNtpModuleStalenessCountDict);
  EXPECT_EQ(updated_dict.size(), expected_dict_size);
  for (const auto& module_id : GetModules()) {
    std::optional<int> updated_count = updated_dict.FindInt(module_id);
    EXPECT_EQ(updated_count.value_or(0), expected_staleness_count);
    histogram_tester_.ExpectBucketCount(
        "NewTabPage.Modules.AutoRemovalSkipped.StaleDaysCount",
        base::PersistentHash(module_id), expected_histogram_count);
  }
}

// Parameterized to test for force disabled all modules and not.
IN_PROC_BROWSER_TEST_P(NewTabPageUtilStalenessUpdateBrowserTest,
                       ShouldUpdateModuleStalenessWithForceDisableAllModules) {
  // Arrange.
  InitMockPrefs();
  InitMockModules();
  const bool is_force_disabled_all_modules = GetParam();
  if (is_force_disabled_all_modules) {
    ScopedDictPrefUpdate update(GetProfile()->GetPrefs(),
                                ntp_prefs::kNtpModulesAutoRemovalDisabledDict);
    update->Set(ntp_modules::kAllModulesId, true);
  }

  const TimeDelta staleness_threshold =
      ntp_features::kModuleMinStalenessUpdateTimeInterval.Get();
  const TimeDelta time_delta = staleness_threshold + base::Seconds(1);
  const Time initial_time = GetProfile()->GetPrefs()->GetTime(
      ntp_prefs::kNtpLastModuleStalenessUpdate);

  const Time expected_time =
      is_force_disabled_all_modules ? initial_time : initial_time + time_delta;
  const int expected_staleness_count = is_force_disabled_all_modules ? 0 : 1;
  const size_t expected_dict_size =
      is_force_disabled_all_modules ? 0u : GetModules().size();
  const int expected_histogram_count = is_force_disabled_all_modules ? 1 : 0;

  // Act.
  FastForwardBy(time_delta);
  UpdateModulesStaleness(GetProfile(), GetModules());

  // Assert.
  const Time updated_time = GetProfile()->GetPrefs()->GetTime(
      ntp_prefs::kNtpLastModuleStalenessUpdate);
  EXPECT_EQ(updated_time, expected_time);

  const base::DictValue& updated_dict = GetProfile()->GetPrefs()->GetDict(
      ntp_prefs::kNtpModuleStalenessCountDict);
  EXPECT_EQ(updated_dict.size(), expected_dict_size);
  for (const auto& module_id : GetModules()) {
    std::optional<int> updated_count = updated_dict.FindInt(module_id);
    EXPECT_EQ(updated_count.value_or(0), expected_staleness_count);
    histogram_tester_.ExpectBucketCount(
        "NewTabPage.Modules.AutoRemovalSkipped.DisabledAllModules",
        base::PersistentHash(module_id), expected_histogram_count);
  }
}

// Parameterized to test for force disabled on a single module.
IN_PROC_BROWSER_TEST_P(NewTabPageUtilStalenessUpdateBrowserTest,
                       ShouldUpdateModuleStalenessWithForceDisableOneModule) {
  // Arrange.
  InitMockPrefs();
  InitMockModules();
  const bool is_force_disabled_google_calendar = GetParam();
  if (is_force_disabled_google_calendar) {
    ScopedDictPrefUpdate update(GetProfile()->GetPrefs(),
                                ntp_prefs::kNtpModulesAutoRemovalDisabledDict);
    update->Set(ntp_modules::kGoogleCalendarModuleId, true);
  }

  const TimeDelta staleness_threshold =
      ntp_features::kModuleMinStalenessUpdateTimeInterval.Get();
  const TimeDelta time_delta = staleness_threshold + base::Seconds(1);
  const Time initial_time = GetProfile()->GetPrefs()->GetTime(
      ntp_prefs::kNtpLastModuleStalenessUpdate);

  const Time expected_time = initial_time + time_delta;
  const int expected_google_calendar_staleness_count =
      is_force_disabled_google_calendar ? 0 : 1;
  const size_t expected_dict_size =
      is_force_disabled_google_calendar ? 1u : GetModules().size();
  const int expected_histogram_count =
      is_force_disabled_google_calendar ? 1 : 0;

  // Act.
  FastForwardBy(time_delta);
  UpdateModulesStaleness(GetProfile(), GetModules());

  // Assert.
  const Time updated_time = GetProfile()->GetPrefs()->GetTime(
      ntp_prefs::kNtpLastModuleStalenessUpdate);
  EXPECT_EQ(updated_time, expected_time);

  const base::DictValue& updated_dict = GetProfile()->GetPrefs()->GetDict(
      ntp_prefs::kNtpModuleStalenessCountDict);
  EXPECT_EQ(updated_dict.size(), expected_dict_size);

  std::optional<int> updated_google_calendar_staleness_count =
      updated_dict.FindInt(ntp_modules::kGoogleCalendarModuleId);
  EXPECT_EQ(updated_google_calendar_staleness_count.value_or(0),
            expected_google_calendar_staleness_count);

  std::optional<int> updated_outlook_calendar_staleness_count =
      updated_dict.FindInt(ntp_modules::kOutlookCalendarModuleId);
  EXPECT_EQ(updated_outlook_calendar_staleness_count.value_or(0), 1);

  histogram_tester_.ExpectBucketCount(
      "NewTabPage.Modules.AutoRemovalSkipped.Disabled",
      base::PersistentHash(ntp_modules::kGoogleCalendarModuleId),
      expected_histogram_count);
}

// TODO(b:502297163): Enable on Android once the NTPCardsVisible policy is
// supported there. The policy is not generated for Android.
#if !BUILDFLAG(IS_ANDROID)
// Parameterized to test for modules with managed preferences.
IN_PROC_BROWSER_TEST_P(NewTabPageUtilStalenessUpdateBrowserTest,
                       ShouldUpdateModuleStalenessWithManagedPreference) {
  // Arrange.
  InitMockPrefs();
  InitMockModules();
  const bool is_managed_preference = GetParam();
  if (is_managed_preference) {
    policy::PolicyMap policies;
    policies.Set(policy::key::kNTPCardsVisible, policy::POLICY_LEVEL_MANDATORY,
                 policy::POLICY_SCOPE_USER, policy::POLICY_SOURCE_PLATFORM,
                 base::Value(true), nullptr);
    policy_provider().UpdateChromePolicy(policies);
  }

  const TimeDelta staleness_threshold =
      ntp_features::kModuleMinStalenessUpdateTimeInterval.Get();
  const TimeDelta time_delta = staleness_threshold + base::Seconds(1);
  const Time initial_time = GetProfile()->GetPrefs()->GetTime(
      ntp_prefs::kNtpLastModuleStalenessUpdate);

  const Time expected_time = initial_time + time_delta;
  const int expected_histogram_count = is_managed_preference ? 1 : 0;

  // Act.
  FastForwardBy(time_delta);
  UpdateModulesStaleness(GetProfile(), GetModules());

  // Assert.
  const Time updated_time = GetProfile()->GetPrefs()->GetTime(
      ntp_prefs::kNtpLastModuleStalenessUpdate);
  EXPECT_EQ(updated_time, expected_time);

  for (const auto& module_id : GetModules()) {
    histogram_tester_.ExpectBucketCount(
        "NewTabPage.Modules.AutoRemovalSkipped.ManagedPreference",
        base::PersistentHash(module_id), expected_histogram_count);
  }
}
#endif  // !BUILDFLAG(IS_ANDROID)

// Parameterized to test for logging the module staleness count metric.
// In either case, the module staleness count is always logged.
IN_PROC_BROWSER_TEST_P(NewTabPageUtilStalenessUpdateBrowserTest,
                       ShouldLogModuleStalenessCountMetric) {
  // Arrange.
  InitMockPrefs();
  InitMockModules();
  const bool is_above_staleness_count = GetParam();
  const int google_calendar_staleness_count = is_above_staleness_count ? 10 : 0;
  const int outlook_calendar_staleness_count = is_above_staleness_count ? 5 : 0;
  if (is_above_staleness_count) {
    ScopedDictPrefUpdate update(GetProfile()->GetPrefs(),
                                ntp_prefs::kNtpModuleStalenessCountDict);
    update->Set(ntp_modules::kGoogleCalendarModuleId,
                google_calendar_staleness_count);
    update->Set(ntp_modules::kOutlookCalendarModuleId,
                outlook_calendar_staleness_count);
  }

  const TimeDelta staleness_threshold =
      ntp_features::kModuleMinStalenessUpdateTimeInterval.Get();
  const TimeDelta time_delta = staleness_threshold + base::Seconds(1);
  const Time initial_time = GetProfile()->GetPrefs()->GetTime(
      ntp_prefs::kNtpLastModuleStalenessUpdate);

  const Time expected_time = initial_time + time_delta;

  // Act.
  FastForwardBy(time_delta);
  UpdateModulesStaleness(GetProfile(), GetModules());

  // Assert.
  const Time updated_time = GetProfile()->GetPrefs()->GetTime(
      ntp_prefs::kNtpLastModuleStalenessUpdate);
  EXPECT_EQ(updated_time, expected_time);

  histogram_tester_.ExpectUniqueSample(
      "NewTabPage.Modules.AutoRemovalStaleDays.google_calendar",
      google_calendar_staleness_count, 1);
  histogram_tester_.ExpectUniqueSample(
      "NewTabPage.Modules.AutoRemovalStaleDays.outlook_calendar",
      outlook_calendar_staleness_count, 1);
}

IN_PROC_BROWSER_TEST_P(NewTabPageUtilStalenessUpdateBrowserTest,
                       ShouldUpdateShortcutsStalenessWithNullTimestamp) {
  InitMockShortcutsPrefs();
  const bool is_null_timestamp = GetParam();
  if (is_null_timestamp) {
    GetProfile()->GetPrefs()->SetTime(
        ntp_prefs::kNtpLastShortcutsStalenessUpdate, Time());
  }

  const TimeDelta staleness_threshold =
      ntp_features::kShortcutsMinStalenessUpdateTimeInterval.Get();
  const TimeDelta time_delta = staleness_threshold + base::Seconds(1);

  FastForwardBy(time_delta);
  UpdateShortcutsStaleness(GetProfile());

  const Time updated_time = GetProfile()->GetPrefs()->GetTime(
      ntp_prefs::kNtpLastShortcutsStalenessUpdate);
  const int updated_count = GetProfile()->GetPrefs()->GetInteger(
      ntp_prefs::kNtpShortcutsStalenessCount);

  EXPECT_EQ(updated_time, Now());
  EXPECT_EQ(updated_count, is_null_timestamp ? 0 : 1);
}

IN_PROC_BROWSER_TEST_P(NewTabPageUtilStalenessUpdateBrowserTest,
                       ShouldUpdateShortcutsStalenessWithThreshold) {
  InitMockShortcutsPrefs();
  const bool is_above_update_threshold = GetParam();

  const TimeDelta staleness_threshold =
      ntp_features::kShortcutsMinStalenessUpdateTimeInterval.Get();
  const TimeDelta additional_time =
      is_above_update_threshold ? base::Seconds(1) : base::Seconds(-1);
  const TimeDelta time_delta = staleness_threshold + additional_time;
  const Time initial_time = GetProfile()->GetPrefs()->GetTime(
      ntp_prefs::kNtpLastShortcutsStalenessUpdate);

  FastForwardBy(time_delta);
  UpdateShortcutsStaleness(GetProfile());

  const Time updated_time = GetProfile()->GetPrefs()->GetTime(
      ntp_prefs::kNtpLastShortcutsStalenessUpdate);
  const int updated_count = GetProfile()->GetPrefs()->GetInteger(
      ntp_prefs::kNtpShortcutsStalenessCount);

  EXPECT_EQ(updated_time, is_above_update_threshold ? Now() : initial_time);
  EXPECT_EQ(updated_count, is_above_update_threshold ? 1 : 0);

  histogram_tester_.ExpectBucketCount(
      "NewTabPage.MostVisited.AutoRemovalSkipped",
      NtpShortcutsAutoRemovalReason::kStaleDaysCount,
      is_above_update_threshold ? 1 : 0);
}

IN_PROC_BROWSER_TEST_P(NewTabPageUtilStalenessUpdateBrowserTest,
                       ShouldUpdateShortcutsStalenessWithAutoRemovalDisabled) {
  InitMockShortcutsPrefs();
  const bool is_auto_removal_disabled = GetParam();
  GetProfile()->GetPrefs()->SetBoolean(
      ntp_prefs::kNtpShortcutsAutoRemovalDisabled, is_auto_removal_disabled);

  const TimeDelta staleness_threshold =
      ntp_features::kShortcutsMinStalenessUpdateTimeInterval.Get();
  const TimeDelta time_delta = staleness_threshold + base::Seconds(1);
  const Time initial_time = GetProfile()->GetPrefs()->GetTime(
      ntp_prefs::kNtpLastShortcutsStalenessUpdate);

  FastForwardBy(time_delta);
  UpdateShortcutsStaleness(GetProfile());

  const Time updated_time = GetProfile()->GetPrefs()->GetTime(
      ntp_prefs::kNtpLastShortcutsStalenessUpdate);
  const int updated_count = GetProfile()->GetPrefs()->GetInteger(
      ntp_prefs::kNtpShortcutsStalenessCount);

  EXPECT_EQ(updated_time, is_auto_removal_disabled ? initial_time : Now());
  EXPECT_EQ(updated_count, is_auto_removal_disabled ? 0 : 1);

  histogram_tester_.ExpectBucketCount(
      "NewTabPage.MostVisited.AutoRemovalSkipped",
      NtpShortcutsAutoRemovalReason::kDisabled,
      is_auto_removal_disabled ? 1 : 0);
}

IN_PROC_BROWSER_TEST_P(NewTabPageUtilStalenessUpdateBrowserTest,
                       ShouldUpdateShortcutsStalenessWithShortcutsHidden) {
  InitMockShortcutsPrefs();
  const bool are_shortcuts_hidden = GetParam();
  GetProfile()->GetPrefs()->SetBoolean(ntp_prefs::kNtpShortcutsVisible,
                                       !are_shortcuts_hidden);

  const TimeDelta staleness_threshold =
      ntp_features::kShortcutsMinStalenessUpdateTimeInterval.Get();
  const TimeDelta time_delta = staleness_threshold + base::Seconds(1);
  const Time initial_time = GetProfile()->GetPrefs()->GetTime(
      ntp_prefs::kNtpLastShortcutsStalenessUpdate);

  FastForwardBy(time_delta);
  UpdateShortcutsStaleness(GetProfile());

  const Time updated_time = GetProfile()->GetPrefs()->GetTime(
      ntp_prefs::kNtpLastShortcutsStalenessUpdate);
  const int updated_count = GetProfile()->GetPrefs()->GetInteger(
      ntp_prefs::kNtpShortcutsStalenessCount);

  EXPECT_EQ(updated_time, are_shortcuts_hidden ? initial_time : Now());
  EXPECT_EQ(updated_count, are_shortcuts_hidden ? 0 : 1);

  histogram_tester_.ExpectBucketCount(
      "NewTabPage.MostVisited.AutoRemovalSkipped",
      NtpShortcutsAutoRemovalReason::kNotVisible, are_shortcuts_hidden ? 1 : 0);
}

// TODO(b:514161985): Enable on Android once enterprise shortcuts are
// implemented there. The implementation is compiled out on Android and
// `IsEnterpriseShortcutsEnabled()` always returns false.
#if !BUILDFLAG(IS_ANDROID)
// Parameterized to test for shortcuts with managed preference.
IN_PROC_BROWSER_TEST_P(NewTabPageUtilStalenessUpdateBrowserTest,
                       ShouldUpdateShortcutsStalenessWithManagedPreference) {
  // Arrange.
  InitMockShortcutsPrefs();
  const bool is_managed_preference = GetParam();
  if (is_managed_preference) {
    SetNtpShortcutsPolicy(policy_provider(), "work name", "https://work.com/");
    GetProfile()->GetPrefs()->SetBoolean(
        ntp_prefs::kNtpEnterpriseShortcutsVisible, true);
  }

  const TimeDelta staleness_threshold =
      ntp_features::kShortcutsMinStalenessUpdateTimeInterval.Get();
  const TimeDelta time_delta = staleness_threshold + base::Seconds(1);

  // Act.
  FastForwardBy(time_delta);
  UpdateShortcutsStaleness(GetProfile());

  // Assert.
  histogram_tester_.ExpectBucketCount(
      "NewTabPage.MostVisited.AutoRemovalSkipped",
      NtpShortcutsAutoRemovalReason::kManagedPreference,
      is_managed_preference ? 1 : 0);
}
#endif  // !BUILDFLAG(IS_ANDROID)

// Parameterized to test for logging the shortcuts staleness count metric.
IN_PROC_BROWSER_TEST_P(NewTabPageUtilStalenessUpdateBrowserTest,
                       ShouldLogShortcutsStalenessCountMetric) {
  // Arrange.
  InitMockShortcutsPrefs();
  const bool is_above_staleness_count = GetParam();
  const int shortcuts_staleness_count = is_above_staleness_count ? 15 : 0;
  if (is_above_staleness_count) {
    GetProfile()->GetPrefs()->SetInteger(ntp_prefs::kNtpShortcutsStalenessCount,
                                         shortcuts_staleness_count);
  }

  const TimeDelta staleness_threshold =
      ntp_features::kShortcutsMinStalenessUpdateTimeInterval.Get();
  const TimeDelta time_delta = staleness_threshold + base::Seconds(1);

  // Act.
  FastForwardBy(time_delta);
  UpdateShortcutsStaleness(GetProfile());

  // Assert.
  EXPECT_EQ(GetProfile()->GetPrefs()->GetInteger(
                ntp_prefs::kNtpShortcutsStalenessCount),
            shortcuts_staleness_count + 1);

  histogram_tester_.ExpectUniqueSample(
      "NewTabPage.MostVisited.AutoRemovalStaleDays", shortcuts_staleness_count,
      1);
}

INSTANTIATE_TEST_SUITE_P(All, NewTabPageUtilBrowserTest, testing::Bool());

INSTANTIATE_TEST_SUITE_P(All,
                         NewTabPageUtilEnableFlagBrowserTest,
                         testing::Bool());

INSTANTIATE_TEST_SUITE_P(All,
                         NewTabPageUtilDisableFlagBrowserTest,
                         testing::Bool());

INSTANTIATE_TEST_SUITE_P(All,
                         NewTabPageUtilWidgetPlatformParamsDisabledBrowserTest,
                         testing::Bool());

INSTANTIATE_TEST_SUITE_P(All,
                         NewTabPageUtilFeatureOptimizationModuleRemovalTest,
                         testing::Bool());

INSTANTIATE_TEST_SUITE_P(All,
                         NewTabPageUtilStalenessUpdateBrowserTest,
                         testing::Bool());
