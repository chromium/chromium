// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <optional>

#include "base/strings/strcat.h"
#include "base/test/bind.h"
#include "base/test/metrics/user_action_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "chrome/browser/android/compositor/tab_strip_ntb_webui_host.h"
#include "chrome/browser/flags/android/chrome_feature_list.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/webui/tabstrip_ntb/tabstrip_ntb_ui.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/chrome_test_utils.h"
#include "chrome/test/base/platform_browser_test.h"
#include "chrome/test/base/web_ui_mocha_browser_test.h"
#include "components/browser_apis/tab_strip/tab_strip_service.h"
#include "components/browser_apis/tab_strip/tab_strip_service_impl.h"
#include "components/browser_apis/tab_strip/testing/injector.h"
#include "components/browser_apis/tab_strip/testing/toy_tab_strip.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/reload_type.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/content_features.h"
#include "content/public/common/url_constants.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/no_renderer_crashes_assertion.h"
#include "content/public/test/test_navigation_observer.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace tabstrip_ntb {
namespace {

class TabStripNtbBrowserTest : public WebUIMochaBrowserTest {
 protected:
  TabStripNtbBrowserTest() {
    set_test_loader_host(chrome::kChromeUITabStripNtbHost);
  }

  void SetUpOnMainThread() override {
    WebUIMochaBrowserTest::SetUpOnMainThread();
    tab_strip_service_ = std::make_unique<tabs_api::TabStripServiceImpl>(
        std::make_unique<tabs_api::testing::Injector>(tab_strip_));
  }

  void TearDownOnMainThread() override {
    if (content::WebContents* web_contents =
            chrome_test_utils::GetActiveWebContents(this)) {
      TabStripNtbUI::SetTabStripServiceForWebContents(web_contents, nullptr);
    }
    tab_strip_service_.reset();
    WebUIMochaBrowserTest::TearDownOnMainThread();
  }

  tabs_api::testing::ToyTabStrip tab_strip_;
  std::unique_ptr<tabs_api::TabStripService> tab_strip_service_;

 private:
  base::test::ScopedFeatureList scoped_feature_list_{
      chrome::android::kAndroidNewTabButtonTabstripWebUI};
};

IN_PROC_BROWSER_TEST_F(TabStripNtbBrowserTest, ServiceSetBeforeConstruction) {
  base::UserActionTester user_action_tester;
  content::WebContents* web_contents =
      chrome_test_utils::GetActiveWebContents(this);
  TabStripNtbUI::SetTabStripServiceForWebContents(web_contents,
                                                  tab_strip_service_.get());

  const GURL url(
      base::StrCat({content::kChromeUIScheme, "://",
                    chrome::kChromeUITabStripNtbHost,
                    "/test_loader.html?module=tabstrip_ntb/"
                    "new_tab_button_test.js"}));
  ASSERT_TRUE(content::NavigateToURL(web_contents, url));
  ASSERT_TRUE(RunTestOnWebContents(web_contents,
                                   "tabstrip_ntb/new_tab_button_test.js",
                                   "mocha.run()",
                                   /*skip_test_loader=*/false));

  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return tab_strip_.GetTabs().size() == 1u; }));
  EXPECT_EQ(1, user_action_tester.GetActionCount("MobileToolbarNewTab"));
}

IN_PROC_BROWSER_TEST_F(TabStripNtbBrowserTest,
                       CallsBeforeServiceIsSetAreDelivered) {
  base::UserActionTester user_action_tester;
  RunTest("tabstrip_ntb/new_tab_button_test.js",
          "runMochaTest('NewTabButtonTest', 'ClicksNewTabButton')");

  TabStripNtbUI::SetTabStripServiceForWebContents(
      chrome_test_utils::GetActiveWebContents(this), tab_strip_service_.get());

  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return tab_strip_.GetTabs().size() == 1u; }));
  EXPECT_EQ(1, user_action_tester.GetActionCount("MobileToolbarNewTab"));
}

IN_PROC_BROWSER_TEST_F(TabStripNtbBrowserTest, SetButtonVisible) {
  content::WebContents* web_contents =
      chrome_test_utils::GetActiveWebContents(this);
  ASSERT_TRUE(content::NavigateToURL(web_contents,
                                     GURL(chrome::kChromeUITabStripNtbURL)));

  constexpr char kIsButtonVisibleJs[] =
      "Boolean(document.querySelector('tabstrip-ntb-app')"
      "?.shadowRoot?.querySelector('new-tab-button')"
      "?.hasAttribute('visible'))";
  constexpr char kButtonPointerEventsJs[] =
      "getComputedStyle(document.querySelector('tabstrip-ntb-app')"
      ".shadowRoot.querySelector('new-tab-button')).pointerEvents";

  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(web_contents, kIsButtonVisibleJs).ExtractBool();
  }));
  EXPECT_EQ("auto", content::EvalJs(web_contents, kButtonPointerEventsJs));

  TabStripNtbUI::SetButtonVisibleForWebContents(web_contents, false);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !content::EvalJs(web_contents, kIsButtonVisibleJs).ExtractBool();
  }));
  EXPECT_EQ("none", content::EvalJs(web_contents, kButtonPointerEventsJs));

  TabStripNtbUI::SetButtonVisibleForWebContents(web_contents, true);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(web_contents, kIsButtonVisibleJs).ExtractBool();
  }));
  EXPECT_EQ("auto", content::EvalJs(web_contents, kButtonPointerEventsJs));
}

