// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/autocomplete/chrome_autocomplete_provider_client.h"

#include <memory>

#include "base/android/device_info.h"
#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/autocomplete/aim_eligibility_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "components/contextual_search/pref_names.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/omnibox/browser/mock_aim_eligibility_service.h"
#include "components/omnibox/common/omnibox_feature_configs.h"
#include "components/omnibox/common/omnibox_features.h"
#include "components/prefs/pref_service.h"
#include "components/search_engines/template_url.h"
#include "components/search_engines/template_url_data.h"
#include "components/search_engines/template_url_service.h"
#include "content/public/test/web_contents_tester.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace {

std::unique_ptr<KeyedService> BuildMockAimEligibilityService(
    content::BrowserContext* context) {
  auto* profile = Profile::FromBrowserContext(context);
  return std::make_unique<testing::NiceMock<MockAimEligibilityService>>(
      *profile->GetPrefs(), TemplateURLServiceFactory::GetForProfile(profile),
      /*url_loader_factory=*/nullptr, /*identity_manager=*/nullptr);
}

}  // namespace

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
