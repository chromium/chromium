// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// This file defines the browser-specific base::FeatureList features that are
// limited to top chrome UI.

#ifndef CHROME_BROWSER_UI_UI_FEATURES_H_
#define CHROME_BROWSER_UI_UI_FEATURES_H_

#include <stddef.h>

#include "base/feature_list.h"
#include "base/metrics/field_trial_params.h"
#include "build/build_config.h"
#include "chrome/common/buildflags.h"
#include "extensions/buildflags/buildflags.h"

namespace features {

// All features in alphabetical order. The features should be documented
// alongside the definition of their values in the .cc file.

BASE_DECLARE_FEATURE(kAllowEyeDropperWGCScreenCapture);

BASE_DECLARE_FEATURE(kBrowserWindowListenerObservation);
bool IsBrowserWindowListenerObservationEnabled();

#if !BUILDFLAG(IS_ANDROID)
BASE_DECLARE_FEATURE(kBookmarkBarAreaKeyboardNavigation);
#endif  // !BUILDFLAG(IS_ANDROID)

BASE_DECLARE_FEATURE(kCtrlTabMru);

BASE_DECLARE_FEATURE(kFastFaviconDisplay);

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
BASE_DECLARE_FEATURE(kDseIntegrity);
BASE_DECLARE_FEATURE(kFeedbackDisabledDialog);
BASE_DECLARE_FEATURE(kLegacySearchIntegrityCheck);
#endif

BASE_DECLARE_FEATURE(kFedCmIdpLinks);

BASE_DECLARE_FEATURE(kFedCmOpaqueInitiatorOrigin);

BASE_DECLARE_FEATURE(kFedCmPermissionUiWithContainer);

BASE_DECLARE_FEATURE(kFindInPageMatchCase);

BASE_DECLARE_FEATURE(kImportExportFlags);

// Shows a "+N" count pill in the bottom-most infobar while lower-priority
// infobars wait in the prioritization queue.
BASE_DECLARE_FEATURE(kInfoBarQueuedCountPill);

BASE_DECLARE_FEATURE(kFindInPageSkipViewport);

BASE_DECLARE_FEATURE(kKeyboardLockHeldEscExitsTabFullscreen);

#if BUILDFLAG(IS_LINUX)
BASE_DECLARE_FEATURE(kLinuxPerProfileAppId);
#endif

// All feature flags associated with Glow Up, apart from those in
// ui_base_features.h
BASE_DECLARE_FEATURE(kTabStripDeclutter);
BASE_DECLARE_FEATURE_PARAM(bool, kTabStripDeclutterActiveTabCloseHideEnabled);
BASE_DECLARE_FEATURE_PARAM(bool, kTabStripDeclutterInactiveTabCloseHideEnabled);
BASE_DECLARE_FEATURE_PARAM(int, kTabStripDeclutterMaxTabWidthForCloseHide);
BASE_DECLARE_FEATURE(kToolbarGlowUp);
BASE_DECLARE_FEATURE_PARAM(bool, kToolbarGlowUpReloadEnabled);
BASE_DECLARE_FEATURE_PARAM(bool, kToolbarGlowUpBackForwardEnabled);
BASE_DECLARE_FEATURE_PARAM(bool, kToolbarGlowUpBookmarkEnabled);
BASE_DECLARE_FEATURE(kMenuSimplification);
BASE_DECLARE_FEATURE_PARAM(bool,
                           kMenuSimplificationGlicSearchAboveSaveAndPrint);
BASE_DECLARE_FEATURE(kWebuiRefresh2026);
BASE_DECLARE_FEATURE(kAppMenuGlowUp);
// Enables the redesigned Settings 2026 refresh features and search UX.
BASE_DECLARE_FEATURE(kSettingsRefresh2026);
// Enables the new chrome://settings search: the native (C++) search backend
// and the search WebUI that consumes it. Only takes effect when
// kSettingsRefresh2026 is also enabled.
BASE_DECLARE_FEATURE(kSettingsSearch2026);
// Enables search in the app Chrome menu.
BASE_DECLARE_FEATURE(kChroMenuSearch);
// Enables the redesigned History page refresh features.
BASE_DECLARE_FEATURE(kHistoryPageRefresh);
BASE_DECLARE_FEATURE_PARAM(double, kChroMenuSearchTitleWeight);
BASE_DECLARE_FEATURE_PARAM(double, kChroMenuSearchSecondaryWeight);
BASE_DECLARE_FEATURE_PARAM(double, kChroMenuSearchSynonymWeight);
BASE_DECLARE_FEATURE_PARAM(double, kChroMenuSearchMinScore);

bool IsTabStripDeclutterEnabled();
bool IsToolbarGlowUpEnabled();
bool IsToolbarGlowUpReloadEnabled();
bool IsToolbarGlowUpBackForwardEnabled();
bool IsToolbarGlowUpBookmarkEnabled();
bool IsMenuSimplificationEnabled();
bool IsWebuiRefresh2026Enabled();
bool IsSettingsRefresh2026Enabled();
bool IsSettingsSearch2026Enabled();
bool IsHistoryPageRefreshEnabled();

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)

