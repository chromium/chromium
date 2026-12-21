// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <optional>
#include <vector>

#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/glic/glic_settings_util.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_feature.h"
#include "chrome/browser/glic/public/glic_provider.h"
#include "chrome/browser/glic/public/glic_provider_spec.h"
#include "chrome/browser/glic/public/provider_features.h"
#include "chrome/common/chrome_features.h"
#include "chrome/grit/generated_resources.h"
#include "components/browser_actuator/public/features.h"
#include "components/skills/features.h"
#include "pdf/buildflags.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

#if !BUILDFLAG(IS_ANDROID)
#include "components/omnibox/common/omnibox_features.h"
#endif

namespace glic {
namespace {

TEST(GlicProviderSpecImplTest, PromoBodyStringId) {
  EXPECT_EQ(
      CreateGlicProviderSpec(GlicProvider::kGemini, {})->GetPromoBodyStringId(),
      IDS_GLIC_PROMO_BODY);
  EXPECT_EQ(CreateGlicProviderSpec(GlicProvider::kGeminiEnterprise, {})
                ->GetPromoBodyStringId(),
            IDS_GEIC_PROMO_BODY);
}

TEST(GlicProviderSpecImplTest, GeminiSupportsSsrFollowsGlicSsr) {
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatures({features::kGlicSsr},
                                  {features::kGlicFreSsr});
    auto spec = CreateGlicProviderSpec(GlicProvider::kGemini, {});
    EXPECT_TRUE(spec->SupportsSsr());
    EXPECT_FALSE(spec->SupportsFreSsr());
  }
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatures({features::kGlicFreSsr},
                                  {features::kGlicSsr});
    auto spec = CreateGlicProviderSpec(GlicProvider::kGemini, {});
    EXPECT_FALSE(spec->SupportsSsr());
    EXPECT_TRUE(spec->SupportsFreSsr());
  }
}

TEST(GlicProviderSpecImplTest, GeminiSupportsFreSsrFollowsGlicFreSsr) {
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeature(features::kGlicFreSsr);
    EXPECT_TRUE(
        CreateGlicProviderSpec(GlicProvider::kGemini, {})->SupportsFreSsr());
  }
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndDisableFeature(features::kGlicFreSsr);
    EXPECT_FALSE(
        CreateGlicProviderSpec(GlicProvider::kGemini, {})->SupportsFreSsr());
  }
}

TEST(GlicProviderSpecImplTest, GeminiEnterpriseSupportsSsrFollowsGeicSsr) {
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatures({features::kGeicSsr},
                                  {features::kGlicSsr, features::kGlicFreSsr});
    auto spec = CreateGlicProviderSpec(GlicProvider::kGeminiEnterprise, {});
    EXPECT_TRUE(spec->SupportsSsr());
    EXPECT_FALSE(spec->SupportsFreSsr());
  }
  // kGlicSsr and kGlicFreSsr only apply to consumer Gemini.
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatures({features::kGlicSsr, features::kGlicFreSsr},
                                  {features::kGeicSsr});
    auto spec = CreateGlicProviderSpec(GlicProvider::kGeminiEnterprise, {});
    EXPECT_FALSE(spec->SupportsSsr());
    EXPECT_FALSE(spec->SupportsFreSsr());
  }
  // GEiC does not yet support FRE SSR even when kGeicSsr and kGlicFreSsr are
  // enabled.
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatures({features::kGeicSsr, features::kGlicFreSsr},
                                  {});
    EXPECT_FALSE(CreateGlicProviderSpec(GlicProvider::kGeminiEnterprise, {})
                     ->SupportsFreSsr());
  }
}

// kGeicAnchorEntryPointForOnboardedUsers only applies to Gemini Enterprise.
TEST(GlicProviderSpecImplTest, GeminiSupportsAnchoredEntryPoint) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      features::kGeicAnchorEntryPointForOnboardedUsers);
  EXPECT_TRUE(CreateGlicProviderSpec(GlicProvider::kGemini, {})
                  ->SupportsAnchoredEntryPoint());
}

TEST(GlicProviderSpecImplTest,
     GeminiEnterpriseSupportsAnchoredEntryPointFollowsGeicFlag) {
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeature(
        features::kGeicAnchorEntryPointForOnboardedUsers);
    EXPECT_TRUE(CreateGlicProviderSpec(GlicProvider::kGeminiEnterprise, {})
                    ->SupportsAnchoredEntryPoint());
  }
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndDisableFeature(
        features::kGeicAnchorEntryPointForOnboardedUsers);
    EXPECT_FALSE(CreateGlicProviderSpec(GlicProvider::kGeminiEnterprise, {})
                     ->SupportsAnchoredEntryPoint());
  }
}

TEST(GlicProviderSpecImplTest,
     GeminiSupportsApiBundleResourceFollowsGlicApiBundleResource) {
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatures({features::kGlicApiBundleResource},
                                  {features::kGeicApiBundleResource});
    EXPECT_TRUE(CreateGlicProviderSpec(GlicProvider::kGemini, {})
                    ->SupportsApiBundleResource());
  }
  // kGeicApiBundleResource only applies to Gemini Enterprise.
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatures(
        {features::kGeicApiBundleResource},
        {features::kGlicApiBundleResource, features::kGlicCic});
    EXPECT_FALSE(CreateGlicProviderSpec(GlicProvider::kGemini, {})
                     ->SupportsApiBundleResource());
  }
  // Enabling kGlicCic also enables the API bundle resource.
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatures(
        {features::kGlicCic},
        {features::kGlicApiBundleResource, features::kGeicApiBundleResource});
    EXPECT_TRUE(CreateGlicProviderSpec(GlicProvider::kGemini, {})
                    ->SupportsApiBundleResource());
  }
}

