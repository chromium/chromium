// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/app_menu/action_app_menu_metrics.h"

#include "base/auto_reset.h"
#include "base/metrics/histogram_functions.h"
#include "base/metrics/histogram_macros.h"
#include "base/metrics/user_metrics.h"
#include "base/metrics/user_metrics_action.h"
#include "base/strings/strcat.h"
#include "build/branding_buildflags.h"
#include "build/build_config.h"
#include "chrome/browser/ui/actions/chrome_action_id.h"
#include "chrome/browser/ui/tabs/saved_tab_groups/saved_tab_group_metrics.h"
#include "chrome/browser/ui/toolbar/app_menu_model.h"
#include "ui/actions/actions.h"

namespace {

constexpr char kMenuActionHistogram[] = "WrenchMenu.MenuAction";
constexpr char kMenuHeightPercentageHistogram[] =
    "WrenchMenu.MenuHeightPercentage";
constexpr char kSearchSelectedActionHistogram[] =
    "WrenchMenu.Search.SelectedAction";
constexpr char kSearchTimeToActionHistogram[] =
    "WrenchMenu.Search.TimeToAction";
constexpr char kSearchTimeFromFirstKeystrokeToActionHistogram[] =
    "WrenchMenu.Search.TimeFromFirstKeystrokeToAction";
constexpr char kTimeToActionHistogram[] = "WrenchMenu.TimeToAction";
constexpr char kTimeToActionPrefix[] = "WrenchMenu.TimeToAction.";

void LogMenuActionHistogram(AppMenuAction action_id) {
  UMA_HISTOGRAM_ENUMERATION(kMenuActionHistogram, action_id, LIMIT_MENU_ACTION);
}

}  // namespace

ActionAppMenuMetrics::ActionAppMenuMetrics() = default;

ActionAppMenuMetrics::~ActionAppMenuMetrics() = default;

void ActionAppMenuMetrics::OnMenuOpened() {
  menu_opened_timer_ = base::ElapsedTimer();
  first_search_input_timer_.reset();
  uma_action_recorded_ = false;
  logged_search_time_to_action_ = false;
  base::RecordAction(base::UserMetricsAction("ShowAppMenu"));
  LogMenuActionHistogram(MENU_ACTION_MENU_OPENED);
}

void ActionAppMenuMetrics::OnSearchInput() {
  if (!first_search_input_timer_.has_value()) {
    first_search_input_timer_.emplace();
  }
}

void ActionAppMenuMetrics::OnWillShowSubMenu(actions::BaseAction* base_action) {
  if (!base_action) {
    return;
  }

  std::optional<actions::ActionId> action_id =
      base_action->GetActionItem()->GetActionId();
  if (action_id == kActionSavedTabGroupsSubmenu) {
    base::UmaHistogramMediumTimes(
        base::StrCat({kTimeToActionPrefix, "ShowSavedTabGroups"}),
        menu_opened_timer_.Elapsed());
    LogMenuActionHistogram(MENU_ACTION_SHOW_SAVED_TAB_GROUPS);
  } else if (action_id == kActionSkillsAndExtensionsSubmenu) {
    base::UmaHistogramMediumTimes(
        base::StrCat({kTimeToActionPrefix, "ShowSkillsAndExtensions"}),
        menu_opened_timer_.Elapsed());
    LogMenuActionHistogram(MENU_ACTION_SHOW_SKILLS_AND_EXTENSIONS);
  } else if (action_id == kActionOtherDeviceTabsSubmenu) {
    LogMenuActionHistogram(MENU_ACTION_SHOW_OTHER_DEVICE_TABS);
  } else if (base_action->GetParent() &&
             base_action->GetParent()->GetActionItem()->GetActionId() ==
                 kActionSavedTabGroupsSubmenu) {
    tab_groups::saved_tab_groups::metrics::RecordTabGroupContextMenuAccessed(
        tab_groups::saved_tab_groups::metrics::
            SavedTabGroupOpenedSubmenuDesktop::kAppMenu);
  }
}

