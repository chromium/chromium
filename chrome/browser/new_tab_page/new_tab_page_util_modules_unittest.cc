// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <string>

#include "base/hash/hash.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/launchpad/features.h"
#include "chrome/browser/new_tab_page/modules/modules_constants.h"
#include "chrome/browser/new_tab_page/new_tab_page_util.h"
#include "chrome/browser/new_tab_page/prefs/ntp_pref_names.h"
#include "chrome/browser/optimization_guide/optimization_guide_keyed_service.h"
#include "chrome/browser/optimization_guide/optimization_guide_keyed_service_factory.h"
#include "chrome/browser/personal_context/personal_context_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/signin/chrome_signin_client_factory.h"
#include "chrome/browser/signin/chrome_signin_client_test_util.h"
#include "chrome/browser/signin/identity_test_environment_profile_adaptor.h"
#include "chrome/browser/sync/sync_service_factory.h"
#include "chrome/common/pref_names.h"
#include "chrome/test/base/scoped_browser_locale.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "components/metrics/metrics_state_manager.h"
#include "components/metrics/test/test_enabled_state_provider.h"
#include "components/ntp_tiles/enterprise/enterprise_shortcuts_pref_names.h"
#if !BUILDFLAG(IS_ANDROID)
#include "components/ntp_tiles/enterprise/ntp_shortcuts_policy_handler.h"
#endif
#include "components/ntp_tiles/features.h"
#include "components/ntp_tiles/tile_type.h"
#include "components/optimization_guide/core/optimization_guide_logger.h"
#include "components/policy/core/common/policy_map.h"
#include "components/policy/core/common/schema.h"
#include "components/policy/policy_constants.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/pref_value_map.h"
#include "components/prefs/scoped_user_pref_update.h"
#include "components/search/ntp_features.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/sync/test/test_sync_service.h"
#include "components/sync_preferences/testing_pref_service_syncable.h"
#include "components/variations/service/test_variations_service.h"
#include "components/variations/service/variations_service.h"
#include "content/public/test/browser_task_environment.h"
#include "services/network/test/test_url_loader_factory.h"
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
// Sets the managed pref the NTPShortcuts policy maps to, running the real
// policy handler so the stored shape matches production.
void SetNtpShortcutsPolicy(sync_preferences::TestingPrefServiceSyncable* prefs,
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

  policy::NTPShortcutsPolicyHandler handler(
      policy::Schema::Wrap(policy::GetChromeSchemaData()));
  PrefValueMap translated;
  handler.ApplyPolicySettings(policies, &translated);
  const base::Value* value = nullptr;
  ASSERT_TRUE(translated.GetValue(
      ntp_tiles::prefs::kEnterpriseShortcutsPolicyList, &value));
  prefs->SetManagedPref(ntp_tiles::prefs::kEnterpriseShortcutsPolicyList,
                        value->Clone());
}
#endif  // !BUILDFLAG(IS_ANDROID)

}  // namespace