TEST(GlicProviderSpecImplTest,
     GeminiEnterpriseSupportsApiBundleResourceFollowsGeicApiBundleResource) {
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatures({features::kGeicApiBundleResource},
                                  {features::kGlicApiBundleResource});
    EXPECT_TRUE(CreateGlicProviderSpec(GlicProvider::kGeminiEnterprise, {})
                    ->SupportsApiBundleResource());
  }
  // kGlicApiBundleResource only applies to consumer Gemini.
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatures(
        {features::kGlicApiBundleResource},
        {features::kGeicApiBundleResource, features::kGlicCic});
    EXPECT_FALSE(CreateGlicProviderSpec(GlicProvider::kGeminiEnterprise, {})
                     ->SupportsApiBundleResource());
  }
  // Enabling kGlicCic also enables the API bundle resource.
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatures(
        {features::kGlicCic},
        {features::kGlicApiBundleResource, features::kGeicApiBundleResource});
    EXPECT_TRUE(CreateGlicProviderSpec(GlicProvider::kGeminiEnterprise, {})
                    ->SupportsApiBundleResource());
  }
}

TEST(GlicProviderSpecImplTest, OnlyGeminiSupportsOsEntryPoints) {
  EXPECT_TRUE(CreateGlicProviderSpec(GlicProvider::kGemini, {})
                  ->SupportsFeature(GlicFeature::kOsEntryPoints));
  EXPECT_FALSE(CreateGlicProviderSpec(GlicProvider::kGeminiEnterprise, {})
                   ->SupportsFeature(GlicFeature::kOsEntryPoints));
}

TEST(GlicProviderSpecImplTest, GeminiPinOnBindEnabledAlwaysTrue) {
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndDisableFeature(features::kGeicPinOnBind);
    EXPECT_TRUE(
        CreateGlicProviderSpec(GlicProvider::kGemini, {})->PinOnBindEnabled());
  }
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeature(features::kGeicPinOnBind);
    EXPECT_TRUE(
        CreateGlicProviderSpec(GlicProvider::kGemini, {})->PinOnBindEnabled());
  }
}

TEST(GlicProviderSpecImplTest, RequiresExplicitConversationStatus) {
  EXPECT_FALSE(CreateGlicProviderSpec(GlicProvider::kGemini, {})
                   ->RequiresExplicitConversationStatus());
  EXPECT_TRUE(CreateGlicProviderSpec(GlicProvider::kGeminiEnterprise, {})
                  ->RequiresExplicitConversationStatus());
}

TEST(GlicProviderSpecImplTest, GeminiEnterprisePinOnBindEnabledByDefault) {
  EXPECT_TRUE(CreateGlicProviderSpec(GlicProvider::kGeminiEnterprise, {})
                  ->PinOnBindEnabled());
}

TEST(GlicProviderSpecImplTest,
     GeminiEnterprisePinOnBindEnabledFollowsGeicPinOnBind) {
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndDisableFeature(features::kGeicPinOnBind);
    EXPECT_FALSE(CreateGlicProviderSpec(GlicProvider::kGeminiEnterprise, {})
                     ->PinOnBindEnabled());
  }
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeature(features::kGeicPinOnBind);
    EXPECT_TRUE(CreateGlicProviderSpec(GlicProvider::kGeminiEnterprise, {})
                    ->PinOnBindEnabled());
  }
}

bool GeminiSupportsFeature(GlicFeature feature) {
  return CreateGlicProviderSpec(GlicProvider::kGemini, {})
      ->SupportsFeature(feature);
}

// Checks that consumer Gemini supports `feature` if and only if `flag` is
// enabled.
void ExpectGeminiFeatureFollowsFlag(GlicFeature feature,
                                    const base::Feature& flag) {
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeature(flag);
    EXPECT_TRUE(GeminiSupportsFeature(feature));
  }
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndDisableFeature(flag);
    EXPECT_FALSE(GeminiSupportsFeature(feature));
  }
}

TEST(GlicProviderSpecImplTest, GeminiLiveFollowsGlicLiveMode) {
  ExpectGeminiFeatureFollowsFlag(GlicFeature::kLive, features::kGlicLiveMode);
}

TEST(GlicProviderSpecImplTest, GeminiShareImageFollowsGlicShareImage) {
  ExpectGeminiFeatureFollowsFlag(GlicFeature::kShareImage,
                                 features::kGlicShareImage);
}

TEST(GlicProviderSpecImplTest,
     GeminiExperimentalTriggeringFollowsGlicExperimentalTriggering) {
  ExpectGeminiFeatureFollowsFlag(GlicFeature::kExperimentalTriggering,
                                 features::kGlicExperimentalTriggering);
}

TEST(GlicProviderSpecImplTest,
     GeminiSelectionInlineCueFollowsGlicSelectionPrompt) {
  ExpectGeminiFeatureFollowsFlag(GlicFeature::kSelectionInlineCue,
                                 features::kGlicSelectionPrompt);
}

TEST(GlicProviderSpecImplTest,
     GeminiSelectionInlineCueFollowsSmartSelectionInlineCue) {
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatures({features::kSmartSelectionInlineCue},
                                  {features::kGlicSelectionPrompt});
    EXPECT_TRUE(GeminiSupportsFeature(GlicFeature::kSelectionInlineCue));
  }
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatures({}, {features::kGlicSelectionPrompt,
                                       features::kSmartSelectionInlineCue});
    EXPECT_FALSE(GeminiSupportsFeature(GlicFeature::kSelectionInlineCue));
  }
}

TEST(GlicProviderSpecImplTest, GeminiCaptureRegionFollowsGlicCaptureRegion) {
  ExpectGeminiFeatureFollowsFlag(GlicFeature::kCaptureRegion,
                                 features::kGlicCaptureRegion);
}

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
TEST(GlicProviderSpecImplTest,
     GeminiFirstRunShowcaseFollowsFirstRunFeatureShowcaseGeminiStep) {
  ExpectGeminiFeatureFollowsFlag(GlicFeature::kFirstRunShowcase,
                                 features::kFirstRunFeatureShowcaseGeminiStep);
}
#else
TEST(GlicProviderSpecImplTest, GeminiDoesNotSupportFirstRunShowcase) {
  EXPECT_FALSE(GeminiSupportsFeature(GlicFeature::kFirstRunShowcase));
}
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

