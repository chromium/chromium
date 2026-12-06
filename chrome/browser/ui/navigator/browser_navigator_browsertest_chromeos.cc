// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/navigator/browser_navigator_browsertest.h"

#include "ash/constants/ash_switches.h"
#include "ash/multi_user/multi_user_window_manager.h"
#include "ash/public/cpp/new_window_delegate.h"
#include "ash/shell.h"
#include "ash/wm/window_pin_util.h"
#include "base/command_line.h"
#include "base/location.h"
#include "base/one_shot_event.h"
#include "base/run_loop.h"
#include "chrome/browser/ash/boca/on_task/on_task_locked_controller.h"
#include "chrome/browser/ash/login/chrome_restart_request.h"
#include "chrome/browser/ash/login/test/device_state_mixin.h"
#include "chrome/browser/ash/login/test/login_manager_mixin.h"
#include "chrome/browser/ash/system_web_apps/system_web_app_manager.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/ash/session/session_controller_client_impl.h"
#include "chrome/browser/ui/ash/system_web_apps/system_web_app_ui_utils.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/create_browser_window.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/browser_window/public/profile_browser_collection.h"
#include "chrome/browser/ui/chromeos/locked_state/locked_state_controller.h"
#include "chrome/browser/ui/navigator/browser_navigator.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/chrome_switches.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/mixin_based_in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "chromeos/ash/components/browser_context_helper/browser_context_helper.h"
#include "components/account_id/account_id.h"
#include "components/account_id/account_id_literal.h"
#include "components/prefs/pref_service.h"
#include "components/session_manager/core/session.h"
#include "components/session_manager/core/session_manager.h"
#include "components/signin/public/identity_manager/account_managed_status_finder.h"
#include "components/user_manager/user_manager_pref_names.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "ui/aura/window.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/base/page_transition_types.h"

namespace {

using BrowserNavigatorTestChromeOS = BrowserNavigatorTest;

// TODO(crbug.com/438540029): Rename this test suite to "TrustedPinned" to
// disambiguate between LockedFullscreen (which is for extension API) and OnTask
// locked (which is for class tools).
class BrowserNavigatorLockedTestChromeOS
    : public BrowserNavigatorTest,
      public testing::WithParamInterface<bool> {
 public:
  BrowserNavigatorLockedTestChromeOS() {
    scoped_feature_list_.InitWithFeatureState(
        features::kUseUnifiedLockedStateController,
        is_unified_locked_state_controller_enabled_);
  }

 protected:
  void PinWindow(BrowserWindowInterface* browser,
                 aura::Window* window,
                 bool trusted,
                 bool locked_for_on_task = false) {
    if (is_unified_locked_state_controller_enabled_) {
      CHECK(trusted);
      auto* controller = chromeos::LockedStateController::From(browser);
      ASSERT_TRUE(controller);
      if (locked_for_on_task) {
        controller->Lock(chromeos::LockedState::kOnTaskLocked);
      } else {
        controller->Lock(chromeos::LockedState::kExtensionLocked);
      }
    } else {
      ash::boca::OnTaskLockedController::From(browser)->set_locked_for_on_task(
          locked_for_on_task);
      ash::PinWindow(window, trusted);
    }
  }

  void UnpinWindow(BrowserWindowInterface* browser, aura::Window* window) {
    if (is_unified_locked_state_controller_enabled_) {
      auto* controller = chromeos::LockedStateController::From(browser);
      ASSERT_TRUE(controller);
      if (controller->IsLockedFullscreen()) {
        controller->Unlock(controller->GetState());
      }
    } else {
      ash::UnpinWindow(window);
    }
  }

 private:
  const bool is_unified_locked_state_controller_enabled_ = GetParam();
  base::test::ScopedFeatureList scoped_feature_list_;
};

GURL GetGoogleURL() {
  return GURL("http://www.google.com/");
}

// Verifies that new browser is not opened for Signin profile.
IN_PROC_BROWSER_TEST_F(BrowserNavigatorTestChromeOS, RestrictSigninProfile) {
  EXPECT_EQ(GlobalBrowserCollection::GetInstance()->GetSize(), 1u);

  EXPECT_EQ(
      BrowserWindowInterface::CreationStatus::kErrorProfileUnsuitable,
      GetBrowserWindowCreationStatusForProfile(*Profile::FromBrowserContext(
          ash::BrowserContextHelper::Get()
              ->DeprecatedGetOrCreateSigninBrowserContext())));
}

// Verify that page navigation is blocked in locked fullscreen mode.
IN_PROC_BROWSER_TEST_P(BrowserNavigatorLockedTestChromeOS,
                       NavigationBlockedInLockedFullscreen) {
  // Set locked fullscreen state.
  aura::Window* window = browser()->GetWindow()->GetNativeWindow();
  PinWindow(browser(), window, /*trusted=*/true);

  // Navigate to a page.
  auto url = GURL(chrome::kChromeUIVersionURL);
  NavigateParams params(MakeNavigateParams(browser()));
  params.disposition = ui::mojom::WindowOpenDisposition::kNewWindow;
  params.url = url;
  params.window_action = NavigateParams::WindowAction::kShowWindow;
  Navigate(&params);

  // The page should not be opened, and the browser should still sit at the
  // default about:blank page.
  EXPECT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());
  EXPECT_EQ(1, browser()->GetTabStripModel()->count());
  EXPECT_EQ(GURL(url::kAboutBlankURL),
            browser()->GetTabStripModel()->GetActiveWebContents()->GetURL());

