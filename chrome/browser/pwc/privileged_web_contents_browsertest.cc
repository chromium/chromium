// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/pwc/privileged_web_contents.h"

#include <algorithm>
#include <memory>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/pwc/pwc_component_policy.h"
#include "chrome/browser/resource_coordinator/lifecycle_unit_state.mojom.h"
#include "chrome/browser/resource_coordinator/tab_lifecycle_unit_external.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "components/back_forward_cache/back_forward_cache_disable.h"
#include "components/back_forward_cache/disabled_reason_id.h"
#include "content/public/browser/preloading.h"
#include "content/public/browser/preloading_trigger_type.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/spare_render_process_host_manager.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_delegate.h"
#include "content/public/common/child_process_id.h"
#include "content/public/common/content_features.h"
#include "content/public/test/back_forward_cache_util.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_navigation_observer.h"
#include "content/public/test/test_utils.h"
#include "net/dns/mock_host_resolver.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace pwc {
namespace {

std::unique_ptr<net::test_server::HttpResponse> HandleRequest(
    const net::test_server::HttpRequest& request) {
  auto response = std::make_unique<net::test_server::BasicHttpResponse>();
  response->set_content_type("text/html");
  response->set_content("<html><body>ok</body></html>");
  return response;
}

class PrivilegedWebContentsBrowserTest : public InProcessBrowserTest {
 public:
  void SetUpOnMainThread() override {
    host_resolver()->AddRule("*", "127.0.0.1");
    https_server_.SetSSLConfig(net::EmbeddedTestServer::CERT_TEST_NAMES);
    https_server_.RegisterRequestHandler(base::BindRepeating(&HandleRequest));
    ASSERT_TRUE(https_server_.Start());
  }

  std::unique_ptr<PrivilegedWebContents> MakePrivileged(const GURL& allowed) {
    return PrivilegedWebContents::Create(
        PrivilegedComponent::kTestComponent, browser()->GetProfile(),
        std::make_unique<FixedPwcPolicyDelegate>(
            std::vector<url::Origin>{url::Origin::Create(allowed)},
            std::vector<url::Origin>{url::Origin::Create(allowed)}));
  }

