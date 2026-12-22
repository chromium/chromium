// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/functional/callback_helpers.h"
#include "base/run_loop.h"
#include "base/scoped_observation.h"
#include "base/test/bind.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "content/browser/bad_message.h"
#include "content/browser/persistent_widgets/persistent_widget_manager.h"
#include "content/browser/renderer_host/frame_tree.h"
#include "content/browser/renderer_host/frame_tree_node.h"
#include "content/browser/renderer_host/navigation_request.h"
#include "content/browser/renderer_host/render_frame_host_impl.h"
#include "content/browser/renderer_host/render_frame_proxy_host.h"
#include "content/browser/storage_partition_impl.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/page_navigator.h"
#include "content/public/browser/render_process_host_observer.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/common/content_features.h"
#include "content/public/common/referrer.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/content_browser_test.h"
#include "content/public/test/content_browser_test_content_browser_client.h"
#include "content/public/test/content_browser_test_utils.h"
#include "content/public/test/content_mock_cert_verifier.h"
#include "content/public/test/test_utils.h"
#include "content/shell/browser/shell.h"
#include "content/test/content_browser_test_utils_internal.h"
#include "mojo/public/cpp/bindings/associated_remote.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "net/dns/mock_host_resolver.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "services/network/public/mojom/web_sandbox_flags.mojom.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/base/page_transition_types.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace content {

namespace {

// Returns the main frame of the only persistent widget attached in
// `web_contents`, or nullptr if there is none.
RenderFrameHostImpl* FindPersistentWidgetRoot(WebContents* web_contents) {
  RenderFrameHostImpl* widget_rfh = nullptr;
  web_contents->ForEachRenderFrameHost([&](RenderFrameHost* rfh) {
    auto* rfh_impl = static_cast<RenderFrameHostImpl*>(rfh);
    if (rfh_impl->frame_tree_node()->IsPersistentWidgetRoot()) {
      widget_rfh = rfh_impl;
    }
  });
  return widget_rfh;
}

// Appends an <iframe> to `parent_rfh` (waiting for `DOMContentLoaded` first if
// needed), waits for it to load, and returns its RenderFrameHost.
RenderFrameHostImpl* AppendIframe(RenderFrameHost* parent_rfh,
                                  const GURL& url,
                                  std::string_view sandbox = {},
                                  bool credentialless = false) {
  auto* parent_impl = static_cast<RenderFrameHostImpl*>(parent_rfh);
  const size_t index = parent_impl->frame_tree_node()->child_count();
  EXPECT_TRUE(ExecJs(parent_rfh, JsReplace(R"(
    (async () => {
      if (!document.body) {
        await new Promise(
            r => window.addEventListener('DOMContentLoaded', r, {once: true}));
      }
      await new Promise(resolve => {
        const iframe = document.createElement('iframe');
        if ($2) {
          iframe.setAttribute('sandbox', $2);
        }
        if ($3) {
          iframe.credentialless = true;
        }
        iframe.src = $1;
        iframe.onload = () => resolve();
        document.body.appendChild(iframe);
      });
    })()
  )",
                                           url, sandbox, credentialless)));
  return static_cast<RenderFrameHostImpl*>(ChildFrameAt(parent_rfh, index));
}

// Observes a persistent widget root RenderFrameHost being created and deleted.
class PersistentWidgetLifecycleObserver : public WebContentsObserver {
 public:
  explicit PersistentWidgetLifecycleObserver(WebContents* web_contents)
      : WebContentsObserver(web_contents) {}

  void RenderFrameCreated(RenderFrameHost* render_frame_host) override {
    if (!deleted_observer_ && render_frame_host->IsPersistentWidgetRoot()) {
      deleted_observer_ =
          std::make_unique<RenderFrameDeletedObserver>(render_frame_host);
      created_loop_.Quit();
    }
  }

  void WaitForWidgetCreatedAndDeleted() {
    created_loop_.Run();
    ASSERT_NE(deleted_observer_, nullptr);
    deleted_observer_->WaitUntilDeleted();
  }

 private:
  base::RunLoop created_loop_;
  std::unique_ptr<RenderFrameDeletedObserver> deleted_observer_;
};

