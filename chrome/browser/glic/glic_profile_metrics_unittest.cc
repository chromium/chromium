// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/glic_profile_metrics.h"

#include <cstddef>
#include <memory>
#include <string>
#include <utility>

#include "base/memory/raw_ptr.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/metrics/user_action_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/content_settings/host_content_settings_map_factory.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/glic_pref_names_internal.h"
#include "chrome/browser/glic/host/context/glic_focused_tab_manager.h"
#include "chrome/browser/glic/host/context/glic_tab_data.h"
#include "chrome/browser/glic/host/glic.mojom.h"
#include "chrome/browser/glic/host/glic_features.mojom-features.h"
#include "chrome/browser/glic/host/glic_features.mojom.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_keyed_service.h"
#include "chrome/browser/glic/public/glic_provider.h"
#include "chrome/browser/glic/public/glic_provider_spec.h"
#include "chrome/browser/glic/public/provider_features.h"
#include "chrome/browser/glic/selection/inline_cue_blocklist_utils.h"
#include "chrome/browser/glic/service/glic_onboarding_status.h"
#include "chrome/browser/glic/service/metrics/metrics_types.h"
#include "chrome/browser/glic/test_support/glic_test_environment.h"
#include "chrome/browser/glic/test_support/glic_test_util.h"
#include "chrome/browser/glic/test_support/scoped_glic_provider_override.h"
#include "chrome/browser/global_features.h"
#include "chrome/browser/status_icons/status_icon.h"
#include "chrome/browser/status_icons/status_icon_menu_model.h"
#include "chrome/browser/status_icons/status_tray.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/base/testing_profile_manager.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/content_settings/core/common/content_settings.h"
#include "components/content_settings/core/common/content_settings_types.h"
#include "components/optimization_guide/core/feature_registry/feature_registration.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/testing_pref_service.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/startup_metric_utils/browser/startup_metric_utils.h"
#include "components/ukm/test_ukm_recorder.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_renderer_host.h"
#include "services/metrics/public/cpp/ukm_builders.h"
#include "services/metrics/public/cpp/ukm_recorder.h"
#include "services/metrics/public/cpp/ukm_source_id.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/accelerators/accelerator.h"
#include "ui/base/accelerators/command.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/ash/test/glic_user_session_test_helper.h"
#include "chromeos/ash/components/network/network_handler_test_helper.h"
#endif  // BUILDFLAG(IS_CHROMEOS)

namespace glic {
namespace {

class TestEnablingDelegate : public GlicEnablingDelegate {
 public:
  TestEnablingDelegate(std::string country_code, std::string locale)
      : country_code_(std::move(country_code)), locale_(std::move(locale)) {}

  std::string GetPermanentCountryCode() const override { return country_code_; }
  std::string GetSessionCountryCode() const override { return country_code_; }
  std::string GetLocale() const override { return locale_; }

 private:
  std::string country_code_;
  std::string locale_;
};

class MockStatusIcon : public StatusIcon {
 public:
  explicit MockStatusIcon(const std::u16string& tool_tip)
      : tool_tip_(tool_tip) {}
  void SetImage(const gfx::ImageSkia& image) override {}
  void SetToolTip(const std::u16string& tool_tip) override {
    tool_tip_ = tool_tip;
  }
  void DisplayBalloon(const gfx::ImageSkia& icon,
                      const std::u16string& title,
                      const std::u16string& contents,
                      const message_center::NotifierId& notifier_id) override {}
  void UpdatePlatformContextMenu(StatusIconMenuModel* menu) override {
    menu_item_ = menu;
  }
  const std::u16string& tool_tip() const { return tool_tip_; }
  StatusIconMenuModel* menu_item() const { return menu_item_; }

 private:
  raw_ptr<StatusIconMenuModel> menu_item_ = nullptr;
  std::u16string tool_tip_;
};

class MockStatusTray : public StatusTray {
 public:
  std::unique_ptr<StatusIcon> CreatePlatformStatusIcon(
      StatusIconType type,
      const gfx::ImageSkia& image,
      const std::u16string& tool_tip) override {
    return std::make_unique<MockStatusIcon>(tool_tip);
  }

  const StatusIcons& GetStatusIconsForTest() const { return status_icons(); }
};

class GlicProfileMetricsTestBase : public testing::Test {
 public:
  GlicProfileMetricsTestBase()
      : task_environment_(base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}

  void SetUp() override {
    startup_metric_utils::GetBrowser().ResetSessionForTesting();
    TestingBrowserProcess::GetGlobal()->SetStatusTray(
        std::make_unique<MockStatusTray>());
    raw_ptr<TestingProfileManager> testing_profile_manager =
        TestingBrowserProcess::GetGlobal()->SetUpGlobalFeaturesForTesting(
            /*profile_manager=*/true);
#if BUILDFLAG(IS_CHROMEOS)
    glic_user_session_test_helper_.PreProfileSetUp(
        testing_profile_manager->profile_manager());
    startup_metric_utils::GetBrowser().RecordWebContentsStartTime(
        base::TimeTicks::Now());
#endif  // BUILDFLAG(IS_CHROMEOS)

    profile_ = testing_profile_manager->CreateTestingProfile("profile");
  }

