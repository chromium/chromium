// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/search_engines/search_engine_tab_helper.h"

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/strings/string_util.h"
#include "base/strings/stringprintf.h"
#include "base/synchronization/lock.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/thread_annotations.h"
#include "base/values.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/search_engines/template_url_fetcher_factory.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/browser/ui/tabs/public/tab_features.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/common/open_search_description_document_handler.mojom.h"
#include "chrome/test/base/chrome_test_path_utils.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/search_engines/template_url.h"
#include "components/search_engines/template_url_fetcher.h"
#include "components/search_engines/template_url_service.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/back_forward_cache.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/content_features.h"
#include "content/public/test/back_forward_cache_util.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/prerender_test_util.h"
#include "content/public/test/render_frame_host_test_support.h"
#include "content/public/test/test_navigation_observer.h"
#include "content/public/test/test_utils.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/test_support/test_utils.h"
#include "net/dns/mock_host_resolver.h"
#include "net/http/http_status_code.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "ui/base/unowned_user_data/user_data_factory.h"
#include "url/gurl.h"

using net::test_server::BasicHttpResponse;
using net::test_server::HttpRequest;
using net::test_server::HttpResponse;

namespace {

std::unique_ptr<HttpResponse> HandleRequest(const std::string& match_path,
                                            const std::string& osdd_xml_url,
                                            const HttpRequest& request) {
  if (!match_path.empty() && request.GetURL().GetPath() != match_path) {
    return nullptr;
  }

  std::string html = base::StringPrintf(
      "<html>"
      "<head>"
      "  <link rel='search' type='application/opensearchdescription+xml'"
      "      href='%s'"
      "      title='ExampleSearch'>"
      "</head>"
      "</html>",
      osdd_xml_url.c_str());

  std::unique_ptr<BasicHttpResponse> http_response(new BasicHttpResponse());
  http_response->set_code(net::HTTP_OK);
  http_response->set_content(html);
  http_response->set_content_type("text/html");
  return std::move(http_response);
}

class TemplateURLServiceObserver {
 public:
  TemplateURLServiceObserver(TemplateURLService* service, base::RunLoop* loop)
      : runner_(loop) {
    DCHECK(loop);
    template_url_subscription_ =
        service->RegisterOnLoadedCallback(base::BindOnce(
            &TemplateURLServiceObserver::StopLoop, base::Unretained(this)));
    service->Load();
  }

  TemplateURLServiceObserver(const TemplateURLServiceObserver&) = delete;
  TemplateURLServiceObserver& operator=(const TemplateURLServiceObserver&) =
      delete;

  ~TemplateURLServiceObserver() = default;

 private:
  void StopLoop() { runner_->Quit(); }
  raw_ptr<base::RunLoop> runner_;
  base::CallbackListSubscription template_url_subscription_;
};

testing::AssertionResult VerifyTemplateURLServiceLoad(
    TemplateURLService* service) {
  if (service->loaded()) {
    return testing::AssertionSuccess();
  }
  base::RunLoop runner;
  TemplateURLServiceObserver observer(service, &runner);
  runner.Run();
  if (service->loaded()) {
    return testing::AssertionSuccess();
  }
  return testing::AssertionFailure() << "TemplateURLService isn't loaded";
}

}  // namespace

class SearchEngineTabHelperBrowserTest : public InProcessBrowserTest {
 public:
  SearchEngineTabHelperBrowserTest() = default;

  SearchEngineTabHelperBrowserTest(const SearchEngineTabHelperBrowserTest&) =
      delete;
  SearchEngineTabHelperBrowserTest& operator=(
      const SearchEngineTabHelperBrowserTest&) = delete;

  ~SearchEngineTabHelperBrowserTest() override = default;

 private:
  // Starts a test server that serves a page pointing to a opensearch descriptor
  // from a file:// url.
  bool StartTestServer() {
    GURL file_url = chrome_test_utils::GetTestUrl(
        base::FilePath(),
        base::FilePath().AppendASCII("simple_open_search.xml"));
    embedded_test_server()->RegisterRequestHandler(
        base::BindRepeating(&HandleRequest, std::string(), file_url.spec()));
    return embedded_test_server()->Start();
  }

  void SetUpOnMainThread() override { ASSERT_TRUE(StartTestServer()); }
};

IN_PROC_BROWSER_TEST_F(SearchEngineTabHelperBrowserTest,
                       IgnoreSearchDescriptionsFromFileURLs) {
  TemplateURLService* url_service =
      TemplateURLServiceFactory::GetForProfile(browser()->GetProfile());
  ASSERT_TRUE(url_service);
  EXPECT_TRUE(VerifyTemplateURLServiceLoad(url_service));
  TemplateURLService::TemplateURLVector template_urls =
      url_service->GetTemplateURLs();
  // Navigate to a page with a search descriptor. Path doesn't matter as the
  // test server always serves the same HTML.
  GURL url(embedded_test_server()->GetURL("/"));
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));
  // No new search engines should be added.
  EXPECT_EQ(template_urls, url_service->GetTemplateURLs());
}

