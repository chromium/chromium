// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/features/features.h"

#import <memory>
#import <optional>
#import <string_view>
#import <utility>

#import "base/feature_list.h"
#import "base/i18n/language_tag.h"
#import "base/i18n/tag_converters.h"
#import "base/ios/ios_util.h"
#import "base/metrics/field_trial.h"
#import "base/test/scoped_feature_list.h"
#import "base/test/task_environment.h"
#import "base/time/time.h"
#import "components/application_locale_storage/application_locale_storage.h"
#import "ios/chrome/app/background_mode_buildflags.h"
#import "ios/chrome/app/background_task/features.h"
#import "ios/chrome/browser/intelligence/actor/tools/utils/actor_tool_utils.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_variations_service.h"
#import "ios/chrome/test/testing_application_context.h"
#import "ios/web/common/features.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "ui/base/device_form_factor.h"

class ActorFeaturesTest : public PlatformTest {
 protected:
  void TearDown() override {
    if (original_locale_.has_value()) {
      TestingApplicationContext::GetGlobal()
          ->GetApplicationLocaleStorage()
          ->SetTag(*original_locale_);
    }
    PlatformTest::TearDown();
  }

  // Configures `base::FeatureList`'s startup variation country and the
  // application locale, restoring the original locale in `TearDown()`.
  void SetVariationCountryAndLocale(std::string_view country,
                                    base::i18n::LanguageTag locale) {
    auto feature_list = std::make_unique<base::FeatureList>();
    feature_list->SetVariationCountry(country);
    variation_country_feature_list_.InitWithFeatureList(
        std::move(feature_list));

    ApplicationLocaleStorage* locale_storage =
        TestingApplicationContext::GetGlobal()->GetApplicationLocaleStorage();
    if (!original_locale_.has_value()) {
      original_locale_ = locale_storage->GetTag();
    }
    locale_storage->SetTag(locale);
  }

  base::test::ScopedFeatureList variation_country_feature_list_;
  base::test::TaskEnvironment task_environment_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  std::optional<base::i18n::LanguageTag> original_locale_;
};

TEST_F(ActorFeaturesTest, IsActorEnabledDefault) {
  EXPECT_FALSE(IsActorEnabled());
}

TEST_F(ActorFeaturesTest, IsToolDisabled_Default) {
  base::test::ScopedFeatureList scoped_feature_list;

  scoped_feature_list.InitAndEnableFeature(kActorTools);
  // Arbitrarily select kClick to test that tools are enabled by default.
  EXPECT_FALSE(IsToolDisabled(optimization_guide::proto::Action::kClick));
}

TEST_F(ActorFeaturesTest, IsToolDisabled_ToolDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;

  base::FieldTrialParams params;
  params["DisabledTools"] = "ClickTool,TypeTool";
  scoped_feature_list.InitAndEnableFeatureWithParameters(kActorTools, params);

  EXPECT_TRUE(IsToolDisabled(optimization_guide::proto::Action::kClick));
  EXPECT_TRUE(IsToolDisabled(optimization_guide::proto::Action::kType));
  // ScrollTool is NOT in the disabled list, so it should be enabled.
  EXPECT_FALSE(IsToolDisabled(optimization_guide::proto::Action::kScroll));
}

TEST_F(ActorFeaturesTest, IsToolDisabled_ToolNotSet) {
  base::test::ScopedFeatureList scoped_feature_list;

  scoped_feature_list.InitAndEnableFeature(kActorTools);
  EXPECT_TRUE(
      IsToolDisabled(optimization_guide::proto::Action::ACTION_NOT_SET));
}

// Tests that the tab observation PageContext timeout honors the feature
// parameter override.
TEST_F(ActorFeaturesTest, TabObservationPageContextTimeout_ParamOverride) {
  base::test::ScopedFeatureList scoped_feature_list;

  base::FieldTrialParams params;
  params["ActorTabObservationPageContextTimeout"] = "7s";
  scoped_feature_list.InitAndEnableFeatureWithParameters(kGeminiActor, params);
  EXPECT_EQ(base::Seconds(7), GetActorTabObservationPageContextTimeout());
}

// Tests that `ActorDisablesInputDuringActuation()` returns false when
// `kActorTools` is disabled.
TEST_F(ActorFeaturesTest, ActorDisablesInputDuringActuation_ActorDisabled) {
  EXPECT_FALSE(ActorDisablesInputDuringActuation());
}

// Tests that `ActorDisablesInputDuringActuation()` returns true by default when
// `kActorTools` is enabled.
TEST_F(ActorFeaturesTest, ActorDisablesInputDuringActuation_Default) {
  base::test::ScopedFeatureList scoped_feature_list;

  scoped_feature_list.InitAndEnableFeature(kActorTools);
  EXPECT_TRUE(ActorDisablesInputDuringActuation());
}