class TestLocalNetworkAccessBrowserClient
    : public ContentBrowserTestContentBrowserClient {
 public:
  ContentBrowserClient::LocalNetworkAccessRequestPolicyOverride
  ShouldOverrideLocalNetworkAccessRequestPolicy(
      BrowserContext* browser_context,
      const url::Origin& origin) override {
    last_origin_ = origin;
    override_called_ = true;
    return ContentBrowserClient::LocalNetworkAccessRequestPolicyOverride::
        kDefault;
  }

  bool override_called() const { return override_called_; }
  const std::optional<url::Origin>& last_origin() const { return last_origin_; }
  void reset() {
    override_called_ = false;
    last_origin_ = std::nullopt;
  }

 private:
  bool override_called_ = false;
  std::optional<url::Origin> last_origin_;
};

}  // namespace

class PersistentWidgetsBrowserTest : public ContentBrowserTest {
 public:
  PersistentWidgetsBrowserTest()
      : https_server_(net::EmbeddedTestServer::TYPE_HTTPS) {
    feature_list_.InitAndEnableFeature(blink::features::kPersistentWidgetAPI);
  }
  ~PersistentWidgetsBrowserTest() override = default;

  void SetUpOnMainThread() override {
    ContentBrowserTest::SetUpOnMainThread();
    mock_cert_verifier_.mock_cert_verifier()->set_default_result(net::OK);
    host_resolver()->AddRule("*", "127.0.0.1");
    https_server_.AddDefaultHandlers(GetTestDataFilePath());
    ASSERT_TRUE(https_server_.Start());
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    ContentBrowserTest::SetUpCommandLine(command_line);
    mock_cert_verifier_.SetUpCommandLine(command_line);
  }

  void SetUpInProcessBrowserTestFixture() override {
    ContentBrowserTest::SetUpInProcessBrowserTestFixture();
    mock_cert_verifier_.SetUpInProcessBrowserTestFixture();
  }

  void TearDown() override {
    if (https_server_.Started()) {
      ASSERT_TRUE(https_server_.ShutdownAndWaitUntilComplete());
    }
    ContentBrowserTest::TearDown();
  }

  void TearDownInProcessBrowserTestFixture() override {
    ContentBrowserTest::TearDownInProcessBrowserTestFixture();
    mock_cert_verifier_.TearDownInProcessBrowserTestFixture();
  }

  net::EmbeddedTestServer* https_server() { return &https_server_; }
  WebContents* web_contents() { return shell()->web_contents(); }
  RenderFrameHost* primary_main_frame() {
    return web_contents()->GetPrimaryMainFrame();
  }

  GURL BasicUrl(std::string_view host = "a.com", std::string_view query = {}) {
    return TestUrl("/persistent_widgets/basic.html", host, query);
  }
  GURL WidgetUrl(std::string_view host = "a.com", std::string_view query = {}) {
    return TestUrl("/persistent_widgets/widget.html", host, query);
  }
  GURL TestUrl(std::string_view path,
               std::string_view host,
               std::string_view query) {
    return https_server_.GetURL(
        host, query.empty() ? std::string(path)
                            : std::string(path) + "?" + std::string(query));
  }

  size_t WidgetCount() {
    auto* mgr = PersistentWidgetManager::FromWebContents(web_contents());
    return mgr ? mgr->GetWidgetCountForTesting() : 0u;
  }

  RenderFrameHostImpl* CreateWidget(RenderFrameHost* parent_rfh,
                                    std::string_view id,
                                    const GURL& url,
                                    std::string_view js_var = {}) {
    TestNavigationManager nav_manager(web_contents(), url);
    EXPECT_TRUE(ExecJs(parent_rfh, JsReplace(R"(
      {
        const widget = document.createElement('persistentwidget');
        widget.id = $1;
        widget.src = $2;
        if ($3) {
          window[$3] = widget;
        }
        document.body.appendChild(widget);
      }
    )",
                                             id, url, js_var)));
    EXPECT_TRUE(nav_manager.WaitForNavigationFinished());
    EXPECT_TRUE(nav_manager.was_successful());
    return FindPersistentWidgetRoot(web_contents());
  }

  void ExpectWidgetBlocked(RenderFrameHost* parent_rfh,
                           std::string_view id,
                           const GURL& url,
                           std::string_view console_pattern) {
    const size_t initial_count = WidgetCount();
    WebContentsConsoleObserver console_observer(web_contents());
    console_observer.SetPattern(std::string(console_pattern));
    EXPECT_TRUE(ExecJs(parent_rfh, JsReplace(R"(
      (async () => {
        if (!document.body) {
          await new Promise(
              r => window.addEventListener('DOMContentLoaded', r,
                                           {once: true}));
        }
        const widget = document.createElement('persistentwidget');
        widget.id = $1;
        widget.src = $2;
        document.body.appendChild(widget);
      })()
    )",
                                             id, url)));
    EXPECT_TRUE(console_observer.Wait());
    EXPECT_EQ(initial_count, WidgetCount());
  }

 private:
  base::test::ScopedFeatureList feature_list_;
  net::EmbeddedTestServer https_server_;
  content::ContentMockCertVerifier mock_cert_verifier_;
};

