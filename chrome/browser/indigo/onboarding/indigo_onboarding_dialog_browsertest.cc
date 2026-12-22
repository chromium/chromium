// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/indigo/onboarding/indigo_onboarding_dialog.h"

#include "base/functional/callback_helpers.h"
#include "base/strings/escape.h"
#include "base/test/bind.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/public/tab_dialog_manager.h"
#include "chrome/browser/ui/tabs/public/tab_features.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/interaction/interactive_browser_test.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/page_navigator.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/web_contents_delegate.h"
#include "content/public/common/content_switches.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_navigation_observer.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/test/ui_controls.h"
#include "ui/views/controls/webview/webview.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget.h"
#include "url/gurl.h"

namespace indigo {
namespace {

DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kDialogWebContentsId);
DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kNewTabId);

MATCHER_P2(SizeIsInRange, min_size, max_size, "") {
  return arg.width() >= min_size.width() && arg.width() <= max_size.width() &&
         arg.height() >= min_size.height() && arg.height() <= max_size.height();
}

content::OpenURLParams RendererOpenURLParams(
    content::RenderFrameHost* initiator,
    const GURL& url,
    ui::mojom::WindowOpenDisposition disposition) {
  content::OpenURLParams params(url, content::Referrer(),
                                initiator->GetFrameTreeNodeId(), disposition,
                                ui::PAGE_TRANSITION_LINK,
                                /*is_renderer_initiated=*/true);
  params.initiator_frame_token = initiator->GetFrameToken();
  params.initiator_process_id = initiator->GetProcess()->GetDeprecatedID();
  params.initiator_origin = initiator->GetLastCommittedOrigin();
  return params;
}

class IndigoOnboardingDialogBrowserTest : public InteractiveBrowserTest {
 public:
  IndigoOnboardingDialogBrowserTest() {
    feature_list_.InitAndEnableFeatureWithParameters(
        features::kIndigo,
        {{features::kIndigoSkipEnterpriseCheck.name, "true"}});
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    InteractiveBrowserTest::SetUpCommandLine(command_line);
    command_line->AppendSwitchASCII(switches::kIsolateOrigins,
                                    "http://isolated.com");
  }

 protected:
  void SetUpOnMainThread() override {
    InteractiveBrowserTest::SetUpOnMainThread();
    ASSERT_TRUE(embedded_test_server()->Start());
  }

  void OpenDialog(tabs::TabInterface& tab, const GURL& url) {
    dialog_ = IndigoOnboardingDialog::Show(
        tab, url,
        base::BindLambdaForTesting([&](const OnboardingResult& result) {
          closed_ = true;
          last_result_ = result;
          dialog_.reset();
        }));
  }

  bool WasDialogClosed() const { return closed_; }

