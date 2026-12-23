// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/location.h"
#include "base/memory/weak_ptr.h"
#include "base/run_loop.h"
#include "base/strings/strcat.h"
#include "base/strings/stringprintf.h"
#include "base/synchronization/lock.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/bind.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/thread_annotations.h"
#include "base/time/time.h"
#include "base/timer/elapsed_timer.h"
#include "content/browser/back_forward_cache_test_util.h"
#include "content/browser/browser_context_impl.h"
#include "content/browser/preloading/prefetch/pre_prefetch_service_impl.h"
#include "content/browser/preloading/prefetch/prefetch_container.h"
#include "content/browser/preloading/prefetch/prefetch_document_manager.h"
#include "content/browser/preloading/prefetch/prefetch_features.h"
#include "content/browser/preloading/prefetch/prefetch_service.h"
#include "content/browser/preloading/preload_activation_report_manager.h"
#include "content/browser/preloading/preload_activation_report_utils.h"
#include "content/browser/preloading/preloading.h"
#include "content/browser/renderer_host/render_frame_host_impl.h"
#include "content/browser/web_contents/web_contents_impl.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/pre_prefetch_handle.h"
#include "content/public/browser/pre_prefetch_service.h"
#include "content/public/browser/prefetch_handle.h"
#include "content/public/browser/preload_pipeline_info.h"
#include "content/public/browser/prerender_handle.h"
#include "content/public/browser/restore_type.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_delegate.h"
#include "content/public/common/content_features.h"
#include "content/public/test/back_forward_cache_util.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/content_browser_test.h"
#include "content/public/test/content_browser_test_content_browser_client.h"
#include "content/public/test/content_browser_test_utils.h"
#include "content/public/test/prefetch_test_util.h"
#include "content/public/test/preloading_test_util.h"
#include "content/public/test/prerender_test_util.h"
#include "content/public/test/test_frame_navigation_observer.h"
#include "content/public/test/test_navigation_observer.h"
#include "content/public/test/url_loader_interceptor.h"
#include "content/shell/browser/shell.h"
#include "net/cookies/canonical_cookie_test_helpers.h"
#include "net/cookies/cookie_setting_override.h"
#include "net/dns/mock_host_resolver.h"
#include "net/http/http_request_headers.h"
#include "net/http/http_status_code.h"
#include "net/test/embedded_test_server/controllable_http_response.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "net/test/embedded_test_server/expectation_handler.h"
#include "services/network/public/cpp/features.h"
#include "services/network/public/cpp/ip_address_space_overrides_test_utils.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "third_party/blink/public/common/storage_key/storage_key.h"
#include "third_party/blink/public/mojom/loader/referrer.mojom.h"
#include "third_party/blink/public/mojom/speculation_rules/speculation_rules.mojom.h"
#include "url/origin.h"

namespace content {
namespace {

class MockContentBrowserClient : public ContentBrowserTestContentBrowserClient {
 public:
  void LogWebFeatureForCurrentPage(RenderFrameHost* render_frame_host,
                                   blink::mojom::WebFeature feature) override {
    logged_features_.push_back(feature);
  }
  const std::vector<blink::mojom::WebFeature>& logged_features() const {
    return logged_features_;
  }

  bool IsFullCookieAccessAllowed(
      BrowserContext* browser_context,
      WebContents* web_contents,
      const GURL& url,
      const blink::StorageKey& storage_key,
      net::CookieSettingOverrides overrides) override {
    if (is_full_cookie_access_allowed_.has_value()) {
      return *is_full_cookie_access_allowed_;
    }
    return ContentBrowserTestContentBrowserClient::IsFullCookieAccessAllowed(
        browser_context, web_contents, url, storage_key, overrides);
  }

  void set_is_full_cookie_access_allowed(bool allowed) {
    is_full_cookie_access_allowed_ = allowed;
  }

