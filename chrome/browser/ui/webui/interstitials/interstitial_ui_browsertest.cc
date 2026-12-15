// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <string>
#include <tuple>

#include "base/strings/strcat.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/scoped_feature_list.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/devtools/devtools_window.h"
#include "chrome/browser/devtools/devtools_window_testing.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/enterprise/connectors/core/features.h"
#include "components/prefs/pref_service.h"
#include "components/safe_browsing/core/common/features.h"
#include "components/strings/grit/components_strings.h"
#include "components/webui/chrome_urls/pref_names.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_devtools_protocol_client.h"
#include "content/public/test/test_navigation_observer.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "ash/constants/ash_switches.h"
#endif

class InterstitialUITest : public InProcessBrowserTest {
 public:
  InterstitialUITest() = default;
  ~InterstitialUITest() override = default;

  void SetUpCommandLine(base::CommandLine* command_line) override {
    InProcessBrowserTest::SetUpCommandLine(command_line);

#if BUILDFLAG(IS_CHROMEOS)
    // These tests use chrome:// URLs and are written on the assumption devtools
    // are always available, so guarantee that assumption holds. Tests that
    // check if devtools can be disabled should use a test fixture without the
    // kForceDevToolsAvailable switch set.
    command_line->AppendSwitch(ash::switches::kForceDevToolsAvailable);
#endif
  }

  void SetUpOnMainThread() override {
    g_browser_process->local_state()->SetBoolean(
        chrome_urls::kInternalOnlyUisEnabled, true);
    InProcessBrowserTest::SetUpOnMainThread();
  }

 protected:
  // Tests interstitial displayed at url to verify that it has the given
  // page title and body content that is expected.
  //
  // page_title must be an exact match, while body content may appear anywhere
  // in the rendered page. Thus an empty body_text never fails. If
  // expand_details is set, body_text will also match any content hidden below
  // the fold.
  void TestInterstitial(GURL url,
                        const std::string& page_title,
                        const std::u16string& body_text,
                        bool expand_details) {
    ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));
    EXPECT_EQ(
        base::ASCIIToUTF16(page_title),
        browser()->GetTabStripModel()->GetActiveWebContents()->GetTitle());

    // Should also be able to open and close devtools.
    DevToolsWindow* window =
        DevToolsWindowTesting::OpenDevToolsWindowSync(browser(), true);
    EXPECT_TRUE(window);
    DevToolsWindowTesting::CloseDevToolsWindowSync(window);

    if (body_text.empty()) {
      return;
    }

    content::WebContents* contents =
        browser()->GetTabStripModel()->GetActiveWebContents();

    if (expand_details) {
      EXPECT_EQ(true,
                content::EvalJs(
                    contents,
                    "document.querySelector('#details-button').click(); true"));
    }

    EXPECT_GE(ui_test_utils::FindInPage(contents, body_text, true, true,
                                        nullptr, nullptr),
              1);
  }

  // Convenience function to test interstitial pages without provided body_text.
  void TestInterstitial(GURL url, const std::string& page_title) {
    TestInterstitial(url, page_title, std::u16string(),
                     /*expand_details=*/false);
  }

  // Convenience function to test interstitial pages with l10n message_ids as
  // body_text strings.
  void TestInterstitial(GURL url,
                        const std::string& page_title,
                        int message_id) {
    TestInterstitial(url, page_title, l10n_util::GetStringUTF16(message_id),
                     /*expand_details=*/false);
  }

  // Default version of TestInterstitial that uses expand_details=false.
  void TestInterstitial(GURL url,
                        const std::string& page_title,
                        const std::u16string& body_text) {
    TestInterstitial(url, page_title, body_text, /*expand_details=*/false);
  }

  // Convenience function to test interstitial pages where the body_text is
  // below the fold.
  void TestInterstitialExpandedDetails(GURL url,
                                       const std::string& page_title,
                                       const std::u16string& body_text) {
    TestInterstitial(url, page_title, body_text, /*expand_details=*/true);
  }
};

IN_PROC_BROWSER_TEST_F(InterstitialUITest, HomePage) {
  TestInterstitial(GURL("chrome://interstitials"), "Interstitials");
}

