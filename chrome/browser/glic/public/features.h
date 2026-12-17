// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_GLIC_PUBLIC_FEATURES_H_
#define CHROME_BROWSER_GLIC_PUBLIC_FEATURES_H_

#include <string>

#include "base/containers/flat_set.h"
#include "base/feature_list.h"
#include "base/metrics/field_trial_params.h"
#include "build/build_config.h"
#include "chrome/browser/glic/host/glic_features.mojom-features.h"

// Don't add a flag here if it decides whether a feature is available for some
// providers only. Instead:
//   1. Declare the flag and its parameters in `provider_features.h`.
//   2. Add a value for the feature to `glic::GlicFeature` in
//      `glic_feature.h`.
//   3. Handle the value in each provider's `SupportsFeature()` in
//      `glic_provider_spec_impl.cc`, and cover it in
//      `glic_provider_spec_impl_unittest.cc`.
//   4. Gate production code on `GlicProviderSpec::SupportsFeature()` instead
//      of `base::FeatureList::IsEnabled()`.

namespace features {

BASE_DECLARE_FEATURE(kGlicAndroidSidePanel);
BASE_DECLARE_FEATURE(kGlicDragAndDropFileUploadAndroid);

// Enables attaching the Glic WebContents to the offscreen rendering
// manager on Android, so it keeps executing JavaScript, servicing Mojo IPC and
// scheduling frames while Chrome is not in the foreground.
BASE_DECLARE_FEATURE(kGlicAndroidOffscreenRendering);

BASE_DECLARE_FEATURE(kGlicClearTurnIdOnPanelWillOpen);

BASE_DECLARE_FEATURE(kGlicChromeStatusIconWin);

BASE_DECLARE_FEATURE(kGlicOrphanedReattachment);

BASE_DECLARE_FEATURE(kGlicInvoke);

BASE_DECLARE_FEATURE(kGlicSelectionOverlayPrompt);
using glic::mojom::features::kGlicSelectionOverlayPromptBox;
BASE_DECLARE_FEATURE(kGlicSelectionOverlayDogfoodFeedback);
BASE_DECLARE_FEATURE_PARAM(std::string,
                           kGlicSelectionOverlayDogfoodFeedbackUrl);
BASE_DECLARE_FEATURE(kGlicSelectionSuggestions);
BASE_DECLARE_FEATURE_PARAM(std::string, kGlicSelectionSuggestionsCapabilities);
BASE_DECLARE_FEATURE(kQuickAnswersSelectionSuggestions);

BASE_DECLARE_FEATURE(kGlicSelectionSmallChip);
extern const base::FeatureParam<bool> kGlicSelectionSmallChipOnTop;

BASE_DECLARE_FEATURE(kGlicSuggestionContextMenu);
BASE_DECLARE_FEATURE(kSmartSelectionInlineCue);
BASE_DECLARE_FEATURE(kGlicSmartSelectionToolbarButton);

BASE_DECLARE_FEATURE(kGlicCreateTabAdjacent);

BASE_DECLARE_FEATURE(kGlicSummarizeVideoSuggestion);

BASE_DECLARE_FEATURE(kGlicContextMenu);
extern const base::FeatureParam<std::string> kGlicContextMenuArm;
extern const base::FeatureParam<bool> kGlicContextMenuWithOnboarding;

BASE_DECLARE_FEATURE(kGlicContextMenuBelowSearch);

BASE_DECLARE_FEATURE(kGlicTieredRolloutV2);
extern const base::FeatureParam<std::string> kGlicTieredRolloutV2EligibleTiers;
const base::flat_set<int32_t>& GetGlicTieredRolloutV2EligibleTiers();

// Exempts the user from ActorPolicyChecker.
BASE_DECLARE_FEATURE(kGlicActorPolicyControlExemption);

// Exempts managed profiles from the experimental triggering policy check.
BASE_DECLARE_FEATURE(kExperimentalTriggeringPolicyControlExemption);

// When enabled, Glic and Autobrowse (web actuation) entitlement is determined
// by the synced subscription benefits priority pref
// (`subscription_eligibility::prefs::kSubscriptionBenefits`) instead of the AI
// subscription tier (`kAiSubscriptionTier`).
BASE_DECLARE_FEATURE(kGlicSubscriptionBenefitsEligibility);
// Comma separated list of subscription benefit values which make a profile
// eligible for Glic.
extern const base::FeatureParam<std::string> kGlicEligibleBenefits;
// Comma separated list of subscription benefit values which make a profile
// eligible for Autobrowse (web actuation).
extern const base::FeatureParam<std::string> kGlicActorEligibleBenefits;
// These parse the params on each call, so that experiment configurations
// applied after startup (e.g. in tests) are respected.
base::flat_set<std::string> GetGlicEligibleBenefits();
base::flat_set<std::string> GetGlicActorEligibleBenefits();

// Returns true if `profile_benefits`, the benefits stored in the subscription
// benefits priority pref, contains at least one of `eligible_benefits`.
bool HasAnyEligibleGlicBenefit(
    const base::flat_set<std::string>& profile_benefits,
    const base::flat_set<std::string>& eligible_benefits);

BASE_DECLARE_FEATURE(kGlicHorizontalTabToolbarButton);

// 3-arm experiment controlling whether the Gemini button moves from the
// horizontal tab strip into the toolbar, and (via `reserve_space`) whether the
// right grab handle reserves matching width so the New Tab Button stays fixed.
// Finch studies for this feature must be mutually exclusive with
// `kGlicHorizontalTabToolbarButton` so Control clients are not placed into the
// toolbar-button UI by the legacy study.
BASE_DECLARE_FEATURE(kGlicHorizontalTabToolbarButtonWhitespace);
inline constexpr char kGlicHorizontalTabToolbarButtonReserveSpaceParamName[] =
    "reserve_space";
BASE_DECLARE_FEATURE_PARAM(bool, kGlicHorizontalTabToolbarButtonReserveSpace);

enum class GlicToolbarButtonLocation {
  kRightOfOmnibox,
  kLeftOfProfileChip,
  kLeftOfProfileChipWithBackground,
};
BASE_DECLARE_FEATURE(kGlicToolbarButtonLocation);
extern const base::FeatureParam<GlicToolbarButtonLocation>
    kGlicToolbarButtonLocationParam;

// String constants for GlicToolbarButtonLocation.
inline constexpr char kGlicToolbarButtonLocationRightOfOmnibox[] =
    "RightOfOmnibox";
inline constexpr char kGlicToolbarButtonLocationLeftOfProfileChip[] =
    "LeftOfProfileChip";
inline constexpr char
    kGlicToolbarButtonLocationLeftOfProfileChipWithBackground[] =
        "LeftOfProfileChipWithBackground";

BASE_DECLARE_FEATURE(kGlicGetTabFaviconById);

BASE_DECLARE_FEATURE(kGlicSkipCookieSyncOnOpen);
BASE_DECLARE_FEATURE(kGlicCookieSyncOnTokenChange);
extern const base::FeatureParam<base::TimeDelta>
    kGlicCookieSyncOnTokenChangeDelay;
extern const base::FeatureParam<bool>
    kGlicCookieSyncOnTokenChangeOnlyWhenFreCompleted;
BASE_DECLARE_FEATURE(kGlicCookieSyncOnError);
extern const base::FeatureParam<base::TimeDelta>
    kGlicCookieSyncOnErrorMinInterval;
BASE_DECLARE_FEATURE(kGlicCookieSyncOnOpenEvenIfNoSyncNeeded);
BASE_DECLARE_FEATURE(kGlicCookieSyncEarlyNoStartup);
BASE_DECLARE_FEATURE(kGlicReuseCookies);

BASE_DECLARE_FEATURE(kGlicWebClientLoadTimes);
extern const base::FeatureParam<int> kGlicPreLoadingTimeMs;
extern const base::FeatureParam<int> kGlicMinLoadingTimeMs;
extern const base::FeatureParam<int> kGlicMaxLoadingTimeMs;

BASE_DECLARE_FEATURE(kGlicContextualCuesHandleEdu);
BASE_DECLARE_FEATURE(kGlicContextualCuesHandleShopping);
BASE_DECLARE_FEATURE(kGlicContextualCuesHandleTravel);
BASE_DECLARE_FEATURE(kGlicContextualCuesWebMcp);
BASE_DECLARE_FEATURE(kGlicContextualCueV2ActiveUserBackoff);
extern const base::FeatureParam<int> kMinDaysSinceLastInvocation;

BASE_DECLARE_FEATURE(kGlicWebDragAndDropFileUpload);

BASE_DECLARE_FEATURE(kGlicOptInImpressionMetrics);

BASE_DECLARE_FEATURE(kGlicContentsInitiallyHidden);
BASE_DECLARE_FEATURE(kGlicShowForSignedOut);

BASE_DECLARE_FEATURE(kGlicAnchorEntryPointForOnboardedUsers);
BASE_DECLARE_FEATURE(kGlicProcessCounterAbuseVerdict);
BASE_DECLARE_FEATURE(kGlicNoWebUiLoader);
BASE_DECLARE_FEATURE(kGlicNativeLoadingPlaceholder);
bool IsGlicNativeLoadingPlaceholderEnabled();

// TODO(b/576288240): Move the GEiC features below into a GEiC-specific
// header and namespace under chrome/browser/glic/gemini_enterprise/.

// Enables Gemini Enterprise in Chrome (GEiC), the standalone enterprise
// surface.
BASE_DECLARE_FEATURE(kGeic);
// Allows the GEiC surface to be turned off from within the kGeic study without
// having to disable the study itself.
extern const base::FeatureParam<bool> kGeicEnabledParam;
// Product brand name interpolated into GEiC-specific overlay strings (e.g.
// "Gemini Enterprise", or "Gemini" under brand unification).
extern const base::FeatureParam<std::string> kGeicProductName;
// The Gemini Enterprise guest URL. Intentionally empty by default: running in
// GEiC mode without an explicit GEiC URL is a misconfiguration, so callers
// error rather than fall back to the consumer Gemini URL.
extern const base::FeatureParam<std::string> kGeicGuestURL;
// Optional JSON array of selectable rollout stages
// (`[{"id":"...","label":"...","url":"..."}]`) for switching between Finch
// guest URLs.
extern const base::FeatureParam<std::string> kGeicSelectableStages;
// Allows switching between Gemini Enterprise and consumer Gemini (in settings
// and via the in-panel assistant switcher) regardless of how GEiC was
// configured (e.g. for internal dogfood rollouts targeted via Finch
// `google_groups`).
BASE_DECLARE_FEATURE(kGeicAllowAssistantSwitch);
// Enables the Gemini Enterprise in Chrome (GEiC) first-run experience (FRE).
// When enabled for a GEiC profile, Chrome stores FRE completion per GE instance
// in `geic.completed_fre`, exposes it to the GE web app, and gates GEiC
// features on its completion. Without it, GEiC profiles are always consented.
BASE_DECLARE_FEATURE(kGeicFre);

// Allows the Gemini Enterprise (GEiC) guest to use the Glic actor (web
// actuation).
BASE_DECLARE_FEATURE(kGeicActuation);

// Lets the Gemini Enterprise (GEiC) guest use server-side rendering. This is
// independent of `kGlicSsr`, which only applies to consumer Gemini, so the two
// can be rolled out separately.
BASE_DECLARE_FEATURE(kGeicSsr);

// Serves the Glic API bundle at `chrome__glic_api.js` (relative to the guest
// document) to allowed Gemini Enterprise (GEiC) guest frames instead of sending
// it via `glic-bootstrap` postMessage. Independent of `kGlicApiBundleResource`
// so GEiC and consumer Gemini can roll out separately.
BASE_DECLARE_FEATURE(kGeicApiBundleResource);

// Prompts the user to relaunch Chrome when the Glic provider configuration
// (e.g. the `GeminiEnterpriseUrl` policy) changes mid-session. Requires
// `kGeic`.
BASE_DECLARE_FEATURE(kGeicProviderChangePrompt);

// After a relaunch that switched the Glic provider (e.g. the admin added,
// removed or changed the `GeminiEnterpriseUrl` policy), tells the user once that
// they've been switched. Independent of `kGeicProviderChangePrompt`. Requires
// `kGeic`.
BASE_DECLARE_FEATURE(kGeicProviderSwitchNotice);

// When the machine-level `GeminiEnterpriseUrl` policy is unset at startup,
// resets the profile's assistant selection (Gemini or Gemini Enterprise), so a
// returning policy is treated as new. Requires `kGeic`.
BASE_DECLARE_FEATURE(kGeicResetAssistantSelectionOnPolicyRemoval);

// Lets a personal profile on a browser where the admin set a machine-level
// `GeminiEnterpriseUrl` policy choose in the Glic side panel whether to switch
// to Gemini Enterprise (Settings already lets them switch). Until the user
// chooses, the profile stays on the provider it latched at startup and the side
// panel asks them. Requires `kGeic`, and `kGeicProviderChangePrompt` for the
// relaunch prompt after the user chooses.
BASE_DECLARE_FEATURE(kGeicSidePanelAssistantChoice);

// Keeps the Gemini Enterprise (GEiC) entry point visible, in an error state,
// for profiles that completed the GEiC FRE (`geic.completed_fre`) but fail a
// Glic requirement. GEiC counterpart of
// `kGlicAnchorEntryPointForOnboardedUsers`, which must also be enabled.
BASE_DECLARE_FEATURE(kGeicAnchorEntryPointForOnboardedUsers);

BASE_DECLARE_FEATURE(kGlicHotkeyLocalScope);
BASE_DECLARE_FEATURE(kGlicKeyboardPrint);

BASE_DECLARE_FEATURE(kGlicPasteEligibilityCheck);
BASE_DECLARE_FEATURE(kGlicWebPasteEligibilityCheck);
BASE_DECLARE_FEATURE(kGlicCrossProfileTransfer);

BASE_DECLARE_FEATURE(kGlicTabGroups);

BASE_DECLARE_FEATURE(kGlicStructuredYieldMetadata);

// When enabled, disables the High Frequency Cookie Rotation (HFCR) frame in
// Glic. See b/565392099.
BASE_DECLARE_FEATURE(kGlicDisableHfcr);
// When enabled, appends the primary account email as the authuser query
// parameter to the guest URL.
BASE_DECLARE_FEATURE(kGlicSetAuthUser);
BASE_DECLARE_FEATURE(kGlicGuestInitialSize);

BASE_DECLARE_FEATURE(kGlicShakeTrigger);
extern const base::FeatureParam<bool> kGlicShakeTriggerOnlyOnSidePanel;
// Whether a wiggle opens the overlay.
extern const base::FeatureParam<bool> kGlicShakeTriggerShouldTrigger;
// Whether every available detector also runs, only to count wiggles.
extern const base::FeatureParam<bool> kGlicShakeTriggerShouldCount;

BASE_DECLARE_FEATURE(kGlicAndroidTablet);

// Enables the camera permission toggle in Glic settings on Android. When off,
// the camera setting is hidden and not enforced.
BASE_DECLARE_FEATURE(kGlicCameraSetting);

// Enables voice input for Gemini in Chrome, including the microphone permission
// toggle in Glic settings.
BASE_DECLARE_FEATURE(kGlicVoice);

// When enabled, Auto Browse settings show a variant of the second "things to
// consider" disclosure to users in the countries listed by its
// `enabled_countries` param (defaults to "gb,au,nz").
BASE_DECLARE_FEATURE(kGlicWebActuationDisclosureCountryVariant);

// When enabled, the Android experimental opt-in dialog uses a taller 380x710dp
// max size, so its content fits without scrolling, instead of the default
// 380x567dp.
BASE_DECLARE_FEATURE(kGlicExperimentalOptInDialogNonScrollable);

#if BUILDFLAG(IS_ANDROID)
// TODO(b/586590010): Enable by default and remove once the <600dp experimental
// opt-in -> Glic bottom-sheet transition is finalized with UX.
BASE_DECLARE_FEATURE(kGlicExperimentalOptInBottomSheet);

// Enables the native FRE on Android.
BASE_DECLARE_FEATURE(kGlicNativeFreAndroid);
BASE_DECLARE_FEATURE_PARAM(int, kGlicNativeFreAndroidSkeletonTimeoutMs);
BASE_DECLARE_FEATURE_PARAM(bool, kGlicNativeFreAndroidUseTrainEnterpriseCopy);
#endif  // BUILDFLAG(IS_ANDROID)

BASE_DECLARE_FEATURE(kGlicActionFirstFRE);

// Enables pre-consent Action First FRE chip selection for the tab the panel
// targets.
BASE_DECLARE_FEATURE(kGlicActionFirstSuggestions);

BASE_DECLARE_FEATURE(kGlicWarmOnNudge);

BASE_DECLARE_FEATURE(kGlicWarmOnIph);

BASE_DECLARE_FEATURE(kGlicWarmOnGeminiWeb);

BASE_DECLARE_FEATURE(kGlicBackfillWarmingUsePerformanceManager);

BASE_DECLARE_FEATURE(kGlicColdWarmingUsePerformanceManager);

// Enables server-side rendering for the consented Glic initial input area.
BASE_DECLARE_FEATURE(kGlicSsr);
extern const base::FeatureParam<bool> kGlicShowLoaderUntilMainPageOnload;

// Enables server-side rendering for the unconsented Glic first-run experience
// (FRE). Independent of `kGlicSsr` so input-area SSR and FRE SSR can launch
// separately.
BASE_DECLARE_FEATURE(kGlicFreSsr);
extern const base::FeatureParam<bool> kGlicFreSsrShowLoaderUntilMainPageOnload;

BASE_DECLARE_FEATURE(kGlicClientDataStorage);

BASE_DECLARE_FEATURE(kGlicGuestUrlQueryParams);

BASE_DECLARE_FEATURE(kGlicShowNotTellTutorials);
extern const base::FeatureParam<int> kGlicShowNotTellTutorialsArm;

BASE_DECLARE_FEATURE(kGlicActivityHub);

// Uses the updated copy and title layout for the Glic experimental triggering
// OS notification. Kill switch: when disabled, the original strings are shown.
BASE_DECLARE_FEATURE(kGlicExperimentalTriggeringOsNotificationUpdatedStrings);

BASE_DECLARE_FEATURE(kGlicRecordPeriodicInstanceCountMetrics);

BASE_DECLARE_FEATURE(kGlicWhatsNewLuminous);
BASE_DECLARE_FEATURE(kGlicBrowserCommandFallback);
BASE_DECLARE_FEATURE_PARAM(std::string, kGlicBrowserCommandFallbackUrl);

BASE_DECLARE_FEATURE(kGlicWhatsNewQuizzes);

// Enabled alongside a What's New module feature flag to invoke Glic via
// `GlicKeyedService::Invoke` (or `InvokeWithAutoSubmit` for approved modules
// such as `kGlicWhatsNewQuizzes`) when the module's CTA is clicked.
BASE_DECLARE_FEATURE(kGlicBrowserCommandInvoke);

// Test only. When enabled, Android drops incoming Glic experimental triggering
// TriggerActuationRequest messages without replying or acking, as if the FCM
// message never arrived.
BASE_DECLARE_FEATURE(kGlicForceFcmExperimentalTriggerFailure);

// Allows experimental triggering actuation sessions to wait for a reloaded
// guest web client to reconnect and re-deliver the prompt when the guest
// disconnects before sending its first response (b/581951225).
BASE_DECLARE_FEATURE(kGlicExperimentalTriggeringNavigationReconnectGrace);
extern const base::FeatureParam<base::TimeDelta>
    kGlicExperimentalTriggeringNavigationReconnectGracePeriod;

// Highlights the Ask Gemini button when users who started from a secondary
// entry point close the Glic panel.
BASE_DECLARE_FEATURE(kGlicAskGeminiWayfinding);
// Whether the Ask Gemini Wayfinding cue is shown. When false, cues are still
// decided and counted against the caps, but nothing is shown.
BASE_DECLARE_FEATURE_PARAM(bool, kGlicAskGeminiWayfindingShowUi);
// Which text the Ask Gemini Wayfinding tip shows.
enum class GlicWayfindingTipVariant {
  kClickOrShortcut,
  kOneClickAway,
};
BASE_DECLARE_FEATURE_PARAM(GlicWayfindingTipVariant,
                           kGlicAskGeminiWayfindingTipVariant);
// Which entry points are eligible for Ask Gemini Wayfinding.
enum class GlicWayfindingEntryPoints {
  kRightClick,
  kPromotionPage,
  kRightClickAndPromotionPage,
};
BASE_DECLARE_FEATURE_PARAM(GlicWayfindingEntryPoints,
                           kGlicAskGeminiWayfindingEntryPoints);

// Keeps a GlicInstance alive across side-panel embedder unbinds and blank
// instance cleanup while an experimental triggering actuation session is
// active, unless the last bound/pinned tab itself was closed (b/581951225).
BASE_DECLARE_FEATURE(kGlicExperimentalTriggeringKeepInstanceOnUnbind);

BASE_DECLARE_FEATURE(kGlicConversationSharing);
#if BUILDFLAG(IS_ANDROID)
extern const base::FeatureParam<std::string>
    kGlicConversationSharingCaptureUrls;
#endif  // BUILDFLAG(IS_ANDROID)

// Disables daisy-chaining from a side panel auto-opened by the promotion page
// until the user interacts with the panel, submits a prompt, or explicitly
// invokes Glic.
BASE_DECLARE_FEATURE(kGlicDisableDaisyChainingFromPromotionPage);

#if BUILDFLAG(IS_ANDROID)
BASE_DECLARE_FEATURE(kGlicExperimentalTriggeringBackgroundOptInNotification);
extern const base::FeatureParam<base::TimeDelta>
    kGlicExperimentalTriggeringBackgroundOptInTimeout;
#endif  // BUILDFLAG(IS_ANDROID)
// Serves the Glic API bundle at `chrome__glic_api.js` (relative to the guest
// document) to allowed consumer Gemini guest frames instead of sending it via
// `glic-bootstrap` postMessage.
BASE_DECLARE_FEATURE(kGlicApiBundleResource);

// Enables loading the Google-internal CiC client inside the Glic guest via a
// browser-process proxy while keeping Blink's committed origin at the Glic
// guest origin.
BASE_DECLARE_FEATURE(kGlicCic);
extern const base::FeatureParam<std::string> kGlicCicUrl;

// Surfaces WebMCP script tool rejections reported by the Glic web client as
// DevTools inspector issues.
BASE_DECLARE_FEATURE(kGlicReportScriptToolRejections);
}  // namespace features

#endif  // CHROME_BROWSER_GLIC_PUBLIC_FEATURES_H_
