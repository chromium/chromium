// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <algorithm>
#include <array>
#include <memory>
#include <optional>
#include <vector>

#include "base/command_line.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/run_loop.h"
#include "base/strings/escape.h"
#include "base/strings/string_util.h"
#include "base/strings/stringprintf.h"
#include "base/strings/utf_string_conversions.h"
#include "base/synchronization/lock.h"
#include "base/task/bind_post_task.h"
#include "base/test/bind.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/thread_annotations.h"
#include "base/types/optional_ref.h"
#include "base/values.h"
#include "build/build_config.h"
#include "content/browser/browsing_data/browsing_data_browsertest_utils.h"
#include "content/browser/browsing_data/browsing_data_filter_builder_impl.h"
#include "content/browser/browsing_data/storage_bucket_clear_site_data_tester.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/browser_task_traits.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/browsing_data_remover.h"
#include "content/public/browser/content_browser_client.h"
#include "content/public/browser/navigation_throttle.h"
#include "content/public/browser/navigation_throttle_registry.h"
#include "content/public/browser/network_service_util.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/site_isolation_policy.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/browser/storage_partition_config.h"
#include "content/public/browser/storage_usage_info.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/url_constants.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/content_browser_test.h"
#include "content/public/test/content_browser_test_content_browser_client.h"
#include "content/public/test/content_browser_test_utils.h"
#include "content/public/test/mock_browsing_data_remover_delegate.h"
#include "content/public/test/test_navigation_observer.h"
#include "content/public/test/test_navigation_throttle.h"
#include "content/public/test/test_navigation_throttle_inserter.h"
#include "content/public/test/test_utils.h"
#include "content/shell/browser/shell.h"
#include "net/base/features.h"
#include "net/base/net_errors.h"
#include "net/base/schemeful_site.h"
#include "net/base/url_util.h"
#include "net/cookies/cookie_access_result.h"
#include "net/cookies/cookie_partition_key.h"
#include "net/cookies/cookie_partition_key_collection.h"
#include "net/cookies/cookie_store.h"
#include "net/dns/mock_host_resolver.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"
#include "services/network/public/cpp/features.h"
#include "storage/browser/quota/quota_settings.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/features_generated.h"
#include "third_party/blink/public/common/storage_key/storage_key.h"
#include "third_party/blink/public/mojom/storage_key/ancestor_chain_bit.mojom.h"
#include "url/origin.h"
#include "url/url_constants.h"

using testing::_;

namespace content {

namespace {

// Adds a key=value pair to the url's query.
void AddQuery(GURL* url, const std::string& key, const std::string& value) {
  *url = GURL(url->spec() + (url->has_query() ? "&" : "?") + key + "=" +
              base::EscapeQueryParamValue(value, false));
}

// A helper function to synchronize with JS side of the tests. JS can append
// information to the loaded website's title and C++ will wait until that
// happens.
void WaitForTitle(const Shell* shell, const char* expected_title) {
  std::u16string expected_title_16 = base::ASCIIToUTF16(expected_title);
  TitleWatcher title_watcher(shell->web_contents(), expected_title_16);
  ASSERT_EQ(expected_title_16, title_watcher.WaitAndGetTitle());
}

// A value of the Clear-Site-Data header that requests cookie deletion. Reused
// in tests that need a valid header but do not depend on its value.
static const char* kClearCookiesHeader = "\"cookies\"";

// Adds a throttle to `registry` that returns `result` from
// WillProcessResponse(), i.e. after the Clear-Site-Data header of the final
// response has been handled.
void AddWillProcessResponseThrottle(
    NavigationThrottle::ThrottleCheckResult result,
    NavigationThrottleRegistry& registry) {
  auto throttle = std::make_unique<TestNavigationThrottle>(registry);
  throttle->SetResponse(TestNavigationThrottle::WILL_PROCESS_RESPONSE,
                        TestNavigationThrottle::SYNCHRONOUS, result);
  registry.AddThrottle(std::move(throttle));
}

// An `HttpResponse` that withholds sending the response until the closure
// passed to `on_request_received` is invoked.
class DeferredBasicHttpResponse : public net::test_server::BasicHttpResponse {
 public:
  explicit DeferredBasicHttpResponse(
      base::OnceCallback<void(base::OnceClosure)> on_request_received)
      : on_request_received_(std::move(on_request_received)) {}

  void SendResponse(
      base::WeakPtr<net::test_server::HttpResponseDelegate> delegate) override {
    base::OnceClosure send_now = base::BindPostTaskToCurrentDefault(
        base::BindOnce(&DeferredBasicHttpResponse::SendResponseNow,
                       weak_factory_.GetWeakPtr(), std::move(delegate)));
    std::move(on_request_received_).Run(std::move(send_now));
  }

 private:
  void SendResponseNow(
      base::WeakPtr<net::test_server::HttpResponseDelegate> delegate) {
    if (delegate) {
      net::test_server::BasicHttpResponse::SendResponse(std::move(delegate));
    }
  }

  base::OnceCallback<void(base::OnceClosure)> on_request_received_;
  base::WeakPtrFactory<DeferredBasicHttpResponse> weak_factory_{this};
};

// A helper class to observe BrowsingDataRemover deletion tasks coming from
// ClearSiteData.
class TestBrowsingDataRemoverDelegate : public MockBrowsingDataRemoverDelegate {
 public:
  TestBrowsingDataRemoverDelegate() = default;
  // Sets a test expectation that a Clear-Site-Data header call from |origin|
  // (under |top_level_site|) instructing to delete |cookies|, |storage|, and
  // |cache|, will schedule the corresponding BrowsingDataRemover deletion
  // tasks.
  //
  // When `override_partition_key_cross_site` is true, it indicates that the
  // expected value of the ancestor chain bit does not align with boolean value
  // that comes from comparing the origin and the top_level_site and the value
  // should indicate cross-site. This can occur on redirects as well as A->B->A
  // cases where the top_level_site is the same as the origin but are cross-site
  // because of the B in the chain.

  void ExpectClearSiteDataCall(
      const StoragePartitionConfig& storage_partition_config,
      const url::Origin& origin,
      const net::SchemefulSite& top_level_site,
      bool cookies,
      bool storage,
      bool cache,
      bool override_partition_key_cross_site = false) {
    const uint64_t kOriginTypeMask =
        BrowsingDataRemover::ORIGIN_TYPE_UNPROTECTED_WEB |
        BrowsingDataRemover::ORIGIN_TYPE_PROTECTED_WEB;
    bool partition_key_cross_site =
        override_partition_key_cross_site ||
        net::SchemefulSite(origin) != top_level_site;

    if (cookies) {
      uint64_t data_type_mask =
          BrowsingDataRemover::DATA_TYPE_COOKIES |
          BrowsingDataRemover::DATA_TYPE_AVOID_CLOSING_CONNECTIONS |
          BrowsingDataRemover::DATA_TYPE_DEVICE_BOUND_SESSIONS;
      net::CookiePartitionKey::AncestorChainBit ancestor_chain_bit =
          net::CookiePartitionKey::BoolToAncestorChainBit(
              partition_key_cross_site);
      BrowsingDataFilterBuilderImpl filter_builder(
          BrowsingDataFilterBuilder::Mode::kDelete);
      filter_builder.AddRegisterableDomain(origin.host());
      filter_builder.SetStoragePartitionConfig(storage_partition_config);
      filter_builder.SetCookiePartitionKeyCollection(
          net::CookiePartitionKeyCollection(
              net::CookiePartitionKey::FromStorageKeyComponents(
                  top_level_site, ancestor_chain_bit, /*nonce=*/std::nullopt)));

      ExpectCall(base::Time(), base::Time::Max(), data_type_mask,
                 kOriginTypeMask, &filter_builder);
    }
    if (storage || cache) {
      uint64_t data_type_mask =
          (storage ? BrowsingDataRemover::DATA_TYPE_DOM_STORAGE |
                         BrowsingDataRemover::DATA_TYPE_PRIVACY_SANDBOX |
                         BrowsingDataRemover::DATA_TYPE_DEVICE_BOUND_SESSIONS |
                         BrowsingDataRemover::
                             DATA_TYPE_DECLARATIVE_PERFORMANCE_OBSERVER
                   : 0) |
          (cache ? BrowsingDataRemover::DATA_TYPE_CACHE |
                       BrowsingDataRemover::DATA_TYPE_LOGICAL_CLEAR |
                       BrowsingDataRemover::DATA_TYPE_AVOID_CLOSING_CONNECTIONS
                 : 0);
      data_type_mask &=
          ~BrowsingDataRemover::DATA_TYPE_PRIVACY_SANDBOX_INTERNAL;
      data_type_mask &=
          ~BrowsingDataRemover::DATA_TYPE_INTEREST_GROUPS_USER_CLEAR;

      BrowsingDataFilterBuilderImpl filter_builder(
          BrowsingDataFilterBuilder::Mode::kDelete);
      filter_builder.AddOrigin(origin);
      filter_builder.SetStoragePartitionConfig(storage_partition_config);
      filter_builder.SetStorageKey(blink::StorageKey::Create(
          origin, top_level_site,
          partition_key_cross_site
              ? blink::mojom::AncestorChainBit::kCrossSite
              : blink::mojom::AncestorChainBit::kSameSite));

      ExpectCall(base::Time(), base::Time::Max(), data_type_mask,
                 kOriginTypeMask, &filter_builder);
    }
  }

  // A shortcut for the above method, but with only cookies deleted, and
  // |origin|'s site is used as |top_level_site| if omitted. This is useful for
  // most tests that use |kClearCookiesHeader|.
  //
  // When `override_partition_key_cross_site` is true, it indicates that the
  // expected value of the ancestor chain bit does not align with boolean value
  // that comes from comparing the origin and the top_level_site and the value
  // should indicate cross-site. This can occur on redirects as well as A->B->A
  // cases where the top_level_site is the same as the origin but are cross-site
  // because of the B in the chain.
  void ExpectClearSiteDataCookiesCall(
      const StoragePartitionConfig& storage_partition_config,
      const url::Origin& origin,
      bool override_partition_key_cross_site = false,
      base::optional_ref<const net::SchemefulSite> top_level_site =
          base::optional_ref<const net::SchemefulSite>()) {
    ExpectClearSiteDataCall(storage_partition_config, origin,
                            top_level_site.has_value()
                                ? top_level_site.value()
                                : net::SchemefulSite(origin),
                            /*cookies=*/true,
                            /*storage=*/false,
                            /*cache=*/false, override_partition_key_cross_site);
  }
};

}  // namespace

class ClearSiteDataHandlerBrowserTest : public ContentBrowserTest {
 public:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    browsing_data_browsertest_utils::SetIgnoreCertificateErrors(command_line);
  }

  void SetUpOnMainThread() override {
    ContentBrowserTest::SetUpOnMainThread();

    browser_context()->GetBrowsingDataRemover()->SetEmbedderDelegate(
        &embedder_delegate_);

    // Set up HTTP and HTTPS test servers that handle all hosts.
    host_resolver()->AddRule("*", "127.0.0.1");

    if (IsOutOfProcessNetworkService())
      browsing_data_browsertest_utils::SetUpMockCertVerifier(net::OK);

    embedded_test_server()->RegisterRequestHandler(
        base::BindRepeating(&ClearSiteDataHandlerBrowserTest::HandleRequest,
                            base::Unretained(this)));
    ASSERT_TRUE(embedded_test_server()->Start());

    // Set up HTTPS server.
    https_server_ = std::make_unique<net::EmbeddedTestServer>(
        net::test_server::EmbeddedTestServer::TYPE_HTTPS);
    https_server_->SetSSLConfig(net::EmbeddedTestServer::CERT_OK);
    https_server_->RegisterRequestHandler(
        base::BindRepeating(&ClearSiteDataHandlerBrowserTest::HandleRequest,
                            base::Unretained(this)));
    ASSERT_TRUE(https_server_->Start());
  }

  BrowserContext* browser_context() {
    return shell()->web_contents()->GetBrowserContext();
  }

  StoragePartition* storage_partition() {
    return browser_context()->GetDefaultStoragePartition();
  }

  const StoragePartitionConfig& storage_partition_config() {
    return storage_partition()->GetConfig();
  }

  // Adds a cookie for the |url|. Used in the cookie integration tests.
  void AddCookie(const GURL& url,
                 const std::optional<net::CookiePartitionKey>&
                     cookie_partition_key = std::nullopt) {
    DCHECK_CURRENTLY_ON(BrowserThread::UI);
    network::mojom::CookieManager* cookie_manager =
        storage_partition()->GetCookieManagerForBrowserProcess();

    std::string cookie_line = "A=1";
    if (cookie_partition_key) {
      cookie_line += "; Secure; Partitioned";
    }
    std::unique_ptr<net::CanonicalCookie> cookie(
        net::CanonicalCookie::CreateForTesting(
            url, cookie_line, base::Time::Now(), net::CookieSourceType::kOther,
            /*server_time=*/std::nullopt, cookie_partition_key));

    base::RunLoop run_loop;
    cookie_manager->SetCanonicalCookie(
        *cookie, url, net::CookieOptions::MakeAllInclusive(),
        base::BindOnce(&ClearSiteDataHandlerBrowserTest::AddCookieCallback,
                       run_loop.QuitClosure()));
    run_loop.Run();
  }

