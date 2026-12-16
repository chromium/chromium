// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <optional>

#include "ash/constants/ash_features.h"
#include "ash/constants/chrome_pref_names.h"
#include "ash/shell.h"
#include "ash/webui/os_feedback_ui/url_constants.h"
#include "ash/webui/sample_system_web_app_ui/url_constants.h"
#include "ash/wm/window_pin_util.h"
#include "base/strings/escape.h"
#include "base/strings/strcat.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "chrome/browser/ash/os_feedback/os_feedback_screenshot_manager.h"
#include "chrome/browser/ash/system_web_apps/system_web_app_manager.h"
#include "chrome/browser/ash/system_web_apps/test_support/system_web_app_browsertest_base.h"
#include "chrome/browser/ash/system_web_apps/test_support/system_web_app_integration_test.h"
#include "chrome/browser/ui/ash/system_web_apps/system_web_app_ui_utils.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/web_applications/test/web_app_browsertest_util.h"
#include "chrome/test/base/ui_test_utils.h"
#include "chromeos/ash/components/browser_delegate/browser_delegate.h"
#include "components/prefs/pref_service.h"
#include "components/services/app_service/public/cpp/app_launch_params.h"
#include "components/services/app_service/public/cpp/launch_result.h"
#include "components/webapps/browser/install_result_code.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/test_navigation_observer.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/aura/window.h"
#include "ui/base/base_window.h"
#include "ui/display/display.h"
#include "ui/display/screen.h"
#include "ui/display/test/display_manager_test_api.h"
#include "ui/events/event_constants.h"
#include "ui/events/test/event_generator.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/wm/core/window_util.h"
#include "url/gurl.h"

class OSFeedbackAppIntegrationTest : public ash::SystemWebAppIntegrationTest {
 public:
  OSFeedbackAppIntegrationTest() {
    feedback_url_ = GURL(ash::kChromeUIOSFeedbackUrl);
  }

 protected:
  // Find the url of the active tab of the browser if any.
  GURL FindActiveUrl(BrowserWindowInterface* browser) {
    if (browser) {
      return browser->GetTabStripModel()->GetActiveWebContents()->GetURL();
    }
    return GURL();
  }

  BrowserWindowInterface* FindFeedbackAppBrowser() {
    ash::BrowserDelegate* delegate = ash::FindSystemWebAppBrowser(
        browser()->GetProfile(), ash::SystemWebAppType::OS_FEEDBACK,
        ash::BrowserType::kApp);
    return delegate ? &delegate->GetBrowser() : nullptr;
  }

  // Launch the Feedback SWA and wait for launching is completed.
  // Returns the browser of the Feedback SWA if exists.
  BrowserWindowInterface* LaunchAndWait() {
    WaitForTestSystemAppInstall();

    content::TestNavigationObserver navigation_observer(feedback_url_);
    navigation_observer.StartWatchingNewWebContents();
    ui_test_utils::SendToOmniboxAndSubmit(browser(), feedback_url_.spec());
    navigation_observer.Wait();

    return FindFeedbackAppBrowser();
  }

  BrowserWindowInterface* ExpectFeedbackAppLaunched(const GURL& old_url) {
    // browser() tab contents should be unaffected.
    EXPECT_EQ(1, browser()->GetTabStripModel()->count());
    EXPECT_EQ(old_url, FindActiveUrl(browser()));

    // We now have two browsers, one for the chrome window, one for the Feedback
    // app.
    EXPECT_EQ(2u, GlobalBrowserCollection::GetInstance()->GetSize());
    BrowserWindowInterface* app_browser = FindFeedbackAppBrowser();
    EXPECT_TRUE(app_browser);
    EXPECT_EQ(feedback_url_, FindActiveUrl(app_browser));

    return app_browser;
  }

  void ExpectNoFeedbackAppLaunched(const GURL& old_url) {
    // browser() tab contents should be unaffected.
    EXPECT_EQ(1, browser()->tab_strip_model()->count());
    EXPECT_EQ(old_url, FindActiveUrl(browser()));

    // We now still have one browser.
    EXPECT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());

    EXPECT_EQ(nullptr, FindFeedbackAppBrowser());
  }

  void SendKeyPressAltShiftI() {
    ui::test::EventGenerator generator(ash::Shell::GetPrimaryRootWindow());
    generator.PressKeyAndModifierKeys(ui::VKEY_I,
                                      ui::EF_SHIFT_DOWN | ui::EF_ALT_DOWN);
  }

  bool LaunchFeedbackAndWaitForCallback() {
    ash::SystemAppLaunchParams params;
    params.url = feedback_url_;
    base::test::TestFuture<apps::LaunchResult> future;
    ash::LaunchSystemWebAppAsync(browser()->GetProfile(),
                                 ash::SystemWebAppType::OS_FEEDBACK, params,
                                 /*window_info=*/nullptr, future.GetCallback());
    return future.Wait();
  }

  GURL feedback_url_;
  base::HistogramTester histogram_tester_;
};