  // As a sanity check unset the locked fullscreen state and make sure that the
  // navigation happens (the following EXPECTs fail if the next line isn't
  // executed).
  UnpinWindow(browser(), window);

  Navigate(&params);

  // The original browser should still be at the same page, but the newly
  // opened browser should sit on the chrome:version page.
  EXPECT_EQ(2u, GlobalBrowserCollection::GetInstance()->GetSize());
  EXPECT_EQ(1, browser()->GetTabStripModel()->count());
  EXPECT_EQ(GURL(url::kAboutBlankURL),
            browser()->GetTabStripModel()->GetActiveWebContents()->GetURL());
  EXPECT_EQ(1, params.browser->GetTabStripModel()->count());
  EXPECT_EQ(
      GURL(chrome::kChromeUIVersionURL),
      params.browser->GetTabStripModel()->GetActiveWebContents()->GetURL());
}

// Verify that page navigation is allowed in locked fullscreen mode when locked
// for OnTask. Only applicable for non-web browser scenarios.
IN_PROC_BROWSER_TEST_P(BrowserNavigatorLockedTestChromeOS,
                       NavigationAllowedInLockedFullscreenWhenLockedForOnTask) {
  // Set locked fullscreen state.
  aura::Window* const window = browser()->GetWindow()->GetNativeWindow();
  PinWindow(browser(), window, /*trusted=*/true, /*locked_for_on_task=*/true);

  // Navigate to a page.
  const GURL kUrl(chrome::kChromeUIVersionURL);
  NavigateParams params(MakeNavigateParams(browser()));
  params.disposition = ui::mojom::WindowOpenDisposition::kNewWindow;
  params.url = kUrl;
  params.window_action = NavigateParams::WindowAction::kShowWindow;
  Navigate(&params);

  // The original browser should still be at the same page, but the newly
  // opened browser should sit on the chrome:version page.
  ASSERT_EQ(2u, GlobalBrowserCollection::GetInstance()->GetSize());
  ASSERT_EQ(1, browser()->GetTabStripModel()->count());
  EXPECT_EQ(GURL(url::kAboutBlankURL),
            browser()->GetTabStripModel()->GetActiveWebContents()->GetURL());
  ASSERT_EQ(1, params.browser->GetTabStripModel()->count());
  EXPECT_EQ(
      kUrl,
      params.browser->GetTabStripModel()->GetActiveWebContents()->GetURL());
}