  void TearDown() override {
    // The order of some of these operations is important to avoid
    // dangling pointer crashes.
    profile_ = nullptr;

    TestingBrowserProcess::GetGlobal()->TearDownGlobalFeaturesForTesting();

#if BUILDFLAG(IS_CHROMEOS)
    glic_user_session_test_helper_.PostProfileTearDown();
#endif  // BUILDFLAG(IS_CHROMEOS)
  }

  void ExpectEntryPointImpressionLogged(
      EntryPointStatus entry_point_impression) {
    task_environment_.FastForwardBy(base::Minutes(16));
    histogram_tester_.ExpectUniqueSample("Glic.EntryPoint.Status",
                                         entry_point_impression,
                                         /*expected_count=*/1);
  }

 protected:
  TestingPrefServiceSimple* local_state() {
    return TestingBrowserProcess::GetGlobal()->GetTestingLocalState();
  }

  content::BrowserTaskEnvironment& task_environment() {
    return task_environment_;
  }

  base::HistogramTester& histogram_tester() { return histogram_tester_; }

  base::UserActionTester& user_action_tester() { return user_action_tester_; }

  ukm::TestAutoSetUkmRecorder& ukm_tester() { return ukm_tester_; }

  ProfileManager* profile_manager() {
    return TestingBrowserProcess::GetGlobal()->profile_manager();
  }

  Profile* profile() { return profile_.get(); }

 private:
  content::BrowserTaskEnvironment task_environment_;
#if BUILDFLAG(IS_CHROMEOS)
  ash::NetworkHandlerTestHelper network_handler_test_helper_;
#endif  // BUILDFLAG(IS_CHROMEOS)

  content::RenderViewHostTestEnabler enabler_;

  base::HistogramTester histogram_tester_;
  base::UserActionTester user_action_tester_;
  ukm::TestAutoSetUkmRecorder ukm_tester_;

#if BUILDFLAG(IS_CHROMEOS)
  // This test needs to run in user session, so set it up for ChromeOS cases.
  ash::GlicUserSessionTestHelper glic_user_session_test_helper_;
#endif  // BUILDFLAG(IS_CHROMEOS)

  signin::IdentityTestEnvironment identity_env_;
  raw_ptr<TestingProfile> profile_ = nullptr;
};

class GlicProfileMetricsTest : public GlicProfileMetricsTestBase {
 public:
  void SetUp() override {
    scoped_feature_list_.InitAndEnableFeature(features::kGlicCaptureRegion);
    GlicProfileMetricsTestBase::SetUp();

    enabling_ = GlicEnabling::CreateForTesting(
        profile(), &profile_manager()->GetProfileAttributesStorage());
    metrics_ = std::make_unique<GlicProfileMetrics>(profile(), enabling_.get());
  }

  void TearDown() override {
    metrics_.reset();
    enabling_.reset();
    GlicProfileMetricsTestBase::TearDown();
  }

  GlicProfileMetrics* metrics() { return metrics_.get(); }
  GlicEnabling* enabling() { return enabling_.get(); }

 protected:
  base::test::ScopedFeatureList scoped_feature_list_;
  std::unique_ptr<GlicEnabling> enabling_;
  std::unique_ptr<GlicProfileMetrics> metrics_;
};

TEST_F(GlicProfileMetricsTest, RecordGlicProfilePreferences) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      features::kGlicSelectionPrompt,
      {{features::kGlicSelectionDefaultBlockedSitesParam,
        "https://default-blocked-1.com,https://default-blocked-2.com"}});

  // Set up preferences to true.
  profile()->GetPrefs()->SetBoolean(prefs::kGlicPinnedToTabstrip, true);
  local_state()->SetBoolean(prefs::kGlicLauncherEnabled, true);
  profile()->GetPrefs()->SetBoolean(
      prefs::kGlicKeepSidepanelOpenOnNewTabsEnabled, true);
  profile()->GetPrefs()->SetBoolean(prefs::kGlicGeolocationEnabled, true);
  profile()->GetPrefs()->SetBoolean(prefs::kGlicMicrophoneEnabled, true);
  profile()->GetPrefs()->SetBoolean(prefs::kGlicDefaultTabContextEnabled, true);
  profile()->GetPrefs()->SetBoolean(prefs::kGlicShakeTriggerEnabled, true);
  enabling()->SetUserEnabledActuationOnWeb(true);

  metrics()->RecordGlicProfilePreferences();

