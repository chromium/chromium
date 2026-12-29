// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/autocomplete/chrome_autocomplete_provider_client.h"

#include <memory>

#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "chrome/browser/profiles/profile.h"
#include "components/omnibox/common/omnibox_features.h"
#include "extensions/buildflags/buildflags.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(IS_ANDROID)
#include "base/android/device_info.h"
#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "chrome/browser/autocomplete/aim_eligibility_service_factory.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "components/contextual_search/pref_names.h"  // nogncheck
#include "components/keyed_service/core/keyed_service.h"
#include "components/omnibox/browser/mock_aim_eligibility_service.h"
#include "components/omnibox/common/omnibox_feature_configs.h"
#include "components/prefs/pref_service.h"
#include "components/search_engines/template_url.h"
#include "components/search_engines/template_url_data.h"
#include "components/search_engines/template_url_service.h"
#include "content/public/test/web_contents_tester.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "url/gurl.h"
#endif  // BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
#include "base/memory/scoped_refptr.h"
#include "base/values.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/testing_profile.h"
#include "content/public/test/browser_task_environment.h"
#include "extensions/browser/extension_prefs.h"  // nogncheck
#include "extensions/browser/extension_registry.h"  // nogncheck
#include "extensions/common/extension.h"  // nogncheck
#include "extensions/common/extension_builder.h"  // nogncheck
#include "extensions/common/extension_features.h"  // nogncheck
#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE)

namespace {

#if BUILDFLAG(IS_ANDROID)
std::unique_ptr<KeyedService> BuildMockAimEligibilityService(
    content::BrowserContext* context) {
  auto* profile = Profile::FromBrowserContext(context);
  return std::make_unique<testing::NiceMock<MockAimEligibilityService>>(
      *profile->GetPrefs(), TemplateURLServiceFactory::GetForProfile(profile),
      /*url_loader_factory=*/nullptr, /*identity_manager=*/nullptr);
}

class ChromeAutocompleteProviderClientAndroidTest
    : public ChromeRenderViewHostTestHarness {
 public:
  ChromeAutocompleteProviderClientAndroidTest() = default;
  ~ChromeAutocompleteProviderClientAndroidTest() override = default;

  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();

    TemplateURLServiceFactory::GetInstance()->SetTestingFactoryAndUse(
        profile(),
        base::BindRepeating(&TemplateURLServiceFactory::BuildInstanceFor));

    aim_eligibility_service_ = static_cast<MockAimEligibilityService*>(
        AimEligibilityServiceFactory::GetForProfile(profile()));
    ON_CALL(*aim_eligibility_service_, IsAimEligible())
        .WillByDefault(testing::Return(true));
    ON_CALL(*aim_eligibility_service_, IsFuseboxEligible())
        .WillByDefault(testing::Return(true));

    profile()->GetPrefs()->SetInteger(
        contextual_search::kSearchContentSharingSettings,
        static_cast<int>(
            contextual_search::SearchContentSharingSettingsValue::kEnabled));

    base::android::device_info::set_is_desktop_for_testing(false);
    base::android::device_info::set_is_automotive_for_testing(false);

    content::WebContentsTester::For(web_contents())
        ->NavigateAndCommit(GURL("https://example.com/article"));

    client_ = std::make_unique<ChromeAutocompleteProviderClient>(
        profile(), MakeWebContentsGetter());
  }

  void TearDown() override {
    client_.reset();
    aim_eligibility_service_ = nullptr;
    base::android::device_info::reset_is_desktop_for_testing();
    base::android::device_info::reset_is_automotive_for_testing();
    base::android::device_info::reset_is_xr_for_testing();
    ChromeRenderViewHostTestHarness::TearDown();
  }

 protected:
  TestingProfile::TestingFactories GetTestingFactories() const override {
    TestingProfile::TestingFactories factories;
    factories.emplace_back(
        AimEligibilityServiceFactory::GetInstance(),
        base::BindRepeating(&BuildMockAimEligibilityService));
    return factories;
  }