// Tests that `ActorDisablesInputDuringActuation()` returns false when
// `kActorToolsDisableInputDuringActuationParam` is set to "false".
TEST_F(ActorFeaturesTest, ActorDisablesInputDuringActuation_DisabledViaParam) {
  base::test::ScopedFeatureList scoped_feature_list;

  scoped_feature_list.InitAndEnableFeatureWithParameters(
      kActorTools, {{kActorToolsDisableInputDuringActuationParam, "false"}});
  EXPECT_FALSE(ActorDisablesInputDuringActuation());
}

// Tests that `IsActorTimeOfUseValidationEnabled()` returns false when
// `kActorTools` is disabled.
TEST_F(ActorFeaturesTest, IsActorTimeOfUseValidationEnabled_ActorDisabled) {
  EXPECT_FALSE(IsActorTimeOfUseValidationEnabled());
}

// Tests that `IsActorTimeOfUseValidationEnabled()` returns true by default when
// `kActorTools` is enabled.
TEST_F(ActorFeaturesTest, IsActorTimeOfUseValidationEnabled_Default) {
  base::test::ScopedFeatureList scoped_feature_list;

  scoped_feature_list.InitAndEnableFeature(kActorTools);
  EXPECT_TRUE(IsActorTimeOfUseValidationEnabled());
}

// Tests that `IsActorTimeOfUseValidationEnabled()` returns false when
// `kActorToolsTimeOfUseValidationParam` is set to "false".
TEST_F(ActorFeaturesTest, IsActorTimeOfUseValidationEnabled_DisabledViaParam) {
  base::test::ScopedFeatureList scoped_feature_list;

  scoped_feature_list.InitAndEnableFeatureWithParameters(
      kActorTools, {{kActorToolsTimeOfUseValidationParam, "false"}});
  EXPECT_FALSE(IsActorTimeOfUseValidationEnabled());
}

TEST_F(ActorFeaturesTest, IsPageActionMenuEnabled_Default) {
  EXPECT_FALSE(IsPageActionMenuEnabled());
}

TEST_F(ActorFeaturesTest, IsPageActionMenuEnabled_FeatureFlagEnabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(kPageActionMenu);
  EXPECT_TRUE(IsPageActionMenuEnabled());
}

TEST_F(ActorFeaturesTest, IsPageActionMenuEnabled_KillSwitchEnabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures({kGeminiKillSwitch, kPageActionMenu},
                                       {});
  EXPECT_FALSE(IsPageActionMenuEnabled());
}

// Tests that `IsPageActionMenuEnabled()` returns true for a launched variation
// country and launched application locale.
TEST_F(ActorFeaturesTest, IsPageActionMenuEnabled_EnabledLocale) {
  SetVariationCountryAndLocale("ca", base::i18n::GetKnownLanguageTag("zh-TW"));
  EXPECT_TRUE(IsPageActionMenuEnabled());
}

// Tests that `IsPageActionMenuEnabled()` returns false for a launched variation
// country when the application locale is unlaunched.
TEST_F(ActorFeaturesTest, IsPageActionMenuEnabled_DisabledLocale) {
  SetVariationCountryAndLocale(
      "us", base::i18n::GetLanguageTagFromString("xx-XX").value());
  EXPECT_FALSE(IsPageActionMenuEnabled());
}

// Tests that `IsPageActionMenuEnabled()` returns false for an unlaunched
// variation country even when the application locale is launched.
TEST_F(ActorFeaturesTest, IsPageActionMenuEnabled_UnlaunchedCountry) {
  SetVariationCountryAndLocale("fr", base::i18n::GetKnownLanguageTag("en-US"));
  EXPECT_FALSE(IsPageActionMenuEnabled());
}

// Tests that explicitly disabling `kPageActionMenu` overrides default
// enablement for a launched variation country and locale.
TEST_F(ActorFeaturesTest,
       IsPageActionMenuEnabled_ExplicitDisableOverridesLaunchedCountry) {
  SetVariationCountryAndLocale("us", base::i18n::GetKnownLanguageTag("en-US"));
  ASSERT_TRUE(IsPageActionMenuEnabled());

  base::test::ScopedFeatureList override_feature_list;
  override_feature_list.InitAndDisableFeature(kPageActionMenu);

  EXPECT_FALSE(IsPageActionMenuEnabled());
}