// Serves an HTTPS page at "/" that declares an OpenSearch description document
// (OSDD) URL, serves the OSDD at `kOsddPath` with a Set-Cookie header, serves a
// cross-origin redirect at `kOsddRedirectPath`, and records Cookie headers
// received on OSDD requests.
//
// `SetOsddUrl()` and `GetOsddCookieHeaders()` are called on the main test
// thread while `HandlePageRequest()`, `HandleOsddRequest()`,
// `HandleOsddRedirectRequest()`, and `MonitorRequest()` run on
// `https_server_`'s IO thread. Shared state (`osdd_url_` and
// `osdd_cookie_headers_`) is guarded by `lock_`, and `https_server_` is
// declared last so its IO thread shuts down before any guarded members are
// destroyed.
class SearchEngineTabHelperOsddFetchBrowserTest : public InProcessBrowserTest {
 public:
  SearchEngineTabHelperOsddFetchBrowserTest()
      : https_server_(net::EmbeddedTestServer::TYPE_HTTPS) {}
  ~SearchEngineTabHelperOsddFetchBrowserTest() override = default;

  void SetUpOnMainThread() override {
    host_resolver()->AddRule("*", "127.0.0.1");
    https_server_.SetSSLConfig(net::EmbeddedTestServer::CERT_TEST_NAMES);
    https_server_.RegisterRequestHandler(base::BindRepeating(
        &SearchEngineTabHelperOsddFetchBrowserTest::HandlePageRequest,
        base::Unretained(this)));
    https_server_.RegisterRequestHandler(base::BindRepeating(
        &SearchEngineTabHelperOsddFetchBrowserTest::HandleOsddRequest,
        base::Unretained(this)));
    https_server_.RegisterRequestHandler(base::BindRepeating(
        &SearchEngineTabHelperOsddFetchBrowserTest::HandleOsddRedirectRequest,
        base::Unretained(this)));
    https_server_.RegisterRequestMonitor(base::BindRepeating(
        &SearchEngineTabHelperOsddFetchBrowserTest::MonitorRequest,
        base::Unretained(this)));
    ASSERT_TRUE(https_server_.Start());
  }

 protected:
  static constexpr char kOsddPath[] = "/osdd/keyword.xml";
  static constexpr char kOsddRedirectPath[] = "/osdd/redirect";

  net::EmbeddedTestServer& https_server() { return https_server_; }

  void SetOsddUrl(const GURL& osdd_url) {
    base::AutoLock auto_lock(lock_);
    osdd_url_ = osdd_url.spec();
  }

  // Returns the Cookie header values seen on requests for `kOsddPath`, with an
  // empty string recorded for requests that carried no Cookie header.
  std::vector<std::string> GetOsddCookieHeaders() const {
    base::AutoLock auto_lock(lock_);
    return osdd_cookie_headers_;
  }

  void WaitForOsddFetch(Profile* profile) {
    TemplateURLFetcher* fetcher =
        TemplateURLFetcherFactory::GetForProfile(profile);
    ASSERT_TRUE(fetcher);
    ASSERT_TRUE(base::test::RunUntil(
        [&]() { return !GetOsddCookieHeaders().empty(); }));
    ASSERT_TRUE(
        base::test::RunUntil([&]() { return fetcher->requests_count() == 0; }));
  }

 private:
  std::unique_ptr<HttpResponse> HandlePageRequest(const HttpRequest& request) {
    if (request.GetURL().GetPath() != "/") {
      return nullptr;
    }
    std::string osdd_url;
    {
      base::AutoLock auto_lock(lock_);
      osdd_url = osdd_url_;
    }
    return HandleRequest("/", osdd_url, request);
  }

  std::unique_ptr<HttpResponse> HandleOsddRequest(const HttpRequest& request) {
    if (request.GetURL().GetPath() != kOsddPath) {
      return nullptr;
    }
    auto response = std::make_unique<BasicHttpResponse>();
    response->set_code(net::HTTP_OK);
    response->set_content_type("application/opensearchdescription+xml");
    response->AddCustomHeader(
        "Set-Cookie", "osdd-response-cookie=1; Path=/; SameSite=None; Secure");
    response->set_content(
        "<?xml version=\"1.0\"?>"
        "<OpenSearchDescription xmlns=\"http://a9.com/-/spec/opensearch/1.1/\">"
        "<ShortName>Example Search</ShortName>"
        "<Url type=\"text/html\" "
        "template=\"http://example.com/{searchTerms}\"/>"
        "</OpenSearchDescription>");
    return response;
  }

