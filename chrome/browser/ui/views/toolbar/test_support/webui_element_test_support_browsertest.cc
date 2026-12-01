// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/toolbar/test_support/webui_element_test_support.h"

#include <string_view>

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
#include "content/public/test/browser_test_utils.h"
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

  // Returns a `WebUIElementTestSupport` targeting the tracked app menu button
  // after waiting for it to become visible.
  WebUIElementTestSupport WaitForTrackedAppMenu() {
    auto app_menu = WebUIElementTestSupport::ForTrackedOrMatchingElement(
        browser(), kToolbarAppMenuButtonElementId);
    EXPECT_TRUE(app_menu.WaitForVisible());
    EXPECT_NE(nullptr, app_menu.GetWebContents());
    return app_menu;
  }

  // Flushes toolbar Mojo pipes, defers `scheduleUpdate` across nested toolbar
  // hosts, and sets the security chip text so `updateComplete` stays pending
  // across the `ExecJs` boundary.
  [[nodiscard]] ::testing::AssertionResult
  SetSecurityChipTextWithDeferredLitUpdates(std::string_view text) {
    if (auto res = WebUIElementTestSupport::FlushToolbarPipes(browser());
        !res) {
      return res;
    }
    content::WebContents* const web_contents =
        WebUIElementTestSupport::GetToolbarWebContents(browser());
    if (!web_contents) {
      return ::testing::AssertionFailure() << "no WebUI toolbar WebContents";
    }
    // Defer `scheduleUpdate` across macrotasks on each nested host before
    // mutating `toolbar-app` state so `updateComplete` remains pending across
    // `ExecJs` task boundaries until `EvalOnElement` awaits each shadow level.
    return content::ExecJs(web_contents,
                           content::JsReplace(R"((() => {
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
          next.locationBarState.lhsChipsState.securityChip.text = $1;
          app.toolbarState_ = next;
        })())",
                                              text),
                           content::EXECUTE_SCRIPT_NO_RESOLVE_PROMISES);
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
  ASSERT_TRUE(SetSecurityChipTextWithDeferredLitUpdates("Not secure"));
  EXPECT_TRUE(location_icon.EvalBool("el => el.hasText"));
  EXPECT_EQ(u"Not secure", location_icon.EvalU16String("el => el.state.text"));
}

IN_PROC_BROWSER_TEST_F(WebUIElementTestSupportBrowserTest,
                       ResolvesViaTrackedElementAndFindDeepFallback) {
  WebUIElementTestSupport by_tracked = WaitForTrackedAppMenu();
  EXPECT_TRUE(by_tracked.IsPresentInDom());

  // Non-null but currently untracked ElementIdentifier falls back to findDeep.
  auto by_untracked_id_fallback =
      WebUIElementTestSupport::ForTrackedOrMatchingElement(
          browser(), kToolbarHomeButtonElementId, "e => e.id === 'app-menu'");
  EXPECT_EQ(nullptr, by_untracked_id_fallback.GetTrackedWebUIElement());
  EXPECT_TRUE(by_untracked_id_fallback.IsPresentInDom());
  EXPECT_FALSE(by_untracked_id_fallback.GetAriaLabel().empty());

  auto icon_by_predicate = WebUIElementTestSupport::ForTrackedOrMatchingElement(
      browser(), ui::ElementIdentifier(), "e => e.tagName === 'LOCATION-ICON'");
  ASSERT_TRUE(SetSecurityChipTextWithDeferredLitUpdates("Dangerous"));
  EXPECT_EQ(u"Dangerous",
            icon_by_predicate.EvalU16String("el => el.state.text"));
}

IN_PROC_BROWSER_TEST_F(WebUIElementTestSupportBrowserTest,
                       DoesNotFallbackWhenTrackedCallbackReturnsNull) {
  auto app_menu = WebUIElementTestSupport::ForTrackedOrMatchingElement(
      browser(), kToolbarAppMenuButtonElementId, "e => e.id === 'app-menu'");
  ASSERT_TRUE(app_menu.WaitForVisible());
  EXPECT_FALSE(
      app_menu
          .EvalOnElement("el => { window.__evalCount = "
                         "(window.__evalCount || 0) + 1; return null; }")
          .has_value());
  EXPECT_EQ(1,
            content::EvalJs(app_menu.GetWebContents(), "window.__evalCount"));
}