  // Retrieves the list of all cookies. Used in the cookie integration tests.
  net::CookieList GetCookies() {
    DCHECK_CURRENTLY_ON(BrowserThread::UI);
    network::mojom::CookieManager* cookie_manager =
        storage_partition()->GetCookieManagerForBrowserProcess();
    base::RunLoop run_loop;
    net::CookieList cookie_list;
    cookie_manager->GetAllCookies(
        base::BindOnce(&ClearSiteDataHandlerBrowserTest::GetCookiesCallback,
                       run_loop.QuitClosure(), base::Unretained(&cookie_list)));
    run_loop.Run();
    return cookie_list;
  }

  void CreateCacheEntry(const GURL& url) {
    ASSERT_EQ(net::OK,
              LoadBasicRequest(storage_partition()->GetNetworkContext(), url));
  }

  bool TestCacheEntry(const GURL& url) {
    return LoadBasicRequest(storage_partition()->GetNetworkContext(), url,
                            net::LOAD_ONLY_FROM_CACHE) == net::OK;
  }

  GURL GetURLForHTTPSHost1(const std::string& relative_url) {
    return https_server_->GetURL("origin1.com", relative_url);
  }

  GURL GetURLForHTTPSHost2(const std::string& relative_url) {
    return https_server_->GetURL("origin2.com", relative_url);
  }

  TestBrowsingDataRemoverDelegate* delegate() { return &embedder_delegate_; }

  net::EmbeddedTestServer* https_server() { return https_server_.get(); }

  // Set a Clear-Site-Data header that |HandleRequest| will use for every
  // following request.
  void SetClearSiteDataHeader(const std::string& header) {
    base::AutoLock lock(clear_site_data_header_lock_);
    clear_site_data_header_ = header;
  }

  bool RunScriptAndGetBool(const std::string& script) {
    return EvalJs(shell()->web_contents(), script).ExtractBool();
  }

  // Holds back the response to the next request whose URL has a "defer" query
  // parameter and passes a closure to `callback` that sends the response when
  // run.
  void DeferNextResponse(base::OnceCallback<void(base::OnceClosure)> callback) {
    base::AutoLock lock(deferred_response_lock_);
    defer_next_response_callback_ =
        base::BindPostTaskToCurrentDefault(std::move(callback));
  }

 private:
  // Handles all requests.
  //
  // Supports the following <key>=<value> query parameters in the url:
  // <key>="header"       responds with the header "Clear-Site-Data: <value>"
  // <key>="redirect"     responds with a redirect to the url <value>
  // <key>="html"         responds with a text/html content <value>
  // <key>="file"         responds with the content of file <value>
  // <key>="defer"        holds back the response if `DeferNextResponse()` was
  //                      called before
  //
  // Example: "https://localhost/?header={}&redirect=example.com" will respond
  // with headers
  // Clear-Site-Data: {}
  // Location: example.com
  //
  // Example: "https://localhost/?html=<html><head></head><body></body></html>"
  // will respond with the header
  // Content-Type: text/html
  // and content
  // <html><head></head><body></body></html>
  //
  // Example: "https://localhost/?file=file.html"
  // will respond with the header
  // Content-Type: text/html
  // and content from the file content/test/data/file.html
  std::unique_ptr<net::test_server::HttpResponse> HandleRequest(
      const net::test_server::HttpRequest& request) {
    std::unique_ptr<net::test_server::BasicHttpResponse> response;
    if (std::string defer;
        net::GetValueForKeyInQuery(request.GetURL(), "defer", &defer)) {
      base::AutoLock lock(deferred_response_lock_);
      if (defer_next_response_callback_) {
        response = std::make_unique<DeferredBasicHttpResponse>(
            std::move(defer_next_response_callback_));
      }
    }
    if (!response) {
      response = std::make_unique<net::test_server::BasicHttpResponse>();
    }

    {
      base::AutoLock lock(clear_site_data_header_lock_);
      if (!clear_site_data_header_.empty())
        response->AddCustomHeader("Clear-Site-Data", clear_site_data_header_);
    }

    std::string value;
    if (net::GetValueForKeyInQuery(request.GetURL(), "header", &value))
      response->AddCustomHeader("Clear-Site-Data", value);

    if (net::GetValueForKeyInQuery(request.GetURL(), "redirect", &value)) {
      response->set_code(net::HTTP_FOUND);
      response->AddCustomHeader("Location", value);
    } else {
      response->set_code(net::HTTP_OK);
    }

    if (net::GetValueForKeyInQuery(request.GetURL(), "html", &value)) {
      response->set_content_type("text/html");
      response->set_content(value);

      // The "html" parameter is telling the server what to serve, and the XSS
      // auditor will complain if its |value| contains JS code. Disable that
      // protection.
      response->AddCustomHeader("X-XSS-Protection", "0");
    }

    if (net::GetValueForKeyInQuery(request.GetURL(),
                                   "access-control-allow-origin", &value)) {
      response->AddCustomHeader("Access-Control-Allow-Origin", value);
      response->AddCustomHeader("Access-Control-Allow-Credentials", "true");
    }

    if (net::GetValueForKeyInQuery(request.GetURL(),
                                   "cross-origin-resource-policy", &value)) {
      response->AddCustomHeader("Cross-Origin-Resource-Policy", value);
    }

    browsing_data_browsertest_utils::SetResponseContent(request.GetURL(),
                                                        &value, response.get());

    if (base::StartsWith(request.relative_url, "/cachetime",
                         base::CompareCase::SENSITIVE)) {
      response->set_content(
          "<html><head><title>Cache: max-age=60</title></head></html>");
      response->set_content_type("text/html");
      response->AddCustomHeader("Cache-Control", "max-age=60");
    }

    return std::move(response);
  }

  // Callback handler for AddCookie().
  static void AddCookieCallback(base::OnceClosure callback,
                                net::CookieAccessResult result) {
    DCHECK_CURRENTLY_ON(BrowserThread::UI);
    ASSERT_TRUE(result.status.IsInclude());
    std::move(callback).Run();
  }

  // Callback handler for GetCookies().
  static void GetCookiesCallback(base::OnceClosure callback,
                                 net::CookieList* out_cookie_list,
                                 const net::CookieList& cookie_list) {
    DCHECK_CURRENTLY_ON(BrowserThread::UI);
    *out_cookie_list = cookie_list;
    std::move(callback).Run();
  }

  // If this is set, |HandleRequest| will always respond with Clear-Site-Data.
  base::Lock clear_site_data_header_lock_;
  std::string clear_site_data_header_ GUARDED_BY(clear_site_data_header_lock_);

  base::Lock deferred_response_lock_;
  base::OnceCallback<void(base::OnceClosure)> defer_next_response_callback_
      GUARDED_BY(deferred_response_lock_);

  std::unique_ptr<net::EmbeddedTestServer> https_server_;
  TestBrowsingDataRemoverDelegate embedder_delegate_;
};

// Tests that the header is recognized on the beginning, in the middle, and on
// the end of a navigation redirect chain. Each of the three parts of the chain
// may or may not send the header, so there are 8 configurations to test.

// Crashes on Win only. https://crbug.com/741189
#if BUILDFLAG(IS_WIN)
#define MAYBE_RedirectNavigation DISABLED_RedirectNavigation
#else
#define MAYBE_RedirectNavigation RedirectNavigation
#endif
IN_PROC_BROWSER_TEST_F(ClearSiteDataHandlerBrowserTest,
                       MAYBE_RedirectNavigation) {
  std::array<GURL, 3> page_urls = {
      https_server()->GetURL("origin1.com", "/"),
      https_server()->GetURL("origin2.com", "/foo/bar"),
      https_server()->GetURL("origin3.com", "/index.html"),
  };

  // Iterate through the configurations. URLs whose index is matched by the mask
  // will send the header, the others won't.
  for (int mask = 0; mask < (1 << 3); ++mask) {
    std::array<GURL, 3> urls;

    // Set up the expectations.
    for (int i = 0; i < 3; ++i) {
      urls[i] = page_urls[i];
      if (mask & (1 << i))
        AddQuery(&urls[i], "header", kClearCookiesHeader);

      if (mask & (1 << i))
        delegate()->ExpectClearSiteDataCookiesCall(
            storage_partition_config(), url::Origin::Create(urls[i]),
            /*override_partition_key_cross_site=*/false);
    }

    // Set up redirects between urls 0 --> 1 --> 2.
    AddQuery(&urls[1], "redirect", urls[2].spec());
    AddQuery(&urls[0], "redirect", urls[1].spec());

    // Navigate to the first url of the redirect chain.
    EXPECT_TRUE(
        NavigateToURL(shell(), urls[0], urls[2] /* expected_commit_url */));

    // We reached the end of the redirect chain.
    EXPECT_EQ(urls[2], shell()->web_contents()->GetLastCommittedURL());

    delegate()->VerifyAndClearExpectations();
  }
}

// Tests that the header is recognized on the beginning, in the middle, and on
// the end of a resource load redirect chain. Each of the three parts of the
// chain may or may not send the header, so there are 8 configurations to test.

// Crashes on Win only. https://crbug.com/741189
#if BUILDFLAG(IS_WIN)
#define MAYBE_RedirectResourceLoad DISABLED_RedirectResourceLoad
#else
#define MAYBE_RedirectResourceLoad RedirectResourceLoad
#endif
IN_PROC_BROWSER_TEST_F(ClearSiteDataHandlerBrowserTest,
                       MAYBE_RedirectResourceLoad) {
  std::array<GURL, 3> resource_urls = {
      https_server()->GetURL("origin1.com", "/redirect-start"),
      https_server()->GetURL("origin2.com", "/redirect-middle"),
      https_server()->GetURL("origin3.com", "/redirect-end"),
  };

  // Iterate through the configurations. URLs whose index is matched by the mask
  // will send the header, the others won't.
  for (int mask = 0; mask < (1 << 3); ++mask) {
    std::array<GURL, 3> urls;

    // Set up the expectations.
    GURL page_with_image = https_server()->GetURL("origin4.com", "/index.html");
    for (int i = 0; i < 3; ++i) {
      urls[i] = resource_urls[i];
      if (mask & (1 << i))
        AddQuery(&urls[i], "header", kClearCookiesHeader);

      if (mask & (1 << i))
        delegate()->ExpectClearSiteDataCookiesCall(
            storage_partition_config(), url::Origin::Create(urls[i]),
            /*override_partition_key_cross_site=*/true,
            net::SchemefulSite(page_with_image));
    }

    // Set up redirects between urls 0 --> 1 --> 2.
    AddQuery(&urls[1], "redirect", urls[2].spec());
    AddQuery(&urls[0], "redirect", urls[1].spec());

    // Navigate to a page that embeds "https://origin1.com/redirect-start"
    // and observe the loading of that resource.
    std::string content_with_image =
        "<html><head></head><body>"
        "<img src=\"" +
        urls[0].spec() +
        "\" />"
        "</body></html>";
    AddQuery(&page_with_image, "html", content_with_image);
    EXPECT_TRUE(NavigateToURL(shell(), page_with_image));

    delegate()->VerifyAndClearExpectations();
  }
}

// Tests that the Clear-Site-Data header is ignored for insecure origins.
IN_PROC_BROWSER_TEST_F(ClearSiteDataHandlerBrowserTest, InsecureNavigation) {
  // ClearSiteData() should not be called on HTTP.
  GURL url = embedded_test_server()->GetURL("example.com", "/");
  AddQuery(&url, "header", kClearCookiesHeader);
  ASSERT_FALSE(url.SchemeIsCryptographic());

  EXPECT_TRUE(NavigateToURL(shell(), url));

  // We do not expect any calls to have been made.
  delegate()->VerifyAndClearExpectations();
}

