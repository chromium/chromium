// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <stddef.h>

#include <algorithm>

#include "ash/constants/webui_url_constants.h"
#include "ash/webui/settings/public/constants/routes.mojom.h"
#include "ash/webui/settings/public/constants/routes_util.h"
#include "ash/wm/window_pin_util.h"
#include "base/check_deref.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "chrome/browser/apps/app_service/app_service_proxy.h"
#include "chrome/browser/apps/app_service/app_service_proxy_factory.h"
#include "chrome/browser/apps/app_service/browser_app_launcher.h"
#include "chrome/browser/ash/login/test/login_manager_mixin.h"
#include "chrome/browser/ash/system_web_apps/system_web_app_manager.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/ash/system_web_apps/system_web_app_ui_utils.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface_iterator.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/chrome_pages.h"
#include "chrome/browser/ui/chromeos/locked_state/locked_state_controller.h"
#include "chrome/browser/ui/settings_window_manager_chromeos.h"
#include "chrome/browser/ui/singleton_tabs.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/chrome_switches.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/mixin_based_in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "chromeos/ash/components/browser_context_helper/browser_context_helper.h"
#include "chromeos/ash/components/browser_delegate/browser_controller.h"
#include "chromeos/ash/components/browser_delegate/browser_delegate.h"
#include "components/services/app_service/public/cpp/app_launch_params.h"
#include "components/services/app_service/public/cpp/app_launch_util.h"
#include "components/session_manager/core/session_manager.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/base_window.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/display/types/display_constants.h"
#include "url/gurl.h"

namespace {

// Return the number of windows that hosts OS Settings.
size_t GetNumberOfSettingsWindows() {
  auto settings_browsers =
      ui_test_utils::FindMatchingBrowsers([](BrowserWindowInterface* browser) {
        return ash::IsBrowserForSystemWebApp(
            CHECK_DEREF(
                ash::BrowserController::GetInstance()->GetDelegate(browser)),
            ash::SystemWebAppType::SETTINGS);
      });
  return settings_browsers.size();
}

}  // namespace

class SettingsWindowManagerTest : public InProcessBrowserTest {
 public:
  SettingsWindowManagerTest() = default;
  SettingsWindowManagerTest(const SettingsWindowManagerTest&) = delete;
  SettingsWindowManagerTest& operator=(const SettingsWindowManagerTest&) =
      delete;

  ~SettingsWindowManagerTest() override = default;

  void SetUpOnMainThread() override {
    settings_manager_ = chrome::SettingsWindowManager::GetInstance();

    // Install the Settings App.
    ash::SystemWebAppManager::GetForTest(browser()->GetProfile())
        ->InstallSystemAppsForTesting();

    base::test::TestFuture<void> synchronized;
    ash::SystemWebAppManager::GetForTest(browser()->GetProfile())
        ->on_apps_synchronized()
        .Post(FROM_HERE, synchronized.GetCallback());
    ASSERT_TRUE(synchronized.Wait());
  }

  void TearDownOnMainThread() override { settings_manager_ = nullptr; }

  void CloseNonDefaultBrowsers() {
    ForEachCurrentBrowserWindowInterfaceOrderedByActivation(
        [&](BrowserWindowInterface* browser_window_interface) {
          if (browser_window_interface != browser()) {
            CloseBrowserSynchronously(browser_window_interface);
          }
          return true;
        });
  }

  void ShowOSSettings() {
    ui_test_utils::BrowserCreatedObserver browser_created_observer;
    settings_manager_->ShowOSSettings(browser()->GetProfile());
    browser_created_observer.Wait();
  }

 protected:
  raw_ptr<chrome::SettingsWindowManager> settings_manager_ = nullptr;
};

IN_PROC_BROWSER_TEST_F(SettingsWindowManagerTest, OpenSettingsWindow) {
  // Open a settings window.
  ShowOSSettings();

  BrowserWindowInterface* settings_browser =
      settings_manager_->FindBrowserForProfile(browser()->GetProfile());
  ASSERT_TRUE(settings_browser);
  EXPECT_EQ(1u, GetNumberOfSettingsWindows());

  // Open the settings again: no new window.
  settings_manager_->ShowOSSettings(browser()->GetProfile());
  // TODO(crbug.com/41490117): Remove this once we can wait for the
  // ShowOSSettings call correctly.
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(settings_browser,
            settings_manager_->FindBrowserForProfile(browser()->GetProfile()));
  EXPECT_EQ(1u, GetNumberOfSettingsWindows());

  // Launching via LaunchService should also de-dupe to the same browser.
  webapps::AppId settings_app_id = *ash::GetAppIdForSystemWebApp(
      browser()->GetProfile(), ash::SystemWebAppType::SETTINGS);
  content::WebContents* contents =
      apps::AppServiceProxyFactory::GetForProfile(browser()->GetProfile())
          ->BrowserAppLauncher()
          ->LaunchAppWithParamsForTesting(apps::AppLaunchParams(
              settings_app_id, apps::LaunchContainer::kLaunchContainerWindow,
              ui::mojom::WindowOpenDisposition::kNewWindow,
              apps::LaunchSource::kFromCommandLine));
  EXPECT_EQ(contents,
            settings_browser->GetTabStripModel()->GetActiveWebContents());
  EXPECT_EQ(1u, GetNumberOfSettingsWindows());

  // Close the settings window.
  CloseBrowserSynchronously(settings_browser);
  EXPECT_FALSE(
      settings_manager_->FindBrowserForProfile(browser()->GetProfile()));

  // Open a new settings window.
  ShowOSSettings();
  BrowserWindowInterface* settings_browser2 =
      settings_manager_->FindBrowserForProfile(browser()->GetProfile());
  ASSERT_TRUE(settings_browser2);
  EXPECT_EQ(1u, GetNumberOfSettingsWindows());

  CloseBrowserSynchronously(settings_browser2);
}