  ChromeAutocompleteProviderClient::WebContentsGetter MakeWebContentsGetter() {
    return base::BindRepeating(
        &ChromeAutocompleteProviderClientAndroidTest::GetCurrentWebContents,
        base::Unretained(this));
  }

  content::WebContents* GetCurrentWebContents() { return web_contents(); }

  void EnableMobileContextualSuggestions(
      omnibox_feature_configs::MobileContextualSuggestions::Arm arm) {
    auto& config = mobile_contextual_suggestions_config_.Get();
    config.enabled = true;
    config.arm = arm;
    config.contextual_suggestions_limit = 2;
  }

  omnibox_feature_configs::ScopedConfigForTesting<
      omnibox_feature_configs::MobileContextualSuggestions>
      mobile_contextual_suggestions_config_;
  raw_ptr<MockAimEligibilityService> aim_eligibility_service_ = nullptr;
  std::unique_ptr<ChromeAutocompleteProviderClient> client_;
};

TEST_F(ChromeAutocompleteProviderClientAndroidTest,
       MobileContextualSuggestionsEligibleOnMobileHttpPage) {
  EnableMobileContextualSuggestions(
      omnibox_feature_configs::MobileContextualSuggestions::Arm::
          kTitleAskBottom);

  EXPECT_TRUE(client_->CanOpenCoBrowsePanelWithoutLens());
  EXPECT_TRUE(client_->CanFulfillContextualSuggestionsWithoutLens());
  EXPECT_FALSE(client_->ShouldOpenCoBrowsePanel());
}

TEST_F(ChromeAutocompleteProviderClientAndroidTest,
       MobileContextualSuggestionsDisabledInMvtAblationArm) {
  EnableMobileContextualSuggestions(
      omnibox_feature_configs::MobileContextualSuggestions::Arm::kMvtAblation);

  EXPECT_FALSE(client_->CanOpenCoBrowsePanelWithoutLens());
  EXPECT_FALSE(client_->CanFulfillContextualSuggestionsWithoutLens());
  EXPECT_FALSE(client_->ShouldOpenCoBrowsePanel());
}

TEST_F(ChromeAutocompleteProviderClientAndroidTest,
       MobileContextualSuggestionsDisabledWhenMultimodalInputDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(omnibox::kOmniboxMultimodalInput);
  EnableMobileContextualSuggestions(
      omnibox_feature_configs::MobileContextualSuggestions::Arm::
          kTitleAskBottom);

  EXPECT_FALSE(client_->CanOpenCoBrowsePanelWithoutLens());
  EXPECT_FALSE(client_->CanFulfillContextualSuggestionsWithoutLens());
  EXPECT_FALSE(client_->ShouldOpenCoBrowsePanel());
}

TEST_F(ChromeAutocompleteProviderClientAndroidTest,
       MobileContextualSuggestionsExcludedOnNonMobileFormFactors) {
  EnableMobileContextualSuggestions(
      omnibox_feature_configs::MobileContextualSuggestions::Arm::
          kTitleAskBottom);

  base::android::device_info::set_is_desktop_for_testing(true);
  EXPECT_FALSE(client_->CanOpenCoBrowsePanelWithoutLens());
  EXPECT_FALSE(client_->CanFulfillContextualSuggestionsWithoutLens());
  base::android::device_info::set_is_desktop_for_testing(false);

  base::android::device_info::set_is_automotive_for_testing(true);
  EXPECT_FALSE(client_->CanOpenCoBrowsePanelWithoutLens());
  EXPECT_FALSE(client_->CanFulfillContextualSuggestionsWithoutLens());
  base::android::device_info::set_is_automotive_for_testing(false);

  base::android::device_info::set_is_xr_for_testing();
  EXPECT_FALSE(client_->CanOpenCoBrowsePanelWithoutLens());
  EXPECT_FALSE(client_->CanFulfillContextualSuggestionsWithoutLens());
  base::android::device_info::reset_is_xr_for_testing();
}