class NewTabPageUtilTest : public testing::Test,
                           public testing::WithParamInterface<bool> {
 public:
  NewTabPageUtilTest()
      : NewTabPageUtilTest(base::test::TaskEnvironment::TimeSource::DEFAULT) {}
  explicit NewTabPageUtilTest(
      base::test::TaskEnvironment::TimeSource time_source)
      : task_environment_(time_source) {}

  void SetUp() override {
    // LogModuleEnablement() records onto the logger singleton, whose
    // command-line latch predates this test in a batched process.
    OptimizationGuideLogger::GetInstance()
        ->OverrideCommandLineFlagEnabledForTesting(true);

    metrics_state_manager_ = metrics::MetricsStateManager::Create(
        local_state(), &metrics_enabled_state_provider_,
        /*backup_registry_key=*/std::wstring(),
        /*user_data_dir=*/base::FilePath(),
        metrics::StartupVisibility::kUnknown);
    variations_service_ = std::make_unique<variations::TestVariationsService>(
        local_state(), metrics_state_manager_.get());
    TestingBrowserProcess::GetGlobal()->SetVariationsService(
        variations_service_.get());

    TestingProfile::Builder builder;
    builder.AddTestingFactories(
        IdentityTestEnvironmentProfileAdaptor::
            GetIdentityTestEnvironmentFactoriesWithAppendedFactories(
                {TestingProfile::TestingFactory{
                     SyncServiceFactory::GetInstance(),
                     base::BindRepeating(&CreateTestSyncService)},
                 TestingProfile::TestingFactory{
                     ChromeSigninClientFactory::GetInstance(),
                     base::BindRepeating(&BuildChromeSigninClientWithURLLoader,
                                         &test_url_loader_factory_)},
                 TestingProfile::TestingFactory{
                     PersonalContextServiceFactory::GetInstance(),
                     PersonalContextServiceFactory::GetDefaultFactory()}}));
    profile_ = builder.Build();
    identity_test_env_adaptor_ =
        std::make_unique<IdentityTestEnvironmentProfileAdaptor>(profile_.get());
    identity_test_env()->SetTestURLLoaderFactory(&test_url_loader_factory_);

    if (GetParam()) {
      SetAccountsCookiesAndTokens({kSampleUserEmail});
    }
  }

  void TearDown() override {
    identity_test_env_adaptor_.reset();
    profile_.reset();
    TestingBrowserProcess::GetGlobal()->SetVariationsService(nullptr);
    variations_service_.reset();
    metrics_state_manager_.reset();
    OptimizationGuideLogger::GetInstance()
        ->OverrideCommandLineFlagEnabledForTesting(false);
  }

  Profile* GetProfile() { return profile_.get(); }

  PrefService* local_state() {
    return TestingBrowserProcess::GetGlobal()->local_state();
  }

  sync_preferences::TestingPrefServiceSyncable* prefs() {
    return profile_->GetTestingPrefService();
  }

  void SetAccountsCookiesAndTokens(const std::vector<std::string>& emails) {
    auto account_availability_options =
        identity_test_env()
            ->CreateAccountAvailabilityOptionsBuilder()
            .WithCookie();
    for (const auto& email : emails) {
      identity_test_env()->MakeAccountAvailable(
          account_availability_options.Build(email));
    }
  }

  void SetHistorySync(bool history_sync_enabled) {
    GetTestSyncService()->SetSignedIn(signin::ConsentLevel::kSignin);
    GetTestSyncService()->GetUserSettings()->SetSelectedType(
        syncer::UserSelectableType::kHistory, history_sync_enabled);
  }

  void CheckInternalsLog(std::string_view message) {
    auto* logger = OptimizationGuideLogger::GetInstance();
    EXPECT_THAT(logger->recent_log_messages_,
                testing::Contains(testing::Field(
                    &OptimizationGuideLogger::LogMessage::message,
                    testing::HasSubstr(message))));
  }

  base::test::ScopedFeatureList& features() { return features_; }

  signin::IdentityTestEnvironment* identity_test_env() {
    return identity_test_env_adaptor_->identity_test_env();
  }

  content::BrowserTaskEnvironment* task_environment() {
    return &task_environment_;
  }

 private:
  syncer::TestSyncService* GetTestSyncService() {
    return static_cast<syncer::TestSyncService*>(
        SyncServiceFactory::GetForProfile(GetProfile()));
  }

  base::test::ScopedFeatureList features_;
  content::BrowserTaskEnvironment task_environment_;
  network::TestURLLoaderFactory test_url_loader_factory_;
  metrics::TestEnabledStateProvider metrics_enabled_state_provider_{
      /*consent=*/false, /*enabled=*/false};
  std::unique_ptr<metrics::MetricsStateManager> metrics_state_manager_;
  std::unique_ptr<variations::TestVariationsService> variations_service_;
  std::unique_ptr<TestingProfile> profile_;
  std::unique_ptr<IdentityTestEnvironmentProfileAdaptor>
      identity_test_env_adaptor_;
};

class NewTabPageUtilEnableFlagTest : public NewTabPageUtilTest {
 public:
  NewTabPageUtilEnableFlagTest() {
    features().InitWithFeatures(
        {launchpad::features::kLaunchpad, ntp_features::kNtpChromeCartModule,
         ntp_features::kNtpDriveModule, ntp_features::kNtpCalendarModule,
         ntp_features::kNtpMicrosoftAuthenticationModule,
         ntp_features::kNtpOutlookCalendarModule,
         ntp_features::kNtpSharepointModule, ntp_features::kNtpWidgetPlatform},
        {});
  }
};

