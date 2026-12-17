// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/test/scoped_feature_list.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/webui/side_panel/reading_list/reading_list_ui.h"
#include "chrome/browser/ui/webui/top_chrome/top_chrome_webui_config.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/webui_config_map.h"
#include "content/public/common/url_constants.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/scoped_web_ui_controller_factory_registration.h"
#include "content/public/test/test_navigation_observer.h"
#include "content/public/test/web_ui_browsertest_util.h"
#include "net/dns/mock_host_resolver.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/webui/untrusted_web_ui_browsertest_util.h"
#include "url/gurl.h"
#include "url/url_constants.h"

// Tests embedder specific behavior of WebUIs.
class ChromeWebUINavigationBrowserTest : public InProcessBrowserTest {
 protected:
  void SetUpOnMainThread() override {
    host_resolver()->AddRule("*", "127.0.0.1");
    ASSERT_TRUE(embedded_test_server()->Start());
    factory_registration_ =
        std::make_unique<content::ScopedWebUIControllerFactoryRegistration>(
            &factory_);
  }

 private:
  content::TestWebUIControllerFactory factory_;
  std::unique_ptr<content::ScopedWebUIControllerFactoryRegistration>
      factory_registration_;
};

// Verify that a browser check stops websites from embeding chrome:// iframes.
// This is a copy of the DisallowEmbeddingChromeSchemeFromWebFrameBrowserCheck
// test in content/browser/webui/web_ui_navigation_browsertest.cc. We need a
// copy here because the browser side check is done by embedders.
IN_PROC_BROWSER_TEST_F(ChromeWebUINavigationBrowserTest,
                       DisallowEmbeddingChromeSchemeFromWebFrameBrowserCheck) {
  GURL main_frame_url(embedded_test_server()->GetURL("/title1.html"));
  auto* web_contents = browser()->tab_strip_model()->GetActiveWebContents();
  EXPECT_TRUE(ui_test_utils::NavigateToURL(browser(), main_frame_url));
  auto* main_frame = web_contents->GetPrimaryMainFrame();

  // Add iframe but don't navigate it to a chrome:// URL yet.
  EXPECT_TRUE(content::ExecJs(main_frame,
                              "var frame = document.createElement('iframe');\n"
                              "document.body.appendChild(frame);\n",
                              content::EXECUTE_SCRIPT_DEFAULT_OPTIONS,
                              1 /* world_id */));

  content::RenderFrameHost* child = content::ChildFrameAt(main_frame, 0);
  EXPECT_EQ("about:blank", child->GetLastCommittedURL());

  content::TestNavigationObserver observer(web_contents);
  content::PwnMessageHelper::OpenURL(
      child, content::GetWebUIURL("web-ui/title1.html?noxfo=true"));
  observer.Wait();

  // Retrieve the RenderFrameHost again since it might have been swapped.
  child = content::ChildFrameAt(main_frame, 0);
  EXPECT_EQ(content::kBlockedURL, child->GetLastCommittedURL());
}

// Verify that a browser check stops websites from embeding chrome-untrusted://
// iframes. This is a copy of the
// DisallowEmbeddingChromeUntrustedSchemeFromWebFrameBrowserCheck test in
// content/browser/webui/web_ui_navigation_browsertest.cc. We need a copy here
// because the browser side check is done by embedders.
IN_PROC_BROWSER_TEST_F(
    ChromeWebUINavigationBrowserTest,
    DisallowEmbeddingChromeUntrustedSchemeFromWebFrameBrowserCheck) {
  GURL main_frame_url(embedded_test_server()->GetURL("/title1.html"));
  auto* web_contents = browser()->tab_strip_model()->GetActiveWebContents();
  EXPECT_TRUE(ui_test_utils::NavigateToURL(browser(), main_frame_url));
  auto* main_frame = web_contents->GetPrimaryMainFrame();

  // Add iframe but don't navigate it to a chrome-untrusted:// URL yet.
  EXPECT_TRUE(content::ExecJs(main_frame,
                              "var frame = document.createElement('iframe');\n"
                              "document.body.appendChild(frame);\n",
                              content::EXECUTE_SCRIPT_DEFAULT_OPTIONS,
                              1 /* world_id */));

  content::RenderFrameHost* child = content::ChildFrameAt(main_frame, 0);
  EXPECT_EQ("about:blank", child->GetLastCommittedURL());

  content::TestNavigationObserver observer(web_contents);
  content::TestUntrustedDataSourceHeaders headers;
  headers.no_xfo = true;
  content::WebUIConfigMap::GetInstance().AddUntrustedWebUIConfig(
      std::make_unique<ui::TestUntrustedWebUIConfig>("test-iframe-host",
                                                     headers));

  content::PwnMessageHelper::OpenURL(
      child, content::GetChromeUntrustedUIURL("test-iframe-host/title1.html"));
  observer.Wait();

  // Retrieve the RenderFrameHost again since it might have been swapped.
  child = content::ChildFrameAt(main_frame, 0);
  EXPECT_EQ(content::kBlockedURL, child->GetLastCommittedURL());
}