#if BUILDFLAG(ENABLE_PDF)
TEST(GlicProviderSpecImplTest, GeminiPdfSummarizeFollowsPdfGlicSummarize) {
  ExpectGeminiFeatureFollowsFlag(GlicFeature::kPdfSummarize,
                                 features::kPdfGlicSummarize);
}
#else
TEST(GlicProviderSpecImplTest, GeminiDoesNotSupportPdfSummarize) {
  EXPECT_FALSE(GeminiSupportsFeature(GlicFeature::kPdfSummarize));
}
#endif  // BUILDFLAG(ENABLE_PDF)

TEST(GlicProviderSpecImplTest,
     OnlyGeminiSupportsContextualCueingAndZeroStateSuggestions) {
  for (GlicFeature feature :
       {GlicFeature::kContextualCueing, GlicFeature::kZeroStateSuggestions}) {
    EXPECT_TRUE(GeminiSupportsFeature(feature));
    EXPECT_FALSE(CreateGlicProviderSpec(GlicProvider::kGeminiEnterprise, {})
                     ->SupportsFeature(feature));
  }
}

TEST(GlicProviderSpecImplTest, OnlyGeminiSupportsGeminiAppsActivity) {
  EXPECT_TRUE(GeminiSupportsFeature(GlicFeature::kGeminiAppsActivity));
  EXPECT_FALSE(CreateGlicProviderSpec(GlicProvider::kGeminiEnterprise, {})
                   ->SupportsFeature(GlicFeature::kGeminiAppsActivity));
}

TEST(GlicProviderSpecImplTest, GeminiSelectionSmallChipFollowsFlags) {
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatures({features::kGlicSelectionSmallChip},
                                  {features::kSmartSelectionInlineCue});
    EXPECT_TRUE(GeminiSupportsFeature(GlicFeature::kSelectionSmallChip));
  }
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatures({features::kSmartSelectionInlineCue},
                                  {features::kGlicSelectionSmallChip});
    EXPECT_TRUE(GeminiSupportsFeature(GlicFeature::kSelectionSmallChip));
  }
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatures({}, {features::kGlicSelectionSmallChip,
                                       features::kSmartSelectionInlineCue});
    EXPECT_FALSE(GeminiSupportsFeature(GlicFeature::kSelectionSmallChip));
  }
}

TEST(GlicProviderSpecImplTest,
     GeminiSmartSuggestionContextMenuFollowsGlicSuggestionContextMenu) {
  ExpectGeminiFeatureFollowsFlag(GlicFeature::kSmartSuggestionContextMenu,
                                 features::kGlicSuggestionContextMenu);
}

TEST(GlicProviderSpecImplTest, GeminiSkillsFollowsSkillsEnabled) {
#if BUILDFLAG(IS_ANDROID)
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatures(
        {::features::kSkillsEnabled, ::features::kSkillsWebViewV2Enabled}, {});
    EXPECT_TRUE(GeminiSupportsFeature(GlicFeature::kSkills));
  }
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatures({::features::kSkillsEnabled},
                                  {::features::kSkillsWebViewV2Enabled});
    EXPECT_FALSE(GeminiSupportsFeature(GlicFeature::kSkills));
  }
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatures({::features::kSkillsWebViewV2Enabled},
                                  {::features::kSkillsEnabled});
    EXPECT_FALSE(GeminiSupportsFeature(GlicFeature::kSkills));
  }
#else
  ExpectGeminiFeatureFollowsFlag(GlicFeature::kSkills,
                                 ::features::kSkillsEnabled);
#endif
}

TEST(GlicProviderSpecImplTest, GeminiIndigoFollowsIndigoOpenGlic) {
  ExpectGeminiFeatureFollowsFlag(GlicFeature::kIndigoOpenGlic,
                                 features::kIndigoOpenGlic);
}

#if !BUILDFLAG(IS_ANDROID)
TEST(GlicProviderSpecImplTest,
     GeminiDynamicChromeToolsFollowsGlicDynamicChromeTools) {
  ExpectGeminiFeatureFollowsFlag(GlicFeature::kDynamicChromeTools,
                                 features::kGlicDynamicChromeTools);
}
#else
TEST(GlicProviderSpecImplTest, GeminiDoesNotSupportDynamicChromeTools) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(features::kGlicDynamicChromeTools);
  EXPECT_FALSE(GeminiSupportsFeature(GlicFeature::kDynamicChromeTools));
}
#endif  // !BUILDFLAG(IS_ANDROID)

TEST(GlicProviderSpecImplTest,
     GeminiMarketingAutoOpenFollowsGlicMarketingAutoOpen) {
  ExpectGeminiFeatureFollowsFlag(GlicFeature::kMarketingAutoOpen,
                                 features::kGlicMarketingAutoOpen);
}

TEST(GlicProviderSpecImplTest,
     GeminiTextSelectionContextMenuFollowsGlicTextSelectionContextMenu) {
  ExpectGeminiFeatureFollowsFlag(GlicFeature::kTextSelectionContextMenu,
                                 features::kGlicTextSelectionContextMenu);
}

TEST(GlicProviderSpecImplTest, GeminiDrivePickerFollowsGlicDrivePicker) {
#if BUILDFLAG(IS_ANDROID)
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(features::kGlicDrivePicker);
  EXPECT_FALSE(GeminiSupportsFeature(GlicFeature::kDrivePicker));
#else
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatures(
        {features::kGlicDrivePicker, omnibox::kDrivePickerV2Scope}, {});
    EXPECT_TRUE(GeminiSupportsFeature(GlicFeature::kDrivePicker));
  }
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatures({features::kGlicDrivePicker},
                                  {omnibox::kDrivePickerV2Scope});
    EXPECT_FALSE(GeminiSupportsFeature(GlicFeature::kDrivePicker));
  }
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatures({omnibox::kDrivePickerV2Scope},
                                  {features::kGlicDrivePicker});
    EXPECT_FALSE(GeminiSupportsFeature(GlicFeature::kDrivePicker));
  }
