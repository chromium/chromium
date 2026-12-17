// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/sad_tab_helper.h"

#include <memory>

#include "base/features.h"
#include "base/memory/raw_ref.h"
#include "base/scoped_observation.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "chrome/browser/ui/sad_tab.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/sad_tab_view.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/preloading_trigger_type.h"
#include "content/public/browser/prerender_handle.h"
#include "content/public/browser/reload_type.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/no_renderer_crashes_assertion.h"
#include "content/public/test/prerender_test_util.h"
#include "content/public/test/test_utils.h"
#include "net/dns/mock_host_resolver.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/base/page_transition_types.h"
#include "ui/views/controls/webview/webview.h"
#include "ui/views/view.h"
#include "ui/views/view_observer.h"
#include "ui/views/view_utils.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_WIN)
#include "base/process/process.h"
#include "chrome/browser/preloading/prefetch/no_state_prefetch/no_state_prefetch_manager_factory.h"
#include "chrome/browser/preloading/prefetch/no_state_prefetch/no_state_prefetch_test_utils.h"
#include "chrome/common/chrome_result_codes.h"
#include "components/no_state_prefetch/browser/no_state_prefetch_handle.h"
#include "components/no_state_prefetch/browser/no_state_prefetch_manager.h"
#include "third_party/blink/public/mojom/prerender/prerender.mojom.h"
#endif

class SadTabHelperBrowserTest : public InProcessBrowserTest {
 public:
  SadTabHelperBrowserTest() = default;
  SadTabHelperBrowserTest(const SadTabHelperBrowserTest&) = delete;
  SadTabHelperBrowserTest& operator=(const SadTabHelperBrowserTest&) = delete;

  void SetUp() override {
    scoped_feature_list_.InitAndEnableFeature(
        base::features::kUseTerminationStatusMemoryExhaustion);
    InProcessBrowserTest::SetUp();
  }

  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    host_resolver()->AddRule("*", "127.0.0.1");
    ASSERT_TRUE(embedded_test_server()->Start());
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

namespace {

SadTabHelper* GetSadTabHelper(content::WebContents* web_contents) {
  return SadTabHelper::From(tabs::TabInterface::GetFromContents(web_contents));
}

// Reloads `web_contents` as soon as a SadTabView is added to `web_view`, i.e.,
// in the middle of SadTabController::ReinstallInWebView(). Ideally nothing
// would start a navigation at that point, but adding the view can make the
// WebContents visible synchronously, and some visibility observers (e.g.,
// PrewarmTabHelper) start navigations right away. See crbug.com/597444952.
class ReloadWhenSadTabViewAdded : public views::ViewObserver {
 public:
  ReloadWhenSadTabViewAdded(views::View* web_view,
                            content::WebContents& web_contents)
      : web_contents_(web_contents) {
    observation_.Observe(web_view);
  }

  bool reloaded() const { return reloaded_; }

  // views::ViewObserver:
  void OnChildViewAdded(views::View* observed_view,
                        views::View* child) override {
    if (reloaded_ || !views::IsViewClass<SadTabView>(child)) {
      return;
    }
    reloaded_ = true;
    web_contents_->GetController().Reload(content::ReloadType::NORMAL,
                                          /*check_for_repost=*/false);
  }

 private:
  const raw_ref<content::WebContents> web_contents_;
  bool reloaded_ = false;
  base::ScopedObservation<views::View, views::ViewObserver> observation_{this};
};

}  // namespace

// Check that a crashed tab can start a navigation while its sad tab is being
// installed in a WebView, which happens when a tab with a sad tab is activated.
// The sad tab used to be removed synchronously in the middle of that, which hit
// a CHECK in ~SadTabController. See https://crbug.com/597444952.
IN_PROC_BROWSER_TEST_F(SadTabHelperBrowserTest,
                       NavigateWhileReinstallingSadTab) {
  content::ScopedAllowRendererCrashes scoped_allow_renderer_crashes;
  const GURL url_a(embedded_test_server()->GetURL("a.test", "/title1.html"));
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url_a));
  content::WebContents* crashed_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();

  // Open a cross-site page in a new foreground tab, so that the tabs don't
  // share a process and the first tab crashes in the background.
  ASSERT_TRUE(ui_test_utils::NavigateToURLWithDisposition(
      browser(), embedded_test_server()->GetURL("b.test", "/title2.html"),
      ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP));
  content::WebContents* other_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  ASSERT_NE(crashed_contents->GetPrimaryMainFrame()->GetProcess(),
            other_contents->GetPrimaryMainFrame()->GetProcess());
  content::CrashTab(crashed_contents);
  SadTabHelper* sad_tab_helper = GetSadTabHelper(crashed_contents);
  ASSERT_TRUE(sad_tab_helper->sad_tab());

  // Activate the crashed tab, and reload it while its SadTabView is being
  // added to the active WebView.
  ReloadWhenSadTabViewAdded reloader(
      BrowserView::GetBrowserViewForBrowser(browser())
          ->GetActiveContentsWebView(),
      *crashed_contents);
  content::TestNavigationManager reload_manager(crashed_contents, url_a);
  browser()->GetTabStripModel()->ActivateTabAt(0);
  ASSERT_TRUE(reloader.reloaded());

  // The sad tab isn't removed while it's being installed.
  EXPECT_TRUE(sad_tab_helper->sad_tab());

  // The sad tab should be removed shortly after the reload starts, without
  // waiting for it to commit.
  ASSERT_TRUE(reload_manager.WaitForResponse());
  EXPECT_TRUE(
      base::test::RunUntil([&]() { return !sad_tab_helper->sad_tab(); }));

  // The reload should then succeed.
  ASSERT_TRUE(reload_manager.WaitForNavigationFinished());
  EXPECT_TRUE(reload_manager.was_successful());
  EXPECT_FALSE(sad_tab_helper->sad_tab());
  EXPECT_FALSE(crashed_contents->IsCrashed());
}

