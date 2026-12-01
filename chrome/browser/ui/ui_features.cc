// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/ui_features.h"

#include "base/feature_list.h"
#include "base/metrics/field_trial_params.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/browser_process.h"
#include "chrome/common/chrome_features.h"
#include "components/search/ntp_features.h"
#include "components/variations/service/variations_service.h"
#include "components/webui/flags/feature_entry.h"
#include "content/public/common/content_features.h"
#include "extensions/buildflags/buildflags.h"
#include "ui/base/ui_base_features.h"

namespace features {

// Enables the use of WGC for the Eye Dropper screen capture.
BASE_FEATURE(kAllowEyeDropperWGCScreenCapture,
#if BUILDFLAG(IS_WIN)
             base::FEATURE_ENABLED_BY_DEFAULT
#else
             base::FEATURE_DISABLED_BY_DEFAULT
#endif  // BUILDFLAG(IS_WIN)
);

// Controls the rollout of window-scoped, listener-style observation for
// browser window UI. When enabled, consumers subscribe to window-scoped
// features such as BrowserWindowThemeObserver and BrowserWindowZoomObserver
// via Register*Callback() methods (returning base::CallbackListSubscription)
// instead of inheriting legacy observer interfaces like ThemeServiceObserver,
// ui::NativeThemeObserver and zoom::ZoomObserver directly.
BASE_FEATURE(kBrowserWindowListenerObservation,
             base::FEATURE_DISABLED_BY_DEFAULT);

bool IsBrowserWindowListenerObservationEnabled() {
  return base::FeatureList::IsEnabled(kBrowserWindowListenerObservation);
}

#if !BUILDFLAG(IS_ANDROID)
// Splits the bookmark bar into three keyboard navigation areas. Tab stops only
// at the first button of each area; Left/Right arrows move within the area. No
// effect on macOS.
BASE_FEATURE(kBookmarkBarAreaKeyboardNavigation,
             base::FEATURE_DISABLED_BY_DEFAULT);
#endif  // !BUILDFLAG(IS_ANDROID)
BASE_FEATURE(kCtrlTabMru, base::FEATURE_ENABLED_BY_DEFAULT);

// Skip the UI update coalescing delay when the favicon arrives after a
// navigation. Kill switch for crbug.com/554464784.
BASE_FEATURE(kFastFaviconDisplay, base::FEATURE_ENABLED_BY_DEFAULT);

// Enables showing the identity provider's account management page, privacy
// policy and terms of service links in the FedCM modal permission dialog on
// desktop and the active mode bottom sheet on Android. An account that needs
// permission in passive mode then requests it through the modal dialog instead
// of the bubble on desktop, or through the active mode bottom sheet instead of
// the passive mode one on Android. With multiple identity providers, this also
// requires `kFedCmActiveModeMultipleIdentityProviders`. The links are shown in
// the disclosure container, so this also enables the container UI, as if
// `kFedCmPermissionUiWithContainer` were enabled.
BASE_FEATURE(kFedCmIdpLinks, base::FEATURE_DISABLED_BY_DEFAULT);

// Populates an opaque `initiator_origin` when Desktop FedCM opens modal dialog
// popups (`FedCmModalDialogView::ShowPopupWindow()`) or info/policy link tabs
// (`FedCmAccountSelectionView::ShowUrl()`). Kill switch for
// crbug.com/415848455.
BASE_FEATURE(kFedCmOpaqueInitiatorOrigin, base::FEATURE_ENABLED_BY_DEFAULT);

// Enables the request permission UI with a container for the disclosure text
// in the FedCM modal permission dialog on desktop and the active mode bottom
// sheet on Android.
BASE_FEATURE(kFedCmPermissionUiWithContainer,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Enables the Match Case (Aa) toggle button in the Find-in-Page bar.
BASE_FEATURE(kFindInPageMatchCase, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kImportExportFlags,
#if BUILDFLAG(IS_ANDROID)
             base::FEATURE_DISABLED_BY_DEFAULT
#else
             base::FEATURE_ENABLED_BY_DEFAULT
#endif
);

BASE_FEATURE(kInfoBarQueuedCountPill, base::FEATURE_DISABLED_BY_DEFAULT);

// Enables jumping to the next/previous Find-in-Page match outside the current
// visible viewport via dedicated Find bar buttons or Alt+Enter.
BASE_FEATURE(kFindInPageSkipViewport, base::FEATURE_DISABLED_BY_DEFAULT);

// Kill switch for crbug.com/559656985. When enabled, the press-and-hold Esc
// timer also exits tab fullscreen (unless browser fullscreen is underneath)
// when it fires while Esc is locked via the Keyboard Lock API. When disabled,
// the timer only releases the keyboard lock and tab fullscreen exits on the
// next Esc key event. Has no effect unless
// kPressAndHoldEscToExitBrowserFullscreen is enabled.
// TODO(crbug.com/559656985): Remove once the fix has shipped to stable.
BASE_FEATURE(kKeyboardLockHeldEscExitsTabFullscreen,
             base::FEATURE_ENABLED_BY_DEFAULT);

#if BUILDFLAG(IS_LINUX)
// Gives browser windows of non-default profiles their own identity for the
// desktop environment: the X11 WM_CLASS res_name and the Wayland app_id are set
// to a per-profile desktop entry ID (e.g. "google-chrome-Profile_1"), so the
// shell can match the windows to a per-profile .desktop file and icon. The
// per-profile ID is only used when a desktop entry with that ID is installed,
// so windows never end up without a matching .desktop file.
BASE_FEATURE(kLinuxPerProfileAppId, base::FEATURE_DISABLED_BY_DEFAULT);
#endif

BASE_FEATURE(kTabStripDeclutter, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE_PARAM(bool,
                   kTabStripDeclutterActiveTabCloseHideEnabled,
                   &kTabStripDeclutter,
                   true);
BASE_FEATURE_PARAM(bool,
                   kTabStripDeclutterInactiveTabCloseHideEnabled,
                   &kTabStripDeclutter,
                   true);
BASE_FEATURE_PARAM(int,
                   kTabStripDeclutterMaxTabWidthForCloseHide,
                   &kTabStripDeclutter,
                   100);
BASE_FEATURE(kToolbarGlowUp, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE_PARAM(bool,
                   kToolbarGlowUpReloadEnabled,
                   &kToolbarGlowUp,
                   "reload",
                   true);
BASE_FEATURE_PARAM(bool,
                   kToolbarGlowUpBackForwardEnabled,
                   &kToolbarGlowUp,
                   "back-forward",
                   true);
BASE_FEATURE_PARAM(bool,
                   kToolbarGlowUpBookmarkEnabled,
                   &kToolbarGlowUp,
                   "bookmark",
                   true);
BASE_FEATURE(kMenuSimplification, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE_PARAM(bool,
                   kMenuSimplificationGlicSearchAboveSaveAndPrint,
                   &kMenuSimplification,
                   false);
BASE_FEATURE(kWebuiRefresh2026, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kAppMenuGlowUp, base::FEATURE_DISABLED_BY_DEFAULT);
// Enables the redesigned Settings 2026 refresh features and search UX.
BASE_FEATURE(kSettingsRefresh2026, base::FEATURE_DISABLED_BY_DEFAULT);
// Enables the new chrome://settings search: the native (C++) search backend
// and the search WebUI that consumes it. Only takes effect when
// kSettingsRefresh2026 is also enabled.
BASE_FEATURE(kSettingsSearch2026, base::FEATURE_DISABLED_BY_DEFAULT);
// Enables search in the app Chrome menu. Only takes effect when
// kAppMenuGlowUp is also enabled, since the search bar is part of the
// action-based app menu.
BASE_FEATURE(kChroMenuSearch, base::FEATURE_DISABLED_BY_DEFAULT);
// Enables the redesigned History page refresh features.
BASE_FEATURE(kHistoryPageRefresh, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE_PARAM(double,
                   kChroMenuSearchTitleWeight,
                   &kChroMenuSearch,
                   "title_weight",
                   1.00);
BASE_FEATURE_PARAM(double,
                   kChroMenuSearchSecondaryWeight,
                   &kChroMenuSearch,
                   "secondary_weight",
                   0.80);
BASE_FEATURE_PARAM(double,
                   kChroMenuSearchSynonymWeight,
                   &kChroMenuSearch,
                   "synonym_weight",
                   0.85);
BASE_FEATURE_PARAM(double,
                   kChroMenuSearchMinScore,
                   &kChroMenuSearch,
                   "min_score",
                   0.60);

bool IsTabStripDeclutterEnabled() {
  return base::FeatureList::IsEnabled(kDesktopGlowUp) ||
         base::FeatureList::IsEnabled(kTabStripDeclutter);
}

bool IsToolbarGlowUpEnabled() {
  return base::FeatureList::IsEnabled(kDesktopGlowUp) ||
         base::FeatureList::IsEnabled(kToolbarGlowUp);
}

bool IsToolbarGlowUpReloadEnabled() {
  return IsToolbarGlowUpEnabled() && kToolbarGlowUpReloadEnabled.Get();
}

bool IsToolbarGlowUpBackForwardEnabled() {
  return IsToolbarGlowUpEnabled() && kToolbarGlowUpBackForwardEnabled.Get();
}

bool IsToolbarGlowUpBookmarkEnabled() {
  return IsToolbarGlowUpEnabled() && kToolbarGlowUpBookmarkEnabled.Get();
}

bool IsMenuSimplificationEnabled() {
  return base::FeatureList::IsEnabled(kDesktopGlowUp) ||
         base::FeatureList::IsEnabled(kMenuSimplification);
}

bool IsWebuiRefresh2026Enabled() {
  return base::FeatureList::IsEnabled(kDesktopGlowUp) ||
         base::FeatureList::IsEnabled(kWebuiRefresh2026);
}

bool IsSettingsRefresh2026Enabled() {
  return (base::FeatureList::IsEnabled(kDesktopGlowUp) ||
          base::FeatureList::IsEnabled(kWebuiRefresh2026)) &&
         base::FeatureList::IsEnabled(kSettingsRefresh2026);
}

bool IsSettingsSearch2026Enabled() {
  return IsSettingsRefresh2026Enabled() &&
         base::FeatureList::IsEnabled(kSettingsSearch2026);
}

bool IsHistoryPageRefreshEnabled() {
  return (base::FeatureList::IsEnabled(kDesktopGlowUp) ||
          base::FeatureList::IsEnabled(kWebuiRefresh2026)) &&
         base::FeatureList::IsEnabled(kHistoryPageRefresh);
}

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
BASE_FEATURE(kDseIntegrity, base::FEATURE_ENABLED_BY_DEFAULT);

// Enables the dialog shown when user feedback is disabled.
BASE_FEATURE(kFeedbackDisabledDialog, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kLegacySearchIntegrityCheck, base::FEATURE_DISABLED_BY_DEFAULT);
#endif

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)

BASE_FEATURE(kExtensionsCollapseMainMenu, base::FEATURE_DISABLED_BY_DEFAULT);

// When enabled, newly installed extensions are pinned to the toolbar by
// default.
BASE_FEATURE(kExtensionsPinnedByDefault, base::FEATURE_ENABLED_BY_DEFAULT);

#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE)

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)
// Shows an infobar on PDFs offering to become the default PDF viewer if Chrome
// isn't the default already.
BASE_FEATURE(kPdfInfoBar, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kSeparateDefaultAndPinPrompt,
#if BUILDFLAG(IS_WIN)
             base::FEATURE_ENABLED_BY_DEFAULT
#else
             base::FEATURE_DISABLED_BY_DEFAULT
#endif  // BUILDFLAG(IS_WIN)
);
BASE_FEATURE_PARAM(int,
                   kSeparateDefaultAndPinPromptRandSeed,
                   &kSeparateDefaultAndPinPrompt,
                   "random_seed",
                   0);
BASE_FEATURE_PARAM(int,
                   kSeparateDefaultAndPinPromptPinMaxCount,
                   &kSeparateDefaultAndPinPrompt,
                   "pin_max_count",
                   10);
BASE_FEATURE_PARAM(int,
                   kSeparateDefaultAndPinPromptPinCooldownDays,
                   &kSeparateDefaultAndPinPrompt,
                   "pin_cooldown_days",
                   7);
BASE_FEATURE_PARAM(int,
                   kSeparateDefaultAndPinPromptDefaultMaxCount,
                   &kSeparateDefaultAndPinPrompt,
                   "default_max_count",
                   5);
BASE_FEATURE_PARAM(int,
                   kSeparateDefaultAndPinPromptDefaultCooldownDays,
                   &kSeparateDefaultAndPinPrompt,
                   "default_cooldown_days",
                   21);
BASE_FEATURE_PARAM(int,
                   kSeparateDefaultAndPinPromptMessageVersion,
                   &kSeparateDefaultAndPinPrompt,
                   "message_version",
                   0);
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)

// Preloads a WebContents with a Top Chrome WebUI on BrowserView initialization,
// so that it can be shown instantly at a later time when necessary.
BASE_FEATURE(kPreloadTopChromeWebUI, base::FEATURE_ENABLED_BY_DEFAULT);

// An experiment to reduce the number of navigations when preloading WebUIs.
BASE_FEATURE(kPreloadTopChromeWebUILessNavigations,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Hides the preloaded WebContents once its page is ready to show. A visible
// preload keeps the shared top-chrome renderer at foreground priority, so that
// renderer never backgrounds or purges memory while every WebUI is hidden.
BASE_FEATURE(kPreloadTopChromeWebUIHideWhenReady,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Enables exiting browser fullscreen (users putting the browser itself into the
// fullscreen mode via the browser UI or shortcuts) with press-and-hold Esc.
BASE_FEATURE(kPressAndHoldEscToExitBrowserFullscreen,
             base::FEATURE_ENABLED_BY_DEFAULT);

#if BUILDFLAG(IS_WIN)
// Enables the UI for Process Isolation in chrome://settings/system.
BASE_FEATURE(kProcessIsolationSettings, base::FEATURE_DISABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_WIN)

BASE_FEATURE(kLensOverlayVirtualFocusNavigation,
             base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kOmniboxEverywhereVirtualFocusNavigation,
             base::FEATURE_ENABLED_BY_DEFAULT);

// If enabled, use desktop widget to show the omnibox popup.
BASE_FEATURE(kOmniboxPopupDesktopWidget, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kWebuiBrowserVirtualFocusNavigation,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kSplitViewTabDraggingUpdates, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE_PARAM(base::TimeDelta,
                   kShowDropTargetForTabDelay,
                   &kSplitViewTabDraggingUpdates,
                   "show_drop_target_for_tab_delay",
                   base::Milliseconds(1000));

BASE_FEATURE(kSplitViewDragAndDropVelocity, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE_PARAM(base::TimeDelta,
                   kSplitViewDragAndDropMinDelay,
                   &kSplitViewDragAndDropVelocity,
                   "min_delay",
                   base::Milliseconds(1000));
BASE_FEATURE_PARAM(base::TimeDelta,
                   kSplitViewDragAndDropMaxDelay,
                   &kSplitViewDragAndDropVelocity,
                   "max_delay",
                   base::Milliseconds(1000));
BASE_FEATURE_PARAM(int,
                   kSplitViewDragAndDropMinDistanceThreshold,
                   &kSplitViewDragAndDropVelocity,
                   "min_distance_threshold",
                   20);
BASE_FEATURE_PARAM(int,
                   kSplitViewDragAndDropMaxDistanceThreshold,
                   &kSplitViewDragAndDropVelocity,
                   "max_distance_threshold",
                   20);

BASE_FEATURE(kTabCopyLinks, base::FEATURE_DISABLED_BY_DEFAULT);

// Enables collapsing a tab group programmatically during a drag.
BASE_FEATURE(kCollapseTabGroupDuringDrag, base::FEATURE_ENABLED_BY_DEFAULT);

#if !BUILDFLAG(IS_ANDROID)
BASE_FEATURE(kNewTabButtonContextMenu, base::FEATURE_ENABLED_BY_DEFAULT);
#endif  // !BUILDFLAG(IS_ANDROID)

// Enables preview images in tab-hover cards.
// https://crbug.com/41439486
BASE_FEATURE(kTabHoverCardImages,
#if BUILDFLAG(IS_MAC)
             base::FEATURE_DISABLED_BY_DEFAULT
#else
             base::FEATURE_ENABLED_BY_DEFAULT
#endif
);

BASE_FEATURE(kTabModalUsesDesktopWidget, base::FEATURE_DISABLED_BY_DEFAULT);

// Enables creating a web app window when tearing off a tab with a url
// controlled by a web app.
BASE_FEATURE(kTearOffWebAppTabOpensWebAppWindow,
             base::FEATURE_DISABLED_BY_DEFAULT);

#if !BUILDFLAG(IS_ANDROID)
BASE_FEATURE(kThreeButtonPasswordSaveDialog, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kPasswordSaveUpdateDropdownMenuExperiment,
             base::FEATURE_DISABLED_BY_DEFAULT);
#endif

// Enables the management notice in the NTP footer if the custom policies are
// set. This acts as a kill switch for "EnterpriseCustomLabelForBrowser" and
// "EnterpriseLogoUrlForBrowser".
BASE_FEATURE(kNTPFooterBadgingPolicies, base::FEATURE_ENABLED_BY_DEFAULT);

// Enables showing the EnterpriseCustomLabel` instead of the cloud policy
// manager in the managed disclaimer "Managed by..." in the profile and app
// menus.
BASE_FEATURE(kEnterpriseManagementDisclaimerUsesCustomLabel,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kManagedProfileRequiredInterstitial,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kMigrateManagementPageToWebUIOnMobile,
             base::FEATURE_ENABLED_BY_DEFAULT);

#if BUILDFLAG(IS_MAC)
BASE_FEATURE(kViewsJSAppModalDialog, base::FEATURE_DISABLED_BY_DEFAULT);
#endif

#if BUILDFLAG(IS_MAC)
BASE_FEATURE(kMacDeferInputContextUntilFirstPaint,
             base::FEATURE_DISABLED_BY_DEFAULT);
#endif

BASE_FEATURE(kPageSpecificDataDialogRelatedInstalledAppsSection,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kLensOverlayHomeworkPageActionFocusOptimization,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kPageActionAnchoredMessageEasyDismiss,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kPageActionAnchoredMessageActiveTabOnly,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kAiModePageActionOptimization, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kPageActionsFocusChangeOptimizations,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kPageActionsPrioritySelector, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kPageActionsPrioritySelectorProductMessagingController,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kPageActionsElevatedToolbar, base::FEATURE_DISABLED_BY_DEFAULT);

bool IsPageActionsElevatedToolbarEnabled() {
  return base::FeatureList::IsEnabled(kPageActionsElevatedToolbar);
}

BASE_FEATURE(kByDateHistoryInSidePanel, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kTabsFromOtherDevicesSidePanel, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kNonMilestoneUpdateToast, base::FEATURE_ENABLED_BY_DEFAULT);

#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX)
BASE_FEATURE(kRespectShouldTriggerSessionRestoreOnDesktop,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kSessionRestoreInfobar, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE_PARAM(bool,
                   kSetDefaultToContinueSession,
                   &kSessionRestoreInfobar,
                   "continue_session",
                   false);
#endif

#if !BUILDFLAG(IS_ANDROID)

BASE_FEATURE(kWebUIAvatarButton, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kWebUIMediaButton, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kWebUIGlicButton, base::FEATURE_DISABLED_BY_DEFAULT);

bool IsWebUIReloadButtonEnabled() {
  return base::FeatureList::IsEnabled(features::kInitialWebUI) &&
         (base::FeatureList::IsEnabled(features::kWebUIToolbar) ||
          base::FeatureList::IsEnabled(features::kWebUIReloadButton));
}

bool IsWebUIHomeButtonEnabled() {
  return base::FeatureList::IsEnabled(features::kInitialWebUI) &&
         (base::FeatureList::IsEnabled(features::kWebUIToolbar) ||
          base::FeatureList::IsEnabled(features::kWebUIHomeButton));
}

bool IsWebUIBatterySaverButtonEnabled() {
  return base::FeatureList::IsEnabled(features::kInitialWebUI) &&
         (base::FeatureList::IsEnabled(features::kWebUIToolbar) ||
          base::FeatureList::IsEnabled(features::kWebUIBatterySaverButton));
}

bool IsWebUIAppMenuButtonEnabled() {
  return base::FeatureList::IsEnabled(features::kInitialWebUI) &&
         (base::FeatureList::IsEnabled(features::kWebUIToolbar) ||
          base::FeatureList::IsEnabled(features::kWebUIAppMenuButton));
}

bool IsWebUIBackForwardButtonEnabled() {
  return base::FeatureList::IsEnabled(features::kInitialWebUI) &&
         (base::FeatureList::IsEnabled(features::kWebUIToolbar) ||
          base::FeatureList::IsEnabled(features::kWebUIBackForwardButton));
}

bool IsWebUIPinnedToolbarActionsEnabled() {
  return base::FeatureList::IsEnabled(features::kInitialWebUI) &&
         (base::FeatureList::IsEnabled(features::kWebUIToolbar) ||
          base::FeatureList::IsEnabled(features::kWebUIPinnedToolbarActions));
}

bool IsWebUIExtensionsContainerEnabled() {
  return base::FeatureList::IsEnabled(features::kInitialWebUI) &&
         (base::FeatureList::IsEnabled(features::kWebUIToolbar) ||
          base::FeatureList::IsEnabled(features::kWebUIExtensionsContainer));
}

bool IsWebUISplitTabsButtonEnabled() {
  return base::FeatureList::IsEnabled(features::kInitialWebUI) &&
         (base::FeatureList::IsEnabled(features::kWebUIToolbar) ||
          base::FeatureList::IsEnabled(features::kWebUISplitTabsButton));
}

bool IsWebUIAvatarButtonEnabled() {
  return base::FeatureList::IsEnabled(features::kInitialWebUI) &&
         (base::FeatureList::IsEnabled(features::kWebUIToolbar) ||
          base::FeatureList::IsEnabled(features::kWebUIAvatarButton));
}

bool IsWebUIMediaButtonEnabled() {
  return base::FeatureList::IsEnabled(features::kInitialWebUI) &&
         (base::FeatureList::IsEnabled(features::kWebUIToolbar) ||
          base::FeatureList::IsEnabled(features::kWebUIMediaButton));
}

bool IsWebUIGlicButtonEnabled() {
  return base::FeatureList::IsEnabled(features::kInitialWebUI) &&
         (base::FeatureList::IsEnabled(features::kWebUIToolbar) ||
          base::FeatureList::IsEnabled(features::kWebUIGlicButton));
}

bool IsWebUIPerformanceInterventionButtonEnabled() {
  return base::FeatureList::IsEnabled(features::kInitialWebUI) &&
         (base::FeatureList::IsEnabled(features::kWebUIToolbar) ||
          base::FeatureList::IsEnabled(
              features::kWebUIPerformanceInterventionButton));
}

bool IsWebUILocationBarEnabled() {
  return base::FeatureList::IsEnabled(features::kInitialWebUI) &&
         (base::FeatureList::IsEnabled(features::kWebUIToolbar) ||
          base::FeatureList::IsEnabled(features::kWebUILocationBar));
}

bool IsWebUIToolbarEnabled() {
  // Checking features::kInitialWebUI first is a minor optimization, since all
  // other methods return false if it is disabled.
  return base::FeatureList::IsEnabled(features::kInitialWebUI) &&
         (IsWebUIReloadButtonEnabled() || IsWebUISplitTabsButtonEnabled() ||
          IsWebUIHomeButtonEnabled() || IsWebUILocationBarEnabled() ||
          IsWebUIBackForwardButtonEnabled() ||
          IsWebUIPinnedToolbarActionsEnabled() ||
          IsWebUIExtensionsContainerEnabled() || IsWebUIAvatarButtonEnabled() ||
          IsWebUIMediaButtonEnabled() || IsWebUIAppMenuButtonEnabled() ||
          IsWebUIBatterySaverButtonEnabled() ||
          IsWebUIPerformanceInterventionButtonEnabled() ||
          IsWebUIGlicButtonEnabled());
}

bool IsWebUIToolbarFullyEnabled() {
  // The first block is an optimization, and is not needed for correctness.
  return (base::FeatureList::IsEnabled(features::kWebUIToolbar) &&
          base::FeatureList::IsEnabled(features::kInitialWebUI)) ||
         (IsWebUIReloadButtonEnabled() && IsWebUISplitTabsButtonEnabled() &&
          IsWebUIHomeButtonEnabled() && IsWebUILocationBarEnabled() &&
          IsWebUIBackForwardButtonEnabled() &&
          IsWebUIPinnedToolbarActionsEnabled() &&
          IsWebUIExtensionsContainerEnabled() && IsWebUIAvatarButtonEnabled() &&
          IsWebUIMediaButtonEnabled() && IsWebUIAppMenuButtonEnabled() &&
          IsWebUIBatterySaverButtonEnabled() &&
          IsWebUIPerformanceInterventionButtonEnabled() &&
          IsWebUIGlicButtonEnabled());
}
#endif  // !BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_ANDROID)
BASE_FEATURE(kAndroidAnimatedProgressBarInBrowser,
             base::FEATURE_DISABLED_BY_DEFAULT);

bool IsAndroidAnimatedProgressBarInBrowserEnabled() {
  return base::FeatureList::IsEnabled(
      features::kAndroidAnimatedProgressBarInBrowser);
}
#endif  // BUILDFLAG(IS_ANDROID)

// Note: This feature is meant for prototyping and takes shortcuts that mean it
// cannot be put into production in its current state. Do not enable.
// crbug.com/502801064
BASE_FEATURE(kAiOverlayDialog, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kAiOverlayDialogDev, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE_PARAM(std::string,
                   kAiOverlayDialogApiKey,
                   &kAiOverlayDialog,
                   "api_key",
                   "");
BASE_FEATURE_PARAM(std::string,
                   kAiOverlayDialogMockJsonPath,
                   &kAiOverlayDialog,
                   "mock_json_path",
                   "");
BASE_FEATURE_PARAM(bool,
                   kAiOverlayDialogUseMes,
                   &kAiOverlayDialog,
                   "use_mes",
                   false);
BASE_FEATURE_PARAM(bool,
                   kAiOverlayDialogPageTools,
                   &kAiOverlayDialog,
                   "enable_page_tools",
                   true);
BASE_FEATURE_PARAM(bool,
                   kAiOverlayDialogNext,
                   &kAiOverlayDialog,
                   "enable_next",
                   false);
BASE_FEATURE(kAiOverlayDisableNavigationContext,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kTabGroupsFocusing, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE_PARAM(bool, kTabGroupsFocusFreezing, &kTabGroupsFocusing, true);

BASE_FEATURE_PARAM(int, kTabGroupsFocusingIphMinTabs, &kTabGroupsFocusing, 10);

BASE_FEATURE_PARAM(base::TimeDelta,
                   kTabGroupsFocusingIphPromoDelay,
                   &kTabGroupsFocusing,
                   base::Seconds(3));

BASE_FEATURE_PARAM(base::TimeDelta,
                   kTabGroupsUnfocusingIphPromoDelay,
                   &kTabGroupsFocusing,
                   base::Seconds(3));

bool IsTabGroupsFocusFreezingEnabled() {
  return base::FeatureList::IsEnabled(kTabGroupsFocusing) &&
         kTabGroupsFocusFreezing.Get();
}

BASE_FEATURE(kNonGroupFocus, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE_PARAM(int, kNonGroupFocusIphMinTabs, &kNonGroupFocus, 3);

BASE_FEATURE(kOmniboxResizingPrioritization, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kToolbarAppMenuLabelResizing, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kToolbarProfileChipResizing, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kToolbarGlicButtonResizing, base::FEATURE_ENABLED_BY_DEFAULT);

// When enabled, UnloadController dispatches ClosePage() unload events across
// pending tabs in parallel rather than serially waiting on each IPC.
// TODO(crbug.com/586491737): Remove the serial path once
// kParallelUnloadDispatch launches.
BASE_FEATURE(kParallelUnloadDispatch, base::FEATURE_DISABLED_BY_DEFAULT);

// Maximum number of concurrent in-flight ClosePage() unload requests per
// browser window when kParallelUnloadDispatch is enabled (so batched shutdown
// across W windows allows up to W * cap in flight). At most one tab per
// renderer process is in flight regardless of this cap. 0 means unlimited.
BASE_FEATURE_PARAM(size_t,
                   kParallelUnloadMaxInFlight,
                   &kParallelUnloadDispatch,
                   8);

BASE_FEATURE(kOSCryptAsyncAvailabilityInfoBar,
#if BUILDFLAG(IS_MAC)
             base::FEATURE_ENABLED_BY_DEFAULT
#else
             base::FEATURE_DISABLED_BY_DEFAULT
#endif
);

// Defer layout passes on BrowserView while the main browser window is still
// invisible during early startup. Asynchronous startup components (like the
// WebUI Toolbar) trigger multiple redundant layouts via Mojo updates while
// loading, which blocks the UI thread. Deferring and consolidating these
// layouts until the window is shown saves significant CPU cycles.
BASE_FEATURE(kDeferLayoutDuringBrowserStartup,
             base::FEATURE_DISABLED_BY_DEFAULT);

}  // namespace features
