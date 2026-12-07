// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/chrome_pages.h"

#include <memory>

#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/signin/signin_view_controller.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/webui/signin/signin_url_utils.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/signin/public/base/signin_switches.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "url/gurl.h"

namespace chrome {

// The param is whether kReplaceManageProfileWithDialog is enabled.
class ShowEditProfileBrowserTest : public InProcessBrowserTest,
                                   public testing::WithParamInterface<bool> {
 public:
  ShowEditProfileBrowserTest() {
    feature_list_.InitWithFeatureState(
        switches::kReplaceManageProfileWithDialog,
        ReplaceManageProfileWithDialog());
  }

 protected:
  bool ReplaceManageProfileWithDialog() const { return GetParam(); }

  // Expects the edit profile dialog if `kReplaceManageProfileWithDialog` is
  // enabled, and chrome://settings/manageProfile otherwise.
  void ExpectDialogOrSettingsPage(int expected_tab_count) {
    SigninViewController* controller = SigninViewController::From(browser());
    if (ReplaceManageProfileWithDialog()) {
      ASSERT_TRUE(
          base::test::RunUntil([&] { return controller->ShowsModalDialog(); }));
      EXPECT_EQ(GetProfileCustomizationStyle(
                    controller->GetModalDialogWebContentsForTesting()
                        ->GetVisibleURL()),
                ProfileCustomizationStyle::kEditProfile);
      EXPECT_EQ(browser()->GetTabStripModel()->count(), expected_tab_count);
      controller->CloseModalSignin();
    } else {
      content::WebContents* web_contents =
          browser()->GetTabStripModel()->GetActiveWebContents();
      ASSERT_TRUE(base::test::RunUntil([&] {
        return web_contents->GetVisibleURL() ==
               GURL("chrome://settings/manageProfile");
      }));
      content::WaitForLoadStop(web_contents);
      EXPECT_FALSE(controller->ShowsModalDialog());
    }
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Opens the edit profile dialog if kReplaceManageProfileWithDialog is enabled,
// and chrome://settings/manageProfile otherwise.
IN_PROC_BROWSER_TEST_P(ShowEditProfileBrowserTest, OpensDialogOrSettingsPage) {
  const int tab_count = browser()->GetTabStripModel()->count();
  ShowEditProfile(browser());

  ExpectDialogOrSettingsPage(tab_count);
}

// Nothing is shown for an Incognito browser: neither the edit profile dialog if
// `kReplaceManageProfileWithDialog` is enabled, nor
// chrome://settings/manageProfile otherwise.
IN_PROC_BROWSER_TEST_P(ShowEditProfileBrowserTest, IncognitoBrowser) {
  BrowserWindowInterface* incognito_browser = CreateIncognitoBrowser();
  const int incognito_tab_count =
      incognito_browser->GetTabStripModel()->count();
  const int regular_tab_count = browser()->GetTabStripModel()->count();
  const GURL regular_url =
      browser()->GetTabStripModel()->GetActiveWebContents()->GetVisibleURL();

  ShowEditProfile(incognito_browser);

  if (ReplaceManageProfileWithDialog()) {
    EXPECT_FALSE(
        SigninViewController::From(incognito_browser)->ShowsModalDialog());
  } else {
    // chrome://settings/manageProfile is not opened, neither in the Incognito
    // browser nor in the regular browser (where Settings opened from
    // Incognito are redirected).
    EXPECT_EQ(incognito_browser->GetTabStripModel()->count(),
              incognito_tab_count);
    EXPECT_EQ(browser()->GetTabStripModel()->count(), regular_tab_count);
    EXPECT_EQ(
        browser()->GetTabStripModel()->GetActiveWebContents()->GetVisibleURL(),
        regular_url);
  }
}

// Called with web contents that are not a tab of a browser, nothing happens.
IN_PROC_BROWSER_TEST_P(ShowEditProfileBrowserTest, ForWebContentsNotInBrowser) {
  const int tab_count = browser()->GetTabStripModel()->count();
  std::unique_ptr<content::WebContents> web_contents =
      content::WebContents::Create(
          content::WebContents::CreateParams(browser()->GetProfile()));

  ShowEditProfileForWebContents(*web_contents);

  EXPECT_FALSE(SigninViewController::From(browser())->ShowsModalDialog());
  EXPECT_EQ(browser()->GetTabStripModel()->count(), tab_count);
}

// The "openEditProfile" WebUI message of chrome://settings shows the UI on top
// of the settings tab.
IN_PROC_BROWSER_TEST_P(ShowEditProfileBrowserTest, FromSettingsWebUIMessage) {
  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(browser(), GURL("chrome://settings/")));
  const int tab_count = browser()->GetTabStripModel()->count();

  ASSERT_TRUE(
      content::ExecJs(browser()->GetTabStripModel()->GetActiveWebContents(),
                      "chrome.send('openEditProfile');"));

  ExpectDialogOrSettingsPage(tab_count);
}

INSTANTIATE_TEST_SUITE_P(,
                         ShowEditProfileBrowserTest,
                         testing::Bool(),
                         [](const testing::TestParamInfo<bool>& info) {
                           return info.param ? "Dialog" : "SettingsPage";
                         });

}  // namespace chrome
