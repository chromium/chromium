// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/toolbar/test_support/webui_element_test_support.h"

#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/views/toolbar/test_support/app_menu_test_accessor.h"
#include "chrome/browser/ui/views/toolbar/webui_toolbar_web_view_test_base.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/pref_names.h"
#include "chrome/common/webui_url_constants.h"
#include "components/prefs/pref_service.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/content_features.h"
#include "content/public/test/browser_test.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/webui/tracked_element/tracked_element_web_ui.h"
#include "url/gurl.h"

namespace {

// Tests `WebUIElementTestSupport` against an active WebUI toolbar.
class WebUIElementTestSupportBrowserTest : public WebUIToolbarWebViewTestBase {
 public:
  WebUIElementTestSupportBrowserTest()
      : WebUIToolbarWebViewTestBase(
            /*enabled=*/{features::kInitialWebUI, features::kWebUIToolbar,
                         features::kWebUIReloadButton,
                         features::kWebUIHomeButton,
                         features::kWebUIAvatarButton,
                         features::kWebUIAppMenuButton,
                         features::kWebUILocationBar,
                         features::kSkipIPCChannelPausingForNonGuests,
                         features::kWebUIInProcessResourceLoadingV2},
            /*disabled=*/{}) {}

  // Pins the Home button in prefs and waits for its WebUI tracked element.
  ui::TrackedElement* ShowHomeButton() {
    browser()->GetProfile()->GetPrefs()->SetBoolean(prefs::kShowHomeButton,
                                                    /*value=*/true);
    return WebUIElementTestSupport::WaitForElementShown(
        browser(), kToolbarHomeButtonElementId);
  }
};

IN_PROC_BROWSER_TEST_F(WebUIElementTestSupportBrowserTest,
                       ResolvesToolbarWebViewAndWebContents) {
  EXPECT_NE(nullptr, WebUIElementTestSupport::GetToolbarWebView(browser()));
  EXPECT_NE(nullptr, WebUIElementTestSupport::GetToolbarWebContents(browser()));
  EXPECT_EQ(nullptr, WebUIElementTestSupport::GetToolbarWebView(
                         /*browser=*/nullptr));
}

IN_PROC_BROWSER_TEST_F(WebUIElementTestSupportBrowserTest,
                       WaitsForElementShownAndHidden) {
  WebUIElementTestSupport home_button(browser(), {"#home"},
                                      kToolbarHomeButtonElementId);
  EXPECT_FALSE(home_button.IsElementTrackedVisible());

  browser()->GetProfile()->GetPrefs()->SetBoolean(prefs::kShowHomeButton,
                                                  /*value=*/true);
  EXPECT_TRUE(home_button.WaitForVisible());
  EXPECT_NE(nullptr, home_button.GetTrackedWebUIElement());

  browser()->GetProfile()->GetPrefs()->SetBoolean(prefs::kShowHomeButton,
                                                  /*value=*/false);
  EXPECT_TRUE(home_button.WaitForHidden());
  EXPECT_FALSE(home_button.IsElementTrackedVisible());

  // A null ElementIdentifier returns false instead of being treated as hidden.
  EXPECT_FALSE(WebUIElementTestSupport::WaitForElementHidden(
      browser(), ui::ElementIdentifier()));
}

IN_PROC_BROWSER_TEST_F(WebUIElementTestSupportBrowserTest,
                       ReadsElementPropertiesAndComputedColor) {
  WebUIElementTestSupport app_menu(browser(), {"#app-menu"},
                                   kToolbarAppMenuButtonElementId);
  ASSERT_TRUE(app_menu.WaitForVisible());

  EXPECT_TRUE(app_menu.IsPresentInDom());
  EXPECT_TRUE(app_menu.IsButtonEnabled());
  EXPECT_FALSE(app_menu.GetAriaLabel().empty());
  EXPECT_FALSE(app_menu.GetTooltipText().empty());
  EXPECT_NE(SK_ColorTRANSPARENT,
            app_menu.GetComputedColor("color", SK_ColorTRANSPARENT));
}

IN_PROC_BROWSER_TEST_F(WebUIElementTestSupportBrowserTest,
                       ReadsOverflowButtonWithoutButtonId) {
  WebUIElementTestSupport overflow_button(browser(), {"#overflow"});
  ASSERT_TRUE(overflow_button.IsPresentInDom());

  EXPECT_TRUE(overflow_button.IsButtonEnabled());
  EXPECT_FALSE(overflow_button.GetAriaLabel().empty());
  EXPECT_FALSE(overflow_button.GetTooltipText().empty());
}

IN_PROC_BROWSER_TEST_F(WebUIElementTestSupportBrowserTest,
                       ReadsContentSettingIconChipAndLabel) {
  ASSERT_TRUE(WebUIElementTestSupport::FlushToolbarPipes(browser()));
  ASSERT_TRUE(content::ExecJs(
      WebUIElementTestSupport::GetToolbarWebContents(browser()), R"((() => {
        const app = document.querySelector('toolbar-app');
        const next = structuredClone(app.toolbarState_);
        next.locationBarState.contentSettingImageStates = [{
          type: 0,
          isBlocked: true,
          tooltip: 'Cookies blocked',
          accessibilityString: 'Blocked cookies',
          shouldRunAnimation: false,
          explanatoryString: 'Blocked',
          identifier: {nativeIdentifier: '', secondaryIdentifier: ''},
        }];
        app.toolbarState_ = next;
      })())"));