IN_PROC_BROWSER_TEST_F(PersistentWidgetsBrowserTest,
                       EmbedderTabClosedWithActiveWidget) {
  ASSERT_TRUE(NavigateToURL(shell(), BasicUrl()));
  ASSERT_NE(CreateWidget(primary_main_frame(), "tab-close", WidgetUrl()),
            nullptr);

  // Open a second shell so closing the first does not end the test runner.
  Shell* second_shell = CreateBrowser();
  ASSERT_TRUE(NavigateToURL(second_shell, GURL("about:blank")));

  WebContentsDestroyedWatcher destroyed_watcher(web_contents());
  shell()->Close();
  destroyed_watcher.Wait();
}

IN_PROC_BROWSER_TEST_F(PersistentWidgetsBrowserTest,
                       SubframeSecurityStateAndLocalNetworkAccess) {
  TestLocalNetworkAccessBrowserClient client;
  const GURL embedder_url = BasicUrl();
  const GURL widget_url = WidgetUrl();
  ASSERT_TRUE(NavigateToURL(shell(), embedder_url));
  client.reset();

  TestNavigationManager nav_manager(web_contents(), widget_url);
  EXPECT_TRUE(ExecJs(web_contents(), JsReplace(R"(
    const widget = document.createElement('persistentwidget');
    widget.id = 'lna-widget';
    widget.src = $1;
    document.body.appendChild(widget);
  )",
                                               widget_url)));
  ASSERT_TRUE(nav_manager.WaitForRequestStart());

  auto* nav_request =
      static_cast<NavigationRequest*>(nav_manager.GetNavigationHandle());
  ASSERT_NE(nav_request, nullptr);

  // BuildClientSecurityStateForNavigationFetch treats persistent widgets as
  // subframe navigations and invokes the initiator-origin LNA policy hook.
  network::mojom::ClientSecurityStatePtr security_state =
      nav_request->BuildClientSecurityStateForNavigationFetch();
  ASSERT_FALSE(security_state.is_null());
  EXPECT_TRUE(client.override_called());
  EXPECT_EQ(url::Origin::Create(embedder_url), client.last_origin());
  EXPECT_EQ(security_state->local_network_access_request_policy,
            network::mojom::LocalNetworkAccessRequestPolicy::kPermissionBlock);

  // ResolveLocalNetworkAccess also treats persistent widgets as subframes
  // rather than main frames (which would immediately allow).
  auto* partition = static_cast<StoragePartitionImpl*>(
      web_contents()->GetBrowserContext()->GetDefaultStoragePartition());
  mojo::Remote<network::mojom::URLLoaderNetworkServiceObserver> observer(
      partition->CreateURLLoaderNetworkObserverForNavigationRequest(
          *nav_request));
  base::test::TestFuture<network::mojom::LocalNetworkAccessResult> lna_result;
  observer->OnLocalNetworkAccessPermissionRequired(
      network::mojom::TransportType::kDirect,
      network::mojom::IPAddressSpace::kLocal, lna_result.GetCallback());
  EXPECT_EQ(network::mojom::LocalNetworkAccessResult::kDenied,
            lna_result.Get());

  nav_manager.ResumeNavigation();
}