// Tests that console messages emitted while handling Clear-Site-Data during
// navigations (both rejected HTTP headers and accepted HTTPS redirect chains)
// are deferred until the navigation commits and attributed to the newly
// committed RenderFrameHost rather than the outgoing RenderFrameHost
// (crbug.com/41409604, crbug.com/399123018). Messages for responses that are
// cross-origin to the committed document are dropped.
IN_PROC_BROWSER_TEST_F(ClearSiteDataHandlerBrowserTest,
                       ConsoleMessagesDeferredOnNavigation) {
  GURL initial_url = https_server()->GetURL("origin1.com", "/");
  ASSERT_TRUE(NavigateToURL(shell(), initial_url));
  GlobalRenderFrameHostId initial_rfh_id =
      shell()->web_contents()->GetPrimaryMainFrame()->GetGlobalId();

  // 1. Navigate from https://origin1.com to an insecure http://origin2.com URL
  // sending a Clear-Site-Data header. The kError console message must be
  // attributed to the newly committed origin2.com RenderFrameHost and URL, not
  // the outgoing origin1.com document.
  {
    WebContentsConsoleObserver console_observer(shell()->web_contents());
    console_observer.SetPattern("Clear-Site-Data header on *");

    GURL insecure_url = embedded_test_server()->GetURL("origin2.com", "/");
    AddQuery(&insecure_url, "header", kClearCookiesHeader);
    ASSERT_TRUE(NavigateToURL(shell(), insecure_url));
    ASSERT_TRUE(console_observer.Wait());

    ASSERT_EQ(1u, console_observer.messages().size());
    EXPECT_NE(initial_rfh_id,
              console_observer.messages()[0].source_frame->GetGlobalId());
    EXPECT_EQ(shell()->web_contents()->GetPrimaryMainFrame(),
              console_observer.messages()[0].source_frame);
    EXPECT_EQ(base::UTF8ToUTF16(insecure_url.spec()),
              console_observer.messages()[0].source_id);
    EXPECT_EQ("Clear-Site-Data header on '" + insecure_url.spec() +
                  "': Not supported for insecure origins.",
              console_observer.GetMessageAt(0));
  }

  // 2. Navigate across a same-origin HTTPS redirect where both the redirecting
  // response and the final response send Clear-Site-Data headers. Both
  // messages should be deferred and delivered to the final committed
  // RenderFrameHost.
  {
    GlobalRenderFrameHostId previous_rfh_id =
        shell()->web_contents()->GetPrimaryMainFrame()->GetGlobalId();

    GURL destination_url = https_server()->GetURL("origin3.com", "/second");
    AddQuery(&destination_url, "header", kClearCookiesHeader);
    GURL redirect_url = https_server()->GetURL("origin3.com", "/first");
    AddQuery(&redirect_url, "header", kClearCookiesHeader);
    AddQuery(&redirect_url, "redirect", destination_url.spec());

    delegate()->ExpectClearSiteDataCookiesCall(
        storage_partition_config(), url::Origin::Create(redirect_url));
    delegate()->ExpectClearSiteDataCookiesCall(
        storage_partition_config(), url::Origin::Create(destination_url));

    WebContentsConsoleObserver redirect_console_observer(
        shell()->web_contents());
    redirect_console_observer.SetPattern("Clear-Site-Data header on '" +
                                         redirect_url.spec() + "'*");
    WebContentsConsoleObserver dest_console_observer(shell()->web_contents());
    dest_console_observer.SetPattern("Clear-Site-Data header on '" +
                                     destination_url.spec() + "'*");

    ASSERT_TRUE(NavigateToURL(shell(), redirect_url, destination_url));
    ASSERT_TRUE(redirect_console_observer.Wait());
    ASSERT_TRUE(dest_console_observer.Wait());
    delegate()->VerifyAndClearExpectations();

    ASSERT_EQ(1u, redirect_console_observer.messages().size());
    EXPECT_NE(
        previous_rfh_id,
        redirect_console_observer.messages()[0].source_frame->GetGlobalId());
    EXPECT_EQ(shell()->web_contents()->GetPrimaryMainFrame(),
              redirect_console_observer.messages()[0].source_frame);
    EXPECT_EQ(base::UTF8ToUTF16(destination_url.spec()),
              redirect_console_observer.messages()[0].source_id);

    ASSERT_EQ(1u, dest_console_observer.messages().size());
    EXPECT_NE(previous_rfh_id,
              dest_console_observer.messages()[0].source_frame->GetGlobalId());
    EXPECT_EQ(shell()->web_contents()->GetPrimaryMainFrame(),
              dest_console_observer.messages()[0].source_frame);
    EXPECT_EQ(base::UTF8ToUTF16(destination_url.spec()),
              dest_console_observer.messages()[0].source_id);
  }

  // 3. Navigate across a cross-origin HTTPS redirect where both the redirecting
  // response and the final response send Clear-Site-Data headers. The message
  // for the redirecting response contains its full URL, so it must not be
  // delivered to the cross-origin final document. The message for the final
  // response is delivered.
  {
    GURL destination_url = https_server()->GetURL("origin5.com", "/");
    AddQuery(&destination_url, "header", kClearCookiesHeader);
    GURL redirect_url = https_server()->GetURL("origin4.com", "/");
    AddQuery(&redirect_url, "header", kClearCookiesHeader);
    AddQuery(&redirect_url, "redirect", destination_url.spec());

    delegate()->ExpectClearSiteDataCookiesCall(
        storage_partition_config(), url::Origin::Create(redirect_url));
    delegate()->ExpectClearSiteDataCookiesCall(
        storage_partition_config(), url::Origin::Create(destination_url));

    WebContentsConsoleObserver redirect_console_observer(
        shell()->web_contents());
    redirect_console_observer.SetPattern("Clear-Site-Data header on '" +
                                         redirect_url.spec() + "'*");
    WebContentsConsoleObserver dest_console_observer(shell()->web_contents());
    dest_console_observer.SetPattern("Clear-Site-Data header on '" +
                                     destination_url.spec() + "'*");

    ASSERT_TRUE(NavigateToURL(shell(), redirect_url, destination_url));
    ASSERT_TRUE(dest_console_observer.Wait());
    delegate()->VerifyAndClearExpectations();

    ASSERT_EQ(1u, dest_console_observer.messages().size());
    EXPECT_EQ(shell()->web_contents()->GetPrimaryMainFrame(),
              dest_console_observer.messages()[0].source_frame);
    // Deferred messages are sent in order, so the redirect message would have
    // been received before the destination message.
    EXPECT_TRUE(redirect_console_observer.messages().empty());
  }
}

// Tests that Clear-Site-Data console messages for subresource requests inside a
// subframe are logged to the requesting subframe's RenderFrameHost rather than
// the primary main frame (crbug.com/399123018).
IN_PROC_BROWSER_TEST_F(ClearSiteDataHandlerBrowserTest,
                       ConsoleMessagesAttributedToSubframe) {
  GURL image_url = https_server()->GetURL("origin2.com", "/image.png");
  AddQuery(&image_url, "header", kClearCookiesHeader);

  GURL subframe_url = https_server()->GetURL("origin2.com", "/");
  std::string subframe_html =
      "<html><body><img src=\"" + image_url.spec() + "\"></body></html>";
  AddQuery(&subframe_url, "html", subframe_html);

  GURL main_url = https_server()->GetURL("origin1.com", "/");
  std::string main_html = "<html><body><iframe src=\"" + subframe_url.spec() +
                          "\"></iframe></body></html>";
  AddQuery(&main_url, "html", main_html);

  delegate()->ExpectClearSiteDataCall(
      storage_partition_config(), url::Origin::Create(image_url),
      net::SchemefulSite(main_url), /*cookies=*/true, /*storage=*/false,
      /*cache=*/false);

  WebContentsConsoleObserver console_observer(shell()->web_contents());
  console_observer.SetPattern("Clear-Site-Data header on *");

  ASSERT_TRUE(NavigateToURL(shell(), main_url));
  ASSERT_TRUE(console_observer.Wait());
  delegate()->VerifyAndClearExpectations();

  RenderFrameHost* main_rfh = shell()->web_contents()->GetPrimaryMainFrame();
  RenderFrameHost* subframe_rfh = ChildFrameAt(main_rfh, 0);
  ASSERT_TRUE(subframe_rfh);

  ASSERT_EQ(1u, console_observer.messages().size());
  EXPECT_EQ(subframe_rfh, console_observer.messages()[0].source_frame);
  EXPECT_NE(main_rfh, console_observer.messages()[0].source_frame);
  EXPECT_EQ(base::UTF8ToUTF16(subframe_url.spec()),
            console_observer.messages()[0].source_id);
}

// Tests that when navigating away from a WebUI page to a site sending a
// Clear-Site-Data header, the resulting console message is not logged to the
// outgoing WebUI document (crbug.com/399123018).
IN_PROC_BROWSER_TEST_F(ClearSiteDataHandlerBrowserTest,
                       ConsoleMessagesNotLoggedToWebUIWhenNavigatingAway) {
  ASSERT_TRUE(NavigateToURL(shell(), GetWebUIURL(kChromeUIGpuHost)));
  RenderFrameHost* webui_rfh = shell()->web_contents()->GetPrimaryMainFrame();
  ASSERT_TRUE(webui_rfh->GetWebUI());
  GlobalRenderFrameHostId webui_rfh_id = webui_rfh->GetGlobalId();

  WebContentsConsoleObserver console_observer(shell()->web_contents());
  console_observer.SetPattern("Clear-Site-Data header on *");

  GURL insecure_url = embedded_test_server()->GetURL("origin2.com", "/");
  AddQuery(&insecure_url, "header", kClearCookiesHeader);
  ASSERT_TRUE(NavigateToURL(shell(), insecure_url));
  ASSERT_TRUE(console_observer.Wait());

  RenderFrameHost* main_rfh = shell()->web_contents()->GetPrimaryMainFrame();
  EXPECT_FALSE(main_rfh->GetWebUI());
  ASSERT_EQ(1u, console_observer.messages().size());
  EXPECT_NE(webui_rfh_id,
            console_observer.messages()[0].source_frame->GetGlobalId());
  EXPECT_EQ(main_rfh, console_observer.messages()[0].source_frame);
  EXPECT_EQ(base::UTF8ToUTF16(insecure_url.spec()),
            console_observer.messages()[0].source_id);
}

// Tests that Clear-Site-Data console messages emitted during a subframe
// navigation that ends up committing an error page are only delivered to the
// error page if it is isolated. Otherwise, the error page may be committed in
// the initiator or destination process.
IN_PROC_BROWSER_TEST_F(ClearSiteDataHandlerBrowserTest,
                       ConsoleMessagesOnlyDeliveredToIsolatedErrorPage) {
  const bool error_page_isolated =
      SiteIsolationPolicy::IsErrorPageIsolationEnabled(/*in_main_frame=*/false);

  GURL main_url = https_server()->GetURL("origin1.com", "/");
  AddQuery(&main_url, "html", "<html><body><iframe></iframe></body></html>");
  ASSERT_TRUE(NavigateToURL(shell(), main_url));

  GURL url = https_server()->GetURL("origin2.com", "/");
  AddQuery(&url, "header", kClearCookiesHeader);
  delegate()->ExpectClearSiteDataCall(
      storage_partition_config(), url::Origin::Create(url),
      net::SchemefulSite(main_url), /*cookies=*/true, /*storage=*/false,
      /*cache=*/false);

  // Block the response after the Clear-Site-Data header has been handled, so
  // that the subframe navigation commits an error page.
  TestNavigationThrottleInserter throttle_inserter(
      shell()->web_contents(),
      base::BindRepeating(&AddWillProcessResponseThrottle,
                          NavigationThrottle::ThrottleCheckResult(
                              NavigationThrottle::BLOCK_RESPONSE)));

  WebContentsConsoleObserver console_observer(shell()->web_contents());
  console_observer.SetPattern("Clear-Site-Data header on *");

  TestNavigationObserver navigation_observer(shell()->web_contents());
  ASSERT_TRUE(ExecJs(
      shell(), JsReplace("document.querySelector('iframe').src = $1", url)));
  navigation_observer.Wait();
  EXPECT_FALSE(navigation_observer.last_navigation_succeeded());
  delegate()->VerifyAndClearExpectations();

  RenderFrameHost* child_rfh =
      ChildFrameAt(shell()->web_contents()->GetPrimaryMainFrame(), 0);
  ASSERT_TRUE(child_rfh);
  EXPECT_TRUE(child_rfh->IsErrorDocument());

  if (error_page_isolated) {
    ASSERT_TRUE(console_observer.Wait());
    ASSERT_EQ(1u, console_observer.messages().size());
    EXPECT_EQ(child_rfh, console_observer.messages()[0].source_frame);
  } else {
    // Round-trip to the error page's renderer to make sure that any console
    // message sent to it would have been received by now.
    EXPECT_TRUE(ExecJs(child_rfh, "true"));
    EXPECT_TRUE(console_observer.messages().empty());
  }
}

// Tests that Clear-Site-Data console messages emitted during a navigation that
// is cancelled before commit are dropped rather than logged to the current
// document. The data is still cleared.
IN_PROC_BROWSER_TEST_F(ClearSiteDataHandlerBrowserTest,
                       ConsoleMessagesDroppedOnCancelledNavigation) {
  ASSERT_TRUE(
      NavigateToURL(shell(), https_server()->GetURL("origin1.com", "/")));

  GURL url = https_server()->GetURL("origin2.com", "/");
  AddQuery(&url, "header", kClearCookiesHeader);
  delegate()->ExpectClearSiteDataCookiesCall(storage_partition_config(),
                                             url::Origin::Create(url));

  // Cancel the navigation after the Clear-Site-Data header has been handled.
  TestNavigationThrottleInserter throttle_inserter(
      shell()->web_contents(),
      base::BindRepeating(
          &AddWillProcessResponseThrottle,
          NavigationThrottle::ThrottleCheckResult(NavigationThrottle::CANCEL)));

  WebContentsConsoleObserver console_observer(shell()->web_contents());
  console_observer.SetPattern("Clear-Site-Data header on *");

  EXPECT_FALSE(NavigateToURL(shell(), url));
  delegate()->VerifyAndClearExpectations();

  // Round-trip to the renderer of the current document to make sure that any
  // console message sent to it would have been received by now.
  EXPECT_TRUE(ExecJs(shell(), "true"));
  EXPECT_TRUE(console_observer.messages().empty());
}