  std::unique_ptr<IndigoOnboardingDialog> dialog_;
  bool closed_ = false;
  OnboardingResult last_result_;
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(IndigoOnboardingDialogBrowserTest, ShowAndClose) {
  tabs::TabInterface* tab = browser()->GetActiveTabInterface();
  ASSERT_TRUE(tab);

  const GURL example_url("https://www.example.com/");
  RunTestSequence(
      Do([&]() { OpenDialog(*tab, example_url); }),
      WaitForShow(IndigoOnboardingDialog::kWebViewId),
      CheckView(
          IndigoOnboardingDialog::kWebViewId,
          [](views::WebView* web_view) { return web_view->GetPreferredSize(); },
          SizeIsInRange(gfx::Size(448, 100), gfx::Size(448, 960))),
      CheckView(IndigoOnboardingDialog::kWebViewId,
                [](views::WebView* web_view) { return web_view->HasFocus(); }),
      Do([&]() { dialog_->Close(); }),
      WaitForHide(IndigoOnboardingDialog::kWebViewId),
      Check([&]() { return WasDialogClosed(); }));
}

IN_PROC_BROWSER_TEST_F(IndigoOnboardingDialogBrowserTest, SendsRequestHeader) {
  tabs::TabInterface* tab = browser()->GetActiveTabInterface();
  ASSERT_TRUE(tab);

  const GURL onboarding_url("about:blank");
  RunTestSequence(Do([&]() { OpenDialog(*tab, onboarding_url); }),
                  WaitForShow(IndigoOnboardingDialog::kWebViewId),
                  InstrumentNonTabWebView(kDialogWebContentsId,
                                          IndigoOnboardingDialog::kWebViewId),
                  WaitForWebContentsReady(kDialogWebContentsId, onboarding_url),
                  CheckView(
                      IndigoOnboardingDialog::kWebViewId,
                      [](views::WebView* web_view) {
                        content::NavigationEntry* entry =
                            web_view->GetWebContents()
                                ->GetController()
                                .GetLastCommittedEntry();
                        return entry ? entry->GetExtraHeaders() : std::string();
                      },
                      testing::HasSubstr("X-Chrome-Onboarding: ?1")));
}

IN_PROC_BROWSER_TEST_F(IndigoOnboardingDialogBrowserTest, JSWindowClose) {
  tabs::TabInterface* tab = browser()->GetActiveTabInterface();
  ASSERT_TRUE(tab);

  const GURL onboarding_url = embedded_test_server()->GetURL("/empty.html");
  RunTestSequence(Do([&]() { OpenDialog(*tab, onboarding_url); }),
                  WaitForShow(IndigoOnboardingDialog::kWebViewId),
                  InstrumentNonTabWebView(kDialogWebContentsId,
                                          IndigoOnboardingDialog::kWebViewId),
                  WaitForWebContentsReady(kDialogWebContentsId, onboarding_url),
                  ExecuteJs(kDialogWebContentsId, "() => window.close()",
                            ExecuteJsMode::kFireAndForget),
                  WaitForHide(IndigoOnboardingDialog::kWebViewId),
                  Check([&]() { return WasDialogClosed(); }));
}

// Test clicking a link with target="_blank". This verifies the
// WebContentsDelegate::AddNewContents implementation.
IN_PROC_BROWSER_TEST_F(IndigoOnboardingDialogBrowserTest,
                       ClickTargetBlankLink) {
  tabs::TabInterface* tab = browser()->GetActiveTabInterface();
  ASSERT_TRUE(tab);

  const GURL onboarding_url =
      embedded_test_server()->GetURL("/link_new_page.html");

  RunTestSequence(
      Do([&]() { OpenDialog(*tab, onboarding_url); }),
      WaitForShow(IndigoOnboardingDialog::kWebViewId),
      InstrumentNonTabWebView(kDialogWebContentsId,
                              IndigoOnboardingDialog::kWebViewId),
      WaitForWebContentsReady(kDialogWebContentsId, onboarding_url),
      InstrumentNextTab(kNewTabId),
      ClickElement(kDialogWebContentsId, DeepQuery{"#new-page-link"})
          .SetMustRemainVisible(false),
      WaitForWebContentsReady(
          kNewTabId, embedded_test_server()->GetURL("/link_new_page.html")));
}

// Test middle-clicking a link. This verifies the
// WebContentsDelegate::OpenURLFromTab implementation.
IN_PROC_BROWSER_TEST_F(IndigoOnboardingDialogBrowserTest, MiddleClickLink) {
  tabs::TabInterface* tab = browser()->GetActiveTabInterface();
  ASSERT_TRUE(tab);

  const GURL onboarding_url = embedded_test_server()->GetURL("/links.html");

  RunTestSequence(
      Do([&]() { OpenDialog(*tab, onboarding_url); }),
      WaitForShow(IndigoOnboardingDialog::kWebViewId),
      InstrumentNonTabWebView(kDialogWebContentsId,
                              IndigoOnboardingDialog::kWebViewId),
      WaitForWebContentsReady(kDialogWebContentsId, onboarding_url),
      InstrumentNextTab(kNewTabId),
      ClickElement(kDialogWebContentsId, DeepQuery{"#title1"},
                   ui_controls::MIDDLE)
          .SetMustRemainVisible(false),
      WaitForWebContentsReady(kNewTabId,
                              embedded_test_server()->GetURL("/title1.html")));
}

IN_PROC_BROWSER_TEST_F(IndigoOnboardingDialogBrowserTest,
                       SetResultBeforeClose) {
  tabs::TabInterface* tab = browser()->GetActiveTabInterface();
  ASSERT_TRUE(tab);

  const GURL onboarding_url = embedded_test_server()->GetURL("/empty.html");
  RunTestSequence(
      Do([&]() { OpenDialog(*tab, onboarding_url); }),
      WaitForShow(IndigoOnboardingDialog::kWebViewId),
      InstrumentNonTabWebView(kDialogWebContentsId,
                              IndigoOnboardingDialog::kWebViewId),
      WaitForWebContentsReady(kDialogWebContentsId, onboarding_url),
      CheckJsResult(kDialogWebContentsId,
                    "() => typeof window.chromeOnboarding", "object"),
      ExecuteJs(kDialogWebContentsId,
                R"js(
                  () => {
                    window.chromeOnboarding.acknowledgeChromeDisclaimer();
                    window.close();
                  }
                )js",
                ExecuteJsMode::kFireAndForget),
      WaitForHide(IndigoOnboardingDialog::kWebViewId),
      Check([&]() { return WasDialogClosed(); }),
      Check([&]() { return last_result_.acknowledge_chrome_disclaimer; }));
}

// Ensure that a dictionary parameter passed to this function is ignored.
// This just protects our ability to add more to this function in the future if
// needed, since this aspect of gin bindings isn't obvious.
IN_PROC_BROWSER_TEST_F(IndigoOnboardingDialogBrowserTest,
                       AcknowledgeWithParam) {
  GURL onboarding_url = embedded_test_server()->GetURL("/empty.html");
  tabs::TabInterface* tab = browser()->GetActiveTabInterface();

  RunTestSequence(Do([&]() { OpenDialog(*tab, onboarding_url); }),
                  WaitForShow(IndigoOnboardingDialog::kWebViewId),
                  InstrumentNonTabWebView(kDialogWebContentsId,
                                          IndigoOnboardingDialog::kWebViewId),
                  WaitForWebContentsReady(kDialogWebContentsId, onboarding_url),
                  ExecuteJs(kDialogWebContentsId,
                            R"js(
                  () => {
                    window.chromeOnboarding.acknowledgeChromeDisclaimer({});
                    window.close();
                  }
                )js",
                            ExecuteJsMode::kFireAndForget),
                  WaitForHide(IndigoOnboardingDialog::kWebViewId),
                  Check([&]() { return WasDialogClosed(); }), Check([&]() {
                    return last_result_.acknowledge_chrome_disclaimer;
                  }));
}