IN_PROC_BROWSER_TEST_F(ChromeWebUINavigationBrowserTest,
                       ShouldReuseRendererWhenTopChromePagesPresent) {
  const GURL top_chrome_url1(chrome::kChromeUITabSearchURL);
  const GURL top_chrome_url2 = ReadingListUIConfig::GetURL();
  const GURL non_top_chrome_url(chrome::kChromeUIVersionURL);

  content::RenderFrameHost* top_chrome_rfh1 =
      ui_test_utils::NavigateToURL(browser(), top_chrome_url1);
  ASSERT_TRUE(top_chrome_rfh1);
  content::RenderFrameHost* top_chrome_rfh2 =
      ui_test_utils::NavigateToURLWithDisposition(
          browser(), top_chrome_url2,
          ui::mojom::WindowOpenDisposition::kNewForegroundTab,
          ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);
  ASSERT_TRUE(top_chrome_rfh2);
  content::RenderFrameHost* non_top_chrome_rfh1 =
      ui_test_utils::NavigateToURLWithDisposition(
          browser(), non_top_chrome_url,
          ui::mojom::WindowOpenDisposition::kNewForegroundTab,
          ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);
  ASSERT_TRUE(non_top_chrome_rfh1);
  content::RenderFrameHost* non_top_chrome_rfh2 =
      ui_test_utils::NavigateToURLWithDisposition(
          browser(), non_top_chrome_url,
          ui::mojom::WindowOpenDisposition::kNewForegroundTab,
          ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);
  ASSERT_TRUE(non_top_chrome_rfh2);

  content::RenderProcessHost* top_chrome_process =
      top_chrome_rfh1->GetProcess();
  content::RenderProcessHost* non_top_chrome_process1 =
      non_top_chrome_rfh1->GetProcess();
  content::RenderProcessHost* non_top_chrome_process2 =
      non_top_chrome_rfh2->GetProcess();

  // Top Chrome WebUIs share the same renderer process, while non-Top Chrome
  // WebUI tabs neither share the Top Chrome process nor share a process with
  // each other.
  EXPECT_EQ(top_chrome_process, top_chrome_rfh2->GetProcess());
  EXPECT_NE(top_chrome_process, non_top_chrome_process1);
  EXPECT_NE(top_chrome_process, non_top_chrome_process2);
  EXPECT_NE(non_top_chrome_process1, non_top_chrome_process2);
}

class ChromeWebUINavigationKillSwitchBrowserTest : public InProcessBrowserTest {
 public:
  ChromeWebUINavigationKillSwitchBrowserTest() {
    scoped_feature_list_.InitAndDisableFeature(
        features::kRemoveReadLaterTopChromeSuffix);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(ChromeWebUINavigationKillSwitchBrowserTest,
                       ReadLaterFallsBackToTopChromeSuffixWhenDisabled) {
  const GURL legacy_url(chrome::kChromeUIReadLaterTopChromeURL);
  const GURL new_url(chrome::kChromeUIReadLaterURL);

  EXPECT_EQ(ReadingListUIConfig::GetURL(), legacy_url);
  EXPECT_NE(TopChromeWebUIConfig::From(GetProfile(), legacy_url), nullptr);
  EXPECT_EQ(TopChromeWebUIConfig::From(GetProfile(), new_url), nullptr);

  content::RenderFrameHost* tab_search_rfh = ui_test_utils::NavigateToURL(
      browser(), GURL(chrome::kChromeUITabSearchURL));
  ASSERT_TRUE(tab_search_rfh);
  content::RenderFrameHost* read_later_rfh =
      ui_test_utils::NavigateToURLWithDisposition(
          browser(), legacy_url,
          ui::mojom::WindowOpenDisposition::kNewForegroundTab,
          ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);
  ASSERT_TRUE(read_later_rfh);
  EXPECT_EQ(read_later_rfh->GetLastCommittedURL(), legacy_url);
  EXPECT_EQ(tab_search_rfh->GetProcess(), read_later_rfh->GetProcess());
  EXPECT_EQ(true,
            content::EvalJs(read_later_rfh,
                            "Boolean(customElements.get('reading-list-app'))"));
}