TEST_F(ChromeAutocompleteProviderClientAndroidTest,
       MobileContextualSuggestionsDisabledForOffTheRecordProfile) {
  EnableMobileContextualSuggestions(
      omnibox_feature_configs::MobileContextualSuggestions::Arm::
          kTitleAskBottom);

  Profile* otr_profile =
      profile()->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  ChromeAutocompleteProviderClient otr_client(otr_profile,
                                              MakeWebContentsGetter());

  EXPECT_FALSE(otr_client.CanOpenCoBrowsePanelWithoutLens());
  EXPECT_FALSE(otr_client.CanFulfillContextualSuggestionsWithoutLens());
  EXPECT_FALSE(otr_client.ShouldOpenCoBrowsePanel());
}

TEST_F(ChromeAutocompleteProviderClientAndroidTest,
       MobileContextualSuggestionsDisabledForNonGoogleDse) {
  EnableMobileContextualSuggestions(
      omnibox_feature_configs::MobileContextualSuggestions::Arm::
          kTitleAskBottom);

  TemplateURLService* template_url_service =
      TemplateURLServiceFactory::GetForProfile(profile());
  TemplateURLData data;
  data.SetShortName(u"Custom");
  data.SetKeyword(u"custom");
  data.SetURL("https://custom.example.com/search?q={searchTerms}");
  TemplateURL* custom_turl =
      template_url_service->Add(std::make_unique<TemplateURL>(data));
  template_url_service->SetUserSelectedDefaultSearchProvider(custom_turl);

  EXPECT_FALSE(client_->CanOpenCoBrowsePanelWithoutLens());
  EXPECT_FALSE(client_->CanFulfillContextualSuggestionsWithoutLens());
  EXPECT_FALSE(client_->ShouldOpenCoBrowsePanel());
}

TEST_F(ChromeAutocompleteProviderClientAndroidTest,
       MobileContextualSuggestionsRequiresAimAndFuseboxEligibility) {
  EnableMobileContextualSuggestions(
      omnibox_feature_configs::MobileContextualSuggestions::Arm::
          kTitleAskBottom);

  ON_CALL(*aim_eligibility_service_, IsAimEligible())
      .WillByDefault(testing::Return(false));
  EXPECT_FALSE(client_->CanOpenCoBrowsePanelWithoutLens());
  EXPECT_FALSE(client_->CanFulfillContextualSuggestionsWithoutLens());

  ON_CALL(*aim_eligibility_service_, IsAimEligible())
      .WillByDefault(testing::Return(true));
  ON_CALL(*aim_eligibility_service_, IsFuseboxEligible())
      .WillByDefault(testing::Return(false));
  EXPECT_FALSE(client_->CanOpenCoBrowsePanelWithoutLens());
  EXPECT_FALSE(client_->CanFulfillContextualSuggestionsWithoutLens());
}

TEST_F(ChromeAutocompleteProviderClientAndroidTest,
       MobileContextualSuggestionsRequiresContextSharingEnabled) {
  EnableMobileContextualSuggestions(
      omnibox_feature_configs::MobileContextualSuggestions::Arm::
          kTitleAskBottom);

  profile()->GetPrefs()->SetInteger(
      contextual_search::kSearchContentSharingSettings,
      static_cast<int>(
          contextual_search::SearchContentSharingSettingsValue::kDisabled));

  EXPECT_FALSE(client_->CanOpenCoBrowsePanelWithoutLens());
  EXPECT_FALSE(client_->CanFulfillContextualSuggestionsWithoutLens());
}