// Controls how extensions show up in the main menu. When enabled, if the
// current profile has no extensions, instead of a full extensions submenu, only
// the "Discover Chrome Extensions" item will be present.
BASE_DECLARE_FEATURE(kExtensionsCollapseMainMenu);

// When enabled, newly installed extensions are pinned to the toolbar by
// default.
BASE_DECLARE_FEATURE(kExtensionsPinnedByDefault);

#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE)

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)
BASE_DECLARE_FEATURE(kPdfInfoBar);
BASE_DECLARE_FEATURE(kSeparateDefaultAndPinPrompt);
BASE_DECLARE_FEATURE_PARAM(int, kSeparateDefaultAndPinPromptRandSeed);
BASE_DECLARE_FEATURE_PARAM(int, kSeparateDefaultAndPinPromptPinMaxCount);
BASE_DECLARE_FEATURE_PARAM(int, kSeparateDefaultAndPinPromptPinCooldownDays);
BASE_DECLARE_FEATURE_PARAM(int, kSeparateDefaultAndPinPromptDefaultMaxCount);
BASE_DECLARE_FEATURE_PARAM(int,
                           kSeparateDefaultAndPinPromptDefaultCooldownDays);
BASE_DECLARE_FEATURE_PARAM(int, kSeparateDefaultAndPinPromptMessageVersion);
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)

#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX)
// When enabled, SessionService respects the should_trigger_session_restore
// flag on BrowserInitState when deciding whether to restore a session for a
// newly opened browser window.
BASE_DECLARE_FEATURE(kRespectShouldTriggerSessionRestoreOnDesktop);

// When enabled, user may see the session restore UI flow.
BASE_DECLARE_FEATURE(kSessionRestoreInfobar);

// When this param is true, the session restore preference will have
// continue where you left off as default behavior
BASE_DECLARE_FEATURE_PARAM(bool, kSetDefaultToContinueSession);
#endif

BASE_DECLARE_FEATURE(kPreloadTopChromeWebUI);
// This enum entry values must be in sync with
// WebUIContentsPreloadManager::PreloadMode.
enum class PreloadTopChromeWebUIMode {
  kPreloadOnWarmup = 0,
  kPreloadOnMakeContents = 1
};

inline constexpr char kPreloadTopChromeWebUIModeName[] = "preload-mode";

inline constexpr char kPreloadTopChromeWebUIModePreloadOnWarmupName[] =
    "preload-on-warmup";

inline constexpr char kPreloadTopChromeWebUIModePreloadOnMakeContentsName[] =
    "preload-on-make-contents";

inline constexpr base::FeatureParam<PreloadTopChromeWebUIMode>::Option
    kPreloadTopChromeWebUIModeOptions[] = {
        {PreloadTopChromeWebUIMode::kPreloadOnWarmup,
         kPreloadTopChromeWebUIModePreloadOnWarmupName},
        {PreloadTopChromeWebUIMode::kPreloadOnMakeContents,
         kPreloadTopChromeWebUIModePreloadOnMakeContentsName}};

inline constexpr base::FeatureParam<PreloadTopChromeWebUIMode>
    kPreloadTopChromeWebUIMode(&kPreloadTopChromeWebUI,
                               kPreloadTopChromeWebUIModeName,
                               PreloadTopChromeWebUIMode::kPreloadOnWarmup,
                               &kPreloadTopChromeWebUIModeOptions);

// If smart preload is enabled, the preload WebUI is determined by historical
// engagement scores and whether a WebUI is currently being shown.
// If disabled, always preload Tab Search.
inline constexpr char kPreloadTopChromeWebUISmartPreloadName[] =
    "smart-preload";