IN_PROC_BROWSER_TEST_F(SettingsWindowManagerTest, OpenChromePages) {
  EXPECT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());

  // History should open in the existing browser window.
  chrome::ShowHistory(browser());
  EXPECT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());

  // Settings should open a new browser window.
  ShowOSSettings();
  EXPECT_EQ(2u, GlobalBrowserCollection::GetInstance()->GetSize());

  // About should reuse the existing Settings window.
  chrome::ShowAboutChrome(browser());
  EXPECT_EQ(2u, GlobalBrowserCollection::GetInstance()->GetSize());

  // Extensions should open in an existing browser window.
  CloseNonDefaultBrowsers();
  EXPECT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());
  std::string extension_to_highlight;  // none
  chrome::ShowExtensions(browser(), extension_to_highlight);
  EXPECT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());

  // Downloads should open in an existing browser window.
  chrome::ShowDownloads(browser());
  EXPECT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());
}

IN_PROC_BROWSER_TEST_F(SettingsWindowManagerTest, OpenAboutPage) {
  // About should open settings window.
  chrome::ShowAboutChrome(browser());
  EXPECT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());
}

IN_PROC_BROWSER_TEST_F(SettingsWindowManagerTest, OpenSettings) {
  EXPECT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());

  // Browser settings opens in the existing browser window.
  chrome::ShowSettings(browser());
  EXPECT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());

  // OS settings opens in a new window.
  ShowOSSettings();
  EXPECT_EQ(1u, GetNumberOfSettingsWindows());
  EXPECT_EQ(2u, GlobalBrowserCollection::GetInstance()->GetSize());

  // The opened Settings window should be the active browser.
  content::WebContents* web_contents = GlobalBrowserCollection::GetInstance()
                                           ->GetLastActiveBrowser()
                                           ->GetTabStripModel()
                                           ->GetWebContentsAt(0);
  EXPECT_EQ(ash::kChromeUIOSSettingsHost, web_contents->GetURL().GetHost());

  // Showing an OS sub-page reuses the OS settings window.
  base::test::TestFuture<apps::LaunchResult> result;
  settings_manager_->ShowChromePageForProfile(
      browser()->GetProfile(),
      chromeos::settings::GetOSSettingsUrl(
          chromeos::settings::mojom::kBluetoothDevicesSubpagePath),
      display::kInvalidDisplayId, result.GetCallback());

  ASSERT_TRUE(result.Wait());
  EXPECT_EQ(apps::LaunchResult::kSuccess, result.Get());

  EXPECT_EQ(1u, GetNumberOfSettingsWindows());
  EXPECT_EQ(2u, GlobalBrowserCollection::GetInstance()->GetSize());

  // Close the settings window.
  CloseNonDefaultBrowsers();
  EXPECT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());

  // Showing a browser setting sub-page reuses the browser window.
  chrome::ShowSettingsSubPage(browser(), chrome::kAutofillSubPage);
  EXPECT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());
}

class SettingsWindowManagerLockedTest
    : public SettingsWindowManagerTest,
      public testing::WithParamInterface<bool> {
 public:
  SettingsWindowManagerLockedTest() {
    scoped_feature_list_.InitWithFeatureState(
        features::kUseUnifiedLockedStateController,
        is_unified_locked_state_controller_enabled_);
  }

 protected:
  void LockBrowser(BrowserWindowInterface* browser) {
    if (is_unified_locked_state_controller_enabled_) {
      chromeos::LockedStateController* controller =
          chromeos::LockedStateController::From(browser);
      ASSERT_TRUE(controller);
      ASSERT_TRUE(controller->Lock(chromeos::LockedState::kExtensionLocked));
    } else {
      ash::PinWindow(browser->GetWindow()->GetNativeWindow(), /*trusted=*/true);
    }
  }

  void UnlockBrowser(BrowserWindowInterface* browser) {
    if (is_unified_locked_state_controller_enabled_) {
      chromeos::LockedStateController* controller =
          chromeos::LockedStateController::From(browser);
      ASSERT_TRUE(controller);
      ASSERT_TRUE(controller->Unlock(chromeos::LockedState::kExtensionLocked));
    } else {
      ash::UnpinWindow(browser->GetWindow()->GetNativeWindow());
    }
  }

 private:
  const bool is_unified_locked_state_controller_enabled_ = GetParam();
  base::test::ScopedFeatureList scoped_feature_list_;
};