// Tests that explicitly enabling `kPageActionMenu` overrides both an unlaunched
// variation country and an unlaunched application locale.
TEST_F(ActorFeaturesTest,
       IsPageActionMenuEnabled_ExplicitEnableOverridesUnlaunchedCountryLocale) {
  SetVariationCountryAndLocale(
      "fr", base::i18n::GetLanguageTagFromString("xx-XX").value());
  ASSERT_FALSE(IsPageActionMenuEnabled());

  base::test::ScopedFeatureList override_feature_list;
  override_feature_list.InitAndEnableFeature(kPageActionMenu);

  EXPECT_TRUE(IsPageActionMenuEnabled());
}

// Tests that enabling `kGeminiKillSwitch` disables `IsPageActionMenuEnabled()`
// even for a launched variation country and locale.
TEST_F(ActorFeaturesTest,
       IsPageActionMenuEnabled_KillSwitchOverridesLaunchedCountry) {
  SetVariationCountryAndLocale("us", base::i18n::GetKnownLanguageTag("en-US"));
  ASSERT_TRUE(IsPageActionMenuEnabled());

  base::test::ScopedFeatureList kill_switch_feature_list;
  kill_switch_feature_list.InitAndEnableFeature(kGeminiKillSwitch);

  EXPECT_FALSE(IsPageActionMenuEnabled());
}

// Tests that when no variation country is known at startup, a mid-session
// `VariationsService` update to a launched country does not flip
// `IsPageActionMenuEnabled()` to true.
TEST_F(ActorFeaturesTest,
       IsPageActionMenuEnabled_MidSessionCountryUpdateDoesNotEnable) {
  SetVariationCountryAndLocale("", base::i18n::GetKnownLanguageTag("en-US"));
  ASSERT_FALSE(IsPageActionMenuEnabled());

  IOSChromeScopedTestingVariationsService scoped_variations_service;
  scoped_variations_service.Get()->OverrideStoredPermanentCountry("us");
  EXPECT_FALSE(IsPageActionMenuEnabled());
}

// Tests that when a launched variation country is known at startup, a
// mid-session `VariationsService` update to an unlaunched country does not flip
// `IsPageActionMenuEnabled()` to false.
TEST_F(ActorFeaturesTest,
       IsPageActionMenuEnabled_MidSessionCountryUpdateDoesNotDisable) {
  SetVariationCountryAndLocale("us", base::i18n::GetKnownLanguageTag("en-US"));
  ASSERT_TRUE(IsPageActionMenuEnabled());

  IOSChromeScopedTestingVariationsService scoped_variations_service;
  scoped_variations_service.Get()->OverrideStoredPermanentCountry("fr");
  EXPECT_TRUE(IsPageActionMenuEnabled());
}

// Test that zero-state suggestions are disabled by default when PageActionMenu
// is disabled.
TEST_F(ActorFeaturesTest, IsZeroStateSuggestionsEnabled_Default) {
  EXPECT_FALSE(IsZeroStateSuggestionsEnabled());
}

// Test that zero-state suggestions are enabled by default when PageActionMenu
// is enabled.
TEST_F(ActorFeaturesTest, IsZeroStateSuggestionsEnabled_WithPageActionMenu) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(kPageActionMenu);
  EXPECT_TRUE(IsZeroStateSuggestionsEnabled());
}

// Test that zero-state suggestions are disabled when the feature flag is
// explicitly disabled.
TEST_F(ActorFeaturesTest, IsZeroStateSuggestionsEnabled_FeatureFlagDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures({kPageActionMenu},
                                       {kZeroStateSuggestions});
  EXPECT_FALSE(IsZeroStateSuggestionsEnabled());
}

TEST_F(ActorFeaturesTest, IsGeminiLuminousEnabled_DefaultWithoutPAM) {
  EXPECT_FALSE(IsGeminiLuminousEnabled());
}

TEST_F(ActorFeaturesTest, IsGeminiLuminousEnabled_WithPageActionMenu) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(kPageActionMenu);
  EXPECT_TRUE(IsGeminiLuminousEnabled());
}

TEST_F(ActorFeaturesTest, IsGeminiLuminousEnabled_FeatureFlagDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures({kPageActionMenu}, {kGeminiLuminous});
  EXPECT_FALSE(IsGeminiLuminousEnabled());
}

