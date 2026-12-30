// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/new_tab_page/action_chips/action_chips_eligibility.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/autocomplete/aim_eligibility_service_factory.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/browser/ui/webui/new_tab_page/composebox/variations/composebox_fieldtrial.h"
#include "chrome/test/base/scoped_browser_locale.h"
#include "chrome/test/base/testing_profile.h"
#include "components/contextual_search/pref_names.h"
#include "components/omnibox/browser/fake_autocomplete_provider_client.h"
#include "components/omnibox/browser/mock_aim_eligibility_service.h"
#include "components/omnibox/common/input_state.h"
#include "components/omnibox/common/omnibox_features.h"
#include "components/prefs/pref_service.h"
#include "components/search/ntp_features.h"
#include "components/search_engines/template_url.h"
#include "components/search_engines/template_url_data.h"
#include "components/search_engines/template_url_service.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/omnibox_proto/input_type.pb.h"
#include "third_party/omnibox_proto/input_type_config.pb.h"
#include "third_party/omnibox_proto/searchbox_config.pb.h"
#include "third_party/omnibox_proto/tool_config.pb.h"
#include "third_party/omnibox_proto/tool_mode.pb.h"
#include "ui/base/unowned_user_data/unowned_user_data_host.h"
#include "url/gurl.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/test_tab_strip_model_delegate.h"
#include "chrome/browser/ui/webui/webui_embedding_context.h"
#endif

namespace action_chips {
namespace {

std::unique_ptr<KeyedService> BuildMockAimEligibilityService(
    content::BrowserContext* context) {
  auto* profile = Profile::FromBrowserContext(context);
  return std::make_unique<testing::NiceMock<MockAimEligibilityService>>(
      *profile->GetPrefs(), TemplateURLServiceFactory::GetForProfile(profile),
      /*url_loader_factory=*/nullptr, /*identity_manager=*/nullptr);
}

class ActionChipsEligibilityTest : public testing::Test {
 public:
  void SetUp() override {
    TestingProfile::Builder builder;
    builder.AddTestingFactory(
        TemplateURLServiceFactory::GetInstance(),
        base::BindRepeating(&TemplateURLServiceFactory::BuildInstanceFor));
    builder.AddTestingFactory(
        AimEligibilityServiceFactory::GetInstance(),
        base::BindRepeating(&BuildMockAimEligibilityService));
    profile_ = builder.Build();

    mock_aim_service_ =
        static_cast<testing::NiceMock<MockAimEligibilityService>*>(
            AimEligibilityServiceFactory::GetForProfile(profile_.get()));
    SetRealboxAndAimEligible(true);
    ON_CALL(*mock_aim_service_, IsDeepSearchEligible())
        .WillByDefault(testing::Return(false));
    ON_CALL(*mock_aim_service_, IsCreateImagesEligible())
        .WillByDefault(testing::Return(false));
    ON_CALL(*mock_aim_service_, IsCanvasEligible())
        .WillByDefault(testing::Return(false));

    template_url_service_ =
        TemplateURLServiceFactory::GetForProfile(profile_.get());
    template_url_service_->Load();
    autocomplete_client_.set_template_url_service(template_url_service_);
    ON_CALL(autocomplete_client_, SearchSuggestEnabled())
        .WillByDefault(testing::Return(true));
    ON_CALL(autocomplete_client_, IsOffTheRecord())
        .WillByDefault(testing::Return(false));
  }

 protected:
  void SetRealboxAndAimEligible(bool eligible) {
    ON_CALL(*mock_aim_service_, IsAimLocallyEligible())
        .WillByDefault(testing::Return(eligible));
    ON_CALL(*mock_aim_service_, IsAimEligible())
        .WillByDefault(testing::Return(eligible));
    ON_CALL(*mock_aim_service_, IsFuseboxEligible())
        .WillByDefault(testing::Return(eligible));
  }