  // Only true should be recorded.
  histogram_tester().ExpectUniqueSample("Glic.Preferences.PinnedToTabstrip",
                                        true, 1);
  histogram_tester().ExpectUniqueSample("Glic.Preferences.LauncherEnabled",
                                        true, 1);
  histogram_tester().ExpectUniqueSample(
      "Glic.Preferences.KeepSidepanelOpenOnNewTabsEnabled", true, 1);
  histogram_tester().ExpectUniqueSample("Glic.Preferences.GeolocationEnabled",
                                        true, 1);
  histogram_tester().ExpectUniqueSample("Glic.Preferences.MicrophoneEnabled",
                                        true, 1);
  histogram_tester().ExpectUniqueSample(
      "Glic.Preferences.DefaultTabContextEnabled", true, 1);
  histogram_tester().ExpectUniqueSample("Glic.Preferences.ShakeTriggerEnabled",
                                        true, 1);
  histogram_tester().ExpectUniqueSample("Glic.Preferences.ActuationOnWeb", true,
                                        1);
#if !BUILDFLAG(IS_ANDROID)
  histogram_tester().ExpectUniqueSample("Glic.Selection.InlineCueMenuEnabled",
                                        true, 1);
  histogram_tester().ExpectUniqueSample("Glic.Selection.SiteExceptionsCount", 0,
                                        1);
  histogram_tester().ExpectUniqueSample(
      "Glic.Selection.RemovedDefaultBlockedSitesCount", 0, 1);
#endif  // !BUILDFLAG(IS_ANDROID)

  // Set up preferences to false.
  profile()->GetPrefs()->SetBoolean(prefs::kGlicPinnedToTabstrip, false);
  local_state()->SetBoolean(prefs::kGlicLauncherEnabled, false);
  profile()->GetPrefs()->SetBoolean(
      prefs::kGlicKeepSidepanelOpenOnNewTabsEnabled, false);
  profile()->GetPrefs()->SetBoolean(prefs::kGlicGeolocationEnabled, false);
  profile()->GetPrefs()->SetBoolean(prefs::kGlicMicrophoneEnabled, false);
  profile()->GetPrefs()->SetBoolean(prefs::kGlicDefaultTabContextEnabled,
                                    false);
  profile()->GetPrefs()->SetBoolean(prefs::kGlicShakeTriggerEnabled, false);
  enabling()->SetUserEnabledActuationOnWeb(false);

#if !BUILDFLAG(IS_ANDROID)
  HostContentSettingsMap* settings_map =
      HostContentSettingsMapFactory::GetForProfile(profile());
  settings_map->SetDefaultContentSetting(ContentSettingsType::INLINE_CUE_MENU,
                                         CONTENT_SETTING_BLOCK);
  settings_map->SetContentSettingDefaultScope(
      GURL("https://example1.com"), GURL("https://example1.com"),
      ContentSettingsType::INLINE_CUE_MENU, CONTENT_SETTING_BLOCK);
  settings_map->SetContentSettingDefaultScope(
      GURL("https://example2.com"), GURL("https://example2.com"),
      ContentSettingsType::INLINE_CUE_MENU, CONTENT_SETTING_BLOCK);
  EXPECT_TRUE(UnblockDefaultSiteForInlineCue(profile(),
                                             "https://default-blocked-1.com"));
  EXPECT_TRUE(UnblockDefaultSiteForInlineCue(profile(),
                                             "https://default-blocked-2.com"));
#endif  // !BUILDFLAG(IS_ANDROID)

  metrics()->RecordGlicProfilePreferences();

  // Both true and false should be recorded once.
  histogram_tester().ExpectBucketCount("Glic.Preferences.PinnedToTabstrip",
                                       true, 1);
  histogram_tester().ExpectBucketCount("Glic.Preferences.PinnedToTabstrip",
                                       false, 1);

  histogram_tester().ExpectBucketCount("Glic.Preferences.LauncherEnabled", true,
                                       1);
  histogram_tester().ExpectBucketCount("Glic.Preferences.LauncherEnabled",
                                       false, 1);

  histogram_tester().ExpectBucketCount(
      "Glic.Preferences.KeepSidepanelOpenOnNewTabsEnabled", true, 1);
  histogram_tester().ExpectBucketCount(
      "Glic.Preferences.KeepSidepanelOpenOnNewTabsEnabled", false, 1);

  histogram_tester().ExpectBucketCount("Glic.Preferences.GeolocationEnabled",
                                       true, 1);
  histogram_tester().ExpectBucketCount("Glic.Preferences.GeolocationEnabled",
                                       false, 1);

  histogram_tester().ExpectBucketCount("Glic.Preferences.MicrophoneEnabled",
                                       true, 1);
  histogram_tester().ExpectBucketCount("Glic.Preferences.MicrophoneEnabled",
                                       false, 1);

  histogram_tester().ExpectBucketCount(
      "Glic.Preferences.DefaultTabContextEnabled", true, 1);
  histogram_tester().ExpectBucketCount(
      "Glic.Preferences.DefaultTabContextEnabled", false, 1);

  histogram_tester().ExpectBucketCount("Glic.Preferences.ShakeTriggerEnabled",
                                       true, 1);
  histogram_tester().ExpectBucketCount("Glic.Preferences.ShakeTriggerEnabled",
                                       false, 1);

