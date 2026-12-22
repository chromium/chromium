// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Define all the base::Features used by ui/accessibility.
#ifndef UI_ACCESSIBILITY_ACCESSIBILITY_FEATURES_H_
#define UI_ACCESSIBILITY_ACCESSIBILITY_FEATURES_H_

#include "base/feature_list.h"
#include "build/build_config.h"
#include "ui/accessibility/ax_base_export.h"
#include "ui/accessibility/ax_features.mojom-features.h"

// This file declares base::Features related to the ui/accessibility code.
//
// If your flag is for all platforms, include it in the first section. If
// the flag is build-specific, include it in the appropriate section or
// add a new section if needed.
//
// Keep all sections ordered alphabetically.
//
// Include the base declaration, and a bool "is...Enabled()" getter for
// convenience and consistency. The bool method does not need a comment. Place a
// comment above the feature flag describing what the flag does when enabled.
// For example, a new entry should look like:
//
//    // <<effect of the experiment>>
//    AX_BASE_EXPORT BASE_DECLARE_FEATURE(kNewFeature);
//    AX_BASE_EXPORT bool IsNewFeatureEnabled();
//
// In the .cc file, a corresponding new entry should look like:
//
//    BASE_FEATURE(kNewFeature, base::FEATURE_DISABLED_BY_DEFAULT);
//    bool IsNewFeatureEnabled() {
//      return base::FeatureList::IsEnabled(::features::kNewFeature);
//    }
//
// Your feature name should start with "kAccessibility". There is no need to
// include the words "enabled" or "experimental", as these are implied. We
// include accessibility to differentiate these features from others in
// Chromium.