IN_PROC_BROWSER_TEST_F(PersistentWidgetsBrowserTest,
                       BasicInvariantsReferrerAndOpenURL) {
  const GURL embedder_url = BasicUrl("a.com", "secret=path");
  const GURL widget_url_1 = WidgetUrl("a.com", "1");
  const GURL widget_url_2 = WidgetUrl("a.com", "2");
  ASSERT_TRUE(NavigateToURL(shell(), embedder_url));

  // Dynamically inserting <meta name="referrer"> and a <persistentwidget> in
  // the same script turn must observe the updated Referrer-Policy in the
  // browser, because PersistentWidgetManager is associated with the frame's
  // navigation channel alongside PolicyContainerHost.
  TestNavigationManager widget_nav(web_contents(), widget_url_1);
  EXPECT_TRUE(ExecJs(web_contents(), JsReplace(R"(
    const meta = document.createElement('meta');
    meta.name = 'referrer';
    meta.content = 'origin';
    document.head.appendChild(meta);
    const widget = document.createElement('persistentwidget');
    widget.id = 'invariants-widget';
    widget.src = $1;
    document.body.appendChild(widget);
  )",
                                               widget_url_1)));
  ASSERT_TRUE(widget_nav.WaitForNavigationFinished());
  EXPECT_TRUE(widget_nav.was_successful());

  RenderFrameHostImpl* widget_rfh = FindPersistentWidgetRoot(web_contents());
  ASSERT_NE(widget_rfh, nullptr);

  // Initial navigation respects the embedder's Referrer-Policy.
  EXPECT_EQ(url::Origin::Create(embedder_url).Serialize() + "/",
            EvalJs(widget_rfh, "document.referrer"));

  // No real DOM opener across BrowsingInstances.
  EXPECT_EQ(nullptr, widget_rfh->frame_tree_node()->opener());
  EXPECT_EQ(nullptr, widget_rfh->frame_tree_node()
                         ->first_live_main_frame_in_original_opener_chain());
  EXPECT_EQ(true, EvalJs(widget_rfh, "window.opener === null"));
  EXPECT_EQ("", EvalJs(widget_rfh, "window.name"));

  // Never the outermost main frame; resolves outer document to the embedder.
  EXPECT_FALSE(widget_rfh->IsOutermostMainFrame());
  EXPECT_FALSE(widget_rfh->frame_tree_node()->IsOutermostMainFrame());
  EXPECT_EQ(primary_main_frame(), widget_rfh->GetParentOrOuterDocument());
  EXPECT_EQ(primary_main_frame(), widget_rfh->GetOutermostMainFrame());

  // Same-tab WebContents::OpenURL() targeting the widget's FrameTreeNode
  // navigates the widget rather than the primary FrameTree.
  TestNavigationManager open_url_nav(web_contents(), widget_url_2);
  OpenURLParams params(
      widget_url_2, Referrer(), widget_rfh->GetFrameTreeNodeId(),
      ui::mojom::WindowOpenDisposition::kCurrentTab, ui::PAGE_TRANSITION_LINK,
      /*is_renderer_initiated=*/false);
  EXPECT_EQ(web_contents(),
            web_contents()->OpenURL(params, /*navigation_handle_callback=*/{}));
  ASSERT_TRUE(open_url_nav.WaitForNavigationFinished());
  EXPECT_TRUE(open_url_nav.was_successful());
  EXPECT_EQ(embedder_url, primary_main_frame()->GetLastCommittedURL());
  EXPECT_EQ(widget_url_2,
            FindPersistentWidgetRoot(web_contents())->GetLastCommittedURL());
}

// Inserting a second <persistentwidget> with the same src and id replaces the
// existing widget and detaches the displaced element.
IN_PROC_BROWSER_TEST_F(PersistentWidgetsBrowserTest,
                       DuplicateKeyReplacesExistingWidget) {
  const GURL widget_url = WidgetUrl();
  ASSERT_TRUE(NavigateToURL(shell(), BasicUrl()));

  RenderFrameHostImpl* first_rfh = CreateWidget(
      primary_main_frame(), "duplicate-key", widget_url, "firstWidget");
  ASSERT_NE(first_rfh, nullptr);
  EXPECT_EQ(1u, WidgetCount());
  RenderFrameDeletedObserver first_deleted(first_rfh);

  ASSERT_NE(CreateWidget(primary_main_frame(), "duplicate-key", widget_url,
                         "secondWidget"),
            nullptr);
  first_deleted.WaitUntilDeleted();
  EXPECT_EQ(1u, WidgetCount());

  // Updating `firstWidget.id` to a distinct key attaches a new widget without
  // affecting `secondWidget`.
  TestNavigationManager reattach_nav(web_contents(), widget_url);
  EXPECT_TRUE(ExecJs(web_contents(), "firstWidget.id = 'distinct-key';"));
  ASSERT_TRUE(reattach_nav.WaitForNavigationFinished());
  EXPECT_TRUE(reattach_nav.was_successful());
  EXPECT_EQ(2u, WidgetCount());
}

IN_PROC_BROWSER_TEST_F(PersistentWidgetsBrowserTest,
                       NestedWidgetCreationBlocked) {
  const GURL widget_url = WidgetUrl();
  ASSERT_TRUE(NavigateToURL(shell(), BasicUrl()));

  RenderFrameHostImpl* widget_rfh =
      CreateWidget(primary_main_frame(), "nested-outer", widget_url);
  ASSERT_NE(widget_rfh, nullptr);
  RenderFrameHostWrapper widget_wrapper(widget_rfh);

  for (const char* nested_id : {"nested-outer", "nested-inner"}) {
    SCOPED_TRACE(nested_id);
    ExpectWidgetBlocked(
        widget_rfh, nested_id, widget_url,
        "PersistentWidget attach error: <persistentwidget> cannot be created "
        "inside another <persistentwidget>.");
    EXPECT_FALSE(widget_wrapper.IsDestroyed());
  }
}