class NewTabPageUtilDisableFlagTest : public NewTabPageUtilTest {
 public:
  NewTabPageUtilDisableFlagTest() {
    features().InitWithFeatures(
        {},
        {ntp_features::kNtpChromeCartModule, ntp_features::kNtpDriveModule,
         ntp_features::kNtpCalendarModule,
         ntp_features::kNtpMicrosoftAuthenticationModule,
         ntp_features::kNtpOutlookCalendarModule,
         ntp_features::kNtpSharepointModule, ntp_features::kNtpWidgetPlatform});
  }
};

class NewTabPageUtilWidgetPlatformParamsDisabledTest
    : public NewTabPageUtilTest {
 public:
  NewTabPageUtilWidgetPlatformParamsDisabledTest() {
    features().InitWithFeaturesAndParameters(
        {{launchpad::features::kLaunchpad, {}},
         {ntp_features::kNtpWidgetPlatform,
          {{ntp_features::kNtpWidgetPlatformDriveParam.name, "false"},
           {ntp_features::kNtpWidgetPlatformConsumerDriveParam.name, "false"},
           {ntp_features::kNtpWidgetPlatformLaunchpadParam.name, "false"}}}},
        {});
  }
};

TEST_P(NewTabPageUtilTest, EnableCartByToT) {
  auto locale = std::make_unique<ScopedBrowserLocale>("en-US");
  g_browser_process->variations_service()->OverrideStoredPermanentCountry("us");
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)
  EXPECT_TRUE(IsCartModuleEnabled());
#else
  EXPECT_FALSE(IsCartModuleEnabled());
#endif
}

TEST_P(NewTabPageUtilTest, DisableCartByToT) {
  auto locale = std::make_unique<ScopedBrowserLocale>("en-US");
  g_browser_process->variations_service()->OverrideStoredPermanentCountry("ca");
  EXPECT_FALSE(IsCartModuleEnabled());
}

TEST_P(NewTabPageUtilEnableFlagTest, EnableCartByFlag) {
  EXPECT_TRUE(IsCartModuleEnabled());
}

TEST_P(NewTabPageUtilDisableFlagTest, DisableCartByFlag) {
  auto locale = std::make_unique<ScopedBrowserLocale>("en-US");
  g_browser_process->variations_service()->OverrideStoredPermanentCountry("us");
  EXPECT_FALSE(IsCartModuleEnabled());
}