TEST_F(ChromeAutocompleteProviderClientAndroidTest,
       MobileContextualSuggestionsRequiresHttpOrHttpsScheme) {
  EnableMobileContextualSuggestions(
      omnibox_feature_configs::MobileContextualSuggestions::Arm::
          kTitleAskBottom);

  content::WebContentsTester::For(web_contents())
      ->NavigateAndCommit(GURL("file:///tmp/test.html"));
  EXPECT_FALSE(client_->CanOpenCoBrowsePanelWithoutLens());
  EXPECT_FALSE(client_->CanFulfillContextualSuggestionsWithoutLens());

  content::WebContentsTester::For(web_contents())
      ->NavigateAndCommit(GURL("chrome://settings"));
  EXPECT_FALSE(client_->CanOpenCoBrowsePanelWithoutLens());
  EXPECT_FALSE(client_->CanFulfillContextualSuggestionsWithoutLens());

  content::WebContentsTester::For(web_contents())
      ->NavigateAndCommit(GURL("http://example.com/"));
  EXPECT_TRUE(client_->CanOpenCoBrowsePanelWithoutLens());
  EXPECT_TRUE(client_->CanFulfillContextualSuggestionsWithoutLens());
}

TEST_F(ChromeAutocompleteProviderClientAndroidTest,
       MobileContextualSuggestionsRequiresNonNullWebContents) {
  EnableMobileContextualSuggestions(
      omnibox_feature_configs::MobileContextualSuggestions::Arm::
          kTitleAskBottom);

  ChromeAutocompleteProviderClient null_wc_client(
      profile(),
      base::BindRepeating([]() -> content::WebContents* { return nullptr; }));

  EXPECT_FALSE(null_wc_client.CanOpenCoBrowsePanelWithoutLens());
  EXPECT_FALSE(null_wc_client.CanFulfillContextualSuggestionsWithoutLens());
}
#endif  // BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
class ChromeAutocompleteProviderClientTest : public testing::Test {
 protected:
  ChromeAutocompleteProviderClientTest() {
    feature_list_.InitWithFeatures(
        {features::kAgents, extensions_features::kApiAgent}, {});
  }

  scoped_refptr<const extensions::Extension> BuildAgentExtension(
      const char* name) {
    return extensions::ExtensionBuilder(name)
        .SetManifestKey("agent", base::DictValue())
        .Build();
  }

  base::test::ScopedFeatureList feature_list_;
  content::BrowserTaskEnvironment task_environment_;
  TestingProfile profile_;
};

TEST_F(ChromeAutocompleteProviderClientTest, IsFeaturedAgentSearchEnabled) {
  ChromeAutocompleteProviderClient client(&profile_);

  {
    base::test::ScopedFeatureList both_enabled;
    both_enabled.InitWithFeatures(
        {features::kAgents, omnibox::kFeaturedAgentExtensionSearch}, {});
#if BUILDFLAG(IS_ANDROID)
    EXPECT_FALSE(client.IsFeaturedAgentSearchEnabled());
#else
    EXPECT_TRUE(client.IsFeaturedAgentSearchEnabled());
#endif

    // Off-the-record and other non-regular profiles (such as Guest) are
    // excluded to match IsAgentExtensionEnabled().
    Profile* otr_profile =
        profile_.GetPrimaryOTRProfile(/*create_if_needed=*/true);
    ChromeAutocompleteProviderClient otr_client(otr_profile);
    EXPECT_FALSE(otr_client.IsFeaturedAgentSearchEnabled());

    std::unique_ptr<TestingProfile> guest_profile =
        TestingProfile::Builder().SetGuestSession().Build();
    ASSERT_FALSE(guest_profile->IsOffTheRecord());
    ChromeAutocompleteProviderClient guest_client(guest_profile.get());
    EXPECT_FALSE(guest_client.IsFeaturedAgentSearchEnabled());
  }

  {
    base::test::ScopedFeatureList omnibox_flag_disabled;
    omnibox_flag_disabled.InitWithFeatures(
        {features::kAgents}, {omnibox::kFeaturedAgentExtensionSearch});
    EXPECT_FALSE(client.IsFeaturedAgentSearchEnabled());
  }

  {
    base::test::ScopedFeatureList agents_flag_disabled;
    agents_flag_disabled.InitWithFeatures(
        {omnibox::kFeaturedAgentExtensionSearch}, {features::kAgents});
    EXPECT_FALSE(client.IsFeaturedAgentSearchEnabled());
  }
}

