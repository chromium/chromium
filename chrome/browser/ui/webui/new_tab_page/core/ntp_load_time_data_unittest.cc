// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/new_tab_page/core/ntp_load_time_data.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

#include "base/check.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ref.h"
#include "base/test/scoped_feature_list.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/autocomplete/aim_eligibility_service_factory.h"
#include "chrome/browser/new_tab_page/modules/modules_constants.h"
#include "chrome/browser/new_tab_page/modules/new_tab_page_modules.h"
#include "chrome/browser/new_tab_page/prefs/ntp_pref_names.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/browser/search_engines/template_url_service_test_util.h"
#include "chrome/browser/signin/identity_test_environment_profile_adaptor.h"
#include "chrome/browser/ui/color/chrome_color_id.h"
#include "chrome/common/pref_names.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "chrome/test/base/scoped_browser_locale.h"
#include "chrome/test/base/testing_profile.h"
#include "components/contextual_tasks/public/features.h"
#include "components/google/core/common/search_host_override.h"
#include "components/omnibox/browser/mock_aim_eligibility_service.h"
#include "components/prefs/pref_service.h"
#include "components/search/ntp_features.h"
#include "components/search_engines/template_url.h"
#include "components/search_engines/template_url_data.h"
#include "components/search_engines/template_url_data_util.h"
#include "components/search_engines/template_url_service.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/sync_preferences/testing_pref_service_syncable.h"
#include "components/variations/scoped_variations_ids_provider.h"
#include "content/public/browser/web_contents.h"
#include "google_apis/gaia/google_service_auth_error.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "skia/ext/skia_utils_base.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/omnibox_proto/lhs_rail_config.pb.h"
#include "third_party/search_engines_data/resources/definitions/prepopulated_engines.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/color/color_provider.h"
#include "ui/color/color_provider_key.h"
#include "ui/color/color_provider_manager.h"
#include "ui/color/color_provider_source.h"
#include "ui/color/color_provider_utils.h"
#include "url/gurl.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/launchpad/features.h"  // nogncheck
#endif                                          // !BUILDFLAG(IS_ANDROID)

namespace {

std::unique_ptr<KeyedService> BuildMockAimEligibilityService(
    content::BrowserContext* context) {
  auto* profile = Profile::FromBrowserContext(context);
  return std::make_unique<testing::NiceMock<MockAimEligibilityService>>(
      *profile->GetPrefs(), TemplateURLServiceFactory::GetForProfile(profile),
      /*url_loader_factory=*/nullptr,
      /*identity_manager=*/nullptr);
}

void ExpectSearchPageUrl(const base::DictValue& dict,
                         std::string_view key,
                         std::string_view expected_host) {
  const std::optional<std::string_view> url_str = dict.FindStr(key);
  ASSERT_TRUE(url_str.has_value()) << key;
  const GURL url(*url_str);
  EXPECT_TRUE(url.is_valid()) << key << ": " << *url_str;
  EXPECT_EQ(url.scheme(), "https") << key << ": " << *url_str;
  EXPECT_EQ(url.host(), expected_host) << key << ": " << *url_str;
  EXPECT_EQ(url.path(), "/search") << key << ": " << *url_str;
}

class TestColorProviderSource : public ui::ColorProviderSource {
 public:
  TestColorProviderSource() = default;
  TestColorProviderSource(const TestColorProviderSource&) = delete;
  TestColorProviderSource& operator=(const TestColorProviderSource&) = delete;
  ~TestColorProviderSource() override = default;

  const ui::ColorProvider* GetColorProvider() const override {
    return &color_provider_;
  }

  ui::RendererColorMap GetRendererColorMap(
      ui::ColorProviderKey::ColorMode color_mode,
      ui::ColorProviderKey::ForcedColors forced_colors) const override {
    auto key = GetColorProviderKey();
    key.color_mode = color_mode;
    key.forced_colors = forced_colors;
    ui::ColorProvider* color_provider =
        ui::ColorProviderManager::Get().GetColorProviderFor(key);
    CHECK(color_provider);
    return ui::CreateRendererColorMap(*color_provider);
  }

  void SetColor(ui::ColorId id, SkColor color) {
    color_provider_.SetColorForTesting(id, color);
    NotifyColorProviderChanged();
  }

 protected:
  ui::ColorProviderKey GetColorProviderKey() const override {
    return ui::ColorProviderKey();
  }

 private:
  ui::ColorProvider color_provider_;
};

}  // namespace

class NtpLoadTimeDataTest : public ChromeRenderViewHostTestHarness {
 protected:
  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();
    web_contents()->SetColorProviderSource(&color_provider_source_);
    identity_test_env_adaptor_ =
        std::make_unique<IdentityTestEnvironmentProfileAdaptor>(profile());
  }

  void TearDown() override {
    identity_test_env_adaptor_.reset();
    ChromeRenderViewHostTestHarness::TearDown();
  }

  TestingProfile::TestingFactories GetTestingFactories() const override {
    return IdentityTestEnvironmentProfileAdaptor::
        GetIdentityTestEnvironmentFactoriesWithAppendedFactories(
            {TestingProfile::TestingFactory{
                TemplateURLServiceFactory::GetInstance(),
                base::BindRepeating(
                    &TemplateURLServiceFactory::BuildInstanceFor)}});
  }

  signin::IdentityTestEnvironment* identity_test_env() {
    return identity_test_env_adaptor_->identity_test_env();
  }

  variations::test::ScopedVariationsIdsProvider scoped_variations_ids_provider_{
      variations::VariationsIdsProvider::Mode::kUseSignedInState};
  TestColorProviderSource color_provider_source_;
  std::unique_ptr<IdentityTestEnvironmentProfileAdaptor>
      identity_test_env_adaptor_;
};

