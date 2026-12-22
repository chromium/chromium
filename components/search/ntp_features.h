// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_SEARCH_NTP_FEATURES_H_
#define COMPONENTS_SEARCH_NTP_FEATURES_H_

#include <string>
#include <vector>

#include "base/feature_list.h"
#include "base/metrics/field_trial_params.h"

namespace base {
class TimeDelta;
}  // namespace base

namespace ntp_features {

// The features should be documented alongside the definition of their values in
// the .cc file.

BASE_DECLARE_FEATURE(kCustomizeChromeRefresh);
BASE_DECLARE_FEATURE(kCustomizeChromeSidePanelExtensionsCard);
BASE_DECLARE_FEATURE(kCustomizeChromeWallpaperSearch);
BASE_DECLARE_FEATURE(kCustomizeChromeWallpaperSearchButton);
BASE_DECLARE_FEATURE(kCustomizeChromeWallpaperSearchInspirationCard);
enum class EnergyEffectVariant {
  // M149 / 12% shadow
  kEnergyEffectOriginal = 0,
  // Variant 1 (20% shadow)
  kEnergyEffectDarkerShadow = 1,
  // Variant 2 (reduced original shadow + darker border)
  kPreEnergyEffectWithBorder = 2,
  // Default / Launch (Fusebox shadow @ 16%)
  kEnergyEffectFusebox = 3,
};

BASE_DECLARE_FEATURE(kEnergyEffect);
BASE_DECLARE_FEATURE(kEnergyEffectAnimation);
BASE_DECLARE_FEATURE(kRealboxCr23Theming);
BASE_DECLARE_FEATURE(kRealboxMatchOmniboxTheme);
BASE_DECLARE_FEATURE(kRealboxVirtualFocusNavigation);
BASE_DECLARE_FEATURE(kNtpAlphaBackgroundCollections);
BASE_DECLARE_FEATURE(kNtpAnimatedCaret);
BASE_DECLARE_FEATURE(kNtpBackgroundImageErrorDetection);
BASE_DECLARE_FEATURE(kNtpCalendarModule);
BASE_DECLARE_FEATURE(kNtpChromeCartModule);
BASE_DECLARE_FEATURE(kNtpComponentExtension);
extern const base::FeatureParam<bool> kNtpComponentExtensionUseComponentUpdater;
BASE_DECLARE_FEATURE(kNtpCustomizeChromeAutoOpen);
BASE_DECLARE_FEATURE(kNtpCustomizeWebUiAndroid);
BASE_DECLARE_FEATURE(kNtpDriveModule);
BASE_DECLARE_FEATURE(kNtpDriveModuleHistorySyncRequirement);
BASE_DECLARE_FEATURE(kNtpDriveModuleLink);
BASE_DECLARE_FEATURE(kNtpDriveModuleSegmentation);
#if !defined(OFFICIAL_BUILD)
BASE_DECLARE_FEATURE(kNtpDummyModules);
#endif
BASE_DECLARE_FEATURE(kNtpComprehensiveTheming);
BASE_DECLARE_FEATURE(kNtpGoogleLogo26);
BASE_DECLARE_FEATURE(kNtpLogo);
BASE_DECLARE_FEATURE(kNtpMiddleSlotPromo);
BASE_DECLARE_FEATURE(kNtpModulesLoadTimeoutMilliseconds);
BASE_DECLARE_FEATURE(kNtpModulesOrder);
BASE_DECLARE_FEATURE(kNtpModuleSignInRequirement);
BASE_DECLARE_FEATURE(kNtpOgbServerSide);
BASE_DECLARE_FEATURE(kNtpOutlookCalendarModule);
BASE_DECLARE_FEATURE(kNtpOneGoogleBar);
BASE_DECLARE_FEATURE(kNtpScaledActionChips);
BASE_DECLARE_FEATURE(kNtpScaledActionChipsSmall);
BASE_DECLARE_FEATURE(kNtpScaledActionChipsUncappedWidth);
BASE_DECLARE_FEATURE(kNtpActionChipsSuggestTimeout);
BASE_DECLARE_FEATURE(kNtpSharepointModule);
enum class NtpSharepointModuleDataType {
  kTrendingInsights,
  kNonInsights,
  kTrendingInsightsFakeData,
  kNonInsightsFakeData,
  kCombinedSuggestions,
};
BASE_DECLARE_FEATURE(kNtpShortcuts);
BASE_DECLARE_FEATURE(kNtpMostVisitedHighDpiFavicons);
BASE_DECLARE_FEATURE(kNtpMostRelevantTabResumptionModule);
BASE_DECLARE_FEATURE(kNtpMostRelevantTabResumptionAllowFaviconServerFallback);
BASE_DECLARE_FEATURE(kNtpMostRelevantTabResumptionModuleFallbackToHost);
BASE_DECLARE_FEATURE(kNtpTabResumptionModuleCategories);
BASE_DECLARE_FEATURE(kNtpTabResumptionModuleTimeLimit);
BASE_DECLARE_FEATURE(kNtpWallpaperSearchButton);
BASE_DECLARE_FEATURE(kNtpWallpaperSearchButtonAnimation);
BASE_DECLARE_FEATURE(kNtpWallpaperSearchButtonAnimationShownThreshold);
BASE_DECLARE_FEATURE(kNtpMicrosoftAuthenticationModule);
BASE_DECLARE_FEATURE(kNtpNextFeatures);
BASE_DECLARE_FEATURE(kNtpNextCanvasChip);
BASE_DECLARE_FEATURE(kNtpStarterChip);
BASE_DECLARE_FEATURE(kNtpOneGoogleBarAsyncBarParts);
BASE_DECLARE_FEATURE(kNtpFooter);
BASE_DECLARE_FEATURE(kNtp1PFooterRedesign);
BASE_DECLARE_FEATURE(kNtpTabGroupsModule);
BASE_DECLARE_FEATURE(kNtpTabGroupsModuleZeroState);
BASE_DECLARE_FEATURE(kNtpFeatureOptimizationModuleRemoval);
BASE_DECLARE_FEATURE(kNtpFeatureOptimizationShortcutsRemoval);
BASE_DECLARE_FEATURE(kNtpAnimatedDoodles);
BASE_DECLARE_FEATURE(kNtpDoodleMurals);
BASE_DECLARE_FEATURE(kLightningTakeoverEdition);
BASE_DECLARE_FEATURE(kNtpShortcutsRedesign);
BASE_DECLARE_FEATURE(kNtpSimplificationBookmarkBar);
BASE_DECLARE_FEATURE(kBookmarkBarUpdatesForTesting);
BASE_DECLARE_FEATURE(kNtpThreadsRail);
BASE_DECLARE_FEATURE(kNtpThreadsRailBrandmarkOverlay);
BASE_DECLARE_FEATURE(kNtpThreadsRailHttpCaching);
BASE_DECLARE_FEATURE(kNtpEnableInstantApiAndroid);
BASE_DECLARE_FEATURE(kNtpShortcutsReorder);
BASE_DECLARE_FEATURE(kNtpLazyLoadComposebox);
BASE_DECLARE_FEATURE(kNtpWidgetPlatform);
BASE_DECLARE_FEATURE(kKeepNtpRendererAlive);

// Parameter for controlling the luminosity difference for NTP elements on light
// backgrounds.
extern const base::FeatureParam<double>
    kNtpElementLuminosityChangeForLightBackgroundParam;

// Parameter for controlling the luminosity difference for NTP elements on dark
// backgrounds.
extern const base::FeatureParam<double>
    kNtpElementLuminosityChangeForDarkBackgroundParam;

// Parameter determining the ignore based survey launch delay time.
extern const char kNtpModuleIgnoredHaTSDelayTimeParam[];
// Parameter determining the number of times a module must have loaded with no
// interaction by the user before it's considered as ignored.
extern const char kNtpModuleIgnoredCriteriaThreshold[];
// Parameter determining the module load timeout.
extern const char kNtpModulesLoadTimeoutMillisecondsParam[];
// Parameter determining the module order.
extern const char kNtpModulesOrderParam[];
// Parameter determining the type of calendar data used to render module.
extern const char kNtpCalendarModuleDataParam[];
// Parameter determining the type of cart data used to render module.
extern const char kNtpChromeCartModuleDataParam[];
// Parameter for enabling the abandoned cart discount.
extern const char kNtpChromeCartModuleAbandonedCartDiscountParam[];
// Parameter for enabling the abandoned cart discount with utm_source tag to
// indicate the feature state.
extern const char kNtpChromeCartModuleAbandonedCartDiscountUseUtmParam[];
// Parameter for enabling the cart heuristics improvement.
extern const char kNtpChromeCartModuleHeuristicsImprovementParam[];
// Parameter for enabling coupons on the Cart module.
extern const char kNtpChromeCartModuleCouponParam[];
// Parameter determining the type of Drive data to render.
extern const char kNtpDriveModuleDataParam[];
// Parameter for enabling the Drive module for managed users only.
extern const char kNtpDriveModuleManagedUsersOnlyParam[];
// Parameter determining the max age in seconds of the cache for drive data.
extern const char kNtpDriveModuleCacheMaxAgeSParam[];
// Parameter for communicating the experiment group of the Drive module
// experiment.
extern const char kNtpDriveModuleExperimentGroupParam[];
// Parameter determining the type of calendar data to render.
extern const char kNtpOutlookCalendarModuleDataParam[];
// Parameter determining the modules that are eligigle for HaTS.
extern const char kNtpModulesEligibleForHappinessTrackingSurveyParam[];
// Parameter determining module trigger ids for HaTS for eligible module ids for
// a given module interaction type.
extern const char kNtpModulesInteractionBasedSurveyEligibleIdsParam[];

// Parameter determining the variation of the omnibox theme matching.
extern const char kRealboxMatchOmniboxThemeVariantParam[];
extern const char kNtpMostRelevantTabResumptionModuleDataParam[];
// Parameter determining the max visits to show.
extern const char kNtpMostRelevantTabResumptionModuleMaxVisitsParam[];
extern const char kNtpRealboxWidthBehaviorParam[];
// Parameter determining the type of tab groups data to render.
extern const char kNtpTabGroupsModuleDataParam[];
// Parameter for determining the categories a tab must not fall into
// to be shown.
extern const char kNtpTabResumptionModuleCategoriesBlocklistParam[];
extern const char kNtpTabResumptionModuleDataParam[];
// Parameter determining for how long a dismissed tab should be discarded
// from the module's displayed visit resumption suggestions.
extern const char kNtpTabResumptionModuleDismissalDurationParam[];
// Parameter determining what types result types to request when fetching URL
// visit aggregate data.
extern const char kNtpTabResumptionModuleResultTypesParam[];
// Parameter determining the recency of tabs in the Tab Resumption module.
extern const char kNtpTabResumptionModuleTimeLimitParam[];
extern const char kNtpTabResumptionModuleVisibilityThresholdDataParam[];
// Parameter determining the number of times to animate the NTP Wallpaper Search
// button.
extern const char kNtpWallpaperSearchButtonAnimationShownThresholdParam[];
// Parameter determining what condition to use to hide the wallpaper search
// button.
extern const char kNtpWallpaperSearchButtonHideConditionParam[];
// Parameter determining the trigger delay of the Wallpaper Search HaTS survey.
extern const char kWallpaperSearchHatsDelayParam[];

// Parameter determining the experiment name to pass to the Google Calendar
// API.
extern const base::FeatureParam<std::string> kNtpCalendarModuleExperimentParam;
// Parameter determining the number of events to show on the calendar module.
extern const base::FeatureParam<int> kNtpCalendarModuleMaxEventsParam;
// Parameter determining the time delta from now for the end of the event
// window.
extern const base::FeatureParam<base::TimeDelta>
    kNtpCalendarModuleWindowEndDeltaParam;
// Parameter determining the time delta from now for the start of the event
// window.
extern const base::FeatureParam<base::TimeDelta>
    kNtpCalendarModuleWindowStartDeltaParam;
// Parameter for the maximum number of times to automatically show
// Customize Chrome.
extern const base::FeatureParam<int> kNtpCustomizeChromeAutoShownMaxCount;
// Parameter for the maximum number of times to automatically show
// Customize Chrome in a session.
extern const base::FeatureParam<int>
    kNtpCustomizeChromeAutoShownSessionMaxCount;
// Parameter determining whether the existence of Outlook attachment pages
// should be checked.
extern const base::FeatureParam<bool>
    kNtpOutlookCalendarModuleAttachmentCheckParam;
// Parameter determining whether attachments should be disabled.
extern const base::FeatureParam<bool>
    kNtpOutlookCalendarModuleDisableAttachmentsParam;
// Parameter determining the max number of events to display on the Outlook
// Calendar module.
extern const base::FeatureParam<int> kNtpOutlookCalendarModuleMaxEventsParam;
// Parameter determining the time range of events.
extern const base::FeatureParam<base::TimeDelta>
    kNtpOutlookCalendarModuleRetrievalWindowParam;
// Parameter determining the background color of the expanded state realbox.
extern const base::FeatureParam<bool>
    kNtpRealboxCr23ExpandedStateBgMatchesOmnibox;
// Parameter determining the whether the steady state realbox has a shadow.
extern const base::FeatureParam<bool> kNtpRealboxCr23SteadyStateShadow;
// Parameter determining the type of data to render.
extern const base::FeatureParam<NtpSharepointModuleDataType>
    kNtpSharepointModuleDataParam;
// Parameter determining the max number of files to display on the Microsoft
// files module.
extern const base::FeatureParam<int> kNtpMicrosoftFilesModuleMaxFilesParam;
// Parameter determining the max number of trending files to display on the
// Microsoft files module. Used only for the
// `NtpSharepointModuleDataType::kCombinedSuggestions` variation.
extern const base::FeatureParam<int>
    kNtpMicrosoftFilesModuleMaxTrendingFilesForCombinedParam;
// Parameter determining the max number of used and shared files to display on
// the Microsoft files module. Used only for the
// `NtpSharepointModuleDataType::kCombinedSuggestions` variation.
extern const base::FeatureParam<int>
    kNtpMicrosoftFilesModuleMaxNonInsightsFilesForCombinedParam;
// Parameter determining whether the tab resumption module should filter visits
// that are associated with local tabs.
extern const base::FeatureParam<bool>
    kNtpMostRelevantTabResumptionModuleFilterLocalTabsParam;
// Parameter determining the time range of events.
extern const base::FeatureParam<base::TimeDelta>
    kNtpTabGroupsModuleWindowEndDeltaParam;
// Parameter determing the max number of tab groups to show in the module.
extern const base::FeatureParam<size_t> kNtpTabGroupsModuleMaxGroupCountParam;

// Parameter determining if the Action Chips on the NTP should display static
// text instead of real suggestions.
extern const base::FeatureParam<bool> kNtpNextShowStaticTextParam;

// Parameter determining if the recent tab should be run through client-side
// sensitivity check.
extern const base::FeatureParam<bool> kNtpNextClientSensitivityCheckParam;

// Parameter determining if a recent tab chip/row should be generated in the
// steady state in NTP. If false, one is NOT generated in the steady state,
// while one is still generated in the deep-dive state.
extern const base::FeatureParam<bool> kNtpNextShowStaticRecentTabChipParam;

// Parameter determining if the tab upload should be delayed when tab context is
// added from an action chip.
extern const base::FeatureParam<bool> kAddTabUploadDelayOnActionChipClick;

// Parameter determining the maximum number of small action chips to show.
extern const base::FeatureParam<int> kNtpMaxSmallChips;

// Parameter determining if fallback action chips should be shown.
// Used for local testing.
extern const base::FeatureParam<bool> kNtpScaledActionChipsShowFallback;

// Parameter determining the timeout for action chips suggestions requests.
extern const base::FeatureParam<base::TimeDelta>
    kNtpActionChipsSuggestTimeoutParam;

// Parameter determining the minimum amount of time that must pass before
// shortcuts staleness counters will be incremented.
extern const base::FeatureParam<base::TimeDelta>
    kShortcutsMinStalenessUpdateTimeInterval;

// Parameter determining the minimum amount of time that must pass before
// staleness counters will be incremented.
extern const base::FeatureParam<base::TimeDelta>
    kModuleMinStalenessUpdateTimeInterval;

// Parameter determining the count at which shortcuts will be considered stale
// and be eligible for auto-removal.
extern const base::FeatureParam<int> kStaleShortcutsCountThreshold;

// Parameter determining the count at which modules will be considered stale
// and eligible for auto-removal.
extern const base::FeatureParam<int> kStaleModulesCountThreshold;

// Parameter determining the count at which the bookmark bar will be eligible
// for auto-removal.
extern const base::FeatureParam<int> kBookmarkBarCountThreshold;

// Parameter determining the minimum amount of time before auto-removal prefs
// are updated.
extern const base::FeatureParam<base::TimeDelta>
    kBookmarkBarMinStalenessTimeInterval;

// Parameter determining the timeout after which the expanded Threads Rail
// ghost loader shows an error view if the iframe has not become ready, in
// milliseconds. A value <= 0 disables the timeout.
extern const base::FeatureParam<int> kNtpThreadsRailLoadTimeoutMsParam;

// Parameter determining the debounce duration before preloading the expanded
// Threads Rail iframe on hover or focus, in milliseconds.
extern const base::FeatureParam<int> kNtpThreadsRailPreloadDebounceMsParam;

// Parameter specifying the HTTPS URL opened by the "Provide feedback" link in
// the NTP Launchpad widget. When empty or invalid, the link is hidden.
extern const base::FeatureParam<std::string> kNtpLaunchpadFeedbackUrlParam;

// Parameter determining whether the Google Calendar widget is enabled when
// `kNtpWidgetPlatform` is enabled.
extern const base::FeatureParam<bool> kNtpWidgetPlatformCalendarParam;

// Parameter determining whether the Google Drive widget is enabled when
// `kNtpWidgetPlatform` is enabled.
extern const base::FeatureParam<bool> kNtpWidgetPlatformDriveParam;

// Parameter determining whether the consumer Google Drive widget is enabled
// when `kNtpWidgetPlatform` is enabled.
extern const base::FeatureParam<bool> kNtpWidgetPlatformConsumerDriveParam;

// Parameter determining whether the Launchpad widget is enabled when
// `kNtpWidgetPlatform` is enabled.
extern const base::FeatureParam<bool> kNtpWidgetPlatformLaunchpadParam;

// Parameter determining whether the Continue with these tabs (tab resumption)
// widget is enabled when `kNtpWidgetPlatform` is enabled.
extern const base::FeatureParam<bool> kNtpWidgetPlatformTabResumptionParam;

// Parameter determining whether the Chrome Shortcuts widget is enabled when
// `kNtpWidgetPlatform` is enabled.
extern const base::FeatureParam<bool> kNtpWidgetPlatformChromeShortcutsParam;

// Parameter determining the default single-row height in pixels of the NTP
// widget platform grid when `kNtpWidgetPlatform` is enabled.
extern const base::FeatureParam<int> kNtpWidgetPlatformRowHeightParam;

// Parameter determining whether the Recently Closed widget is shown when
// `kNtpWidgetPlatform` is enabled.
extern const base::FeatureParam<bool> kNtpRecentlyClosedWidgetParam;

// Parameter determining how far back closed tabs and windows are shown
// in the Recently Closed widget.
extern const base::FeatureParam<base::TimeDelta> kNtpRecentlyClosedMaxTimeParam;

// Parameter determining whether the Open Windows widget is enabled when
// `kNtpWidgetPlatform` is enabled.
extern const base::FeatureParam<bool> kNtpWidgetPlatformOpenWindowsParam;

// Parameter determining whether the Tab Groups widget is enabled when
// `kNtpWidgetPlatform` is enabled.
extern const base::FeatureParam<bool> kNtpWidgetPlatformTabGroupsParam;

// Returns the timeout after which the load of a module should be aborted.
base::TimeDelta GetModulesLoadTimeout();

// Returns the maximum number of columns to show on the redesigned modules UI
// experience.
int GetModulesMaxColumnCount();

// Returns the maximum number of instances to render for a given module when the
// module has loaded with other modules. A sentinel value of -1 implies there is
// no limit.
int GetMultipleLoadedModulesMaxModuleInstanceCount();

// Returns a list of module IDs ordered by how they should appear on the NTP.
std::vector<std::string> GetModulesOrder();

// Returns the maximum number of times to show animation for NTP wallpaper
// search button.
int GetWallpaperSearchButtonAnimationShownThreshold();

// Returns the condition to use to hide the wallpaper search button.
int GetWallpaperSearchButtonHideCondition();

// Parameter determining the max number of tiles to show in the collapsed state.
extern const base::FeatureParam<int> kMaxTilesInCollapsedState;

// Parameter determining the max number of shortcuts to show in the expanded
// state.
extern const base::FeatureParam<int> kMaxShortcutsInExpandedState;

// Parameter determining the max number of MV tiles to show in the expanded
// state.
extern const base::FeatureParam<int> kMaxMostVisitedTilesInExpandedState;

// Parameter determining the max number of enterprise shortcuts allowed.
extern const base::FeatureParam<int> kMaxEnterpriseShortcuts;

// Returns the max number of tiles to show in the collapsed state.
int GetMaxTilesInCollapsedState();

// Returns the max number of shortcuts to show in the expanded state.
int GetMaxShortcutsInExpandedState();

// Returns the max number of MV tiles to show in the expanded state.
int GetMaxMostVisitedTilesInExpandedState();

// Returns the max number of enterprise shortcuts allowed.
int GetMaxEnterpriseShortcuts();

base::TimeDelta GetBookmarkBarMinStalenessTimeInterval();

int GetBookmarkBarCountThreshold();

extern const base::FeatureParam<EnergyEffectVariant> kEnergyEffectVariantParam;

}  // namespace ntp_features

#endif  // COMPONENTS_SEARCH_NTP_FEATURES_H_