  histogram_tester().ExpectBucketCount("Glic.Preferences.ActuationOnWeb", true,
                                       1);
  histogram_tester().ExpectBucketCount("Glic.Preferences.ActuationOnWeb", false,
                                       1);

#if !BUILDFLAG(IS_ANDROID)
  histogram_tester().ExpectBucketCount("Glic.Selection.InlineCueMenuEnabled",
                                       true, 1);
  histogram_tester().ExpectBucketCount("Glic.Selection.InlineCueMenuEnabled",
                                       false, 1);

  histogram_tester().ExpectBucketCount("Glic.Selection.SiteExceptionsCount", 2,
                                       1);
  histogram_tester().ExpectBucketCount("Glic.Selection.SiteExceptionsCount", 0,
                                       1);

  histogram_tester().ExpectBucketCount(
      "Glic.Selection.RemovedDefaultBlockedSitesCount", 2, 1);
  histogram_tester().ExpectBucketCount(
      "Glic.Selection.RemovedDefaultBlockedSitesCount", 0, 1);
#endif  // !BUILDFLAG(IS_ANDROID)
}

TEST_F(GlicProfileMetricsTest, OnInvokeUpdatesOnboarding) {
  const ukm::SourceId source_id =
      ukm::ConvertToSourceId(1234, ukm::SourceIdType::NAVIGATION_ID);

  metrics()->OnInvoke(mojom::InvocationSource::kOsButton, source_id);

  EXPECT_FALSE(
      profile()->GetPrefs()->GetTime(prefs::kGlicLastInvokedTime).is_null());
  histogram_tester().ExpectUniqueSample("Glic.Onboarding.Invoked.Status",
                                        OnboardingStatus::kNoInteraction, 1);
  auto entries =
      ukm_tester().GetEntriesByName(ukm::builders::Glic_Onboarding::kEntryName);
  ASSERT_EQ(entries.size(), 1u);
  EXPECT_EQ(entries[0]->source_id, source_id);
  ukm_tester().ExpectEntryMetric(
      entries[0], ukm::builders::Glic_Onboarding::kFunnelStepName,
      static_cast<int64_t>(OnboardingFunnelStep::kNewUserOpen));
  ukm_tester().ExpectEntryMetric(
      entries[0], ukm::builders::Glic_Onboarding::kInvocationSourceName,
      static_cast<int64_t>(mojom::InvocationSource::kOsButton));
}

TEST_F(GlicProfileMetricsTest, OnFreOptInShownRecordsOnboardingFunnelStep) {
  const ukm::SourceId source_id =
      ukm::ConvertToSourceId(1234, ukm::SourceIdType::NAVIGATION_ID);

  metrics()->OnFreOptInShown(source_id);

  auto entries =
      ukm_tester().GetEntriesByName(ukm::builders::Glic_Onboarding::kEntryName);
  ASSERT_EQ(entries.size(), 1u);
  EXPECT_EQ(entries[0]->source_id, source_id);
  ukm_tester().ExpectEntryMetric(
      entries[0], ukm::builders::Glic_Onboarding::kFunnelStepName,
      static_cast<int64_t>(OnboardingFunnelStep::kFreOptInShown));
}

TEST_F(GlicProfileMetricsTest, OnUserInputSubmittedUpdatesOnboarding) {
  const ukm::SourceId source_id =
      ukm::ConvertToSourceId(1234, ukm::SourceIdType::NAVIGATION_ID);

  metrics()->OnUserInputSubmitted(source_id);

  EXPECT_FALSE(
      profile()->GetPrefs()->GetTime(prefs::kGlicLastPromptTime).is_null());
  histogram_tester().ExpectUniqueSample(
      "Glic.Onboarding.PromptSubmitted.Status",
      OnboardingStatus::kNoInteraction, 1);
  auto entries =
      ukm_tester().GetEntriesByName(ukm::builders::Glic_Onboarding::kEntryName);
  ASSERT_EQ(entries.size(), 1u);
  EXPECT_EQ(entries[0]->source_id, source_id);
  ukm_tester().ExpectEntryMetric(
      entries[0], ukm::builders::Glic_Onboarding::kFunnelStepName,
      static_cast<int64_t>(OnboardingFunnelStep::kFirstPromptSubmitted));
}

TEST_F(GlicProfileMetricsTest, ImpressionBeforeFreNotPermittedByPolicy) {
  enabling()->SetCompletedFre(prefs::FreStatus::kNotStarted);

  ExpectEntryPointImpressionLogged(EntryPointStatus::kBeforeFreNotEligible);
}

TEST_F(GlicProfileMetricsTest, ImpressionIncompleteFreNotPermittedByPolicy) {
  enabling()->SetCompletedFre(prefs::FreStatus::kIncomplete);

  ExpectEntryPointImpressionLogged(EntryPointStatus::kIncompleteFreNotEligible);
}