  std::unique_ptr<HttpResponse> HandleOsddRedirectRequest(
      const HttpRequest& request) {
    if (request.GetURL().GetPath() != kOsddRedirectPath) {
      return nullptr;
    }
    auto response = std::make_unique<BasicHttpResponse>();
    response->set_code(net::HTTP_FOUND);
    response->AddCustomHeader(
        "Location", https_server_.GetURL("sub.a.test", kOsddPath).spec());
    return response;
  }

  // Called on the embedded test server's IO thread.
  void MonitorRequest(const HttpRequest& request) {
    if (request.GetURL().GetPath() != kOsddPath) {
      return;
    }
    base::AutoLock auto_lock(lock_);
    auto cookie_it = request.headers.find("Cookie");
    osdd_cookie_headers_.push_back(
        cookie_it == request.headers.end() ? std::string() : cookie_it->second);
  }

  mutable base::Lock lock_;
  std::string osdd_url_ GUARDED_BY(lock_);
  std::vector<std::string> osdd_cookie_headers_ GUARDED_BY(lock_);
  // Declared last so the server IO thread stops before members accessed by
  // callbacks are destroyed.
  net::EmbeddedTestServer https_server_;
};

// Verifies that same-origin OSDD fetches include cookies (some sites require
// authentication to serve their OSDD).
IN_PROC_BROWSER_TEST_F(SearchEngineTabHelperOsddFetchBrowserTest,
                       SameOriginFetchIncludesCookies) {
  Profile* profile = browser()->GetProfile();
  TemplateURLService* url_service =
      TemplateURLServiceFactory::GetForProfile(profile);
  ASSERT_TRUE(url_service);
  EXPECT_TRUE(VerifyTemplateURLServiceLoad(url_service));

  const GURL page_url = https_server().GetURL("a.test", "/");
  SetOsddUrl(https_server().GetURL("a.test", kOsddPath));
  ASSERT_TRUE(
      content::SetCookie(profile, page_url, "user=1; SameSite=None; Secure"));

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), page_url));
  WaitForOsddFetch(profile);

  ASSERT_EQ(1u, GetOsddCookieHeaders().size());
  EXPECT_EQ("user=1", GetOsddCookieHeaders()[0]);
  EXPECT_THAT(content::GetCookies(profile, page_url),
              testing::HasSubstr("osdd-response-cookie=1"));
}

// Verifies that cross-origin OSDD fetches (including same-site, cross-origin
// fetches not affected by third-party cookie blocking) neither send cookies nor
// persist Set-Cookie headers from the response.
IN_PROC_BROWSER_TEST_F(SearchEngineTabHelperOsddFetchBrowserTest,
                       CrossOriginFetchOmitsCookies) {
  Profile* profile = browser()->GetProfile();
  TemplateURLService* url_service =
      TemplateURLServiceFactory::GetForProfile(profile);
  ASSERT_TRUE(url_service);
  EXPECT_TRUE(VerifyTemplateURLServiceLoad(url_service));

  const GURL page_url = https_server().GetURL("a.test", "/");
  const GURL cross_origin_url = https_server().GetURL("sub.a.test", "/");
  SetOsddUrl(https_server().GetURL("sub.a.test", kOsddPath));
  ASSERT_TRUE(content::SetCookie(profile, cross_origin_url,
                                 "victim=1; SameSite=None; Secure"));

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), page_url));
  WaitForOsddFetch(profile);

  for (const std::string& cookie_header : GetOsddCookieHeaders()) {
    EXPECT_EQ(std::string(), cookie_header);
  }
  EXPECT_EQ("victim=1", content::GetCookies(profile, cross_origin_url));
}

// Verifies that a same-origin OSDD fetch redirected to a cross-origin URL
// (including same-site, cross-origin) neither sends cookies nor persists
// Set-Cookie headers from the response.
IN_PROC_BROWSER_TEST_F(SearchEngineTabHelperOsddFetchBrowserTest,
                       CrossOriginRedirectOmitsCookies) {
  Profile* profile = browser()->GetProfile();
  TemplateURLService* url_service =
      TemplateURLServiceFactory::GetForProfile(profile);
  ASSERT_TRUE(url_service);
  EXPECT_TRUE(VerifyTemplateURLServiceLoad(url_service));

  const GURL page_url = https_server().GetURL("a.test", "/");
  const GURL cross_origin_url = https_server().GetURL("sub.a.test", "/");
  SetOsddUrl(https_server().GetURL("a.test", kOsddRedirectPath));
  ASSERT_TRUE(
      content::SetCookie(profile, page_url, "user=1; SameSite=None; Secure"));
  ASSERT_TRUE(content::SetCookie(profile, cross_origin_url,
                                 "victim=1; SameSite=None; Secure"));

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), page_url));
  WaitForOsddFetch(profile);

  for (const std::string& cookie_header : GetOsddCookieHeaders()) {
    EXPECT_EQ(std::string(), cookie_header);
  }
  EXPECT_EQ("victim=1", content::GetCookies(profile, cross_origin_url));
}