IN_PROC_BROWSER_TEST_F(PersistentWidgetsBrowserTest,
                       CrossOriginWidgetCreationBlocked) {
  const GURL cross_origin_widget_url = WidgetUrl("b.com");
  ASSERT_TRUE(NavigateToURL(shell(), BasicUrl("a.com")));

  // Direct cross-origin <persistentwidget> from a.com to b.com.
  ExpectWidgetBlocked(primary_main_frame(), "cross-origin-widget",
                      cross_origin_widget_url,
                      "*<persistentwidget> must be same-origin*");

  // Cross-origin iframe (b.com inside a.com) creating a b.com widget.
  RenderFrameHostImpl* iframe_rfh =
      AppendIframe(primary_main_frame(), BasicUrl("b.com"));
  ASSERT_NE(iframe_rfh, nullptr);
  ExpectWidgetBlocked(iframe_rfh, "iframe-own-origin-widget",
                      cross_origin_widget_url,
                      "*<persistentwidget> must be same-origin*");
}

IN_PROC_BROWSER_TEST_F(PersistentWidgetsBrowserTest,
                       CrossOriginWidgetSelfNavigationAndRedirectBlocked) {
  const GURL widget_url = WidgetUrl("a.com");
  const GURL cross_origin_url = WidgetUrl("b.com");
  const GURL redirect_url = https_server()->GetURL(
      "a.com", "/server-redirect?" + cross_origin_url.spec());
  ASSERT_TRUE(NavigateToURL(shell(), BasicUrl("a.com")));

  RenderFrameHostImpl* widget_rfh =
      CreateWidget(primary_main_frame(), "self-nav-widget", widget_url);
  ASSERT_NE(widget_rfh, nullptr);

  for (const GURL& target : {cross_origin_url, redirect_url}) {
    TestNavigationManager nav(web_contents(), target);
    EXPECT_TRUE(ExecJs(widget_rfh, JsReplace("location.href = $1;", target)));
    ASSERT_TRUE(nav.WaitForNavigationFinished());
    EXPECT_FALSE(nav.was_committed());
    EXPECT_EQ(url::Origin::Create(widget_url),
              widget_rfh->GetLastCommittedOrigin());
  }
}

IN_PROC_BROWSER_TEST_F(PersistentWidgetsBrowserTest,
                       CrossOriginIframeInsidePersistentWidget) {
  const GURL embedder_url = BasicUrl("a.com");
  const GURL cross_site_url = BasicUrl("b.com");
  ASSERT_TRUE(NavigateToURL(shell(), embedder_url));

  // Keep a b.com iframe alive in the primary page so the b.com process stays
  // alive when the widget's b.com subframe is navigated away below.
  if (AreAllSitesIsolatedForTesting()) {
    ASSERT_NE(AppendIframe(primary_main_frame(), cross_site_url), nullptr);
  }

  RenderFrameHostImpl* widget_rfh =
      CreateWidget(primary_main_frame(), "cross-origin-iframe", WidgetUrl());
  ASSERT_NE(widget_rfh, nullptr);

  RenderFrameHostImpl* iframe_rfh = AppendIframe(widget_rfh, cross_site_url);
  ASSERT_NE(iframe_rfh, nullptr);
  EXPECT_EQ(url::Origin::Create(cross_site_url),
            iframe_rfh->GetLastCommittedOrigin());
  EXPECT_FALSE(iframe_rfh->IsOutermostMainFrame());
  EXPECT_EQ(widget_rfh, iframe_rfh->GetParent());
  EXPECT_EQ(widget_rfh, iframe_rfh->GetMainFrame());
  EXPECT_EQ(primary_main_frame(), iframe_rfh->GetOutermostMainFrame());

  if (AreAllSitesIsolatedForTesting()) {
    EXPECT_NE(widget_rfh->GetProcess(), iframe_rfh->GetProcess());
    RenderFrameProxyHost* b_proxy =
        widget_rfh->browsing_context_state()->GetRenderFrameProxyHost(
            iframe_rfh->GetSiteInstance()->group());
    ASSERT_NE(b_proxy, nullptr);
    EXPECT_NE(b_proxy, widget_rfh->frame_tree_node()
                           ->render_manager()
                           ->GetProxyToOuterDelegate());

    // Tearing down the non-outer-delegate b.com proxy must not tear down the
    // persistent widget itself.
    RenderFrameDeletedObserver b_deleted(iframe_rfh);
    EXPECT_TRUE(ExecJs(widget_rfh, JsReplace(R"(
      new Promise(resolve => {
        const iframe = document.querySelector('iframe');
        iframe.onload = () => resolve();
        iframe.src = $1;
      })
    )",
                                             embedder_url)));
    b_deleted.WaitUntilDeleted();
    EXPECT_TRUE(
        ExecJs(widget_rfh, "document.querySelector('iframe').remove();"));
    EXPECT_EQ(1u, WidgetCount());
    EXPECT_EQ(widget_rfh, FindPersistentWidgetRoot(web_contents()));
    EXPECT_EQ(2, EvalJs(widget_rfh, "1 + 1"));
  }
}