TEST_F(NtpLoadTimeDataTest, BuildLoadTimeDataExcludesDynamicEntries) {
  base::DictValue dict =
      ntp::BuildLoadTimeData(profile(), /*session_allows_drag_and_drop=*/false);
  EXPECT_NE(dict.FindBool("actionChipsEnabled"), std::nullopt);
  EXPECT_NE(dict.FindString("undoDescription"), nullptr);
  // Navigation- and theme-dependent entries are built separately.
  EXPECT_EQ(dict.FindBool("modulesEnabled"), std::nullopt);
  EXPECT_EQ(dict.FindBool("launchpadCanActOnWeb"), std::nullopt);
  EXPECT_EQ(dict.FindStr("launchpadDebuggingDocUrl"), std::nullopt);
  EXPECT_EQ(dict.FindStr("launchpadBugReportUrl"), std::nullopt);
  EXPECT_EQ(dict.FindStr("launchpadFeedbackUrl"), std::nullopt);
  EXPECT_EQ(dict.FindStr("userGivenName"), std::nullopt);
  EXPECT_EQ(dict.FindBool("widgetPlatformEnabled"), std::nullopt);
  EXPECT_EQ(dict.FindBool("isSignedIn"), std::nullopt);
  EXPECT_EQ(dict.FindBool("focusModeEnabled"), std::nullopt);
  EXPECT_EQ(dict.FindBool("browseWidgetsDismissed"), std::nullopt);
  EXPECT_EQ(dict.FindString("backgroundColor"), nullptr);
  EXPECT_EQ(dict.FindString("backgroundImageUrl"), nullptr);
}