 protected:
  net::EmbeddedTestServer https_server_{net::EmbeddedTestServer::TYPE_HTTPS};
};

// A privileged WebContents cannot create related windows: window.open() returns
// null, because ChromeContentBrowserClient::CanCreateWindow denies it.
IN_PROC_BROWSER_TEST_F(PrivilegedWebContentsBrowserTest,
                       WindowOpenReturnsNull) {
  const GURL allowed = https_server_.GetURL("a.test", "/allowed.html");
  std::unique_ptr<PrivilegedWebContents> privileged = MakePrivileged(allowed);
  content::WebContents* web_contents = privileged->web_contents();
  ASSERT_TRUE(content::NavigateToURL(web_contents, allowed));

  // window.open() to any URL yields null in a privileged WebContents.
  EXPECT_EQ(false,
            content::EvalJs(web_contents,
                            "!!window.open('https://a.test/', '_blank');"));
  EXPECT_EQ(false,
            content::EvalJs(web_contents, "!!window.open('', '_blank');"));

  // An ordinary tab can still open a window (control).
  ASSERT_TRUE(content::NavigateToURL(
      browser()->tab_strip_model()->GetActiveWebContents(), allowed));
  EXPECT_EQ(true, content::EvalJs(
                      browser()->tab_strip_model()->GetActiveWebContents(),
                      "!!window.open('https://a.test/', '_blank');"));
}

// A privileged WebContents keeps its committed documents out of the
// back-forward cache: the committing frame is recorded as bfcache-disabled with
// the privileged reason.
IN_PROC_BROWSER_TEST_F(PrivilegedWebContentsBrowserTest,
                       DisablesBackForwardCache) {
  const GURL allowed = https_server_.GetURL("a.test", "/allowed.html");
  content::BackForwardCacheDisabledTester tester;
  std::unique_ptr<PrivilegedWebContents> privileged = MakePrivileged(allowed);
  content::WebContents* web_contents = privileged->web_contents();
  ASSERT_TRUE(content::NavigateToURL(web_contents, allowed));

  content::RenderFrameHost* rfh = web_contents->GetPrimaryMainFrame();
  EXPECT_TRUE(tester.IsDisabledForFrameWithReason(
      rfh->GetProcess()->GetDeprecatedID(), rfh->GetRoutingID(),
      back_forward_cache::DisabledReason(
          back_forward_cache::DisabledReasonId::kPrivilegedWebContents)));

  // Navigate away to another allowed page, then go back. Because the first
  // document was kept out of the back-forward cache, navigating away must
  // destroy its RenderFrameHost (rather than cache it), and going back must
  // load a fresh document -- proving the page was not restored from bfcache.
  const GURL allowed2 = https_server_.GetURL("a.test", "/allowed2.html");
  content::RenderFrameHostWrapper rfh_wrapper(rfh);
  ASSERT_TRUE(content::NavigateToURL(web_contents, allowed2));
  EXPECT_TRUE(rfh_wrapper.WaitUntilRenderFrameDeleted());

  ASSERT_TRUE(content::HistoryGoBack(web_contents));
  EXPECT_EQ(allowed, web_contents->GetLastCommittedURL());
}

// Creating a PrivilegedWebContents must not claim and discard an existing warm
// spare renderer for its initial unassigned RenderFrameHost.
IN_PROC_BROWSER_TEST_F(PrivilegedWebContentsBrowserTest,
                       CreateDoesNotStealWarmSpareRenderer) {
  auto& spare_manager = content::SpareRenderProcessHostManager::Get();
  spare_manager.CleanupSparesForTesting();
  content::SpareRenderProcessHostStartedObserver spare_observer;
  content::RenderProcessHost* spare =
      spare_manager.WarmupSpare(browser()->GetProfile());
  ASSERT_TRUE(spare);
  if (!spare->IsReady()) {
    ASSERT_EQ(spare, spare_observer.WaitForSpareRenderProcessStarted());
  }
  const content::ChildProcessId spare_id = spare->GetID();
  ASSERT_TRUE(std::ranges::contains(spare_manager.GetSpareIds(), spare_id));

  const GURL allowed = https_server_.GetURL("a.test", "/allowed.html");
  std::unique_ptr<PrivilegedWebContents> privileged = MakePrivileged(allowed);
  EXPECT_TRUE(std::ranges::contains(spare_manager.GetSpareIds(), spare_id));
}

// Runs `on_destroyed` when the policy, and so its PrivilegedWebContents, is
// destroyed.
class DestructionObservingPolicyDelegate : public FixedPwcPolicyDelegate {
 public:
  DestructionObservingPolicyDelegate(const GURL& allowed,
                                     base::OnceClosure on_destroyed)
      : FixedPwcPolicyDelegate(
            std::vector<url::Origin>{url::Origin::Create(allowed)},
            std::vector<url::Origin>()),
        on_destroyed_(std::move(on_destroyed)) {}