TEST_F(ActorFeaturesTest, IsGeminiExperimentalGuidedOnboardingEnabled) {
  // Disabled by default.
  EXPECT_FALSE(IsGeminiExperimentalGuidedOnboardingEnabled());
  EXPECT_FALSE(ShouldForceGeminiExperimentalGuidedOnboarding());

  // Disabled without PageActionMenu dependency.
  {
    base::test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitAndEnableFeature(
        kGeminiExperimentalGuidedOnboarding);
    EXPECT_FALSE(IsGeminiExperimentalGuidedOnboardingEnabled());
    EXPECT_FALSE(ShouldForceGeminiExperimentalGuidedOnboarding());
  }

  // Enabled when PageActionMenu and feature are enabled.
  {
    base::test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitWithFeatures(
        {kPageActionMenu, kGeminiExperimentalGuidedOnboarding}, {});
    EXPECT_TRUE(IsGeminiExperimentalGuidedOnboardingEnabled());
    EXPECT_FALSE(ShouldForceGeminiExperimentalGuidedOnboarding());
  }

  // Forced when force param is enabled with PageActionMenu.
  {
    base::test::ScopedFeatureList scoped_feature_list;
    base::FieldTrialParams params;
    params[kGeminiExperimentalGuidedOnboardingForceParam] = "true";
    scoped_feature_list.InitWithFeaturesAndParameters(
        {{kPageActionMenu, {}}, {kGeminiExperimentalGuidedOnboarding, params}},
        {});
    EXPECT_TRUE(IsGeminiExperimentalGuidedOnboardingEnabled());
    EXPECT_TRUE(ShouldForceGeminiExperimentalGuidedOnboarding());
  }
}

// Tests that Gemini Actor is enabled on non-Duo iPhones and disabled on iPad
// and iPhone Duo when `kGeminiActorAllFormFactors` is disabled.
TEST_F(ActorFeaturesTest, GeminiActorAllFormFactors_FeatureFlagDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kPageActionMenu, kActorTools, kGeminiActor},
      {kGeminiActorAllFormFactors});

  // Spelled out rather than calling `IsGeminiActorFormFactorSupported()`, so
  // that it is verified against an independent expectation.
  const bool is_supported_form_factor =
      ui::GetDeviceFormFactor() != ui::DEVICE_FORM_FACTOR_TABLET &&
      !IsDuoDevice();
  EXPECT_EQ(is_supported_form_factor, IsGeminiActorFormFactorSupported());
  EXPECT_EQ(is_supported_form_factor, IsGeminiActorEnabled());
}

// Tests that enabling `kGeminiActorAllFormFactors` allows Gemini Actor on all
// form factors, while still requiring `kGeminiActor` and its prerequisites.
TEST_F(ActorFeaturesTest, GeminiActorAllFormFactors_FeatureFlagEnabled) {
  {
    base::test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitWithFeatures({kGeminiActorAllFormFactors},
                                         {kGeminiActor});
    EXPECT_TRUE(IsGeminiActorFormFactorSupported());
    EXPECT_FALSE(IsGeminiActorEnabled());
  }

  {
    base::test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitWithFeatures(
        {kPageActionMenu, kActorTools, kGeminiActor,
         kGeminiActorAllFormFactors},
        {});
    EXPECT_TRUE(IsGeminiActorFormFactorSupported());
    EXPECT_TRUE(IsGeminiActorEnabled());
  }
}

// Tests that Gemini Actor backgrounding follows the continued-processing flag
// on supported form factors on iOS 27+, and is always false before iOS 27.
// Only one OS branch runs on a given simulator.
TEST_F(ActorFeaturesTest, TestGeminiActorBackgroundingEnabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kPageActionMenu, kActorTools, kGeminiActor,
       kEnableBackgroundContinuedProcessing},
      {});

  const bool is_unsupported_environment =
      !base::ios::IsRunningOnIOS27OrLater() ||
      !IsGeminiActorFormFactorSupported();
  if (is_unsupported_environment) {
    EXPECT_FALSE(IsGeminiActorBackgroundingEnabled());
  } else {
    EXPECT_EQ(IsBackgroundContinuedProcessingEnabled(),
              IsGeminiActorBackgroundingEnabled());
  }
}