 private:
  std::vector<blink::mojom::WebFeature> logged_features_;
  std::optional<bool> is_full_cookie_access_allowed_;
};

using net::test_server::ControllableHttpResponse;

class NavPrefetchBrowserTest : public ContentBrowserTest,
                               public BackForwardCacheMetricsTestMatcher {
 public:
  NavPrefetchBrowserTest()
      : prerender_helper_(test::PrerenderTestHelper(base::BindRepeating(
            [](NavPrefetchBrowserTest* that) {
              return that->shell()->web_contents();
            },
            base::Unretained(this)))) {
    feature_list_.InitAndEnableFeature(
        features::kPreloadingRespectUserAgentOverride);
  }

  void SetUpOnMainThread() override {
    host_resolver()->AddRule("*", "127.0.0.1");
    ukm_recorder_ = std::make_unique<ukm::TestAutoSetUkmRecorder>();
    attempt_ukm_entry_builder_ =
        std::make_unique<test::PreloadingAttemptUkmEntryBuilder>(
            content_preloading_predictor::kSpeculationRules);

    ssl_server_.RegisterRequestMonitor(
        base::BindRepeating(&NavPrefetchBrowserTest::MonitorResourceRequest,
                            base::Unretained(this)));
    ssl_server_.AddDefaultHandlers(GetTestDataFilePath());
    ssl_server_.SetSSLConfig(
        net::test_server::EmbeddedTestServer::CERT_TEST_NAMES);
    ASSERT_TRUE(ssl_server_.Start());
  }

  void StartPrefetch(const GURL& url) {
    auto* prefetch_document_manager =
        PrefetchDocumentManager::GetOrCreateForCurrentDocument(
            shell()->web_contents()->GetPrimaryMainFrame());
    auto candidate = blink::mojom::SpeculationCandidate::New();
    candidate->tags = {std::nullopt};
    candidate->url = url;
    candidate->action = blink::mojom::SpeculationAction::kPrefetch;
    candidate->eagerness = blink::mojom::SpeculationEagerness::kImmediate;
    candidate->referrer = Referrer::SanitizeForRequest(
        url, blink::mojom::Referrer(
                 shell()->web_contents()->GetURL(),
                 network::mojom::ReferrerPolicy::kStrictOriginWhenCrossOrigin));
    std::vector<blink::mojom::SpeculationCandidatePtr> candidates;
    candidates.push_back(std::move(candidate));
    prefetch_document_manager->ProcessCandidates(candidates);
  }

  void ResetSSLConfig(
      net::test_server::EmbeddedTestServer::ServerCertificate cert,
      const net::SSLServerConfig& ssl_config) {
    ASSERT_TRUE(ssl_server_.ResetSSLConfig(cert, ssl_config));
  }

  RenderFrameHostImpl& GetPrimaryMainFrameHost() {
    return static_cast<WebContentsImpl*>(shell()->web_contents())
        ->GetPrimaryPage()
        .GetMainDocument();
  }

  void MonitorResourceRequest(const net::test_server::HttpRequest& request) {
    // This should be called on `EmbeddedTestServer::io_thread_`.
    EXPECT_FALSE(BrowserThread::CurrentlyOn(content::BrowserThread::UI));
    base::AutoLock auto_lock(lock_);
    std::string path = request.GetURL().PathForRequest();
    request_count_by_path_[path]++;
    if (auto ua_it = request.headers.find(net::HttpRequestHeaders::kUserAgent);
        ua_it != request.headers.end()) {
      request_user_agent_by_path_[path] = ua_it->second;
    }
    if (auto fs_it = request.headers.find("Sec-Fetch-Site");
        fs_it != request.headers.end()) {
      request_sec_fetch_site_by_path_[path] = fs_it->second;
    }
    if (request_quit_closures_.contains(path)) {
      std::move(request_quit_closures_[path]).Run();
      request_quit_closures_.erase(path);
    }
  }

  void WaitForRequest(const GURL& url) {
    EXPECT_TRUE(BrowserThread::CurrentlyOn(BrowserThread::UI));
    std::string path = url.PathForRequest();
    base::RunLoop loop;
    {
      base::AutoLock auto_lock(lock_);
      if (request_count_by_path_[path] > 0) {
        return;
      }
      request_quit_closures_[path] = loop.QuitClosure();
    }
    loop.Run();
  }

  int GetRequestCount(const GURL& url) {
    EXPECT_TRUE(BrowserThread::CurrentlyOn(BrowserThread::UI));
    base::AutoLock auto_lock(lock_);
    return request_count_by_path_[url.PathForRequest()];
  }

  const std::string& GetLastReceivedUserAgent(const GURL& url) {
    EXPECT_TRUE(BrowserThread::CurrentlyOn(BrowserThread::UI));
    base::AutoLock auto_lock(lock_);
    return request_user_agent_by_path_[url.PathForRequest()];
  }

  std::string GetLastReceivedSecFetchSite(const GURL& url) {
    EXPECT_TRUE(BrowserThread::CurrentlyOn(BrowserThread::UI));
    base::AutoLock auto_lock(lock_);
    auto it = request_sec_fetch_site_by_path_.find(url.PathForRequest());
    return it != request_sec_fetch_site_by_path_.end() ? it->second
                                                       : std::string();
  }

  // BackForwardCacheMetricsTestMatcher implementation.
  const base::HistogramTester& histogram_tester() override {
    return histogram_tester_;
  }

  // BackForwardCacheMetricsTestMatcher implementation.
  const ukm::TestAutoSetUkmRecorder& ukm_recorder() override {
    return *ukm_recorder_;
  }

  const test::PreloadingAttemptUkmEntryBuilder& attempt_entry_builder() {
    return *attempt_ukm_entry_builder_;
  }

  WebContentsImpl& web_contents() {
    return static_cast<WebContentsImpl&>(*shell()->web_contents());
  }

  BrowserContextImpl& browser_context() {
    return *BrowserContextImpl::From(web_contents().GetBrowserContext());
  }

  RenderFrameHostImpl& render_frame_host_impl() {
    RenderFrameHost& rfh = *web_contents().GetPrimaryMainFrame();
    return static_cast<RenderFrameHostImpl&>(rfh);
  }

  PrefetchService& prefetch_service() {
    return *browser_context().GetPrefetchService();
  }

  test::PrerenderTestHelper& prerender_helper() { return prerender_helper_; }

 protected:
  GURL GetUrl(const std::string& host, const std::string& path) const {
    return ssl_server_.GetURL(host, path);
  }

  std::unique_ptr<ControllableHttpResponse> RegisterControllableHttpResponse(
      const std::string& path) {
    return std::make_unique<ControllableHttpResponse>(&ssl_server_, path);
  }

  std::unique_ptr<net::test_server::ExpectationHandler>
  RegisterExpectationHandler() {
    return std::make_unique<net::test_server::ExpectationHandler>(&ssl_server_);
  }

 private:
  test::PrerenderTestHelper prerender_helper_;

  base::test::ScopedFeatureList feature_list_;
  base::ScopedMockElapsedTimersForTest test_timer_;

  net::test_server::EmbeddedTestServer ssl_server_{
      net::test_server::EmbeddedTestServer::TYPE_HTTPS};

  std::map<std::string, int> request_count_by_path_ GUARDED_BY(lock_);
  std::map<std::string, std::string> request_user_agent_by_path_
      GUARDED_BY(lock_);
  std::map<std::string, std::string> request_sec_fetch_site_by_path_
      GUARDED_BY(lock_);
  std::map<std::string, base::OnceClosure> request_quit_closures_
      GUARDED_BY(lock_);

  base::HistogramTester histogram_tester_;
  std::unique_ptr<ukm::TestAutoSetUkmRecorder> ukm_recorder_;
  std::unique_ptr<test::PreloadingAttemptUkmEntryBuilder>
      attempt_ukm_entry_builder_;
  // Disable sampling for UKM preloading logs.
  test::PreloadingConfigOverride preloading_config_override_;

  base::test::ScopedFeatureList scoped_feature_list_;

  base::Lock lock_;
};

IN_PROC_BROWSER_TEST_F(NavPrefetchBrowserTest,
                       DoesNotHangIfCancelledWhileWaitingForHead) {
  ControllableHttpResponse response1(embedded_test_server(), "/next");
  ControllableHttpResponse response2(embedded_test_server(), "/next");
  ASSERT_TRUE(embedded_test_server()->Start());

  GURL referrer_url = embedded_test_server()->GetURL("/empty.html");
  GURL next_url = embedded_test_server()->GetURL("/next");
  ASSERT_TRUE(NavigateToURL(shell(), referrer_url));

  // Prefetch the next page and wait for that request to arrive.
  StartPrefetch(next_url);
  response1.WaitForRequest();

  // Start a navigation which may block on head (since we haven't sent it).
  RenderFrameHost* rfh = shell()->web_contents()->GetPrimaryMainFrame();
  TestFrameNavigationObserver nav_observer(rfh);
  ASSERT_TRUE(BeginNavigateToURLFromRenderer(rfh, next_url));
  ASSERT_TRUE(nav_observer.navigation_started());

  // Cancel the prefetch.
  auto* prefetch_document_manager =
      PrefetchDocumentManager::GetOrCreateForCurrentDocument(rfh);
  std::vector<blink::mojom::SpeculationCandidatePtr> candidates;
  prefetch_document_manager->ProcessCandidates(candidates);

  // Wait for a new request, and respond to it.
  response2.WaitForRequest();
  response2.Send(net::HTTP_OK);
  response2.Done();

  // The navigation should now succeed.
  nav_observer.Wait();
  EXPECT_EQ(nav_observer.last_committed_url(), next_url);
  EXPECT_TRUE(nav_observer.last_navigation_succeeded());
}

// TODO(crbug.com/345352974): Make it a web platform test instead.
IN_PROC_BROWSER_TEST_F(NavPrefetchBrowserTest, ServedToRedirectionChain) {
  GURL initiator_url = GetUrl("a.test", "/empty.html");
  GURL des_url = GetUrl("a.test", "/title2.html");
  GURL next_nav_url = GetUrl("b.test", "/server-redirect?" + des_url.spec());
  ASSERT_TRUE(NavigateToURL(shell(), initiator_url));

  test::TestPrefetchWatcher test_prefetch_watcher;
  StartPrefetch(des_url);
  test_prefetch_watcher.WaitUntilPrefetchResponseCompleted(
      GetPrimaryMainFrameHost().GetDocumentToken(), des_url);
  ASSERT_EQ(GetRequestCount(des_url), 1);

  TestNavigationObserver nav_observer(shell()->web_contents());
  nav_observer.set_wait_event(TestNavigationObserver::WaitEvent::kLoadStopped);
  std::ignore = ExecJs(shell()->web_contents()->GetPrimaryMainFrame(),
                       JsReplace("location = $1", next_nav_url));
  nav_observer.Wait();

  EXPECT_TRUE(test_prefetch_watcher.PrefetchUsedInLastNavigation());
  EXPECT_EQ(GetRequestCount(des_url), 1);
  ukm::SourceId ukm_source_id =
      shell()->web_contents()->GetPrimaryMainFrame()->GetPageUkmSourceId();

  // Navigate primary page to flush the metrics.
  ASSERT_TRUE(NavigateToURL(shell(), initiator_url));

  test::ExpectPreloadingAttemptUkm(
      ukm_recorder(),
      {attempt_entry_builder().BuildEntry(
          ukm_source_id, PreloadingType::kPrefetch,
          PreloadingEligibility::kEligible, PreloadingHoldbackStatus::kAllowed,
          PreloadingTriggeringOutcome::kSuccess,
          PreloadingFailureReason::kUnspecified,
          /*accurate=*/true,
          base::ScopedMockElapsedTimersForTest::kMockElapsedTime,
          blink::mojom::SpeculationEagerness::kImmediate)});
}

// TODO(crbug.com/345352974): Make it a web platform test instead.
IN_PROC_BROWSER_TEST_F(NavPrefetchBrowserTest, SetCookieViaHTTPResponse) {
  GURL initiator_url = GetUrl("a.test", "/empty.html");
  const std::string server_cookie = "host_cookie=1";
  GURL des_url = GetUrl("b.test", "/set-cookie?" + server_cookie);
  ASSERT_TRUE(NavigateToURL(shell(), initiator_url));

  // 1. Prefetch a resource which sets cookie.
  test::TestPrefetchWatcher test_prefetch_watcher;
  StartPrefetch(des_url);
  test_prefetch_watcher.WaitUntilPrefetchResponseCompleted(
      GetPrimaryMainFrameHost().GetDocumentToken(), des_url);
  ASSERT_EQ(GetRequestCount(des_url), 1);

  // 2. Activate the prefetched result.
  TestNavigationObserver nav_observer(shell()->web_contents());
  nav_observer.set_wait_event(TestNavigationObserver::WaitEvent::kLoadStopped);
  std::ignore = ExecJs(shell()->web_contents()->GetPrimaryMainFrame(),
                       JsReplace("location = $1", des_url));
  nav_observer.Wait();

  // 3. The cookie was written into the real cookie storage.
  EXPECT_TRUE(test_prefetch_watcher.PrefetchUsedInLastNavigation());
  EXPECT_EQ(GetRequestCount(des_url), 1);
  EXPECT_EQ(
      EvalJs(shell()->web_contents()->GetPrimaryMainFrame(), "document.cookie"),
      server_cookie);

  // 4. Navigate to another same-site page to confirm the cookie is persistent.
  GURL after_prefetch_url = GetUrl("b.test", "/title2.html");
  std::ignore = ExecJs(shell()->web_contents()->GetPrimaryMainFrame(),
                       JsReplace("location = $1", after_prefetch_url));
  EXPECT_EQ(
      EvalJs(shell()->web_contents()->GetPrimaryMainFrame(), "document.cookie"),
      server_cookie);
}

// TODO(crbug.com/345352974): Make it a web platform test instead.
IN_PROC_BROWSER_TEST_F(NavPrefetchBrowserTest,
                       NeverSetCookieForDiscardedPrefetch) {
  GURL initiator_url = GetUrl("a.test", "/empty.html");
  const std::string server_cookie = "host_cookie=1";
  GURL des_url = GetUrl("b.test", "/set-cookie?" + server_cookie);
  ASSERT_TRUE(NavigateToURL(shell(), initiator_url));

  // 1. Prefetch a resource which sets cookie.
  test::TestPrefetchWatcher test_prefetch_watcher;
  StartPrefetch(des_url);
  test_prefetch_watcher.WaitUntilPrefetchResponseCompleted(
      GetPrimaryMainFrameHost().GetDocumentToken(), des_url);
  ASSERT_EQ(GetRequestCount(des_url), 1);

  // 2. Navigate to another URL to invalidate the prefetch result.
  TestNavigationObserver nav_observer(shell()->web_contents());
  nav_observer.set_wait_event(TestNavigationObserver::WaitEvent::kLoadStopped);
  GURL after_prefetch_url = GetUrl("b.test", "/title2.html");

  std::ignore = ExecJs(shell()->web_contents()->GetPrimaryMainFrame(),
                       JsReplace("location = $1", after_prefetch_url));
  nav_observer.Wait();

  // 3. Check the cookie set by discarded prefetch response cannot affect the
  // real jar.
  EXPECT_EQ(
      EvalJs(shell()->web_contents()->GetPrimaryMainFrame(), "document.cookie")
          .ExtractString(),
      "");
}

IN_PROC_BROWSER_TEST_F(NavPrefetchBrowserTest,
                       StoreRequestCookiesInResponseReader) {
  GURL initiator_url = GetUrl("a.test", "/empty.html");
  GURL same_origin_url = GetUrl("a.test", "/title1.html");
  GURL cross_site_url = GetUrl("b.test", "/set-cookie?server_cookie=1");

  ASSERT_TRUE(SetCookie(shell()->web_contents()->GetBrowserContext(),
                        same_origin_url, "same_origin_cookie=1"));
  ASSERT_TRUE(NavigateToURL(shell(), initiator_url));

  // 1. Same-origin prefetch sends cookies and retains them on the non-redirect
  // `URLResponseHead`.
  {
    test::TestPrefetchWatcher test_prefetch_watcher;
    StartPrefetch(same_origin_url);
    test_prefetch_watcher.WaitUntilPrefetchResponseCompleted(
        GetPrimaryMainFrameHost().GetDocumentToken(), same_origin_url);

    PrefetchKey key(GetPrimaryMainFrameHost().GetDocumentToken(),
                    same_origin_url);
    const PrefetchContainer* prefetch_container =
        prefetch_service().GetPrefetchContainerForTesting(key);
    ASSERT_TRUE(prefetch_container);
    ASSERT_TRUE(prefetch_container->GetNonRedirectHead());
    EXPECT_THAT(prefetch_container->GetNonRedirectHead()->request_cookies,
                testing::ElementsAre(testing::Pair("same_origin_cookie", "1")));
  }

  // 2. Cross-site prefetches are only eligible when the destination has no
  // cookies in the default cookie jar
  // (`PreloadingEligibility::kUserHasCookies`) and execute in an isolated
  // network context without outbound cookies, so `request_cookies` is empty
  // even when the response sets a cookie.
  ASSERT_TRUE(NavigateToURL(shell(), initiator_url));
  {
    test::TestPrefetchWatcher test_prefetch_watcher;
    StartPrefetch(cross_site_url);
    test_prefetch_watcher.WaitUntilPrefetchResponseCompleted(
        GetPrimaryMainFrameHost().GetDocumentToken(), cross_site_url);

    PrefetchKey key(GetPrimaryMainFrameHost().GetDocumentToken(),
                    cross_site_url);
    const PrefetchContainer* prefetch_container =
        prefetch_service().GetPrefetchContainerForTesting(key);
    ASSERT_TRUE(prefetch_container);
    ASSERT_TRUE(prefetch_container->GetNonRedirectHead());
    EXPECT_TRUE(
        prefetch_container->GetNonRedirectHead()->request_cookies.empty());
  }
}

IN_PROC_BROWSER_TEST_F(
    NavPrefetchBrowserTest,
    CrossSitePrefetchNotServedWhenCookieChange_BeforeFirstServe) {
  // Perform a cross-site prefetch which sets cookie.
  const std::string server_cookie = "server_cookie=1";
  GURL initiator_url = GetUrl("a.test", "/empty.html");
  GURL des_url = GetUrl("b.test", "/set-cookie?" + server_cookie);
  ASSERT_TRUE(NavigateToURL(shell(), initiator_url));
  test::TestPrefetchWatcher test_prefetch_watcher;
  StartPrefetch(des_url);
  test_prefetch_watcher.WaitUntilPrefetchResponseCompleted(
      GetPrimaryMainFrameHost().GetDocumentToken(), des_url);
  ASSERT_EQ(GetRequestCount(des_url), 1);

  // Change a cookie for the prefetched site.
  ASSERT_TRUE(SetCookie(shell()->web_contents()->GetBrowserContext(), des_url,
                        "test=1"));

  // Try to navigate a prefetched site. Prefetch is not used because default
  // network context's cookie has been changed.
  TestNavigationObserver nav_observer(shell()->web_contents());
  nav_observer.set_wait_event(TestNavigationObserver::WaitEvent::kLoadStopped);
  std::ignore = ExecJs(shell()->web_contents()->GetPrimaryMainFrame(),
                       JsReplace("location = $1", des_url));
  nav_observer.Wait();
  EXPECT_EQ(shell()->web_contents()->GetLastCommittedURL(), des_url);
  EXPECT_FALSE(test_prefetch_watcher.PrefetchUsedInLastNavigation());
  EXPECT_EQ(GetRequestCount(des_url), 2);
  EXPECT_THAT(GetCanonicalCookies(shell()->web_contents()->GetBrowserContext(),
                                  des_url),
              testing::UnorderedElementsAre(
                  net::MatchesCookieNameValue("server_cookie", "1"),
                  net::MatchesCookieNameValue("test", "1")));
}

IN_PROC_BROWSER_TEST_F(
    NavPrefetchBrowserTest,
    CrossSitePrefetchNotServedWhenCookieChange_AfterFirstServe) {
  if (!BackForwardCache::IsBackForwardCacheFeatureEnabled()) {
    GTEST_SKIP()
        << "This test assumes that BFCache is used when back navigation";
  }

  // Perform a cross-site prefetch which sets cookie.
  const std::string server_cookie = "server_cookie=1";
  GURL initiator_url = GetUrl("a.test", "/empty.html");
  GURL des_url = GetUrl("b.test", "/set-cookie?" + server_cookie);
  ASSERT_TRUE(NavigateToURL(shell(), initiator_url));
  test::TestPrefetchWatcher test_prefetch_watcher;
  StartPrefetch(des_url);
  test_prefetch_watcher.WaitUntilPrefetchResponseCompleted(
      GetPrimaryMainFrameHost().GetDocumentToken(), des_url);
  ASSERT_EQ(GetRequestCount(des_url), 1);

  // Activate a prefetch. Cookie is successfully copied to default network
  // context.
  {
    TestNavigationObserver nav_observer(shell()->web_contents());
    nav_observer.set_wait_event(
        TestNavigationObserver::WaitEvent::kLoadStopped);
    std::ignore = ExecJs(shell()->web_contents()->GetPrimaryMainFrame(),
                         JsReplace("location = $1", des_url));
    nav_observer.Wait();
    EXPECT_TRUE(test_prefetch_watcher.PrefetchUsedInLastNavigation());
    EXPECT_EQ(shell()->web_contents()->GetLastCommittedURL(), des_url);
    EXPECT_THAT(GetCanonicalCookies(
                    shell()->web_contents()->GetBrowserContext(), des_url),
                testing::UnorderedElementsAre(
                    net::MatchesCookieNameValue("server_cookie", "1")));
  }

  // Back to the initial site. Since the document that initiated prefetch has
  // been restored from BFCache, `PrefetchDocumentManager` and the prefetch
  // should still be alive in this timing.
  {
    TestNavigationObserver observer1(shell()->web_contents());
    shell()->GoBackOrForward(-1);
    observer1.Wait();
    ASSERT_EQ(shell()->web_contents()->GetLastCommittedURL(), initiator_url);
    ExpectRestored(FROM_HERE);
  }

  // Activate a prefetch again. Prefetch is served since it can be used multiple
  // times.
  {
    TestNavigationObserver nav_observer(shell()->web_contents());
    nav_observer.set_wait_event(
        TestNavigationObserver::WaitEvent::kLoadStopped);
    std::ignore = ExecJs(shell()->web_contents()->GetPrimaryMainFrame(),
                         JsReplace("location = $1", des_url));
    nav_observer.Wait();
    EXPECT_EQ(shell()->web_contents()->GetLastCommittedURL(), des_url);
    EXPECT_TRUE(test_prefetch_watcher.PrefetchUsedInLastNavigation());
    EXPECT_EQ(GetRequestCount(des_url), 1);
  }

  // Set a cookie to a prefetched site.
  ASSERT_TRUE(SetCookie(shell()->web_contents()->GetBrowserContext(), des_url,
                        "test=1"));

  // Back to the initial site and try to activate prefetch again. Prefetch is
  // not served because the cookie has been changed.
  {
    TestNavigationObserver nav_observer(shell()->web_contents());
    shell()->GoBackOrForward(-1);
    nav_observer.Wait();
    ASSERT_EQ(shell()->web_contents()->GetLastCommittedURL(), initiator_url);
    ExpectRestored(FROM_HERE);
  }
  {
    TestNavigationObserver nav_observer(shell()->web_contents());
    nav_observer.set_wait_event(
        TestNavigationObserver::WaitEvent::kLoadStopped);
    std::ignore = ExecJs(shell()->web_contents()->GetPrimaryMainFrame(),
                         JsReplace("location = $1", des_url));
    nav_observer.Wait();
    EXPECT_EQ(shell()->web_contents()->GetLastCommittedURL(), des_url);
    EXPECT_FALSE(test_prefetch_watcher.PrefetchUsedInLastNavigation());
    EXPECT_EQ(GetRequestCount(des_url), 2);
    EXPECT_THAT(GetCanonicalCookies(
                    shell()->web_contents()->GetBrowserContext(), des_url),
                testing::UnorderedElementsAre(
                    net::MatchesCookieNameValue("server_cookie", "1"),
                    net::MatchesCookieNameValue("test", "1")));
  }
}

// In the tests below about auth/cert errors, we just check that the prefetches
// should fail. We expect no dialogs etc. are presented to users on such
// failures, because we don't pass URLLoaderNetworkServiceObserver for prefetch
// requests in the first place. If we should pass
// URLLoaderNetworkServiceObserver in the future (which is unlikely though), we
// would need more test coverage here (for prefetches to
// ServiceWorker-controlled URLs, check dialogs like in
// content/browser/service_worker/service_worker_auth_browsertest.cc, etc.).

// Tests that prefetch fails when auth is requested.
IN_PROC_BROWSER_TEST_F(NavPrefetchBrowserTest, AuthRequested) {
  GURL initiator_url = GetUrl("a.test", "/empty.html");
  GURL destination_url = GetUrl("a.test", "/auth-basic");
  ASSERT_TRUE(NavigateToURL(shell(), initiator_url));

  test::TestPrefetchWatcher test_prefetch_watcher;
  StartPrefetch(destination_url);
  test_prefetch_watcher.WaitUntilPrefetchResponseCompleted(
      GetPrimaryMainFrameHost().GetDocumentToken(), destination_url);
  ASSERT_EQ(GetRequestCount(destination_url), 1);

  TestNavigationObserver nav_observer(shell()->web_contents());
  nav_observer.set_wait_event(TestNavigationObserver::WaitEvent::kLoadStopped);
  std::ignore = ExecJs(shell()->web_contents()->GetPrimaryMainFrame(),
                       JsReplace("location = $1", destination_url));
  nav_observer.Wait();

  EXPECT_FALSE(test_prefetch_watcher.PrefetchUsedInLastNavigation());
  EXPECT_EQ(GetRequestCount(destination_url), 2);
  ukm::SourceId ukm_source_id =
      shell()->web_contents()->GetPrimaryMainFrame()->GetPageUkmSourceId();

  // Navigate primary page to flush the metrics.
  ASSERT_TRUE(NavigateToURL(shell(), initiator_url));

  test::ExpectPreloadingAttemptUkm(
      ukm_recorder(),
      {attempt_entry_builder().BuildEntry(
          ukm_source_id, PreloadingType::kPrefetch,
          PreloadingEligibility::kEligible, PreloadingHoldbackStatus::kAllowed,
          PreloadingTriggeringOutcome::kFailure,
          ToPreloadingFailureReason(PrefetchStatus::kPrefetchFailedNon2XX),
          /*accurate=*/true,
          /*ready_time=*/std::nullopt,
          blink::mojom::SpeculationEagerness::kImmediate)});
}

// Tests that prefetch fails when client cert is requested.
IN_PROC_BROWSER_TEST_F(NavPrefetchBrowserTest, ClientCertRequested) {
  GURL initiator_url = GetUrl("a.test", "/empty.html");
  GURL destination_url = GetUrl("a.test", "/title2.html");
  ASSERT_TRUE(NavigateToURL(shell(), initiator_url));

  // Reset the server's config to cause a client cert request.
  net::SSLServerConfig ssl_config;
  ssl_config.client_cert_type =
      net::SSLServerConfig::ClientCertType::REQUIRE_CLIENT_CERT;
  ResetSSLConfig(net::test_server::EmbeddedTestServer::CERT_TEST_NAMES,
                 ssl_config);

  test::TestPrefetchWatcher test_prefetch_watcher;
  StartPrefetch(destination_url);
  test_prefetch_watcher.WaitUntilPrefetchResponseCompleted(
      GetPrimaryMainFrameHost().GetDocumentToken(), destination_url);

  // Reset the server's config to normal.
  ResetSSLConfig(net::test_server::EmbeddedTestServer::CERT_TEST_NAMES,
                 net::SSLServerConfig());

  TestNavigationObserver nav_observer(shell()->web_contents());
  nav_observer.set_wait_event(TestNavigationObserver::WaitEvent::kLoadStopped);
  std::ignore = ExecJs(shell()->web_contents()->GetPrimaryMainFrame(),
                       JsReplace("location = $1", destination_url));
  nav_observer.Wait();

  EXPECT_FALSE(test_prefetch_watcher.PrefetchUsedInLastNavigation());
  // Prefetch request should not be counted.
  EXPECT_EQ(GetRequestCount(destination_url), 1);
  ukm::SourceId ukm_source_id =
      shell()->web_contents()->GetPrimaryMainFrame()->GetPageUkmSourceId();

  // Navigate primary page to flush the metrics.
  ASSERT_TRUE(NavigateToURL(shell(), initiator_url));

  test::ExpectPreloadingAttemptUkm(
      ukm_recorder(),
      {attempt_entry_builder().BuildEntry(
          ukm_source_id, PreloadingType::kPrefetch,
          PreloadingEligibility::kEligible, PreloadingHoldbackStatus::kAllowed,
          PreloadingTriggeringOutcome::kFailure,
          ToPreloadingFailureReason(PrefetchStatus::kPrefetchFailedNetError),
          /*accurate=*/true,
          /*ready_time=*/std::nullopt,
          blink::mojom::SpeculationEagerness::kImmediate)});
}

// WebContentsDelegate to set UserAgentOverrideOption for prefetch and
// prerender.
class ScopedUserAgentOverrideTestDelegate : public WebContentsDelegate {
 public:
  explicit ScopedUserAgentOverrideTestDelegate(WebContents& web_contents)
      : web_contents_(web_contents.GetWeakPtr()) {
    web_contents_->SetDelegate(this);
  }
  ~ScopedUserAgentOverrideTestDelegate() override {
    if (web_contents_) {
      web_contents_->SetDelegate(nullptr);
    }
  }

