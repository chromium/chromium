// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/performance_manager/decorators/page_load_tracker_decorator.h"

#include <memory>
#include <string>

#include "base/json/string_escape.h"
#include "base/memory/raw_ptr.h"
#include "base/process/process.h"
#include "base/run_loop.h"
#include "base/strings/escape.h"
#include "base/strings/strcat.h"
#include "base/test/bind.h"
#include "base/test/simple_test_tick_clock.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/test/base/chrome_test_utils.h"
#include "chrome/test/base/platform_browser_test.h"
#include "components/performance_manager/graph/page_node_impl.h"
#include "components/performance_manager/performance_manager_impl.h"
#include "components/performance_manager/public/performance_manager.h"
#include "content/public/browser/page_navigator.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/hit_test_region_observer.h"
#include "content/public/test/test_navigation_observer.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/input/web_mouse_event.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/base/page_transition_types.h"
#include "url/gurl.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/renderer_context_menu/render_view_context_menu_test_util.h"
#endif  // !BUILDFLAG(IS_ANDROID)

namespace performance_manager {

namespace {

using ::testing::AnyOf;
using ::testing::ElementsAre;

// A class that waits for the GetLoadingState() property of a PageNode to
// transition to LoadingState::kLoadedIdle. Collects all intermediate states
// observed in-between. Generates an error if transitions are observed for
// another PageNode than |page_node|.
class PageLoadingStateObserver : public PageNodeObserver,
                                 public GraphOwnedDefaultImpl {
 public:
  PageLoadingStateObserver(base::WeakPtr<PageNode> page_node,
                           bool exit_if_already_loaded_idle)
      : page_node_(page_node) {
    DCHECK(PerformanceManagerImpl::IsAvailable());
    EXPECT_TRUE(page_node_);

    if (exit_if_already_loaded_idle &&
        page_node_->GetLoadingState() == PageNode::LoadingState::kLoadedIdle) {
      QuitRunLoop();
    } else {
      graph_ = PerformanceManagerImpl::GetGraphImpl();
      graph_->AddPageNodeObserver(this);
    }
  }

  ~PageLoadingStateObserver() override = default;

  void Wait() { run_loop_.Run(); }

  // Returns loading states observed before reaching LoadingState::kLoadedIdle.
  // Can only be accessed safely after Wait() has returned.
  const std::vector<PageNode::LoadingState>& observed_loading_states() const {
    // If |graph_| is not nullptr, the RunLoop wasn't quit and accessing
    // |observed_loading_states_| would be racy.
    DCHECK(!graph_);
    return observed_loading_states_;
  }

 private:
  void QuitRunLoop() {
    graph_ = nullptr;
    run_loop_.Quit();
  }

  // PageNodeObserver:
  void OnLoadingStateChanged(const PageNode* page_node,
                             PageNode::LoadingState previous_state) override {
    if (page_node_.get() != page_node) {
      return;
    }

    if (page_node->GetLoadingState() == PageNode::LoadingState::kLoadedIdle) {
      graph_->RemovePageNodeObserver(this);
      QuitRunLoop();
      return;
    }

    observed_loading_states_.push_back(page_node->GetLoadingState());
  }

  // This RunLoop is quit when |page_node_->GetLoadingState()| is equal to
  // LoadingState::kLoadedIdle.
  base::RunLoop run_loop_;

  // The watched PageNode.
  const base::WeakPtr<PageNode> page_node_;

  // Observed states before reaching kLoadedIdle.
  std::vector<PageNode::LoadingState> observed_loading_states_;

  // Set when registering |this| as a PageNodeObserver. Used to unregister.
  raw_ptr<GraphImpl> graph_ = nullptr;
};

}  // namespace

class PageLoadTrackerDecoratorTest : public PlatformBrowserTest {};

// Integration test verifying that everything is hooked up in Chrome to update
// PageNode::GetLoadingState() is updated on navigation. See
// PageLoadTrackerDecoratorTest for low level unit tests.
IN_PROC_BROWSER_TEST_F(PageLoadTrackerDecoratorTest, PageNodeLoadingState) {
  ASSERT_TRUE(embedded_test_server()->Start());

  content::WebContents* web_contents =
      chrome_test_utils::GetActiveWebContents(this);
  base::WeakPtr<PageNode> page_node =
      PerformanceManager::GetPrimaryPageNodeForWebContents(web_contents);

  // Wait until GetLoadingState() is LoadingState::kLoadedIdle (the initial
  // navigation may or may not be ongoing).
  {
    PageLoadingStateObserver observer(page_node,
                                      /* exit_if_already_loaded_idle=*/true);
    observer.Wait();
  }

  // Create an Observer that will observe GetLoadingState() becoming
  // LoadingState::kLoadedIdle after the navigation below starts.
  PageLoadingStateObserver observer(page_node,
                                    /* exit_if_already_loaded_idle=*/false);

  // Navigate.
  ASSERT_TRUE(content::NavigateToURL(
      web_contents, embedded_test_server()->GetURL("/empty.html")));

  // Wait until GetLoadingState() transitions to LoadingState::kLoadedIdle.
  observer.Wait();

  // States observed before reaching LoadingState::kLoadedIdle must follow one
  // of the two expected sequenced (state can go through |kLoadingTimedOut| or
  // not).
  EXPECT_THAT(observer.observed_loading_states(),
              AnyOf(ElementsAre(PageNode::LoadingState::kLoading,
                                PageNode::LoadingState::kLoadedBusy),
                    ElementsAre(PageNode::LoadingState::kLoading,
                                PageNode::LoadingState::kLoadingTimedOut,
                                PageNode::LoadingState::kLoading,
                                PageNode::LoadingState::kLoadedBusy)));
}

namespace {

// Longer than the window during which a renderer-initiated navigation is
// treated as a client redirect of the current document.
constexpr base::TimeDelta kLongerThanClientRedirectWindow = base::Seconds(11);

// Handles /js-redirect?URL by returning a page that redirects to URL with
// location.replace().
std::unique_ptr<net::test_server::HttpResponse> HandleJsRedirect(
    const net::test_server::HttpRequest& request) {
  const GURL request_url = request.GetURL();
  if (request_url.path() != "/js-redirect") {
    return nullptr;
  }
  const std::string dest =
      base::UnescapeBinaryURLComponent(request_url.query());
  auto response = std::make_unique<net::test_server::BasicHttpResponse>();
  response->set_content_type("text/html");
  response->set_content(
      base::StrCat({"<!doctype html><script>location.replace(",
                    base::GetQuotedJSONString(dest), ");</script>"}));
  return response;
}

// Handles /link by returning a page with a full-viewport link to /title2.html.
std::unique_ptr<net::test_server::HttpResponse> HandleLinkPage(
    const net::test_server::HttpRequest& request) {
  if (request.GetURL().path() != "/link") {
    return nullptr;
  }
  auto response = std::make_unique<net::test_server::BasicHttpResponse>();
  response->set_content_type("text/html");
  response->set_content(
      "<!doctype html>"
      "<a href=\"/title2.html\" style=\"position:fixed;inset:0\">link</a>");
  return response;
}

class PageLoadTrackerDecoratorUserOrBrowserInitiatedLoadBrowserTest
    : public PlatformBrowserTest {
 protected:
  void SetUpOnMainThread() override {
    PlatformBrowserTest::SetUpOnMainThread();
    // The decorator may have recorded commit times with the real clock before
    // `tick_clock_` is installed. Start from the real current time so that
    // those times aren't in the test clock's future.
    tick_clock_.SetNowTicks(base::TimeTicks::Now());
    embedded_test_server()->RegisterRequestHandler(
        base::BindRepeating(&HandleJsRedirect));
    embedded_test_server()->RegisterRequestHandler(
        base::BindRepeating(&HandleLinkPage));
    ASSERT_TRUE(embedded_test_server()->Start());
  }

  void TearDownOnMainThread() override {
    PageLoadTrackerDecorator::SetTickClockForTesting(nullptr);
    PlatformBrowserTest::TearDownOnMainThread();
  }

  content::WebContents* GetActiveWebContents() {
    return chrome_test_utils::GetActiveWebContents(this);
  }

  static bool IsUserOrBrowserInitiatedLoad(content::WebContents* contents) {
    base::WeakPtr<PageNode> page_node =
        PerformanceManager::GetPrimaryPageNodeForWebContents(contents);
    CHECK(page_node);
    return page_node->IsUserOrBrowserInitiatedLoad();
  }

  // Opens `url` in a new foreground tab and waits for it to finish loading.
  void OpenInNewForegroundTab(const GURL& url) {
    content::WebContents* opener = GetActiveWebContents();
    content::WebContentsAddedObserver new_tab_observer;
    opener->OpenURL(content::OpenURLParams(
                        url, content::Referrer(),
                        ui::mojom::WindowOpenDisposition::kNewForegroundTab,
                        ui::PAGE_TRANSITION_LINK,
                        /*is_renderer_initiated=*/false),
                    base::NullCallback());
    content::WebContents* new_contents = new_tab_observer.GetWebContents();
    ASSERT_NE(opener, new_contents);
    ASSERT_TRUE(content::WaitForLoadStop(new_contents));
  }

  // Opens `url` in a background tab and waits until `destination_url` commits
  // in it.
  content::WebContents* OpenInBackgroundTab(const GURL& url,
                                            const GURL& destination_url) {
    content::WebContents* opener = GetActiveWebContents();
    content::WebContentsAddedObserver new_tab_observer;
    content::TestNavigationObserver destination_observer(destination_url);
    destination_observer.StartWatchingNewWebContents();
    opener->OpenURL(content::OpenURLParams(
                        url, content::Referrer(),
                        ui::mojom::WindowOpenDisposition::kNewBackgroundTab,
                        ui::PAGE_TRANSITION_LINK,
                        /*is_renderer_initiated=*/false),
                    /*navigation_handle_callback=*/{});
    content::WebContents* new_contents = new_tab_observer.GetWebContents();
    destination_observer.Wait();

    // The new tab was opened in the background.
    EXPECT_EQ(opener, GetActiveWebContents());
    EXPECT_NE(opener, new_contents);
    EXPECT_EQ(destination_url, new_contents->GetLastCommittedURL());
    return new_contents;
  }

  base::SimpleTestTickClock tick_clock_;
};

}  // namespace

// Verifies that a link opened in a background tab with a middle click (same
// path as Ctrl/Cmd+click) is considered a user-initiated load.
IN_PROC_BROWSER_TEST_F(
    PageLoadTrackerDecoratorUserOrBrowserInitiatedLoadBrowserTest,
    MiddleClickBackgroundTabIsUserInitiated) {
  content::WebContents* opener = GetActiveWebContents();
  ASSERT_TRUE(chrome_test_utils::NavigateToURL(
      opener, embedded_test_server()->GetURL("/link")));
  content::WaitForCopyableViewInWebContents(opener);
  content::WaitForHitTestData(opener->GetPrimaryMainFrame());

  content::WebContentsAddedObserver new_tab_observer;
  content::SimulateMouseClick(opener, /*modifiers=*/0,
                              blink::WebMouseEvent::Button::kMiddle);
  content::WebContents* new_contents = new_tab_observer.GetWebContents();
  ASSERT_TRUE(new_contents);
  ASSERT_TRUE(content::WaitForLoadStop(new_contents));

  // The new tab was opened in the background.
  EXPECT_EQ(opener, GetActiveWebContents());
  EXPECT_NE(opener, new_contents);
  EXPECT_EQ(embedded_test_server()->GetURL("/title2.html"),
            new_contents->GetLastCommittedURL());

  EXPECT_TRUE(IsUserOrBrowserInitiatedLoad(new_contents));
}

#if !BUILDFLAG(IS_ANDROID)
// Verifies that a link opened in a background tab from the context menu is
// considered a user-initiated load.
IN_PROC_BROWSER_TEST_F(
    PageLoadTrackerDecoratorUserOrBrowserInitiatedLoadBrowserTest,
    ContextMenuOpenLinkInNewTabIsUserInitiated) {
  const GURL opener_url = embedded_test_server()->GetURL("/title1.html");
  const GURL link_url = embedded_test_server()->GetURL("/title2.html");
  content::WebContents* opener = GetActiveWebContents();
  ASSERT_TRUE(chrome_test_utils::NavigateToURL(opener, opener_url));

  content::WebContentsAddedObserver new_tab_observer;
  std::unique_ptr<TestRenderViewContextMenu> menu =
      TestRenderViewContextMenu::Create(opener, opener_url, link_url);
  menu->ExecuteCommand(IDC_CONTENT_CONTEXT_OPENLINKNEWTAB, 0);
  content::WebContents* new_contents = new_tab_observer.GetWebContents();
  ASSERT_TRUE(content::WaitForLoadStop(new_contents));

  // The new tab was opened in the background.
  EXPECT_EQ(opener, GetActiveWebContents());
  EXPECT_NE(opener, new_contents);
  EXPECT_EQ(link_url, new_contents->GetLastCommittedURL());

  EXPECT_TRUE(IsUserOrBrowserInitiatedLoad(new_contents));
}
#endif  // !BUILDFLAG(IS_ANDROID)

// Verifies that a script-initiated reload without user activation in a
// background tab is not considered a user-initiated load.
IN_PROC_BROWSER_TEST_F(
    PageLoadTrackerDecoratorUserOrBrowserInitiatedLoadBrowserTest,
    BackgroundRendererReloadIsNotUserInitiated) {
  content::WebContents* background_contents = GetActiveWebContents();
  PageLoadTrackerDecorator::SetTickClockForTesting(&tick_clock_);
  ASSERT_TRUE(chrome_test_utils::NavigateToURL(
      background_contents, embedded_test_server()->GetURL("/title1.html")));
  EXPECT_TRUE(IsUserOrBrowserInitiatedLoad(background_contents));

  // Open another tab in the foreground.
  OpenInNewForegroundTab(embedded_test_server()->GetURL("/title2.html"));
  ASSERT_NE(background_contents, GetActiveWebContents());

  // Reload long after the page loaded, so that the reload isn't treated as a
  // client redirect.
  tick_clock_.Advance(kLongerThanClientRedirectWindow);
  content::TestNavigationObserver reload_observer(background_contents);
  ASSERT_TRUE(content::ExecJs(background_contents, "location.reload();",
                              content::EXECUTE_SCRIPT_NO_USER_GESTURE));
  reload_observer.Wait();

  EXPECT_FALSE(IsUserOrBrowserInitiatedLoad(background_contents));
}

// Verifies that a meta refresh redirect in a background tab opened by the user
// continues the user-initiated load.
IN_PROC_BROWSER_TEST_F(
    PageLoadTrackerDecoratorUserOrBrowserInitiatedLoadBrowserTest,
    MetaRefreshRedirectInheritsUserInitiated) {
  ASSERT_TRUE(chrome_test_utils::NavigateToURL(
      GetActiveWebContents(), embedded_test_server()->GetURL("/title1.html")));
  const GURL destination_url = embedded_test_server()->GetURL("/title2.html");
  content::WebContents* new_contents =
      OpenInBackgroundTab(embedded_test_server()->GetURL(
                              "/client-redirect?" + destination_url.spec()),
                          destination_url);

  EXPECT_TRUE(IsUserOrBrowserInitiatedLoad(new_contents));
}

// Verifies that a location.replace() redirect in a background tab opened by
// the user continues the user-initiated load.
IN_PROC_BROWSER_TEST_F(
    PageLoadTrackerDecoratorUserOrBrowserInitiatedLoadBrowserTest,
    ScriptRedirectInheritsUserInitiated) {
  ASSERT_TRUE(chrome_test_utils::NavigateToURL(
      GetActiveWebContents(), embedded_test_server()->GetURL("/title1.html")));
  const GURL destination_url = embedded_test_server()->GetURL("/title2.html");
  content::WebContents* new_contents = OpenInBackgroundTab(
      embedded_test_server()->GetURL("/js-redirect?" + destination_url.spec()),
      destination_url);

  EXPECT_TRUE(IsUserOrBrowserInitiatedLoad(new_contents));
}

}  // namespace performance_manager
