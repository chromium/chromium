// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/search/ntp_features.h"

#include <string>
#include <vector>

#include "base/feature_list.h"
#include "base/metrics/field_trial_params.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_split.h"
#include "base/time/time.h"
#include "build/build_config.h"

namespace ntp_features {

// If enabled, applies the Customize Chrome side panel UI refresh on Desktop
// and Android desktop. Exposed to WebUI as the `customize-chrome-refresh`
// attribute on <html> in customize_chrome.html.
BASE_FEATURE(kCustomizeChromeRefresh, base::FEATURE_DISABLED_BY_DEFAULT);

// If enabled, shows an extension card within the Customize Chrome Side
// Panel for access to the Chrome Web Store extensions.
BASE_FEATURE(kCustomizeChromeSidePanelExtensionsCard,
             base::FEATURE_DISABLED_BY_DEFAULT);

// If enabled, shows wallpaper search within the Customize Chrome Side Panel.
// This is a kill switch. Keep indefinitely.
BASE_FEATURE(kCustomizeChromeWallpaperSearch,
#if BUILDFLAG(IS_ANDROID)
             base::FEATURE_DISABLED_BY_DEFAULT);
#else
             base::FEATURE_ENABLED_BY_DEFAULT);
#endif

// If enabled, shows entry point on Customize Chrome Side Panel's Appearance
// page for Wallpaper Search.";
BASE_FEATURE(kCustomizeChromeWallpaperSearchButton,
             base::FEATURE_DISABLED_BY_DEFAULT);

// If enabled, shows inspiration card in Customize Chrome Side Panel Wallpaper
// Search.
BASE_FEATURE(kCustomizeChromeWallpaperSearchInspirationCard,
             base::FEATURE_ENABLED_BY_DEFAULT);

// If enabled, the EnergyEffect for Realbox will be shown.
BASE_FEATURE(kEnergyEffect, base::FEATURE_ENABLED_BY_DEFAULT);

const base::FeatureParam<EnergyEffectVariant>::Option
    kEnergyEffectVariantOptions[] = {
        {EnergyEffectVariant::kEnergyEffectOriginal, "energy-effect-original"},
        {EnergyEffectVariant::kEnergyEffectDarkerShadow,
         "energy-effect-darker-shadow"},
        {EnergyEffectVariant::kPreEnergyEffectWithBorder,
         "pre-energy-effect-with-border"},
        {EnergyEffectVariant::kEnergyEffectFusebox, "energy-effect-fusebox"},
};

const base::FeatureParam<EnergyEffectVariant> kEnergyEffectVariantParam{
    &kEnergyEffect, "EnergyEffectVariantParam",
    EnergyEffectVariant::kEnergyEffectFusebox, &kEnergyEffectVariantOptions};

// If enabled, the EnergyEffect animation for Realbox will be shown.
BASE_FEATURE(kEnergyEffectAnimation, base::FEATURE_ENABLED_BY_DEFAULT);

// If enabled, NTP "realbox" will be themed for CR23. Includes realbox
// matching omnibox theme and increased realbox shadow.
BASE_FEATURE(kRealboxCr23Theming,
             "NtpRealboxCr23Theming",
             base::FEATURE_DISABLED_BY_DEFAULT);

// If enabled, the NTP realbox uses virtual focus for keyboard navigation,
// allowing users to tab through suggestions and their actions while DOM focus
// stays on the input.
BASE_FEATURE(kRealboxVirtualFocusNavigation, base::FEATURE_ENABLED_BY_DEFAULT);

// If enabled, alpha NTP backgrounds will show in Customize Chrome.
// This is a development switch. Keep indefinitely.
BASE_FEATURE(kNtpAlphaBackgroundCollections, base::FEATURE_DISABLED_BY_DEFAULT);

// If enabled, NTP background image links will be checked for HTTP status
// errors."
BASE_FEATURE(kNtpBackgroundImageErrorDetection,
             base::FEATURE_DISABLED_BY_DEFAULT);

// If enabled, calendar module will be shown.
BASE_FEATURE(kNtpCalendarModule,
#if BUILDFLAG(IS_ANDROID)
             base::FEATURE_DISABLED_BY_DEFAULT);
#else
             base::FEATURE_ENABLED_BY_DEFAULT);
#endif

// If enabled, chrome cart module will be shown.
BASE_FEATURE(kNtpChromeCartModule,
#if BUILDFLAG(IS_ANDROID)
             base::FEATURE_DISABLED_BY_DEFAULT);
#else
             base::FEATURE_ENABLED_BY_DEFAULT);
#endif

// If enabled, loads the experimental NTP component extension, which overrides
// chrome://newtab.
BASE_FEATURE(kNtpComponentExtension, base::FEATURE_DISABLED_BY_DEFAULT);
const base::FeatureParam<bool> kNtpComponentExtensionUseComponentUpdater{
    &kNtpComponentExtension, "use_component_updater", true};