// Tests that Clear-Site-Data console messages for cross-origin subresource
// requests and redirects are not delivered to a requesting document with a
// different origin (crbug.com/593873627).
IN_PROC_BROWSER_TEST_F(ClearSiteDataHandlerBrowserTest,
                       ConsoleMessagesNotLoggedForCrossOriginSubresource) {
  // 1. Cross-origin HTTPS subresources and redirects across kInfo, kError
  // (credentials: 'omit'), kWarning (unrecognized type), and CORP: same-origin.
  {
    GURL main_url = https_server()->GetURL("origin1.com", "/");
    ASSERT_TRUE(NavigateToURL(shell(), main_url));
    RenderFrameHost* main_rfh = shell()->web_contents()->GetPrimaryMainFrame();

    GURL secret_info = https_server()->GetURL("origin2.com", "/secret_info");
    AddQuery(&secret_info, "token", "info_secret");
    AddQuery(&secret_info, "cross-origin-resource-policy", "same-origin");
    AddQuery(&secret_info, "header", "\"cache\"");
    GURL redir_info = https_server()->GetURL("origin1.com", "/redir_info");
    AddQuery(&redir_info, "redirect", secret_info.spec());

    GURL secret_omit = https_server()->GetURL("origin2.com", "/secret_omit");
    AddQuery(&secret_omit, "token", "omit_secret");
    AddQuery(&secret_omit, "cross-origin-resource-policy", "same-origin");
    AddQuery(&secret_omit, "header", "\"cache\"");
    GURL redir_omit = https_server()->GetURL("origin1.com", "/redir_omit");
    AddQuery(&redir_omit, "redirect", secret_omit.spec());

    GURL cross_origin_warning =
        https_server()->GetURL("origin2.com", "/invalid");
    AddQuery(&cross_origin_warning, "token", "warn_secret");
    AddQuery(&cross_origin_warning, "header", "\"unknown\"");

    GURL chain_end = https_server()->GetURL("origin2.com", "/chain_end");
    AddQuery(&chain_end, "token", "chain_secret");
    AddQuery(&chain_end, "header", "\"cache\"");
    GURL chain_start = https_server()->GetURL("origin1.com", "/chain_start");
    AddQuery(&chain_start, "header", "\"cache\"");
    AddQuery(&chain_start, "redirect", chain_end.spec());

    GURL same_origin_url =
        https_server()->GetURL("origin1.com", "/same_origin");
    AddQuery(&same_origin_url, "header", "\"cache\"");

    delegate()->ExpectClearSiteDataCall(
        storage_partition_config(), url::Origin::Create(secret_info),
        net::SchemefulSite(main_url), /*cookies=*/false, /*storage=*/false,
        /*cache=*/true);
    delegate()->ExpectClearSiteDataCall(
        storage_partition_config(), url::Origin::Create(chain_start),
        net::SchemefulSite(main_url), /*cookies=*/false, /*storage=*/false,
        /*cache=*/true);
    delegate()->ExpectClearSiteDataCall(
        storage_partition_config(), url::Origin::Create(chain_end),
        net::SchemefulSite(main_url), /*cookies=*/false, /*storage=*/false,
        /*cache=*/true);
    delegate()->ExpectClearSiteDataCall(
        storage_partition_config(), url::Origin::Create(same_origin_url),
        net::SchemefulSite(main_url), /*cookies=*/false, /*storage=*/false,
        /*cache=*/true);

    WebContentsConsoleObserver all_csd_observer(shell()->web_contents());
    all_csd_observer.SetPattern("Clear-Site-Data header on *");
    WebContentsConsoleObserver same_origin_observer(shell()->web_contents());
    same_origin_observer.SetPattern("Clear-Site-Data header on '" +
                                    same_origin_url.spec() + "'*");

    ASSERT_TRUE(
        ExecJs(main_rfh, JsReplace(
                             R"(
              (async () => {
                const requests = [
                  [$1, {mode: 'no-cors', credentials: 'include'}],
                  [$2, {mode: 'no-cors', credentials: 'omit'}],
                  [$3, {mode: 'no-cors', credentials: 'include'}],
                  [$4, {mode: 'no-cors', credentials: 'include'}],
                  [$5, {mode: 'no-cors', credentials: 'include'}],
                ];
                for (const [url, options] of requests) {
                  try {
                    await fetch(url, options);
                  } catch (e) {}
                }
              })();
            )",
                             redir_info, redir_omit, cross_origin_warning,
                             chain_start, same_origin_url)));

    ASSERT_TRUE(same_origin_observer.Wait());
    delegate()->VerifyAndClearExpectations();

    ASSERT_EQ(2u, all_csd_observer.messages().size());
    EXPECT_EQ(main_rfh, all_csd_observer.messages()[0].source_frame);
    EXPECT_EQ(main_rfh, all_csd_observer.messages()[1].source_frame);
    EXPECT_EQ("Clear-Site-Data header on '" + chain_start.spec() +
                  "': Cleared data types: \"cache\".",
              all_csd_observer.GetMessageAt(0));
    EXPECT_EQ("Clear-Site-Data header on '" + same_origin_url.spec() +
                  "': Cleared data types: \"cache\".",
              all_csd_observer.GetMessageAt(1));
  }

  // 2. Same-site cross-origin HTTPS subresources (a.origin1.com ->
  // b.origin1.com).
  {
    GURL main_url = https_server()->GetURL("a.origin1.com", "/");
    ASSERT_TRUE(NavigateToURL(shell(), main_url));
    RenderFrameHost* main_rfh = shell()->web_contents()->GetPrimaryMainFrame();

    GURL cross_origin_same_site_url =
        https_server()->GetURL("b.origin1.com", "/resource");
    AddQuery(&cross_origin_same_site_url, "header", "\"cache\"");
    GURL same_origin_url = https_server()->GetURL("a.origin1.com", "/resource");
    AddQuery(&same_origin_url, "header", "\"cache\"");

    delegate()->ExpectClearSiteDataCall(
        storage_partition_config(),
        url::Origin::Create(cross_origin_same_site_url),
        net::SchemefulSite(main_url), /*cookies=*/false, /*storage=*/false,
        /*cache=*/true);
    delegate()->ExpectClearSiteDataCall(
        storage_partition_config(), url::Origin::Create(same_origin_url),
        net::SchemefulSite(main_url), /*cookies=*/false, /*storage=*/false,
        /*cache=*/true);

    WebContentsConsoleObserver all_csd_observer(shell()->web_contents());
    all_csd_observer.SetPattern("Clear-Site-Data header on *");
    WebContentsConsoleObserver same_origin_observer(shell()->web_contents());
    same_origin_observer.SetPattern("Clear-Site-Data header on '" +
                                    same_origin_url.spec() + "'*");

    ASSERT_TRUE(
        ExecJs(main_rfh, JsReplace(
                             R"(
              (async () => {
                for (const [url, options] of [
                  [$1, {mode: 'no-cors', credentials: 'include'}],
                  [$2, {credentials: 'include'}],
                ]) {
                  try {
                    await fetch(url, options);
                  } catch (e) {}
                }
              })();
            )",
                             cross_origin_same_site_url, same_origin_url)));

    ASSERT_TRUE(same_origin_observer.Wait());
    delegate()->VerifyAndClearExpectations();

    ASSERT_EQ(1u, all_csd_observer.messages().size());
    EXPECT_EQ(main_rfh, all_csd_observer.messages()[0].source_frame);
    EXPECT_EQ("Clear-Site-Data header on '" + same_origin_url.spec() +
                  "': Cleared data types: \"cache\".",
              all_csd_observer.GetMessageAt(0));
  }

  // 3. Cross-site HTTP loopback origins (localhost -> 127.0.0.1) and insecure
  // cross-origin HTTP response (origin2.com, kError path).
  {
    GURL main_url = embedded_test_server()->GetURL("localhost", "/");
    ASSERT_TRUE(NavigateToURL(shell(), main_url));
    RenderFrameHost* main_rfh = shell()->web_contents()->GetPrimaryMainFrame();

    GURL cross_site_dest =
        embedded_test_server()->GetURL("127.0.0.1", "/destination");
    AddQuery(&cross_site_dest, "token", "loopback_secret");
    AddQuery(&cross_site_dest, "cross-origin-resource-policy", "same-origin");
    AddQuery(&cross_site_dest, "header", "\"cache\"");
    GURL cross_site_redirect =
        embedded_test_server()->GetURL("127.0.0.1", "/redirect");
    AddQuery(&cross_site_redirect, "redirect", cross_site_dest.spec());

    GURL insecure_cross_origin_url =
        embedded_test_server()->GetURL("origin2.com", "/insecure");
    AddQuery(&insecure_cross_origin_url, "token", "insecure_secret");
    AddQuery(&insecure_cross_origin_url, "header", "\"cache\"");

    GURL same_origin_url =
        embedded_test_server()->GetURL("localhost", "/same_origin");
    AddQuery(&same_origin_url, "header", "\"cache\"");

    delegate()->ExpectClearSiteDataCall(
        storage_partition_config(), url::Origin::Create(cross_site_dest),
        net::SchemefulSite(main_url), /*cookies=*/false, /*storage=*/false,
        /*cache=*/true);
    delegate()->ExpectClearSiteDataCall(
        storage_partition_config(), url::Origin::Create(same_origin_url),
        net::SchemefulSite(main_url), /*cookies=*/false, /*storage=*/false,
        /*cache=*/true);

    WebContentsConsoleObserver all_csd_observer(shell()->web_contents());
    all_csd_observer.SetPattern("Clear-Site-Data header on *");
    WebContentsConsoleObserver same_origin_observer(shell()->web_contents());
    same_origin_observer.SetPattern("Clear-Site-Data header on '" +
                                    same_origin_url.spec() + "'*");

    ASSERT_TRUE(ExecJs(
        main_rfh,
        JsReplace(
            R"(
              (async () => {
                for (const [url, options] of [
                  [$1, {mode: 'no-cors', credentials: 'include'}],
                  [$2, {mode: 'no-cors', credentials: 'include'}],
                  [$3, {credentials: 'include'}],
                ]) {
                  try {
                    await fetch(url, options);
                  } catch (e) {}
                }
              })();
            )",
            cross_site_redirect, insecure_cross_origin_url, same_origin_url)));

    ASSERT_TRUE(same_origin_observer.Wait());
    delegate()->VerifyAndClearExpectations();

    ASSERT_EQ(1u, all_csd_observer.messages().size());
    EXPECT_EQ(main_rfh, all_csd_observer.messages()[0].source_frame);
    EXPECT_EQ("Clear-Site-Data header on '" + same_origin_url.spec() +
                  "': Cleared data types: \"cache\".",
              all_csd_observer.GetMessageAt(0));
  }

  // 4. Sandboxed iframe with an opaque origin must not receive Clear-Site-Data
  // console messages for a same-URL-origin subresource.
  {
    GURL sandboxed_url = https_server()->GetURL("origin1.com", "/sandboxed");
    AddQuery(&sandboxed_url, "html", "<html><body></body></html>");
    GURL main_url = https_server()->GetURL("origin1.com", "/");
    AddQuery(&main_url, "html",
             "<html><body><iframe sandbox=\"allow-scripts\" src=\"" +
                 sandboxed_url.spec() + "\"></iframe></body></html>");
    ASSERT_TRUE(NavigateToURL(shell(), main_url));

    RenderFrameHost* main_rfh = shell()->web_contents()->GetPrimaryMainFrame();
    RenderFrameHost* sandboxed_rfh = ChildFrameAt(main_rfh, 0);
    ASSERT_TRUE(sandboxed_rfh);
    ASSERT_TRUE(sandboxed_rfh->GetLastCommittedOrigin().opaque());

    GURL secret_url = https_server()->GetURL("origin1.com", "/secret");
    AddQuery(&secret_url, "token", "sandbox_secret");
    AddQuery(&secret_url, "header", "\"cache\"");

    WebContentsConsoleObserver all_csd_observer(shell()->web_contents());
    all_csd_observer.SetPattern("Clear-Site-Data header on *");

    ASSERT_TRUE(ExecJs(sandboxed_rfh, JsReplace(
                                          R"(
              (async () => {
                try {
                  await fetch($1, {mode: 'no-cors', credentials: 'omit'});
                } catch (e) {}
              })();
            )",
                                          secret_url)));

    // Round-trip to the sandboxed frame's renderer to ensure any console
    // message sent to it would have arrived by now.
    EXPECT_TRUE(ExecJs(sandboxed_rfh, "true"));
    EXPECT_TRUE(all_csd_observer.messages().empty());
  }
}

// A ContentBrowserClient that records the documents that
// WebFeature::kClearSiteData is logged for.
class ClearSiteDataUseCounterBrowserClient
    : public ContentBrowserTestContentBrowserClient {
 public:
  void LogWebFeatureForCurrentPage(RenderFrameHost* render_frame_host,
                                   blink::mojom::WebFeature feature) override {
    if (feature == blink::mojom::WebFeature::kClearSiteData) {
      logged_documents_.push_back(render_frame_host->GetGlobalId());
    }
  }

  const std::vector<GlobalRenderFrameHostId>& logged_documents() const {
    return logged_documents_;
  }

 private:
  std::vector<GlobalRenderFrameHostId> logged_documents_;
};

class ClearSiteDataHandlerUseCounterBrowserTest
    : public ClearSiteDataHandlerBrowserTest {
 public:
  void SetUpOnMainThread() override {
    ClearSiteDataHandlerBrowserTest::SetUpOnMainThread();
    browser_client_ = std::make_unique<ClearSiteDataUseCounterBrowserClient>();
  }

  void TearDownOnMainThread() override {
    browser_client_.reset();
    ClearSiteDataHandlerBrowserTest::TearDownOnMainThread();
  }

  const std::vector<GlobalRenderFrameHostId>& logged_documents() const {
    return browser_client_->logged_documents();
  }

 private:
  std::unique_ptr<ClearSiteDataUseCounterBrowserClient> browser_client_;
};

