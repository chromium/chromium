// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/url_rewrite/common/url_loader_throttle.h"

#include <string>
#include <string_view>
#include <utility>

#include "base/strings/string_util.h"
#include "base/test/bind.h"
#include "base/test/task_environment.h"
#include "net/base/net_errors.h"
#include "net/http/http_request_headers.h"
#include "net/url_request/redirect_info.h"
#include "services/network/public/cpp/http_request_headers_update_params.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/loader/url_loader_throttle.h"

namespace url_rewrite {
namespace {

constexpr char kMixedCaseCorsExemptHeader[] = "CoRs-ExEmPt";
constexpr char kUpperCaseCorsExemptHeader[] = "CORS-EXEMPT";
constexpr char kMixedCaseCorsExemptHeader2[] = "Another-CoRs-ExEmPt-2";
constexpr char kUpperCaseCorsExemptHeader2[] = "ANOTHER-CORS-EXEMPT-2";
constexpr char kRequiresCorsHeader[] = "requires-cors";

}  // namespace

class URLLoaderThrottleTest : public testing::Test {
 public:
  URLLoaderThrottleTest()
      : task_environment_(base::test::TaskEnvironment::MainThreadType::IO) {}
  ~URLLoaderThrottleTest() override = default;

  URLLoaderThrottle::IsHeaderCorsExemptCallback CreateCorsExemptHeadersCallback(
      std::vector<std::string> cors_exempt_headers) {
    return base::BindLambdaForTesting(
        [cors_exempt_headers](std::string_view header) {
          for (const auto& exempt_header : cors_exempt_headers) {
            if (base::EqualsCaseInsensitiveASCII(header, exempt_header)) {
              return true;
            }
          }
          return false;
        });
  }