// If enabled, customization of Chrome will be promoted on the NTP.
BASE_FEATURE(kNtpCustomizeChromeAutoOpen, base::FEATURE_ENABLED_BY_DEFAULT);

// If enabled, shows Customize Chrome button on Android.
BASE_FEATURE(kNtpCustomizeWebUiAndroid, base::FEATURE_DISABLED_BY_DEFAULT);

#if !defined(OFFICIAL_BUILD)
// If enabled, dummy modules will be shown.
// This is a development switch. Keep indefinitely.
BASE_FEATURE(kNtpDummyModules, base::FEATURE_DISABLED_BY_DEFAULT);
#endif

// If enabled, Google Drive module will be shown.
// This is a kill switch. Keep indefinitely.
BASE_FEATURE(kNtpDriveModule,
#if BUILDFLAG(IS_ANDROID)
             base::FEATURE_DISABLED_BY_DEFAULT);
#else
             base::FEATURE_ENABLED_BY_DEFAULT);
#endif

// If enabled, the NTP Drive module does not require sync.
BASE_FEATURE(kNtpDriveModuleHistorySyncRequirement,
             base::FEATURE_ENABLED_BY_DEFAULT);

// If enabled, the NTP Drive Module will link to the Drive page.
BASE_FEATURE(kNtpDriveModuleLink, base::FEATURE_ENABLED_BY_DEFAULT);

// If enabled, segmentation data will be collected to decide whether or not to
// show the Drive module.
BASE_FEATURE(kNtpDriveModuleSegmentation, base::FEATURE_DISABLED_BY_DEFAULT);

// If enabled, branded NTPs use the 2026 version of the Google logo.
BASE_FEATURE(kNtpGoogleLogo26, base::FEATURE_ENABLED_BY_DEFAULT);

// If enabled, logo will be shown.
// This is a kill switch. Keep indefinitely.
BASE_FEATURE(kNtpLogo, base::FEATURE_ENABLED_BY_DEFAULT);

// If enabled, middle slot promo will be shown.
// This is a kill switch. Keep indefinitely.
BASE_FEATURE(kNtpMiddleSlotPromo, base::FEATURE_ENABLED_BY_DEFAULT);

// Dummy feature to set param "NtpModulesLoadTimeoutMillisecondsParam".
// This is used for an emergency Finch param. Keep indefinitely.
BASE_FEATURE(kNtpModulesLoadTimeoutMilliseconds,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Dummy feature to set param "NtpModulesOrderParam".
// This is used for an emergency Finch param. Keep indefinitely.
BASE_FEATURE(kNtpModulesOrder, base::FEATURE_DISABLED_BY_DEFAULT);

// Dummy feature to set param "NtpModulesMaxColumnCountParam".
// This is used for an emergency Finch param. Keep indefinitely.
BASE_FEATURE(kNtpModulesMaxColumnCount, base::FEATURE_DISABLED_BY_DEFAULT);

// Dummy feature to set param "NtpModulesLoadedWithOtherModulesMaxInstanceCount"
// This is used for an emergency Finch param. Keep indefinitely.
BASE_FEATURE(kNtpModulesLoadedWithOtherModulesMaxInstanceCount,
             base::FEATURE_DISABLED_BY_DEFAULT);

// If enabled, makes browser sign-in requirement per-module, instead of a
// requirement for all modules.
BASE_FEATURE(kNtpModuleSignInRequirement, base::FEATURE_ENABLED_BY_DEFAULT);

// If enabled, the OneGoogleBar on the New Tab Page is a document assembled and
// served by the server and loaded directly from the Google base URL, instead of
// the chrome-untrusted://new-tab-page/one-google-bar document assembled by the
// browser.
BASE_FEATURE(kNtpOgbServerSide, base::FEATURE_DISABLED_BY_DEFAULT);

// If enabled, OneGoogleBar will be shown. Disabled on Android to save memory.
// This is a kill switch. Keep indefinitely.
BASE_FEATURE(kNtpOneGoogleBar,
#if BUILDFLAG(IS_ANDROID)
             base::FEATURE_DISABLED_BY_DEFAULT);
#else
             base::FEATURE_ENABLED_BY_DEFAULT);
#endif

// If enabled, outlook calendar module will be shown.
BASE_FEATURE(kNtpOutlookCalendarModule,
#if BUILDFLAG(IS_ANDROID)
             base::FEATURE_DISABLED_BY_DEFAULT);
#else
             base::FEATURE_ENABLED_BY_DEFAULT);
#endif