// Verifies that an unlocked browser cannot open a new popup or browser window
// while another browser is in locked fullscreen, and can again once unlocked.
IN_PROC_BROWSER_TEST_P(
    BrowserNavigatorLockedTestChromeOS,
    NewWindowBlockedFromUnlockedBrowserWhileAnotherBrowserIsLocked) {
  BrowserWindowInterface* locked_browser =
      CreateBrowser(browser()->GetProfile());
  ASSERT_TRUE(locked_browser);
  ASSERT_EQ(2u, GlobalBrowserCollection::GetInstance()->GetSize());

  aura::Window* locked_window = locked_browser->GetWindow()->GetNativeWindow();
  PinWindow(locked_browser, locked_window, /*trusted=*/true);

  const GURL kUrl(chrome::kChromeUIVersionURL);
  {
    NavigateParams popup_params(MakeNavigateParams(browser()));
    popup_params.source_contents =
        browser()->GetTabStripModel()->GetActiveWebContents();
    popup_params.disposition = ui::mojom::WindowOpenDisposition::kNewPopup;
    popup_params.url = kUrl;
    popup_params.window_features.always_on_top = true;
    popup_params.window_action = NavigateParams::WindowAction::kShowWindow;
    Navigate(&popup_params);
    EXPECT_EQ(nullptr, popup_params.browser);
    EXPECT_EQ(2u, GlobalBrowserCollection::GetInstance()->GetSize());
  }

  {
    NavigateParams window_params(MakeNavigateParams(browser()));
    window_params.disposition = ui::mojom::WindowOpenDisposition::kNewWindow;
    window_params.url = kUrl;
    window_params.window_action = NavigateParams::WindowAction::kShowWindow;
    Navigate(&window_params);
    EXPECT_EQ(nullptr, window_params.browser);
    EXPECT_EQ(2u, GlobalBrowserCollection::GetInstance()->GetSize());
  }

  // A navigation with `params.browser == nullptr` whose `source_contents`
  // belongs to the locked browser must also be blocked rather than routing to
  // the unlocked browser.
  {
    NavigateParams source_contents_params(browser()->GetProfile(), kUrl,
                                          ui::PAGE_TRANSITION_LINK);
    source_contents_params.source_contents =
        locked_browser->GetTabStripModel()->GetActiveWebContents();
    source_contents_params.disposition =
        ui::mojom::WindowOpenDisposition::kNewForegroundTab;
    source_contents_params.window_action =
        NavigateParams::WindowAction::kShowWindow;
    Navigate(&source_contents_params);
    EXPECT_EQ(nullptr, source_contents_params.browser);
    EXPECT_EQ(2u, GlobalBrowserCollection::GetInstance()->GetSize());
    EXPECT_EQ(1, browser()->GetTabStripModel()->count());
    EXPECT_EQ(1, locked_browser->GetTabStripModel()->count());
  }

  UnpinWindow(locked_browser, locked_window);

  NavigateParams unlocked_params(MakeNavigateParams(browser()));
  unlocked_params.disposition = ui::mojom::WindowOpenDisposition::kNewPopup;
  unlocked_params.url = kUrl;
  unlocked_params.window_action = NavigateParams::WindowAction::kShowWindow;
  Navigate(&unlocked_params);
  EXPECT_EQ(3u, GlobalBrowserCollection::GetInstance()->GetSize());
  ASSERT_TRUE(unlocked_params.browser);
  EXPECT_EQ(kUrl, unlocked_params.browser->GetTabStripModel()
                      ->GetActiveWebContents()
                      ->GetURL());
}

// Verifies that sourceless navigations cannot route into a locked browser or
// create a new window via `CreateNormalBrowserForNavigation()` while any
// browser is locked.
IN_PROC_BROWSER_TEST_P(BrowserNavigatorLockedTestChromeOS,
                       SourcelessNavigationBlockedWhileBrowserIsLocked) {
  aura::Window* window = browser()->GetWindow()->GetNativeWindow();
  PinWindow(browser(), window, /*trusted=*/true);

  const GURL kUrl(chrome::kChromeUIVersionURL);
  {
    NavigateParams params(browser()->GetProfile(), kUrl,
                          ui::PAGE_TRANSITION_LINK);
    params.disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
    params.window_action = NavigateParams::WindowAction::kShowWindow;
    Navigate(&params);
    EXPECT_EQ(nullptr, params.browser);
    EXPECT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());
    EXPECT_EQ(1, browser()->GetTabStripModel()->count());
  }

  // A sourceless navigation for a profile without an existing tabbed browser
  // must not create a new window while another browser is locked.
  Profile* otr_profile =
      browser()->GetProfile()->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  {
    NavigateParams params(otr_profile, kUrl, ui::PAGE_TRANSITION_LINK);
    params.disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
    params.window_action = NavigateParams::WindowAction::kShowWindow;
    Navigate(&params);
    EXPECT_EQ(nullptr, params.browser);
    EXPECT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());
  }

  UnpinWindow(browser(), window);

  NavigateParams unlocked_params(otr_profile, kUrl, ui::PAGE_TRANSITION_LINK);
  unlocked_params.disposition =
      ui::mojom::WindowOpenDisposition::kNewForegroundTab;
  unlocked_params.window_action = NavigateParams::WindowAction::kShowWindow;
  Navigate(&unlocked_params);
  EXPECT_EQ(2u, GlobalBrowserCollection::GetInstance()->GetSize());
  ASSERT_TRUE(unlocked_params.browser);
  EXPECT_EQ(kUrl, unlocked_params.browser->GetTabStripModel()
                      ->GetActiveWebContents()
                      ->GetURL());
}

