// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "services/network/public/cpp/connection_allowlist.h"

#include <memory>
#include <optional>
#include <ranges>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/command_line.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/strings/strcat.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "base/unguessable_token.h"
#include "base/values.h"
#include "content/browser/devtools/protocol/audits.h"
#include "content/browser/preloading/prefetch/prefetch_key.h"
#include "content/browser/preloading/prefetch/prefetch_service.h"
#include "content/browser/preloading/prefetch/prefetch_status.h"
#include "content/browser/preloading/prerender/prerender_features.h"
#include "content/browser/renderer_host/frame_tree_node.h"
#include "content/browser/renderer_host/navigation_request.h"
#include "content/browser/renderer_host/render_frame_host_impl.h"
#include "content/browser/service_worker/service_worker_context_core.h"
#include "content/browser/service_worker/service_worker_context_wrapper.h"
#include "content/browser/service_worker/service_worker_version.h"
#include "content/browser/storage_partition_impl.h"
#include "content/browser/webid/fake_dialog_controller.h"
#include "content/browser/webid/request_service.h"
#include "content/browser/webid/test/webid_test_content_browser_client.h"
#include "content/browser/webid/webid_utils.h"
#include "content/common/features.h"
#include "content/public/browser/back_forward_cache.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/navigation_throttle.h"
#include "content/public/browser/navigation_throttle_registry.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/browser/webid/email_verifier.h"
#include "content/public/browser/webid/federated_identity_permission_context_delegate.h"
#include "content/public/common/content_features.h"
#include "content/public/common/content_switches.h"
#include "content/public/common/page_type.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/content_browser_test.h"
#include "content/public/test/content_browser_test_content_browser_client.h"
#include "content/public/test/content_browser_test_utils.h"
#include "content/public/test/navigation_handle_observer.h"
#include "content/public/test/prerender_test_util.h"
#include "content/public/test/service_worker_test_helpers.h"
#include "content/public/test/simple_url_loader_test_helper.h"
#include "content/public/test/test_devtools_protocol_client.h"
#include "content/public/test/test_navigation_observer.h"
#include "content/public/test/test_navigation_throttle_inserter.h"
#include "content/public/test/test_utils.h"
#include "content/public/test/url_loader_monitor.h"
#include "content/shell/browser/shell.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "net/base/isolation_info.h"
#include "net/base/load_flags.h"
#include "net/base/net_errors.h"
#include "net/dns/mock_host_resolver.h"
#include "net/net_buildflags.h"
#if BUILDFLAG(ENABLE_REPORTING)
#include "base/test/values_test_util.h"
#include "net/reporting/reporting_endpoint.h"
#include "net/reporting/reporting_report.h"
#include "services/network/public/mojom/reporting_service.mojom.h"
#endif  // BUILDFLAG(ENABLE_REPORTING)
#include "net/test/embedded_test_server/connection_tracker.h"
#include "net/test/embedded_test_server/controllable_http_response.h"
#include "net/test/embedded_test_server/default_handlers.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"
#include "net/test/embedded_test_server/install_default_websocket_handlers.h"
#include "net/traffic_annotation/network_traffic_annotation_test_helper.h"
#include "services/network/public/cpp/connection_allowlist_metrics.h"
#include "services/network/public/cpp/constants.h"
#include "services/network/public/cpp/features.h"
#include "services/network/public/cpp/network_switches.h"
#include "services/network/public/cpp/originating_process_id.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/cpp/simple_url_loader.h"
#include "services/network/public/mojom/network_context.mojom.h"
#include "services/network/public/mojom/url_loader_factory.mojom.h"
#include "services/network/test/test_url_loader_client.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_map.h"
#include "third_party/abseil-cpp/absl/strings/str_format.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/notifications/platform_notification_data.h"
#include "third_party/blink/public/common/service_worker/service_worker_status_code.h"
#include "third_party/blink/public/common/storage_key/storage_key.h"
#include "third_party/blink/public/common/tokens/tokens.h"
#include "third_party/blink/public/mojom/loader/resource_load_info.mojom-shared.h"
#include "third_party/blink/public/mojom/webid/email_verification_request.mojom.h"
#include "third_party/blink/public/mojom/webid/federated_request.mojom.h"
#include "url/gurl.h"
#include "url/origin.h"
#include "url/url_constants.h"

namespace content {

namespace {

using blink::mojom::EmailVerificationRequestResult;
using blink::mojom::FederatedRequestResult;
using ::testing::AnyOf;
using ::testing::Contains;
using ::testing::Field;
using ::testing::HasSubstr;
using ::testing::Matcher;
using ::testing::Not;
using ::testing::ResultOf;

constexpr char kSameOriginAllowlistedPage[] = "/response_origin.html";
constexpr char kCrossOriginAllowlistedPage[] =
    "/response_and_cross_origin.html";

// These variables are for FedCM API and Email Verification Protocol tests.
constexpr char kFedCmScript[] = R"(navigator.credentials.get({
  identity: {
    providers: [{
      configURL: $1,
      clientId: '1234'
    }]
  }
}).then(
  token => 'success',
  error => error.name + ': ' + error.message
))";
constexpr char kFedCmDisconnectScript[] = R"(IdentityCredential.disconnect({
  configURL: $1,
  clientId: '1234',
  accountHint: '1234'
}).then(
  () => 'success',
  error => error.name + ': ' + error.message
))";
constexpr char kFedCmActiveModeScript[] = R"(navigator.credentials.get({
  identity: {
    mode: 'active',
    providers: [{
      configURL: $1,
      clientId: '1234'
    }]
  }
}).then(
  token => 'success',
  error => error.name + ': ' + error.message
))";
constexpr char kIdpHost[] = "b.test";
constexpr char kConfigPath[] = "/fedcm.json";
constexpr char kWellKnownPath[] = "/.well-known/web-identity";
constexpr char kTokenPath[] = "/token";
constexpr char kAvatarPath[] = "/avatar.png";
constexpr char kLoginPath[] = "/login";
constexpr char kAccountPath[] = "/accounts";
constexpr char kClientMetadataPath[] = "/client_metadata";
constexpr char kDisconnectPath[] = "/disconnect";
constexpr char kEmailVerificationWellKnownPath[] =
    "/.well-known/email-verification";
constexpr char kJwksPath[] = "/jwks";
constexpr char kDnsPath[] = "/dns";
constexpr char kAccountID[] = "1234";
constexpr char kImageBytes[] = "01010101001010101010101010101";
constexpr char kConfigFileStr[] = "config file";
constexpr char kWellKnownFileStr[] = "well-known file";
constexpr char kTokenStr[] = "id assertion endpoint";
constexpr char kAccountStr[] = "accounts endpoint";
constexpr char kRequestWillBeSent[] = "Network.requestWillBeSent";
constexpr char kRequestIdTokenHistogram[] = "Blink.FedCm.Status.RequestIdToken";
constexpr char kIdpSigninMatchHistogram[] = "Blink.FedCm.Status.IdpSigninMatch";
constexpr char kDisconnectHistogram[] = "Blink.FedCm.Status.Disconnect";
constexpr char kRequestUrl[] = "request.url";
constexpr char kRequestMethod[] = "request.method";
constexpr char kIssueAdded[] = "Audits.issueAdded";
constexpr char kIssueCode[] = "issue.code";
constexpr char kFedCMIssueReasonStr[] =
    "issue.details.federatedAuthRequestIssueDetails."
    "federatedAuthRequestIssueReason";

Matcher<WebContentsConsoleObserver::Message> HasConsoleMessage(
    const std::string& expected_substr) {
  return Field(
      &WebContentsConsoleObserver::Message::message,
      ResultOf([](const std::u16string& s) { return base::UTF16ToUTF8(s); },
               HasSubstr(expected_substr)));
}

#if BUILDFLAG(ENABLE_REPORTING)
Matcher<const base::DictValue&> HasConnectionAllowlistReport(
    std::string_view expected_connection,
    std::string_view expected_disposition) {
  return base::test::DictionaryHasValues(
      base::DictValue()
          .Set("connection", expected_connection)
          .Set("disposition", expected_disposition));
}
#endif  // BUILDFLAG(ENABLE_REPORTING)

bool IsPrerender2FallbackPrefetchSpecRulesEnabled() {
  return base::FeatureList::IsEnabled(
      features::kPrerender2FallbackPrefetchSpecRules);
}

using NotificationExpectations =
    std::vector<std::pair<std::string, std::string>>;

bool MatchesNotification(const NotificationExpectations& expectations,
                         const base::DictValue& params) {
  return std::ranges::all_of(
      expectations,
      [&params](const std::pair<std::string, std::string>& expectation) {
        const std::string* value =
            params.FindStringByDottedPath(expectation.first);
        return value ? (*value == expectation.second) : false;
      });
}

TestDevToolsProtocolClient::NotificationMatcher ExpectsNotification(
    NotificationExpectations expectations) {
  return base::BindRepeating(&MatchesNotification, std::move(expectations));
}

struct ResponseEntry {
  std::string content;
  absl::flat_hash_map<std::string, std::string> headers;
};

class ConnectionAllowlistContentBrowserClient
    : public ContentBrowserTestContentBrowserClient {
 public:
  MOCK_METHOD(void,
              LogWebFeatureForCurrentPage,
              (content::RenderFrameHost*, blink::mojom::WebFeature),
              (override));
};

// TODO(crbug.com/486121443): Once the test flakiness due to the issue in
// WebPrescientNetworkingImpl is resolved, add a test covering preconnect from
// the link header response.
class ConnectionAllowlistTest : public ContentBrowserTest {
 public:
  ConnectionAllowlistTest()
      : prerender_helper_(
            base::BindRepeating(&ConnectionAllowlistTest::GetWebContents,
                                base::Unretained(this))) {
    scoped_feature_list_.InitWithFeatures(
        /*enabled_features=*/{network::features::kConnectionAllowlists},
        /*disabled_features=*/{});
  }
  ~ConnectionAllowlistTest() override { content_browser_client_.reset(); }

  void SetUpOnMainThread() override {
    ContentBrowserTest::SetUpOnMainThread();

    prerender_helper_.RegisterServerRequestMonitor(
        embedded_https_test_server());

    host_resolver()->AddRule("*", "127.0.0.1");
    embedded_https_test_server().SetSSLConfig(
        net::EmbeddedTestServer::CERT_TEST_NAMES);
    SetupCrossSiteRedirector(&embedded_https_test_server());
    net::test_server::InstallDefaultWebSocketHandlers(
        &embedded_https_test_server());
    embedded_https_test_server().RegisterRequestHandler(base::BindRepeating(
        &ConnectionAllowlistTest::ServeResponses, base::Unretained(this)));

    content_browser_client_ =
        std::make_unique<ConnectionAllowlistContentBrowserClient>();
  }

  void RegisterResponse(const std::string& relative_url,
                        ResponseEntry&& entry) {
    response_map_[relative_url] = std::move(entry);
  }

  void UnregisterResponse(const std::string& relative_url) {
    response_map_.erase(relative_url);
  }

  WebContents* GetWebContents() { return shell()->web_contents(); }

  test::PrerenderTestHelper& prerender_helper() { return prerender_helper_; }

  bool WaitForSpeculationRulesPrefetch(const GURL& url,
                                       PrefetchContainer::LoadState load_state,
                                       PrefetchStatus prefetch_status) {
    RenderFrameHost* rfh = shell()->web_contents()->GetPrimaryMainFrame();
    PrefetchService* prefetch_service =
        PrefetchService::GetFromFrameTreeNodeId(rfh->GetFrameTreeNodeId());
    if (!prefetch_service) {
      return false;
    }

    PrefetchKey key(
        static_cast<const RenderFrameHostImpl*>(rfh)->GetDocumentToken(), url);

    return base::test::RunUntil([&]() {
      base::WeakPtr<PrefetchContainer> prefetch_container =
          prefetch_service->MatchUrl(key);

      return prefetch_container &&
             prefetch_container->GetLoadState() == load_state &&
             prefetch_container->GetPrefetchStatus() == prefetch_status;
    });
  }

  void ExpectRequestsSucceeded(URLLoaderMonitor& monitor,
                               const std::vector<GURL>& urls) {
    for (const GURL& url : urls) {
      EXPECT_EQ(monitor.WaitForRequestCompletion(url).error_code, net::OK);
    }
  }

  void ResetNetworkState(net::test_server::ConnectionTracker& tracker) {
    auto* network_context = shell()
                                ->web_contents()
                                ->GetBrowserContext()
                                ->GetDefaultStoragePartition()
                                ->GetNetworkContext();
    base::RunLoop close_all_connections_loop;
    network_context->CloseAllConnections(
        close_all_connections_loop.QuitClosure());
    close_all_connections_loop.Run();

    tracker.ResetCounts();
  }

 protected:
  std::unique_ptr<net::test_server::HttpResponse> ServeResponses(
      const net::test_server::HttpRequest& request) {
    auto it = response_map_.find(request.relative_url);
    if (it == response_map_.end()) {
      it = response_map_.find(request.GetURL().path());
    }
    if (it != response_map_.end()) {
      auto response = std::make_unique<net::test_server::BasicHttpResponse>();
      response->set_content(it->second.content);
      for (const auto& [key, value] : it->second.headers) {
        if (key == "Content-Type") {
          response->set_content_type(value);
        } else {
          response->AddCustomHeader(key, value);
        }
      }

      // Adding the required response headers for CORS requests.
      auto origin_it = request.headers.find("origin");
      if (origin_it != request.headers.end()) {
        auto mode_it = request.headers.find("sec-fetch-mode");
        if (mode_it != request.headers.end() && mode_it->second == "cors") {
          response->AddCustomHeader("Access-Control-Allow-Origin",
                                    origin_it->second);
          response->AddCustomHeader("Access-Control-Allow-Credentials", "true");
        }
      }

      return response;
    }

    return nullptr;
  }

  test::PrerenderTestHelper prerender_helper_;
  base::test::ScopedFeatureList scoped_feature_list_;
  absl::flat_hash_map<std::string, ResponseEntry> response_map_;
  std::unique_ptr<ConnectionAllowlistContentBrowserClient>
      content_browser_client_;
};

IN_PROC_BROWSER_TEST_F(ConnectionAllowlistTest, LinkPrefetch) {
  RegisterResponse(
      kSameOriginAllowlistedPage,
      ResponseEntry("<html><body>Hello</body></html>",
                    {{"Connection-Allowlist", "(response-origin)"}}));
  ASSERT_TRUE(embedded_https_test_server().Start());

  GURL main_url =
      embedded_https_test_server().GetURL("a.test", kSameOriginAllowlistedPage);
  GURL allowed_url = embedded_https_test_server().GetURL("a.test", "/allow.js");
  GURL denied_url = embedded_https_test_server().GetURL("b.test", "/deny.js");

  URLLoaderMonitor monitor;
  EXPECT_TRUE(NavigateToURL(shell(), main_url));

  EXPECT_TRUE(ExecJs(shell()->web_contents(),
                     content::JsReplace(R"(
            var allowed_link = document.createElement('link');
            allowed_link.href = $1;
            allowed_link.rel = 'prefetch';

            var denied_link = document.createElement('link');
            denied_link.href = $2;
            denied_link.rel = 'prefetch';

            document.body.appendChild(allowed_link);
            document.body.appendChild(denied_link);
          )",
                                        allowed_url, denied_url)));

  monitor.WaitForUrls({allowed_url, denied_url});
  EXPECT_EQ(monitor.WaitForRequestCompletion(denied_url).error_code,
            net::ERR_NETWORK_ACCESS_REVOKED);
  EXPECT_EQ(monitor.WaitForRequestCompletion(allowed_url).error_code, net::OK);
  std::optional<network::ResourceRequest> request =
      monitor.GetRequestInfo(allowed_url);
  ASSERT_TRUE(request.has_value());
  EXPECT_EQ(request->resource_type,
            static_cast<int>(blink::mojom::ResourceType::kPrefetch));
}

IN_PROC_BROWSER_TEST_F(ConnectionAllowlistTest, LinkHeaderPrefetch) {
  ASSERT_TRUE(embedded_https_test_server().Start());

  GURL main_url =
      embedded_https_test_server().GetURL("a.test", kSameOriginAllowlistedPage);
  GURL allowed_url = embedded_https_test_server().GetURL("a.test", "/allow.js");
  GURL denied_url = embedded_https_test_server().GetURL("b.test", "/deny.js");

  RegisterResponse(
      kSameOriginAllowlistedPage,
      ResponseEntry(
          "<html><body>Hello</body></html>",
          {{"Connection-Allowlist", "(response-origin)"},
           {"Link", absl::StrFormat("<%s>; rel=prefetch, <%s>; rel=prefetch",
                                    allowed_url.spec(), denied_url.spec())}}));

  URLLoaderMonitor monitor;
  EXPECT_TRUE(NavigateToURL(shell(), main_url));

  monitor.WaitForUrls({allowed_url, denied_url});
  EXPECT_EQ(monitor.WaitForRequestCompletion(denied_url).error_code,
            net::ERR_NETWORK_ACCESS_REVOKED);
  EXPECT_EQ(monitor.WaitForRequestCompletion(allowed_url).error_code, net::OK);
  std::optional<network::ResourceRequest> request =
      monitor.GetRequestInfo(allowed_url);
  ASSERT_TRUE(request.has_value());
  EXPECT_EQ(request->resource_type,
            static_cast<int>(blink::mojom::ResourceType::kPrefetch));
}

IN_PROC_BROWSER_TEST_F(ConnectionAllowlistTest, LinkPreload) {
  RegisterResponse(
      kSameOriginAllowlistedPage,
      ResponseEntry("<html><body>Hello</body></html>",
                    {{"Connection-Allowlist", "(response-origin)"}}));
  ASSERT_TRUE(embedded_https_test_server().Start());

  GURL main_url =
      embedded_https_test_server().GetURL("a.test", kSameOriginAllowlistedPage);
  GURL allowed_url = embedded_https_test_server().GetURL("a.test", "/allow.js");
  GURL denied_url = embedded_https_test_server().GetURL("b.test", "/deny.js");

  URLLoaderMonitor monitor;
  EXPECT_TRUE(NavigateToURL(shell(), main_url));

  EXPECT_TRUE(ExecJs(shell()->web_contents(),
                     content::JsReplace(R"(
            var allowed_link = document.createElement('link');
            allowed_link.href = $1;
            allowed_link.rel = 'preload';
            allowed_link.as = 'script';

            var denied_link = document.createElement('link');
            denied_link.href = $2;
            denied_link.rel = 'preload';
            denied_link.as = 'script';

            document.body.appendChild(allowed_link);
            document.body.appendChild(denied_link);
          )",
                                        allowed_url, denied_url)));

  monitor.WaitForUrls({allowed_url, denied_url});
  EXPECT_EQ(monitor.WaitForRequestCompletion(denied_url).error_code,
            net::ERR_NETWORK_ACCESS_REVOKED);
  EXPECT_EQ(monitor.WaitForRequestCompletion(allowed_url).error_code, net::OK);
  std::optional<network::ResourceRequest> request =
      monitor.GetRequestInfo(allowed_url);
  ASSERT_TRUE(request.has_value());
  EXPECT_EQ(request->resource_type,
            static_cast<int>(blink::mojom::ResourceType::kScript));
}

IN_PROC_BROWSER_TEST_F(ConnectionAllowlistTest, LinkHeaderPreload) {
  ASSERT_TRUE(embedded_https_test_server().Start());

  GURL main_url =
      embedded_https_test_server().GetURL("a.test", kSameOriginAllowlistedPage);
  GURL allowed_url = embedded_https_test_server().GetURL("a.test", "/allow.js");
  GURL denied_url = embedded_https_test_server().GetURL("b.test", "/deny.js");

  RegisterResponse(
      kSameOriginAllowlistedPage,
      ResponseEntry(
          "<html><body>Hello</body></html>",
          {{"Connection-Allowlist", "(response-origin)"},
           {"Link",
            absl::StrFormat(
                "<%s>; rel=preload; as=script, <%s>; rel=preload; as=script",
                allowed_url.spec(), denied_url.spec())}}));

  URLLoaderMonitor monitor;
  EXPECT_TRUE(NavigateToURL(shell(), main_url));

  monitor.WaitForUrls({allowed_url, denied_url});
  EXPECT_EQ(monitor.WaitForRequestCompletion(denied_url).error_code,
            net::ERR_NETWORK_ACCESS_REVOKED);
  EXPECT_EQ(monitor.WaitForRequestCompletion(allowed_url).error_code, net::OK);
  std::optional<network::ResourceRequest> request =
      monitor.GetRequestInfo(allowed_url);
  ASSERT_TRUE(request.has_value());
  EXPECT_EQ(request->resource_type,
            static_cast<int>(blink::mojom::ResourceType::kScript));
}

IN_PROC_BROWSER_TEST_F(ConnectionAllowlistTest, LinkModulePreload) {
  RegisterResponse(
      kSameOriginAllowlistedPage,
      ResponseEntry("<html><body>Hello</body></html>",
                    {{"Connection-Allowlist", "(response-origin)"}}));
  ASSERT_TRUE(embedded_https_test_server().Start());

  GURL main_url =
      embedded_https_test_server().GetURL("a.test", kSameOriginAllowlistedPage);
  GURL allowed_url = embedded_https_test_server().GetURL("a.test", "/allow.js");
  GURL denied_url = embedded_https_test_server().GetURL("b.test", "/deny.js");

  URLLoaderMonitor monitor;
  EXPECT_TRUE(NavigateToURL(shell(), main_url));

  EXPECT_TRUE(ExecJs(shell()->web_contents(),
                     content::JsReplace(R"(
            var allowed_link = document.createElement('link');
            allowed_link.href = $1;
            allowed_link.rel = 'modulepreload';

            var denied_link = document.createElement('link');
            denied_link.href = $2;
            denied_link.rel = 'modulepreload';

            document.body.appendChild(allowed_link);
            document.body.appendChild(denied_link);
          )",
                                        allowed_url, denied_url)));

  monitor.WaitForUrls({allowed_url, denied_url});
  EXPECT_EQ(monitor.WaitForRequestCompletion(denied_url).error_code,
            net::ERR_NETWORK_ACCESS_REVOKED);
  EXPECT_EQ(monitor.WaitForRequestCompletion(allowed_url).error_code, net::OK);
  std::optional<network::ResourceRequest> request =
      monitor.GetRequestInfo(allowed_url);
  ASSERT_TRUE(request.has_value());
  EXPECT_EQ(request->resource_type,
            static_cast<int>(blink::mojom::ResourceType::kScript));
}

IN_PROC_BROWSER_TEST_F(ConnectionAllowlistTest, LinkHeaderModulepreload) {
  ASSERT_TRUE(embedded_https_test_server().Start());

  GURL main_url =
      embedded_https_test_server().GetURL("a.test", kSameOriginAllowlistedPage);
  GURL allowed_url = embedded_https_test_server().GetURL("a.test", "/allow.js");
  GURL denied_url = embedded_https_test_server().GetURL("b.test", "/deny.js");

  RegisterResponse(
      kSameOriginAllowlistedPage,
      ResponseEntry(
          "<html><body>Hello</body></html>",
          {{"Connection-Allowlist", "(response-origin)"},
           {"Link",
            absl::StrFormat("<%s>; rel=modulepreload, <%s>; rel=modulepreload",
                            allowed_url.spec(), denied_url.spec())}}));

  URLLoaderMonitor monitor;
  EXPECT_TRUE(NavigateToURL(shell(), main_url));

  monitor.WaitForUrls({allowed_url, denied_url});
  EXPECT_EQ(monitor.WaitForRequestCompletion(denied_url).error_code,
            net::ERR_NETWORK_ACCESS_REVOKED);
  EXPECT_EQ(monitor.WaitForRequestCompletion(allowed_url).error_code, net::OK);
  std::optional<network::ResourceRequest> request =
      monitor.GetRequestInfo(allowed_url);
  ASSERT_TRUE(request.has_value());
  EXPECT_EQ(request->resource_type,
            static_cast<int>(blink::mojom::ResourceType::kScript));
}

class AlwaysPreconnectContentBrowserClient
    : public ContentBrowserTestContentBrowserClient {
 public:
  bool ShouldPreconnectNavigation(RenderFrameHost* render_frame_host) override {
    return true;
  }
};

IN_PROC_BROWSER_TEST_F(ConnectionAllowlistTest,
                       NavigationRequestPreconnectAllowed) {
  net::test_server::ConnectionTracker connection_tracker(
      &embedded_https_test_server());
  AlwaysPreconnectContentBrowserClient client;

  std::string_view title_page{"/title.html"};
  RegisterResponse(kCrossOriginAllowlistedPage,
                   ResponseEntry("<html><body>Hello</body></html>",
                                 {{"Connection-Allowlist",
                                   R"((response-origin "*://b.test:*/*"))"}}));
  RegisterResponse(
      std::string{title_page},
      ResponseEntry("<html><head><title>Title</title></head></html>", {}));

  // Use `StartAndReturnHandle()` to start the server; this ensures graceful
  // shutdown when the test finishes. Otherwise, a socket read may occur after
  // the connection tracker is destroyed, invoking a callback via a dangling
  // pointer and crashing the test.
  auto server_handle = embedded_https_test_server().StartAndReturnHandle();
  ASSERT_TRUE(server_handle);

  EXPECT_TRUE(
      NavigateToURL(shell(), embedded_https_test_server().GetURL(
                                 "a.test", kCrossOriginAllowlistedPage)));

  ResetNetworkState(connection_tracker);
  // Navigation to url allowed by connection allowlist succeeds. Use a
  // cross-origin url to avoid the keep-alive socket for "a.test" being reused.
  // Otherwise, no new connection is made, then `connection_tracker` will not
  // record the connection.
  EXPECT_TRUE(NavigateToURLFromRenderer(
      shell()->web_contents(),
      embedded_https_test_server().GetURL("b.test", title_page)));

  // Preconnect to the same url also succeeds.
  connection_tracker.WaitForAcceptedConnections(1u);
  EXPECT_EQ(connection_tracker.GetAcceptedSocketCount(), 1u);
}

IN_PROC_BROWSER_TEST_F(ConnectionAllowlistTest,
                       NavigationRequestPreconnectBlocked) {
  net::test_server::ConnectionTracker connection_tracker(
      &embedded_https_test_server());
  AlwaysPreconnectContentBrowserClient client;

  std::string_view title_page{"/title.html"};
  RegisterResponse(
      kSameOriginAllowlistedPage,
      ResponseEntry("<html><body>Hello</body></html>",
                    {{"Connection-Allowlist", "(response-origin)"}}));
  RegisterResponse(
      std::string{title_page},
      ResponseEntry("<html><head><title>Title</title></head></html>", {}));

  // Use `StartAndReturnHandle()` to start the server; this ensures graceful
  // shutdown when the test finishes. Otherwise, a socket read may occur after
  // the connection tracker is destroyed, invoking a callback via a dangling
  // pointer and crashing the test.
  auto server_handle = embedded_https_test_server().StartAndReturnHandle();
  ASSERT_TRUE(server_handle);

  EXPECT_TRUE(
      NavigateToURL(shell(), embedded_https_test_server().GetURL(
                                 "a.test", kSameOriginAllowlistedPage)));

  ResetNetworkState(connection_tracker);
  // Navigation to url blocked by connection allowlist fails.
  EXPECT_FALSE(NavigateToURLFromRenderer(
      shell()->web_contents(),
      embedded_https_test_server().GetURL("b.test", title_page)));

  // Preconnect to the same url also gets blocked.
  EXPECT_EQ(connection_tracker.GetAcceptedSocketCount(), 0u);
}

IN_PROC_BROWSER_TEST_F(ConnectionAllowlistTest,
                       IframeNavigationRequestPreconnectAllowed) {
  net::test_server::ConnectionTracker connection_tracker(
      &embedded_https_test_server());
  AlwaysPreconnectContentBrowserClient client;

  std::string_view title_page{"/title.html"};
  std::string_view nested_page{"/nested.html"};
  RegisterResponse(kCrossOriginAllowlistedPage,
                   ResponseEntry(JsReplace(R"(
        <html>
          <body>
            <iframe id="iframe" src=$1>
          </body>
        </html>
      )",
                                           nested_page),
                                 {{"Connection-Allowlist",
                                   R"((response-origin "*://b.test:*/*"))"}}));
  RegisterResponse(
      std::string{nested_page},
      ResponseEntry("<html><head><title>Nested</title></head></html>",
                    {{"Connection-Allowlist", "()"}}));
  RegisterResponse(
      std::string{title_page},
      ResponseEntry("<html><head><title>Title</title></head></html>", {}));

  // Use `StartAndReturnHandle()` to start the server; this ensures graceful
  // shutdown when the test finishes. Otherwise, a socket read may occur after
  // the connection tracker is destroyed, invoking a callback via a dangling
  // pointer and crashing the test.
  auto server_handle = embedded_https_test_server().StartAndReturnHandle();
  ASSERT_TRUE(server_handle);

  EXPECT_TRUE(
      NavigateToURL(shell(), embedded_https_test_server().GetURL(
                                 "a.test", kCrossOriginAllowlistedPage)));

  RenderFrameHost* child_frame =
      ChildFrameAt(shell()->web_contents()->GetPrimaryMainFrame(), 0);
  ASSERT_TRUE(child_frame);

  ResetNetworkState(connection_tracker);

  // Navigating the iframe to url allowed by the initiator connection allowlist
  // succeeds. Note the iframe document has an empty connection allowlist, which
  // blocks all network connections. However, it is the initiator connection
  // allowlist that should be enforced. Use a cross-origin url to avoid the
  // keep-alive socket for "a.test" being reused. Otherwise, no new connection
  // is made, then `connection_tracker` will not record the connection.
  EXPECT_TRUE(ExecJs(
      shell()->web_contents(),
      JsReplace("document.getElementById('iframe').src = $1",
                embedded_https_test_server().GetURL("b.test", title_page))));

  // Preconnect to the same url also succeeds.
  connection_tracker.WaitForAcceptedConnections(1u);
  EXPECT_EQ(connection_tracker.GetAcceptedSocketCount(), 1u);
}

IN_PROC_BROWSER_TEST_F(ConnectionAllowlistTest,
                       IframeNavigationRequestPreconnectDenied) {
  net::test_server::ConnectionTracker connection_tracker(
      &embedded_https_test_server());
  AlwaysPreconnectContentBrowserClient client;

  std::string_view title_page{"/title.html"};
  std::string_view nested_page{"/nested.html"};
  RegisterResponse(
      kSameOriginAllowlistedPage,
      ResponseEntry(JsReplace(R"(
        <html>
          <body>
            <iframe id="iframe" src=$1>
          </body>
        </html>
      )",
                              nested_page),
                    {{"Connection-Allowlist", "(response-origin)"}}));
  RegisterResponse(
      std::string{nested_page},
      ResponseEntry("<html><head><title>Nested</title></head></html>",
                    {{"Connection-Allowlist", "(*title*)"}}));
  RegisterResponse(
      std::string{title_page},
      ResponseEntry("<html><head><title>Title</title></head></html>", {}));

  // Use `StartAndReturnHandle()` to start the server; this ensures graceful
  // shutdown when the test finishes. Otherwise, a socket read may occur after
  // the connection tracker is destroyed, invoking a callback via a dangling
  // pointer and crashing the test.
  auto server_handle = embedded_https_test_server().StartAndReturnHandle();
  ASSERT_TRUE(server_handle);

  EXPECT_TRUE(
      NavigateToURL(shell(), embedded_https_test_server().GetURL(
                                 "a.test", kSameOriginAllowlistedPage)));

  RenderFrameHost* child_frame =
      ChildFrameAt(shell()->web_contents()->GetPrimaryMainFrame(), 0);
  ASSERT_TRUE(child_frame);

  ResetNetworkState(connection_tracker);

  // Navigating the iframe to url blocked by the initiator connection allowlist
  // fails. Note the iframe document has a connection allowlist that matches the
  // navigation url. However, it is the initiator connection allowlist that
  // should be enforced. Use a cross-origin url to avoid the keep-alive socket
  // for "a.test" being reused. Otherwise, no new connection is made, then
  // `connection_tracker` will not record the connection.
  EXPECT_TRUE(ExecJs(
      shell()->web_contents(),
      JsReplace("document.getElementById('iframe').src = $1",
                embedded_https_test_server().GetURL("b.test", title_page))));

  // Preconnect to the same url also gets blocked.
  EXPECT_EQ(connection_tracker.GetAcceptedSocketCount(), 0u);
}

IN_PROC_BROWSER_TEST_F(ConnectionAllowlistTest, LinkPreconnect) {
  // Create a separate server for receiving preconnect.
  net::test_server::EmbeddedTestServer cross_origin_server;
  net::test_server::ConnectionTracker connection_tracker(&cross_origin_server);

  // Note: the URL pattern in allowlist should be surrounded by double quotes.
  RegisterResponse(kCrossOriginAllowlistedPage,
                   ResponseEntry("<html><body>Hello</body></html>",
                                 {{"Connection-Allowlist",
                                   R"((response-origin "*://b.test:*/*"))"}}));

  // Use `StartAndReturnHandle()` to start the servers; this ensures graceful
  // shutdown when the test finishes. Otherwise, a socket read may occur after
  // the connection tracker is destroyed, invoking a callback via a dangling
  // pointer and crashing the test.
  auto cross_origin_server_handle = cross_origin_server.StartAndReturnHandle();
  ASSERT_TRUE(cross_origin_server_handle);
  auto server_handle = embedded_https_test_server().StartAndReturnHandle();
  ASSERT_TRUE(server_handle);

  GURL allowed_url = cross_origin_server.GetURL("b.test", "/allow.js");
  GURL denied_url = cross_origin_server.GetURL("c.test", "/deny.js");

  EXPECT_TRUE(
      NavigateToURL(shell(), embedded_https_test_server().GetURL(
                                 "a.test", kCrossOriginAllowlistedPage)));

  EXPECT_TRUE(
      ExecJs(shell()->web_contents(), JsReplace(R"(
            var allowed_link = document.createElement('link');
            allowed_link.href = $1;
            allowed_link.rel = 'preconnect';
            allowed_link.crossorigin= 'anonymous';

            var denied_link = document.createElement('link');
            denied_link.href = $2;
            denied_link.rel = 'preconnect';
            denied_link.crossorigin= 'anonymous';

            document.body.appendChild(allowed_link);
            document.body.appendChild(denied_link);
          )",
                                                allowed_url, denied_url)));

  connection_tracker.WaitForAcceptedConnections(1u);
  EXPECT_EQ(1u, connection_tracker.GetAcceptedSocketCount());
}

IN_PROC_BROWSER_TEST_F(ConnectionAllowlistTest, EnforceHistogramForDocument) {
  base::HistogramTester histogram_tester;
  RegisterResponse(
      kSameOriginAllowlistedPage,
      ResponseEntry("<html><body>Hello</body></html>",
                    {{"Connection-Allowlist", "(response-origin)"}}));
  ASSERT_TRUE(embedded_https_test_server().Start());

  GURL main_url =
      embedded_https_test_server().GetURL("a.test", kSameOriginAllowlistedPage);
  EXPECT_TRUE(NavigateToURL(shell(), main_url));

  histogram_tester.ExpectTotalCount(network::kConnectionAllowlistTypeHistogram,
                                    1);
  histogram_tester.ExpectBucketCount(
      network::kConnectionAllowlistTypeHistogram,
      network::ConnectionAllowlistType::kEnforced, 1);
}

IN_PROC_BROWSER_TEST_F(ConnectionAllowlistTest,
                       ReportOnlyHistogramForDocument) {
  base::HistogramTester histogram_tester;
  RegisterResponse(kSameOriginAllowlistedPage,
                   ResponseEntry("<html><body>Hello</body></html>",
                                 {{"Connection-Allowlist-Report-Only",
                                   "(response-origin)"}}));
  ASSERT_TRUE(embedded_https_test_server().Start());

  GURL main_url =
      embedded_https_test_server().GetURL("a.test", kSameOriginAllowlistedPage);
  EXPECT_TRUE(NavigateToURL(shell(), main_url));

  histogram_tester.ExpectTotalCount(network::kConnectionAllowlistTypeHistogram,
                                    1);
  histogram_tester.ExpectBucketCount(
      network::kConnectionAllowlistTypeHistogram,
      network::ConnectionAllowlistType::kReportOnly, 1);
}

IN_PROC_BROWSER_TEST_F(ConnectionAllowlistTest, EnforceHistogramForWorker) {
  base::HistogramTester histogram_tester;
  RegisterResponse(
      "/worker.js",
      ResponseEntry("onmessage = async (e) => { postMessage('end'); }",
                    {{"Connection-Allowlist", "(response-origin)"},
                     {"Content-Type", "text/javascript"}}));
  RegisterResponse(kSameOriginAllowlistedPage,
                   ResponseEntry(R"(<html><body>Hello</body></html>)", {}));
  ASSERT_TRUE(embedded_https_test_server().Start());

  GURL main_url =
      embedded_https_test_server().GetURL("a.test", kSameOriginAllowlistedPage);
  EXPECT_TRUE(NavigateToURL(shell(), main_url));

  // To ensure that fetching the worker (and its separate Connection-Allowlist)
  // completes, we create a Promise that only resolves when the worker is
  // running.
  EXPECT_TRUE(ExecJs(shell()->web_contents()->GetPrimaryMainFrame(),
                     R"(
            (async () => {
              await new Promise((resolve) => {
                window.myworker = new Worker('../worker.js', { type: 'module'});
                window.myworker.onmessage = async (e) => {
                  resolve();
                };
                window.myworker.postMessage('start');
              });
            })();
          )"));

  histogram_tester.ExpectTotalCount(network::kConnectionAllowlistTypeHistogram,
                                    1);
  histogram_tester.ExpectBucketCount(
      network::kConnectionAllowlistTypeHistogram,
      network::ConnectionAllowlistType::kEnforced, 1);
}

IN_PROC_BROWSER_TEST_F(ConnectionAllowlistTest, ReportOnlyHistogramForWorker) {
  base::HistogramTester histogram_tester;
  RegisterResponse(
      "/worker.js",
      ResponseEntry("onmessage = async (e) => { postMessage('end'); }",
                    {{"Connection-Allowlist-Report-Only", "(response-origin)"},
                     {"Content-Type", "text/javascript"}}));
  RegisterResponse(kSameOriginAllowlistedPage,
                   ResponseEntry(R"(<html><body>Hello</body></html>)", {}));
  ASSERT_TRUE(embedded_https_test_server().Start());

  GURL main_url =
      embedded_https_test_server().GetURL("a.test", kSameOriginAllowlistedPage);
  EXPECT_TRUE(NavigateToURL(shell(), main_url));

  // To ensure that fetching the worker (and its separate
  // Connection-Allowlist-Report-Only) completes, we create a Promise that only
  // resolves when the worker is running.
  EXPECT_TRUE(ExecJs(shell()->web_contents()->GetPrimaryMainFrame(),
                     R"(
            (async () => {
              await new Promise((resolve) => {
                window.myworker = new Worker('../worker.js', { type: 'module'});
                window.myworker.onmessage = async (e) => {
                  resolve();
                };
                window.myworker.postMessage('start');
              });
            })();
          )"));

  histogram_tester.ExpectTotalCount(network::kConnectionAllowlistTypeHistogram,
                                    1);
  histogram_tester.ExpectBucketCount(
      network::kConnectionAllowlistTypeHistogram,
      network::ConnectionAllowlistType::kReportOnly, 1);
}

// Verifies that WebSocket connections are subject to Connection-Allowlist
// enforcement. A cross-origin WebSocket should be blocked when the page is
// served with Connection-Allowlist: (response-origin).
IN_PROC_BROWSER_TEST_F(ConnectionAllowlistTest, WebSocketBlocked) {
  RegisterResponse(
      kSameOriginAllowlistedPage,
      ResponseEntry("<html><body>Hello</body></html>",
                    {{"Connection-Allowlist", "(response-origin)"}}));
  ASSERT_TRUE(embedded_https_test_server().Start());

  GURL main_url =
      embedded_https_test_server().GetURL("a.test", kSameOriginAllowlistedPage);
  EXPECT_TRUE(NavigateToURL(shell(), main_url));

  // Same-origin WebSocket should be allowed.
  GURL allowed_ws_url = net::test_server::GetWebSocketURL(
      embedded_https_test_server(), "a.test", "/echo-with-no-extension");
  EXPECT_EQ("open", EvalJs(shell()->web_contents(), JsReplace(R"(
    new Promise(resolve => {
      const ws = new WebSocket($1);
      ws.onopen = () => { ws.close(); resolve('open'); };
      ws.onerror = () => resolve('error');
    });
  )",
                                                              allowed_ws_url)));

  // Cross-origin WebSocket should be blocked by Connection-Allowlist.
  GURL denied_ws_url = net::test_server::GetWebSocketURL(
      embedded_https_test_server(), "b.test", "/echo-with-no-extension");
  EXPECT_EQ("error", EvalJs(shell()->web_contents(), JsReplace(R"(
    new Promise(resolve => {
      const ws = new WebSocket($1);
      ws.onopen = () => { ws.close(); resolve('open'); };
      ws.onerror = () => resolve('error');
    });
  )",
                                                               denied_ws_url)));
}
// Verifies that when an iframe with Connection-Allowlist is redirected from
// same-origin to cross-origin, the navigation is subject to the initiator's
// Connection-Allowlist.
IN_PROC_BROWSER_TEST_F(ConnectionAllowlistTest,
                       IframeSameOriginRedirectToCrossOrigin) {
  ASSERT_TRUE(embedded_https_test_server().Start());

  GURL main_url = embedded_https_test_server().GetURL("a.test", "/main.html");
  GURL iframe_url =
      embedded_https_test_server().GetURL("a.test", "/iframe.html");
  GURL final_url = embedded_https_test_server().GetURL("b.test", "/final.html");
  GURL redirect_url = embedded_https_test_server().GetURL(
      "a.test", "/cross-site/b.test/final.html");

  RegisterResponse(
      "/main.html",
      ResponseEntry(JsReplace("<html><body><iframe id='test_iframe' "
                              "src=$1></iframe></body></html>",
                              iframe_url),
                    {{"Connection-Allowlist", "(response-origin)"}}));
  RegisterResponse(
      "/iframe.html",
      ResponseEntry("<html><body>Hello from iframe</body></html>",
                    {{"Connection-Allowlist", "(response-origin)"}}));
  RegisterResponse("/final.html",
                   ResponseEntry("<html><body>Final page</body></html>", {}));

  URLLoaderMonitor monitor;
  EXPECT_TRUE(NavigateToURL(shell(), main_url));

  RenderFrameHost* main_frame = shell()->web_contents()->GetPrimaryMainFrame();
  RenderFrameHost* iframe = ChildFrameAt(main_frame, 0);
  ASSERT_TRUE(iframe);
  EXPECT_EQ(iframe->GetLastCommittedURL(), iframe_url);
  EXPECT_EQ(iframe->GetLastCommittedOrigin(),
            main_frame->GetLastCommittedOrigin());

  // Navigate the iframe to a same-origin URL that redirects to cross-origin.
  // The initiator is the iframe's content, which has (response-origin).
  // Redirect to b.test should be blocked.
  TestNavigationObserver nav_observer(shell()->web_contents());
  EXPECT_TRUE(ExecJs(iframe, JsReplace("location.href = $1", redirect_url)));
  nav_observer.Wait();

  EXPECT_FALSE(nav_observer.last_navigation_succeeded());
  EXPECT_EQ(net::ERR_UNSAFE_REDIRECT, nav_observer.last_net_error_code());

  // Verify that the final URL was never even requested.
  EXPECT_FALSE(monitor.GetRequestInfo(final_url).has_value());
}

// Ensure that Connection-Allowlist headers are correctly enforced for
// redirects even when the initiator frame is destroyed during the redirect.
IN_PROC_BROWSER_TEST_F(
    ConnectionAllowlistTest,
    IframeSameOriginRedirectToCrossOriginInitiatorDestroyed) {
  // Setup ControllableHttpResponse for the redirect URL.
  net::test_server::ControllableHttpResponse controllable_response(
      &embedded_https_test_server(), "/delayed-redirect");

  ASSERT_TRUE(embedded_https_test_server().Start());

  GURL main_url = embedded_https_test_server().GetURL("a.test", "/main.html");
  GURL initiator_url =
      embedded_https_test_server().GetURL("a.test", "/initiator.html");
  GURL target_url =
      embedded_https_test_server().GetURL("a.test", "/target.html");
  GURL final_url = embedded_https_test_server().GetURL("b.test", "/final.html");
  GURL redirect_url =
      embedded_https_test_server().GetURL("a.test", "/delayed-redirect");

  RegisterResponse(
      "/main.html",
      ResponseEntry(
          JsReplace("<html><body>"
                    "<iframe id='initiator' src=$1></iframe>"
                    "<iframe id='target' name='target_frame' src=$2></iframe>"
                    "</body></html>",
                    initiator_url, target_url),
          {{"Connection-Allowlist", "(response-origin)"}}));
  RegisterResponse(
      "/initiator.html",
      ResponseEntry("<html><body>Initiator iframe</body></html>",
                    {{"Connection-Allowlist", "(response-origin)"}}));
  RegisterResponse(
      "/target.html",
      ResponseEntry("<html><body>Target iframe</body></html>",
                    {{"Connection-Allowlist", "(response-origin)"}}));
  RegisterResponse("/final.html",
                   ResponseEntry("<html><body>Final page</body></html>", {}));

  URLLoaderMonitor monitor;
  EXPECT_TRUE(NavigateToURL(shell(), main_url));

  RenderFrameHost* main_frame = shell()->web_contents()->GetPrimaryMainFrame();
  RenderFrameHost* initiator_frame = ChildFrameAt(main_frame, 0);
  RenderFrameHost* target_frame = ChildFrameAt(main_frame, 1);
  ASSERT_TRUE(initiator_frame);
  ASSERT_TRUE(target_frame);

  EXPECT_EQ(main_frame->GetLastCommittedOrigin(),
            initiator_frame->GetLastCommittedOrigin());
  EXPECT_EQ(main_frame->GetLastCommittedOrigin(),
            target_frame->GetLastCommittedOrigin());

  // Trigger navigation in target_iframe initiated by initiator_iframe.
  // The server will redirect it to b.test.
  TestNavigationObserver nav_observer(shell()->web_contents());
  ExecuteScriptAsync(
      initiator_frame,
      JsReplace("window.open($1, 'target_frame')", redirect_url));

  // Wait for the request to reach the server.
  controllable_response.WaitForRequest();

  // Destroy the initiator iframe while the redirect response is pending.
  RenderFrameDeletedObserver deleted(initiator_frame);
  EXPECT_TRUE(
      ExecJs(main_frame, "document.getElementById('initiator').remove();"));
  deleted.WaitUntilDeleted();

  // Send the redirect response now that the initiator is gone.
  controllable_response.Send(
      "HTTP/1.1 302 Found\r\n"
      "Location: " +
      final_url.spec() + "\r\n\r\n");
  controllable_response.Done();

  nav_observer.Wait();

  // The navigation should still fail because the initiator's policies were
  // captured.
  EXPECT_FALSE(nav_observer.last_navigation_succeeded());
  EXPECT_EQ(net::ERR_UNSAFE_REDIRECT, nav_observer.last_net_error_code());

  // Verify that the final URL was never requested.
  EXPECT_FALSE(monitor.GetRequestInfo(final_url).has_value());
}

IN_PROC_BROWSER_TEST_F(ConnectionAllowlistTest, UseCounterForWorker) {
  RegisterResponse(
      "/worker.js",
      ResponseEntry("onmessage = async (e) => { postMessage('end'); }",
                    {{"Connection-Allowlist", "(response-origin)"},
                     {"Content-Type", "text/javascript"}}));
  RegisterResponse(kSameOriginAllowlistedPage,
                   ResponseEntry(R"(<html><body>Hello</body></html>)", {}));
  ASSERT_TRUE(embedded_https_test_server().Start());

  GURL main_url =
      embedded_https_test_server().GetURL("a.test", kSameOriginAllowlistedPage);
  EXPECT_TRUE(NavigateToURL(shell(), main_url));

  EXPECT_CALL(*content_browser_client_,
              LogWebFeatureForCurrentPage(
                  shell()->web_contents()->GetPrimaryMainFrame(),
                  blink::mojom::WebFeature::kConnectionAllowlist));

  // To ensure that fetching the worker (and its separate Connection-Allowlist)
  // completes, we create a Promise that only resolves when the worker is
  // running.
  EXPECT_TRUE(ExecJs(shell()->web_contents()->GetPrimaryMainFrame(),
                     R"(
            (async () => {
              await new Promise((resolve) => {
                window.myworker = new Worker('../worker.js', { type: 'module'});
                window.myworker.onmessage = async (e) => {
                  resolve();
                };
                window.myworker.postMessage('start');
              });
            })();
          )"));
}

// TODO(crbug.com/40752428): There is a race condition which makes
// `CreateCrossOriginPrefetchLoaderFactoryBundle()` sometimes called on the
// previous document, before the new document is committed. Once it is fixed,
// add a similar test to "LinkCrossOriginDocumentPrefetch" but use header
// triggered prefetch. Otherwise that test will be flaky.
IN_PROC_BROWSER_TEST_F(ConnectionAllowlistTest,
                       LinkCrossOriginDocumentPrefetch) {
  RegisterResponse(kCrossOriginAllowlistedPage,
                   ResponseEntry("<html><body>Hello</body></html>",
                                 {{"Connection-Allowlist",
                                   R"((response-origin "*://b.test:*/*"))"}}));

  auto server_handle = embedded_https_test_server().StartAndReturnHandle();
  ASSERT_TRUE(server_handle);

  GURL main_url = embedded_https_test_server().GetURL(
      "a.test", kCrossOriginAllowlistedPage);
  GURL allowed_url =
      embedded_https_test_server().GetURL("b.test", "/allow.html");
  GURL denied_url = embedded_https_test_server().GetURL("c.test", "/deny.html");

  URLLoaderMonitor monitor;
  EXPECT_TRUE(NavigateToURL(shell(), main_url));

  EXPECT_TRUE(ExecJs(shell()->web_contents(),
                     content::JsReplace(R"(
            var allowed_link = document.createElement('link');
            allowed_link.href = $1;
            allowed_link.rel = 'prefetch';
            allowed_link.as = 'document';

            var denied_link = document.createElement('link');
            denied_link.href = $2;
            denied_link.rel = 'prefetch';
            denied_link.as = 'document';

            document.body.appendChild(allowed_link);
            document.body.appendChild(denied_link);
          )",
                                        allowed_url, denied_url)));

  monitor.WaitForUrls({allowed_url, denied_url});
  EXPECT_EQ(monitor.WaitForRequestCompletion(denied_url).error_code,
            net::ERR_NETWORK_ACCESS_REVOKED);
  EXPECT_EQ(monitor.WaitForRequestCompletion(allowed_url).error_code, net::OK);
  std::optional<network::ResourceRequest> request =
      monitor.GetRequestInfo(allowed_url);
  ASSERT_TRUE(request.has_value());
  EXPECT_EQ(request->resource_type,
            static_cast<int>(blink::mojom::ResourceType::kPrefetch));
}

// Regression test: removing an about:blank iframe that inherited the parent's
// network_restrictions_id must not clear the parent's nonce. After the iframe
// is removed, cross-origin requests from the parent should still be blocked.
IN_PROC_BROWSER_TEST_F(ConnectionAllowlistTest,
                       RemovingAboutBlankIframeDoesNotClearParentNonce) {
  RegisterResponse(
      kSameOriginAllowlistedPage,
      ResponseEntry("<html><body>Hello</body></html>",
                    {{"Connection-Allowlist", "(response-origin)"}}));
  ASSERT_TRUE(embedded_https_test_server().Start());

  GURL main_url =
      embedded_https_test_server().GetURL("a.test", kSameOriginAllowlistedPage);
  GURL denied_url = embedded_https_test_server().GetURL("b.test", "/deny.js");

  EXPECT_TRUE(NavigateToURL(shell(), main_url));

  // Set nonce clear delay to zero so that if the nonce were incorrectly
  // scheduled for clearing, it would fire immediately rather than relying
  // on the default 60-second delay to mask the bug.
  static_cast<StoragePartitionImpl*>(shell()
                                         ->web_contents()
                                         ->GetBrowserContext()
                                         ->GetDefaultStoragePartition())
      ->SetClearNetworkRestrictionsParamsForTesting(base::TimeDelta(),
                                                    base::DoNothing());

  // 1. Create an about:blank iframe (initial empty document inherits the
  //    parent's nonce).
  // 2. Remove it immediately.
  EXPECT_TRUE(ExecJs(shell()->web_contents(), R"(
    const iframe = document.createElement('iframe');
    document.body.appendChild(iframe);
    iframe.remove();
  )"));

  // 3. After the iframe is destroyed, cross-origin requests from the parent
  //    should still be blocked by Connection-Allowlist.
  EXPECT_EQ("blocked",
            EvalJs(shell()->web_contents(), content::JsReplace(R"(
      fetch($1).then(() => 'allowed').catch(() => 'blocked');
    )",
                                                               denied_url)));
}

// Regression test: closing an opener tab must not clear the nonce for a
// popup window that inherited it and remains at about:blank.
IN_PROC_BROWSER_TEST_F(ConnectionAllowlistTest,
                       ClosingOpenerDoesNotClearPopupNonce) {
  RegisterResponse(
      kSameOriginAllowlistedPage,
      ResponseEntry("<html><body>Hello</body></html>",
                    {{"Connection-Allowlist", "(response-origin)"}}));
  ASSERT_TRUE(embedded_https_test_server().Start());

  GURL main_url =
      embedded_https_test_server().GetURL("a.test", kSameOriginAllowlistedPage);
  GURL denied_url = embedded_https_test_server().GetURL("b.test", "/deny.js");

  EXPECT_TRUE(NavigateToURL(shell(), main_url));

  // Set nonce clear delay to zero so incorrect clears fire immediately.
  static_cast<StoragePartitionImpl*>(shell()
                                         ->web_contents()
                                         ->GetBrowserContext()
                                         ->GetDefaultStoragePartition())
      ->SetClearNetworkRestrictionsParamsForTesting(base::TimeDelta(),
                                                    base::DoNothing());

  // 1. Open a popup that stays at about:blank (inherits the opener's nonce).
  ShellAddedObserver new_shell_observer;
  EXPECT_TRUE(ExecJs(shell()->web_contents(), "window.open('about:blank');"));
  Shell* popup = new_shell_observer.GetShell();

  // 2. Close the opener tab.
  shell()->Close();

  // 3. The popup should still have its Connection-Allowlist enforcements.
  //    Cross-origin requests should be blocked.
  EXPECT_EQ("blocked",
            EvalJs(popup->web_contents(), content::JsReplace(R"(
      fetch($1).then(() => 'allowed').catch(() => 'blocked');
    )",
                                                             denied_url)));
}

// Regression test: when an about:blank iframe navigates to a new page, the
// old initial empty document's RFH is destroyed. This must not clear the
// parent's nonce -- the ref-counted id should keep the parent's nonce alive.
IN_PROC_BROWSER_TEST_F(ConnectionAllowlistTest,
                       NavigatingAboutBlankIframeDoesNotClearParentNonce) {
  RegisterResponse(
      kSameOriginAllowlistedPage,
      ResponseEntry("<html><body><iframe id='child'></iframe></body></html>",
                    {{"Connection-Allowlist", "(response-origin)"}}));
  ASSERT_TRUE(embedded_https_test_server().Start());

  GURL main_url =
      embedded_https_test_server().GetURL("a.test", kSameOriginAllowlistedPage);
  GURL iframe_url =
      embedded_https_test_server().GetURL("b.test", "/title1.html");
  GURL denied_url = embedded_https_test_server().GetURL("b.test", "/deny.js");

  EXPECT_TRUE(NavigateToURL(shell(), main_url));

  // Set nonce clear delay to zero so incorrect clears fire immediately.
  static_cast<StoragePartitionImpl*>(shell()
                                         ->web_contents()
                                         ->GetBrowserContext()
                                         ->GetDefaultStoragePartition())
      ->SetClearNetworkRestrictionsParamsForTesting(base::TimeDelta(),
                                                    base::DoNothing());

  // 1. The iframe starts at about:blank (initial empty document, inherits
  //    the parent's nonce).
  // 2. Navigate it to a real page -- this commits a new document in a new
  //    RFH and destroys the old initial-empty-document RFH.
  EXPECT_TRUE(
      NavigateIframeToURL(shell()->web_contents(), "child", iframe_url));

  // 3. After the old about:blank RFH is destroyed, cross-origin requests
  //    from the parent should still be blocked.
  EXPECT_EQ("blocked",
            EvalJs(shell()->web_contents(), content::JsReplace(R"(
      fetch($1).then(() => 'allowed').catch(() => 'blocked');
    )",
                                                               denied_url)));
}

IN_PROC_BROWSER_TEST_F(
    ConnectionAllowlistTest,
    RetainedURLLoaderFactoryRemainsRestrictedAfterDocumentCleanup) {
  RegisterResponse("/allow.js", ResponseEntry("console.log('allow');"));
  RegisterResponse("/deny.js", ResponseEntry("console.log('deny');"));
  RegisterResponse("/replacement.html",
                   ResponseEntry("<html><body>Replacement</body></html>", {}));
  RegisterResponse(
      kSameOriginAllowlistedPage,
      ResponseEntry("<html><body>Hello</body></html>",
                    {{"Connection-Allowlist", "(response-origin)"}}));
  ASSERT_TRUE(embedded_https_test_server().Start());

  GURL main_url =
      embedded_https_test_server().GetURL("a.test", kSameOriginAllowlistedPage);
  GURL replacement_url =
      embedded_https_test_server().GetURL("a.test", "/replacement.html");
  GURL allowed_url = embedded_https_test_server().GetURL("a.test", "/allow.js");
  GURL denied_url = embedded_https_test_server().GetURL("b.test", "/deny.js");

  auto* storage_partition =
      static_cast<StoragePartitionImpl*>(shell()
                                             ->web_contents()
                                             ->GetBrowserContext()
                                             ->GetDefaultStoragePartition());
  storage_partition->SetClearNetworkRestrictionsParamsForTesting(
      base::TimeDelta(), base::DoNothing());

  EXPECT_TRUE(NavigateToURL(shell(), main_url));

  RenderFrameHostImpl* rfh = static_cast<RenderFrameHostImpl*>(
      shell()->web_contents()->GetPrimaryMainFrame());
  const url::Origin initiator_origin = rfh->GetLastCommittedOrigin();

  mojo::Remote<network::mojom::URLLoaderFactory> default_factory;
  rfh->CreateNetworkServiceDefaultFactory(
      default_factory.BindNewPipeAndPassReceiver());
  mojo::Remote<network::mojom::URLLoaderFactory> retained_factory;
  default_factory->Clone(retained_factory.BindNewPipeAndPassReceiver());
  default_factory.FlushForTesting();
  default_factory.reset();

  auto fetch_with_retained_factory = [&](const GURL& url) {
    network::ResourceRequest request;
    request.url = url;
    request.method = "GET";
    request.mode = network::mojom::RequestMode::kNoCors;
    request.credentials_mode = network::mojom::CredentialsMode::kOmit;
    request.request_initiator = initiator_origin;

    network::TestURLLoaderClient client;
    mojo::PendingRemote<network::mojom::URLLoader> loader;
    retained_factory->CreateLoaderAndStart(
        loader.InitWithNewPipeAndPassReceiver(), /*request_id=*/0,
        network::mojom::kURLLoadOptionNone, request, client.CreateRemote(),
        net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS));
    client.RunUntilComplete();
    return client.completion_status().error_code;
  };

  EXPECT_EQ(net::ERR_NETWORK_ACCESS_REVOKED,
            fetch_with_retained_factory(denied_url));
  EXPECT_EQ(net::OK, fetch_with_retained_factory(allowed_url));

  base::test::TestFuture<void> restrictions_cleared;
  storage_partition->SetClearNetworkRestrictionsParamsForTesting(
      base::TimeDelta(), restrictions_cleared.GetRepeatingCallback());

  // Navigate to a replacement document and flush the BackForwardCache so the
  // initial document is destroyed and its network restriction cleanup runs.
  EXPECT_TRUE(NavigateToURL(shell(), replacement_url));
  shell()->web_contents()->GetController().GetBackForwardCache().Flush();
  EXPECT_TRUE(restrictions_cleared.Wait());
  storage_partition->FlushNetworkInterfaceForTesting();

  // The retained factory from the previous document must still enforce the
  // initial document's Connection-Allowlist restrictions.
  EXPECT_EQ(net::ERR_NETWORK_ACCESS_REVOKED,
            fetch_with_retained_factory(denied_url));
  EXPECT_EQ(net::OK, fetch_with_retained_factory(allowed_url));
}

// SpeculationRules API allows specifying the rules in a JSON using the response
// header:
//
// Speculation-Rules: "/rules.json"
//
// It fetches the rules via a subresource request, which is subject to
// connection allowlist. This test verifies the prefetch succeeds if both the
// rules URL and prefetch URL are allowed.
IN_PROC_BROWSER_TEST_F(ConnectionAllowlistTest,
                       SpeculationRulesFetchRulesBaseline) {
  auto server_handle = embedded_https_test_server().StartAndReturnHandle();
  ASSERT_TRUE(server_handle);

  GURL main_url =
      embedded_https_test_server().GetURL("a.test", kSameOriginAllowlistedPage);
  GURL allowed_url = embedded_https_test_server().GetURL("a.test", "/allow.js");

  RegisterResponse("/allow.js", ResponseEntry("console.log('allow');"));
  RegisterResponse(kSameOriginAllowlistedPage,
                   ResponseEntry("<html><body>Hello</body></html>",
                                 {{"Connection-Allowlist", "(response-origin)"},
                                  {"Speculation-Rules", R"("/rules.json")"}}));
  RegisterResponse(
      "/rules.json",
      ResponseEntry(absl::StrFormat(R"(
        {
          "prefetch": [
            {"source": "list", "urls": ["%s"], "eagerness": "immediate"}
          ]
        }
      )",
                                    allowed_url.spec().c_str()),
                    {{"Content-Type", "application/speculationrules+json"}}));

  URLLoaderMonitor monitor;
  EXPECT_TRUE(NavigateToURL(shell(), main_url));

  // The rules json is fetched, which initiates the prefetch request. Both are
  // allowed by the connection allowlist.
  GURL rules_url = embedded_https_test_server().GetURL("a.test", "/rules.json");
  monitor.WaitForUrls({rules_url, allowed_url});
  EXPECT_EQ(monitor.WaitForRequestCompletion(rules_url).error_code, net::OK);
  EXPECT_EQ(monitor.WaitForRequestCompletion(allowed_url).error_code, net::OK);
}

// The rules URL is not allowed. The prefetch does not take place.
IN_PROC_BROWSER_TEST_F(ConnectionAllowlistTest,
                       SpeculationRulesFetchRulesBlocked) {
  auto server_handle = embedded_https_test_server().StartAndReturnHandle();
  ASSERT_TRUE(server_handle);

  GURL main_url =
      embedded_https_test_server().GetURL("a.test", kSameOriginAllowlistedPage);
  GURL same_origin_url =
      embedded_https_test_server().GetURL("a.test", "/same_origin.js");
  GURL cross_origin_url =
      embedded_https_test_server().GetURL("b.test", "/cross_origin.js");

  RegisterResponse("/same_origin.js", ResponseEntry("console.log('allow');"));
  RegisterResponse("/cross_origin.js",
                   ResponseEntry("console.log('also allow');"));

  // The connection allowlist allows the prefetch URLs, but not the rules URL.
  RegisterResponse(
      kSameOriginAllowlistedPage,
      ResponseEntry("<html><body>Hello</body></html>",
                    {{"Connection-Allowlist",
                      R"(("*://a.test:*/*.js" "*://b.test:*/*.js"))"},
                     {"Speculation-Rules", R"("/rules.json")"}}));
  RegisterResponse(
      "/rules.json",
      ResponseEntry(absl::StrFormat(R"(
        {
          "prefetch": [
            {"source": "list", "urls": ["%s", "%s"], "eagerness": "immediate"}
          ]
        }
      )",
                                    same_origin_url.spec().c_str(),
                                    cross_origin_url.spec().c_str()),
                    {{"Content-Type", "application/speculationrules+json"}}));

  URLLoaderMonitor monitor;
  EXPECT_TRUE(NavigateToURL(shell(), main_url));

  // The fetch of rules is blocked.
  GURL rules_url = embedded_https_test_server().GetURL("a.test", "/rules.json");
  monitor.WaitForUrls({rules_url});
  EXPECT_EQ(monitor.WaitForRequestCompletion(rules_url).error_code,
            net::ERR_NETWORK_ACCESS_REVOKED);

  // Since the rules are not fetched, the prefetch requests do not exist.
  RenderFrameHost* rfh = shell()->web_contents()->GetPrimaryMainFrame();
  PrefetchService* prefetch_service =
      PrefetchService::GetFromFrameTreeNodeId(rfh->GetFrameTreeNodeId());
  ASSERT_TRUE(prefetch_service);

  const blink::DocumentToken& document_token =
      static_cast<const RenderFrameHostImpl*>(rfh)->GetDocumentToken();
  EXPECT_FALSE(
      prefetch_service->MatchUrl(PrefetchKey(document_token, same_origin_url)));
  EXPECT_FALSE(prefetch_service->MatchUrl(
      PrefetchKey(document_token, cross_origin_url)));
}

// The connection allowlist of the initiator network context is checked for
// Speculation Rules prefetch.
IN_PROC_BROWSER_TEST_F(ConnectionAllowlistTest,
                       SpeculationRulesSameOriginPrefetchBlocked) {
  auto server_handle = embedded_https_test_server().StartAndReturnHandle();
  ASSERT_TRUE(server_handle);

  GURL main_url =
      embedded_https_test_server().GetURL("a.test", kSameOriginAllowlistedPage);
  GURL allowed_url = embedded_https_test_server().GetURL("a.test", "/allow.js");
  GURL denied_url = embedded_https_test_server().GetURL("a.test", "/deny.js");

  RegisterResponse("/allow.js", ResponseEntry("console.log('allow');"));
  RegisterResponse("/deny.js", ResponseEntry("console.log('deny');"));
  RegisterResponse(kSameOriginAllowlistedPage,
                   ResponseEntry(absl::StrFormat(R"(
        <html>
          <head>
            <script type="speculationrules">
            {
              "prefetch": [
                {
                  "source": "list",
                  "urls": ["%s", "%s"],
                  "eagerness": "immediate"
                }
              ]
            }
            </script>
          </head>
          <body>Hello</body>
        </html>
      )",
                                                 allowed_url.spec().c_str(),
                                                 denied_url.spec().c_str()),
                                 {{"Connection-Allowlist",
                                   R"(("*://a.test:*/allow.js"))"}}));

  URLLoaderMonitor monitor;
  EXPECT_TRUE(NavigateToURL(shell(), main_url));

  monitor.WaitForUrls({allowed_url});
  EXPECT_EQ(monitor.WaitForRequestCompletion(allowed_url).error_code, net::OK);

  EXPECT_TRUE(WaitForSpeculationRulesPrefetch(
      allowed_url, PrefetchContainer::LoadState::kCompleted,
      PrefetchStatus::kPrefetchSuccessful));
  EXPECT_TRUE(WaitForSpeculationRulesPrefetch(
      denied_url, PrefetchContainer::LoadState::kFailedIneligible,
      PrefetchStatus::kPrefetchIneligibleBlockedByConnectionAllowlist));
}

// Speculation Rules prefetch uses an isolated network context when the prefetch
// URL is cross origin. The connection allowlist of the initiator network
// context is checked, instead of the isolated network context.
IN_PROC_BROWSER_TEST_F(ConnectionAllowlistTest,
                       SpeculationRulesCrossOriginPrefetchBlocked) {
  auto server_handle = embedded_https_test_server().StartAndReturnHandle();
  ASSERT_TRUE(server_handle);

  GURL main_url =
      embedded_https_test_server().GetURL("a.test", kSameOriginAllowlistedPage);
  GURL allowed_url = embedded_https_test_server().GetURL("b.test", "/allow.js");
  GURL denied_url = embedded_https_test_server().GetURL("b.test", "/deny.js");

  RegisterResponse("/allow.js", ResponseEntry("console.log('allow');"));
  RegisterResponse("/deny.js", ResponseEntry("console.log('deny');"));
  RegisterResponse(kSameOriginAllowlistedPage,
                   ResponseEntry(absl::StrFormat(R"(
        <html>
          <head>
            <script type="speculationrules">
            {
              "prefetch": [
                {
                  "source": "list",
                  "urls": ["%s", "%s"],
                  "eagerness": "immediate"
                }
              ]
            }
            </script>
          </head>
          <body>Hello</body>
        </html>
      )",
                                                 allowed_url.spec().c_str(),
                                                 denied_url.spec().c_str()),
                                 {{"Connection-Allowlist",
                                   R"(("*://b.test:*/allow.js"))"}}));

  URLLoaderMonitor monitor;
  EXPECT_TRUE(NavigateToURL(shell(), main_url));

  monitor.WaitForUrls({allowed_url});
  EXPECT_EQ(monitor.WaitForRequestCompletion(allowed_url).error_code, net::OK);

  EXPECT_TRUE(WaitForSpeculationRulesPrefetch(
      allowed_url, PrefetchContainer::LoadState::kCompleted,
      PrefetchStatus::kPrefetchSuccessful));
  EXPECT_TRUE(WaitForSpeculationRulesPrefetch(
      denied_url, PrefetchContainer::LoadState::kFailedIneligible,
      PrefetchStatus::kPrefetchIneligibleBlockedByConnectionAllowlist));
}

// The connection allowlist of the initiator network context is checked for
// Speculation Rules prefetch.
IN_PROC_BROWSER_TEST_F(ConnectionAllowlistTest,
                       SpeculationRulesHeaderSameOriginPrefetchBlocked) {
  auto server_handle = embedded_https_test_server().StartAndReturnHandle();
  ASSERT_TRUE(server_handle);

  GURL main_url =
      embedded_https_test_server().GetURL("a.test", kSameOriginAllowlistedPage);
  GURL allowed_url = embedded_https_test_server().GetURL("a.test", "/allow.js");
  GURL denied_url = embedded_https_test_server().GetURL("a.test", "/deny.js");

  RegisterResponse("/allow.js", ResponseEntry("console.log('allow');"));
  RegisterResponse("/deny.js", ResponseEntry("console.log('deny');"));
  RegisterResponse(
      kSameOriginAllowlistedPage,
      ResponseEntry("<html><body>Hello</body></html>",
                    {{"Connection-Allowlist",
                      R"(("*://a.test:*/rules.json" "*://a.test:*/allow.js"))"},
                     {"Speculation-Rules", R"("/rules.json")"}}));

  RegisterResponse(
      "/rules.json",
      ResponseEntry(absl::StrFormat(R"(
        {
          "prefetch": [
            {"source": "list", "urls": ["%s", "%s"], "eagerness": "immediate"}
          ]
        }
      )",
                                    allowed_url.spec().c_str(),
                                    denied_url.spec().c_str()),
                    {{"Content-Type", "application/speculationrules+json"}}));

  URLLoaderMonitor monitor;
  EXPECT_TRUE(NavigateToURL(shell(), main_url));

  GURL rules_url = embedded_https_test_server().GetURL("a.test", "/rules.json");
  monitor.WaitForUrls({rules_url, allowed_url});
  EXPECT_EQ(monitor.WaitForRequestCompletion(rules_url).error_code, net::OK);
  EXPECT_EQ(monitor.WaitForRequestCompletion(allowed_url).error_code, net::OK);

  EXPECT_TRUE(WaitForSpeculationRulesPrefetch(
      allowed_url, PrefetchContainer::LoadState::kCompleted,
      PrefetchStatus::kPrefetchSuccessful));
  EXPECT_TRUE(WaitForSpeculationRulesPrefetch(
      denied_url, PrefetchContainer::LoadState::kFailedIneligible,
      PrefetchStatus::kPrefetchIneligibleBlockedByConnectionAllowlist));
}

// Speculation Rules prefetch uses an isolated network context when the prefetch
// URL is cross origin. The connection allowlist of the initiator network
// context is checked, instead of the isolated network context.
IN_PROC_BROWSER_TEST_F(ConnectionAllowlistTest,
                       SpeculationRulesHeaderCrossOriginPrefetchBlocked) {
  auto server_handle = embedded_https_test_server().StartAndReturnHandle();
  ASSERT_TRUE(server_handle);

  GURL main_url =
      embedded_https_test_server().GetURL("a.test", kSameOriginAllowlistedPage);
  GURL allowed_url = embedded_https_test_server().GetURL("b.test", "/allow.js");
  GURL denied_url = embedded_https_test_server().GetURL("b.test", "/deny.js");

  RegisterResponse("/allow.js", ResponseEntry("console.log('allow');"));
  RegisterResponse("/deny.js", ResponseEntry("console.log('deny');"));
  RegisterResponse(
      kSameOriginAllowlistedPage,
      ResponseEntry("<html><body>Hello</body></html>",
                    {{"Connection-Allowlist",
                      R"(("*://a.test:*/rules.json" "*://b.test:*/allow.js"))"},
                     {"Speculation-Rules", R"("/rules.json")"}}));

  RegisterResponse(
      "/rules.json",
      ResponseEntry(absl::StrFormat(R"(
        {
          "prefetch": [
            {"source": "list", "urls": ["%s", "%s"], "eagerness": "immediate"}
          ]
        }
      )",
                                    allowed_url.spec().c_str(),
                                    denied_url.spec().c_str()),
                    {{"Content-Type", "application/speculationrules+json"}}));

  URLLoaderMonitor monitor;
  EXPECT_TRUE(NavigateToURL(shell(), main_url));

  GURL rules_url = embedded_https_test_server().GetURL("a.test", "/rules.json");
  monitor.WaitForUrls({rules_url, allowed_url});
  EXPECT_EQ(monitor.WaitForRequestCompletion(rules_url).error_code, net::OK);
  EXPECT_EQ(monitor.WaitForRequestCompletion(allowed_url).error_code, net::OK);

  EXPECT_TRUE(WaitForSpeculationRulesPrefetch(
      allowed_url, PrefetchContainer::LoadState::kCompleted,
      PrefetchStatus::kPrefetchSuccessful));
  EXPECT_TRUE(WaitForSpeculationRulesPrefetch(
      denied_url, PrefetchContainer::LoadState::kFailedIneligible,
      PrefetchStatus::kPrefetchIneligibleBlockedByConnectionAllowlist));
}

// Speculation Rules prefetch redirect is allowed by connection allowlist with
// `redirects=allow`.
IN_PROC_BROWSER_TEST_F(ConnectionAllowlistTest,
                       SpeculationRulesPrefetchRedirectAllowed) {
  net::test_server::ControllableHttpResponse controllable_response(
      &embedded_https_test_server(), "/redirect.js");

  auto server_handle = embedded_https_test_server().StartAndReturnHandle();
  ASSERT_TRUE(server_handle);

  GURL main_url =
      embedded_https_test_server().GetURL("a.test", kSameOriginAllowlistedPage);
  GURL redirect_url =
      embedded_https_test_server().GetURL("a.test", "/redirect.js");
  GURL target_url =
      embedded_https_test_server().GetURL("a.test", "/redirect-target.js");

  RegisterResponse("/redirect-target.js",
                   ResponseEntry("console.log('Redirect is allowed');"));
  RegisterResponse(kSameOriginAllowlistedPage,
                   ResponseEntry(absl::StrFormat(R"(
        <html>
          <head>
            <script type="speculationrules">
            {
              "prefetch": [
                {
                  "source": "list",
                  "urls": ["%s"],
                  "eagerness": "immediate"
                }
              ]
            }
            </script>
          </head>
          <body>Hello</body>
        </html>
      )",
                                                 redirect_url.spec().c_str()),
                                 {{"Connection-Allowlist",
                                   "(response-origin);redirects=allow"}}));

  EXPECT_TRUE(NavigateToURL(shell(), main_url));

  controllable_response.WaitForRequest();
  controllable_response.Send(
      "HTTP/1.1 302 Found\r\n"
      "Location: " +
      target_url.spec() + "\r\n\r\n");
  controllable_response.Done();

  EXPECT_TRUE(WaitForSpeculationRulesPrefetch(
      redirect_url, PrefetchContainer::LoadState::kCompleted,
      PrefetchStatus::kPrefetchSuccessful));
}

// Speculation Rules prefetch redirect is blocked by connection allowlist with
// `redirects=block`.
IN_PROC_BROWSER_TEST_F(ConnectionAllowlistTest,
                       SpeculationRulesPrefetchRedirectBlocked) {
  net::test_server::ControllableHttpResponse controllable_response(
      &embedded_https_test_server(), "/redirect.js");

  auto server_handle = embedded_https_test_server().StartAndReturnHandle();
  ASSERT_TRUE(server_handle);

  GURL main_url =
      embedded_https_test_server().GetURL("a.test", kSameOriginAllowlistedPage);
  GURL redirect_url =
      embedded_https_test_server().GetURL("a.test", "/redirect.js");
  GURL target_url =
      embedded_https_test_server().GetURL("a.test", "/redirect-target.js");

  RegisterResponse("/redirect-target.js",
                   ResponseEntry("console.log('Redirect is blocked');"));
  RegisterResponse(kSameOriginAllowlistedPage,
                   ResponseEntry(absl::StrFormat(R"(
        <html>
          <head>
            <script type="speculationrules">
            {
              "prefetch": [
                {
                  "source": "list",
                  "urls": ["%s"],
                  "eagerness": "immediate"
                }
              ]
            }
            </script>
          </head>
          <body>Hello</body>
        </html>
      )",
                                                 redirect_url.spec().c_str()),
                                 {{"Connection-Allowlist",
                                   "(response-origin);redirects=block"}}));

  EXPECT_TRUE(NavigateToURL(shell(), main_url));

  controllable_response.WaitForRequest();
  controllable_response.Send(
      "HTTP/1.1 302 Found\r\n"
      "Location: " +
      target_url.spec() + "\r\n\r\n");
  controllable_response.Done();

  // For an ineligible redirect, the prefetch status is set to
  // `PrefetchStatus::kPrefetchFailedIneligibleRedirect` ignoring the specific
  // `PreloadingEligibility` reason.
  EXPECT_TRUE(WaitForSpeculationRulesPrefetch(
      redirect_url, PrefetchContainer::LoadState::kFailedDeterminedHead,
      PrefetchStatus::kPrefetchFailedIneligibleRedirect));
  EXPECT_EQ(prerender_helper().GetRequestCount(target_url), 0);
}

// Verifies that if a document is controlled by a Service Worker, and the
// document's Connection-Allowlist blocks a URL, the fetch is blocked in Blink
// before it can be forwarded to the Service Worker.
IN_PROC_BROWSER_TEST_F(ConnectionAllowlistTest,
                       ServiceWorkerSubresourceFetchBlocked) {
  RegisterResponse(
      "/sw.js",
      ResponseEntry(
          "self.addEventListener('install', e => self.skipWaiting());\n"
          "self.addEventListener('activate', e => "
          "e.waitUntil(self.clients.claim()));\n"
          "self.addEventListener('fetch', event => {\n"
          "  if (event.request.url.indexOf('cross-origin-resource') !== -1) "
          "{\n"
          "    event.respondWith(fetch(event.request));\n"
          "  }\n"
          "});",
          {{"Content-Type", "text/javascript"}}));

  RegisterResponse(
      kSameOriginAllowlistedPage,
      ResponseEntry("<html><body>Hello</body></html>",
                    {{"Connection-Allowlist", "(response-origin)"}}));

  RegisterResponse(
      "/cross-origin-resource",
      ResponseEntry("allowed-content", {{"Access-Control-Allow-Origin", "*"}}));

  ASSERT_TRUE(embedded_https_test_server().Start());

  GURL main_url =
      embedded_https_test_server().GetURL("a.test", kSameOriginAllowlistedPage);
  GURL cross_origin_url =
      embedded_https_test_server().GetURL("b.test", "/cross-origin-resource");

  EXPECT_TRUE(NavigateToURL(shell(), main_url));

  // Register and activate the Service Worker.
  EXPECT_EQ(true, EvalJs(shell()->web_contents()->GetPrimaryMainFrame(),
                         R"(
            (async () => {
              const reg = await navigator.serviceWorker.register('/sw.js');
              await new Promise(resolve => {
                const worker = reg.installing || reg.waiting || reg.active;
                if (worker.state === 'activated') {
                  resolve();
                } else {
                  worker.addEventListener('statechange', () => {
                    if (worker.state === 'activated') {
                      resolve();
                    }
                  });
                }
              });
              return !!navigator.serviceWorker.controller;
            })();
          )"));

  // Fetch the cross-origin resource.
  // Since the document has Connection-Allowlist: (response-origin), it should
  // be blocked in Blink before reaching the Service Worker.
  EXPECT_TRUE(EvalJs(shell()->web_contents()->GetPrimaryMainFrame(),
                     JsReplace(R"(
            (async () => {
              try {
                await fetch($1);
                return 'success';
              } catch (e) {
                return 'error';
              }
            })();
          )",
                               cross_origin_url))
                  .ExtractString()
                  .starts_with("error"));
}

// Verifies that if the Service Worker lets the fetch fall back to the
// network, the request is blocked (since the document has a
// Connection-Allowlist blocking it).
IN_PROC_BROWSER_TEST_F(ConnectionAllowlistTest,
                       ServiceWorkerSubresourceFetchBlockedByFallback) {
  RegisterResponse(
      "/sw.js",
      ResponseEntry(
          "self.addEventListener('install', e => self.skipWaiting());\n"
          "self.addEventListener('activate', e => "
          "e.waitUntil(self.clients.claim()));\n"
          "self.addEventListener('fetch', event => {\n"
          "  // Do not respond, let it fallback to network\n"
          "});",
          {{"Content-Type", "text/javascript"}}));

  RegisterResponse(
      kSameOriginAllowlistedPage,
      ResponseEntry("<html><body>Hello</body></html>",
                    {{"Connection-Allowlist", "(response-origin)"}}));

  RegisterResponse(
      "/cross-origin-resource",
      ResponseEntry("denied-content", {{"Access-Control-Allow-Origin", "*"}}));

  ASSERT_TRUE(embedded_https_test_server().Start());

  GURL main_url =
      embedded_https_test_server().GetURL("a.test", kSameOriginAllowlistedPage);
  GURL cross_origin_url =
      embedded_https_test_server().GetURL("b.test", "/cross-origin-resource");

  EXPECT_TRUE(NavigateToURL(shell(), main_url));

  // Register and activate the Service Worker.
  EXPECT_EQ(true, EvalJs(shell()->web_contents()->GetPrimaryMainFrame(),
                         R"(
            (async () => {
              const reg = await navigator.serviceWorker.register('/sw.js');
              await new Promise(resolve => {
                const worker = reg.installing || reg.waiting || reg.active;
                if (worker.state === 'activated') {
                  resolve();
                } else {
                  worker.addEventListener('statechange', () => {
                    if (worker.state === 'activated') {
                      resolve();
                    }
                  });
                }
              });
              return !!navigator.serviceWorker.controller;
            })();
          )"));

  // Fetch the cross-origin resource.
  // The fetch is blocked early in Blink before reaching the SW or falling
  // back.
  EXPECT_TRUE(EvalJs(shell()->web_contents()->GetPrimaryMainFrame(),
                     JsReplace(R"(
            (async () => {
              try {
                await fetch($1);
                return 'success';
              } catch (e) {
                return 'error';
              }
            })();
          )",
                               cross_origin_url))
                  .ExtractString()
                  .starts_with("error"));
}

IN_PROC_BROWSER_TEST_F(ConnectionAllowlistTest,
                       ServiceWorkerSubresourceFetchBlockedForDedicatedWorker) {
  RegisterResponse(
      "/sw.js",
      ResponseEntry(
          "self.addEventListener('install', e => self.skipWaiting());\n"
          "self.addEventListener('activate', e => "
          "e.waitUntil(self.clients.claim()));\n"
          "self.addEventListener('fetch', event => {\n"
          "  if (event.request.url.indexOf('cross-origin-resource') !== -1) "
          "{\n"
          "    event.respondWith(fetch(event.request));\n"
          "  }\n"
          "});",
          {{"Content-Type", "text/javascript"}}));

  // The main page has no Connection-Allowlist.
  RegisterResponse("/index.html",
                   ResponseEntry("<html><body>Hello</body></html>", {}));

  // The worker has Connection-Allowlist: (response-origin).
  RegisterResponse(
      "/worker.js",
      ResponseEntry("self.onmessage = async (e) => {\n"
                    "  try {\n"
                    "    await fetch(e.data.url);\n"
                    "    postMessage('success');\n"
                    "  } catch (err) {\n"
                    "    postMessage('error');\n"
                    "  }\n"
                    "};",
                    {{"Content-Type", "text/javascript"},
                     {"Connection-Allowlist", "(response-origin)"}}));

  RegisterResponse(
      "/cross-origin-resource",
      ResponseEntry("allowed-content", {{"Access-Control-Allow-Origin", "*"}}));

  ASSERT_TRUE(embedded_https_test_server().Start());

  GURL main_url = embedded_https_test_server().GetURL("a.test", "/index.html");
  GURL cross_origin_url =
      embedded_https_test_server().GetURL("b.test", "/cross-origin-resource");

  EXPECT_TRUE(NavigateToURL(shell(), main_url));

  // Register and activate the Service Worker.
  EXPECT_EQ(true, EvalJs(shell()->web_contents()->GetPrimaryMainFrame(),
                         R"(
            (async () => {
              const reg = await navigator.serviceWorker.register('/sw.js');
              await new Promise(resolve => {
                const worker = reg.installing || reg.waiting || reg.active;
                if (worker.state === 'activated') {
                  resolve();
                } else {
                  worker.addEventListener('statechange', () => {
                    if (worker.state === 'activated') {
                      resolve();
                    }
                  });
                }
              });
              return !!navigator.serviceWorker.controller;
            })();
          )"));

  // Start the Dedicated Worker and let it fetch the cross-origin resource.
  // Since the worker has Connection-Allowlist: (response-origin), it should
  // be blocked in Blink before reaching the Service Worker.
  EXPECT_EQ("error", EvalJs(shell()->web_contents()->GetPrimaryMainFrame(),
                            JsReplace(R"(
            (async () => {
              const worker = new Worker('/worker.js');
              const result = await new Promise(resolve => {
                worker.onmessage = e => resolve(e.data);
                worker.postMessage({url: $1});
              });
              worker.terminate();
              return result;
            })();
          )",
                                      cross_origin_url)));
}

IN_PROC_BROWSER_TEST_F(ConnectionAllowlistTest,
                       ServiceWorkerConnectionAllowlistEnforced) {
  RegisterResponse(
      "/sw.js",
      ResponseEntry(
          "self.addEventListener('install', e => self.skipWaiting());\n"
          "self.addEventListener('activate', e => "
          "e.waitUntil(self.clients.claim()));\n"
          "self.addEventListener('fetch', event => {\n"
          "  if (event.request.url.indexOf('cross-origin-resource') !== -1) "
          "{\n"
          "    event.respondWith(fetch(event.request));\n"
          "  }\n"
          "});",
          {{"Content-Type", "text/javascript"},
           {"Connection-Allowlist", "(response-origin)"}}));

  // Main page has NO Connection-Allowlist.
  RegisterResponse(kSameOriginAllowlistedPage,
                   ResponseEntry("<html><body>Hello</body></html>", {}));

  RegisterResponse(
      "/cross-origin-resource",
      ResponseEntry("allowed-content", {{"Access-Control-Allow-Origin", "*"}}));

  ASSERT_TRUE(embedded_https_test_server().Start());

  GURL main_url =
      embedded_https_test_server().GetURL("a.test", kSameOriginAllowlistedPage);
  GURL cross_origin_url =
      embedded_https_test_server().GetURL("b.test", "/cross-origin-resource");

  URLLoaderMonitor monitor;
  EXPECT_TRUE(NavigateToURL(shell(), main_url));

  // Register and activate the Service Worker.
  EXPECT_EQ(true, EvalJs(shell()->web_contents()->GetPrimaryMainFrame(),
                         R"(
            (async () => {
              const reg = await navigator.serviceWorker.register('/sw.js');
              await new Promise(resolve => {
                const worker = reg.installing || reg.waiting || reg.active;
                if (worker.state === 'activated') {
                  resolve();
                } else {
                  worker.addEventListener('statechange', () => {
                    if (worker.state === 'activated') {
                      resolve();
                    }
                  });
                }
              });
              return !!navigator.serviceWorker.controller;
            })();
          )"));

  // Fetch the cross-origin resource.
  // The fetch is allowed by the document, but blocked in the Network Service
  // when the Service Worker tries to fetch it.
  EXPECT_TRUE(EvalJs(shell()->web_contents()->GetPrimaryMainFrame(),
                     JsReplace(R"(
            (async () => {
              try {
                await fetch($1);
                return 'success';
              } catch (e) {
                return 'error';
              }
            })();
          )",
                               cross_origin_url))
                  .ExtractString()
                  .starts_with("error"));

  EXPECT_EQ(monitor.WaitForRequestCompletion(cross_origin_url).error_code,
            net::ERR_NETWORK_ACCESS_REVOKED);
}

// Verifies that Navigation Preload is subject to the Service Worker's
// Connection-Allowlist. If a Service Worker with a strict
// Connection-Allowlist (e.g. empty allowlist "()" which blocks all
// connections) enables navigation preload, the preload request should be
// blocked, causing the FetchEvent promise to reject and the navigation to
// fail.
IN_PROC_BROWSER_TEST_F(
    ConnectionAllowlistTest,
    ServiceWorkerNavigationPreloadEnforcesServiceWorkerAllowlist) {
  RegisterResponse(
      "/sw.js",
      ResponseEntry(
          "self.addEventListener('install', e => self.skipWaiting());\n"
          "self.addEventListener('activate', e => {\n"
          "  e.waitUntil(Promise.all([\n"
          "    self.registration.navigationPreload.enable(),\n"
          "    self.clients.claim()\n"
          "  ]));\n"
          "});\n"
          "self.addEventListener('fetch', event => {\n"
          "  if (event.request.url.indexOf('controlled-page') !== -1) {\n"
          "    event.respondWith(async function() {\n"
          "      const response = await event.preloadResponse;\n"
          "      if (response) {\n"
          "        return response;\n"
          "      }\n"
          "      return new Response('no-preload-response');\n"
          "    }());\n"
          "  }\n"
          "});",
          {{"Content-Type", "text/javascript"},
           {"Connection-Allowlist", "()"}}));

  RegisterResponse("/controlled-page",
                   ResponseEntry("preload-response-content", {}));

  // Main page has NO Connection-Allowlist.
  RegisterResponse("/main.html",
                   ResponseEntry("<html><body>Hello</body></html>", {}));

  ASSERT_TRUE(embedded_https_test_server().Start());

  GURL main_url = embedded_https_test_server().GetURL("a.test", "/main.html");
  GURL controlled_url =
      embedded_https_test_server().GetURL("a.test", "/controlled-page");

  EXPECT_TRUE(NavigateToURL(shell(), main_url));

  // Register and activate the Service Worker.
  EXPECT_EQ(true, EvalJs(shell()->web_contents()->GetPrimaryMainFrame(),
                         R"(
            (async () => {
              const reg = await navigator.serviceWorker.register('/sw.js');
              await new Promise(resolve => {
                const worker = reg.installing || reg.waiting || reg.active;
                if (worker.state === 'activated') {
                  resolve();
                } else {
                  worker.addEventListener('statechange', () => {
                    if (worker.state === 'activated') {
                      resolve();
                    }
                  });
                }
              });
              return !!navigator.serviceWorker.controller;
            })();
          )"));

  // Navigate to the controlled page.
  // The preload request is to a.test/controlled-page.
  // Since the Service Worker's allowlist is empty () (which blocks all
  // connections), the navigation preload request is blocked, causing the
  // fetch event to fail and the navigation to fail with net::ERR_FAILED.
  TestNavigationObserver nav_observer(shell()->web_contents());
  EXPECT_TRUE(ExecJs(shell()->web_contents(),
                     JsReplace("window.location.href = $1", controlled_url)));
  nav_observer.Wait();

  EXPECT_FALSE(nav_observer.last_navigation_succeeded());
  EXPECT_EQ(net::ERR_FAILED, nav_observer.last_net_error_code());
}

// Verifies that a navigation triggered via WindowClient.navigate() is subject
// to the Service Worker's Connection-Allowlist to see if the URL is allowed.
// Once the navigation request starts, it considers the document being
// navigated as the initiator in the current spec and implementation. We keep
// that invariant and check for the document's CA for URL allowed and redirects
// too.
IN_PROC_BROWSER_TEST_F(
    ConnectionAllowlistTest,
    ServiceWorkerWindowClientNavigateEnforcesServiceWorkerAndDocumentAllowlists) {
  RegisterResponse(
      "/sw.js",
      ResponseEntry(
          "self.addEventListener('install', e => self.skipWaiting());\n"
          "self.addEventListener('activate', e => "
          "e.waitUntil(self.clients.claim()));\n"
          "self.addEventListener('message', event => {\n"
          "  event.waitUntil(async function() {\n"
          "    const clients = await self.clients.matchAll({type: "
          "'window'});\n"
          "    for (const client of clients) {\n"
          "      try {\n"
          "        await client.navigate(event.data.url);\n"
          "        event.source.postMessage({result: 'success'});\n"
          "      } catch (e) {\n"
          "        event.source.postMessage({result: 'failure', error: "
          "e.message});\n"
          "      }\n"
          "    }\n"
          "  }());\n"
          "});",
          {{"Content-Type", "text/javascript"},
           {"Connection-Allowlist", "()"}}));

  RegisterResponse("/main.html",
                   ResponseEntry("<html><body>Hello</body></html>", {}));
  RegisterResponse("/final.html", ResponseEntry("final-content", {}));

  ASSERT_TRUE(embedded_https_test_server().Start());

  GURL main_url = embedded_https_test_server().GetURL("a.test", "/main.html");
  GURL target_url =
      embedded_https_test_server().GetURL("a.test", "/final.html");

  EXPECT_TRUE(NavigateToURL(shell(), main_url));

  // Register and activate the Service Worker.
  EXPECT_EQ(true, EvalJs(shell()->web_contents()->GetPrimaryMainFrame(),
                         R"(
            (async () => {
              const reg = await navigator.serviceWorker.register('/sw.js');
              await new Promise(resolve => {
                const worker = reg.installing || reg.waiting || reg.active;
                if (worker.state === 'activated') {
                  resolve();
                } else {
                  worker.addEventListener('statechange', () => {
                    if (worker.state === 'activated') {
                      resolve();
                    }
                  });
                }
              });
              return !!navigator.serviceWorker.controller;
            })();
          )"));

  // Tell the Service Worker to navigate the client window to target_url.
  // Since the Service Worker's allowlist is empty () (prohibiting all
  // connections), the navigate() promise should reject.
  EXPECT_EQ("failure", EvalJs(shell()->web_contents(), JsReplace(R"(
      new Promise(resolve => {
        navigator.serviceWorker.addEventListener('message', event => {
          resolve(event.data.result);
        }, {once: true});
        navigator.serviceWorker.controller.postMessage({url: $1});
      });
  )",
                                                                 target_url)));
}

// Verifies that a navigation triggered via WindowClient.navigate() is subject
// to the Document's Connection-Allowlist, even when the initial URL is
// allowed but redirects are disallowed (default Connection Allowlist behavior).
IN_PROC_BROWSER_TEST_F(
    ConnectionAllowlistTest,
    ServiceWorkerWindowClientNavigateRedirectObeysDocumentAllowlist) {
  RegisterResponse(
      "/sw.js",
      ResponseEntry(
          "self.addEventListener('install', e => self.skipWaiting());\n"
          "self.addEventListener('activate', e => "
          "e.waitUntil(self.clients.claim()));\n"
          "self.addEventListener('message', event => {\n"
          "  event.waitUntil(async function() {\n"
          "    const clients = await self.clients.matchAll({type: 'window'});\n"
          "    for (const client of clients) {\n"
          "      try {\n"
          "        await client.navigate(event.data.url);\n"
          "      } catch (e) {}\n"
          "    }\n"
          "  }());\n"
          "});",
          {{"Content-Type", "text/javascript"}}));

  RegisterResponse("/main.html",
                   ResponseEntry("<html><body>Hello</body></html>",
                                 {{"Connection-Allowlist",
                                   R"((response-origin "*://a.test:*/*"))"}}));
  RegisterResponse("/final.html", ResponseEntry("final-content", {}));

  ASSERT_TRUE(embedded_https_test_server().Start());

  GURL main_url = embedded_https_test_server().GetURL("a.test", "/main.html");
  // Initial URL is on a.test (allowed) but it redirects (disallowed)
  GURL target_url = embedded_https_test_server().GetURL(
      "a.test", "/cross-site/b.test/final.html");
  GURL final_url = embedded_https_test_server().GetURL("b.test", "/final.html");

  EXPECT_TRUE(NavigateToURL(shell(), main_url));

  // Register and activate the Service Worker.
  EXPECT_EQ(true, EvalJs(shell()->web_contents()->GetPrimaryMainFrame(),
                         R"(
             (async () => {
               const reg = await navigator.serviceWorker.register('/sw.js');
               await new Promise(resolve => {
                 const worker = reg.installing || reg.waiting || reg.active;
                 if (worker.state === 'activated') {
                   resolve();
                 } else {
                   worker.addEventListener('statechange', () => {
                     if (worker.state === 'activated') {
                       resolve();
                     }
                   });
                 }
               });
               return !!navigator.serviceWorker.controller;
             })();
           )"));

  TestNavigationObserver nav_observer(shell()->web_contents());
  EXPECT_TRUE(ExecJs(
      shell()->web_contents(),
      JsReplace("navigator.serviceWorker.controller.postMessage({url: $1});",
                target_url)));
  nav_observer.Wait();

  EXPECT_FALSE(nav_observer.last_navigation_succeeded());
  EXPECT_EQ(net::ERR_UNSAFE_REDIRECT, nav_observer.last_net_error_code());
}

// Verifies that a navigation triggered via WindowClient.navigate() is subject
// to the Document's Connection-Allowlist when the destination URL is allowed
// by the Service Worker's Connection-Allowlist but blocked by the Document's
// Connection-Allowlist.
IN_PROC_BROWSER_TEST_F(
    ConnectionAllowlistTest,
    ServiceWorkerWindowClientNavigateObeysDocumentAllowlist) {
  RegisterResponse(
      "/sw.js",
      ResponseEntry(
          "self.addEventListener('install', e => self.skipWaiting());\n"
          "self.addEventListener('activate', e => "
          "e.waitUntil(self.clients.claim()));\n"
          "self.addEventListener('message', event => {\n"
          "  event.waitUntil(async function() {\n"
          "    const clients = await self.clients.matchAll({type: 'window'});\n"
          "    for (const client of clients) {\n"
          "      try {\n"
          "        await client.navigate(event.data.url);\n"
          "      } catch (e) {}\n"
          "    }\n"
          "  }());\n"
          "});",
          {{"Content-Type", "text/javascript"},
           {"Connection-Allowlist",
            R"((response-origin "*://a.test:*/*" "*://b.test:*/*"))"}}));

  RegisterResponse("/main.html",
                   ResponseEntry("<html><body>Hello</body></html>",
                                 {{"Connection-Allowlist",
                                   R"((response-origin "*://a.test:*/*"))"}}));
  RegisterResponse("/final.html", ResponseEntry("final-content", {}));

  ASSERT_TRUE(embedded_https_test_server().Start());

  GURL main_url = embedded_https_test_server().GetURL("a.test", "/main.html");
  GURL target_url =
      embedded_https_test_server().GetURL("b.test", "/final.html");

  EXPECT_TRUE(NavigateToURL(shell(), main_url));

  // Register and activate the Service Worker.
  EXPECT_EQ(true, EvalJs(shell()->web_contents()->GetPrimaryMainFrame(),
                         R"(
             (async () => {
               const reg = await navigator.serviceWorker.register('/sw.js');
               await new Promise(resolve => {
                 const worker = reg.installing || reg.waiting || reg.active;
                 if (worker.state === 'activated') {
                   resolve();
                 } else {
                   worker.addEventListener('statechange', () => {
                     if (worker.state === 'activated') {
                       resolve();
                     }
                   });
                 }
               });
               return !!navigator.serviceWorker.controller;
             })();
           )"));

  TestNavigationObserver nav_observer(shell()->web_contents());
  EXPECT_TRUE(ExecJs(
      shell()->web_contents(),
      JsReplace("navigator.serviceWorker.controller.postMessage({url: $1});",
                target_url)));
  nav_observer.Wait();

  EXPECT_FALSE(nav_observer.last_navigation_succeeded());
  EXPECT_EQ(net::ERR_NETWORK_ACCESS_REVOKED,
            nav_observer.last_net_error_code());
}

// Verifies that clients.openWindow() is subject to the Service Worker's
// Connection-Allowlist.
IN_PROC_BROWSER_TEST_F(
    ConnectionAllowlistTest,
    ServiceWorkerClientsOpenWindowEnforcesServiceWorkerAllowlist) {
  RegisterResponse(
      "/sw.js",
      ResponseEntry(
          R"(self.addEventListener('install', e => self.skipWaiting());
self.addEventListener('activate', e => {
  e.waitUntil(self.clients.claim());
});
self.addEventListener('notificationclick', event => {
  event.waitUntil(async function() {
    try {
      await self.clients.openWindow(event.notification.body);
      const clients = await self.clients.matchAll({type: 'window'});
      for (const client of clients) {
        client.postMessage({result: 'success'});
      }
    } catch (e) {
      const clients = await self.clients.matchAll({type: 'window'});
      for (const client of clients) {
        client.postMessage({
          result: 'failure',
          error: e.message
        });
      }
    }
  }());
});)",
          {{"Content-Type", "text/javascript"},
           {"Connection-Allowlist", "()"}}));

  RegisterResponse("/main.html",
                   ResponseEntry("<html><body>Hello</body></html>", {}));
  RegisterResponse("/final.html", ResponseEntry("final-content", {}));

  ASSERT_TRUE(embedded_https_test_server().Start());

  GURL main_url = embedded_https_test_server().GetURL("a.test", "/main.html");
  GURL target_url =
      embedded_https_test_server().GetURL("a.test", "/final.html");

  EXPECT_TRUE(NavigateToURL(shell(), main_url));

  // Register and activate the Service Worker, and set up message listener.
  EXPECT_EQ(true, EvalJs(shell()->web_contents()->GetPrimaryMainFrame(),
                         R"(
             (async () => {
               const reg = await navigator.serviceWorker.register('/sw.js');
               await new Promise(resolve => {
                 const worker = reg.installing || reg.waiting || reg.active;
                 if (worker.state === 'activated') {
                   resolve();
                 } else {
                   worker.addEventListener('statechange', () => {
                     if (worker.state === 'activated') {
                       resolve();
                     }
                   });
                 }
               });
               window.sw_messages = [];
               navigator.serviceWorker.addEventListener('message', event => {
                 window.sw_messages.push(event.data);
                 if (window.on_sw_message) window.on_sw_message(event.data);
               });
               return !!navigator.serviceWorker.controller;
             })();
           )"));

  // Dispatch notification click.
  StoragePartition* partition = shell()
                                    ->web_contents()
                                    ->GetBrowserContext()
                                    ->GetDefaultStoragePartition();
  scoped_refptr<ServiceWorkerContextWrapper> wrapper =
      static_cast<ServiceWorkerContextWrapper*>(
          partition->GetServiceWorkerContext());

  GURL scope_url = embedded_https_test_server().GetURL("a.test", "/");

  // Ensure the service worker is started.
  base::RunLoop run_loop;
  wrapper->StartActiveServiceWorker(
      scope_url,
      blink::StorageKey::CreateFirstParty(url::Origin::Create(scope_url)),
      base::BindOnce(
          [](base::OnceClosure quit, blink::ServiceWorkerStatusCode status) {
            EXPECT_EQ(blink::ServiceWorkerStatusCode::kOk, status);
            std::move(quit).Run();
          },
          run_loop.QuitClosure()));
  run_loop.Run();

  blink::PlatformNotificationData notification_data;
  notification_data.body = base::UTF8ToUTF16(target_url.spec());

  content::DispatchServiceWorkerNotificationClick(wrapper.get(), scope_url,
                                                  notification_data);

  // Expect failure since the SW CA blocks everything.
  EXPECT_EQ("failure", EvalJs(shell()->web_contents(), R"(
      new Promise(resolve => {
        if (window.sw_messages.length > 0) {
          resolve(window.sw_messages[0].result);
        } else {
          window.on_sw_message = data => {
            resolve(data.result);
          };
        }
      });
  )"));

  // Verify that no new window was opened.
  EXPECT_EQ(1u, Shell::windows().size());
}

// Verifies that clients.openWindow() succeeds when the destination URL is
// allowed by the Service Worker's Connection-Allowlist.
IN_PROC_BROWSER_TEST_F(
    ConnectionAllowlistTest,
    ServiceWorkerClientsOpenWindowObeysServiceWorkerAllowlist) {
  RegisterResponse(
      "/sw.js",
      ResponseEntry(
          R"(self.addEventListener('install', e => self.skipWaiting());
self.addEventListener('activate', e => {
  e.waitUntil(self.clients.claim());
});
self.addEventListener('notificationclick', event => {
  event.waitUntil(async function() {
    try {
      await self.clients.openWindow(event.notification.body);
      const clients = await self.clients.matchAll({type: 'window'});
      for (const client of clients) {
        client.postMessage({result: 'success'});
      }
    } catch (e) {
      const clients = await self.clients.matchAll({type: 'window'});
      for (const client of clients) {
        client.postMessage({
          result: 'failure',
          error: e.message
        });
      }
    }
  }());
});)",
          {{"Content-Type", "text/javascript"},
           {"Connection-Allowlist", R"((response-origin "*://a.test:*/*"))"}}));

  RegisterResponse("/main.html",
                   ResponseEntry("<html><body>Hello</body></html>", {}));
  RegisterResponse("/final.html", ResponseEntry("final-content", {}));

  ASSERT_TRUE(embedded_https_test_server().Start());

  GURL main_url = embedded_https_test_server().GetURL("a.test", "/main.html");
  GURL target_url =
      embedded_https_test_server().GetURL("a.test", "/final.html");

  EXPECT_TRUE(NavigateToURL(shell(), main_url));

  // Register and activate the Service Worker, and set up message listener.
  EXPECT_EQ(true, EvalJs(shell()->web_contents()->GetPrimaryMainFrame(),
                         R"(
             (async () => {
               const reg = await navigator.serviceWorker.register('/sw.js');
               await new Promise(resolve => {
                 const worker = reg.installing || reg.waiting || reg.active;
                 if (worker.state === 'activated') {
                   resolve();
                 } else {
                   worker.addEventListener('statechange', () => {
                     if (worker.state === 'activated') {
                       resolve();
                     }
                   });
                 }
               });
               window.sw_messages = [];
               navigator.serviceWorker.addEventListener('message', event => {
                 window.sw_messages.push(event.data);
                 if (window.on_sw_message) window.on_sw_message(event.data);
               });
               return !!navigator.serviceWorker.controller;
             })();
           )"));

  // Dispatch notification click.
  StoragePartition* partition = shell()
                                    ->web_contents()
                                    ->GetBrowserContext()
                                    ->GetDefaultStoragePartition();
  scoped_refptr<ServiceWorkerContextWrapper> wrapper =
      static_cast<ServiceWorkerContextWrapper*>(
          partition->GetServiceWorkerContext());

  GURL scope_url = embedded_https_test_server().GetURL("a.test", "/");

  // Ensure the service worker is started.
  base::RunLoop run_loop;
  wrapper->StartActiveServiceWorker(
      scope_url,
      blink::StorageKey::CreateFirstParty(url::Origin::Create(scope_url)),
      base::BindOnce(
          [](base::OnceClosure quit, blink::ServiceWorkerStatusCode status) {
            EXPECT_EQ(blink::ServiceWorkerStatusCode::kOk, status);
            std::move(quit).Run();
          },
          run_loop.QuitClosure()));
  run_loop.Run();

  blink::PlatformNotificationData notification_data;
  notification_data.body = base::UTF8ToUTF16(target_url.spec());

  content::WebContentsAddedObserver new_window_observer;
  TestNavigationObserver nav_observer(target_url);
  nav_observer.StartWatchingNewWebContents();

  content::DispatchServiceWorkerNotificationClick(wrapper.get(), scope_url,
                                                  notification_data);

  // Expect success since the SW CA allows a.test.
  EXPECT_EQ("success", EvalJs(shell()->web_contents(), R"(
      new Promise(resolve => {
        if (window.sw_messages.length > 0) {
          resolve(window.sw_messages[0].result);
        } else {
          window.on_sw_message = data => {
            resolve(data.result);
          };
        }
      });
  )"));

  nav_observer.Wait();
  EXPECT_TRUE(nav_observer.last_navigation_succeeded());
  EXPECT_EQ(target_url, nav_observer.last_navigation_url());

  // Verify that a new window was opened.
  WebContents* new_window = new_window_observer.GetWebContents();
  EXPECT_TRUE(new_window);
}

class ConnectionAllowlistSyntheticResponseTest
    : public ConnectionAllowlistTest {
 public:
  ConnectionAllowlistSyntheticResponseTest() {
    synthetic_response_feature_list_.InitWithFeaturesAndParameters(
        {{blink::features::kServiceWorkerSyntheticResponse,
          {{blink::features::kServiceWorkerSyntheticResponseAllowedUrl.name,
            "https://b.test/synthetic_response?query=foo"}}},
         {network::features::kURLLoaderUseProvidedResponseBodyStream, {}},
         {network::features::kServiceWorkerSyntheticResponseHeaderCheck, {}}},
        {});
  }

 private:
  base::test::ScopedFeatureList synthetic_response_feature_list_;
};

IN_PROC_BROWSER_TEST_F(ConnectionAllowlistSyntheticResponseTest,
                       SyntheticResponseBlockedByInitiatorAllowlist) {
  RegisterResponse(
      kSameOriginAllowlistedPage,
      ResponseEntry("<html><body>Hello</body></html>",
                    {{"Connection-Allowlist", "(response-origin)"}}));
  ASSERT_TRUE(embedded_https_test_server().Start());

  GURL main_url =
      embedded_https_test_server().GetURL("a.test", kSameOriginAllowlistedPage);
  GURL target_url = embedded_https_test_server().GetURL(
      "b.test", "/synthetic_response?query=foo");

  EXPECT_TRUE(NavigateToURL(shell(), main_url));

  // Navigate to a cross-origin URL that is eligible for Synthetic Response.
  // Since the initiator page has Connection-Allowlist: (response-origin),
  // this cross-origin navigation must be blocked and fail with
  // net::ERR_NETWORK_ACCESS_REVOKED.
  TestNavigationObserver nav_observer(shell()->web_contents());
  EXPECT_FALSE(NavigateToURLFromRenderer(shell()->web_contents(), target_url));

  nav_observer.Wait();
  EXPECT_FALSE(nav_observer.last_navigation_succeeded());
  EXPECT_EQ(net::ERR_NETWORK_ACCESS_REVOKED,
            nav_observer.last_net_error_code());
}

IN_PROC_BROWSER_TEST_F(
    ConnectionAllowlistTest,
    ServiceWorkerRaceNetworkRequestBypassesServiceWorkerAllowlist) {
  // Register the service worker script with Connection-Allowlist which blocks
  // connections except for the service worker script and its imports. The
  // service worker script imports the static router script to configure
  // 'race-network-and-fetch-handler'.
  RegisterResponse(
      "/service_worker/sw.js",
      ResponseEntry(
          "importScripts('/service_worker/static_router_race_match_all.js');",
          {{"Content-Type", "text/javascript"},
           {"Connection-Allowlist",
            R"((response-origin "*://a.test:*/service_worker/*"))"}}));

  RegisterResponse(kSameOriginAllowlistedPage,
                   ResponseEntry("<html><body>Hello</body></html>", {}));

  // The race request will fetch `/service_worker/controlled-page`.
  RegisterResponse("/service_worker/controlled-page",
                   ResponseEntry("race-response-content", {}));

  ASSERT_TRUE(embedded_https_test_server().Start());

  GURL main_url =
      embedded_https_test_server().GetURL("a.test", kSameOriginAllowlistedPage);
  GURL controlled_url = embedded_https_test_server().GetURL(
      "a.test", "/service_worker/controlled-page?sw_slow");

  EXPECT_TRUE(NavigateToURL(shell(), main_url));

  // Register and activate the Service Worker.
  EXPECT_EQ(true, EvalJs(shell()->web_contents()->GetPrimaryMainFrame(),
                         R"(
            (async () => {
              const reg = await navigator.serviceWorker.register(
                  '/service_worker/sw.js');
              await new Promise(resolve => {
                const worker = reg.installing || reg.waiting || reg.active;
                if (worker.state === 'activated') {
                  resolve();
                } else {
                  worker.addEventListener('statechange', () => {
                    if (worker.state === 'activated') {
                      resolve();
                    }
                  });
                }
              });
              return reg.active && reg.active.state === 'activated';
            })();
          )"));

  // Navigate to the controlled page.
  // The service worker's fetch handler is delayed (sw_slow), so the parallel
  // RaceNetworkRequest will complete first.
  // Although the Service Worker's allowlist is empty () (prohibiting all
  // connections), the RaceNetworkRequest succeeds because it bypasses the
  // SW's allowlist (passes std::nullopt).
  TestNavigationObserver nav_observer(shell()->web_contents());
  EXPECT_TRUE(ExecJs(shell()->web_contents(),
                     JsReplace("window.location.href = $1", controlled_url)));
  nav_observer.Wait();

  EXPECT_TRUE(nav_observer.last_navigation_succeeded());
  EXPECT_EQ(controlled_url, shell()->web_contents()->GetLastCommittedURL());
  EXPECT_EQ("race-response-content",
            EvalJs(shell()->web_contents(), "document.body.innerText")
                .ExtractString());
}

IN_PROC_BROWSER_TEST_F(
    ConnectionAllowlistTest,
    ServiceWorkerRaceNetworkRequestBlockedByInitiatorAllowlist) {
  // Register the service worker script with Connection-Allowlist which blocks
  // connections except for the service worker script and its imports.
  RegisterResponse(
      "/service_worker/sw.js",
      ResponseEntry(
          "importScripts('/service_worker/static_router_race_match_all.js');",
          {{"Content-Type", "text/javascript"},
           {"Connection-Allowlist",
            R"((response-origin "*://a.test:*/service_worker/*"))"}}));

  // /register.html has no connection allowlist so it can register the Service
  // Worker.
  RegisterResponse(
      "/register.html",
      ResponseEntry("<html><body>Register page</body></html>", {}));

  // /initiator.html has Connection-Allowlist: () which blocks all
  // connections.
  RegisterResponse("/initiator.html",
                   ResponseEntry("<html><body>Initiator page</body></html>",
                                 {{"Connection-Allowlist", "()"}}));

  // The race request will fetch `/service_worker/controlled-page`.
  RegisterResponse("/service_worker/controlled-page",
                   ResponseEntry("race-response-content", {}));

  ASSERT_TRUE(embedded_https_test_server().Start());

  GURL register_url =
      embedded_https_test_server().GetURL("a.test", "/register.html");
  GURL initiator_url =
      embedded_https_test_server().GetURL("a.test", "/initiator.html");
  GURL controlled_url = embedded_https_test_server().GetURL(
      "a.test", "/service_worker/controlled-page?sw_slow");

  // Go to the register page.
  EXPECT_TRUE(NavigateToURL(shell(), register_url));

  // Register and activate the Service Worker.
  EXPECT_EQ(true, EvalJs(shell()->web_contents()->GetPrimaryMainFrame(),
                         R"(
            (async () => {
              const reg = await navigator.serviceWorker.register(
                  '/service_worker/sw.js');
              await new Promise(resolve => {
                const worker = reg.installing || reg.waiting || reg.active;
                if (worker.state === 'activated') {
                  resolve();
                } else {
                  worker.addEventListener('statechange', () => {
                    if (worker.state === 'activated') {
                      resolve();
                    }
                  });
                }
              });
              return reg.active && reg.active.state === 'activated';
            })();
          )"));

  // Navigate to the initiator page, which has Connection-Allowlist: ().
  EXPECT_TRUE(NavigateToURL(shell(), initiator_url));

  // From the initiator page, navigate to the controlled page.
  // Although the RaceNetworkRequest bypasses the Service Worker's allowlist,
  // it must still be blocked by the initiator page's allowlist, failing with
  // net::ERR_NETWORK_ACCESS_REVOKED.
  TestNavigationObserver nav_observer(shell()->web_contents());
  EXPECT_FALSE(
      NavigateToURLFromRenderer(shell()->web_contents(), controlled_url));
  nav_observer.Wait();

  EXPECT_FALSE(nav_observer.last_navigation_succeeded());
  EXPECT_EQ(net::ERR_NETWORK_ACCESS_REVOKED,
            nav_observer.last_net_error_code());
}

// Observe the error code of prerendering navigation requests. This class is
// required because:
// - `TestNavigationObserver` ignores prerender requests on purpose.
// - `URLLoaderMonitor` fails to monitor prerender requests initiated by the
// URLLoaderFactory obtained by `GetURLLoaderFactoryForBrowserProcess()`.
// `URLLoaderMonitor` needs to be constructed before the URLLoaderFactory is
// created, which is difficult because this URLLoaderFactory is created during
// browser startup.

class PrerenderRequestObserver : public WebContentsObserver {
 public:
  PrerenderRequestObserver(WebContents* web_contents, const GURL& url)
      : WebContentsObserver(web_contents), url_(url) {}
  void DidFinishNavigation(NavigationHandle* navigation_handle) override {
    if (navigation_handle->GetURL() == url_) {
      future_.SetValue(navigation_handle->GetNetErrorCode());
    }
  }

  net::Error TakeErrorCode() { return future_.Take(); }

 private:
  GURL url_;
  base::test::TestFuture<net::Error> future_;
};

// Note SpeculationRules API currently does not support cross-site prerender.
// Only same-site prerender is tested. See crbug.com/1176054.
IN_PROC_BROWSER_TEST_F(ConnectionAllowlistTest, SpeculationRulesPrerender) {
  auto server_handle = embedded_https_test_server().StartAndReturnHandle();
  ASSERT_TRUE(server_handle);

  GURL main_url =
      embedded_https_test_server().GetURL("a.test", kSameOriginAllowlistedPage);
  GURL allowed_url = embedded_https_test_server().GetURL("a.test", "/allow.js");
  GURL denied_url = embedded_https_test_server().GetURL("a.test", "/deny.js");

  RegisterResponse("/allow.js", ResponseEntry("console.log('allow');"));
  RegisterResponse("/deny.js", ResponseEntry("console.log('deny');"));
  RegisterResponse(kSameOriginAllowlistedPage,
                   ResponseEntry(absl::StrFormat(R"(
        <html>
          <head>
            <script type="speculationrules">
            {
              "prerender": [
                {
                  "source": "list",
                  "urls": ["%s", "%s"],
                  "eagerness": "immediate"
                }
              ]
            }
            </script>
          </head>
          <body>Hello</body>
        </html>
      )",
                                                 allowed_url.spec().c_str(),
                                                 denied_url.spec().c_str()),
                                 {{"Connection-Allowlist",
                                   R"(("*://a.test:*/allow.js"))"}}));

  PrerenderRequestObserver allowed_observer(GetWebContents(), allowed_url);
  PrerenderRequestObserver denied_observer(GetWebContents(), denied_url);

  EXPECT_TRUE(NavigateToURL(shell(), main_url));

  // The prefetch to allowed URL ahead of the prerender succeeds. It is then
  // used by the prerendering navigation request.
  if (IsPrerender2FallbackPrefetchSpecRulesEnabled()) {
    EXPECT_TRUE(WaitForSpeculationRulesPrefetch(
        allowed_url, PrefetchContainer::LoadState::kCompleted,
        PrefetchStatus::kPrefetchResponseUsed));
  }

  // Verify allowed URL succeeds.
  EXPECT_EQ(allowed_observer.TakeErrorCode(), net::OK);
  prerender_helper().WaitForPrerenderLoadCompletion(allowed_url);
  EXPECT_TRUE(prerender_helper().GetHostForUrl(allowed_url));
  EXPECT_EQ(prerender_helper().GetRequestCount(allowed_url), 1);

  // The prefetch to denied URL ahead of the prerender is blocked.
  if (IsPrerender2FallbackPrefetchSpecRulesEnabled()) {
    EXPECT_TRUE(WaitForSpeculationRulesPrefetch(
        denied_url, PrefetchContainer::LoadState::kFailedIneligible,
        PrefetchStatus::kPrefetchIneligibleBlockedByConnectionAllowlist));
  }

  // Verify denied URL fails.
  EXPECT_EQ(denied_observer.TakeErrorCode(), net::ERR_NETWORK_ACCESS_REVOKED);
  EXPECT_FALSE(prerender_helper().GetHostForUrl(denied_url));
  EXPECT_EQ(prerender_helper().GetRequestCount(denied_url), 0);
}

// Note SpeculationRules API currently does not support cross-site prerender.
// Only same-site prerender is tested. See crbug.com/1176054.
IN_PROC_BROWSER_TEST_F(ConnectionAllowlistTest,
                       SpeculationRulesHeaderPrerender) {
  auto server_handle = embedded_https_test_server().StartAndReturnHandle();
  ASSERT_TRUE(server_handle);

  GURL main_url =
      embedded_https_test_server().GetURL("a.test", kSameOriginAllowlistedPage);
  GURL allowed_url = embedded_https_test_server().GetURL("a.test", "/allow.js");
  GURL denied_url = embedded_https_test_server().GetURL("a.test", "/deny.js");

  RegisterResponse("/allow.js", ResponseEntry("console.log('allow');"));
  RegisterResponse("/deny.js", ResponseEntry("console.log('deny');"));
  RegisterResponse(
      kSameOriginAllowlistedPage,
      ResponseEntry("<html><body>Hello</body></html>",
                    {{"Connection-Allowlist",
                      R"(("*://a.test:*/rules.json" "*://a.test:*/allow.js"))"},
                     {"Speculation-Rules", R"("/rules.json")"}}));

  RegisterResponse(
      "/rules.json",
      ResponseEntry(absl::StrFormat(R"(
        {
          "prerender": [
            {
              "source": "list",
              "urls": ["%s", "%s"],
              "eagerness": "immediate"
            }
          ]
        }
      )",
                                    allowed_url.spec().c_str(),
                                    denied_url.spec().c_str()),
                    {{"Content-Type", "application/speculationrules+json"}}));

  PrerenderRequestObserver allowed_observer(GetWebContents(), allowed_url);
  PrerenderRequestObserver denied_observer(GetWebContents(), denied_url);

  EXPECT_TRUE(NavigateToURL(shell(), main_url));

  // The prefetch to allowed URL ahead of the prerender succeeds. It is then
  // used by the prerendering navigation request.
  if (IsPrerender2FallbackPrefetchSpecRulesEnabled()) {
    EXPECT_TRUE(WaitForSpeculationRulesPrefetch(
        allowed_url, PrefetchContainer::LoadState::kCompleted,
        PrefetchStatus::kPrefetchResponseUsed));
  }

  // Verify allowed URL succeeds.
  EXPECT_EQ(allowed_observer.TakeErrorCode(), net::OK);
  prerender_helper().WaitForPrerenderLoadCompletion(allowed_url);
  EXPECT_TRUE(prerender_helper().GetHostForUrl(allowed_url));
  EXPECT_EQ(prerender_helper().GetRequestCount(allowed_url), 1);

  // The prefetch to denied URL ahead of the prerender is blocked.
  if (IsPrerender2FallbackPrefetchSpecRulesEnabled()) {
    EXPECT_TRUE(WaitForSpeculationRulesPrefetch(
        denied_url, PrefetchContainer::LoadState::kFailedIneligible,
        PrefetchStatus::kPrefetchIneligibleBlockedByConnectionAllowlist));
  }

  // Verify denied URL fails.
  EXPECT_EQ(denied_observer.TakeErrorCode(), net::ERR_NETWORK_ACCESS_REVOKED);
  EXPECT_FALSE(prerender_helper().GetHostForUrl(denied_url));
  EXPECT_EQ(prerender_helper().GetRequestCount(denied_url), 0);
}

IN_PROC_BROWSER_TEST_F(ConnectionAllowlistTest,
                       SpeculationRulesPrerenderRedirectAllowed) {
  net::test_server::ControllableHttpResponse controllable_response(
      &embedded_https_test_server(), "/redirect.js");

  auto server_handle = embedded_https_test_server().StartAndReturnHandle();
  ASSERT_TRUE(server_handle);

  GURL main_url =
      embedded_https_test_server().GetURL("a.test", kSameOriginAllowlistedPage);
  GURL redirect_url =
      embedded_https_test_server().GetURL("a.test", "/redirect.js");
  GURL target_url =
      embedded_https_test_server().GetURL("a.test", "/redirect-target.js");

  RegisterResponse("/redirect-target.js",
                   ResponseEntry("console.log('Redirect is allowed');"));
  RegisterResponse(kSameOriginAllowlistedPage,
                   ResponseEntry(absl::StrFormat(R"(
        <html>
          <head>
            <script type="speculationrules">
            {
              "prerender": [
                {
                  "source": "list",
                  "urls": ["%s"],
                  "eagerness": "immediate"
                }
              ]
            }
            </script>
          </head>
          <body>Hello</body>
        </html>
      )",
                                                 redirect_url.spec().c_str()),
                                 {{"Connection-Allowlist",
                                   "(response-origin);redirects=allow"}}));

  PrerenderRequestObserver observer(shell()->web_contents(), target_url);

  EXPECT_TRUE(NavigateToURL(shell(), main_url));

  controllable_response.WaitForRequest();
  controllable_response.Send(
      "HTTP/1.1 302 Found\r\n"
      "Location: " +
      target_url.spec() + "\r\n\r\n");
  controllable_response.Done();

  // The prefetch ahead of the prerender succeeds. It is then used by the
  // prerendering navigation request.
  if (IsPrerender2FallbackPrefetchSpecRulesEnabled()) {
    EXPECT_TRUE(WaitForSpeculationRulesPrefetch(
        redirect_url, PrefetchContainer::LoadState::kCompleted,
        PrefetchStatus::kPrefetchResponseUsed));
  }

  // Verify that the prerender redirect is allowed.
  EXPECT_EQ(observer.TakeErrorCode(), net::OK);
  prerender_helper().WaitForPrerenderLoadCompletion(redirect_url);
  EXPECT_TRUE(prerender_helper().GetHostForUrl(redirect_url));
  EXPECT_EQ(prerender_helper().GetRequestCount(redirect_url), 1);
}

IN_PROC_BROWSER_TEST_F(ConnectionAllowlistTest,
                       SpeculationRulesPrerenderRedirectBlocked) {
  net::test_server::ControllableHttpResponse controllable_response(
      &embedded_https_test_server(), "/redirect.js");

  auto server_handle = embedded_https_test_server().StartAndReturnHandle();
  ASSERT_TRUE(server_handle);

  GURL main_url =
      embedded_https_test_server().GetURL("a.test", kSameOriginAllowlistedPage);
  GURL redirect_url =
      embedded_https_test_server().GetURL("a.test", "/redirect.js");
  GURL target_url =
      embedded_https_test_server().GetURL("a.test", "/redirect-target.js");

  RegisterResponse("/redirect-target.js",
                   ResponseEntry("console.log('Redirect is blocked');"));
  RegisterResponse(kSameOriginAllowlistedPage,
                   ResponseEntry(absl::StrFormat(R"(
        <html>
          <head>
            <script type="speculationrules">
            {
              "prerender": [
                {
                  "source": "list",
                  "urls": ["%s"],
                  "eagerness": "immediate"
                }
              ]
            }
            </script>
          </head>
          <body>Hello</body>
        </html>
      )",
                                                 redirect_url.spec().c_str()),
                                 {{"Connection-Allowlist",
                                   "(response-origin);redirects=block"}}));

  PrerenderRequestObserver observer(shell()->web_contents(), redirect_url);

  EXPECT_TRUE(NavigateToURL(shell(), main_url));

  controllable_response.WaitForRequest();
  controllable_response.Send(
      "HTTP/1.1 302 Found\r\n"
      "Location: " +
      target_url.spec() + "\r\n\r\n");
  controllable_response.Done();

  // The prefetch ahead of the prerender is blocked by connection allowlist
  // because redirect is not allowed.
  if (IsPrerender2FallbackPrefetchSpecRulesEnabled()) {
    EXPECT_TRUE(WaitForSpeculationRulesPrefetch(
        redirect_url, PrefetchContainer::LoadState::kFailedDeterminedHead,
        PrefetchStatus::kPrefetchFailedIneligibleRedirect));
  }

  // If feature `Prerender2FallbackPrefetchSpecRules` is enabled, the prefetch
  // request fails because the redirect is blocked by connection allowlist. The
  // prerender request is aborted without being sent.
  // Otherwise, there is no prefetch ahead of the prerender, the prerender
  // request redirect is blocked with error code `UNSAFE_REDIRECT`.
  EXPECT_EQ(observer.TakeErrorCode(),
            IsPrerender2FallbackPrefetchSpecRulesEnabled()
                ? net::ERR_ABORTED
                : net::ERR_UNSAFE_REDIRECT);
  EXPECT_FALSE(prerender_helper().GetHostForUrl(redirect_url));
}

class ConnectionAllowlistDevToolsTest : public ConnectionAllowlistTest,
                                        public TestDevToolsProtocolClient {
 public:
  ConnectionAllowlistDevToolsTest() = default;
  ~ConnectionAllowlistDevToolsTest() override = default;

  void SetUpOnMainThread() override {
    ConnectionAllowlistTest::SetUpOnMainThread();
    AttachToWebContents(shell()->web_contents());
  }

  void TearDownOnMainThread() override {
    DetachProtocolClient();
    ConnectionAllowlistTest::TearDownOnMainThread();
  }
};

IN_PROC_BROWSER_TEST_F(ConnectionAllowlistDevToolsTest,
                       DevToolsLoadNetworkResourceEnforcesConnectionAllowlist) {
  RegisterResponse(
      kSameOriginAllowlistedPage,
      ResponseEntry("<html><body>Hello</body></html>",
                    {{"Connection-Allowlist", "(response-origin)"}}));

  RegisterResponse(
      "/cross-origin-resource",
      ResponseEntry("allowed-content", {{"Access-Control-Allow-Origin", "*"}}));

  ASSERT_TRUE(embedded_https_test_server().Start());

  GURL main_url =
      embedded_https_test_server().GetURL("a.test", kSameOriginAllowlistedPage);
  GURL cross_origin_url =
      embedded_https_test_server().GetURL("b.test", "/cross-origin-resource");

  EXPECT_TRUE(NavigateToURL(shell(), main_url));
  SendCommandSync("Network.enable");

  // Load the cross-origin resource using DevTools
  // Network.loadNetworkResource. Since the page has Connection-Allowlist:
  // (response-origin), which only allows connections to its own origin
  // (a.test), the fetch to b.test via DevTools should fail/be blocked.
  base::DictValue params;
  params.Set("frameId", shell()
                            ->web_contents()
                            ->GetPrimaryMainFrame()
                            ->GetDevToolsFrameToken()
                            .ToString());
  params.Set("url", cross_origin_url.spec());

  base::DictValue options;
  options.Set("disableCache", true);
  options.Set("includeCredentials", false);
  params.Set("options", std::move(options));

  const base::DictValue* response =
      SendCommandSync("Network.loadNetworkResource", std::move(params));
  ASSERT_TRUE(response) << (error() ? error()->DebugString() : "Unknown error");

  const base::DictValue* resource = response->FindDict("resource");
  ASSERT_TRUE(resource);

  // The request is blocked, so success should be false.
  EXPECT_FALSE(resource->FindBool("success").value_or(true));

  EXPECT_EQ(resource->FindInt("netError").value_or(0),
            net::ERR_NETWORK_ACCESS_REVOKED);
}

IN_PROC_BROWSER_TEST_F(
    ConnectionAllowlistDevToolsTest,
    DevToolsLoadNetworkResourceEnforcesConnectionAllowlistOnServiceWorker) {
  RegisterResponse(
      "/sw.js",
      ResponseEntry(
          "self.addEventListener('install', e => self.skipWaiting());\n"
          "self.addEventListener('activate', e => "
          "e.waitUntil(self.clients.claim()));\n"
          "self.addEventListener('fetch', event => {});",
          {{"Content-Type", "text/javascript"},
           {"Connection-Allowlist", "(response-origin)"}}));

  RegisterResponse(kSameOriginAllowlistedPage,
                   ResponseEntry("<html><body>Hello</body></html>", {}));

  RegisterResponse(
      "/cross-origin-resource",
      ResponseEntry("allowed-content", {{"Access-Control-Allow-Origin", "*"}}));

  ASSERT_TRUE(embedded_https_test_server().Start());

  GURL main_url =
      embedded_https_test_server().GetURL("a.test", kSameOriginAllowlistedPage);
  GURL cross_origin_url =
      embedded_https_test_server().GetURL("b.test", "/cross-origin-resource");

  EXPECT_TRUE(NavigateToURL(shell(), main_url));

  // Enable auto-attach to attach the Service Worker.
  base::DictValue auto_attach_params;
  auto_attach_params.Set("autoAttach", true);
  auto_attach_params.Set("waitForDebuggerOnStart", false);
  auto_attach_params.Set("flatten", true);
  SendCommandSync("Target.setAutoAttach", std::move(auto_attach_params));

  // Register and activate the Service Worker.
  EXPECT_EQ(true, EvalJs(shell()->web_contents()->GetPrimaryMainFrame(),
                         R"(
              (async () => {
                const reg = await navigator.serviceWorker.register('/sw.js');
                await new Promise(resolve => {
                  const worker = reg.installing || reg.waiting || reg.active;
                  if (worker.state === 'activated') {
                    resolve();
                  } else {
                    worker.addEventListener('statechange', () => {
                      if (worker.state === 'activated') {
                        resolve();
                      }
                    });
                  }
                });
                return !!navigator.serviceWorker.controller;
              })();
            )"));

  // Get session id of the service worker target.
  auto notification = WaitForNotification("Target.attachedToTarget", true);
  const std::string* session_id_ptr = notification.FindString("sessionId");
  ASSERT_TRUE(session_id_ptr);
  std::string session_id = *session_id_ptr;

  SendSessionCommand("Network.enable", base::DictValue(), session_id, true);

  // Load the cross-origin resource using DevTools
  // Network.loadNetworkResource from the Service Worker target session.
  // Since the Service Worker has Connection-Allowlist: (response-origin),
  // which only allows connections to its own origin (a.test),
  // the fetch to b.test via DevTools should fail/be blocked.
  base::DictValue load_params;
  load_params.Set("url", cross_origin_url.spec());

  base::DictValue options;
  options.Set("disableCache", true);
  options.Set("includeCredentials", false);
  load_params.Set("options", std::move(options));

  const base::DictValue* response = SendSessionCommand(
      "Network.loadNetworkResource", std::move(load_params), session_id, true);
  ASSERT_TRUE(response) << (error() ? error()->DebugString() : "Unknown error");

  const base::DictValue* resource = response->FindDict("resource");
  ASSERT_TRUE(resource);

  // The request is blocked, so success should be false.
  EXPECT_FALSE(resource->FindBool("success").value_or(true));

  EXPECT_EQ(resource->FindInt("netError").value_or(0),
            net::ERR_NETWORK_ACCESS_REVOKED);
}

// Verifies that if the initiating document's Connection-Allowlist blocks the
// prefetch URL, the speculation rules prefetch is blocked immediately during
// eligibility check. It is not intercepted by the controlling Service Worker.
IN_PROC_BROWSER_TEST_F(
    ConnectionAllowlistTest,
    SpeculationRulesPrefetchServiceWorkerBlockedByDocumentAllowlist) {
  RegisterResponse("/sw.js",
                   ResponseEntry(R"(
          self.addEventListener('install', e => self.skipWaiting());
          self.addEventListener('activate', e =>
          e.waitUntil(self.clients.claim()));
          self.addEventListener('fetch', event => {
            if (event.request.url.indexOf('controlled-page') !== -1) {
              event.waitUntil(
                caches.open('prefetch-intercepted').then(cache => {
                  return cache.put('/intercepted', new Response('true'));
                })
              );
              event.respondWith(fetch(event.request));
            }
          });
      )",
                                 {{"Content-Type", "text/javascript"}}));

  // /register.html has no connection allowlist so it can register the Service
  // Worker.
  RegisterResponse(
      "/register.html",
      ResponseEntry("<html><body>Register page</body></html>", {}));

  // /initiator.html has Connection-Allowlist: () which blocks all
  // connections (including the prefetch).
  RegisterResponse("/initiator.html",
                   ResponseEntry(R"(
        <html>
          <head>
            <script type="speculationrules">
            {
              "prefetch": [
                {
                  "source": "list",
                  "urls": ["/controlled-page"],
                  "eagerness": "immediate"
                }
              ]
            }
            </script>
          </head>
          <body>Initiator page</body>
        </html>
      )",
                                 {{"Connection-Allowlist", "()"}}));

  RegisterResponse("/controlled-page",
                   ResponseEntry("controlled-page-content", {}));

  ASSERT_TRUE(embedded_https_test_server().Start());

  GURL register_url =
      embedded_https_test_server().GetURL("a.test", "/register.html");
  GURL initiator_url =
      embedded_https_test_server().GetURL("a.test", "/initiator.html");
  GURL controlled_url =
      embedded_https_test_server().GetURL("a.test", "/controlled-page");

  // Go to the register page.
  EXPECT_TRUE(NavigateToURL(shell(), register_url));
  EXPECT_EQ(true, EvalJs(shell()->web_contents()->GetPrimaryMainFrame(),
                         R"(
            (async () => {
              const reg = await navigator.serviceWorker.register(
                  '/sw.js');
              await new Promise(resolve => {
                const worker = reg.installing || reg.waiting || reg.active;
                if (worker.state === 'activated') {
                  resolve();
                } else {
                  worker.addEventListener('statechange', () => {
                    if (worker.state === 'activated') {
                      resolve();
                    }
                  });
                }
              });
              return reg.active && reg.active.state === 'activated';
            })();
          )"));

  // Navigate to the initiator page, which initiates the prefetch.
  EXPECT_TRUE(NavigateToURL(shell(), initiator_url));

  // The prefetch should be blocked by the initiator document's
  // Connection-Allowlist.
  EXPECT_TRUE(WaitForSpeculationRulesPrefetch(
      controlled_url, PrefetchContainer::LoadState::kFailedIneligible,
      PrefetchStatus::kPrefetchIneligibleBlockedByConnectionAllowlist));

  // Verify that the Service Worker did not intercept the prefetch request.
  EXPECT_EQ(false, EvalJs(shell()->web_contents(),
                          R"(
                            caches.open('prefetch-intercepted')
                              .then(c => c.match('/intercepted'))
                              .then(r => !!r)
                          )"));
}

// Verifies that a speculation rules prefetch controlled by a Service Worker is
// subject to the Service Worker's Connection-Allowlist. The document does not
// have a connection allow (so it allows the prefetch). It is then intercepted
// by the controlling Service Worker. Then the prefetch is subject to the
// Service Worker's allowlist. The fetch gets blocked because it does not match
// the Service Worker's allowlist.
IN_PROC_BROWSER_TEST_F(
    ConnectionAllowlistTest,
    SpeculationRulesPrefetchServiceWorkerBlockedByServiceWorkerAllowlist) {
  // Service Worker has Connection-Allowlist: () which blocks all connections.
  RegisterResponse("/sw.js", ResponseEntry(R"(
          self.addEventListener('install', e => self.skipWaiting());
          self.addEventListener('activate', e =>
          e.waitUntil(self.clients.claim()));
          self.addEventListener('fetch', event => {
            if (event.request.url.indexOf('controlled-page') !== -1) {
              event.waitUntil(
                caches.open('prefetch-intercepted').then(cache => {
                  return cache.put('/intercepted', new Response('true'));
                })
              );
              event.respondWith(fetch(event.request));
            }
          });
      )",
                                           {{"Content-Type", "text/javascript"},
                                            {"Connection-Allowlist", "()"}}));

  RegisterResponse(
      "/register.html",
      ResponseEntry("<html><body>Register page</body></html>", {}));

  // /initiator.html has no connection allowlist (so it allows the prefetch).
  RegisterResponse("/initiator.html", ResponseEntry(
                                          R"(
        <html>
          <head>
            <script type="speculationrules">
            {
              "prefetch": [
                {
                  "source": "list",
                  "urls": ["/controlled-page"],
                  "eagerness": "immediate"
                }
              ]
            }
            </script>
          </head>
          <body>Initiator page</body>
        </html>
      )",
                                          {}));

  RegisterResponse("/controlled-page",
                   ResponseEntry("controlled-page-content", {}));

  ASSERT_TRUE(embedded_https_test_server().Start());

  GURL register_url =
      embedded_https_test_server().GetURL("a.test", "/register.html");
  GURL initiator_url =
      embedded_https_test_server().GetURL("a.test", "/initiator.html");
  GURL controlled_url =
      embedded_https_test_server().GetURL("a.test", "/controlled-page");

  URLLoaderMonitor monitor;

  // Go to the register page and register the Service Worker.
  EXPECT_TRUE(NavigateToURL(shell(), register_url));
  EXPECT_EQ(true, EvalJs(shell()->web_contents()->GetPrimaryMainFrame(),
                         R"(
            (async () => {
              const reg = await navigator.serviceWorker.register('/sw.js');
              await new Promise(resolve => {
                const worker = reg.installing || reg.waiting || reg.active;
                if (worker.state === 'activated') {
                  resolve();
                } else {
                  worker.addEventListener('statechange', () => {
                    if (worker.state === 'activated') {
                      resolve();
                    }
                  });
                }
              });
              return reg.active && reg.active.state === 'activated';
            })();
          )"));

  // Navigate to the initiator page, which initiates the prefetch.
  EXPECT_TRUE(NavigateToURL(shell(), initiator_url));

  // The prefetch is intercepted by the Service Worker. Since the Service
  // Worker's allowlist is empty (), the prefetch by the Service Worker is
  // blocked. The speculation rules prefetch container completes with the net
  // error failure status.
  EXPECT_TRUE(WaitForSpeculationRulesPrefetch(
      controlled_url, PrefetchContainer::LoadState::kFailed,
      PrefetchStatus::kPrefetchFailedNetError));
  EXPECT_EQ(monitor.WaitForRequestCompletion(controlled_url).error_code,
            net::ERR_NETWORK_ACCESS_REVOKED);

  // Verify that the Service Worker did intercept the prefetch request.
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return EvalJs(shell()->web_contents(),
                  R"(
                           caches.open('prefetch-intercepted')
                             .then(c => c.match('/intercepted'))
                             .then(r => !!r)
                         )")
        .ExtractBool();
  }));
}

// TODO(crbug.com/40256092): Re-enable this test when we can resolve the
// flakiness.
IN_PROC_BROWSER_TEST_F(ConnectionAllowlistTest,
                       DISABLED_LinkHeaderRecursivePrefetch) {
  auto server_handle = embedded_https_test_server().StartAndReturnHandle();
  ASSERT_TRUE(server_handle);

  const char prefetch_path[] = "/prefetch.html";
  const char preload_path[] = "/preload.js";

  GURL main_url =
      embedded_https_test_server().GetURL("a.test", kSameOriginAllowlistedPage);
  GURL prefetch_url =
      embedded_https_test_server().GetURL("b.test", prefetch_path);
  GURL preload_url =
      embedded_https_test_server().GetURL("c.test", preload_path);

  // Register the main page response, which performs a prefetch to our
  // cross-origin prefetch_url as a main resource. This satisfies the
  // prerequisite for recursive prefetch to occur. This URL satisfies the
  // provided allowlist because it matches the b.test URLPattern, so this
  // cross-origin main resource prefetch should succeed.
  RegisterResponse(
      kSameOriginAllowlistedPage,
      ResponseEntry(
          "<html><body>Hello</body></html>",
          {
              {"Connection-Allowlist",
               R"((response-origin "*://b.test:*/prefetch.html"))"},
              {"Link", absl::StrFormat("<%s>; rel=prefetch; as=document",
                                       prefetch_url.spec())},
          }));

  // Register the prefetch URL response, which performs a preload to the
  // cross-origin preload_url. This gets converted to a prefetch. It should not
  // be allowed because its origin (c.test) does not satisfy the allowlist.
  RegisterResponse(
      prefetch_path,
      ResponseEntry("<html><body>Prefetch</body></html>",
                    {{"Link", absl::StrFormat("<%s>; rel=preload; as=script",
                                              preload_url.spec())},
                     {"Access-Control-Allow-Origin", "*"}}));

  // Register the preload URL response, which would be fetched by the above
  // recursive prefetch, but that should fail.
  RegisterResponse(preload_path,
                   ResponseEntry("console.log('recursive prefetch')",
                                 {{"Access-Control-Allow-Origin", "*"}}));

  URLLoaderMonitor monitor;
  EXPECT_TRUE(NavigateToURL(shell(), main_url));

  // Two cross-origin prefetches fire: the main one, and the recursive one.
  monitor.WaitForUrls({prefetch_url, preload_url});

  // Main prefetch
  EXPECT_EQ(monitor.WaitForRequestCompletion(prefetch_url).error_code, net::OK);
  std::optional<network::ResourceRequest> prefetch_request =
      monitor.GetRequestInfo(prefetch_url);
  ASSERT_TRUE(prefetch_request.has_value());
  EXPECT_EQ(prefetch_request->resource_type,
            static_cast<int>(blink::mojom::ResourceType::kPrefetch));

  // Recursive prefetch, which fails because it doesn't match the Connection
  // Allowlist.
  EXPECT_EQ(monitor.WaitForRequestCompletion(preload_url).error_code,
            net::ERR_NETWORK_ACCESS_REVOKED);
  std::optional<network::ResourceRequest> preload_request =
      monitor.GetRequestInfo(preload_url);
  ASSERT_TRUE(preload_request.has_value());
  EXPECT_EQ(preload_request->resource_type,
            static_cast<int>(blink::mojom::ResourceType::kPrefetch));
}

// `RenderFrameHost::GetConnectionAllowlists()` exposes the Connection-Allowlist
// committed for the document. An enforced allowlist populates `enforced`; a
// report-only allowlist populates `report_only`; a document with no allowlist
// has neither. Browser-process features such as NoStatePrefetch use the
// enforced allowlist to opt out of behavior that is not yet compatible with
// Connection-Allowlist enforcement.
IN_PROC_BROWSER_TEST_F(ConnectionAllowlistTest, GetConnectionAllowlists) {
  RegisterResponse(
      "/enforced.html",
      ResponseEntry("<html><body>enforced</body></html>",
                    {{"Connection-Allowlist", "(response-origin)"}}));
  RegisterResponse("/report-only.html",
                   ResponseEntry("<html><body>report-only</body></html>",
                                 {{"Connection-Allowlist-Report-Only",
                                   "(response-origin)"}}));
  RegisterResponse("/none.html",
                   ResponseEntry("<html><body>none</body></html>", {}));
  ASSERT_TRUE(embedded_https_test_server().Start());

  // An enforced Connection-Allowlist populates `enforced`.
  EXPECT_TRUE(NavigateToURL(shell(), embedded_https_test_server().GetURL(
                                         "a.test", "/enforced.html")));
  EXPECT_TRUE(shell()
                  ->web_contents()
                  ->GetPrimaryMainFrame()
                  ->GetConnectionAllowlists()
                  .enforced.has_value());

  // A report-only Connection-Allowlist populates `report_only`, not `enforced`.
  EXPECT_TRUE(NavigateToURL(shell(), embedded_https_test_server().GetURL(
                                         "a.test", "/report-only.html")));
  EXPECT_FALSE(shell()
                   ->web_contents()
                   ->GetPrimaryMainFrame()
                   ->GetConnectionAllowlists()
                   .enforced.has_value());
  EXPECT_TRUE(shell()
                  ->web_contents()
                  ->GetPrimaryMainFrame()
                  ->GetConnectionAllowlists()
                  .report_only.has_value());

  // No Connection-Allowlist leaves both empty.
  EXPECT_TRUE(NavigateToURL(
      shell(), embedded_https_test_server().GetURL("a.test", "/none.html")));
  EXPECT_FALSE(shell()
                   ->web_contents()
                   ->GetPrimaryMainFrame()
                   ->GetConnectionAllowlists()
                   .enforced.has_value());
  EXPECT_FALSE(shell()
                   ->web_contents()
                   ->GetPrimaryMainFrame()
                   ->GetConnectionAllowlists()
                   .report_only.has_value());
}

// Connection-Allowlist embedded enforcement (the `connectionallowlist` iframe
// attribute). This fixture enables the runtime feature so the renderer delivers
// the attribute. See https://github.com/WICG/connection-allowlists/issues/1.
class ConnectionAllowlistEmbeddedEnforcementTest
    : public ConnectionAllowlistTest {
 public:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    ConnectionAllowlistTest::SetUpCommandLine(command_line);
    // The renderer only delivers the `connectionallowlist` attribute when the
    // ConnectionAllowlistEmbeddedEnforcement runtime feature is enabled, which
    // in turn depends on the ConnectionAllowlist feature.
    command_line->AppendSwitchASCII(
        switches::kEnableBlinkFeatures,
        "ConnectionAllowlist,ConnectionAllowlistEmbeddedEnforcement");
  }

 protected:
  // Appends an iframe carrying `connectionallowlist` to the current document
  // and waits for the framed document's navigation to finish. Returns whether
  // that navigation committed, which is false when embedded enforcement blocks
  // the response.
  bool NavigateFramedDocument(std::string_view connectionallowlist,
                              const GURL& child_url) {
    TestNavigationManager manager(shell()->web_contents(), child_url);
    if (!ExecJs(shell()->web_contents(),
                JsReplace(R"(
        const f = document.createElement('iframe');
        f.setAttribute('connectionallowlist', $1);
        f.src = $2;
        document.body.appendChild(f);
      )",
                          connectionallowlist, child_url))) {
      return false;
    }
    if (!manager.WaitForNavigationFinished()) {
      return false;
    }
    return manager.was_successful();
  }
};

// The renderer parses the `connectionallowlist` attribute into a
// ConnectionAllowlist and delivers it to the browser's FrameTreeNode, and the
// `connectionAllowlist` IDL attribute reflects the content attribute.
// (Enforcement of the delivered value is added in a follow-up CL.)
IN_PROC_BROWSER_TEST_F(ConnectionAllowlistEmbeddedEnforcementTest,
                       AttributeDeliveredToBrowser) {
  RegisterResponse("/embedder.html",
                   ResponseEntry("<html><body></body></html>", {}));
  RegisterResponse("/child.html",
                   ResponseEntry("<html><body>child</body></html>", {}));
  ASSERT_TRUE(embedded_https_test_server().Start());

  GURL embedder_url =
      embedded_https_test_server().GetURL("a.test", "/embedder.html");
  GURL child_url = embedded_https_test_server().GetURL("a.test", "/child.html");
  EXPECT_TRUE(NavigateToURL(shell(), embedder_url));

  constexpr char kAllowlist[] = R"(("https://good.test/" response-origin))";

  TestNavigationObserver observer(shell()->web_contents());
  EXPECT_TRUE(
      ExecJs(shell()->web_contents(), JsReplace(R"(
        const f = document.createElement('iframe');
        f.id = 'test_iframe';
        f.setAttribute('connectionallowlist', $1);
        f.src = $2;
        document.body.appendChild(f);
      )",
                                                kAllowlist, child_url)));
  observer.Wait();

  RenderFrameHost* child_rfh =
      ChildFrameAt(shell()->web_contents()->GetPrimaryMainFrame(), 0);
  ASSERT_TRUE(child_rfh);
  FrameTreeNode* child =
      static_cast<RenderFrameHostImpl*>(child_rfh)->frame_tree_node();

  // The browser received the parsed ConnectionAllowlist on the child's
  // FrameTreeNode. `response-origin` resolution is deferred (the browser
  // resolves it against the frame's response origin later), so it sets
  // `match_response_origin` rather than appearing in the allowlist.
  ASSERT_TRUE(child->connection_allowlist_attribute().has_value());
  const network::ConnectionAllowlist& parsed =
      child->connection_allowlist_attribute().value();
  EXPECT_EQ(parsed.allowlist, std::vector<std::string>({"https://good.test/"}));
  EXPECT_TRUE(parsed.match_response_origin);

  // The `connectionAllowlist` IDL attribute reflects the content attribute.
  EXPECT_EQ(
      kAllowlist,
      EvalJs(shell()->web_contents(),
             "document.getElementById('test_iframe').connectionAllowlist"));
}

// Once a valid `connectionallowlist` value has been delivered to the browser,
// setting the attribute to an invalid value does not clear the browser's
// requirement (fail closed): the invalid value is dropped in the renderer
// without notifying the browser, so the last valid requirement stays in effect.
IN_PROC_BROWSER_TEST_F(ConnectionAllowlistEmbeddedEnforcementTest,
                       InvalidAttributeKeepsPreviousRequirement) {
  RegisterResponse("/embedder.html",
                   ResponseEntry("<html><body></body></html>", {}));
  RegisterResponse("/child.html",
                   ResponseEntry("<html><body>child</body></html>", {}));
  ASSERT_TRUE(embedded_https_test_server().Start());

  GURL embedder_url =
      embedded_https_test_server().GetURL("a.test", "/embedder.html");
  GURL child_url = embedded_https_test_server().GetURL("a.test", "/child.html");
  EXPECT_TRUE(NavigateToURL(shell(), embedder_url));

  constexpr char kAllowlist[] = R"(("https://good.test/"))";

  TestNavigationObserver observer(shell()->web_contents());
  EXPECT_TRUE(
      ExecJs(shell()->web_contents(), JsReplace(R"(
        const f = document.createElement('iframe');
        f.id = 'test_iframe';
        f.setAttribute('connectionallowlist', $1);
        f.src = $2;
        document.body.appendChild(f);
      )",
                                                kAllowlist, child_url)));
  observer.Wait();

  RenderFrameHost* child_rfh =
      ChildFrameAt(shell()->web_contents()->GetPrimaryMainFrame(), 0);
  ASSERT_TRUE(child_rfh);
  FrameTreeNode* child =
      static_cast<RenderFrameHostImpl*>(child_rfh)->frame_tree_node();
  ASSERT_TRUE(child->connection_allowlist_attribute().has_value());
  EXPECT_EQ(child->connection_allowlist_attribute().value().allowlist,
            std::vector<std::string>({"https://good.test/"}));

  // Set the attribute to an invalid (header-injecting) value. The renderer
  // drops it and does not notify the browser, so the delivered requirement is
  // unchanged.
  constexpr char kInvalidAllowlist[] = "(response-origin)\nX-Injected: evil";
  EXPECT_TRUE(ExecJs(shell()->web_contents(), JsReplace(R"(
      document.getElementById('test_iframe').setAttribute(
          'connectionallowlist', $1);
  )",
                                                        kInvalidAllowlist)));
  // Round-trip through the main frame's renderer to flush any would-be IPC.
  EXPECT_EQ(true, EvalJs(shell()->web_contents(), "true"));

  ASSERT_TRUE(child->connection_allowlist_attribute().has_value());
  EXPECT_EQ(child->connection_allowlist_attribute().value().allowlist,
            std::vector<std::string>({"https://good.test/"}));
}

// Tests network requests made by FedCM API are checked against the initiator
// frame's connection allowlist.
//
// The tests exercise the FedCM flow for the following requests:
// - Fetch of the well-known file (and possible redirect).
// - Fetch of the config file.
// - Token.
// - Images (e.g., account avatar).
// - Top-level navigation triggered by the "redirect_to" in the token endpoint
//   response.
// - Pop-up window navigation triggered by the "continue_on" in the token
//   endpoint response.
// - Pop-up window navigation triggered by the IdP login URL.
// - Client metadata.
// - Accounts.
// - Disconnect.
//
// For each request, the tests verify the request is allowed when the URL
// matches the connection allowlist URL patterns, otherwise the request is
// blocked.

class ConnectionAllowlistFedCmTest : public ConnectionAllowlistDevToolsTest {
 public:
  ConnectionAllowlistFedCmTest() = default;
  ~ConnectionAllowlistFedCmTest() override = default;

  void SetUpOnMainThread() override {
    ConnectionAllowlistDevToolsTest::SetUpOnMainThread();
    set_agent_host_can_close();

    test_browser_client_ =
        std::make_unique<webid::WebIdTestContentBrowserClient>();
    SetTestIdentityRequestDialogController(kAccountID);
  }

  void SetTestIdentityRequestDialogController(
      std::optional<std::string> dialog_selected_account,
      WebContents* web_contents = nullptr) {
    auto controller = std::make_unique<webid::FakeDialogController>(
        std::move(dialog_selected_account), web_contents);
    test_browser_client_->SetIdentityRequestDialogController(
        std::move(controller));
  }

  // Register the required responses by the FedCM API.
  void RegisterFedCmResponses() {
    ASSERT_TRUE(embedded_https_test_server().Start());

    GURL config_url =
        embedded_https_test_server().GetURL(kIdpHost, kConfigPath);
    GURL avatar_url =
        embedded_https_test_server().GetURL(kIdpHost, kAvatarPath);

    RegisterResponse(
        kWellKnownPath,
        ResponseEntry(
            absl::StrFormat(R"({"provider_urls": ["%s"]})", config_url.spec()),
            {{"Content-Type", "application/json"}}));
    RegisterResponse(kConfigPath,
                     ResponseEntry(R"({
      "accounts_endpoint": "/accounts",
      "id_assertion_endpoint": "/token",
      "login_url": "/login",
      "client_metadata_endpoint": "/client_metadata",
      "disconnect_endpoint": "/disconnect"
    })",
                                   {{"Content-Type", "application/json"}}));

    RegisterResponse(
        kAccountPath,
        ResponseEntry(absl::StrFormat(R"({
          "accounts": [{
            "id": "%s",
            "given_name": "Jane",
            "name": "Jane Doe",
            "email": "jane@example.com",
            "picture": "%s"
          }]
        })",
                                      kAccountID, avatar_url.spec()),
                      {{"Content-Type", "application/json"}}));
    RegisterResponse(kTokenPath,
                     ResponseEntry(R"({"token": "fake_token"})",
                                   {{"Content-Type", "application/json"}}));
    RegisterResponse(kLoginPath, ResponseEntry("login", {}));

    RegisterResponse(
        kClientMetadataPath,
        ResponseEntry("{}", {{"Content-Type", "application/json"}}));
    RegisterResponse(
        kAvatarPath,
        ResponseEntry(kImageBytes, {{"Content-Type", "image/png"},
                                    {"Cache-Control", "max-age=3600"}}));

    RegisterResponse(
        kDisconnectPath,
        ResponseEntry(absl::StrFormat(R"({"account_id": "%s"})", kAccountID),
                      {{"Content-Type", "application/json"}}));
  }

  GURL MainURL() const {
    return embedded_https_test_server().GetURL("a.test",
                                               kSameOriginAllowlistedPage);
  }

  GURL IdpURL() const {
    return embedded_https_test_server().GetURL(kIdpHost,
                                               kSameOriginAllowlistedPage);
  }

  GURL ConfigURL() const {
    return embedded_https_test_server().GetURL(kIdpHost, kConfigPath);
  }

  GURL WellKnownURL() const {
    return embedded_https_test_server().GetURL(kIdpHost, kWellKnownPath);
  }

  GURL AccountsURL() const {
    return embedded_https_test_server().GetURL(kIdpHost, kAccountPath);
  }

  GURL TokenURL() const {
    return embedded_https_test_server().GetURL(kIdpHost, kTokenPath);
  }

  GURL AvatarURL() const {
    return embedded_https_test_server().GetURL(kIdpHost, kAvatarPath);
  }

  GURL ClientMetadataURL() const {
    return embedded_https_test_server().GetURL(
        kIdpHost,
        base::StrCat({kClientMetadataPath, "?client_id=", kAccountID}));
  }

  GURL DisconnectURL() const {
    return embedded_https_test_server().GetURL(kIdpHost, kDisconnectPath);
  }

  GURL LoginURL() const {
    return embedded_https_test_server().GetURL(kIdpHost, kLoginPath);
  }

  void RegisterConnectionAllowlistResponse(std::string_view allowlist) {
    RegisterResponse(
        kSameOriginAllowlistedPage,
        ResponseEntry("<html><body>Hello</body></html>",
                      {{"Connection-Allowlist", std::string(allowlist)}}));
  }

  std::string RunFedCmScript(const ToRenderFrameHost& execution_target) {
    return EvalJs(execution_target, JsReplace(kFedCmScript, ConfigURL()))
        .ExtractString();
  }

  std::string RunFedCmDisconnectScript() {
    return EvalJs(shell()->web_contents(),
                  JsReplace(kFedCmDisconnectScript, ConfigURL()))
        .ExtractString();
  }

  std::unique_ptr<WebContentsConsoleObserver> CreateConsoleObserver(
      std::string_view expected_substr) {
    auto observer =
        std::make_unique<WebContentsConsoleObserver>(shell()->web_contents());
    observer->SetPattern(base::StrCat({"*", expected_substr, "*"}));
    return observer;
  }

 private:
  base::test::ScopedFeatureList fedcm_feature_list_{
      features::kFedCmPreservePortsForTesting};
  std::unique_ptr<webid::WebIdTestContentBrowserClient> test_browser_client_;
};

// FedCM API's fetch of the well-known file is blocked by the connection
// allowlist.
IN_PROC_BROWSER_TEST_F(ConnectionAllowlistFedCmTest, FedCmWellKnownBlocked) {
  base::HistogramTester histogram_tester;
  // FedCM API initiates the fetch of well-known file and the config file in
  // parallel. The connection allowlist allows the config file URL but not the
  // well-known file URL. This ensures the console error from the fetch of
  // well-known file does not get overridden.
  RegisterConnectionAllowlistResponse(R"(("*://*:*/fedcm.json"))");

  ASSERT_NO_FATAL_FAILURE(RegisterFedCmResponses());
  EXPECT_TRUE(NavigateToURL(shell(), MainURL()));
  SendCommandSync("Network.enable");
  SendCommandSync("Audits.enable");

  std::optional<std::string> well_known_response_error =
      webid::ComputeConsoleMessageForHttpResponseCode(
          kWellKnownFileStr, net::ERR_NETWORK_ACCESS_REVOKED);
  ASSERT_TRUE(well_known_response_error);

  // Observe the console errors.
  auto fedcm_console_observer =
      CreateConsoleObserver(webid::GetConsoleErrorMessageFromResult(
          FederatedRequestResult::kWellKnownBlockedByConnectionAllowlist));
  auto network_console_observer =
      CreateConsoleObserver(well_known_response_error.value());

  URLLoaderMonitor monitor(
      {WellKnownURL(), ConfigURL(), AccountsURL(), TokenURL()});

  // Because FedCM avoids exposing specific errors to the website, all failures
  // lead to "Error retrieving a token".
  EXPECT_THAT(RunFedCmScript(shell()->web_contents()),
              HasSubstr(webid::GetConsoleErrorMessageFromResult(
                  FederatedRequestResult::kError)));

  // Verify that DevTools received Network.requestWillBeSent for the blocked
  // well-known request and that its method is "GET".
  EXPECT_FALSE(WaitForMatchingNotification(
                   kRequestWillBeSent,
                   ExpectsNotification({{kRequestUrl, WellKnownURL().spec()},
                                        {kRequestMethod, "GET"}}))
                   .empty());

  // Check the DevTools issues.
  EXPECT_FALSE(WaitForMatchingNotification(
                   kIssueAdded,
                   ExpectsNotification(
                       {{kIssueCode, protocol::Audits::InspectorIssueCodeEnum::
                                         FederatedAuthRequestIssue},
                        {kFedCMIssueReasonStr,
                         protocol::Audits::FederatedAuthRequestIssueReasonEnum::
                             WellKnownBlockedByConnectionAllowlist}}))
                   .empty());

  // Verify the config file request completed successfully.
  ExpectRequestsSucceeded(monitor, {ConfigURL()});

  // The request to well-known should be blocked, then accounts and token will
  // not be requested.
  EXPECT_FALSE(monitor.GetRequestInfo(WellKnownURL()).has_value());
  EXPECT_FALSE(monitor.GetRequestInfo(AccountsURL()).has_value());
  EXPECT_FALSE(monitor.GetRequestInfo(TokenURL()).has_value());

  // There should be console errors on the fetch of the well-known file.
  EXPECT_TRUE(fedcm_console_observer->Wait());
  EXPECT_TRUE(network_console_observer->Wait());

  histogram_tester.ExpectUniqueSample(
      kRequestIdTokenHistogram,
      webid::RequestIdTokenStatus::kWellKnownBlockedByConnectionAllowlist, 1);
}

// Similar to the test `FedCmWellKnownBlocked`, but runs the FedCM API in a
// cross-origin iframe. FedCM API's fetch of the well-known file initiated from
// the iframe is blocked by the connection allowlist associated with the iframe,
// which does not allow the request URL.
IN_PROC_BROWSER_TEST_F(ConnectionAllowlistFedCmTest,
                       FedCmCrossOriginIframeWellKnownBlocked) {
  base::HistogramTester histogram_tester;
  // FedCM API initiates the fetch of well-known file and the config file in
  // parallel. The connection allowlist allows the config file URL but not the
  // well-known file URL. This ensures the console error from the fetch of
  // well-known file does not get overridden.
  // Note in this test, it is the cross-origin iframe that will receive the
  // response that contains the connection allowlist.
  RegisterConnectionAllowlistResponse(R"(("*://*:*/fedcm.json"))");

  RegisterResponse(
      "/iframe.html",
      ResponseEntry("<html><body><iframe id='child' "
                    "allow='identity-credentials-get'></iframe></body></html>",
                    {}));

  ASSERT_NO_FATAL_FAILURE(RegisterFedCmResponses());
  EXPECT_TRUE(NavigateToURL(
      shell(), embedded_https_test_server().GetURL("c.test", "/iframe.html")));
  EXPECT_TRUE(NavigateIframeToURL(shell()->web_contents(), "child", MainURL()));

  // The child frame should be cross origin to the main frame.
  RenderFrameHost* main_frame = shell()->web_contents()->GetPrimaryMainFrame();
  RenderFrameHost* iframe = ChildFrameAt(main_frame, 0);
  ASSERT_TRUE(iframe);
  ASSERT_FALSE(main_frame->GetLastCommittedOrigin().IsSameOriginWith(
      iframe->GetLastCommittedOrigin()));

  std::optional<std::string> well_known_response_error =
      webid::ComputeConsoleMessageForHttpResponseCode(
          kWellKnownFileStr, net::ERR_NETWORK_ACCESS_REVOKED);
  ASSERT_TRUE(well_known_response_error);

  // Observe the console errors.
  auto fedcm_console_observer =
      CreateConsoleObserver(webid::GetConsoleErrorMessageFromResult(
          FederatedRequestResult::kWellKnownBlockedByConnectionAllowlist));
  auto network_console_observer =
      CreateConsoleObserver(well_known_response_error.value());

  URLLoaderMonitor monitor(
      {WellKnownURL(), ConfigURL(), AccountsURL(), TokenURL()});

  // Because FedCM avoids exposing specific errors to the website, all failures
  // lead to "Error retrieving a token".
  EXPECT_THAT(RunFedCmScript(iframe),
              HasSubstr(webid::GetConsoleErrorMessageFromResult(
                  FederatedRequestResult::kError)));

  // Verify the config file request completed successfully.
  ExpectRequestsSucceeded(monitor, {ConfigURL()});

  // The request to well-known should be blocked, then accounts and token will
  // not be requested.
  EXPECT_FALSE(monitor.GetRequestInfo(WellKnownURL()).has_value());
  EXPECT_FALSE(monitor.GetRequestInfo(AccountsURL()).has_value());
  EXPECT_FALSE(monitor.GetRequestInfo(TokenURL()).has_value());

  // There should be console errors on the fetch of the well-known file.
  EXPECT_TRUE(fedcm_console_observer->Wait());
  EXPECT_TRUE(network_console_observer->Wait());

  histogram_tester.ExpectUniqueSample(
      kRequestIdTokenHistogram,
      webid::RequestIdTokenStatus::kWellKnownBlockedByConnectionAllowlist, 1);
}

// FedCM API's fetch of the well-known file is redirected, and redirects are
// allowed by the connection allowlist (`redirects=allow`). Note: The well-known
// file request is the only request that can follow redirect. All other requests
// by FedCM API do not follow redirects.
IN_PROC_BROWSER_TEST_F(ConnectionAllowlistFedCmTest,
                       FedCmWellKnownRedirectAllowed) {
  net::test_server::ControllableHttpResponse controllable_response(
      &embedded_https_test_server(), kWellKnownPath);

  // The connection allowlist allows the initial request URL of the well-known
  // file fetch and the redirect target. It also allows redirects as it has
  // `redirects=allow`.
  RegisterConnectionAllowlistResponse(R"(
               (
                 response-origin
                 "*://b.test:*/.well-known/web-identity"
                 "*://b.test:*/another/.well-known/web-identity"
                 "*://b.test:*/fedcm.json"
                 "*://b.test:*/accounts"
                 "*://b.test:*/token"
               );redirects=allow
             )");

  ASSERT_NO_FATAL_FAILURE(RegisterFedCmResponses());

  // Unregister the response registered by the setup helper function because the
  // redirect needs to be done using a ControllableHttpResponse.
  UnregisterResponse(kWellKnownPath);
  RegisterResponse("/another/.well-known/web-identity",
                   ResponseEntry(absl::StrFormat(R"({"provider_urls": ["%s"]})",
                                                 ConfigURL().spec()),
                                 {{"Content-Type", "application/json"}}));

  EXPECT_TRUE(NavigateToURL(shell(), MainURL()));

  // Observe the console errors.
  WebContentsConsoleObserver console_observer(shell()->web_contents());
  URLLoaderMonitor monitor(
      {WellKnownURL(), ConfigURL(), AccountsURL(), TokenURL()});

  // Trigger FedCM request and save the promise.
  // ExecuteScriptAsync is used because the request will hang waiting for the
  // ControllableHttpResponse to respond.
  ExecuteScriptAsync(shell()->web_contents(),
                     base::StrCat({"window.fed_cm_promise = ",
                                   JsReplace(kFedCmScript, ConfigURL())}));
  controllable_response.WaitForRequest();

  // Redirect to the target URL.
  GURL target_url = embedded_https_test_server().GetURL(
      kIdpHost, "/another/.well-known/web-identity");
  controllable_response.Send(
      "HTTP/1.1 302 Found\r\n"
      "Location: " +
      target_url.spec() + "\r\n\r\n");
  controllable_response.Done();

  // Wait for the FedCM's fetch of the well-known file to succeed because the
  // redirect is allowed by connection allowlist (`redirects=allow`).
  EXPECT_EQ(
      EvalJs(shell()->web_contents(), "window.fed_cm_promise").ExtractString(),
      "success");

  // Verify all requests completed successfully.
  ExpectRequestsSucceeded(
      monitor, {WellKnownURL(), ConfigURL(), AccountsURL(), TokenURL()});

  // There should not be any console error on the fetch of the well-known file.
  std::optional<std::string> well_known_response_error =
      webid::ComputeConsoleMessageForHttpResponseCode(
          kWellKnownFileStr, net::ERR_NETWORK_ACCESS_REVOKED);
  ASSERT_TRUE(well_known_response_error);
  EXPECT_THAT(
      console_observer.messages(),
      Not(Contains(AnyOf(
          HasConsoleMessage(webid::GetConsoleErrorMessageFromResult(
              FederatedRequestResult::kWellKnownNoResponse)),
          HasConsoleMessage(webid::GetConsoleErrorMessageFromResult(
              FederatedRequestResult::kWellKnownBlockedByConnectionAllowlist)),
          HasConsoleMessage(well_known_response_error.value())))));
}

// FedCM API's fetch of the well-known file is redirected, but redirects are
// blocked by the connection allowlist. Note: The well-known file request is the
// only request that can follow redirect. All other requests by FedCM API do not
// follow redirects.
IN_PROC_BROWSER_TEST_F(ConnectionAllowlistFedCmTest,
                       FedCmWellKnownRedirectBlocked) {
  base::HistogramTester histogram_tester;
  net::test_server::ControllableHttpResponse controllable_response(
      &embedded_https_test_server(), kWellKnownPath);

  // The connection allowlist patterns match both the initial request URL and
  // the redirected URL of the well-known file. But it does not allow any
  // redirect as it has `redirects=block`.
  RegisterConnectionAllowlistResponse(
      R"(
          (
            "*://b.test:*/.well-known/web-identity"
            "*://b.test:*/another/.well-known/web-identity"
            "*://b.test:*/fedcm.json"
            "*://b.test:*/accounts"
            "*://b.test:*/token"
          );redirects=block
      )");

  ASSERT_NO_FATAL_FAILURE(RegisterFedCmResponses());

  // Unregister the response registered by the setup helper function because the
  // redirect needs to be done using a ControllableHttpResponse.
  UnregisterResponse(kWellKnownPath);
  RegisterResponse("/another/.well-known/web-identity",
                   ResponseEntry(absl::StrFormat(R"({"provider_urls": ["%s"]})",
                                                 ConfigURL().spec()),
                                 {{"Content-Type", "application/json"}}));

  EXPECT_TRUE(NavigateToURL(shell(), MainURL()));

  std::optional<std::string> well_known_response_error =
      webid::ComputeConsoleMessageForHttpResponseCode(kWellKnownFileStr,
                                                      net::ERR_FAILED);
  ASSERT_TRUE(well_known_response_error);

  // Observe the console errors. Note for redirects, the connection allowlist
  // blocks with the error code `net::ERR_FAILED` instead of
  // `net::ERR_NETWORK_ACCESS_REVOKED`. So the `FederatedRequestResult` will be
  // the generic `kWellKnownNoResponse` instead of
  // `kWellKnownBlockedByConnectionAllowlist` which is specific to connection
  // allowlist.
  auto fedcm_console_observer =
      CreateConsoleObserver(webid::GetConsoleErrorMessageFromResult(
          FederatedRequestResult::kWellKnownNoResponse));
  auto network_console_observer =
      CreateConsoleObserver(well_known_response_error.value());

  URLLoaderMonitor monitor({WellKnownURL(), ConfigURL()});

  // Trigger FedCM request and save the promise.
  // ExecuteScriptAsync is used because the request will hang waiting for the
  // ControllableHttpResponse to respond.
  ExecuteScriptAsync(shell()->web_contents(),
                     base::StrCat({"window.fed_cm_promise = ",
                                   JsReplace(kFedCmScript, ConfigURL())}));

  controllable_response.WaitForRequest();

  // Redirect to the target URL.
  GURL target_url = embedded_https_test_server().GetURL(
      kIdpHost, "/another/.well-known/web-identity");
  controllable_response.Send(
      "HTTP/1.1 302 Found\r\n"
      "Location: " +
      target_url.spec() + "\r\n\r\n");
  controllable_response.Done();

  // Wait for the FedCM's fetch of the well-known file to fail because the
  // redirect is not allowed by connection allowlist.
  EXPECT_THAT(
      EvalJs(shell()->web_contents(), "window.fed_cm_promise").ExtractString(),
      HasSubstr(webid::GetConsoleErrorMessageFromResult(
          FederatedRequestResult::kError)));

  // The initial request to the `well_known_url` was allowed by the connection
  // allowlist, so it should be observed by the URLLoaderMonitor. But it should
  // fail due to the redirect being blocked with the error code net::ERR_FAILED.
  EXPECT_EQ(monitor.WaitForRequestCompletion(WellKnownURL()).error_code,
            net::ERR_FAILED);

  // Even though the config file fetch succeeds, since well-known file fetch is
  // blocked by connection allowlist, accounts and token will not be requested.
  ExpectRequestsSucceeded(monitor, {ConfigURL()});
  EXPECT_FALSE(monitor.GetRequestInfo(AccountsURL()).has_value());
  EXPECT_FALSE(monitor.GetRequestInfo(TokenURL()).has_value());

  // There should be console errors on the fetch of the well-known file.
  EXPECT_TRUE(fedcm_console_observer->Wait());
  EXPECT_TRUE(network_console_observer->Wait());

  histogram_tester.ExpectUniqueSample(
      kRequestIdTokenHistogram,
      webid::RequestIdTokenStatus::kWellKnownNoResponse, 1);
}

// FedCM API's fetch of the config file is blocked by the connection allowlist.
IN_PROC_BROWSER_TEST_F(ConnectionAllowlistFedCmTest, FedCmConfigBlocked) {
  base::HistogramTester histogram_tester;
  // FedCM API initiates the fetch of well-known file and the config file in
  // parallel. The connection allowlist allows the well-known file URL but not
  // the config file URL. This ensures the console error from the fetch of
  // config file does not get overridden.
  RegisterConnectionAllowlistResponse(
      R"(("*://*:*/.well-known/web-identity"))");

  ASSERT_NO_FATAL_FAILURE(RegisterFedCmResponses());
  EXPECT_TRUE(NavigateToURL(shell(), MainURL()));
  SendCommandSync("Audits.enable");

  std::optional<std::string> config_response_error =
      webid::ComputeConsoleMessageForHttpResponseCode(
          kConfigFileStr, net::ERR_NETWORK_ACCESS_REVOKED);
  ASSERT_TRUE(config_response_error);

  // Observe the console errors.
  auto fedcm_console_observer =
      CreateConsoleObserver(webid::GetConsoleErrorMessageFromResult(
          FederatedRequestResult::kConfigBlockedByConnectionAllowlist));
  auto network_console_observer =
      CreateConsoleObserver(config_response_error.value());

  URLLoaderMonitor monitor(
      {WellKnownURL(), ConfigURL(), AccountsURL(), TokenURL()});

  // Because FedCM avoids exposing specific errors to the website, all failures
  // lead to "Error retrieving a token".
  EXPECT_THAT(RunFedCmScript(shell()->web_contents()),
              HasSubstr(webid::GetConsoleErrorMessageFromResult(
                  FederatedRequestResult::kError)));

  // Verify the well-known file request completed successfully.
  ExpectRequestsSucceeded(monitor, {WellKnownURL()});

  // The request to config should be blocked, then accounts and token will not
  // be requested.
  EXPECT_FALSE(monitor.GetRequestInfo(ConfigURL()).has_value());
  EXPECT_FALSE(monitor.GetRequestInfo(AccountsURL()).has_value());
  EXPECT_FALSE(monitor.GetRequestInfo(TokenURL()).has_value());

  // There should be console errors on the fetch of the config file.
  EXPECT_TRUE(fedcm_console_observer->Wait());
  EXPECT_TRUE(network_console_observer->Wait());

  histogram_tester.ExpectUniqueSample(
      kRequestIdTokenHistogram,
      webid::RequestIdTokenStatus::kConfigBlockedByConnectionAllowlist, 1);

  // Check the DevTools issues.
  EXPECT_FALSE(WaitForMatchingNotification(
                   kIssueAdded,
                   ExpectsNotification(
                       {{kIssueCode, protocol::Audits::InspectorIssueCodeEnum::
                                         FederatedAuthRequestIssue},
                        {kFedCMIssueReasonStr,
                         protocol::Audits::FederatedAuthRequestIssueReasonEnum::
                             ConfigBlockedByConnectionAllowlist}}))
                   .empty());
}

// FedCM API's fetch of the well-known file and the config file are allowed by
// the connection allowlist.
IN_PROC_BROWSER_TEST_F(ConnectionAllowlistFedCmTest,
                       FedCmWellKnownAndConfigAllowed) {
  // Both the well-known file URL and the config file URL are allowed by the
  // connection allowlist.
  RegisterConnectionAllowlistResponse(
      R"(("*://*:*/fedcm.json" "*://*:*/.well-known/web-identity"))");

  ASSERT_NO_FATAL_FAILURE(RegisterFedCmResponses());
  EXPECT_TRUE(NavigateToURL(shell(), MainURL()));

  // Observe the console errors.
  WebContentsConsoleObserver console_observer(shell()->web_contents());
  URLLoaderMonitor monitor(
      {WellKnownURL(), ConfigURL(), AccountsURL(), TokenURL()});

  // The FedCM script still fails because the connection allowlist does not
  // allow subsequent requests to fetch the accounts. Because FedCM avoids
  // exposing specific errors to the website, all failures lead to "Error
  // retrieving a token".
  EXPECT_THAT(RunFedCmScript(shell()->web_contents()),
              HasSubstr(webid::GetConsoleErrorMessageFromResult(
                  FederatedRequestResult::kError)));

  // Both requests to the `well_known_url` and the `config_url` are allowed by
  // the connection allowlist.
  ExpectRequestsSucceeded(monitor, {WellKnownURL(), ConfigURL()});

  // The requests to accounts and token are not allowed by the connection
  // allowlist.
  EXPECT_FALSE(monitor.GetRequestInfo(AccountsURL()).has_value());
  EXPECT_FALSE(monitor.GetRequestInfo(TokenURL()).has_value());

  // There should not be any console error on the fetch of the well-known file
  // and the config file.
  std::optional<std::string> well_known_response_error =
      webid::ComputeConsoleMessageForHttpResponseCode(
          kWellKnownFileStr, net::ERR_NETWORK_ACCESS_REVOKED);
  std::optional<std::string> config_response_error =
      webid::ComputeConsoleMessageForHttpResponseCode(
          kConfigFileStr, net::ERR_NETWORK_ACCESS_REVOKED);
  ASSERT_TRUE(well_known_response_error);
  ASSERT_TRUE(config_response_error);
  EXPECT_THAT(
      console_observer.messages(),
      Not(Contains(AnyOf(
          HasConsoleMessage(webid::GetConsoleErrorMessageFromResult(
              FederatedRequestResult::kWellKnownNoResponse)),
          HasConsoleMessage(webid::GetConsoleErrorMessageFromResult(
              FederatedRequestResult::kWellKnownBlockedByConnectionAllowlist)),
          HasConsoleMessage(well_known_response_error.value()),
          HasConsoleMessage(webid::GetConsoleErrorMessageFromResult(
              FederatedRequestResult::kConfigNoResponse)),
          HasConsoleMessage(webid::GetConsoleErrorMessageFromResult(
              FederatedRequestResult::kConfigBlockedByConnectionAllowlist)),
          HasConsoleMessage(config_response_error.value())))));
}

// FedCM API's fetch of the accounts is allowed by the connection allowlist.
IN_PROC_BROWSER_TEST_F(ConnectionAllowlistFedCmTest, FedCmAccountsAllowed) {
  RegisterConnectionAllowlistResponse(R"(
               (
                 response-origin
                 "*://b.test:*/.well-known/web-identity"
                 "*://b.test:*/fedcm.json"
                 "*://b.test:*/client_metadata*"
                 "*://b.test:*/token"
                 "*://b.test:*/avatar.png"
                 "*://b.test:*/login"
                 "*://b.test:*/accounts"
               )
             )");

  ASSERT_NO_FATAL_FAILURE(RegisterFedCmResponses());
  EXPECT_TRUE(NavigateToURL(shell(), MainURL()));

  // Observe the console errors.
  WebContentsConsoleObserver console_observer(shell()->web_contents());
  URLLoaderMonitor monitor(
      {WellKnownURL(), ConfigURL(), AccountsURL(), TokenURL()});

  // Trigger FedCM.
  EXPECT_EQ(RunFedCmScript(shell()->web_contents()), "success");

  // Verify all requests completed successfully.
  ExpectRequestsSucceeded(
      monitor, {WellKnownURL(), ConfigURL(), AccountsURL(), TokenURL()});

  // There should not be any console error on the request to the accounts URL.
  std::optional<std::string> accounts_response_error =
      webid::ComputeConsoleMessageForHttpResponseCode(
          kAccountStr, net::ERR_NETWORK_ACCESS_REVOKED);
  ASSERT_TRUE(accounts_response_error);
  EXPECT_THAT(
      console_observer.messages(),
      Not(Contains(AnyOf(
          HasConsoleMessage(webid::GetConsoleErrorMessageFromResult(
              FederatedRequestResult::kAccountsNoResponse)),
          HasConsoleMessage(webid::GetConsoleErrorMessageFromResult(
              FederatedRequestResult::kAccountsBlockedByConnectionAllowlist)),
          HasConsoleMessage(accounts_response_error.value())))));
}

// FedCM API's fetch of the accounts file is blocked by the connection
// allowlist.
IN_PROC_BROWSER_TEST_F(ConnectionAllowlistFedCmTest, FedCmAccountsBlocked) {
  base::HistogramTester histogram_tester;
  // Allow required request URLs but not accounts.
  RegisterConnectionAllowlistResponse(R"(
               (
                 response-origin
                 "*://b.test:*/.well-known/web-identity"
                 "*://b.test:*/fedcm.json"
                 "*://b.test:*/client_metadata*"
                 "*://b.test:*/token"
                 "*://b.test:*/avatar.png"
                 "*://b.test:*/login"
               )
             )");

  ASSERT_NO_FATAL_FAILURE(RegisterFedCmResponses());
  EXPECT_TRUE(NavigateToURL(shell(), MainURL()));
  SendCommandSync("Audits.enable");

  std::optional<std::string> accounts_response_error =
      webid::ComputeConsoleMessageForHttpResponseCode(
          kAccountStr, net::ERR_NETWORK_ACCESS_REVOKED);
  ASSERT_TRUE(accounts_response_error);

  // Observe the console errors.
  auto fedcm_console_observer =
      CreateConsoleObserver(webid::GetConsoleErrorMessageFromResult(
          FederatedRequestResult::kAccountsBlockedByConnectionAllowlist));
  auto network_console_observer =
      CreateConsoleObserver(accounts_response_error.value());

  URLLoaderMonitor monitor(
      {WellKnownURL(), ConfigURL(), AccountsURL(), TokenURL()});

  // Trigger FedCM. It should fail because `accounts_url` is blocked by the
  // connection allowlist.
  EXPECT_THAT(RunFedCmScript(shell()->web_contents()),
              HasSubstr(webid::GetConsoleErrorMessageFromResult(
                  FederatedRequestResult::kError)));

  // Verify the requests to the well-known and config completed successfully.
  ExpectRequestsSucceeded(monitor, {WellKnownURL(), ConfigURL()});

  // The request to accounts should be blocked, then the token will not be
  // requested.
  EXPECT_FALSE(monitor.GetRequestInfo(AccountsURL()).has_value());
  EXPECT_FALSE(monitor.GetRequestInfo(TokenURL()).has_value());

  // There should be console errors on the request to the accounts URL.
  EXPECT_TRUE(fedcm_console_observer->Wait());
  EXPECT_TRUE(network_console_observer->Wait());

  histogram_tester.ExpectUniqueSample(
      kRequestIdTokenHistogram,
      webid::RequestIdTokenStatus::kAccountsBlockedByConnectionAllowlist, 1);
  histogram_tester.ExpectUniqueSample(
      kIdpSigninMatchHistogram,
      webid::IdpSigninMatchStatus::kUnknownStatusWithoutAccounts, 1);

  // Check the DevTools issues.
  EXPECT_FALSE(WaitForMatchingNotification(
                   kIssueAdded,
                   ExpectsNotification(
                       {{kIssueCode, protocol::Audits::InspectorIssueCodeEnum::
                                         FederatedAuthRequestIssue},
                        {kFedCMIssueReasonStr,
                         protocol::Audits::FederatedAuthRequestIssueReasonEnum::
                             AccountsBlockedByConnectionAllowlist}}))
                   .empty());
}

// Same as test `FedCmAccountsBlocked`, but invokes `SetIdpSigninStatus` and
// verifies histogram `Blink.FedCm.Status.IdpSigninMatch`.
IN_PROC_BROWSER_TEST_F(ConnectionAllowlistFedCmTest,
                       FedCmAccountsBlockedWithSigninStatus) {
  base::HistogramTester histogram_tester;
  RegisterConnectionAllowlistResponse(R"(
               (
                 response-origin
                 "*://b.test:*/.well-known/web-identity"
                 "*://b.test:*/fedcm.json"
                 "*://b.test:*/client_metadata*"
                 "*://b.test:*/token"
                 "*://b.test:*/avatar.png"
                 "*://b.test:*/login"
               )
             )");

  ASSERT_NO_FATAL_FAILURE(RegisterFedCmResponses());
  EXPECT_TRUE(NavigateToURL(shell(), MainURL()));

  FederatedIdentityPermissionContextDelegate* delegate =
      shell()
          ->web_contents()
          ->GetBrowserContext()
          ->GetFederatedIdentityPermissionContext();
  ASSERT_TRUE(delegate);
  delegate->SetIdpSigninStatus(url::Origin::Create(ConfigURL()), true,
                               std::nullopt);

  std::optional<std::string> accounts_response_error =
      webid::ComputeConsoleMessageForHttpResponseCode(
          kAccountStr, net::ERR_NETWORK_ACCESS_REVOKED);
  ASSERT_TRUE(accounts_response_error);

  auto network_console_observer =
      CreateConsoleObserver(accounts_response_error.value());
  URLLoaderMonitor monitor(
      {WellKnownURL(), ConfigURL(), AccountsURL(), TokenURL()});

  // The failure dialog will remain open. The promise never resolves or rejects.
  // So here `ExecuteScriptAsync` is used.
  ExecuteScriptAsync(shell()->web_contents(),
                     JsReplace(kFedCmScript, ConfigURL()));

  // The request to accounts should be blocked, then the token will not be
  // requested.
  ExpectRequestsSucceeded(monitor, {WellKnownURL(), ConfigURL()});
  EXPECT_FALSE(monitor.GetRequestInfo(AccountsURL()).has_value());
  EXPECT_FALSE(monitor.GetRequestInfo(TokenURL()).has_value());

  // There should be console errors on the request to the accounts URL.
  EXPECT_TRUE(network_console_observer->Wait());

  // Since IDP sign-in status is true but the account fetch failed with
  // `ParseStatus::kBlockedByConnectionAllowlist`, a mismatch is logged to the
  // histogram.
  histogram_tester.ExpectUniqueSample(
      kIdpSigninMatchHistogram,
      webid::IdpSigninMatchStatus::kMismatchWithConnectionAllowlistBlock, 1);
}

// FedCM API's fetch of the token is allowed by the connection allowlist.
IN_PROC_BROWSER_TEST_F(ConnectionAllowlistFedCmTest, FedCmTokenAllowed) {
  RegisterConnectionAllowlistResponse(R"(
              (
                response-origin
                "*://b.test:*/fedcm.json"
                "*://b.test:*/.well-known/web-identity"
                "*://b.test:*/accounts"
                "*://b.test:*/login"
                "*://b.test:*/token"
              )
            )");

  ASSERT_NO_FATAL_FAILURE(RegisterFedCmResponses());
  EXPECT_TRUE(NavigateToURL(shell(), MainURL()));

  // Observe the console errors.
  WebContentsConsoleObserver console_observer(shell()->web_contents());
  URLLoaderMonitor monitor(
      {WellKnownURL(), ConfigURL(), AccountsURL(), TokenURL()});

  // The script should return "success" because the token request is allowed by
  // the connection allowlist.
  EXPECT_EQ(RunFedCmScript(shell()->web_contents()), "success");

  // Verify all requests completed successfully.
  ExpectRequestsSucceeded(
      monitor, {WellKnownURL(), ConfigURL(), AccountsURL(), TokenURL()});

  // There should not be any console error on the fetch of the token.
  std::optional<std::string> token_response_error =
      webid::ComputeConsoleMessageForHttpResponseCode(
          kTokenStr, net::ERR_NETWORK_ACCESS_REVOKED);
  ASSERT_TRUE(token_response_error);
  EXPECT_THAT(
      console_observer.messages(),
      Not(Contains(AnyOf(
          HasConsoleMessage(webid::GetConsoleErrorMessageFromResult(
              FederatedRequestResult::kIdTokenNoResponse)),
          HasConsoleMessage(webid::GetConsoleErrorMessageFromResult(
              FederatedRequestResult::kIdTokenBlockedByConnectionAllowlist)),
          HasConsoleMessage(token_response_error.value())))));
}

// FedCM API's fetch of the token is blocked by the connection allowlist.
IN_PROC_BROWSER_TEST_F(ConnectionAllowlistFedCmTest, FedCmTokenBlocked) {
  base::HistogramTester histogram_tester;
  RegisterConnectionAllowlistResponse(R"(
              (
                response-origin
                "*://b.test:*/fedcm.json"
                "*://b.test:*/.well-known/web-identity"
                "*://b.test:*/accounts"
                "*://b.test:*/login"
              )
            )");

  ASSERT_NO_FATAL_FAILURE(RegisterFedCmResponses());
  EXPECT_TRUE(NavigateToURL(shell(), MainURL()));
  SendCommandSync("Network.enable");
  SendCommandSync("Audits.enable");

  std::optional<std::string> token_response_error =
      webid::ComputeConsoleMessageForHttpResponseCode(
          kTokenStr, net::ERR_NETWORK_ACCESS_REVOKED);
  ASSERT_TRUE(token_response_error);

  // Observe the console errors.
  auto fedcm_console_observer =
      CreateConsoleObserver(webid::GetConsoleErrorMessageFromResult(
          FederatedRequestResult::kIdTokenBlockedByConnectionAllowlist));
  auto network_console_observer =
      CreateConsoleObserver(token_response_error.value());

  URLLoaderMonitor monitor(
      {WellKnownURL(), ConfigURL(), AccountsURL(), TokenURL()});

  // Because FedCM avoids exposing specific errors to the website, all failures
  // lead to "Error retrieving a token".
  EXPECT_THAT(RunFedCmScript(shell()->web_contents()),
              HasSubstr(webid::GetConsoleErrorMessageFromResult(
                  FederatedRequestResult::kError)));

  // Verify that DevTools received Network.requestWillBeSent for the blocked
  // token request and that its method is "POST".
  EXPECT_FALSE(WaitForMatchingNotification(
                   kRequestWillBeSent,
                   ExpectsNotification({{kRequestUrl, TokenURL().spec()},
                                        {kRequestMethod, "POST"}}))
                   .empty());

  // The requests to well-known, config, and accounts should be allowed.
  ExpectRequestsSucceeded(monitor,
                          {WellKnownURL(), ConfigURL(), AccountsURL()});

  // The request to token should be blocked.
  EXPECT_FALSE(monitor.GetRequestInfo(TokenURL()).has_value());

  // There should be console errors on the fetch of the token.
  EXPECT_TRUE(fedcm_console_observer->Wait());
  EXPECT_TRUE(network_console_observer->Wait());

  histogram_tester.ExpectUniqueSample(
      kRequestIdTokenHistogram,
      webid::RequestIdTokenStatus::kIdTokenBlockedByConnectionAllowlist, 1);

  // Check the DevTools issues.
  EXPECT_FALSE(WaitForMatchingNotification(
                   kIssueAdded,
                   ExpectsNotification(
                       {{kIssueCode, protocol::Audits::InspectorIssueCodeEnum::
                                         FederatedAuthRequestIssue},
                        {kFedCMIssueReasonStr,
                         protocol::Audits::FederatedAuthRequestIssueReasonEnum::
                             IdTokenBlockedByConnectionAllowlist}}))
                   .empty());
}

// FedCM API's fetch of the account picture is allowed by the connection
// allowlist.
IN_PROC_BROWSER_TEST_F(ConnectionAllowlistFedCmTest, FedCmImageAllowed) {
  RegisterConnectionAllowlistResponse(R"(
              (
                response-origin
                "*://b.test:*/fedcm.json"
                "*://b.test:*/.well-known/web-identity"
                "*://b.test:*/accounts"
                "*://b.test:*/token"
                "*://b.test:*/login"
                "*://b.test:*/avatar.png"
              )
            )");

  ASSERT_NO_FATAL_FAILURE(RegisterFedCmResponses());
  EXPECT_TRUE(NavigateToURL(shell(), MainURL()));

  URLLoaderMonitor monitor(
      {WellKnownURL(), ConfigURL(), AccountsURL(), TokenURL(), AvatarURL()});

  // Trigger FedCM. The script should return "success".
  EXPECT_EQ(RunFedCmScript(shell()->web_contents()), "success");

  // Verify all requests completed successfully.
  ExpectRequestsSucceeded(monitor, {WellKnownURL(), ConfigURL(), AccountsURL(),
                                    TokenURL(), AvatarURL()});
}

// FedCM API's fetch of the account picture is blocked by the connection
// allowlist.
IN_PROC_BROWSER_TEST_F(ConnectionAllowlistFedCmTest, FedCmImageBlocked) {
  RegisterConnectionAllowlistResponse(R"(
              (
                response-origin
                "*://b.test:*/fedcm.json"
                "*://b.test:*/.well-known/web-identity"
                "*://b.test:*/accounts"
                "*://b.test:*/token"
                "*://b.test:*/login"
              )
            )");

  ASSERT_NO_FATAL_FAILURE(RegisterFedCmResponses());
  EXPECT_TRUE(NavigateToURL(shell(), MainURL()));

  URLLoaderMonitor monitor(
      {WellKnownURL(), ConfigURL(), AccountsURL(), TokenURL(), AvatarURL()});

  // Trigger FedCM. The script should return "success" because the image failure
  // is non-fatal.
  EXPECT_EQ(RunFedCmScript(shell()->web_contents()), "success");

  // Verify other requests completed successfully.
  ExpectRequestsSucceeded(
      monitor, {WellKnownURL(), ConfigURL(), AccountsURL(), TokenURL()});

  // The request to avatar should be blocked.
  EXPECT_FALSE(monitor.GetRequestInfo(AvatarURL()).has_value());
}

// The FedCM `redirect_to` initiates a top-level navigation. The navigation URL
// is allowed by the connection allowlist.
IN_PROC_BROWSER_TEST_F(ConnectionAllowlistFedCmTest, FedCmRedirectToAllowed) {
  // Allow all required FedCM requests and the redirect_to target.
  RegisterConnectionAllowlistResponse(R"(
               (
                 response-origin
                 "*://b.test:*/fedcm.json"
                 "*://b.test:*/.well-known/web-identity"
                 "*://b.test:*/accounts"
                 "*://b.test:*/client_metadata*"
                 "*://b.test:*/avatar.png"
                 "*://b.test:*/token"
                 "*://b.test:*/login"
                 "*://b.test:*/target.html"
               )
             )");

  ASSERT_NO_FATAL_FAILURE(RegisterFedCmResponses());

  GURL target_url =
      embedded_https_test_server().GetURL(kIdpHost, "/target.html");

  // Token response: returns redirect_to to target.html.
  RegisterResponse(kTokenPath,
                   ResponseEntry(absl::StrFormat(R"({"redirect_to": "%s"})",
                                                 target_url.spec()),
                                 {{"Content-Type", "application/json"}}));
  RegisterResponse("/target.html", ResponseEntry("target", {}));

  EXPECT_TRUE(NavigateToURL(shell(), MainURL()));

  URLLoaderMonitor monitor(
      {WellKnownURL(), ConfigURL(), AccountsURL(), TokenURL()});

  // Force allow redirect_to for testing.
  webid::RequestService::GetOrCreateForCurrentDocument(
      shell()->web_contents()->GetPrimaryMainFrame())
      ->SetForceAllowRedirectToForTesting(true);

  TestNavigationObserver navigation_observer(shell()->web_contents(), 1);

  // Trigger FedCM. Because there is a top-level navigation by `redirect_to`,
  // the script resolves to "success" immediately.
  EXPECT_EQ(RunFedCmScript(shell()->web_contents()), "success");

  // Verify FedCM requests completed successfully.
  ExpectRequestsSucceeded(
      monitor, {WellKnownURL(), ConfigURL(), AccountsURL(), TokenURL()});

  // Wait for the top-level navigation triggered by `redirect_to`. It should be
  // allowed.
  navigation_observer.Wait();
  EXPECT_TRUE(navigation_observer.last_navigation_succeeded());
  EXPECT_EQ(navigation_observer.last_net_error_code(), net::OK);
  EXPECT_EQ(navigation_observer.last_navigation_url(), target_url);
  EXPECT_EQ(shell()->web_contents()->GetLastCommittedURL(), target_url);
  NavigationEntry* entry =
      shell()->web_contents()->GetController().GetLastCommittedEntry();
  ASSERT_NE(entry, nullptr);
  EXPECT_EQ(entry->GetPageType(), PAGE_TYPE_NORMAL);
}

// The FedCM `redirect_to` initiates a top-level navigation. The navigation URL
// is not allowed by the connection allowlist.
IN_PROC_BROWSER_TEST_F(ConnectionAllowlistFedCmTest, FedCmRedirectToBlocked) {
  // Allow all required FedCM requests, but not the redirect_to target.
  RegisterConnectionAllowlistResponse(R"(
               (
                 response-origin
                 "*://b.test:*/fedcm.json"
                 "*://b.test:*/.well-known/web-identity"
                 "*://b.test:*/accounts"
                 "*://b.test:*/client_metadata*"
                 "*://b.test:*/avatar.png"
                 "*://b.test:*/token"
                 "*://b.test:*/login"
               )
             )");

  ASSERT_NO_FATAL_FAILURE(RegisterFedCmResponses());

  GURL target_url =
      embedded_https_test_server().GetURL(kIdpHost, "/target.html");

  // Token response: returns redirect_to to target.html.
  RegisterResponse(kTokenPath,
                   ResponseEntry(absl::StrFormat(R"({"redirect_to": "%s"})",
                                                 target_url.spec()),
                                 {{"Content-Type", "application/json"}}));
  RegisterResponse("/target.html", ResponseEntry("target", {}));

  EXPECT_TRUE(NavigateToURL(shell(), MainURL()));

  URLLoaderMonitor monitor(
      {WellKnownURL(), ConfigURL(), AccountsURL(), TokenURL()});

  // Force allow redirect_to for testing.
  webid::RequestService::GetOrCreateForCurrentDocument(
      shell()->web_contents()->GetPrimaryMainFrame())
      ->SetForceAllowRedirectToForTesting(true);

  TestNavigationObserver navigation_observer(shell()->web_contents(), 1);

  // Trigger FedCM. Because there is a top-level navigation by `redirect_to`,
  // the script resolves to "success" immediately.
  EXPECT_EQ(RunFedCmScript(shell()->web_contents()), "success");

  // Verify FedCM requests completed successfully.
  ExpectRequestsSucceeded(
      monitor, {WellKnownURL(), ConfigURL(), AccountsURL(), TokenURL()});

  // Wait for the top-level navigation triggered by `redirect_to`. It should end
  // up being an error page because it is blocked by the connection allowlist.
  navigation_observer.Wait();
  EXPECT_FALSE(navigation_observer.last_navigation_succeeded());
  EXPECT_EQ(navigation_observer.last_net_error_code(),
            net::ERR_NETWORK_ACCESS_REVOKED);
  EXPECT_EQ(navigation_observer.last_navigation_url(), target_url);
  EXPECT_EQ(shell()->web_contents()->GetLastCommittedURL(), target_url);
  NavigationEntry* entry =
      shell()->web_contents()->GetController().GetLastCommittedEntry();
  ASSERT_NE(entry, nullptr);
  EXPECT_EQ(entry->GetPageType(), PAGE_TYPE_ERROR);
}

// The FedCM `continue_on` initiates a pop-up window navigation. The navigation
// URL is allowed by the connection allowlist.
IN_PROC_BROWSER_TEST_F(ConnectionAllowlistFedCmTest, FedCmContinueOnAllowed) {
  // Allow all required FedCM requests and the continue_on URL.
  RegisterConnectionAllowlistResponse(R"(
               (
                 response-origin
                 "*://b.test:*/fedcm.json"
                 "*://b.test:*/.well-known/web-identity"
                 "*://b.test:*/accounts"
                 "*://b.test:*/client_metadata*"
                 "*://b.test:*/avatar.png"
                 "*://b.test:*/token"
                 "*://b.test:*/login"
                 "*://b.test:*/continue_on.html"
               )
             )");

  ASSERT_NO_FATAL_FAILURE(RegisterFedCmResponses());

  GURL continue_on_url =
      embedded_https_test_server().GetURL(kIdpHost, "/continue_on.html");

  // Token response returns the continue_on URL.
  RegisterResponse(kTokenPath,
                   ResponseEntry(absl::StrFormat(R"({"continue_on": "%s"})",
                                                 continue_on_url.spec()),
                                 {{"Content-Type", "application/json"}}));
  RegisterResponse("/continue_on.html", ResponseEntry("Continue on", {}));
  SetTestIdentityRequestDialogController(kAccountID, shell()->web_contents());

  EXPECT_TRUE(NavigateToURL(shell(), MainURL()));
  URLLoaderMonitor monitor(
      {WellKnownURL(), ConfigURL(), AccountsURL(), TokenURL()});
  TestNavigationObserver navigation_observer(continue_on_url);
  navigation_observer.StartWatchingNewWebContents();

  // Trigger FedCM.
  ExecuteScriptAsync(shell()->web_contents(),
                     JsReplace(kFedCmScript, ConfigURL()));

  // Verify FedCM requests completed successfully.
  ExpectRequestsSucceeded(
      monitor, {WellKnownURL(), ConfigURL(), AccountsURL(), TokenURL()});

  // Wait for the pop-up navigation triggered by `continue_on`. It should be
  // allowed.
  navigation_observer.Wait();
  EXPECT_TRUE(navigation_observer.last_navigation_succeeded());
  EXPECT_EQ(navigation_observer.last_net_error_code(), net::OK);
  EXPECT_EQ(navigation_observer.last_navigation_url(), continue_on_url);
}

// The FedCM `continue_on` initiates a pop-up window navigation. The navigation
// URL is not allowed by the connection allowlist.
IN_PROC_BROWSER_TEST_F(ConnectionAllowlistFedCmTest, FedCmContinueOnBlocked) {
  base::HistogramTester histogram_tester;
  // Allow all required FedCM requests, but not the continue_on URL.
  RegisterConnectionAllowlistResponse(R"(
               (
                 response-origin
                 "*://b.test:*/fedcm.json"
                 "*://b.test:*/.well-known/web-identity"
                 "*://b.test:*/accounts"
                 "*://b.test:*/client_metadata*"
                 "*://b.test:*/avatar.png"
                 "*://b.test:*/token"
                 "*://b.test:*/login"
               )
             )");

  ASSERT_NO_FATAL_FAILURE(RegisterFedCmResponses());

  GURL continue_on_url =
      embedded_https_test_server().GetURL(kIdpHost, "/continue_on.html");

  // Token response returns the continue_on URL.
  RegisterResponse(kTokenPath,
                   ResponseEntry(absl::StrFormat(R"({"continue_on": "%s"})",
                                                 continue_on_url.spec()),
                                 {{"Content-Type", "application/json"}}));
  RegisterResponse("/continue_on.html", ResponseEntry("target", {}));
  SetTestIdentityRequestDialogController(kAccountID, shell()->web_contents());

  EXPECT_TRUE(NavigateToURL(shell(), MainURL()));
  SendCommandSync("Audits.enable");

  // Observe the console error.
  auto fedcm_console_observer =
      CreateConsoleObserver(webid::GetConsoleErrorMessageFromResult(
          FederatedRequestResult::kPopupBlockedByConnectionAllowlist));

  URLLoaderMonitor monitor(
      {WellKnownURL(), ConfigURL(), AccountsURL(), TokenURL()});

  // Trigger FedCM. Because the continue_on URL is blocked by the connection
  // allowlist, the request fails. And FedCM avoids exposing specific errors to
  // the website, so all failures lead to "Error retrieving a token".
  EXPECT_THAT(RunFedCmScript(shell()->web_contents()),
              HasSubstr(webid::GetConsoleErrorMessageFromResult(
                  FederatedRequestResult::kError)));

  // Verify FedCM requests completed successfully.
  ExpectRequestsSucceeded(
      monitor, {WellKnownURL(), ConfigURL(), AccountsURL(), TokenURL()});

  // There should be a console error on the blocked pop-up URL.
  EXPECT_TRUE(fedcm_console_observer->Wait());

  histogram_tester.ExpectUniqueSample(
      kRequestIdTokenHistogram,
      webid::RequestIdTokenStatus::kPopupBlockedByConnectionAllowlist, 1);

  // Check the DevTools issues.
  EXPECT_FALSE(WaitForMatchingNotification(
                   kIssueAdded,
                   ExpectsNotification(
                       {{kIssueCode, protocol::Audits::InspectorIssueCodeEnum::
                                         FederatedAuthRequestIssue},
                        {kFedCMIssueReasonStr,
                         protocol::Audits::FederatedAuthRequestIssueReasonEnum::
                             PopupBlockedByConnectionAllowlist}}))
                   .empty());
}

// The FedCM login pop-up window is initiated when there is an account mismatch
// or when the user is signed out in active mode. The login URL is allowed by
// the connection allowlist.
IN_PROC_BROWSER_TEST_F(ConnectionAllowlistFedCmTest, FedCmLoginPopUpAllowed) {
  // Allow all required FedCM requests and the login URL.
  RegisterConnectionAllowlistResponse(R"(
               (
                 response-origin
                 "*://b.test:*/fedcm.json"
                 "*://b.test:*/.well-known/web-identity"
                 "*://b.test:*/accounts"
                 "*://b.test:*/client_metadata*"
                 "*://b.test:*/avatar.png"
                 "*://b.test:*/token"
                 "*://b.test:*/login"
               )
             )");

  ASSERT_NO_FATAL_FAILURE(RegisterFedCmResponses());

  // Return empty accounts so that FedCM active mode triggers the login pop-up
  // window.
  RegisterResponse(kAccountPath,
                   ResponseEntry(R"({"accounts": []})",
                                 {{"Content-Type", "application/json"}}));

  SetTestIdentityRequestDialogController(
      /*dialog_selected_account=*/std::nullopt, shell()->web_contents());

  EXPECT_TRUE(NavigateToURL(shell(), MainURL()));

  URLLoaderMonitor monitor({WellKnownURL(), ConfigURL()});
  TestNavigationObserver navigation_observer(LoginURL());
  navigation_observer.StartWatchingNewWebContents();

  // Trigger FedCM in active mode.
  ExecuteScriptAsync(shell()->web_contents(),
                     JsReplace(kFedCmActiveModeScript, ConfigURL()));

  // Verify FedCM requests completed successfully.
  ExpectRequestsSucceeded(monitor, {WellKnownURL(), ConfigURL()});

  // Wait for the login pop-up navigation. It should be allowed.
  navigation_observer.Wait();
  EXPECT_TRUE(navigation_observer.last_navigation_succeeded());
  EXPECT_EQ(navigation_observer.last_net_error_code(), net::OK);
  EXPECT_EQ(navigation_observer.last_navigation_url(), LoginURL());
}

// The FedCM login pop-up window is initiated when there is an account mismatch
// or when the user is signed out in active mode. The login URL is not allowed
// by the connection allowlist.
IN_PROC_BROWSER_TEST_F(ConnectionAllowlistFedCmTest, FedCmLoginPopUpBlocked) {
  base::HistogramTester histogram_tester;
  // Allow all required FedCM requests, but not the login URL.
  RegisterConnectionAllowlistResponse(R"(
               (
                 response-origin
                 "*://b.test:*/fedcm.json"
                 "*://b.test:*/.well-known/web-identity"
                 "*://b.test:*/accounts"
                 "*://b.test:*/client_metadata*"
                 "*://b.test:*/avatar.png"
                 "*://b.test:*/token"
               )
             )");

  ASSERT_NO_FATAL_FAILURE(RegisterFedCmResponses());

  // Return empty accounts so that FedCM active mode triggers the login pop-up
  // window.
  RegisterResponse(kAccountPath,
                   ResponseEntry(R"({"accounts": []})",
                                 {{"Content-Type", "application/json"}}));

  SetTestIdentityRequestDialogController(
      /*dialog_selected_account=*/std::nullopt, shell()->web_contents());

  EXPECT_TRUE(NavigateToURL(shell(), MainURL()));
  SendCommandSync("Audits.enable");

  // Observe the console error.
  auto fedcm_console_observer =
      CreateConsoleObserver(webid::GetConsoleErrorMessageFromResult(
          FederatedRequestResult::kPopupBlockedByConnectionAllowlist));

  URLLoaderMonitor monitor({WellKnownURL(), ConfigURL()});

  // Trigger FedCM in active mode. It should fail because the login pop-up URL
  // is blocked by the connection allowlist. And FedCM avoids exposing specific
  // errors to the website, so all failures lead to "Error retrieving a token".
  EXPECT_THAT(EvalJs(shell()->web_contents(),
                     JsReplace(kFedCmActiveModeScript, ConfigURL()))
                  .ExtractString(),
              HasSubstr(webid::GetConsoleErrorMessageFromResult(
                  FederatedRequestResult::kError)));

  // Verify FedCM requests completed successfully.
  ExpectRequestsSucceeded(monitor, {WellKnownURL(), ConfigURL()});

  // There should be a console error on the blocked pop-up URL.
  EXPECT_TRUE(fedcm_console_observer->Wait());

  histogram_tester.ExpectUniqueSample(
      kRequestIdTokenHistogram,
      webid::RequestIdTokenStatus::kPopupBlockedByConnectionAllowlist, 1);

  // Check the DevTools issues.
  EXPECT_FALSE(WaitForMatchingNotification(
                   kIssueAdded,
                   ExpectsNotification(
                       {{kIssueCode, protocol::Audits::InspectorIssueCodeEnum::
                                         FederatedAuthRequestIssue},
                        {kFedCMIssueReasonStr,
                         protocol::Audits::FederatedAuthRequestIssueReasonEnum::
                             PopupBlockedByConnectionAllowlist}}))
                   .empty());
}

// FedCM API's fetch of the client metadata file is allowed by the connection
// allowlist.
IN_PROC_BROWSER_TEST_F(ConnectionAllowlistFedCmTest,
                       FedCmClientMetadataAllowed) {
  // Allow all required FedCM request URLs explicitly.
  RegisterConnectionAllowlistResponse(R"(
               (
                 response-origin
                 "*://b.test:*/.well-known/web-identity"
                 "*://b.test:*/fedcm.json"
                 "*://b.test:*/accounts"
                 "*://b.test:*/token"
                 "*://b.test:*/avatar.png"
                 "*://b.test:*/login"
                 "*://b.test:*/client_metadata*"
               )
             )");

  ASSERT_NO_FATAL_FAILURE(RegisterFedCmResponses());
  EXPECT_TRUE(NavigateToURL(shell(), MainURL()));

  URLLoaderMonitor monitor({WellKnownURL(), ConfigURL(), AccountsURL(),
                            TokenURL(), ClientMetadataURL()});

  // Trigger FedCM. It should succeed.
  EXPECT_EQ(RunFedCmScript(shell()->web_contents()), "success");

  // Verify all requests completed successfully.
  ExpectRequestsSucceeded(monitor, {WellKnownURL(), ConfigURL(), AccountsURL(),
                                    TokenURL(), ClientMetadataURL()});
}

// FedCM API's fetch of the client metadata file is blocked by the connection
// allowlist.
IN_PROC_BROWSER_TEST_F(ConnectionAllowlistFedCmTest,
                       FedCmClientMetadataBlocked) {
  // Allow required request URLs but not client_metadata.
  RegisterConnectionAllowlistResponse(R"(
               (
                 response-origin
                 "*://b.test:*/.well-known/web-identity"
                 "*://b.test:*/fedcm.json"
                 "*://b.test:*/accounts"
                 "*://b.test:*/token"
                 "*://b.test:*/avatar.png"
                 "*://b.test:*/login"
               )
             )");

  ASSERT_NO_FATAL_FAILURE(RegisterFedCmResponses());
  EXPECT_TRUE(NavigateToURL(shell(), MainURL()));

  URLLoaderMonitor monitor({WellKnownURL(), ConfigURL(), AccountsURL(),
                            TokenURL(), ClientMetadataURL()});

  // Trigger FedCM. It should succeed because client metadata failure is
  // non-fatal.
  EXPECT_EQ(RunFedCmScript(shell()->web_contents()), "success");

  // Verify other requests completed successfully.
  ExpectRequestsSucceeded(
      monitor, {WellKnownURL(), ConfigURL(), AccountsURL(), TokenURL()});

  // The request to client metadata should be blocked.
  EXPECT_FALSE(monitor.GetRequestInfo(ClientMetadataURL()).has_value());
}

// FedCM API's disconnect request is allowed by the connection allowlist.
IN_PROC_BROWSER_TEST_F(ConnectionAllowlistFedCmTest, FedCmDisconnectAllowed) {
  // Allow all required FedCM requests explicitly.
  RegisterConnectionAllowlistResponse(R"(
               (
                 response-origin
                 "*://b.test:*/fedcm.json"
                 "*://b.test:*/.well-known/web-identity"
                 "*://b.test:*/accounts"
                 "*://b.test:*/client_metadata*"
                 "*://b.test:*/avatar.png"
                 "*://b.test:*/token"
                 "*://b.test:*/login"
                 "*://b.test:*/disconnect"
               )
             )");

  ASSERT_NO_FATAL_FAILURE(RegisterFedCmResponses());
  EXPECT_TRUE(NavigateToURL(shell(), MainURL()));

  // Observe the console errors.
  WebContentsConsoleObserver console_observer(shell()->web_contents());
  URLLoaderMonitor monitor({WellKnownURL(), ConfigURL(), AccountsURL(),
                            TokenURL(), DisconnectURL()});

  // Sign in.
  EXPECT_EQ(RunFedCmScript(shell()->web_contents()), "success");

  // Disconnect. It should succeed.
  EXPECT_EQ(RunFedCmDisconnectScript(), "success");

  // Verify all requests completed successfully.
  ExpectRequestsSucceeded(monitor, {WellKnownURL(), ConfigURL(), AccountsURL(),
                                    TokenURL(), DisconnectURL()});

  // There should not be any console error on the disconnect request.
  EXPECT_THAT(
      console_observer.messages(),
      Not(Contains(HasConsoleMessage(webid::GetDisconnectConsoleErrorMessage(
          webid::DisconnectStatus::kDisconnectBlockedByConnectionAllowlist)))));
}

// FedCM API's disconnect request is blocked by the connection allowlist.
IN_PROC_BROWSER_TEST_F(ConnectionAllowlistFedCmTest, FedCmDisconnectBlocked) {
  base::HistogramTester histogram_tester;
  // Allow login flow, but not disconnect.
  RegisterConnectionAllowlistResponse(R"(
               (
                 response-origin
                 "*://b.test:*/fedcm.json"
                 "*://b.test:*/.well-known/web-identity"
                 "*://b.test:*/accounts"
                 "*://b.test:*/client_metadata*"
                 "*://b.test:*/avatar.png"
                 "*://b.test:*/token"
                 "*://b.test:*/login"
               )
             )");

  ASSERT_NO_FATAL_FAILURE(RegisterFedCmResponses());
  EXPECT_TRUE(NavigateToURL(shell(), MainURL()));

  // Observe the console errors.
  auto disconnect_console_observer =
      CreateConsoleObserver(webid::GetDisconnectConsoleErrorMessage(
          webid::DisconnectStatus::kDisconnectBlockedByConnectionAllowlist));

  URLLoaderMonitor monitor({WellKnownURL(), ConfigURL(), AccountsURL(),
                            TokenURL(), DisconnectURL()});

  // Sign in.
  EXPECT_EQ(RunFedCmScript(shell()->web_contents()), "success");

  // Try to disconnect. It should fail because the disconnect URL is blocked.
  EXPECT_NE(RunFedCmDisconnectScript(), "success");

  // Verify other requests completed successfully.
  ExpectRequestsSucceeded(
      monitor, {WellKnownURL(), ConfigURL(), AccountsURL(), TokenURL()});

  // The request to disconnect should be blocked.
  EXPECT_FALSE(monitor.GetRequestInfo(DisconnectURL()).has_value());

  // There should be a console error on the disconnect request.
  EXPECT_TRUE(disconnect_console_observer->Wait());

  histogram_tester.ExpectUniqueSample(
      kDisconnectHistogram,
      webid::DisconnectStatus::kDisconnectBlockedByConnectionAllowlist, 1);
}

// The request for cached account pictures requires enabling FedCM lightweight
// mode feature.
class ConnectionAllowlistFedCmLightweightModeTest
    : public ConnectionAllowlistFedCmTest {
 public:
  ConnectionAllowlistFedCmLightweightModeTest() = default;
  ~ConnectionAllowlistFedCmLightweightModeTest() override = default;

 private:
  base::test::ScopedFeatureList lightweight_mode_feature_list_{
      features::kFedCmLightweightMode};
};

// FedCM API's request for cached account pictures is labelled with load flag:
// `LOAD_ONLY_FROM_CACHE`. Even though it is a request for HTTP cache entries,
// the connection allowlist should still apply.
IN_PROC_BROWSER_TEST_F(ConnectionAllowlistFedCmLightweightModeTest,
                       FedCmCacheAccountPicturesAllowed) {
  // Note this connection allowlist will be applied to both the `main_url` and
  // the `idp_url`. They have different origins so `response-origin` will be
  // evaluated differently.
  RegisterConnectionAllowlistResponse(R"(
               (
                 response-origin
                 "*://b.test:*/fedcm.json"
                 "*://b.test:*/.well-known/web-identity"
                 "*://b.test:*/accounts"
                 "*://b.test:*/client_metadata*"
                 "*://b.test:*/token"
                 "*://b.test:*/login"
                 "*://b.test:*/avatar.png"
               )
             )");

  ASSERT_NO_FATAL_FAILURE(RegisterFedCmResponses());

  // Navigate to IDP (b.test) and store the account via setStatus.
  // On IDP, the account image URL "b.test/avatar.png" matches the allowlist
  // pattern (response-origin) and is successfully downloaded and stored in the
  // HTTP cache.
  EXPECT_TRUE(NavigateToURL(shell(), IdpURL()));

  {
    URLLoaderMonitor url_loader_monitor({AvatarURL()});

    // The account image URL is stored.
    EXPECT_EQ(
        EvalJs(shell()->web_contents(), JsReplace(R"((async () => {
                 await navigator.login.setStatus("logged-in", {
                   accounts: [{
                     id: $1,
                     name: "Jane Doe",
                     email: "jane@example.com",
                     picture: $2
                   }]
                 });
                 return true;
               })())",
                                                  kAccountID, AvatarURL())),
        true);

    EXPECT_EQ(
        url_loader_monitor.WaitForRequestCompletion(AvatarURL()).error_code,
        net::OK);
  }

  // Navigate to RP (a.test) and trigger FedCM API.
  // The cached account picture request to "b.test/avatar.png" succeeds because
  // it matches the connection allowlist pattern ("*://b.test:*/avatar.png").
  EXPECT_TRUE(NavigateToURL(shell(), MainURL()));
  URLLoaderMonitor monitor({WellKnownURL(), ConfigURL(), AvatarURL()});

  // Trigger FedCM. The script should return "success".
  EXPECT_EQ(RunFedCmScript(shell()->web_contents()), "success");

  // Verify FedCM requests completed successfully.
  ExpectRequestsSucceeded(monitor, {WellKnownURL(), ConfigURL(), AvatarURL()});
  EXPECT_TRUE(monitor.GetRequestInfo(AvatarURL())->load_flags &
              net::LOAD_ONLY_FROM_CACHE);
}

// FedCM API's request for cached account pictures is labelled with load flag:
// `LOAD_ONLY_FROM_CACHE`. Even though it is a request for HTTP cache entries,
// the connection allowlist should still apply.
IN_PROC_BROWSER_TEST_F(ConnectionAllowlistFedCmLightweightModeTest,
                       FedCmCacheAccountPicturesBlocked) {
  // Note this connection allowlist will be applied to both the `main_url` and
  // the `idp_url`. They have different origins so `response-origin` will be
  // evaluated differently.
  RegisterConnectionAllowlistResponse(R"(
               (
                 response-origin
                 "*://b.test:*/fedcm.json"
                 "*://b.test:*/.well-known/web-identity"
                 "*://b.test:*/accounts"
                 "*://b.test:*/client_metadata*"
                 "*://b.test:*/token"
                 "*://b.test:*/login"
               )
             )");

  ASSERT_NO_FATAL_FAILURE(RegisterFedCmResponses());

  // Navigate to IDP (b.test) and store the account via setStatus.
  // On IDP, the account image URL "b.test/avatar.png" matches the allowlist
  // pattern (response-origin) and is successfully downloaded and stored in the
  // HTTP cache.
  EXPECT_TRUE(NavigateToURL(shell(), IdpURL()));

  {
    URLLoaderMonitor url_loader_monitor({AvatarURL()});

    // The account image URL is stored.
    EXPECT_EQ(
        EvalJs(shell()->web_contents(), JsReplace(R"((async () => {
                 await navigator.login.setStatus("logged-in", {
                   accounts: [{
                     id: $1,
                     name: "Jane Doe",
                     email: "jane@example.com",
                     picture: $2
                   }]
                 });
                 return true;
               })())",
                                                  kAccountID, AvatarURL())),
        true);

    EXPECT_EQ(
        url_loader_monitor.WaitForRequestCompletion(AvatarURL()).error_code,
        net::OK);
  }

  // Navigate to RP (a.test) and trigger FedCM API.
  // The cached account picture request to "b.test/avatar.png" fails because it
  // is not allowed by the connection allowlist. Note the allowlist allows
  // requests that are same-origin with "a.test" and those paths explicitly
  // specified. None of them matches the cached account picture URL.
  EXPECT_TRUE(NavigateToURL(shell(), MainURL()));
  URLLoaderMonitor monitor({WellKnownURL(), ConfigURL(), AvatarURL()});

  // Trigger FedCM. It should succeed because the failure to fetch cached
  // account pictures is non-fatal.
  EXPECT_EQ(RunFedCmScript(shell()->web_contents()), "success");

  // Verify FedCM requests to well-known URL and config URL completed
  // successfully.
  ExpectRequestsSucceeded(monitor, {WellKnownURL(), ConfigURL()});

  // The request for cached account picture should be blocked.
  EXPECT_FALSE(monitor.GetRequestInfo(AvatarURL()).has_value());
}

class EmailVerificationTestContentBrowserClient
    : public webid::WebIdTestContentBrowserClient {
 public:
  EmailVerificationTestContentBrowserClient() = default;
  ~EmailVerificationTestContentBrowserClient() override = default;

  // This allows DNS lookups to the embedded test server.
  std::string GetDnsTxtResolverUrlPrefix() override {
    return dns_txt_resolver_url_prefix_;
  }

  void SetDnsTxtResolverUrlPrefix(std::string prefix) {
    dns_txt_resolver_url_prefix_ = std::move(prefix);
  }

 private:
  std::string dns_txt_resolver_url_prefix_;
};

// Tests for the connection allowlist checks applied to network requests made by
// the Email Verification Protocol (EVP) API.
//
// The EVP API can make the following network requests:
// - DNS query.
// - Email verification well-known file (".well-known/email-verification").
// - ID token request ("issuance_endpoint").
// - JWKS URI fetch ("jwks_uri").
// - WebID well-known file ("/.well-known/web-identity").
// - Accounts endpoint ("/accounts").
//
// For each request, the tests verify the request is allowed when the URL
// matches the connection allowlist URL patterns, otherwise the request is
// blocked.
// For redirect, one test case is added for verifying the redirect is either
// allowed or blocked, depending on the value of connection allowlist's redirect
// directive.
class ConnectionAllowlistEmailVerificationTest
    : public ConnectionAllowlistDevToolsTest {
 public:
  ConnectionAllowlistEmailVerificationTest() {
    email_verification_feature_list_.InitWithFeatures(
        {features::kEmailVerificationProtocol}, {});
  }
  ~ConnectionAllowlistEmailVerificationTest() override = default;

  // The issuer is identified by a bare host name, so its endpoints have to be
  // served on the default HTTPS port. The test server cannot listen there, so
  // it listens on an ephemeral port and the host resolver maps the issuer's
  // `:443` onto it. The port has to be known before the browser starts, hence
  // the early InitializeAndListen().
  void SetUpCommandLine(base::CommandLine* command_line) override {
    ConnectionAllowlistDevToolsTest::SetUpCommandLine(command_line);

    issuer_server_.SetSSLConfig(net::EmbeddedTestServer::CERT_TEST_NAMES);
    issuer_server_.RegisterRequestHandler(base::BindRepeating(
        &ConnectionAllowlistEmailVerificationTest::ServeResponses,
        base::Unretained(this)));
    CHECK(issuer_server_.InitializeAndListen());

    command_line->AppendSwitchASCII(
        network::switches::kHostResolverRules,
        absl::StrFormat("MAP %s:443 127.0.0.1:%d", kIdpHost,
                        issuer_server_.port()));
  }

  void SetUpOnMainThread() override {
    ConnectionAllowlistDevToolsTest::SetUpOnMainThread();

    test_browser_client_ =
        std::make_unique<EmailVerificationTestContentBrowserClient>();
  }

  void RegisterEmailVerificationResponses() {
    ASSERT_TRUE(embedded_https_test_server().Start());
    issuer_server_.StartAcceptingConnections();

    test_browser_client_->SetDnsTxtResolverUrlPrefix(
        IssuerURL(std::string(kDnsPath) + "?name=").spec());

    RegisterResponse(kDnsPath,
                     ResponseEntry(absl::StrFormat(R"(
          {
            "Status": 0,
            "Answer": [
              {
                "type": 16,
                "data": "iss=%s"
              }
            ]
          })",
                                                   kIdpHost),
                                   {{"Content-Type", "application/json"}}));

    RegisterResponse(
        kEmailVerificationWellKnownPath,
        ResponseEntry(absl::StrFormat(R"(
          {
            "issuance_endpoint": "%s",
            "jwks_uri": "%s",
            "signing_alg_values_supported": [
              "RS256"
            ]
          })",
                                      TokenURL().spec(), JwksURL().spec()),
                      {{"Content-Type", "application/json"}}));

    RegisterResponse(
        kWellKnownPath,
        ResponseEntry(
            R"({"accounts_endpoint": "/accounts","login_url": "/login"})",
            {{"Content-Type", "application/json"}}));

    RegisterResponse(
        kAccountPath,
        ResponseEntry(
            R"({"accounts": [{"id": "1234","email": "jane@example.com"}]})",
            {{"Content-Type", "application/json"}}));
    RegisterResponse(
        kTokenPath,
        ResponseEntry(
            R"({"issuance_token": "e30.e30.sig~","token": "e30.e30.sig~"})",
            {{"Content-Type", "application/json"}}));

    RegisterResponse(kJwksPath,
                     ResponseEntry(R"({"keys": []})",
                                   {{"Content-Type", "application/json"}}));
  }

  GURL MainURL() const {
    return embedded_https_test_server().GetURL("a.test",
                                               kSameOriginAllowlistedPage);
  }

  // The issuer's endpoints live on its port-less origin, which the host
  // resolver rule installed in SetUpCommandLine() points at
  // `issuer_server_`.
  net::EmbeddedTestServer& issuer_server() { return issuer_server_; }

  GURL IssuerURL(std::string_view relative_url) const {
    return GURL(base::StrCat({"https://", kIdpHost})).Resolve(relative_url);
  }

  GURL DnsURL() const {
    return IssuerURL(std::string(kDnsPath) +
                     "?name=_email-verification.example.com");
  }

  GURL EmailVerificationWellKnownURL() const {
    return IssuerURL(kEmailVerificationWellKnownPath);
  }

  GURL WebIdentityWellKnownURL() const { return IssuerURL(kWellKnownPath); }

  GURL AccountsURL() const { return IssuerURL(kAccountPath); }

  GURL TokenURL() const { return IssuerURL(kTokenPath); }

  // The JWKS (JSON Web Key Set) URI (`jwks_uri`) endpoint (`/jwks`) returns
  // the public keys of the email verification issuer, which are used to verify
  // the signature of the issued Email Verification Token during
  // `EmailVerifier::Verify()`.
  GURL JwksURL() const { return IssuerURL(kJwksPath); }

  void RegisterConnectionAllowlistResponse(std::string_view allowlist) {
    RegisterResponse(
        kSameOriginAllowlistedPage,
        ResponseEntry("<html><body>Hello</body></html>",
                      {{"Connection-Allowlist", std::string(allowlist)}}));
  }

  std::optional<webid::EmailVerifier::Result> RunCheckIfVerifiable(
      const std::string& email = "jane@example.com") {
    base::test::TestFuture<std::optional<webid::EmailVerifier::Result>,
                           blink::mojom::EmailVerificationRequestResult,
                           base::TimeDelta>
        future;
    webid::EmailVerifier::GetOrCreateForFrame(
        shell()->web_contents()->GetPrimaryMainFrame())
        ->CheckIfVerifiable(email, /*relying_party_accepted_algs=*/std::nullopt,
                            webid::EmailVerifier::BrandIconSize{40, 20},
                            base::DoNothing(), future.GetCallback());
    return future.Get<0>();
  }

  std::optional<std::string> RunVerify(
      const webid::EmailVerifier::Result& result,
      const std::string& nonce = "test_nonce") {
    base::test::TestFuture<std::optional<std::string>,
                           blink::mojom::EmailVerificationRequestResult,
                           base::TimeDelta>
        future;
    webid::EmailVerifier::GetOrCreateForFrame(
        shell()->web_contents()->GetPrimaryMainFrame())
        ->Verify(result, nonce, future.GetCallback());
    return future.Get<0>();
  }

  // Returns the request URLs that are expected once `RunCheckIfVerifiable` is
  // run.
  std::vector<GURL> GetCheckIfVerifiableURLs() const {
    return {DnsURL(), EmailVerificationWellKnownURL(),
            WebIdentityWellKnownURL(), AccountsURL()};
  }

  // Returns the request URLs that are expected for the entire Email
  // Verification flow.
  std::vector<GURL> GetAllRequestURLs() const {
    return {DnsURL(),
            EmailVerificationWellKnownURL(),
            WebIdentityWellKnownURL(),
            AccountsURL(),
            TokenURL(),
            JwksURL()};
  }

  static std::set<GURL> ToSet(const std::vector<GURL>& urls) {
    return {urls.begin(), urls.end()};
  }

 private:
  net::EmbeddedTestServer issuer_server_{net::EmbeddedTestServer::TYPE_HTTPS};
  base::test::ScopedFeatureList email_verification_feature_list_;
  std::unique_ptr<EmailVerificationTestContentBrowserClient>
      test_browser_client_;
};

// Email Verification Protocol API's requests during `CheckIfVerifiable` (dns,
// .well-known/email-verification, .well-known/web-identity, and accounts) are
// allowed by the connection allowlist.
IN_PROC_BROWSER_TEST_F(ConnectionAllowlistEmailVerificationTest,
                       CheckIfVerifiableAllowed) {
  RegisterConnectionAllowlistResponse(R"(
               (
                 response-origin
                 "*://b.test:*/dns*"
                 "*://b.test:*/.well-known/email-verification"
                 "*://b.test:*/.well-known/web-identity"
                 "*://b.test:*/accounts"
               )
             )");

  ASSERT_NO_FATAL_FAILURE(RegisterEmailVerificationResponses());
  EXPECT_TRUE(NavigateToURL(shell(), MainURL()));

  URLLoaderMonitor monitor(ToSet(GetCheckIfVerifiableURLs()));
  base::HistogramTester histogram_tester;

  // `RunCheckIfVerifiable()` checks if the email address is verifiable, which
  // initiates requests to the above 4 URLs.
  auto result = RunCheckIfVerifiable();
  EXPECT_TRUE(result.has_value());

  histogram_tester.ExpectUniqueSample("Blink.Evp.Status.IsVerifiable",
                                      EmailVerificationRequestResult::kSuccess,
                                      1);

  // All 4 URLs are allowed by the connection allowlist.
  ExpectRequestsSucceeded(monitor, GetCheckIfVerifiableURLs());
}

// Email Verification Protocol API's fetch of the DNS record is blocked by the
// connection allowlist.
IN_PROC_BROWSER_TEST_F(ConnectionAllowlistEmailVerificationTest,
                       DnsRequestBlocked) {
  // Allow all required request URLs except the DNS endpoint.
  RegisterConnectionAllowlistResponse(R"(
               (
                 response-origin
                 "*://b.test:*/.well-known/email-verification"
                 "*://b.test:*/.well-known/web-identity"
                 "*://b.test:*/accounts"
               )
             )");

  ASSERT_NO_FATAL_FAILURE(RegisterEmailVerificationResponses());
  EXPECT_TRUE(NavigateToURL(shell(), MainURL()));

  URLLoaderMonitor monitor(ToSet(GetCheckIfVerifiableURLs()));
  base::HistogramTester histogram_tester;

  // `RunCheckIfVerifiable()` checks if the email address is verifiable, which
  // initiates requests to the above 4 URLs. It fails because the DNS request
  // URL is not allowed by the connection allowlist.
  EXPECT_FALSE(RunCheckIfVerifiable().has_value());
  histogram_tester.ExpectUniqueSample(
      "Blink.Evp.Status.IsVerifiable",
      EmailVerificationRequestResult::kDnsFetchFailed, 1);
  EXPECT_FALSE(monitor.GetRequestInfo(DnsURL()).has_value());

  // The DNS request is blocked, so no subsequent requests should be made.
  EXPECT_FALSE(
      monitor.GetRequestInfo(EmailVerificationWellKnownURL()).has_value());
  EXPECT_FALSE(monitor.GetRequestInfo(WebIdentityWellKnownURL()).has_value());
  EXPECT_FALSE(monitor.GetRequestInfo(AccountsURL()).has_value());
}

// Email Verification Protocol API's fetch of the DNS record is redirected,
// and redirects are allowed by the connection allowlist (`redirects=allow`).
IN_PROC_BROWSER_TEST_F(ConnectionAllowlistEmailVerificationTest,
                       DnsRequestRedirectAllowed) {
  net::test_server::ControllableHttpResponse controllable_response(
      &issuer_server(), kDnsPath, /*relative_url_is_prefix=*/true);

  RegisterConnectionAllowlistResponse(R"(
               (
                 response-origin
                 "*://b.test:*/dns*"
                 "*://b.test:*/another/dns*"
                 "*://b.test:*/.well-known/email-verification"
                 "*://b.test:*/.well-known/web-identity"
                 "*://b.test:*/accounts"
               );redirects=allow
             )");

  ASSERT_NO_FATAL_FAILURE(RegisterEmailVerificationResponses());

  // Unregister the default response to `kDnsPath` registered by
  // `RegisterEmailVerificationResponses()`. This is because this test requires
  // a response that redirects the request, which uses the
  // `ControllableHttpResponse`.
  UnregisterResponse(kDnsPath);
  RegisterResponse("/another/dns",
                   ResponseEntry(absl::StrFormat(R"(
                    {
                      "Status": 0,
                      "Answer": [
                      {
                        "type": 16,
                        "data": "iss=%s"
                      }
                    ]
                  })",
                                                 kIdpHost),
                                 {{"Content-Type", "application/json"}}));

  EXPECT_TRUE(NavigateToURL(shell(), MainURL()));

  GURL target_url = IssuerURL("/another/dns");
  URLLoaderMonitor monitor(ToSet(GetCheckIfVerifiableURLs()));

  // Check if the email address is verifiable, which initiates requests to the
  // above 4 URLs.
  base::test::TestFuture<std::optional<webid::EmailVerifier::Result>,
                         blink::mojom::EmailVerificationRequestResult,
                         base::TimeDelta>
      future;
  webid::EmailVerifier::GetOrCreateForFrame(
      shell()->web_contents()->GetPrimaryMainFrame())
      ->CheckIfVerifiable("jane@example.com",
                          /*relying_party_accepted_algs=*/std::nullopt,
                          webid::EmailVerifier::BrandIconSize{40, 20},
                          base::DoNothing(), future.GetCallback());

  // Redirect the request from `kDnsPath` to "/another/dns".
  controllable_response.WaitForRequest();
  controllable_response.Send(
      "HTTP/1.1 302 Found\r\nLocation: " + target_url.spec() + "\r\n\r\n");
  controllable_response.Done();

  // All 4 URLs are allowed by the connection allowlist, including the DNS
  // request which has been redirected.
  EXPECT_TRUE(future.Get<0>().has_value());

  ExpectRequestsSucceeded(monitor, GetCheckIfVerifiableURLs());
}

// Email Verification Protocol API's fetch of the DNS record is redirected,
// but redirects are blocked by the connection allowlist (`redirects=block`).
IN_PROC_BROWSER_TEST_F(ConnectionAllowlistEmailVerificationTest,
                       DnsRequestRedirectBlocked) {
  net::test_server::ControllableHttpResponse controllable_response(
      &issuer_server(), kDnsPath, /*relative_url_is_prefix=*/true);

  RegisterConnectionAllowlistResponse(R"(
               (
                 response-origin
                 "*://b.test:*/dns*"
                 "*://b.test:*/another/dns*"
                 "*://b.test:*/.well-known/email-verification"
                 "*://b.test:*/.well-known/web-identity"
                 "*://b.test:*/accounts"
               );redirects=block
             )");

  ASSERT_NO_FATAL_FAILURE(RegisterEmailVerificationResponses());

  // Unregister the default response to `kDnsPath` registered by
  // `RegisterEmailVerificationResponses()`. This is because this test requires
  // a response that redirects the request, which uses the
  // `ControllableHttpResponse`.
  UnregisterResponse(kDnsPath);
  RegisterResponse("/another/dns",
                   ResponseEntry(absl::StrFormat(R"(
                    {
                      "Status": 0,
                      "Answer": [
                      {
                        "type": 16,
                        "data": "iss=%s"
                      }
                    ]
                  })",
                                                 kIdpHost),
                                 {{"Content-Type", "application/json"}}));

  EXPECT_TRUE(NavigateToURL(shell(), MainURL()));

  GURL target_url = IssuerURL("/another/dns");
  URLLoaderMonitor monitor(ToSet(GetCheckIfVerifiableURLs()));

  base::test::TestFuture<std::optional<webid::EmailVerifier::Result>,
                         blink::mojom::EmailVerificationRequestResult,
                         base::TimeDelta>
      future;
  base::HistogramTester histogram_tester;
  webid::EmailVerifier::GetOrCreateForFrame(
      shell()->web_contents()->GetPrimaryMainFrame())
      ->CheckIfVerifiable("jane@example.com",
                          /*relying_party_accepted_algs=*/std::nullopt,
                          webid::EmailVerifier::BrandIconSize{40, 20},
                          base::DoNothing(), future.GetCallback());

  // Redirect the request from `kDnsPath` to "/another/dns".
  controllable_response.WaitForRequest();
  controllable_response.Send(
      "HTTP/1.1 302 Found\r\nLocation: " + target_url.spec() + "\r\n\r\n");
  controllable_response.Done();

  // The redirect is blocked by the connection allowlist.
  EXPECT_FALSE(future.Get<0>().has_value());
  histogram_tester.ExpectUniqueSample(
      "Blink.Evp.Status.IsVerifiable",
      EmailVerificationRequestResult::kDnsFetchFailed, 1);

  EXPECT_EQ(monitor.WaitForRequestCompletion(DnsURL()).error_code,
            net::ERR_FAILED);

  // The DNS request is blocked, so no subsequent requests should be made.
  EXPECT_FALSE(
      monitor.GetRequestInfo(EmailVerificationWellKnownURL()).has_value());
  EXPECT_FALSE(monitor.GetRequestInfo(WebIdentityWellKnownURL()).has_value());
  EXPECT_FALSE(monitor.GetRequestInfo(AccountsURL()).has_value());
}

// Email Verification Protocol API's fetch of the email verification well-known
// file is blocked by the connection allowlist.
IN_PROC_BROWSER_TEST_F(ConnectionAllowlistEmailVerificationTest,
                       EmailVerificationWellKnownBlocked) {
  // Allow all required request URLs except the email verification well-known
  // endpoint.
  RegisterConnectionAllowlistResponse(R"(
               (
                 response-origin
                 "*://b.test:*/dns*"
                 "*://b.test:*/.well-known/web-identity"
                 "*://b.test:*/accounts"
               )
             )");

  ASSERT_NO_FATAL_FAILURE(RegisterEmailVerificationResponses());
  EXPECT_TRUE(NavigateToURL(shell(), MainURL()));
  SendCommandSync("Network.enable");

  URLLoaderMonitor monitor(ToSet(GetCheckIfVerifiableURLs()));
  base::HistogramTester histogram_tester;

  auto result = RunCheckIfVerifiable();
  EXPECT_FALSE(result.has_value());
  histogram_tester.ExpectUniqueSample(
      "Blink.Evp.Status.IsVerifiable",
      EmailVerificationRequestResult::kEmailVerificationWellKnownNoResponse, 1);

  // Verify that DevTools received Network.requestWillBeSent for the blocked
  // email verification well-known request and that its method is "GET".
  EXPECT_FALSE(WaitForMatchingNotification(
                   kRequestWillBeSent,
                   ExpectsNotification(
                       {{kRequestUrl, EmailVerificationWellKnownURL().spec()},
                        {kRequestMethod, "GET"}}))
                   .empty());

  // Verify the initial DNS request (`DnsURL()`) and the WebID well-known and
  // accounts requests (`WebIdentityWellKnownURL()` and `AccountsURL()`)
  // completed successfully.
  ExpectRequestsSucceeded(monitor,
                          {DnsURL(), WebIdentityWellKnownURL(), AccountsURL()});

  // The email verification well-known request is blocked.
  EXPECT_FALSE(
      monitor.GetRequestInfo(EmailVerificationWellKnownURL()).has_value());
}

// Email Verification Protocol API's fetch of the WebID well-known file is
// blocked by the connection allowlist.
IN_PROC_BROWSER_TEST_F(ConnectionAllowlistEmailVerificationTest,
                       WebIdentityWellKnownBlocked) {
  // Allow all required request URLs except the WebID well-known endpoint.
  RegisterConnectionAllowlistResponse(R"(
               (
                 response-origin
                 "*://b.test:*/dns*"
                 "*://b.test:*/.well-known/email-verification"
                 "*://b.test:*/accounts"
               )
             )");

  ASSERT_NO_FATAL_FAILURE(RegisterEmailVerificationResponses());
  EXPECT_TRUE(NavigateToURL(shell(), MainURL()));

  URLLoaderMonitor monitor(ToSet(GetCheckIfVerifiableURLs()));
  base::HistogramTester histogram_tester;

  auto result = RunCheckIfVerifiable();
  EXPECT_FALSE(result.has_value());
  histogram_tester.ExpectUniqueSample(
      "Blink.Evp.Status.IsVerifiable",
      EmailVerificationRequestResult::kWellKnownNoResponse, 1);

  // Verify the initial DNS request (`DnsURL()`) and email verification
  // well-known request (`EmailVerificationWellKnownURL()`) completed
  // successfully.
  ExpectRequestsSucceeded(monitor, {DnsURL(), EmailVerificationWellKnownURL()});

  // The WebID well-known request is blocked, so the accounts endpoint should
  // not be requested.
  EXPECT_FALSE(monitor.GetRequestInfo(WebIdentityWellKnownURL()).has_value());
  EXPECT_FALSE(monitor.GetRequestInfo(AccountsURL()).has_value());
}

// Email Verification Protocol API's fetch of the accounts endpoint is blocked
// by the connection allowlist.
IN_PROC_BROWSER_TEST_F(ConnectionAllowlistEmailVerificationTest,
                       AccountsRequestBlocked) {
  // Allow all required request URLs except the accounts endpoint.
  RegisterConnectionAllowlistResponse(R"(
               (
                 response-origin
                 "*://b.test:*/dns*"
                 "*://b.test:*/.well-known/email-verification"
                 "*://b.test:*/.well-known/web-identity"
               )
             )");

  ASSERT_NO_FATAL_FAILURE(RegisterEmailVerificationResponses());
  EXPECT_TRUE(NavigateToURL(shell(), MainURL()));

  URLLoaderMonitor monitor(ToSet(GetCheckIfVerifiableURLs()));
  base::HistogramTester histogram_tester;

  auto result = RunCheckIfVerifiable();
  EXPECT_FALSE(result.has_value());
  histogram_tester.ExpectUniqueSample(
      "Blink.Evp.Status.IsVerifiable",
      EmailVerificationRequestResult::kAccountsNoResponse, 1);

  // Verify the initial DNS request (`DnsURL()`), the well-known requests
  // (`EmailVerificationWellKnownURL()` and `WebIdentityWellKnownURL()`)
  // completed successfully.
  ExpectRequestsSucceeded(monitor, {DnsURL(), EmailVerificationWellKnownURL(),
                                    WebIdentityWellKnownURL()});

  // The accounts request is blocked because it is not allowed by the connection
  // allowlist.
  EXPECT_FALSE(monitor.GetRequestInfo(AccountsURL()).has_value());
}

// Email Verification Protocol API's requests during `Verify`
// (`issuance_endpoint` and `jwks_uri`) are allowed by the connection allowlist.
// Note this requires the requests in the preceding `CheckIfVerifiable` (dns,
// .well-known/email-verification, .well-known/web-identity, and accounts) also
// being allowed.
IN_PROC_BROWSER_TEST_F(ConnectionAllowlistEmailVerificationTest,
                       VerifyAllowed) {
  RegisterConnectionAllowlistResponse(R"(
               (
                 response-origin
                 "*://b.test:*/dns*"
                 "*://b.test:*/.well-known/email-verification"
                 "*://b.test:*/.well-known/web-identity"
                 "*://b.test:*/accounts"
                 "*://b.test:*/token"
                 "*://b.test:*/jwks"
               )
             )");

  ASSERT_NO_FATAL_FAILURE(RegisterEmailVerificationResponses());
  EXPECT_TRUE(NavigateToURL(shell(), MainURL()));

  URLLoaderMonitor monitor(ToSet(GetAllRequestURLs()));
  base::HistogramTester histogram_tester;

  // `RunCheckIfVerifiable()` checks if the email address is verifiable, which
  // initiates requests to dns, .well-known/email-verification,
  // .well-known/web-identity, and accounts. All 4 are allowed by the connection
  // allowlist.
  auto result = RunCheckIfVerifiable();
  ASSERT_TRUE(result.has_value());

  histogram_tester.ExpectUniqueSample("Blink.Evp.Status.IsVerifiable",
                                      EmailVerificationRequestResult::kSuccess,
                                      1);

  ExpectRequestsSucceeded(monitor, GetCheckIfVerifiableURLs());
  auto verify_result = RunVerify(result.value());
  // `verify_result` is `std::nullopt` because the test server returns a dummy
  // "e30.e30.sig~" string that does not verify as a valid SD-JWT. The network
  // requests to `TokenURL()` and `JwksURL()` are verified below to complete
  // successfully (`net::OK`), proving they were allowed by the allowlist.
  EXPECT_FALSE(verify_result.has_value());

  ExpectRequestsSucceeded(monitor, {TokenURL(), JwksURL()});
}

// Email Verification Protocol API's fetch of the ID token (`issuance_endpoint`)
// is blocked by the connection allowlist.
IN_PROC_BROWSER_TEST_F(ConnectionAllowlistEmailVerificationTest,
                       TokenRequestBlocked) {
  // Allow all required request URLs except the ID token endpoint (`/token`).
  RegisterConnectionAllowlistResponse(R"(
               (
                 response-origin
                 "*://b.test:*/dns*"
                 "*://b.test:*/.well-known/email-verification"
                 "*://b.test:*/.well-known/web-identity"
                 "*://b.test:*/accounts"
                 "*://b.test:*/jwks"
               )
             )");

  ASSERT_NO_FATAL_FAILURE(RegisterEmailVerificationResponses());
  EXPECT_TRUE(NavigateToURL(shell(), MainURL()));
  SendCommandSync("Network.enable");

  URLLoaderMonitor monitor(ToSet(GetAllRequestURLs()));

  // `RunCheckIfVerifiable()` checks if the email address is verifiable, which
  // initiates requests to dns, .well-known/email-verification,
  // .well-known/web-identity, and accounts. All 4 are allowed by the connection
  // allowlist.
  auto result = RunCheckIfVerifiable();
  ASSERT_TRUE(result.has_value());

  ExpectRequestsSucceeded(monitor, GetCheckIfVerifiableURLs());

  base::HistogramTester histogram_tester;

  auto verify_result = RunVerify(result.value());
  EXPECT_FALSE(verify_result.has_value());
  histogram_tester.ExpectUniqueSample(
      "Blink.Evp.Status.Verify",
      EmailVerificationRequestResult::kTokenNoResponse, 1);

  // Verify that DevTools received Network.requestWillBeSent for the blocked
  // token request and that its method is "POST".
  EXPECT_FALSE(WaitForMatchingNotification(
                   kRequestWillBeSent,
                   ExpectsNotification({{kRequestUrl, TokenURL().spec()},
                                        {kRequestMethod, "POST"}}))
                   .empty());

  // The JWKS request is allowed.
  ExpectRequestsSucceeded(monitor, {JwksURL()});

  // The token request is blocked.
  EXPECT_FALSE(monitor.GetRequestInfo(TokenURL()).has_value());
}

// Email Verification Protocol API's fetch of the JWKS URI (`jwks_uri`) is
// blocked by the connection allowlist.
IN_PROC_BROWSER_TEST_F(ConnectionAllowlistEmailVerificationTest,
                       JwksRequestBlocked) {
  // Allow all required request URLs except the JWKS endpoint (`/jwks`).
  RegisterConnectionAllowlistResponse(R"(
               (
                 response-origin
                 "*://b.test:*/dns*"
                 "*://b.test:*/.well-known/email-verification"
                 "*://b.test:*/.well-known/web-identity"
                 "*://b.test:*/accounts"
                 "*://b.test:*/token"
               )
             )");

  ASSERT_NO_FATAL_FAILURE(RegisterEmailVerificationResponses());
  EXPECT_TRUE(NavigateToURL(shell(), MainURL()));

  URLLoaderMonitor monitor(ToSet(GetAllRequestURLs()));

  // `RunCheckIfVerifiable()` checks if the email address is verifiable, which
  // initiates requests to dns, .well-known/email-verification,
  // .well-known/web-identity, and accounts. All 4 are allowed by the connection
  // allowlist.
  auto result = RunCheckIfVerifiable();
  ASSERT_TRUE(result.has_value());

  ExpectRequestsSucceeded(monitor, GetCheckIfVerifiableURLs());

  base::HistogramTester histogram_tester;
  auto verify_result = RunVerify(result.value());
  EXPECT_FALSE(verify_result.has_value());
  // For Jwks failures, they share the same error code: `kJwksHttpNotFound`,
  // whether due to the connection allowlist, an HTTP 404 error, or an invalid
  // JSON.
  histogram_tester.ExpectUniqueSample(
      "Blink.Evp.Status.Verify",
      EmailVerificationRequestResult::kJwksHttpNotFound, 1);

  // The token request is allowed.
  ExpectRequestsSucceeded(monitor, {TokenURL()});

  // The JWKS request is blocked.
  EXPECT_FALSE(monitor.GetRequestInfo(JwksURL()).has_value());
}

// When the framed document opts into blanket enforcement via
// `Allow-Connection-Allowlist-From: *`, the embedder's required allowlist (with
// the `response-origin` token resolved against the frame's origin) is installed
// as the frame's enforced allowlist and actually restricts its connections.
IN_PROC_BROWSER_TEST_F(ConnectionAllowlistEmbeddedEnforcementTest,
                       BlanketOptInEnforcesEmbedderAllowlist) {
  RegisterResponse("/embedder.html",
                   ResponseEntry("<html><body></body></html>", {}));
  RegisterResponse("/child.html",
                   ResponseEntry("<html><body>child</body></html>",
                                 {{"Allow-Connection-Allowlist-From", "*"}}));
  ASSERT_TRUE(embedded_https_test_server().Start());

  GURL embedder_url =
      embedded_https_test_server().GetURL("a.test", "/embedder.html");
  GURL child_url = embedded_https_test_server().GetURL("a.test", "/child.html");
  EXPECT_TRUE(NavigateToURL(shell(), embedder_url));

  TestNavigationManager manager(shell()->web_contents(), child_url);
  EXPECT_TRUE(ExecJs(shell()->web_contents(), JsReplace(R"(
        const f = document.createElement('iframe');
        f.setAttribute('connectionallowlist', '(response-origin)');
        f.src = $1;
        document.body.appendChild(f);
      )",
                                                        child_url)));
  ASSERT_TRUE(manager.WaitForNavigationFinished());
  EXPECT_TRUE(manager.was_successful());

  RenderFrameHost* child_rfh =
      ChildFrameAt(shell()->web_contents()->GetPrimaryMainFrame(), 0);
  ASSERT_TRUE(child_rfh);

  // The required allowlist (the embedder's requirement, with `response-origin`
  // resolved against the frame's origin) is propagated to the committed frame.
  auto* child_impl = static_cast<RenderFrameHostImpl*>(child_rfh);
  ASSERT_TRUE(child_impl->required_connection_allowlist().has_value());
  EXPECT_EQ(
      child_impl->required_connection_allowlist()->allowlist,
      std::vector<std::string>({url::Origin::Create(child_url).Serialize()}));

  // The installed allowlist is actually enforced on the frame's connections: a
  // same-origin WebSocket is allowed, a cross-origin one is blocked.
  GURL allowed_ws_url = net::test_server::GetWebSocketURL(
      embedded_https_test_server(), "a.test", "/echo-with-no-extension");
  EXPECT_EQ("open", EvalJs(child_rfh, JsReplace(R"(
    new Promise(resolve => {
      const ws = new WebSocket($1);
      ws.onopen = () => { ws.close(); resolve('open'); };
      ws.onerror = () => resolve('error');
    });
  )",
                                                allowed_ws_url)));

  GURL denied_ws_url = net::test_server::GetWebSocketURL(
      embedded_https_test_server(), "b.test", "/echo-with-no-extension");
  EXPECT_EQ("error", EvalJs(child_rfh, JsReplace(R"(
    new Promise(resolve => {
      const ws = new WebSocket($1);
      ws.onopen = () => { ws.close(); resolve('open'); };
      ws.onerror = () => resolve('error');
    });
  )",
                                                 denied_ws_url)));
}

// A frame that neither opts in nor delivers a satisfying Connection-Allowlist
// is blocked with net::ERR_BLOCKED_BY_RESPONSE.
IN_PROC_BROWSER_TEST_F(ConnectionAllowlistEmbeddedEnforcementTest,
                       NoOptInNoAllowlistBlockedWithErrorCode) {
  RegisterResponse("/embedder.html",
                   ResponseEntry("<html><body></body></html>", {}));
  RegisterResponse("/child.html",
                   ResponseEntry("<html><body>child</body></html>", {}));
  ASSERT_TRUE(embedded_https_test_server().Start());

  GURL embedder_url =
      embedded_https_test_server().GetURL("a.test", "/embedder.html");
  GURL child_url = embedded_https_test_server().GetURL("a.test", "/child.html");
  EXPECT_TRUE(NavigateToURL(shell(), embedder_url));

  NavigationHandleObserver handle_observer(shell()->web_contents(), child_url);
  TestNavigationManager manager(shell()->web_contents(), child_url);
  EXPECT_TRUE(ExecJs(shell()->web_contents(), JsReplace(R"(
        const f = document.createElement('iframe');
        f.setAttribute('connectionallowlist', '(response-origin)');
        f.src = $1;
        document.body.appendChild(f);
      )",
                                                        child_url)));
  ASSERT_TRUE(manager.WaitForNavigationFinished());
  EXPECT_FALSE(manager.was_successful());
  EXPECT_TRUE(handle_observer.is_error());
  EXPECT_EQ(net::ERR_BLOCKED_BY_RESPONSE, handle_observer.net_error_code());
}

// A descendant frame with no `connectionallowlist` attribute inherits its
// ancestor's required allowlist.
IN_PROC_BROWSER_TEST_F(ConnectionAllowlistEmbeddedEnforcementTest,
                       InheritedRequirementEnforcedWithoutAttribute) {
  RegisterResponse("/embedder.html",
                   ResponseEntry("<html><body></body></html>", {}));
  RegisterResponse("/child.html",
                   ResponseEntry("<html><body>child</body></html>",
                                 {{"Allow-Connection-Allowlist-From", "*"}}));
  RegisterResponse("/grandchild.html",
                   ResponseEntry("<html><body>grandchild</body></html>",
                                 {{"Allow-Connection-Allowlist-From", "*"}}));
  ASSERT_TRUE(embedded_https_test_server().Start());

  GURL embedder_url =
      embedded_https_test_server().GetURL("a.test", "/embedder.html");
  GURL child_url = embedded_https_test_server().GetURL("a.test", "/child.html");
  GURL grandchild_url =
      embedded_https_test_server().GetURL("a.test", "/grandchild.html");
  EXPECT_TRUE(NavigateToURL(shell(), embedder_url));

  // Level 1: a frame whose embedder requires `(response-origin)` and which opts
  // in. It now requires that allowlist of any document it frames.
  {
    TestNavigationManager manager(shell()->web_contents(), child_url);
    EXPECT_TRUE(ExecJs(shell()->web_contents(), JsReplace(R"(
        const f = document.createElement('iframe');
        f.setAttribute('connectionallowlist', '(response-origin)');
        f.src = $1;
        document.body.appendChild(f);
      )",
                                                          child_url)));
    ASSERT_TRUE(manager.WaitForNavigationFinished());
    ASSERT_TRUE(manager.was_successful());
  }
  RenderFrameHost* child_rfh =
      ChildFrameAt(shell()->web_contents()->GetPrimaryMainFrame(), 0);
  ASSERT_TRUE(child_rfh);

  // Wait for the child document to finish loading so its <body> exists before
  // creating the nested frame inside it below (the navigation having committed
  // does not guarantee the body has been parsed yet).
  ASSERT_TRUE(WaitForLoadStop(shell()->web_contents()));

  // Level 2: a frame created by the level-1 frame with no `connectionallowlist`
  // attribute. It inherits the level-1 frame's requirement.
  {
    TestNavigationManager manager(shell()->web_contents(), grandchild_url);
    EXPECT_TRUE(ExecJs(child_rfh, JsReplace(R"(
        const f = document.createElement('iframe');
        f.src = $1;
        document.body.appendChild(f);
      )",
                                            grandchild_url)));
    ASSERT_TRUE(manager.WaitForNavigationFinished());
    ASSERT_TRUE(manager.was_successful());
  }
  RenderFrameHost* grandchild_rfh = ChildFrameAt(child_rfh, 0);
  ASSERT_TRUE(grandchild_rfh);

  auto* grandchild_impl = static_cast<RenderFrameHostImpl*>(grandchild_rfh);
  ASSERT_TRUE(grandchild_impl->required_connection_allowlist().has_value());
  EXPECT_EQ(
      grandchild_impl->required_connection_allowlist()->allowlist,
      std::vector<std::string>({url::Origin::Create(child_url).Serialize()}));
}

class ConnectionAllowlistInitialEmptyDocumentTest
    : public ConnectionAllowlistEmbeddedEnforcementTest,
      public testing::WithParamInterface<bool>,
      public WebContentsObserver {
 public:
  void RenderFrameCreated(RenderFrameHost* render_frame_host) override {
    auto* frame = static_cast<RenderFrameHostImpl*>(render_frame_host);
    ASSERT_TRUE(frame->GetParent());
    EXPECT_EQ(frame->GetParent()->required_connection_allowlist(),
              frame->required_connection_allowlist());
    observed_frame_creation_ = true;
  }

 protected:
  bool observed_frame_creation_ = false;
};

IN_PROC_BROWSER_TEST_P(ConnectionAllowlistInitialEmptyDocumentTest,
                       InheritedRequirement) {
  const bool opts_in = GetParam();
  RegisterResponse("/embedder.html",
                   ResponseEntry("<html><body></body></html>", {}));
  RegisterResponse("/child.html",
                   ResponseEntry("<html><body>child</body></html>",
                                 {{"Allow-Connection-Allowlist-From", "*"}}));
  ResponseEntry descendant_response("<html><body>descendant</body></html>", {});
  if (opts_in) {
    descendant_response.headers["Allow-Connection-Allowlist-From"] = "*";
  }
  RegisterResponse("/descendant.html", std::move(descendant_response));
  RegisterResponse("/fetch", ResponseEntry("ok", {}));
  ASSERT_TRUE(embedded_https_test_server().Start());

  const GURL embedder_url =
      embedded_https_test_server().GetURL("a.test", "/embedder.html");
  const GURL child_url =
      embedded_https_test_server().GetURL("a.test", "/child.html");
  const GURL descendant_url =
      embedded_https_test_server().GetURL("a.test", "/descendant.html");
  ASSERT_TRUE(NavigateToURL(shell(), embedder_url));
  ASSERT_TRUE(NavigateFramedDocument("(response-origin)", child_url));
  ASSERT_TRUE(WaitForLoadStop(shell()->web_contents()));

  auto* child = static_cast<RenderFrameHostImpl*>(
      ChildFrameAt(shell()->web_contents()->GetPrimaryMainFrame(), 0));
  ASSERT_TRUE(child);
  ASSERT_TRUE(child->required_connection_allowlist());

  // Do not navigate this iframe: both its initial empty document and its
  // synchronous about:blank commit must inherit the parent's requirement.
  Observe(shell()->web_contents());
  ASSERT_TRUE(ExecJs(child, R"(
    document.body.appendChild(document.createElement('iframe'));
  )"));
  ASSERT_TRUE(WaitForLoadStop(shell()->web_contents()));
  Observe(nullptr);
  EXPECT_TRUE(observed_frame_creation_);
  auto* blank = static_cast<RenderFrameHostImpl*>(ChildFrameAt(child, 0));
  ASSERT_TRUE(blank);
  EXPECT_EQ(child->required_connection_allowlist(),
            blank->required_connection_allowlist());

  URLLoaderMonitor monitor;
  NavigationHandleObserver handle_observer(shell()->web_contents(),
                                           descendant_url);
  TestNavigationManager manager(shell()->web_contents(), descendant_url);
  ASSERT_TRUE(ExecJs(blank, JsReplace(R"(
    const f = document.createElement('iframe');
    f.src = $1;
    document.body.appendChild(f);
  )",
                                      descendant_url)));
  ASSERT_TRUE(manager.WaitForNavigationFinished());
  EXPECT_EQ(opts_in, manager.was_successful());
  EXPECT_EQ(opts_in ? net::OK : net::ERR_BLOCKED_BY_RESPONSE,
            handle_observer.net_error_code());
  const auto request = monitor.GetRequestInfo(descendant_url);
  ASSERT_TRUE(request);
  EXPECT_EQ("(response-origin)",
            request->headers.GetHeader("Sec-Required-Connection-Allowlist"));
  if (!opts_in) {
    return;
  }

  ASSERT_TRUE(WaitForLoadStop(shell()->web_contents()));
  auto* descendant = static_cast<RenderFrameHostImpl*>(ChildFrameAt(blank, 0));
  ASSERT_TRUE(descendant);
  EXPECT_EQ(child->required_connection_allowlist(),
            descendant->required_connection_allowlist());
  const GURL allowed_url =
      embedded_https_test_server().GetURL("a.test", "/fetch");
  const GURL denied_url =
      embedded_https_test_server().GetURL("b.test", "/fetch");
  constexpr char kFetch[] = R"(
    fetch($1).then(() => 'allowed', () => 'blocked');
  )";
  EXPECT_EQ("allowed", EvalJs(descendant, JsReplace(kFetch, allowed_url)));
  EXPECT_EQ("blocked", EvalJs(descendant, JsReplace(kFetch, denied_url)));
}

INSTANTIATE_TEST_SUITE_P(All,
                         ConnectionAllowlistInitialEmptyDocumentTest,
                         testing::Bool());

// A descendant frame whose `connectionallowlist` attribute would loosen the
// inherited requirement (it additionally lists https://extra.test/) has its
// attribute discarded in favor of the stricter inherited requirement. This also
// guards against the bypass where an attribute's unresolved `response-origin`
// token leaves an empty allowlist that would trivially subsume any requirement.
IN_PROC_BROWSER_TEST_F(ConnectionAllowlistEmbeddedEnforcementTest,
                       NeverLoosenInheritedRequirement) {
  RegisterResponse("/embedder.html",
                   ResponseEntry("<html><body></body></html>", {}));
  RegisterResponse("/child.html",
                   ResponseEntry("<html><body>child</body></html>",
                                 {{"Allow-Connection-Allowlist-From", "*"}}));
  RegisterResponse("/grandchild.html",
                   ResponseEntry("<html><body>grandchild</body></html>",
                                 {{"Allow-Connection-Allowlist-From", "*"}}));
  ASSERT_TRUE(embedded_https_test_server().Start());

  GURL embedder_url =
      embedded_https_test_server().GetURL("a.test", "/embedder.html");
  GURL child_url = embedded_https_test_server().GetURL("a.test", "/child.html");
  GURL grandchild_url =
      embedded_https_test_server().GetURL("a.test", "/grandchild.html");
  EXPECT_TRUE(NavigateToURL(shell(), embedder_url));

  // Level 1: requires `(response-origin)` and opts in.
  {
    TestNavigationManager manager(shell()->web_contents(), child_url);
    EXPECT_TRUE(ExecJs(shell()->web_contents(), JsReplace(R"(
        const f = document.createElement('iframe');
        f.setAttribute('connectionallowlist', '(response-origin)');
        f.src = $1;
        document.body.appendChild(f);
      )",
                                                          child_url)));
    ASSERT_TRUE(manager.WaitForNavigationFinished());
    ASSERT_TRUE(manager.was_successful());
  }
  RenderFrameHost* child_rfh =
      ChildFrameAt(shell()->web_contents()->GetPrimaryMainFrame(), 0);
  ASSERT_TRUE(child_rfh);

  // Wait for the child document to finish loading so its <body> exists before
  // creating the nested frame inside it below (the navigation having committed
  // does not guarantee the body has been parsed yet).
  ASSERT_TRUE(WaitForLoadStop(shell()->web_contents()));

  // Level 2: its attribute additionally lists https://extra.test/, which would
  // loosen the inherited requirement. The navigation still commits (it opts
  // in), but the looser attribute is discarded.
  {
    TestNavigationManager manager(shell()->web_contents(), grandchild_url);
    EXPECT_TRUE(ExecJs(child_rfh,
                       JsReplace(R"(
        const f = document.createElement('iframe');
        f.setAttribute('connectionallowlist', $1);
        f.src = $2;
        document.body.appendChild(f);
      )",
                                 R"(("https://extra.test/" response-origin))",
                                 grandchild_url)));
    ASSERT_TRUE(manager.WaitForNavigationFinished());
    ASSERT_TRUE(manager.was_successful());
  }
  RenderFrameHost* grandchild_rfh = ChildFrameAt(child_rfh, 0);
  ASSERT_TRUE(grandchild_rfh);

  // Only the inherited embedder origin is required; https://extra.test/ (from
  // the discarded attribute) is not present.
  auto* grandchild_impl = static_cast<RenderFrameHostImpl*>(grandchild_rfh);
  ASSERT_TRUE(grandchild_impl->required_connection_allowlist().has_value());
  EXPECT_EQ(
      grandchild_impl->required_connection_allowlist()->allowlist,
      std::vector<std::string>({url::Origin::Create(child_url).Serialize()}));
}

// A frame with a local-scheme URL (about:srcdoc, about:blank) inherits its
// origin from its initiator rather than deriving one from its URL. Resolving
// its embedder's `(response-origin)` token against `about:srcdoc` would produce
// an opaque origin, which would then be propagated to the frame's descendants
// as their requirement. The token must resolve to the inherited origin instead.
IN_PROC_BROWSER_TEST_F(ConnectionAllowlistEmbeddedEnforcementTest,
                       ResponseOriginResolvesToInheritedOriginForLocalScheme) {
  RegisterResponse("/embedder.html",
                   ResponseEntry("<html><body></body></html>", {}));
  RegisterResponse("/grandchild.html",
                   ResponseEntry("<html><body>grandchild</body></html>",
                                 {{"Allow-Connection-Allowlist-From", "*"}}));
  ASSERT_TRUE(embedded_https_test_server().Start());

  GURL embedder_url =
      embedded_https_test_server().GetURL("a.test", "/embedder.html");
  GURL grandchild_url =
      embedded_https_test_server().GetURL("a.test", "/grandchild.html");
  EXPECT_TRUE(NavigateToURL(shell(), embedder_url));

  // Level 1: an `about:srcdoc` frame whose embedder requires
  // `(response-origin)`. Local schemes allow blanket enforcement, so the
  // requirement is installed on the frame and cascades to its descendants.
  {
    TestNavigationObserver observer(shell()->web_contents());
    EXPECT_TRUE(ExecJs(shell()->web_contents(), R"(
        const f = document.createElement('iframe');
        f.setAttribute('connectionallowlist', '(response-origin)');
        f.srcdoc = '<html><body>child</body></html>';
        document.body.appendChild(f);
      )"));
    observer.Wait();
    ASSERT_TRUE(observer.last_navigation_succeeded());
    ASSERT_EQ(GURL(url::kAboutSrcdocURL), observer.last_navigation_url());
  }
  RenderFrameHost* child_rfh =
      ChildFrameAt(shell()->web_contents()->GetPrimaryMainFrame(), 0);
  ASSERT_TRUE(child_rfh);

  // The token resolves to the origin the srcdoc frame actually inherits (its
  // embedder's), not an opaque origin derived from "about:srcdoc".
  auto* child_impl = static_cast<RenderFrameHostImpl*>(child_rfh);
  ASSERT_TRUE(child_impl->required_connection_allowlist().has_value());
  EXPECT_EQ(child_impl->required_connection_allowlist()->allowlist,
            std::vector<std::string>(
                {url::Origin::Create(embedder_url).Serialize()}));

  // Wait for the srcdoc document to finish loading so its <body> exists before
  // creating the nested frame inside it below (the navigation having committed
  // does not guarantee the body has been parsed yet).
  ASSERT_TRUE(WaitForLoadStop(shell()->web_contents()));

  // Level 2: a frame created by the srcdoc frame inherits that requirement, so
  // it must see the inherited origin rather than an opaque one.
  {
    TestNavigationManager manager(shell()->web_contents(), grandchild_url);
    EXPECT_TRUE(ExecJs(child_rfh, JsReplace(R"(
        const f = document.createElement('iframe');
        f.src = $1;
        document.body.appendChild(f);
      )",
                                            grandchild_url)));
    ASSERT_TRUE(manager.WaitForNavigationFinished());
    ASSERT_TRUE(manager.was_successful());
  }
  RenderFrameHost* grandchild_rfh = ChildFrameAt(child_rfh, 0);
  ASSERT_TRUE(grandchild_rfh);

  auto* grandchild_impl = static_cast<RenderFrameHostImpl*>(grandchild_rfh);
  ASSERT_TRUE(grandchild_impl->required_connection_allowlist().has_value());
  EXPECT_EQ(grandchild_impl->required_connection_allowlist()->allowlist,
            std::vector<std::string>(
                {url::Origin::Create(embedder_url).Serialize()}));
}

IN_PROC_BROWSER_TEST_F(ConnectionAllowlistTest, SandboxedIframeOpaqueOrigin) {
  ASSERT_TRUE(embedded_https_test_server().Start());

  GURL main_url = embedded_https_test_server().GetURL("a.test", "/main.html");
  GURL iframe_url =
      embedded_https_test_server().GetURL("a.test", "/iframe.html");
  GURL allowed_url = embedded_https_test_server().GetURL("a.test", "/allow.js");
  GURL denied_url = embedded_https_test_server().GetURL("b.test", "/deny.js");

  RegisterResponse(
      "/main.html",
      ResponseEntry(
          JsReplace("<html><body>"
                    "<iframe id='test_iframe' sandbox='allow-scripts' "
                    "src=$1></iframe></body></html>",
                    iframe_url),
          {}));

  RegisterResponse(
      "/iframe.html",
      ResponseEntry("<html><body>Hello from iframe</body></html>",
                    {{"Connection-Allowlist", "(response-origin)"}}));
  RegisterResponse("/allow.js",
                   ResponseEntry("console.log('allow');",
                                 {{"Access-Control-Allow-Origin", "*"}}));
  RegisterResponse("/deny.js",
                   ResponseEntry("console.log('deny');",
                                 {{"Access-Control-Allow-Origin", "*"}}));

  URLLoaderMonitor monitor;

  EXPECT_TRUE(NavigateToURL(shell(), main_url));

  RenderFrameHost* main_frame = shell()->web_contents()->GetPrimaryMainFrame();
  RenderFrameHost* iframe = ChildFrameAt(main_frame, 0);
  ASSERT_TRUE(iframe);
  EXPECT_TRUE(iframe->GetLastCommittedOrigin().opaque());

  // Run fetch from the iframe.
  EXPECT_EQ("blocked", EvalJs(iframe, content::JsReplace(R"(
      fetch($1, {mode: 'no-cors'}).then(() => 'allowed').catch(() => 'blocked');
    )",
                                                         denied_url)));

  EXPECT_EQ("allowed", EvalJs(iframe, content::JsReplace(R"(
      fetch($1, {mode: 'no-cors'}).then(() => 'allowed').catch(() => 'blocked');
    )",
                                                         allowed_url)));

  monitor.WaitForUrls({allowed_url, denied_url});
  EXPECT_EQ(monitor.WaitForRequestCompletion(denied_url).error_code,
            net::ERR_NETWORK_ACCESS_REVOKED);
  EXPECT_EQ(monitor.WaitForRequestCompletion(allowed_url).error_code, net::OK);
}

// Each embedded enforcement outcome is recorded against the embedder via a
// UseCounter, so that origin trial usage can be monitored.
IN_PROC_BROWSER_TEST_F(ConnectionAllowlistEmbeddedEnforcementTest,
                       UseCounterOptIn) {
  RegisterResponse("/embedder.html",
                   ResponseEntry("<html><body></body></html>", {}));
  RegisterResponse("/child.html",
                   ResponseEntry("<html><body>child</body></html>",
                                 {{"Allow-Connection-Allowlist-From", "*"}}));
  ASSERT_TRUE(embedded_https_test_server().Start());

  GURL embedder_url =
      embedded_https_test_server().GetURL("a.test", "/embedder.html");
  GURL child_url = embedded_https_test_server().GetURL("a.test", "/child.html");
  EXPECT_TRUE(NavigateToURL(shell(), embedder_url));

  RenderFrameHost* embedder = shell()->web_contents()->GetPrimaryMainFrame();
  // Unrelated features may also be counted during the navigation.
  EXPECT_CALL(*content_browser_client_,
              LogWebFeatureForCurrentPage(testing::_, testing::_))
      .Times(testing::AnyNumber());
  EXPECT_CALL(
      *content_browser_client_,
      LogWebFeatureForCurrentPage(
          embedder,
          blink::mojom::WebFeature::kConnectionAllowlistEmbeddedEnforcement));
  EXPECT_CALL(
      *content_browser_client_,
      LogWebFeatureForCurrentPage(
          embedder, blink::mojom::WebFeature::
                        kConnectionAllowlistEmbeddedEnforcementAllowedByOptIn));

  EXPECT_TRUE(NavigateFramedDocument("(response-origin)", child_url));
}

IN_PROC_BROWSER_TEST_F(ConnectionAllowlistEmbeddedEnforcementTest,
                       UseCounterDeliveredAllowlist) {
  RegisterResponse("/embedder.html",
                   ResponseEntry("<html><body></body></html>", {}));
  RegisterResponse(
      "/child.html",
      ResponseEntry("<html><body>child</body></html>",
                    {{"Connection-Allowlist", "(response-origin)"}}));
  ASSERT_TRUE(embedded_https_test_server().Start());

  GURL embedder_url =
      embedded_https_test_server().GetURL("a.test", "/embedder.html");
  GURL child_url = embedded_https_test_server().GetURL("a.test", "/child.html");
  EXPECT_TRUE(NavigateToURL(shell(), embedder_url));

  RenderFrameHost* embedder = shell()->web_contents()->GetPrimaryMainFrame();
  // Unrelated features may also be counted during the navigation.
  EXPECT_CALL(*content_browser_client_,
              LogWebFeatureForCurrentPage(testing::_, testing::_))
      .Times(testing::AnyNumber());
  EXPECT_CALL(
      *content_browser_client_,
      LogWebFeatureForCurrentPage(
          embedder,
          blink::mojom::WebFeature::kConnectionAllowlistEmbeddedEnforcement));
  EXPECT_CALL(
      *content_browser_client_,
      LogWebFeatureForCurrentPage(
          embedder,
          blink::mojom::WebFeature::
              kConnectionAllowlistEmbeddedEnforcementAllowedByDeliveredAllowlist));

  EXPECT_TRUE(NavigateFramedDocument("(response-origin)", child_url));
}

IN_PROC_BROWSER_TEST_F(ConnectionAllowlistEmbeddedEnforcementTest,
                       UseCounterBlocked) {
  RegisterResponse("/embedder.html",
                   ResponseEntry("<html><body></body></html>", {}));
  RegisterResponse("/child.html",
                   ResponseEntry("<html><body>child</body></html>", {}));
  ASSERT_TRUE(embedded_https_test_server().Start());

  GURL embedder_url =
      embedded_https_test_server().GetURL("a.test", "/embedder.html");
  GURL child_url = embedded_https_test_server().GetURL("a.test", "/child.html");
  EXPECT_TRUE(NavigateToURL(shell(), embedder_url));

  RenderFrameHost* embedder = shell()->web_contents()->GetPrimaryMainFrame();
  // The blocked frame commits an error page, which counts unrelated features.
  EXPECT_CALL(*content_browser_client_,
              LogWebFeatureForCurrentPage(testing::_, testing::_))
      .Times(testing::AnyNumber());
  EXPECT_CALL(
      *content_browser_client_,
      LogWebFeatureForCurrentPage(
          embedder,
          blink::mojom::WebFeature::kConnectionAllowlistEmbeddedEnforcement));
  EXPECT_CALL(
      *content_browser_client_,
      LogWebFeatureForCurrentPage(
          embedder, blink::mojom::WebFeature::
                        kConnectionAllowlistEmbeddedEnforcementBlocked));

  EXPECT_FALSE(NavigateFramedDocument("(response-origin)", child_url));
}

// A frame with no embedder requirement records no embedded enforcement
// UseCounter.
IN_PROC_BROWSER_TEST_F(ConnectionAllowlistEmbeddedEnforcementTest,
                       UseCounterNotRecordedWithoutRequirement) {
  RegisterResponse("/embedder.html",
                   ResponseEntry("<html><body></body></html>", {}));
  RegisterResponse("/child.html",
                   ResponseEntry("<html><body>child</body></html>", {}));
  ASSERT_TRUE(embedded_https_test_server().Start());

  GURL embedder_url =
      embedded_https_test_server().GetURL("a.test", "/embedder.html");
  GURL child_url = embedded_https_test_server().GetURL("a.test", "/child.html");
  EXPECT_TRUE(NavigateToURL(shell(), embedder_url));

  // Unrelated features may also be counted during the navigation.
  EXPECT_CALL(*content_browser_client_,
              LogWebFeatureForCurrentPage(testing::_, testing::_))
      .Times(testing::AnyNumber());
  EXPECT_CALL(
      *content_browser_client_,
      LogWebFeatureForCurrentPage(
          testing::_,
          blink::mojom::WebFeature::kConnectionAllowlistEmbeddedEnforcement))
      .Times(0);

  TestNavigationManager manager(shell()->web_contents(), child_url);
  EXPECT_TRUE(ExecJs(shell()->web_contents(), JsReplace(R"(
        const f = document.createElement('iframe');
        f.src = $1;
        document.body.appendChild(f);
      )",
                                                        child_url)));
  EXPECT_TRUE(manager.WaitForNavigationFinished());
  EXPECT_TRUE(manager.was_successful());
}

#if BUILDFLAG(ENABLE_REPORTING)
class TestReportingApiObserver : public network::mojom::ReportingApiObserver {
 public:
  explicit TestReportingApiObserver(
      network::mojom::NetworkContext* network_context) {
    mojo::PendingRemote<network::mojom::ReportingApiObserver> remote;
    receiver_.Bind(remote.InitWithNewPipeAndPassReceiver());
    network_context->AddReportingApiObserver(std::move(remote));
  }

  ~TestReportingApiObserver() override = default;

  void OnReportAdded(const net::ReportingReport& report) override {
    if (report.type == "connection-allowlist") {
      report_bodies_.push_back(report.body.Clone());
    }
  }

  void OnReportUpdated(const net::ReportingReport& report) override {}

  void OnEndpointsUpdatedForOrigin(
      const std::vector<net::ReportingEndpoint>& endpoints) override {}

  const std::vector<base::DictValue>& report_bodies() const {
    return report_bodies_;
  }

 private:
  std::vector<base::DictValue> report_bodies_;
  mojo::Receiver<network::mojom::ReportingApiObserver> receiver_{this};
};

IN_PROC_BROWSER_TEST_F(ConnectionAllowlistTest,
                       HistoryNavigationDoesNotQueueReport) {
  AlwaysPreconnectContentBrowserClient client;

  RegisterResponse("/first_page.html?query=sample_data",
                   ResponseEntry("<html><body>First page</body></html>", {}));
  RegisterResponse(
      kSameOriginAllowlistedPage,
      ResponseEntry(
          R"(<html><body><iframe id="sub" sandbox="allow-scripts"></iframe></body></html>)",
          {{"Connection-Allowlist", "(response-origin); report-to=default"},
           {"Connection-Allowlist-Report-Only",
            "(response-origin); report-to=default"}}));
  RegisterResponse("/other_page.html",
                   ResponseEntry("<html><body>Other page</body></html>", {}));

  auto server_handle = embedded_https_test_server().StartAndReturnHandle();
  ASSERT_TRUE(server_handle);

  auto* network_context = shell()
                              ->web_contents()
                              ->GetBrowserContext()
                              ->GetDefaultStoragePartition()
                              ->GetNetworkContext();
  TestReportingApiObserver reporting_observer(network_context);

  // 1. Navigate to b.test with a query parameter.
  GURL first_url = embedded_https_test_server().GetURL(
      "b.test", "/first_page.html?query=sample_data");
  ASSERT_TRUE(NavigateToURL(shell(), first_url));
  RenderFrameHostImpl* rfh_b = static_cast<RenderFrameHostImpl*>(
      shell()->web_contents()->GetPrimaryMainFrame());
  RenderFrameDeletedObserver delete_observer_rfh_b(rfh_b);

  // 2. Navigate to a.test with enforced and report-only Connection-Allowlist.
  GURL allowlist_url =
      embedded_https_test_server().GetURL("a.test", kSameOriginAllowlistedPage);
  ASSERT_TRUE(NavigateToURL(shell(), allowlist_url));

  // Flush the BackForwardCache so history navigations are not served from it.
  shell()->web_contents()->GetController().GetBackForwardCache().Flush();
  delete_observer_rfh_b.WaitUntilDeleted();

  // 3. Attempt a history traversal from a sandboxed iframe without
  // allow-top-navigation. The traversal is discarded, and preconnect checking
  // must not queue any Connection-Allowlist report.
  RenderFrameHost* sandboxed_subframe =
      ChildFrameAt(shell()->web_contents()->GetPrimaryMainFrame(), 0);
  ASSERT_TRUE(sandboxed_subframe);
  EXPECT_TRUE(ExecJs(sandboxed_subframe, "history.go(-1);"));
  EXPECT_EQ(allowlist_url, shell()->web_contents()->GetLastCommittedURL());

  // 4. Attempt a history.back() navigation from the main frame. It should be
  // blocked by the enforced Connection-Allowlist, and must not queue any
  // violation report disclosing the previous history entry's URL.
  TestNavigationObserver history_observer(shell()->web_contents());
  EXPECT_TRUE(ExecJs(shell()->web_contents(), "history.back();"));
  history_observer.Wait();
  EXPECT_FALSE(history_observer.last_navigation_succeeded());
  ASSERT_TRUE(shell()->web_contents()->GetController().GetLastCommittedEntry());
  EXPECT_EQ(PAGE_TYPE_ERROR, shell()
                                 ->web_contents()
                                 ->GetController()
                                 .GetLastCommittedEntry()
                                 ->GetPageType());

  // 5. Navigate back to `allowlist_url` and perform a normal renderer-initiated
  // iframe navigation to a disallowed URL to confirm that reporting is active
  // (and not duplicated by preconnect checks) and synchronize on delivery.
  ASSERT_TRUE(NavigateToURL(shell(), allowlist_url));
  GURL disallowed_url =
      embedded_https_test_server().GetURL("c.test", "/other_page.html");
  EXPECT_TRUE(ExecJs(shell()->web_contents(), JsReplace(R"(
        const frame = document.createElement('iframe');
        frame.src = $1;
        document.body.appendChild(frame);
      )",
                                                        disallowed_url)));
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return reporting_observer.report_bodies().size() >= 2u; }));

  // Only the reports for `disallowed_url` (1 report-only + 1 enforce) should
  // have been queued; `first_url` from session history must never be reported.
  EXPECT_EQ(reporting_observer.report_bodies().size(), 2u);
  for (const auto& body : reporting_observer.report_bodies()) {
    const std::string* connection = body.FindString("connection");
    ASSERT_TRUE(connection);
    EXPECT_EQ(*connection, disallowed_url.spec());
    EXPECT_NE(*connection, first_url.spec());
  }
}

IN_PROC_BROWSER_TEST_F(ConnectionAllowlistTest,
                       HistoryNavigationReportOnlyDoesNotQueueReport) {
  AlwaysPreconnectContentBrowserClient client;

  RegisterResponse("/first_page.html?query=sample_data",
                   ResponseEntry("<html><body>First page</body></html>", {}));
  RegisterResponse("/report_only_page.html",
                   ResponseEntry("<html><body>Report only</body></html>",
                                 {{"Connection-Allowlist-Report-Only",
                                   "(response-origin); report-to=default"}}));
  RegisterResponse("/other_page.html",
                   ResponseEntry("<html><body>Other page</body></html>", {}));

  auto server_handle = embedded_https_test_server().StartAndReturnHandle();
  ASSERT_TRUE(server_handle);

  auto* network_context = shell()
                              ->web_contents()
                              ->GetBrowserContext()
                              ->GetDefaultStoragePartition()
                              ->GetNetworkContext();
  TestReportingApiObserver reporting_observer(network_context);

  // 1. Navigate to b.test with a query parameter.
  GURL first_url = embedded_https_test_server().GetURL(
      "b.test", "/first_page.html?query=sample_data");
  ASSERT_TRUE(NavigateToURL(shell(), first_url));
  RenderFrameHostImpl* rfh_b = static_cast<RenderFrameHostImpl*>(
      shell()->web_contents()->GetPrimaryMainFrame());
  RenderFrameDeletedObserver delete_observer_rfh_b(rfh_b);

  // 2. Navigate to a.test with Connection-Allowlist-Report-Only.
  GURL report_only_url =
      embedded_https_test_server().GetURL("a.test", "/report_only_page.html");
  ASSERT_TRUE(NavigateToURL(shell(), report_only_url));

  // Flush the BackForwardCache so history.back() performs a network load.
  shell()->web_contents()->GetController().GetBackForwardCache().Flush();
  delete_observer_rfh_b.WaitUntilDeleted();

  // 3. Navigate back via history.back(). The navigation should succeed and
  // must not queue a report-only violation report for `first_url`.
  TestNavigationObserver history_observer(shell()->web_contents());
  EXPECT_TRUE(ExecJs(shell()->web_contents(), "history.back();"));
  history_observer.Wait();
  EXPECT_TRUE(history_observer.last_navigation_succeeded());
  EXPECT_EQ(first_url, shell()->web_contents()->GetLastCommittedURL());

  // 4. Navigate to `report_only_url` and trigger a normal cross-origin iframe
  // navigation to verify report-only reporting is active and synchronize.
  ASSERT_TRUE(NavigateToURL(shell(), report_only_url));
  GURL other_url =
      embedded_https_test_server().GetURL("c.test", "/other_page.html");
  EXPECT_TRUE(ExecJs(shell()->web_contents(), JsReplace(R"(
        const frame = document.createElement('iframe');
        frame.src = $1;
        document.body.appendChild(frame);
      )",
                                                        other_url)));
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !reporting_observer.report_bodies().empty(); }));

  EXPECT_EQ(reporting_observer.report_bodies().size(), 1u);
  const std::string* connection =
      reporting_observer.report_bodies()[0].FindString("connection");
  ASSERT_TRUE(connection);
  EXPECT_EQ(*connection, other_url.spec());
  EXPECT_NE(*connection, first_url.spec());
}

// Same as above, but the session history entry's URL redirects when it is
// loaded again, exercising the redirect check in
// NavigationRequest::OnRequestRedirected().
IN_PROC_BROWSER_TEST_F(ConnectionAllowlistTest,
                       HistoryRedirectNavigationReportOnlyDoesNotQueueReport) {
  net::test_server::ControllableHttpResponse redirect_response(
      &embedded_https_test_server(), "/redirect_page.html?query=sample_data");

  RegisterResponse("/first_page.html",
                   ResponseEntry("<html><body>First page</body></html>", {}));
  RegisterResponse("/final_page.html?query=sample_data",
                   ResponseEntry("<html><body>Final page</body></html>", {}));
  RegisterResponse("/report_only_page.html",
                   ResponseEntry("<html><body>Report only</body></html>",
                                 {{"Connection-Allowlist-Report-Only",
                                   "(response-origin); report-to=default"}}));
  RegisterResponse("/other_page.html",
                   ResponseEntry("<html><body>Other page</body></html>", {}));

  auto server_handle = embedded_https_test_server().StartAndReturnHandle();
  ASSERT_TRUE(server_handle);

  auto* network_context = shell()
                              ->web_contents()
                              ->GetBrowserContext()
                              ->GetDefaultStoragePartition()
                              ->GetNetworkContext();
  TestReportingApiObserver reporting_observer(network_context);

  // 1. Navigate to b.test and replace the session history entry's URL with one
  // that redirects when loaded.
  GURL first_url =
      embedded_https_test_server().GetURL("b.test", "/first_page.html");
  GURL redirecting_url = embedded_https_test_server().GetURL(
      "b.test", "/redirect_page.html?query=sample_data");
  GURL final_url = embedded_https_test_server().GetURL(
      "b.test", "/final_page.html?query=sample_data");
  ASSERT_TRUE(NavigateToURL(shell(), first_url));
  EXPECT_TRUE(
      ExecJs(shell()->web_contents(),
             JsReplace("history.replaceState({}, '', $1);", redirecting_url)));
  EXPECT_EQ(redirecting_url, shell()->web_contents()->GetLastCommittedURL());
  RenderFrameHostImpl* rfh_b = static_cast<RenderFrameHostImpl*>(
      shell()->web_contents()->GetPrimaryMainFrame());
  RenderFrameDeletedObserver delete_observer_rfh_b(rfh_b);

  // 2. Navigate to a.test with Connection-Allowlist-Report-Only.
  GURL report_only_url =
      embedded_https_test_server().GetURL("a.test", "/report_only_page.html");
  ASSERT_TRUE(NavigateToURL(shell(), report_only_url));

  // Flush the BackForwardCache so history.back() performs a network load.
  shell()->web_contents()->GetController().GetBackForwardCache().Flush();
  delete_observer_rfh_b.WaitUntilDeleted();

  // 3. Navigate back via history.back(). The history entry's URL redirects to
  // `final_url`. The navigation should succeed and must not queue a report-only
  // violation report for either URL.
  TestNavigationObserver history_observer(shell()->web_contents());
  EXPECT_TRUE(ExecJs(shell()->web_contents(), "history.back();"));
  redirect_response.WaitForRequest();
  redirect_response.Send(
      "HTTP/1.1 302 Found\r\n"
      "Location: " +
      final_url.spec() + "\r\n\r\n");
  redirect_response.Done();
  history_observer.Wait();
  EXPECT_TRUE(history_observer.last_navigation_succeeded());
  EXPECT_EQ(final_url, shell()->web_contents()->GetLastCommittedURL());

  // 4. Navigate to `report_only_url` and trigger a normal cross-origin iframe
  // navigation to verify report-only reporting is active and synchronize.
  ASSERT_TRUE(NavigateToURL(shell(), report_only_url));
  GURL other_url =
      embedded_https_test_server().GetURL("c.test", "/other_page.html");
  EXPECT_TRUE(ExecJs(shell()->web_contents(), JsReplace(R"(
        const frame = document.createElement('iframe');
        frame.src = $1;
        document.body.appendChild(frame);
      )",
                                                        other_url)));
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !reporting_observer.report_bodies().empty(); }));

  EXPECT_EQ(reporting_observer.report_bodies().size(), 1u);
  const std::string* connection =
      reporting_observer.report_bodies()[0].FindString("connection");
  ASSERT_TRUE(connection);
  EXPECT_EQ(*connection, other_url.spec());
}
#endif  // BUILDFLAG(ENABLE_REPORTING)

class ResponseTestThrottle : public NavigationThrottle {
 public:
  ResponseTestThrottle(NavigationThrottleRegistry& registry,
                       const GURL& target_url,
                       ThrottleAction action,
                       base::OnceCallback<void(const base::UnguessableToken&)>
                           on_will_process_response)
      : NavigationThrottle(registry),
        target_url_(target_url),
        action_(action),
        on_will_process_response_(std::move(on_will_process_response)) {}
  ~ResponseTestThrottle() override = default;

  ThrottleCheckResult WillProcessResponse() override {
    if (navigation_handle()->GetURL() != target_url_) {
      return PROCEED;
    }
    if (on_will_process_response_) {
      std::move(on_will_process_response_)
          .Run(NavigationRequest::From(navigation_handle())
                   ->network_restrictions_id());
    }
    return action_;
  }

  const char* GetNameForLogging() override { return "ResponseTestThrottle"; }

 private:
  const GURL target_url_;
  const ThrottleAction action_;
  base::OnceCallback<void(const base::UnguessableToken&)>
      on_will_process_response_;
};

int FetchWithNetworkRestrictionsId(
    StoragePartitionImpl* storage_partition,
    const base::UnguessableToken& network_restrictions_id,
    const GURL& url) {
  storage_partition->FlushNetworkInterfaceForTesting();

  auto params = network::mojom::URLLoaderFactoryParams::New();
  params->process_id = network::OriginatingProcessId::browser();
  params->is_orb_enabled = false;
  params->network_restrictions_id = network_restrictions_id;
  params->isolation_info = net::IsolationInfo::CreateTransient(std::nullopt);

  mojo::Remote<network::mojom::URLLoaderFactory> factory;
  storage_partition->GetNetworkContext()->CreateURLLoaderFactory(
      factory.BindNewPipeAndPassReceiver(), std::move(params));

  auto request = std::make_unique<network::ResourceRequest>();
  request->url = url;

  SimpleURLLoaderTestHelper loader_helper;
  std::unique_ptr<network::SimpleURLLoader> loader =
      network::SimpleURLLoader::Create(std::move(request),
                                       TRAFFIC_ANNOTATION_FOR_TESTS);
  loader->DownloadToStringOfUnboundedSizeUntilCrashAndDie(
      factory.get(), loader_helper.GetCallback());
  loader_helper.WaitForCallback();
  return loader->NetError();
}

void WaitUntilNetworkRestrictionsCount(StoragePartitionImpl* storage_partition,
                                       size_t expected_count) {
  ASSERT_TRUE(base::test::RunUntil([&] {
    return storage_partition->GetNetworkRestrictionsCountForTesting() ==
           expected_count;
  }));
}

// Regression test: navigations that register a `network_restrictions_id` and
// then either (a) are aborted before commit or (b) fail in
// `WillProcessResponse` and commit an error page must clear the registered
// restrictions from both `StoragePartitionImpl` and `NetworkContext`, and
// commit the error page with the NoOp `network_restrictions_id`.
IN_PROC_BROWSER_TEST_F(ConnectionAllowlistTest,
                       AbortedNavigationBeforeCommitClearsNetworkRestrictions) {
  RegisterResponse("/unrestricted.html",
                   ResponseEntry("<html><body>Unrestricted</body></html>", {}));
  RegisterResponse(
      kSameOriginAllowlistedPage,
      ResponseEntry("<html><body>Restricted</body></html>",
                    {{"Connection-Allowlist", "(response-origin)"}}));
  RegisterResponse("/resource.txt",
                   ResponseEntry("ok", {{"Access-Control-Allow-Origin", "*"}}));
  ASSERT_TRUE(embedded_https_test_server().Start());

  GURL unrestricted_url =
      embedded_https_test_server().GetURL("a.test", "/unrestricted.html");
  GURL restricted_url =
      embedded_https_test_server().GetURL("a.test", kSameOriginAllowlistedPage);
  GURL cross_origin_resource_url =
      embedded_https_test_server().GetURL("b.test", "/resource.txt");

  ASSERT_TRUE(NavigateToURL(shell(), unrestricted_url));

  auto* storage_partition =
      static_cast<StoragePartitionImpl*>(shell()
                                             ->web_contents()
                                             ->GetBrowserContext()
                                             ->GetDefaultStoragePartition());
  storage_partition->SetClearNetworkRestrictionsParamsForTesting(
      base::TimeDelta(), base::DoNothing());
  EXPECT_EQ(0u, storage_partition->GetNetworkRestrictionsCountForTesting());

  // (a) Cancel/stop the navigation while deferred at `WillProcessResponse`,
  // exercising `!HasCommitted()` in `~NavigationRequest()`.
  {
    base::UnguessableToken aborted_id;
    bool was_registered_at_response = false;
    base::RunLoop response_loop;

    TestNavigationThrottleInserter throttle_inserter(
        shell()->web_contents(),
        base::BindLambdaForTesting([&](NavigationThrottleRegistry& registry) {
          registry.AddThrottle(std::make_unique<ResponseTestThrottle>(
              registry, restricted_url, NavigationThrottle::DEFER,
              base::BindLambdaForTesting([&](const base::UnguessableToken& id) {
                aborted_id = id;
                was_registered_at_response =
                    storage_partition->HasNetworkRestrictions(id);
                response_loop.Quit();
              })));
        }));

    shell()->LoadURL(restricted_url);
    response_loop.Run();

    ASSERT_FALSE(aborted_id.is_empty());
    EXPECT_TRUE(was_registered_at_response);
    EXPECT_TRUE(storage_partition->HasNetworkRestrictions(aborted_id));
    EXPECT_EQ(1u, storage_partition->GetNetworkRestrictionsCountForTesting());
    EXPECT_EQ(net::ERR_NETWORK_ACCESS_REVOKED,
              FetchWithNetworkRestrictionsId(storage_partition, aborted_id,
                                             cross_origin_resource_url));

    shell()->Stop();
    WaitUntilNetworkRestrictionsCount(storage_partition, 0u);

    EXPECT_FALSE(storage_partition->HasNetworkRestrictions(aborted_id));
    EXPECT_EQ(0u, storage_partition->GetNetworkRestrictionsCountForTesting());
    EXPECT_EQ(net::OK,
              FetchWithNetworkRestrictionsId(storage_partition, aborted_id,
                                             cross_origin_resource_url));
  }

  // (b) Return `NavigationThrottle::BLOCK_RESPONSE` in `WillProcessResponse` so
  // an error page commits via `OnRequestFailedInternal`.
  {
    base::UnguessableToken blocked_id;
    bool was_registered_at_response = false;

    TestNavigationThrottleInserter throttle_inserter(
        shell()->web_contents(),
        base::BindLambdaForTesting([&](NavigationThrottleRegistry& registry) {
          registry.AddThrottle(std::make_unique<ResponseTestThrottle>(
              registry, restricted_url, NavigationThrottle::BLOCK_RESPONSE,
              base::BindLambdaForTesting([&](const base::UnguessableToken& id) {
                blocked_id = id;
                was_registered_at_response =
                    storage_partition->HasNetworkRestrictions(id);
              })));
        }));

    EXPECT_FALSE(NavigateToURL(shell(), restricted_url));
    ASSERT_TRUE(
        shell()->web_contents()->GetController().GetLastCommittedEntry());
    EXPECT_EQ(PAGE_TYPE_ERROR, shell()
                                   ->web_contents()
                                   ->GetController()
                                   .GetLastCommittedEntry()
                                   ->GetPageType());
    EXPECT_EQ(network::GetNoOpNetworkRestrictionsId(),
              shell()
                  ->web_contents()
                  ->GetPrimaryMainFrame()
                  ->GetNetworkRestrictionsID());

    WaitUntilNetworkRestrictionsCount(storage_partition, 0u);

    ASSERT_FALSE(blocked_id.is_empty());
    ASSERT_NE(blocked_id, network::GetNoOpNetworkRestrictionsId());
    EXPECT_TRUE(was_registered_at_response);
    EXPECT_FALSE(storage_partition->HasNetworkRestrictions(blocked_id));
    EXPECT_EQ(0u, storage_partition->GetNetworkRestrictionsCountForTesting());
    EXPECT_EQ(net::OK,
              FetchWithNetworkRestrictionsId(storage_partition, blocked_id,
                                             cross_origin_resource_url));
  }
}

// Regression test:
// 1. An identical Service Worker update check (`reg.update()` -> `kIdentical`)
//    must not register or leak a candidate `network_restrictions_id`.
// 2. Stopping and restarting an in-memory `ServiceWorkerVersion` preserves its
//    single `network_restrictions_id_` registration, and stopping the worker
//    once no live `ServiceWorkerRegistration` / `ServiceWorkerVersion`
//    references remain clears its `network_restrictions_id_`.
IN_PROC_BROWSER_TEST_F(
    ConnectionAllowlistTest,
    ServiceWorkerStopAndIdenticalUpdateCheckClearNetworkRestrictions) {
  RegisterResponse("/imported.js",
                   ResponseEntry("// imported script\n",
                                 {{"Content-Type", "text/javascript"},
                                  {"Connection-Allowlist", "()"}}));
  RegisterResponse(
      "/sw.js",
      ResponseEntry(
          "importScripts('/imported.js');\n"
          "self.addEventListener('install', e => self.skipWaiting());\n"
          "self.addEventListener('activate', e => "
          "e.waitUntil(self.clients.claim()));\n"
          "self.addEventListener('fetch', event => {\n"
          "  if (event.request.url.includes('/sw-fetch-resource')) {\n"
          "    event.respondWith(fetch(event.request));\n"
          "  }\n"
          "});\n",
          {{"Content-Type", "text/javascript"},
           {"Connection-Allowlist", "(response-origin)"}}));
  RegisterResponse("/page.html",
                   ResponseEntry("<html><body>Unrestricted</body></html>", {}));
  RegisterResponse("/sw-fetch-resource", ResponseEntry("ok", {}));
  ASSERT_TRUE(embedded_https_test_server().Start());

  GURL page_a_url = embedded_https_test_server().GetURL("a.test", "/page.html");
  GURL page_b_url = embedded_https_test_server().GetURL("b.test", "/page.html");
  GURL scope_url = embedded_https_test_server().GetURL("a.test", "/");
  GURL same_origin_resource_url =
      embedded_https_test_server().GetURL("a.test", "/sw-fetch-resource");
  GURL cross_origin_resource_url =
      embedded_https_test_server().GetURL("b.test", "/sw-fetch-resource");

  auto* storage_partition =
      static_cast<StoragePartitionImpl*>(shell()
                                             ->web_contents()
                                             ->GetBrowserContext()
                                             ->GetDefaultStoragePartition());
  storage_partition->SetClearNetworkRestrictionsParamsForTesting(
      base::TimeDelta(), base::DoNothing());

  URLLoaderMonitor monitor;
  ASSERT_TRUE(NavigateToURL(shell(), page_a_url));
  EXPECT_EQ(0u, storage_partition->GetNetworkRestrictionsCountForTesting());

  // Register and activate `/sw.js` with `{updateViaCache: 'none'}`.
  EXPECT_EQ(true, EvalJs(shell()->web_contents()->GetPrimaryMainFrame(),
                         R"(
            (async () => {
              const reg = await navigator.serviceWorker.register(
                  '/sw.js', {updateViaCache: 'none'});
              await new Promise(resolve => {
                const worker = reg.installing || reg.waiting || reg.active;
                if (worker.state === 'activated') {
                  resolve();
                } else {
                  worker.addEventListener('statechange', () => {
                    if (worker.state === 'activated') {
                      resolve();
                    }
                  });
                }
              });
              window.swReg = reg;
              return !!navigator.serviceWorker.controller;
            })();
          )"));

  EXPECT_EQ(1u, storage_partition->GetNetworkRestrictionsCountForTesting());

  // Verify same-origin subresource fetch from SW succeeds while cross-origin
  // fetch from SW fails with `ERR_NETWORK_ACCESS_REVOKED`.
  EXPECT_EQ("ok", EvalJs(shell()->web_contents()->GetPrimaryMainFrame(),
                         JsReplace("fetch($1).then(r => r.text())",
                                   same_origin_resource_url)));
  EXPECT_EQ("blocked", EvalJs(shell()->web_contents()->GetPrimaryMainFrame(),
                              JsReplace(R"(
            fetch($1).then(() => 'allowed').catch(() => 'blocked');
          )",
                                        cross_origin_resource_url)));
  EXPECT_EQ(
      net::ERR_NETWORK_ACCESS_REVOKED,
      monitor.WaitForRequestCompletion(cross_origin_resource_url).error_code);

  // Trigger `reg.update()` with unchanged scripts (`kIdentical`).
  // `ServiceWorkerRegisterJob` (`UPDATE_JOB`) temporarily registers a
  // `creator_network_restrictions_id_` cloned from the incumbent worker's
  // policies and clears it via `ClearNetworkRestrictionsAfterDelay` in
  // `~ServiceWorkerRegisterJob()`, so wait for the posted zero-delay clear task
  // before checking.
  EXPECT_TRUE(ExecJs(shell()->web_contents()->GetPrimaryMainFrame(),
                     R"(
            (async () => {
              await window.swReg.update();
              delete window.swReg;
            })();
          )"));
  WaitUntilNetworkRestrictionsCount(storage_partition, 1u);
  EXPECT_EQ(1u, storage_partition->GetNetworkRestrictionsCountForTesting());
  EXPECT_EQ("ok", EvalJs(shell()->web_contents()->GetPrimaryMainFrame(),
                         JsReplace("fetch($1).then(r => r.text())",
                                   same_origin_resource_url)));

  scoped_refptr<ServiceWorkerContextWrapper> wrapper =
      static_cast<ServiceWorkerContextWrapper*>(
          storage_partition->GetServiceWorkerContext());

  // Stopping and restarting the Service Worker while `page_a_url` still holds
  // the registration alive in memory preserves its single network restrictions
  // entry without leaking or duplicating IDs.
  {
    base::RunLoop stop_loop;
    wrapper->StopAllServiceWorkers(stop_loop.QuitClosure());
    stop_loop.Run();
  }
  EXPECT_EQ(1u, storage_partition->GetNetworkRestrictionsCountForTesting());

  {
    base::RunLoop start_loop;
    wrapper->StartActiveServiceWorker(
        scope_url,
        blink::StorageKey::CreateFirstParty(url::Origin::Create(scope_url)),
        base::BindOnce(
            [](base::OnceClosure quit, blink::ServiceWorkerStatusCode status) {
              EXPECT_EQ(blink::ServiceWorkerStatusCode::kOk, status);
              std::move(quit).Run();
            },
            start_loop.QuitClosure()));
    start_loop.Run();
  }
  EXPECT_EQ(1u, storage_partition->GetNetworkRestrictionsCountForTesting());
  EXPECT_EQ("ok", EvalJs(shell()->web_contents()->GetPrimaryMainFrame(),
                         JsReplace("fetch($1).then(r => r.text())",
                                   same_origin_resource_url)));

  // Navigate away to cross-origin `b.test`, flush BFCache so `a.test` client is
  // destroyed, and stop service workers so no live `ServiceWorkerRegistration`
  // or `ServiceWorkerVersion` references remain.
  ASSERT_EQ(1u, storage_partition->GetNetworkRestrictionsCountForTesting());
  RenderFrameDeletedObserver rfh_a_deleted(
      shell()->web_contents()->GetPrimaryMainFrame());
  ASSERT_TRUE(NavigateToURL(shell(), page_b_url));
  shell()->web_contents()->GetController().GetBackForwardCache().Flush();
  rfh_a_deleted.WaitUntilDeleted();

  {
    base::RunLoop stop_loop;
    wrapper->StopAllServiceWorkers(stop_loop.QuitClosure());
    stop_loop.Run();
  }

  WaitUntilNetworkRestrictionsCount(storage_partition, 0u);
  EXPECT_EQ(0u, storage_partition->GetNetworkRestrictionsCountForTesting());
}

// Regression test for `kDifferent` Service Worker updates:
// 1. When `/dynamic-sw.js` omits `Connection-Allowlist` while an imported
//    script serves `Connection-Allowlist: ()` and changes during
//    `reg.update()`, the new `ServiceWorkerVersion` must remain unrestricted
//    rather than adopting the imported script's `Connection-Allowlist`.
// 2. When `/dynamic-sw.js` subsequently updates to serve
//    `Connection-Allowlist: (response-origin)`, the updated
//    `ServiceWorkerVersion` registers and enforces its new allowlist via
//    `OnReceiveResponse()` -> `PrepareForUpdate()` -> `StartWorker()`.
IN_PROC_BROWSER_TEST_F(
    ConnectionAllowlistTest,
    ServiceWorkerUpdatedImportedScriptDoesNotApplyConnectionAllowlist) {
  net::test_server::ControllableHttpResponse sw_response_1(
      &embedded_https_test_server(), "/dynamic-sw.js");
  net::test_server::ControllableHttpResponse sw_response_2(
      &embedded_https_test_server(), "/dynamic-sw.js");
  net::test_server::ControllableHttpResponse sw_response_3(
      &embedded_https_test_server(), "/dynamic-sw.js");
  net::test_server::ControllableHttpResponse imported_response_1(
      &embedded_https_test_server(), "/dynamic-imported.js");
  net::test_server::ControllableHttpResponse imported_response_2(
      &embedded_https_test_server(), "/dynamic-imported.js");
  net::test_server::ControllableHttpResponse imported_response_3(
      &embedded_https_test_server(), "/dynamic-imported.js");

  RegisterResponse("/page.html",
                   ResponseEntry("<html><body>Unrestricted</body></html>", {}));
  RegisterResponse("/sw-fetch-resource", ResponseEntry("ok", {}));
  ASSERT_TRUE(embedded_https_test_server().Start());

  auto serve_sw_script =
      [](net::test_server::ControllableHttpResponse& response, int sw_version,
         std::optional<std::string> extra_header = std::nullopt) {
        std::vector<std::string> extra_headers;
        if (extra_header.has_value()) {
          extra_headers.push_back(*std::move(extra_header));
        }
        response.WaitForRequest();
        response.Send(
            net::HTTP_OK, "text/javascript",
            absl::StrFormat(
                "self.swVersion = %d;\n"
                "importScripts('/dynamic-imported.js');\n"
                "self.addEventListener('install', e => self.skipWaiting());\n"
                "self.addEventListener('activate', e => "
                "e.waitUntil(self.clients.claim()));\n"
                "self.addEventListener('fetch', event => {\n"
                "  if (event.request.url.includes('/sw-fetch-resource')) {\n"
                "    event.respondWith(\n"
                "        fetch(event.request).then(r => r.text()).then(\n"
                "            t => new Response(\n"
                "                t + '-sw' + self.swVersion + '-v' +\n"
                "                self.importedVersion)));\n"
                "  }\n"
                "});\n",
                sw_version),
            /*cookies=*/{}, extra_headers);
        response.Done();
      };
  auto serve_imported_script =
      [](net::test_server::ControllableHttpResponse& response,
         int imported_version) {
        response.WaitForRequest();
        response.Send(
            net::HTTP_OK, "text/javascript",
            absl::StrFormat("self.importedVersion = %d;\n", imported_version),
            /*cookies=*/{},
            std::vector<std::string>{"Connection-Allowlist: ()"});
        response.Done();
      };

  GURL page_url = embedded_https_test_server().GetURL("a.test", "/page.html");
  GURL same_origin_resource_url =
      embedded_https_test_server().GetURL("a.test", "/sw-fetch-resource");
  GURL cross_origin_resource_url =
      embedded_https_test_server().GetURL("b.test", "/sw-fetch-resource");

  auto* storage_partition =
      static_cast<StoragePartitionImpl*>(shell()
                                             ->web_contents()
                                             ->GetBrowserContext()
                                             ->GetDefaultStoragePartition());
  storage_partition->SetClearNetworkRestrictionsParamsForTesting(
      base::TimeDelta(), base::DoNothing());

  URLLoaderMonitor monitor;
  ASSERT_TRUE(NavigateToURL(shell(), page_url));

  // Wait for both `controllerchange` and the new controller reaching
  // `'activated'`. `OnSkippedWaiting()` fires `controllerchange` while the new
  // version is still `ACTIVATING` and `ContinueActivation()` is queued on a 1s
  // delay; starting the next `update()` before `ACTIVATE` completes can overlap
  // `TriggerIdleTerminationAsap()` (`kStopping`) with `ContinueActivation()`,
  // restarting the incumbent worker with a fresh 30s idle timer so the waiting
  // worker's 30s idle timer expires first.
  ExecuteScriptAsync(shell()->web_contents(), R"(
    window.waitForActivatedWorker = worker => {
      if (worker.state === 'activated') {
        return Promise.resolve();
      }
      return new Promise(resolve => {
        worker.addEventListener('statechange', () => {
          if (worker.state === 'activated') {
            resolve();
          }
        });
      });
    };
    window.waitForActivatedUpdate = async () => {
      const controllerChanged = new Promise(resolve => {
        navigator.serviceWorker.addEventListener(
            'controllerchange', resolve, {once: true});
      });
      await window.swReg.update();
      await controllerChanged;
      await window.waitForActivatedWorker(navigator.serviceWorker.controller);
      return true;
    };
    window.regPromise = (async () => {
      const reg = await navigator.serviceWorker.register(
          '/dynamic-sw.js', {updateViaCache: 'none'});
      await window.waitForActivatedWorker(
          reg.installing || reg.waiting || reg.active);
      window.swReg = reg;
      return !!navigator.serviceWorker.controller;
    })();
  )");
  serve_sw_script(sw_response_1, /*sw_version=*/1);
  serve_imported_script(imported_response_1, /*imported_version=*/1);
  EXPECT_EQ(true, EvalJs(shell()->web_contents()->GetPrimaryMainFrame(),
                         "window.regPromise"));

  EXPECT_EQ(0u, storage_partition->GetNetworkRestrictionsCountForTesting());
  EXPECT_EQ("ok-sw1-v1", EvalJs(shell()->web_contents()->GetPrimaryMainFrame(),
                                JsReplace("fetch($1).then(r => r.text())",
                                          same_origin_resource_url)));

  // 1. Change `/dynamic-imported.js` while `/dynamic-sw.js` remains unchanged
  // and without `Connection-Allowlist`. The `kDifferent` update must activate
  // the new version without registering any network restrictions.
  ExecuteScriptAsync(shell()->web_contents(), R"(
    window.update1Promise = window.waitForActivatedUpdate();
  )");
  serve_sw_script(sw_response_2, /*sw_version=*/1);
  serve_imported_script(imported_response_2, /*imported_version=*/2);
  EXPECT_EQ(true, EvalJs(shell()->web_contents()->GetPrimaryMainFrame(),
                         "window.update1Promise"));

  EXPECT_EQ(0u, storage_partition->GetNetworkRestrictionsCountForTesting());
  EXPECT_EQ("ok-sw1-v2", EvalJs(shell()->web_contents()->GetPrimaryMainFrame(),
                                JsReplace("fetch($1).then(r => r.text())",
                                          same_origin_resource_url)));
  EXPECT_EQ("ok-sw1-v2", EvalJs(shell()->web_contents()->GetPrimaryMainFrame(),
                                JsReplace("fetch($1).then(r => r.text())",
                                          cross_origin_resource_url)));

  // 2. Update `/dynamic-sw.js` (`kDifferent`) to serve
  // `Connection-Allowlist: (response-origin)`. The updated version must
  // register and enforce its new allowlist via `StartWorker()`.
  ExecuteScriptAsync(shell()->web_contents(), R"(
    window.update2Promise = (async () => {
      await window.waitForActivatedUpdate();
      delete window.swReg;
      return true;
    })();
  )");
  serve_sw_script(sw_response_3, /*sw_version=*/2,
                  "Connection-Allowlist: (response-origin)");
  serve_imported_script(imported_response_3, /*imported_version=*/2);
  EXPECT_EQ(true, EvalJs(shell()->web_contents()->GetPrimaryMainFrame(),
                         "window.update2Promise"));

  EXPECT_EQ(1u, storage_partition->GetNetworkRestrictionsCountForTesting());
  EXPECT_EQ("ok-sw2-v2", EvalJs(shell()->web_contents()->GetPrimaryMainFrame(),
                                JsReplace("fetch($1).then(r => r.text())",
                                          same_origin_resource_url)));
  monitor.ClearRequests();
  EXPECT_EQ("blocked", EvalJs(shell()->web_contents()->GetPrimaryMainFrame(),
                              JsReplace(R"(
            fetch($1).then(() => 'allowed').catch(() => 'blocked');
          )",
                                        cross_origin_resource_url)));
  EXPECT_EQ(
      net::ERR_NETWORK_ACCESS_REVOKED,
      monitor.WaitForRequestCompletion(cross_origin_resource_url).error_code);
}

// Verifies that a Service Worker's enforced and report-only
// Connection-Allowlist policies are persisted to `ServiceWorkerDatabase` and
// remain enforced (without blocking allowlisted origins or dropping
// report-only reports) after the worker is stopped, evicted from memory, and
// restored from storage.
IN_PROC_BROWSER_TEST_F(ConnectionAllowlistTest,
                       ServiceWorkerConnectionAllowlistPersistedAcrossRestart) {
  RegisterResponse(
      "/sw.js",
      ResponseEntry(
          "self.addEventListener('install', e => self.skipWaiting());\n"
          "self.addEventListener('activate', e => "
          "e.waitUntil(self.clients.claim()));\n"
          "self.addEventListener('fetch', event => {\n"
          "  if (event.request.url.includes('cross-origin-resource')) {\n"
          "    event.respondWith(fetch(event.request));\n"
          "  }\n"
          "});",
          {{"Content-Type", "text/javascript"},
           {"Connection-Allowlist",
            "(response-origin \"https://c.test:*/*\"); "
            "report-to=default"},
           {"Connection-Allowlist-Report-Only",
            "(response-origin); report-to=default"}}));

  RegisterResponse(kSameOriginAllowlistedPage,
                   ResponseEntry("<html><body>Hello</body></html>", {}));
  RegisterResponse("/cross-origin-resource",
                   ResponseEntry("allowed-content", {}));

  ASSERT_TRUE(embedded_https_test_server().Start());

  const GURL main_url =
      embedded_https_test_server().GetURL("a.test", kSameOriginAllowlistedPage);
  const GURL allowed_cross_origin_url =
      embedded_https_test_server().GetURL("c.test", "/cross-origin-resource");
  const GURL blocked_cross_origin_url =
      embedded_https_test_server().GetURL("b.test", "/cross-origin-resource");

  ASSERT_TRUE(NavigateToURL(shell(), main_url));

  // Register and activate the Service Worker.
  ASSERT_EQ(true, EvalJs(shell()->web_contents()->GetPrimaryMainFrame(),
                         R"(
            (async () => {
              const reg = await navigator.serviceWorker.register('/sw.js');
              await new Promise(resolve => {
                const worker = reg.installing || reg.waiting || reg.active;
                if (worker.state === 'activated') {
                  resolve();
                } else {
                  worker.addEventListener('statechange', () => {
                    if (worker.state === 'activated') {
                      resolve();
                    }
                  });
                }
              });
              return !!navigator.serviceWorker.controller;
            })();
          )"));

  auto* partition =
      static_cast<StoragePartitionImpl*>(shell()
                                             ->web_contents()
                                             ->GetBrowserContext()
                                             ->GetDefaultStoragePartition());
  scoped_refptr<ServiceWorkerContextWrapper> wrapper =
      partition->GetServiceWorkerContext();
  ASSERT_TRUE(wrapper);
  ASSERT_TRUE(wrapper->context());
  ASSERT_EQ(wrapper->context()->GetLiveVersions().size(), 1u);
  const base::UnguessableToken initial_restrictions_id =
      wrapper->context()
          ->GetLiveVersions()
          .begin()
          ->second->network_restrictions_id();

  // Navigate away, flush `BackForwardCache`, stop all Service Workers, and wait
  // until all live `ServiceWorkerRegistration` and `ServiceWorkerVersion`
  // objects are evicted from memory so subsequent navigation must deserialize
  // the registration from `ServiceWorkerDatabase`.
  ASSERT_TRUE(NavigateToURL(shell(), GURL(url::kAboutBlankURL)));
  shell()->web_contents()->GetController().GetBackForwardCache().Flush();
  {
    base::RunLoop stop_loop;
    wrapper->StopAllServiceWorkers(stop_loop.QuitClosure());
    stop_loop.Run();
  }
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return wrapper->context()->GetLiveRegistrations().empty() &&
           wrapper->context()->GetLiveVersions().empty();
  }));

#if BUILDFLAG(ENABLE_REPORTING)
  TestReportingApiObserver reporting_observer(partition->GetNetworkContext());
#endif  // BUILDFLAG(ENABLE_REPORTING)
  URLLoaderMonitor monitor;

  // Navigate back to the controlled page, restoring the Service Worker from
  // `ServiceWorkerDatabase` with a newly minted `network_restrictions_id`.
  ASSERT_TRUE(NavigateToURL(shell(), main_url));
  ASSERT_EQ(true, EvalJs(shell()->web_contents()->GetPrimaryMainFrame(),
                         "!!navigator.serviceWorker.controller"));
  ASSERT_EQ(wrapper->context()->GetLiveVersions().size(), 1u);
  EXPECT_NE(initial_restrictions_id, wrapper->context()
                                         ->GetLiveVersions()
                                         .begin()
                                         ->second->network_restrictions_id());

  // Positive check: allowlisted cross-origin fetch routed through the restored
  // Service Worker succeeds (and queues a report-only violation because
  // Connection-Allowlist-Report-Only only permits response-origin).
  EXPECT_EQ("allowed-content",
            EvalJs(shell()->web_contents()->GetPrimaryMainFrame(),
                   JsReplace("fetch($1).then(r => r.text())",
                             allowed_cross_origin_url)));

  // Negative check: non-allowlisted cross-origin fetch routed through the
  // restored Service Worker is blocked by the persisted Connection-Allowlist.
  EXPECT_EQ("error",
            EvalJs(shell()->web_contents()->GetPrimaryMainFrame(),
                   JsReplace("fetch($1).then(() => 'success', () => 'error')",
                             blocked_cross_origin_url)));
  EXPECT_EQ(
      monitor.WaitForRequestCompletion(blocked_cross_origin_url).error_code,
      net::ERR_NETWORK_ACCESS_REVOKED);

#if BUILDFLAG(ENABLE_REPORTING)
  // Expect 3 reports: 1 report-only for `allowed_cross_origin_url`, plus
  // 1 report-only and 1 enforce for `blocked_cross_origin_url`.
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return reporting_observer.report_bodies().size() >= 3u; }));
  EXPECT_THAT(reporting_observer.report_bodies(),
              ::testing::UnorderedElementsAre(
                  HasConnectionAllowlistReport(allowed_cross_origin_url.spec(),
                                               "report"),
                  HasConnectionAllowlistReport(blocked_cross_origin_url.spec(),
                                               "report"),
                  HasConnectionAllowlistReport(blocked_cross_origin_url.spec(),
                                               "enforce")));
#endif  // BUILDFLAG(ENABLE_REPORTING)
}

// Verifies that Navigation Preload:
// - Delivers `preloadResponse` without premature abort when a warm worker calls
//   `respondWith()` immediately while `waitUntil()` awaits
//   `event.preloadResponse`.
// - On an evicted Service Worker restored cold from `ServiceWorkerDatabase`,
//   waits for the restored Connection-Allowlist restrictions to be registered
//   with the Network Service before starting the preload request, blocking
//   disallowed preload URLs while permitting allowlisted preload URLs.
IN_PROC_BROWSER_TEST_F(
    ConnectionAllowlistTest,
    ServiceWorkerNavigationPreloadAllowlistPersistedAcrossRestart) {
  RegisterResponse(
      "/sw.js",
      ResponseEntry(
          "let lastImmediatePreloadPromise = null;\n"
          "self.addEventListener('install', e => self.skipWaiting());\n"
          "self.addEventListener('activate', e => {\n"
          "  e.waitUntil(Promise.all([\n"
          "    self.registration.navigationPreload.enable(),\n"
          "    self.clients.claim()\n"
          "  ]));\n"
          "});\n"
          "self.addEventListener('message', async event => {\n"
          "  if (event.data === 'get-immediate-preload') {\n"
          "    event.source.postMessage(await lastImmediatePreloadPromise);\n"
          "  }\n"
          "});\n"
          "self.addEventListener('fetch', event => {\n"
          "  if (event.request.url.includes('immediate-page')) {\n"
          "    lastImmediatePreloadPromise = event.preloadResponse\n"
          "        .then(r => r ? r.text() : 'null-preload',\n"
          "              err => 'preload-error:' + err.name);\n"
          "    event.waitUntil(lastImmediatePreloadPromise);\n"
          "    event.respondWith(new Response('immediate-content',\n"
          "        {headers: {'Content-Type': 'text/html'}}));\n"
          "  } else if (event.request.url.includes('controlled-page')) {\n"
          "    event.respondWith((async () => {\n"
          "      const response = await event.preloadResponse;\n"
          "      if (response) {\n"
          "        return response;\n"
          "      }\n"
          "      return new Response('no-preload-response');\n"
          "    })());\n"
          "  }\n"
          "});",
          {{"Content-Type", "text/javascript"},
           {"Connection-Allowlist",
            "(\"https://a.test:*/allowed-controlled-page\" "
            "\"https://a.test:*/immediate-page\")"}}));

  RegisterResponse("/main.html",
                   ResponseEntry("<html><body>Hello</body></html>", {}));
  RegisterResponse(
      "/immediate-page",
      ResponseEntry("immediate-preload-body", {{"Content-Type", "text/html"}}));
  RegisterResponse("/allowed-controlled-page",
                   ResponseEntry("preload-response-content",
                                 {{"Content-Type", "text/html"}}));
  RegisterResponse("/blocked-controlled-page",
                   ResponseEntry("unexpected-preload-content",
                                 {{"Content-Type", "text/html"}}));

  ASSERT_TRUE(embedded_https_test_server().Start());

  const GURL main_url =
      embedded_https_test_server().GetURL("a.test", "/main.html");
  const GURL immediate_url =
      embedded_https_test_server().GetURL("a.test", "/immediate-page");
  const GURL allowed_controlled_url =
      embedded_https_test_server().GetURL("a.test", "/allowed-controlled-page");
  const GURL blocked_controlled_url =
      embedded_https_test_server().GetURL("a.test", "/blocked-controlled-page");

  ASSERT_TRUE(NavigateToURL(shell(), main_url));

  ASSERT_EQ(true, EvalJs(shell()->web_contents()->GetPrimaryMainFrame(),
                         R"(
            (async () => {
              const reg = await navigator.serviceWorker.register('/sw.js');
              await new Promise(resolve => {
                const worker = reg.installing || reg.waiting || reg.active;
                if (worker.state === 'activated') {
                  resolve();
                } else {
                  worker.addEventListener('statechange', () => {
                    if (worker.state === 'activated') {
                      resolve();
                    }
                  });
                }
              });
              return !!navigator.serviceWorker.controller;
            })();
          )"));

  // Warm worker responds immediately via `respondWith()` while `waitUntil()`
  // consumes `event.preloadResponse`; preload must complete without
  // `ERR_ABORTED`.
  ASSERT_TRUE(NavigateToURL(shell(), immediate_url));
  EXPECT_EQ("immediate-content",
            EvalJs(shell()->web_contents()->GetPrimaryMainFrame(),
                   "document.body.innerText"));
  EXPECT_EQ("immediate-preload-body",
            EvalJs(shell()->web_contents()->GetPrimaryMainFrame(),
                   R"(
            new Promise(resolve => {
              navigator.serviceWorker.addEventListener(
                  'message', e => resolve(e.data), {once: true});
              navigator.serviceWorker.controller.postMessage(
                  'get-immediate-preload');
            })
          )"));

  auto* partition =
      static_cast<StoragePartitionImpl*>(shell()
                                             ->web_contents()
                                             ->GetBrowserContext()
                                             ->GetDefaultStoragePartition());
  scoped_refptr<ServiceWorkerContextWrapper> wrapper =
      partition->GetServiceWorkerContext();
  ASSERT_TRUE(wrapper);
  ASSERT_TRUE(wrapper->context());

  auto evict_service_worker_from_memory = [&]() {
    ASSERT_TRUE(NavigateToURL(shell(), GURL(url::kAboutBlankURL)));
    shell()->web_contents()->GetController().GetBackForwardCache().Flush();
    base::RunLoop stop_loop;
    wrapper->StopAllServiceWorkers(stop_loop.QuitClosure());
    stop_loop.Run();
    ASSERT_TRUE(base::test::RunUntil([&]() {
      return wrapper->context()->GetLiveRegistrations().empty() &&
             wrapper->context()->GetLiveVersions().empty();
    }));
  };

  // Evict the Service Worker completely from memory and navigate directly to
  // the disallowed controlled URL so Navigation Preload runs on a cold restored
  // `ServiceWorkerVersion`.
  ASSERT_NO_FATAL_FAILURE(evict_service_worker_from_memory());
  {
    URLLoaderMonitor monitor;
    TestNavigationObserver nav_observer(shell()->web_contents());
    EXPECT_TRUE(
        ExecJs(shell()->web_contents(),
               JsReplace("window.location.href = $1", blocked_controlled_url)));
    nav_observer.Wait();
    EXPECT_FALSE(nav_observer.last_navigation_succeeded());
    EXPECT_EQ(net::ERR_FAILED, nav_observer.last_net_error_code());
    EXPECT_EQ(
        monitor.WaitForRequestCompletion(blocked_controlled_url).error_code,
        net::ERR_NETWORK_ACCESS_REVOKED);
  }

  // Evict again and navigate directly to the allowlisted controlled URL on a
  // cold restored `ServiceWorkerVersion`; Navigation Preload must succeed.
  ASSERT_NO_FATAL_FAILURE(evict_service_worker_from_memory());
  ASSERT_TRUE(NavigateToURL(shell(), allowed_controlled_url));
  EXPECT_EQ("preload-response-content",
            EvalJs(shell()->web_contents()->GetPrimaryMainFrame(),
                   "document.body.innerText"));
}

}  // namespace

}  // namespace content