void ActionAppMenuMetrics::LogMenuAction(actions::BaseAction* base_action,
                                         ActionSource source) {
  actions::ActionItem* action_ptr = base_action->GetActionItem();
  CHECK(action_ptr);

  if (source == ActionSource::kSearchResult) {
    RecordSearchTimeToAction();
  }

  if (action_ptr->GetActionId().has_value()) {
    base::AutoReset<bool> record_selected(
        &record_search_selected_action_, source == ActionSource::kSearchResult);
    LogMenuActionWithId(action_ptr->GetActionId().value());
    return;
  }

  auto try_log_from_ancestors = [this](actions::BaseAction* start) {
    for (actions::BaseAction* parent = start->GetParent(); parent;
         parent = parent->GetParent()) {
      std::optional<actions::ActionId> parent_id =
          parent->GetActionItem()->GetActionId();
      if (parent_id == kActionBookmarksSubmenu) {
        RecordAction(MENU_ACTION_BOOKMARK_OPEN, "OpenBookmark");
        return true;
      }
      if (parent_id == kActionRecentTabsSubmenu) {
        LogMenuActionWithId(kActionOpenRecentTab);
        return true;
      }
      if (parent_id == kActionOtherDeviceTabsSubmenu) {
        LogMenuActionWithId(kActionOpenOtherDeviceTab);
        return true;
      }
      if (parent_id == kActionSendTabToSelf) {
        LogMenuActionWithId(kActionSendTabToSelf);
        return true;
      }
      if (parent_id == kActionProfileSubmenu) {
        RecordAction(MENU_ACTION_SWITCH_TO_ANOTHER_PROFILE,
                     "SwitchToAnotherProfile");
        return true;
      }
      if (parent_id == kActionSavedTabGroupsSubmenu) {
        base::RecordAction(base::UserMetricsAction(
            "TabGroups_SavedTabGroups_OpenedFromAppMenu"));
        RecordTimeToAction();
        return true;
      }
    }
    return false;
  };

  // Search results wrap menu items in an IndirectActionItem under an ephemeral
  // search container, so fall back to the underlying ActionItem's ancestors.
  if (!try_log_from_ancestors(base_action) && base_action != action_ptr) {
    try_log_from_ancestors(action_ptr);
  }
}

void ActionAppMenuMetrics::LogSettingsSearch() {
  RecordAction(MENU_ACTION_SEARCH_IN_SETTINGS, "SearchInSettings");
}

void ActionAppMenuMetrics::RecordMenuHeightPercentage(int menu_height,
                                                      int screen_height) {
  if (screen_height <= 0 || menu_height <= 0) {
    return;
  }
  const int percentage = menu_height * 100 / screen_height;
  base::UmaHistogramPercentage(kMenuHeightPercentageHistogram, percentage);
}

void ActionAppMenuMetrics::SetTimerForTesting(base::ElapsedTimer timer) {
  menu_opened_timer_ = std::move(timer);
}

void ActionAppMenuMetrics::RecordMenuActionHistogram(int action_id) {
  const auto menu_action = static_cast<AppMenuAction>(action_id);
  LogMenuActionHistogram(menu_action);
  if (record_search_selected_action_) {
    UMA_HISTOGRAM_ENUMERATION(kSearchSelectedActionHistogram, menu_action,
                              LIMIT_MENU_ACTION);
  }
}

void ActionAppMenuMetrics::RecordAction(
    int action_id,
    std::string_view time_to_action_suffix) {
  CHECK(!time_to_action_suffix.empty());
  if (!uma_action_recorded_) {
    base::UmaHistogramMediumTimes(
        base::StrCat({kTimeToActionPrefix, time_to_action_suffix}),
        menu_opened_timer_.Elapsed());
    RecordTimeToAction();
  }
  RecordMenuActionHistogram(action_id);
}

void ActionAppMenuMetrics::RecordTimeToAction() {
  if (!uma_action_recorded_) {
    base::UmaHistogramMediumTimes(kTimeToActionHistogram,
                                  menu_opened_timer_.Elapsed());
    uma_action_recorded_ = true;
  }
}

void ActionAppMenuMetrics::RecordSearchTimeToAction() {
  if (logged_search_time_to_action_) {
    return;
  }
  base::UmaHistogramMediumTimes(kSearchTimeToActionHistogram,
                                menu_opened_timer_.Elapsed());
  if (first_search_input_timer_.has_value()) {
    base::UmaHistogramMediumTimes(
        kSearchTimeFromFirstKeystrokeToActionHistogram,
        first_search_input_timer_->Elapsed());
  }
  logged_search_time_to_action_ = true;
}