// This test verifies that the Feedback app is opened in a new browser window.
IN_PROC_BROWSER_TEST_P(OSFeedbackAppIntegrationTest, NavigateToFeedback) {
  WaitForTestSystemAppInstall();
  GURL old_url = FindActiveUrl(browser());

  LaunchAndWait();
  ExpectFeedbackAppLaunched(old_url);
}

// This test verifies that the Feedback app is opened in a new browser window.
IN_PROC_BROWSER_TEST_P(OSFeedbackAppIntegrationTest, OpenFeedbackByHotKey) {
  WaitForTestSystemAppInstall();
  GURL old_url = FindActiveUrl(browser());

  WaitForTestSystemAppInstall();

  feedback_url_ = GURL(base::StrCat(
      {ash::kChromeUIOSFeedbackUrl, "/?page_url=",
       base::EscapeQueryParamValue(old_url.spec(), /*use_plus=*/false)}));

  content::TestNavigationObserver navigation_observer(feedback_url_);
  navigation_observer.StartWatchingNewWebContents();
  // Try to press keyboard shortcut to open Feedback app.
  SendKeyPressAltShiftI();
  navigation_observer.Wait();

  ExpectFeedbackAppLaunched(old_url);

  feedback_url_ = GURL(ash::kChromeUIOSFeedbackUrl);
}

// This test verifies that the Feedback app is not opened when
// UserFeedbackAllowed is set to false.
IN_PROC_BROWSER_TEST_P(OSFeedbackAppIntegrationTest, UserFeedbackNotAllowed) {
  WaitForTestSystemAppInstall();

  browser()->GetProfile()->GetPrefs()->SetBoolean(
      ash::chrome_prefs::kUserFeedbackAllowed, false);
  GURL old_url = FindActiveUrl(browser());

  // Try to navigate to the feedback app in the browser.
  ui_test_utils::SendToOmniboxAndSubmit(browser(), feedback_url_.spec());

  ExpectNoFeedbackAppLaunched(old_url);

  // Try to press keyboard shortcut to open Feedback app.
  SendKeyPressAltShiftI();

  ExpectNoFeedbackAppLaunched(old_url);
}

// Test that the Feedback App has a default bounds of 640(height)x600(width)
// and is in the center of the screen.
IN_PROC_BROWSER_TEST_P(OSFeedbackAppIntegrationTest, DefaultWindowBounds) {
  display::test::DisplayManagerTestApi display_manager_test(
      ash::Shell::Get()->display_manager());
  display_manager_test.UpdateDisplay("1000x2000");

  BrowserWindowInterface* app_browser = LaunchAndWait();
  EXPECT_TRUE(app_browser);

  gfx::Rect work_area =
      display::Screen::Get()->GetDisplayForNewWindows().work_area();

  int expected_width = 600;
  int expected_height = 640;
  int x = (work_area.width() - expected_width) / 2;
  int y = (work_area.height() - expected_height) / 2;
  EXPECT_EQ(gfx::Rect(x, y, expected_width, expected_height),
            app_browser->GetWindow()->GetBounds());
}

// Test that when the policy UserFeedbackAllowed is true, the Feedback App
//  1) shows in launcher
//  2) shows in search
//  3) is single window
//  4) allows scripts to close the window
//  5) isn't resizable
//  6) isn't maximizable
IN_PROC_BROWSER_TEST_P(OSFeedbackAppIntegrationTest, FeedbackAppAttributes) {
  WaitForTestSystemAppInstall();

  // Check the correct attributes for Feedback App.
  auto* system_app =
      GetManager().GetSystemApp(ash::SystemWebAppType::OS_FEEDBACK);
  EXPECT_FALSE(system_app->ShouldShowInLauncher());
  EXPECT_TRUE(system_app->ShouldShowInSearchAndShelf());
  EXPECT_FALSE(system_app->ShouldShowNewWindowMenuOption());
  EXPECT_TRUE(system_app->ShouldAllowScriptsToCloseWindows());
  EXPECT_FALSE(system_app->ShouldAllowResize());
  EXPECT_FALSE(system_app->ShouldAllowMaximize());
}