// kGeminiSettings is by default enabled, however if we initialize a scoped
// feature list in a test, since the features were initially off during setup,
// glic is considered disabled until the kGeminiSettings pref changes and
// subscribers are notified. The following tests turn the feature flags on
// before setup happens, so that glic is enabled from the start.
class GlicProfileMetricsFeaturesEnabledTest
    : public GlicProfileMetricsTestBase {
 public:
  void SetUp() override {
    GlicProfileMetricsTestBase::SetUp();
    glic_test_env_.SetupProfile(profile());
  }

 protected:
  void SetEnablingDelegate(std::string country_code, std::string locale) {
    TestingBrowserProcess::GetGlobal()
        ->GetFeatures()
        ->glic_global_enabling()
        .UpdateStateForTesting(std::make_unique<TestEnablingDelegate>(
            std::move(country_code), std::move(locale)));
  }

 private:
  GlicUnitTestEnvironment glic_test_env_;
};

TEST_F(GlicProfileMetricsFeaturesEnabledTest,
       TimeToEnabledFromStartupRecorded) {
  // Glic is enabled by default in SetUp().
  histogram_tester().ExpectTotalCount(
      "Glic.ProfileEnablement.TimeToEnabledFromStartup", 1);
}

TEST_F(GlicProfileMetricsFeaturesEnabledTest, TimeToEnabledFromStartupDelayed) {
  // Disable glic capability.
  SetGlicCapability(profile(), false);

  // Create new GlicProfileMetrics that starts with glic disabled.
  // We use a manual instance here to avoid interference with the one in
  // GlicKeyedService which might already have recorded something.
  auto enabling = GlicEnabling::CreateForTesting(
      profile(), &profile_manager()->GetProfileAttributesStorage());
  base::HistogramTester delayed_histogram_tester;
  auto manual_metrics =
      std::make_unique<GlicProfileMetrics>(profile(), enabling.get());

  delayed_histogram_tester.ExpectTotalCount(
      "Glic.ProfileEnablement.TimeToEnabledFromStartup", 0);

  // Enable glic capability.
  SetGlicCapability(profile(), true);

  delayed_histogram_tester.ExpectTotalCount(
      "Glic.ProfileEnablement.TimeToEnabledFromStartup", 1);
}

class GlicProfileMetricsGeminiEnterpriseTest
    : public GlicProfileMetricsFeaturesEnabledTest {
 private:
  ScopedGlicProviderOverride provider_override_{
      GlicProvider::kGeminiEnterprise};
};

TEST_F(GlicProfileMetricsGeminiEnterpriseTest,
       TimeToEnabledFromStartupNotRecorded) {
  ASSERT_FALSE(
      GetGlicProviderSpec(profile()).RequiresGeminiAccountEligibility());
  ASSERT_TRUE(GlicKeyedService::Get(profile())->enabling().IsAllowed());
  ASSERT_FALSE(startup_metric_utils::GetBrowser()
                   .GetApplicationStartTicksForStartup()
                   .is_null());

  histogram_tester().ExpectTotalCount(
      "Glic.ProfileEnablement.TimeToEnabledFromStartup", 0);
}

TEST_F(GlicProfileMetricsFeaturesEnabledTest, ImpressionBeforeFre) {
  glic::GlicKeyedService::Get(profile())->enabling().SetCompletedFre(
      prefs::FreStatus::kNotStarted);

  ExpectEntryPointImpressionLogged(EntryPointStatus::kBeforeFreAndEligible);
}

TEST_F(GlicProfileMetricsFeaturesEnabledTest, ImpressionIncompleteFre) {
  glic::GlicKeyedService::Get(profile())->enabling().SetCompletedFre(
      prefs::FreStatus::kIncomplete);

  ExpectEntryPointImpressionLogged(EntryPointStatus::kIncompleteFreAndEligible);
}

TEST_F(GlicProfileMetricsFeaturesEnabledTest, ImpressionAfterFreBrowserOnly) {
  // kGeminiSettings is enabled
  // kGlicPinnedToTabstrip is true
  // kGlicLauncherEnabled is false

  ExpectEntryPointImpressionLogged(EntryPointStatus::kAfterFreBrowserOnly);
}

TEST_F(GlicProfileMetricsFeaturesEnabledTest, ImpressionAfterFreOsOnly) {
  // kGeminiSettings is enabled
  profile()->GetPrefs()->SetBoolean(prefs::kGlicPinnedToTabstrip, false);
  local_state()->SetBoolean(prefs::kGlicLauncherEnabled, true);

  ExpectEntryPointImpressionLogged(EntryPointStatus::kAfterFreOsOnly);
}

TEST_F(GlicProfileMetricsFeaturesEnabledTest, ImpressionAfterFreEnabled) {
  // kGeminiSettings is enabled
  // kGlicPinnedToTabstrip is true
  local_state()->SetBoolean(prefs::kGlicLauncherEnabled, true);

  ExpectEntryPointImpressionLogged(EntryPointStatus::kAfterFreBrowserAndOs);
}

TEST_F(GlicProfileMetricsFeaturesEnabledTest,
       ImpressionAfterFreDisabledEntrypoints) {
  // kGeminiSettings is enabled
  profile()->GetPrefs()->SetBoolean(prefs::kGlicPinnedToTabstrip, false);
  // kGlicLauncherEnabled is false

  ExpectEntryPointImpressionLogged(EntryPointStatus::kAfterFreThreeDotOnly);
}