void ActionAppMenuMetrics::LogMenuActionWithId(actions::ActionId action_id) {
  switch (action_id) {
    case kActionNewTab:
      RecordAction(MENU_ACTION_NEW_TAB, "NewTab");
      break;
    case kActionNewWindow:
      RecordAction(MENU_ACTION_NEW_WINDOW, "NewWindow");
      break;
    case kActionNewIncognitoWindow:
      RecordAction(MENU_ACTION_NEW_INCOGNITO_WINDOW, "NewIncognitoWindow");
      break;

    // Bookmarks sub menu.
    case kActionShowBookmarkBar:
      RecordAction(MENU_ACTION_SHOW_BOOKMARK_BAR, "ShowBookmarkBar");
      break;
    case kActionSidePanelShowBookmarks:
      RecordAction(MENU_ACTION_SHOW_BOOKMARK_SIDE_PANEL,
                   "ShowBookmarkSidePanel");
      break;
    case kActionShowBookmarkManager:
      RecordAction(MENU_ACTION_SHOW_BOOKMARK_MANAGER, "ShowBookmarkMgr");
      break;
    case kActionImportSettings:
      RecordAction(MENU_ACTION_IMPORT_SETTINGS, "ImportSettings");
      break;
    case kActionBookmarkThisTab:
      RecordAction(MENU_ACTION_BOOKMARK_THIS_TAB, "BookmarkPage");
      break;
    case kActionBookmarkAllTabs:
      RecordAction(MENU_ACTION_BOOKMARK_ALL_TABS, "BookmarkAllTabs");
      break;

    // Lens overlay.
    case kActionShowLensOverlayFromAppMenu:
      RecordAction(MENU_ACTION_SHOW_LENS_OVERLAY, "ShowLensOverlay");
      break;
    case kActionAskGoogleAboutThisPageFromAppMenu:
      RecordAction(MENU_ACTION_ASK_GOOGLE_ABOUT_THIS_PAGE,
                   "AskGoogleAboutThisPage");
      break;

    // Extensions menu.
    case kActionExtensionsSubmenuManageExtensions:
      RecordAction(MENU_ACTION_MANAGE_EXTENSIONS, "ManageExtensions");
      break;
    case kActionExtensionsSubmenuVisitChromeWebStore:
      RecordAction(MENU_ACTION_VISIT_CHROME_WEB_STORE, "VisitChromeWebStore");
      break;
    case kActionFindExtensions:
      RecordAction(MENU_ACTION_FIND_EXTENSIONS, "FindExtensions");
      break;

    // Recent tabs menu.
    case kActionRestoreTab:
      RecordAction(MENU_ACTION_RESTORE_TAB, "RestoreTab");
      break;
    case kActionOpenRecentTab:
      RecordAction(MENU_ACTION_RECENT_TAB, "OpenRecentTab");
      break;
    case kActionOpenOtherDeviceTab:
      RecordAction(MENU_ACTION_OTHER_DEVICE_TAB, "OpenOtherDeviceTab");
      break;
    case kActionOtherDeviceTabsSyncHistory:
      RecordAction(MENU_ACTION_OTHER_DEVICE_TABS_SYNC_HISTORY,
                   "OtherDeviceTabsSyncHistory");
      break;
    case kActionOtherDeviceTabsManageVisibility:
      RecordAction(MENU_ACTION_OTHER_DEVICE_TABS_MANAGE_VISIBILITY,
                   "OtherDeviceTabsManageVisibility");
      break;
    case kActionOtherDeviceTabsSignInOnPhone:
      RecordAction(MENU_ACTION_OTHER_DEVICE_TABS_SIGN_IN_ON_PHONE,
                   "OtherDeviceTabsSignInOnPhone");
      break;
    case kActionRecentTabsSeeDeviceTabs:
      RecordAction(MENU_ACTION_RECENT_TABS_SEE_DEVICE_TABS, "SeeDeviceTabs");
      break;

    case kActionFind:
      RecordAction(MENU_ACTION_FIND, "Find");
      break;
    case kActionPrint:
      RecordAction(MENU_ACTION_PRINT, "Print");
      break;
    case kActionOpenGlic:
      RecordAction(MENU_ACTION_OPEN_GLIC, "OpenGlic");
      break;
    case kActionShowTtcMenu:
      RecordAction(MENU_ACTION_TTC_APP_MENU, "TtcAppMenu");
      break;
    case kActionShowTranslate:
      RecordAction(MENU_ACTION_SHOW_TRANSLATE, "ShowTranslate");
      break;

    // Edit menu.
    case actions::kActionCut:
      RecordAction(MENU_ACTION_CUT, "Cut");
      break;
    case actions::kActionCopy:
      RecordAction(MENU_ACTION_COPY, "Copy");
      break;
    case actions::kActionPaste:
      RecordAction(MENU_ACTION_PASTE, "Paste");
      break;

    // Save and share menu.
    case kActionSavePage:
      RecordAction(MENU_ACTION_SAVE_PAGE, "SavePage");
      break;
    case kActionInstallPwa:
      RecordAction(MENU_ACTION_INSTALL_PWA, "InstallPwa");
      break;
    case kActionOpenInPwaWindow:
      RecordAction(MENU_ACTION_OPEN_IN_PWA_WINDOW, "OpenInPwaWindow");
      break;
    case kActionCreateShortcut:
      RecordAction(MENU_ACTION_CREATE_HOSTED_APP, "CreateHostedApp");
      break;
    case kActionCopyUrl:
      RecordAction(MENU_ACTION_COPY_URL, "CopyUrl");
      break;
    case kActionSendTabToSelf:
      RecordAction(MENU_ACTION_SEND_TO_DEVICES, "SendToDevices");
      break;
    case kActionQrCodeGenerator:
      RecordAction(MENU_ACTION_CREATE_QR_CODE, "CreateQrCode");
      break;
    case kActionRouteMedia:
      RecordAction(MENU_ACTION_CAST, "Cast");
      break;

    // Tools menu.
    case kActionManageExtensions:
      RecordAction(MENU_ACTION_MANAGE_EXTENSIONS, "ManageExtensions");
      break;
    case kActionTaskManager:
    case kActionTaskManagerAppMenu:
      RecordAction(MENU_ACTION_TASK_MANAGER, "TaskManager");
      break;
    case kActionClearBrowsingData:
      RecordAction(MENU_ACTION_CLEAR_BROWSING_DATA, "ClearBrowsingData");
      break;
    case kActionViewSource:
      RecordAction(MENU_ACTION_VIEW_SOURCE, "ViewSource");
      break;
    case kActionDevTools:
      RecordAction(MENU_ACTION_DEV_TOOLS, "DevTools");
      break;
    case kActionDevToolsConsole:
      RecordAction(MENU_ACTION_DEV_TOOLS_CONSOLE, "DevToolsConsole");
      break;
    case kActionDevToolsDevices:
      RecordAction(MENU_ACTION_DEV_TOOLS_DEVICES, "DevToolsDevices");
      break;
    case kActionProfilingEnabled:
      RecordAction(MENU_ACTION_PROFILING_ENABLED, "ProfilingEnabled");
      break;
    case kActionShowChromeLabs:
      RecordAction(MENU_ACTION_SHOW_CHROME_LABS, "ShowChromeLabs");
      break;
    case kActionSidePanelShowHistoryCluster:
      RecordAction(MENU_ACTION_SHOW_HISTORY_CLUSTER_SIDE_PANEL,
                   "ShowHistoryClustersSidePanel");
      break;
    case kActionShowReadingModeSidePanel:
      RecordAction(MENU_ACTION_SHOW_READING_MODE_SIDE_PANEL,
                   "ShowReadingModeSidePanel");
      break;
    case kActionSidePanelShowCustomizeChrome:
      RecordAction(MENU_ACTION_SHOW_CUSTOMIZE_CHROME_SIDE_PANEL,
                   "ShowCustomizeChromeSidePanel");
      break;

    // Zoom menu: ZoomMinus and ZoomPlus keep the menu open, so only log
    // MENU_ACTION_ZOOM_* if no action has been recorded yet.
    case kActionZoomMinus:
      if (!uma_action_recorded_) {
        RecordAction(MENU_ACTION_ZOOM_MINUS, "ZoomMinus");
      }
      break;
    case kActionZoomPlus:
      if (!uma_action_recorded_) {
        RecordAction(MENU_ACTION_ZOOM_PLUS, "ZoomPlus");
      }
      break;
    case kActionFullscreen:
      base::RecordAction(
          base::UserMetricsAction("EnterFullScreenWithWrenchMenu"));
      RecordAction(MENU_ACTION_FULLSCREEN, "EnterFullScreen");
      break;

    case kActionShowHistory:
      RecordAction(MENU_ACTION_SHOW_HISTORY, "ShowHistory");
      break;
    case kActionShowDownloadsPage:
      RecordAction(MENU_ACTION_SHOW_DOWNLOADS, "ShowDownloads");
      break;
    case kActionOptions:
      RecordAction(MENU_ACTION_OPTIONS, "Settings");
      break;
    case kActionAbout:
      RecordAction(MENU_ACTION_ABOUT, "About");
      break;

    // Help menu.
    case kActionHelpPageViaMenu:
      base::RecordAction(base::UserMetricsAction("ShowHelpTabViaWrenchMenu"));
      RecordAction(MENU_ACTION_HELP_PAGE_VIA_MENU, "HelpPage");
      break;
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
    case kActionShowBetaForum:
      RecordAction(MENU_ACTION_BETA_FORUM, "BetaForum");
      break;
    case kActionFeedback:
      RecordAction(MENU_ACTION_FEEDBACK, "Feedback");
      break;
    case kActionChromeTips:
      RecordAction(MENU_ACTION_CHROME_TIPS, "ChromeTips");
      break;
    case kActionChromeWhatsNew:
      RecordAction(MENU_ACTION_CHROME_WHATS_NEW, "ChromeWhatsNew");
      break;
#endif

    case kActionToggleRequestTabletSite:
      RecordAction(MENU_ACTION_TOGGLE_REQUEST_TABLET_SITE, "RequestTabletSite");
      break;
    case kActionExit:
      RecordAction(MENU_ACTION_EXIT, "Exit");
      break;

    // Hosted App menu.
    case kActionOpenInChrome:
      RecordAction(MENU_ACTION_OPEN_IN_CHROME, "OpenInChrome");
      break;
    case kActionWebAppMenuAppInfo:
      RecordAction(MENU_ACTION_APP_INFO, "AppInfo");
      break;
    case kActionUninstallWebApp:
      RecordMenuActionHistogram(MENU_ACTION_UNINSTALL_APP);
      break;
    case kActionWebAppUpgradeDialog:
      RecordAction(MENU_ACTION_TRIGGER_APP_UPDATE_DIALOG,
                   "WebAppMenuReloadOrMigrate");
      break;
    case kActionWebAppShowExtensions:
      RecordTimeToAction();
      break;
    case kActionViewPasswords:
      RecordAction(MENU_ACTION_PASSWORD_MANAGER, "PasswordManager");
      break;

      // Profile submenu.
#if !BUILDFLAG(IS_CHROMEOS)
    case kActionCustomizeChrome:
      RecordAction(MENU_ACTION_CUSTOMIZE_CHROME, "CustomizeChrome");
      break;
    case kActionCloseProfile:
      RecordAction(MENU_ACTION_CLOSE_PROFILE, "CloseProfile");
      break;
    case kActionManageGoogleAccount:
      RecordAction(MENU_ACTION_MANAGE_GOOGLE_ACCOUNT, "ManageGoogleAccount");
      break;
    case kActionShowSyncSettings:
      RecordAction(MENU_SHOW_SYNC_SETTINGS, "ShowSyncSettings");
      break;
    case kActionShowSignin:
      RecordAction(MENU_SHOW_SIGNIN, "ShowSignin");
      break;
    case kActionTurnOnSync:
      RecordAction(MENU_TURN_ON_SYNC, "ShowTurnOnSync");
      break;
    case kActionShowSigninWhenPaused:
      RecordAction(MENU_SHOW_SIGNIN_WHEN_PAUSED, "ShowSigninWhenPaused");
      break;
    case kActionShowPasskeyUnlock:
      RecordAction(MENU_ACTION_SHOW_PASSKEY_UNLOCK, "ShowPasskeyUnlock");
      break;
    case kActionOpenGuestProfile:
      RecordAction(MENU_ACTION_OPEN_GUEST_PROFILE, "OpenGuestProfile");
      break;
    case kActionAddNewProfile:
      RecordAction(MENU_ACTION_ADD_NEW_PROFILE, "AddNewProfile");
      break;
    case kActionManageChromeProfiles:
      RecordAction(MENU_ACTION_MANAGE_CHROME_PROFILES, "ManageChromeProfiles");
      break;
#endif

    // Reading list submenu.
    case kActionReadingListMenuAddTab:
      RecordAction(MENU_ACTION_READING_LIST_ADD_TAB, "ReadingListAddTab");
      break;
    case kActionSidePanelShowReadingList:
      RecordAction(MENU_ACTION_READING_LIST_SHOW_UI, "ReadingListShowUi");
      break;

    // Password autofill submenu.
    case kActionShowPasswordManager:
      RecordAction(MENU_ACTION_SHOW_PASSWORD_MANAGER, "ShowPasswordManager");
      break;
    case kActionShowPaymentMethods:
      RecordAction(MENU_ACTION_SHOW_PAYMENT_METHODS, "ShowPaymentMethods");
      break;
    case kActionShowContactInfo:
      RecordAction(MENU_ACTION_SHOW_CONTACT_INFO, "ShowContactInfo");
      break;
    case kActionShowIdentityDocs:
      RecordAction(MENU_ACTION_SHOW_IDENTITY_DOCS, "ShowIdentityDocs");
      break;
    case kActionShowTravel:
      RecordAction(MENU_ACTION_SHOW_TRAVEL, "ShowTravel");
      break;
    case kActionShowOffersAndLoyaltyCards:
      RecordAction(MENU_ACTION_SHOW_OFFERS_AND_LOYALTY_CARDS,
                   "ShowOffersAndLoyaltyCards");
      break;

    case kActionPerformance:
      RecordAction(MENU_ACTION_SHOW_PERFORMANCE_SETTINGS,
                   "ShowPerformanceSettings");
      break;
    case kActionSetBrowserAsDefault:
      RecordAction(MENU_ACTION_SET_BROWSER_AS_DEFAULT, "SetBrowserAsDefault");
      break;
    case kActionScheduledRestartDialog:
      RecordAction(MENU_ACTION_SCHEDULED_RESTART_DIALOG,
                   "ScheduledRestartDialog");
      break;
    case kActionSafetyHubShowPasswordCheckup:
      RecordAction(MENU_ACTION_SAFETY_HUB_SHOW_PASSWORD_CHECKUP,
                   "SafetyHubNotificationPasswordCheck");
      break;
    case kActionOpenSafetyHub:
      RecordAction(MENU_ACTION_SHOW_SAFETY_HUB,
                   "SafetyHubNotificationOpenSafetyHub");
      break;
    case kActionSafetyHubManageExtensions:
      RecordAction(MENU_ACTION_SAFETY_HUB_MANAGE_EXTENSIONS,
                   "SafetyHubNotificationManageExtensions");
      break;

    case kActionUpgradeDialog:
      RecordAction(MENU_ACTION_UPGRADE_DIALOG, "UpgradeDialog");
      break;

    case kActionNewIsolatedWindow:
      RecordAction(MENU_ACTION_NEW_ISOLATED_WINDOW, "NewIsolatedWindow");
      break;

    // Saved tab groups submenu.
    case kActionCreateNewTabGroup:
      base::RecordAction(base::UserMetricsAction(
          "TabGroups_SavedTabGroups_"
          "CreateNewGroupTriggeredFromTabGroupsAppMenu"));
      RecordAction(MENU_ACTION_CREATE_NEW_TAB_GROUP, "CreateNewTabGroup");
      break;

    case kActionTabGroupDelete:
      base::RecordAction(base::UserMetricsAction(
          "TabGroups_SavedTabGroups_OpenedFromAppMenu"));
      RecordAction(MENU_ACTION_SAVED_TAB_GROUP_DELETE, "SavedTabGroupDelete");
      break;
    case kActionTabGroupOpenInBrowser:
      base::RecordAction(base::UserMetricsAction(
          "TabGroups_SavedTabGroups_OpenedFromAppMenu"));
      RecordAction(MENU_ACTION_SAVED_TAB_GROUP_OPEN_IN_BROWSER,
                   "SavedTabGroupOpenInBrowser");
      break;
    case kActionTabGroupOpenInNewWindow:
      base::RecordAction(base::UserMetricsAction(
          "TabGroups_SavedTabGroups_OpenedFromAppMenu"));
      RecordAction(MENU_ACTION_SAVED_TAB_GROUP_OPEN_IN_NEW_WINDOW,
                   "SavedTabGroupOpenInNewWindow");
      break;
    case kActionTabGroupPin:
      base::RecordAction(base::UserMetricsAction(
          "TabGroups_SavedTabGroups_OpenedFromAppMenu"));
      RecordAction(MENU_ACTION_SAVED_TAB_GROUP_PIN, "SavedTabGroupPin");
      break;
    case kActionCloseTabGroup:
    case kActionTabGroupCopyLinks:
      RecordTimeToAction();
      break;
    case kActionToggleTabGroupFocus:
      base::RecordAction(base::UserMetricsAction(
          "TabGroups_SavedTabGroups_OpenedFromAppMenu"));
      RecordTimeToAction();
      break;

    // Bookmark bar visibility submenu.
    case kActionBookmarkBarSubmenuAlwaysHide:
      RecordAction(MENU_ACTION_BOOKMARK_BAR_ALWAYS_HIDE,
                   "BookmarkBarAlwaysHide");
      break;
    case kActionBookmarkBarSubmenuAlwaysShow:
      RecordAction(MENU_ACTION_BOOKMARK_BAR_ALWAYS_SHOW,
                   "BookmarkBarAlwaysShow");
      break;
    case kActionBookmarkBarSubmenuOnlyOnNtp:
      RecordAction(MENU_ACTION_BOOKMARK_BAR_ONLY_ON_NTP,
                   "BookmarkBarOnlyOnNtp");
      break;

    case kActionGlobalError:
      RecordAction(MENU_ACTION_GLOBAL_ERROR, "GlobalError");
      break;
    case kActionShowSyncPassphraseDialog:
      RecordAction(MENU_ACTION_SHOW_SYNC_PASSPHRASE_DIALOG,
                   "ShowSyncPassphraseDialog");
      break;

    case kActionShowManagementPage:
      RecordAction(MENU_ACTION_SHOW_MANAGEMENT_PAGE, "ShowManagementPage");
      break;
    case kActionChromeEnterpriseReleaseNotes:
      RecordAction(MENU_ACTION_CHROME_ENTERPRISE_RELEASE_NOTES,
                   "ChromeEnterpriseReleaseNotes");
      break;
    case kActionReportUnsafeSite:
      RecordAction(MENU_ACTION_REPORT_UNSAFE_SITE, "ReportUnsafeSite");
      break;

    case kActionTakeScreenshot:
      RecordAction(MENU_ACTION_TAKE_SCREENSHOT, "TakeScreenshot");
      break;

    case kActionSidePanelShowTabsFromOtherDevices:
      RecordAction(MENU_ACTION_SHOW_TABS_FROM_OTHER_DEVICES_SIDE_PANEL,
                   "ShowTabsFromOtherDevicesSidePanel");
      break;
    case kActionTabSearch:
      RecordAction(MENU_ACTION_TAB_SEARCH, "TabSearch");
      break;
    case kActionToggleVerticalTabs:
      RecordAction(MENU_ACTION_TOGGLE_VERTICAL_TABS, "ToggleVerticalTabs");
      break;

    case kActionNameWindow:
      RecordAction(MENU_ACTION_NAME_WINDOW, "NameWindow");
      break;

    case kActionManageSkills:
      RecordAction(MENU_ACTION_MANAGE_SKILLS, "ManageSkills");
      break;

    default:
      NOTREACHED();
  }
}
