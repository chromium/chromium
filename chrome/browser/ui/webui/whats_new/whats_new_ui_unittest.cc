// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/whats_new/whats_new_ui.h"

#include <memory>
#include <utility>

#include "base/location.h"
#include "base/run_loop.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/test_tab_strip_model_delegate.h"
#include "chrome/browser/ui/webui/whats_new/whats_new_fetcher.h"
#include "chrome/browser/ui/webui/whats_new/whats_new_util.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_ui.h"
#include "content/public/common/content_features.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_renderer_host.h"
#include "net/base/net_errors.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

class WhatsNewUITest : public ChromeRenderViewHostTestHarness {
 public:
  void SetUp() override {
    feature_list_.InitWithFeatures(
        {whats_new::kForceEnabled, whats_new::kCrossOriginCspMitigation}, {});
    ChromeRenderViewHostTestHarness::SetUp();
    tab_strip_model_delegate_.SetBrowserWindowInterface(
        &browser_window_interface_);
    tab_strip_model_ =
        std::make_unique<TabStripModel>(&tab_strip_model_delegate_, profile());
    ON_CALL(browser_window_interface_, GetProfile())
        .WillByDefault(testing::Return(profile()));
    ON_CALL(browser_window_interface_, GetTabStripModel())
        .WillByDefault(testing::Return(tab_strip_model_.get()));
  }

  void TearDown() override {
    if (tab_strip_model_) {
      tab_strip_model_->CloseAllTabs();
      tab_strip_model_.reset();
    }
    ChromeRenderViewHostTestHarness::TearDown();
  }

 protected:
  content::WebContents* AddTabWithURL(const GURL& url) {
    std::unique_ptr<content::WebContents> contents = CreateTestWebContents();
    content::WebContents* raw_contents = contents.get();
    tab_strip_model_->AppendWebContents(std::move(contents),
                                        /*foreground=*/true);
    content::NavigationSimulator::NavigateAndCommitFromBrowser(raw_contents,
                                                               url);
    return raw_contents;
  }

  content::WebContents* OpenWhatsNewTab(const GURL& url) {
    content::WebContents* web_contents = AddTabWithURL(url);
    EXPECT_TRUE(web_contents->GetWebUI());
    EXPECT_TRUE(web_contents->GetWebUI()->GetController()->GetAs<WhatsNewUI>());
    return web_contents;
  }

  void SimulateSubframeError(content::RenderFrameHost* parent_rfh,
                             net::Error error_code) {
    content::RenderFrameHost* child_rfh =
        content::RenderFrameHostTester::For(parent_rfh)->AppendChild("content");
    auto navigation = content::NavigationSimulator::CreateRendererInitiated(
        GURL("https://www.google.com/chrome/whats-new/?version=160"),
        child_rfh);
    navigation->Start();
    navigation->Redirect(GURL("https://captive-portal.example/login"));
    navigation->Fail(error_code);
    navigation->CommitErrorPage();
  }

  void FlushCurrentTaskRunner() {
    base::RunLoop run_loop;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }

  TabStripModel* tab_strip_model() { return tab_strip_model_.get(); }

  base::test::ScopedFeatureList feature_list_;
  const tabs::TabModel::PreventFeatureInitializationForTesting
      prevent_tab_feature_initialization_;
  TestTabStripModelDelegate tab_strip_model_delegate_;
  std::unique_ptr<TabStripModel> tab_strip_model_;
  testing::NiceMock<MockBrowserWindowInterface> browser_window_interface_;
  base::HistogramTester histogram_tester_;
};

TEST_F(WhatsNewUITest, AutoOpenCspBlockClosesTabWhenMultipleTabsOpen) {
  AddTabWithURL(GURL("about:blank"));
  content::WebContents* web_contents =
      OpenWhatsNewTab(whats_new::GetWebUIStartupURL());
  ASSERT_EQ(2, tab_strip_model()->count());

  SimulateSubframeError(web_contents->GetPrimaryMainFrame(),
                        net::ERR_BLOCKED_BY_CSP);
  ASSERT_TRUE(base::test::RunUntil(
      [this]() { return tab_strip_model()->count() == 1; }));

  EXPECT_EQ(1, tab_strip_model()->count());
  EXPECT_EQ(GURL("about:blank"),
            tab_strip_model()->GetActiveWebContents()->GetVisibleURL());
  histogram_tester_.ExpectUniqueSample(
      "WhatsNew.LoadEvent", whats_new::LoadEvent::kLoadFailAndCloseTab, 1);
}

