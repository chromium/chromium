// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/app_menu/action_app_menu_test_base.h"

#include <memory>
#include <string>
#include <utility>

#include "base/functional/bind.h"
#include "base/time/default_clock.h"
#include "base/time/default_tick_clock.h"
#include "chrome/browser/sessions/tab_restore_service_factory.h"
#include "chrome/browser/sync/sync_service_factory.h"
#include "chrome/browser/tab_group_sync/tab_group_sync_service_factory.h"
#include "chrome/browser/ui/actions/actions_util.h"
#include "chrome/browser/ui/actions/chrome_action_id.h"
#include "chrome/browser/ui/browser_actions.h"
#include "chrome/browser/ui/safety_hub/menu_notification_service_factory.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/testing_profile.h"
#include "components/saved_tab_groups/test_support/fake_tab_group_sync_service.h"
#include "components/sync/test/test_sync_service.h"
#include "ui/actions/actions.h"
#include "ui/base/l10n/l10n_util.h"

MockAppMenuDragAndDropHost::MockAppMenuDragAndDropHost() = default;
MockAppMenuDragAndDropHost::~MockAppMenuDragAndDropHost() = default;

ActionAppMenuTestBase::ActionAppMenuTestBase() = default;
ActionAppMenuTestBase::~ActionAppMenuTestBase() = default;