  NavigationController::UserAgentOverrideOption
  ShouldOverrideUserAgentForPreloading(const GURL& url) override {
    return is_override_on
               ? NavigationController::UserAgentOverrideOption::UA_OVERRIDE_TRUE
               : NavigationController::UserAgentOverrideOption::
                     UA_OVERRIDE_FALSE;
  }

  void EnableOverride() { is_override_on = true; }
  void DisableOverride() { is_override_on = false; }

 private:
  bool is_override_on = false;
  base::WeakPtr<WebContents> web_contents_;
};

// Tests that prefetch fails when cert is expired.
IN_PROC_BROWSER_TEST_F(NavPrefetchBrowserTest, CertExpired) {
  GURL initiator_url = GetUrl("a.test", "/empty.html");
  GURL destination_url = GetUrl("a.test", "/title2.html");
  ASSERT_TRUE(NavigateToURL(shell(), initiator_url));

  // Reset the server's config to cause a cert error.
  ResetSSLConfig(net::test_server::EmbeddedTestServer::CERT_EXPIRED,
                 net::SSLServerConfig());

  test::TestPrefetchWatcher test_prefetch_watcher;
  StartPrefetch(destination_url);
  test_prefetch_watcher.WaitUntilPrefetchResponseCompleted(
      GetPrimaryMainFrameHost().GetDocumentToken(), destination_url);

  // Reset the server's config to normal.
  ResetSSLConfig(net::test_server::EmbeddedTestServer::CERT_TEST_NAMES,
                 net::SSLServerConfig());

  TestNavigationObserver nav_observer(shell()->web_contents());
  nav_observer.set_wait_event(TestNavigationObserver::WaitEvent::kLoadStopped);
  std::ignore = ExecJs(shell()->web_contents()->GetPrimaryMainFrame(),
                       JsReplace("location = $1", destination_url));
  nav_observer.Wait();

  EXPECT_FALSE(test_prefetch_watcher.PrefetchUsedInLastNavigation());
  // Prefetch request should not be counted.
  EXPECT_EQ(GetRequestCount(destination_url), 1);
  ukm::SourceId ukm_source_id =
      shell()->web_contents()->GetPrimaryMainFrame()->GetPageUkmSourceId();

  // Navigate primary page to flush the metrics.
  ASSERT_TRUE(NavigateToURL(shell(), initiator_url));

  test::ExpectPreloadingAttemptUkm(
      ukm_recorder(),
      {attempt_entry_builder().BuildEntry(
          ukm_source_id, PreloadingType::kPrefetch,
          PreloadingEligibility::kEligible, PreloadingHoldbackStatus::kAllowed,
          PreloadingTriggeringOutcome::kFailure,
          ToPreloadingFailureReason(PrefetchStatus::kPrefetchFailedNetError),
          /*accurate=*/true,
          /*ready_time=*/std::nullopt,
          blink::mojom::SpeculationEagerness::kImmediate)});
}

// Tests that WebContents-level User-Agent header overrides are used for
// prefetch requests.
IN_PROC_BROWSER_TEST_F(NavPrefetchBrowserTest,
                       RespectWebContentsUserAgentOverride) {
  GURL initiator_url = GetUrl("a.test", "/empty.html");
  GURL destination_url_1 = GetUrl("a.test", "/title1.html");
  GURL destination_url_2 = GetUrl("a.test", "/title2.html");

  ASSERT_TRUE(NavigateToURL(shell(), initiator_url));

  const std::string default_ua = GetLastReceivedUserAgent(initiator_url);

  ScopedUserAgentOverrideTestDelegate ua_override_delegate(
      *shell()->web_contents());
  test::TestPrefetchWatcher test_prefetch_watcher;

  // Scenario 1: A prefetch result has an overridden UA if it is registered and
  // enabled.
  {
    RenderFrameHostImpl* rfh = GetPrimaryMainFrameHost().GetMainFrame();

    // Set UA override and enable it for prefetch and prerender.
    shell()->web_contents()->SetUserAgentOverride(
        blink::UserAgentOverride::UserAgentOnly("fake"),
        /*override_in_new_tabs=*/true);
    ua_override_delegate.EnableOverride();

    // Prefetch a page and navigate to it.
    StartPrefetch(destination_url_1);
    test_prefetch_watcher.WaitUntilPrefetchResponseCompleted(
        GetPrimaryMainFrameHost().GetDocumentToken(), destination_url_1);

    TestFrameNavigationObserver nav_observer(rfh);
    ASSERT_TRUE(BeginNavigateToURLFromRenderer(rfh, destination_url_1));
    ASSERT_TRUE(nav_observer.navigation_started());
    nav_observer.Wait();
    ASSERT_TRUE(test_prefetch_watcher.PrefetchUsedInLastNavigation());

    // The overridden User-Agent is used.
    ASSERT_EQ(GetRequestCount(destination_url_1), 1);
    ASSERT_EQ(GetLastReceivedUserAgent(destination_url_1), "fake");
  }

  // Scenario 2: A prefetch result has a default UA if an UA override is
  // registered but disabled.
  {
    RenderFrameHostImpl* rfh = GetPrimaryMainFrameHost().GetMainFrame();

    // Disable UA override and make sure the disabled UA override is still
    // registered.
    ua_override_delegate.DisableOverride();
    ASSERT_FALSE(shell()
                     ->web_contents()
                     ->GetUserAgentOverride()
                     .ua_string_override.empty());

    // Prefetch a page and navigate to it.
    StartPrefetch(destination_url_2);
    test_prefetch_watcher.WaitUntilPrefetchResponseCompleted(
        GetPrimaryMainFrameHost().GetDocumentToken(), destination_url_2);
    TestFrameNavigationObserver nav_observer(rfh);
    ASSERT_TRUE(BeginNavigateToURLFromRenderer(rfh, destination_url_2));
    ASSERT_TRUE(nav_observer.navigation_started());
    nav_observer.Wait();

    // The overridden User-Agent is NOT used.
    ASSERT_TRUE(test_prefetch_watcher.PrefetchUsedInLastNavigation());
    EXPECT_EQ(GetRequestCount(destination_url_2), 1);
    ASSERT_EQ(GetLastReceivedUserAgent(destination_url_2), default_ua);
  }
}

IN_PROC_BROWSER_TEST_F(NavPrefetchBrowserTest, SecFetchSiteReflectsInitiator) {
  GURL initiator_url = GetUrl("a.test", "/empty.html");
  GURL same_origin_url = GetUrl("a.test", "/title1.html");
  GURL same_site_url = GetUrl("sub.a.test", "/simple_page.html");
  GURL cross_site_url = GetUrl("b.test", "/title2.html");
  GURL redirect_target_url = GetUrl("a.test", "/title3.html");
  GURL cross_site_redirect_url =
      GetUrl("b.test", "/server-redirect?" + redirect_target_url.spec());
  GURL multi_hop_target_url = GetUrl("a.test", "/hello.html");
  GURL cross_site_hop_url =
      GetUrl("b.test", "/server-redirect?" + multi_hop_target_url.spec());
  GURL same_origin_to_cross_site_redirect_url =
      GetUrl("a.test", "/server-redirect?" + cross_site_hop_url.spec());

  ASSERT_TRUE(NavigateToURL(shell(), initiator_url));

  test::TestPrefetchWatcher test_prefetch_watcher;
  StartPrefetch(same_origin_url);
  test_prefetch_watcher.WaitUntilPrefetchResponseCompleted(
      GetPrimaryMainFrameHost().GetDocumentToken(), same_origin_url);
  ASSERT_EQ(GetRequestCount(same_origin_url), 1);
  EXPECT_EQ(GetLastReceivedSecFetchSite(same_origin_url), "same-origin");

  StartPrefetch(same_site_url);
  test_prefetch_watcher.WaitUntilPrefetchResponseCompleted(
      GetPrimaryMainFrameHost().GetDocumentToken(), same_site_url);
  ASSERT_EQ(GetRequestCount(same_site_url), 1);
  EXPECT_EQ(GetLastReceivedSecFetchSite(same_site_url), "same-site");

  StartPrefetch(cross_site_url);
  test_prefetch_watcher.WaitUntilPrefetchResponseCompleted(
      GetPrimaryMainFrameHost().GetDocumentToken(), cross_site_url);
  ASSERT_EQ(GetRequestCount(cross_site_url), 1);
  EXPECT_EQ(GetLastReceivedSecFetchSite(cross_site_url), "cross-site");

  StartPrefetch(cross_site_redirect_url);
  test_prefetch_watcher.WaitUntilPrefetchResponseCompleted(
      GetPrimaryMainFrameHost().GetDocumentToken(), cross_site_redirect_url);
  ASSERT_EQ(GetRequestCount(redirect_target_url), 1);
  EXPECT_EQ(GetLastReceivedSecFetchSite(redirect_target_url), "cross-site");

  StartPrefetch(same_origin_to_cross_site_redirect_url);
  test_prefetch_watcher.WaitUntilPrefetchResponseCompleted(
      GetPrimaryMainFrameHost().GetDocumentToken(),
      same_origin_to_cross_site_redirect_url);
  ASSERT_EQ(GetRequestCount(same_origin_to_cross_site_redirect_url), 1);
  EXPECT_EQ(GetLastReceivedSecFetchSite(same_origin_to_cross_site_redirect_url),
            "same-origin");
  ASSERT_EQ(GetRequestCount(cross_site_hop_url), 1);
  EXPECT_EQ(GetLastReceivedSecFetchSite(cross_site_hop_url), "cross-site");
  ASSERT_EQ(GetRequestCount(multi_hop_target_url), 1);
  EXPECT_EQ(GetLastReceivedSecFetchSite(multi_hop_target_url), "cross-site");
}

class PrePrefetchBrowserTest : public NavPrefetchBrowserTest {
 public:
  PrePrefetchBrowserTest() {
    feature_list_.InitAndEnableFeature(features::kPrefetchOffTheMainThread);
  }

  void SetUpOnMainThread() override {
    NavPrefetchBrowserTest::SetUpOnMainThread();
    pre_prefetch_service_ = PrePrefetchService::Create(
        shell()->web_contents()->GetBrowserContext(),
        /*embedder_non_ui_thread_update_headers_callbacks=*/{},
        /*initial_origin_hint=*/url::Origin::Create(GetUrl("a.test", "/")),
        /*initial_javascript_enabled_hint=*/true,
        /*initial_should_append_variations_header_hint=*/false);
    ASSERT_NE(pre_prefetch_service_, nullptr);
  }

  void TearDownOnMainThread() override {
    pre_prefetch_service_.reset();
    NavPrefetchBrowserTest::TearDownOnMainThread();
  }

 protected:
  // Creates a `PrePrefetchContainer` for `url` on a non-UI thread, which starts
  // the PrePrefetch network request, and returns its handle. `url` should be
  // same-origin with `GetUrl("a.test", "/")`, i.e. the origin hint of
  // `pre_prefetch_service_`; otherwise this may return nullptr.
  [[nodiscard]] std::unique_ptr<PrePrefetchHandle> PostStartPrePrefetchAndWait(
      const GURL& url) {
    base::test::TestFuture<std::unique_ptr<PrePrefetchHandle>> handle_future;
    base::ThreadPool::PostTaskAndReplyWithResult(
        FROM_HERE, {base::MayBlock()},
        base::BindOnce(
            [](PrePrefetchService* service_ptr, const GURL& url) {
              base::ScopedAllowBaseSyncPrimitivesForTesting allow_blocking;
              return service_ptr->StartPrePrefetchRequest(
                  url, test::kPreloadingEmbedderHistogramSuffixForTesting,
                  /*javascript_enabled=*/true,
                  /*no_vary_search_hint=*/std::nullopt,
                  /*priority=*/content::PrefetchPriority::kHighest,
                  /*additional_headers=*/{},
                  /*request_status_listener=*/nullptr,
                  /*ttl=*/base::Seconds(60),
                  /*should_append_variations_header=*/false,
                  /*should_disable_block_until_head_timeout=*/true,
                  /*should_bypass_http_cache=*/false);
            },
            pre_prefetch_service_.get(), url),
        handle_future.GetCallback());
    return handle_future.Take();
  }

 private:
  std::unique_ptr<PrePrefetchService> pre_prefetch_service_;
  base::test::ScopedFeatureList feature_list_;
};

// Tests that PrePrefetch is consumed and served successfully.
IN_PROC_BROWSER_TEST_F(PrePrefetchBrowserTest, PrePrefetchConsumption) {
  const std::string prefetch_path = "/title1.html";
  GURL initiator_url = GetUrl("a.test", "/empty.html");
  GURL prefetch_url = GetUrl("a.test", prefetch_path);

  ASSERT_TRUE(NavigateToURL(shell(), initiator_url));

  test::TestPrefetchWatcher test_prefetch_watcher;

  std::unique_ptr<PrePrefetchHandle> handle =
      PostStartPrePrefetchAndWait(prefetch_url);
  EXPECT_NE(handle, nullptr);

  // Wait for PrePrefetch network request.
  WaitForRequest(prefetch_url);
  EXPECT_EQ(GetRequestCount(prefetch_url), 1);

  // `PrePrefetchContainer` consumption.
  auto* prefetch_service = PrefetchService::GetFromFrameTreeNodeId(
      shell()->web_contents()->GetPrimaryMainFrame()->GetFrameTreeNodeId());
  ASSERT_NE(prefetch_service, nullptr);

  std::unique_ptr<PrefetchHandle> prefetch_handle =
      prefetch_service->AddPrefetchRequestFromPrePrefetch(std::move(handle));
  ASSERT_NE(prefetch_handle, nullptr);

  // Start a navigation and wait its completion.
  ASSERT_TRUE(NavigateToURL(shell(), prefetch_url));

  // After the navigation ended, check `EmbeddedTestServer`'s observed request
  // is still equal to 1, which means that the PrePrefetch request was served.
  EXPECT_TRUE(test_prefetch_watcher.PrefetchUsedInLastNavigation());
  EXPECT_EQ(GetRequestCount(prefetch_url), 1);
}

class PrePrefetchServiceWorkerBrowserTest : public PrePrefetchBrowserTest {
 public:
  void SetUpOnMainThread() override {
    hold_activation_response_ =
        RegisterControllableHttpResponse("/service_worker/hold_activation");
    PrePrefetchBrowserTest::SetUpOnMainThread();
  }