// Test that when the policy UserFeedbackAllowed is false, the Feedback App
//  1) does not show in launcher
//  2) does not show in search
IN_PROC_BROWSER_TEST_P(OSFeedbackAppIntegrationTest,
                       HideInLauncherAndSearchWhenUserFeedbackNotAllowed) {
  WaitForTestSystemAppInstall();
  browser()->GetProfile()->GetPrefs()->SetBoolean(
      ash::chrome_prefs::kUserFeedbackAllowed, false);

  // Check the correct attributes for Feedback App.
  auto* system_app =
      GetManager().GetSystemApp(ash::SystemWebAppType::OS_FEEDBACK);
  EXPECT_FALSE(system_app->ShouldShowInLauncher());
  EXPECT_FALSE(system_app->ShouldShowInSearchAndShelf());
}

// Verifies that launching OS Feedback while a window is pinned does not open a
// new Feedback window, and works again after unpinning.
IN_PROC_BROWSER_TEST_P(OSFeedbackAppIntegrationTest, LaunchBlockedWhilePinned) {
  WaitForTestSystemAppInstall();
  GURL old_url = FindActiveUrl(browser());

  aura::Window* window = browser()->GetWindow()->GetNativeWindow();
  ash::PinWindow(window, /*trusted=*/true);

  ASSERT_TRUE(LaunchFeedbackAndWaitForCallback());
  EXPECT_EQ(nullptr, ash::OsFeedbackScreenshotManager::GetIfExists());
  ExpectNoFeedbackAppLaunched(old_url);

  ash::UnpinWindow(window);
  EXPECT_TRUE(LaunchAndWait());
}

// Verifies that if a window is pinned while an OS Feedback screenshot is in
// flight, the screenshot is dropped and no Feedback window opens.
IN_PROC_BROWSER_TEST_P(OSFeedbackAppIntegrationTest,
                       InFlightScreenshotDroppedWhenPinned) {
  WaitForTestSystemAppInstall();
  GURL old_url = FindActiveUrl(browser());

  std::optional<apps::AppLaunchParams> params =
      ash::CreateSystemWebAppLaunchParams(
          browser()->GetProfile(), ash::SystemWebAppType::OS_FEEDBACK,
          display::Screen::Get()->GetPrimaryDisplay().id());
  ASSERT_TRUE(params.has_value());

  // Start the launch synchronously while unpinned so TakeScreenshot() is in
  // flight, then pin before the async snapshot callback runs.
  EXPECT_EQ(nullptr,
            ash::LaunchSystemWebAppImpl(browser()->GetProfile(),
                                        ash::SystemWebAppType::OS_FEEDBACK,
                                        feedback_url_, *params));

  aura::Window* window = browser()->GetWindow()->GetNativeWindow();
  ash::PinWindow(window, /*trusted=*/true);

  // Coalesce a second callback onto the in-flight screenshot; callbacks run in
  // FIFO order, so OSFeedbackAppDelegate::OnScreenshotTaken() has already run
  // once this resolves.
  base::test::TestFuture<bool> screenshot_future;
  ash::OsFeedbackScreenshotManager::GetInstance()->TakeScreenshot(
      screenshot_future.GetCallback());
  EXPECT_TRUE(screenshot_future.Get());

  EXPECT_EQ(
      nullptr,
      ash::OsFeedbackScreenshotManager::GetInstance()->GetScreenshotData());
  ExpectNoFeedbackAppLaunched(old_url);

  ash::UnpinWindow(window);
}

// Verifies that an existing OS Feedback window is not activated while another
// window is pinned, and can be re-activated once unpinned.
IN_PROC_BROWSER_TEST_P(OSFeedbackAppIntegrationTest,
                       ExistingFeedbackNotActivatedWhilePinned) {
  BrowserWindowInterface* feedback_browser = LaunchAndWait();
  ASSERT_TRUE(feedback_browser);
  aura::Window* feedback_window =
      feedback_browser->GetWindow()->GetNativeWindow();

  aura::Window* window = browser()->GetWindow()->GetNativeWindow();
  wm::ActivateWindow(window);
  ash::PinWindow(window, /*trusted=*/true);

  ASSERT_TRUE(LaunchFeedbackAndWaitForCallback());
  EXPECT_TRUE(wm::IsActiveWindow(window));
  EXPECT_FALSE(wm::IsActiveWindow(feedback_window));

  ash::UnpinWindow(window);
  ASSERT_TRUE(LaunchFeedbackAndWaitForCallback());
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return wm::IsActiveWindow(feedback_window); }));
}

INSTANTIATE_SYSTEM_WEB_APP_MANAGER_TEST_SUITE_REGULAR_PROFILE_P(
    OSFeedbackAppIntegrationTest);