IN_PROC_BROWSER_TEST_F(InterstitialUITest, InvalidURLShouldOpenHomePage) {
  // Invalid path should open the main page:
  TestInterstitial(GURL("chrome://interstitials/--invalid--"), "Interstitials");
}

IN_PROC_BROWSER_TEST_F(InterstitialUITest,
                       InvalidURLMatchingStartOfValidURLShouldBeInvalid) {
  // Path that matches the first characters of another should be invalid
  // (and therefore open the main page).
  TestInterstitial(GURL("chrome://interstitials/ssl--invalid--"),
                   "Interstitials");
}

IN_PROC_BROWSER_TEST_F(InterstitialUITest, SSLInterstitial) {
  TestInterstitial(GURL("chrome://interstitials/ssl"), "Privacy error",
                   IDS_SSL_V2_HEADING);
}

IN_PROC_BROWSER_TEST_F(InterstitialUITest, MITMSoftwareInterstitial) {
  TestInterstitial(GURL("chrome://interstitials/mitm-software-ssl"),
                   "Privacy error", IDS_MITM_SOFTWARE_HEADING);
}

IN_PROC_BROWSER_TEST_F(InterstitialUITest, PinnedCertInterstitial) {
  TestInterstitialExpandedDetails(
      GURL("chrome://interstitials/ssl?type=hpkp_failure"), "Privacy error",
      u"NET::ERR_SSL_PINNED_KEY_NOT_IN_CERT_CHAIN");
}

IN_PROC_BROWSER_TEST_F(InterstitialUITest, CTInterstitial) {
  TestInterstitialExpandedDetails(
      GURL("chrome://interstitials/ssl?type=ct_failure"), "Privacy error",
      u"NET::ERR_CERTIFICATE_TRANSPARENCY_REQUIRED");
}

IN_PROC_BROWSER_TEST_F(InterstitialUITest, EnterpriseBlockInterstitial) {
  TestInterstitial(GURL("chrome://interstitials/enterprise-block"),
                   "Blocked by Admin", IDS_ENTERPRISE_BLOCK_HEADING);
}

IN_PROC_BROWSER_TEST_F(InterstitialUITest, EnterpriseWarnInterstitial) {
  TestInterstitial(GURL("chrome://interstitials/enterprise-warn"),
                   "Admin warning", IDS_ENTERPRISE_WARN_HEADING);
}

IN_PROC_BROWSER_TEST_F(InterstitialUITest, MalwareInterstitial) {
  TestInterstitial(GURL("chrome://interstitials/safebrowsing?type=malware"),
                   "Security error", IDS_SAFEBROWSING_HEADING);
}

IN_PROC_BROWSER_TEST_F(InterstitialUITest, PhishingInterstitial) {
  TestInterstitial(GURL("chrome://interstitials/safebrowsing?type=phishing"),
                   "Security error", IDS_SAFEBROWSING_HEADING);
}

IN_PROC_BROWSER_TEST_F(InterstitialUITest, UnwantedSoftwareInterstitial) {
  TestInterstitial(GURL("chrome://interstitials/safebrowsing?type=unwanted"),
                   "Security error", IDS_SAFEBROWSING_HEADING);
}

IN_PROC_BROWSER_TEST_F(InterstitialUITest, MalwareInterstitialQuiet) {
  TestInterstitial(
      GURL("chrome://interstitials/quietsafebrowsing?type=malware"),
      "Security error", IDS_MALWARE_WEBVIEW_HEADING);
}

IN_PROC_BROWSER_TEST_F(InterstitialUITest, PhishingInterstitialQuiet) {
  TestInterstitial(
      GURL("chrome://interstitials/quietsafebrowsing?type=phishing"),
      "Security error", IDS_PHISHING_WEBVIEW_HEADING);
}

IN_PROC_BROWSER_TEST_F(InterstitialUITest, UnwantedSoftwareInterstitialQuiet) {
  TestInterstitial(
      GURL("chrome://interstitials/quietsafebrowsing?type=unwanted"),
      "Security error", IDS_HARMFUL_WEBVIEW_HEADING);
}

IN_PROC_BROWSER_TEST_F(InterstitialUITest, BillingInterstitialQuiet) {
  TestInterstitial(
      GURL("chrome://interstitials/quietsafebrowsing?type=billing"),
      "Page may charge money", IDS_BILLING_WEBVIEW_HEADING);
}