TEST_F(WhatsNewUITest, AutoOpenCspBlockAfterReplaceStateStillClosesTab) {
  AddTabWithURL(GURL("about:blank"));
  content::WebContents* web_contents =
      OpenWhatsNewTab(whats_new::GetWebUIStartupURL());
  ASSERT_EQ(2, tab_strip_model()->count());

  // Simulate WhatsNewAppElement calling history.replaceState(..., '/'),
  // which strips ?auto=true before the iframe navigation finishes.
  auto same_doc = content::NavigationSimulator::CreateRendererInitiated(
      GURL(chrome::kChromeUIWhatsNewURL), web_contents->GetPrimaryMainFrame());
  same_doc->CommitSameDocument();
  ASSERT_EQ(GURL(chrome::kChromeUIWhatsNewURL), web_contents->GetVisibleURL());

  SimulateSubframeError(web_contents->GetPrimaryMainFrame(),
                        net::ERR_BLOCKED_BY_CSP);
  ASSERT_TRUE(base::test::RunUntil(
      [this]() { return tab_strip_model()->count() == 1; }));

  EXPECT_EQ(1, tab_strip_model()->count());
  histogram_tester_.ExpectUniqueSample(
      "WhatsNew.LoadEvent", whats_new::LoadEvent::kLoadFailAndCloseTab, 1);
}

TEST_F(WhatsNewUITest, AutoOpenCspBlockFallsBackToNtpWhenOnlyTab) {
  content::WebContents* web_contents =
      OpenWhatsNewTab(whats_new::GetWebUIStartupURL());
  ASSERT_EQ(1, tab_strip_model()->count());

  SimulateSubframeError(web_contents->GetPrimaryMainFrame(),
                        net::ERR_BLOCKED_BY_CSP);
  ASSERT_TRUE(base::test::RunUntil([web_contents]() {
    return web_contents->GetController().GetPendingEntry() != nullptr;
  }));

  EXPECT_EQ(1, tab_strip_model()->count());
  content::NavigationEntry* pending_entry =
      web_contents->GetController().GetPendingEntry();
  ASSERT_TRUE(pending_entry);
  EXPECT_EQ(GURL(chrome::kChromeUINewTabURL), pending_entry->GetVirtualURL());
  auto ntp_navigation = content::NavigationSimulator::CreateFromPending(
      web_contents->GetController());
  ASSERT_TRUE(ntp_navigation);
  ntp_navigation->Commit();

  EXPECT_EQ(GURL(chrome::kChromeUINewTabURL), web_contents->GetVisibleURL());
  EXPECT_EQ(1, web_contents->GetController().GetEntryCount());
  EXPECT_FALSE(web_contents->GetController().CanGoBack());
  histogram_tester_.ExpectUniqueSample(
      "WhatsNew.LoadEvent", whats_new::LoadEvent::kLoadFailAndFallbackToNtp, 1);
}

TEST_F(WhatsNewUITest, ReloadAfterReplaceStateClearsAutoOpen) {
  base::test::ScopedFeatureList disable_render_document;
  disable_render_document.InitAndDisableFeature(features::kRenderDocument);

  AddTabWithURL(GURL("about:blank"));
  content::WebContents* web_contents =
      OpenWhatsNewTab(whats_new::GetWebUIStartupURL());
  ASSERT_EQ(2, tab_strip_model()->count());
  WhatsNewUI* initial_controller =
      web_contents->GetWebUI()->GetController()->GetAs<WhatsNewUI>();
  ASSERT_TRUE(initial_controller);

  // Simulate WhatsNewAppElement calling history.replaceState(..., '/'),
  // then the user reloading the page.
  auto same_doc = content::NavigationSimulator::CreateRendererInitiated(
      GURL(chrome::kChromeUIWhatsNewURL), web_contents->GetPrimaryMainFrame());
  same_doc->CommitSameDocument();
  ASSERT_EQ(GURL(chrome::kChromeUIWhatsNewURL), web_contents->GetVisibleURL());

  content::NavigationSimulator::Reload(web_contents);
  ASSERT_TRUE(web_contents->GetWebUI());
  EXPECT_EQ(initial_controller,
            web_contents->GetWebUI()->GetController()->GetAs<WhatsNewUI>());

  SimulateSubframeError(web_contents->GetPrimaryMainFrame(),
                        net::ERR_BLOCKED_BY_CSP);
  FlushCurrentTaskRunner();

  EXPECT_EQ(2, tab_strip_model()->count());
  EXPECT_EQ(GURL(chrome::kChromeUIWhatsNewURL), web_contents->GetVisibleURL());
  histogram_tester_.ExpectTotalCount("WhatsNew.LoadEvent", 0);
}

TEST_F(WhatsNewUITest, AutoOpenCspBlockIgnoredAfterNavigationAway) {
  AddTabWithURL(GURL("about:blank"));
  content::WebContents* web_contents =
      OpenWhatsNewTab(whats_new::GetWebUIStartupURL());
  ASSERT_EQ(2, tab_strip_model()->count());

  // Trigger ERR_BLOCKED_BY_CSP on the iframe (which queues
  // HandleAutoOpenCspBlock), then navigate away before the posted task runs.
  SimulateSubframeError(web_contents->GetPrimaryMainFrame(),
                        net::ERR_BLOCKED_BY_CSP);
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents, GURL("https://example.com/"));
  FlushCurrentTaskRunner();

  EXPECT_EQ(2, tab_strip_model()->count());
  EXPECT_EQ(GURL("https://example.com/"), web_contents->GetVisibleURL());
  histogram_tester_.ExpectTotalCount("WhatsNew.LoadEvent", 0);
}