 protected:
  base::test::SingleThreadTaskEnvironment task_environment_;
};

// Tests rules are properly applied when wildcard-filtering is used on hosts.
TEST_F(URLLoaderThrottleTest, WildcardHosts) {
  mojom::UrlRequestRewriteAddHeadersPtr add_headers =
      mojom::UrlRequestRewriteAddHeaders::New();
  add_headers->headers.push_back(
      mojom::UrlHeader::New("Accept-Language", "en-US"));
  mojom::UrlRequestActionPtr rewrite =
      mojom::UrlRequestAction::NewAddHeaders(std::move(add_headers));
  std::vector<mojom::UrlRequestActionPtr> actions;
  actions.push_back(std::move(rewrite));
  mojom::UrlRequestRulePtr rule = mojom::UrlRequestRule::New();
  rule->hosts_filter = std::optional<std::vector<std::string>>({"*.test.net"});
  rule->actions = std::move(actions);
  mojom::UrlRequestRewriteRulesPtr rules = mojom::UrlRequestRewriteRules::New();
  rules->rules.push_back(std::move(rule));

  URLLoaderThrottle throttle(
      base::MakeRefCounted<UrlRequestRewriteRules>(std::move(rules)),
      CreateCorsExemptHeadersCallback({}));
  bool unused_defer = false;

  network::ResourceRequest request1;
  request1.url = GURL("http://test.net");
  throttle.WillStartRequest(&request1, &unused_defer);
  EXPECT_TRUE(request1.headers.HasHeader("Accept-Language"));

  network::ResourceRequest request2;
  request2.url = GURL("http://subdomain.test.net");
  throttle.WillStartRequest(&request2, &unused_defer);
  EXPECT_TRUE(request2.headers.HasHeader("Accept-Language"));

  network::ResourceRequest request3;
  request3.url = GURL("http://domaintest.net");
  throttle.WillStartRequest(&request3, &unused_defer);
  EXPECT_FALSE(request3.headers.HasHeader("Accept-Language"));

  network::ResourceRequest request4;
  request4.url = GURL("http://otherdomain.net");
  throttle.WillStartRequest(&request4, &unused_defer);
  EXPECT_FALSE(request4.headers.HasHeader("Accept-Language"));
}

// Verifies that injected headers are placed in cors_exempt_headers when
// registered as CORS exempt, in headers when CORS-safelisted or User-Agent,
// and dropped otherwise.
TEST_F(URLLoaderThrottleTest, CorsAwareHeaders) {
  mojom::UrlRequestRewriteAddHeadersPtr add_headers =
      mojom::UrlRequestRewriteAddHeaders::New();
  add_headers->headers.push_back(
      mojom::UrlHeader::New(kRequiresCorsHeader, "Value"));
  add_headers->headers.push_back(
      mojom::UrlHeader::New("Accept-Language", "en-US"));
  add_headers->headers.push_back(
      mojom::UrlHeader::New("User-Agent", "CustomUA"));
  add_headers->headers.push_back(
      mojom::UrlHeader::New("Content-Type", "application/json"));
  add_headers->headers.push_back(
      mojom::UrlHeader::New("Sec-Fetch-Site", "same-origin"));

  // Inject the uppercased form for CORS exempt header #1, and the mixed case
  // form of header #2.
  add_headers->headers.push_back(
      mojom::UrlHeader::New(kUpperCaseCorsExemptHeader, "Value"));
  add_headers->headers.push_back(
      mojom::UrlHeader::New(kMixedCaseCorsExemptHeader2, "Value"));

  mojom::UrlRequestActionPtr rewrite =
      mojom::UrlRequestAction::NewAddHeaders(std::move(add_headers));
  std::vector<mojom::UrlRequestActionPtr> actions;
  actions.push_back(std::move(rewrite));
  mojom::UrlRequestRulePtr rule = mojom::UrlRequestRule::New();
  rule->hosts_filter = std::optional<std::vector<std::string>>({"*.test.net"});
  rule->actions = std::move(actions);

  mojom::UrlRequestRewriteRulesPtr rules = mojom::UrlRequestRewriteRules::New();
  rules->rules.push_back(std::move(rule));

  // Use the mixed case form for CORS exempt header #1, and the uppercased form
  // of header #2.
  URLLoaderThrottle throttle(
      base::MakeRefCounted<UrlRequestRewriteRules>(std::move(rules)),
      CreateCorsExemptHeadersCallback(
          {kMixedCaseCorsExemptHeader, kUpperCaseCorsExemptHeader2}));

  network::ResourceRequest request;
  request.url = GURL("http://test.net");
  bool defer = false;
  throttle.WillStartRequest(&request, &defer);
  EXPECT_FALSE(defer);

  // Verify that CORS-exempt headers were placed exclusively in
  // cors_exempt_headers.
  EXPECT_TRUE(
      request.cors_exempt_headers.HasHeader(kUpperCaseCorsExemptHeader));
  EXPECT_TRUE(
      request.cors_exempt_headers.HasHeader(kMixedCaseCorsExemptHeader2));
  EXPECT_FALSE(request.headers.HasHeader(kUpperCaseCorsExemptHeader));
  EXPECT_FALSE(request.headers.HasHeader(kMixedCaseCorsExemptHeader2));

  // Verify that CORS-safelisted headers and User-Agent were placed in headers.
  EXPECT_TRUE(request.headers.HasHeader("Accept-Language"));
  EXPECT_TRUE(request.headers.HasHeader("User-Agent"));
  EXPECT_FALSE(request.cors_exempt_headers.HasHeader("Accept-Language"));
  EXPECT_FALSE(request.cors_exempt_headers.HasHeader("User-Agent"));

  // Verify that unlisted non-safelisted headers were dropped.
  EXPECT_FALSE(request.headers.HasHeader(kRequiresCorsHeader));
  EXPECT_FALSE(request.cors_exempt_headers.HasHeader(kRequiresCorsHeader));
  EXPECT_FALSE(request.headers.HasHeader("Content-Type"));
  EXPECT_FALSE(request.cors_exempt_headers.HasHeader("Content-Type"));
  EXPECT_FALSE(request.headers.HasHeader("Sec-Fetch-Site"));
  EXPECT_FALSE(request.cors_exempt_headers.HasHeader("Sec-Fetch-Site"));
}

// Tests URL replacement rules that replace to a data URL do not append query or
// ref from the original URL.
TEST_F(URLLoaderThrottleTest, DataReplacementUrl) {
  constexpr char kCssDataURI[] = "data:text/css,";

  mojom::UrlRequestRewriteReplaceUrlPtr replace_url =
      mojom::UrlRequestRewriteReplaceUrl::New();
  replace_url->url_ends_with = ".css";
  replace_url->new_url = GURL(kCssDataURI);
  mojom::UrlRequestActionPtr rewrite =
      mojom::UrlRequestAction::NewReplaceUrl(std::move(replace_url));
  std::vector<mojom::UrlRequestActionPtr> actions;
  actions.push_back(std::move(rewrite));
  mojom::UrlRequestRulePtr rule = mojom::UrlRequestRule::New();
  rule->hosts_filter = std::optional<std::vector<std::string>>({"*.test.net"});
  rule->actions = std::move(actions);

  mojom::UrlRequestRewriteRulesPtr rules = mojom::UrlRequestRewriteRules::New();
  rules->rules.push_back(std::move(rule));

  URLLoaderThrottle throttle(
      base::MakeRefCounted<UrlRequestRewriteRules>(std::move(rules)),
      CreateCorsExemptHeadersCallback({}));
  bool unused_defer = false;

  network::ResourceRequest request;
  request.url = GURL("http://test.net/style.css?query#ref");
  throttle.WillStartRequest(&request, &unused_defer);
  EXPECT_EQ(request.url, std::string_view(kCssDataURI));
}

// Tests URL replacement rules do not apply more than once in a redirect chain
// on the same host.
TEST_F(URLLoaderThrottleTest, RedirectsToSameHost) {
  constexpr char kAppendQueryString[] = "foo=1&bar=2";
  constexpr char kBaseUrl[] = "http://test.net";
  constexpr char kUrlWithQueryString[] = "http://test.net?foo=1&bar=2";

  mojom::UrlRequestRewriteAppendToQueryPtr append_query =
      mojom::UrlRequestRewriteAppendToQuery::New(kAppendQueryString);
  std::vector<mojom::UrlRequestActionPtr> actions;
  actions.push_back(
      mojom::UrlRequestAction::NewAppendToQuery(std::move(append_query)));

  mojom::UrlRequestRulePtr rule = mojom::UrlRequestRule::New();
  rule->hosts_filter = std::optional<std::vector<std::string>>({"*.test.net"});
  rule->actions = std::move(actions);

  mojom::UrlRequestRewriteRulesPtr rules = mojom::UrlRequestRewriteRules::New();
  rules->rules.push_back(std::move(rule));

  URLLoaderThrottle throttle(
      base::MakeRefCounted<UrlRequestRewriteRules>(std::move(rules)),
      CreateCorsExemptHeadersCallback({}));
  bool unused_defer = false;

  network::ResourceRequest request;
  request.url = GURL(kBaseUrl);
  request.navigation_redirect_chain = {GURL(kBaseUrl)};
  throttle.WillStartRequest(&request, &unused_defer);
  EXPECT_EQ(request.url, GURL(kUrlWithQueryString));

  request.url = GURL(kUrlWithQueryString);
  request.navigation_redirect_chain = {GURL(kBaseUrl),
                                       GURL(kUrlWithQueryString)};
  throttle.WillStartRequest(&request, &unused_defer);
  EXPECT_EQ(request.url, GURL(kUrlWithQueryString));
}

// Tests URL replacement rules do not apply when redirecting.
TEST_F(URLLoaderThrottleTest, RedirectsFromDifferentHost) {
  constexpr char kAppendQueryString[] = "foo=1&bar=2";
  constexpr char kBaseUrl1[] = "http://a.com";
  constexpr char kBaseUrl2[] = "http://b.com";

  mojom::UrlRequestRewriteAppendToQueryPtr append_query =
      mojom::UrlRequestRewriteAppendToQuery::New(kAppendQueryString);
  std::vector<mojom::UrlRequestActionPtr> actions;
  actions.push_back(
      mojom::UrlRequestAction::NewAppendToQuery(std::move(append_query)));

  mojom::UrlRequestRulePtr rule = mojom::UrlRequestRule::New();
  rule->hosts_filter = std::optional<std::vector<std::string>>({"*.b.com"});
  rule->actions = std::move(actions);

  mojom::UrlRequestRewriteRulesPtr rules = mojom::UrlRequestRewriteRules::New();
  rules->rules.push_back(std::move(rule));

  URLLoaderThrottle throttle(
      base::MakeRefCounted<UrlRequestRewriteRules>(std::move(rules)),
      CreateCorsExemptHeadersCallback({}));
  bool unused_defer = false;

  network::ResourceRequest request;
  request.url = GURL(kBaseUrl1);
  request.navigation_redirect_chain = {GURL(kBaseUrl1)};
  throttle.WillStartRequest(&request, &unused_defer);
  EXPECT_EQ(request.url, GURL(kBaseUrl1));

  request.url = GURL(kBaseUrl2);
  request.navigation_redirect_chain = {GURL(kBaseUrl1), GURL(kBaseUrl2)};
  throttle.WillStartRequest(&request, &unused_defer);
  EXPECT_EQ(request.url, GURL(kBaseUrl2));
}

// Tests URL replacement rules do not apply more than once when redirecting to a
// different host that the rule applies to.
TEST_F(URLLoaderThrottleTest, RedirectsToDifferentHost) {
  constexpr char kAppendQueryString[] = "foo=1&bar=2";
  constexpr char kBaseUrl1[] = "http://a.com";
  constexpr char kBaseUrl2[] = "http://b.com";
  constexpr char kUrl1WithQueryString[] = "http://a.com?foo=1&bar=2";

  mojom::UrlRequestRewriteAppendToQueryPtr append_query =
      mojom::UrlRequestRewriteAppendToQuery::New(kAppendQueryString);
  std::vector<mojom::UrlRequestActionPtr> actions;
  actions.push_back(
      mojom::UrlRequestAction::NewAppendToQuery(std::move(append_query)));

  mojom::UrlRequestRulePtr rule = mojom::UrlRequestRule::New();
  rule->hosts_filter =
      std::optional<std::vector<std::string>>({"*.a.com", "*.b.com"});
  rule->actions = std::move(actions);

  mojom::UrlRequestRewriteRulesPtr rules = mojom::UrlRequestRewriteRules::New();
  rules->rules.push_back(std::move(rule));

  URLLoaderThrottle throttle(
      base::MakeRefCounted<UrlRequestRewriteRules>(std::move(rules)),
      CreateCorsExemptHeadersCallback({}));
  bool unused_defer = false;

  network::ResourceRequest request;
  request.url = GURL(kBaseUrl1);
  throttle.WillStartRequest(&request, &unused_defer);
  EXPECT_EQ(request.url, GURL(kUrl1WithQueryString));

  request.url = GURL(kBaseUrl2);
  request.navigation_redirect_chain = {GURL(kBaseUrl1), GURL(kBaseUrl2)};
  throttle.WillStartRequest(&request, &unused_defer);
  EXPECT_EQ(request.url, GURL(kBaseUrl2));
}

class TestThrottleDelegate : public blink::URLLoaderThrottle::Delegate {
 public:
  TestThrottleDelegate() = default;
  ~TestThrottleDelegate() override = default;