class SearchEngineTabHelperOsddSecurityBrowserTest
    : public InProcessBrowserTest {
 public:
  SearchEngineTabHelperOsddSecurityBrowserTest() {
    feature_list_.InitWithFeaturesAndParameters(
        content::GetDefaultEnabledBackForwardCacheFeaturesForTesting(),
        content::GetDefaultDisabledBackForwardCacheFeaturesForTesting());
  }

  ~SearchEngineTabHelperOsddSecurityBrowserTest() override = default;

  void SetUpOnMainThread() override {
    host_resolver()->AddRule("*", "127.0.0.1");
    embedded_test_server()->RegisterRequestHandler(base::BindRepeating(
        &SearchEngineTabHelperOsddSecurityBrowserTest::HandleSecurityRequest,
        base::Unretained(this)));
    ASSERT_TRUE(embedded_test_server()->Start());

    TemplateURLService* url_service =
        TemplateURLServiceFactory::GetForProfile(browser()->GetProfile());
    ASSERT_TRUE(url_service);
    ASSERT_TRUE(VerifyTemplateURLServiceLoad(url_service));
  }

  content::WebContents* GetWebContents() {
    return browser()->tab_strip_model()->GetActiveWebContents();
  }

  TemplateURLFetcher* GetUrlFetcher() {
    return TemplateURLFetcherFactory::GetForProfile(browser()->GetProfile());
  }

  using OsddHandlerRemote =
      mojo::Remote<chrome::mojom::OpenSearchDescriptionDocumentHandler>;

  OsddHandlerRemote BindFor(content::RenderFrameHost* rfh) {
    OsddHandlerRemote remote;
    SearchEngineTabHelper::BindOpenSearchDescriptionDocumentHandler(
        rfh, remote.BindNewPipeAndPassReceiver());
    return remote;
  }

  void SendOsdd(OsddHandlerRemote& remote,
                const GURL& page_url,
                const GURL& osdd_url) {
    remote->PageHasOpenSearchDescriptionDocument(page_url, osdd_url);
    remote.FlushForTesting();
  }

  void ExpectBindRejected(content::RenderFrameHost* rfh) {
    mojo::test::BadMessageObserver bad_message_observer;
    OsddHandlerRemote remote = BindFor(rfh);
    remote.FlushForTesting();
    EXPECT_FALSE(remote.is_connected());
    EXPECT_FALSE(bad_message_observer.got_bad_message());
  }

 private:
  std::unique_ptr<HttpResponse> HandleSecurityRequest(
      const HttpRequest& request) {
    const GURL url = request.GetURL();
    if (base::StartsWith(url.GetPath(), "/hung/")) {
      return std::make_unique<net::test_server::HungResponse>();
    }
    if (url.GetPath() == "/") {
      if (url.GetQuery() == "error=1") {
        // Closing the connection without headers deterministically produces a
        // network error page (`ERR_EMPTY_RESPONSE`) on a root-path URL.
        return std::make_unique<net::test_server::RawHttpResponse>("", "");
      }
      auto response = std::make_unique<BasicHttpResponse>();
      response->set_code(net::HTTP_OK);
      response->set_content_type("text/html");
      response->set_content("<html><body></body></html>");
      return response;
    }
    return nullptr;
  }

  base::test::ScopedFeatureList feature_list_;
};