  content::BrowserTaskEnvironment task_environment_;
  std::unique_ptr<TestingProfile> profile_;
  raw_ptr<testing::NiceMock<MockAimEligibilityService>> mock_aim_service_ =
      nullptr;
  raw_ptr<TemplateURLService> template_url_service_ = nullptr;
  FakeAutocompleteProviderClient autocomplete_client_;
};

TEST_F(ActionChipsEligibilityTest, NullProfileReturnsFalse) {
  EXPECT_FALSE(AreActionChipsEligible(nullptr));
}

TEST_F(ActionChipsEligibilityTest, RequiresNtpNextFeaturesAndRealboxNext) {
  ON_CALL(*mock_aim_service_, IsDeepSearchEligible())
      .WillByDefault(testing::Return(true));
  ON_CALL(*mock_aim_service_, IsCreateImagesEligible())
      .WillByDefault(testing::Return(true));

  {
    base::test::ScopedFeatureList features;
    features.InitAndDisableFeature(ntp_features::kNtpNextFeatures);
    EXPECT_FALSE(AreActionChipsEligible(profile_.get()));
  }

  {
    base::test::ScopedFeatureList features;
    features.InitWithFeatures(
        /*enabled_features=*/{ntp_features::kNtpNextFeatures},
        /*disabled_features=*/{ntp_realbox::kNtpRealboxNext});
    EXPECT_FALSE(AreActionChipsEligible(profile_.get()));
  }

  {
    base::test::ScopedFeatureList features;
    features.InitWithFeatures(
        /*enabled_features=*/{ntp_features::kNtpNextFeatures,
                              ntp_realbox::kNtpRealboxNext},
        /*disabled_features=*/{});
    EXPECT_TRUE(AreActionChipsEligible(profile_.get()));
  }
}

TEST_F(ActionChipsEligibilityTest, ScaledActionChipsEligibleWithNtpNext) {
  base::test::ScopedFeatureList features;
  features.InitWithFeatures(
      /*enabled_features=*/{ntp_features::kNtpNextFeatures,
                            ntp_features::kNtpScaledActionChips},
      /*disabled_features=*/{});

  EXPECT_TRUE(AreActionChipsEligible(profile_.get()));

  SetRealboxAndAimEligible(false);
  EXPECT_FALSE(AreActionChipsEligible(profile_.get()));
}

TEST_F(ActionChipsEligibilityTest, NonScaledRequiresAtLeastTwoEligibleTools) {
  base::test::ScopedFeatureList features;
  features.InitWithFeatures(
      /*enabled_features=*/{ntp_features::kNtpNextFeatures,
                            ntp_features::kNtpNextCanvasChip},
      /*disabled_features=*/{ntp_features::kNtpScaledActionChips,
                             ntp_features::kNtpScaledActionChipsSmall,
                             ntp_features::kNtpStarterChip});

  ON_CALL(*mock_aim_service_, IsDeepSearchEligible())
      .WillByDefault(testing::Return(true));
  EXPECT_FALSE(AreActionChipsEligible(profile_.get()));

  ON_CALL(*mock_aim_service_, IsCanvasEligible())
      .WillByDefault(testing::Return(true));
  EXPECT_TRUE(AreActionChipsEligible(profile_.get()));
}

TEST_F(ActionChipsEligibilityTest, StarterChipCountsTowardCreateImagesTools) {
  ON_CALL(*mock_aim_service_, IsCreateImagesEligible())
      .WillByDefault(testing::Return(true));

  {
    base::test::ScopedFeatureList features;
    features.InitWithFeatures(
        /*enabled_features=*/{ntp_features::kNtpNextFeatures},
        /*disabled_features=*/{ntp_features::kNtpScaledActionChips,
                               ntp_features::kNtpScaledActionChipsSmall,
                               ntp_features::kNtpStarterChip});
    EXPECT_FALSE(AreActionChipsEligible(profile_.get()));
  }

  {
    base::test::ScopedFeatureList features;
    features.InitWithFeatures(
        /*enabled_features=*/{ntp_features::kNtpNextFeatures,
                              ntp_features::kNtpStarterChip},
        /*disabled_features=*/{ntp_features::kNtpScaledActionChips,
                               ntp_features::kNtpScaledActionChipsSmall});
    EXPECT_TRUE(AreActionChipsEligible(profile_.get()));
  }
}

TEST_F(ActionChipsEligibilityTest,
       ScaledActionChipsDefaultEnabledOnlyForEnUsAndEnGb) {
  {
    ScopedBrowserLocale locale("en-US");
    EXPECT_TRUE(IsScaledActionChipsEnabled());
    EXPECT_TRUE(IsScaledActionChipsSmallEnabled());
    EXPECT_TRUE(AreActionChipsEligible(profile_.get()));
  }

  {
    ScopedBrowserLocale locale("en-GB");
    EXPECT_TRUE(IsScaledActionChipsEnabled());
    EXPECT_TRUE(IsScaledActionChipsSmallEnabled());
    EXPECT_TRUE(AreActionChipsEligible(profile_.get()));
  }

  for (const char* non_launched_locale : {"en", "en-CA", "fr", "de"}) {
    ScopedBrowserLocale locale(non_launched_locale);
    EXPECT_FALSE(IsScaledActionChipsEnabled()) << non_launched_locale;
    EXPECT_FALSE(IsScaledActionChipsSmallEnabled()) << non_launched_locale;
    EXPECT_FALSE(AreActionChipsEligible(profile_.get())) << non_launched_locale;
  }
}

TEST_F(ActionChipsEligibilityTest,
       ScaledActionChipsExplicitOverrideTakesPrecedenceOverLocale) {
  // Explicit enable override works in non-en-US/en-GB locales.
  {
    ScopedBrowserLocale locale("fr");
    base::test::ScopedFeatureList features;
    features.InitAndEnableFeature(ntp_features::kNtpScaledActionChips);
    EXPECT_TRUE(IsScaledActionChipsEnabled());
    EXPECT_FALSE(IsScaledActionChipsSmallEnabled());
    EXPECT_TRUE(AreActionChipsEligible(profile_.get()));
  }

  {
    ScopedBrowserLocale locale("fr");
    base::test::ScopedFeatureList features;
    features.InitAndEnableFeature(ntp_features::kNtpScaledActionChipsSmall);
    EXPECT_FALSE(IsScaledActionChipsEnabled());
    EXPECT_TRUE(IsScaledActionChipsSmallEnabled());
    EXPECT_TRUE(AreActionChipsEligible(profile_.get()));
  }

  // Explicit disable override works in en-US and en-GB locales.
  for (const char* launched_locale : {"en-US", "en-GB"}) {
    ScopedBrowserLocale locale(launched_locale);
    base::test::ScopedFeatureList features;
    features.InitWithFeatures(
        /*enabled_features=*/{},
        /*disabled_features=*/{ntp_features::kNtpScaledActionChips,
                               ntp_features::kNtpScaledActionChipsSmall});
    EXPECT_FALSE(IsScaledActionChipsEnabled()) << launched_locale;
    EXPECT_FALSE(IsScaledActionChipsSmallEnabled()) << launched_locale;
    EXPECT_FALSE(AreActionChipsEligible(profile_.get())) << launched_locale;
  }
}

TEST_F(ActionChipsEligibilityTest,
       PrefetchCarryActionChipsDisabledWhenFlagOff) {
  base::test::ScopedFeatureList features;
  features.InitWithFeatures(
      /*enabled_features=*/{ntp_features::kNtpNextFeatures,
                            ntp_features::kNtpScaledActionChips},
      /*disabled_features=*/{omnibox::kZeroSuggestPrefetchActionChips});

  EXPECT_FALSE(CanZeroSuggestPrefetchCarryActionChips(profile_.get(),
                                                      &autocomplete_client_));
}

TEST_F(ActionChipsEligibilityTest,
       PrefetchCarryActionChipsNullInputsReturnFalse) {
  base::test::ScopedFeatureList features;
  features.InitWithFeatures(
      /*enabled_features=*/{omnibox::kZeroSuggestPrefetchActionChips,
                            ntp_features::kNtpNextFeatures,
                            ntp_features::kNtpScaledActionChips},
      /*disabled_features=*/{});

  EXPECT_FALSE(
      CanZeroSuggestPrefetchCarryActionChips(nullptr, &autocomplete_client_));
  EXPECT_FALSE(CanZeroSuggestPrefetchCarryActionChips(profile_.get(), nullptr));
}

TEST_F(ActionChipsEligibilityTest,
       PrefetchCarryActionChipsRequiresActionChipsEligible) {
  base::test::ScopedFeatureList features;
  features.InitWithFeatures(
      /*enabled_features=*/{omnibox::kZeroSuggestPrefetchActionChips,
                            ntp_features::kNtpNextFeatures,
                            ntp_features::kNtpScaledActionChips},
      /*disabled_features=*/{});

  EXPECT_TRUE(CanZeroSuggestPrefetchCarryActionChips(profile_.get(),
                                                     &autocomplete_client_));

  SetRealboxAndAimEligible(false);
  EXPECT_FALSE(CanZeroSuggestPrefetchCarryActionChips(profile_.get(),
                                                      &autocomplete_client_));
}

TEST_F(ActionChipsEligibilityTest,
       PrefetchCarryActionChipsFalseWhenStaticTextParamEnabled) {
  base::test::ScopedFeatureList features;
  features.InitWithFeaturesAndParameters(
      /*enabled_features=*/
      {{omnibox::kZeroSuggestPrefetchActionChips, {}},
       {ntp_features::kNtpNextFeatures,
        {{ntp_features::kNtpNextShowStaticTextParam.name, "true"}}},
       {ntp_features::kNtpScaledActionChips, {}}},
      /*disabled_features=*/{});

  EXPECT_FALSE(CanZeroSuggestPrefetchCarryActionChips(profile_.get(),
                                                      &autocomplete_client_));
}

TEST_F(ActionChipsEligibilityTest,
       PrefetchCarryActionChipsFalseWhenScaledFallbackParamEnabled) {
  base::test::ScopedFeatureList features;
  features.InitWithFeaturesAndParameters(
      /*enabled_features=*/
      {{omnibox::kZeroSuggestPrefetchActionChips, {}},
       {ntp_features::kNtpNextFeatures, {}},
       {ntp_features::kNtpScaledActionChips,
        {{ntp_features::kNtpScaledActionChipsShowFallback.name, "true"}}}},
      /*disabled_features=*/{});

  EXPECT_FALSE(CanZeroSuggestPrefetchCarryActionChips(profile_.get(),
                                                      &autocomplete_client_));
}

TEST_F(ActionChipsEligibilityTest,
       PrefetchCarryActionChipsFalseWhenSearchSuggestDisabled) {
  base::test::ScopedFeatureList features;
  features.InitWithFeatures(
      /*enabled_features=*/{omnibox::kZeroSuggestPrefetchActionChips,
                            ntp_features::kNtpNextFeatures,
                            ntp_features::kNtpScaledActionChips},
      /*disabled_features=*/{});

  ON_CALL(autocomplete_client_, SearchSuggestEnabled())
      .WillByDefault(testing::Return(false));
  EXPECT_FALSE(CanZeroSuggestPrefetchCarryActionChips(profile_.get(),
                                                      &autocomplete_client_));
}

TEST_F(ActionChipsEligibilityTest,
       PrefetchCarryActionChipsFalseWhenOffTheRecord) {
  base::test::ScopedFeatureList features;
  features.InitWithFeatures(
      /*enabled_features=*/{omnibox::kZeroSuggestPrefetchActionChips,
                            ntp_features::kNtpNextFeatures,
                            ntp_features::kNtpScaledActionChips},
      /*disabled_features=*/{});

  ON_CALL(autocomplete_client_, IsOffTheRecord())
      .WillByDefault(testing::Return(true));
  EXPECT_FALSE(CanZeroSuggestPrefetchCarryActionChips(profile_.get(),
                                                      &autocomplete_client_));
}

TEST_F(ActionChipsEligibilityTest,
       PrefetchCarryActionChipsFalseWhenNonGoogleDefaultSearchEngine) {
  base::test::ScopedFeatureList features;
  features.InitWithFeatures(
      /*enabled_features=*/{omnibox::kZeroSuggestPrefetchActionChips,
                            ntp_features::kNtpNextFeatures,
                            ntp_features::kNtpScaledActionChips},
      /*disabled_features=*/{});

  TemplateURLData data;
  data.SetURL("https://example.com/search?q={searchTerms}");
  data.suggestions_url = "https://example.com/suggest?q={searchTerms}";
  TemplateURL* non_google =
      template_url_service_->Add(std::make_unique<TemplateURL>(data));
  template_url_service_->SetUserSelectedDefaultSearchProvider(non_google);

  EXPECT_FALSE(CanZeroSuggestPrefetchCarryActionChips(profile_.get(),
                                                      &autocomplete_client_));
}

TEST_F(ActionChipsEligibilityTest,
       PrefetchCarryActionChipsFalseWhenSuggestUrlNotSecure) {
  base::test::ScopedFeatureList features;
  features.InitWithFeatures(
      /*enabled_features=*/{omnibox::kZeroSuggestPrefetchActionChips,
                            ntp_features::kNtpNextFeatures,
                            ntp_features::kNtpScaledActionChips},
      /*disabled_features=*/{});

  TemplateURLData data;
  data.SetURL("https://www.google.com/search?q={searchTerms}");
  data.suggestions_url =
      "http://www.google.com/complete/search?q={searchTerms}";
  TemplateURL* insecure_google =
      template_url_service_->Add(std::make_unique<TemplateURL>(data));
  template_url_service_->SetUserSelectedDefaultSearchProvider(insecure_google);

  EXPECT_FALSE(CanZeroSuggestPrefetchCarryActionChips(profile_.get(),
                                                      &autocomplete_client_));
}

TEST_F(ActionChipsEligibilityTest,
       GetActionChipsPrefetchParamsReturnsNulloptWhenIneligible) {
  base::test::ScopedFeatureList features;
  features.InitWithFeatures(
      /*enabled_features=*/{ntp_features::kNtpNextFeatures,
                            ntp_features::kNtpScaledActionChips},
      /*disabled_features=*/{omnibox::kZeroSuggestPrefetchActionChips});

  EXPECT_EQ(GetActionChipsPrefetchParams(profile_.get(), &autocomplete_client_,
                                         /*web_contents=*/nullptr),
            std::nullopt);
}

TEST_F(ActionChipsEligibilityTest,
       GetActionChipsPrefetchParamsIncludesToolsAndInputs) {
  base::test::ScopedFeatureList features;
  features.InitWithFeatures(
      /*enabled_features=*/{omnibox::kZeroSuggestPrefetchActionChips,
                            ntp_features::kNtpNextFeatures,
                            ntp_features::kNtpScaledActionChips},
      /*disabled_features=*/{});

  constexpr omnibox::ToolKey kUnknownToolKey = 999;
  mock_aim_service_->config().add_tool_configs()->set_tool_key(
      omnibox::TOOL_MODE_DEEP_SEARCH);
  mock_aim_service_->config().add_tool_configs()->set_tool_key(
      omnibox::TOOL_MODE_IMAGE_GEN);
  mock_aim_service_->config().add_tool_configs()->set_tool_key(kUnknownToolKey);
  mock_aim_service_->config().add_input_type_configs()->set_input_type(
      omnibox::INPUT_TYPE_BROWSER_TAB);

  auto params =
      GetActionChipsPrefetchParams(profile_.get(), &autocomplete_client_,
                                   /*web_contents=*/nullptr);
  ASSERT_TRUE(params.has_value());
  EXPECT_EQ(params->additional_query_params, "ats=1,4,999&aits=3");
  EXPECT_TRUE(params->most_recent_tab_url.empty());
}

#if !BUILDFLAG(IS_ANDROID)
TEST_F(ActionChipsEligibilityTest,
       GetActionChipsPrefetchParamsIncludesRecentTabOnlyWhenConsented) {
  base::test::ScopedFeatureList features;
  features.InitWithFeatures(
      /*enabled_features=*/{omnibox::kZeroSuggestPrefetchActionChips,
                            ntp_features::kNtpNextFeatures,
                            ntp_features::kNtpScaledActionChips},
      /*disabled_features=*/{});

  const tabs::TabModel::PreventFeatureInitializationForTesting prevent;
  content::RenderViewHostTestEnabler rvh_test_enabler;
  mock_aim_service_->config().add_tool_configs()->set_tool_key(
      omnibox::TOOL_MODE_DEEP_SEARCH);

  TestTabStripModelDelegate delegate;
  testing::NiceMock<MockBrowserWindowInterface> browser_window_interface;
  ui::UnownedUserDataHost user_data_host;
  TabStripModel tab_strip_model(&delegate, profile_.get());
  ON_CALL(browser_window_interface, GetTabStripModel())
      .WillByDefault(testing::Return(&tab_strip_model));
  ON_CALL(browser_window_interface, GetUnownedUserDataHost())
      .WillByDefault(testing::ReturnRef(user_data_host));
  ON_CALL(browser_window_interface, GetProfile())
      .WillByDefault(testing::Return(profile_.get()));
  delegate.SetBrowserWindowInterface(&browser_window_interface);

  auto add_tab = [&](const GURL& url, const std::u16string& title,
                     base::Time last_active) {
    auto contents = content::WebContentsTester::CreateTestWebContents(
        profile_.get(), nullptr);
    auto* tester = content::WebContentsTester::For(contents.get());
    tester->NavigateAndCommit(url);
    tester->SetTitle(title);
    tester->SetLastActiveTime(last_active);
    content::WebContents* raw_ptr = contents.get();
    tab_strip_model.AppendWebContents(std::move(contents), /*foreground=*/true);
    return raw_ptr;
  };

  // Add a valid tab, a newer invalid Google SRP tab (should be skipped), and
  // the NTP tab (uncommitted WebContents, skipped by FindMostRecentTab).
  const base::Time now = base::Time::Now();
  add_tab(GURL("https://example.com/article"), u"Example Article",
          now - base::Seconds(20));
  add_tab(GURL("https://www.google.com/search?q=test"), u"Google Search",
          now - base::Seconds(10));
  auto ntp_unique = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), nullptr);
  content::WebContents* ntp_contents = ntp_unique.get();
  tab_strip_model.AppendWebContents(std::move(ntp_unique), /*foreground=*/true);
  webui::SetBrowserWindowInterface(ntp_contents, &browser_window_interface);

