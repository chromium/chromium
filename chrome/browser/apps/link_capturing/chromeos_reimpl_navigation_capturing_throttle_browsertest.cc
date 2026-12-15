// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/apps/link_capturing/chromeos_reimpl_navigation_capturing_throttle.h"

#include <string>

#include "ash/wm/window_pin_util.h"
#include "base/strings/string_util.h"
#include "base/test/run_until.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/apps/app_service/app_registry_cache_waiter.h"
#include "chrome/browser/apps/intent_helper/preferred_apps_test_util.h"
#include "chrome/browser/policy/chrome_policy_blocklist_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/web_applications/app_browser_controller.h"
#include "chrome/browser/ui/web_applications/test/web_app_browsertest_util.h"
#include "chrome/browser/ui/web_applications/web_app_browsertest_base.h"
#include "chrome/browser/web_applications/chromeos_web_app_experiments.h"
#include "chrome/browser/web_applications/test/web_app_install_test_utils.h"
#include "chrome/browser/web_applications/web_app_install_info.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/policy/core/browser/url_list/policy_blocklist_service.h"
#include "components/policy/core/browser/url_list/url_blocklist_manager.h"
#include "components/policy/core/browser/url_list/url_list_policy_pref_names.h"
#include "components/prefs/pref_service.h"
#include "components/webapps/common/web_app_id.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/hit_test_region_observer.h"
#include "content/public/test/test_navigation_observer.h"
#include "net/base/net_errors.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "services/network/public/mojom/web_sandbox_flags.mojom-shared.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#include "third_party/blink/public/common/input/web_mouse_event.h"
#include "ui/aura/window.h"
#include "ui/base/base_window.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "url/gurl.h"
#include "url/origin.h"

static_assert(BUILDFLAG(IS_CHROMEOS), "For ChromeOS only");