// Verifies BFCache lifecycle handling: a cached document's existing pipe cannot
// fetch for the new primary page, new binds while cached are rejected, neither
// evicts BFCache or reports a bad message, and the existing pipe works again
// after BFCache restore.
IN_PROC_BROWSER_TEST_F(SearchEngineTabHelperOsddSecurityBrowserTest,
                       BackForwardCacheLifecycle) {
  if (!content::BackForwardCache::IsBackForwardCacheFeatureEnabled()) {
    GTEST_SKIP();
  }

  const GURL url_a = embedded_test_server()->GetURL("a.test", "/");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url_a));
  content::RenderFrameHostWrapper rfh_a(
      GetWebContents()->GetPrimaryMainFrame());
  OsddHandlerRemote remote_a = BindFor(rfh_a.get());
  ASSERT_TRUE(remote_a.is_connected());

  const GURL url_b = embedded_test_server()->GetURL("b.test", "/");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url_b));
  ASSERT_FALSE(rfh_a.IsDestroyed());
  ASSERT_EQ(rfh_a->GetLifecycleState(),
            content::RenderFrameHost::LifecycleState::kInBackForwardCache);

  // Pre-existing pipe on cached frame must be ignored without evicting BFCache.
  {
    mojo::test::BadMessageObserver bad_message_observer;
    SendOsdd(remote_a, url_b,
             embedded_test_server()->GetURL("b.test", "/hung/csrf"));
    EXPECT_EQ(0, GetUrlFetcher()->requests_count());
    EXPECT_FALSE(bad_message_observer.got_bad_message());
  }
  // Binding a new pipe while cached must also be rejected without eviction.
  ExpectBindRejected(rfh_a.get());
  ASSERT_FALSE(rfh_a.IsDestroyed());
  EXPECT_EQ(rfh_a->GetLifecycleState(),
            content::RenderFrameHost::LifecycleState::kInBackForwardCache);

  // Positive control: the active primary main frame can schedule a fetch.
  OsddHandlerRemote remote_b = BindFor(GetWebContents()->GetPrimaryMainFrame());
  SendOsdd(remote_b, url_b,
           embedded_test_server()->GetURL("b.test", "/hung/legit"));
  EXPECT_EQ(1, GetUrlFetcher()->requests_count());

  // After restoring from BFCache, the original pipe works in its own context.
  GetWebContents()->GetController().GoBack();
  ASSERT_TRUE(content::WaitForLoadStop(GetWebContents()));
  ASSERT_EQ(GetWebContents()->GetPrimaryMainFrame(), rfh_a.get());
  ASSERT_TRUE(rfh_a->IsActive());

  SendOsdd(remote_a, url_a,
           embedded_test_server()->GetURL("a.test", "/hung/restored"));
  EXPECT_EQ(2, GetUrlFetcher()->requests_count());
}

// Verifies that a pending-deletion frame's existing pipe cannot fetch for the
// new primary page and new binds while pending deletion are rejected.
IN_PROC_BROWSER_TEST_F(SearchEngineTabHelperOsddSecurityBrowserTest,
                       PendingDeletion) {
  content::DisableBackForwardCacheForTesting(
      GetWebContents(), content::BackForwardCache::TEST_REQUIRES_NO_CACHING);

  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("a.test", "/")));
  content::RenderFrameHostWrapper rfh_a(
      GetWebContents()->GetPrimaryMainFrame());
  content::LeaveInPendingDeletionState(rfh_a.get());
  OsddHandlerRemote remote_a = BindFor(rfh_a.get());
  ASSERT_TRUE(remote_a.is_connected());

  const GURL url_b = embedded_test_server()->GetURL("b.test", "/");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url_b));
  ASSERT_FALSE(rfh_a.IsDestroyed());
  ASSERT_EQ(rfh_a->GetLifecycleState(),
            content::RenderFrameHost::LifecycleState::kPendingDeletion);
  ASSERT_FALSE(rfh_a->IsActive());

  {
    mojo::test::BadMessageObserver bad_message_observer;
    SendOsdd(remote_a, url_b,
             embedded_test_server()->GetURL("b.test", "/hung/csrf"));
    EXPECT_EQ(0, GetUrlFetcher()->requests_count());
    EXPECT_FALSE(bad_message_observer.got_bad_message());
  }
  ExpectBindRejected(rfh_a.get());

  // Positive control.
  OsddHandlerRemote remote_b = BindFor(GetWebContents()->GetPrimaryMainFrame());
  SendOsdd(remote_b, url_b,
           embedded_test_server()->GetURL("b.test", "/hung/legit"));
  EXPECT_EQ(1, GetUrlFetcher()->requests_count());
}

// Verifies that destroying a document tears down its `DocumentService` and
// closes the Mojo pipe.
IN_PROC_BROWSER_TEST_F(SearchEngineTabHelperOsddSecurityBrowserTest,
                       DocumentDestructionClosesPipe) {
  content::DisableBackForwardCacheForTesting(
      GetWebContents(), content::BackForwardCache::TEST_REQUIRES_NO_CACHING);

  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("a.test", "/")));
  content::RenderFrameHostWrapper rfh_a(
      GetWebContents()->GetPrimaryMainFrame());
  OsddHandlerRemote remote_a = BindFor(rfh_a.get());
  ASSERT_TRUE(remote_a.is_connected());

  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("b.test", "/")));
  ASSERT_TRUE(base::test::RunUntil([&] { return rfh_a.IsDestroyed(); }));

  remote_a.FlushForTesting();
  EXPECT_FALSE(remote_a.is_connected());
}