inline constexpr base::FeatureParam<bool> kPreloadTopChromeWebUISmartPreload(
    &kPreloadTopChromeWebUI,
    kPreloadTopChromeWebUISmartPreloadName,
    true);

// If delay preload is enabled, the preloading is delayed until the first
// non empty paint of an observed web contents.
//
// In case of browser startup, the observed web contents is the active web
// contents of the last created browser.
//
// In case of Request() is called, the requested web contents is observed.
//
// In case of web contents destroy, the preloading simply waits for a fixed
// amount of time.
inline constexpr char kPreloadTopChromeWebUIDelayPreloadName[] =
    "delay-preload";

inline constexpr base::FeatureParam<bool> kPreloadTopChromeWebUIDelayPreload(
    &kPreloadTopChromeWebUI,
    kPreloadTopChromeWebUIDelayPreloadName,
    true);

// An list of exclude origins for WebUIs that don't participate in preloading.
// The list is a string of format "<origin>,<origin2>,...,<origin-n>", where
// each <origin> is a WebUI origin, e.g. "chrome://tab-search.top-chrome". This
// is used for emergency preloading shutoff for problematic WebUIs.
inline constexpr char kPreloadTopChromeWebUIExcludeOriginsName[] =
    "exclude-origins";

inline constexpr base::FeatureParam<std::string>
    kPreloadTopChromeWebUIExcludeOrigins(
        &kPreloadTopChromeWebUI,
        kPreloadTopChromeWebUIExcludeOriginsName,
        "");

BASE_DECLARE_FEATURE(kPreloadTopChromeWebUILessNavigations);

// Kill switch: hide the preloaded WebContents once its page is ready to show.
BASE_DECLARE_FEATURE(kPreloadTopChromeWebUIHideWhenReady);

BASE_DECLARE_FEATURE(kPressAndHoldEscToExitBrowserFullscreen);

#if BUILDFLAG(IS_WIN)
BASE_DECLARE_FEATURE(kProcessIsolationSettings);
#endif  // BUILDFLAG(IS_WIN)

BASE_DECLARE_FEATURE(kLensOverlayVirtualFocusNavigation);
BASE_DECLARE_FEATURE(kOmniboxEverywhereVirtualFocusNavigation);
BASE_DECLARE_FEATURE(kOmniboxPopupDesktopWidget);
BASE_DECLARE_FEATURE(kWebuiBrowserVirtualFocusNavigation);

BASE_DECLARE_FEATURE_PARAM(base::TimeDelta, kShowDropTargetForTabDelay);

// Overrides the `kSplitViewTabDraggingUpdates` feature flag if set.
// The drop target is only shown if the mouse hasn't moved a certain distance
// over a period of time. The timer and distance used scales linearly with the
// size of the drop target.
BASE_DECLARE_FEATURE(kSplitViewDragAndDropVelocity);
BASE_DECLARE_FEATURE_PARAM(base::TimeDelta, kSplitViewDragAndDropMinDelay);
BASE_DECLARE_FEATURE_PARAM(base::TimeDelta, kSplitViewDragAndDropMaxDelay);
BASE_DECLARE_FEATURE_PARAM(int, kSplitViewDragAndDropMinDistanceThreshold);
BASE_DECLARE_FEATURE_PARAM(int, kSplitViewDragAndDropMaxDistanceThreshold);

BASE_DECLARE_FEATURE(kTabCopyLinks);

BASE_DECLARE_FEATURE(kCollapseTabGroupDuringDrag);

#if !BUILDFLAG(IS_ANDROID)
BASE_DECLARE_FEATURE(kNewTabButtonContextMenu);
#endif  // !BUILDFLAG(IS_ANDROID)

BASE_DECLARE_FEATURE(kTabHoverCardImages);

// These parameters control how long the hover card system waits before
// requesting a preview image from a tab where no preview image is available.
// Values are in ms.
inline constexpr char kTabHoverCardImagesNotReadyDelayParameterName[] =
    "page_not_ready_delay";

inline constexpr char kTabHoverCardImagesLoadingDelayParameterName[] =
    "page_loading_delay";

inline constexpr char kTabHoverCardImagesLoadedDelayParameterName[] =
    "page_loaded_delay";

