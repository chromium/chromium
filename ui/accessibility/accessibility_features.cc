// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/accessibility/accessibility_features.h"

#include "base/feature_list.h"
#include "base/metrics/field_trial_params.h"
#include "build/build_config.h"
#include "build/chromecast_buildflags.h"
#include "ui/accessibility/ax_features.mojom-features.h"

#if BUILDFLAG(IS_ANDROID)
#include "base/android/android_info.h"
#endif

#if BUILDFLAG(IS_CHROMEOS)
#include "ash/constants/ash_features.h"
#endif

namespace features {

BASE_FEATURE(kAccessibilityPdfOcrForSelectToSpeak,
             "kAccessibilityPdfOcrForSelectToSpeak",
#if BUILDFLAG(IS_CHROMEOS)
             base::FEATURE_ENABLED_BY_DEFAULT
#else
             base::FEATURE_DISABLED_BY_DEFAULT
#endif  // BUILDFLAG(IS_CHROMEOS)
);
bool IsAccessibilityPdfOcrForSelectToSpeakEnabled() {
  return base::FeatureList::IsEnabled(
      ::features::kAccessibilityPdfOcrForSelectToSpeak);
}

BASE_FEATURE(kAccessibilityExposeSummaryAsHeading,
             base::FEATURE_DISABLED_BY_DEFAULT);
bool IsAccessibilityExposeSummaryAsHeadingEnabled() {
  return base::FeatureList::IsEnabled(
      ::features::kAccessibilityExposeSummaryAsHeading);
}

BASE_FEATURE(kAccessibilityPruneRedundantInlineConnectivity,
             base::FEATURE_DISABLED_BY_DEFAULT);
bool IsAccessibilityPruneRedundantInlineConnectivityEnabled() {
  return base::FeatureList::IsEnabled(
      ::features::kAccessibilityPruneRedundantInlineConnectivity);
}

BASE_FEATURE(kAccessibilityCheckAXNodeIDs, base::FEATURE_ENABLED_BY_DEFAULT);
bool IsAccessibilityCheckAXNodeIDsEnabled() {
  return base::FeatureList::IsEnabled(::features::kAccessibilityCheckAXNodeIDs);
}

BASE_FEATURE(kAccessibilityBrowserContextualWordBoundaries,
             base::FEATURE_DISABLED_BY_DEFAULT);
bool IsAccessibilityBrowserContextualWordBoundariesEnabled() {
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || \
    (BUILDFLAG(IS_LINUX) && !BUILDFLAG(IS_CASTOS))
  return base::FeatureList::IsEnabled(
      kAccessibilityBrowserContextualWordBoundaries);
#else
  return false;
#endif
}

BASE_FEATURE(kAccessibilityTextFormatting, base::FEATURE_ENABLED_BY_DEFAULT);
bool IsAccessibilityTextFormattingEnabled() {
  return base::FeatureList::IsEnabled(::features::kAccessibilityTextFormatting);
}

BASE_FEATURE(kAccessibilityHandleOccludingViews,
             base::FEATURE_ENABLED_BY_DEFAULT);
bool IsAccessibilityHandleOccludingViewsEnabled() {
  return base::FeatureList::IsEnabled(
      ::features::kAccessibilityHandleOccludingViews);
}

BASE_FEATURE(kAccessibilityLabeledBy, base::FEATURE_DISABLED_BY_DEFAULT);
bool IsAccessibilityLabeledByEnabled() {
  return base::FeatureList::IsEnabled(::features::kAccessibilityLabeledBy);
}

BASE_FEATURE(kAccessibilityMapToNewEditorialAnnotationsClassNames,
             base::FEATURE_DISABLED_BY_DEFAULT);
bool IsAccessibilityMapToNewEditorialAnnotationsClassNamesEnabled() {
  return base::FeatureList::IsEnabled(
      ::features::kAccessibilityMapToNewEditorialAnnotationsClassNames);
}

BASE_FEATURE(kAccessibilityDeprecateEditorialAnnotationsRoleDescriptions,
             base::FEATURE_DISABLED_BY_DEFAULT);
bool IsAccessibilityDeprecateEditorialAnnotationsRoleDescriptionsEnabled() {
  return IsAccessibilityMapToNewEditorialAnnotationsClassNamesEnabled() &&
         base::FeatureList::IsEnabled(
             ::features::
                 kAccessibilityDeprecateEditorialAnnotationsRoleDescriptions);
}

BASE_FEATURE(kAccessibilityMapToNewLandmarkClassNames,
             base::FEATURE_DISABLED_BY_DEFAULT);
bool IsAccessibilityMapToNewLandmarkClassNamesEnabled() {
  return base::FeatureList::IsEnabled(
      ::features::kAccessibilityMapToNewLandmarkClassNames);
}

BASE_FEATURE(kAccessibilityDeprecateLandmarkRoleDescriptions,
             base::FEATURE_DISABLED_BY_DEFAULT);
bool ShouldDeprecateLandmarkRoleDescriptions() {
  // Only deprecate roleDescription when the new landmark classNames are
  // enabled. Check the deprecation feature last so clients without the
  // mapping flag do not activate a field trial for it.
  return IsAccessibilityMapToNewLandmarkClassNamesEnabled() &&
         base::FeatureList::IsEnabled(
             ::features::kAccessibilityDeprecateLandmarkRoleDescriptions);
}

BASE_FEATURE(kAccessibilityMapToNewDocumentStructureClassNames,
             base::FEATURE_DISABLED_BY_DEFAULT);
bool IsAccessibilityMapToNewDocumentStructureClassNamesEnabled() {
  return base::FeatureList::IsEnabled(
      ::features::kAccessibilityMapToNewDocumentStructureClassNames);
}

BASE_FEATURE(kAccessibilityDeprecateDocumentStructureRoleDescriptions,
             base::FEATURE_DISABLED_BY_DEFAULT);
bool ShouldDeprecateDocumentStructureRoleDescriptions() {
  // Only deprecate roleDescription when the new document structure classNames
  // are enabled. Check the deprecation feature last so clients without the
  // mapping flag do not activate a field trial for it.
  return IsAccessibilityMapToNewDocumentStructureClassNamesEnabled() &&
         base::FeatureList::IsEnabled(
             ::features::
                 kAccessibilityDeprecateDocumentStructureRoleDescriptions);
}

BASE_FEATURE(kAccessibilityMapToNewTextFormattingClassNames,
             base::FEATURE_DISABLED_BY_DEFAULT);
bool IsAccessibilityMapToNewTextFormattingClassNamesEnabled() {
  return base::FeatureList::IsEnabled(
      ::features::kAccessibilityMapToNewTextFormattingClassNames);
}

BASE_FEATURE(kAccessibilityDeprecateTextFormattingRoleDescriptions,
             base::FEATURE_DISABLED_BY_DEFAULT);
bool ShouldDeprecateTextFormattingRoleDescriptions() {
  return IsAccessibilityMapToNewTextFormattingClassNamesEnabled() &&
         base::FeatureList::IsEnabled(
             ::features::kAccessibilityDeprecateTextFormattingRoleDescriptions);
}

BASE_FEATURE(kAccessibilityTreeForViews, base::FEATURE_DISABLED_BY_DEFAULT);
bool IsAccessibilityTreeForViewsEnabled() {
  return base::FeatureList::IsEnabled(::features::kAccessibilityTreeForViews);
}

BASE_FEATURE(kViewsAccessibilitySerializeOnDataChanged,
             base::FEATURE_ENABLED_BY_DEFAULT);
bool IsViewsAccessibilitySerializeOnDataChangeEnabled() {
  return base::FeatureList::IsEnabled(
      ::features::kViewsAccessibilitySerializeOnDataChanged);
}

BASE_FEATURE(kImageDescriptionsAlternateRouting,
             base::FEATURE_DISABLED_BY_DEFAULT);
bool IsImageDescriptionsAlternateRoutingEnabled() {
  return base::FeatureList::IsEnabled(
      ::features::kImageDescriptionsAlternateRouting);
}

BASE_FEATURE(kExtensionManifestV3NetworkSpeechSynthesis,
             base::FEATURE_ENABLED_BY_DEFAULT);
bool IsExtensionManifestV3NetworkSpeechSynthesisEnabled() {
  return base::FeatureList::IsEnabled(
      ::features::kExtensionManifestV3NetworkSpeechSynthesis);
}

BASE_FEATURE(kAXRandomizedStressTests, base::FEATURE_DISABLED_BY_DEFAULT);
bool IsAXRandomizedStressTestsEnabled() {
  return base::FeatureList::IsEnabled(::features::kAXRandomizedStressTests);
}

BASE_FEATURE(kAccessibilityOnScreenMode,
             "AccessibilityOnScreenAXMode",
             base::FEATURE_DISABLED_BY_DEFAULT);

bool IsAccessibilityOnScreenAXModeEnabled() {
  return base::FeatureList::IsEnabled(::features::kAccessibilityOnScreenMode);
}

BASE_FEATURE(kAccessibilityCanvas, base::FEATURE_DISABLED_BY_DEFAULT);
bool IsAccessibilityCanvasEnabled() {
  return base::FeatureList::IsEnabled(::features::kAccessibilityCanvas);
}

BASE_FEATURE(kEnableCollectAccessibilityHeuristicInCanvasUkm,
             base::FEATURE_DISABLED_BY_DEFAULT);

bool IsCollectAccessibilityHeuristicInCanvasUkmEnabled() {
  return base::FeatureList::IsEnabled(
      ::features::kEnableCollectAccessibilityHeuristicInCanvasUkm);
}

BASE_FEATURE(kAccessibilityAsyncActions, base::FEATURE_ENABLED_BY_DEFAULT);

bool IsAccessibilityAsyncActionsEnabled() {
  return base::FeatureList::IsEnabled(::features::kAccessibilityAsyncActions);
}

#if BUILDFLAG(IS_WIN)
BASE_FEATURE(kAccessibilityWinAXFragmentRootParent,
             base::FEATURE_ENABLED_BY_DEFAULT);
bool IsAccessibilityWinAXFragmentRootParentEnabled() {
  return base::FeatureList::IsEnabled(
      ::features::kAccessibilityWinAXFragmentRootParent);
}

BASE_FEATURE(kFixNarratorWebContentContainment,
             base::FEATURE_ENABLED_BY_DEFAULT);

bool IsFixNarratorWebContentContainmentEnabled() {
  return base::FeatureList::IsEnabled(
      ::features::kFixNarratorWebContentContainment);
}

BASE_FEATURE(kIChromeAccessible, base::FEATURE_DISABLED_BY_DEFAULT);
bool IsIChromeAccessibleEnabled() {
  return base::FeatureList::IsEnabled(::features::kIChromeAccessible);
}

BASE_FEATURE(kUiaDisconnectRootProviders, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kUiaEventOptimization, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kUiaMathMlSupport, base::FEATURE_ENABLED_BY_DEFAULT);
bool IsUiaMathMlSupportEnabled() {
  return base::FeatureList::IsEnabled(::features::kUiaMathMlSupport);
}

BASE_FEATURE(kAccessibilityGroupLocationChangeByCommonAncestor,
             base::FEATURE_ENABLED_BY_DEFAULT);
bool IsAccessibilityGroupLocationChangeByCommonAncestorEnabled() {
  return base::FeatureList::IsEnabled(
      ::features::kAccessibilityGroupLocationChangeByCommonAncestor);
}
#endif  // BUILDFLAG(IS_WIN)

#if BUILDFLAG(IS_CHROMEOS)
bool IsDictationOfflineAvailable() {
  return base::FeatureList::IsEnabled(
      ash::features::kOnDeviceSpeechRecognition);
}

BASE_FEATURE(kExperimentalAccessibilityDictationContextChecking,
             base::FEATURE_DISABLED_BY_DEFAULT);
bool IsExperimentalAccessibilityDictationContextCheckingEnabled() {
  return base::FeatureList::IsEnabled(
      ::features::kExperimentalAccessibilityDictationContextChecking);
}

BASE_FEATURE(kAccessibilityShakeToLocate, base::FEATURE_ENABLED_BY_DEFAULT);
bool IsAccessibilityShakeToLocateEnabled() {
  return base::FeatureList::IsEnabled(::features::kAccessibilityShakeToLocate);
}

BASE_FEATURE(kAccessibilityManifestV3ChromeVox,
             base::FEATURE_ENABLED_BY_DEFAULT);
bool IsAccessibilityManifestV3EnabledForChromeVox() {
  return base::FeatureList::IsEnabled(
      ::features::kAccessibilityManifestV3ChromeVox);
}

BASE_FEATURE(kAccessibilityChromeVoxJapaneseBraille,
             base::FEATURE_ENABLED_BY_DEFAULT);
bool IsAccessibilityChromeVoxJapaneseBrailleEnabled() {
  return base::FeatureList::IsEnabled(
      ::features::kAccessibilityChromeVoxJapaneseBraille);
}

BASE_FEATURE(kAccessibilityGoogleTtsAutomaticReconnect,
             base::FEATURE_ENABLED_BY_DEFAULT);
bool IsAccessibilityGoogleTtsAutomaticReconnectEnabled() {
  return base::FeatureList::IsEnabled(
      ::features::kAccessibilityGoogleTtsAutomaticReconnect);
}

BASE_FEATURE(kAccessibilityHoverText, base::FEATURE_DISABLED_BY_DEFAULT);
bool IsAccessibilityHoverTextEnabled() {
  return base::FeatureList::IsEnabled(::features::kAccessibilityHoverText);
}

#endif  // BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(IS_ANDROID)

BASE_FEATURE(kAccessibilityClearCacheOnCrossDocumentNav,
             base::FEATURE_DISABLED_BY_DEFAULT);
bool IsAccessibilityClearCacheOnCrossDocumentNavEnabled() {
  return base::FeatureList::IsEnabled(
      ::features::kAccessibilityClearCacheOnCrossDocumentNav);
}

BASE_FEATURE(kAccessibilityInlineLineSeparators,
             base::FEATURE_DISABLED_BY_DEFAULT);
bool IsAccessibilityInlineLineSeparatorsEnabled() {
  return base::FeatureList::IsEnabled(
      ::features::kAccessibilityInlineLineSeparators);
}

BASE_FEATURE(kAccessibilityMagnificationFollowsFocusKeyboardAttached,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kAccessibilityMagnificationFollowsFocusNoKeyboard,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kAccessibilityAndroidMath, base::FEATURE_ENABLED_BY_DEFAULT);
bool IsAccessibilityAndroidMathEnabled() {
  return base::FeatureList::IsEnabled(::features::kAccessibilityAndroidMath);
}

BASE_FEATURE(kAccessibilityAndroidBackgroundThread,
             base::FEATURE_DISABLED_BY_DEFAULT);
bool IsAccessibilityAndroidBackgroundThreadEnabled() {
  // The background thread owns an embedded window, which needs
  // `SurfaceControlViewHost` from Android R. Check the feature last, so that
  // only devices that can use it join a field trial.
  return base::android::android_info::sdk_int() >=
             base::android::android_info::SDK_VERSION_R &&
         base::FeatureList::IsEnabled(
             ::features::kAccessibilityAndroidBackgroundThread);
}

BASE_FEATURE(kAccessibilitySelectionOffsetTypes,
             base::FEATURE_DISABLED_BY_DEFAULT);
bool IsAccessibilitySelectionOffsetTypesEnabled() {
  return base::FeatureList::IsEnabled(
      ::features::kAccessibilitySelectionOffsetTypes);
}

BASE_FEATURE(kAccessibilityDeferDocumentSelectionChanged,
             base::FEATURE_ENABLED_BY_DEFAULT);
bool IsAccessibilityDeferDocumentSelectionChangedEnabled() {
  return base::FeatureList::IsEnabled(
      ::features::kAccessibilityDeferDocumentSelectionChanged);
}

#endif  // BUILDFLAG(IS_ANDROID)

bool IsReadAloudNativeEnabled() {
  return base::FeatureList::IsEnabled(ax::mojom::features::kReadAloudNative);
}

bool IsReadAloudServerSynthesizerEnabled() {
  std::optional<bool> override_state = base::FeatureList::GetStateIfOverridden(
      ax::mojom::features::kReadAloudServerSynthesizer);
  if (override_state.has_value() && !override_state.value()) {
    return false;
  }
  return base::FeatureList::IsEnabled(
             ax::mojom::features::kReadAloudServerSynthesizer) ||
         base::FeatureList::IsEnabled(ax::mojom::features::kReadAloudNative);
}

bool IsReadAloudSystemTtsFallbackEnabled() {
  return base::FeatureList::IsEnabled(
      ax::mojom::features::kReadAloudSystemTtsFallback);
}

#if !BUILDFLAG(IS_ANDROID)
#if !BUILDFLAG(IS_CHROMEOS)
BASE_FEATURE(kPageColorsSettings, base::FEATURE_DISABLED_BY_DEFAULT);
bool IsPageColorsSettingsEnabled() {
  return base::FeatureList::IsEnabled(::features::kPageColorsSettings);
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

bool IsScreenAIMainContentExtractionEnabled() {
  return base::FeatureList::IsEnabled(
      ax::mojom::features::kScreenAIMainContentExtractionEnabled);
}

bool IsScreenAIOCREnabled() {
  return base::FeatureList::IsEnabled(ax::mojom::features::kScreenAIOCREnabled);
}

BASE_FEATURE(kImprovedReadAloud, base::FEATURE_DISABLED_BY_DEFAULT);
bool IsImprovedReadAloudEnabled() {
  return base::FeatureList::IsEnabled(::features::kImprovedReadAloud);
}

BASE_FEATURE(kReadAnythingImprovedUi, base::FEATURE_DISABLED_BY_DEFAULT);
bool IsReadAnythingImprovedUiEnabled() {
  return base::FeatureList::IsEnabled(::features::kReadAnythingImprovedUi);
}

BASE_FEATURE(kPdfAccessibilityHeuristicEnhancements,
             base::FEATURE_DISABLED_BY_DEFAULT);
bool IsPdfAccessibilityHeuristicEnhancementsEnabled() {
  return base::FeatureList::IsEnabled(
      ::features::kPdfAccessibilityHeuristicEnhancements);
}

BASE_FEATURE(kReadAnythingMenuShuffleExperiment,
             base::FEATURE_DISABLED_BY_DEFAULT);
bool IsReadAnythingMenuShuffleExperimentEnabled() {
  return base::FeatureList::IsEnabled(
      ::features::kReadAnythingMenuShuffleExperiment);
}

namespace {
constexpr base::FeatureParam<ReadAnythingMenuShuffleExperimentGroup>::Option
    kReadAnythingMenuShuffleExperimentParamOptions[3] = {
        {ReadAnythingMenuShuffleExperimentGroup::kDefault,
         "MenuShuffleDefault"},
        {ReadAnythingMenuShuffleExperimentGroup::kPlaceWithSeparation,
         "MenuShuffleSeparation"},
        {ReadAnythingMenuShuffleExperimentGroup::kPlaceAtBottom,
         "MenuShufflePlaceAtBottom"}};

BASE_FEATURE_ENUM_PARAM(ReadAnythingMenuShuffleExperimentGroup,
                        kReadAnythingMenuShuffleExperimentParam,
                        &kReadAnythingMenuShuffleExperiment,
                        "read_anything_menu_shuffle_group_name",
                        ReadAnythingMenuShuffleExperimentGroup::kDefault,
                        &kReadAnythingMenuShuffleExperimentParamOptions);
}  // namespace

ReadAnythingMenuShuffleExperimentGroup
GetReadAnythingMenuShuffleExperimentGroup() {
  CHECK(IsReadAnythingMenuShuffleExperimentEnabled());
  return kReadAnythingMenuShuffleExperimentParam.Get();
}

bool IsReadAnythingReadAloudExperimentalPlaybackUiEnabled() {
  return base::FeatureList::IsEnabled(
      ax::mojom::features::kReadAnythingReadAloudExperimentalPlaybackUi);
}

BASE_FEATURE(kReadAnythingAiPlaybackFeedbackOther,
             base::FEATURE_DISABLED_BY_DEFAULT);
bool IsReadAnythingAiPlaybackFeedbackOtherEnabled() {
  return IsReadAnythingReadAloudExperimentalPlaybackUiEnabled() &&
         base::FeatureList::IsEnabled(
             ::features::kReadAnythingAiPlaybackFeedbackOther);
}

BASE_FEATURE(kReadAnythingReadAloudPhraseHighlighting,
             base::FEATURE_DISABLED_BY_DEFAULT);
bool IsReadAnythingReadAloudPhraseHighlightingEnabled() {
  return base::FeatureList::IsEnabled(
      ::features::kReadAnythingReadAloudPhraseHighlighting);
}

BASE_FEATURE(kReadAnythingOmniboxChip, base::FEATURE_ENABLED_BY_DEFAULT);
bool IsReadAnythingOmniboxChipEnabled() {
  return base::FeatureList::IsEnabled(::features::kReadAnythingOmniboxChip);
}

BASE_FEATURE(kReadAnythingTranslation, base::FEATURE_DISABLED_BY_DEFAULT);
bool IsReadAnythingTranslationEnabled() {
  return base::FeatureList::IsEnabled(::features::kReadAnythingTranslation);
}

BASE_FEATURE(kHatsReadingModeSurvey, base::FEATURE_DISABLED_BY_DEFAULT);
bool IsHatsReadingModeSurveyEnabled() {
  return base::FeatureList::IsEnabled(::features::kHatsReadingModeSurvey);
}

BASE_FEATURE(kReadAnythingWithReadability, base::FEATURE_ENABLED_BY_DEFAULT);
bool IsReadAnythingWithReadabilityEnabled() {
  return base::FeatureList::IsEnabled(::features::kReadAnythingWithReadability);
}

BASE_FEATURE(kReadAnythingDistillationQualityEvaluation,
             base::FEATURE_DISABLED_BY_DEFAULT);
bool IsReadAnythingDistillationQualityEvaluationEnabled() {
  return base::FeatureList::IsEnabled(
      ::features::kReadAnythingDistillationQualityEvaluation);
}

BASE_FEATURE(kReadAnythingDistillerRefactor, base::FEATURE_ENABLED_BY_DEFAULT);
bool IsReadAnythingDistillerRefactorEnabled() {
  return base::FeatureList::IsEnabled(
      ::features::kReadAnythingDistillerRefactor);
}

BASE_FEATURE(kImmersiveReadAnythingPrint, base::FEATURE_DISABLED_BY_DEFAULT);
bool IsImmersiveReadAnythingPrintEnabled() {
  return base::FeatureList::IsEnabled(::features::kImmersiveReadAnythingPrint);
}

BASE_FEATURE(kReadAnythingSendFeedback, base::FEATURE_DISABLED_BY_DEFAULT);
bool IsReadAnythingSendFeedbackEnabled() {
  return base::FeatureList::IsEnabled(::features::kReadAnythingSendFeedback);
}

BASE_FEATURE(kReadAnythingSmartSpacingMetrics,
             base::FEATURE_ENABLED_BY_DEFAULT);
bool IsReadAnythingSmartSpacingMetricsEnabled() {
  return base::FeatureList::IsEnabled(
      ::features::kReadAnythingSmartSpacingMetrics);
}

// This feature is only used in tests and must not be enabled by default.
BASE_FEATURE(kScreenAITestMode, base::FEATURE_DISABLED_BY_DEFAULT);
bool IsScreenAITestModeEnabled() {
  return base::FeatureList::IsEnabled(::features::kScreenAITestMode);
}

#endif  // !BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_MAC)
// Enables the switchover to the newer NSAccessibility property-based API.
BASE_FEATURE(kMacAccessibilityAPIMigration, base::FEATURE_DISABLED_BY_DEFAULT);
bool IsMacAccessibilityAPIMigrationEnabled() {
  return base::FeatureList::IsEnabled(
      ::features::kMacAccessibilityAPIMigration);
}

BASE_FEATURE(kMacAccessibilityOptimizeChildrenChanged,
             base::FEATURE_ENABLED_BY_DEFAULT);
bool IsMacAccessibilityOptimizeChildrenChangedEnabled() {
  return base::FeatureList::IsEnabled(
      ::features::kMacAccessibilityOptimizeChildrenChanged);
}

BASE_FEATURE(kAccessibilityRemoteUIApp, base::FEATURE_ENABLED_BY_DEFAULT);
bool IsAccessibilityRemoteUIAppEnabled() {
  return base::FeatureList::IsEnabled(::features::kAccessibilityRemoteUIApp);
}

BASE_FEATURE(kBlockRootWindowAccessibleNameChangeEvent,
             base::FEATURE_ENABLED_BY_DEFAULT);
bool IsBlockRootWindowAccessibleNameChangeEventEnabled() {
  return base::FeatureList::IsEnabled(
      ::features::kBlockRootWindowAccessibleNameChangeEvent);
}

BASE_FEATURE(kMacAccessibilityTextOperation, base::FEATURE_DISABLED_BY_DEFAULT);
bool IsMacAccessibilityTextOperationEnabled() {
  return base::FeatureList::IsEnabled(
      ::features::kMacAccessibilityTextOperation);
}
#endif  // BUILDFLAG(IS_MAC)

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
BASE_FEATURE(kWasmTtsEngineAutoInstallDisabled,
             base::FEATURE_DISABLED_BY_DEFAULT);
bool IsWasmTtsEngineAutoInstallDisabled() {
  return base::FeatureList::IsEnabled(
      ::features::kWasmTtsEngineAutoInstallDisabled);
}
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

}  // namespace features