// Check that starting a prerender in a crashed tab doesn't remove its sad tab,
// since the prerendered page isn't shown to the user until it's activated, and
// that activating it does remove the sad tab. See https://crbug.com/597444952.
IN_PROC_BROWSER_TEST_F(SadTabHelperBrowserTest, PrerenderDoesNotRemoveSadTab) {
  content::ScopedAllowRendererCrashes scoped_allow_renderer_crashes;
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("/title1.html")));
  content::WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  content::CrashTab(web_contents);
  SadTabHelper* sad_tab_helper = GetSadTabHelper(web_contents);
  ASSERT_TRUE(sad_tab_helper->sad_tab());

  // Embedder-triggered prerenders don't start in hidden WebContents, and the
  // sad tab hides the WebContents' view. Mark it visible, which in practice
  // happens briefly while the sad tab view is being installed in a WebView.
  web_contents->WasShown();
  ASSERT_EQ(content::Visibility::VISIBLE, web_contents->GetVisibility());

  // Start a prerender in the crashed tab, which creates a RenderFrame for the
  // prerendered page's main frame, and wait for it to load.
  const GURL prerender_url(embedded_test_server()->GetURL("/title2.html"));
  content::test::PrerenderHostObserver prerender_observer(*web_contents,
                                                          prerender_url);
  std::unique_ptr<content::PrerenderHandle> prerender_handle =
      content::test::PrerenderTestHelper::AddEmbedderTriggeredPrerenderAsync(
          *web_contents, prerender_url,
          content::PreloadingTriggerType::kEmbedder, "DirectURLInput",
          ui::PageTransitionFromInt(ui::PAGE_TRANSITION_TYPED |
                                    ui::PAGE_TRANSITION_FROM_ADDRESS_BAR));
  ASSERT_TRUE(prerender_handle);
  content::test::PrerenderTestHelper::WaitForPrerenderLoadCompletion(
      *web_contents, prerender_url);

  // The sad tab should still be there.
  EXPECT_TRUE(sad_tab_helper->sad_tab());
  EXPECT_TRUE(web_contents->IsCrashed());

  // Activating the prerendered page should remove the sad tab.
  content::NavigationController::LoadURLParams params(prerender_url);
  params.transition_type = ui::PageTransitionFromInt(
      ui::PAGE_TRANSITION_TYPED | ui::PAGE_TRANSITION_FROM_ADDRESS_BAR);
  web_contents->GetController().LoadURLWithParams(params);
  prerender_observer.WaitForActivation();
  EXPECT_TRUE(prerender_observer.was_activated());
  EXPECT_TRUE(
      base::test::RunUntil([&]() { return !sad_tab_helper->sad_tab(); }));
  EXPECT_FALSE(web_contents->IsCrashed());
}

// This test is Windows-only because the mechanism it verifies—proactively
// terminating a renderer process to prevent a commit failure—is a
// Windows-specific memory-saving intervention within PartitionAlloc. The test
// simulates this termination using the specific exit code generated by that
// mechanism, which is only meaningful on Windows.
#if BUILDFLAG(IS_WIN)
IN_PROC_BROWSER_TEST_F(
    SadTabHelperBrowserTest,
    ProcessTerminatedWithEvictionExitCodeIsDiscarded_IfHidden) {
  content::ScopedAllowRendererCrashes scoped_allow_renderer_crashes;
  const GURL url(embedded_test_server()->GetURL("/title1.html"));
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  // Terminate the first tab (at index 0).
  const int target_tab_index = 0;
  content::WebContents* web_contents_to_kill =
      browser()->GetTabStripModel()->GetWebContentsAt(target_tab_index);
  ASSERT_TRUE(web_contents_to_kill);

  // Open a new tab to make the first one hidden.
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), GURL(url.spec() + "#2"),
      ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);

  ASSERT_EQ(web_contents_to_kill->GetVisibility(), content::Visibility::HIDDEN);

  web_contents_to_kill->GetPrimaryMainFrame()
      ->GetProcess()
      ->GetProcess()
      .Terminate(
          CHROME_RESULT_CODE_TERMINATED_BY_OTHER_PROCESS_ON_COMMIT_FAILURE,
          false);

  // Poll the TabStripModel to get the current WebContents at the target
  // index and check its state.
  EXPECT_TRUE(base::test::RunUntil([&]() {
    content::WebContents* current_web_contents =
        browser()->GetTabStripModel()->GetWebContentsAt(target_tab_index);
    // It's possible for the WebContents to be briefly null during the swap.
    return current_web_contents && current_web_contents->WasDiscarded();
  }));
}

