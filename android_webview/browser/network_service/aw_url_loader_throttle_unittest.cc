// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "android_webview/browser/network_service/aw_url_loader_throttle.h"

#include <map>
#include <string>
#include <utility>

#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_browser_context.h"
#include "content/public/test/test_content_client_initializer.h"
#include "net/http/http_request_headers.h"
#include "net/url_request/redirect_info.h"
#include "services/network/public/cpp/http_request_headers_update_params.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace android_webview {
namespace {

using ::testing::IsEmpty;
using ::testing::UnorderedElementsAre;

constexpr char kOriginUrl[] = "https://example.com/start";
constexpr char kSameDomainUrl[] = "https://sub.example.com/next";
constexpr char kCrossDomainUrl[] = "https://other.test/callback";
constexpr char kSecondCrossDomainUrl[] = "https://third.test/final";

class FakeBrowserContext : public content::TestBrowserContext {
 public:
  void SetExtraHeadersForUrl(const GURL& url, std::string headers) {
    extra_headers_for_urls_[url] = std::move(headers);
  }

  std::string GetExtraHeadersForUrl(const GURL& url) override {
    auto it = extra_headers_for_urls_.find(url);
    return it != extra_headers_for_urls_.end() ? it->second : std::string();
  }

 private:
  std::map<GURL, std::string> extra_headers_for_urls_;
};

class AwURLLoaderThrottleTest : public testing::Test {
 protected:
  content::BrowserTaskEnvironment task_environment_;
  content::TestContentClientInitializer test_content_client_initializer_;
  FakeBrowserContext browser_context_;
};

TEST_F(AwURLLoaderThrottleTest, SameDomainRedirectKeepsExtraHeaders) {
  const GURL origin_url(kOriginUrl);
  browser_context_.SetExtraHeadersForUrl(
      origin_url, "Authorization: Bearer secret\r\nX-Custom: value");

  AwURLLoaderThrottle throttle(&browser_context_);
  network::ResourceRequest request;
  request.url = origin_url;
  bool defer = false;
  throttle.WillStartRequest(&request, &defer);

  EXPECT_FALSE(defer);
  EXPECT_EQ(request.headers.GetHeader("Authorization"), "Bearer secret");
  EXPECT_EQ(request.headers.GetHeader("X-Custom"), "value");

  net::RedirectInfo redirect_info;
  redirect_info.new_url = GURL(kSameDomainUrl);
  network::mojom::URLResponseHead response_head;
  network::HttpRequestHeadersUpdateParams headers_update_params;
  throttle.WillRedirectRequest(&redirect_info, response_head, &defer,
                               &headers_update_params);

  EXPECT_FALSE(defer);
  EXPECT_THAT(headers_update_params.removed_headers, IsEmpty());
}

TEST_F(AwURLLoaderThrottleTest, NoExtraHeadersForUrl) {
  const GURL origin_url(kOriginUrl);

  AwURLLoaderThrottle throttle(&browser_context_);
  network::ResourceRequest request;
  request.url = origin_url;
  request.headers.SetHeader("X-Existing", "value");
  bool defer = false;
  throttle.WillStartRequest(&request, &defer);

  EXPECT_FALSE(defer);
  EXPECT_EQ(request.headers.GetHeader("X-Existing"), "value");

  net::RedirectInfo redirect_info;
  redirect_info.new_url = GURL(kCrossDomainUrl);
  network::mojom::URLResponseHead response_head;
  network::HttpRequestHeadersUpdateParams headers_update_params;
  throttle.WillRedirectRequest(&redirect_info, response_head, &defer,
                               &headers_update_params);

  EXPECT_FALSE(defer);
  EXPECT_THAT(headers_update_params.removed_headers, IsEmpty());
}

TEST_F(AwURLLoaderThrottleTest, CrossDomainRedirectRemovesExtraHeaders) {
  const GURL origin_url(kOriginUrl);
  browser_context_.SetExtraHeadersForUrl(
      origin_url, "Authorization: Bearer secret\r\nX-Custom: value");

  AwURLLoaderThrottle throttle(&browser_context_);
  network::ResourceRequest request;
  request.url = origin_url;
  bool defer = false;
  throttle.WillStartRequest(&request, &defer);

  net::RedirectInfo redirect_info;
  redirect_info.new_url = GURL(kCrossDomainUrl);
  network::mojom::URLResponseHead response_head;
  network::HttpRequestHeadersUpdateParams headers_update_params;
  throttle.WillRedirectRequest(&redirect_info, response_head, &defer,
                               &headers_update_params);

  EXPECT_FALSE(defer);
  EXPECT_THAT(headers_update_params.removed_headers,
              UnorderedElementsAre("Authorization", "X-Custom"));
}

TEST_F(AwURLLoaderThrottleTest,
       ConsecutiveCrossDomainRedirectsRemoveExtraHeaders) {
  const GURL origin_url(kOriginUrl);
  browser_context_.SetExtraHeadersForUrl(
      origin_url, "Authorization: Bearer secret\r\nX-Custom: value");

  AwURLLoaderThrottle throttle(&browser_context_);
  network::ResourceRequest request;
  request.url = origin_url;
  request.headers.SetHeader("X-Preserved", "keep");
  bool defer = false;
  throttle.WillStartRequest(&request, &defer);

  net::HttpRequestHeaders live_headers = request.headers;
  net::HttpRequestHeaders cors_exempt_headers;
  network::mojom::URLResponseHead response_head;

  for (const char* target : {kCrossDomainUrl, kSecondCrossDomainUrl}) {
    net::RedirectInfo redirect_info;
    redirect_info.new_url = GURL(target);
    network::HttpRequestHeadersUpdateParams headers_update_params;
    throttle.WillRedirectRequest(&redirect_info, response_head, &defer,
                                 &headers_update_params);
    EXPECT_FALSE(defer);
    EXPECT_THAT(headers_update_params.removed_headers,
                UnorderedElementsAre("Authorization", "X-Custom"));

    headers_update_params.Apply(live_headers, cors_exempt_headers);
    EXPECT_FALSE(live_headers.HasHeader("Authorization"));
    EXPECT_FALSE(live_headers.HasHeader("X-Custom"));
    EXPECT_EQ(live_headers.GetHeader("X-Preserved"), "keep");
  }
}

TEST_F(AwURLLoaderThrottleTest,
       CrossDomainRedirectAfterRestartRemovesExtraHeaders) {
  const GURL origin_url(kOriginUrl);
  browser_context_.SetExtraHeadersForUrl(
      origin_url, "Authorization: Bearer secret\r\nX-Custom: value");

  AwURLLoaderThrottle throttle(&browser_context_);
  network::ResourceRequest request;
  request.url = origin_url;
  bool defer = false;
  throttle.WillStartRequest(&request, &defer);
  // ThrottlingURLLoader snapshots the post-WillStartRequest headers and
  // replays them on a RestartWithURLReset (e.g., Critical-CH) without calling
  // WillStartRequest() again.
  const net::HttpRequestHeaders saved_start_headers = request.headers;

  network::mojom::URLResponseHead response_head;

  // First cross-domain hop: extra headers must be scrubbed.
  {
    net::RedirectInfo redirect_info;
    redirect_info.new_url = GURL(kCrossDomainUrl);
    network::HttpRequestHeadersUpdateParams headers_update_params;
    throttle.WillRedirectRequest(&redirect_info, response_head, &defer,
                                 &headers_update_params);
    EXPECT_THAT(headers_update_params.removed_headers,
                UnorderedElementsAre("Authorization", "X-Custom"));
  }

  // Simulated RestartWithURLReset back to the original URL: same domain, so
  // headers are preserved for the original origin.
  {
    net::RedirectInfo restart_redirect;
    restart_redirect.new_url = origin_url;
    network::HttpRequestHeadersUpdateParams headers_update_params;
    throttle.WillRedirectRequest(&restart_redirect, response_head, &defer,
                                 &headers_update_params);
    EXPECT_THAT(headers_update_params.removed_headers, IsEmpty());
  }

  // Second cross-domain hop after restart: extra headers from the replayed
  // start request must still be scrubbed.
  {
    net::RedirectInfo redirect_info;
    redirect_info.new_url = GURL(kCrossDomainUrl);
    network::HttpRequestHeadersUpdateParams headers_update_params;
    throttle.WillRedirectRequest(&redirect_info, response_head, &defer,
                                 &headers_update_params);
    EXPECT_THAT(headers_update_params.removed_headers,
                UnorderedElementsAre("Authorization", "X-Custom"));

    net::HttpRequestHeaders replayed_headers = saved_start_headers;
    net::HttpRequestHeaders cors_exempt_headers;
    headers_update_params.Apply(replayed_headers, cors_exempt_headers);
    EXPECT_FALSE(replayed_headers.HasHeader("Authorization"));
    EXPECT_FALSE(replayed_headers.HasHeader("X-Custom"));
  }
}

TEST_F(AwURLLoaderThrottleTest, DoesNotRemovePreExistingHeaders) {
  const GURL origin_url(kOriginUrl);
  browser_context_.SetExtraHeadersForUrl(
      origin_url, "X-Preexisting: override\r\nAuthorization: Bearer secret");

  AwURLLoaderThrottle throttle(&browser_context_);
  network::ResourceRequest request;
  request.url = origin_url;
  request.headers.SetHeader("X-Preexisting", "original");
  bool defer = false;
  throttle.WillStartRequest(&request, &defer);

  EXPECT_EQ(request.headers.GetHeader("X-Preexisting"), "original");
  EXPECT_EQ(request.headers.GetHeader("Authorization"), "Bearer secret");

  network::mojom::URLResponseHead response_head;
  for (int i = 0; i < 2; ++i) {
    net::RedirectInfo redirect_info;
    redirect_info.new_url = GURL(kCrossDomainUrl);
    network::HttpRequestHeadersUpdateParams headers_update_params;
    throttle.WillRedirectRequest(&redirect_info, response_head, &defer,
                                 &headers_update_params);
    EXPECT_THAT(headers_update_params.removed_headers,
                UnorderedElementsAre("Authorization"));
  }
}

}  // namespace
}  // namespace android_webview