// Verifies that profile-scoped settings and singleton tab helpers do not
// navigate an existing tabbed browser while a popup browser is in locked
// fullscreen, and resume normal navigation once locked fullscreen ends.
IN_PROC_BROWSER_TEST_P(SettingsWindowManagerLockedTest,
                       ShowSettingsSubPageBlockedInLockedFullscreen) {
  BrowserWindowInterface* unlocked_browser = browser();
  Profile* profile = unlocked_browser->GetProfile();
  const int initial_tab_count = unlocked_browser->GetTabStripModel()->count();
  const GURL initial_url = unlocked_browser->GetTabStripModel()
                               ->GetActiveWebContents()
                               ->GetVisibleURL();

  // Lock a popup browser so `FindTabbedBrowser()` would otherwise select
  // `unlocked_browser` instead of the locked window.
  BrowserWindowInterface* locked_popup = CreateBrowserForPopup(profile);
  ASSERT_EQ(2u, GlobalBrowserCollection::GetInstance()->GetSize());
  LockBrowser(locked_popup);

  const GURL site_url("https://example.com");
  const GURL help_url("https://example.com/help");
  chrome::ShowSettingsSubPage(locked_popup, chrome::kAutofillSubPage);
  chrome::ShowSettingsSubPageForProfile(profile, chrome::kAutofillSubPage);
  chrome::ShowSiteSettings(profile, site_url);
  chrome::ShowSiteSettingsFileSystem(profile, site_url);
  ShowSingletonTab(profile, help_url);
  ShowSingletonTabOverwritingNTP(profile, GURL("https://example.com/help2"));

  EXPECT_EQ(2u, GlobalBrowserCollection::GetInstance()->GetSize());
  EXPECT_EQ(unlocked_browser->GetTabStripModel()->count(), initial_tab_count);
  EXPECT_EQ(unlocked_browser->GetTabStripModel()
                ->GetActiveWebContents()
                ->GetVisibleURL(),
            initial_url);

  // Unlocking restores normal `ShowSettingsSubPage()` and `ShowSingletonTab()`
  // routing to `unlocked_browser`.
  UnlockBrowser(locked_popup);
  chrome::ShowSettingsSubPage(locked_popup, chrome::kAutofillSubPage);
  EXPECT_EQ(unlocked_browser->GetTabStripModel()
                ->GetActiveWebContents()
                ->GetVisibleURL(),
            chrome::GetSettingsUrl(chrome::kAutofillSubPage));

  ShowSingletonTab(profile, help_url);
  EXPECT_EQ(unlocked_browser->GetTabStripModel()->count(),
            initial_tab_count + 1);
  EXPECT_EQ(unlocked_browser->GetTabStripModel()
                ->GetActiveWebContents()
                ->GetVisibleURL(),
            help_url);
}

INSTANTIATE_TEST_SUITE_P(All, SettingsWindowManagerLockedTest, testing::Bool());

class SettingsWindowManagerLoginTest : public MixinBasedInProcessBrowserTest {
 public:
  SettingsWindowManagerLoginTest() = default;
  SettingsWindowManagerLoginTest(const SettingsWindowManagerLoginTest&) =
      delete;
  SettingsWindowManagerLoginTest& operator=(
      const SettingsWindowManagerLoginTest&) = delete;
  ~SettingsWindowManagerLoginTest() override = default;

 private:
  ash::LoginManagerMixin login_manager_{&mixin_host_, {}};
};

// Regression test for crash. https://crbug.com/40746844
IN_PROC_BROWSER_TEST_F(SettingsWindowManagerLoginTest, OpenBeforeLogin) {
  // Precondition: We're not signed in.
  ASSERT_FALSE(session_manager::SessionManager::Get()->IsSessionStarted());

  // Try to open OS settings.
  chrome::SettingsWindowManager::GetInstance()->ShowOSSettings(
      Profile::FromBrowserContext(
          ash::BrowserContextHelper::Get()
              ->DeprecatedGetOrCreateSigninBrowserContext()));

  // We didn't crash, and nothing opened.
  EXPECT_EQ(0u, GlobalBrowserCollection::GetInstance()->GetSize());
  EXPECT_EQ(0u, GetNumberOfSettingsWindows());
}