 protected:
  // Requested by `hold_activation_worker.js` during its activation. The
  // activation is held until this is responded to.
  std::unique_ptr<ControllableHttpResponse> hold_activation_response_;
};

// Tests that a prefetch constructed from a PrePrefetch fails without crashing
// when it finds a controlling ServiceWorker while a navigation is already
// waiting for it with its `PrefetchServiceWorkerState` still `kAllowed`.
// Regression test for crbug.com/561909563.
IN_PROC_BROWSER_TEST_F(PrePrefetchServiceWorkerBrowserTest,
                       ControllingServiceWorkerFoundDuringMatching) {
  GURL initiator_url =
      GetUrl("a.test", "/service_worker/create_service_worker.html");
  GURL prefetch_url = GetUrl("a.test", "/service_worker/empty.html");

  ASSERT_TRUE(NavigateToURL(shell(), initiator_url));

  // Register a ServiceWorker whose scope covers `prefetch_url`, and keep it in
  // the `activating` state. While the ServiceWorker is `activating`, the
  // controlling ServiceWorker check of the prefetch below is blocked, and thus
  // its `PrefetchServiceWorkerState` remains `kAllowed`.
  ASSERT_EQ("DONE",
            EvalJs(shell(), JsReplace("registerWithoutAwaitingReady($1)",
                                      "hold_activation_worker.js")));
  hold_activation_response_->WaitForRequest();

  test::TestPrefetchWatcher test_prefetch_watcher;

  // Start a PrePrefetch. Its network request doesn't go through the
  // ServiceWorker.
  std::unique_ptr<PrePrefetchHandle> handle =
      PostStartPrePrefetchAndWait(prefetch_url);
  ASSERT_NE(handle, nullptr);

  // Wait for PrePrefetch network request.
  WaitForRequest(prefetch_url);
  EXPECT_EQ(GetRequestCount(prefetch_url), 1);

  // `PrePrefetchContainer` consumption.
  std::unique_ptr<PrefetchHandle> prefetch_handle =
      prefetch_service().AddPrefetchRequestFromPrePrefetch(std::move(handle));
  ASSERT_NE(prefetch_handle, nullptr);

  // Start a navigation to `prefetch_url`. Right after `DidStartNavigation()`,
  // in the same task, the navigation starts matching and speculatively waits
  // for the prefetch, whose `PrefetchServiceWorkerState` is still `kAllowed`.
  TestNavigationObserver nav_observer(shell()->web_contents());
  DidStartNavigationObserver start_observer(shell()->web_contents());
  shell()->LoadURL(prefetch_url);
  start_observer.Wait();

  // Complete the ServiceWorker activation. Then the prefetch finds the
  // controlling ServiceWorker and fails.
  hold_activation_response_->Send(net::HTTP_OK, "text/plain");
  hold_activation_response_->Done();

  // The navigation doesn't use the prefetch (and doesn't crash), and is loaded
  // via a new network request.
  nav_observer.Wait();
  EXPECT_TRUE(nav_observer.last_navigation_succeeded());
  EXPECT_FALSE(test_prefetch_watcher.PrefetchUsedInLastNavigation());
  EXPECT_EQ(GetRequestCount(prefetch_url), 2);

  // The navigation actually waited for the prefetch.
  histogram_tester().ExpectUniqueSample(
      "Prefetch.PrefetchMatchingBlockedNavigation.PerMatchingCandidate."
      "Embedder_EmbedderHistogramSuffixForTesting",
      true, 1);
}

// Tests that a prefetch constructed from a PrePrefetch fails without crashing
// when its URL is controlled by an already activated ServiceWorker, e.g. after
// a navigation to a page in the ServiceWorker's scope.
IN_PROC_BROWSER_TEST_F(PrePrefetchServiceWorkerBrowserTest,
                       ControllingServiceWorkerAlreadyActivated) {
  GURL initiator_url =
      GetUrl("a.test", "/service_worker/create_service_worker.html");
  GURL controlled_url = GetUrl("a.test", "/service_worker/empty.html");
  GURL prefetch_url = GetUrl("a.test", "/service_worker/empty2.html");

  ASSERT_TRUE(NavigateToURL(shell(), initiator_url));
  ASSERT_EQ("DONE",
            EvalJs(shell(), JsReplace("register($1)",
                                      "fetch_event_respond_with_fetch.js")));

  // Load a page that the ServiceWorker controls before the prefetch.
  ASSERT_TRUE(NavigateToURL(shell(), controlled_url));
  ASSERT_EQ(true, EvalJs(shell(), "!!navigator.serviceWorker.controller"));

  test::TestPrefetchWatcher test_prefetch_watcher;

  // Start a PrePrefetch. Its network request doesn't go through the
  // ServiceWorker.
  std::unique_ptr<PrePrefetchHandle> handle =
      PostStartPrePrefetchAndWait(prefetch_url);
  ASSERT_NE(handle, nullptr);
  WaitForRequest(prefetch_url);
  EXPECT_EQ(GetRequestCount(prefetch_url), 1);

  // `PrePrefetchContainer` consumption. The prefetch finds the controlling
  // ServiceWorker and fails.
  std::unique_ptr<PrefetchHandle> prefetch_handle =
      prefetch_service().AddPrefetchRequestFromPrePrefetch(std::move(handle));
  ASSERT_NE(prefetch_handle, nullptr);

  // The navigation doesn't use the prefetch (and doesn't crash), and is loaded
  // via the ServiceWorker with a new network request.
  ASSERT_TRUE(NavigateToURL(shell(), prefetch_url));
  EXPECT_FALSE(test_prefetch_watcher.PrefetchUsedInLastNavigation());
  EXPECT_EQ(GetRequestCount(prefetch_url), 2);
}

class PrefetchActivationBeaconBrowserTest
    : public NavPrefetchBrowserTest,
      public ::testing::WithParamInterface<bool> {
 public:
  PrefetchActivationBeaconBrowserTest() {
    std::vector<base::test::FeatureRefAndParams> enabled_features =
        GetDefaultEnabledBackForwardCacheFeaturesForTesting(
            {{features::kPrefetchActivationBeacon, {}}});
    std::vector<base::test::FeatureRef> disabled_features =
        GetDefaultDisabledBackForwardCacheFeaturesForTesting();

    if (GetParam()) {
      enabled_features.push_back(
          {features::kPreloadActivationReportWithExtensionInterception, {}});
    } else {
      disabled_features.push_back(
          features::kPreloadActivationReportWithExtensionInterception);
    }
    feature_list_.InitWithFeaturesAndParameters(enabled_features,
                                                disabled_features);
  }

  void SetUpOnMainThread() override {
    prefetch_redirect_response_ =
        RegisterControllableHttpResponse("/prefetch_redirect");
    prefetch_response_ =
        RegisterControllableHttpResponse("/prefetch_with_beacon");
    beacon_response_ = RegisterControllableHttpResponse("/activation_beacon");
    ignored_redirect_beacon_response_ =
        RegisterControllableHttpResponse("/ignored_redirect_beacon");
    NavPrefetchBrowserTest::SetUpOnMainThread();
  }

 protected:
  std::unique_ptr<ControllableHttpResponse> prefetch_redirect_response_;
  std::unique_ptr<ControllableHttpResponse> prefetch_response_;
  std::unique_ptr<ControllableHttpResponse> beacon_response_;
  std::unique_ptr<ControllableHttpResponse> ignored_redirect_beacon_response_;

 private:
  base::test::ScopedFeatureList feature_list_;
};

INSTANTIATE_TEST_SUITE_P(All,
                         PrefetchActivationBeaconBrowserTest,
                         ::testing::Bool());

IN_PROC_BROWSER_TEST_P(PrefetchActivationBeaconBrowserTest,
                       ActivationBeaconSent) {
  MockContentBrowserClient mock_client;
  GURL referrer_url = GetUrl("a.test", "/empty.html");
  GURL prefetch_url = GetUrl("a.test", "/prefetch");
  GURL beacon_url = GetUrl("a.test", "/beacon");

  ASSERT_TRUE(NavigateToURL(shell(), referrer_url));

  base::RunLoop prefetch_run_loop;
  base::RunLoop beacon_run_loop;
  bool beacon_seen = false;

  URLLoaderInterceptor interceptor(base::BindLambdaForTesting(
      [&](URLLoaderInterceptor::RequestParams* params) {
        if (params->url_request.url == prefetch_url &&
            params->url_request.headers.HasHeader("Sec-Purpose")) {
          // Serve prefetch response with header.
          std::string headers =
              "HTTP/1.1 200 OK\r\n"
              "Content-Type: text/html\r\n"
              "on-prefetch-activation: /beacon\r\n\r\n";
          URLLoaderInterceptor::WriteResponse(headers, "content",
                                              params->client.get(),
                                              std::nullopt, prefetch_url);
          prefetch_run_loop.Quit();
          return true;
        }
        if (params->url_request.url == beacon_url) {
          beacon_seen = true;
          EXPECT_EQ(params->url_request.method, "GET");
          URLLoaderInterceptor::WriteResponse("", "", params->client.get());
          beacon_run_loop.Quit();
          return true;
        }
        return false;
      }));

  // Prefetch the page.
  StartPrefetch(prefetch_url);
  prefetch_run_loop.Run();

  // Navigate to the prefetched page.
  RenderFrameHostImpl* rfh = &GetPrimaryMainFrameHost();
  TestFrameNavigationObserver nav_observer(rfh);
  ASSERT_TRUE(BeginNavigateToURLFromRenderer(rfh, prefetch_url));

  // Wait for the beacon request.
  beacon_run_loop.Run();

  // The navigation should now succeed.
  nav_observer.Wait();
  EXPECT_EQ(nav_observer.last_committed_url(), prefetch_url);
  EXPECT_TRUE(beacon_seen);
  EXPECT_TRUE(std::ranges::contains(
      mock_client.logged_features(),
      blink::mojom::WebFeature::kPrefetchAndPrerenderActivationBeacon));
  histogram_tester().ExpectUniqueSample(
      "Preloading.ActivationBeacon.StatusOnResponseStarted",
      PreloadActivationBeaconStatus::kHandledByPrefetch, 1);
  histogram_tester().ExpectTotalCount(
      "Preloading.ActivationBeacon.NonPreloadNavigationType", 0);
}

IN_PROC_BROWSER_TEST_P(
    PrefetchActivationBeaconBrowserTest,
    BackForwardCacheRestorePrefetchedPageDoesNotResendBeacon) {
  GURL referrer_url = GetUrl("a.test", "/empty.html");
  GURL prefetch_url = GetUrl("a.test", "/prefetch");
  GURL other_url = GetUrl("a.test", "/other");
  GURL beacon_url = GetUrl("a.test", "/beacon");

  int beacon_count = 0;
  base::RunLoop prefetch_run_loop;
  base::RunLoop beacon_run_loop;

  URLLoaderInterceptor interceptor(base::BindLambdaForTesting(
      [&](URLLoaderInterceptor::RequestParams* params) {
        if (params->url_request.url == prefetch_url &&
            params->url_request.headers.HasHeader("Sec-Purpose")) {
          std::string headers =
              "HTTP/1.1 200 OK\r\n"
              "Content-Type: text/html\r\n"
              "on-prefetch-activation: /beacon\r\n\r\n";
          URLLoaderInterceptor::WriteResponse(headers, "content",
                                              params->client.get(),
                                              std::nullopt, prefetch_url);
          prefetch_run_loop.Quit();
          return true;
        }
        if (params->url_request.url == other_url) {
          URLLoaderInterceptor::WriteResponse(
              "HTTP/1.1 200 OK\r\nContent-Type: text/html\r\n\r\n", "other",
              params->client.get(), std::nullopt, other_url);
          return true;
        }
        if (params->url_request.url == beacon_url) {
          beacon_count++;
          URLLoaderInterceptor::WriteResponse("", "", params->client.get());
          beacon_run_loop.Quit();
          return true;
        }
        return false;
      }));

  ASSERT_TRUE(NavigateToURL(shell(), referrer_url));

  // Prefetch the page.
  StartPrefetch(prefetch_url);
  prefetch_run_loop.Run();

  // Navigate to the prefetched page.
  RenderFrameHostImpl* rfh = &GetPrimaryMainFrameHost();
  TestFrameNavigationObserver nav_observer(rfh);
  ASSERT_TRUE(BeginNavigateToURLFromRenderer(rfh, prefetch_url));

  // Wait for the beacon request.
  beacon_run_loop.Run();
  nav_observer.Wait();
  EXPECT_EQ(nav_observer.last_committed_url(), prefetch_url);
  EXPECT_EQ(beacon_count, 1);
  histogram_tester().ExpectUniqueSample(
      "Preloading.ActivationBeacon.StatusOnResponseStarted",
      PreloadActivationBeaconStatus::kHandledByPrefetch, 1);

  RenderFrameHostWrapper rfh_wrapper(
      shell()->web_contents()->GetPrimaryMainFrame());

  // Navigate away to another page.
  ASSERT_TRUE(NavigateToURL(shell(), other_url));
  ASSERT_TRUE(static_cast<RenderFrameHostImpl*>(rfh_wrapper.get())
                  ->IsInBackForwardCache());

  // Navigate back to restore the prefetched page from BFCache.
  ASSERT_TRUE(HistoryGoBack(shell()->web_contents()));
  EXPECT_EQ(shell()->web_contents()->GetPrimaryMainFrame(), rfh_wrapper.get());

  // The activation beacon should NOT be sent again upon BFCache restore.
  EXPECT_EQ(beacon_count, 1);
  histogram_tester().ExpectBucketCount(
      "Preloading.ActivationBeacon.StatusOnResponseStarted",
      PreloadActivationBeaconStatus::kNotInPreloadContext, 1);
  histogram_tester().ExpectBucketCount(
      "Preloading.ActivationBeacon.NonPreloadNavigationType",
      PreloadActivationBeaconNonPreloadNavigationType::kBackForward, 1);
}

IN_PROC_BROWSER_TEST_P(PrefetchActivationBeaconBrowserTest,
                       SubframeActivationBeaconHeaderDoesNotRecordHistogram) {
  GURL main_page_url = GetUrl("a.test", "/main_page");
  GURL subframe_url = GetUrl("a.test", "/subframe_page");

  URLLoaderInterceptor interceptor(base::BindLambdaForTesting(
      [&](URLLoaderInterceptor::RequestParams* params) {
        if (params->url_request.url == main_page_url) {
          std::string headers =
              "HTTP/1.1 200 OK\r\n"
              "Content-Type: text/html\r\n\r\n";
          std::string body = base::StringPrintf(
              "<html><body><iframe id='test_iframe' "
              "src='%s'></iframe></body></html>",
              subframe_url.spec().c_str());
          URLLoaderInterceptor::WriteResponse(
              headers, body, params->client.get(), std::nullopt, main_page_url);
          return true;
        }
        if (params->url_request.url == subframe_url) {
          std::string headers =
              "HTTP/1.1 200 OK\r\n"
              "Content-Type: text/html\r\n"
              "on-prefetch-activation: /beacon\r\n\r\n";
          URLLoaderInterceptor::WriteResponse(headers, "subframe content",
                                              params->client.get(),
                                              std::nullopt, subframe_url);
          return true;
        }
        return false;
      }));

  ASSERT_TRUE(NavigateToURL(shell(), main_page_url));
  histogram_tester().ExpectTotalCount(
      "Preloading.ActivationBeacon.StatusOnResponseStarted", 0);
  histogram_tester().ExpectTotalCount(
      "Preloading.ActivationBeacon.NonPreloadNavigationType", 0);
}

IN_PROC_BROWSER_TEST_P(PrefetchActivationBeaconBrowserTest,
                       NonPreloadNavigationRecordsHistogram) {
  GURL page_url = GetUrl("a.test", "/page_with_beacon");
  GURL other_url = GetUrl("a.test", "/other_page");
  GURL beacon_url = GetUrl("a.test", "/beacon");
  bool beacon_seen = false;

  URLLoaderInterceptor interceptor(base::BindLambdaForTesting(
      [&](URLLoaderInterceptor::RequestParams* params) {
        if (params->url_request.url == page_url) {
          std::string headers =
              "HTTP/1.1 200 OK\r\n"
              "Content-Type: text/html\r\n"
              "on-prefetch-activation: /beacon\r\n\r\n";
          URLLoaderInterceptor::WriteResponse(
              headers, "content", params->client.get(), std::nullopt, page_url);
          return true;
        }
        if (params->url_request.url == other_url) {
          URLLoaderInterceptor::WriteResponse(
              "HTTP/1.1 200 OK\r\nContent-Type: text/html\r\n\r\n", "other",
              params->client.get(), std::nullopt, other_url);
          return true;
        }
        if (params->url_request.url == beacon_url) {
          beacon_seen = true;
          return true;
        }
        return false;
      }));

  // 1. Common navigation (not prefetched) with activation beacon header.
  ASSERT_TRUE(NavigateToURL(shell(), page_url));
  EXPECT_FALSE(beacon_seen);
  histogram_tester().ExpectUniqueSample(
      "Preloading.ActivationBeacon.StatusOnResponseStarted",
      PreloadActivationBeaconStatus::kNotInPreloadContext, 1);
  histogram_tester().ExpectUniqueSample(
      "Preloading.ActivationBeacon.NonPreloadNavigationType",
      PreloadActivationBeaconNonPreloadNavigationType::kCommonNavigation, 1);

  // 2. Reload navigation with activation beacon header.
  TestNavigationObserver reload_observer(shell()->web_contents());
  shell()->Reload();
  reload_observer.Wait();
  EXPECT_FALSE(beacon_seen);
  histogram_tester().ExpectUniqueSample(
      "Preloading.ActivationBeacon.StatusOnResponseStarted",
      PreloadActivationBeaconStatus::kNotInPreloadContext, 2);
  histogram_tester().ExpectBucketCount(
      "Preloading.ActivationBeacon.NonPreloadNavigationType",
      PreloadActivationBeaconNonPreloadNavigationType::kRefresh, 1);

  // 3. Back/forward navigation with activation beacon header.
  ASSERT_TRUE(NavigateToURL(shell(), other_url));
  ASSERT_TRUE(HistoryGoBack(shell()->web_contents()));
  EXPECT_FALSE(beacon_seen);
  histogram_tester().ExpectUniqueSample(
      "Preloading.ActivationBeacon.StatusOnResponseStarted",
      PreloadActivationBeaconStatus::kNotInPreloadContext, 3);
  histogram_tester().ExpectBucketCount(
      "Preloading.ActivationBeacon.NonPreloadNavigationType",
      PreloadActivationBeaconNonPreloadNavigationType::kBackForward, 1);

  // 4. Tab restore navigation with activation beacon header.
  Shell* restored_shell =
      Shell::CreateNewWindow(shell()->web_contents()->GetBrowserContext(),
                             GURL(), nullptr, gfx::Size());
  std::unique_ptr<NavigationEntry> restored_entry =
      NavigationController::CreateNavigationEntry(
          page_url, Referrer(), /*initiator_origin=*/std::nullopt,
          /*initiator_base_url=*/std::nullopt, ui::PAGE_TRANSITION_RELOAD,
          /*is_renderer_initiated=*/false, std::string(),
          restored_shell->web_contents()->GetBrowserContext(),
          /*blob_url_loader_factory=*/nullptr);
  std::vector<std::unique_ptr<NavigationEntry>> entries;
  entries.push_back(std::move(restored_entry));
  NavigationController& restore_controller =
      restored_shell->web_contents()->GetController();
  restore_controller.Restore(0, RestoreType::kRestored, &entries);
  TestNavigationObserver restore_observer(restored_shell->web_contents());
  restore_controller.LoadIfNecessary();
  restore_observer.Wait();
  EXPECT_FALSE(beacon_seen);
  histogram_tester().ExpectUniqueSample(
      "Preloading.ActivationBeacon.StatusOnResponseStarted",
      PreloadActivationBeaconStatus::kNotInPreloadContext, 4);
  histogram_tester().ExpectBucketCount(
      "Preloading.ActivationBeacon.NonPreloadNavigationType",
      PreloadActivationBeaconNonPreloadNavigationType::kTabRestore, 1);
}

IN_PROC_BROWSER_TEST_P(PrefetchActivationBeaconBrowserTest,
                       ActivationBeaconCrossOriginNotSent) {
  GURL referrer_url = GetUrl("a.test", "/empty.html");
  GURL prefetch_url = GetUrl("a.test", "/prefetch");
  GURL beacon_url = GetUrl("b.test", "/beacon");

  ASSERT_TRUE(NavigateToURL(shell(), referrer_url));

  base::RunLoop prefetch_run_loop;
  bool beacon_seen = false;

  URLLoaderInterceptor interceptor(base::BindLambdaForTesting(
      [&](URLLoaderInterceptor::RequestParams* params) {
        if (params->url_request.url == prefetch_url &&
            params->url_request.headers.HasHeader("Sec-Purpose")) {
          // Serve prefetch response with cross-origin header.
          std::string headers =
              "HTTP/1.1 200 OK\r\n"
              "Content-Type: text/html\r\n"
              "on-prefetch-activation: " +
              beacon_url.spec() + "\r\n\r\n";
          URLLoaderInterceptor::WriteResponse(headers, "content",
                                              params->client.get(),
                                              std::nullopt, prefetch_url);
          prefetch_run_loop.Quit();
          return true;
        }
        if (params->url_request.url == beacon_url) {
          beacon_seen = true;
          return true;
        }
        return false;
      }));

  // Prefetch the page.
  StartPrefetch(prefetch_url);
  prefetch_run_loop.Run();

  // Navigate to the prefetched page.
  RenderFrameHostImpl* rfh = &GetPrimaryMainFrameHost();
  TestFrameNavigationObserver nav_observer(rfh);
  ASSERT_TRUE(BeginNavigateToURLFromRenderer(rfh, prefetch_url));

  // The navigation should now succeed.
  nav_observer.Wait();
  EXPECT_FALSE(beacon_seen);
  histogram_tester().ExpectUniqueSample(
      "Preloading.ActivationBeacon.StatusOnResponseStarted",
      PreloadActivationBeaconStatus::kCrossOrigin, 1);
}

class PrefetchActivationBeaconOriginTrialBrowserTest
    : public NavPrefetchBrowserTest {
 public:
  PrefetchActivationBeaconOriginTrialBrowserTest() {
    feature_list_.InitWithEmptyFeatureAndFieldTrialLists();
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    NavPrefetchBrowserTest::SetUpCommandLine(command_line);
    command_line->AppendSwitch("disable-field-trial-config");
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(PrefetchActivationBeaconOriginTrialBrowserTest,
                       NoOriginTrialTokenRecordsHistogram) {
  base::HistogramTester histogram_tester;
  GURL page_url = GetUrl("a.test", "/page_with_beacon");

  URLLoaderInterceptor interceptor(base::BindLambdaForTesting(
      [&](URLLoaderInterceptor::RequestParams* params) {
        if (params->url_request.url == page_url) {
          std::string headers =
              "HTTP/1.1 200 OK\r\n"
              "Content-Type: text/html\r\n"
              "on-prefetch-activation: /beacon\r\n\r\n";
          URLLoaderInterceptor::WriteResponse(
              headers, "content", params->client.get(), std::nullopt, page_url);
          return true;
        }
        return false;
      }));

  ASSERT_TRUE(NavigateToURL(shell(), page_url));
  histogram_tester.ExpectUniqueSample(
      "Preloading.ActivationBeacon.StatusOnResponseStarted",
      PreloadActivationBeaconStatus::kNoOriginTrialToken, 1);
  histogram_tester.ExpectTotalCount(
      "Preloading.ActivationBeacon.NonPreloadNavigationType", 0);
}

class PrefetchActivationBeaconDisabledBrowserTest
    : public NavPrefetchBrowserTest {
 public:
  PrefetchActivationBeaconDisabledBrowserTest() {
    feature_list_.InitAndDisableFeature(features::kPrefetchActivationBeacon);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(PrefetchActivationBeaconDisabledBrowserTest,
                       DisabledByFeatureFlagRecordsHistogram) {
  base::HistogramTester histogram_tester;
  GURL page_url = GetUrl("a.test", "/page_with_beacon");

  URLLoaderInterceptor interceptor(base::BindLambdaForTesting(
      [&](URLLoaderInterceptor::RequestParams* params) {
        if (params->url_request.url == page_url) {
          std::string headers =
              "HTTP/1.1 200 OK\r\n"
              "Content-Type: text/html\r\n"
              "on-prefetch-activation: /beacon\r\n\r\n";
          URLLoaderInterceptor::WriteResponse(
              headers, "content", params->client.get(), std::nullopt, page_url);
          return true;
        }
        return false;
      }));

  ASSERT_TRUE(NavigateToURL(shell(), page_url));
  histogram_tester.ExpectUniqueSample(
      "Preloading.ActivationBeacon.StatusOnResponseStarted",
      PreloadActivationBeaconStatus::kDisabledByFeatureFlag, 1);
  histogram_tester.ExpectTotalCount(
      "Preloading.ActivationBeacon.NonPreloadNavigationType", 0);
}

IN_PROC_BROWSER_TEST_P(PrefetchActivationBeaconBrowserTest,
                       ActivationBeaconSendsFilteredCookies) {
  GURL referrer_url = GetUrl("a.test", "/empty.html");
  GURL prefetch_url = GetUrl("a.test", "/prefetch_with_beacon");

  ASSERT_TRUE(SetCookie(shell()->web_contents()->GetBrowserContext(),
                        referrer_url, "t0_cookie=1"));
  ASSERT_TRUE(SetCookie(shell()->web_contents()->GetBrowserContext(),
                        referrer_url, "deleted_cookie=1"));
  ASSERT_TRUE(NavigateToURL(shell(), referrer_url));

  StartPrefetch(prefetch_url);

  prefetch_response_->WaitForRequest();
  ASSERT_TRUE(prefetch_response_->http_request()->headers.contains(
      net::HttpRequestHeaders::kCookie));
  EXPECT_EQ(prefetch_response_->http_request()->headers.at(
                net::HttpRequestHeaders::kCookie),
            "t0_cookie=1; deleted_cookie=1");
  prefetch_response_->Send(
      "HTTP/1.1 200 OK\r\n"
      "Content-Type: text/html\r\n"
      "on-prefetch-activation: /activation_beacon\r\n\r\n");
  prefetch_response_->Send("content");
  prefetch_response_->Done();

  RenderFrameHostImpl& rfhi = render_frame_host_impl();
  test::TestPrefetchWatcher watcher;
  watcher.WaitUntilPrefetchResponseCompleted(rfhi.GetDocumentToken(),
                                             prefetch_url);

  // Mutate the cookie jar after the prefetch completes and before activation:
  // update `t0_cookie`, delete `deleted_cookie`, and add `t1_cookie`.
  ASSERT_TRUE(SetCookie(shell()->web_contents()->GetBrowserContext(),
                        referrer_url, "t0_cookie=updated"));
  ASSERT_TRUE(SetCookie(shell()->web_contents()->GetBrowserContext(),
                        referrer_url, "deleted_cookie=; Max-Age=0"));
  ASSERT_TRUE(SetCookie(shell()->web_contents()->GetBrowserContext(),
                        referrer_url, "t1_cookie=2"));

  // Navigate to activate the prefetched page.
  TestFrameNavigationObserver nav_observer(&rfhi);
  ASSERT_TRUE(BeginNavigateToURLFromRenderer(&rfhi, prefetch_url));

  // The activation beacon carries live values only for cookie names that were
  // sent on the prefetch request and still exist in the cookie store.
  beacon_response_->WaitForRequest();
  ASSERT_TRUE(beacon_response_->http_request()->headers.contains(
      net::HttpRequestHeaders::kCookie));
  EXPECT_EQ(beacon_response_->http_request()->headers.at(
                net::HttpRequestHeaders::kCookie),
            "t0_cookie=updated");
  beacon_response_->Send(
      "HTTP/1.1 200 OK\r\n"
      "Set-Cookie: beacon_cookie=ignored\r\n\r\n");
  beacon_response_->Done();

  nav_observer.Wait();
  EXPECT_EQ(nav_observer.last_committed_url(), prefetch_url);
  EXPECT_EQ(
      GetCookies(shell()->web_contents()->GetBrowserContext(), referrer_url),
      "t0_cookie=updated; t1_cookie=2");
}

IN_PROC_BROWSER_TEST_P(
    PrefetchActivationBeaconBrowserTest,
    ActivationBeaconUncredentialedCrossSitePrefetchOmitsCookies) {
  GURL referrer_url = GetUrl("a.test", "/empty.html");
  GURL prefetch_url = GetUrl("b.test", "/prefetch_with_beacon");

  ASSERT_TRUE(NavigateToURL(shell(), referrer_url));

  StartPrefetch(prefetch_url);

  prefetch_response_->WaitForRequest();
  EXPECT_FALSE(prefetch_response_->http_request()->headers.contains(
      net::HttpRequestHeaders::kCookie));
  prefetch_response_->Send(
      "HTTP/1.1 200 OK\r\n"
      "Content-Type: text/html\r\n"
      "Set-Cookie: b_cookie=1\r\n"
      "on-prefetch-activation: /activation_beacon\r\n\r\n");
  prefetch_response_->Send("content");
  prefetch_response_->Done();

  RenderFrameHostImpl& rfhi = render_frame_host_impl();
  test::TestPrefetchWatcher watcher;
  watcher.WaitUntilPrefetchResponseCompleted(rfhi.GetDocumentToken(),
                                             prefetch_url);

  // Navigate to activate the cross-site prefetched page. Isolated cookies from
  // the prefetch response (`b_cookie=1`) are copied to the default cookie jar
  // before commit, yet the activation beacon must still send no `Cookie` header
  // because the initial cross-site prefetch request was uncredentialed.
  TestFrameNavigationObserver nav_observer(&rfhi);
  ASSERT_TRUE(BeginNavigateToURLFromRenderer(&rfhi, prefetch_url));

  beacon_response_->WaitForRequest();
  EXPECT_FALSE(beacon_response_->http_request()->headers.contains(
      net::HttpRequestHeaders::kCookie));
  beacon_response_->Send("HTTP/1.1 200 OK\r\n\r\n");
  beacon_response_->Done();

  nav_observer.Wait();
  EXPECT_EQ(nav_observer.last_committed_url(), prefetch_url);
  EXPECT_EQ(
      GetCookies(shell()->web_contents()->GetBrowserContext(), prefetch_url),
      "b_cookie=1");
}

IN_PROC_BROWSER_TEST_P(
    PrefetchActivationBeaconBrowserTest,
    ActivationBeaconRedirectUsesFinalResponseHeaderAndCookies) {
  GURL referrer_url = GetUrl("a.test", "/empty.html");
  GURL initial_prefetch_url = GetUrl("a.test", "/prefetch_redirect");
  GURL final_prefetch_url = GetUrl("a.test", "/prefetch_with_beacon");
  GURL beacon_url = GetUrl("a.test", "/activation_beacon");

  ASSERT_TRUE(SetCookie(shell()->web_contents()->GetBrowserContext(),
                        initial_prefetch_url,
                        "redirect_cookie=1; Path=/prefetch_redirect"));
  ASSERT_TRUE(SetCookie(shell()->web_contents()->GetBrowserContext(),
                        final_prefetch_url,
                        "final_cookie=2; Path=/prefetch_with_beacon"));
  ASSERT_TRUE(SetCookie(shell()->web_contents()->GetBrowserContext(),
                        beacon_url,
                        "beacon_cookie=3; Path=/activation_beacon"));
  ASSERT_TRUE(NavigateToURL(shell(), referrer_url));

  StartPrefetch(initial_prefetch_url);

  // Intermediate redirect hop carries `redirect_cookie=1` and specifies an
  // `on-prefetch-activation` header that must be ignored.
  prefetch_redirect_response_->WaitForRequest();
  ASSERT_TRUE(prefetch_redirect_response_->http_request()->headers.contains(
      net::HttpRequestHeaders::kCookie));
  EXPECT_EQ(prefetch_redirect_response_->http_request()->headers.at(
                net::HttpRequestHeaders::kCookie),
            "redirect_cookie=1");
  prefetch_redirect_response_->Send(
      "HTTP/1.1 302 Found\r\n"
      "Location: " +
      final_prefetch_url.spec() +
      "\r\n"
      "on-prefetch-activation: /ignored_redirect_beacon\r\n\r\n");
  prefetch_redirect_response_->Done();

  // Final hop carries `final_cookie=2` and specifies the honored
  // `on-prefetch-activation` endpoint.
  prefetch_response_->WaitForRequest();
  ASSERT_TRUE(prefetch_response_->http_request()->headers.contains(
      net::HttpRequestHeaders::kCookie));
  EXPECT_EQ(prefetch_response_->http_request()->headers.at(
                net::HttpRequestHeaders::kCookie),
            "final_cookie=2");
  prefetch_response_->Send(
      "HTTP/1.1 200 OK\r\n"
      "Content-Type: text/html\r\n"
      "on-prefetch-activation: /activation_beacon\r\n\r\n");
  prefetch_response_->Send("content");
  prefetch_response_->Done();

  RenderFrameHostImpl& rfhi = render_frame_host_impl();
  test::TestPrefetchWatcher watcher;
  watcher.WaitUntilPrefetchResponseCompleted(rfhi.GetDocumentToken(),
                                             initial_prefetch_url);

  // Update the final URL's cookie before activation to verify live values are
  // fetched against the final prefetched URL's path and filtered to the final
  // hop's cookie names.
  ASSERT_TRUE(SetCookie(shell()->web_contents()->GetBrowserContext(),
                        final_prefetch_url,
                        "final_cookie=updated; Path=/prefetch_with_beacon"));

  TestFrameNavigationObserver nav_observer(&rfhi);
  ASSERT_TRUE(BeginNavigateToURLFromRenderer(&rfhi, initial_prefetch_url));

  // Cookie `Path` scoping is evaluated against the final prefetched URL,
  // filtered to the final hop's cookie names. Cookies scoped only to
  // `/prefetch_redirect` or `/activation_beacon` are excluded.
  beacon_response_->WaitForRequest();
  ASSERT_TRUE(beacon_response_->http_request()->headers.contains(
      net::HttpRequestHeaders::kCookie));
  EXPECT_EQ(beacon_response_->http_request()->headers.at(
                net::HttpRequestHeaders::kCookie),
            "final_cookie=updated");
  beacon_response_->Send("HTTP/1.1 200 OK\r\n\r\n");
  beacon_response_->Done();

  nav_observer.Wait();
  EXPECT_EQ(nav_observer.last_committed_url(), final_prefetch_url);
  EXPECT_TRUE(watcher.PrefetchUsedInLastNavigation());
  EXPECT_FALSE(ignored_redirect_beacon_response_->has_received_request());
}

IN_PROC_BROWSER_TEST_P(PrefetchActivationBeaconBrowserTest,
                       ActivationBeaconOmitsCookiesWhenCookieAccessDisallowed) {
  MockContentBrowserClient browser_client;
  GURL referrer_url = GetUrl("a.test", "/empty.html");
  GURL prefetch_url = GetUrl("a.test", "/prefetch_with_beacon");

  ASSERT_TRUE(SetCookie(shell()->web_contents()->GetBrowserContext(),
                        referrer_url, "t0_cookie=1"));
  ASSERT_TRUE(NavigateToURL(shell(), referrer_url));

  StartPrefetch(prefetch_url);

  prefetch_response_->WaitForRequest();
  ASSERT_TRUE(prefetch_response_->http_request()->headers.contains(
      net::HttpRequestHeaders::kCookie));
  prefetch_response_->Send(
      "HTTP/1.1 200 OK\r\n"
      "Content-Type: text/html\r\n"
      "on-prefetch-activation: /activation_beacon\r\n\r\n");
  prefetch_response_->Send("content");
  prefetch_response_->Done();

  RenderFrameHostImpl& rfhi = render_frame_host_impl();
  test::TestPrefetchWatcher watcher;
  watcher.WaitUntilPrefetchResponseCompleted(rfhi.GetDocumentToken(),
                                             prefetch_url);

  // Disallow cookie access after prefetch completes and before activation.
  browser_client.set_is_full_cookie_access_allowed(false);

  TestFrameNavigationObserver nav_observer(&rfhi);
  ASSERT_TRUE(BeginNavigateToURLFromRenderer(&rfhi, prefetch_url));

  beacon_response_->WaitForRequest();
  EXPECT_FALSE(beacon_response_->http_request()->headers.contains(
      net::HttpRequestHeaders::kCookie));
  beacon_response_->Send("HTTP/1.1 200 OK\r\n\r\n");
  beacon_response_->Done();

  nav_observer.Wait();
  EXPECT_EQ(nav_observer.last_committed_url(), prefetch_url);
  EXPECT_TRUE(watcher.PrefetchUsedInLastNavigation());
}

// `StartPrefetch()` triggers prefetch by calling
// `PrefetchDocumentManager::ProcessCandidates()` directly, and allows
// triggering only one prefetch. So, we can't write a test of the following
// scenario:
//
// ```
// Tests that a navigation cancels unrelated not servable prefetch among
// multiple prefetches.
//
// Scenario:
//
// - Start prefetches for URL `url_navigated`, `url_unrelated_servable`,
//   `url_unrelated_not_servable`.
// - Start navigation for URL `url_navigated`.
//   - It only cancels prefetch for `url_unrelated_not_servable`.
// ```
//
// TODO(crbug.com/502629255): Resolve the limitation and add it.
class NavPrefetchBrowserTest_CancelUnrelatedPrefetchEnabled
    : public NavPrefetchBrowserTest {
 public:
  NavPrefetchBrowserTest_CancelUnrelatedPrefetchEnabled() {
    feature_list_.InitAndEnableFeature(
        features::kPrefetchCancelUnrelatedPrefetch);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Tests that a navigation cancels unrelated not servable prefetch.
//
// Scenario:
//
// - Start prefetch A for URL `url_cancelled`.
// - Start navigation for URL `url_navigated`.
//   - It cancels A as it is not servable yet.
IN_PROC_BROWSER_TEST_F(NavPrefetchBrowserTest_CancelUnrelatedPrefetchEnabled,
                       NavigationCancelsUnrelatedNotServablePrefetch) {
  ControllableHttpResponse response_cancelled(embedded_test_server(),
                                              "/title1.html?cancelled=1");
  ASSERT_TRUE(embedded_test_server()->Start());

  GURL url_navigated =
      embedded_test_server()->GetURL("/title1.html?navigated=1");
  GURL url_cancelled =
      embedded_test_server()->GetURL("/title1.html?cancelled=1");

  ASSERT_TRUE(
      NavigateToURL(shell(), embedded_test_server()->GetURL("/empty.html")));

  // Lifetime: Available until cross-document navigation happens, especially
  // BFCache disabled case.
  auto& rfhi = render_frame_host_impl();
  const blink::DocumentToken document_token = rfhi.GetDocumentToken();

  StartPrefetch(url_cancelled);

  TestFrameNavigationObserver nav_observer(&rfhi);
  ASSERT_TRUE(BeginNavigateToURLFromRenderer(&rfhi, url_navigated));
  nav_observer.Wait();
  ASSERT_EQ(nav_observer.last_committed_url(), url_navigated);
  ASSERT_TRUE(nav_observer.last_navigation_succeeded());

  // The navigation cancelled A.
  PrefetchKey key(document_token, url_cancelled);
  const auto* prefetch_container =
      prefetch_service().GetPrefetchContainerForTesting(key);
  ASSERT_FALSE(prefetch_container);
  histogram_tester().ExpectUniqueSample(
      "Preloading.Prefetch.PrefetchStatus",
      PrefetchStatus::kPrefetchCancelledOnUserNavigation, 1);
}

// Tests that a navigation doesn't cancel unrelated servable prefetch.
//
// Scenario:
//
// - Start prefetch A for URL `url_not_cancelled`.
// - Response for A completed. A is servable now.
// - Start navigation for URL `url_navigated`.
//   - It doesn't cancel A as it is servable.
IN_PROC_BROWSER_TEST_F(NavPrefetchBrowserTest_CancelUnrelatedPrefetchEnabled,
                       NavigationDoesntCancelUnrelatedServablePrefetch) {
  if (!base::FeatureList::IsEnabled(features::kBackForwardCache)) {
    // We assume BFCache so that we can check `PrefetchContainer` after
    // `DidFinishNavigation()`, which clears `DocumentAssociatedData` and
    // `PrefetchDocumentManager` if BFCache is disabled.
    GTEST_SKIP();
  }

  ASSERT_TRUE(embedded_test_server()->Start());

  GURL url_navigated =
      embedded_test_server()->GetURL("/title1.html?navigated=1");
  GURL url_not_cancelled =
      embedded_test_server()->GetURL("/title1.html?notCancelled=1");

  auto& rfhi = render_frame_host_impl();

  ASSERT_TRUE(
      NavigateToURL(shell(), embedded_test_server()->GetURL("/empty.html")));

  {
    test::TestPrefetchWatcher watcher;
    StartPrefetch(url_not_cancelled);
    watcher.WaitUntilPrefetchResponseCompleted(rfhi.GetDocumentToken(),
                                               url_not_cancelled);
  }

  TestFrameNavigationObserver nav_observer(&rfhi);
  ASSERT_TRUE(BeginNavigateToURLFromRenderer(&rfhi, url_navigated));
  nav_observer.Wait();
  ASSERT_EQ(nav_observer.last_committed_url(), url_navigated);
  ASSERT_TRUE(nav_observer.last_navigation_succeeded());

  // The navigation didn't cancel A.
  PrefetchKey key(rfhi.GetDocumentToken(), url_not_cancelled);
  const auto* prefetch_container =
      prefetch_service().GetPrefetchContainerForTesting(key);
  ASSERT_TRUE(prefetch_container);
  ASSERT_EQ(prefetch_container->GetMatchResolverAction().ToServableState(),
            PrefetchServableState::kServable);
}

// Tests that a navigation doesn't cancel related prefetch.
//
// Scenario:
//
// - Start prefetch A for URL `url_navigated`.
// - Start navigation for URL `url_navigated`.
//   - It doesn't cancel A as it is related.
IN_PROC_BROWSER_TEST_F(NavPrefetchBrowserTest_CancelUnrelatedPrefetchEnabled,
                       NavigationDoesntCancelRelatedPrefetch) {
  if (!base::FeatureList::IsEnabled(features::kBackForwardCache)) {
    // We assume BFCache so that we can check `PrefetchContainer` after
    // `DidFinishNavigation()`, which clears `DocumentAssociatedData` and
    // `PrefetchDocumentManager` if BFCache is disabled.
    GTEST_SKIP();
  }

  ASSERT_TRUE(embedded_test_server()->Start());

  GURL url_navigated =
      embedded_test_server()->GetURL("/title1.html?navigated=1");

  auto& rfhi = render_frame_host_impl();

  ASSERT_TRUE(
      NavigateToURL(shell(), embedded_test_server()->GetURL("/empty.html")));

  StartPrefetch(url_navigated);

  TestFrameNavigationObserver nav_observer(&rfhi);
  ASSERT_TRUE(BeginNavigateToURLFromRenderer(&rfhi, url_navigated));
  nav_observer.Wait();
  ASSERT_EQ(nav_observer.last_committed_url(), url_navigated);
  ASSERT_TRUE(nav_observer.last_navigation_succeeded());

  // The navigation didn't cancel A.
  PrefetchKey key(rfhi.GetDocumentToken(), url_navigated);
  const auto* prefetch_container =
      prefetch_service().GetPrefetchContainerForTesting(key);
  ASSERT_TRUE(prefetch_container);
  ASSERT_EQ(prefetch_container->GetMatchResolverAction().ToServableState(),
            PrefetchServableState::kServable);

  // The navigation used A.
  histogram_tester().ExpectTotalCount(
      "Prefetch.BlockUntilHeadDuration2.PerMatchingCandidate.NonPrerender."
      "Served.SpeculationRule_Immediate2",
      1);
}

// Tests that a prerender doesn't cancel prefetch.
//
// Scenario:
//
// - Start prefetch A for URL `url_not_cancelled`.
// - Start prerender for URL `url_navigated`.
//   - It doesn't cancel A as it is prerender.
IN_PROC_BROWSER_TEST_F(NavPrefetchBrowserTest_CancelUnrelatedPrefetchEnabled,
                       PrerenderDoesntCancelPrefetch) {
  ControllableHttpResponse response_not_cancelled(
      embedded_test_server(), "/title1.html?notCancelled=1");
  ASSERT_TRUE(embedded_test_server()->Start());

  GURL url_prerendered =
      embedded_test_server()->GetURL("/title1.html?prerendered=1");
  GURL url_not_cancelled =
      embedded_test_server()->GetURL("/title1.html?notCancelled=1");

  auto& rfhi = render_frame_host_impl();

  ASSERT_TRUE(
      NavigateToURL(shell(), embedded_test_server()->GetURL("/empty.html")));

  test::TestPrefetchWatcher watcher;
  StartPrefetch(url_not_cancelled);

  // Note that
  //
  // - `StartPrefetch()` triggers prefetch by calling
  //   `PrefetchDocumentManager::ProcessCandidates()` directly.
  // - `PrerenderTestHelper::AddPrerender()` triggers prerender by
  //   adding SpeculationRules via JS.
  //
  // So, `PrerenderTestHelper::AddPrerender()` cancels prefetch and we can't use
  // it. So, we use an embedder trigger instead.
  //
  // TODO(crbug.com/502629255): Use SpeculationRules trigger.
  std::unique_ptr<PrerenderHandle> handle =
      prerender_helper().AddEmbedderTriggeredPrerenderAsync(
          url_prerendered, PreloadingTriggerType::kEmbedder, "TestTrigger",
          ui::PageTransitionFromInt(ui::PAGE_TRANSITION_TYPED |
                                    ui::PAGE_TRANSITION_FROM_ADDRESS_BAR));
  ASSERT_TRUE(handle);
  prerender_helper().WaitForPrerenderLoadCompletion(url_prerendered);

  response_not_cancelled.WaitForRequest();
  response_not_cancelled.Send(net::HTTP_OK);
  response_not_cancelled.Done();
  watcher.WaitUntilPrefetchResponseCompleted(rfhi.GetDocumentToken(),
                                             url_not_cancelled);

  // The navigation didn't cancel A.
  PrefetchKey key(rfhi.GetDocumentToken(), url_not_cancelled);
  const auto* prefetch_container =
      prefetch_service().GetPrefetchContainerForTesting(key);
  ASSERT_TRUE(prefetch_container);
  ASSERT_EQ(prefetch_container->GetMatchResolverAction().ToServableState(),
            PrefetchServableState::kServable);
}

// Tests that a navigation with redirect cancels prefetch for the redirected URL
// not servable yet.
//
// Unfortunately, it is unavoidable as there is no way to tell `url_redirect_to`
// will be used by `url_redirect_from`.
//
// Scenario:
//
// - Start prefetch A for URL `url_redirect_to`.
// - Start navigation for URL `url_redirect_from`, which redirects to
//   `url_redirect_to`.
//   - It cancels A as it is not servable yet.
IN_PROC_BROWSER_TEST_F(NavPrefetchBrowserTest_CancelUnrelatedPrefetchEnabled,
                       NavigationWithRedirectCancelPrefetchForRedirect) {
  ControllableHttpResponse response_cancelled(embedded_test_server(),
                                              "/title1.html?cancelled=1");
  embedded_test_server()->RegisterRequestHandler(base::BindRepeating(
      [](const net::test_server::HttpRequest& request)
          -> std::unique_ptr<net::test_server::HttpResponse> {
        if (request.relative_url == "/redirect.html") {
          auto response =
              std::make_unique<net::test_server::BasicHttpResponse>();
          response->set_code(net::HTTP_MOVED_PERMANENTLY);
          response->AddCustomHeader("Location", "/title1.html?cancelled=1");
          return response;
        }
        return nullptr;
      }));
  ASSERT_TRUE(embedded_test_server()->Start());

  GURL url_redirect_from = embedded_test_server()->GetURL("/redirect.html");
  GURL url_redirect_to =
      embedded_test_server()->GetURL("/title1.html?cancelled=1");

  ASSERT_TRUE(
      NavigateToURL(shell(), embedded_test_server()->GetURL("/empty.html")));

  // Lifetime: Available until cross-document navigation happens, especially
  // BFCache disabled case.
  auto& rfhi = render_frame_host_impl();
  const blink::DocumentToken document_token = rfhi.GetDocumentToken();

  {
    StartPrefetch(url_redirect_to);

    // Wait a sec to ensure the `PrefetchContainer` is started, to prevent
    // flakiness due to the navigation below hits the controlled response.
    base::RunLoop run_loop;
    base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
        FROM_HERE, run_loop.QuitClosure(), base::Seconds(1));
    run_loop.Run();
  }

  TestFrameNavigationObserver nav_observer(&rfhi);
  ASSERT_TRUE(BeginNavigateToURLFromRenderer(&rfhi, url_redirect_from));
  nav_observer.Wait();
  ASSERT_EQ(nav_observer.last_committed_url(), url_redirect_to);
  ASSERT_TRUE(nav_observer.last_navigation_succeeded());

  // The navigation cancelled A.
  PrefetchKey key(document_token, url_redirect_to);
  const auto* prefetch_container =
      prefetch_service().GetPrefetchContainerForTesting(key);
  ASSERT_FALSE(prefetch_container);
  histogram_tester().ExpectUniqueSample(
      "Preloading.Prefetch.PrefetchStatus",
      PrefetchStatus::kPrefetchCancelledOnUserNavigation, 1);
}

// Tests that a subframe navigation doesn't cancel prefetch.
//
// Scenario:
//
// - Start prefetch A for URL `url_not_cancelled`.
// - Start subframe navigation for URL `url_subframe`.
//   - It doesn't cancel A as it is subframe loading.
IN_PROC_BROWSER_TEST_F(NavPrefetchBrowserTest_CancelUnrelatedPrefetchEnabled,
                       SubframeNavigationDoesntCancelPrefetch) {
  ControllableHttpResponse response_not_cancelled(
      embedded_test_server(), "/title1.html?notCancelled=1");
  ASSERT_TRUE(embedded_test_server()->Start());

  GURL url_subframe = embedded_test_server()->GetURL("/title1.html?subframe=1");
  GURL url_not_cancelled =
      embedded_test_server()->GetURL("/title1.html?notCancelled=1");

  auto& rfhi = render_frame_host_impl();

  GURL main_document_url =
      embedded_test_server()->GetURL("/page_with_blank_iframe.html");
  ASSERT_TRUE(NavigateToURL(shell(), main_document_url));

  test::TestPrefetchWatcher watcher;
  StartPrefetch(url_not_cancelled);

  RenderFrameHost* subframe =
      ChildFrameAt(shell()->web_contents()->GetPrimaryMainFrame(), 0);
  ASSERT_TRUE(subframe);
  TestFrameNavigationObserver nav_observer(subframe);
  ASSERT_TRUE(BeginNavigateToURLFromRenderer(subframe, url_subframe));
  nav_observer.Wait();
  ASSERT_EQ(nav_observer.last_committed_url(), url_subframe);
  ASSERT_TRUE(nav_observer.last_navigation_succeeded());

  response_not_cancelled.WaitForRequest();
  response_not_cancelled.Send(net::HTTP_OK);
  response_not_cancelled.Done();
  watcher.WaitUntilPrefetchResponseCompleted(rfhi.GetDocumentToken(),
                                             url_not_cancelled);

  // The navigation didn't cancel A.
  PrefetchKey key(rfhi.GetDocumentToken(), url_not_cancelled);
  const auto* prefetch_container =
      prefetch_service().GetPrefetchContainerForTesting(key);
  ASSERT_TRUE(prefetch_container);
  ASSERT_EQ(prefetch_container->GetMatchResolverAction().ToServableState(),
            PrefetchServableState::kServable);
}

class NavPrefetchBrowserTest_CancelUnrelatedPrefetchSameInitiatorDocument
    : public NavPrefetchBrowserTest {
 public:
  NavPrefetchBrowserTest_CancelUnrelatedPrefetchSameInitiatorDocument() {
    feature_list_.InitAndEnableFeatureWithParameters(
        features::kPrefetchCancelUnrelatedPrefetch,
        {{"prefetch_cancel_unrelated_prefetch_cancel_policy",
          "NotServableSameInitiatorDocument"}});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Tests that a renderer-initiated navigation cancels unrelated not servable
// prefetch because they share the same initiator.
IN_PROC_BROWSER_TEST_F(
    NavPrefetchBrowserTest_CancelUnrelatedPrefetchSameInitiatorDocument,
    NavigationCancelsUnrelatedNotServablePrefetchSameInitiator) {
  ControllableHttpResponse response_cancelled(embedded_test_server(),
                                              "/title1.html?cancelled=1");
  ASSERT_TRUE(embedded_test_server()->Start());

  GURL url_navigated =
      embedded_test_server()->GetURL("/title1.html?navigated=1");
  GURL url_cancelled =
      embedded_test_server()->GetURL("/title1.html?cancelled=1");

  ASSERT_TRUE(
      NavigateToURL(shell(), embedded_test_server()->GetURL("/empty.html")));

  // Lifetime: Available until cross-document navigation happens, especially
  // BFCache disabled case.
  auto& rfhi = render_frame_host_impl();
  const blink::DocumentToken document_token = rfhi.GetDocumentToken();

  StartPrefetch(url_cancelled);

  TestFrameNavigationObserver nav_observer(&rfhi);
  ASSERT_TRUE(BeginNavigateToURLFromRenderer(&rfhi, url_navigated));
  nav_observer.Wait();
  ASSERT_EQ(nav_observer.last_committed_url(), url_navigated);
  ASSERT_TRUE(nav_observer.last_navigation_succeeded());

  // The navigation cancelled the prefetch because they share the same
  // initiator.
  PrefetchKey key(document_token, url_cancelled);
  const auto* prefetch_container =
      prefetch_service().GetPrefetchContainerForTesting(key);
  ASSERT_FALSE(prefetch_container);
}

// Tests that a browser-initiated navigation does not cancel unrelated not
// servable prefetch because they have different initiators.
IN_PROC_BROWSER_TEST_F(
    NavPrefetchBrowserTest_CancelUnrelatedPrefetchSameInitiatorDocument,
    NavigationDoesntCancelUnrelatedNotServablePrefetchDifferentInitiator) {
  if (!base::FeatureList::IsEnabled(features::kBackForwardCache)) {
    // We assume BFCache so that we can check `PrefetchContainer` after
    // `DidFinishNavigation()`.
    GTEST_SKIP();
  }

  ControllableHttpResponse response_cancelled(embedded_test_server(),
                                              "/title1.html?cancelled=1");
  ASSERT_TRUE(embedded_test_server()->Start());

  GURL url_navigated =
      embedded_test_server()->GetURL("/title1.html?navigated=1");
  GURL url_cancelled =
      embedded_test_server()->GetURL("/title1.html?cancelled=1");

  auto& rfhi = render_frame_host_impl();

  ASSERT_TRUE(
      NavigateToURL(shell(), embedded_test_server()->GetURL("/empty.html")));

  StartPrefetch(url_cancelled);

  // Browser-initiated navigation.
  ASSERT_TRUE(NavigateToURL(shell(), url_navigated));

  // The navigation did NOT cancel the prefetch because the initiator of
  // navigation is browser, while the initiator of prefetch is the renderer
  // (rfhi).
  PrefetchKey key(rfhi.GetDocumentToken(), url_cancelled);
  const auto* prefetch_container =
      prefetch_service().GetPrefetchContainerForTesting(key);
  ASSERT_TRUE(prefetch_container);
}

class PreloadActivationReportProxyFactory
    : public network::mojom::URLLoaderFactory {
 public:
  PreloadActivationReportProxyFactory(
      mojo::PendingReceiver<network::mojom::URLLoaderFactory> receiver,
      mojo::PendingRemote<network::mojom::URLLoaderFactory> target_factory,
      base::RepeatingCallback<void(const GURL&)> request_callback)
      : receiver_(this, std::move(receiver)),
        target_factory_(std::move(target_factory)),
        request_callback_(std::move(request_callback)) {}

  // network::mojom::URLLoaderFactory:
  void CreateLoaderAndStart(
      mojo::PendingReceiver<network::mojom::URLLoader> loader,
      int32_t request_id,
      uint32_t options,
      const network::ResourceRequest& request,
      mojo::PendingRemote<network::mojom::URLLoaderClient> client,
      const net::MutableNetworkTrafficAnnotationTag& traffic_annotation)
      override {
    request_callback_.Run(request.url);
    target_factory_->CreateLoaderAndStart(std::move(loader), request_id,
                                          options, request, std::move(client),
                                          traffic_annotation);
  }

  // Not used in test, intentionally empty.
  void Clone(mojo::PendingReceiver<network::mojom::URLLoaderFactory> receiver)
      override {}

 private:
  mojo::Receiver<network::mojom::URLLoaderFactory> receiver_;
  mojo::Remote<network::mojom::URLLoaderFactory> target_factory_;
  base::RepeatingCallback<void(const GURL&)> request_callback_;
};

class PreloadActivationReportInterceptionBrowserClient
    : public ContentBrowserTestContentBrowserClient {
 public:
  PreloadActivationReportInterceptionBrowserClient() = default;
  ~PreloadActivationReportInterceptionBrowserClient() override = default;

  void WillCreateURLLoaderFactory(
      BrowserContext* browser_context,
      RenderFrameHost* frame,
      int render_process_id,
      URLLoaderFactoryType type,
      const url::Origin& request_initiator,
      const net::IsolationInfo& isolation_info,
      std::optional<int64_t> navigation_id,
      ukm::SourceIdObj ukm_source_id,
      network::URLLoaderFactoryBuilder& factory_builder,
      mojo::PendingRemote<network::mojom::TrustedURLLoaderHeaderClient>*
          header_client,
      bool* bypass_redirect_checks,
      bool* disable_secure_dns,
      network::mojom::URLLoaderFactoryOverridePtr* factory_override,
      scoped_refptr<base::SequencedTaskRunner> navigation_response_task_runner,
      bool is_for_network_service) override {
    if (type == URLLoaderFactoryType::kDocumentSubResource &&
        factory_override) {
      auto factory_override_ptr =
          network::mojom::URLLoaderFactoryOverride::New();
      mojo::PendingRemote<network::mojom::URLLoaderFactory> overridden_factory;
      mojo::PendingReceiver<network::mojom::URLLoaderFactory>
          overriding_receiver = factory_override_ptr->overriding_factory
                                    .InitWithNewPipeAndPassReceiver();
      factory_override_ptr->overridden_factory_receiver =
          overridden_factory.InitWithNewPipeAndPassReceiver();
      factory_override_ptr->skip_cors_enabled_scheme_check = true;
      *factory_override = std::move(factory_override_ptr);

      proxy_factories_.push_back(
          std::make_unique<PreloadActivationReportProxyFactory>(
              std::move(overriding_receiver), std::move(overridden_factory),
              base::BindRepeating(
                  &PreloadActivationReportInterceptionBrowserClient::OnRequest,
                  base::Unretained(this))));
    }
    ContentBrowserTestContentBrowserClient::WillCreateURLLoaderFactory(
        browser_context, frame, render_process_id, type, request_initiator,
        isolation_info, std::move(navigation_id), ukm_source_id,
        factory_builder, header_client, bypass_redirect_checks,
        disable_secure_dns, factory_override,
        std::move(navigation_response_task_runner), is_for_network_service);
  }

  void OnRequest(const GURL& url) { intercepted_urls_.push_back(url); }

  const std::vector<GURL>& intercepted_urls() const {
    return intercepted_urls_;
  }

  void reset() {
    intercepted_urls_.clear();
    proxy_factories_.clear();
  }

 private:
  std::vector<GURL> intercepted_urls_;
  std::vector<std::unique_ptr<PreloadActivationReportProxyFactory>>
      proxy_factories_;
};

class PrefetchActivationBeaconInterceptionBrowserTest
    : public NavPrefetchBrowserTest,
      public ::testing::WithParamInterface<bool> {
 public:
  PrefetchActivationBeaconInterceptionBrowserTest() {
    std::vector<base::test::FeatureRef> enabled_features = {
        features::kPrefetchActivationBeacon};
    std::vector<base::test::FeatureRef> disabled_features;

    if (GetParam()) {
      enabled_features.push_back(
          features::kPreloadActivationReportWithExtensionInterception);
    } else {
      disabled_features.push_back(
          features::kPreloadActivationReportWithExtensionInterception);
    }
    feature_list_.InitWithFeatures(enabled_features, disabled_features);
  }

  void SetUpOnMainThread() override {
    expectation_handler_ = RegisterExpectationHandler();

    NavPrefetchBrowserTest::SetUpOnMainThread();
    browser_client_ =
        std::make_unique<PreloadActivationReportInterceptionBrowserClient>();
  }

  void TearDownOnMainThread() override {
    browser_client_.reset();
    NavPrefetchBrowserTest::TearDownOnMainThread();
  }

 protected:
  std::unique_ptr<PreloadActivationReportInterceptionBrowserClient>
      browser_client_;
  std::unique_ptr<net::test_server::ExpectationHandler> expectation_handler_;
  base::test::ScopedFeatureList feature_list_;
};

INSTANTIATE_TEST_SUITE_P(All,
                         PrefetchActivationBeaconInterceptionBrowserTest,
                         ::testing::Bool());

IN_PROC_BROWSER_TEST_P(PrefetchActivationBeaconInterceptionBrowserTest,
                       InterceptionVariation) {
  GURL prefetch_url = GetUrl("a.test", "/prefetch");
  GURL beacon_url = GetUrl("a.test", "/beacon");

  base::test::TestFuture<net::test_server::HttpRequest> beacon_request_future;
  expectation_handler_->OnRequest("/prefetch")
      .RespondWith(net::HTTP_OK, "text/html", "content")
      .AddCustomHeader("on-prefetch-activation", beacon_url.spec());
  expectation_handler_->OnRequest("/beacon")
      .RespondWith(net::HTTP_OK, "text/html", "")
      .SetValue(beacon_request_future);

  GURL referrer_url = GetUrl("a.test", "/empty.html");
  ASSERT_TRUE(NavigateToURL(shell(), referrer_url));

  StartPrefetch(prefetch_url);

  RenderFrameHostImpl& rfhi = render_frame_host_impl();
  test::TestPrefetchWatcher watcher;
  watcher.WaitUntilPrefetchResponseCompleted(rfhi.GetDocumentToken(),
                                             prefetch_url);

  browser_client_->reset();

  TestFrameNavigationObserver nav_observer(&rfhi);
  ASSERT_TRUE(BeginNavigateToURLFromRenderer(&rfhi, prefetch_url));

  EXPECT_EQ(beacon_request_future.Get().method, net::test_server::METHOD_GET);

  nav_observer.Wait();

  bool intercepted_beacon = false;
  for (const auto& url : browser_client_->intercepted_urls()) {
    if (url == beacon_url) {
      intercepted_beacon = true;
      break;
    }
  }
  EXPECT_EQ(intercepted_beacon, GetParam());
}

// Registers `script_url` for `scope`, both resolved against the current
// document, and waits until the service worker is activated.
void RegisterAndActivateServiceWorker(Shell* shell,
                                      std::string_view script_url,
                                      std::string_view scope) {
  ASSERT_EQ(true, EvalJs(shell, JsReplace(R"(
    (async () => {
      const registration =
          await navigator.serviceWorker.register($1, {scope: $2});
      const worker = registration.installing || registration.waiting ||
                     registration.active;
      if (worker.state !== 'activated') {
        await new Promise(resolve => {
          worker.addEventListener('statechange', () => {
            if (worker.state === 'activated') {
              resolve();
            }
          });
        });
      }
      return true;
    })()
  )",
                                          script_url, scope)));
}

// Reads the script URL of the service worker controlling the current document,
// or "none" if the document is uncontrolled.
std::string GetControllerScriptURL(Shell* shell) {
  return EvalJs(shell,
                "navigator.serviceWorker.controller ? "
                "navigator.serviceWorker.controller.scriptURL : 'none'")
      .ExtractString();
}

// A No-Vary-Search prefetch can be matched against a navigation URL that the
// prefetch's service worker controller does not cover. Such a prefetch must not
// be served: the navigation falls back to the non-prefetch path, where the
// service worker covering the navigation URL takes control.
// Regression test for https://crbug.com/526540644.
IN_PROC_BROWSER_TEST_F(NavPrefetchBrowserTest, PrefetchOutOfScopeInheritance) {
  const std::string url_a_path = "/service_worker/empty.html?test=a";
  const std::string url_b_path = "/service_worker/empty.html?test=b";

  net::test_server::ExpectationHandler handler(embedded_test_server());
  // No-Vary-Search makes this prefetch a candidate for url_b as well.
  handler.OnRequest(url_a_path)
      .RespondWith(net::HTTP_OK, "text/html",
                   "<html><body>Prefetched</body></html>")
      .AddCustomHeader("No-Vary-Search", "params=(\"test\")");
  ASSERT_TRUE(embedded_test_server()->Start());

  const GURL url_a = embedded_test_server()->GetURL(url_a_path);
  const GURL url_b = embedded_test_server()->GetURL(url_b_path);

  // Navigate to a page on the same origin, to register the service workers.
  ASSERT_TRUE(NavigateToURL(
      shell(), embedded_test_server()->GetURL("/service_worker/empty.html")));

  // Two service workers with equal-length scopes, one for each URL. They differ
  // only by a query parameter, which makes their script URLs distinguishable.
  constexpr std::string_view kScript = "fetch_event_respond_with_fetch.js";
  ASSERT_NO_FATAL_FAILURE(RegisterAndActivateServiceWorker(
      shell(), base::StrCat({kScript, "?sw=a"}), "./empty.html?test=a"));
  ASSERT_NO_FATAL_FAILURE(RegisterAndActivateServiceWorker(
      shell(), base::StrCat({kScript, "?sw=b"}), "./empty.html?test=b"));

  test::TestPrefetchWatcher test_prefetch_watcher;
  StartPrefetch(url_a);
  test_prefetch_watcher.WaitUntilPrefetchResponseCompleted(
      render_frame_host_impl().GetDocumentToken(), url_a);

  // The prefetch's controller is out of scope for url_b, so it is not served.
  ASSERT_TRUE(NavigateToURLFromRenderer(shell(), url_b));
  EXPECT_FALSE(test_prefetch_watcher.PrefetchUsedInLastNavigation());

  // url_b is controlled by its own service worker, never by url_a's.
  const std::string controller_url = GetControllerScriptURL(shell());
  EXPECT_NE(controller_url.find("sw=b"), std::string::npos)
      << "Actual controller: " << controller_url;
  EXPECT_EQ(controller_url.find("sw=a"), std::string::npos);
}

// Companion to the test above: when a single service worker covers both the
// prefetched URL and the navigation URL, the prefetch is served and its
// controller is inherited.
IN_PROC_BROWSER_TEST_F(NavPrefetchBrowserTest, PrefetchInScopeInheritance) {
  const std::string url_a_path = "/service_worker/empty.html?test=a";
  const std::string url_b_path = "/service_worker/empty.html?test=b";

  net::test_server::ExpectationHandler handler(embedded_test_server());
  handler.OnRequest(url_a_path)
      .RespondWith(net::HTTP_OK, "text/html",
                   "<html><body>Prefetched</body></html>")
      .AddCustomHeader("No-Vary-Search", "params=(\"test\")");
  ASSERT_TRUE(embedded_test_server()->Start());

  const GURL url_a = embedded_test_server()->GetURL(url_a_path);
  const GURL url_b = embedded_test_server()->GetURL(url_b_path);

  ASSERT_TRUE(NavigateToURL(
      shell(), embedded_test_server()->GetURL("/service_worker/empty.html")));

  // A single service worker, whose scope covers both URLs.
  constexpr std::string_view kScript = "fetch_event_respond_with_fetch.js";
  ASSERT_NO_FATAL_FAILURE(
      RegisterAndActivateServiceWorker(shell(), kScript, "./empty.html"));

  test::TestPrefetchWatcher test_prefetch_watcher;
  StartPrefetch(url_a);
  test_prefetch_watcher.WaitUntilPrefetchResponseCompleted(
      render_frame_host_impl().GetDocumentToken(), url_a);

  ASSERT_TRUE(NavigateToURLFromRenderer(shell(), url_b));
  EXPECT_TRUE(test_prefetch_watcher.PrefetchUsedInLastNavigation());
  EXPECT_NE(GetControllerScriptURL(shell()).find(kScript), std::string::npos);
}

// Browser test fixture for `kPrefetchAheadOfImminentNavigation` with
// `should_bypass_data_pipe_tee` enabled.
class NavPrefetchBypassDataPipeTeeBrowserTest : public NavPrefetchBrowserTest {
 public:
  NavPrefetchBypassDataPipeTeeBrowserTest() {
    scoped_feature_list_.InitAndEnableFeatureWithParameters(
        features::kPrefetchAheadOfImminentNavigation,
        {{"should_bypass_data_pipe_tee", "true"}});
  }

  void SetUpOnMainThread() override {
    prefetch_response_1_ = RegisterControllableHttpResponse("/prefetch");
    prefetch_response_2_ = RegisterControllableHttpResponse("/prefetch");
    redirect_response_ = RegisterControllableHttpResponse("/prefetch-redirect");
    final_response_1_ = RegisterControllableHttpResponse("/prefetch-final");
    final_response_2_ = RegisterControllableHttpResponse("/prefetch-final");
    NavPrefetchBrowserTest::SetUpOnMainThread();
  }

 protected:
  std::unique_ptr<ControllableHttpResponse> prefetch_response_1_;
  std::unique_ptr<ControllableHttpResponse> prefetch_response_2_;
  std::unique_ptr<ControllableHttpResponse> redirect_response_;
  std::unique_ptr<ControllableHttpResponse> final_response_1_;
  std::unique_ptr<ControllableHttpResponse> final_response_2_;

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// Verifies end-to-end single-consumer streaming when bypassing
// `PrefetchDataPipeTee` during `BlockUntilHead`.
//
// Scenario:
//
// - Start an `is_ahead_of_imminent_navigation` prefetch to `/prefetch` and
//   wait for the server to receive the prefetch request before sending headers,
//   so the upcoming navigation blocks until head.
// - Start primary-frame navigation #1 to `/prefetch` while head is still
//   pending, then stream HTTP 200 headers and two HTML body chunks from
//   `prefetch_response_1_`.
// - Verify navigation #1 commits the streamed body via the prefetch,
//   `handle->IsPrefetchStale()` becomes `true`, and
//   `PrefetchResponseReaderBypassedDataPipeTee` records `true`.
// - Navigate back to `/empty.html` and then navigate #2 to `/prefetch`,
//   verifying that navigation #2 does not reuse the consumed prefetch and
//   instead fetches `prefetch_response_2_` from the network.
IN_PROC_BROWSER_TEST_F(
    NavPrefetchBypassDataPipeTeeBrowserTest,
    BlockUntilHeadStreamsOnceAndSecondNavigationFallsBackToNetwork) {
  const GURL referrer_url = GetUrl("a.test", "/empty.html");
  const GURL prefetch_url = GetUrl("a.test", "/prefetch");
  ASSERT_TRUE(NavigateToURL(shell(), referrer_url));

  test::TestPrefetchWatcher test_prefetch_watcher;
  std::unique_ptr<PrefetchHandle> handle =
      shell()->web_contents()->StartPrefetch(
          prefetch_url, /*use_prefetch_proxy=*/false,
          test::kPreloadingEmbedderHistogramSuffixForTesting,
          blink::mojom::Referrer(), url::Origin::Create(referrer_url),
          /*no_vary_search_hint=*/std::nullopt,
          /*priority=*/std::nullopt,
          PreloadPipelineInfo::Create(
              /*planned_max_preloading_type=*/PreloadingType::kPrefetch),
          /*attempt=*/nullptr,
          /*holdback_status_override=*/PreloadingHoldbackStatus::kUnspecified,
          /*ttl=*/std::nullopt,
          /*should_ignore_saver_modes=*/false,
          /*is_ahead_of_imminent_navigation=*/true);
  ASSERT_TRUE(handle);
  EXPECT_FALSE(handle->IsPrefetchStale());

  prefetch_response_1_->WaitForRequest();

  // Start primary-frame navigation #1 while head has not arrived yet so
  // `PrefetchMatchResolver` blocks on `OnDeterminedHead()`.
  {
    TestNavigationManager nav_manager_1(shell()->web_contents(), prefetch_url);
    TestNavigationObserver nav_observer_1(shell()->web_contents());
    nav_observer_1.set_wait_event(
        TestNavigationObserver::WaitEvent::kLoadStopped);
    shell()->LoadURL(prefetch_url);
    ASSERT_TRUE(nav_manager_1.WaitForLoaderStart());
    EXPECT_FALSE(handle->IsPrefetchStale());

    prefetch_response_1_->Send(
        "HTTP/1.1 200 OK\r\n"
        "Content-Type: text/html\r\n\r\n");
    prefetch_response_1_->Send("<html><body>chunk1-");
    prefetch_response_1_->Send("chunk2</body></html>");
    prefetch_response_1_->Done();

    ASSERT_TRUE(nav_manager_1.WaitForNavigationFinished());
    EXPECT_TRUE(nav_manager_1.was_successful());
    nav_observer_1.Wait();
  }
  EXPECT_EQ(shell()->web_contents()->GetLastCommittedURL(), prefetch_url);
  EXPECT_TRUE(test_prefetch_watcher.PrefetchUsedInLastNavigation());
  EXPECT_EQ(GetRequestCount(prefetch_url), 1);
  EXPECT_EQ(EvalJs(shell()->web_contents()->GetPrimaryMainFrame(),
                   "document.body.textContent"),
            "chunk1-chunk2");
  EXPECT_TRUE(handle->IsPrefetchStale());
  histogram_tester().ExpectUniqueSample(
      "Preloading.Prefetch.PrefetchResponseReaderBypassedDataPipeTee", true, 1);

  // Navigate away so navigation #2 is a fresh forward navigation rather than a
  // same-URL reload, then verify navigation #2 falls back to the network.
  ASSERT_TRUE(NavigateToURL(shell(), referrer_url));

  TestNavigationObserver nav_observer_2(shell()->web_contents());
  nav_observer_2.set_wait_event(
      TestNavigationObserver::WaitEvent::kLoadStopped);
  shell()->LoadURL(prefetch_url);

  prefetch_response_2_->WaitForRequest();
  prefetch_response_2_->Send(
      "HTTP/1.1 200 OK\r\n"
      "Content-Type: text/html\r\n\r\n"
      "<html><body>network-fallback</body></html>");
  prefetch_response_2_->Done();

  nav_observer_2.Wait();
  EXPECT_EQ(shell()->web_contents()->GetLastCommittedURL(), prefetch_url);
  EXPECT_FALSE(test_prefetch_watcher.PrefetchUsedInLastNavigation());
  EXPECT_EQ(GetRequestCount(prefetch_url), 2);
  EXPECT_EQ(EvalJs(shell()->web_contents()->GetPrimaryMainFrame(),
                   "document.body.textContent"),
            "network-fallback");
}

// Verifies concurrent navigations on a redirecting `!is_reusable` prefetch.
//
// Scenario:
//
// - Start an `is_ahead_of_imminent_navigation` prefetch to `/prefetch-redirect`
//   that redirects to `/prefetch-final`, and hold the final response headers so
//   navigations block in `PrefetchMatchResolver::OnDeterminedHead()`.
// - Start two concurrent navigations to `/prefetch-redirect` in two shells and
//   deliver the final response headers and body from `final_response_1_`.
// - Verify both navigations serve the redirect hop without crashing in
//   `BindAndStart()`, one consumes the single-use prefetched body, and the
//   other falls back cleanly to the network (`final_response_2_`).
IN_PROC_BROWSER_TEST_F(NavPrefetchBypassDataPipeTeeBrowserTest,
                       ConcurrentNavigationsOnRedirectingPrefetch) {
  const GURL referrer_url = GetUrl("a.test", "/empty.html");
  const GURL redirect_url = GetUrl("a.test", "/prefetch-redirect");
  const GURL final_url = GetUrl("a.test", "/prefetch-final");
  ASSERT_TRUE(NavigateToURL(shell(), referrer_url));

  Shell* shell_2 = CreateBrowser();
  ASSERT_TRUE(NavigateToURL(shell_2, referrer_url));

  std::unique_ptr<PrefetchHandle> handle =
      shell()->web_contents()->StartPrefetch(
          redirect_url, /*use_prefetch_proxy=*/false,
          test::kPreloadingEmbedderHistogramSuffixForTesting,
          blink::mojom::Referrer(), url::Origin::Create(referrer_url),
          /*no_vary_search_hint=*/std::nullopt,
          /*priority=*/std::nullopt,
          PreloadPipelineInfo::Create(
              /*planned_max_preloading_type=*/PreloadingType::kPrefetch),
          /*attempt=*/nullptr,
          /*holdback_status_override=*/PreloadingHoldbackStatus::kUnspecified,
          /*ttl=*/std::nullopt,
          /*should_ignore_saver_modes=*/false,
          /*is_ahead_of_imminent_navigation=*/true);
  ASSERT_TRUE(handle);

  // Follow the redirect on the prefetch, then hold the final response headers
  // so both navigations block in `PrefetchMatchResolver::OnDeterminedHead()`.
  redirect_response_->WaitForRequest();
  redirect_response_->Send(
      "HTTP/1.1 302 Found\r\n"
      "Location: /prefetch-final\r\n\r\n");
  redirect_response_->Done();
  final_response_1_->WaitForRequest();

  TestNavigationManager nav_manager_1(shell()->web_contents(), redirect_url);
  TestNavigationManager nav_manager_2(shell_2->web_contents(), redirect_url);
  TestNavigationObserver nav_observer_1(shell()->web_contents());
  nav_observer_1.set_wait_event(
      TestNavigationObserver::WaitEvent::kLoadStopped);
  TestNavigationObserver nav_observer_2(shell_2->web_contents());
  nav_observer_2.set_wait_event(
      TestNavigationObserver::WaitEvent::kLoadStopped);

  shell()->LoadURL(redirect_url);
  shell_2->LoadURL(redirect_url);
  ASSERT_TRUE(nav_manager_1.WaitForLoaderStart());
  ASSERT_TRUE(nav_manager_2.WaitForLoaderStart());

  // Delivering the final hop's head unblocks both `PrefetchMatchResolver`s in
  // the same `OnDeterminedHead()` observer loop, so both bind to hop 0
  // (`LoadState::kRedirectHandled`) concurrently before hop 1's `body_` is
  // consumed.
  final_response_1_->Send(
      "HTTP/1.1 200 OK\r\n"
      "Content-Type: text/html\r\n\r\n"
      "<html><body>prefetched-final</body></html>");
  final_response_1_->Done();

  // Both navigations receive the redirect from hop 0 without crashing, then
  // resume to follow the redirect to `/prefetch-final`.
  ASSERT_TRUE(nav_manager_1.WaitForRequestRedirected());
  ASSERT_TRUE(nav_manager_2.WaitForRequestRedirected());
  nav_manager_1.ResumeNavigation();
  nav_manager_2.ResumeNavigation();

  // The second navigation falls back to the network at `/prefetch-final` once
  // the first navigation consumes the single-use `body_`.
  final_response_2_->WaitForRequest();
  final_response_2_->Send(
      "HTTP/1.1 200 OK\r\n"
      "Content-Type: text/html\r\n\r\n"
      "<html><body>network-final</body></html>");
  final_response_2_->Done();

  ASSERT_TRUE(nav_manager_1.WaitForNavigationFinished());
  ASSERT_TRUE(nav_manager_2.WaitForNavigationFinished());
  EXPECT_TRUE(nav_manager_1.was_successful());
  EXPECT_TRUE(nav_manager_2.was_successful());
  nav_observer_1.Wait();
  nav_observer_2.Wait();

  EXPECT_EQ(shell()->web_contents()->GetLastCommittedURL(), final_url);
  EXPECT_EQ(shell_2->web_contents()->GetLastCommittedURL(), final_url);
  EXPECT_EQ(GetRequestCount(redirect_url), 1);
  EXPECT_EQ(GetRequestCount(final_url), 2);
  EXPECT_TRUE(handle->IsPrefetchStale());

  std::string body_1 = EvalJs(shell()->web_contents()->GetPrimaryMainFrame(),
                              "document.body.textContent")
                           .ExtractString();
  std::string body_2 = EvalJs(shell_2->web_contents()->GetPrimaryMainFrame(),
                              "document.body.textContent")
                           .ExtractString();
  EXPECT_THAT(
      std::vector<std::string>({body_1, body_2}),
      testing::UnorderedElementsAre("prefetched-final", "network-final"));
}

class PrefetchLocalNetworkAccessBrowserTest : public NavPrefetchBrowserTest {
 public:
  PrefetchLocalNetworkAccessBrowserTest()
      : secure_public_server_(
            net::EmbeddedTestServer::TYPE_HTTPS,
            net::test_server::HttpConnection::Protocol::kHttp1),
        secure_local_server_(
            net::EmbeddedTestServer::TYPE_HTTPS,
            net::test_server::HttpConnection::Protocol::kHttp1) {
    feature_list_.InitAndEnableFeature(
        network::features::kLocalNetworkAccessChecks);
  }

  void SetUp() override {
    secure_public_server_.RegisterRequestMonitor(
        base::BindRepeating(&NavPrefetchBrowserTest::MonitorResourceRequest,
                            base::Unretained(this)));
    secure_public_server_.AddDefaultHandlers(GetTestDataFilePath());
    secure_public_server_.SetSSLConfig(
        net::test_server::EmbeddedTestServer::CERT_TEST_NAMES);
    ASSERT_TRUE(secure_public_server_.Start());

    secure_local_server_.RegisterRequestMonitor(
        base::BindRepeating(&NavPrefetchBrowserTest::MonitorResourceRequest,
                            base::Unretained(this)));
    secure_local_server_.AddDefaultHandlers(GetTestDataFilePath());
    secure_local_server_.SetSSLConfig(
        net::test_server::EmbeddedTestServer::CERT_TEST_NAMES);
    ASSERT_TRUE(secure_local_server_.Start());

    NavPrefetchBrowserTest::SetUp();
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    NavPrefetchBrowserTest::SetUpCommandLine(command_line);
    network::AddIpAddressSpaceOverridesToCommandLine(
        {network::GenerateIpAddressSpaceOverride(
             secure_public_server_, network::mojom::IPAddressSpace::kPublic),
         network::GenerateIpAddressSpaceOverride(
             secure_local_server_, network::mojom::IPAddressSpace::kLocal)},
        *command_line);
  }

 protected:
  net::EmbeddedTestServer secure_public_server_;
  net::EmbeddedTestServer secure_local_server_;
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(PrefetchLocalNetworkAccessBrowserTest,
                       PrefetchFromSecurePublicToLocalIsBlocked) {
  GURL initiator_url = secure_public_server_.GetURL("c.test", "/empty.html");
  GURL destination_url =
      secure_local_server_.GetURL("b.test", "/simple_page.html");

  ASSERT_TRUE(NavigateToURL(shell(), initiator_url));

  test::TestPrefetchWatcher test_prefetch_watcher;
  StartPrefetch(destination_url);
  test_prefetch_watcher.WaitUntilPrefetchResponseCompleted(
      GetPrimaryMainFrameHost().GetDocumentToken(), destination_url);

  // LNA policy should block the prefetch request before it hits the local
  // server.
  EXPECT_EQ(GetRequestCount(destination_url), 0);

  // A subsequent navigation to the destination should not use the blocked
  // prefetch.
  TestNavigationObserver nav_observer(shell()->web_contents());
  nav_observer.set_wait_event(TestNavigationObserver::WaitEvent::kLoadStopped);
  std::ignore = ExecJs(shell()->web_contents()->GetPrimaryMainFrame(),
                       JsReplace("location = $1", destination_url));
  nav_observer.Wait();

  EXPECT_FALSE(test_prefetch_watcher.PrefetchUsedInLastNavigation());
}

IN_PROC_BROWSER_TEST_F(PrefetchLocalNetworkAccessBrowserTest,
                       PrefetchFromSecurePublicRedirectedToLocalIsBlocked) {
  GURL initiator_url = secure_public_server_.GetURL("c.test", "/empty.html");
  GURL destination_url =
      secure_local_server_.GetURL("b.test", "/simple_page.html");
  GURL redirect_url = secure_public_server_.GetURL(
      "c.test", "/server-redirect?" + destination_url.spec());

  ASSERT_TRUE(NavigateToURL(shell(), initiator_url));

  test::TestPrefetchWatcher test_prefetch_watcher;
  StartPrefetch(redirect_url);
  test_prefetch_watcher.WaitUntilPrefetchResponseCompleted(
      GetPrimaryMainFrameHost().GetDocumentToken(), redirect_url);

  // The initial public request succeeds, while LNA blocks the redirect hop
  // before it hits the local server.
  EXPECT_EQ(GetRequestCount(redirect_url), 1);
  EXPECT_EQ(GetRequestCount(destination_url), 0);

  // A subsequent navigation to the redirect URL should not use the blocked
  // prefetch.
  TestNavigationObserver nav_observer(shell()->web_contents());
  nav_observer.set_wait_event(TestNavigationObserver::WaitEvent::kLoadStopped);
  std::ignore = ExecJs(shell()->web_contents()->GetPrimaryMainFrame(),
                       JsReplace("location = $1", redirect_url));
  nav_observer.Wait();

  EXPECT_FALSE(test_prefetch_watcher.PrefetchUsedInLastNavigation());
}

}  // namespace
}  // namespace content