// Tests that acknowledging the disclaimer works after the onboarding dialog
// navigates to an isolated origin (i.e. a RenderFrameHost swap occurs during
// the initial navigation).
IN_PROC_BROWSER_TEST_F(IndigoOnboardingDialogBrowserTest, CrossRfhNavigation) {
  GURL onboarding_url =
      embedded_test_server()->GetURL("isolated.com", "/empty.html");
  tabs::TabInterface* tab = browser()->GetActiveTabInterface();

  RunTestSequence(
      Do([&]() { OpenDialog(*tab, onboarding_url); }),
      WaitForShow(IndigoOnboardingDialog::kWebViewId),
      InstrumentNonTabWebView(kDialogWebContentsId,
                              IndigoOnboardingDialog::kWebViewId),
      WaitForWebContentsReady(kDialogWebContentsId, onboarding_url),
      CheckJsResult(kDialogWebContentsId,
                    "() => typeof window.chromeOnboarding", "object"),
      ExecuteJs(kDialogWebContentsId,
                R"js(
                  () => {
                    window.chromeOnboarding.acknowledgeChromeDisclaimer();
                    window.close();
                  }
                )js",
                ExecuteJsMode::kFireAndForget),
      WaitForHide(IndigoOnboardingDialog::kWebViewId),
      Check([&]() { return WasDialogClosed(); }),
      Check([&]() { return last_result_.acknowledge_chrome_disclaimer; }));
}

IN_PROC_BROWSER_TEST_F(IndigoOnboardingDialogBrowserTest, CloseOnTabReload) {
  tabs::TabInterface* tab = browser()->GetActiveTabInterface();
  ASSERT_TRUE(tab);

  const GURL example_url("https://www.example.com/");
  RunTestSequence(Do([&]() { OpenDialog(*tab, example_url); }),
                  WaitForShow(IndigoOnboardingDialog::kWebViewId),
                  Do(base::BindLambdaForTesting([&]() {
                    content::WaitForLoadStop(
                        browser()->GetTabStripModel()->GetActiveWebContents());
                  })),
                  PressButton(kReloadButtonElementId),
                  WaitForHide(IndigoOnboardingDialog::kWebViewId),
                  Check([&]() { return WasDialogClosed(); }));
}

// A renderer-initiated current-tab request from a subframe (e.g. from
// WindowClient.navigate()) navigates that frame, not the tab under the dialog.
IN_PROC_BROWSER_TEST_F(IndigoOnboardingDialogBrowserTest,
                       CurrentTabRequestStaysInDialog) {
  tabs::TabInterface* tab = browser()->GetActiveTabInterface();
  ASSERT_TRUE(tab);
  const GURL tab_url = tab->GetContents()->GetLastCommittedURL();
  const GURL onboarding_url = embedded_test_server()->GetURL("/iframe.html");
  const GURL target_url = embedded_test_server()->GetURL("/title2.html");

  RunTestSequence(
      Do([&]() { OpenDialog(*tab, onboarding_url); }),
      WaitForShow(IndigoOnboardingDialog::kWebViewId),
      InstrumentNonTabWebView(kDialogWebContentsId,
                              IndigoOnboardingDialog::kWebViewId),
      WaitForWebContentsReady(kDialogWebContentsId, onboarding_url),
      WithView(IndigoOnboardingDialog::kWebViewId,
               [&](views::WebView* web_view) {
                 content::WebContents* contents = web_view->GetWebContents();
                 content::RenderFrameHost* subframe =
                     content::ChildFrameAt(contents, 0);
                 ASSERT_TRUE(subframe);
                 content::TestNavigationObserver observer(contents);
                 contents->GetDelegate()->OpenURLFromTab(
                     contents,
                     RendererOpenURLParams(
                         subframe, target_url,
                         ui::mojom::WindowOpenDisposition::kCurrentTab),
                     base::DoNothing());
                 observer.Wait();
                 EXPECT_EQ(contents->GetLastCommittedURL(), onboarding_url);
                 subframe = content::ChildFrameAt(contents, 0);
                 ASSERT_TRUE(subframe);
                 EXPECT_EQ(subframe->GetLastCommittedURL(), target_url);
               }),
      CheckResult([&]() { return tab->GetContents()->GetLastCommittedURL(); },
                  tab_url),
      CheckResult([&]() { return browser()->GetTabStripModel()->count(); }, 1));
}

}  // namespace
}  // namespace indigo