// Verifies that error documents cannot bind
// `OpenSearchDescriptionDocumentHandler`.
IN_PROC_BROWSER_TEST_F(SearchEngineTabHelperOsddSecurityBrowserTest,
                       ErrorDocumentBindingIsRejected) {
  const GURL error_url =
      embedded_test_server()->GetURL("err.test", "/?error=1");
  EXPECT_FALSE(content::NavigateToURL(GetWebContents(), error_url));
  content::RenderFrameHost* error_rfh = GetWebContents()->GetPrimaryMainFrame();
  ASSERT_TRUE(error_rfh->IsErrorDocument());
  ASSERT_EQ(error_url, GetWebContents()->GetLastCommittedURL());

  ExpectBindRejected(error_rfh);
}

class SearchEngineTabHelperSameRfhBrowserTest
    : public SearchEngineTabHelperOsddSecurityBrowserTest {
 public:
  SearchEngineTabHelperSameRfhBrowserTest() {
    same_rfh_feature_list_.InitAndDisableFeature(features::kRenderDocument);
  }
  ~SearchEngineTabHelperSameRfhBrowserTest() override = default;

 private:
  base::test::ScopedFeatureList same_rfh_feature_list_;
};

// Verifies that when a cross-document navigation reuses the same
// `RenderFrameHost`, `DocumentService` still closes the previous document's
// pipe.
IN_PROC_BROWSER_TEST_F(SearchEngineTabHelperSameRfhBrowserTest,
                       SameRenderFrameHostCrossDocumentNavigationClosesPipe) {
  content::DisableBackForwardCacheForTesting(
      GetWebContents(), content::BackForwardCache::TEST_REQUIRES_NO_CACHING);

  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("a.test", "/")));
  const content::GlobalRenderFrameHostId first_rfh_id =
      GetWebContents()->GetPrimaryMainFrame()->GetGlobalId();
  OsddHandlerRemote remote_first =
      BindFor(GetWebContents()->GetPrimaryMainFrame());
  ASSERT_TRUE(remote_first.is_connected());

  const GURL second_url =
      embedded_test_server()->GetURL("a.test", "/?second=1");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), second_url));
  ASSERT_EQ(first_rfh_id,
            GetWebContents()->GetPrimaryMainFrame()->GetGlobalId());

  remote_first.FlushForTesting();
  EXPECT_FALSE(remote_first.is_connected());

  // Positive control for the newly committed document on the reused RFH.
  OsddHandlerRemote remote_second =
      BindFor(GetWebContents()->GetPrimaryMainFrame());
  SendOsdd(remote_second, second_url,
           embedded_test_server()->GetURL("a.test", "/hung/legit"));
  EXPECT_EQ(1, GetUrlFetcher()->requests_count());
}

class TestSearchEngineTabHelper : public SearchEngineTabHelper {
 public:
  TestSearchEngineTabHelper(tabs::TabInterface& tab,
                            content::WebContents* web_contents)
      : SearchEngineTabHelper(tab, web_contents) {}
  ~TestSearchEngineTabHelper() override = default;

  std::u16string GenerateKeywordFromNavigationEntry(
      content::NavigationEntry* entry) override {
    std::u16string keyword =
        SearchEngineTabHelper::GenerateKeywordFromNavigationEntry(entry);
    if (!keyword.empty()) {
      return keyword;
    }

    const std::u16string kTestKeyword(u"TestKeyword");
    return kTestKeyword;
  }
};