#endif
}

TEST(GlicProviderSpecImplTest, GeminiSupportsGuestUrlPresetControls) {
  EXPECT_TRUE(GeminiSupportsFeature(GlicFeature::kGuestUrlPresetControls));
}

TEST(GlicProviderSpecImplTest,
     GeminiExperimentalTriggeringScreenshotFollowsFlag) {
  ExpectGeminiFeatureFollowsFlag(
      GlicFeature::kExperimentalTriggeringScreenshot,
      features::kGlicExperimentalTriggeringScreenshot);
}

TEST(GlicProviderSpecImplTest, GeminiWakeTransportSessionRequiresFeatureFlags) {
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatures({}, {features::kGlicWakeTransportSession,
                                       browser_actuator::kBrowserActuator});
    EXPECT_FALSE(GeminiSupportsFeature(GlicFeature::kWakeTransportSession));
  }
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatures({features::kGlicWakeTransportSession},
                                  {browser_actuator::kBrowserActuator});
    EXPECT_FALSE(GeminiSupportsFeature(GlicFeature::kWakeTransportSession));
  }
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatures({browser_actuator::kBrowserActuator},
                                  {features::kGlicWakeTransportSession});
    EXPECT_FALSE(GeminiSupportsFeature(GlicFeature::kWakeTransportSession));
  }
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatures({features::kGlicWakeTransportSession,
                                   browser_actuator::kBrowserActuator},
                                  {});
    EXPECT_TRUE(GeminiSupportsFeature(GlicFeature::kWakeTransportSession));
  }
}

TEST(GlicProviderSpecImplTest, GeminiContextMenuFollowsGlicContextMenu) {
  ExpectGeminiFeatureFollowsFlag(GlicFeature::kContextMenu,
                                 features::kGlicContextMenu);
}

TEST(GlicProviderSpecImplTest,
     GeminiEnterpriseContextMenuFollowsGlicContextMenu) {
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeature(features::kGlicContextMenu);
    EXPECT_TRUE(CreateGlicProviderSpec(GlicProvider::kGeminiEnterprise, {})
                    ->SupportsFeature(GlicFeature::kContextMenu));
  }
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndDisableFeature(features::kGlicContextMenu);
    EXPECT_FALSE(CreateGlicProviderSpec(GlicProvider::kGeminiEnterprise, {})
                     ->SupportsFeature(GlicFeature::kContextMenu));
  }
}

// Gemini Enterprise supports `GlicFeature::kContextMenu` when its flag is
// enabled and no other `GlicFeature`.
TEST(GlicProviderSpecImplTest, GeminiEnterpriseSupportsOnlyContextMenu) {
  std::vector<base::test::FeatureRef> enabled_features = {
      browser_actuator::kBrowserActuator,
      features::kGlicWakeTransportSession,
      features::kGlicActivityHub,
      features::kGlicLiveMode,
      features::kGlicShareImage,
      features::kGlicExperimentalTriggering,
      features::kGlicExperimentalTriggeringScreenshot,
      features::kGlicDynamicChromeTools,
      features::kGlicSelectionPrompt,
      features::kSmartSelectionInlineCue,
      features::kGlicSelectionSmallChip,
      features::kGlicCaptureRegion,
      features::kGlicTextSelectionContextMenu,
      features::kGlicDrivePicker,
      features::kGlicSuggestionContextMenu,
      features::kGlicContextMenu,
      ::features::kSkillsEnabled,
      ::features::kSkillsWebViewV2Enabled,
      features::kIndigoOpenGlic,
      features::kGlicMarketingAutoOpen,
#if !BUILDFLAG(IS_ANDROID)
      omnibox::kDrivePickerV2Scope,
#endif
#if BUILDFLAG(ENABLE_PDF)
      features::kPdfGlicSummarize,
#endif
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
      features::kFirstRunFeatureShowcaseGeminiStep,
#endif
  };
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(enabled_features, {features::kGeicActivityHub});
  auto spec = CreateGlicProviderSpec(GlicProvider::kGeminiEnterprise, {});
  for (int i = 0; i <= static_cast<int>(GlicFeature::kMaxValue); ++i) {
    const auto feature = static_cast<GlicFeature>(i);
    EXPECT_EQ(spec->SupportsFeature(feature),
              feature == GlicFeature::kContextMenu)
        << i;
  }
}

TEST(GlicProviderSpecImplTest, GeminiActivityHubFollowsGlicActivityHub) {
  ExpectGeminiFeatureFollowsFlag(GlicFeature::kActivityHub,
                                 features::kGlicActivityHub);
}

TEST(GlicProviderSpecImplTest, GeminiActivityHubIgnoresGeicFlag) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({features::kGeicActivityHub},
                                {features::kGlicActivityHub});
  EXPECT_FALSE(GeminiSupportsFeature(GlicFeature::kActivityHub));
}

TEST(GlicProviderSpecImplTest,
     GeminiEnterpriseActivityHubFollowsGeicFlag) {
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatures({features::kGeicActivityHub},
                                  {features::kGlicActivityHub});
    auto spec = CreateGlicProviderSpec(GlicProvider::kGeminiEnterprise, {});
    EXPECT_TRUE(spec->SupportsFeature(GlicFeature::kActivityHub));
  }
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatures({features::kGlicActivityHub},
                                  {features::kGeicActivityHub});
    auto spec = CreateGlicProviderSpec(GlicProvider::kGeminiEnterprise, {});
    EXPECT_FALSE(spec->SupportsFeature(GlicFeature::kActivityHub));
  }
}