TEST_F(ChromeAutocompleteProviderClientTest,
       IsAgentExtensionEnabled_RegularProfile) {
  auto* registry = extensions::ExtensionRegistry::Get(&profile_);
  scoped_refptr<const extensions::Extension> enabled_agent =
      BuildAgentExtension("Enabled Agent");
  scoped_refptr<const extensions::Extension> disabled_agent =
      BuildAgentExtension("Disabled Agent");
  scoped_refptr<const extensions::Extension> regular_extension =
      extensions::ExtensionBuilder("Regular Extension").Build();

  registry->AddEnabled(enabled_agent);
  registry->AddDisabled(disabled_agent);
  registry->AddEnabled(regular_extension);

  ChromeAutocompleteProviderClient client(&profile_);
#if BUILDFLAG(IS_ANDROID)
  EXPECT_FALSE(client.IsAgentExtensionEnabled(enabled_agent->id()));
#else
  EXPECT_TRUE(client.IsAgentExtensionEnabled(enabled_agent->id()));
#endif
  EXPECT_FALSE(client.IsAgentExtensionEnabled(disabled_agent->id()));
  EXPECT_FALSE(client.IsAgentExtensionEnabled(regular_extension->id()));
  EXPECT_FALSE(client.IsAgentExtensionEnabled("unknown_extension_id"));
}

TEST_F(ChromeAutocompleteProviderClientTest,
       IsAgentExtensionEnabled_OffTheRecordProfile) {
  auto* registry = extensions::ExtensionRegistry::Get(&profile_);
  scoped_refptr<const extensions::Extension> agent_extension =
      BuildAgentExtension("Incognito Agent");
  registry->AddEnabled(agent_extension);
  extensions::ExtensionPrefs::Get(&profile_)->SetIsIncognitoEnabled(
      agent_extension->id(), true);

  Profile* otr_profile =
      profile_.GetPrimaryOTRProfile(/*create_if_needed=*/true);
  ChromeAutocompleteProviderClient otr_client(otr_profile);

  // AgentService is unavailable in Incognito, so agent extensions are always
  // disabled in off-the-record profiles even when Incognito-enabled.
  EXPECT_FALSE(otr_client.IsAgentExtensionEnabled(agent_extension->id()));

  // Non-OTR non-regular profiles (such as Guest) are also excluded.
  std::unique_ptr<TestingProfile> guest_profile =
      TestingProfile::Builder().SetGuestSession().Build();
  ASSERT_FALSE(guest_profile->IsOffTheRecord());
  extensions::ExtensionRegistry::Get(guest_profile.get())
      ->AddEnabled(agent_extension);
  ChromeAutocompleteProviderClient guest_client(guest_profile.get());
  EXPECT_FALSE(guest_client.IsAgentExtensionEnabled(agent_extension->id()));
}

TEST_F(ChromeAutocompleteProviderClientTest,
       IsAgentExtensionEnabled_FeaturesDisabled) {
  auto* registry = extensions::ExtensionRegistry::Get(&profile_);
  scoped_refptr<const extensions::Extension> agent_extension =
      BuildAgentExtension("Gated Agent");
  registry->AddEnabled(agent_extension);
  ChromeAutocompleteProviderClient client(&profile_);

  {
    base::test::ScopedFeatureList agents_disabled;
    agents_disabled.InitAndDisableFeature(features::kAgents);
    EXPECT_FALSE(client.IsAgentExtensionEnabled(agent_extension->id()));
  }

  {
    base::test::ScopedFeatureList api_agent_disabled;
    api_agent_disabled.InitAndDisableFeature(extensions_features::kApiAgent);
    scoped_refptr<const extensions::Extension> unparsed_agent =
        BuildAgentExtension("Unparsed Agent");
    registry->AddEnabled(unparsed_agent);
    EXPECT_FALSE(client.IsAgentExtensionEnabled(unparsed_agent->id()));
  }
}
#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE)

}  // namespace