// If enabled, scaled merchandising action chips (e.g., dynamic tool
// suggestions and resource pickers) will be shown on the NTP.
// Default enablement is gated to `en-US` and `en-GB` locales; check via
// `action_chips::IsScaledActionChipsEnabled()` instead of
// `base::FeatureList::IsEnabled()`.
BASE_FEATURE(kNtpScaledActionChips, base::FEATURE_ENABLED_BY_DEFAULT);

// If enabled, scaled merchandising action chips will be in a smaller format.
// Default enablement is gated to `en-US` and `en-GB` locales; check via
// `action_chips::IsScaledActionChipsSmallEnabled()` instead of
// `base::FeatureList::IsEnabled()`.
BASE_FEATURE(kNtpScaledActionChipsSmall, base::FEATURE_ENABLED_BY_DEFAULT);

// If enabled, small scaled merchandising action chips have no max width.
BASE_FEATURE(kNtpScaledActionChipsUncappedWidth,
             base::FEATURE_DISABLED_BY_DEFAULT);

// If enabled, sets a custom timeout for action chips suggestions requests.
// This is a kill switch. Keep indefinitely.
BASE_FEATURE(kNtpActionChipsSuggestTimeout, base::FEATURE_ENABLED_BY_DEFAULT);

// If enabled, sharepoint module will be shown.
BASE_FEATURE(kNtpSharepointModule,
#if BUILDFLAG(IS_ANDROID)
             base::FEATURE_DISABLED_BY_DEFAULT);
#else
             base::FEATURE_ENABLED_BY_DEFAULT);
#endif

// If enabled, shortcuts will be shown.
// This is a kill switch. Keep indefinitely.
BASE_FEATURE(kNtpShortcuts, base::FEATURE_ENABLED_BY_DEFAULT);

// If enabled, high-DPI favicons are fetched for Most Visited tiles.
BASE_FEATURE(kNtpMostVisitedHighDpiFavicons, base::FEATURE_ENABLED_BY_DEFAULT);

// If enabled, the Tab Resumption module will be shown.
BASE_FEATURE(kNtpMostRelevantTabResumptionModule,
#if BUILDFLAG(IS_ANDROID)
             base::FEATURE_DISABLED_BY_DEFAULT);
#else
             base::FEATURE_ENABLED_BY_DEFAULT);
#endif

// If enabled, the Tab Resumption module will be allowed to fallback to the
// favicon server when fetching favicons for displayed continuation suggestions.
BASE_FEATURE(kNtpMostRelevantTabResumptionAllowFaviconServerFallback,
             base::FEATURE_ENABLED_BY_DEFAULT);