IN_PROC_BROWSER_TEST_F(InterstitialUITest, ClientsideMalwareInterstitial) {
  TestInterstitial(
      GURL("chrome://interstitials/safebrowsing?type=clientside_malware"),
      "Security error", IDS_SAFEBROWSING_HEADING);
}

IN_PROC_BROWSER_TEST_F(InterstitialUITest, ClientsidePhishingInterstitial) {
  TestInterstitial(
      GURL("chrome://interstitials/safebrowsing?type=clientside_phishing"),
      "Security error", IDS_SAFEBROWSING_HEADING);
}

IN_PROC_BROWSER_TEST_F(InterstitialUITest, BillingInterstitial) {
  TestInterstitial(GURL("chrome://interstitials/safebrowsing?type=billing"),
                   "Page may charge money", IDS_BILLING_HEADING);
}

IN_PROC_BROWSER_TEST_F(InterstitialUITest, CaptivePortalInterstitial) {
  TestInterstitial(GURL("chrome://interstitials/captiveportal"),
                   "Connect to network");
}

IN_PROC_BROWSER_TEST_F(InterstitialUITest, CaptivePortalInterstitialWifi) {
  TestInterstitial(GURL("chrome://interstitials/captiveportal?is_wifi=1"),
                   "Connect to Wi-Fi");
}

IN_PROC_BROWSER_TEST_F(InterstitialUITest, BlockedInterceptionInterstitial) {
  TestInterstitial(GURL("chrome://interstitials/blocked-interception"),
                   "Your activity on example.com is being monitored",
                   u"Anything you type");
}

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN)
// Tests that the interstitials have the expected title and content.
IN_PROC_BROWSER_TEST_F(InterstitialUITest,
                       SupervisedUserVerificationInterstitial) {
  TestInterstitial(GURL("chrome://interstitials/supervised-user-verify"),
                   "YouTube", IDS_SUPERVISED_USER_VERIFY_PAGE_PRIMARY_HEADING);
}

IN_PROC_BROWSER_TEST_F(InterstitialUITest,
                       SupervisedUserVerificationBlockedSiteInterstitial) {
  TestInterstitial(
      GURL("chrome://interstitials/supervised-user-verify-blocked-site"),
      "Site blocked", IDS_CHILD_BLOCK_INTERSTITIAL_MESSAGE_NOT_SIGNED_IN);
}

IN_PROC_BROWSER_TEST_F(InterstitialUITest,
                       SupervisedUserVerificationSubframeInterstitial) {
  TestInterstitial(
      GURL("chrome://interstitials/supervised-user-verify-subframe"), "YouTube",
      IDS_SUPERVISED_USER_VERIFY_PAGE_SUBFRAME_YOUTUBE_HEADING);
}

IN_PROC_BROWSER_TEST_F(
    InterstitialUITest,
    SupervisedUserVerificationBlockedSiteSubframeInterstitial) {
  TestInterstitial(
      GURL("chrome://interstitials/"
           "supervised-user-verify-blocked-site-subframe"),
      "Site blocked",
      IDS_SUPERVISED_USER_VERIFY_PAGE_SUBFRAME_BLOCKED_SITE_HEADING);
}
#endif

// Tests that back button works after opening an interstitial from
// chrome://interstitials.
IN_PROC_BROWSER_TEST_F(InterstitialUITest, InterstitialBackButton) {
  content::WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(browser(), GURL("chrome://interstitials")));
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(),
                                           GURL("chrome://interstitials/ssl")));
  content::TestNavigationObserver navigation_observer(web_contents);
  chrome::GoBack(browser(), ui::mojom::WindowOpenDisposition::kCurrentTab);
  navigation_observer.Wait();
  std::u16string title;
  ui_test_utils::GetCurrentTabTitle(browser(), &title);
  EXPECT_EQ(title, u"Interstitials");
}

// Tests that view-source: works correctly on chrome://interstitials.
IN_PROC_BROWSER_TEST_F(InterstitialUITest, InterstitialViewSource) {
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), GURL("view-source:chrome://interstitials/")));
  int found;
  std::u16string expected_title = u"<title>Interstitials</title>";
  found = ui_test_utils::FindInPage(
      browser()->GetTabStripModel()->GetActiveWebContents(), expected_title,
      true, /* Forward */
      true, /* case_sensitive */
      nullptr, nullptr);
  EXPECT_EQ(found, 1);
}