 private:
  base::ScopedClosureRunner on_destroyed_;
};

// Tests a PrivilegedWebContents that moves into a tab strip, which only agents
// can do, and only with `kAgentsPwcPanes`.
class PrivilegedWebContentsInTabBrowserTest
    : public PrivilegedWebContentsBrowserTest {
 protected:
  GURL allowed_url() const {
    return https_server_.GetURL("a.test", "/allowed.html");
  }
  GURL other_url() const {
    return https_server_.GetURL("b.test", "/other.html");
  }

  TabStripModel* tab_strip() { return browser()->tab_strip_model(); }

  std::unique_ptr<PrivilegedWebContents> MakeAgent(
      base::OnceClosure on_destroyed = base::DoNothing()) {
    return PrivilegedWebContents::Create(
        PrivilegedComponent::kAgent, browser()->GetProfile(),
        std::make_unique<DestructionObservingPolicyDelegate>(
            allowed_url(), std::move(on_destroyed)),
        {.isolation_key = "agent"});
  }

  // Loads `allowed_url()` in `pwc`, and moves it into a new foreground tab.
  content::WebContents* LoadAndMoveToTab(
      std::unique_ptr<PrivilegedWebContents> pwc) {
    EXPECT_TRUE(content::NavigateToURL(pwc->web_contents(), allowed_url()));
    return MoveToTab(std::move(pwc));
  }

  // Moves `pwc` into a new foreground tab.
  content::WebContents* MoveToTab(std::unique_ptr<PrivilegedWebContents> pwc) {
    content::WebContents* web_contents = pwc->web_contents();
    tab_strip()->AppendWebContents(
        PrivilegedWebContents::ReleaseToTab(std::move(pwc)),
        /*foreground=*/true);
    return web_contents;
  }

 private:
  base::test::ScopedFeatureList feature_list_{features::kAgentsPwcPanes};
};

// The page keeps running, and stays locked to its origin, in a tab and after
// moving back.
IN_PROC_BROWSER_TEST_F(PrivilegedWebContentsInTabBrowserTest,
                       MovesToTabAndBackWithoutReloading) {
  std::unique_ptr<PrivilegedWebContents> owned_pwc = MakeAgent();
  PrivilegedWebContents* pwc = owned_pwc.get();
  content::WebContents* web_contents = pwc->web_contents();
  ASSERT_TRUE(content::NavigateToURL(web_contents, allowed_url()));
  ASSERT_TRUE(content::ExecJs(web_contents, "window.marker = 'kept'"));
  MoveToTab(std::move(owned_pwc));
  const auto expect_isolated = [&]() {
    EXPECT_EQ(pwc, PrivilegedWebContents::FromWebContents(web_contents));
    EXPECT_TRUE(
        web_contents->GetPrimaryMainFrame()->GetProcess()->IsPrivileged());
    EXPECT_FALSE(content::NavigateToURL(web_contents, other_url()));
    EXPECT_FALSE(content::NavigateToURLFromRenderer(web_contents, other_url()));
    EXPECT_EQ(allowed_url(), web_contents->GetLastCommittedURL());
    EXPECT_EQ("kept", content::EvalJs(web_contents, "window.marker"));
    EXPECT_EQ(
        content::PreloadingEligibility::kPreloadingUnsupportedByWebContents,
        web_contents->GetDelegate()->IsPrerender2Supported(
            *web_contents, content::PreloadingTriggerType::kSpeculationRule));
  };

  EXPECT_EQ(web_contents, tab_strip()->GetActiveWebContents());
  EXPECT_NE(pwc, web_contents->GetDelegate());
  expect_isolated();

  owned_pwc = PrivilegedWebContents::TakeFromTab(
      tab_strip()->DetachWebContentsAtForInsertion(
          tab_strip()->active_index()));
  EXPECT_EQ(pwc, owned_pwc.get());
  EXPECT_EQ(pwc, web_contents->GetDelegate());
  expect_isolated();

  // An ordinary tab can navigate and prerender (control).
  content::WebContents* ordinary_tab = tab_strip()->GetActiveWebContents();
  EXPECT_TRUE(content::NavigateToURL(ordinary_tab, other_url()));
  EXPECT_EQ(
      content::PreloadingEligibility::kEligible,
      ordinary_tab->GetDelegate()->IsPrerender2Supported(
          *ordinary_tab, content::PreloadingTriggerType::kSpeculationRule));
}

IN_PROC_BROWSER_TEST_F(PrivilegedWebContentsInTabBrowserTest,
                       ClosingTabDestroysPwc) {
  base::test::TestFuture<void> destroyed;
  content::WebContents* web_contents =
      LoadAndMoveToTab(MakeAgent(destroyed.GetCallback()));
  EXPECT_FALSE(destroyed.IsReady());
  tab_strip()->CloseWebContentsAt(
      tab_strip()->GetIndexOfWebContents(web_contents),
      TabCloseTypes::CLOSE_NONE);
  EXPECT_TRUE(destroyed.Wait());
  EXPECT_EQ(1, tab_strip()->count());
}

// Popups open in ordinary tabs without an opener, and need a user gesture.
IN_PROC_BROWSER_TEST_F(PrivilegedWebContentsInTabBrowserTest,
                       PopupsOpenInUnrelatedTabs) {
  content::WebContents* web_contents = LoadAndMoveToTab(MakeAgent());
  const int tab_count = tab_strip()->count();
  const std::string open_script =
      content::JsReplace("window.open($1, '_blank') === null", other_url());

  EXPECT_EQ(true, content::EvalJs(web_contents, open_script,
                                  content::EXECUTE_SCRIPT_NO_USER_GESTURE));
  EXPECT_EQ(tab_count, tab_strip()->count());

  content::TestNavigationObserver observer(other_url());
  observer.StartWatchingNewWebContents();
  EXPECT_EQ(true, content::EvalJs(web_contents, open_script));
  observer.Wait();
  ASSERT_EQ(tab_count + 1, tab_strip()->count());
  content::WebContents* new_tab = tab_strip()->GetActiveWebContents();
  EXPECT_NE(web_contents, new_tab);
  EXPECT_EQ(other_url(), new_tab->GetLastCommittedURL());
  EXPECT_EQ(nullptr, PrivilegedWebContents::FromWebContents(new_tab));
  EXPECT_FALSE(new_tab->GetPrimaryMainFrame()->GetProcess()->IsPrivileged());
  EXPECT_EQ(true, content::EvalJs(new_tab, "window.opener === null"));
  EXPECT_EQ(allowed_url(), web_contents->GetLastCommittedURL());
}

// Screen capture is denied without showing a picker, as it is outside a tab.
IN_PROC_BROWSER_TEST_F(PrivilegedWebContentsInTabBrowserTest,
                       ScreenCaptureIsDenied) {
  content::WebContents* web_contents = LoadAndMoveToTab(MakeAgent());
  EXPECT_EQ("NotSupportedError",
            content::EvalJs(web_contents,
                            "navigator.mediaDevices.getDisplayMedia().then("
                            "    () => 'allowed', (e) => e.name)"));
}

// With `kWebContentsDiscard`, discarding a tab to save memory keeps its
// WebContents. Without it, discarding replaces the WebContents with an ordinary
// one.
class PrivilegedWebContentsDiscardBrowserTest
    : public PrivilegedWebContentsInTabBrowserTest,
      public testing::WithParamInterface<bool> {
 public:
  PrivilegedWebContentsDiscardBrowserTest() {
    discard_feature_list_.InitWithFeatureState(features::kWebContentsDiscard,
                                               GetParam());
  }

 private:
  base::test::ScopedFeatureList discard_feature_list_;
};

INSTANTIATE_TEST_SUITE_P(All,
                         PrivilegedWebContentsDiscardBrowserTest,
                         testing::Bool());

// A tab is only discarded if that keeps the PrivilegedWebContents.
IN_PROC_BROWSER_TEST_P(PrivilegedWebContentsDiscardBrowserTest,
                       DiscardingTabKeepsPwc) {
  using ::mojom::LifecycleUnitDiscardReason;
  using resource_coordinator::TabLifecycleUnitExternal;
  content::WebContents* web_contents = LoadAndMoveToTab(MakeAgent());
  const int index = tab_strip()->GetIndexOfWebContents(web_contents);

  EXPECT_EQ(GetParam(), TabLifecycleUnitExternal::FromWebContents(web_contents)
                            ->DiscardTab(LifecycleUnitDiscardReason::EXTERNAL,
                                         /*memory_footprint_estimate=*/0));
  ASSERT_EQ(web_contents, tab_strip()->GetWebContentsAt(index));
  EXPECT_NE(nullptr, PrivilegedWebContents::FromWebContents(web_contents));

  // An ordinary tab can always be discarded (control).
  content::WebContents* ordinary_tab = tab_strip()->GetWebContentsAt(0);
  ASSERT_TRUE(content::NavigateToURL(ordinary_tab, other_url()));
  EXPECT_TRUE(TabLifecycleUnitExternal::FromWebContents(ordinary_tab)
                  ->DiscardTab(LifecycleUnitDiscardReason::EXTERNAL,
                               /*memory_footprint_estimate=*/0));
}

}  // namespace
}  // namespace pwc