#if BUILDFLAG(ENABLE_PDF)
TEST(GlicProviderSpecImplTest, PdfSummarizeFeatureParams) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      features::kPdfGlicSummarize,
      {{features::kPdfGlicSummarizeUseLongButtonTextParam, "true"}});

  GlicPdfSummarizeFeatureParams gemini_params =
      CreateGlicProviderSpec(GlicProvider::kGemini, {})
          ->GetPdfSummarizeFeatureParams();
  EXPECT_TRUE(gemini_params.use_long_button_text);

  GlicPdfSummarizeFeatureParams geic_params =
      CreateGlicProviderSpec(GlicProvider::kGeminiEnterprise, {})
          ->GetPdfSummarizeFeatureParams();
  EXPECT_FALSE(geic_params.use_long_button_text);
}
#else
TEST(GlicProviderSpecImplTest, PdfSummarizeFeatureParamsWithoutPdf) {
  GlicPdfSummarizeFeatureParams gemini_params =
      CreateGlicProviderSpec(GlicProvider::kGemini, {})
          ->GetPdfSummarizeFeatureParams();
  EXPECT_FALSE(gemini_params.use_long_button_text);
}
#endif  // BUILDFLAG(ENABLE_PDF)

TEST(GlicProviderSpecImplTest, SelectionInlineCueFeatureParams) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      features::kGlicSelectionPrompt,
      {{features::kGlicSelectionShowCopyButtonsParam, "true"},
       {features::kGlicSelectionAutoSendPromptParam, "false"},
       {features::kGlicSelectionCtaParam,
        GlicSelectionInlineCueFeatureParams::kCtaTellMe},
       {features::kGlicSelectionDefaultBlockedSitesParam,
        "example.com, foo.org"}});

  GlicSelectionInlineCueFeatureParams gemini_params =
      CreateGlicProviderSpec(GlicProvider::kGemini, {})
          ->GetSelectionInlineCueFeatureParams();
  EXPECT_TRUE(gemini_params.show_copy_buttons);
  EXPECT_FALSE(gemini_params.auto_send_prompt);
  EXPECT_EQ(gemini_params.cta, GlicSelectionInlineCueFeatureParams::kCtaTellMe);
  EXPECT_THAT(gemini_params.default_blocked_sites,
              testing::UnorderedElementsAre("example.com", "foo.org"));

  GlicSelectionInlineCueFeatureParams geic_params =
      CreateGlicProviderSpec(GlicProvider::kGeminiEnterprise, {})
          ->GetSelectionInlineCueFeatureParams();
  EXPECT_FALSE(geic_params.show_copy_buttons);
  EXPECT_TRUE(geic_params.auto_send_prompt);
  EXPECT_EQ(geic_params.cta, GlicSelectionInlineCueFeatureParams::kCtaExplain);
  EXPECT_TRUE(geic_params.default_blocked_sites.empty());
}

TEST(GlicProviderSpecImplTest, SelectionSmallChipFeatureParams) {
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeatureWithParameters(
        features::kGlicSelectionSmallChip,
        {{features::kGlicSelectionSmallChipOnTopParam, "false"}});

    EXPECT_FALSE(CreateGlicProviderSpec(GlicProvider::kGemini, {})
                     ->GetSelectionSmallChipFeatureParams()
                     .on_top);
    EXPECT_TRUE(CreateGlicProviderSpec(GlicProvider::kGeminiEnterprise, {})
                    ->GetSelectionSmallChipFeatureParams()
                    .on_top);
  }
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndDisableFeature(features::kGlicSelectionSmallChip);

    EXPECT_TRUE(CreateGlicProviderSpec(GlicProvider::kGemini, {})
                    ->GetSelectionSmallChipFeatureParams()
                    .on_top);
    EXPECT_TRUE(CreateGlicProviderSpec(GlicProvider::kGeminiEnterprise, {})
                    ->GetSelectionSmallChipFeatureParams()
                    .on_top);
  }
}

TEST(GlicProviderSpecImplTest, TextSelectionContextMenuFeatureParams) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      features::kGlicTextSelectionContextMenu,
      {{features::kGlicTextSelectionContextMenuMessageFirstFreParam, "true"},
       {features::kGlicTextSelectionContextMenuAutoSubmitParam, "true"}});

  GlicTextSelectionContextMenuFeatureParams gemini_params =
      CreateGlicProviderSpec(GlicProvider::kGemini, {})
          ->GetTextSelectionContextMenuFeatureParams();
  EXPECT_TRUE(gemini_params.message_first_fre);
  EXPECT_TRUE(gemini_params.auto_submit);

  GlicTextSelectionContextMenuFeatureParams geic_params =
      CreateGlicProviderSpec(GlicProvider::kGeminiEnterprise, {})
          ->GetTextSelectionContextMenuFeatureParams();
  EXPECT_FALSE(geic_params.message_first_fre);
  EXPECT_FALSE(geic_params.auto_submit);
}

TEST(GlicProviderSpecImplTest, ContextMenuFeatureParams) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      features::kGlicContextMenu,
      {{features::kGlicContextMenuVariantParam, "arm2"}});

  GlicContextMenuFeatureParams gemini_params =
      CreateGlicProviderSpec(GlicProvider::kGemini, {})
          ->GetContextMenuFeatureParams();
  EXPECT_EQ(gemini_params.variant, "arm2");

  GlicContextMenuFeatureParams geic_params =
      CreateGlicProviderSpec(GlicProvider::kGeminiEnterprise, {})
          ->GetContextMenuFeatureParams();
  EXPECT_EQ(geic_params.variant, "arm3");
}