namespace apps {
namespace {

using ::testing::HasSubstr;
using ::testing::Not;

constexpr char kAppHost[] = "app.site.test";
constexpr char kSameSiteOtherHost[] = "other.site.test";
constexpr char kAttackerHost[] = "attacker.example";
constexpr char kSourceHost[] = "source.example";

class ChromeOsReimplNavigationCapturingThrottleBrowserTest
    : public web_app::WebAppBrowserTestBase {
 public:
  ChromeOsReimplNavigationCapturingThrottleBrowserTest() = default;
  ~ChromeOsReimplNavigationCapturingThrottleBrowserTest() override = default;

  void SetUpOnMainThread() override {
    web_app::WebAppBrowserTestBase::SetUpOnMainThread();

    // Enable `ChromeOsWebAppExperiments` for the installed web app so that
    // in-tab link clicks to `extended_scope_` are intercepted by
    // `ChromeOsReimplNavigationCapturingThrottle` and relaunched into a
    // standalone app window via AppService.
    extended_scope_ = embedded_https_test_server().GetURL(kAppHost, "/");
    web_app::ChromeOsWebAppExperiments::SetAlwaysEnabledForTesting();
    web_app::ChromeOsWebAppExperiments::SetScopeExtensionsForTesting(
        {extended_scope_.spec().c_str()});

    const GURL start_url =
        embedded_https_test_server().GetURL(kAppHost, "/web_apps/basic.html");
    auto web_app_info =
        web_app::WebAppInstallInfo::CreateWithStartUrlForTesting(start_url);
    web_app_info->scope =
        embedded_https_test_server().GetURL(kAppHost, "/web_apps/");
    web_app_info->user_display_mode =
        web_app::mojom::UserDisplayMode::kStandalone;
    app_id_ = web_app::test::InstallWebApp(profile(), std::move(web_app_info));

    apps::AppReadinessWaiter(profile(), app_id_).Await();
    apps_util::SetSupportedLinksPreferenceAndWait(profile(), app_id_);
  }

  void TearDownOnMainThread() override {
    web_app::ChromeOsWebAppExperiments::ClearOverridesForTesting();
    web_app::WebAppBrowserTestBase::TearDownOnMainThread();
  }

 protected:
  GURL TargetUrl() const {
    // `/echoall` is inside `extended_scope_` (`https://app.site.test/`) and
    // echoes back the request headers (including `Cookie`, `Sec-Fetch-Site`,
    // and `Referer`) inside `#request-headers`.
    return embedded_https_test_server().GetURL(kAppHost, "/echoall");
  }

  GURL AttackerUrl() const {
    return embedded_https_test_server().GetURL(kAttackerHost, "/title1.html");
  }

  GURL SourceUrl() const {
    return embedded_https_test_server().GetURL(kSourceHost, "/title1.html");
  }

  GURL SameSiteOutOfScopeUrl() const {
    return embedded_https_test_server().GetURL(kSameSiteOtherHost,
                                               "/title1.html");
  }

  void SetTestCookies() {
    ASSERT_TRUE(content::SetCookie(
        profile(), extended_scope_,
        "samesite_strict=1; SameSite=Strict; Secure; Path=/"));
    ASSERT_TRUE(
        content::SetCookie(profile(), extended_scope_,
                           "samesite_lax=1; SameSite=Lax; Secure; Path=/"));
  }

  std::string ExtractLowercasedRequestHeaders(
      content::WebContents* app_contents) {
    return base::ToLowerASCII(
        content::EvalJs(app_contents,
                        "document.getElementById('request-headers').innerText")
            .ExtractString());
  }

  // Navigates the active browser tab to `source_url`, injects an `<a
  // target="_self">` pointing to `link_url` with optional `rel` and
  // `referrer_policy`, simulates a real mouse click on it, waits for the
  // captured app window to finish loading `TargetUrl()`, and returns the
  // lowercased `#request-headers` text of the launched app's document.
  std::string ClickSelfLinkAndGetLaunchedAppHeaders(
      const GURL& source_url,
      const GURL& link_url,
      const std::string& rel,
      const std::string& referrer_policy = "") {
    EXPECT_TRUE(ui_test_utils::NavigateToURL(browser(), source_url));
    content::WebContents* source_contents =
        browser()->GetTabStripModel()->GetActiveWebContents();

    const std::string create_link_script = content::JsReplace(
        R"(
          (() => {
            const a = document.createElement('a');
            a.href = $1;
            a.target = '_self';
            a.rel = $2;
            a.referrerPolicy = $3;
            a.style.position = 'fixed';
            a.style.top = '0';
            a.style.left = '0';
            a.style.width = '100vw';
            a.style.height = '100vh';
            a.textContent = 'click me';
            document.body.appendChild(a);
          })();
        )",
        link_url, rel, referrer_policy);
    EXPECT_TRUE(content::ExecJs(source_contents, create_link_script));
    content::SimulateEndOfPaintHoldingOnPrimaryMainFrame(source_contents);

    ui_test_utils::BrowserCreatedObserver browser_created_observer;
    content::TestNavigationObserver nav_observer(TargetUrl());
    nav_observer.StartWatchingNewWebContents();

    content::SimulateMouseClick(source_contents,
                                blink::WebInputEvent::Modifiers::kNoModifiers,
                                blink::WebMouseEvent::Button::kLeft);

    BrowserWindowInterface* app_browser = browser_created_observer.Wait();
    nav_observer.Wait();

    EXPECT_TRUE(app_browser);
    EXPECT_NE(app_browser, browser());
    EXPECT_TRUE(
        web_app::AppBrowserController::IsForWebApp(app_browser, app_id_));
    // The source tab was navigated with user activation, so it remains on
    // `source_url` after the captured navigation is cancelled.
    EXPECT_EQ(source_contents->GetLastCommittedURL(), source_url);

    content::WebContents* app_contents =
        app_browser->GetTabStripModel()->GetActiveWebContents();
    EXPECT_EQ(app_contents->GetLastCommittedURL(), TargetUrl());

    return ExtractLowercasedRequestHeaders(app_contents);
  }

