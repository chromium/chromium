// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/public/features.h"

#include <algorithm>
#include <string>
#include <vector>

#include "base/feature.h"
#include "base/no_destructor.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_split.h"
#include "build/android_buildflags.h"
#include "build/build_config.h"

namespace features {

BASE_FEATURE(kGlicAndroidSidePanel, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kGlicDragAndDropFileUploadAndroid,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kGlicAndroidOffscreenRendering, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kGlicChromeStatusIconWin, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kGlicOrphanedReattachment, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kGlicSelectionOverlayPrompt, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kGlicSelectionOverlayDogfoodFeedback,
             base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE_PARAM(std::string,
                   kGlicSelectionOverlayDogfoodFeedbackUrl,
                   &kGlicSelectionOverlayDogfoodFeedback,
                   "");
BASE_FEATURE(kGlicSelectionSuggestions, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE_PARAM(std::string,
                   kGlicSelectionSuggestionsCapabilities,
                   &kGlicSelectionSuggestions,
                   "no_override");
BASE_FEATURE(kQuickAnswersSelectionSuggestions,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kGlicSelectionSmallChip, base::FEATURE_DISABLED_BY_DEFAULT);
const base::FeatureParam<bool> kGlicSelectionSmallChipOnTop{
    &kGlicSelectionSmallChip, "on_top", true};

BASE_FEATURE(kGlicSuggestionContextMenu, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kSmartSelectionInlineCue, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kGlicSmartSelectionToolbarButton,
             // Enabled on all platforms including BUILDFLAG(IS_ANDROID);
             // cpp_feature_parser requires a literal FeatureState constant.
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kGlicClearTurnIdOnPanelWillOpen,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kGlicInvoke, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kGlicCreateTabAdjacent, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kGlicSummarizeVideoSuggestion, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kGlicContextMenu,
#if BUILDFLAG(IS_ANDROID)
             base::FEATURE_DISABLED_BY_DEFAULT
#else
             base::FEATURE_ENABLED_BY_DEFAULT
#endif
);
const base::FeatureParam<std::string> kGlicContextMenuArm{&kGlicContextMenu,
                                                          "variant", "arm3"};
const base::FeatureParam<bool> kGlicContextMenuWithOnboarding{
    &kGlicContextMenu, "WithOnboarding", false};

BASE_FEATURE(kGlicContextMenuBelowSearch, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kGlicTieredRolloutV2, base::FEATURE_DISABLED_BY_DEFAULT);
const base::FeatureParam<std::string> kGlicTieredRolloutV2EligibleTiers{
    &kGlicTieredRolloutV2, "glic-tiered-rollout-v2-eligible-tiers", ""};
const base::flat_set<int32_t>& GetGlicTieredRolloutV2EligibleTiers() {
  static const base::NoDestructor<base::flat_set<int32_t>> eligible_tiers([] {
    std::string tier_list = kGlicTieredRolloutV2EligibleTiers.Get();
    std::vector<std::string_view> tier_pieces = base::SplitStringPiece(
        tier_list, ",", base::TRIM_WHITESPACE, base::SPLIT_WANT_NONEMPTY);
    base::flat_set<int32_t> tiers;
    tiers.reserve(tier_pieces.size());
    for (const auto& piece : tier_pieces) {
      int32_t tier_id = 0;
      if (base::StringToInt(piece, &tier_id)) {
        tiers.insert(tier_id);
      }
    }
    return tiers;
  }());
  return *eligible_tiers;
}

BASE_FEATURE(kGlicActorPolicyControlExemption,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kExperimentalTriggeringPolicyControlExemption,
             base::FEATURE_DISABLED_BY_DEFAULT);

namespace {

base::flat_set<std::string> ParseBenefitList(const std::string& benefit_list) {
  std::vector<std::string> benefits = base::SplitString(
      benefit_list, ",", base::TRIM_WHITESPACE, base::SPLIT_WANT_NONEMPTY);
  return base::flat_set<std::string>(std::move(benefits));
}

}  // namespace

BASE_FEATURE(kGlicSubscriptionBenefitsEligibility,
             base::FEATURE_DISABLED_BY_DEFAULT);
const base::FeatureParam<std::string> kGlicEligibleBenefits{
    &kGlicSubscriptionBenefitsEligibility, "glic-eligible-benefits", ""};
const base::FeatureParam<std::string> kGlicActorEligibleBenefits{
    &kGlicSubscriptionBenefitsEligibility, "glic-actor-eligible-benefits", ""};

base::flat_set<std::string> GetGlicEligibleBenefits() {
  return ParseBenefitList(kGlicEligibleBenefits.Get());
}

base::flat_set<std::string> GetGlicActorEligibleBenefits() {
  return ParseBenefitList(kGlicActorEligibleBenefits.Get());
}

bool HasAnyEligibleGlicBenefit(
    const base::flat_set<std::string>& profile_benefits,
    const base::flat_set<std::string>& eligible_benefits) {
  return std::ranges::any_of(eligible_benefits,
                             [&profile_benefits](const std::string& benefit) {
                               return profile_benefits.contains(benefit);
                             });
}

BASE_FEATURE(kGlicHorizontalTabToolbarButton,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kGlicHorizontalTabToolbarButtonWhitespace,
             base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE_PARAM(bool,
                   kGlicHorizontalTabToolbarButtonReserveSpace,
                   &kGlicHorizontalTabToolbarButtonWhitespace,
                   kGlicHorizontalTabToolbarButtonReserveSpaceParamName,
                   false);

BASE_FEATURE(kGlicToolbarButtonLocation, base::FEATURE_DISABLED_BY_DEFAULT);
const base::FeatureParam<GlicToolbarButtonLocation>::Option
    kGlicButtonLocationOptions[] = {
        {GlicToolbarButtonLocation::kRightOfOmnibox,
         kGlicToolbarButtonLocationRightOfOmnibox},
        {GlicToolbarButtonLocation::kLeftOfProfileChip,
         kGlicToolbarButtonLocationLeftOfProfileChip},
        {GlicToolbarButtonLocation::kLeftOfProfileChipWithBackground,
         kGlicToolbarButtonLocationLeftOfProfileChipWithBackground}};

const base::FeatureParam<GlicToolbarButtonLocation>
    kGlicToolbarButtonLocationParam{
        &kGlicToolbarButtonLocation, "glic-toolbar-button-location",
        GlicToolbarButtonLocation::kLeftOfProfileChip,
        &kGlicButtonLocationOptions};

BASE_FEATURE(kGlicGetTabFaviconById, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kGlicSkipCookieSyncOnOpen, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kGlicCookieSyncOnTokenChange, base::FEATURE_DISABLED_BY_DEFAULT);
const base::FeatureParam<base::TimeDelta> kGlicCookieSyncOnTokenChangeDelay{
    &kGlicCookieSyncOnTokenChange, "delay", base::Seconds(10)};
const base::FeatureParam<bool> kGlicCookieSyncOnTokenChangeOnlyWhenFreCompleted{
    &kGlicCookieSyncOnTokenChange, "only_when_fre_completed", true};
BASE_FEATURE(kGlicCookieSyncOnError, base::FEATURE_DISABLED_BY_DEFAULT);
const base::FeatureParam<base::TimeDelta> kGlicCookieSyncOnErrorMinInterval{
    &kGlicCookieSyncOnError, "min_interval", base::Minutes(5)};
BASE_FEATURE(kGlicCookieSyncOnOpenEvenIfNoSyncNeeded,
             base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kGlicCookieSyncEarlyNoStartup, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kGlicReuseCookies, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kGlicWebClientLoadTimes, base::FEATURE_ENABLED_BY_DEFAULT);
const base::FeatureParam<int> kGlicPreLoadingTimeMs{
    &kGlicWebClientLoadTimes, "glic-pre-loading-time-ms", 200};
const base::FeatureParam<int> kGlicMinLoadingTimeMs{
    &kGlicWebClientLoadTimes, "glic-min-loading-time-ms", 1000};
const base::FeatureParam<int> kGlicMaxLoadingTimeMs{
    &kGlicWebClientLoadTimes, "glic-max-loading-time-ms", 20000};

BASE_FEATURE(kGlicContextualCuesHandleEdu, base::FEATURE_DISABLED_BY_DEFAULT);
// Default-enabled platforms: all (shopping contextual cue handling applies
// across platforms).
BASE_FEATURE(kGlicContextualCuesHandleShopping,
             base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kGlicContextualCuesHandleTravel,
             base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kGlicContextualCuesWebMcp, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kGlicContextualCueV2ActiveUserBackoff,
             base::FEATURE_ENABLED_BY_DEFAULT);
const base::FeatureParam<int> kMinDaysSinceLastInvocation{
    &kGlicContextualCueV2ActiveUserBackoff, "MinDaysSinceLastInvocation", 2};

BASE_FEATURE(kGlicWebDragAndDropFileUpload, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kGlicOptInImpressionMetrics, base::FEATURE_ENABLED_BY_DEFAULT);

// Killswitch that controls whether the WebContents visibility state is
// set to hidden when the Glic panel is warming.
// TODO(crbug.com/516381993) Investigate enabling on ChromeOS.
BASE_FEATURE(kGlicContentsInitiallyHidden,
#if BUILDFLAG(IS_CHROMEOS)
             base::FEATURE_DISABLED_BY_DEFAULT
#else
             base::FEATURE_ENABLED_BY_DEFAULT
#endif
);

BASE_FEATURE(kGlicAnchorEntryPointForOnboardedUsers,
             base::FEATURE_ENABLED_BY_DEFAULT);

// If kGlicShowForSignedOut is enabled, the GiC panel can be shown to signed out
// users to show the sign-in promotion.
BASE_FEATURE(kGlicShowForSignedOut,
#if BUILDFLAG(IS_ANDROID)
             base::FEATURE_ENABLED_BY_DEFAULT
#else
             base::FEATURE_DISABLED_BY_DEFAULT
#endif
);

BASE_FEATURE(kGlicProcessCounterAbuseVerdict,
             base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kGlicNoWebUiLoader, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kGlicNativeLoadingPlaceholder, base::FEATURE_DISABLED_BY_DEFAULT);

bool IsGlicNativeLoadingPlaceholderEnabled() {
  return base::FeatureList::IsEnabled(kGlicNativeLoadingPlaceholder) &&
         !base::FeatureList::IsEnabled(kGlicNoWebUiLoader);
}

BASE_FEATURE(kGeic,
#if BUILDFLAG(IS_ANDROID)
             base::FEATURE_DISABLED_BY_DEFAULT
#else
             base::FEATURE_ENABLED_BY_DEFAULT
#endif
);

const base::FeatureParam<bool> kGeicEnabledParam{&kGeic, "enabled", true};

const base::FeatureParam<std::string> kGeicProductName{
    &kGeic, "geic-product-name", "Gemini Enterprise"};

BASE_FEATURE(kGeicActuation, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kGeicSsr, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kGeicApiBundleResource, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kGeicProviderChangePrompt,
#if BUILDFLAG(IS_ANDROID)
             base::FEATURE_DISABLED_BY_DEFAULT
#else
             base::FEATURE_ENABLED_BY_DEFAULT
#endif
);

BASE_FEATURE(kGeicProviderSwitchNotice,
#if BUILDFLAG(IS_ANDROID)
             base::FEATURE_DISABLED_BY_DEFAULT
#else
             base::FEATURE_ENABLED_BY_DEFAULT
#endif
);

BASE_FEATURE(kGeicResetAssistantSelectionOnPolicyRemoval,
#if BUILDFLAG(IS_ANDROID)
             base::FEATURE_DISABLED_BY_DEFAULT
#else
             base::FEATURE_ENABLED_BY_DEFAULT
#endif
);

BASE_FEATURE(kGeicSidePanelAssistantChoice,
#if BUILDFLAG(IS_ANDROID)
             base::FEATURE_DISABLED_BY_DEFAULT
#else
             base::FEATURE_ENABLED_BY_DEFAULT
#endif
);

BASE_FEATURE(kGeicAnchorEntryPointForOnboardedUsers,
#if BUILDFLAG(IS_ANDROID)
             base::FEATURE_DISABLED_BY_DEFAULT
#else
             base::FEATURE_ENABLED_BY_DEFAULT
#endif
);

const base::FeatureParam<std::string> kGeicGuestURL{&kGeic, "geic-guest-url",
                                                    ""};

const base::FeatureParam<std::string> kGeicSelectableStages{
    &kGeic, "geic-selectable-stages", ""};

BASE_FEATURE(kGeicAllowAssistantSwitch, base::FEATURE_DISABLED_BY_DEFAULT);

// Default-enabled platforms: all (gates FRE completion whenever GEiC is
// active).
BASE_FEATURE(kGeicFre, base::FEATURE_ENABLED_BY_DEFAULT);

// Default-enabled platforms: all (launched on desktop; already enabled by
// default on Android).
BASE_FEATURE(kGlicHotkeyLocalScope, base::FEATURE_ENABLED_BY_DEFAULT);

// Default-enabled platforms: desktop only (print shortcut not enabled on
// Android). Enables printing Glic (both Floaty and Side Panel) via the print
// keyboard shortcut (Ctrl+P / Cmd+P) when focused.
BASE_FEATURE(kGlicKeyboardPrint, base::FEATURE_ENABLED_BY_DEFAULT);

// Default-enabled platforms: all (paste eligibility guard for the Glic guest).
BASE_FEATURE(kGlicPasteEligibilityCheck, base::FEATURE_ENABLED_BY_DEFAULT);

// Default-enabled platforms: all (web-source paste eligibility guard for the
// Glic guest).
BASE_FEATURE(kGlicWebPasteEligibilityCheck, base::FEATURE_ENABLED_BY_DEFAULT);

// Default-enabled platforms: all (cross-profile paste and drag killswitch
// applies across platforms).
BASE_FEATURE(kGlicCrossProfileTransfer, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kGlicTabGroups, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kGlicStructuredYieldMetadata, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kGlicDisableHfcr, base::FEATURE_DISABLED_BY_DEFAULT);
// Default-enabled platforms: all (appends authuser to the guest URL).
BASE_FEATURE(kGlicSetAuthUser, base::FEATURE_ENABLED_BY_DEFAULT);
// Default-enabled platforms: all (sets initial guest size).
BASE_FEATURE(kGlicGuestInitialSize, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kGlicShakeTrigger, base::FEATURE_DISABLED_BY_DEFAULT);
const base::FeatureParam<bool> kGlicShakeTriggerOnlyOnSidePanel{
    &kGlicShakeTrigger, "only_on_side_panel", true};
const base::FeatureParam<bool> kGlicShakeTriggerShouldTrigger{
    &kGlicShakeTrigger, "should_trigger", true};
const base::FeatureParam<bool> kGlicShakeTriggerShouldCount{
    &kGlicShakeTrigger, "should_count", false};

BASE_FEATURE(kGlicAndroidTablet, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kGlicCameraSetting, base::FEATURE_DISABLED_BY_DEFAULT);

// Default-enabled platforms: all (only read on Android, where
// GlicGlobalEnabling::IsGlicVoiceEnabled() keeps voice off on desktop, TV,
// automotive, and XR form factors at runtime).
BASE_FEATURE(kGlicVoice, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kGlicWebActuationDisclosureCountryVariant,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kGlicExperimentalOptInDialogNonScrollable,
             base::FEATURE_DISABLED_BY_DEFAULT);

#if BUILDFLAG(IS_ANDROID)
// TODO(b/586590010): Enable by default and remove once the <600dp experimental
// opt-in -> Glic bottom-sheet transition is finalized with UX.
BASE_FEATURE(kGlicExperimentalOptInBottomSheet,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kGlicNativeFreAndroid, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE_PARAM(int,
                   kGlicNativeFreAndroidSkeletonTimeoutMs,
                   &kGlicNativeFreAndroid,
                   "skeleton_timeout_ms",
                   15000);
BASE_FEATURE_PARAM(bool,
                   kGlicNativeFreAndroidUseTrainEnterpriseCopy,
                   &kGlicNativeFreAndroid,
                   "use_train_enterprise_copy",
                   false);
#endif  // BUILDFLAG(IS_ANDROID)

BASE_FEATURE(kGlicActionFirstFRE, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kGlicActionFirstSuggestions, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kGlicWarmOnNudge, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kGlicWarmOnIph, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kGlicWarmOnGeminiWeb, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kGlicBackfillWarmingUsePerformanceManager,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kGlicColdWarmingUsePerformanceManager,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kGlicSsr, base::FEATURE_DISABLED_BY_DEFAULT);
const base::FeatureParam<bool> kGlicShowLoaderUntilMainPageOnload{
    &kGlicSsr, "show_loader_until_main_page_onload", false};

BASE_FEATURE(kGlicFreSsr, base::FEATURE_DISABLED_BY_DEFAULT);
const base::FeatureParam<bool> kGlicFreSsrShowLoaderUntilMainPageOnload{
    &kGlicFreSsr, "show_loader_until_main_page_onload", true};

// Default-enabled platforms: all (client data storage API for the Glic guest).
BASE_FEATURE(kGlicClientDataStorage, base::FEATURE_ENABLED_BY_DEFAULT);

// Default-enabled platforms: all (persisted guest URL query parameters).
BASE_FEATURE(kGlicGuestUrlQueryParams, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kGlicShowNotTellTutorials, base::FEATURE_DISABLED_BY_DEFAULT);
const base::FeatureParam<int> kGlicShowNotTellTutorialsArm{
    &kGlicShowNotTellTutorials, "tutorials_arm", 0};

BASE_FEATURE(kGlicActivityHub, base::FEATURE_DISABLED_BY_DEFAULT);

// TODO(b/55358603): Remove, together with the legacy
// IDS_ACTOR_EXPERIMENTAL_TRIGGERING_NOTIFICATION_* strings, once launched.
BASE_FEATURE(kGlicExperimentalTriggeringOsNotificationUpdatedStrings,
#if BUILDFLAG(IS_ANDROID)
             base::FEATURE_DISABLED_BY_DEFAULT
#else
             base::FEATURE_ENABLED_BY_DEFAULT
#endif
);

BASE_FEATURE(kGlicRecordPeriodicInstanceCountMetrics,
             // Enabled on all platforms including BUILDFLAG(IS_ANDROID);
             // cpp_feature_parser requires a literal FeatureState constant.
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kGlicWhatsNewLuminous, base::FEATURE_DISABLED_BY_DEFAULT);

// Default-enabled platforms: desktop only (browser command handler is not built
// on Android).
BASE_FEATURE(kGlicBrowserCommandFallback, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE_PARAM(std::string,
                   kGlicBrowserCommandFallbackUrl,
                   &kGlicBrowserCommandFallback,
                   "https://support.google.com/chrome/answer/17140089");

BASE_FEATURE(kGlicWhatsNewQuizzes, base::FEATURE_DISABLED_BY_DEFAULT);

// Default-enabled platforms: desktop only (What's New Glic invoke is not built
// on Android).
BASE_FEATURE(kGlicBrowserCommandInvoke, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kGlicForceFcmExperimentalTriggerFailure,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kGlicExperimentalTriggeringNavigationReconnectGrace,
             // Enabled on all platforms including BUILDFLAG(IS_ANDROID);
             // cpp_feature_parser requires a literal FeatureState constant.
             base::FEATURE_ENABLED_BY_DEFAULT);
const base::FeatureParam<base::TimeDelta>
    kGlicExperimentalTriggeringNavigationReconnectGracePeriod{
        &kGlicExperimentalTriggeringNavigationReconnectGrace, "grace_period",
        base::Seconds(10)};

BASE_FEATURE(kGlicAskGeminiWayfinding, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE_PARAM(bool,
                   kGlicAskGeminiWayfindingShowUi,
                   &kGlicAskGeminiWayfinding,
                   "show_ui",
                   true);
namespace {
constexpr base::FeatureParam<GlicWayfindingTipVariant>::Option
    kGlicWayfindingTipVariantOptions[] = {
        {GlicWayfindingTipVariant::kClickOrShortcut, "click_or_shortcut"},
        {GlicWayfindingTipVariant::kOneClickAway, "one_click_away"}};
constexpr base::FeatureParam<GlicWayfindingEntryPoints>::Option
    kGlicWayfindingEntryPointsOptions[] = {
        {GlicWayfindingEntryPoints::kRightClick, "right_click"},
        {GlicWayfindingEntryPoints::kPromotionPage, "promotion_page"},
        {GlicWayfindingEntryPoints::kRightClickAndPromotionPage,
         "right_click_and_promotion_page"},
};
}  // namespace
BASE_FEATURE_ENUM_PARAM(GlicWayfindingTipVariant,
                        kGlicAskGeminiWayfindingTipVariant,
                        &kGlicAskGeminiWayfinding,
                        "tip_variant",
                        GlicWayfindingTipVariant::kClickOrShortcut,
                        &kGlicWayfindingTipVariantOptions);
BASE_FEATURE_ENUM_PARAM(GlicWayfindingEntryPoints,
                        kGlicAskGeminiWayfindingEntryPoints,
                        &kGlicAskGeminiWayfinding,
                        "entry_points",
                        GlicWayfindingEntryPoints::kRightClick,
                        &kGlicWayfindingEntryPointsOptions);

BASE_FEATURE(kGlicExperimentalTriggeringKeepInstanceOnUnbind,
             // Enabled on all platforms including BUILDFLAG(IS_ANDROID);
             // cpp_feature_parser requires a literal FeatureState constant.
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kGlicConversationSharing, base::FEATURE_DISABLED_BY_DEFAULT);
#if BUILDFLAG(IS_ANDROID)
const base::FeatureParam<std::string> kGlicConversationSharingCaptureUrls{
    &kGlicConversationSharing, "glic-conversation-sharing-capture-urls", ""};
#endif  // BUILDFLAG(IS_ANDROID)

BASE_FEATURE(kGlicDisableDaisyChainingFromPromotionPage,
             base::FEATURE_DISABLED_BY_DEFAULT);

#if BUILDFLAG(IS_ANDROID)
// crbug.com/577140928
// Default-enabled platforms: Android only.
BASE_FEATURE(kGlicExperimentalTriggeringBackgroundOptInNotification,
             base::FEATURE_ENABLED_BY_DEFAULT);
const base::FeatureParam<base::TimeDelta>
    kGlicExperimentalTriggeringBackgroundOptInTimeout{
        &kGlicExperimentalTriggeringBackgroundOptInNotification,
        "background_opt_in_timeout", base::Minutes(10)};
#endif  // BUILDFLAG(IS_ANDROID)
BASE_FEATURE(kGlicApiBundleResource, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kGlicCic, base::FEATURE_DISABLED_BY_DEFAULT);
const base::FeatureParam<std::string> kGlicCicUrl{
    &kGlicCic, "url", "https://glic-cic.apps.corp.google.com/"};

BASE_FEATURE(kGlicReportScriptToolRejections,
             base::FEATURE_DISABLED_BY_DEFAULT);
}  // namespace features