// Determines how long to wait during a hover card slide transition before a
// placeholder image is displayed via crossfade.
// -1: disable crossfade entirely
//  0: show placeholder immediately
//  1: show placeholder when the card lands on the new tab
//  between 0 and 1: show at a percentage of transition
//
// Note: crossfade is automatically disabled if animations are disabled at the
// OS level (e.g. for accessibility).
inline constexpr char kTabHoverCardImagesCrossfadePreviewAtParameterName[] =
    "crossfade_preview_at";

// Adds an amount of time (in ms) to the show delay when tabs are max width -
// typically when there are less than 5 or 6 tabs in a browser window.
inline constexpr char kTabHoverCardAdditionalMaxWidthDelay[] =
    "additional_max_width_delay";

// If enabled, use desktop widget to show tab modal dialogs.
BASE_DECLARE_FEATURE(kTabModalUsesDesktopWidget);

BASE_DECLARE_FEATURE(kTearOffWebAppTabOpensWebAppWindow);

#if !BUILDFLAG(IS_ANDROID)
// Enables a three-button password save dialog variant (essentially adding a
// "not now" button alongside "never").
BASE_DECLARE_FEATURE(kThreeButtonPasswordSaveDialog);

// Enables a split button for the "Cancel" action in the Password Save bubble.
BASE_DECLARE_FEATURE(kPasswordSaveUpdateDropdownMenuExperiment);
#endif

// TODO(crbug.com/460764864): Cleanup all the enterprise badging feature flags.
BASE_DECLARE_FEATURE(kNTPFooterBadgingPolicies);

BASE_DECLARE_FEATURE(kEnterpriseManagementDisclaimerUsesCustomLabel);
BASE_DECLARE_FEATURE(kManagedProfileRequiredInterstitial);
// Enables WebUI migration for chrome://management on Android Mobile.
BASE_DECLARE_FEATURE(kMigrateManagementPageToWebUIOnMobile);

// Cocoa to views migration.
#if BUILDFLAG(IS_MAC)
BASE_DECLARE_FEATURE(kViewsJSAppModalDialog);
#endif

#if BUILDFLAG(IS_MAC)
// When enabled, a new browser window does not activate the input method for
// its focused location bar until the window has presented its first frame.
// Activating some input methods (for example Japanese) blocks the main thread
// and delays the first frame.
BASE_DECLARE_FEATURE(kMacDeferInputContextUntilFirstPaint);
#endif

// Controls whether the site-specific data dialog shows a related installed
// applications section.
BASE_DECLARE_FEATURE(kPageSpecificDataDialogRelatedInstalledAppsSection);

// Gates the optimization to cache LocationBarView in
// LensOverlayHomeworkPageActionController.
BASE_DECLARE_FEATURE(kLensOverlayHomeworkPageActionFocusOptimization);

// Enables the anchored message bubble to close when deactivated (e.g. when
// losing focus).
BASE_DECLARE_FEATURE(kPageActionAnchoredMessageEasyDismiss);

// If enabled, anchored messages will only be shown while their associated tab
// is active. If the tab becomes inactive or a request to show an anchored
// message arrives while the tab is inactive, the message is downgraded to a
// suggestion chip.
BASE_DECLARE_FEATURE(kPageActionAnchoredMessageActiveTabOnly);

// Gates the optimization for AI Mode page action to reduce mouse pressed
// latency.
BASE_DECLARE_FEATURE(kAiModePageActionOptimization);

// Gates skipping unchanged-visibility omnibox suppression notifications on
// location bar focus changes, to reduce mouse pressed latency.
BASE_DECLARE_FEATURE(kPageActionsFocusChangeOptimizations);

// The following feature params indicate whether individual features should
// have their page actions controlled using the new framework.

BASE_DECLARE_FEATURE(kPageActionsPrioritySelector);

BASE_DECLARE_FEATURE(kPageActionsPrioritySelectorProductMessagingController);

// Enables the elevated capsule toolbar for page actions.
BASE_DECLARE_FEATURE(kPageActionsElevatedToolbar);
bool IsPageActionsElevatedToolbarEnabled();

// If enabled, the by date history will show in the side panel.
BASE_DECLARE_FEATURE(kByDateHistoryInSidePanel);

// If enabled, the "Tabs from other devices" side panel will be available.
BASE_DECLARE_FEATURE(kTabsFromOtherDevicesSidePanel);