TEST(GlicProviderSpecImplTest, NetworkWarmupFeatureParams) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      features::kGlicNetworkWarmup,
      {{features::kGlicNetworkWarmupIntervalParam, "12h"},
       {features::kGlicNetworkWarmupStartupDelayParam, "45s"},
       {features::kGlicNetworkWarmupAllowCellularParam, "true"},
       {features::kGlicNetworkWarmupAllowWithoutFreParam, "true"},
       {features::kGlicNetworkWarmupUsePerformanceManagerParam, "true"}});

  GlicNetworkWarmupFeatureParams gemini_params =
      CreateGlicProviderSpec(GlicProvider::kGemini, {})
          ->GetNetworkWarmupFeatureParams();
  EXPECT_TRUE(gemini_params.enabled);
  EXPECT_EQ(gemini_params.interval, base::Hours(12));
  EXPECT_EQ(gemini_params.startup_delay, base::Seconds(45));
  EXPECT_TRUE(gemini_params.allow_cellular);
  EXPECT_TRUE(gemini_params.allow_without_fre);
  EXPECT_TRUE(gemini_params.use_performance_manager);

  GlicNetworkWarmupFeatureParams geic_params =
      CreateGlicProviderSpec(GlicProvider::kGeminiEnterprise, {})
          ->GetNetworkWarmupFeatureParams();
  EXPECT_FALSE(geic_params.enabled);
  EXPECT_EQ(geic_params.interval, base::Days(1));
  EXPECT_EQ(geic_params.startup_delay, base::Seconds(30));
  EXPECT_FALSE(geic_params.allow_cellular);
  EXPECT_FALSE(geic_params.allow_without_fre);
  EXPECT_FALSE(geic_params.use_performance_manager);

  base::test::ScopedFeatureList disabled;
  disabled.InitAndDisableFeature(features::kGlicNetworkWarmup);
  GlicNetworkWarmupFeatureParams disabled_params =
      CreateGlicProviderSpec(GlicProvider::kGemini, {})
          ->GetNetworkWarmupFeatureParams();
  EXPECT_FALSE(disabled_params.enabled);
  EXPECT_EQ(disabled_params.interval, base::Days(1));
  EXPECT_EQ(disabled_params.startup_delay, base::Seconds(30));
  EXPECT_FALSE(disabled_params.allow_cellular);
  EXPECT_FALSE(disabled_params.allow_without_fre);
  EXPECT_FALSE(disabled_params.use_performance_manager);
}

TEST(GlicProviderSpecImplTest, CanonicalizeGuestNavigationUrl) {
  auto gemini_spec = CreateGlicProviderSpec(GlicProvider::kGemini, {});
  EXPECT_EQ(gemini_spec->CanonicalizeGuestNavigationUrl(GURL("not a url")),
            GURL());
  EXPECT_EQ(gemini_spec->CanonicalizeGuestNavigationUrl(
                GURL("https://business.gemini.google/home/cid/abc123")),
            GURL("https://business.gemini.google/home/cid/abc123"));

  auto geic_spec = CreateGlicProviderSpec(
      GlicProvider::kGeminiEnterprise,
      {.geic_guest_url =
           geic::GeicGuestUrl::FromPolicy("https://business.gemini.google/")
               .value()});
  EXPECT_EQ(geic_spec->CanonicalizeGuestNavigationUrl(GURL("not a url")),
            GURL());
  EXPECT_EQ(geic_spec->CanonicalizeGuestNavigationUrl(GURL(
                "https://business.gemini.google/home/cid/abc123?csesidx=1")),
            GURL("https://business.gemini.google/side-panel?"
                 "csesidx=1&configId=abc123"));
  EXPECT_EQ(geic_spec->CanonicalizeGuestNavigationUrl(
                GURL("https://business.gemini.google/work/cid/abc123")),
            GURL("https://business.gemini.google/work/cid/abc123/side-panel"));
  EXPECT_EQ(geic_spec->CanonicalizeGuestNavigationUrl(
                GURL("https://enterprise.gemini.google.com/cid/abc123")),
            GURL("https://enterprise.gemini.google.com/cid/abc123/side-panel"));
  EXPECT_EQ(geic_spec->CanonicalizeGuestNavigationUrl(GURL(
                "https://gemini-autopush.corp.google.com/work/cid/abc123")),
            GURL("https://gemini-autopush.corp.google.com/work/cid/abc123/"
                 "side-panel"));
  // Non-GE login/SSO hosts are never rewritten even if their path resembles a
  // GE landing route.
  EXPECT_EQ(geic_spec->CanonicalizeGuestNavigationUrl(
                GURL("https://login.corp.google.com/home/cid/abc123")),
            GURL("https://login.corp.google.com/home/cid/abc123"));

  // Custom local dev origin (`--geic-allow-any-guest-url`) matches its own
  // configured guest origin.
  auto custom_dev_spec =
      CreateGlicProviderSpec(GlicProvider::kGeminiEnterprise,
                             {.geic_guest_url = geic::GeicGuestUrl::FromSwitch(
                                                    "http://localhost:8001/",
                                                    /*allow_any_http_url=*/true)
                                                    .value()});
  EXPECT_EQ(custom_dev_spec->CanonicalizeGuestNavigationUrl(
                GURL("http://localhost:8001/home/cid/dev123")),
            GURL("http://localhost:8001/side-panel?configId=dev123"));

  // BYOID Auth Portal URL wrapping a bare root URL preserves `idp` across
  // server redirects that strip `idp`.
  auto byoid_spec = CreateGlicProviderSpec(
      GlicProvider::kGeminiEnterprise,
      {.geic_guest_url =
           geic::GeicGuestUrl::FromPolicy(
               "https://auth.business.gemini.google/signin/locations/global/"
               "workforcePools/biz-pool/providers/biz-idp?"
               "continueUrl=https%3A%2F%2Fbusiness.gemini.google%2F")
               .value()});
  EXPECT_EQ(byoid_spec->CanonicalizeGuestNavigationUrl(
                GURL("https://business.gemini.google/home/cid/abc123?"
                     "csesidx=1&mods=")),
            GURL("https://business.gemini.google/side-panel?csesidx=1&mods=&"
                 "configId=abc123&idp=locations%2Fglobal%2FworkforcePools%2F"
                 "biz-pool%2Fproviders%2Fbiz-idp"));
  EXPECT_EQ(byoid_spec->CanonicalizeGuestNavigationUrl(
                GURL("https://business.gemini.google/home/cid/abc123?"
                     "csesidx=1&idp=")),
            GURL("https://business.gemini.google/side-panel?csesidx=1&"
                 "idp=locations%2Fglobal%2FworkforcePools%2F"
                 "biz-pool%2Fproviders%2Fbiz-idp&configId=abc123"));

  // Identity-routed enterprise hosts canonicalize bare root to `/side-panel`
  // and preserve `?idp=` across same-origin `/cid/<cid>/side-panel` redirects.
  auto enterprise_spec = CreateGlicProviderSpec(
      GlicProvider::kGeminiEnterprise,
      {.geic_guest_url =
           geic::GeicGuestUrl::FromPolicy(
               "https://auth.cloud.google/signin/locations/global/"
               "workforcePools/ent-pool/providers/ent-idp?"
               "continueUrl=https%3A%2F%2Fenterprise.gemini.cloud.google")
               .value()});
  EXPECT_EQ(enterprise_spec->CanonicalizeGuestNavigationUrl(
                GURL("https://enterprise.gemini.cloud.google/")),
            GURL("https://enterprise.gemini.cloud.google/side-panel?"
                 "idp=locations%2Fglobal%2FworkforcePools%2Fent-pool%2F"
                 "providers%2Fent-idp"));
  EXPECT_EQ(enterprise_spec->CanonicalizeGuestNavigationUrl(
                GURL("https://enterprise.gemini.cloud.google/cid/ent-123/"
                     "side-panel?csesidx=4")),
            GURL("https://enterprise.gemini.cloud.google/cid/ent-123/"
                 "side-panel?csesidx=4&idp=locations%2Fglobal%2F"
                 "workforcePools%2Fent-pool%2Fproviders%2Fent-idp"));

  // Enterprise BYOID Auth Portal URL restores `idp` when server redirect drops
  // it.
  auto enterprise_byoid_spec = CreateGlicProviderSpec(
      GlicProvider::kGeminiEnterprise,
      {.geic_guest_url =
           geic::GeicGuestUrl::FromPolicy(
               "https://auth.cloud.google/signin/locations/global/"
               "workforcePools/enterprise-pool/providers/enterprise-idp?"
               "continueUrl=https%3A%2F%2Fenterprise.gemini.cloud.google%2F")
               .value()});
  EXPECT_EQ(enterprise_byoid_spec->CanonicalizeGuestNavigationUrl(
                GURL("https://enterprise.gemini.cloud.google/cid/abc123?"
                     "csesidx=1")),
            GURL("https://enterprise.gemini.cloud.google/cid/abc123/side-panel?"
                 "csesidx=1&idp=locations%2Fglobal%2FworkforcePools%2F"
                 "enterprise-pool%2Fproviders%2Fenterprise-idp"));
}