// Tests that view-source: works correctly on a subpage of
// chrome://interstitials (using chrome://interstitials/ssl).

// Test is currently flaky on Windows (crbug.com/41437969)
#if BUILDFLAG(IS_WIN)
#define MAYBE_InterstitialWithPathViewSource \
  DISABLED_InterstitialWithPathViewSource
#else
#define MAYBE_InterstitialWithPathViewSource InterstitialWithPathViewSource
#endif

IN_PROC_BROWSER_TEST_F(InterstitialUITest,
                       MAYBE_InterstitialWithPathViewSource) {
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), GURL("view-source:chrome://interstitials/ssl")));
  int found;
  std::u16string expected_title = u"<title>Privacy error</title";
  found = ui_test_utils::FindInPage(
      browser()->GetTabStripModel()->GetActiveWebContents(), expected_title,
      true, /* Forward */
      true, /* case_sensitive */
      nullptr, nullptr);
  EXPECT_EQ(found, 1);
}

// Checks that the interstitial page uses correct web contents. If not, closing
// the tab might result in a freed web contents pointer and cause a crash.
// See https://crbug.com/41253835 for details.
IN_PROC_BROWSER_TEST_F(InterstitialUITest, UseCorrectWebContents) {
  int current_tab = browser()->GetTabStripModel()->active_index();
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(),
                                           GURL("chrome://interstitials/ssl")));
  // Duplicate the tab and close it.
  chrome::DuplicateTab(browser());
  EXPECT_NE(current_tab, browser()->GetTabStripModel()->active_index());
  chrome::CloseTab(browser());
  EXPECT_EQ(current_tab, browser()->GetTabStripModel()->active_index());

  // Reloading the page shouldn't cause a crash.
  chrome::Reload(browser(), ui::mojom::WindowOpenDisposition::kCurrentTab);
}

// Tests the enterprise warn and block pages with a long admin message, with
// `kEnterpriseCustomMessageImprovements` enabled or disabled.
class EnterpriseInterstitialLongMessageTest
    : public InterstitialUITest,
      public testing::WithParamInterface<
          std::tuple</*pinned_nav=*/bool, /*path=*/std::string>> {
 public:
  EnterpriseInterstitialLongMessageTest() {
    scoped_feature_list_.InitWithFeatureState(
        enterprise_connectors::kEnterpriseCustomMessageImprovements,
        pinned_nav());
  }

  bool pinned_nav() const { return std::get<0>(GetParam()); }
  GURL url() const {
    return GURL(
        base::StrCat({"chrome://interstitials/", std::get<1>(GetParam())}));
  }

  // Shows the page with a message as long as the longest one an admin can set,
  // 5,000 characters, in place of the default one.
  content::WebContents* ShowPageWithLongMessage() {
    content::WebContents* contents =
        browser()->GetTabStripModel()->GetActiveWebContents();
    EXPECT_TRUE(ui_test_utils::NavigateToURL(browser(), url()));
    EXPECT_TRUE(content::ExecJs(
        contents,
        "document.querySelector('#main-message p').textContent ="
        "    'Long text '.repeat(500);"));
    return contents;
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_P(EnterpriseInterstitialLongMessageTest, PinnedNav) {
  content::WebContents* contents = ShowPageWithLongMessage();

  // The pinned layout is for windows that don't get the mobile fixed nav.
  ASSERT_GE(content::EvalJs(contents, "window.innerWidth").ExtractInt(), 421);
  ASSERT_GE(content::EvalJs(contents, "window.innerHeight").ExtractInt(), 561);

  EXPECT_EQ(pinned_nav(), content::EvalJs(contents,
                                          "document.body.classList.contains("
                                          "    'enterprise-pinned-nav')"));

  // The message is taller than the window.
  EXPECT_EQ(true, content::EvalJs(
                      contents,
                      "document.querySelector('#main-message p')"
                      "    .getBoundingClientRect().bottom > innerHeight"));

  // With the feature, the button is visible at the top of the page. Without
  // it, the button is below the fold, as before the feature.
  constexpr char kButtonVisible[] =
      "(() => {"
      "  const r = document.querySelector('#primary-button')"
      "      .getBoundingClientRect();"
      "  return r.top >= 0 && r.bottom <= innerHeight;"
      "})()";
  EXPECT_EQ(pinned_nav(), content::EvalJs(contents, kButtonVisible));

  // At the bottom of the page, the button is visible either way.
  EXPECT_TRUE(content::ExecJs(
      contents, "window.scrollTo(0, document.body.scrollHeight);"));
  EXPECT_EQ(true, content::EvalJs(contents, kButtonVisible));
}

IN_PROC_BROWSER_TEST_P(EnterpriseInterstitialLongMessageTest,
                       ShortMessageFitsWithoutScrolling) {
  content::WebContents* contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url()));

  // The default message fits, so the page doesn't scroll.
  EXPECT_EQ(true, content::EvalJs(contents,
                                  "document.documentElement.scrollHeight <= "
                                  "    innerHeight"));
}