  bool canceled() const { return canceled_; }
  int error_code() const { return error_code_; }
  std::string_view cancel_reason() const { return cancel_reason_; }

  void Reset() {
    canceled_ = false;
    error_code_ = net::OK;
    cancel_reason_.clear();
  }

  // URLLoaderThrottle::Delegate implementation.
  void CancelWithError(int error_code,
                       std::string_view custom_reason) override {
    canceled_ = true;
    error_code_ = error_code;
    cancel_reason_ = std::string(custom_reason);
  }
  void Resume() override {}

 private:
  bool canceled_ = false;
  int error_code_ = net::OK;
  std::string cancel_reason_;
};

// Tests that resource loads can be allowed or blocked based on the
// UrlRequestAction policy.
TEST_F(URLLoaderThrottleTest, AllowAndDeny) {
  mojom::UrlRequestRewriteRulesPtr rules = mojom::UrlRequestRewriteRules::New();

  {
    mojom::UrlRequestRulePtr rule = mojom::UrlRequestRule::New();
    rule->hosts_filter = std::optional<std::vector<std::string>>({"test.net"});
    rule->actions.push_back(mojom::UrlRequestAction::NewPolicy(
        mojom::UrlRequestAccessPolicy::kAllow));
    rules->rules.push_back(std::move(rule));
  }
  {
    mojom::UrlRequestRulePtr rule = mojom::UrlRequestRule::New();
    rule->actions.push_back(mojom::UrlRequestAction::NewPolicy(
        mojom::UrlRequestAccessPolicy::kDeny));
    rules->rules.push_back(std::move(rule));
  }

  TestThrottleDelegate delegate;
  URLLoaderThrottle throttle(
      base::MakeRefCounted<UrlRequestRewriteRules>(std::move(rules)),
      CreateCorsExemptHeadersCallback({}));
  throttle.set_delegate(&delegate);

  bool unused_defer = false;
  network::ResourceRequest request1;
  request1.url = GURL("http://test.net");
  throttle.WillStartRequest(&request1, &unused_defer);
  EXPECT_FALSE(delegate.canceled());

  delegate.Reset();

  network::ResourceRequest request2;
  request2.url = GURL("http://blocked.net");
  throttle.WillStartRequest(&request2, &unused_defer);
  EXPECT_TRUE(delegate.canceled());
  EXPECT_EQ(delegate.cancel_reason(),
            "Resource load blocked by embedder policy.");
}

TEST_F(URLLoaderThrottleTest, RedirectsRemoveHeaders) {
  mojom::UrlRequestRewriteAddHeadersPtr add_headers =
      mojom::UrlRequestRewriteAddHeaders::New();
  add_headers->headers.push_back(
      mojom::UrlHeader::New("Accept-Language", "en-US"));
  add_headers->headers.push_back(
      mojom::UrlHeader::New("CorsExemptHeader", "Value"));
  mojom::UrlRequestActionPtr rewrite =
      mojom::UrlRequestAction::NewAddHeaders(std::move(add_headers));
  std::vector<mojom::UrlRequestActionPtr> actions;
  actions.push_back(std::move(rewrite));
  mojom::UrlRequestRulePtr rule = mojom::UrlRequestRule::New();
  rule->hosts_filter = std::optional<std::vector<std::string>>({"*.test.net"});
  rule->actions = std::move(actions);
  mojom::UrlRequestRewriteRulesPtr rules = mojom::UrlRequestRewriteRules::New();
  rules->rules.push_back(std::move(rule));

  URLLoaderThrottle throttle(
      base::MakeRefCounted<UrlRequestRewriteRules>(std::move(rules)),
      CreateCorsExemptHeadersCallback({"CorsExemptHeader"}));
  bool unused_defer = false;

  network::ResourceRequest request;
  request.url = GURL("http://test.net");
  throttle.WillStartRequest(&request, &unused_defer);
  EXPECT_TRUE(request.headers.HasHeader("Accept-Language"));
  EXPECT_TRUE(request.cors_exempt_headers.HasHeader("CorsExemptHeader"));

  net::RedirectInfo redirect_info;
  network::mojom::URLResponseHead response_head;

  // Test same-origin redirect
  redirect_info.new_url = GURL("http://test.net/redirect");
  {
    network::HttpRequestHeadersUpdateParams headers_update_params;
    throttle.WillRedirectRequest(&redirect_info, response_head, &unused_defer,
                                 &headers_update_params);
    EXPECT_TRUE(headers_update_params.removed_headers.empty());
  }

  // Test cross-origin redirect
  redirect_info.new_url = GURL("http://other.com");
  {
    network::HttpRequestHeadersUpdateParams headers_update_params;
    throttle.WillRedirectRequest(&redirect_info, response_head, &unused_defer,
                                 &headers_update_params);
    EXPECT_EQ(headers_update_params.removed_headers.size(), 2u);
    EXPECT_EQ(headers_update_params.removed_headers[0], "Accept-Language");
    EXPECT_EQ(headers_update_params.removed_headers[1], "CorsExemptHeader");
  }
}

TEST_F(URLLoaderThrottleTest, ReplaceUrlReevaluatesPolicy) {
  mojom::UrlRequestRewriteRulesPtr rules = mojom::UrlRequestRewriteRules::New();

  {
    mojom::UrlRequestRewriteReplaceUrlPtr replace_url =
        mojom::UrlRequestRewriteReplaceUrl::New();
    replace_url->url_ends_with = "/partner-endpoint";
    replace_url->new_url = GURL("http://internal.host/api");

    mojom::UrlRequestRulePtr rule = mojom::UrlRequestRule::New();
    rule->hosts_filter =
        std::optional<std::vector<std::string>>({"allowed.com"});
    rule->actions.push_back(
        mojom::UrlRequestAction::NewReplaceUrl(std::move(replace_url)));
    rules->rules.push_back(std::move(rule));
  }

  {
    mojom::UrlRequestRulePtr rule = mojom::UrlRequestRule::New();
    rule->hosts_filter =
        std::optional<std::vector<std::string>>({"internal.host"});
    rule->actions.push_back(mojom::UrlRequestAction::NewPolicy(
        mojom::UrlRequestAccessPolicy::kDeny));
    rules->rules.push_back(std::move(rule));
  }

  TestThrottleDelegate delegate;
  URLLoaderThrottle throttle(
      base::MakeRefCounted<UrlRequestRewriteRules>(std::move(rules)),
      CreateCorsExemptHeadersCallback({}));
  throttle.set_delegate(&delegate);

  bool unused_defer = false;

  // Request to allowed.com/partner-endpoint should be rewritten to
  // internal.host, which is denied, thus the request should be canceled.
  network::ResourceRequest request;
  request.url = GURL("http://allowed.com/partner-endpoint?q=ATTACKER");
  throttle.WillStartRequest(&request, &unused_defer);

  EXPECT_TRUE(delegate.canceled());
  EXPECT_EQ(delegate.error_code(), net::ERR_ABORTED);
  EXPECT_EQ(delegate.cancel_reason(),
            "Resource load blocked by embedder policy.");
}

TEST_F(URLLoaderThrottleTest, RedirectReevaluatesPolicy) {
  mojom::UrlRequestRewriteRulesPtr rules = mojom::UrlRequestRewriteRules::New();

  {
    mojom::UrlRequestRulePtr rule = mojom::UrlRequestRule::New();
    rule->hosts_filter =
        std::optional<std::vector<std::string>>({"allowed.example"});
    rule->actions.push_back(mojom::UrlRequestAction::NewPolicy(
        mojom::UrlRequestAccessPolicy::kAllow));
    rules->rules.push_back(std::move(rule));
  }
  {
    mojom::UrlRequestRulePtr rule = mojom::UrlRequestRule::New();
    rule->actions.push_back(mojom::UrlRequestAction::NewPolicy(
        mojom::UrlRequestAccessPolicy::kDeny));
    rules->rules.push_back(std::move(rule));
  }

  TestThrottleDelegate delegate;
  URLLoaderThrottle throttle(
      base::MakeRefCounted<UrlRequestRewriteRules>(std::move(rules)),
      CreateCorsExemptHeadersCallback({}));
  throttle.set_delegate(&delegate);

  bool unused_defer = false;

  // Direct request to denied host is blocked.
  {
    network::ResourceRequest request;
    request.url = GURL("http://denied.example/test");
    throttle.WillStartRequest(&request, &unused_defer);
    EXPECT_TRUE(delegate.canceled());
    EXPECT_EQ(delegate.error_code(), net::ERR_ABORTED);
    EXPECT_EQ(delegate.cancel_reason(),
              "Resource load blocked by embedder policy.");
  }

  delegate.Reset();

  // Initial request to allowed host is permitted.
  network::ResourceRequest request;
  request.url = GURL("http://allowed.example/redirect");
  throttle.WillStartRequest(&request, &unused_defer);
  EXPECT_FALSE(delegate.canceled());

  // Redirect to an allowed host is permitted.
  net::RedirectInfo redirect_info_allowed;
  redirect_info_allowed.new_url = GURL("http://allowed.example/another_page");
  network::mojom::URLResponseHead response_head;
  network::HttpRequestHeadersUpdateParams headers_update_params;
  throttle.WillRedirectRequest(&redirect_info_allowed, response_head,
                               &unused_defer, &headers_update_params);
  EXPECT_FALSE(delegate.canceled());

  // Redirect to denied host must be blocked.
  net::RedirectInfo redirect_info_denied;
  redirect_info_denied.new_url = GURL("http://denied.example/test");
  throttle.WillRedirectRequest(&redirect_info_denied, response_head,
                               &unused_defer, &headers_update_params);
  EXPECT_TRUE(delegate.canceled());
  EXPECT_EQ(delegate.error_code(), net::ERR_ABORTED);
  EXPECT_EQ(delegate.cancel_reason(),
            "Resource load blocked by embedder policy.");
}

TEST_F(URLLoaderThrottleTest, RedirectWithBlocklistReevaluatesPolicy) {
  mojom::UrlRequestRewriteRulesPtr rules = mojom::UrlRequestRewriteRules::New();

  {
    mojom::UrlRequestRulePtr rule = mojom::UrlRequestRule::New();
    rule->hosts_filter =
        std::optional<std::vector<std::string>>({"blocked.example"});
    rule->actions.push_back(mojom::UrlRequestAction::NewPolicy(
        mojom::UrlRequestAccessPolicy::kDeny));
    rules->rules.push_back(std::move(rule));
  }

  TestThrottleDelegate delegate;
  URLLoaderThrottle throttle(
      base::MakeRefCounted<UrlRequestRewriteRules>(std::move(rules)),
      CreateCorsExemptHeadersCallback({}));
  throttle.set_delegate(&delegate);

  bool unused_defer = false;

  // Direct request to blocked host is denied.
  {
    network::ResourceRequest request;
    request.url = GURL("http://blocked.example/test");
    throttle.WillStartRequest(&request, &unused_defer);
    EXPECT_TRUE(delegate.canceled());
    EXPECT_EQ(delegate.error_code(), net::ERR_ABORTED);
    EXPECT_EQ(delegate.cancel_reason(),
              "Resource load blocked by embedder policy.");
  }

  delegate.Reset();

  // Initial request to unblocked host is permitted.
  network::ResourceRequest request;
  request.url = GURL("http://allowed.example/redirect");
  throttle.WillStartRequest(&request, &unused_defer);
  EXPECT_FALSE(delegate.canceled());

  // First hop to another permitted host is allowed.
  net::RedirectInfo redirect_info1;
  redirect_info1.new_url = GURL("http://other.example/test");
  network::mojom::URLResponseHead response_head;
  network::HttpRequestHeadersUpdateParams headers_update_params1;
  throttle.WillRedirectRequest(&redirect_info1, response_head, &unused_defer,
                               &headers_update_params1);
  EXPECT_FALSE(delegate.canceled());

  // Subsequent hop to blocked host must be blocked.
  net::RedirectInfo redirect_info2;
  redirect_info2.new_url = GURL("http://blocked.example/test");
  network::HttpRequestHeadersUpdateParams headers_update_params2;
  throttle.WillRedirectRequest(&redirect_info2, response_head, &unused_defer,
                               &headers_update_params2);
  EXPECT_TRUE(delegate.canceled());
  EXPECT_EQ(delegate.error_code(), net::ERR_ABORTED);
  EXPECT_EQ(delegate.cancel_reason(),
            "Resource load blocked by embedder policy.");
}

TEST_F(URLLoaderThrottleTest, RedirectWithWildcardHostRule) {
  mojom::UrlRequestRewriteRulesPtr rules = mojom::UrlRequestRewriteRules::New();

  {
    mojom::UrlRequestRulePtr rule = mojom::UrlRequestRule::New();
    rule->hosts_filter =
        std::optional<std::vector<std::string>>({"*.blocked.example"});
    rule->actions.push_back(mojom::UrlRequestAction::NewPolicy(
        mojom::UrlRequestAccessPolicy::kDeny));
    rules->rules.push_back(std::move(rule));
  }

  TestThrottleDelegate delegate;
  URLLoaderThrottle throttle(
      base::MakeRefCounted<UrlRequestRewriteRules>(std::move(rules)),
      CreateCorsExemptHeadersCallback({}));
  throttle.set_delegate(&delegate);

  bool unused_defer = false;

  network::ResourceRequest request;
  request.url = GURL("http://allowed.example/start");
  throttle.WillStartRequest(&request, &unused_defer);
  EXPECT_FALSE(delegate.canceled());

  network::mojom::URLResponseHead response_head;

  // Redirect to wildcard subdomain of blocked host must be blocked.
  {
    net::RedirectInfo redirect_info;
    redirect_info.new_url = GURL("http://sub.blocked.example/test");
    network::HttpRequestHeadersUpdateParams headers_update_params;
    throttle.WillRedirectRequest(&redirect_info, response_head, &unused_defer,
                                 &headers_update_params);
    EXPECT_TRUE(delegate.canceled());
    EXPECT_EQ(delegate.error_code(), net::ERR_ABORTED);
    EXPECT_EQ(delegate.cancel_reason(),
              "Resource load blocked by embedder policy.");
  }

  delegate.Reset();

  // Redirect to exact domain without prefix when wildcard is used is also
  // blocked.
  {
    net::RedirectInfo redirect_info;
    redirect_info.new_url = GURL("http://blocked.example/test");
    network::HttpRequestHeadersUpdateParams headers_update_params;
    throttle.WillRedirectRequest(&redirect_info, response_head, &unused_defer,
                                 &headers_update_params);
    EXPECT_TRUE(delegate.canceled());
    EXPECT_EQ(delegate.error_code(), net::ERR_ABORTED);
    EXPECT_EQ(delegate.cancel_reason(),
              "Resource load blocked by embedder policy.");
  }
}

TEST_F(URLLoaderThrottleTest, RedirectWithSchemePolicy) {
  mojom::UrlRequestRewriteRulesPtr rules = mojom::UrlRequestRewriteRules::New();

  {
    mojom::UrlRequestRulePtr rule = mojom::UrlRequestRule::New();
    rule->schemes_filter = std::optional<std::vector<std::string>>({"https"});
    rule->actions.push_back(mojom::UrlRequestAction::NewPolicy(
        mojom::UrlRequestAccessPolicy::kAllow));
    rules->rules.push_back(std::move(rule));
  }
  {
    mojom::UrlRequestRulePtr rule = mojom::UrlRequestRule::New();
    rule->actions.push_back(mojom::UrlRequestAction::NewPolicy(
        mojom::UrlRequestAccessPolicy::kDeny));
    rules->rules.push_back(std::move(rule));
  }

  TestThrottleDelegate delegate;
  URLLoaderThrottle throttle(
      base::MakeRefCounted<UrlRequestRewriteRules>(std::move(rules)),
      CreateCorsExemptHeadersCallback({}));
  throttle.set_delegate(&delegate);

  bool unused_defer = false;
  network::ResourceRequest request;
  request.url = GURL("https://example.com/start");
  throttle.WillStartRequest(&request, &unused_defer);
  EXPECT_FALSE(delegate.canceled());

  net::RedirectInfo redirect_info;
  network::mojom::URLResponseHead response_head;
  network::HttpRequestHeadersUpdateParams headers_update_params;

  // Redirect to https should be allowed.
  redirect_info.new_url = GURL("https://another-example.com/path");
  throttle.WillRedirectRequest(&redirect_info, response_head, &unused_defer,
                               &headers_update_params);
  EXPECT_FALSE(delegate.canceled());

  // Redirect to http should be denied.
  redirect_info.new_url = GURL("http://another-example.com/path");
  throttle.WillRedirectRequest(&redirect_info, response_head, &unused_defer,
                               &headers_update_params);
  EXPECT_TRUE(delegate.canceled());
  EXPECT_EQ(delegate.error_code(), net::ERR_ABORTED);
  EXPECT_EQ(delegate.cancel_reason(),
            "Resource load blocked by embedder policy.");
}

TEST_F(URLLoaderThrottleTest, RedirectDeniedWithAddedHeaders) {
  mojom::UrlRequestRewriteAddHeadersPtr add_headers =
      mojom::UrlRequestRewriteAddHeaders::New();
  add_headers->headers.push_back(
      mojom::UrlHeader::New("Accept-Language", "en-US"));
  add_headers->headers.push_back(
      mojom::UrlHeader::New("CorsExemptHeader", "Value"));
  mojom::UrlRequestActionPtr rewrite =
      mojom::UrlRequestAction::NewAddHeaders(std::move(add_headers));
  std::vector<mojom::UrlRequestActionPtr> actions;
  actions.push_back(std::move(rewrite));
  mojom::UrlRequestRulePtr header_rule = mojom::UrlRequestRule::New();
  header_rule->hosts_filter =
      std::optional<std::vector<std::string>>({"allowed.example"});
  header_rule->actions = std::move(actions);

  mojom::UrlRequestRulePtr allow_rule = mojom::UrlRequestRule::New();
  allow_rule->hosts_filter =
      std::optional<std::vector<std::string>>({"allowed.example"});
  allow_rule->actions.push_back(mojom::UrlRequestAction::NewPolicy(
      mojom::UrlRequestAccessPolicy::kAllow));

  mojom::UrlRequestRulePtr deny_rule = mojom::UrlRequestRule::New();
  deny_rule->actions.push_back(
      mojom::UrlRequestAction::NewPolicy(mojom::UrlRequestAccessPolicy::kDeny));

  mojom::UrlRequestRewriteRulesPtr rules = mojom::UrlRequestRewriteRules::New();
  rules->rules.push_back(std::move(header_rule));
  rules->rules.push_back(std::move(allow_rule));
  rules->rules.push_back(std::move(deny_rule));

  TestThrottleDelegate delegate;
  URLLoaderThrottle throttle(
      base::MakeRefCounted<UrlRequestRewriteRules>(std::move(rules)),
      CreateCorsExemptHeadersCallback({"CorsExemptHeader"}));
  throttle.set_delegate(&delegate);

  bool unused_defer = false;
  network::ResourceRequest request;
  request.url = GURL("http://allowed.example/page");
  throttle.WillStartRequest(&request, &unused_defer);
  EXPECT_FALSE(delegate.canceled());
  EXPECT_TRUE(request.headers.HasHeader("Accept-Language"));
  EXPECT_TRUE(request.cors_exempt_headers.HasHeader("CorsExemptHeader"));

  // Redirect to denied host should be canceled.
  net::RedirectInfo redirect_info;
  redirect_info.new_url = GURL("http://denied.example/page");
  network::mojom::URLResponseHead response_head;
  network::HttpRequestHeadersUpdateParams headers_update_params;

  throttle.WillRedirectRequest(&redirect_info, response_head, &unused_defer,
                               &headers_update_params);
  EXPECT_TRUE(delegate.canceled());
  EXPECT_EQ(delegate.error_code(), net::ERR_ABORTED);
  EXPECT_EQ(delegate.cancel_reason(),
            "Resource load blocked by embedder policy.");
  EXPECT_TRUE(headers_update_params.removed_headers.empty());
}

}  // namespace url_rewrite