  webapps::AppId app_id_;
  GURL extended_scope_;
};

// Regression test for https://crbug.com/569008661: Verify that when a
// cross-site link click is intercepted by
// `ChromeOsReimplNavigationCapturingThrottle` and relaunched in a standalone
// web app window, the cross-site `initiator_origin` and sanitized `referrer`
// are preserved so `Sec-Fetch-Site` is `cross-site` and `SameSite=Strict`
// cookies are NOT attached.
IN_PROC_BROWSER_TEST_F(ChromeOsReimplNavigationCapturingThrottleBrowserTest,
                       CrossSiteLinkClickDoesNotSendSameSiteStrictCookie) {
  SetTestCookies();

  const std::string headers = ClickSelfLinkAndGetLaunchedAppHeaders(
      AttackerUrl(), TargetUrl(), /*rel=*/"");

  EXPECT_THAT(headers, HasSubstr("sec-fetch-site: cross-site"));
  EXPECT_THAT(headers, HasSubstr("samesite_lax=1"));
  EXPECT_THAT(headers, Not(HasSubstr("samesite_strict=1")));

  // Default referrer policy (`strict-origin-when-cross-origin`) strips the
  // cross-origin referrer URL to the initiator's origin.
  const std::string expected_origin_referer =
      url::Origin::Create(AttackerUrl()).GetURL().spec();
  EXPECT_THAT(headers, HasSubstr("referer: " + expected_origin_referer));
  EXPECT_THAT(headers, Not(HasSubstr("title1.html")));
}

// Regression test for https://crbug.com/569008661: Verify that a cross-site
// link with `rel="noreferrer"` omits the `Referer` header while still
// preserving the cross-site `initiator_origin` (`Sec-Fetch-Site: cross-site`)
// and blocking `SameSite=Strict` cookies.
IN_PROC_BROWSER_TEST_F(
    ChromeOsReimplNavigationCapturingThrottleBrowserTest,
    CrossSiteNoReferrerLinkClickStillPreservesCrossSiteInitiator) {
  SetTestCookies();

  const std::string headers = ClickSelfLinkAndGetLaunchedAppHeaders(
      AttackerUrl(), TargetUrl(), /*rel=*/"noreferrer");

  EXPECT_THAT(headers, HasSubstr("sec-fetch-site: cross-site"));
  EXPECT_THAT(headers, HasSubstr("samesite_lax=1"));
  EXPECT_THAT(headers, Not(HasSubstr("samesite_strict=1")));
  EXPECT_THAT(headers, Not(HasSubstr("referer:")));
}

// Regression test for https://crbug.com/569008661: Verify that a cross-site
// link click that undergoes an HTTP server redirect into the captured app scope
// (intercepted in `WillRedirectRequest()`) also preserves the cross-site
// `initiator_origin` and does not attach `SameSite=Strict` cookies.
IN_PROC_BROWSER_TEST_F(ChromeOsReimplNavigationCapturingThrottleBrowserTest,
                       CrossSiteServerRedirectDoesNotSendSameSiteStrictCookie) {
  SetTestCookies();

  const GURL redirect_url = embedded_https_test_server().GetURL(
      kAttackerHost, "/server-redirect?" + TargetUrl().spec());

  const std::string headers = ClickSelfLinkAndGetLaunchedAppHeaders(
      AttackerUrl(), redirect_url, /*rel=*/"");

  EXPECT_THAT(headers, HasSubstr("sec-fetch-site: cross-site"));
  EXPECT_THAT(headers, HasSubstr("samesite_lax=1"));
  EXPECT_THAT(headers, Not(HasSubstr("samesite_strict=1")));

  const std::string expected_origin_referer =
      url::Origin::Create(AttackerUrl()).GetURL().spec();
  EXPECT_THAT(headers, HasSubstr("referer: " + expected_origin_referer));
}

// Regression test for https://crbug.com/569008661: Verify that a cross-site
// script-initiated navigation without user gesture (`location.href = ...` with
// `EXECUTE_SCRIPT_NO_USER_GESTURE`), which triggers the dangling-WebContents
// `ClosePage()` branch in `ChromeOsReimplNavigationCapturingThrottle`,
// snapshots and preserves the cross-site `initiator_origin` and `referrer`
// before `ClosePage()` runs, and does not send `SameSite=Strict` cookies.
IN_PROC_BROWSER_TEST_F(
    ChromeOsReimplNavigationCapturingThrottleBrowserTest,
    CrossSiteScriptNavigationWithoutGestureDoesNotSendSameSiteStrictCookie) {
  SetTestCookies();

  // Open the attacker page in a second tab because the no-gesture script
  // navigation causes `IsEmptyDanglingWebContentsAfterLinkCapture()` to return
  // true and `ClosePage()` to close the navigating tab.
  ASSERT_TRUE(ui_test_utils::NavigateToURLWithDisposition(
      browser(), AttackerUrl(),
      ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP));
  ASSERT_EQ(browser()->GetTabStripModel()->count(), 2);
  content::WebContents* attacker_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  ASSERT_EQ(attacker_contents->GetLastCommittedURL(), AttackerUrl());

  ui_test_utils::BrowserCreatedObserver browser_created_observer;
  content::TestNavigationObserver nav_observer(TargetUrl());
  nav_observer.StartWatchingNewWebContents();

  ASSERT_TRUE(content::ExecJs(
      attacker_contents, content::JsReplace("location.href = $1;", TargetUrl()),
      content::EXECUTE_SCRIPT_NO_USER_GESTURE));

  BrowserWindowInterface* app_browser = browser_created_observer.Wait();
  nav_observer.Wait();

  ASSERT_TRUE(app_browser);
  EXPECT_NE(app_browser, browser());
  EXPECT_TRUE(web_app::AppBrowserController::IsForWebApp(app_browser, app_id_));

  content::WebContents* app_contents =
      app_browser->GetTabStripModel()->GetActiveWebContents();
  EXPECT_EQ(app_contents->GetLastCommittedURL(), TargetUrl());

  const std::string headers = ExtractLowercasedRequestHeaders(app_contents);

  EXPECT_THAT(headers, HasSubstr("sec-fetch-site: cross-site"));
  EXPECT_THAT(headers, HasSubstr("samesite_lax=1"));
  EXPECT_THAT(headers, Not(HasSubstr("samesite_strict=1")));

  const std::string expected_origin_referer =
      url::Origin::Create(AttackerUrl()).GetURL().spec();
  EXPECT_THAT(headers, HasSubstr("referer: " + expected_origin_referer));
  EXPECT_THAT(headers, Not(HasSubstr("title1.html")));
}

// Regression test for https://crbug.com/569008661: Verify that a same-site (but
// out-of-scope) link click that is captured into the web app window preserves
// the same-site initiator origin (`Sec-Fetch-Site: same-site`) and still sends
// both `SameSite=Lax` and `SameSite=Strict` cookies (no over-blocking).
IN_PROC_BROWSER_TEST_F(ChromeOsReimplNavigationCapturingThrottleBrowserTest,
                       SameSiteLinkClickSendsSameSiteStrictCookie) {
  SetTestCookies();

  // `other.site.test` is same-site with `app.site.test` (registrable domain
  // `site.test`), but outside the app's manifest scope and ChromeOS extended
  // scope (`https://app.site.test/`), so clicking a link to `TargetUrl()` is
  // captured into a new app window.
  const GURL same_site_source_url = SameSiteOutOfScopeUrl();
  const std::string headers = ClickSelfLinkAndGetLaunchedAppHeaders(
      same_site_source_url, TargetUrl(), /*rel=*/"");

  EXPECT_THAT(headers, HasSubstr("sec-fetch-site: same-site"));
  EXPECT_THAT(headers, HasSubstr("samesite_lax=1"));
  EXPECT_THAT(headers, HasSubstr("samesite_strict=1"));

  const std::string expected_origin_referer =
      url::Origin::Create(same_site_source_url).GetURL().spec();
  EXPECT_THAT(headers, HasSubstr("referer: " + expected_origin_referer));
  EXPECT_THAT(headers, Not(HasSubstr("title1.html")));
}

// Regression test for https://crbug.com/569008661: Verify that a cross-site
// link click with `referrerPolicy="unsafe-url"` transfers the referrer policy
// across the captured app launch and preserves the full `.../title1.html`
// referrer URL.
IN_PROC_BROWSER_TEST_F(
    ChromeOsReimplNavigationCapturingThrottleBrowserTest,
    CrossSiteLinkClickWithUnsafeUrlReferrerPolicyPreservesFullReferrer) {
  SetTestCookies();

  const std::string headers = ClickSelfLinkAndGetLaunchedAppHeaders(
      AttackerUrl(), TargetUrl(), /*rel=*/"",
      /*referrer_policy=*/"unsafe-url");

  EXPECT_THAT(headers, HasSubstr("sec-fetch-site: cross-site"));
  EXPECT_THAT(headers, HasSubstr("samesite_lax=1"));
  EXPECT_THAT(headers, Not(HasSubstr("samesite_strict=1")));
  EXPECT_THAT(headers, HasSubstr("referer: " + AttackerUrl().spec()));
}

// Regression test for https://crbug.com/569008661: Verify that when a
// navigation starts on a same-site page (`other.site.test`), redirects through
// a cross-site host (`attacker.example`), and lands in the captured app scope
// (`app.site.test`), the relaunched navigation downgrades `initiator_origin` to
// an opaque origin so `Sec-Fetch-Site` is `cross-site` and `SameSite=Strict`
// cookies are not sent.
IN_PROC_BROWSER_TEST_F(
    ChromeOsReimplNavigationCapturingThrottleBrowserTest,
    SameSiteRedirectThroughCrossSiteDowngradesInitiatorToCrossSite) {
  SetTestCookies();

  const GURL cross_site_redirect_url = embedded_https_test_server().GetURL(
      kAttackerHost, "/server-redirect?" + TargetUrl().spec());

  const std::string headers = ClickSelfLinkAndGetLaunchedAppHeaders(
      SameSiteOutOfScopeUrl(), cross_site_redirect_url, /*rel=*/"");

  EXPECT_THAT(headers, HasSubstr("sec-fetch-site: cross-site"));
  EXPECT_THAT(headers, HasSubstr("samesite_lax=1"));
  EXPECT_THAT(headers, Not(HasSubstr("samesite_strict=1")));
}

// Tests that a target="_blank" link from a sandboxed iframe to the ChromeOS
// experiment scope does not launch the app. The popup must keep its sandbox
// in a browser tab, and must not be closed for an unsandboxed app window.
IN_PROC_BROWSER_TEST_F(ChromeOsReimplNavigationCapturingThrottleBrowserTest,
                       SandboxedIframePopupDoesNotLaunchExperimentApp) {
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), AttackerUrl()));
  content::WebContents* host_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  ASSERT_EQ(true,
            content::EvalJs(host_contents, content::JsReplace(R"js(
    new Promise(resolve => {
      const iframe = document.createElement('iframe');
      iframe.id = 'sandbox_iframe';
      iframe.sandbox = 'allow-popups';
      iframe.style =
          'position: fixed; top: 0; left: 0; width: 200px; height: 200px;';
      iframe.srcdoc = '<a href="' + $1 + '" target="_blank" ' +
          'style="position: fixed; inset: 0; display: block;">open</a>';
      iframe.onload = () => resolve(true);
      document.body.appendChild(iframe);
    });
  )js",
                                                              TargetUrl())));
  content::RenderFrameHost* sandbox_subframe =
      content::ChildFrameAt(host_contents->GetPrimaryMainFrame(), 0);
  ASSERT_TRUE(sandbox_subframe);
  content::WaitForHitTestData(sandbox_subframe);

  const size_t initial_browser_count =
      GlobalBrowserCollection::GetInstance()->GetSize();
  const int initial_tab_count = browser()->GetTabStripModel()->count();

  content::TestNavigationObserver nav_observer(TargetUrl());
  nav_observer.StartWatchingNewWebContents();
  content::SimulateMouseClickOrTapElementWithId(host_contents,
                                                "sandbox_iframe");
  nav_observer.Wait();
  ASSERT_TRUE(nav_observer.last_navigation_succeeded());

  EXPECT_EQ(initial_browser_count,
            GlobalBrowserCollection::GetInstance()->GetSize());
  EXPECT_EQ(initial_tab_count + 1, browser()->GetTabStripModel()->count());
  content::WebContents* popup_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  ASSERT_NE(popup_contents, host_contents);
  EXPECT_EQ(TargetUrl(), popup_contents->GetLastCommittedURL());
  EXPECT_TRUE(popup_contents->GetPrimaryMainFrame()->IsSandboxed(
      network::mojom::WebSandboxFlags::kOrigin));
  EXPECT_TRUE(
      popup_contents->GetPrimaryMainFrame()->GetLastCommittedOrigin().opaque());
}