// Tests that the use of Clear-Site-Data on a navigation response is attributed
// to the document committed by the navigation, not the outgoing document.
IN_PROC_BROWSER_TEST_F(ClearSiteDataHandlerUseCounterBrowserTest,
                       AttributedToNavigatedDocument) {
  ASSERT_TRUE(
      NavigateToURL(shell(), https_server()->GetURL("origin1.com", "/")));
  GlobalRenderFrameHostId initial_rfh_id =
      shell()->web_contents()->GetPrimaryMainFrame()->GetGlobalId();

  GURL url = https_server()->GetURL("origin2.com", "/");
  AddQuery(&url, "header", kClearCookiesHeader);
  delegate()->ExpectClearSiteDataCookiesCall(storage_partition_config(),
                                             url::Origin::Create(url));

  ASSERT_TRUE(NavigateToURL(shell(), url));
  delegate()->VerifyAndClearExpectations();

  GlobalRenderFrameHostId new_rfh_id =
      shell()->web_contents()->GetPrimaryMainFrame()->GetGlobalId();
  ASSERT_NE(initial_rfh_id, new_rfh_id);
  EXPECT_THAT(logged_documents(), testing::ElementsAre(new_rfh_id));
}

// Tests that the use of Clear-Site-Data on a subresource response inside a
// subframe is attributed to the subframe's document, not the main frame's.
IN_PROC_BROWSER_TEST_F(ClearSiteDataHandlerUseCounterBrowserTest,
                       AttributedToSubframeDocument) {
  GURL image_url = https_server()->GetURL("origin2.com", "/image.png");
  AddQuery(&image_url, "header", kClearCookiesHeader);

  GURL subframe_url = https_server()->GetURL("origin2.com", "/");
  AddQuery(&subframe_url, "html",
           "<html><body><img src=\"" + image_url.spec() + "\"></body></html>");

  GURL main_url = https_server()->GetURL("origin1.com", "/");
  AddQuery(&main_url, "html",
           "<html><body><iframe src=\"" + subframe_url.spec() +
               "\"></iframe></body></html>");

  delegate()->ExpectClearSiteDataCall(
      storage_partition_config(), url::Origin::Create(image_url),
      net::SchemefulSite(main_url), /*cookies=*/true, /*storage=*/false,
      /*cache=*/false);

  ASSERT_TRUE(NavigateToURL(shell(), main_url));
  delegate()->VerifyAndClearExpectations();

  RenderFrameHost* subframe_rfh =
      ChildFrameAt(shell()->web_contents()->GetPrimaryMainFrame(), 0);
  ASSERT_TRUE(subframe_rfh);
  EXPECT_THAT(logged_documents(),
              testing::ElementsAre(subframe_rfh->GetGlobalId()));
}

// Tests that the use of Clear-Site-Data on a navigation that is cancelled
// before commit is not attributed to any document.
IN_PROC_BROWSER_TEST_F(ClearSiteDataHandlerUseCounterBrowserTest,
                       NotAttributedOnCancelledNavigation) {
  ASSERT_TRUE(
      NavigateToURL(shell(), https_server()->GetURL("origin1.com", "/")));

  GURL url = https_server()->GetURL("origin2.com", "/");
  AddQuery(&url, "header", kClearCookiesHeader);
  delegate()->ExpectClearSiteDataCookiesCall(storage_partition_config(),
                                             url::Origin::Create(url));

  // Cancel the navigation after the Clear-Site-Data header has been handled.
  TestNavigationThrottleInserter throttle_inserter(
      shell()->web_contents(),
      base::BindRepeating(
          &AddWillProcessResponseThrottle,
          NavigationThrottle::ThrottleCheckResult(NavigationThrottle::CANCEL)));

  EXPECT_FALSE(NavigateToURL(shell(), url));
  delegate()->VerifyAndClearExpectations();

  EXPECT_THAT(logged_documents(), testing::IsEmpty());
}

// Tests that the use of Clear-Site-Data on a same-origin redirect response is
// attributed to the document committed by the navigation.
IN_PROC_BROWSER_TEST_F(ClearSiteDataHandlerUseCounterBrowserTest,
                       AttributedOnSameOriginRedirect) {
  GURL destination_url = https_server()->GetURL("origin1.com", "/second");
  AddQuery(&destination_url, "header", kClearCookiesHeader);
  GURL redirect_url = https_server()->GetURL("origin1.com", "/first");
  AddQuery(&redirect_url, "header", kClearCookiesHeader);
  AddQuery(&redirect_url, "redirect", destination_url.spec());

  delegate()->ExpectClearSiteDataCookiesCall(storage_partition_config(),
                                             url::Origin::Create(redirect_url));
  delegate()->ExpectClearSiteDataCookiesCall(
      storage_partition_config(), url::Origin::Create(destination_url));

  ASSERT_TRUE(NavigateToURL(shell(), redirect_url, destination_url));
  delegate()->VerifyAndClearExpectations();

  GlobalRenderFrameHostId rfh_id =
      shell()->web_contents()->GetPrimaryMainFrame()->GetGlobalId();
  EXPECT_THAT(logged_documents(), testing::ElementsAre(rfh_id, rfh_id));
}

// Tests that the use of Clear-Site-Data on a cross-origin redirect response is
// not attributed to the document committed by the navigation.
IN_PROC_BROWSER_TEST_F(ClearSiteDataHandlerUseCounterBrowserTest,
                       NotAttributedOnCrossOriginRedirect) {
  GURL destination_url = https_server()->GetURL("origin2.com", "/");
  AddQuery(&destination_url, "header", kClearCookiesHeader);
  GURL redirect_url = https_server()->GetURL("origin1.com", "/");
  AddQuery(&redirect_url, "header", kClearCookiesHeader);
  AddQuery(&redirect_url, "redirect", destination_url.spec());

  delegate()->ExpectClearSiteDataCookiesCall(storage_partition_config(),
                                             url::Origin::Create(redirect_url));
  delegate()->ExpectClearSiteDataCookiesCall(
      storage_partition_config(), url::Origin::Create(destination_url));

  ASSERT_TRUE(NavigateToURL(shell(), redirect_url, destination_url));
  delegate()->VerifyAndClearExpectations();

  GlobalRenderFrameHostId rfh_id =
      shell()->web_contents()->GetPrimaryMainFrame()->GetGlobalId();
  EXPECT_THAT(logged_documents(), testing::ElementsAre(rfh_id));
}

class ClearSiteDataHandlerBrowserTestWithAutoupgradesDisabled
    : public ClearSiteDataHandlerBrowserTest {
 public:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    ClearSiteDataHandlerBrowserTest::SetUpCommandLine(command_line);
    feature_list.InitAndDisableFeature(
        blink::features::kMixedContentAutoupgrade);
  }

 private:
  base::test::ScopedFeatureList feature_list;
};

// Tests that the Clear-Site-Data header is honored for secure resource loads
// and ignored for insecure ones.
IN_PROC_BROWSER_TEST_F(ClearSiteDataHandlerBrowserTestWithAutoupgradesDisabled,
                       SecureAndInsecureResourceLoad) {
  GURL insecure_image =
      embedded_test_server()->GetURL("example.com", "/image.png");
  GURL secure_image = https_server()->GetURL("example.com", "/image.png");

  ASSERT_TRUE(secure_image.SchemeIsCryptographic());
  ASSERT_FALSE(insecure_image.SchemeIsCryptographic());

  AddQuery(&secure_image, "header", kClearCookiesHeader);
  AddQuery(&insecure_image, "header", kClearCookiesHeader);

  std::string content_with_insecure_image =
      "<html><head></head><body>"
      "<img src=\"" +
      insecure_image.spec() +
      "\" />"
      "</body></html>";

  std::string content_with_secure_image =
      "<html><head></head><body>"
      "<img src=\"" +
      secure_image.spec() +
      "\" />"
      "</body></html>";

  // Test insecure resources.
  GURL insecure_page = embedded_test_server()->GetURL("example.com", "/");
  GURL secure_page = https_server()->GetURL("example.com", "/");

  AddQuery(&insecure_page, "html", content_with_insecure_image);
  AddQuery(&secure_page, "html", content_with_insecure_image);

  // Insecure resource on an insecure page does not execute Clear-Site-Data.
  EXPECT_TRUE(NavigateToURL(shell(), insecure_page));

  // Insecure resource on a secure page does not execute Clear-Site-Data.
  EXPECT_TRUE(NavigateToURL(shell(), secure_page));

  // We do not expect any calls to have been made.
  delegate()->VerifyAndClearExpectations();

  // Test secure resources.
  insecure_page = embedded_test_server()->GetURL("example.com", "/");
  secure_page = https_server()->GetURL("example.com", "/");

  AddQuery(&insecure_page, "html", content_with_secure_image);
  AddQuery(&secure_page, "html", content_with_secure_image);

  // Secure resource on an insecure page does execute Clear-Site-Data.
  delegate()->ExpectClearSiteDataCookiesCall(storage_partition_config(),
                                             url::Origin::Create(secure_image));

  EXPECT_TRUE(NavigateToURL(shell(), secure_page));
  delegate()->VerifyAndClearExpectations();

  // Secure resource on a secure page does execute Clear-Site-Data.
  delegate()->ExpectClearSiteDataCookiesCall(storage_partition_config(),
                                             url::Origin::Create(secure_image));

  EXPECT_TRUE(NavigateToURL(shell(), secure_page));
  delegate()->VerifyAndClearExpectations();
}

// Tests that the Clear-Site-Data header is ignored for service worker resource
// loads.
IN_PROC_BROWSER_TEST_F(ClearSiteDataHandlerBrowserTest, ServiceWorker) {
  GURL origin1 = https_server()->GetURL("origin1.com", "/");
  GURL origin2 = https_server()->GetURL("origin2.com", "/");
  GURL origin3 = https_server()->GetURL("origin3.com", "/");
  GURL origin4 = https_server()->GetURL("origin4.com", "/");

  // Navigation to worker_setup.html will install a service worker. Since
  // the installation is asynchronous, the JS side will inform us about it in
  // the page title.
  GURL url = origin1;
  AddQuery(&url, "file", "worker_setup.html");
  EXPECT_TRUE(NavigateToURL(shell(), url));
  WaitForTitle(shell(), "service worker is ready");

  // The service worker will now serve a page containing several images, which
  // the browser will try to fetch. The service worker will be instructed
  // to handle some of the fetches itself, while others will be handled by
  // the testing server. The setup is the following:
  //
  // origin1.com/resource         (-> server; should respect header)
  // origin2.com/resource_from_sw (-> service worker; should not respect header)
  // origin3.com/resource_from_sw (-> service worker; should not respect header)
  // origin4.com/resource         (-> server; should respect header)
  // origin1.com/resource_from_sw (-> service worker; should not respect header)
  // origin2.com/resource         (-> server; should respect header)
  // origin3.com/resource_from_sw (-> service worker; should not respect header)
  // origin4.com/resource         (-> server; should respect header)
  //
  // |origin1| and |origin2| are used to test that there is no difference
  // between same-origin and third-party fetches. Clear-Site-Data should be
  // called once for each of these origins - caused by the "/resource" fetch,
  // but not by the "/resource_from_sw" fetch. |origin3| and |origin4| prove
  // that the number of calls is dependent on the number of network responses,
  // i.e. that it isn't always 1 as in the case of |origin1| and |origin2|.
  delegate()->ExpectClearSiteDataCookiesCall(
      storage_partition_config(), url::Origin::Create(origin1),
      /*override_partition_key_cross_site=*/false, net::SchemefulSite(url));
  delegate()->ExpectClearSiteDataCookiesCall(
      storage_partition_config(), url::Origin::Create(origin4),
      /*override_partition_key_cross_site=*/true, net::SchemefulSite(url));
  delegate()->ExpectClearSiteDataCookiesCall(
      storage_partition_config(), url::Origin::Create(origin2),
      /*override_partition_key_cross_site=*/true, net::SchemefulSite(url));
  delegate()->ExpectClearSiteDataCookiesCall(
      storage_partition_config(), url::Origin::Create(origin4),
      /*override_partition_key_cross_site=*/true, net::SchemefulSite(url));

  url = https_server()->GetURL("origin1.com", "/anything-in-workers-scope");
  AddQuery(&url, "origin1", origin1.spec());
  AddQuery(&url, "origin2", origin2.spec());
  AddQuery(&url, "origin3", origin3.spec());
  AddQuery(&url, "origin4", origin4.spec());
  EXPECT_TRUE(NavigateToURL(shell(), url));
  WaitForTitle(shell(), "done");
  delegate()->VerifyAndClearExpectations();
}