// Verifies that an Incognito-to-regular profile redirect in
// `AdjustNavigateParamsForURL()` cannot target a locked browser.
IN_PROC_BROWSER_TEST_P(BrowserNavigatorLockedTestChromeOS,
                       IncognitoRedirectBlockedWhileBrowserIsLocked) {
  BrowserWindowInterface* incognito_browser = CreateIncognitoBrowser();
  ASSERT_TRUE(incognito_browser);
  ASSERT_EQ(2u, GlobalBrowserCollection::GetInstance()->GetSize());

  aura::Window* window = browser()->GetWindow()->GetNativeWindow();
  PinWindow(browser(), window, /*trusted=*/true);

  const GURL kSettingsUrl(chrome::kChromeUISettingsURL);
  {
    NavigateParams params(MakeNavigateParams(incognito_browser));
    params.disposition = ui::mojom::WindowOpenDisposition::kSingletonTab;
    params.url = kSettingsUrl;
    params.window_action = NavigateParams::WindowAction::kShowWindow;
    params.path_behavior = NavigateParams::IGNORE_AND_NAVIGATE;
    Navigate(&params);
    EXPECT_EQ(nullptr, params.browser);
    EXPECT_EQ(2u, GlobalBrowserCollection::GetInstance()->GetSize());
    EXPECT_EQ(1, browser()->GetTabStripModel()->count());
    EXPECT_EQ(1, incognito_browser->GetTabStripModel()->count());
  }

  UnpinWindow(browser(), window);

  NavigateParams unlocked_params(MakeNavigateParams(incognito_browser));
  unlocked_params.disposition = ui::mojom::WindowOpenDisposition::kSingletonTab;
  unlocked_params.url = kSettingsUrl;
  unlocked_params.window_action = NavigateParams::WindowAction::kShowWindow;
  unlocked_params.path_behavior = NavigateParams::IGNORE_AND_NAVIGATE;
  Navigate(&unlocked_params);
  EXPECT_EQ(browser(), unlocked_params.browser);
  EXPECT_EQ(2, browser()->GetTabStripModel()->count());
  EXPECT_EQ(kSettingsUrl,
            browser()->GetTabStripModel()->GetActiveWebContents()->GetURL());
}

// Verifies that System Web App launches are blocked while another browser is
// locked, and proceed once unlocked.
IN_PROC_BROWSER_TEST_P(BrowserNavigatorLockedTestChromeOS,
                       SystemWebAppLaunchBlockedWhileAnotherBrowserIsLocked) {
  ash::SystemWebAppManager::GetForTest(browser()->GetProfile())
      ->InstallSystemAppsForTesting();
  const GURL kOsSettingsUrl("chrome://os-settings");
  ASSERT_TRUE(
      ash::GetCapturingSystemAppForURL(browser()->GetProfile(), kOsSettingsUrl)
          .has_value());

  BrowserWindowInterface* locked_browser =
      CreateBrowser(browser()->GetProfile());
  ASSERT_TRUE(locked_browser);
  ASSERT_EQ(2u, GlobalBrowserCollection::GetInstance()->GetSize());

  aura::Window* locked_window = locked_browser->GetWindow()->GetNativeWindow();
  PinWindow(locked_browser, locked_window, /*trusted=*/true);

  {
    NavigateParams params(MakeNavigateParams(browser()));
    params.disposition = ui::mojom::WindowOpenDisposition::kNewForegroundTab;
    params.url = kOsSettingsUrl;
    params.window_action = NavigateParams::WindowAction::kShowWindow;
    Navigate(&params);
    EXPECT_EQ(nullptr, params.browser);
    base::RunLoop run_loop;
    ash::SystemWebAppManager::GetForTest(browser()->GetProfile())
        ->on_apps_synchronized()
        .Post(FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
    EXPECT_EQ(2u, GlobalBrowserCollection::GetInstance()->GetSize());
  }

  UnpinWindow(locked_browser, locked_window);

  ui_test_utils::BrowserCreatedObserver browser_created_observer;
  NavigateParams unlocked_params(MakeNavigateParams(browser()));
  unlocked_params.disposition =
      ui::mojom::WindowOpenDisposition::kNewForegroundTab;
  unlocked_params.url = kOsSettingsUrl;
  unlocked_params.window_action = NavigateParams::WindowAction::kShowWindow;
  Navigate(&unlocked_params);
  BrowserWindowInterface* swa_browser = browser_created_observer.Wait();
  ASSERT_TRUE(swa_browser);
  EXPECT_EQ(3u, GlobalBrowserCollection::GetInstance()->GetSize());
}

INSTANTIATE_TEST_SUITE_P(All,
                         BrowserNavigatorLockedTestChromeOS,
                         testing::Bool());

// Subclass that tests navigation while in the Guest session.
class BrowserGuestSessionNavigatorTest : public BrowserNavigatorTest {
 protected:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    base::CommandLine command_line_copy = *command_line;
    command_line_copy.AppendSwitchASCII(ash::switches::kLoginProfile, "user");
    command_line_copy.AppendSwitch(ash::switches::kGuestSession);
    ash::GetOffTheRecordCommandLine(GetGoogleURL(), command_line_copy,
                                    command_line);
  }
};