namespace features {

// Enable PDF OCR for Select-to-Speak. It will be disabled by default on
// platforms other than ChromeOS as STS is available only on ChromeOS.
AX_BASE_EXPORT BASE_DECLARE_FEATURE(kAccessibilityPdfOcrForSelectToSpeak);
AX_BASE_EXPORT bool IsAccessibilityPdfOcrForSelectToSpeakEnabled();

AX_BASE_EXPORT BASE_DECLARE_FEATURE(
    kAccessibilityPruneRedundantInlineConnectivity);
AX_BASE_EXPORT bool IsAccessibilityPruneRedundantInlineConnectivityEnabled();

// Check AXNodeIDs sent over Mojo
AX_BASE_EXPORT BASE_DECLARE_FEATURE(kAccessibilityCheckAXNodeIDs);
AX_BASE_EXPORT bool IsAccessibilityCheckAXNodeIDsEnabled();

// Compute word boundaries lazily across inline text boxes in live desktop
// accessibility trees instead of serializing per-box word offsets in Blink.
AX_BASE_EXPORT BASE_DECLARE_FEATURE(
    kAccessibilityBrowserContextualWordBoundaries);
AX_BASE_EXPORT bool IsAccessibilityBrowserContextualWordBoundariesEnabled();

// Enables the addition of text formatting information to the Android
// AccessibilityNodeInfo accessibility tree.
AX_BASE_EXPORT BASE_DECLARE_FEATURE(kAccessibilityTextFormatting);
AX_BASE_EXPORT bool IsAccessibilityTextFormattingEnabled();

// Enables handling of occluding views belonging to overlaid "
// "browser's UI.
AX_BASE_EXPORT BASE_DECLARE_FEATURE(kAccessibilityHandleOccludingViews);
AX_BASE_EXPORT bool IsAccessibilityHandleOccludingViewsEnabled();

// Enables the addition of `labeledby` relationships in the accessibility tree.
AX_BASE_EXPORT BASE_DECLARE_FEATURE(kAccessibilityLabeledBy);
AX_BASE_EXPORT bool IsAccessibilityLabeledByEnabled();

// When enabled, uses new Android API className mappings for editorial
// annotation roles.
AX_BASE_EXPORT BASE_DECLARE_FEATURE(
    kAccessibilityMapToNewEditorialAnnotationsClassNames);
AX_BASE_EXPORT bool
IsAccessibilityMapToNewEditorialAnnotationsClassNamesEnabled();

// When enabled alongside kAccessibilityMapToNewEditorialAnnotationsClassNames,
// stops populating the role string in roleDescription for editorial annotation
// roles that use the new Android className mappings.
AX_BASE_EXPORT BASE_DECLARE_FEATURE(
    kAccessibilityDeprecateEditorialAnnotationsRoleDescriptions);
AX_BASE_EXPORT bool
IsAccessibilityDeprecateEditorialAnnotationsRoleDescriptionsEnabled();

// When enabled, uses new Android API className mappings for landmark roles
// (banner, contentinfo, header, footer, sectionheader, sectionfooter, etc.)
// while continuing to populate the role string in roleDescription until
// deprecated.
AX_BASE_EXPORT BASE_DECLARE_FEATURE(kAccessibilityMapToNewLandmarkClassNames);
AX_BASE_EXPORT bool IsAccessibilityMapToNewLandmarkClassNamesEnabled();

// When enabled alongside kAccessibilityMapToNewLandmarkClassNames, stops
// populating the role string in roleDescription for landmark roles with
// Android className mappings (including navigation and search, whose Android
// className mappings are already enabled; author-specified
// aria-roledescription is preserved). Use
// ShouldDeprecateLandmarkRoleDescriptions() to check whether deprecation is
// active, as it also requires kAccessibilityMapToNewLandmarkClassNames to be
// enabled.
AX_BASE_EXPORT BASE_DECLARE_FEATURE(
    kAccessibilityDeprecateLandmarkRoleDescriptions);
AX_BASE_EXPORT bool ShouldDeprecateLandmarkRoleDescriptions();

// When enabled, uses new Android API className mappings for document structure
// roles (note, term, article, feed, figure, definition, separator, etc.) while
// continuing to populate the role string in roleDescription until deprecated.
AX_BASE_EXPORT BASE_DECLARE_FEATURE(
    kAccessibilityMapToNewDocumentStructureClassNames);
AX_BASE_EXPORT bool IsAccessibilityMapToNewDocumentStructureClassNamesEnabled();

// When enabled alongside kAccessibilityMapToNewDocumentStructureClassNames,
// stops populating the role string in roleDescription for document structure
// roles that use the new Android className mappings (author-specified
// aria-roledescription is preserved). Use
// ShouldDeprecateDocumentStructureRoleDescriptions() to check whether
// deprecation is active, as it also requires
// kAccessibilityMapToNewDocumentStructureClassNames to be enabled.
AX_BASE_EXPORT BASE_DECLARE_FEATURE(
    kAccessibilityDeprecateDocumentStructureRoleDescriptions);
AX_BASE_EXPORT bool ShouldDeprecateDocumentStructureRoleDescriptions();

// When enabled, uses new Android API className mappings for text formatting
// roles while continuing to populate the role string in roleDescription until
// deprecated.
AX_BASE_EXPORT BASE_DECLARE_FEATURE(
    kAccessibilityMapToNewTextFormattingClassNames);
AX_BASE_EXPORT bool IsAccessibilityMapToNewTextFormattingClassNamesEnabled();

// When enabled alongside kAccessibilityMapToNewTextFormattingClassNames, stops
// populating the role string in roleDescription for text formatting roles that
// use the new Android className mappings (author-specified
// aria-roledescription is preserved). Use
// ShouldDeprecateTextFormattingRoleDescriptions() to check whether deprecation
// is active, as it also requires kAccessibilityMapToNewTextFormattingClassNames
// to be enabled.
AX_BASE_EXPORT BASE_DECLARE_FEATURE(
    kAccessibilityDeprecateTextFormattingRoleDescriptions);
AX_BASE_EXPORT bool ShouldDeprecateTextFormattingRoleDescriptions();

// Expose the accessibility tree for views via an AXTree of AXNodes.
AX_BASE_EXPORT BASE_DECLARE_FEATURE(kAccessibilityTreeForViews);
AX_BASE_EXPORT bool IsAccessibilityTreeForViewsEnabled();

// Serialize Views' accessibility data as soon as it changes.
AX_BASE_EXPORT BASE_DECLARE_FEATURE(kViewsAccessibilitySerializeOnDataChange);
AX_BASE_EXPORT bool IsViewsAccessibilitySerializeOnDataChangeEnabled();

// Use Alternative mechanism for acquiring image descriptions.
AX_BASE_EXPORT BASE_DECLARE_FEATURE(kImageDescriptionsAlternateRouting);
AX_BASE_EXPORT bool IsImageDescriptionsAlternateRoutingEnabled();



// Expose <summary>" as a heading instead of a button.
// Two reasons to try this:
// 1. Unlike for a button, JAWS will not enforce leafiness for a heading, so
// that things like child links will still be presented to the user.
// 2. The user can use heading navigation for summaries.
// We may decide to scale this back for use cases such as a summary inside of
// a table or a list.
// Experiment until we validate the approach with ATs and ARIA WG.
AX_BASE_EXPORT BASE_DECLARE_FEATURE(kAccessibilityExposeSummaryAsHeading);
AX_BASE_EXPORT bool IsAccessibilityExposeSummaryAsHeadingEnabled();

// Extension manifest v3 migration for network speech synthesis.
AX_BASE_EXPORT BASE_DECLARE_FEATURE(kExtensionManifestV3NetworkSpeechSynthesis);
AX_BASE_EXPORT bool IsExtensionManifestV3NetworkSpeechSynthesisEnabled();

// Randomly turn the accessibility engine on based on certain conditions. We do
// not put this flag in chrome://flags so we can get the cleanest data possible.
AX_BASE_EXPORT BASE_DECLARE_FEATURE(kAXRandomizedStressTests);
AX_BASE_EXPORT bool IsAXRandomizedStressTestsEnabled();

// Enable the experimental on-screen AXMode .
// TODO(accessibility): Only turn on the experimental On-Screen mode for when
// screen readers are not running. This is an experimental mode for now, so this
// is fine for now.
AX_BASE_EXPORT BASE_DECLARE_FEATURE(kAccessibilityOnScreenMode);

// Returns true if the on screen AXMode is enabled.
AX_BASE_EXPORT bool IsAccessibilityOnScreenAXModeEnabled();

// Enables canvas accessibility.
AX_BASE_EXPORT BASE_DECLARE_FEATURE(kAccessibilityCanvas);
AX_BASE_EXPORT bool IsAccessibilityCanvasEnabled();

// Controls whether canvas accessibility heuristic results are collected via
// UKM.
AX_BASE_EXPORT BASE_DECLARE_FEATURE(
    kEnableCollectAccessibilityHeuristicInCanvasUkm);
AX_BASE_EXPORT bool IsCollectAccessibilityHeuristicInCanvasUkmEnabled();

// Defers renderer accessibility actions, hit tests, image annotations,
// Canvas2D, Autofill, and PDF accessibility updates until Blink layout, paint
// properties, and accessibility state are clean.
AX_BASE_EXPORT BASE_DECLARE_FEATURE(kAccessibilityAsyncActions);
AX_BASE_EXPORT bool IsAccessibilityAsyncActionsEnabled();

#if BUILDFLAG(IS_WIN)
// This is a killswitch. Controls whether
// HWNDMessageHandler::GetParentOfAXFragmentRoot returns nullptr (legacy) or
// delegates to GetParentNativeViewAccessible().
AX_BASE_EXPORT BASE_DECLARE_FEATURE(kAccessibilityWinAXFragmentRootParent);
AX_BASE_EXPORT bool IsAccessibilityWinAXFragmentRootParentEnabled();

// When enabled, modify the exposed UIA accessibility tree to match Narrator's
// expectations. This fixes a bug keeping Narrator's cursor contained within
// the web content.
AX_BASE_EXPORT BASE_DECLARE_FEATURE(kFixNarratorWebContentContainment);
AX_BASE_EXPORT bool IsFixNarratorWebContentContainmentEnabled();

// Use Chrome-specific accessibility COM API.
AX_BASE_EXPORT BASE_DECLARE_FEATURE(kIChromeAccessible);
AX_BASE_EXPORT bool IsIChromeAccessibleEnabled();

// Enables calls to UiaDisconnectProvider when destroying a AXFragmentRootWin's
// HWND.
AX_BASE_EXPORT BASE_DECLARE_FEATURE(kUiaDisconnectRootProviders);

// Optimizes event firing by only emitting events when at least one listener is
// subscribed. Killswitch to turn it off in case this work has negative
// side-effects on assistive technologies.
// TODO(https://crbug.com/402375302): Remove in M155.
AX_BASE_EXPORT BASE_DECLARE_FEATURE(kUiaEventOptimization);

// Enables MathML support in Windows UI Automation (UIA) implementation by
// adding a custom property for exposing mathematical content to assistive
// technologies.
AX_BASE_EXPORT BASE_DECLARE_FEATURE(kUiaMathMlSupport);
AX_BASE_EXPORT bool IsUiaMathMlSupportEnabled();

// Group location-changed events by sending a single location changed event
// on the root of the subtree containing all location-change events. This
// feature-flag is enabled by default as a kill-switch for the event semantics
// change.
AX_BASE_EXPORT BASE_DECLARE_FEATURE(
    kAccessibilityGroupLocationChangeByCommonAncestor);
AX_BASE_EXPORT bool IsAccessibilityGroupLocationChangeByCommonAncestorEnabled();
#endif  // BUILDFLAG(IS_WIN)

#if BUILDFLAG(IS_CHROMEOS)
// TODO(accessibility): Should this be moved to ash_features.cc?
AX_BASE_EXPORT bool IsDictationOfflineAvailable();

// Allow context checking with the accessibility Dictation
// feature.
AX_BASE_EXPORT BASE_DECLARE_FEATURE(
    kExperimentalAccessibilityDictationContextChecking);
AX_BASE_EXPORT bool
IsExperimentalAccessibilityDictationContextCheckingEnabled();

// Controls whether the shake cursor to locate feature is available.
AX_BASE_EXPORT BASE_DECLARE_FEATURE(kAccessibilityShakeToLocate);
AX_BASE_EXPORT bool IsAccessibilityShakeToLocateEnabled();

AX_BASE_EXPORT BASE_DECLARE_FEATURE(kAccessibilityManifestV3ChromeVox);
AX_BASE_EXPORT bool IsAccessibilityManifestV3EnabledForChromeVox();

AX_BASE_EXPORT BASE_DECLARE_FEATURE(kAccessibilityChromeVoxJapaneseBraille);
AX_BASE_EXPORT bool IsAccessibilityChromeVoxJapaneseBrailleEnabled();

// Controls whether Google TTS automatically attempts to reconnect.
AX_BASE_EXPORT BASE_DECLARE_FEATURE(kAccessibilityGoogleTtsAutomaticReconnect);
AX_BASE_EXPORT bool IsAccessibilityGoogleTtsAutomaticReconnectEnabled();

// Controls whether the ChromeOS Hover Text accessibility feature is available.
AX_BASE_EXPORT BASE_DECLARE_FEATURE(kAccessibilityHoverText);
AX_BASE_EXPORT bool IsAccessibilityHoverTextEnabled();

#endif  // BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(IS_ANDROID)

// Clear `AccessibilityNodeInfo` cache on cross-document navigation to mitigate
// memory leakage.
AX_BASE_EXPORT BASE_DECLARE_FEATURE(kAccessibilityClearCacheOnCrossDocumentNav);
AX_BASE_EXPORT bool IsAccessibilityClearCacheOnCrossDocumentNavEnabled();

// When populating the AccessibilityNodeInfo on Android, Clank will insert Line
// Separator U+2028 characters in the text to denote soft line breaks.
AX_BASE_EXPORT BASE_DECLARE_FEATURE(kAccessibilityInlineLineSeparators);
AX_BASE_EXPORT bool IsAccessibilityInlineLineSeparatorsEnabled();

// Propagate bounding rectangles of cursor moves and input focus changes to the
// Android platform to allow Magnification to follow them. For compatibility
// with older behaviour, Android SDK levels before Baklava 36.1 will only be
// notified on cursor moves. Feature controls behavior for when a keyboard is
// attached.
AX_BASE_EXPORT BASE_DECLARE_FEATURE(
    kAccessibilityMagnificationFollowsFocusKeyboardAttached);

// Similar to kAccessibilityMagnificationFollowsFocusKeyboardAttached but
// controls behavior when no keyboard is attached.
AX_BASE_EXPORT BASE_DECLARE_FEATURE(
    kAccessibilityMagnificationFollowsFocusNoKeyboard);

// Enables MathML support for Android.
AX_BASE_EXPORT BASE_DECLARE_FEATURE(kAccessibilityAndroidMath);
AX_BASE_EXPORT bool IsAccessibilityAndroidMathEnabled();

// When enabled, web content accessibility runs on a background thread instead
// of the UI thread. Use `IsAccessibilityAndroidBackgroundThreadEnabled()` to
// check it. It returns true only when the device runs Android R or later and
// the feature is enabled.
AX_BASE_EXPORT BASE_DECLARE_FEATURE(kAccessibilityAndroidBackgroundThread);
AX_BASE_EXPORT bool IsAccessibilityAndroidBackgroundThreadEnabled();

// Propagates and consumes explicit selection endpoint offset types
// (`ax::mojom::OffsetType::kText` vs `kChild`) on Android instead of inferring
// them from `AXNodePosition::IsTextPositionAnchor()`.
AX_BASE_EXPORT BASE_DECLARE_FEATURE(kAccessibilitySelectionOffsetTypes);
AX_BASE_EXPORT bool IsAccessibilitySelectionOffsetTypesEnabled();

// Defers firing `TYPE_VIEW_TEXT_SELECTION_CHANGED` until the end of the
// accessibility event batch on Android so `TYPE_VIEW_TEXT_CHANGED` is emitted
// first, matching native Android `EditText` ordering.
// TODO(crbug.com/535319660): Remove in M162 once verified on Stable.
AX_BASE_EXPORT BASE_DECLARE_FEATURE(
    kAccessibilityDeferDocumentSelectionChanged);
AX_BASE_EXPORT bool IsAccessibilityDeferDocumentSelectionChangedEnabled();

#endif  // BUILDFLAG(IS_ANDROID)

// Controls the new native C++ implementation for Read Aloud,
// replacing the previous Speakr service integration.
using ax::mojom::features::kReadAloudNative;
AX_BASE_EXPORT bool IsReadAloudNativeEnabled();

// Controls the server speech synthesis broker for Read Aloud. Returns true if
// kReadAloudServerSynthesizer is enabled or if kReadAloudNative is enabled,
// unless kReadAloudServerSynthesizer is explicitly disabled via command line or
// Finch field trial overrides.
using ax::mojom::features::kReadAloudServerSynthesizer;
AX_BASE_EXPORT bool IsReadAloudServerSynthesizerEnabled();

// Controls local OS text-to-speech playback for Read Aloud, used as a fallback
// when server synthesis is unavailable or when the user opts out of server
// synthesis.
using ax::mojom::features::kReadAloudSystemTtsFallback;
AX_BASE_EXPORT bool IsReadAloudSystemTtsFallbackEnabled();

#if !BUILDFLAG(IS_ANDROID)
#if !BUILDFLAG(IS_CHROMEOS)
// Shows the Page Colors control in chrome://settings/accessibility, which lets
// users override the web theme's forced colors independently of the operating
// system theme. This is not available on Android or ChromeOS.
AX_BASE_EXPORT BASE_DECLARE_FEATURE(kPageColorsSettings);
AX_BASE_EXPORT bool IsPageColorsSettingsEnabled();
#endif  // !BUILDFLAG(IS_CHROMEOS)

// Enable Improved Read Aloud.
AX_BASE_EXPORT BASE_DECLARE_FEATURE(kImprovedReadAloud);
AX_BASE_EXPORT bool IsImprovedReadAloudEnabled();

// Enable heuristic enhancements for PDF accessibility.
AX_BASE_EXPORT BASE_DECLARE_FEATURE(kPdfAccessibilityHeuristicEnhancements);
AX_BASE_EXPORT bool IsPdfAccessibilityHeuristicEnhancementsEnabled();

enum class ReadAnythingMenuShuffleExperimentGroup {
  kDefault,              // Leaves in default position
  kPlaceWithSeparation,  // Adds a UI separator from previous element.
  kPlaceAtBottom         // Places at bottom of context menu.
};

// Current usage of ReadAnything corresponds to fairly short sessions on
// sites that are not naturally readable sites. We want to research whether
// people are entering reading mode by accident. Given the proximity to
// the Lens feature (and similar usage) in the context menu. We want to test
// the hypothesis of whether or not people are clicking on the ReadAnything
// menu item by mistake (targeting instead Lens).
// The parameters allow us to see the effects if we separate Lens and
// ReadAnything and if we take a more extreme position of sending ReadAnything
// to the bottom.
AX_BASE_EXPORT ReadAnythingMenuShuffleExperimentGroup
GetReadAnythingMenuShuffleExperimentGroup();

AX_BASE_EXPORT BASE_DECLARE_FEATURE(kReadAnythingMenuShuffleExperiment);
AX_BASE_EXPORT bool IsReadAnythingMenuShuffleExperimentEnabled();

// Enable the experimental playback UI for Read Anything Read Aloud.
using ax::mojom::features::kReadAnythingReadAloudExperimentalPlaybackUi;
AX_BASE_EXPORT bool IsReadAnythingReadAloudExperimentalPlaybackUiEnabled();

// Enable the "Other" free-text feedback view for AI Playback in Reading Mode.
AX_BASE_EXPORT BASE_DECLARE_FEATURE(kReadAnythingAiPlaybackFeedbackOther);
AX_BASE_EXPORT bool IsReadAnythingAiPlaybackFeedbackOtherEnabled();

// Enable phrase highlighting in Read Anything Read Aloud.
AX_BASE_EXPORT BASE_DECLARE_FEATURE(kReadAnythingReadAloudPhraseHighlighting);
AX_BASE_EXPORT bool IsReadAnythingReadAloudPhraseHighlightingEnabled();

// Enable the omnibox entrypoint for Read Anything.
AX_BASE_EXPORT BASE_DECLARE_FEATURE(kReadAnythingOmniboxChip);
AX_BASE_EXPORT bool IsReadAnythingOmniboxChipEnabled();

// Enable translating Reading Mode content and the translate entry point in
// Reading Mode.
AX_BASE_EXPORT BASE_DECLARE_FEATURE(kReadAnythingTranslation);
AX_BASE_EXPORT bool IsReadAnythingTranslationEnabled();

// Enable improved UI layouts and controls in Read Anything.
AX_BASE_EXPORT BASE_DECLARE_FEATURE(kReadAnythingImprovedUi);
AX_BASE_EXPORT bool IsReadAnythingImprovedUiEnabled();

// Enable HaTS survey for Reading Mode.
AX_BASE_EXPORT BASE_DECLARE_FEATURE(kHatsReadingModeSurvey);
AX_BASE_EXPORT bool IsHatsReadingModeSurveyEnabled();

// Enable ReadabilityJS as the distillation source for Reading Mode.
AX_BASE_EXPORT BASE_DECLARE_FEATURE(kReadAnythingWithReadability);
AX_BASE_EXPORT bool IsReadAnythingWithReadabilityEnabled();

// Enable distillation quality evaluation for Reading Mode.
AX_BASE_EXPORT BASE_DECLARE_FEATURE(kReadAnythingDistillationQualityEvaluation);
AX_BASE_EXPORT bool IsReadAnythingDistillationQualityEvaluationEnabled();

// Enables unifying distillation triggers to the renderer and decoupling
// distillation logic.
AX_BASE_EXPORT BASE_DECLARE_FEATURE(kReadAnythingDistillerRefactor);
AX_BASE_EXPORT bool IsReadAnythingDistillerRefactorEnabled();

// Enables printing the distilled content from immersive Reading Mode. Immersive
// Reading Mode itself has launched and is not gated by a feature flag.
AX_BASE_EXPORT BASE_DECLARE_FEATURE(kImmersiveReadAnythingPrint);
AX_BASE_EXPORT bool IsImmersiveReadAnythingPrintEnabled();

// Enables the send feedback entry point for Reading Mode.
AX_BASE_EXPORT BASE_DECLARE_FEATURE(kReadAnythingSendFeedback);
AX_BASE_EXPORT bool IsReadAnythingSendFeedbackEnabled();

// Enables logging metrics on how smart spacing would split long paragraphs in
// reading mode. On by default, and only exists as a kill switch in case the
// metrics cause crashes or slow down the panel.
AX_BASE_EXPORT BASE_DECLARE_FEATURE(kReadAnythingSmartSpacingMetrics);
AX_BASE_EXPORT bool IsReadAnythingSmartSpacingMetricsEnabled();

// ScreenAI library's Main Content Extraction service is enabled.
AX_BASE_EXPORT bool IsScreenAIMainContentExtractionEnabled();

// ScreenAI library's OCR service is enabled.
AX_BASE_EXPORT bool IsScreenAIOCREnabled();

// Enables to use the Screen AI component available for testing.
// If enabled, ScreenAI library will be loaded from //third_party/screen-ai.
AX_BASE_EXPORT BASE_DECLARE_FEATURE(kScreenAITestMode);
AX_BASE_EXPORT bool IsScreenAITestModeEnabled();

#endif  // !BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_MAC)
AX_BASE_EXPORT BASE_DECLARE_FEATURE(kMacAccessibilityAPIMigration);
AX_BASE_EXPORT bool IsMacAccessibilityAPIMigrationEnabled();

AX_BASE_EXPORT BASE_DECLARE_FEATURE(kMacAccessibilityOptimizeChildrenChanged);
AX_BASE_EXPORT bool IsMacAccessibilityOptimizeChildrenChangedEnabled();

// Set NSAccessibilityRemoteUIElement's RemoteUIApp to YES to fix
// some accessibility bugs in PWA Mac. (Note: When enabling
// NSAccessibilityRemoteUIElement's RemoteUIApp previously, chromium would hang.
// See: https://crbug.com/1491329).
AX_BASE_EXPORT BASE_DECLARE_FEATURE(kAccessibilityRemoteUIApp);
AX_BASE_EXPORT bool IsAccessibilityRemoteUIAppEnabled();

// TODO (crbug.com/380927771). Remove this flag once VoiceOver has incorporated
// the name change event.
AX_BASE_EXPORT BASE_DECLARE_FEATURE(kBlockRootWindowAccessibleNameChangeEvent);
AX_BASE_EXPORT bool IsBlockRootWindowAccessibleNameChangeEventEnabled();

AX_BASE_EXPORT BASE_DECLARE_FEATURE(kMacAccessibilityTextOperation);
AX_BASE_EXPORT bool IsMacAccessibilityTextOperationEnabled();
#endif  // BUILDFLAG(IS_MAC)

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
// Disable the wasm tts engine component to use dev version local extension
// files.
AX_BASE_EXPORT BASE_DECLARE_FEATURE(kWasmTtsEngineAutoInstallDisabled);
AX_BASE_EXPORT bool IsWasmTtsEngineAutoInstallDisabled();
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

}  // namespace features

#endif  // UI_ACCESSIBILITY_ACCESSIBILITY_FEATURES_H_
