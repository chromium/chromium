// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ash/webui/eche_app_ui/url_constants.h"
#include "chrome/browser/ash/system_web_apps/system_web_app_manager.h"
#include "chrome/browser/ash/system_web_apps/test_support/system_web_app_integration_test.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/test/base/ui_test_utils.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/test_navigation_observer.h"
#include "net/base/net_errors.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

class EcheAppIntegrationTest : public ash::SystemWebAppIntegrationTest {};

IN_PROC_BROWSER_TEST_P(EcheAppIntegrationTest, HiddenInLauncherAndSearch) {
  WaitForTestSystemAppInstall();

  // Check system_web_app_manager has the correct attributes for Eche App.
  auto* system_app = GetManager().GetSystemApp(ash::SystemWebAppType::ECHE);
  EXPECT_FALSE(system_app->ShouldShowInLauncher());
  EXPECT_FALSE(system_app->ShouldShowInSearchAndShelf());
  EXPECT_FALSE(system_app->ShouldCaptureNavigations());
}

IN_PROC_BROWSER_TEST_P(EcheAppIntegrationTest,
                       DoesNotCaptureOrLoadInBrowserTab) {
  WaitForTestSystemAppInstall();

  ASSERT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());
  content::WebContents* tab_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  content::TestNavigationObserver navigation_observer(tab_contents);

  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), GURL(ash::eche_app::kChromeUIEcheAppURL)));

  EXPECT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());
  EXPECT_FALSE(navigation_observer.last_navigation_succeeded());
  EXPECT_EQ(net::ERR_BLOCKED_BY_CLIENT,
            navigation_observer.last_net_error_code());
}

INSTANTIATE_SYSTEM_WEB_APP_MANAGER_TEST_SUITE_REGULAR_PROFILE_P(
    EcheAppIntegrationTest);