// This test verifies that the settings page is opened in the incognito window
// in Guest Session (as well as all other windows in Guest session).
IN_PROC_BROWSER_TEST_F(BrowserGuestSessionNavigatorTest,
                       Disposition_Settings_UseIncognitoWindow) {
  BrowserWindowInterface* incognito_browser = CreateIncognitoBrowser();

  EXPECT_EQ(2u, GlobalBrowserCollection::GetInstance()->GetSize());
  EXPECT_EQ(1, browser()->GetTabStripModel()->count());
  EXPECT_EQ(1, incognito_browser->GetTabStripModel()->count());

  // Navigate to the settings page.
  NavigateParams params(MakeNavigateParams(incognito_browser));
  params.disposition = ui::mojom::WindowOpenDisposition::kSingletonTab;
  params.url = GURL("chrome://settings");
  params.window_action = NavigateParams::WindowAction::kShowWindow;
  params.path_behavior = NavigateParams::IGNORE_AND_NAVIGATE;
  Navigate(&params);

  // Settings page should be opened in incognito window.
  EXPECT_NE(browser(), params.browser);
  EXPECT_EQ(incognito_browser, params.browser);
  EXPECT_EQ(2, incognito_browser->GetTabStripModel()->count());
  EXPECT_EQ(
      GURL("chrome://settings"),
      incognito_browser->GetTabStripModel()->GetActiveWebContents()->GetURL());
}

class BrowserNavigatorMultiUserTestChromeOS
    : public InProcessBrowserTestMixinHostSupport<
          BrowserNavigatorTestChromeOS> {
 public:
  static constexpr inline auto kPrimaryAccountId =
      AccountId::Literal::FromUserEmailGaiaId("primary@test",
                                              GaiaId::Literal("12345"));
  static constexpr inline auto kSecondaryAccountId =
      AccountId::Literal::FromUserEmailGaiaId("secondary@test",
                                              GaiaId::Literal("67890"));

  BrowserNavigatorMultiUserTestChromeOS() = default;
  ~BrowserNavigatorMultiUserTestChromeOS() override = default;

  void SetUp() override {
    set_exit_when_last_browser_closes(false);
    signin::AccountManagedStatusFinder::SetNonEnterpriseDomainForTesting(
        "test");
    InProcessBrowserTestMixinHostSupport<BrowserNavigatorTestChromeOS>::SetUp();
  }

  void TearDown() override {
    InProcessBrowserTestMixinHostSupport<
        BrowserNavigatorTestChromeOS>::TearDown();
    signin::AccountManagedStatusFinder::SetNonEnterpriseDomainForTesting(
        nullptr);
  }

  void LogIn(const AccountId& account_id) {
    // If there's already a session, i.e. if this is multi user sign in,
    // first, launch user selection flow.
    if (auto* primary_session =
            session_manager::SessionManager::Get()->GetPrimarySession()) {
      // Mark the acknowledge for the multi-user sign-in.
      user_manager::User* primary_user =
          user_manager::UserManager::Get()->FindUserAndModify(
              primary_session->account_id());
      primary_user->GetProfilePrefs()->SetBoolean(
          user_manager::prefs::kMultiProfileNeverShowIntro, true);
      SessionControllerClientImpl::Get()->ShowMultiProfileLogin();
    }

    login_manager_mixin_.LoginWithDefaultContext(
        ash::LoginManagerMixin::TestUserInfo(account_id));
  }

 private:
  ash::DeviceStateMixin device_state_{
      &mixin_host_,
      ash::DeviceStateMixin::State::OOBE_COMPLETED_PERMANENTLY_UNOWNED};
  ash::LoginManagerMixin login_manager_mixin_{
      &mixin_host_,
      {ash::LoginManagerMixin::TestUserInfo(kPrimaryAccountId),
       ash::LoginManagerMixin::TestUserInfo(kSecondaryAccountId)}};
};