IN_PROC_BROWSER_TEST_F(PersistentWidgetsBrowserTest,
                       PartitionedContextsCannotCreatePersistentWidget) {
  const GURL url_a = BasicUrl("a.com");
  const GURL widget_url_a = WidgetUrl("a.com");
  constexpr char kPattern[] =
      "*PersistentWidget attach error: <persistentwidget> cannot be created in "
      "a partitioned or fenced context.*";
  ASSERT_TRUE(NavigateToURL(shell(), url_a));

  // 1. Credentialless same-origin iframe (nonce-partitioned StorageKey).
  RenderFrameHostImpl* credentialless_rfh = AppendIframe(
      primary_main_frame(), url_a, /*sandbox=*/{}, /*credentialless=*/true);
  ASSERT_NE(credentialless_rfh, nullptr);
  EXPECT_TRUE(credentialless_rfh->IsCredentialless());
  ExpectWidgetBlocked(credentialless_rfh, "credentialless-widget", widget_url_a,
                      kPattern);

  // 2. A->B->A iframe (third-party StorageKey despite matching top origin).
  RenderFrameHostImpl* b_rfh =
      AppendIframe(primary_main_frame(), BasicUrl("b.com"));
  ASSERT_NE(b_rfh, nullptr);
  RenderFrameHostImpl* nested_a_rfh = AppendIframe(b_rfh, url_a);
  ASSERT_NE(nested_a_rfh, nullptr);
  ExpectWidgetBlocked(nested_a_rfh, "aba-widget", widget_url_a, kPattern);
}

IN_PROC_BROWSER_TEST_F(PersistentWidgetsBrowserTest,
                       SandboxedEmbedderSandboxFlagsInherited) {
  const GURL embedder_url = BasicUrl();
  ASSERT_TRUE(NavigateToURL(shell(), embedder_url));

  RenderFrameHostImpl* iframe_rfh = AppendIframe(
      primary_main_frame(), embedder_url, "allow-scripts allow-same-origin");
  ASSERT_NE(iframe_rfh, nullptr);
  ASSERT_NE(network::mojom::WebSandboxFlags::kNone,
            iframe_rfh->active_sandbox_flags());

  RenderFrameHostImpl* widget_rfh =
      CreateWidget(iframe_rfh, "sandboxed-widget", WidgetUrl());
  ASSERT_NE(widget_rfh, nullptr);
  EXPECT_EQ(iframe_rfh->active_sandbox_flags(),
            widget_rfh->active_sandbox_flags());
}