TEST(GlicProviderSpecImplTest, ShouldRestoreGuestQueryParams) {
  auto gemini_spec = CreateGlicProviderSpec(GlicProvider::kGemini, {});
  EXPECT_FALSE(gemini_spec->ShouldRestoreGuestQueryParams(
      GURL("https://gemini.google.com/side-panel")));
  EXPECT_FALSE(gemini_spec->ShouldRestoreGuestQueryParams(
      GURL("https://enterprise.gemini.google.com/cid/ent-123/side-panel")));

  auto geic_spec = CreateGlicProviderSpec(
      GlicProvider::kGeminiEnterprise,
      {.geic_guest_url = geic::GeicGuestUrl::FromPolicy(
                             "https://enterprise.gemini.google.com/")
                             .value()});
  EXPECT_FALSE(geic_spec->ShouldRestoreGuestQueryParams(GURL("not a url")));
  EXPECT_TRUE(geic_spec->ShouldRestoreGuestQueryParams(
      GURL("https://enterprise.gemini.google.com/side-panel")));
  EXPECT_TRUE(geic_spec->ShouldRestoreGuestQueryParams(
      GURL("https://enterprise.gemini.google.com/cid/ent-123/side-panel")));
  EXPECT_FALSE(geic_spec->ShouldRestoreGuestQueryParams(
      GURL("https://enterprise.gemini.google.com/")));
  EXPECT_FALSE(geic_spec->ShouldRestoreGuestQueryParams(
      GURL("https://enterprise.gemini.google.com/cid/ent-123/settings")));
  EXPECT_FALSE(geic_spec->ShouldRestoreGuestQueryParams(
      GURL("https://login.corp.google.com/side-panel")));
}