TEST_F(GlicProfileMetricsFeaturesEnabledTest,
       ImpressionAfterFreNotPermittedByPolicy) {
  // kGeminiSettings is enabled
  // kGlicPinnedToTabstrip is true
  // kGlicLauncherEnabled is true

  // Disable kGeminiSettings
  profile()->GetPrefs()->SetInteger(
      optimization_guide::prefs::kGeminiSettings,
      std::to_underlying(
          optimization_guide::prefs::GeminiSettingsPolicyState::kDisabled));

  ExpectEntryPointImpressionLogged(EntryPointStatus::kAfterFreNotEligible);
}

TEST_F(GlicProfileMetricsFeaturesEnabledTest,
       ImpressionAfterFreAnchoredAccountIneligible) {
  SetGlicCapability(profile(), false);

  const GlicEnabling::ProfileEnablement enablement =
      GlicEnabling::EnablementForProfile(profile());
  ASSERT_TRUE(enablement.anchor_entrypoint_override_active);
  ASSERT_TRUE(enablement.ShouldShowGlicButton());
  ASSERT_FALSE(enablement.IsEnabled());

  ExpectEntryPointImpressionLogged(
      EntryPointStatus::kAfterFreAnchoredButIneligible);
#if !BUILDFLAG(IS_ANDROID)
  histogram_tester().ExpectTotalCount(
      "Glic.OsEntrypoint.Settings.ShortcutStatus", 0);
#endif

  // Non-completed FRE profiles should not be recorded as anchored.
  {
    base::HistogramTester not_started_histograms;
    GlicKeyedService::Get(profile())->enabling().SetCompletedFre(
        prefs::FreStatus::kNotStarted);
    task_environment().FastForwardBy(base::Minutes(16));
    not_started_histograms.ExpectUniqueSample(
        "Glic.EntryPoint.Status", EntryPointStatus::kBeforeFreNotEligible, 1);
  }
  {
    base::HistogramTester incomplete_histograms;
    GlicKeyedService::Get(profile())->enabling().SetCompletedFre(
        prefs::FreStatus::kIncomplete);
    task_environment().FastForwardBy(base::Minutes(16));
    incomplete_histograms.ExpectUniqueSample(
        "Glic.EntryPoint.Status", EntryPointStatus::kIncompleteFreNotEligible,
        1);
  }
}

TEST_F(GlicProfileMetricsFeaturesEnabledTest,
       ImpressionAfterFreAnchoredCountryIneligible) {
  base::test::ScopedFeatureList country_features;
  country_features.InitAndEnableFeatureWithParameters(
      features::kGlicCountryFiltering, {{"disabled_countries", "zz"}});
  SetEnablingDelegate("zz", "en-us");

  const GlicEnabling::ProfileEnablement enablement =
      GlicEnabling::EnablementForProfile(profile());
  ASSERT_FALSE(enablement.allowed_by_country_filter);
  ASSERT_TRUE(enablement.anchor_entrypoint_override_active);
  ASSERT_TRUE(enablement.ShouldShowGlicButton());
  ASSERT_FALSE(enablement.IsEnabled());

  ExpectEntryPointImpressionLogged(
      EntryPointStatus::kAfterFreAnchoredButIneligible);

  base::HistogramTester not_started_histograms;
  GlicKeyedService::Get(profile())->enabling().SetCompletedFre(
      prefs::FreStatus::kNotStarted);
  task_environment().FastForwardBy(base::Minutes(16));
  not_started_histograms.ExpectUniqueSample(
      "Glic.EntryPoint.Status", EntryPointStatus::kBeforeFreNotEligible, 1);
}

TEST_F(GlicProfileMetricsFeaturesEnabledTest,
       ImpressionAfterFreAnchoredLocaleIneligible) {
  base::test::ScopedFeatureList locale_features;
  locale_features.InitAndEnableFeatureWithParameters(
      features::kGlicLocaleFiltering, {{"disabled_locales", "en-zz"}});
  SetEnablingDelegate("us", "en-zz");

  ASSERT_FALSE(GlicEnabling::IsEnabledByGlobalCriteria());
  ASSERT_TRUE(GlicEnabling::IsProfileEligible(profile()));
  const GlicEnabling::ProfileEnablement enablement =
      GlicEnabling::EnablementForProfile(profile());
  ASSERT_FALSE(enablement.allowed_by_locale_filter);
  ASSERT_TRUE(enablement.anchor_entrypoint_override_active);
  ASSERT_TRUE(enablement.ShouldShowGlicButton());
  ASSERT_FALSE(enablement.IsEnabled());

  ExpectEntryPointImpressionLogged(
      EntryPointStatus::kAfterFreAnchoredButIneligible);
}

TEST_F(GlicProfileMetricsFeaturesEnabledTest,
       ImpressionAfterFreAnchoredBlockedByAdmin) {
  SetGlicCapability(profile(), false);
  profile()->GetPrefs()->SetInteger(
      optimization_guide::prefs::kGeminiSettings,
      std::to_underlying(
          optimization_guide::prefs::GeminiSettingsPolicyState::kDisabled));

  const GlicEnabling::ProfileEnablement enablement =
      GlicEnabling::EnablementForProfile(profile());
  ASSERT_TRUE(enablement.anchor_entrypoint_override_active);
  ASSERT_FALSE(enablement.ShouldShowGlicButton());
  ASSERT_FALSE(enablement.IsEnabled());

  ExpectEntryPointImpressionLogged(EntryPointStatus::kAfterFreNotEligible);
}