// Windows only test, because of the way process termination is used.
// Verifies that a no-state prefetch WebContents (which is not in a
// TabStripModel) does not crash in SadTabHelper when its renderer is
// terminated with TERMINATION_STATUS_EVICTED_FOR_MEMORY. Previously, a CHECK
// in SadTabHelper::PrimaryMainFrameRenderProcessGone assumed that
// TabLifecycleUnitExternal::FromWebContents always returned non-null, but
// no-state prefetch WebContents are never added to a TabStripModel.
IN_PROC_BROWSER_TEST_F(SadTabHelperBrowserTest,
                       NoStatePrefetchEvictedForMemory_DoesNotCrash) {
  content::ScopedAllowRendererCrashes scoped_allow_renderer_crashes;

  // Navigate the main tab to a real page so we have an active browser context.
  const GURL url(embedded_test_server()->GetURL("/title1.html"));
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  // Start a no-state prefetch. This creates a hidden WebContents that is NOT
  // in any TabStripModel but has SadTabHelper attached via
  // TabHelpers::AttachTabHelpers.
  prerender::NoStatePrefetchManager* prefetch_manager =
      prerender::NoStatePrefetchManagerFactory::GetForBrowserContext(
          browser()->GetProfile());

  // Set-up no-state prefetch test.
  prerender::test_utils::TestNoStatePrefetchContentsFactory*
      no_state_prefetch_contents_factory =
          new prerender::test_utils::TestNoStatePrefetchContentsFactory();

  std::unique_ptr<prerender::test_utils::TestPrerender> test_no_state_prefetch =
      no_state_prefetch_contents_factory->ExpectNoStatePrefetchContents(
          prerender::FINAL_STATUS_RENDERER_CRASHED);

  prefetch_manager->SetNoStatePrefetchContentsFactoryForTest(
      no_state_prefetch_contents_factory);

  // Navigate no-state prefetch to hung url to keep it alive before memory
  // eviction, because if all subresources will be loaded NoStatePrefetchHelper
  // in renderer will finish prefetching with calling
  // CancelNoStatePrefetchAfterSubresourcesDiscovered.
  const GURL prefetch_url(embedded_test_server()->GetURL("/hung"));
  std::unique_ptr<prerender::NoStatePrefetchHandle> prefetch_handle =
      prefetch_manager->StartPrefetchingFromLinkRelPrerender(
          /*process_id=*/-1, /*route_id=*/-1, prefetch_url,
          blink::mojom::PrerenderTriggerType::kLinkRelPrerender,
          content::Referrer(), url::Origin::Create(prefetch_url),
          browser()
              ->tab_strip_model()
              ->GetActiveWebContents()
              ->GetPrimaryMainFrame()
              ->GetCurrentInitiatorNavigationState(),
          gfx::Size(640, 480));

  content::WebContents* prefetch_web_contents =
      prefetch_handle->contents()->no_state_prefetch_contents();

  // Verify this WebContents is not a tab (so it has no SadTabHelper, which
  // is owned by TabFeatures) and is hidden.
  ASSERT_FALSE(tabs::TabInterface::MaybeGetFromContents(prefetch_web_contents));
  ASSERT_EQ(prefetch_web_contents->GetVisibility(),
            content::Visibility::HIDDEN);

  // Wait for the render process with prefetch web contents to be ready before
  // terminating it.
  test_no_state_prefetch->WaitForStart();
  content::RenderProcessHost* render_process_host =
      prefetch_web_contents->GetPrimaryMainFrame()->GetProcess();
  content::RenderProcessHostWatcher ready_observer(
      render_process_host,
      content::RenderProcessHostWatcher::WATCH_FOR_PROCESS_READY);
  if (!render_process_host->IsReady()) {
    ASSERT_TRUE(ready_observer.Wait());
  }

  // Terminate the prefetch renderer with the exit code that maps to
  // TERMINATION_STATUS_EVICTED_FOR_MEMORY.
  content::RenderProcessHostWatcher crash_observer(
      render_process_host,
      content::RenderProcessHostWatcher::WATCH_FOR_PROCESS_EXIT);
  render_process_host->GetProcess().Terminate(
      CHROME_RESULT_CODE_TERMINATED_BY_OTHER_PROCESS_ON_COMMIT_FAILURE, false);
  crash_observer.Wait();

  // Should get there with crashed renderer with prefetch web contents, but
  // without crashing browser process.
}
#endif  // BUILDFLAG(IS_WIN)