// Verifies that the URLBlocklist policy blocks a navigation before link
// capturing can cancel it and launch an external app window.
IN_PROC_BROWSER_TEST_F(ChromeOsReimplNavigationCapturingThrottleBrowserTest,
                       PolicyBlocklistBlocksNavigationBeforeLinkCapture) {
  profile()->GetPrefs()->SetList(policy::policy_prefs::kUrlBlocklist,
                                 base::ListValue().Append(kAppHost));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return ChromePolicyBlocklistServiceFactory::GetForProfile(profile())
               ->GetURLBlocklistState(TargetUrl()) ==
           policy::URLBlocklist::URL_IN_BLOCKLIST;
  }));

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), SourceUrl()));
  ASSERT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());
  ASSERT_EQ(1, browser()->GetTabStripModel()->count());

  content::WebContents* contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  content::TestNavigationObserver nav_observer(contents);
  ASSERT_TRUE(content::ExecJs(
      contents, content::JsReplace("location.href = $1;", TargetUrl()),
      content::EXECUTE_SCRIPT_NO_USER_GESTURE));
  nav_observer.Wait();

  EXPECT_FALSE(nav_observer.last_navigation_succeeded());
  EXPECT_EQ(net::ERR_BLOCKED_BY_ADMINISTRATOR,
            nav_observer.last_net_error_code());
  EXPECT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());
  EXPECT_EQ(1, browser()->GetTabStripModel()->count());
  EXPECT_FALSE(web_app::AppBrowserController::IsForWebApp(browser(), app_id_));
}