// Tests that `IsGeminiActorBackgroundingEnabled()` activates the underlying
// feature flags' field trials only on iOS 27+ on supported form factors, and
// leaves them inactive before iOS 27 or on unsupported form factors.
TEST_F(ActorFeaturesTest,
       GeminiActorBackgroundingActivatesFieldTrialsOnlyWhenSupported) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeaturesAndParameters(
      {{kPageActionMenu, {}},
       {kActorTools, {}},
       {kGeminiActor, {}},
       {kEnableBackgroundContinuedProcessing, {}}},
      {});

  base::FieldTrial* page_action_menu_trial =
      base::FeatureList::GetFieldTrial(kPageActionMenu);
  base::FieldTrial* actor_tools_trial =
      base::FeatureList::GetFieldTrial(kActorTools);
  base::FieldTrial* gemini_actor_trial =
      base::FeatureList::GetFieldTrial(kGeminiActor);
  base::FieldTrial* continued_processing_trial =
      base::FeatureList::GetFieldTrial(kEnableBackgroundContinuedProcessing);
  ASSERT_NE(page_action_menu_trial, nullptr);
  ASSERT_NE(actor_tools_trial, nullptr);
  ASSERT_NE(gemini_actor_trial, nullptr);
  ASSERT_NE(continued_processing_trial, nullptr);

  EXPECT_FALSE(base::FieldTrialList::IsTrialActive(
      page_action_menu_trial->trial_name()));
  EXPECT_FALSE(
      base::FieldTrialList::IsTrialActive(actor_tools_trial->trial_name()));
  EXPECT_FALSE(
      base::FieldTrialList::IsTrialActive(gemini_actor_trial->trial_name()));
  EXPECT_FALSE(base::FieldTrialList::IsTrialActive(
      continued_processing_trial->trial_name()));

  IsGeminiActorBackgroundingEnabled();

  const bool is_unsupported_environment =
      !base::ios::IsRunningOnIOS27OrLater() ||
      !IsGeminiActorFormFactorSupported();
  if (is_unsupported_environment) {
    EXPECT_FALSE(base::FieldTrialList::IsTrialActive(
        page_action_menu_trial->trial_name()));
    EXPECT_FALSE(
        base::FieldTrialList::IsTrialActive(actor_tools_trial->trial_name()));
    EXPECT_FALSE(
        base::FieldTrialList::IsTrialActive(gemini_actor_trial->trial_name()));
    EXPECT_FALSE(base::FieldTrialList::IsTrialActive(
        continued_processing_trial->trial_name()));
  } else {
    EXPECT_TRUE(base::FieldTrialList::IsTrialActive(
        page_action_menu_trial->trial_name()));
    EXPECT_TRUE(
        base::FieldTrialList::IsTrialActive(actor_tools_trial->trial_name()));
    EXPECT_TRUE(
        base::FieldTrialList::IsTrialActive(gemini_actor_trial->trial_name()));
#if BUILDFLAG(IOS_BACKGROUND_CONTINUED_PROCESSING_ENABLED)
    EXPECT_TRUE(base::FieldTrialList::IsTrialActive(
        continued_processing_trial->trial_name()));
#else
    EXPECT_FALSE(base::FieldTrialList::IsTrialActive(
        continued_processing_trial->trial_name()));
#endif
  }
}

// Tests that Gemini Actor backgrounding returns false when explicitly disabled
// via parameter.
TEST_F(ActorFeaturesTest, TestGeminiActorBackgroundingDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  base::FieldTrialParams params;
  params[kGeminiActorBackgroundingParam] = "false";
  scoped_feature_list.InitWithFeaturesAndParameters(
      {{kPageActionMenu, {}},
       {kActorTools, {}},
       {kEnableBackgroundContinuedProcessing, {}},
       {kGeminiActor, params}},
      {});
  EXPECT_FALSE(IsGeminiActorBackgroundingEnabled());
}

// Tests that Gemini Actor backgrounding returns false when
// `kEnableBackgroundContinuedProcessing` is disabled.
TEST_F(ActorFeaturesTest, TestGeminiActorBackgroundingFeatureDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kPageActionMenu, kActorTools, kGeminiActor},
      {kEnableBackgroundContinuedProcessing});
  EXPECT_FALSE(IsGeminiActorBackgroundingEnabled());
}

// Tests that page stability is disabled by default when `kActorTools` is
// disabled.
TEST_F(ActorFeaturesTest, IsPageStabilityEnabled_Default) {
  EXPECT_FALSE(IsPageStabilityEnabled());
}

// Tests that page stability is enabled by default when `kActorTools` is
// enabled.
TEST_F(ActorFeaturesTest, IsPageStabilityEnabled_WithActorTools) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(kActorTools);
  EXPECT_TRUE(IsPageStabilityEnabled());
}

// Tests that page stability can be disabled via feature parameter when
// `kActorTools` is enabled.
TEST_F(ActorFeaturesTest, IsPageStabilityEnabled_FeatureParamDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      kActorTools, {{kActorToolsPageStabilityParam, "false"}});
  EXPECT_FALSE(IsPageStabilityEnabled());
}

// Tests that `IsGeminiLiveEnabled()` is false by default when bottom sheet
// migration is enabled and `kEnableGeminiLiveInBottomSheet` is disabled.
TEST_F(ActorFeaturesTest,
       IsGeminiLiveEnabled_DisabledByDefaultInBottomSheetMigration) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kPageActionMenu, kGeminiLive, kAssistantContainer,
       kIOSGeminiBottomSheetMigration},
      {});
  EXPECT_FALSE(IsGeminiLiveEnabled());
}