// When the embedder and widget share a renderer process, terminating it removes
// the widget from `widgets_` immediately and defers FrameTree::Shutdown() to a
// posted task rather than destroying the widget synchronously inside
// ProcessDied().
IN_PROC_BROWSER_TEST_F(PersistentWidgetsBrowserTest,
                       SharedRenderProcessTerminated) {
  RenderProcessHost::SetMaxRendererProcessCount(1);
  base::ScopedClosureRunner reset_max_processes(
      base::BindOnce(&RenderProcessHost::SetMaxRendererProcessCount, 0));

  ASSERT_TRUE(NavigateToURL(shell(), BasicUrl()));
  RenderFrameHostImpl* widget_rfh =
      CreateWidget(primary_main_frame(), "shared-crash", WidgetUrl());
  ASSERT_NE(widget_rfh, nullptr);

  RenderProcessHost* process = primary_main_frame()->GetProcess();
  ASSERT_EQ(process, widget_rfh->GetProcess());
  RenderFrameHostWrapper widget_wrapper(widget_rfh);
  const FrameTreeNodeId widget_ftn_id = widget_rfh->GetFrameTreeNodeId();

  bool process_exited = false;
  size_t count_during_exit = 999u;
  bool destroyed_during_exit = true;
  class ProcessExitObserver : public RenderProcessHostObserver {
   public:
    ProcessExitObserver(RenderProcessHost* process, base::OnceClosure on_exited)
        : on_exited_(std::move(on_exited)) {
      observation_.Observe(process);
    }
    void RenderProcessExited(RenderProcessHost*,
                             const ChildProcessTerminationInfo&) override {
      observation_.Reset();
      std::move(on_exited_).Run();
    }

   private:
    base::ScopedObservation<RenderProcessHost, RenderProcessHostObserver>
        observation_{this};
    base::OnceClosure on_exited_;
  } exit_observer(process, base::BindLambdaForTesting([&]() {
                    process_exited = true;
                    count_during_exit = WidgetCount();
                    destroyed_during_exit = widget_wrapper.IsDestroyed();
                  }));

  base::RunLoop ftn_deleted_loop;
  class FrameDeletedWaiter : public WebContentsObserver {
   public:
    FrameDeletedWaiter(WebContents* web_contents,
                       FrameTreeNodeId target_id,
                       base::OnceClosure on_deleted)
        : WebContentsObserver(web_contents),
          target_id_(target_id),
          on_deleted_(std::move(on_deleted)) {}
    void FrameDeleted(FrameTreeNodeId id) override {
      if (id == target_id_ && on_deleted_) {
        std::move(on_deleted_).Run();
      }
    }

   private:
    FrameTreeNodeId target_id_;
    base::OnceClosure on_deleted_;
  } ftn_waiter(web_contents(), widget_ftn_id, ftn_deleted_loop.QuitClosure());

  RenderProcessHostWatcher crash_observer(
      process, RenderProcessHostWatcher::WATCH_FOR_PROCESS_EXIT);
  process->Shutdown(0);
  crash_observer.Wait();
  EXPECT_TRUE(process_exited);
  EXPECT_EQ(0u, count_during_exit);
  EXPECT_FALSE(destroyed_during_exit);
  ftn_deleted_loop.Run();
  EXPECT_TRUE(widget_wrapper.IsDestroyed());
}