class SearchEngineTabHelperPrerenderingBrowserTest
    : public InProcessBrowserTest,
      public testing::WithParamInterface<std::string> {
 public:
  SearchEngineTabHelperPrerenderingBrowserTest()
      : osdd_seeding_path_("/"),
        osdd_path_("/osdd/keyword.xml"),
        prerender_helper_(base::BindRepeating(
            &SearchEngineTabHelperPrerenderingBrowserTest::GetWebContents,
            base::Unretained(this))) {}
  ~SearchEngineTabHelperPrerenderingBrowserTest() override = default;

  void SetUp() override {
    prerender_helper_.RegisterServerRequestMonitor(embedded_test_server());
    InProcessBrowserTest::SetUp();
  }

  void SetUpOnMainThread() override {
    // Note that the URL's path length should not be larger than 1.
    // See SearchEngineTabHelper::GenerateKeywordFromNavigationEntry().
    embedded_test_server()->RegisterRequestHandler(
        base::BindRepeating(&HandleRequest, osdd_seeding_path_, osdd_path_));
    ASSERT_TRUE(test_server_handle_ =
                    embedded_test_server()->StartAndReturnHandle());
  }

  content::WebContents* GetWebContents() {
    return browser()->tab_strip_model()->GetActiveWebContents();
  }

  content::test::PrerenderTestHelper* prerender_helper() {
    return &prerender_helper_;
  }

  const std::string& osdd_seeding_path() { return osdd_seeding_path_; }
  const std::string& osdd_path() { return osdd_path_; }

  // Adds a tab with TestSearchEngineTabHelper which is a customized
  // SearchEngineTabHelper.
  void GetNewTabWithTestSearchEngineTabHelper() {
    content::WebContents* preexisting_tab =
        browser()->tab_strip_model()->GetActiveWebContents();
    std::unique_ptr<content::WebContents> owned_web_contents =
        content::WebContents::Create(
            content::WebContents::CreateParams(browser()->GetProfile()));
    ASSERT_TRUE(owned_web_contents.get());

    ui::UserDataFactory::ScopedOverride scoped_override =
        tabs::TabFeatures::GetUserDataFactoryForTesting().AddOverrideForTesting(
            base::BindRepeating([](tabs::TabInterface& tab) {
              return std::make_unique<TestSearchEngineTabHelper>(
                  tab, tab.GetContents());
            }));
    ASSERT_FALSE(owned_web_contents.get()->IsLoading());
    browser()->tab_strip_model()->AppendWebContents(
        std::move(owned_web_contents), true);
    if (preexisting_tab) {
      browser()->tab_strip_model()->CloseWebContentsAt(
          0, TabCloseTypes::CLOSE_NONE);
    }
  }

 protected:
  const std::string& GetTargetHint() { return GetParam(); }

 private:
  const std::string osdd_seeding_path_;
  const std::string osdd_path_;
  content::test::PrerenderTestHelper prerender_helper_;
  net::test_server::EmbeddedTestServerHandle test_server_handle_;
};

INSTANTIATE_TEST_SUITE_P(All,
                         SearchEngineTabHelperPrerenderingBrowserTest,
                         testing::Values("_self", "_blank"),
                         [](const testing::TestParamInfo<std::string>& info) {
                           return info.param;
                         });