TEST_F(GlicProfileMetricsFeaturesEnabledTest,
       ImpressionAfterFreAnchoredBlockedByRollout) {
  base::test::ScopedFeatureList rollout_features;
  rollout_features.InitWithFeatures(
      {}, {features::kGlicRollout, features::kGlicTieredRollout});
  SetGlicCapability(profile(), false);

  const GlicEnabling::ProfileEnablement enablement =
      GlicEnabling::EnablementForProfile(profile());
  ASSERT_FALSE(enablement.is_rolled_out);
  ASSERT_TRUE(enablement.anchor_entrypoint_override_active);
  ASSERT_FALSE(enablement.ShouldShowGlicButton());
  ASSERT_FALSE(enablement.IsEnabled());

  ExpectEntryPointImpressionLogged(EntryPointStatus::kAfterFreNotEligible);
}

TEST_F(GlicProfileMetricsFeaturesEnabledTest,
       ImpressionAfterFreAccountIneligibleWhenAnchorFlagDisabled) {
  base::test::ScopedFeatureList anchor_features;
  anchor_features.InitAndDisableFeature(
      features::kGlicAnchorEntryPointForOnboardedUsers);
  SetGlicCapability(profile(), false);

  const GlicEnabling::ProfileEnablement enablement =
      GlicEnabling::EnablementForProfile(profile());
  ASSERT_FALSE(enablement.anchor_entrypoint_override_active);
  ASSERT_FALSE(enablement.ShouldShowGlicButton());
  ASSERT_FALSE(enablement.IsEnabled());

  ExpectEntryPointImpressionLogged(EntryPointStatus::kAfterFreNotEligible);
}

TEST_F(GlicProfileMetricsFeaturesEnabledTest, EnablingChanged) {
  EXPECT_EQ(user_action_tester().GetActionCount("Glic.Disabled"), 0);

  glic::GlicKeyedService::Get(profile())->enabling().SetCompletedFre(
      prefs::FreStatus::kNotStarted);
  EXPECT_EQ(user_action_tester().GetActionCount("Glic.Disabled"), 1);

  glic::GlicKeyedService::Get(profile())->enabling().SetCompletedFre(
      prefs::FreStatus::kCompleted);
  EXPECT_EQ(user_action_tester().GetActionCount("Glic.Disabled"), 1);

  profile()->GetPrefs()->SetInteger(
      optimization_guide::prefs::kGeminiSettings,
      std::to_underlying(
          optimization_guide::prefs::GeminiSettingsPolicyState::kDisabled));
  EXPECT_EQ(user_action_tester().GetActionCount("Glic.Disabled"), 2);

  profile()->GetPrefs()->SetInteger(
      optimization_guide::prefs::kGeminiSettings,
      std::to_underlying(
          optimization_guide::prefs::GeminiSettingsPolicyState::kEnabled));
  EXPECT_EQ(user_action_tester().GetActionCount("Glic.Disabled"), 2);

  glic::GlicKeyedService::Get(profile())->enabling().SetCompletedFre(
      prefs::FreStatus::kIncomplete);
  EXPECT_EQ(user_action_tester().GetActionCount("Glic.Disabled"), 3);
}

TEST_F(GlicProfileMetricsFeaturesEnabledTest, PinnedChanged) {
  EXPECT_EQ(user_action_tester().GetActionCount("Glic.Pinned"), 0);
  EXPECT_EQ(user_action_tester().GetActionCount("Glic.Unpinned"), 0);
  profile()->GetPrefs()->SetBoolean(prefs::kGlicPinnedToTabstrip, false);
  EXPECT_EQ(user_action_tester().GetActionCount("Glic.Pinned"), 0);
  EXPECT_EQ(user_action_tester().GetActionCount("Glic.Unpinned"), 1);
  profile()->GetPrefs()->SetBoolean(prefs::kGlicPinnedToTabstrip, true);
  EXPECT_EQ(user_action_tester().GetActionCount("Glic.Pinned"), 1);
  EXPECT_EQ(user_action_tester().GetActionCount("Glic.Unpinned"), 1);
}

TEST_F(GlicProfileMetricsFeaturesEnabledTest, ShortcutStatus) {
  task_environment().FastForwardBy(base::Minutes(16));
  histogram_tester().ExpectTotalCount(
      "Glic.OsEntrypoint.Settings.ShortcutStatus", 1);
  histogram_tester().ExpectBucketCount(
      "Glic.OsEntrypoint.Settings.ShortcutStatus", /*true*/ 1,
      /*expected_count=*/1);

  local_state()->SetString(prefs::kGlicLauncherHotkey,
                           ui::Command::AcceleratorToString(ui::Accelerator()));

  task_environment().FastForwardBy(base::Minutes(16));
  histogram_tester().ExpectTotalCount(
      "Glic.OsEntrypoint.Settings.ShortcutStatus", 2);
  histogram_tester().ExpectBucketCount(
      "Glic.OsEntrypoint.Settings.ShortcutStatus", /*false*/ 0,
      /*expected_count=*/1);
}