// Tests that `IsGeminiLiveEnabled()` relies on `kGeminiLive` when
// `kIOSGeminiBottomSheetMigration` is disabled.
TEST_F(ActorFeaturesTest,
       IsGeminiLiveEnabled_EnabledWithoutBottomSheetMigration) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kPageActionMenu, kGeminiLive},
      {kIOSGeminiBottomSheetMigration, kEnableGeminiLiveInBottomSheet});
  EXPECT_TRUE(IsGeminiLiveEnabled());
}

// Tests that `IsGeminiLiveEnabled()` is false when
// `kIOSGeminiBottomSheetMigration` and `kGeminiLive` are disabled, even when
// `kEnableGeminiLiveInBottomSheet` is enabled.
TEST_F(ActorFeaturesTest,
       IsGeminiLiveEnabled_DisabledWithoutBottomSheetMigrationWhenLiveOff) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kPageActionMenu, kEnableGeminiLiveInBottomSheet},
      {kIOSGeminiBottomSheetMigration, kGeminiLive});
  EXPECT_FALSE(IsGeminiLiveEnabled());
}

// Tests that `kEnableGeminiLiveInBottomSheet` allows Gemini Live when
// `IsIOSGeminiBottomSheetMigrationEnabled()` and `kGeminiLive` are enabled.
TEST_F(ActorFeaturesTest,
       IsGeminiLiveEnabled_EnabledInBottomSheetWhenFlagEnabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kPageActionMenu, kGeminiLive, kAssistantContainer,
       kIOSGeminiBottomSheetMigration, kEnableGeminiLiveInBottomSheet},
      {});
  EXPECT_TRUE(IsGeminiLiveEnabled());
}

// Tests that `kEnableGeminiLiveInBottomSheet` alone does not enable Gemini Live
// in bottom sheet migration when `kGeminiLive` is disabled.
TEST_F(ActorFeaturesTest,
       IsGeminiLiveEnabled_DisabledInBottomSheetWhenGeminiLiveOff) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kPageActionMenu, kAssistantContainer, kIOSGeminiBottomSheetMigration,
       kEnableGeminiLiveInBottomSheet},
      {kGeminiLive});
  EXPECT_FALSE(IsGeminiLiveEnabled());
}

// Tests that `IsActorSustainedPageModeEnabled()` is false by
// default, even when `web::features::kSustainedPageMode` and
// `kActorTools` are enabled.
TEST_F(ActorFeaturesTest, SustainedPageModeDisabledByDefault) {
  EXPECT_FALSE(IsActorSustainedPageModeEnabled());

  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {web::features::kSustainedPageMode, kActorTools}, {});
  EXPECT_FALSE(IsActorSustainedPageModeEnabled());
}

// Tests that `IsActorSustainedPageModeEnabled()` returns false
// when `kActorSustainedPageMode` is enabled without `kActorTools`.
TEST_F(ActorFeaturesTest, SustainedPageModeRequiresActorTools) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {web::features::kSustainedPageMode, kActorSustainedPageMode},
      {kActorTools});
  EXPECT_FALSE(IsActorSustainedPageModeEnabled());
}

// Fixture without a task environment so sustained-page feature tests can scope
// `base::test::ScopedFeatureList` overrides directly without racing worker
// threads.
class ActorSustainedPageModeFeaturesTest : public PlatformTest {
 protected:
  // Returns the actor feature and its entry timing override.
  static base::test::FeatureRefAndParams WithEntryTiming(const char* timing) {
    return {kActorSustainedPageMode,
            {{kActorSustainedPageModeEntryTimingParam, timing}}};
  }

  base::test::ScopedFeatureList feature_list_;
};

// Tests that `IsActorSustainedPageModeEnabled()` returns false
// when `web::features::kSustainedPageMode` is disabled.
TEST_F(ActorSustainedPageModeFeaturesTest,
       SustainedPageModeRequiresWebFeature) {
  feature_list_.InitWithFeatures({kActorTools, kActorSustainedPageMode},
                                 {web::features::kSustainedPageMode});
  EXPECT_FALSE(IsActorSustainedPageModeEnabled());
}

// Tests that background entry is disabled by default.
TEST_F(ActorSustainedPageModeFeaturesTest, EntryTimingDisabledByDefault) {
  EXPECT_EQ(ActorSustainedPageModeEntryTiming::kNever,
            GetActorSustainedPageModeEntryTiming());
}

// Tests that enabled tabs enter on backgrounding unless configured otherwise.
TEST_F(ActorSustainedPageModeFeaturesTest,
       EntryTimingDefaultsToOnSceneBackgroundWhenEnabled) {
  feature_list_.InitWithFeatures(
      {web::features::kSustainedPageMode, kActorTools, kActorSustainedPageMode},
      {});

  EXPECT_EQ(ActorSustainedPageModeEntryTiming::kOnSceneBackground,
            GetActorSustainedPageModeEntryTiming());
}