TEST_P(NewTabPageUtilTest, EnableDriveByToT) {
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

TEST_P(NewTabPageUtilTest, Drive_HistorySyncDisabled) {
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

TEST_P(NewTabPageUtilEnableFlagTest, EnableDriveByFlag) {
  EXPECT_EQ(
      IsDriveModuleEnabledForProfile(/*is_managed_profile=*/true, GetProfile()),
      GetParam());
  CheckInternalsLog(std::string(ntp_features::kNtpDriveModule.name) +
                    (GetParam() ? " enabled: feature flag forced on"
                                : " disabled: not signed in"));
}

TEST_P(NewTabPageUtilDisableFlagTest, DisableDriveByFlag) {
  EXPECT_FALSE(IsDriveModuleEnabledForProfile(/*is_managed_profile=*/true,
                                              GetProfile()));
  CheckInternalsLog(std::string(ntp_features::kNtpDriveModule.name) +
                    " disabled: feature flag forced off");
}

TEST_P(NewTabPageUtilEnableFlagTest, DriveIsNotManaged) {
  EXPECT_FALSE(IsDriveModuleEnabledForProfile(/*is_managed_profile=*/false,
                                              GetProfile()));
  CheckInternalsLog(std::string(ntp_features::kNtpDriveModule.name) +
                    (GetParam() ? " disabled: account not managed"
                                : " disabled: not signed in"));
}

TEST_P(NewTabPageUtilTest, DisableDriveWidgetByToT) {
  EXPECT_FALSE(IsDriveWidgetEnabled());
  EXPECT_FALSE(IsDriveWidgetEnabledForProfile(/*is_managed_profile=*/true));
  EXPECT_FALSE(IsDriveWidgetEnabledForProfile(/*is_managed_profile=*/false));
  CheckInternalsLog(std::string(ntp_features::kNtpWidgetPlatform.name) +
                    " disabled: default feature flag value");
}

TEST_P(NewTabPageUtilEnableFlagTest, EnableDriveWidgetByFlag) {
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

TEST_P(NewTabPageUtilDisableFlagTest, DisableDriveWidgetByFlag) {
  EXPECT_FALSE(IsDriveWidgetEnabled());
  EXPECT_FALSE(IsDriveWidgetEnabledForProfile(/*is_managed_profile=*/true));
  EXPECT_FALSE(IsDriveWidgetEnabledForProfile(/*is_managed_profile=*/false));
  CheckInternalsLog(std::string(ntp_features::kNtpWidgetPlatform.name) +
                    " disabled: feature flag forced off");
}

TEST_P(NewTabPageUtilWidgetPlatformParamsDisabledTest,
       DisableDriveWidgetWhenParamDisabled) {
  EXPECT_FALSE(IsDriveWidgetEnabled());
  EXPECT_FALSE(IsDriveWidgetEnabledForProfile(/*is_managed_profile=*/true));
  EXPECT_FALSE(IsDriveWidgetEnabledForProfile(/*is_managed_profile=*/false));
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
  CheckInternalsLog(
      std::string(ntp_features::kNtpWidgetPlatformDriveParam.name) +
      " disabled: param disabled");
  CheckInternalsLog(
      std::string(ntp_features::kNtpWidgetPlatformConsumerDriveParam.name) +
      " disabled: param disabled");
#else
  CheckInternalsLog(
      std::string(ntp_features::kNtpWidgetPlatformDriveParam.name) +
      " disabled: unsupported os");
#endif
}

TEST_P(NewTabPageUtilEnableFlagTest,
       DriveWidgetEnabledForBothProfilesByDefault) {
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
  EXPECT_TRUE(IsDriveWidgetEnabledForProfile(/*is_managed_profile=*/true));
  EXPECT_TRUE(IsDriveWidgetEnabledForProfile(/*is_managed_profile=*/false));
#else
  EXPECT_FALSE(IsDriveWidgetEnabledForProfile(/*is_managed_profile=*/true));
  EXPECT_FALSE(IsDriveWidgetEnabledForProfile(/*is_managed_profile=*/false));
#endif
}

TEST_P(NewTabPageUtilTest,
       DriveWidgetEnabledOnlyForManagedProfileWhenConsumerDriveParamDisabled) {
  base::test::ScopedFeatureList scoped_features;
  scoped_features.InitAndEnableFeatureWithParameters(
      ntp_features::kNtpWidgetPlatform,
      {{ntp_features::kNtpWidgetPlatformConsumerDriveParam.name, "false"}});
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
  EXPECT_TRUE(IsDriveWidgetEnabled());
  EXPECT_TRUE(IsDriveWidgetEnabledForProfile(/*is_managed_profile=*/true));
  EXPECT_FALSE(IsDriveWidgetEnabledForProfile(/*is_managed_profile=*/false));
  CheckInternalsLog(
      std::string(ntp_features::kNtpWidgetPlatformConsumerDriveParam.name) +
      " disabled: param disabled");
#else
  EXPECT_FALSE(IsDriveWidgetEnabled());
  EXPECT_FALSE(IsDriveWidgetEnabledForProfile(/*is_managed_profile=*/true));
  EXPECT_FALSE(IsDriveWidgetEnabledForProfile(/*is_managed_profile=*/false));
  CheckInternalsLog(
      std::string(ntp_features::kNtpWidgetPlatformDriveParam.name) +
      " disabled: unsupported os");
#endif
}

TEST_P(NewTabPageUtilTest,
       DriveWidgetEnabledOnlyForUnmanagedProfileWhenDriveParamDisabled) {
  base::test::ScopedFeatureList scoped_features;
  scoped_features.InitAndEnableFeatureWithParameters(
      ntp_features::kNtpWidgetPlatform,
      {{ntp_features::kNtpWidgetPlatformDriveParam.name, "false"}});
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
  EXPECT_TRUE(IsDriveWidgetEnabled());
  EXPECT_TRUE(IsDriveWidgetEnabledForProfile(/*is_managed_profile=*/false));
  EXPECT_FALSE(IsDriveWidgetEnabledForProfile(/*is_managed_profile=*/true));
  CheckInternalsLog(
      std::string(ntp_features::kNtpWidgetPlatformDriveParam.name) +
      " disabled: param disabled");
#else
  EXPECT_FALSE(IsDriveWidgetEnabled());
  EXPECT_FALSE(IsDriveWidgetEnabledForProfile(/*is_managed_profile=*/false));
  EXPECT_FALSE(IsDriveWidgetEnabledForProfile(/*is_managed_profile=*/true));
  CheckInternalsLog(
      std::string(ntp_features::kNtpWidgetPlatformDriveParam.name) +
      " disabled: unsupported os");
#endif
}

TEST_P(NewTabPageUtilEnableFlagTest, EnableGoogleCalendarByFlag) {
  EXPECT_EQ(
      IsGoogleCalendarModuleEnabled(/*is_managed_profile=*/true, GetProfile()),
      GetParam());
  CheckInternalsLog(std::string(ntp_features::kNtpCalendarModule.name) +
                    (GetParam() ? " enabled: feature flag forced on"
                                : " disabled: not signed in"));
}

TEST_P(NewTabPageUtilDisableFlagTest, DisableGoogleCalendarByFlag) {
  EXPECT_FALSE(
      IsGoogleCalendarModuleEnabled(/*is_managed_profile=*/true, GetProfile()));
  CheckInternalsLog(std::string(ntp_features::kNtpCalendarModule.name) +
                    (GetParam() ? " disabled: feature flag forced off"
                                : " disabled: not signed in"));
}

TEST_P(NewTabPageUtilEnableFlagTest, GoogleCalendarIsNotManaged) {
  EXPECT_FALSE(IsGoogleCalendarModuleEnabled(/*is_managed_profile=*/false,
                                             GetProfile()));
  CheckInternalsLog(std::string(ntp_features::kNtpCalendarModule.name) +
                    (GetParam() ? " disabled: account not managed"
                                : " disabled: not signed in"));
}

TEST_P(NewTabPageUtilTest, DisableLaunchpadWidgetByToT) {
  EXPECT_FALSE(
      IsLaunchpadWidgetEnabled(/*is_managed_profile=*/false, GetProfile()));
  CheckInternalsLog(
      GetParam()
          ? std::string(ntp_features::kNtpWidgetPlatform.name) +
                " disabled: default feature flag value"
          : std::string(ntp_features::kNtpWidgetPlatformLaunchpadParam.name) +
                " disabled: not signed in");
}

TEST_P(NewTabPageUtilEnableFlagTest, EnableLaunchpadWidgetByFlag) {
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

TEST_P(NewTabPageUtilDisableFlagTest, DisableLaunchpadWidgetByFlag) {
  EXPECT_FALSE(
      IsLaunchpadWidgetEnabled(/*is_managed_profile=*/false, GetProfile()));
  CheckInternalsLog(
      GetParam()
          ? std::string(ntp_features::kNtpWidgetPlatform.name) +
                " disabled: feature flag forced off"
          : std::string(ntp_features::kNtpWidgetPlatformLaunchpadParam.name) +
                " disabled: not signed in");
}

TEST_P(NewTabPageUtilWidgetPlatformParamsDisabledTest,
       DisableLaunchpadWidgetWhenParamDisabled) {
  EXPECT_FALSE(
      IsLaunchpadWidgetEnabled(/*is_managed_profile=*/false, GetProfile()));
  CheckInternalsLog(
      std::string(ntp_features::kNtpWidgetPlatformLaunchpadParam.name) +
      (GetParam() ? " disabled: param disabled" : " disabled: not signed in"));
}

TEST_P(NewTabPageUtilEnableFlagTest, LaunchpadWidgetIsManaged) {
  EXPECT_FALSE(
      IsLaunchpadWidgetEnabled(/*is_managed_profile=*/true, GetProfile()));
  CheckInternalsLog(
      std::string(ntp_features::kNtpWidgetPlatformLaunchpadParam.name) +
      (GetParam() ? " disabled: managed account" : " disabled: not signed in"));
}

// TODO(b:502297163): Enable on Android once the NTPSharepointCardVisible
// policy is supported there. The policy is not generated for Android.
#if !BUILDFLAG(IS_ANDROID)
TEST_P(NewTabPageUtilEnableFlagTest, EnableMicrosoftFilesByFlag) {
  prefs()->SetManagedPref(prefs::kNtpSharepointModuleVisible,
                          base::Value(true));
  EXPECT_TRUE(IsMicrosoftFilesModuleEnabledForProfile(GetProfile()));
  CheckInternalsLog(std::string(ntp_features::kNtpSharepointModule.name) +
                    " enabled: feature flag forced on");
}

TEST_P(NewTabPageUtilDisableFlagTest, DisableMicrosoftFilesByFlag) {
  prefs()->SetManagedPref(prefs::kNtpSharepointModuleVisible,
                          base::Value(true));
  EXPECT_FALSE(IsMicrosoftFilesModuleEnabledForProfile(GetProfile()));
  CheckInternalsLog(std::string(ntp_features::kNtpSharepointModule.name) +
                    " disabled: feature flag forced off");
}
#endif  // !BUILDFLAG(IS_ANDROID)

TEST_P(NewTabPageUtilEnableFlagTest, MicrosoftFilesPolicyDisabled) {
  EXPECT_FALSE(IsMicrosoftFilesModuleEnabledForProfile(GetProfile()));
  CheckInternalsLog(std::string(ntp_features::kNtpSharepointModule.name) +
                    " disabled: disabled by policy");
}

// TODO(b:502297163): Enable on Android once the NTPOutlookCardVisible policy
// is supported there. The policy is not generated for Android.
#if !BUILDFLAG(IS_ANDROID)
TEST_P(NewTabPageUtilEnableFlagTest, EnableOutlookCalendarByFlag) {
  prefs()->SetManagedPref(prefs::kNtpOutlookModuleVisible, base::Value(true));
  EXPECT_TRUE(IsOutlookCalendarModuleEnabledForProfile(GetProfile()));
  CheckInternalsLog(std::string(ntp_features::kNtpOutlookCalendarModule.name) +
                    " enabled: feature flag forced on");
}

TEST_P(NewTabPageUtilDisableFlagTest, DisableOutlookCalendarByFlag) {
  prefs()->SetManagedPref(prefs::kNtpOutlookModuleVisible, base::Value(true));
  EXPECT_FALSE(IsOutlookCalendarModuleEnabledForProfile(GetProfile()));
  CheckInternalsLog(std::string(ntp_features::kNtpOutlookCalendarModule.name) +
                    " disabled: feature flag forced off");
}
#endif  // !BUILDFLAG(IS_ANDROID)

TEST_P(NewTabPageUtilEnableFlagTest, OutlookCalendarPolicyDisabled) {
  EXPECT_FALSE(IsOutlookCalendarModuleEnabledForProfile(GetProfile()));
  CheckInternalsLog(std::string(ntp_features::kNtpOutlookCalendarModule.name) +
                    " disabled: disabled by policy");
}

// TODO(b:514161985): Enable on Android once enterprise shortcuts are
// implemented there. The implementation is compiled out on Android and
// `IsEnterpriseShortcutsEnabled()` always returns false.
#if !BUILDFLAG(IS_ANDROID)
class NewTabPageUtilTileTypesEnterpriseShortcutsTest
    : public NewTabPageUtilTest {
 public:
  NewTabPageUtilTileTypesEnterpriseShortcutsTest() = default;
};

TEST_P(NewTabPageUtilTileTypesEnterpriseShortcutsTest, GetEnabledTileTypes) {
  // By default, personal shortcuts are visible (Custom Links).
  EXPECT_EQ(GetEnabledTileTypes(GetProfile()),
            std::set<ntp_tiles::TileType>({ntp_tiles::TileType::kCustomLinks}));

  // Set enterprise shortcuts policy.
  SetNtpShortcutsPolicy(prefs(), "work name", "https://work.com/");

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
  prefs()->RemoveManagedPref(ntp_tiles::prefs::kEnterpriseShortcutsPolicyList);
  EXPECT_EQ(GetEnabledTileTypes(GetProfile()),
            std::set<ntp_tiles::TileType>({ntp_tiles::TileType::kCustomLinks}));
}

INSTANTIATE_TEST_SUITE_P(All,
                         NewTabPageUtilTileTypesEnterpriseShortcutsTest,
                         testing::Bool());
#endif  // !BUILDFLAG(IS_ANDROID)

class NewTabPageUtilFeatureOptimizationModuleRemovalTest
    : public NewTabPageUtilTest {
 public:
  NewTabPageUtilFeatureOptimizationModuleRemovalTest() {
    features().InitWithFeatures(
        {ntp_features::kNtpFeatureOptimizationModuleRemoval}, {});
  }
};

TEST_P(NewTabPageUtilFeatureOptimizationModuleRemovalTest,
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

TEST_P(NewTabPageUtilFeatureOptimizationModuleRemovalTest,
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

class NewTabPageUtilStalenessUpdateTest : public NewTabPageUtilTest {
 public:
  // MOCK_TIME installs its clock overrides before any ThreadPool thread
  // exists, unlike a ScopedTimeClockOverrides created in SetUp(), which races
  // with running threads under TSan.
  NewTabPageUtilStalenessUpdateTest()
      : NewTabPageUtilTest(base::test::TaskEnvironment::TimeSource::MOCK_TIME) {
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
  void FastForwardBy(TimeDelta time_delta) {
    task_environment()->AdvanceClock(time_delta);
  }

  std::vector<std::string> GetModules() { return loaded_modules; }

  static Time Now() { return Time::Now(); }

 protected:
  base::HistogramTester histogram_tester_;

 private:
  std::vector<std::string> loaded_modules;
};

// Parameterized to test for null timestamp and non-null timestamp.
TEST_P(NewTabPageUtilStalenessUpdateTest,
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
TEST_P(NewTabPageUtilStalenessUpdateTest,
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
TEST_P(NewTabPageUtilStalenessUpdateTest,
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
TEST_P(NewTabPageUtilStalenessUpdateTest,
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
TEST_P(NewTabPageUtilStalenessUpdateTest,
       ShouldUpdateModuleStalenessWithManagedPreference) {
  // Arrange.
  InitMockPrefs();
  InitMockModules();
  const bool is_managed_preference = GetParam();
  if (is_managed_preference) {
    prefs()->SetManagedPref(prefs::kNtpModulesVisible, base::Value(true));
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
TEST_P(NewTabPageUtilStalenessUpdateTest, ShouldLogModuleStalenessCountMetric) {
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

TEST_P(NewTabPageUtilStalenessUpdateTest,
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

TEST_P(NewTabPageUtilStalenessUpdateTest,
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

TEST_P(NewTabPageUtilStalenessUpdateTest,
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

TEST_P(NewTabPageUtilStalenessUpdateTest,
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
TEST_P(NewTabPageUtilStalenessUpdateTest,
       ShouldUpdateShortcutsStalenessWithManagedPreference) {
  // Arrange.
  InitMockShortcutsPrefs();
  const bool is_managed_preference = GetParam();
  if (is_managed_preference) {
    SetNtpShortcutsPolicy(prefs(), "work name", "https://work.com/");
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
TEST_P(NewTabPageUtilStalenessUpdateTest,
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

INSTANTIATE_TEST_SUITE_P(All, NewTabPageUtilTest, testing::Bool());

INSTANTIATE_TEST_SUITE_P(All, NewTabPageUtilEnableFlagTest, testing::Bool());

INSTANTIATE_TEST_SUITE_P(All, NewTabPageUtilDisableFlagTest, testing::Bool());

INSTANTIATE_TEST_SUITE_P(All,
                         NewTabPageUtilWidgetPlatformParamsDisabledTest,
                         testing::Bool());

INSTANTIATE_TEST_SUITE_P(All,
                         NewTabPageUtilFeatureOptimizationModuleRemovalTest,
                         testing::Bool());

INSTANTIATE_TEST_SUITE_P(All,
                         NewTabPageUtilStalenessUpdateTest,
                         testing::Bool());