// Test that in multi user environments a newly created browser gets created
// on the same desktop as the browser is shown on.
IN_PROC_BROWSER_TEST_F(BrowserNavigatorMultiUserTestChromeOS,
                       Browser_Gets_Created_On_Visiting_Desktop) {
  // Set up primary user.
  LogIn(kPrimaryAccountId);
  Profile* primary_user_profile = Profile::FromBrowserContext(
      ash::BrowserContextHelper::Get()->GetBrowserContextByAccountId(
          kPrimaryAccountId));
  ASSERT_TRUE(primary_user_profile);

  // Create a browser window with the primary user.
  ash::NewWindowDelegate::GetInstance()->NewWindow(
      /*incognito=*/false, /*should_trigger_session_restore=*/false);

  ASSERT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());
  BrowserWindowInterface* browser =
      ProfileBrowserCollection::GetForProfile(primary_user_profile)
          ->GetLastActiveBrowser();
  ASSERT_TRUE(browser);

  // Start multi-user sign-in.
  LogIn(kSecondaryAccountId);

  auto* window_manager = ash::Shell::Get()->multi_user_window_manager();

  // Test 1: Test that a browser created from a visiting browser will be on the
  // same visiting desktop.
  {
    // Make sure the current active user is the secondary.
    ASSERT_EQ(session_manager::SessionManager::Get()
                  ->GetActiveSession()
                  ->account_id(),
              kSecondaryAccountId);

    // Teleport the primary user's browser window to the secondary user's
    // desktop.
    window_manager->ShowWindowForUser(
        browser->GetWindow()->GetNativeWindow()->GetToplevelWindow(),
        kSecondaryAccountId);
    EXPECT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());

    // Navigate to the settings page from the primary user's browser.
    NavigateParams params(MakeNavigateParams(browser));
    params.disposition = ui::mojom::WindowOpenDisposition::kNewPopup;
    params.url = GURL("chrome://settings");
    params.window_action = NavigateParams::WindowAction::kShowWindow;
    params.path_behavior = NavigateParams::IGNORE_AND_NAVIGATE;
    params.browser = browser;
    auto navigated = Navigate(&params);
    EXPECT_EQ(2u, GlobalBrowserCollection::GetInstance()->GetSize());

    // Verify the created window is shown on the secondary user's desktop.
    aura::Window* created_window =
        navigated->GetWebContents()->GetTopLevelNativeWindow();
    ASSERT_TRUE(created_window);
    EXPECT_TRUE(window_manager->IsWindowOnDesktopOfUser(created_window,
                                                        kSecondaryAccountId));
  }

  // Test 2: Test that a window which is not visiting does not cause an owner
  // assignment of a newly created browser.
  {
    // Move the browser window back to the primary user's desktop.
    window_manager->ShowWindowForUser(
        browser->GetWindow()->GetNativeWindow()->GetToplevelWindow(),
        kPrimaryAccountId);
    // Teleporting the window also triggers to switch the active session.
    ASSERT_EQ(session_manager::SessionManager::Get()
                  ->GetActiveSession()
                  ->account_id(),
              kPrimaryAccountId);

    // Navigate to the settings page.
    NavigateParams params(MakeNavigateParams(browser));
    params.disposition = ui::mojom::WindowOpenDisposition::kNewPopup;
    params.url = GURL("chrome://settings");
    params.window_action = NavigateParams::WindowAction::kShowWindow;
    params.path_behavior = NavigateParams::IGNORE_AND_NAVIGATE;
    params.browser = browser;
    auto navigated = Navigate(&params);
    EXPECT_EQ(3u, GlobalBrowserCollection::GetInstance()->GetSize());

    // The created window should be at the primary user's desktop now.
    aura::Window* created_window =
        navigated->GetWebContents()->GetTopLevelNativeWindow();
    ASSERT_TRUE(created_window);
    EXPECT_TRUE(window_manager->IsWindowOnDesktopOfUser(created_window,
                                                        kPrimaryAccountId));
  }
}

}  // namespace