void ActionAppMenuTestBase::SetUp() {
  ChromeViewsTestBase::SetUp();
  profile_ = std::make_unique<TestingProfile>();
  SafetyHubMenuNotificationServiceFactory::GetInstance()->SetTestingFactory(
      profile_.get(), BrowserContextKeyedServiceFactory::TestingFactory());
  SyncServiceFactory::GetInstance()->SetTestingFactory(
      profile_.get(),
      base::BindRepeating(
          [](content::BrowserContext*) -> std::unique_ptr<KeyedService> {
            return std::make_unique<syncer::TestSyncService>();
          }));
  TabRestoreServiceFactory::GetInstance()->SetTestingFactory(
      profile_.get(), TabRestoreServiceFactory::GetDefaultFactory());
  tab_groups::TabGroupSyncServiceFactory::GetInstance()->SetTestingFactory(
      profile_.get(), base::BindRepeating([](content::BrowserContext* context)
                                              -> std::unique_ptr<KeyedService> {
        return std::make_unique<tab_groups::FakeTabGroupSyncService>();
      }));
  test_tab_strip_model_delegate_.SetBrowserWindowInterface(
      &mock_window_interface_);
  tab_strip_model_ = std::make_unique<TabStripModel>(
      &test_tab_strip_model_delegate_, profile_.get());
  widget_ = CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  ON_CALL(mock_base_window_, GetNativeWindow())
      .WillByDefault(testing::Return(widget_->GetNativeWindow()));
  ON_CALL(mock_window_interface_, GetWindow())
      .WillByDefault(testing::Return(&mock_base_window_));
  ON_CALL(mock_window_interface_, GetProfile())
      .WillByDefault(testing::Return(profile_.get()));
  ON_CALL(mock_window_interface_, GetTabStripModel())
      .WillByDefault(testing::Return(tab_strip_model_.get()));
  ON_CALL(testing::Const(mock_window_interface_), GetTabStripModel())
      .WillByDefault(testing::Return(tab_strip_model_.get()));
  ON_CALL(mock_window_interface_, GetFeatures())
      .WillByDefault(testing::ReturnRef(features_));
  ON_CALL(testing::Const(mock_window_interface_), GetFeatures())
      .WillByDefault(testing::ReturnRef(features_));

  actions::ActionManager::Get().ResetActions();

  // Create test ActionItems as children of a root ActionItem.
  auto root = actions::ActionItem::Builder().Build();
  auto add_action =
      [&root, this](actions::ActionId action_id, std::u16string text,
                    std::optional<std::u16string> short_title = std::nullopt) {
        auto item =
            actions::ActionItem::Builder(
                base::BindRepeating(&MockActionCallback::Call,
                                    base::Unretained(&mock_action_invoked_),
                                    action_id))
                .SetActionId(action_id)
                .SetText(text)
                .SetTooltipText(text)
                .SetAccessibleName(text)
                .SetEnabled(true)
                .SetVisible(action_id != kActionUpgradeDialog &&
                            action_id != kActionScheduledRestartDialog &&
                            action_id != kActionGlobalError &&
                            action_id != kActionSetBrowserAsDefault &&
                            action_id != kActionSkillsAndExtensionsSubmenu &&
                            action_id != kActionChromeEnterpriseReleaseNotes)
                .Build();
        if (short_title.has_value()) {
          item->SetProperty(actions::kShortTitleTextKey, *short_title);
        }
        root->AddChild(std::move(item));
      };

  add_action(kActionNewTab, u"New Tab");
  add_action(kActionNewWindow, u"New Window");
  add_action(
      kActionNewIncognitoWindow,
      chrome::GetCleanText(l10n_util::GetStringUTF16(IDS_NEW_INCOGNITO_WINDOW)),
      l10n_util::GetStringUTF16(IDS_APP_MENU_BLOCK_INCOGNITO));
  add_action(
      kActionNewIsolatedWindow,
      chrome::GetCleanText(l10n_util::GetStringUTF16(IDS_NEW_ISOLATED_WINDOW)),
      l10n_util::GetStringUTF16(IDS_APP_MENU_BLOCK_ISOLATED));
  add_action(kActionProfileSubmenu, u"Profile");
  add_action(kActionManageGoogleAccount, u"Manage your Google Account");
  add_action(kActionCustomizeChrome, u"Customize Chrome");
  add_action(kActionCloseProfile, u"Close profile");
  add_action(kActionAddNewProfile, u"Add new profile");
  add_action(kActionOpenGuestProfile, u"Open Guest profile");
  add_action(kActionManageChromeProfiles, u"Manage Chrome profiles");
  add_action(kActionShowSignin, u"Sign in to Chrome");
  add_action(kActionTurnOnSync, u"Turn on sync");
  add_action(kActionShowSyncSettings, u"Sync settings");
  add_action(kActionShowSyncPassphraseDialog, u"Enter passphrase");
  add_action(kActionShowPasskeyUnlock, u"Verify it's you");
  add_action(kActionShowSigninWhenPaused, u"Sign in again");
  add_action(kActionUpgradeDialog, u"Update Chrome");
  add_action(kActionUpgradeSubmenu, u"Update Chrome");
  add_action(kActionScheduledRestartDialog, u"Relaunch later...");
  add_action(kActionGlobalError, u"Global error");
  add_action(kActionOpenSafetyHub, u"Safety Hub");
  add_action(kActionSafetyHubManageExtensions, u"Manage extensions");
  add_action(kActionSafetyHubShowPasswordCheckup, u"Check passwords");
  add_action(kActionSetBrowserAsDefault, u"Set Chrome as default browser");
  add_action(kActionPasswordsAndAutofillSubmenu, u"Passwords and autofill");
  add_action(kActionShowPasswordManager, u"Password Manager");
  add_action(kActionShowPaymentMethods, u"Payment methods");
  add_action(kActionShowContactInfo, u"Addresses and more");
  add_action(kActionShowIdentityDocs, u"Identity docs");
  add_action(kActionShowTravel, u"Travel");
  add_action(kActionShowOffersAndLoyaltyCards, u"Deals and rewards");
  add_action(kActionShowHistory, u"History");
  add_action(kActionRecentTabsSubmenu, u"Recent Tabs");
  add_action(kActionOtherDeviceTabsSubmenu, u"Other device tabs");
  add_action(kActionOtherDeviceTabsSyncHistory,
             u"Sync history to see other device tabs");
  add_action(kActionOtherDeviceTabsManageVisibility,
             u"Manage device tabs visibility");
  add_action(kActionOtherDeviceTabsSignInOnPhone, u"Sign in on your phone");
  add_action(kActionShowDownloadsPage, u"Downloads");
  add_action(kActionBookmarksSubmenu, u"Bookmarks and Lists");
  add_action(kActionBookmarkThisTab, u"Bookmark This Tab");
  add_action(kActionBookmarkAllTabs, u"Bookmark All Tabs");
  add_action(kActionBookmarkBarSubmenu, u"Bookmark Bar");
  add_action(kActionBookmarkBarSubmenuAlwaysHide, u"Always Hide");
  add_action(kActionBookmarkBarSubmenuAlwaysShow, u"Always Show");
  add_action(kActionBookmarkBarSubmenuOnlyOnNtp, u"Only on NTP");
  add_action(kActionShowBookmarkBar, u"Show Bookmark Bar");
  add_action(kActionSidePanelShowBookmarks, u"Bookmarks Side Panel");
  add_action(kActionShowBookmarkManager, u"Bookmark Manager");
  add_action(kActionImportSettings, u"Import Bookmarks and Settings");
  add_action(kActionReadingListSubmenu, u"Reading List");
  add_action(kActionReadingListMenuAddTab, u"Add Tab to Reading List");
  add_action(kActionSidePanelShowReadingList, u"Show Reading List");
  add_action(kActionExtensionsSubmenu, u"Extensions");
  add_action(kActionExtensionsSubmenuManageExtensions, u"Manage Extensions");
  add_action(kActionExtensionsSubmenuVisitChromeWebStore,
             u"Visit Chrome Web Store");
  add_action(kActionFindExtensions, u"Find Extensions");
  add_action(kActionSkillsAndExtensionsSubmenu, u"Extensions and skills");
  add_action(kActionManageSkills, u"Your skills");
  add_action(kActionClearBrowsingData, u"Clear Browsing Data");
  add_action(kActionSavedTabGroupsSubmenu, u"Tab Groups");
  add_action(kActionCreateNewTabGroup, u"New Tab Group");
  add_action(kActionTabGroupOpenInBrowser, u"Open group in browser");
  add_action(kActionTabGroupOpenInNewWindow, u"Open group in new window");
  add_action(kActionTabGroupPin, u"Pin group");
  add_action(kActionTabGroupDelete, u"Delete group");
  add_action(kActionPrint, u"Print");
  add_action(kActionOpenGlic, u"Open Glic");
  add_action(kActionShowLensOverlayFromAppMenu, u"Lens Overlay");
  add_action(kActionAskGoogleAboutThisPageFromAppMenu,
             u"Ask Google about this page");
  add_action(kActionContextualTasksSubmenu, u"Search with Google");
  add_action(kActionShowTranslate, u"Translate");
  add_action(kActionFindAndEditSubmenu, u"Find and edit");
  add_action(kActionFind, u"Find");
  add_action(actions::kActionCut, u"Cut");
  add_action(actions::kActionCopy, u"Copy");
  add_action(actions::kActionPaste, u"Paste");
  add_action(kActionSaveAndShareSubmenu, u"Save and share");
  add_action(kActionRouteMedia, u"Cast");
  add_action(kActionSavePage, u"Save page");
  add_action(kActionInstallPwa, u"Install App");
  add_action(kActionOpenInPwaWindow, u"Open in App Window");
  add_action(kActionCreateShortcut, u"Create shortcut");
  add_action(kActionCopyUrl, u"Copy link");
  add_action(kActionSendTabToSelf, u"Send to your devices");
  add_action(kActionQrCodeGenerator, u"Create QR Code");
  add_action(kActionToggleRequestTabletSite, u"Request mobile site");
  add_action(kActionDeveloperSubmenu, u"More tools");
  add_action(kActionTakeScreenshot, u"Take screenshot");
  add_action(kActionTabSearch, u"Search tabs");
  add_action(kActionNameWindow, u"Name window");
  add_action(kActionToggleVerticalTabs, u"Toggle vertical tabs");
  add_action(kActionSidePanelShowCustomizeChrome, u"Customize Chrome");
  add_action(kActionShowReadingModeSidePanel, u"Reading mode");
  add_action(kActionPerformance, u"Performance");
  add_action(kActionTaskManagerAppMenu, u"Task manager");
  add_action(kActionDevTools, u"Developer tools");
  add_action(kActionProfilingEnabled, u"Profiling enabled");
  add_action(kActionShowChromeLabs, u"Chrome Labs");
  add_action(kActionRecentTabsSeeDeviceTabs, u"See Device Tabs");
  add_action(kActionSidePanelShowHistoryCluster, u"History Clusters");
  add_action(kActionSidePanelShowTabsFromOtherDevices,
             u"Tabs from Other Devices");
  add_action(kActionOptions, u"Settings");
  add_action(kActionHelpSubmenu, u"Help");
  add_action(kActionAbout, u"About");
  add_action(kActionChromeWhatsNew, u"What's New");
  add_action(kActionHelpPageViaMenu, u"Help Center");
  add_action(kActionFeedback, u"Send Feedback");
  add_action(kActionReportUnsafeSite, u"Report Unsafe Site");
  add_action(kActionExit, u"Exit");
  add_action(kActionShowManagementPage, u"Managed by your organization");
  add_action(kActionChromeEnterpriseReleaseNotes,
             u"Chrome Enterprise release notes");
  add_action(kActionZoomSubmenu, u"Zoom");
  add_action(kActionZoomMinus, u"Zoom Out");
  add_action(kActionZoomNormal, u"100%");
  add_action(kActionZoomPlus, u"Zoom In");
  add_action(kActionFullscreen, u"Fullscreen");
  add_action(kActionOpenInChrome, u"Open in Chrome");
  add_action(kActionWebAppMenuAppInfo, u"App Info");
  add_action(kActionUninstallWebApp, u"Uninstall");
  add_action(kActionWebAppUpgradeDialog, u"Review update");
  add_action(kActionWebAppShowExtensions, u"Extensions");
#if BUILDFLAG(IS_CHROMEOS)
  add_action(kActionMoveToDesksSubmenu, u"Move window to desk");
#endif

  actions::ActionManager::Get().AddAction(std::move(root));

  auto app_menu_root =
      actions::ActionItem::Builder().SetActionId(kActionAppMenuRoot).Build();
  root_action_ =
      actions::ActionManager::Get().AddAction(std::move(app_menu_root));
  browser_actions_ = std::make_unique<BrowserActions>(&mock_window_interface_);
}

void ActionAppMenuTestBase::TearDown() {
  widget_.reset();
  root_action_ = nullptr;
  browser_actions_.reset();
  tab_strip_model_.reset();
  test_tab_strip_model_delegate_.SetBrowserWindowInterface(nullptr);
  profile_.reset();
  actions::ActionManager::Get().ResetActions();
  ChromeViewsTestBase::TearDown();
}

actions::BaseAction* ActionAppMenuTestBase::FindBaseAction(
    actions::BaseAction* parent,
    actions::ActionId action_id) {
  if (!parent) {
    return nullptr;
  }
  for (const auto& child : parent->GetChildren().children()) {
    if (child->GetActionItem()->GetActionId() == action_id) {
      return child.get();
    }
    if (actions::BaseAction* found = FindBaseAction(child.get(), action_id)) {
      return found;
    }
  }
  return nullptr;
}