#if !BUILDFLAG(IS_ANDROID)

bool IsWebUIReloadButtonEnabled();

bool IsWebUIHomeButtonEnabled();

bool IsWebUIBatterySaverButtonEnabled();

bool IsWebUIBackForwardButtonEnabled();

bool IsWebUIPinnedToolbarActionsEnabled();

bool IsWebUIExtensionsContainerEnabled();

bool IsWebUISplitTabsButtonEnabled();

// Controls whether the WebUI version of the Avatar Button is used.
BASE_DECLARE_FEATURE(kWebUIAvatarButton);
bool IsWebUIAvatarButtonEnabled();

// Controls whether the WebUI version of the Media Button is used.
BASE_DECLARE_FEATURE(kWebUIMediaButton);
bool IsWebUIMediaButtonEnabled();

// Controls whether the WebUI version of the Glic Button is used.
BASE_DECLARE_FEATURE(kWebUIGlicButton);
bool IsWebUIGlicButtonEnabled();

bool IsWebUIPerformanceInterventionButtonEnabled();

bool IsWebUIAppMenuButtonEnabled();

bool IsWebUILocationBarEnabled();

// Returns true if any of the toolbar control is being handled by WebUI.
bool IsWebUIToolbarEnabled();

// Returns true if all toolbar controls are being handled by WebUI.
bool IsWebUIToolbarFullyEnabled();
#endif  // !BUILDFLAG(IS_ANDROID)

// Controls whether to show a toast for Chrome non milestone update.
BASE_DECLARE_FEATURE(kNonMilestoneUpdateToast);

#if BUILDFLAG(IS_ANDROID)
BASE_DECLARE_FEATURE(kAndroidAnimatedProgressBarInBrowser);

bool IsAndroidAnimatedProgressBarInBrowserEnabled();
#endif  // BUILDFLAG(IS_ANDROID)

BASE_DECLARE_FEATURE(kAiOverlayDialog);
BASE_DECLARE_FEATURE(kAiOverlayDialogDev);
BASE_DECLARE_FEATURE_PARAM(std::string, kAiOverlayDialogApiKey);
BASE_DECLARE_FEATURE_PARAM(std::string, kAiOverlayDialogMockJsonPath);
BASE_DECLARE_FEATURE_PARAM(bool, kAiOverlayDialogUseMes);
BASE_DECLARE_FEATURE_PARAM(bool, kAiOverlayDialogPageTools);
BASE_DECLARE_FEATURE_PARAM(bool, kAiOverlayDialogNext);
BASE_DECLARE_FEATURE(kAiOverlayDisableNavigationContext);

BASE_DECLARE_FEATURE(kTabGroupsFocusing);
BASE_DECLARE_FEATURE_PARAM(bool, kTabGroupsFocusFreezing);
BASE_DECLARE_FEATURE_PARAM(int, kTabGroupsFocusingIphMinTabs);
BASE_DECLARE_FEATURE_PARAM(base::TimeDelta, kTabGroupsFocusingIphPromoDelay);
BASE_DECLARE_FEATURE_PARAM(base::TimeDelta, kTabGroupsUnfocusingIphPromoDelay);
bool IsTabGroupsFocusFreezingEnabled();

BASE_DECLARE_FEATURE(kNonGroupFocus);
BASE_DECLARE_FEATURE_PARAM(int, kNonGroupFocusIphMinTabs);

BASE_DECLARE_FEATURE(kOmniboxResizingPrioritization);

BASE_DECLARE_FEATURE(kToolbarAppMenuLabelResizing);

BASE_DECLARE_FEATURE(kToolbarProfileChipResizing);

BASE_DECLARE_FEATURE(kToolbarGlicButtonResizing);

BASE_DECLARE_FEATURE(kParallelUnloadDispatch);
BASE_DECLARE_FEATURE_PARAM(size_t, kParallelUnloadMaxInFlight);

// Whether or not OSCryptAsyncAvailabilityInfoBarDelegate is enabled.
// Currently only used on MacOS as that's the only platform we can
// be sure the user has an easy remedy. See crbug.com/493148224.
BASE_DECLARE_FEATURE(kOSCryptAsyncAvailabilityInfoBar);
BASE_DECLARE_FEATURE(kDeferLayoutDuringBrowserStartup);

}  // namespace features

#endif  // CHROME_BROWSER_UI_UI_FEATURES_H_
