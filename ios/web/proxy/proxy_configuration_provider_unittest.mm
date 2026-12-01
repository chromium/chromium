// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/web/public/proxy/proxy_configuration_provider.h"

#import <Foundation/Foundation.h>
#import <Network/Network.h>
#import <WebKit/WebKit.h>

#import <string>
#import <string_view>
#import <utility>
#import <vector>

#import "base/callback_list.h"
#import "base/functional/bind.h"
#import "base/task/thread_pool/thread_pool_instance.h"
#import "base/test/run_until.h"
#import "base/test/task_environment.h"
#import "ios/web/public/browser_state.h"
#import "ios/web/public/test/fakes/fake_browser_state.h"
#import "ios/web/public/test/fakes/fake_web_client.h"
#import "ios/web/public/test/scoped_testing_web_client.h"
#import "ios/web/web_state/ui/wk_web_view_configuration_provider.h"
#import "net/base/proxy_server.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "url/gurl.h"

namespace web {

namespace {

using ProxyRoute = ProxyConfigurationProvider::ProxyRoute;

// Extracts all match domains enumerated from `config`.
std::vector<std::string> GetMatchDomains(nw_proxy_config_t config) {
  std::vector<std::string> domains;
  if (@available(iOS 17.0, *)) {
    std::vector<std::string>* domains_ptr = &domains;
    nw_proxy_config_enumerate_match_domains(config, ^(const char* domain) {
      domains_ptr->push_back(domain);
    });
  }
  return domains;
}

// Extracts all excluded domains enumerated from `config`.
std::vector<std::string> GetExcludedDomains(nw_proxy_config_t config) {
  std::vector<std::string> domains;
  if (@available(iOS 17.0, *)) {
    std::vector<std::string>* domains_ptr = &domains;
    nw_proxy_config_enumerate_excluded_domains(config, ^(const char* domain) {
      domains_ptr->push_back(domain);
    });
  }
  return domains;
}

// Expected domains for a single native proxy configuration.
struct ExpectedProxyConfig {
  std::vector<std::string> match_domains;
  std::vector<std::string> excluded_domains;
};

// Verifies that the native proxy configurations in `WKWebsiteDataStore` for
// `browser_state` match the list of `expected_configs`.
void VerifyNativeProxyConfigurations(
    BrowserState* browser_state,
    const std::vector<ExpectedProxyConfig>& expected_configs) {
  if (@available(iOS 17.0, *)) {
    WKWebViewConfigurationProvider& config_provider =
        WKWebViewConfigurationProvider::FromBrowserState(browser_state);
    WKWebsiteDataStore* data_store = config_provider.GetWebsiteDataStore();
    ASSERT_TRUE(base::test::RunUntil([&]() {
      return [data_store.proxyConfigurations count] == expected_configs.size();
    }));

    NSArray<nw_proxy_config_t>* native_configs = data_store.proxyConfigurations;
    ASSERT_EQ([native_configs count], expected_configs.size());
    for (size_t i = 0; i < expected_configs.size(); ++i) {
      nw_proxy_config_t config = [native_configs objectAtIndex:i];
      ASSERT_NE(config, nil);
      EXPECT_EQ(GetMatchDomains(config), expected_configs[i].match_domains);
      EXPECT_EQ(GetExcludedDomains(config),
                expected_configs[i].excluded_domains);
      EXPECT_FALSE(nw_proxy_config_get_failover_allowed(config));
    }
  }
}

// Helper to construct a direct connection rule (bypass).
ProxyRule DirectRule(std::vector<std::string> match_domains) {
  ProxyRule rule;
  rule.proxy_server = std::nullopt;
  rule.match_domains = std::move(match_domains);
  return rule;
}

// Helper to construct a proxy rule.
ProxyRule ProxyRuleFor(
    std::string host,
    uint16_t port,
    std::vector<std::string> match_domains,
    net::ProxyServer::Scheme scheme = net::ProxyServer::SCHEME_HTTP) {
  ProxyRule rule;
  rule.proxy_server =
      net::ProxyServer(scheme, net::HostPortPair(std::move(host), port));
  rule.match_domains = std::move(match_domains);
  return rule;
}

// Records the runs of a callback registered with
// `RegisterProxyConfigurationsAppliedCallback()`.
class AppliedCallbackRecorder {
 public:
  using Callback = ProxyConfigurationProvider::
      ProxyConfigurationsAppliedCallbackList::CallbackType;