// Verifies that the URLBlocklist policy blocks a server redirect into the app
// scope before link capturing can launch the app in WillRedirectRequest().
IN_PROC_BROWSER_TEST_F(ChromeOsReimplNavigationCapturingThrottleBrowserTest,
                       PolicyBlocklistBlocksServerRedirectBeforeLinkCapture) {
  profile()->GetPrefs()->SetList(policy::policy_prefs::kUrlBlocklist,
                                 base::ListValue().Append(kAppHost));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return ChromePolicyBlocklistServiceFactory::GetForProfile(profile())
               ->GetURLBlocklistState(TargetUrl()) ==
           policy::URLBlocklist::URL_IN_BLOCKLIST;
  }));

  // The first hop is not blocked, so only the redirect target hits the
  // policy and the capture logic.
  const GURL redirect_url = embedded_https_test_server().GetURL(
      kSourceHost, "/server-redirect?" + TargetUrl().spec());
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), SourceUrl()));
  ASSERT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());
  ASSERT_EQ(1, browser()->GetTabStripModel()->count());

  content::WebContents* contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  content::TestNavigationObserver nav_observer(contents);
  ASSERT_TRUE(content::ExecJs(
      contents, content::JsReplace("location.href = $1;", redirect_url),
      content::EXECUTE_SCRIPT_NO_USER_GESTURE));
  nav_observer.Wait();

  EXPECT_FALSE(nav_observer.last_navigation_succeeded());
  EXPECT_EQ(net::ERR_BLOCKED_BY_ADMINISTRATOR,
            nav_observer.last_net_error_code());
  EXPECT_EQ(TargetUrl(), nav_observer.last_navigation_url());
  EXPECT_EQ(TargetUrl(), contents->GetLastCommittedURL());
  EXPECT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());
  EXPECT_EQ(1, browser()->GetTabStripModel()->count());
  EXPECT_FALSE(web_app::AppBrowserController::IsForWebApp(browser(), app_id_));
}