IN_PROC_BROWSER_TEST_P(SearchEngineTabHelperPrerenderingBrowserTest,
                       GenerateKeywordInPrerendering) {
  GetNewTabWithTestSearchEngineTabHelper();
  TemplateURLService* url_service =
      TemplateURLServiceFactory::GetForProfile(browser()->GetProfile());
  ASSERT_TRUE(url_service);
  EXPECT_TRUE(VerifyTemplateURLServiceLoad(url_service));
  TemplateURLService::TemplateURLVector template_urls =
      url_service->GetTemplateURLs();

  GURL url = embedded_test_server()->GetURL("/empty.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  // Loads a page in the prerender.
  auto prerender_url = embedded_test_server()->GetURL("/form_search.html");
  content::PrerenderHostId host_id = prerender_helper()->AddPrerender(
      prerender_url, /*eagerness=*/std::nullopt, GetTargetHint());
  auto* prerender_web_contents =
      content::test::PrerenderTestHelper::GetPrerenderWebContents(host_id);
  content::test::PrerenderHostObserver host_observer(*prerender_web_contents,
                                                     host_id);
  content::RenderFrameHost* render_frame_host =
      content::test::PrerenderTestHelper::GetPrerenderedMainFrameHost(
          *prerender_web_contents, host_id);
  EXPECT_EQ(base::Value(),
            content::EvalJs(render_frame_host, "submit_form();"));
  // Since navigation from a prerendering page is disallowed, prerendering is
  // canceled.
  host_observer.WaitForDestroyed();
  // TemplateURLVector's not changed with the prerendering.
  EXPECT_EQ(template_urls, url_service->GetTemplateURLs());

  // Navigates the primary page to the URL.
  prerender_helper()->NavigatePrimaryPage(prerender_url);
  // Makes sure that the page is not from the prerendering.
  EXPECT_FALSE(host_observer.was_activated());
  // Submits a search query.
  content::TestNavigationObserver observer(GetWebContents());
  EXPECT_EQ(base::Value(),
            content::EvalJs(GetWebContents()->GetPrimaryMainFrame(),
                            "submit_form();"));
  observer.Wait();

  // A new template url is added on the primary page.
  EXPECT_NE(template_urls, url_service->GetTemplateURLs());
}

IN_PROC_BROWSER_TEST_P(SearchEngineTabHelperPrerenderingBrowserTest,
                       DeferOSDDRegistrationInPrerendering) {
  // Navigate to a prerendering initiator page.
  GURL url = embedded_test_server()->GetURL("/empty.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  // Prerender a page that contains a opensearch descriptor.
  auto prerender_url = embedded_test_server()->GetURL(osdd_seeding_path());
  content::PrerenderHostId host_id = prerender_helper()->AddPrerender(
      prerender_url, /*eagerness=*/std::nullopt, GetTargetHint());
  auto* prerender_web_contents =
      content::test::PrerenderTestHelper::GetPrerenderWebContents(host_id);
  content::test::PrerenderHostObserver host_observer(*prerender_web_contents,
                                                     host_id);

  // No request for the osdd url was made.
  // Note: We may want to wait a certain event here to ensure there are no
  // registrations under goting. Otherwise, this may pass even if the request
  // isn't deferred.
  auto osdd_url = embedded_test_server()->GetURL(osdd_path());
  EXPECT_EQ(0, prerender_helper()->GetRequestCount(osdd_url));

  // Direct binding on a prerendering frame must be rejected without cancelling
  // prerendering.
  {
    mojo::test::BadMessageObserver bad_message_observer;
    mojo::Remote<chrome::mojom::OpenSearchDescriptionDocumentHandler> remote;
    SearchEngineTabHelper::BindOpenSearchDescriptionDocumentHandler(
        content::test::PrerenderTestHelper::GetPrerenderedMainFrameHost(
            *prerender_web_contents, host_id),
        remote.BindNewPipeAndPassReceiver());
    remote.FlushForTesting();
    EXPECT_FALSE(remote.is_connected());
    EXPECT_FALSE(bad_message_observer.got_bad_message());
  }

  // Activate the prerendered page.
  if (GetTargetHint() == "_blank") {
    content::test::PrerenderTestHelper::OpenNewWindowWithoutOpener(
        *GetWebContents(), prerender_url);
  } else {
    prerender_helper()->NavigatePrimaryPage(prerender_url);
  }
  host_observer.WaitForActivation();
  // Makes sure that the page is from the prerendering.
  EXPECT_TRUE(host_observer.was_activated());

  // A request for the osdd url was made after the activation.
  prerender_helper()->WaitForRequest(osdd_url, 1);
}

// Verifies that a prerender activation won't affect the keyword generation
// logic.
IN_PROC_BROWSER_TEST_F(SearchEngineTabHelperPrerenderingBrowserTest,
                       GenerateKeywordAfterPrerenderActivation) {
  GetNewTabWithTestSearchEngineTabHelper();
  TemplateURLService* url_service =
      TemplateURLServiceFactory::GetForProfile(browser()->GetProfile());
  ASSERT_TRUE(url_service);
  EXPECT_TRUE(VerifyTemplateURLServiceLoad(url_service));
  TemplateURLService::TemplateURLVector template_urls =
      url_service->GetTemplateURLs();

  GURL url = embedded_test_server()->GetURL("/empty.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  // Trigger prerender with form submission, and the query parameters are the
  // results of the form data. The case is constructed in a way to make the form
  // identified as searchable.
  GURL prerender_url =
      embedded_test_server()->GetURL("/simple.html?hl=en&q=test");
  content::TestActivationManager activation_manager(GetWebContents(),
                                                    prerender_url);
  prerender_helper()->AddPrerendersAsync(
      {prerender_url},
      /*eagerness=*/std::nullopt,
      /*no_vary_search_hint=*/std::nullopt,
      /*target_hint=*/std::string(),
      /*ruleset_tag=*/std::nullopt,
      /*world_id=*/content::ISOLATED_WORLD_ID_GLOBAL,
      /*form_submission=*/true);
  content::test::PrerenderTestHelper::WaitForPrerenderLoadCompletion(
      *GetWebContents(), prerender_url);

  // The form submission script is constructed in a way to be identified as
  // searchable by the heuristic logic in `blink::WebSearchableFormData`. In
  // this way, the template url is searchable and will be added on the primary
  // page after prerender activation.
  ASSERT_TRUE(content::ExecJs(GetWebContents()->GetPrimaryMainFrame(),
                              content::JsReplace(R"(
    const form = document.createElement('form');
    form.action = $1;
    const htmlString = `
        <input type="hidden" name="hl" value="en">
        <input type="text" name="q" value="test">
        <input type="submit" name="btnM" value="Mock Search">
    `;
    form.insertAdjacentHTML('beforeend', htmlString);
    document.body.appendChild(form);
    form.submit();
    )",
                                                 prerender_url)));
  activation_manager.WaitForNavigationFinished();
  EXPECT_TRUE(activation_manager.was_activated());

  // A new template url is added on the primary page.
  std::string target_template_url_string =
      embedded_test_server()
          ->GetURL("/simple.html?hl=en&q={searchTerms}&btnM=Mock+Search")
          .spec();
  bool target_template_url_exists = std::ranges::any_of(
      url_service->GetTemplateURLs(),
      [&target_template_url_string](const TemplateURL* t_url) {
        return t_url && t_url->url() == target_template_url_string;
      });
  EXPECT_NE(template_urls, url_service->GetTemplateURLs());
  EXPECT_TRUE(target_template_url_exists);
}