class PersistentWidgetsNoProcessReuseBrowserTest
    : public PersistentWidgetsBrowserTest {
 public:
  PersistentWidgetsNoProcessReuseBrowserTest() {
    feature_list_.InitAndEnableFeature(features::kDisableProcessReuse);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// When the embedder's process dies while the widget lives in a separate, live
// process, the widget is destroyed synchronously instead of being deferred.
IN_PROC_BROWSER_TEST_F(PersistentWidgetsNoProcessReuseBrowserTest,
                       EmbedderProcessTerminatedWithWidgetInOtherProcess) {
  ASSERT_TRUE(NavigateToURL(shell(), BasicUrl()));
  RenderFrameHostImpl* widget_rfh =
      CreateWidget(primary_main_frame(), "other-process", WidgetUrl());
  ASSERT_NE(widget_rfh, nullptr);

  RenderProcessHost* embedder_process = primary_main_frame()->GetProcess();
  ASSERT_NE(embedder_process, widget_rfh->GetProcess());

  RenderProcessHostWatcher crash_observer(
      embedder_process, RenderProcessHostWatcher::WATCH_FOR_PROCESS_EXIT);
  RenderFrameDeletedObserver deleted_observer(widget_rfh);
  embedder_process->Shutdown(0);
  crash_observer.Wait();

  EXPECT_EQ(0u, WidgetCount());
  EXPECT_TRUE(deleted_observer.deleted());
  EXPECT_EQ(nullptr, FindPersistentWidgetRoot(web_contents()));
}

IN_PROC_BROWSER_TEST_F(PersistentWidgetsBrowserTest,
                       ElementRemovedBeforeAttachReply) {
  ASSERT_TRUE(NavigateToURL(shell(), BasicUrl()));

  PersistentWidgetLifecycleObserver lifecycle_observer(web_contents());
  EXPECT_TRUE(ExecJs(web_contents(), JsReplace(R"(
    window.removedWidget = document.createElement('persistentwidget');
    removedWidget.id = 'removed-before-reply';
    removedWidget.src = $1;
    document.body.appendChild(removedWidget);
    removedWidget.remove();
  )",
                                               WidgetUrl())));
  lifecycle_observer.WaitForWidgetCreatedAndDeleted();
  EXPECT_EQ(0u, WidgetCount());
}

IN_PROC_BROWSER_TEST_F(PersistentWidgetsBrowserTest,
                       AttributeMutationsAndRemoval) {
  const GURL widget_url_1 = WidgetUrl("a.com", "1");
  const GURL widget_url_2 = WidgetUrl("a.com", "2");
  ASSERT_TRUE(NavigateToURL(shell(), BasicUrl()));
  ASSERT_NE(
      CreateWidget(primary_main_frame(), "mut-id-1", widget_url_1, "mutWidget"),
      nullptr);

  auto expect_replaced = [&](std::string_view script, const GURL& expected) {
    RenderFrameDeletedObserver old_deleted(
        FindPersistentWidgetRoot(web_contents()));
    TestNavigationManager nav(web_contents(), expected);
    EXPECT_TRUE(ExecJs(web_contents(), script));
    old_deleted.WaitUntilDeleted();
    ASSERT_TRUE(nav.WaitForNavigationFinished());
    EXPECT_TRUE(nav.was_successful());
    EXPECT_EQ(1u, WidgetCount());
    EXPECT_EQ(expected,
              FindPersistentWidgetRoot(web_contents())->GetLastCommittedURL());
  };

  // Updating `src` or `id` detaches the old widget and creates a new one.
  expect_replaced(JsReplace("mutWidget.src = $1;", widget_url_2), widget_url_2);
  expect_replaced("mutWidget.id = 'mut-id-2';", widget_url_2);

  // Removing and reinserting the element tears down and recreates the widget.
  {
    RenderFrameDeletedObserver old_deleted(
        FindPersistentWidgetRoot(web_contents()));
    EXPECT_TRUE(ExecJs(web_contents(), "mutWidget.remove();"));
    old_deleted.WaitUntilDeleted();
    EXPECT_EQ(0u, WidgetCount());

    TestNavigationManager nav(web_contents(), widget_url_2);
    EXPECT_TRUE(
        ExecJs(web_contents(), "document.body.appendChild(mutWidget);"));
    ASSERT_TRUE(nav.WaitForNavigationFinished());
    EXPECT_TRUE(nav.was_successful());
    EXPECT_EQ(1u, WidgetCount());
  }

  // Removing `src` detaches the active widget.
  {
    RenderFrameDeletedObserver old_deleted(
        FindPersistentWidgetRoot(web_contents()));
    EXPECT_TRUE(ExecJs(web_contents(), "mutWidget.removeAttribute('src');"));
    old_deleted.WaitUntilDeleted();
    EXPECT_EQ(0u, WidgetCount());
  }

  // Mutating `src` while an attach is in flight discards the superseded widget.
  base::RunLoop committed_loop;
  DidFinishNavigationObserver nav_observer(
      web_contents(), base::BindLambdaForTesting([&](NavigationHandle* handle) {
        if (handle->HasCommitted() && handle->GetURL() == widget_url_2) {
          committed_loop.Quit();
        }
      }));
  EXPECT_TRUE(ExecJs(web_contents(),
                     JsReplace("mutWidget.src = $1; mutWidget.src = $2;",
                               widget_url_1, widget_url_2)));
  committed_loop.Run();
  EXPECT_EQ(1u, WidgetCount());
  EXPECT_EQ(widget_url_2,
            FindPersistentWidgetRoot(web_contents())->GetLastCommittedURL());
}

class PersistentWidgetsDisabledBrowserTest : public ContentBrowserTest {
 public:
  PersistentWidgetsDisabledBrowserTest() {
    feature_list_.InitAndDisableFeature(blink::features::kPersistentWidgetAPI);
  }
  ~PersistentWidgetsDisabledBrowserTest() override = default;

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(PersistentWidgetsDisabledBrowserTest,
                       FeatureDisabledKill) {
  ASSERT_TRUE(NavigateToURL(
      shell(),
      GURL("data:text/html,<!DOCTYPE html><html><body></body></html>")));

  auto* rfh = static_cast<RenderFrameHostImpl*>(
      shell()->web_contents()->GetPrimaryMainFrame());
  RenderProcessHostBadIpcMessageWaiter kill_waiter(rfh->GetProcess());

  mojo::AssociatedRemote<blink::mojom::PersistentWidgetManager>
      persistent_widget_manager;
  PersistentWidgetManager::BindReceiver(
      rfh, persistent_widget_manager.BindNewEndpointAndPassDedicatedReceiver());

  EXPECT_EQ(bad_message::PWM_USE_WITHOUT_FEATURE,
            kill_waiter.Wait().value_or(bad_message::BAD_MESSAGE_MAX));
}

}  // namespace content