IN_PROC_BROWSER_TEST_F(WebUIElementTestSupportBrowserTest,
                       DetectsAndFinishesSubtreeAndPseudoElementAnimations) {
  WebUIElementTestSupport app_menu = WaitForTrackedAppMenu();
  content::WebContents* const wc = app_menu.GetWebContents();
  ASSERT_TRUE(WebUIElementTestSupport::FinishAnimations(wc));
  EXPECT_FALSE(app_menu.IsAnimating());

  // Start a long-running Web Animation inside a nested shadow root.
  ASSERT_TRUE(app_menu.EvalBool(R"(el => {
    const btn = el.shadowRoot?.querySelector('#button');
    if (!btn) return false;
    btn.animate([{opacity: 0.5}, {opacity: 1}], {duration: 60000}); return true;
  })"));
  EXPECT_TRUE(app_menu.IsAnimating());

  // `custom_wait_js` runs in its own async scope with `findDeep` available, so
  // declaring `const anims` and returning early must not break finishing.
  EXPECT_TRUE(WebUIElementTestSupport::FinishAnimations(
      wc,
      "const anims = findDeep(document.body, e => e.id === 'app-menu');"
      "if (!anims) throw new Error('app-menu not found'); return;"));
  EXPECT_FALSE(app_menu.IsAnimating());

  // Start a long-running Web Animation on a host `::before` pseudo-element.
  ASSERT_TRUE(app_menu.EvalBool(R"(el => {
    const style = document.createElement('style');
    style.textContent = '#app-menu::before { content: ""; }';
    el.getRootNode().appendChild(style);
    el.animate([{opacity: 0.5}, {opacity: 1}],
               {duration: 60000, pseudoElement: '::before'}); return true;
  })"));
  EXPECT_TRUE(app_menu.IsAnimating());
  EXPECT_TRUE(WebUIElementTestSupport::FinishAnimations(wc));
  EXPECT_FALSE(app_menu.IsAnimating());
  EXPECT_FALSE(
      WebUIElementTestSupport::FinishAnimations(/*web_contents=*/nullptr));
}

IN_PROC_BROWSER_TEST_F(WebUIElementTestSupportBrowserTest,
                       FinishAnimationsFastForwardsInfiniteAnimations) {
  WebUIElementTestSupport app_menu = WaitForTrackedAppMenu();
  content::WebContents* const wc = app_menu.GetWebContents();
  ASSERT_TRUE(app_menu.EvalBool(R"(el => {
    const kf = [{opacity: 0.5}, {opacity: 1}];
    window.__timedInf = el.animate(kf, {duration: 500, iterations: Infinity});
    window.__autoInf = el.animate(kf, {iterations: Infinity}); return true;
  })"));
  EXPECT_TRUE(WebUIElementTestSupport::FinishAnimations(wc));
  EXPECT_EQ(true, content::EvalJs(wc, R"(
    const ok = window.__timedInf.currentTime >= 500;
    window.__timedInf.cancel(); window.__autoInf.cancel(); ok)"));
}

IN_PROC_BROWSER_TEST_F(WebUIElementTestSupportBrowserTest,
                       FinishAnimationsPropagatesNonInvalidStateErrors) {
  WebUIElementTestSupport app_menu = WaitForTrackedAppMenu();
  ASSERT_TRUE(app_menu.EvalBool(R"(el => {
    const a = el.animate([{opacity: 0.5}, {opacity: 1}], {duration: 60000});
    a.finish = () => { throw new TypeError('boom'); }; return true;
  })"));
  EXPECT_FALSE(
      WebUIElementTestSupport::FinishAnimations(app_menu.GetWebContents()));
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
