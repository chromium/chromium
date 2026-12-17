// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/new_tab_page/action_chips/action_chips_eligibility.h"

#include <memory>

#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/autocomplete/aim_eligibility_service_factory.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/browser/ui/webui/new_tab_page/composebox/variations/composebox_fieldtrial.h"
#include "chrome/test/base/scoped_browser_locale.h"
#include "chrome/test/base/testing_profile.h"
#include "components/omnibox/browser/fake_autocomplete_provider_client.h"
#include "components/omnibox/browser/mock_aim_eligibility_service.h"
#include "components/omnibox/common/omnibox_features.h"
#include "components/search/ntp_features.h"
#include "components/search_engines/template_url.h"
#include "components/search_engines/template_url_data.h"
#include "components/search_engines/template_url_service.h"
#include "content/public/test/browser_task_environment.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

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

}  // namespace
}  // namespace action_chips