TEST_F(WhatsNewUITest, ManualOpenCspBlockDoesNotCloseOrRedirectTab) {
  AddTabWithURL(GURL("about:blank"));
  content::WebContents* web_contents =
      OpenWhatsNewTab(GURL(chrome::kChromeUIWhatsNewURL));
  ASSERT_EQ(2, tab_strip_model()->count());

  SimulateSubframeError(web_contents->GetPrimaryMainFrame(),
                        net::ERR_BLOCKED_BY_CSP);
  FlushCurrentTaskRunner();

  EXPECT_EQ(2, tab_strip_model()->count());
  EXPECT_EQ(GURL(chrome::kChromeUIWhatsNewURL), web_contents->GetVisibleURL());
  histogram_tester_.ExpectTotalCount("WhatsNew.LoadEvent", 0);
}

TEST_F(WhatsNewUITest, AutoOpenNonCspErrorDoesNotCloseTab) {
  AddTabWithURL(GURL("about:blank"));
  content::WebContents* web_contents =
      OpenWhatsNewTab(whats_new::GetWebUIStartupURL());
  ASSERT_EQ(2, tab_strip_model()->count());

  SimulateSubframeError(web_contents->GetPrimaryMainFrame(), net::ERR_FAILED);
  FlushCurrentTaskRunner();

  EXPECT_EQ(2, tab_strip_model()->count());
  histogram_tester_.ExpectTotalCount("WhatsNew.LoadEvent", 0);
}

TEST_F(WhatsNewUITest, AutoOpenNestedSubframeCspBlockDoesNotCloseTab) {
  AddTabWithURL(GURL("about:blank"));
  content::WebContents* web_contents =
      OpenWhatsNewTab(whats_new::GetWebUIStartupURL());
  ASSERT_EQ(2, tab_strip_model()->count());

  // First load the top-level iframe successfully, then fail a nested subframe
  // inside it with ERR_BLOCKED_BY_CSP.
  content::RenderFrameHost* child_rfh =
      content::RenderFrameHostTester::For(web_contents->GetPrimaryMainFrame())
          ->AppendChild("content");
  auto child_nav = content::NavigationSimulator::CreateRendererInitiated(
      GURL("https://www.google.com/chrome/whats-new/?version=160"), child_rfh);
  child_nav->Commit();

  SimulateSubframeError(child_nav->GetFinalRenderFrameHost(),
                        net::ERR_BLOCKED_BY_CSP);
  FlushCurrentTaskRunner();

  EXPECT_EQ(2, tab_strip_model()->count());
  histogram_tester_.ExpectTotalCount("WhatsNew.LoadEvent", 0);
}

TEST_F(WhatsNewUITest, AutoOpenCspBlockDoesNothingWhenFeatureDisabled) {
  base::test::ScopedFeatureList disabled_feature;
  disabled_feature.InitAndDisableFeature(whats_new::kCrossOriginCspMitigation);

  AddTabWithURL(GURL("about:blank"));
  content::WebContents* web_contents =
      OpenWhatsNewTab(whats_new::GetWebUIStartupURL());
  ASSERT_EQ(2, tab_strip_model()->count());

  SimulateSubframeError(web_contents->GetPrimaryMainFrame(),
                        net::ERR_BLOCKED_BY_CSP);
  FlushCurrentTaskRunner();

  EXPECT_EQ(2, tab_strip_model()->count());
  histogram_tester_.ExpectTotalCount("WhatsNew.LoadEvent", 0);
}

TEST_F(WhatsNewUITest, AutoOpenCspBlockDoesNothingWhenParamDisabled) {
  base::test::ScopedFeatureList param_disabled;
  param_disabled.InitAndEnableFeatureWithParameters(
      whats_new::kCrossOriginCspMitigation,
      {{"handle_auto_open_csp_block", "false"}});

  AddTabWithURL(GURL("about:blank"));
  content::WebContents* web_contents =
      OpenWhatsNewTab(whats_new::GetWebUIStartupURL());
  ASSERT_EQ(2, tab_strip_model()->count());

  SimulateSubframeError(web_contents->GetPrimaryMainFrame(),
                        net::ERR_BLOCKED_BY_CSP);
  FlushCurrentTaskRunner();

  EXPECT_EQ(2, tab_strip_model()->count());
  histogram_tester_.ExpectTotalCount("WhatsNew.LoadEvent", 0);
}
