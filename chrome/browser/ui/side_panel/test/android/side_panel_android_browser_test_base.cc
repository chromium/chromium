// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/side_panel/test/android/side_panel_android_browser_test_base.h"

#include "base/android/device_info.h"
#include "base/test/test_future.h"
#include "chrome/browser/flags/android/chrome_feature_list.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface_iterator.h"
#include "chrome/browser/ui/browser_window/public/create_browser_window.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/side_panel/android/android_side_panel_enabled_fn.h"
#include "components/tabs/public/tab_interface.h"
#include "testing/gtest/include/gtest/gtest.h"

// static:
BrowserWindowInterface*
SidePanelAndroidBrowserTestBase::GetLastActiveBrowser() {
  BrowserWindowInterface* browser =
      GlobalBrowserCollection::GetInstance()->GetLastActiveBrowser();
  CHECK(browser);
  return browser;
}

// static:
tabs::TabInterface*
SidePanelAndroidBrowserTestBase::GetActiveTabInLastActiveBrowser() {
  auto* browser = GetLastActiveBrowser();
  auto* tab_list = TabListInterface::From(browser);
  CHECK(tab_list) << "The browser window has no TabListInterface.";

  auto* tab = tab_list->GetActiveTab();
  CHECK(tab) << "No active tab.";
  return tab;
}

// static:
BrowserWindowInterface*
SidePanelAndroidBrowserTestBase::CreateBrowserWindowAsync(Profile* profile) {
  BrowserWindowCreateParams create_params = BrowserWindowCreateParams(
      BrowserWindowInterface::Type::TYPE_NORMAL, *profile,
      /*from_user_gesture=*/false);
  base::test::TestFuture<BrowserWindowInterface*> future;
  CreateBrowserWindow(std::move(create_params), future.GetCallback());
  return future.Get();
}

SidePanelAndroidBrowserTestBase::SidePanelAndroidBrowserTestBase() {
  feature_list_.InitAndEnableFeature(chrome::android::kEnableAndroidSidePanel);
}

SidePanelAndroidBrowserTestBase::~SidePanelAndroidBrowserTestBase() = default;

void SidePanelAndroidBrowserTestBase::SetUp() {
  if (!base::android::device_info::is_desktop() &&
      !base::android::device_info::is_tablet()) {
    GTEST_SKIP() << "Side panel is for large form factors; skipping the test "
                    "on others.";
  }

  // Skip all tests if Java doesn't see the side panel as enabled.
  if (!AndroidSidePanelEnabledFn::IsEnabled()) {
    GTEST_SKIP() << "Android Side Panel is disabled";
  }

  BrowserWindowAndroidBrowserTestBase::SetUp();
}