// Verifies that `ChromeOsReimplNavigationCapturingThrottle` skips app
// capturing while the browser is in locked fullscreen, and resumes capturing
// once unlocked.
IN_PROC_BROWSER_TEST_F(ChromeOsReimplNavigationCapturingThrottleBrowserTest,
                       NavigationCapturingSkippedWhileLocked) {
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), SourceUrl()));
  content::WebContents* source_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  ASSERT_TRUE(content::ExecJs(source_contents, content::JsReplace(
                                                   R"(
            (() => {
              const a = document.createElement('a');
              a.href = $1;
              a.target = '_self';
              a.style.position = 'fixed';
              a.style.top = '0';
              a.style.left = '0';
              a.style.width = '100vw';
              a.style.height = '100vh';
              a.textContent = 'click me';
              document.body.appendChild(a);
            })();
          )",
                                                   TargetUrl())));
  content::SimulateEndOfPaintHoldingOnPrimaryMainFrame(source_contents);

  aura::Window* locked_window = browser()->GetWindow()->GetNativeWindow();
  ash::PinWindow(locked_window, /*trusted=*/true);

  content::TestNavigationObserver nav_observer(source_contents);
  content::SimulateMouseClick(source_contents,
                              blink::WebInputEvent::Modifiers::kNoModifiers,
                              blink::WebMouseEvent::Button::kLeft);
  nav_observer.Wait();

  EXPECT_TRUE(nav_observer.last_navigation_succeeded());
  EXPECT_EQ(TargetUrl(), source_contents->GetLastCommittedURL());
  EXPECT_EQ(1u, GlobalBrowserCollection::GetInstance()->GetSize());
  EXPECT_FALSE(web_app::AppBrowserController::IsForWebApp(browser(), app_id_));

  ash::UnpinWindow(locked_window);

  // Once unlocked, clicking the same link captures into an app window.
  ClickSelfLinkAndGetLaunchedAppHeaders(SourceUrl(), TargetUrl(), /*rel=*/"");
  EXPECT_EQ(2u, GlobalBrowserCollection::GetInstance()->GetSize());
}

}  // namespace
}  // namespace apps
