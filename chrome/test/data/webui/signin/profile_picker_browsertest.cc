// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/profiles/profile_picker.h"

#include <string>

#include "chrome/browser/browser_process.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/profiles/profile_test_util.h"
#include "chrome/browser/ui/profiles/profile_ui_test_utils.h"
#include "chrome/browser/ui/webui/signin/profile_picker_handler.h"
#include "chrome/browser/ui/webui/signin/profile_picker_ui.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/web_ui_mocha_browser_test.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_ui.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "ui/views/controls/webview/webview.h"
#include "url/gurl.h"

class ProfilePickerBrowserTest : public WebUIMochaBrowserTest {
 protected:
  ProfilePickerBrowserTest() {
    set_test_loader_host(chrome::kChromeUIProfilePickerHost);
  }

  // WebUIMochaBrowserTest:
  Profile* GetProfileForSetup() override {
    return &profiles::testing::CreateProfileSync(
        g_browser_process->profile_manager(),
        ProfileManager::GetSystemProfilePath());
  }

  void SetUpOnMainThread() override {
    // Run base setup before opening the picker so `chrome://webui-test` is
    // registered and DevTools code coverage observes the picker's navigation.
    WebUIMochaBrowserTest::SetUpOnMainThread();
    ProfilePicker::Show(ProfilePicker::Params::FromEntryPoint(
        ProfilePicker::EntryPoint::kProfileMenuManageProfiles));
    profiles::testing::WaitForPickerLoadStop(
        GURL(chrome::kChromeUIProfilePickerUrl));
  }

  void TearDownOnMainThread() override {
    ProfilePicker::Hide();
    profiles::testing::WaitForPickerClosed();
    WebUIMochaBrowserTest::TearDownOnMainThread();
  }

  void RunProfilePickerTest(const std::string& file,
                            const std::string& trigger) {
    content::WebContents* web_contents = GetPickerWebContents();
    ASSERT_TRUE(web_contents);

    // Clear the live app and disable the C++ handler so async profile updates
    // cannot interfere with the Mocha tests.
    ASSERT_TRUE(content::ExecJs(
        web_contents,
        "document.body.innerHTML = window.trustedTypes.emptyHTML;"));
    web_contents->GetWebUI()
        ->GetController()
        ->GetAs<ProfilePickerUI>()
        ->GetProfilePickerHandlerForTesting()
        ->DisallowJavascript();

    // The picker loads `chrome://profile-picker` directly rather than
    // `test_loader.html`, so have `WebUIMochaBrowserTest` inject Mocha and
    // `file`.
    ASSERT_TRUE(RunTestOnWebContents(web_contents, file, trigger,
                                     /*skip_test_loader=*/true));
  }

 private:
  content::WebContents* GetPickerWebContents() {
    views::WebView* web_view = ProfilePicker::GetWebViewForTesting();
    return web_view ? web_view->GetWebContents() : nullptr;
  }
};

using ProfilePickerTest = ProfilePickerBrowserTest;

IN_PROC_BROWSER_TEST_F(ProfilePickerTest, ProfileTypeChoice) {
  RunProfilePickerTest("signin/profile_type_choice_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(ProfilePickerTest, App) {
  RunProfilePickerTest("signin/profile_picker_app_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(ProfilePickerTest, MainView) {
  RunProfilePickerTest("signin/profile_picker_main_view_test.js",
                       "runMochaSuite('ProfilePickerMainViewTest');");
}

IN_PROC_BROWSER_TEST_F(ProfilePickerTest, ProfilesReordering) {
  RunProfilePickerTest("signin/profile_picker_main_view_test.js",
                       "runMochaSuite('ProfilePickerProfilesReorderingTest');");
}

IN_PROC_BROWSER_TEST_F(ProfilePickerTest, ProfileCardMenu) {
  RunProfilePickerTest("signin/profile_card_menu_test.js", "mocha.run()");
}

IN_PROC_BROWSER_TEST_F(ProfilePickerTest, ProfileSwitch) {
  RunProfilePickerTest("signin/profile_switch_test.js", "mocha.run()");
}