// Tests that `on_scene_background` selects background entry.
TEST_F(ActorSustainedPageModeFeaturesTest, EntryTimingOnSceneBackground) {
  feature_list_.InitWithFeaturesAndParameters(
      {{web::features::kSustainedPageMode, {}},
       {kActorTools, {}},
       WithEntryTiming(kActorSustainedPageModeEntryTimingOnSceneBackground)},
      {});

  EXPECT_EQ(ActorSustainedPageModeEntryTiming::kOnSceneBackground,
            GetActorSustainedPageModeEntryTiming());
}

// Tests that `never` prevents entry even when all features are enabled.
TEST_F(ActorSustainedPageModeFeaturesTest, EntryTimingNever) {
  feature_list_.InitWithFeaturesAndParameters(
      {{web::features::kSustainedPageMode, {}},
       {kActorTools, {}},
       WithEntryTiming(kActorSustainedPageModeEntryTimingNever)},
      {});

  EXPECT_EQ(ActorSustainedPageModeEntryTiming::kNever,
            GetActorSustainedPageModeEntryTiming());
}

// Tests that the background entry option has no effect without actor tools.
TEST_F(ActorSustainedPageModeFeaturesTest, EntryTimingRequiresActorTools) {
  feature_list_.InitWithFeaturesAndParameters(
      {{web::features::kSustainedPageMode, {}},
       WithEntryTiming(kActorSustainedPageModeEntryTimingOnSceneBackground)},
      {kActorTools});

  EXPECT_EQ(ActorSustainedPageModeEntryTiming::kNever,
            GetActorSustainedPageModeEntryTiming());
}

// Tests that enabling only the web feature and actor tools prevents entry.
TEST_F(ActorSustainedPageModeFeaturesTest, EntryTimingRequiresActorFeature) {
  feature_list_.InitWithFeatures(
      {web::features::kSustainedPageMode, kActorTools},
      {kActorSustainedPageMode});

  EXPECT_EQ(ActorSustainedPageModeEntryTiming::kNever,
            GetActorSustainedPageModeEntryTiming());
}

// Tests that the background entry option has no effect without the web feature.
TEST_F(ActorSustainedPageModeFeaturesTest, EntryTimingRequiresWebFeature) {
  feature_list_.InitWithFeaturesAndParameters(
      {{kActorTools, {}},
       WithEntryTiming(kActorSustainedPageModeEntryTimingOnSceneBackground)},
      {web::features::kSustainedPageMode});

  EXPECT_EQ(ActorSustainedPageModeEntryTiming::kNever,
            GetActorSustainedPageModeEntryTiming());
}

// Tests that `IsActorSustainedPageModeEnabled()` returns true when
// `web::features::kSustainedPageMode`, `kActorTools`, and
// `kActorSustainedPageMode` are enabled, even when
// `kPageActionMenu`, `kGeminiActor`, and `kEnableBackgroundContinuedProcessing`
// are disabled.
TEST_F(ActorFeaturesTest, SustainedPageModeIgnoresProviderSpecificFlags) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {web::features::kSustainedPageMode, kActorTools, kActorSustainedPageMode},
      {kPageActionMenu, kGeminiActor, kEnableBackgroundContinuedProcessing});
  EXPECT_TRUE(IsActorSustainedPageModeEnabled());
}

// Tests that `GetIOSGeminiBottomSheetInitialInputPlateFocus()` returns
// `kNever` when `kIOSGeminiBottomSheetMigration` is disabled even when
// `kAssistantContainer` is enabled.
TEST_F(ActorFeaturesTest,
       GetIOSGeminiBottomSheetInitialInputPlateFocus_FeatureDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures({kAssistantContainer},
                                       {kIOSGeminiBottomSheetMigration});
  EXPECT_EQ(GeminiBottomSheetInitialInputPlateFocus::kNever,
            GetIOSGeminiBottomSheetInitialInputPlateFocus());
}

// Tests that `GetIOSGeminiBottomSheetInitialInputPlateFocus()` returns
// `kNever` when explicitly configured with the `never` param.
TEST_F(ActorFeaturesTest, GetIOSGeminiBottomSheetInitialInputPlateFocus_Never) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeaturesAndParameters(
      {{kAssistantContainer, {}},
       {kIOSGeminiBottomSheetMigration,
        {{kIOSGeminiBottomSheetMigrationInitialInputPlateFocusParam,
          kIOSGeminiBottomSheetMigrationInitialInputPlateFocusNever}}}},
      {});
  EXPECT_EQ(GeminiBottomSheetInitialInputPlateFocus::kNever,
            GetIOSGeminiBottomSheetInitialInputPlateFocus());
}