// With the feature, the pinned nav has 16px more space above the primary
// button, both in the fixed nav of a phone-size viewport and in the sticky nav
// of a wide window.
IN_PROC_BROWSER_TEST_P(EnterpriseInterstitialLongMessageTest,
                       SpaceAbovePrimaryButton) {
  content::WebContents* contents = ShowPageWithLongMessage();
  constexpr char kNavPosition[] =
      "getComputedStyle(document.querySelector('.nav-wrapper')).position";
  constexpr char kNavPaddingTop[] =
      "parseFloat(getComputedStyle(document.querySelector('.nav-wrapper'))"
      "    .paddingTop)";
  constexpr char kButtonOffset[] =
      "document.querySelector('#primary-button').getBoundingClientRect().top -"
      "    document.querySelector('.nav-wrapper').getBoundingClientRect().top";

  // Wide window: the sticky nav, whose 16px top padding for the fade gets
  // 16px more. Without the feature, the nav isn't pinned and has no padding.
  ASSERT_GE(content::EvalJs(contents, "innerWidth").ExtractInt(), 421);
  ASSERT_GE(content::EvalJs(contents, "innerHeight").ExtractInt(), 561);
  EXPECT_EQ(pinned_nav() ? "sticky" : "static",
            content::EvalJs(contents, kNavPosition));
  EXPECT_EQ(pinned_nav() ? 32 : 0,
            content::EvalJs(contents, kNavPaddingTop).ExtractDouble());
  const double wide_offset =
      content::EvalJs(contents, kButtonOffset).ExtractDouble();

  // Phone-size viewport (Pixel 7, 412x915): the mobile fixed nav from
  // interstitial_common.css, which only gets the extra space with the
  // feature.
  content::TestDevToolsProtocolClient devtools;
  devtools.AttachToWebContents(contents);
  base::DictValue metrics;
  metrics.Set("width", 412);
  metrics.Set("height", 915);
  metrics.Set("deviceScaleFactor", 1);
  metrics.Set("mobile", true);
  ASSERT_TRUE(devtools.SendCommandSync("Emulation.setDeviceMetricsOverride",
                                       std::move(metrics)));
  ASSERT_EQ(412, content::EvalJs(contents, "innerWidth"));
  EXPECT_EQ("fixed", content::EvalJs(contents, kNavPosition));
  EXPECT_EQ(pinned_nav() ? 16 : 0,
            content::EvalJs(contents, kNavPaddingTop).ExtractDouble());
  const double mobile_offset =
      content::EvalJs(contents, kButtonOffset).ExtractDouble();
  devtools.DetachProtocolClient();

  // The padding is above the primary button, so it moves the button down in
  // the nav by the same amount.
  EXPECT_GE(wide_offset, pinned_nav() ? 32 : 0);
  EXPECT_GE(mobile_offset, pinned_nav() ? 16 : 0);
}

INSTANTIATE_TEST_SUITE_P(
    ,
    EnterpriseInterstitialLongMessageTest,
    testing::Combine(/*pinned_nav=*/testing::Bool(),
                     /*path=*/testing::Values("enterprise-block",
                                              "enterprise-warn")));