// Verifies that when a same-origin subresource fetch initiated by a service
// worker receives a `Clear-Site-Data` header, the deletion filter is scoped to
// the worker's `blink::StorageKey` (using the worker's top-level site).
//
// The test uses `"cache"` because `"storage"` deletion unregisters and
// terminates the active service worker instance, preventing it from completing
// the fetch and reporting the result back to the page. Using `"cache"` covers
// the same `blink::StorageKey` derivation path as `"storage"` because
// `StoragePartitionImpl::CalculateStorageKey()` resolves the key independently
// of the cleared data types. Comparing this test with the cross-origin test
// below verifies that same-origin requests retain a same-site ancestor chain
// bit while cross-origin requests are scoped as cross-site under the worker's
// top-level site.
IN_PROC_BROWSER_TEST_F(ClearSiteDataHandlerBrowserTest,
                       ServiceWorkerSameOriginFetchUsesWorkerStorageKey) {
  GURL origin1 = https_server()->GetURL("origin1.com", "/");

  GURL url = origin1;
  AddQuery(&url, "file", "worker_setup.html");
  EXPECT_TRUE(NavigateToURL(shell(), url));
  WaitForTitle(shell(), "service worker is ready");

  const char kFetchScript[] =
      "(async () => {"
      "  const reg = await navigator.serviceWorker.ready;"
      "  return new Promise(resolve => {"
      "    const channel = new MessageChannel();"
      "    channel.port1.onmessage = e => {"
      "      resolve(e.data.status === 200 || e.data.status === 0);"
      "    };"
      "    reg.active.postMessage({action: 'fetch', url: $1, mode: 'no-cors'},"
      "                           [channel.port2]);"
      "  });"
      "})();";

  GURL same_origin_url = https_server()->GetURL("origin1.com", "/resource");
  AddQuery(&same_origin_url, "header", "\"cache\"");

  // Expect a deletion call for `origin1.com` matching the `"cache"` directive
  // in the `Clear-Site-Data` response header. The deletion filter's top-level
  // site partition must match the worker's top-level site (`origin1.com`).
  delegate()->ExpectClearSiteDataCall(
      storage_partition_config(), url::Origin::Create(origin1),
      net::SchemefulSite(origin1),
      /*cookies=*/false, /*storage=*/false, /*cache=*/true);

  EXPECT_TRUE(
      EvalJs(shell()->web_contents(), JsReplace(kFetchScript, same_origin_url))
          .ExtractBool());
  delegate()->VerifyAndClearExpectations();
}

// Verifies that when a cross-origin subresource fetch initiated by a service
// worker receives a `Clear-Site-Data` header, the deletion filter is scoped to
// the target origin while preserving the worker's top-level site partition.
IN_PROC_BROWSER_TEST_F(ClearSiteDataHandlerBrowserTest,
                       ServiceWorkerCrossOriginFetchUsesWorkerStorageKey) {
  GURL origin1 = https_server()->GetURL("origin1.com", "/");
  GURL origin2 = https_server()->GetURL("origin2.com", "/");

  GURL url = origin1;
  AddQuery(&url, "file", "worker_setup.html");
  EXPECT_TRUE(NavigateToURL(shell(), url));
  WaitForTitle(shell(), "service worker is ready");

  const char kFetchScript[] =
      "(async () => {"
      "  const reg = await navigator.serviceWorker.ready;"
      "  return new Promise(resolve => {"
      "    const channel = new MessageChannel();"
      "    channel.port1.onmessage = e => {"
      "      resolve(e.data.status === 200 || e.data.status === 0);"
      "    };"
      "    reg.active.postMessage({action: 'fetch', url: $1, mode: 'no-cors'},"
      "                           [channel.port2]);"
      "  });"
      "})();";

  GURL cross_origin_url = https_server()->GetURL("origin2.com", "/resource");
  AddQuery(&cross_origin_url, "header", "\"storage\"");

  // Expect a deletion call for target origin `origin2.com` matching the
  // `"storage"` directive in the `Clear-Site-Data` response header. Although
  // the fetch target is cross-origin, the deletion filter's top-level site
  // partition must remain `origin1.com` (the hosting worker's site) to preserve
  // third-party partition isolation.
  delegate()->ExpectClearSiteDataCall(
      storage_partition_config(), url::Origin::Create(cross_origin_url),
      net::SchemefulSite(origin1),
      /*cookies=*/false, /*storage=*/true, /*cache=*/false);

  EXPECT_TRUE(
      EvalJs(shell()->web_contents(), JsReplace(kFetchScript, cross_origin_url))
          .ExtractBool());
  delegate()->VerifyAndClearExpectations();
}

// Tests that Clear-Site-Data is only executed on a resource fetch
// if credentials are allowed in that fetch.

// Crashes on Win only. https://crbug.com/741189
#if BUILDFLAG(IS_WIN)
#define MAYBE_Credentials DISABLED_Credentials
#else
#define MAYBE_Credentials Credentials
#endif
IN_PROC_BROWSER_TEST_F(ClearSiteDataHandlerBrowserTest, MAYBE_Credentials) {
  GURL page_template = https_server()->GetURL("origin1.com", "/");
  GURL same_origin_resource =
      https_server()->GetURL("origin1.com", "/resource");
  GURL different_origin_resource =
      https_server()->GetURL("origin2.com", "/resource");

  AddQuery(&same_origin_resource, "header", kClearCookiesHeader);
  AddQuery(&different_origin_resource, "header", kClearCookiesHeader);

  const struct TestCase {
    bool same_origin;
    std::string credentials;
    bool should_run;
    bool override_partition_key_cross_site;
  } kTestCases[] = {
      {true, "", true, false},
      {true, "omit", false, false},
      {true, "same-origin", true, false},
      {true, "include", true, false},
      {false, "", false, false},
      {false, "omit", false, false},
      {false, "same-origin", false, false},
      {false, "include", true, true},
  };

  for (const TestCase& test_case : kTestCases) {
    const GURL& resource = test_case.same_origin ? same_origin_resource
                                                 : different_origin_resource;
    std::string credentials =
        test_case.credentials.empty()
            ? ""
            : "credentials: '" + test_case.credentials + "'";

    // Fetch a resource. Note that the script also handles fetch() error which
    // might be thrown for third-party fetches because of missing
    // Access-Control-Allow-Origin. However, that only affects the visibility
    // of the response; the header will still be processed.
    std::string content = base::StringPrintf(
        "<html><head></head><body><script>"
        "fetch('%s', {%s})"
        ".then(function() { document.title = 'done'; })"
        ".catch(function() { document.title = 'done'; })"
        "</script></body></html>",
        resource.spec().c_str(), credentials.c_str());

    GURL page = page_template;
    AddQuery(&page, "html", content);

    if (test_case.should_run)
      delegate()->ExpectClearSiteDataCookiesCall(
          storage_partition_config(), url::Origin::Create(resource),
          /*override_partition_key_cross_site=*/
          test_case.override_partition_key_cross_site,
          net::SchemefulSite(page));

    EXPECT_TRUE(NavigateToURL(shell(), page));
    WaitForTitle(shell(), "done");
    delegate()->VerifyAndClearExpectations();
  }
}

// Tests that the credentials flag is correctly taken into account when it
// interpretation changes after redirect.
IN_PROC_BROWSER_TEST_F(ClearSiteDataHandlerBrowserTest, CredentialsOnRedirect) {
  auto urls = std::to_array<GURL, 2>({
      https_server()->GetURL("origin1.com", "/image.png"),
      https_server()->GetURL("origin2.com", "/image.png"),
  });

  AddQuery(&urls[0], "header", kClearCookiesHeader);
  AddQuery(&urls[1], "header", kClearCookiesHeader);

  AddQuery(&urls[0], "redirect", urls[1].spec());

  // Fetch a resource on origin1.com, which will redirect to origin2.com.
  // Both URLs will respond with Clear-Site-Data. Since the credentials mode is
  // 'same-origin', the LOAD_DO_NOT_SAVE_COOKIES flag will be set while
  // processing the response from origin1.com, but not while processing the
  // response from origin2.com. Therefore, the deletion will only be executed
  // for origin1.com.
  //
  // Note that the script also handles fetch() error which might be thrown for
  // third-party fetches because of missing Access-Control-Allow-Origin.
  // However, that only affects the visibility of the response; the header will
  // still be processed.
  std::string content = base::StringPrintf(
      "<html><head></head><body><script>"
      "fetch('%s', {'credentials': 'same-origin'})"
      ".then(function() { document.title = 'done'; })"
      ".catch(function() { document.title = 'done'; })"
      "</script></body></html>",
      urls[0].spec().c_str());

  delegate()->ExpectClearSiteDataCookiesCall(storage_partition_config(),
                                             url::Origin::Create(urls[0]));

  GURL page = https_server()->GetURL("origin1.com", "/");
  AddQuery(&page, "html", content);

  EXPECT_TRUE(NavigateToURL(shell(), page));
  WaitForTitle(shell(), "done");
  delegate()->VerifyAndClearExpectations();
}

// Tests that ClearSiteData() is called for the correct data types.
IN_PROC_BROWSER_TEST_F(ClearSiteDataHandlerBrowserTest, Types) {
  GURL base_url = https_server()->GetURL("example.com", "/");

  const struct TestCase {
    const char* value;
    bool remove_cookies;
    bool remove_storage;
    bool remove_cache;
  } kTestCases[] = {
      {"\"cookies\"", true, false, false},
      {"\"storage\"", false, true, false},
      {"\"cache\"", false, false, true},
      {"\"cookies\", \"storage\"", true, true, false},
      {"\"cookies\", \"cache\"", true, false, true},
      {"\"storage\", \"cache\"", false, true, true},
      {"\"cookies\", \"storage\", \"cache\"", true, true, true},
  };

  for (const TestCase& test_case : kTestCases) {
    GURL url = base_url;
    AddQuery(&url, "header", test_case.value);

    delegate()->ExpectClearSiteDataCall(
        storage_partition_config(), url::Origin::Create(url),
        net::SchemefulSite(url), test_case.remove_cookies,
        test_case.remove_storage, test_case.remove_cache);

    EXPECT_TRUE(NavigateToURL(shell(), url));

    delegate()->VerifyAndClearExpectations();
  }
}

// Integration test for the deletion of cookies.
IN_PROC_BROWSER_TEST_F(ClearSiteDataHandlerBrowserTest,
                       CookiesIntegrationTest) {
  AddCookie(https_server()->GetURL("origin1.com", "/abc"));
  AddCookie(https_server()->GetURL("subdomain.origin1.com", "/"));
  AddCookie(https_server()->GetURL("origin2.com", "/def"));
  AddCookie(https_server()->GetURL("subdomain.origin2.com", "/"));

  // There are four cookies on two eTLD+1s.
  net::CookieList cookies = GetCookies();
  EXPECT_EQ(4u, cookies.size());

  // Let Clear-Site-Data delete the "cookies" of "origin1.com".
  GURL url = https_server()->GetURL("origin1.com", "/clear-site-data");
  AddQuery(&url, "header", kClearCookiesHeader);
  EXPECT_TRUE(NavigateToURL(shell(), url));

  // Only the "origin2.com" eTLD now has cookies.
  cookies = GetCookies();
  ASSERT_EQ(2u, cookies.size());
  EXPECT_EQ(cookies[0].Domain(), "origin2.com");
  EXPECT_EQ(cookies[1].Domain(), "subdomain.origin2.com");
}

IN_PROC_BROWSER_TEST_F(ClearSiteDataHandlerBrowserTest,
                       ThirdPartyCookieBlocking) {
  // First disable third-party cookie blocking.
  network::mojom::CookieManager* cookie_manager =
      storage_partition()->GetCookieManagerForBrowserProcess();
  cookie_manager->BlockThirdPartyCookies(false);

  // When third-party cookie blocking is disabled, both cookies should be
  // cleared.
  AddCookie(https_server()->GetURL("origin1.com", "/"));
  AddCookie(https_server()->GetURL("origin1.com", "/"),
            net::CookiePartitionKey::FromURLForTesting(
                GURL("https://origin2.com"),
                net::CookiePartitionKey::AncestorChainBit::kCrossSite));

  GURL url = https_server()->GetURL("origin2.com", "/");
  EXPECT_TRUE(NavigateToURL(shell(), url));

  GURL csd_url = https_server()->GetURL("origin1.com", "/clear-site-data");
  AddQuery(&csd_url, "header", kClearCookiesHeader);
  std::string origin = url.spec();
  // Pop the last character to remove trailing /.
  origin.erase(origin.size() - 1);
  AddQuery(&csd_url, "access-control-allow-origin", origin);

  // Script that makes a cross-site subresource request that responds with
  // Clear-Site-Data.
  std::string script =
      "fetch('" + csd_url.spec() + "', {credentials: 'include'})";
  script += ".then(resp => resp.ok)";
  script += ".catch(err => { console.error(err); return false; });";

  EXPECT_EQ(true, EvalJs(shell()->web_contents(), script));

  auto cookies = GetCookies();
  ASSERT_EQ(0u, cookies.size());

  // Now enable third-party cookie blocking.
  cookie_manager->BlockThirdPartyCookies(true);

  // Unpartitioned cookie, should not be removed.
  AddCookie(https_server()->GetURL("origin1.com", "/"));
  // Partitioned cookie set in the partition we are clearing, should still
  // be removed.
  AddCookie(https_server()->GetURL("origin1.com", "/"),
            net::CookiePartitionKey::FromURLForTesting(
                GURL("https://origin2.com"),
                net::CookiePartitionKey::AncestorChainBit::kCrossSite));

  EXPECT_EQ(true, EvalJs(shell()->web_contents(), script));

  cookies = GetCookies();
  ASSERT_EQ(1u, cookies.size());
  EXPECT_FALSE(cookies[0].IsPartitioned());
}