class TabStripNtbInitialWebUIBrowserTest : public PlatformBrowserTest {
 protected:
  TabStripNtbInitialWebUIBrowserTest() {
    scoped_feature_list_.InitWithFeatures(
        {features::kInitialWebUI,
         chrome::android::kAndroidNewTabButtonTabstripWebUI},
        /*disabled_features=*/{});
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// Tests that `chrome://tabstrip-ntb.top-chrome/` loads, reloads, and recovers
// from a renderer crash through `TabStripNtbWebUiHost` as initial WebUI
// navigations and renders `<new-tab-button>`, while loading the same URL in a
// regular tab is a regular navigation.
IN_PROC_BROWSER_TEST_F(TabStripNtbInitialWebUIBrowserTest,
                       LoadsInInitialWebUIWebContents) {
  const GURL url(chrome::kChromeUITabStripNtbURL);
  Profile* profile = chrome_test_utils::GetProfile(this);
  ASSERT_TRUE(profile);

  android::TabStripNtbWebUiHost host(
      profile, /*activity_creation_time=*/base::TimeTicks(),
      /*java_coordinator=*/nullptr);
  content::WebContents* web_contents = host.GetWebContents();
  ASSERT_TRUE(web_contents);

  auto wait_for_new_tab_button = [&]() {
    constexpr char kHasNewTabButtonJs[] =
        "Boolean(document.querySelector('tabstrip-ntb-app')"
        "?.shadowRoot?.querySelector('new-tab-button'))";
    return base::test::RunUntil([&]() {
      return content::EvalJs(web_contents, kHasNewTabButtonJs).ExtractBool();
    });
  };

  auto make_is_initial_webui_callback = [](std::optional<bool>& out) {
    return base::BindLambdaForTesting(
        [&out](content::NavigationHandle* navigation_handle) {
          if (navigation_handle->IsInPrimaryMainFrame()) {
            out = navigation_handle->IsInitialWebUINavigation();
          }
        });
  };

  auto expect_initial_webui_load = [&](auto trigger) {
    std::optional<bool> is_initial_webui;
    content::DidFinishNavigationObserver finish_observer(
        web_contents, make_is_initial_webui_callback(is_initial_webui));
    content::TestNavigationObserver observer(web_contents, 1);
    trigger();
    observer.Wait();
    EXPECT_EQ(true, is_initial_webui);
    ASSERT_TRUE(observer.last_navigation_succeeded());
    EXPECT_EQ(url, web_contents->GetLastCommittedURL());
    ASSERT_TRUE(wait_for_new_tab_button());
  };

  // First load via `TabStripNtbWebUiHost::StartLoad()` should take the initial
  // WebUI navigation fast path and render `<new-tab-button>`.
  ASSERT_NO_FATAL_FAILURE(
      expect_initial_webui_load([&]() { host.StartLoad(); }));

  // Reloading the initial WebUI `WebContents` should still be an initial WebUI
  // navigation and render `<new-tab-button>`.
  ASSERT_NO_FATAL_FAILURE(expect_initial_webui_load([&]() {
    web_contents->GetController().Reload(content::ReloadType::NORMAL,
                                         /*check_for_repost=*/false);
  }));

  // Crashing the renderer should trigger `TabStripNtbWebUiHost`'s automatic
  // reload via `StartLoad()`, which should still be an initial WebUI navigation
  // and render `<new-tab-button>`.
  ASSERT_NO_FATAL_FAILURE(expect_initial_webui_load([&]() {
    content::ScopedAllowRendererCrashes allow_crashes(web_contents);
    content::CrashTab(web_contents);
  }));

  // Navigating a regular tab to the same URL should be a regular navigation.
  content::WebContents* tab_web_contents =
      chrome_test_utils::GetActiveWebContents(this);
  ASSERT_TRUE(tab_web_contents);
  {
    std::optional<bool> is_initial_webui;
    content::DidFinishNavigationObserver finish_observer(
        tab_web_contents, make_is_initial_webui_callback(is_initial_webui));
    ASSERT_TRUE(content::NavigateToURL(tab_web_contents, url));
    EXPECT_EQ(false, is_initial_webui);
  }
}

}  // namespace
}  // namespace tabstrip_ntb