// Tests that `GetIOSGeminiBottomSheetInitialInputPlateFocus()` returns
// `kAlways` when configured with the `always` param.
TEST_F(ActorFeaturesTest,
       GetIOSGeminiBottomSheetInitialInputPlateFocus_Always) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeaturesAndParameters(
      {{kAssistantContainer, {}},
       {kIOSGeminiBottomSheetMigration,
        {{kIOSGeminiBottomSheetMigrationInitialInputPlateFocusParam,
          kIOSGeminiBottomSheetMigrationInitialInputPlateFocusAlways}}}},
      {});
  EXPECT_EQ(GeminiBottomSheetInitialInputPlateFocus::kAlways,
            GetIOSGeminiBottomSheetInitialInputPlateFocus());
}

// Tests that `GetIOSGeminiBottomSheetInitialInputPlateFocus()` returns
// `kWithConversation` when configured with the `with_conversation` param.
TEST_F(ActorFeaturesTest,
       GetIOSGeminiBottomSheetInitialInputPlateFocus_WithConversation) {
  base::test::ScopedFeatureList scoped_feature_list;
  const char* const mode =
      kIOSGeminiBottomSheetMigrationInitialInputPlateFocusWithConversation;
  scoped_feature_list.InitWithFeaturesAndParameters(
      {{kAssistantContainer, {}},
       {kIOSGeminiBottomSheetMigration,
        {{kIOSGeminiBottomSheetMigrationInitialInputPlateFocusParam, mode}}}},
      {});
  EXPECT_EQ(GeminiBottomSheetInitialInputPlateFocus::kWithConversation,
            GetIOSGeminiBottomSheetInitialInputPlateFocus());
}

// Tests that `GetIOSGeminiBottomSheetInitialInputPlateFocus()` returns
// `kZeroStateOnly` when configured with the `zero_state_only` param.
TEST_F(ActorFeaturesTest,
       GetIOSGeminiBottomSheetInitialInputPlateFocus_ZeroStateOnly) {
  base::test::ScopedFeatureList scoped_feature_list;
  const char* const mode =
      kIOSGeminiBottomSheetMigrationInitialInputPlateFocusZeroStateOnly;
  scoped_feature_list.InitWithFeaturesAndParameters(
      {{kAssistantContainer, {}},
       {kIOSGeminiBottomSheetMigration,
        {{kIOSGeminiBottomSheetMigrationInitialInputPlateFocusParam, mode}}}},
      {});
  EXPECT_EQ(GeminiBottomSheetInitialInputPlateFocus::kZeroStateOnly,
            GetIOSGeminiBottomSheetInitialInputPlateFocus());
}

// Tests that `GetIOSGeminiBottomSheetInitialInputPlateFocus()` falls back to
// `kNever` for an unrecognized param value.
TEST_F(ActorFeaturesTest,
       GetIOSGeminiBottomSheetInitialInputPlateFocus_InvalidParamFallback) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeaturesAndParameters(
      {{kAssistantContainer, {}},
       {kIOSGeminiBottomSheetMigration,
        {{kIOSGeminiBottomSheetMigrationInitialInputPlateFocusParam,
          "unrecognized_mode"}}}},
      {});
  EXPECT_EQ(GeminiBottomSheetInitialInputPlateFocus::kNever,
            GetIOSGeminiBottomSheetInitialInputPlateFocus());
}

// Tests that `IsGeminiZeroStateAlternativeChipsEnabled()` is disabled by
// default and requires `kIOSGeminiBottomSheetMigration`.
TEST_F(ActorFeaturesTest,
       IsGeminiZeroStateAlternativeChipsEnabled_RequiresBottomSheetMigration) {
  EXPECT_FALSE(IsGeminiZeroStateAlternativeChipsEnabled());

  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kAssistantContainer, kGeminiZeroStateAlternativeChips},
      {kIOSGeminiBottomSheetMigration});
  EXPECT_FALSE(IsGeminiZeroStateAlternativeChipsEnabled());
}

// Tests that `IsGeminiZeroStateAlternativeChipsEnabled()` is enabled when
// both `kIOSGeminiBottomSheetMigration` (with `kAssistantContainer`) and
// `kGeminiZeroStateAlternativeChips` are enabled.
TEST_F(ActorFeaturesTest,
       IsGeminiZeroStateAlternativeChipsEnabled_EnabledWithBottomSheet) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kAssistantContainer, kIOSGeminiBottomSheetMigration,
       kGeminiZeroStateAlternativeChips},
      {});
  EXPECT_TRUE(IsGeminiZeroStateAlternativeChipsEnabled());
}