// If enabled, the Tab Resumption module will fallback to host url to find a
// favicon if there are none locally available.
BASE_FEATURE(kNtpMostRelevantTabResumptionModuleFallbackToHost,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kNtpTabResumptionModuleCategories,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Dummy feature to set how recent tabs must be to be shown.
BASE_FEATURE(kNtpTabResumptionModuleTimeLimit,
             base::FEATURE_DISABLED_BY_DEFAULT);

// If enabled, shows entry point on New Tab Page for Customize Chrome Side Panel
// Wallpaper Search.
BASE_FEATURE(kNtpWallpaperSearchButton, base::FEATURE_DISABLED_BY_DEFAULT);

// If enabled, animates New Tab Page's Wallpaper Search Button.
BASE_FEATURE(kNtpWallpaperSearchButtonAnimation,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Dummy feature to set param "NtpWallpaperSearchButtonHideCondition".
// This is used for an emergency Finch param. Keep indefinitely.
BASE_FEATURE(kNtpWallpaperSearchButtonHideCondition,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Dummy feature to set param "NtpWallpaperSearchButtonAnimationShownThreshold".
// This is used for an emergency Finch param. Keep indefinitely.
BASE_FEATURE(kNtpWallpaperSearchButtonAnimationShownThreshold,
             base::FEATURE_DISABLED_BY_DEFAULT);

// If enabled, the Microsoft Authentication module will be shown.
BASE_FEATURE(kNtpMicrosoftAuthenticationModule,
#if BUILDFLAG(IS_ANDROID)
             base::FEATURE_DISABLED_BY_DEFAULT);
#else
             base::FEATURE_ENABLED_BY_DEFAULT);
#endif

// If enabled, the features of NTP Next (AI action chips etc.) will be shown.
BASE_FEATURE(kNtpNextFeatures, base::FEATURE_ENABLED_BY_DEFAULT);

// If enabled, the Canvas action chip will be shown.
BASE_FEATURE(kNtpNextCanvasChip, base::FEATURE_DISABLED_BY_DEFAULT);

// If enabled, the starter chip will be shown.
BASE_FEATURE(kNtpStarterChip, base::FEATURE_ENABLED_BY_DEFAULT);

// If enabled, the OGB loader will request for the async bar parts payload type.
BASE_FEATURE(kNtpOneGoogleBarAsyncBarParts, base::FEATURE_DISABLED_BY_DEFAULT);

// If enabled, a footer will show on the NTP.
BASE_FEATURE(kNtpFooter, base::FEATURE_ENABLED_BY_DEFAULT);

// If enabled, the 1P NTP footer is rendered inside the NTP WebUI instead of a
// separate browser view.
BASE_FEATURE(kNtp1PFooterRedesign, base::FEATURE_DISABLED_BY_DEFAULT);

// If enabled, tab groups module will be shown.
BASE_FEATURE(kNtpTabGroupsModule,
             "kNtpTabGroupsModule",
             base::FEATURE_DISABLED_BY_DEFAULT);

// If enabled, zero tab group card will be shown if the user doesn't have any
// tab groups.
BASE_FEATURE(kNtpTabGroupsModuleZeroState,
             "kNtpTabGroupsModuleZeroState",
             base::FEATURE_DISABLED_BY_DEFAULT);

// If enabled, stale modules will be auto-removed from the NTP.
// TODO(b/525245973): Enable on Android once customize chrome is implemented.
#if BUILDFLAG(IS_ANDROID)
BASE_FEATURE(kNtpFeatureOptimizationModuleRemoval,
             base::FEATURE_DISABLED_BY_DEFAULT);
#else
BASE_FEATURE(kNtpFeatureOptimizationModuleRemoval,
             base::FEATURE_ENABLED_BY_DEFAULT);
#endif

// If enabled, stale shortcuts will be auto-removed from the NTP.
// TODO(b/525245973): Enable on Android once customize chrome is implemented.
#if BUILDFLAG(IS_ANDROID)
BASE_FEATURE(kNtpFeatureOptimizationShortcutsRemoval,
             base::FEATURE_DISABLED_BY_DEFAULT);
#else
BASE_FEATURE(kNtpFeatureOptimizationShortcutsRemoval,
             base::FEATURE_ENABLED_BY_DEFAULT);
#endif

// If enabled, will support animated Doodles on the NTP.
BASE_FEATURE(kNtpAnimatedDoodles, base::FEATURE_ENABLED_BY_DEFAULT);

// If enabled, will support Doodle Murals on the NTP.
BASE_FEATURE(kNtpDoodleMurals, base::FEATURE_DISABLED_BY_DEFAULT);

// If enabled, animates the AIM caret on the NTP.
BASE_FEATURE(kNtpAnimatedCaret, base::FEATURE_ENABLED_BY_DEFAULT);

// If enabled, adds a Whats New Page Edition for Next Features.
BASE_FEATURE(kLightningTakeoverEdition, base::FEATURE_ENABLED_BY_DEFAULT);

// If enabled, the shortcuts will be redesigned.
BASE_FEATURE(kNtpShortcutsRedesign, base::FEATURE_DISABLED_BY_DEFAULT);

// If enabled, the bookmark bar may be auto-removed on the NTP and new
// visibility settings are added.
BASE_FEATURE(kNtpSimplificationBookmarkBar, base::FEATURE_ENABLED_BY_DEFAULT);

// If enabled, the bookmark bar time interval and number of times it's shown on
// the NTP before auto-hiding is decreased for testing.
BASE_FEATURE(kBookmarkBarUpdatesForTesting, base::FEATURE_DISABLED_BY_DEFAULT);

// If enabled, the Threads Rail will be shown on the left hand side of the NTP
// when the Composebox dialog is open.
BASE_FEATURE(kNtpThreadsRail, base::FEATURE_DISABLED_BY_DEFAULT);

// If enabled, the NTP Threads Rail renders the persistent animated brandmark
// overlay above the folded rail and expanded iframe.
BASE_FEATURE(kNtpThreadsRailBrandmarkOverlay,
             base::FEATURE_DISABLED_BY_DEFAULT);

// If enabled, appends an opaque per-session, per-account, per-color-scheme
// cache-buster token (`zx`) to the expanded NTP Threads Rail iframe URL to
// support HTTP disk caching.
BASE_FEATURE(kNtpThreadsRailHttpCaching, base::FEATURE_DISABLED_BY_DEFAULT);

// If enabled, will enable Instant API for Android devices.
BASE_FEATURE(kNtpEnableInstantApiAndroid, base::FEATURE_DISABLED_BY_DEFAULT);

// If enabled, shortcuts will have a reorder entrypoint.
BASE_FEATURE(kNtpShortcutsReorder, base::FEATURE_DISABLED_BY_DEFAULT);

// If enabled, the NTP composebox will be lazy-loaded after initial page
// render instead of on the critical loading path.
BASE_FEATURE(kNtpLazyLoadComposebox, base::FEATURE_DISABLED_BY_DEFAULT);

// If enabled, the customizable widget platform will be rendered on the NTP.
BASE_FEATURE(kNtpWidgetPlatform, base::FEATURE_DISABLED_BY_DEFAULT);

// If enabled, lazily pins the most recently committed desktop
// `chrome://new-tab-page/` renderer process per profile for warm reuse,
// releasing it under moderate or critical memory pressure.
BASE_FEATURE(kKeepNtpRendererAlive, base::FEATURE_DISABLED_BY_DEFAULT);

const char kNtpModuleIgnoredCriteriaThreshold[] =
    "NtpModuleIgnoredCriteriaThreshold";
const char kNtpModuleIgnoredHaTSDelayTimeParam[] =
    "NtpModuleIgnoredHaTSDelayTimeParam";
const char kNtpModulesEligibleForHappinessTrackingSurveyParam[] =
    "NtpModulesEligibleForHappinessTrackingSurveyParam";
const char kNtpModulesInteractionBasedSurveyEligibleIdsParam[] =
    "NtpModulesInteractionBasedSurveyEligibleIdsParam";
const char kNtpModulesLoadTimeoutMillisecondsParam[] =
    "NtpModulesLoadTimeoutMillisecondsParam";
const char kNtpModulesLoadedWithOtherModulesMaxInstanceCountParam[] =
    "NtpModulesLoadedWithOtherModulesMaxInstanceCountParam";
const char kNtpModulesMaxColumnCountParam[] = "NtpModulesMaxColumnCountParam";
const char kNtpModulesOrderParam[] = "NtpModulesOrderParam";
const char kNtpCalendarModuleDataParam[] = "NtpCalendarModuleDataParam";
const char kNtpChromeCartModuleDataParam[] = "NtpChromeCartModuleDataParam";
const char kNtpChromeCartModuleAbandonedCartDiscountParam[] =
    "NtpChromeCartModuleAbandonedCartDiscountParam";
const char kNtpChromeCartModuleAbandonedCartDiscountUseUtmParam[] =
    "NtpChromeCartModuleAbandonedCartDiscountUseUtmParam";
const char kNtpChromeCartModuleHeuristicsImprovementParam[] =
    "NtpChromeCartModuleHeuristicsImprovementParam";
const char kNtpChromeCartModuleCouponParam[] = "NtpChromeCartModuleCouponParam";
const char kNtpDriveModuleDataParam[] = "NtpDriveModuleDataParam";
const char kNtpDriveModuleManagedUsersOnlyParam[] =
    "NtpDriveModuleManagedUsersOnlyParam";
const char kNtpDriveModuleCacheMaxAgeSParam[] =
    "NtpDriveModuleCacheMaxAgeSParam";
const char kNtpDriveModuleExperimentGroupParam[] =
    "NtpDriveModuleExperimentGroupParam";
const char kNtpOutlookCalendarModuleDataParam[] =
    "NtpOutlookCalendarModuleDataParam";
const char kNtpMostRelevantTabResumptionModuleDataParam[] =
    "NtpMostRelevantTabResumptionModuleDataParam";
const char kNtpMostRelevantTabResumptionModuleMaxVisitsParam[] =
    "NtpMostRelevantTabResumptionModuleMaxVisitsParam";
const char kNtpTabGroupsModuleDataParam[] = "NtpTabGroupsModuleDataParam";
const char kNtpTabResumptionModuleCategoriesBlocklistParam[] =
    "NtpTabResumptionModuleCategoriesBlocklistParam";
const char kNtpTabResumptionModuleDismissalDurationParam[] =
    "NtpMostRelevantTabResumptionModuleDismissalDurationParam";
const char kNtpTabResumptionModuleDataParam[] =
    "NtpTabResumptionModuleDataParam";
const char kNtpTabResumptionModuleResultTypesParam[] =
    "NtpTabResumptionModuleResultTypesParam";
const char kNtpTabResumptionModuleTimeLimitParam[] =
    "NtpTabResumptionModuleTimeLimitParam";
const char kNtpTabResumptionModuleVisibilityThresholdDataParam[] =
    "NtpTabResumptionModuleVisibilityThresholdDataParam";
const char kNtpWallpaperSearchButtonHideConditionParam[] =
    "NtpWallpaperSearchButtonHideConditionParam";
const char kNtpWallpaperSearchButtonAnimationShownThresholdParam[] =
    "NtpWallpaperSearchButtonAnimationShownThresholdParam";
const char kWallpaperSearchHatsDelayParam[] = "WallpaperSearchHatsDelayParam";

const base::FeatureParam<bool> kNtpNextShowStaticTextParam(
    &ntp_features::kNtpNextFeatures,
    "NtpNextShowStaticTextParam",
    false);
const base::FeatureParam<bool> kNtpNextClientSensitivityCheckParam(
    &ntp_features::kNtpNextFeatures,
    "NtpNextClientSensitivityCheckParam",
    false);
const base::FeatureParam<bool> kNtpNextShowStaticRecentTabChipParam(
    &ntp_features::kNtpNextFeatures,
    "NtpNextShowStaticRecentTabChipParam",
    false);
const base::FeatureParam<bool> kAddTabUploadDelayOnActionChipClick(
    &ntp_features::kNtpNextFeatures,
    "AddTabUploadDelayOnActionChipClick",
    true);
const base::FeatureParam<int> kNtpMaxSmallChips(
    &ntp_features::kNtpScaledActionChipsSmall,
    "kNtpMaxSmallChips",
    6);
const base::FeatureParam<bool> kNtpScaledActionChipsShowFallback(
    &ntp_features::kNtpScaledActionChips,
    "kNtpScaledActionChipsShowFallback",
    false);
const base::FeatureParam<base::TimeDelta> kNtpActionChipsSuggestTimeoutParam(
    &ntp_features::kNtpActionChipsSuggestTimeout,
    "ActionChipsSuggestTimeout",
    base::Seconds(2));

const base::FeatureParam<int> kNtpCustomizeChromeAutoShownMaxCount(
    &ntp_features::kNtpCustomizeChromeAutoOpen,
    "max_customize_chrome_auto_shown_count",
    5);
const base::FeatureParam<int> kNtpCustomizeChromeAutoShownSessionMaxCount(
    &ntp_features::kNtpCustomizeChromeAutoOpen,
    "max_customize_chrome_auto_shown_session_count",
    1);

const base::FeatureParam<std::string> kNtpCalendarModuleExperimentParam(
    &ntp_features::kNtpCalendarModule,
    "NtpCalendarModuleMaxExperimentParam",
    "ntp-calendar");
const base::FeatureParam<int> kNtpCalendarModuleMaxEventsParam(
    &ntp_features::kNtpCalendarModule,
    "NtpCalendarModuleMaxEventsParam",
    5);
const base::FeatureParam<base::TimeDelta> kNtpCalendarModuleWindowEndDeltaParam(
    &ntp_features::kNtpCalendarModule,
    "NtpCalendarModuleWindowEndDeltaParam",
    base::Hours(12));
const base::FeatureParam<base::TimeDelta>
    kNtpCalendarModuleWindowStartDeltaParam(
        &ntp_features::kNtpCalendarModule,
        "NtpCalendarModuleWindowStartDeltaParam",
        base::Minutes(-15));
const base::FeatureParam<bool> kNtpOutlookCalendarModuleAttachmentCheckParam(
    &ntp_features::kNtpOutlookCalendarModule,
    "NtpOutlookCalendarModuleAttachmentCheckParam",
    true);
extern const base::FeatureParam<bool>
    kNtpOutlookCalendarModuleDisableAttachmentsParam(
        &ntp_features::kNtpOutlookCalendarModule,
        "NtpOutlookCalendarModuleDisableAttachmentsParam",
        false);
const base::FeatureParam<int> kNtpOutlookCalendarModuleMaxEventsParam(
    &ntp_features::kNtpOutlookCalendarModule,
    "NtpOutlookCalendarModuleMaxEventsParam",
    5);
const base::FeatureParam<base::TimeDelta>
    kNtpOutlookCalendarModuleRetrievalWindowParam(
        &ntp_features::kNtpOutlookCalendarModule,
        "NtpOutlookCalendarModuleRetrievalWindowParam",
        base::Hours(12));
const base::FeatureParam<bool> kNtpRealboxCr23ExpandedStateBgMatchesOmnibox(
    &ntp_features::kRealboxCr23Theming,
    "kNtpRealboxCr23ExpandedStateBgMatchesOmnibox",
    true);
const base::FeatureParam<bool> kNtpRealboxCr23SteadyStateShadow(
    &ntp_features::kRealboxCr23Theming,
    "kNtpRealboxCr23SteadyStateShadow",
    false);
const base::FeatureParam<bool>
    kNtpMostRelevantTabResumptionModuleFilterLocalTabsParam{
        &kNtpMostRelevantTabResumptionModule,
        /*name=*/"local_tab_filter",
        /*default_value=*/true};

const base::FeatureParam<NtpSharepointModuleDataType>::Option
    kNtpSharepointModuleDataTypeOptions[] = {
        {NtpSharepointModuleDataType::kTrendingInsights, "trending-insights"},
        {NtpSharepointModuleDataType::kNonInsights, "non-insights"},
        {NtpSharepointModuleDataType::kTrendingInsightsFakeData,
         "fake-trending"},
        {NtpSharepointModuleDataType::kNonInsightsFakeData,
         "fake-non-insights"},
        {NtpSharepointModuleDataType::kCombinedSuggestions, "combined"}};

const base::FeatureParam<NtpSharepointModuleDataType>
    kNtpSharepointModuleDataParam{&ntp_features::kNtpSharepointModule,
                                  "NtpSharepointModuleDataParam",
                                  NtpSharepointModuleDataType::kNonInsights,
                                  &kNtpSharepointModuleDataTypeOptions};

const base::FeatureParam<int> kNtpMicrosoftFilesModuleMaxFilesParam(
    &ntp_features::kNtpSharepointModule,
    "NtpMicrosoftFilesModuleMaxFilesParam",
    6);

const base::FeatureParam<int>
    kNtpMicrosoftFilesModuleMaxTrendingFilesForCombinedParam(
        &ntp_features::kNtpSharepointModule,
        "NtpMicrosoftFilesModuleMaxTrendingFilesForCombinedParam",
        2);

const base::FeatureParam<int>
    kNtpMicrosoftFilesModuleMaxNonInsightsFilesForCombinedParam(
        &ntp_features::kNtpSharepointModule,
        "NtpMicrosoftFilesModuleMaxNonInsightsFilesForCombinedParam",
        4);

const base::FeatureParam<base::TimeDelta>
    kNtpTabGroupsModuleWindowEndDeltaParam(
        &ntp_features::kNtpTabGroupsModule,
        "NtpTabGroupsModuleWindowEndDeltaParam",
        base::Hours(12));

const base::FeatureParam<size_t> kNtpTabGroupsModuleMaxGroupCountParam(
    &ntp_features::kNtpTabGroupsModule,
    "kNtpTabGroupsModuleMaxGroupCountParam",
    4);

const base::FeatureParam<base::TimeDelta>
    kShortcutsMinStalenessUpdateTimeInterval(
        &ntp_features::kNtpFeatureOptimizationShortcutsRemoval,
        "ShortcutsMinStalenessUpdateTimeInterval",
        base::Days(1));
const base::FeatureParam<int> kStaleShortcutsCountThreshold(
    &ntp_features::kNtpFeatureOptimizationShortcutsRemoval,
    "StaleShortcutsCountThreshold",
    60);

const base::FeatureParam<base::TimeDelta> kModuleMinStalenessUpdateTimeInterval(
    &ntp_features::kNtpFeatureOptimizationModuleRemoval,
    "ModuleMinStalenessUpdateTimeInterval",
    base::Days(1));
const base::FeatureParam<int> kStaleModulesCountThreshold(
    &ntp_features::kNtpFeatureOptimizationModuleRemoval,
    "StaleModulesCountThreshold",
    14);

const base::FeatureParam<int> kMaxTilesInCollapsedState{
    &ntp_features::kNtpShortcutsRedesign, "max_tiles_in_collapsed_state", 4};
const base::FeatureParam<int> kMaxShortcutsInExpandedState{
    &ntp_features::kNtpShortcutsRedesign, "max_shortcuts_in_expanded_state",
    20};
const base::FeatureParam<int> kMaxMostVisitedTilesInExpandedState{
    &ntp_features::kNtpShortcutsRedesign,
    "max_most_visited_tiles_in_expanded_state", 10};
const base::FeatureParam<int> kMaxEnterpriseShortcuts{
    &ntp_features::kNtpShortcutsRedesign, "max_enterprise_shortcuts", 10};

const base::FeatureParam<int> kBookmarkBarCountThreshold{
    &ntp_features::kNtpSimplificationBookmarkBar, "BookmarkBarCountThreshold",
    15};
const base::FeatureParam<base::TimeDelta> kBookmarkBarMinStalenessTimeInterval(
    &ntp_features::kNtpSimplificationBookmarkBar,
    "BookmarkBarMinStalenessTimeInterval",
    base::Days(1));

const base::FeatureParam<int> kNtpThreadsRailLoadTimeoutMsParam{
    &ntp_features::kNtpThreadsRail, "NtpThreadsRailLoadTimeoutMs", 0};
const base::FeatureParam<int> kNtpThreadsRailPreloadDebounceMsParam{
    &ntp_features::kNtpThreadsRail, "NtpThreadsRailPreloadDebounceMs", 100};

const base::FeatureParam<std::string> kNtpLaunchpadFeedbackUrlParam{
    &ntp_features::kNtpWidgetPlatform, "NtpLaunchpadFeedbackUrl", ""};

const base::FeatureParam<bool> kNtpWidgetPlatformCalendarParam{
    &ntp_features::kNtpWidgetPlatform, "calendar", true};

const base::FeatureParam<bool> kNtpWidgetPlatformDriveParam{
    &ntp_features::kNtpWidgetPlatform, "drive", true};

const base::FeatureParam<bool> kNtpWidgetPlatformConsumerDriveParam{
    &ntp_features::kNtpWidgetPlatform, "consumer_drive", true};

const base::FeatureParam<bool> kNtpWidgetPlatformLaunchpadParam{
    &ntp_features::kNtpWidgetPlatform, "launchpad", true};

const base::FeatureParam<bool> kNtpWidgetPlatformTabResumptionParam{
    &ntp_features::kNtpWidgetPlatform, "tab_resumption", true};

const base::FeatureParam<bool> kNtpWidgetPlatformChromeShortcutsParam{
    &ntp_features::kNtpWidgetPlatform, "chrome_shortcuts", true};

const base::FeatureParam<int> kNtpWidgetPlatformRowHeightParam{
    &ntp_features::kNtpWidgetPlatform, "row_height", 360};

const base::FeatureParam<bool> kNtpRecentlyClosedWidgetParam{
    &ntp_features::kNtpWidgetPlatform, "NtpRecentlyClosedWidgetParam", true};
const base::FeatureParam<base::TimeDelta> kNtpRecentlyClosedMaxTimeParam(
    &ntp_features::kNtpWidgetPlatform,
    "NtpRecentlyClosedMaxTimeParam",
    base::Hours(1));

const base::FeatureParam<bool> kNtpWidgetPlatformOpenWindowsParam{
    &ntp_features::kNtpWidgetPlatform, "open_windows", true};

const base::FeatureParam<bool> kNtpWidgetPlatformTabGroupsParam{
    &ntp_features::kNtpWidgetPlatform, "tab_groups", true};

base::TimeDelta GetModulesLoadTimeout() {
  std::string param_value = base::GetFieldTrialParamValueByFeature(
      kNtpModulesLoadTimeoutMilliseconds,
      kNtpModulesLoadTimeoutMillisecondsParam);
  // If the field trial param is not found or cannot be parsed to an unsigned
  // integer, return the default value.
  unsigned int param_value_as_int = 0;
  if (!base::StringToUint(param_value, &param_value_as_int)) {
    return base::Seconds(3);
  }
  return base::Milliseconds(param_value_as_int);
}

int GetModulesMaxColumnCount() {
  return base::GetFieldTrialParamByFeatureAsInt(
      kNtpModulesMaxColumnCount, kNtpModulesMaxColumnCountParam, 3);
}

int GetMultipleLoadedModulesMaxModuleInstanceCount() {
  return base::GetFieldTrialParamByFeatureAsInt(
      kNtpModulesLoadedWithOtherModulesMaxInstanceCount,
      kNtpModulesLoadedWithOtherModulesMaxInstanceCountParam, 2);
}

std::vector<std::string> GetModulesOrder() {
  return base::SplitString(base::GetFieldTrialParamValueByFeature(
                               kNtpModulesOrder, kNtpModulesOrderParam),
                           ",:;", base::WhitespaceHandling::TRIM_WHITESPACE,
                           base::SplitResult::SPLIT_WANT_NONEMPTY);
}

int GetWallpaperSearchButtonAnimationShownThreshold() {
  return base::GetFieldTrialParamByFeatureAsInt(
      kNtpWallpaperSearchButtonAnimationShownThreshold,
      kNtpWallpaperSearchButtonAnimationShownThresholdParam, 15);
}

int GetWallpaperSearchButtonHideCondition() {
  return base::GetFieldTrialParamByFeatureAsInt(
      kNtpWallpaperSearchButtonHideCondition,
      kNtpWallpaperSearchButtonHideConditionParam, 2);
}

int GetMaxTilesInCollapsedState() {
  if (!base::FeatureList::IsEnabled(kNtpShortcutsRedesign)) {
    return 6;
  }
  return kMaxTilesInCollapsedState.Get();
}

int GetMaxShortcutsInExpandedState() {
  if (!base::FeatureList::IsEnabled(kNtpShortcutsRedesign)) {
    return 10;
  }
  return kMaxShortcutsInExpandedState.Get();
}

int GetMaxMostVisitedTilesInExpandedState() {
  if (!base::FeatureList::IsEnabled(kNtpShortcutsRedesign)) {
    return 8;
  }
  return kMaxMostVisitedTilesInExpandedState.Get();
}

int GetMaxEnterpriseShortcuts() {
  return kMaxEnterpriseShortcuts.Get();
}
base::TimeDelta GetBookmarkBarMinStalenessTimeInterval() {
  if (base::FeatureList::IsEnabled(kBookmarkBarUpdatesForTesting)) {
    return base::Seconds(15);
  }
  return kBookmarkBarMinStalenessTimeInterval.Get();
}
int GetBookmarkBarCountThreshold() {
  if (base::FeatureList::IsEnabled(kBookmarkBarUpdatesForTesting)) {
    return 1;
  }
  return kBookmarkBarCountThreshold.Get();
}

}  // namespace ntp_features