TEST_F(GlicProfileMetricsFeaturesEnabledTest,
       ShutdownStopsImpressionTimerAndObservers) {
  GlicKeyedService::Get(profile())->Shutdown();

  base::HistogramTester post_shutdown_histogram_tester;
  base::UserActionTester post_shutdown_user_action_tester;

  task_environment().FastForwardBy(base::Minutes(16));
  profile()->GetPrefs()->SetBoolean(prefs::kGlicPinnedToTabstrip, false);
  profile()->GetPrefs()->SetBoolean(prefs::kGlicPinnedToTabstrip, true);

  post_shutdown_histogram_tester.ExpectTotalCount("Glic.EntryPoint.Status", 0);
#if !BUILDFLAG(IS_ANDROID)
  post_shutdown_histogram_tester.ExpectTotalCount(
      "Glic.OsEntrypoint.Settings.ShortcutStatus", 0);
#endif
  EXPECT_EQ(post_shutdown_user_action_tester.GetActionCount("Glic.Pinned"), 0);
  EXPECT_EQ(post_shutdown_user_action_tester.GetActionCount("Glic.Unpinned"),
            0);
}

TEST_F(GlicProfileMetricsFeaturesEnabledTest,
       ShutdownStopsEnablingSubscriptions) {
  GlicKeyedService::Get(profile())->Shutdown();

  base::UserActionTester post_shutdown_user_action_tester;

  profile()->GetPrefs()->SetInteger(
      optimization_guide::prefs::kGeminiSettings,
      std::to_underlying(
          optimization_guide::prefs::GeminiSettingsPolicyState::kDisabled));
  GlicKeyedService::Get(profile())->enabling().SetCompletedFre(
      prefs::FreStatus::kNotStarted);

  EXPECT_EQ(post_shutdown_user_action_tester.GetActionCount("Glic.Disabled"),
            0);
}

TEST_F(GlicProfileMetricsTest, ShutdownStopsOnboardingConsentSubscription) {
  metrics()->OnInvoke(mojom::InvocationSource::kOsButton,
                      ukm::kInvalidSourceId);
  metrics()->OnUserInputSubmitted();
  ASSERT_EQ(profile()->GetPrefs()->GetInteger(prefs::kGlicOnboardingStatus),
            static_cast<int>(OnboardingStatus::kPromptWithNoOptIn));
  const size_t ukm_count_before_shutdown =
      ukm_tester()
          .GetEntriesByName(ukm::builders::Glic_Onboarding::kEntryName)
          .size();

  metrics()->Shutdown();

  base::UserActionTester post_shutdown_user_action_tester;
  enabling()->SetCompletedFre(prefs::FreStatus::kCompleted);

  EXPECT_EQ(profile()->GetPrefs()->GetInteger(prefs::kGlicOnboardingStatus),
            static_cast<int>(OnboardingStatus::kPromptWithNoOptIn));
  EXPECT_EQ(ukm_tester()
                .GetEntriesByName(ukm::builders::Glic_Onboarding::kEntryName)
                .size(),
            ukm_count_before_shutdown);
  EXPECT_EQ(post_shutdown_user_action_tester.GetActionCount(
                "Glic.Onboarding.Completed"),
            0);
}

TEST_F(GlicProfileMetricsTest, OnFreFunnelDelegatesToOnboardingTracker) {
  metrics()->OnInvoke(mojom::InvocationSource::kOsButton,
                      ukm::kInvalidSourceId);
  metrics()->OnFreAccepted();
  task_environment().FastForwardBy(base::Milliseconds(100));
  metrics()->OnUserInputSubmitted();
  task_environment().FastForwardBy(base::Milliseconds(250));
  metrics()->OnResponseStopped(mojom::ResponseStopCause::kUser);

  histogram_tester().ExpectUniqueSample("Glic.FreToFirstQueryTime", 100, 1);
  histogram_tester().ExpectUniqueSample("Glic.FreToFirstQueryTimeMax24H", 100,
                                        1);
  histogram_tester().ExpectUniqueSample("Glic.Fre.UserInput.InvocationSource",
                                        mojom::InvocationSource::kOsButton, 1);
  EXPECT_EQ(user_action_tester().GetActionCount("Glic.Fre.InputSubmitted"), 1);
  histogram_tester().ExpectUniqueSample("Glic.Fre.FirstResponse.StopCause",
                                        mojom::ResponseStopCause::kUser, 1);
  histogram_tester().ExpectUniqueTimeSample("Glic.Fre.FirstResponseTime",
                                            base::Milliseconds(250), 1);
  EXPECT_EQ(user_action_tester().GetActionCount("Glic.Fre.FirstResponse"), 1);
}

}  // namespace
}  // namespace glic