// Integration test for the unregistering of service workers.
IN_PROC_BROWSER_TEST_F(ClearSiteDataHandlerBrowserTest,
                       StorageServiceWorkersIntegrationTest) {
  StoragePartition* partition = storage_partition();
  net::EmbeddedTestServer* server = https_server();

  browsing_data_browsertest_utils::AddServiceWorker("origin1.com", partition,
                                                    server);
  browsing_data_browsertest_utils::AddServiceWorker("origin2.com", partition,
                                                    server);

  // There are two service workers installed on two origins.
  std::vector<StorageUsageInfo> service_workers =
      browsing_data_browsertest_utils::GetServiceWorkers(partition);
  EXPECT_EQ(2u, service_workers.size());

  // Navigate to a URL within the scope of "origin1.com" which responds with
  // a Clear-Site-Data header. Verify that this did NOT remove the service
  // worker for "origin1.com", as the header would not be respected outside
  // of the scope.
  GURL url = server->GetURL("origin1.com", "/anything-in-the-scope");
  AddQuery(&url, "header", "\"storage\"");
  EXPECT_TRUE(NavigateToURL(shell(), url));
  service_workers =
      browsing_data_browsertest_utils::GetServiceWorkers(partition);
  EXPECT_EQ(2u, service_workers.size());

  // This time, we will navigate to a URL on "origin1.com" that is not handled
  // by the serice worker, but results in a network request. One such resource
  // not handled by "worker.js" is the path "resource".
  // The header will be respected and the worker deleted.
  url = server->GetURL("origin1.com", "/resource");
  AddQuery(&url, "header", "\"storage\"");
  EXPECT_TRUE(NavigateToURL(shell(), url));

  // Only "origin2.com" now has a service worker.
  service_workers =
      browsing_data_browsertest_utils::GetServiceWorkers(partition);
  ASSERT_EQ(1u, service_workers.size());
  EXPECT_EQ(service_workers[0].storage_key.origin().GetURL(),
            server->GetURL("origin2.com", "/"));

  // TODO(msramek): Test that the service worker update ping also deletes
  // the service worker.
}

// TODO(msramek): Add integration tests for other storage data types, such as
// local storage, indexed DB, etc.

// Disabled due to flakiness. See https://crbug.com/894572.
// Integration test for the deletion of cache entries.
IN_PROC_BROWSER_TEST_F(ClearSiteDataHandlerBrowserTest,
                       DISABLED_CacheIntegrationTest) {
  GURL url1 = GetURLForHTTPSHost1("/cachetime/foo");
  GURL url2 = GetURLForHTTPSHost1("/cachetime/bar");
  GURL url3 = GetURLForHTTPSHost2("/cachetime/foo");
  GURL url4 = GetURLForHTTPSHost2("/cachetime/bar");

  // Load the url to create cache entries.
  CreateCacheEntry(url1);
  CreateCacheEntry(url2);
  CreateCacheEntry(url3);
  CreateCacheEntry(url4);

  // There are four cache entries on two origins.
  EXPECT_TRUE(TestCacheEntry(url1));
  EXPECT_TRUE(TestCacheEntry(url2));
  EXPECT_TRUE(TestCacheEntry(url3));
  EXPECT_TRUE(TestCacheEntry(url4));

  // Let Clear-Site-Data delete the "cache" of HTTPS host 2.
  GURL url = GetURLForHTTPSHost2("/clear-site-data");
  AddQuery(&url, "header", "\"cache\"");
  EXPECT_TRUE(NavigateToURL(shell(), url));

  // Only HTTPS host 1 now has cache entries.
  EXPECT_TRUE(TestCacheEntry(url1));
  EXPECT_TRUE(TestCacheEntry(url2));
  EXPECT_FALSE(TestCacheEntry(url3));
  EXPECT_FALSE(TestCacheEntry(url4));
}

// Tests that closing the tab right after executing Clear-Site-Data does
// not crash.
IN_PROC_BROWSER_TEST_F(ClearSiteDataHandlerBrowserTest, ClosedTab) {
  GURL url = https_server()->GetURL("example.com", "/");
  AddQuery(&url, "header", kClearCookiesHeader);
  shell()->LoadURL(url);
  shell()->Close();
}

// Tests that sending Clear-Site-Data during a service worker installation
// results in the service worker not installed. (see crbug.com/898465)
IN_PROC_BROWSER_TEST_F(ClearSiteDataHandlerBrowserTest,
                       ClearSiteDataDuringServiceWorkerInstall) {
  GURL url = embedded_test_server()->GetURL("127.0.0.1", "/");
  AddQuery(&url, "file", "worker_test.html");
  EXPECT_TRUE(NavigateToURL(shell(), url));
  delegate()->ExpectClearSiteDataCall(
      storage_partition_config(), url::Origin::Create(url),
      net::SchemefulSite(url), false, true, false);
  SetClearSiteDataHeader("\"storage\"");
  EXPECT_FALSE(RunScriptAndGetBool("installServiceWorker()"));
  delegate()->VerifyAndClearExpectations();
  EXPECT_FALSE(RunScriptAndGetBool("hasServiceWorker()"));

  // Install the service worker again without CSD header to verify that
  // future network requests are not broken and the service worker
  // installs correctly.
  SetClearSiteDataHeader("");
  EXPECT_TRUE(RunScriptAndGetBool("installServiceWorker()"));
  delegate()->VerifyAndClearExpectations();
  EXPECT_TRUE(RunScriptAndGetBool("hasServiceWorker()"));
}

// Tests that sending Clear-Site-Data during a service worker update
// removes the service worker. (see crbug.com/898465)
IN_PROC_BROWSER_TEST_F(ClearSiteDataHandlerBrowserTest,
                       ClearSiteDataDuringServiceWorkerUpdate) {
  GURL url = embedded_test_server()->GetURL("127.0.0.1", "/");
  AddQuery(&url, "file", "worker_test.html");
  EXPECT_TRUE(NavigateToURL(shell(), url));
  // Install a service worker.
  EXPECT_TRUE(RunScriptAndGetBool("installServiceWorker()"));
  delegate()->VerifyAndClearExpectations();
  // Update the service worker and send C-S-D during update.
  delegate()->ExpectClearSiteDataCall(
      storage_partition_config(), url::Origin::Create(url),
      net::SchemefulSite(url), false, true, false);

  base::RunLoop loop;
  auto* remover = browser_context()->GetBrowsingDataRemover();
  remover->SetWouldCompleteCallbackForTesting(
      base::BindLambdaForTesting([&](base::OnceClosure callback) {
        std::move(callback).Run();
        loop.Quit();
      }));

  SetClearSiteDataHeader("\"storage\"");
  // Expect the update to fail and the service worker to be removed.
  EXPECT_FALSE(RunScriptAndGetBool("updateServiceWorker()"));
  delegate()->VerifyAndClearExpectations();
  loop.Run();

  // Notify crbug.com/912313 if the test fails here again.
  EXPECT_FALSE(RunScriptAndGetBool("hasServiceWorker()"));
}

enum TestScenario {
  NoFeaturesActivated,
  StorageBucketsActivated,
  ThirdPartyStoragePartitioningActivated,
  AllFeaturesActivated,
};