  // Returns a callback recording its runs. It must not outlive `this`.
  Callback GetCallback() {
    return base::BindRepeating(&AppliedCallbackRecorder::Record,
                               base::Unretained(this));
  }

  int run_count() const { return run_count_; }
  ProxyConfigurationProvider::RequestId last_request_id() const {
    return last_request_id_;
  }
  size_t last_config_count() const { return last_config_count_; }

 private:
  void Record(ProxyConfigurationProvider::RequestId request_id,
              size_t config_count) {
    ++run_count_;
    last_request_id_ = request_id;
    last_config_count_ = config_count;
  }

  int run_count_ = 0;
  ProxyConfigurationProvider::RequestId last_request_id_;
  size_t last_config_count_ = 0;
};

}  // namespace

class ProxyConfigurationProviderTest : public PlatformTest {
 public:
  ProxyConfigurationProviderTest()
      : web_client_(std::make_unique<FakeWebClient>()) {}
  ~ProxyConfigurationProviderTest() override = default;

  void SetUp() override {
    PlatformTest::SetUp();
    if (!@available(iOS 17.0, *)) {
      GTEST_SKIP() << "ProxyConfigurationProvider requires iOS 17.0+";
    }
  }

  void TearDown() override {
    // Ensure no proxyConfigurations outlive these tests to avoid flake of
    // unrelated tests.
    if (@available(iOS 17.0, *)) {
      WKWebViewConfigurationProvider& config_provider =
          WKWebViewConfigurationProvider::FromBrowserState(&browser_state_);
      WKWebsiteDataStore* data_store = config_provider.GetWebsiteDataStore();
      data_store.proxyConfigurations = @[];
    }

    PlatformTest::TearDown();
  }

 protected:
  // Gives `rules` to the provider of `browser_state_`, and waits until their
  // configurations are set on the `WKWebsiteDataStore`.
  void ApplyRules(std::vector<ProxyRule> rules) {
    if (@available(iOS 17.0, *)) {
      ProxyConfigurationProvider& provider =
          ProxyConfigurationProvider::FromBrowserState(&browser_state_);
      AppliedCallbackRecorder recorder;
      base::CallbackListSubscription subscription =
          provider.RegisterProxyConfigurationsAppliedCallback(
              recorder.GetCallback());
      provider.UpdateProxyConfiguration(std::move(rules));
      ASSERT_TRUE(
          base::test::RunUntil([&]() { return recorder.run_count() == 1; }));
    }
  }

  // Returns the route that the provider of `browser_state_` tells for `spec`.
  ProxyRoute GetRouteForURL(std::string_view spec) {
    return ProxyConfigurationProvider::FromBrowserState(&browser_state_)
        .GetProxyRoute(GURL(spec));
  }