// Initializes ScopedFeatureList before ChromeRenderViewHostTestHarness starts
// BrowserTaskEnvironment threads to avoid TSAN races.
class GoogleSearchHostOverrideFeatureMixin {
 protected:
  explicit GoogleSearchHostOverrideFeatureMixin(
      std::optional<std::string_view> override_hostname,
      bool enable_threads_rail = false) {
    std::vector<base::test::FeatureRefAndParams> enabled_features;
    std::vector<base::test::FeatureRef> disabled_features;
    if (override_hostname.has_value()) {
      enabled_features.push_back(
          {google_util::kGoogleSearchHostOverride,
           {{google_util::kGoogleSearchHostOverrideHostname.name,
             std::string(*override_hostname)}}});
    } else {
      disabled_features.push_back(google_util::kGoogleSearchHostOverride);
    }
    if (enable_threads_rail) {
      enabled_features.push_back({ntp_features::kNtpThreadsRail, {}});
    }
    feature_list_.InitWithFeaturesAndParameters(enabled_features,
                                                disabled_features);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

class NtpLoadTimeDataGoogleSearchHostOverrideDisabledTest
    : private GoogleSearchHostOverrideFeatureMixin,
      public NtpLoadTimeDataTest {
 public:
  NtpLoadTimeDataGoogleSearchHostOverrideDisabledTest()
      : GoogleSearchHostOverrideFeatureMixin(std::nullopt) {}
};

class NtpLoadTimeDataGoogleSearchHostOverrideEnabledTest
    : private GoogleSearchHostOverrideFeatureMixin,
      public NtpLoadTimeDataTest {
 public:
  NtpLoadTimeDataGoogleSearchHostOverrideEnabledTest()
      : GoogleSearchHostOverrideFeatureMixin("alt.google.com",
                                             /*enable_threads_rail=*/true) {}

  void SetUp() override {
    NtpLoadTimeDataTest::SetUp();
    // The override applies only to the built-in Google engine, and the initial
    // default search engine depends on the country.
    TemplateURLService& template_url_service =
        *TemplateURLServiceFactory::GetForProfile(profile());
    template_url_service.SetUserSelectedDefaultSearchProvider(
        template_url_service.Add(std::make_unique<TemplateURL>(
            *TemplateURLDataFromPrepopulatedEngine(
                TemplateURLPrepopulateData::google))));
  }
};

TEST_F(NtpLoadTimeDataGoogleSearchHostOverrideDisabledTest,
       SearchPagesUseGoogleBaseUrlWhenOverrideDisabled) {
  base::DictValue dict =
      ntp::BuildLoadTimeData(profile(), /*session_allows_drag_and_drop=*/false);
  EXPECT_EQ(dict.FindStr("googleBaseUrl"), "https://www.google.com/");
  EXPECT_EQ(dict.FindStr("googleSearchBaseUrl"), "https://www.google.com/");
  ExpectSearchPageUrl(dict, "expandedLhsUrl", "www.google.com");
  ExpectSearchPageUrl(dict, "threadsUrl", "www.google.com");
}

// Checks that Search pages follow the Google search host override while the
// Google homepage link stays on `googleBaseUrl`.
TEST_F(NtpLoadTimeDataGoogleSearchHostOverrideEnabledTest,
       SearchPagesFollowGoogleSearchHostOverride) {
  base::DictValue dict =
      ntp::BuildLoadTimeData(profile(), /*session_allows_drag_and_drop=*/false);
  EXPECT_EQ(dict.FindStr("googleBaseUrl"), "https://www.google.com/");
  EXPECT_EQ(dict.FindStr("googleSearchBaseUrl"), "https://alt.google.com/");
  ExpectSearchPageUrl(dict, "expandedLhsUrl", "alt.google.com");
  ExpectSearchPageUrl(dict, "threadsUrl", "alt.google.com");
}

// Checks that Search pages stay on `googleBaseUrl` while policy sets Google as
// the default search engine, whose search pages stay there.
TEST_F(NtpLoadTimeDataGoogleSearchHostOverrideEnabledTest,
       SearchPagesUseGoogleBaseUrlWithPolicyDefaultSearchEngine) {
  auto* mock_aim_service =
      static_cast<testing::NiceMock<MockAimEligibilityService>*>(
          AimEligibilityServiceFactory::GetInstance()->SetTestingFactoryAndUse(
              profile(), base::BindRepeating(&BuildMockAimEligibilityService)));
  ON_CALL(*mock_aim_service, IsAimEligible())
      .WillByDefault(testing::Return(true));
  omnibox::LhsRailConfig lhs_config;
  auto* search_item = lhs_config.add_lhs_items();
  search_item->set_name("Tasks");
  search_item->mutable_click_action()->set_client_action(
      omnibox::LhsRailConfig::ClickAction::CLIENT_ACTION_NAVIGATE);
  search_item->mutable_click_action()->mutable_link()->set_relative_url(
      "/search?udm=50");
  ON_CALL(*mock_aim_service, GetLhsRailConfig())
      .WillByDefault(testing::Return(&lhs_config));
  EXPECT_EQ(
      ntp::BuildLoadTimeData(profile(), /*session_allows_drag_and_drop=*/false)
          .FindStr("googleSearchBaseUrl"),
      "https://alt.google.com/");

  // DefaultSearchPolicyHandler sets Google without a prepopulate ID.
  std::unique_ptr<TemplateURLData> google =
      TemplateURLDataFromPrepopulatedEngine(TemplateURLPrepopulateData::google);
  google->prepopulate_id = 0;
  google->policy_origin = TemplateURLData::PolicyOrigin::kDefaultSearchProvider;
  SetManagedDefaultSearchPreferences(*google, /*enabled=*/true, profile());
  base::DictValue dict =
      ntp::BuildLoadTimeData(profile(), /*session_allows_drag_and_drop=*/false);
  EXPECT_EQ(dict.FindStr("googleBaseUrl"), "https://www.google.com/");
  EXPECT_EQ(dict.FindStr("googleSearchBaseUrl"), "https://www.google.com/");
  ExpectSearchPageUrl(dict, "expandedLhsUrl", "www.google.com");
  ExpectSearchPageUrl(dict, "threadsUrl", "www.google.com");
  if (!dict.FindBool("enableThreadsRail").value_or(false)) {
    return;
  }
  const base::DictValue* lhs_rail_dict = dict.FindDict("lhsRailConfig");
  ASSERT_NE(lhs_rail_dict, nullptr);
  const base::ListValue* items = lhs_rail_dict->FindList("items");
  ASSERT_NE(items, nullptr);
  ASSERT_EQ(items->size(), 1u);
  EXPECT_EQ((*items)[0].GetDict().FindStr("targetUrl"),
            "https://www.google.com/search?udm=50");
}

TEST_F(NtpLoadTimeDataGoogleSearchHostOverrideEnabledTest,
       ForcedEmbeddedPageHostTakesPrecedenceOnExpandedLhsUrl) {
  contextual_tasks::SetForcedEmbeddedPageHostOverride(
      contextual_tasks::HostOverride{"staging.google.com", std::nullopt});
  base::ScopedClosureRunner reset_forced_host(base::BindOnce([]() {
    contextual_tasks::SetForcedEmbeddedPageHostOverride(std::nullopt);
  }));

  base::DictValue dict =
      ntp::BuildLoadTimeData(profile(), /*session_allows_drag_and_drop=*/false);
  EXPECT_EQ(dict.FindStr("googleBaseUrl"), "https://www.google.com/");
  EXPECT_EQ(dict.FindStr("googleSearchBaseUrl"), "https://alt.google.com/");
  ExpectSearchPageUrl(dict, "expandedLhsUrl", "staging.google.com");
}

TEST_F(NtpLoadTimeDataGoogleSearchHostOverrideEnabledTest,
       LhsRailConfigAppliesOverrideOnlyToSearchLinks) {
  auto* mock_aim_service =
      static_cast<testing::NiceMock<MockAimEligibilityService>*>(
          AimEligibilityServiceFactory::GetInstance()->SetTestingFactoryAndUse(
              profile(), base::BindRepeating(&BuildMockAimEligibilityService)));
  ON_CALL(*mock_aim_service, IsAimEligible())
      .WillByDefault(testing::Return(true));

  omnibox::LhsRailConfig lhs_config;
  auto* search_item = lhs_config.add_lhs_items();
  search_item->set_name("Tasks");
  search_item->mutable_click_action()->set_client_action(
      omnibox::LhsRailConfig::ClickAction::CLIENT_ACTION_NAVIGATE);
  search_item->mutable_click_action()->mutable_link()->set_relative_url(
      "/search?udm=50&atvm=3");

  auto* non_search_item = lhs_config.add_lhs_items();
  non_search_item->set_name("Images");
  non_search_item->mutable_click_action()->set_client_action(
      omnibox::LhsRailConfig::ClickAction::CLIENT_ACTION_NAVIGATE);
  non_search_item->mutable_click_action()->mutable_link()->set_relative_url(
      "/imghp?hl=en");

  ON_CALL(*mock_aim_service, GetLhsRailConfig())
      .WillByDefault(testing::Return(&lhs_config));

  base::DictValue dict =
      ntp::BuildLoadTimeData(profile(), /*session_allows_drag_and_drop=*/false);
  const base::DictValue* lhs_rail_dict = dict.FindDict("lhsRailConfig");
  if (!dict.FindBool("enableThreadsRail").value_or(false)) {
    EXPECT_EQ(lhs_rail_dict, nullptr);
    return;
  }
  ASSERT_NE(lhs_rail_dict, nullptr);
  const base::ListValue* items = lhs_rail_dict->FindList("items");
  ASSERT_NE(items, nullptr);
  ASSERT_EQ(items->size(), 2u);
  EXPECT_EQ((*items)[0].GetDict().FindStr("targetUrl"),
            "https://alt.google.com/search?udm=50&atvm=3");
  EXPECT_EQ((*items)[1].GetDict().FindStr("targetUrl"),
            "https://www.google.com/imghp?hl=en");
}

TEST_F(NtpLoadTimeDataTest, BrowserPromosEnabledByDefault) {
  base::DictValue dict =
      ntp::BuildLoadTimeData(profile(), /*session_allows_drag_and_drop=*/false);
  EXPECT_EQ(dict.FindBool("browserPromosEnabled"), !BUILDFLAG(IS_ANDROID));
}

TEST_F(NtpLoadTimeDataTest, BuildNavigationLoadTimeDataSetsIsSignedIn) {
  EXPECT_EQ(
      ntp::BuildNavigationLoadTimeData(profile(), {}).FindBool("isSignedIn"),
      false);

  const AccountInfo account = identity_test_env()->MakePrimaryAccountAvailable(
      "user@example.com", signin::ConsentLevel::kSignin);
  EXPECT_EQ(
      ntp::BuildNavigationLoadTimeData(profile(), {}).FindBool("isSignedIn"),
      true);

  // Sign-in paused / "Verify it's you" state should be treated as signed out.
  identity_test_env()->UpdatePersistentErrorOfRefreshTokenForAccount(
      account.GetAccountId(),
      GoogleServiceAuthError::FromInvalidGaiaCredentialsReason(
          GoogleServiceAuthError::InvalidGaiaCredentialsReason::
              CREDENTIALS_REJECTED_BY_SERVER));
  EXPECT_EQ(
      ntp::BuildNavigationLoadTimeData(profile(), {}).FindBool("isSignedIn"),
      false);
}

TEST_F(NtpLoadTimeDataTest,
       SmallActionChipsEnabledDependsOnLocaleAndOverrides) {
  for (const char* launched_locale : {"en-US", "en-GB"}) {
    ScopedBrowserLocale locale(launched_locale);
    base::DictValue dict = ntp::BuildLoadTimeData(
        profile(), /*session_allows_drag_and_drop=*/false);
    EXPECT_EQ(dict.FindBool("ntpSmallActionChipsEnabled"), true)
        << launched_locale;
  }

  {
    ScopedBrowserLocale locale("fr");
    base::DictValue dict = ntp::BuildLoadTimeData(
        profile(), /*session_allows_drag_and_drop=*/false);
    EXPECT_EQ(dict.FindBool("ntpSmallActionChipsEnabled"), false);
  }

  {
    ScopedBrowserLocale locale("fr");
    base::test::ScopedFeatureList feature_list(
        ntp_features::kNtpScaledActionChipsSmall);
    base::DictValue dict = ntp::BuildLoadTimeData(
        profile(), /*session_allows_drag_and_drop=*/false);
    EXPECT_EQ(dict.FindBool("ntpSmallActionChipsEnabled"), true);
  }

  {
    ScopedBrowserLocale locale("en-US");
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndDisableFeature(
        ntp_features::kNtpScaledActionChipsSmall);
    base::DictValue dict = ntp::BuildLoadTimeData(
        profile(), /*session_allows_drag_and_drop=*/false);
    EXPECT_EQ(dict.FindBool("ntpSmallActionChipsEnabled"), false);
  }
}

TEST_F(NtpLoadTimeDataTest, BuildNavigationLoadTimeData) {
  base::DictValue update =
      ntp::BuildNavigationLoadTimeData(profile(), /*module_id_details=*/{});
  EXPECT_EQ(update.FindBool("modulesEnabled"), false);
  EXPECT_EQ(update.FindBool("launchpadCanActOnWeb"), false);
  EXPECT_EQ(update.FindStr("launchpadDebuggingDocUrl"), "");
  EXPECT_EQ(update.FindStr("launchpadBugReportUrl"), "");
  EXPECT_EQ(update.FindStr("launchpadFeedbackUrl"), "");
  EXPECT_EQ(update.FindStr("userGivenName"), "");
  EXPECT_EQ(update.FindBool("widgetPlatformEnabled"), false);
  EXPECT_EQ(update.FindBool("focusModeEnabled"), false);
  EXPECT_EQ(update.FindBool("browseWidgetsDismissed"), false);

  profile()->GetPrefs()->SetBoolean(
      ntp_prefs::kNtpWidgetPlatformBrowseWidgetsDismissed, true);
  base::DictValue dismissed_update =
      ntp::BuildNavigationLoadTimeData(profile(), /*module_id_details=*/{});
  EXPECT_EQ(dismissed_update.FindBool("browseWidgetsDismissed"), true);
}

TEST_F(NtpLoadTimeDataTest, UserGivenNameEmptyWithoutGivenName) {
  identity_test_env()->MakePrimaryAccountAvailable(
      "user@example.com", signin::ConsentLevel::kSignin);
  base::DictValue update =
      ntp::BuildNavigationLoadTimeData(profile(), /*module_id_details=*/{});
  EXPECT_EQ(update.FindStr("userGivenName"), "");
}

TEST_F(NtpLoadTimeDataTest, UserGivenNamePopulatedFromPrimaryAccount) {
  AccountInfo account_info = identity_test_env()->MakePrimaryAccountAvailable(
      "alex@example.com", signin::ConsentLevel::kSignin);
  identity_test_env()->UpdateAccountInfoForAccount(
      AccountInfo::Builder(account_info).SetGivenName("Alex").Build());
  base::DictValue update =
      ntp::BuildNavigationLoadTimeData(profile(), /*module_id_details=*/{});
  EXPECT_EQ(update.FindStr("userGivenName"), "Alex");
}

TEST_F(NtpLoadTimeDataTest, BuildCustomBackgroundImageLoadTimeData) {
  base::DictValue update =
      ntp::BuildCustomBackgroundImageLoadTimeData(profile());
  ASSERT_NE(update.FindString("backgroundImageUrl"), nullptr);
  EXPECT_EQ(*update.FindString("backgroundImageUrl"), "");
}

TEST_F(NtpLoadTimeDataTest, BuildBackgroundColorLoadTimeData) {
  color_provider_source_.SetColor(kColorNewTabPageBackground,
                                  SkColorSetRGB(0xAA, 0xBB, 0xCC));
  base::DictValue update =
      ntp::BuildBackgroundColorLoadTimeData(web_contents());
  ASSERT_NE(update.FindString("backgroundColor"), nullptr);
  EXPECT_EQ(*update.FindString("backgroundColor"),
            skia::SkColorToHexString(SkColorSetRGB(0xAA, 0xBB, 0xCC)));
}

TEST_F(NtpLoadTimeDataTest, PresetChipStringsPopulated) {
  base::DictValue dict =
      ntp::BuildLoadTimeData(profile(), /*session_allows_drag_and_drop=*/false);
  EXPECT_NE(dict.FindString("presetChipAriaLabel"), nullptr);
  EXPECT_NE(dict.FindString("presetMenuEditedLabel"), nullptr);
  EXPECT_NE(dict.FindString("presetMenuManageAction"), nullptr);
}

TEST_F(NtpLoadTimeDataTest, FocusModeToggleStringsPopulated) {
  base::DictValue dict =
      ntp::BuildLoadTimeData(profile(), /*session_allows_drag_and_drop=*/false);
  const std::optional<std::string_view> aria_label =
      dict.FindStr("focusModeToggleAriaLabel");
  ASSERT_TRUE(aria_label.has_value());
  EXPECT_FALSE(aria_label->empty());

  const std::optional<std::string_view> focus_label =
      dict.FindStr("focusModeLabel");
  ASSERT_TRUE(focus_label.has_value());
  EXPECT_FALSE(focus_label->empty());

  const std::optional<std::string_view> start_label =
      dict.FindStr("startModeLabel");
  ASSERT_TRUE(start_label.has_value());
  EXPECT_FALSE(start_label->empty());
}

TEST_F(NtpLoadTimeDataTest, WidgetPlatformDisabledByDefault) {
  base::DictValue update =
      ntp::BuildNavigationLoadTimeData(profile(), /*module_id_details=*/{});
  EXPECT_EQ(update.FindBool("widgetPlatformEnabled"), false);
}

TEST_F(NtpLoadTimeDataTest, WidgetPlatformEnabledWhenFeatureEnabled) {
  base::test::ScopedFeatureList feature_list(ntp_features::kNtpWidgetPlatform);
  base::DictValue dict =
      ntp::BuildLoadTimeData(profile(), /*session_allows_drag_and_drop=*/false);
  EXPECT_EQ(dict.FindStr("widgetPlatformDefaultPresetId"), "classic");
  EXPECT_NE(dict.FindString("presetMenuManageAction"), nullptr);

  base::DictValue update =
      ntp::BuildNavigationLoadTimeData(profile(), /*module_id_details=*/{});
  EXPECT_EQ(update.FindBool("widgetPlatformEnabled"), true);
}

TEST_F(NtpLoadTimeDataTest,
       WidgetPlatformAndFocusModeDisabledWhenModulesVisibleManaged) {
  base::test::ScopedFeatureList feature_list(ntp_features::kNtpWidgetPlatform);
  profile()->GetPrefs()->SetBoolean(ntp_prefs::kNtpFocusModeEnabled, true);

  base::DictValue initial_update =
      ntp::BuildNavigationLoadTimeData(profile(), /*module_id_details=*/{});
  EXPECT_EQ(initial_update.FindBool("widgetPlatformEnabled"), true);
  EXPECT_EQ(initial_update.FindBool("focusModeEnabled"), true);

  profile()->GetTestingPrefService()->SetManagedPref(prefs::kNtpModulesVisible,
                                                     base::Value(false));
  base::DictValue managed_false_update =
      ntp::BuildNavigationLoadTimeData(profile(), /*module_id_details=*/{});
  EXPECT_EQ(managed_false_update.FindBool("widgetPlatformEnabled"), false);
  EXPECT_EQ(managed_false_update.FindBool("focusModeEnabled"), false);

  profile()->GetTestingPrefService()->SetManagedPref(prefs::kNtpModulesVisible,
                                                     base::Value(true));
  base::DictValue managed_true_update =
      ntp::BuildNavigationLoadTimeData(profile(), /*module_id_details=*/{});
  EXPECT_EQ(managed_true_update.FindBool("widgetPlatformEnabled"), false);
  EXPECT_EQ(managed_true_update.FindBool("focusModeEnabled"), false);

  profile()->GetTestingPrefService()->RemoveManagedPref(
      prefs::kNtpModulesVisible);
  base::DictValue unmanaged_update =
      ntp::BuildNavigationLoadTimeData(profile(), /*module_id_details=*/{});
  EXPECT_EQ(unmanaged_update.FindBool("widgetPlatformEnabled"), true);
  EXPECT_EQ(unmanaged_update.FindBool("focusModeEnabled"), true);
}

// Initializes ScopedFeatureList before ChromeRenderViewHostTestHarness starts
// BrowserTaskEnvironment threads to avoid TSAN races.
class Ntp1PFooterRedesignFeatureMixin {
 protected:
  Ntp1PFooterRedesignFeatureMixin(
      const std::vector<base::test::FeatureRef>& enabled_features,
      const std::vector<base::test::FeatureRef>& disabled_features) {
    feature_list_.InitWithFeatures(enabled_features, disabled_features);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

class NtpLoadTimeData1PFooterRedesignEnabledTest
    : private Ntp1PFooterRedesignFeatureMixin,
      public NtpLoadTimeDataTest {
 public:
  NtpLoadTimeData1PFooterRedesignEnabledTest()
      : Ntp1PFooterRedesignFeatureMixin(
            {ntp_features::kNtpFooter, ntp_features::kNtp1PFooterRedesign},
            {}) {}
};

class NtpLoadTimeData1PFooterRedesignNtpFooterDisabledTest
    : private Ntp1PFooterRedesignFeatureMixin,
      public NtpLoadTimeDataTest {
 public:
  NtpLoadTimeData1PFooterRedesignNtpFooterDisabledTest()
      : Ntp1PFooterRedesignFeatureMixin({ntp_features::kNtp1PFooterRedesign},
                                        {ntp_features::kNtpFooter}) {}
};

TEST_F(NtpLoadTimeDataTest, Ntp1PFooterRedesignDisabledByDefault) {
  base::DictValue dict =
      ntp::BuildLoadTimeData(profile(), /*session_allows_drag_and_drop=*/false);
  EXPECT_EQ(dict.FindBool("ntp1PFooterRedesignEnabled"), false);
}

TEST_F(NtpLoadTimeData1PFooterRedesignEnabledTest,
       Ntp1PFooterRedesignEnabledWhenBothFeaturesEnabled) {
  base::DictValue dict =
      ntp::BuildLoadTimeData(profile(), /*session_allows_drag_and_drop=*/false);
  // Android has no `NewTabFooterHandlerFactory` binder, so the inline footer
  // stays off there.
  EXPECT_EQ(dict.FindBool("ntp1PFooterRedesignEnabled"),
            !BUILDFLAG(IS_ANDROID));
}

TEST_F(NtpLoadTimeData1PFooterRedesignNtpFooterDisabledTest,
       Ntp1PFooterRedesignDisabledWhenNtpFooterDisabled) {
  base::DictValue dict =
      ntp::BuildLoadTimeData(profile(), /*session_allows_drag_and_drop=*/false);
  EXPECT_EQ(dict.FindBool("ntp1PFooterRedesignEnabled"), false);
}

TEST_F(NtpLoadTimeDataTest, FooterStringsPopulated) {
  base::DictValue dict =
      ntp::BuildLoadTimeData(profile(), /*session_allows_drag_and_drop=*/false);
  const std::string* background_attribution_desc =
      dict.FindString("backgroundAttributionDesc");
  ASSERT_NE(background_attribution_desc, nullptr);
  EXPECT_FALSE(background_attribution_desc->empty());

  const std::string* background_attribution_text =
      dict.FindString("backgroundAttributionText");
  ASSERT_NE(background_attribution_text, nullptr);
  EXPECT_FALSE(background_attribution_text->empty());

  const std::string* management_link_desc =
      dict.FindString("managementLinkDesc");
  ASSERT_NE(management_link_desc, nullptr);
  EXPECT_FALSE(management_link_desc->empty());
}

TEST_F(NtpLoadTimeDataTest,
       FocusModeDisabledWhenFeatureDisabledEvenIfPrefEnabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(ntp_features::kNtpWidgetPlatform);
  profile()->GetPrefs()->SetBoolean(ntp_prefs::kNtpFocusModeEnabled, true);

  base::DictValue update =
      ntp::BuildNavigationLoadTimeData(profile(), /*module_id_details=*/{});
  EXPECT_EQ(update.FindBool("focusModeEnabled"), false);
}

TEST_F(NtpLoadTimeDataTest, FocusModeDisabledWhenPrefFalseAndFeatureEnabled) {
  base::test::ScopedFeatureList feature_list(ntp_features::kNtpWidgetPlatform);

  base::DictValue update =
      ntp::BuildNavigationLoadTimeData(profile(), /*module_id_details=*/{});
  EXPECT_EQ(update.FindBool("focusModeEnabled"), false);
}

TEST_F(NtpLoadTimeDataTest, FocusModeEnabledWhenFeatureAndPrefEnabled) {
  base::test::ScopedFeatureList feature_list(ntp_features::kNtpWidgetPlatform);
  profile()->GetPrefs()->SetBoolean(ntp_prefs::kNtpFocusModeEnabled, true);

  base::DictValue update =
      ntp::BuildNavigationLoadTimeData(profile(), /*module_id_details=*/{});
  EXPECT_EQ(update.FindBool("focusModeEnabled"), true);
}

namespace {

struct LaunchpadUrlParamConfig {
  std::string_view suite_label;
  raw_ref<const base::Feature> feature;
  std::string_view param_name;
  std::string_view load_time_data_key;
};

struct LaunchpadUrlTestCase {
  std::string_view name;
  // std::nullopt disables `feature`; a value enables it with `param_name`
  // set to the given string.
  std::optional<std::string_view> param_value;
  bool launchpad_module_enabled = true;
  std::string_view expected_url;
};

// Initializes ScopedFeatureList before ChromeRenderViewHostTestHarness starts
// BrowserTaskEnvironment threads to avoid TSAN races.
class LaunchpadUrlFeatureMixin {
 protected:
  LaunchpadUrlFeatureMixin(const base::Feature& feature,
                           std::string_view param_name,
                           std::optional<std::string_view> param_value) {
    if (param_value.has_value()) {
      feature_list_.InitAndEnableFeatureWithParameters(
          feature, {{std::string(param_name), std::string(*param_value)}});
    } else {
      feature_list_.InitAndDisableFeature(feature);
    }
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

class NtpLoadTimeDataLaunchpadUrlTest
    : public testing::WithParamInterface<
          std::tuple<LaunchpadUrlParamConfig, LaunchpadUrlTestCase>>,
      private LaunchpadUrlFeatureMixin,
      public NtpLoadTimeDataTest {
 public:
  NtpLoadTimeDataLaunchpadUrlTest()
      : LaunchpadUrlFeatureMixin(*std::get<0>(GetParam()).feature,
                                 std::get<0>(GetParam()).param_name,
                                 std::get<1>(GetParam()).param_value) {}
};

TEST_P(NtpLoadTimeDataLaunchpadUrlTest, ValidatesAndExposesUrl) {
  const auto& [config, test_case] = GetParam();
  std::vector<ntp::ModuleIdDetail> module_id_details;
  if (test_case.launchpad_module_enabled) {
    module_id_details.emplace_back(ntp_modules::kLaunchpadModuleId, 0);
  } else {
    module_id_details.emplace_back(ntp_modules::kDriveModuleId, 0);
  }
  base::DictValue update =
      ntp::BuildNavigationLoadTimeData(profile(), module_id_details);
  EXPECT_EQ(update.FindStr(config.load_time_data_key), test_case.expected_url);
}

INSTANTIATE_TEST_SUITE_P(
    All,
    NtpLoadTimeDataLaunchpadUrlTest,
    testing::Combine(
        testing::Values(
            LaunchpadUrlParamConfig{
                .suite_label = "FeedbackUrl",
                .feature = raw_ref(ntp_features::kNtpWidgetPlatform),
                .param_name = ntp_features::kNtpLaunchpadFeedbackUrlParam.name,
                .load_time_data_key = "launchpadFeedbackUrl",
            }
#if !BUILDFLAG(IS_ANDROID)
            ,
            LaunchpadUrlParamConfig{
                .suite_label = "DebuggingDocUrl",
                .feature = raw_ref(launchpad::features::kLaunchpad),
                .param_name = launchpad::features::kDebuggingDocUrl.name,
                .load_time_data_key = "launchpadDebuggingDocUrl",
            },
            LaunchpadUrlParamConfig{
                .suite_label = "BugReportUrl",
                .feature = raw_ref(launchpad::features::kLaunchpad),
                .param_name = launchpad::features::kBugReportUrl.name,
                .load_time_data_key = "launchpadBugReportUrl",
            }
#endif  // !BUILDFLAG(IS_ANDROID)
            ),
        testing::Values(
            LaunchpadUrlTestCase{
                .name = "ModuleNotEnabled",
                .param_value = "https://docs.google.com/forms/d/e/example/"
                               "viewform",
                .launchpad_module_enabled = false,
                .expected_url = "",
            },
            LaunchpadUrlTestCase{
                .name = "FeatureDisabled",
                .param_value = std::nullopt,
                .expected_url = "",
            },
            LaunchpadUrlTestCase{
                .name = "DefaultEmpty",
                .param_value = "",
                .expected_url = "",
            },
            LaunchpadUrlTestCase{
                .name = "WhitespaceOnly",
                .param_value = "   ",
                .expected_url = "",
            },
            LaunchpadUrlTestCase{
                .name = "ValidHttpsUrl",
                .param_value = "https://docs.google.com/forms/d/e/example/"
                               "viewform",
                .expected_url = "https://docs.google.com/forms/d/e/example/"
                                "viewform",
            },
            LaunchpadUrlTestCase{
                .name = "ValidHttpsUrlWithQuery",
                .param_value = "https://b.corp.google.com/issues/"
                               "new?component=2368607&template=2472809",
                .expected_url = "https://b.corp.google.com/issues/"
                                "new?component=2368607&template=2472809",
            },
            LaunchpadUrlTestCase{
                .name = "RejectsHttpUrl",
                .param_value = "http://docs.google.com/forms/example",
                .expected_url = "",
            },
            LaunchpadUrlTestCase{
                .name = "RejectsJavascriptUrl",
                .param_value = "javascript:alert(1)",
                .expected_url = "",
            },
            LaunchpadUrlTestCase{
                .name = "RejectsInvalidUrl",
                .param_value = "not-a-url",
                .expected_url = "",
            })),
    [](const testing::TestParamInfo<
        std::tuple<LaunchpadUrlParamConfig, LaunchpadUrlTestCase>>& info) {
      return std::string(std::get<0>(info.param).suite_label) + "_" +
             std::string(std::get<1>(info.param).name);
    });

struct WidgetPlatformRowHeightTestCase {
  std::string_view name;
  // std::nullopt disables `kNtpWidgetPlatform`; an empty string enables it
  // without specifying the `row_height` param; a non-empty string passes that
  // value as `row_height`.
  std::optional<std::string_view> param_value;
  int expected_height;
};

class WidgetPlatformRowHeightFeatureMixin {
 protected:
  explicit WidgetPlatformRowHeightFeatureMixin(
      std::optional<std::string_view> param_value) {
    if (!param_value.has_value()) {
      feature_list_.InitAndDisableFeature(ntp_features::kNtpWidgetPlatform);
    } else if (param_value->empty()) {
      feature_list_.InitAndEnableFeature(ntp_features::kNtpWidgetPlatform);
    } else {
      feature_list_.InitAndEnableFeatureWithParameters(
          ntp_features::kNtpWidgetPlatform,
          {{ntp_features::kNtpWidgetPlatformRowHeightParam.name,
            std::string(*param_value)}});
    }
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

class NtpLoadTimeDataWidgetPlatformRowHeightTest
    : public testing::WithParamInterface<WidgetPlatformRowHeightTestCase>,
      private WidgetPlatformRowHeightFeatureMixin,
      public NtpLoadTimeDataTest {
 public:
  NtpLoadTimeDataWidgetPlatformRowHeightTest()
      : WidgetPlatformRowHeightFeatureMixin(GetParam().param_value) {}
};

TEST_P(NtpLoadTimeDataWidgetPlatformRowHeightTest,
       SetsWidgetPlatformRowHeight) {
  base::DictValue dict =
      ntp::BuildLoadTimeData(profile(), /*session_allows_drag_and_drop=*/false);
  EXPECT_EQ(dict.FindInt("widgetPlatformRowHeight"),
            GetParam().expected_height);
}

INSTANTIATE_TEST_SUITE_P(
    All,
    NtpLoadTimeDataWidgetPlatformRowHeightTest,
    testing::Values(
        WidgetPlatformRowHeightTestCase{
            .name = "FeatureDisabled",
            .param_value = std::nullopt,
            .expected_height = 360,
        },
        WidgetPlatformRowHeightTestCase{
            .name = "DefaultHeight",
            .param_value = "",
            .expected_height = 360,
        },
        WidgetPlatformRowHeightTestCase{
            .name = "CustomHeight",
            .param_value = "276",
            .expected_height = 276,
        },
        WidgetPlatformRowHeightTestCase{
            .name = "InvalidFallsBackToDefault",
            .param_value = "invalid",
            .expected_height = 360,
        }),
    [](const testing::TestParamInfo<WidgetPlatformRowHeightTestCase>& info) {
      return std::string(info.param.name);
    });

}  // namespace