class ClearSiteDataHandlerStorageBucketsBrowserTest
    : public ClearSiteDataHandlerBrowserTest,
      public testing::WithParamInterface<TestScenario> {
 public:
  ClearSiteDataHandlerStorageBucketsBrowserTest() {
    enum TestScenario test_scenario = GetParam();
    std::vector<base::test::FeatureRef> activated_features = {};

    switch (test_scenario) {
      case NoFeaturesActivated:
        break;

      case StorageBucketsActivated:
        activated_features.push_back(blink::features::kStorageBuckets);
        break;

      case ThirdPartyStoragePartitioningActivated:
        activated_features.push_back(
            net::features::kThirdPartyStoragePartitioning);
        break;

      case AllFeaturesActivated:
        activated_features.push_back(blink::features::kStorageBuckets);
        activated_features.push_back(
            net::features::kThirdPartyStoragePartitioning);
        break;
    }

    feature_list_.InitWithFeatures(activated_features, {});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

INSTANTIATE_TEST_SUITE_P(StorageBucketsIntegrationTestSuite,
                         ClearSiteDataHandlerStorageBucketsBrowserTest,
                         testing::Values(NoFeaturesActivated,
                                         StorageBucketsActivated,
                                         ThirdPartyStoragePartitioningActivated,
                                         AllFeaturesActivated));

// Integration test for the deletion of storage buckets.
IN_PROC_BROWSER_TEST_P(ClearSiteDataHandlerStorageBucketsBrowserTest,
                       StorageBucketsIntegrationTest) {
  GURL url = https_server()->GetURL("127.0.0.1", "/");

  const auto storage_key =
      blink::StorageKey::CreateFirstParty(url::Origin::Create(url));

  StorageBucketClearSiteDataTester tester(storage_partition());
  tester.CreateBucketForTesting(
      storage_key, "drafts",
      base::BindOnce(
          [](storage::QuotaErrorOr<storage::BucketInfo> error_or_bucket_info) {
          }));
  tester.CreateBucketForTesting(
      storage_key, "inbox",
      base::BindOnce(
          [](storage::QuotaErrorOr<storage::BucketInfo> error_or_bucket_info) {
          }));
  tester.CreateBucketForTesting(
      storage_key, "attachments",
      base::BindOnce(
          [](storage::QuotaErrorOr<storage::BucketInfo> error_or_bucket_info) {
          }));

  AddQuery(&url, "header", "\"storage:drafts\", \"storage:attachments\"");
  EXPECT_TRUE(NavigateToURL(shell(), url));

  tester.GetBucketsForStorageKey(
      storage_key,
      base::BindOnce([](storage::QuotaErrorOr<std::set<storage::BucketInfo>>
                            error_or_buckets) {
        EXPECT_EQ(base::FeatureList::IsEnabled(blink::features::kStorageBuckets)
                      ? 1u
                      : 3u,
                  error_or_buckets.value().size());
      }));

  delegate()->VerifyAndClearExpectations();
}

// Verifies that when a keepalive fetch receives a `Clear-Site-Data` response
// after the initiating frame has been destroyed, the deletion filter remains
// scoped to the initiating frame's `blink::StorageKey` partition rather than
// falling back to an unpartitioned deletion scope.
IN_PROC_BROWSER_TEST_F(ClearSiteDataHandlerBrowserTest,
                       KeepAliveFetchAfterFrameDestroyedScopesToPartition) {
  StoragePartition* partition = storage_partition();
  net::EmbeddedTestServer* server = https_server();

  browsing_data_browsertest_utils::AddServiceWorker("origin2.com", partition,
                                                    server);
  ASSERT_EQ(
      1u, browsing_data_browsertest_utils::GetServiceWorkers(partition).size());

  GURL csd_url = server->GetURL("origin2.com", "/resource");
  AddQuery(&csd_url, "header", "\"storage\"");
  AddQuery(&csd_url, "defer", "1");

  static constexpr struct {
    const char* main_frame_host;
    const char* subframe_host;
    bool override_partition_key_cross_site;
    size_t expected_remaining_workers;
  } kTestCases[] = {
      // Cross-site keepalive fetch from a same-site subframe (`origin1.com` in
      // `origin1.com`) to `origin2.com`.
      {"origin1.com", "origin1.com", false, 1u},
      // Keepalive fetch from a cross-site subframe (`origin2.com` in
      // `origin1.com`) to `origin2.com`.
      {"origin1.com", "origin2.com", false, 1u},
      // Keepalive fetch from a cross-site subframe (`origin1.com` in
      // `origin2.com`) to `origin2.com`.
      {"origin2.com", "origin1.com", true, 1u},
      // First-party keepalive fetch (`origin2.com` in `origin2.com`) to
      // `origin2.com` clears `origin2.com`'s first-party storage.
      {"origin2.com", "origin2.com", false, 0u},
  };

  for (const auto& test_case : kTestCases) {
    GURL subframe_url = server->GetURL(test_case.subframe_host, "/resource");
    GURL main_url = server->GetURL(test_case.main_frame_host, "/resource");
    AddQuery(&main_url, "html",
             "<html><body><iframe src=\"" + subframe_url.spec() +
                 "\"></iframe></body></html>");
    ASSERT_TRUE(NavigateToURL(shell(), main_url));

    RenderFrameHost* main_rfh = shell()->web_contents()->GetPrimaryMainFrame();
    RenderFrameHostWrapper subframe_rfh(ChildFrameAt(main_rfh, 0));
    ASSERT_TRUE(subframe_rfh);

    base::test::TestFuture<base::OnceClosure> deferred_response;
    DeferNextResponse(deferred_response.GetCallback());
    ASSERT_TRUE(ExecJs(
        subframe_rfh.get(),
        JsReplace("void fetch($1, {keepalive: true, credentials: 'include', "
                  "mode: 'no-cors'}).catch(() => {});",
                  csd_url)));
    base::OnceClosure send_response = deferred_response.Take();

    ASSERT_TRUE(ExecJs(main_rfh, "document.querySelector('iframe').remove();"));
    ASSERT_TRUE(subframe_rfh.WaitUntilRenderFrameDeleted());
    ASSERT_TRUE(subframe_rfh.IsDestroyed());

    delegate()->ExpectClearSiteDataCall(
        storage_partition_config(), url::Origin::Create(csd_url),
        net::SchemefulSite(main_url), /*cookies=*/false, /*storage=*/true,
        /*cache=*/false, test_case.override_partition_key_cross_site);

    base::RunLoop loop;
    browser_context()
        ->GetBrowsingDataRemover()
        ->SetWouldCompleteCallbackForTesting(
            base::BindLambdaForTesting([&](base::OnceClosure callback) {
              std::move(callback).Run();
              loop.Quit();
            }));
    std::move(send_response).Run();
    loop.Run();
    browser_context()
        ->GetBrowsingDataRemover()
        ->SetWouldCompleteCallbackForTesting(base::NullCallback());
    delegate()->VerifyAndClearExpectations();

    EXPECT_EQ(
        test_case.expected_remaining_workers,
        browsing_data_browsertest_utils::GetServiceWorkers(partition).size());
  }
}

// Verifies that when a cross-site subframe fetches a resource of the top-level
// site, a `Clear-Site-Data` response is scoped to the subframe's third-party
// partition and doesn't clear the top-level site's first-party storage.
IN_PROC_BROWSER_TEST_F(ClearSiteDataHandlerBrowserTest,
                       CrossSiteSubframeFetchOfTopLevelSiteScopesToPartition) {
  StoragePartition* partition = storage_partition();
  net::EmbeddedTestServer* server = https_server();

  browsing_data_browsertest_utils::AddServiceWorker("origin2.com", partition,
                                                    server);
  ASSERT_EQ(
      1u, browsing_data_browsertest_utils::GetServiceWorkers(partition).size());

  GURL csd_url = server->GetURL("origin2.com", "/resource");
  AddQuery(&csd_url, "header", "\"storage\"");

  GURL subframe_url = server->GetURL("origin1.com", "/");
  GURL main_url = server->GetURL("origin2.com", "/resource");
  AddQuery(&main_url, "html",
           "<html><body><iframe src=\"" + subframe_url.spec() +
               "\"></iframe></body></html>");
  ASSERT_TRUE(NavigateToURL(shell(), main_url));

  RenderFrameHost* subframe_rfh =
      ChildFrameAt(shell()->web_contents()->GetPrimaryMainFrame(), 0);
  ASSERT_TRUE(subframe_rfh);

  delegate()->ExpectClearSiteDataCall(
      storage_partition_config(), url::Origin::Create(csd_url),
      net::SchemefulSite(main_url),
      /*cookies=*/false, /*storage=*/true, /*cache=*/false,
      /*override_partition_key_cross_site=*/true);

  ASSERT_TRUE(
      ExecJs(subframe_rfh,
             JsReplace("fetch($1, {credentials: 'include', mode: 'no-cors'})",
                       csd_url)));
  delegate()->VerifyAndClearExpectations();

  EXPECT_EQ(
      1u, browsing_data_browsertest_utils::GetServiceWorkers(partition).size());
}

// Verifies that when a cross-site keepalive fetch redirects to an origin
// serving `Clear-Site-Data: "storage"` after the initiating document and frame
// have unloaded, deletion remains scoped to the initiator's third-party
// partition rather than clearing the target origin's first-party localStorage
// or IndexedDB.
IN_PROC_BROWSER_TEST_F(
    ClearSiteDataHandlerBrowserTest,
    KeepAliveCrossSiteFetchAfterUnloadScopesToInitiatorPartition) {
  const GURL origin1_url = https_server()->GetURL("origin1.com", "/");
  const GURL origin2_url = https_server()->GetURL("origin2.com", "/");

  // 1. Populate first-party localStorage and IndexedDB on origin2.com.
  ASSERT_TRUE(NavigateToURL(shell(), origin2_url));
  ASSERT_TRUE(
      ExecJs(shell()->web_contents(),
             "localStorage.setItem('sample_key', 'first_party_data');"));
  ASSERT_EQ(true, EvalJs(shell()->web_contents(), R"(
    new Promise((resolve, reject) => {
      const openReq = indexedDB.open('sample_db', 1);
      openReq.onupgradeneeded = () => {
        openReq.result.createObjectStore('notes');
      };
      openReq.onerror = () => reject(openReq.error);
      openReq.onsuccess = () => {
        const db = openReq.result;
        const tx = db.transaction('notes', 'readwrite');
        tx.objectStore('notes').put('first_party_note', 'n1');
        tx.oncomplete = () => { db.close(); resolve(true); };
        tx.onerror = () => reject(tx.error);
      };
    });
  )"));

  // 2. Populate third-party localStorage for origin2.com partitioned under
  // origin1.com.
  GURL origin1_with_iframe = origin1_url;
  AddQuery(&origin1_with_iframe, "html",
           "<html><body><iframe src=\"" + origin2_url.spec() +
               "\"></iframe></body></html>");
  ASSERT_TRUE(NavigateToURL(shell(), origin1_with_iframe));
  RenderFrameHost* child_rfh =
      ChildFrameAt(shell()->web_contents()->GetPrimaryMainFrame(), 0);
  ASSERT_TRUE(child_rfh);
  ASSERT_TRUE(ExecJs(
      child_rfh, "localStorage.setItem('sample_key', 'partitioned_data');"));
  EXPECT_EQ("partitioned_data",
            EvalJs(child_rfh, "localStorage.getItem('sample_key');"));

  ASSERT_TRUE(NavigateToURL(shell(), GURL(url::kAboutBlankURL)));

  // 3. In a separate window on origin1.com, start a credentialed keepalive
  // fetch, close the window, and wait for its RenderFrameHost to be destroyed
  // before redirecting to origin2.com's Clear-Site-Data endpoint.
  Shell* initiator_shell = CreateBrowser();
  ASSERT_TRUE(NavigateToURL(initiator_shell, origin1_url));
  RenderFrameDeletedObserver rfh_deleted_observer(
      initiator_shell->web_contents()->GetPrimaryMainFrame());

  GURL csd_target_url =
      https_server()->GetURL("origin2.com", "/clear-site-data");
  AddQuery(&csd_target_url, "header", "\"storage\"");

  GURL delayed_url = https_server()->GetURL("origin1.com", "/resource");
  AddQuery(&delayed_url, "defer", "1");
  AddQuery(&delayed_url, "redirect", csd_target_url.spec());

  base::test::TestFuture<base::OnceClosure> deferred_response;
  DeferNextResponse(deferred_response.GetCallback());
  ASSERT_TRUE(ExecJs(
      initiator_shell->web_contents(),
      JsReplace("void fetch($1, {mode: 'no-cors', credentials: 'include', "
                "keepalive: true});",
                delayed_url)));

  base::OnceClosure send_response = deferred_response.Take();
  initiator_shell->Close();
  rfh_deleted_observer.WaitUntilDeleted();
  ASSERT_TRUE(rfh_deleted_observer.deleted());

  delegate()->ExpectClearSiteDataCall(
      storage_partition_config(), url::Origin::Create(origin2_url),
      net::SchemefulSite(origin1_url), /*cookies=*/false, /*storage=*/true,
      /*cache=*/false);

  base::test::TestFuture<base::OnceClosure> clear_complete;
  browser_context()
      ->GetBrowsingDataRemover()
      ->SetWouldCompleteCallbackForTesting(
          clear_complete.GetRepeatingCallback());
  std::move(send_response).Run();
  clear_complete.Take().Run();
  browser_context()
      ->GetBrowsingDataRemover()
      ->SetWouldCompleteCallbackForTesting(base::NullCallback());
  delegate()->VerifyAndClearExpectations();

  // 4. Verify origin2.com's first-party localStorage and IndexedDB were
  // preserved while its partition under origin1.com was cleared.
  ASSERT_TRUE(NavigateToURL(shell(), origin2_url));
  EXPECT_EQ("first_party_data", EvalJs(shell()->web_contents(),
                                       "localStorage.getItem('sample_key');"));
  EXPECT_EQ("first_party_note", EvalJs(shell()->web_contents(), R"(
    new Promise((resolve, reject) => {
      const openReq = indexedDB.open('sample_db', 1);
      openReq.onupgradeneeded = () => {
        openReq.result.createObjectStore('notes');
      };
      openReq.onerror = () => reject(openReq.error);
      openReq.onsuccess = () => {
        const db = openReq.result;
        const tx = db.transaction('notes', 'readonly');
        const getReq = tx.objectStore('notes').get('n1');
        getReq.onsuccess = () => {
          db.close();
          resolve(getReq.result ?? '');
        };
        getReq.onerror = () => reject(tx.error);
      };
    });
  )"));

  ASSERT_TRUE(NavigateToURL(shell(), origin1_with_iframe));
  child_rfh = ChildFrameAt(shell()->web_contents()->GetPrimaryMainFrame(), 0);
  ASSERT_TRUE(child_rfh);
  EXPECT_EQ(base::Value(),
            EvalJs(child_rfh, "localStorage.getItem('sample_key');"));
}

// Verifies that when a cross-site page initiates a keepalive fetch and the same
// tab navigates directly to the target origin before the response arrives
// (leaving `current_frame_host()` on the target origin while the initiator may
// remain in BackForwardCache), deletion remains scoped to the initiator's
// partition.
IN_PROC_BROWSER_TEST_F(
    ClearSiteDataHandlerBrowserTest,
    KeepAliveCrossSiteAfterSameTabNavigationToTargetPreservesFirstPartyStorage) {
  const GURL origin1_url = https_server()->GetURL("origin1.com", "/");
  const GURL origin2_url = https_server()->GetURL("origin2.com", "/");

  ASSERT_TRUE(NavigateToURL(shell(), origin2_url));
  ASSERT_TRUE(
      ExecJs(shell()->web_contents(),
             "localStorage.setItem('sample_key', 'first_party_data');"));

  ASSERT_TRUE(NavigateToURL(shell(), origin1_url));

  GURL csd_target_url =
      https_server()->GetURL("origin2.com", "/clear-site-data");
  AddQuery(&csd_target_url, "header", "\"storage\"");

  GURL delayed_url = https_server()->GetURL("origin1.com", "/resource");
  AddQuery(&delayed_url, "defer", "1");
  AddQuery(&delayed_url, "redirect", csd_target_url.spec());

  base::test::TestFuture<base::OnceClosure> deferred_response;
  DeferNextResponse(deferred_response.GetCallback());
  ASSERT_TRUE(ExecJs(shell()->web_contents(),
                     JsReplace("void fetch($1, {mode: 'no-cors', credentials: "
                               "'include', keepalive: true});",
                               delayed_url)));
  base::OnceClosure send_response = deferred_response.Take();

  // Navigate the same tab directly to origin2.com before answering.
  ASSERT_TRUE(NavigateToURL(shell(), origin2_url));

  delegate()->ExpectClearSiteDataCall(
      storage_partition_config(), url::Origin::Create(origin2_url),
      net::SchemefulSite(origin1_url), /*cookies=*/false, /*storage=*/true,
      /*cache=*/false);

  base::test::TestFuture<base::OnceClosure> clear_complete;
  browser_context()
      ->GetBrowsingDataRemover()
      ->SetWouldCompleteCallbackForTesting(
          clear_complete.GetRepeatingCallback());
  std::move(send_response).Run();
  clear_complete.Take().Run();
  browser_context()
      ->GetBrowsingDataRemover()
      ->SetWouldCompleteCallbackForTesting(base::NullCallback());
  delegate()->VerifyAndClearExpectations();

  ASSERT_TRUE(NavigateToURL(shell(), origin2_url));
  EXPECT_EQ("first_party_data", EvalJs(shell()->web_contents(),
                                       "localStorage.getItem('sample_key');"));
}

// Verifies that an opaque-origin `data:` dedicated worker created by a
// first-party page scopes `Clear-Site-Data: "storage"` to its cross-site worker
// StorageKey rather than clearing the creator page's first-party storage.
IN_PROC_BROWSER_TEST_F(ClearSiteDataHandlerBrowserTest,
                       DataUrlDedicatedWorkerFetchScopesToCrossSitePartition) {
  GURL origin1_url = https_server()->GetURL("origin1.com", "/");
  AddQuery(&origin1_url, "html", "<html><body></body></html>");
  ASSERT_TRUE(NavigateToURL(shell(), origin1_url));
  ASSERT_TRUE(
      ExecJs(shell()->web_contents(),
             "localStorage.setItem('sample_key', 'first_party_data');"));

  GURL csd_url = https_server()->GetURL("origin1.com", "/clear-site-data");
  AddQuery(&csd_url, "header", "\"storage\"");

  delegate()->ExpectClearSiteDataCall(
      storage_partition_config(), url::Origin::Create(origin1_url),
      net::SchemefulSite(origin1_url), /*cookies=*/false, /*storage=*/true,
      /*cache=*/false, /*override_partition_key_cross_site=*/true);

  EXPECT_EQ("done", EvalJs(shell()->web_contents(), JsReplace(R"(
    new Promise((resolve, reject) => {
      const code = 'fetch(' + JSON.stringify($1) +
          ', {mode: "no-cors", credentials: "include"})' +
          '.finally(() => postMessage("done"));';
      const worker =
          new Worker('data:text/javascript,' + encodeURIComponent(code));
      worker.onmessage = e => resolve(e.data);
      worker.onerror = err => reject(err);
    });
  )",
                                                              csd_url)));
  delegate()->VerifyAndClearExpectations();

  EXPECT_EQ("first_party_data", EvalJs(shell()->web_contents(),
                                       "localStorage.getItem('sample_key');"));
}

}  // namespace content