  base::test::TaskEnvironment task_environment_;
  web::ScopedTestingWebClient web_client_;
  FakeBrowserState browser_state_;
};

// Tests that direct connection rules accumulate bypass domains, non-direct
// rules generate native configuration objects with bypass exclusions, and
// configs are applied to the active `WKWebsiteDataStore`.
TEST_F(ProxyConfigurationProviderTest, MappingAndBypassPrecedence) {
  if (@available(iOS 17.0, *)) {
    ProxyConfigurationProvider& provider =
        ProxyConfigurationProvider::FromBrowserState(&browser_state_);

    provider.UpdateProxyConfiguration({
        DirectRule({"direct.example.com", "internal.corp"}),
        ProxyRuleFor("proxy.example.com", 8080, {"*.example.com"}),
    });

    VerifyNativeProxyConfigurations(
        &browser_state_,
        {
            {.match_domains = {"*.example.com"},
             .excluded_domains = {"direct.example.com", "internal.corp"}},
        });
  }
}

// Tests a complex scenario with multiple direct connection rules interspersed
// with proxy rules to verify bypass accumulation: direct rules do not produce
// native configs, while subsequent proxy rules inherit all accumulated bypass
// domains as exclusions.
TEST_F(ProxyConfigurationProviderTest, MultipleBypassDomainsAccumulation) {
  if (@available(iOS 17.0, *)) {
    ProxyConfigurationProvider& provider =
        ProxyConfigurationProvider::FromBrowserState(&browser_state_);

    provider.UpdateProxyConfiguration({
        DirectRule({"bypass1.example.com", "internal.corp"}),
        ProxyRuleFor("proxy1.example.com", 8080, {"*.example.com"}),
        DirectRule({"bypass2.example.com", "secure.local"}),
        ProxyRuleFor("proxy2.example.com", 8443, {"*.partner.com"}),
        DirectRule({"trailing.bypass.com"}),
    });

    VerifyNativeProxyConfigurations(
        &browser_state_,
        {
            {.match_domains = {"*.example.com"},
             .excluded_domains = {"bypass1.example.com", "internal.corp"}},
            {.match_domains = {"*.partner.com"},
             .excluded_domains = {"bypass1.example.com", "internal.corp",
                                  "bypass2.example.com", "secure.local"}},
        });
  }
}

// Tests that rapid updates to proxy configurations cancel ongoing background
// mapping tasks and apply only the latest configuration generation.
TEST_F(ProxyConfigurationProviderTest, CancellationOnSubsequentUpdate) {
  if (@available(iOS 17.0, *)) {
    ProxyConfigurationProvider& provider =
        ProxyConfigurationProvider::FromBrowserState(&browser_state_);

    // Update with initial rules, then immediately supersede before
    // background tasks complete.
    provider.UpdateProxyConfiguration({
        ProxyRuleFor("initial-proxy.example.com", 8081, {"*.initial.com"}),
    });
    provider.UpdateProxyConfiguration({
        ProxyRuleFor("primary-proxy.example.com", 8082, {"*.primary.com"}),
        ProxyRuleFor("secondary-proxy.example.com", 8083, {"*.secondary.com"}),
    });

    VerifyNativeProxyConfigurations(&browser_state_,
                                    {
                                        {.match_domains = {"*.primary.com"}},
                                        {.match_domains = {"*.secondary.com"}},
                                    });
  }
}

// Tests that updating with empty proxy rules clears existing
// native proxy configurations from the `WKWebsiteDataStore`.
TEST_F(ProxyConfigurationProviderTest, EmptyConfigurationClearsNativeConfigs) {
  if (@available(iOS 17.0, *)) {
    ProxyConfigurationProvider& provider =
        ProxyConfigurationProvider::FromBrowserState(&browser_state_);

    // Initial non-empty configuration.
    provider.UpdateProxyConfiguration({
        ProxyRuleFor("proxy.example.com", 8080, {"*.example.com"}),
    });
    VerifyNativeProxyConfigurations(&browser_state_,
                                    {{.match_domains = {"*.example.com"}}});

    // Update with empty configuration.
    provider.UpdateProxyConfiguration({});
    VerifyNativeProxyConfigurations(&browser_state_, {});
  }
}

// Tests that unsupported proxy schemes (e.g. SOCKS5) are skipped.
// TODO(crbug.com/476405339): Validate that warning logs get exposed on
// diagnostic `chrome://` pages (e.g. `chrome://net-export` or
// `chrome://policy`).
TEST_F(ProxyConfigurationProviderTest, UnsupportedProxySchemeIsSkipped) {
  if (@available(iOS 17.0, *)) {
    ProxyConfigurationProvider& provider =
        ProxyConfigurationProvider::FromBrowserState(&browser_state_);

    provider.UpdateProxyConfiguration({
        ProxyRuleFor("socks.example.com", 1080, {"*.socks.com"},
                     net::ProxyServer::SCHEME_SOCKS5),
        ProxyRuleFor("http.example.com", 8080, {"*.http.com"},
                     net::ProxyServer::SCHEME_HTTP),
    });

    // Only the HTTP rule should produce a native proxy configuration.
    VerifyNativeProxyConfigurations(&browser_state_,
                                    {{.match_domains = {"*.http.com"}}});
  }
}

// Tests that HTTPS proxy configurations are supported.
TEST_F(ProxyConfigurationProviderTest, HttpsProxyConfigurationSupported) {
  if (@available(iOS 17.0, *)) {
    ProxyConfigurationProvider& provider =
        ProxyConfigurationProvider::FromBrowserState(&browser_state_);

    provider.UpdateProxyConfiguration({
        ProxyRuleFor("secure-proxy.example.com", 8443, {"*.secure.com"},
                     net::ProxyServer::SCHEME_HTTPS),
    });

    VerifyNativeProxyConfigurations(&browser_state_,
                                    {{.match_domains = {"*.secure.com"}}});
  }
}

// Tests that Apple's native `Network.framework` proxy configuration APIs
// correctly accept and retain wildcards (e.g., `*.apple.com`), domain
// suffixes (e.g., `apple.com`), IPv4 literals, and IPv6 literals without
// crash or string corruption.
//
// Undocumented Apple behavior rationale:
// Apple's `Network.framework` API (`nw_proxy_config_add_match_domain`) does
// not explicitly document wildcard prefix or IP literal support, but the
// underlying WebKit proxy subsystem relies on this behavior to steer traffic
// to HTTP CONNECT proxies.
//
// Meaning of test failure:
// If this test fails in a future iOS release, Apple has changed the native
// parsing or acceptance of wildcard/IP matchers in `nw_proxy_config_t`. This
// will break traffic steering for Enterprise Secure Gateway, causing
// corporate requests to bypass the gateway or fail to connect.
TEST_F(ProxyConfigurationProviderTest, UndocumentedNativeMatcherBehaviors) {
  if (@available(iOS 17.0, *)) {
    ProxyConfigurationProvider& provider =
        ProxyConfigurationProvider::FromBrowserState(&browser_state_);

    provider.UpdateProxyConfiguration({
        ProxyRuleFor(
            "secure-proxy.corp.com", 443,
            {"*.apple.com", "apple.com", "192.168.1.1", "[2001:db8::1]"},
            net::ProxyServer::SCHEME_HTTPS),
    });

    VerifyNativeProxyConfigurations(
        &browser_state_, {{.match_domains = {"*.apple.com", "apple.com",
                                             "192.168.1.1", "[2001:db8::1]"}}});
  }
}

// Tests that the registered callbacks run once the configurations are set on
// the `WKWebsiteDataStore`, with the ID of the call and the number of
// configurations, which doesn't include the direct rules nor the rules with an
// unsupported proxy scheme.
TEST_F(ProxyConfigurationProviderTest, RunsAppliedCallbacksOnceApplied) {
  if (@available(iOS 17.0, *)) {
    ProxyConfigurationProvider& provider =
        ProxyConfigurationProvider::FromBrowserState(&browser_state_);
    AppliedCallbackRecorder recorder;
    base::CallbackListSubscription subscription =
        provider.RegisterProxyConfigurationsAppliedCallback(
            recorder.GetCallback());

    const ProxyConfigurationProvider::RequestId request_id =
        provider.UpdateProxyConfiguration({
            DirectRule({"direct.example.com"}),
            ProxyRuleFor("socks.example.com", 1080, {"*.socks.com"},
                         net::ProxyServer::SCHEME_SOCKS5),
            ProxyRuleFor("proxy.example.com", 8080, {"*.example.com"}),
        });

    ASSERT_TRUE(
        base::test::RunUntil([&]() { return recorder.run_count() == 1; }));
    EXPECT_EQ(request_id, recorder.last_request_id());
    EXPECT_EQ(1u, recorder.last_config_count());
    VerifyNativeProxyConfigurations(
        &browser_state_, {{.match_domains = {"*.example.com"},
                           .excluded_domains = {"direct.example.com"}}});
  }
}

// Tests that the registered callbacks run without configurations once an empty
// configuration clears them from the `WKWebsiteDataStore`.
TEST_F(ProxyConfigurationProviderTest, RunsAppliedCallbacksOnceCleared) {
  if (@available(iOS 17.0, *)) {
    ProxyConfigurationProvider& provider =
        ProxyConfigurationProvider::FromBrowserState(&browser_state_);
    AppliedCallbackRecorder recorder;
    base::CallbackListSubscription subscription =
        provider.RegisterProxyConfigurationsAppliedCallback(
            recorder.GetCallback());

    const ProxyConfigurationProvider::RequestId request_id =
        provider.UpdateProxyConfiguration({});

    ASSERT_TRUE(
        base::test::RunUntil([&]() { return recorder.run_count() == 1; }));
    EXPECT_EQ(request_id, recorder.last_request_id());
    EXPECT_EQ(0u, recorder.last_config_count());
    VerifyNativeProxyConfigurations(&browser_state_, {});
  }
}

// Tests that the registered callbacks don't run for a call whose mapping is
// canceled by a newer call.
TEST_F(ProxyConfigurationProviderTest,
       DoesNotRunAppliedCallbacksForCanceledUpdate) {
  if (@available(iOS 17.0, *)) {
    ProxyConfigurationProvider& provider =
        ProxyConfigurationProvider::FromBrowserState(&browser_state_);
    AppliedCallbackRecorder recorder;
    base::CallbackListSubscription subscription =
        provider.RegisterProxyConfigurationsAppliedCallback(
            recorder.GetCallback());

    const ProxyConfigurationProvider::RequestId initial_request_id =
        provider.UpdateProxyConfiguration({
            ProxyRuleFor("initial-proxy.example.com", 8081, {"*.initial.com"}),
        });
    const ProxyConfigurationProvider::RequestId latest_request_id =
        provider.UpdateProxyConfiguration({
            ProxyRuleFor("latest-proxy.example.com", 8082, {"*.latest.com"}),
        });
    // Once both mappings complete, both replies are pending on the main thread.
    // `RunUntil()` only checks its condition when the main thread is idle, i.e.
    // after both replies ran.
    base::ThreadPoolInstance::Get()->FlushForTesting();
    ASSERT_TRUE(
        base::test::RunUntil([&]() { return recorder.run_count() > 0; }));

    EXPECT_NE(initial_request_id, latest_request_id);
    EXPECT_EQ(1, recorder.run_count());
    EXPECT_EQ(latest_request_id, recorder.last_request_id());
    EXPECT_EQ(1u, recorder.last_config_count());
    VerifyNativeProxyConfigurations(&browser_state_,
                                    {{.match_domains = {"*.latest.com"}}});
  }
}

// Tests that there is no route without proxy configurations, including once
// they're cleared.
TEST_F(ProxyConfigurationProviderTest, NoProxyRouteWithoutConfigurations) {
  EXPECT_EQ(ProxyRoute::kNoProxyConfigurations,
            GetRouteForURL("https://example.com/"));

  ASSERT_NO_FATAL_FAILURE(
      ApplyRules({ProxyRuleFor("proxy.example.com", 8080, {"example.com"})}));
  ASSERT_NO_FATAL_FAILURE(ApplyRules({}));

  EXPECT_EQ(ProxyRoute::kNoProxyConfigurations,
            GetRouteForURL("https://example.com/"));
}

// Tests that the hosts that a match domain of a configuration matches, i.e. the
// domain and its subdomains, are proxied, and that the other hosts are direct.
TEST_F(ProxyConfigurationProviderTest, ProxiesHostsOfMatchDomains) {
  ASSERT_NO_FATAL_FAILURE(ApplyRules({ProxyRuleFor(
      "proxy.example.com", 8080, {"corp.com", "1.1.1.1", "[2001:db8::1]"})}));

  EXPECT_EQ(ProxyRoute::kProxied, GetRouteForURL("https://corp.com/"));
  EXPECT_EQ(ProxyRoute::kProxied, GetRouteForURL("https://mail.corp.com/"));
  EXPECT_EQ(ProxyRoute::kProxied, GetRouteForURL("https://1.1.1.1/"));
  EXPECT_EQ(ProxyRoute::kProxied, GetRouteForURL("https://[2001:db8::1]/"));
  EXPECT_EQ(ProxyRoute::kDirect, GetRouteForURL("https://notcorp.com/"));
  EXPECT_EQ(ProxyRoute::kDirect, GetRouteForURL("https://corp.com.example/"));
  EXPECT_EQ(ProxyRoute::kDirect, GetRouteForURL("https://11.1.1.1/"));
  EXPECT_EQ(ProxyRoute::kDirect, GetRouteForURL("https://[2001:db8::2]/"));
}

// Tests that a match domain with a wildcard prefix only matches the subdomains
// of its domain, as in the routing rules.
TEST_F(ProxyConfigurationProviderTest, WildcardDomainsOnlyMatchSubdomains) {
  ASSERT_NO_FATAL_FAILURE(
      ApplyRules({ProxyRuleFor("proxy.example.com", 8080, {"*.corp.com"})}));

  EXPECT_EQ(ProxyRoute::kProxied, GetRouteForURL("https://mail.corp.com/"));
  EXPECT_EQ(ProxyRoute::kDirect, GetRouteForURL("https://corp.com/"));
}

// Tests that the match and excluded domains of the configurations match hosts
// whatever their case, as hosts are case-insensitive.
TEST_F(ProxyConfigurationProviderTest, DomainsMatchHostsIgnoringCase) {
  ASSERT_NO_FATAL_FAILURE(ApplyRules({
      DirectRule({"Direct.Corp.COM"}),
      ProxyRuleFor("proxy.example.com", 8080, {"*.Corp.COM"}),
  }));

  EXPECT_EQ(ProxyRoute::kProxied, GetRouteForURL("https://mail.corp.com/"));
  EXPECT_EQ(ProxyRoute::kDirect, GetRouteForURL("https://direct.corp.com/"));
}

// Tests that the hosts that an excluded domain of a configuration matches, i.e.
// a direct rule before it, aren't proxied by it.
TEST_F(ProxyConfigurationProviderTest, ExcludedDomainsAreDirect) {
  ASSERT_NO_FATAL_FAILURE(ApplyRules({
      DirectRule({"*.direct.corp.com", "direct.corp.com"}),
      ProxyRuleFor("proxy.example.com", 8080, {"*.corp.com", "corp.com"}),
  }));

  EXPECT_EQ(ProxyRoute::kDirect, GetRouteForURL("https://direct.corp.com/"));
  EXPECT_EQ(ProxyRoute::kDirect, GetRouteForURL("https://a.direct.corp.com/"));
  EXPECT_EQ(ProxyRoute::kProxied, GetRouteForURL("https://mail.corp.com/"));
}

// Tests that a direct rule after a proxy rule doesn't exclude its domains from
// the configuration of the proxy rule, which comes first.
TEST_F(ProxyConfigurationProviderTest, LaterDirectRulesDontExclude) {
  ASSERT_NO_FATAL_FAILURE(ApplyRules({
      ProxyRuleFor("proxy.example.com", 8080, {"corp.com"}),
      DirectRule({"direct.corp.com"}),
  }));

  EXPECT_EQ(ProxyRoute::kProxied, GetRouteForURL("https://direct.corp.com/"));
}

// Tests that a host is proxied when only a later configuration applies to it.
TEST_F(ProxyConfigurationProviderTest, ProxiesHostsOfLaterConfigs) {
  ASSERT_NO_FATAL_FAILURE(ApplyRules({
      ProxyRuleFor("proxy1.example.com", 8080, {"first.com"}),
      ProxyRuleFor("proxy2.example.com", 8080, {"second.com"}),
  }));

  EXPECT_EQ(ProxyRoute::kProxied, GetRouteForURL("https://second.com/"));
  EXPECT_EQ(ProxyRoute::kDirect, GetRouteForURL("https://third.com/"));
}

// Tests that a configuration whose match domain matches every host, or that has
// no match domain, proxies the hosts that its excluded domains don't match.
TEST_F(ProxyConfigurationProviderTest, ProxiesEveryHostOfCatchAllConfigs) {
  ASSERT_NO_FATAL_FAILURE(ApplyRules({
      DirectRule({"direct.example.com"}),
      ProxyRuleFor("proxy.example.com", 8080, {"*"}),
  }));

  EXPECT_EQ(ProxyRoute::kProxied, GetRouteForURL("https://example.com/"));
  EXPECT_EQ(ProxyRoute::kDirect, GetRouteForURL("https://direct.example.com/"));

  ASSERT_NO_FATAL_FAILURE(ApplyRules({
      DirectRule({"direct.example.com"}),
      ProxyRuleFor("proxy.example.com", 8080, {}),
  }));

  EXPECT_EQ(ProxyRoute::kProxied, GetRouteForURL("https://example.com/"));
  EXPECT_EQ(ProxyRoute::kDirect, GetRouteForURL("https://direct.example.com/"));
}

// Tests that only HTTP(S) and WS(S) URLs are proxied, although a configuration
// applies to every host.
TEST_F(ProxyConfigurationProviderTest, OnlyProxiesNetworkURLs) {
  ASSERT_NO_FATAL_FAILURE(
      ApplyRules({ProxyRuleFor("proxy.example.com", 8080, {"*"})}));

  EXPECT_EQ(ProxyRoute::kProxied, GetRouteForURL("http://example.com/"));
  EXPECT_EQ(ProxyRoute::kProxied, GetRouteForURL("wss://example.com/"));
  EXPECT_EQ(ProxyRoute::kDirect, GetRouteForURL("about:blank"));
  EXPECT_EQ(ProxyRoute::kDirect, GetRouteForURL("data:text/html,page"));
  EXPECT_EQ(ProxyRoute::kDirect, GetRouteForURL(""));
}

// Tests that a subnet matches no host, as how WebKit matches subnets isn't
// documented.
TEST_F(ProxyConfigurationProviderTest, SubnetsMatchNoHost) {
  ASSERT_NO_FATAL_FAILURE(
      ApplyRules({ProxyRuleFor("proxy.example.com", 8080, {"10.0.0.0/8"})}));

  EXPECT_EQ(ProxyRoute::kDirect, GetRouteForURL("http://10.1.2.3/"));
}

}  // namespace web