TEST(GlicProviderSpecImplTest, WebActuationSettingsParamsConsumer) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      features::kGlicLearnMoreURLConfig,
      {{"glic-actuation-on-web-toggle-learn-more-url",
        "https://support.google.com/gemini?p=custom_agent"},
       {"glic-actuation-on-web-toggle-things-to-consider-safely-url",
        "https://example.com/safely"},
       {"glic-actuation-on-web-toggle-things-to-consider-unexpected-results-"
        "url",
        "https://example.com/unexpected"}});

  auto spec = CreateGlicProviderSpec(GlicProvider::kGemini, {});
  EXPECT_EQ(
      spec->GetWebActuationStringId(WebActuationStringId::kSublabel),
      IDS_SETTINGS_GLIC_PERMISSIONS_CHROME_WEB_ACTUATION_TOGGLE_SUBLABEL_V2);
  EXPECT_EQ(
      spec->GetWebActuationStringId(
          WebActuationStringId::kSublabelLearnMoreAriaLabel),
      IDS_SETTINGS_GLIC_PERMISSIONS_CHROME_WEB_ACTUATION_TOGGLE_LEARN_MORE_ARIA_LABEL);
  EXPECT_EQ(spec->GetWebActuationStringId(WebActuationStringId::kWhenOn1),
            IDS_SETTINGS_GLIC_PERMISSIONS_WEB_ACTUATION_TOGGLE_WHEN_ON_1);
  EXPECT_EQ(spec->GetWebActuationStringId(WebActuationStringId::kWhenOn2),
            IDS_SETTINGS_GLIC_PERMISSIONS_WEB_ACTUATION_TOGGLE_WHEN_ON_2);
  EXPECT_EQ(spec->GetWebActuationStringId(WebActuationStringId::kConsider1),
            IDS_SETTINGS_GLIC_PERMISSIONS_WEB_ACTUATION_TOGGLE_CONSIDER_1);
  EXPECT_EQ(spec->GetWebActuationStringId(WebActuationStringId::kConsider2),
            IDS_SETTINGS_GLIC_PERMISSIONS_WEB_ACTUATION_TOGGLE_CONSIDER_2_V2);
  GlicWebActuationOptionalSettings optional_settings =
      spec->GetWebActuationOptionalSettings();
  EXPECT_EQ(
      optional_settings.consider_2_country_variant_id,
      IDS_SETTINGS_GLIC_PERMISSIONS_WEB_ACTUATION_TOGGLE_CONSIDER_2_V2_COUNTRY_VARIANT);
  ASSERT_TRUE(optional_settings.consider_2_links.has_value());
  EXPECT_EQ(optional_settings.consider_2_links->safely_url,
            "https://example.com/safely");
  EXPECT_EQ(optional_settings.consider_2_links->unexpected_results_url,
            "https://example.com/unexpected");
  EXPECT_EQ(
      optional_settings.consider_2_links->safely_aria_label_id,
      IDS_SETTINGS_GLIC_PERMISSIONS_WEB_ACTUATION_TOGGLE_CONSIDER_SAFELY_ARIA_LABEL);
  EXPECT_EQ(
      optional_settings.consider_2_links->unexpected_results_aria_label_id,
      IDS_SETTINGS_GLIC_PERMISSIONS_WEB_ACTUATION_TOGGLE_CONSIDER_UNEXPECTED_RESULTS_ARIA_LABEL);
  EXPECT_EQ(
      spec->GetWebActuationLearnMoreUrl(),
      GetHelpCenterUrl("https://support.google.com/gemini?p=custom_agent"));
  EXPECT_EQ(spec->GetWebActuationAction(WebActuationAction::kEnabled),
            "Glic.Settings.WebActuation.Enabled");
  EXPECT_EQ(spec->GetWebActuationAction(WebActuationAction::kDisabled),
            "Glic.Settings.WebActuation.Disabled");
  EXPECT_EQ(spec->GetWebActuationAction(WebActuationAction::kLearnMore),
            "Settings.AiPage.GlicShortcuts.WebActuationToggleLearnMoreClicked");
}

TEST(GlicProviderSpecImplTest, WebActuationSettingsParamsEnterprise) {
  {
    auto spec = CreateGlicProviderSpec(GlicProvider::kGeminiEnterprise, {});
    EXPECT_EQ(spec->GetWebActuationStringId(WebActuationStringId::kSublabel),
              IDS_SETTINGS_GEIC_WEB_ACTUATION_TOGGLE_SUBLABEL);
    EXPECT_EQ(spec->GetWebActuationStringId(
                  WebActuationStringId::kSublabelLearnMoreAriaLabel),
              IDS_SETTINGS_GEIC_WEB_ACTUATION_TOGGLE_LEARN_MORE_ARIA_LABEL);
    EXPECT_EQ(spec->GetWebActuationStringId(WebActuationStringId::kWhenOn1),
              IDS_SETTINGS_GEIC_WEB_ACTUATION_TOGGLE_WHEN_ON_1);
    EXPECT_EQ(spec->GetWebActuationStringId(WebActuationStringId::kWhenOn2),
              IDS_SETTINGS_GEIC_WEB_ACTUATION_TOGGLE_WHEN_ON_2);
    EXPECT_EQ(spec->GetWebActuationStringId(WebActuationStringId::kConsider1),
              IDS_SETTINGS_GEIC_WEB_ACTUATION_TOGGLE_CONSIDER_1);
    EXPECT_EQ(spec->GetWebActuationStringId(WebActuationStringId::kConsider2),
              IDS_SETTINGS_GEIC_WEB_ACTUATION_TOGGLE_CONSIDER_2);
    GlicWebActuationOptionalSettings optional_settings =
        spec->GetWebActuationOptionalSettings();
    EXPECT_FALSE(optional_settings.consider_2_country_variant_id.has_value());
    EXPECT_FALSE(optional_settings.consider_2_links.has_value());
    EXPECT_EQ(spec->GetWebActuationLearnMoreUrl(),
              GURL("https://docs.cloud.google.com/gemini/enterprise/docs/"
                   "get-started"));
    EXPECT_EQ(spec->GetWebActuationAction(WebActuationAction::kEnabled),
              "Geic.Settings.WebActuation.Enabled");
    EXPECT_EQ(spec->GetWebActuationAction(WebActuationAction::kDisabled),
              "Geic.Settings.WebActuation.Disabled");
    EXPECT_EQ(spec->GetWebActuationAction(WebActuationAction::kLearnMore),
              "Settings.AiPage.Geic.WebActuationToggleLearnMoreClicked");
  }
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeatureWithParameters(
        features::kGlicLearnMoreURLConfig,
        {{"geic-web-actuation-toggle-learn-more-url",
          "https://example.com/geic-actuation"}});
    auto spec = CreateGlicProviderSpec(GlicProvider::kGeminiEnterprise, {});
    EXPECT_EQ(spec->GetWebActuationLearnMoreUrl(),
              GURL("https://example.com/geic-actuation"));
  }
}

}  // namespace
}  // namespace glic