  WebUIElementTestSupport content_setting(
      browser(),
      {"location-bar", "content-settings-icons", "content-setting-icon"});
  ASSERT_TRUE(content_setting.IsPresentInDom());
  EXPECT_TRUE(content_setting.HasButtonAttribute("outset-focus-ring"));
  EXPECT_EQ("Blocked cookies", content_setting.GetAriaLabel());
  EXPECT_EQ("Cookies blocked", content_setting.GetTooltipText());
  EXPECT_EQ(u"Blocked", content_setting.GetText());
}

IN_PROC_BROWSER_TEST_F(WebUIElementTestSupportBrowserTest,
                       AwaitsPendingLitUpdatesAcrossNestedShadowRoots) {
  WebUIElementTestSupport location_icon(
      browser(), {"location-bar", "location-icon"}, kLocationIconElementId);
  ASSERT_TRUE(location_icon.WaitForVisible());
  ASSERT_TRUE(WebUIElementTestSupport::FlushToolbarPipes(browser()));

  // Defer `scheduleUpdate` across macrotasks on each nested host before
  // mutating `toolbar-app` state so `updateComplete` remains pending across
  // `ExecJs` task boundaries until `EvalOnElement` awaits each shadow level.
  ASSERT_TRUE(content::ExecJs(location_icon.GetWebContents(),
                              R"((() => {
        const delayScheduleUpdate = (host) => {
          const orig = host.scheduleUpdate.bind(host);
          host.scheduleUpdate = async () => {
            await new Promise(resolve => setTimeout(resolve, 15));
            return orig();
          };
        };
        const app = document.querySelector('toolbar-app');
        const locBar = app.shadowRoot.querySelector('location-bar');
        const locIcon = locBar.shadowRoot.querySelector('location-icon');
        delayScheduleUpdate(app);
        delayScheduleUpdate(locBar);
        delayScheduleUpdate(locIcon);
        const next = structuredClone(app.toolbarState_);
        next.locationBarState.lhsChipsState.securityChip.text = 'Not secure';
        app.toolbarState_ = next;
      })())",
                              content::EXECUTE_SCRIPT_NO_RESOLVE_PROMISES));
  EXPECT_TRUE(location_icon.EvalBool("el => el.hasText"));
  EXPECT_EQ(u"Not secure", location_icon.EvalU16String("el => el.state.text"));
}

IN_PROC_BROWSER_TEST_F(WebUIElementTestSupportBrowserTest,
                       PressesTrackedElementAndFlushesPipes) {
  ui::TrackedElement* const app_menu_el =
      WebUIElementTestSupport::WaitForElementShown(
          browser(), kToolbarAppMenuButtonElementId);
  ASSERT_NE(nullptr, app_menu_el);

  AppMenuTestAccessor app_menu(browser());
  ASSERT_FALSE(app_menu.IsMenuShowing());

  WebUIElementTestSupport::PressTrackedElement(browser(), app_menu_el);
  EXPECT_TRUE(app_menu.IsMenuShowing());
  app_menu.CloseMenu();
}

IN_PROC_BROWSER_TEST_F(WebUIElementTestSupportBrowserTest,
                       FlushesBrowserControlsPipeOnPress) {
  PrefService* const prefs = browser()->GetProfile()->GetPrefs();
  prefs->SetBoolean(prefs::kHomePageIsNewTabPage, /*value=*/false);
  prefs->SetString(prefs::kHomePage, chrome::kChromeUIVersionURL);
  ui::TrackedElement* const home_el = ShowHomeButton();
  ASSERT_NE(nullptr, home_el);

  WebUIElementTestSupport::PressTrackedElement(browser(), home_el);
  EXPECT_EQ(
      GURL(chrome::kChromeUIVersionURL),
      browser()->GetTabStripModel()->GetActiveWebContents()->GetVisibleURL());
}

}  // namespace