  // Both consents enabled -> attaches the valid recent tab URL and pageTitle.
  profile_->GetPrefs()->SetInteger(
      contextual_search::kSearchContentSharingSettings,
      static_cast<int>(
          contextual_search::SearchContentSharingSettingsValue::kEnabled));
  ON_CALL(autocomplete_client_, IsPersonalizedUrlDataCollectionActive())
      .WillByDefault(testing::Return(true));

  {
    auto params = GetActionChipsPrefetchParams(
        profile_.get(), &autocomplete_client_, ntp_contents);
    ASSERT_TRUE(params.has_value());
    EXPECT_EQ(params->most_recent_tab_url, "https://example.com/article");
    EXPECT_EQ(params->additional_query_params,
              "ats=1&pageTitle=Example%20Article");
  }

  // Personalized URL data collection off -> omits tab URL and pageTitle.
  ON_CALL(autocomplete_client_, IsPersonalizedUrlDataCollectionActive())
      .WillByDefault(testing::Return(false));
  {
    auto params = GetActionChipsPrefetchParams(
        profile_.get(), &autocomplete_client_, ntp_contents);
    ASSERT_TRUE(params.has_value());
    EXPECT_TRUE(params->most_recent_tab_url.empty());
    EXPECT_EQ(params->additional_query_params, "ats=1");
  }

  // Context sharing off -> omits tab URL and pageTitle even if personalized URL
  // data collection is on.
  ON_CALL(autocomplete_client_, IsPersonalizedUrlDataCollectionActive())
      .WillByDefault(testing::Return(true));
  profile_->GetPrefs()->SetInteger(
      contextual_search::kSearchContentSharingSettings,
      static_cast<int>(
          contextual_search::SearchContentSharingSettingsValue::kDisabled));
  {
    auto params = GetActionChipsPrefetchParams(
        profile_.get(), &autocomplete_client_, ntp_contents);
    ASSERT_TRUE(params.has_value());
    EXPECT_TRUE(params->most_recent_tab_url.empty());
    EXPECT_EQ(params->additional_query_params, "ats=1");
  }
}
#endif  // !BUILDFLAG(IS_ANDROID)

}  // namespace
}  // namespace action_chips
