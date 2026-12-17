// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/enterprise/proxy/model/proxy_service_controller.h"

#import <Foundation/Foundation.h>

#import <algorithm>
#import <memory>
#import <optional>
#import <string>
#import <string_view>
#import <utility>
#import <vector>

#import "base/functional/bind.h"
#import "base/memory/raw_ptr.h"
#import "base/memory/scoped_refptr.h"
#import "base/strings/sys_string_conversions.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/scoped_feature_list.h"
#import "base/test/task_environment.h"
#import "base/test/test_future.h"
#import "base/time/time.h"
#import "components/enterprise/net/core/enterprise_proxy_error_service.h"
#import "components/enterprise/net/core/enterprise_proxy_service.h"
#import "components/enterprise/net/core/features.h"
#import "components/enterprise/net/core/mock_enterprise_proxy_service.h"
#import "components/keyed_service/core/keyed_service.h"
#import "ios/chrome/browser/enterprise/proxy/model/enterprise_proxy_error.h"
#import "ios/chrome/browser/enterprise/proxy/model/enterprise_proxy_error_service_factory_ios.h"
#import "ios/chrome/browser/enterprise/proxy/model/enterprise_proxy_service_factory_ios.h"
#import "ios/chrome/browser/enterprise/proxy/model/enterprise_proxy_startup_gate.h"
#import "ios/chrome/browser/enterprise/proxy/model/enterprise_proxy_tab_helper.h"
#import "ios/chrome/browser/enterprise/proxy/model/features.h"
#import "ios/chrome/browser/enterprise/proxy/model/proxy_service_controller_factory.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_manager_ios.h"
#import "ios/chrome/browser/signin/model/fake_system_identity.h"
#import "ios/chrome/browser/signin/model/signin_test_util.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/web/public/proxy/proxy_config.h"
#import "ios/web/public/proxy/proxy_configuration_provider.h"
#import "ios/web/public/test/fakes/fake_navigation_context.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "ios/web/public/web_state.h"
#import "net/base/auth.h"
#import "net/base/proxy_chain.h"
#import "net/base/proxy_server.h"
#import "net/http/http_response_headers.h"
#import "net/log/net_log_with_source.h"
#import "net/proxy_resolution/proxy_config.h"
#import "testing/gmock/include/gmock/gmock.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "url/gurl.h"

namespace {

using ::testing::NiceMock;
using ::testing::Return;

using Decision =
    enterprise_net::EnterpriseProxyService::ProxyAuthChallengeMatch::Decision;
using CredentialFetchOutcome =
    enterprise_net::EnterpriseProxyService::CredentialFetchOutcome;

NSString* const kDestinationURL = @"https://destination.example.com/page";
constexpr char kOtherURL[] = "https://other.example.com/";
constexpr char kFragment[] = "#section";
NSString* const kRealm = @"Enterprise Realm";
constexpr std::string_view kProxyHost = "proxy.example.com";
constexpr uint16_t kProxyPort = 8443;
constexpr uint16_t kDefaultHTTPSPort = 443;
constexpr std::string_view kFirstDestinationPattern = "corp1.example.com";
constexpr std::string_view kSecondDestinationPattern = "corp2.example.com";
constexpr std::string_view kThirdDestinationPattern = "corp3.example.com";
constexpr char16_t kUsername[] = u"test-user";
constexpr char16_t kPassword[] = u"test-password";
constexpr char kProxyAuthChallengeResultHistogram[] =
    "Enterprise.SecureGateway.ProxyAuthChallengeResult";
constexpr std::string_view kStartupGateOpenReasonHistogram =
    "Enterprise.SecureGateway.StartupGate.OpenReason";
constexpr std::string_view kStartupGateTimeToOpenCachedHistogram =
    "Enterprise.SecureGateway.StartupGate.TimeToOpen.CachedRules";
constexpr std::string_view kStartupGateTimeToOpenNoCachedHistogram =
    "Enterprise.SecureGateway.StartupGate.TimeToOpen.NoCachedRules";
constexpr std::string_view kStartupGateTimeToRulesAppliedNoCachedHistogram =
    "Enterprise.SecureGateway.StartupGate.TimeToRulesApplied.NoCachedRules";

// Histograms of the routing rules given to WebKit.
constexpr char kRoutingRuleCountHistogram[] =
    "Enterprise.SecureGateway.Routing.RuleCount";
constexpr char kRoutingMatchDomainCountHistogram[] =
    "Enterprise.SecureGateway.Routing.MatchDomainCount";
constexpr char kRoutingUnsupportedRuleCountHistogram[] =
    "Enterprise.SecureGateway.Routing.UnsupportedRuleCount";
constexpr char kRoutingApplyTimeHistogram[] =
    "Enterprise.SecureGateway.Routing.ApplyTime";
constexpr char kRoutingNativeConfigCountHistogram[] =
    "Enterprise.SecureGateway.Routing.NativeConfigCount";

class TestProxyConfigurationProvider : public web::ProxyConfigurationProvider {
 public:
  explicit TestProxyConfigurationProvider(web::BrowserState* browser_state)
      : web::ProxyConfigurationProvider(browser_state) {}

  RequestId UpdateProxyConfiguration(
      std::vector<web::ProxyRule> rules) override {
    rules_ = std::move(rules);
    last_request_id_ = request_id_generator_.GenerateNextId();
    return last_request_id_;
  }

  // Simulates that the configurations of the latest call are set on the data
  // store, with one native configuration per rule with a proxy, like the real
  // provider when it supports all the proxies.
  void ApplyProxyConfigurations() {
    NotifyProxyConfigurationsApplied(
        last_request_id_, static_cast<size_t>(std::ranges::count_if(
                              rules_, [](const web::ProxyRule& rule) {
                                return rule.proxy_server.has_value();
                              })));
  }

  // Simulates that the configurations of the call `request_id` are set on the
  // data store, e.g. for a call superseded by a later one.
  void SimulateConfigurationApplied(RequestId request_id) {
    NotifyProxyConfigurationsApplied(request_id, /*config_count=*/0);
  }

  const std::vector<web::ProxyRule>& rules() const { return rules_; }
  RequestId last_request_id() const { return last_request_id_; }

 private:
  std::vector<web::ProxyRule> rules_;
  RequestId::Generator request_id_generator_;
  RequestId last_request_id_;
};

net::ProxyConfig::DynamicRoutingConfig CreateSampleRoutingConfig(
    std::string_view destination_pattern) {
  net::ProxyConfig::DynamicRoutingConfig config;
  net::ProxyConfig::DynamicRoutingRule rule;
  rule.proxy_list.AddProxyServer(net::ProxyServer::FromSchemeHostAndPort(
      net::ProxyServer::SCHEME_HTTP, std::string(kProxyHost), kProxyPort));
  rule.destination_matchers.AddRuleFromString(std::string(destination_pattern));
  config.routing_rules.push_back(std::move(rule));
  return config;
}

// Returns an empty routing config while a route refresh is in progress, as at
// startup without cached rules.
net::ProxyConfig::DynamicRoutingConfig CreateInProgressEmptyRoutingConfig() {
  net::ProxyConfig::DynamicRoutingConfig config;
  config.is_update_in_progress = true;
  return config;
}

// Returns the routing config of `CreateSampleRoutingConfig()` while a route
// refresh is in progress, as at startup with cached rules.
net::ProxyConfig::DynamicRoutingConfig CreateInProgressRoutingConfig(
    std::string_view destination_pattern) {
  net::ProxyConfig::DynamicRoutingConfig config =
      CreateSampleRoutingConfig(destination_pattern);
  config.is_update_in_progress = true;
  return config;
}

// Returns a routing rule sending the traffic to `destination_patterns` through
// a proxy of `scheme`.
net::ProxyConfig::DynamicRoutingRule CreateRoutingRule(
    net::ProxyServer::Scheme scheme,
    const std::vector<std::string_view>& destination_patterns) {
  net::ProxyConfig::DynamicRoutingRule rule;
  rule.proxy_list.AddProxyServer(net::ProxyServer::FromSchemeHostAndPort(
      scheme, std::string(kProxyHost), kProxyPort));
  for (std::string_view destination_pattern : destination_patterns) {
    rule.destination_matchers.AddRuleFromString(
        std::string(destination_pattern));
  }
  return rule;
}

// Test double capturing the arguments forwarded by `ProxyServiceController`
// and replying with a configurable outcome. `EnterpriseProxyService` exposes a
// protected default constructor for this purpose, which skips all policy and
// network observer registration.
class FakeEnterpriseProxyService
    : public enterprise_net::EnterpriseProxyService {
 public:
  FakeEnterpriseProxyService() = default;
  ~FakeEnterpriseProxyService() override = default;

  // Sets the decision that classification reports. Only `kNeedsCredentials`
  // reaches the credential fetch; the other decisions are terminal.
  void SetDecision(Decision decision) { decision_ = decision; }

  // Sets what the credential fetch replies with.
  void SetFetchResult(
      CredentialFetchOutcome outcome,
      std::optional<net::AuthCredentials> credentials = std::nullopt) {
    outcome_ = outcome;
    credentials_ = std::move(credentials);
  }

  // Makes the fetch store its reply instead of running it inline, which is the
  // production shape: the reply only comes back after an access token fetch.
  void DeferReply() { defer_reply_ = true; }

  // Runs the deferred reply.
  void RunDeferredReply() {
    std::move(deferred_reply_)
        .Run(outcome_, credentials_, net::NetLogWithSource());
  }

  const std::optional<net::AuthChallengeInfo>& last_auth_info() const {
    return last_auth_info_;
  }
  const GURL& last_destination_url() const { return last_destination_url_; }
  const scoped_refptr<net::HttpResponseHeaders>& last_response_headers() const {
    return last_response_headers_;
  }

  // enterprise_net::EnterpriseProxyService:
  ProxyAuthChallengeMatch ClassifyProxyAuthChallenge(
      const net::AuthChallengeInfo& auth_info,
      const GURL& destination_url,
      const scoped_refptr<net::HttpResponseHeaders>& response_headers,
      bool first_auth_attempt) override {
    last_auth_info_ = auth_info;
    last_destination_url_ = destination_url;
    last_response_headers_ = response_headers;

    ProxyAuthChallengeMatch match;
    match.decision = decision_;
    match.first_auth_attempt = first_auth_attempt;
    return match;
  }

  void FetchProxyAuthCredentials(ProxyAuthChallengeMatch match,
                                 ProxyAuthChallengeCallback callback) override {
    if (defer_reply_) {
      deferred_reply_ = std::move(callback);
      return;
    }
    std::move(callback).Run(outcome_, credentials_, net::NetLogWithSource());
  }

 private:
  Decision decision_ = Decision::kNotApplicable;
  CredentialFetchOutcome outcome_ = CredentialFetchOutcome::kFailure;
  std::optional<net::AuthCredentials> credentials_;
  bool defer_reply_ = false;
  ProxyAuthChallengeCallback deferred_reply_;
  std::optional<net::AuthChallengeInfo> last_auth_info_;
  GURL last_destination_url_;
  scoped_refptr<net::HttpResponseHeaders> last_response_headers_;
};

// Builds a proxy protection space, defaulting to the HTTPS proxy shape that
// enterprise Provisioning Domain gateways produce. No realm is passed because
// Foundation discards the realm of a proxy protection space; the realm reaches
// the service through the `Proxy-Authenticate` header of the 407 response.
NSURLProtectionSpace* MakeProxyProtectionSpace(
    NSInteger port = kProxyPort,
    NSString* proxy_type = NSURLProtectionSpaceHTTPSProxy) {
  return [[NSURLProtectionSpace alloc]
         initWithProxyHost:base::SysUTF8ToNSString(std::string(kProxyHost))
                      port:port
                      type:proxy_type
                     realm:nil
      authenticationMethod:NSURLAuthenticationMethodHTTPBasic];
}

NSHTTPURLResponse* Make407Response() {
  return [[NSHTTPURLResponse alloc]
       initWithURL:[NSURL URLWithString:kDestinationURL]
        statusCode:407
       HTTPVersion:@"HTTP/1.1"
      headerFields:@{
        @"Proxy-Authenticate" :
            [NSString stringWithFormat:@"Basic realm=\"%@\"", kRealm]
      }];
}

// Returns whether `error` cancels the challenge without failing the navigation.
bool IsCancellationError(NSError* error) {
  return [error.domain isEqualToString:NSURLErrorDomain] &&
         error.code == NSURLErrorCancelled;
}

// Returns the features that `ProxyServiceControllerTest` enables: dynamic route
// fetching, enterprise proxy error handling and `extra_enabled_features`.
std::vector<base::test::FeatureRef> GetEnabledFeatures(
    const std::vector<base::test::FeatureRef>& extra_enabled_features) {
  std::vector<base::test::FeatureRef> enabled_features = {
      enterprise_net::kEnableDynamicRouteFetching,
      enterprise_net::kEnterpriseProxyErrorHandling};
  enabled_features.insert(enabled_features.end(),
                          extra_enabled_features.begin(),
                          extra_enabled_features.end());
  return enabled_features;
}

class ProxyServiceControllerTest : public PlatformTest {
 public:
  // Enables dynamic route fetching, enterprise proxy error handling and
  // `extra_enabled_features`, and disables `disabled_features`.
  explicit ProxyServiceControllerTest(
      const std::vector<base::test::FeatureRef>& extra_enabled_features = {},
      const std::vector<base::test::FeatureRef>& disabled_features = {})
      : scoped_feature_list_(GetEnabledFeatures(extra_enabled_features),
                             disabled_features) {
    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        EnterpriseProxyServiceFactoryIOS::GetInstance(),
        base::BindOnce(&std::make_unique<FakeEnterpriseProxyService>));
    builder.AddTestingFactory(
        EnterpriseProxyErrorServiceFactoryIOS::GetInstance(),
        EnterpriseProxyErrorServiceFactoryIOS::GetDefaultFactory());
    personal_profile_ =
        profile_manager_.AddProfileWithBuilder(std::move(builder));

    proxy_service_ = static_cast<FakeEnterpriseProxyService*>(
        EnterpriseProxyServiceFactoryIOS::GetForProfile(personal_profile_));
    error_service_ =
        EnterpriseProxyErrorServiceFactoryIOS::GetForProfile(personal_profile_);
    web_state_.SetBrowserState(personal_profile_);
    EnterpriseProxyTabHelper::CreateForWebState(
        &web_state_, error_service_.get(),
        /*proxy_configuration_provider=*/nullptr);

    proxy_configuration_provider_ =
        std::make_unique<TestProxyConfigurationProvider>(personal_profile_);
    controller_ = std::make_unique<ProxyServiceController>(
        proxy_service_, error_service_, proxy_configuration_provider_.get());
  }

 protected:
  // Runs a challenge through the controller and returns whether it was handled
  // by enterprise proxy logic. Values passed to the callback, if any, are
  // stored in `credentials_future_`.
  bool HandleChallenge(NSURLProtectionSpace* protection_space,
                       NSURLResponse* failure_response,
                       NSURLCredential* proposed_credential = nil) {
    return controller_->MaybeHandleProxyAuthChallenge(
        &web_state_, protection_space, proposed_credential, failure_response,
        credentials_future_.GetCallback());
  }

  bool HandleDefaultChallenge() {
    return HandleChallenge(MakeProxyProtectionSpace(), Make407Response());
  }

  // Starts a cross-document main-frame navigation to `url` in `web_state_`.
  std::unique_ptr<web::FakeNavigationContext> StartNavigation(const GURL& url) {
    auto context = std::make_unique<web::FakeNavigationContext>();
    context->SetWebState(&web_state_);
    context->SetUrl(url);
    context->SetIsSameDocument(false);
    web_state_.OnNavigationStarted(context.get());
    return context;
  }

  // Declared first so that the feature state is set before any other member
  // inspects it.
  base::test::ScopedFeatureList scoped_feature_list_;
  web::WebTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  TestProfileManagerIOS profile_manager_;
  raw_ptr<ProfileIOS> personal_profile_ = nullptr;
  raw_ptr<FakeEnterpriseProxyService> proxy_service_ = nullptr;
  raw_ptr<enterprise_net::EnterpriseProxyErrorService> error_service_ = nullptr;
  web::FakeWebState web_state_;
  std::unique_ptr<TestProxyConfigurationProvider> proxy_configuration_provider_;
  std::unique_ptr<ProxyServiceController> controller_;
  base::test::TestFuture<NSString*, NSString*, NSError*> credentials_future_;
};

// Tests that initial routing rules are applied to the proxy provider when the
// controller is created on iOS 18.1+, and not applied on older OS versions.
TEST_F(ProxyServiceControllerTest, AppliesInitialRoutesOnCreation) {
  NiceMock<enterprise_net::MockEnterpriseProxyService> mock_service;
  if (!@available(iOS 18.1, *)) {
    EXPECT_CALL(mock_service, GetDynamicRoutingConfig()).Times(0);
    TestProxyConfigurationProvider provider(personal_profile_);
    enterprise_net::EnterpriseProxyErrorService error_service(&mock_service);
    ProxyServiceController controller(&mock_service, &error_service, &provider);
    EXPECT_TRUE(provider.rules().empty());
    return;
  }

  EXPECT_CALL(mock_service, GetDynamicRoutingConfig())
      .WillOnce(Return(CreateSampleRoutingConfig(kFirstDestinationPattern)));

  TestProxyConfigurationProvider provider(personal_profile_);
  enterprise_net::EnterpriseProxyErrorService error_service(&mock_service);
  ProxyServiceController controller(&mock_service, &error_service, &provider);

  ASSERT_EQ(provider.rules().size(), 1u);
  EXPECT_EQ(provider.rules()[0].match_domains,
            std::vector<std::string>{std::string(kFirstDestinationPattern)});
}

// Tests that route update notifications propagate from the enterprise service
// and update the rules in the proxy provider on iOS 18.1+, and are ignored on
// older OS versions.
TEST_F(ProxyServiceControllerTest, DynamicRoutingUpdatesPropagate) {
  NiceMock<enterprise_net::MockEnterpriseProxyService> mock_service;
  if (!@available(iOS 18.1, *)) {
    EXPECT_CALL(mock_service, GetDynamicRoutingConfig()).Times(0);
    TestProxyConfigurationProvider provider(personal_profile_);
    enterprise_net::EnterpriseProxyErrorService error_service(&mock_service);
    ProxyServiceController controller(&mock_service, &error_service, &provider);
    mock_service.NotifyObservers();
    EXPECT_TRUE(provider.rules().empty());
    return;
  }

  EXPECT_CALL(mock_service, GetDynamicRoutingConfig())
      .WillOnce(Return(CreateSampleRoutingConfig(kFirstDestinationPattern)))
      .WillOnce(Return(CreateSampleRoutingConfig(kSecondDestinationPattern)));

  TestProxyConfigurationProvider provider(personal_profile_);
  enterprise_net::EnterpriseProxyErrorService error_service(&mock_service);
  ProxyServiceController controller(&mock_service, &error_service, &provider);

  mock_service.NotifyObservers();

  ASSERT_EQ(provider.rules().size(), 1u);
  EXPECT_EQ(provider.rules()[0].match_domains,
            std::vector<std::string>{std::string(kSecondDestinationPattern)});
}

// Tests that when renewed routes are empty, the proxy provider configuration is
// cleared.
TEST_F(ProxyServiceControllerTest, ClearsRoutesWhenUpdatedWithEmptyConfig) {
  if (!@available(iOS 18.1, *)) {
    GTEST_SKIP() << "Dynamic proxy routing requires iOS 18.1+.";
  }

  NiceMock<enterprise_net::MockEnterpriseProxyService> mock_service;
  EXPECT_CALL(mock_service, GetDynamicRoutingConfig())
      .WillOnce(Return(CreateSampleRoutingConfig(kFirstDestinationPattern)))
      .WillOnce(Return(net::ProxyConfig::DynamicRoutingConfig{}));

  TestProxyConfigurationProvider provider(personal_profile_);
  enterprise_net::EnterpriseProxyErrorService error_service(&mock_service);
  ProxyServiceController controller(&mock_service, &error_service, &provider);

  ASSERT_EQ(provider.rules().size(), 1u);

  mock_service.NotifyObservers();

  EXPECT_TRUE(provider.rules().empty());
}

// Tests that the routing rules are recorded when they change, but not when
// unchanged rules are forwarded again, e.g. when a route refresh starts.
TEST_F(ProxyServiceControllerTest, RecordsRoutingRulesWhenTheyChange) {
  if (!@available(iOS 18.1, *)) {
    GTEST_SKIP() << "Dynamic proxy routing requires iOS 18.1+.";
  }

  net::ProxyConfig::DynamicRoutingConfig two_rule_config;
  two_rule_config.routing_rules.push_back(
      CreateRoutingRule(net::ProxyServer::SCHEME_HTTPS,
                        {kFirstDestinationPattern, kSecondDestinationPattern}));
  two_rule_config.routing_rules.push_back(CreateRoutingRule(
      net::ProxyServer::SCHEME_HTTPS, {kThirdDestinationPattern}));
  net::ProxyConfig::DynamicRoutingConfig refreshing_config =
      CreateSampleRoutingConfig(kFirstDestinationPattern);
  refreshing_config.is_update_in_progress = true;
  NiceMock<enterprise_net::MockEnterpriseProxyService> mock_service;
  EXPECT_CALL(mock_service, GetDynamicRoutingConfig())
      .WillOnce(Return(CreateSampleRoutingConfig(kFirstDestinationPattern)))
      .WillOnce(Return(refreshing_config))
      .WillOnce(Return(two_rule_config));
  base::HistogramTester histogram_tester;

  TestProxyConfigurationProvider provider(personal_profile_);
  enterprise_net::EnterpriseProxyErrorService error_service(&mock_service);
  ProxyServiceController controller(&mock_service, &error_service, &provider);

  histogram_tester.ExpectUniqueSample(kRoutingRuleCountHistogram, 1, 1);
  histogram_tester.ExpectUniqueSample(kRoutingMatchDomainCountHistogram, 1, 1);
  histogram_tester.ExpectUniqueSample(kRoutingUnsupportedRuleCountHistogram, 0,
                                      1);

  // Unchanged rules, while a route refresh is in progress.
  mock_service.NotifyObservers();

  histogram_tester.ExpectTotalCount(kRoutingRuleCountHistogram, 1);

  mock_service.NotifyObservers();

  histogram_tester.ExpectBucketCount(kRoutingRuleCountHistogram, 2, 1);
  histogram_tester.ExpectBucketCount(kRoutingMatchDomainCountHistogram, 3, 1);
  histogram_tester.ExpectBucketCount(kRoutingUnsupportedRuleCountHistogram, 0,
                                     2);
  histogram_tester.ExpectTotalCount(kRoutingRuleCountHistogram, 2);
}

// Tests that nothing is recorded for a profile without routes.
TEST_F(ProxyServiceControllerTest, DoesNotRecordRoutingRulesWithoutRoutes) {
  if (!@available(iOS 18.1, *)) {
    GTEST_SKIP() << "Dynamic proxy routing requires iOS 18.1+.";
  }

  NiceMock<enterprise_net::MockEnterpriseProxyService> mock_service;
  base::HistogramTester histogram_tester;

  TestProxyConfigurationProvider provider(personal_profile_);
  enterprise_net::EnterpriseProxyErrorService error_service(&mock_service);
  ProxyServiceController controller(&mock_service, &error_service, &provider);
  mock_service.NotifyObservers();
  provider.ApplyProxyConfigurations();

  histogram_tester.ExpectTotalCount(kRoutingRuleCountHistogram, 0);
  histogram_tester.ExpectTotalCount(kRoutingMatchDomainCountHistogram, 0);
  histogram_tester.ExpectTotalCount(kRoutingUnsupportedRuleCountHistogram, 0);
  histogram_tester.ExpectTotalCount(kRoutingApplyTimeHistogram, 0);
  histogram_tester.ExpectTotalCount(kRoutingNativeConfigCountHistogram, 0);
}

// Tests that removing the routes is recorded as no rules.
TEST_F(ProxyServiceControllerTest, RecordsRemovedRoutingRules) {
  if (!@available(iOS 18.1, *)) {
    GTEST_SKIP() << "Dynamic proxy routing requires iOS 18.1+.";
  }

  NiceMock<enterprise_net::MockEnterpriseProxyService> mock_service;
  EXPECT_CALL(mock_service, GetDynamicRoutingConfig())
      .WillOnce(Return(CreateSampleRoutingConfig(kFirstDestinationPattern)))
      .WillOnce(Return(net::ProxyConfig::DynamicRoutingConfig{}));
  base::HistogramTester histogram_tester;

  TestProxyConfigurationProvider provider(personal_profile_);
  enterprise_net::EnterpriseProxyErrorService error_service(&mock_service);
  ProxyServiceController controller(&mock_service, &error_service, &provider);
  mock_service.NotifyObservers();

  histogram_tester.ExpectBucketCount(kRoutingRuleCountHistogram, 1, 1);
  histogram_tester.ExpectBucketCount(kRoutingRuleCountHistogram, 0, 1);
  histogram_tester.ExpectBucketCount(kRoutingMatchDomainCountHistogram, 0, 1);
}

// Tests that the routing rules without a proxy that WebKit supports are
// recorded as unsupported.
TEST_F(ProxyServiceControllerTest, RecordsUnsupportedRoutingRules) {
  if (!@available(iOS 18.1, *)) {
    GTEST_SKIP() << "Dynamic proxy routing requires iOS 18.1+.";
  }

  net::ProxyConfig::DynamicRoutingConfig config;
  config.routing_rules.push_back(CreateRoutingRule(
      net::ProxyServer::SCHEME_SOCKS5, {kFirstDestinationPattern}));
  config.routing_rules.push_back(CreateRoutingRule(
      net::ProxyServer::SCHEME_HTTPS, {kSecondDestinationPattern}));
  NiceMock<enterprise_net::MockEnterpriseProxyService> mock_service;
  EXPECT_CALL(mock_service, GetDynamicRoutingConfig()).WillOnce(Return(config));
  base::HistogramTester histogram_tester;

  TestProxyConfigurationProvider provider(personal_profile_);
  enterprise_net::EnterpriseProxyErrorService error_service(&mock_service);
  ProxyServiceController controller(&mock_service, &error_service, &provider);

  histogram_tester.ExpectUniqueSample(kRoutingRuleCountHistogram, 1, 1);
  histogram_tester.ExpectUniqueSample(kRoutingUnsupportedRuleCountHistogram, 1,
                                      1);
}

// Tests that the routing rules are recorded when WebKit supports none of them,
// which leaves WebKit without routes.
TEST_F(ProxyServiceControllerTest, RecordsRoutingRulesWithoutSupportedProxy) {
  if (!@available(iOS 18.1, *)) {
    GTEST_SKIP() << "Dynamic proxy routing requires iOS 18.1+.";
  }

  net::ProxyConfig::DynamicRoutingConfig config;
  config.routing_rules.push_back(CreateRoutingRule(
      net::ProxyServer::SCHEME_SOCKS5, {kFirstDestinationPattern}));
  NiceMock<enterprise_net::MockEnterpriseProxyService> mock_service;
  EXPECT_CALL(mock_service, GetDynamicRoutingConfig()).WillOnce(Return(config));
  base::HistogramTester histogram_tester;

  TestProxyConfigurationProvider provider(personal_profile_);
  enterprise_net::EnterpriseProxyErrorService error_service(&mock_service);
  ProxyServiceController controller(&mock_service, &error_service, &provider);

  EXPECT_TRUE(provider.rules().empty());
  histogram_tester.ExpectUniqueSample(kRoutingRuleCountHistogram, 0, 1);
  histogram_tester.ExpectUniqueSample(kRoutingUnsupportedRuleCountHistogram, 1,
                                      1);
}

// Tests that a change of the rules left out is recorded, although the rules
// given to WebKit don't change.
TEST_F(ProxyServiceControllerTest, RecordsAddedUnsupportedRoutingRules) {
  if (!@available(iOS 18.1, *)) {
    GTEST_SKIP() << "Dynamic proxy routing requires iOS 18.1+.";
  }

  net::ProxyConfig::DynamicRoutingConfig config_with_unsupported_rule =
      CreateSampleRoutingConfig(kFirstDestinationPattern);
  config_with_unsupported_rule.routing_rules.push_back(CreateRoutingRule(
      net::ProxyServer::SCHEME_SOCKS5, {kSecondDestinationPattern}));
  NiceMock<enterprise_net::MockEnterpriseProxyService> mock_service;
  EXPECT_CALL(mock_service, GetDynamicRoutingConfig())
      .WillOnce(Return(CreateSampleRoutingConfig(kFirstDestinationPattern)))
      .WillOnce(Return(config_with_unsupported_rule));
  base::HistogramTester histogram_tester;

  TestProxyConfigurationProvider provider(personal_profile_);
  enterprise_net::EnterpriseProxyErrorService error_service(&mock_service);
  ProxyServiceController controller(&mock_service, &error_service, &provider);
  mock_service.NotifyObservers();

  histogram_tester.ExpectUniqueSample(kRoutingRuleCountHistogram, 1, 2);
  histogram_tester.ExpectBucketCount(kRoutingUnsupportedRuleCountHistogram, 0,
                                     1);
  histogram_tester.ExpectBucketCount(kRoutingUnsupportedRuleCountHistogram, 1,
                                     1);
}

// Tests that the time to apply the routing rules is recorded once changed rules
// are set on the data store, but not when unchanged rules are set again.
TEST_F(ProxyServiceControllerTest, RecordsApplyTimeOfChangedRoutingRules) {
  if (!@available(iOS 18.1, *)) {
    GTEST_SKIP() << "Dynamic proxy routing requires iOS 18.1+.";
  }

  net::ProxyConfig::DynamicRoutingConfig config_with_unsupported_rule =
      CreateSampleRoutingConfig(kFirstDestinationPattern);
  config_with_unsupported_rule.routing_rules.push_back(CreateRoutingRule(
      net::ProxyServer::SCHEME_SOCKS5, {kSecondDestinationPattern}));
  NiceMock<enterprise_net::MockEnterpriseProxyService> mock_service;
  EXPECT_CALL(mock_service, GetDynamicRoutingConfig())
      .WillOnce(Return(CreateSampleRoutingConfig(kFirstDestinationPattern)))
      .WillOnce(Return(CreateSampleRoutingConfig(kFirstDestinationPattern)))
      .WillOnce(Return(config_with_unsupported_rule))
      .WillOnce(Return(CreateSampleRoutingConfig(kSecondDestinationPattern)));
  base::HistogramTester histogram_tester;

  TestProxyConfigurationProvider provider(personal_profile_);
  enterprise_net::EnterpriseProxyErrorService error_service(&mock_service);
  ProxyServiceController controller(&mock_service, &error_service, &provider);

  histogram_tester.ExpectTotalCount(kRoutingApplyTimeHistogram, 0);

  provider.ApplyProxyConfigurations();

  histogram_tester.ExpectTotalCount(kRoutingApplyTimeHistogram, 1);

  // Unchanged rules.
  mock_service.NotifyObservers();
  provider.ApplyProxyConfigurations();

  histogram_tester.ExpectTotalCount(kRoutingApplyTimeHistogram, 1);

  // Only the rules left out change, not the rules given to WebKit.
  mock_service.NotifyObservers();
  provider.ApplyProxyConfigurations();

  histogram_tester.ExpectTotalCount(kRoutingApplyTimeHistogram, 1);

  mock_service.NotifyObservers();
  provider.ApplyProxyConfigurations();

  histogram_tester.ExpectTotalCount(kRoutingApplyTimeHistogram, 2);
}

// Tests that the number of native configurations set for changed rules is
// recorded, without the rules connecting directly, but not when unchanged rules
// are set again.
TEST_F(ProxyServiceControllerTest,
       RecordsNativeConfigCountOfChangedRoutingRules) {
  if (!@available(iOS 18.1, *)) {
    GTEST_SKIP() << "Dynamic proxy routing requires iOS 18.1+.";
  }

  net::ProxyConfig::DynamicRoutingConfig config =
      CreateSampleRoutingConfig(kFirstDestinationPattern);
  net::ProxyConfig::DynamicRoutingRule direct_rule;
  direct_rule.proxy_list.AddProxyChain(net::ProxyChain::Direct());
  direct_rule.destination_matchers.AddRuleFromString(
      std::string(kSecondDestinationPattern));
  config.routing_rules.push_back(std::move(direct_rule));
  NiceMock<enterprise_net::MockEnterpriseProxyService> mock_service;
  EXPECT_CALL(mock_service, GetDynamicRoutingConfig())
      .WillOnce(Return(config))
      .WillOnce(Return(config));
  base::HistogramTester histogram_tester;

  TestProxyConfigurationProvider provider(personal_profile_);
  enterprise_net::EnterpriseProxyErrorService error_service(&mock_service);
  ProxyServiceController controller(&mock_service, &error_service, &provider);
  provider.ApplyProxyConfigurations();

  histogram_tester.ExpectUniqueSample(kRoutingRuleCountHistogram, 2, 1);
  histogram_tester.ExpectUniqueSample(kRoutingNativeConfigCountHistogram, 1, 1);

  // Unchanged rules.
  mock_service.NotifyObservers();
  provider.ApplyProxyConfigurations();

  histogram_tester.ExpectTotalCount(kRoutingNativeConfigCountHistogram, 1);
}

// Tests that the time to apply changed routing rules is recorded once when the
// same rules are given again before they're set on the data store, e.g. on a
// route refresh.
TEST_F(ProxyServiceControllerTest, RecordsApplyTimeOfChangedRulesGivenAgain) {
  if (!@available(iOS 18.1, *)) {
    GTEST_SKIP() << "Dynamic proxy routing requires iOS 18.1+.";
  }

  NiceMock<enterprise_net::MockEnterpriseProxyService> mock_service;
  EXPECT_CALL(mock_service, GetDynamicRoutingConfig())
      .WillOnce(Return(CreateSampleRoutingConfig(kFirstDestinationPattern)))
      .WillOnce(Return(CreateSampleRoutingConfig(kFirstDestinationPattern)));
  base::HistogramTester histogram_tester;

  TestProxyConfigurationProvider provider(personal_profile_);
  enterprise_net::EnterpriseProxyErrorService error_service(&mock_service);
  ProxyServiceController controller(&mock_service, &error_service, &provider);
  // The unchanged rules replace the changed ones before these are set.
  mock_service.NotifyObservers();
  provider.ApplyProxyConfigurations();

  histogram_tester.ExpectTotalCount(kRoutingApplyTimeHistogram, 1);
  histogram_tester.ExpectTotalCount(kRoutingNativeConfigCountHistogram, 1);
}

// Tests that configurations set for another caller's
// `UpdateProxyConfiguration()` call aren't recorded.
TEST_F(ProxyServiceControllerTest,
       DoesNotRecordConfigurationsSetForOtherCallers) {
  if (!@available(iOS 18.1, *)) {
    GTEST_SKIP() << "Dynamic proxy routing requires iOS 18.1+.";
  }

  NiceMock<enterprise_net::MockEnterpriseProxyService> mock_service;
  EXPECT_CALL(mock_service, GetDynamicRoutingConfig())
      .WillOnce(Return(CreateSampleRoutingConfig(kFirstDestinationPattern)))
      .WillOnce(Return(CreateSampleRoutingConfig(kSecondDestinationPattern)));
  base::HistogramTester histogram_tester;

  TestProxyConfigurationProvider provider(personal_profile_);
  enterprise_net::EnterpriseProxyErrorService error_service(&mock_service);
  ProxyServiceController controller(&mock_service, &error_service, &provider);
  provider.UpdateProxyConfiguration({});
  provider.ApplyProxyConfigurations();

  histogram_tester.ExpectTotalCount(kRoutingApplyTimeHistogram, 0);
  histogram_tester.ExpectTotalCount(kRoutingNativeConfigCountHistogram, 0);

  mock_service.NotifyObservers();
  provider.ApplyProxyConfigurations();

  histogram_tester.ExpectTotalCount(kRoutingApplyTimeHistogram, 1);
  histogram_tester.ExpectTotalCount(kRoutingNativeConfigCountHistogram, 1);
}

// Tests that the controller stops recording the applied configurations on
// shutdown.
TEST_F(ProxyServiceControllerTest, StopsRecordingApplyTimeOnShutdown) {
  if (!@available(iOS 18.1, *)) {
    GTEST_SKIP() << "Dynamic proxy routing requires iOS 18.1+.";
  }

  NiceMock<enterprise_net::MockEnterpriseProxyService> mock_service;
  EXPECT_CALL(mock_service, GetDynamicRoutingConfig())
      .WillOnce(Return(CreateSampleRoutingConfig(kFirstDestinationPattern)));
  base::HistogramTester histogram_tester;

  TestProxyConfigurationProvider provider(personal_profile_);
  enterprise_net::EnterpriseProxyErrorService error_service(&mock_service);
  ProxyServiceController controller(&mock_service, &error_service, &provider);
  controller.Shutdown();
  provider.ApplyProxyConfigurations();

  histogram_tester.ExpectTotalCount(kRoutingApplyTimeHistogram, 0);
  histogram_tester.ExpectTotalCount(kRoutingNativeConfigCountHistogram, 0);
}

// Test that ProxyServiceControllerFactory creates a controller for a regular
// profile and returns null for an off-the-record profile.
TEST_F(ProxyServiceControllerTest, FactoryCreatesControllerForProfile) {
  TestProfileIOS::Builder builder;
  builder.AddTestingFactory(
      EnterpriseProxyServiceFactoryIOS::GetInstance(),
      base::BindOnce(&std::make_unique<
                     NiceMock<enterprise_net::MockEnterpriseProxyService>>));
  builder.AddTestingFactory(
      EnterpriseProxyErrorServiceFactoryIOS::GetInstance(),
      EnterpriseProxyErrorServiceFactoryIOS::GetDefaultFactory());
  builder.AddTestingFactory(ProxyServiceControllerFactory::GetInstance(),
                            ProxyServiceControllerFactory::GetDefaultFactory());
  TestProfileIOS* managed_profile = AddManagedProfileWithBuilder(
      profile_manager_, [FakeSystemIdentity fakeManagedIdentity],
      std::move(builder));

  EXPECT_NE(ProxyServiceControllerFactory::GetForProfile(managed_profile),
            nullptr);

  ProfileIOS* otr_profile = managed_profile->GetOffTheRecordProfile();
  EXPECT_EQ(ProxyServiceControllerFactory::GetForProfile(otr_profile), nullptr);
}

// Test that a nil protection space is rejected.
TEST_F(ProxyServiceControllerTest, RejectNilProtectionSpace) {
  EXPECT_FALSE(HandleChallenge(/*protection_space=*/nil, Make407Response()));
  EXPECT_FALSE(credentials_future_.IsReady());
  EXPECT_FALSE(proxy_service_->last_auth_info().has_value());
}

// Test that a proxy type without a standard URL scheme is rejected before
// reaching the enterprise proxy service.
TEST_F(ProxyServiceControllerTest, RejectSOCKSProxyChallenge) {
  base::HistogramTester histogram_tester;

  EXPECT_FALSE(HandleChallenge(
      MakeProxyProtectionSpace(kProxyPort, NSURLProtectionSpaceSOCKSProxy),
      Make407Response()));
  EXPECT_FALSE(credentials_future_.IsReady());
  EXPECT_FALSE(proxy_service_->last_auth_info().has_value());
  histogram_tester.ExpectUniqueSample(
      kProxyAuthChallengeResultHistogram,
      SecureGatewayProxyAuthChallengeResult::kNotSecureGateway, 1);
}

// Test that a challenge for a proxy with no matching routing rule is not
// handled, so that the caller falls back to the default authentication flow.
// The callback must be left unrun: the caller owns a second half of it and
// runs the default flow with it.
TEST_F(ProxyServiceControllerTest, NotApplicableChallengeIsNotHandled) {
  base::HistogramTester histogram_tester;
  proxy_service_->SetDecision(Decision::kNotApplicable);

  EXPECT_FALSE(HandleDefaultChallenge());
  EXPECT_FALSE(credentials_future_.IsReady());
  histogram_tester.ExpectUniqueSample(
      kProxyAuthChallengeResultHistogram,
      SecureGatewayProxyAuthChallengeResult::kNotSecureGateway, 1);
}

// Tests that the decisions which resolve an unattributed challenge without ever
// fetching credentials all cancel authentication without rejecting the
// protection space, which would show the system proxy authentication prompt.
TEST_F(ProxyServiceControllerTest, TerminalDecisionsCancelAuthentication) {
  const struct {
    Decision decision;
    std::string_view name;
  } kCases[] = {
      {Decision::kNoCredentialsNeeded, "kNoCredentialsNeeded"},
      {Decision::kDisguisedError, "kDisguisedError"},
  };

  for (const auto& test_case : kCases) {
    SCOPED_TRACE(test_case.name);
    proxy_service_->SetDecision(test_case.decision);

    EXPECT_TRUE(HandleDefaultChallenge());
    ASSERT_TRUE(credentials_future_.IsReady());
    EXPECT_NSEQ(nil, credentials_future_.Get<0>());
    EXPECT_NSEQ(nil, credentials_future_.Get<1>());
    EXPECT_TRUE(IsCancellationError(credentials_future_.Get<2>()));
    credentials_future_.Clear();
  }
}

// Tests that every unsuccessful credential fetch for an unattributed challenge
// cancels authentication without rejecting the protection space.
TEST_F(ProxyServiceControllerTest, FailedCredentialFetchCancelsAuthentication) {
  const struct {
    CredentialFetchOutcome outcome;
    std::string_view name;
  } kCases[] = {
      {CredentialFetchOutcome::kFailure, "kFailure"},
      {CredentialFetchOutcome::kSignInRequired, "kSignInRequired"},
  };

  proxy_service_->SetDecision(Decision::kNeedsCredentials);

  for (const auto& test_case : kCases) {
    SCOPED_TRACE(test_case.name);
    proxy_service_->SetFetchResult(test_case.outcome);

    EXPECT_TRUE(HandleDefaultChallenge());
    ASSERT_TRUE(credentials_future_.IsReady());
    EXPECT_NSEQ(nil, credentials_future_.Get<0>());
    EXPECT_NSEQ(nil, credentials_future_.Get<1>());
    EXPECT_TRUE(IsCancellationError(credentials_future_.Get<2>()));
    credentials_future_.Clear();
  }
}

// Test that fetched credentials are forwarded back to WebKit as strings.
TEST_F(ProxyServiceControllerTest, FetchedCredentialsAreForwarded) {
  base::HistogramTester histogram_tester;
  proxy_service_->SetDecision(Decision::kNeedsCredentials);
  proxy_service_->SetFetchResult(CredentialFetchOutcome::kSuccess,
                                 net::AuthCredentials(kUsername, kPassword));

  EXPECT_TRUE(HandleDefaultChallenge());
  ASSERT_TRUE(credentials_future_.IsReady());
  EXPECT_NSEQ(@"test-user", credentials_future_.Get<0>());
  EXPECT_NSEQ(@"test-password", credentials_future_.Get<1>());
  EXPECT_NSEQ(nil, credentials_future_.Get<2>());
  histogram_tester.ExpectUniqueSample(
      kProxyAuthChallengeResultHistogram,
      SecureGatewayProxyAuthChallengeResult::kCredentialsGiven, 1);
}

// Tests that credentials given for a challenge with a proposed credential, e.g.
// because the proxy rejected the previous credentials, are recorded apart.
TEST_F(ProxyServiceControllerTest,
       ChallengeWithProposedCredentialRecordsCredentialsGivenAgain) {
  base::HistogramTester histogram_tester;
  proxy_service_->SetDecision(Decision::kNeedsCredentials);
  proxy_service_->SetFetchResult(CredentialFetchOutcome::kSuccess,
                                 net::AuthCredentials(kUsername, kPassword));
  NSURLCredential* proposed_credential =
      [NSURLCredential credentialWithUser:@"stale-user"
                                 password:@"stale-password"
                              persistence:NSURLCredentialPersistenceForSession];

  EXPECT_TRUE(HandleChallenge(MakeProxyProtectionSpace(), Make407Response(),
                              proposed_credential));
  ASSERT_TRUE(credentials_future_.IsReady());
  EXPECT_NSEQ(@"test-user", credentials_future_.Get<0>());
  histogram_tester.ExpectUniqueSample(
      kProxyAuthChallengeResultHistogram,
      SecureGatewayProxyAuthChallengeResult::kCredentialsGivenAgain, 1);
}

// Tests that a disguised error for the pending navigation, which the proxy
// reports by challenging again after accepting the credentials, records its
// result even though WebKit proposes the accepted credentials.
TEST_F(ProxyServiceControllerTest,
       DisguisedErrorWithProposedCredentialRecordsSecureGatewayError) {
  base::HistogramTester histogram_tester;
  proxy_service_->SetDecision(Decision::kDisguisedError);
  std::unique_ptr<web::FakeNavigationContext> context =
      StartNavigation(GURL(base::SysNSStringToUTF8(kDestinationURL)));
  NSURLCredential* accepted_credential =
      [NSURLCredential credentialWithUser:@"accepted-user"
                                 password:@"accepted-password"
                              persistence:NSURLCredentialPersistenceForSession];

  EXPECT_TRUE(HandleChallenge(MakeProxyProtectionSpace(), Make407Response(),
                              accepted_credential));
  ASSERT_TRUE(credentials_future_.IsReady());
  EXPECT_NSEQ(kEnterpriseProxyErrorDomain, credentials_future_.Get<2>().domain);
  histogram_tester.ExpectUniqueSample(
      kProxyAuthChallengeResultHistogram,
      SecureGatewayProxyAuthChallengeResult::kSecureGatewayError, 1);
}

// Test that a challenge claimed but answered later, which is the production
// shape, still forwards the credentials once the reply arrives.
TEST_F(ProxyServiceControllerTest, DeferredReplyForwardsCredentials) {
  proxy_service_->SetDecision(Decision::kNeedsCredentials);
  proxy_service_->SetFetchResult(CredentialFetchOutcome::kSuccess,
                                 net::AuthCredentials(kUsername, kPassword));
  proxy_service_->DeferReply();

  ASSERT_TRUE(HandleDefaultChallenge());
  ASSERT_FALSE(credentials_future_.IsReady());

  proxy_service_->RunDeferredReply();

  ASSERT_TRUE(credentials_future_.IsReady());
  EXPECT_NSEQ(@"test-user", credentials_future_.Get<0>());
  EXPECT_NSEQ(@"test-password", credentials_future_.Get<1>());
}

// Tests that a challenge received after `Shutdown()` is not handled, and that
// nothing is recorded for it.
TEST_F(ProxyServiceControllerTest, ChallengeAfterShutdownIsNotRecorded) {
  base::HistogramTester histogram_tester;
  proxy_service_->SetDecision(Decision::kNeedsCredentials);
  controller_->Shutdown();

  EXPECT_FALSE(HandleDefaultChallenge());
  EXPECT_FALSE(credentials_future_.IsReady());
  histogram_tester.ExpectTotalCount(kProxyAuthChallengeResultHistogram, 0);
}

// Test that the challenge is translated into the `net::` types expected by the
// enterprise proxy service.
TEST_F(ProxyServiceControllerTest, ChallengeIsConvertedForTheService) {
  proxy_service_->SetDecision(Decision::kDisguisedError);

  ASSERT_TRUE(HandleDefaultChallenge());

  const std::optional<net::AuthChallengeInfo>& auth_info =
      proxy_service_->last_auth_info();
  ASSERT_TRUE(auth_info.has_value());
  EXPECT_TRUE(auth_info->is_proxy);
  EXPECT_TRUE(auth_info->challenger.IsValid());
  EXPECT_EQ(std::string(kProxyHost), auth_info->challenger.host());
  EXPECT_EQ(kProxyPort, auth_info->challenger.port());
  EXPECT_EQ(base::SysNSStringToUTF8(kRealm), auth_info->realm);
  EXPECT_EQ(GURL(base::SysNSStringToUTF8(kDestinationURL)),
            proxy_service_->last_destination_url());
  ASSERT_TRUE(proxy_service_->last_response_headers());
  EXPECT_EQ(407, proxy_service_->last_response_headers()->response_code());
}

// Test that a challenge reporting no port reaches the service with the default
// port for the proxy scheme, which is required for routing rules to match.
TEST_F(ProxyServiceControllerTest, ChallengeWithoutPortUsesDefaultPort) {
  proxy_service_->SetDecision(Decision::kDisguisedError);

  ASSERT_TRUE(
      HandleChallenge(MakeProxyProtectionSpace(/*port=*/0), Make407Response()));

  ASSERT_TRUE(proxy_service_->last_auth_info().has_value());
  EXPECT_EQ(kDefaultHTTPSPort,
            proxy_service_->last_auth_info()->challenger.port());
}

// Test that a challenge without a response still reaches the service, with no
// headers and an empty destination URL.
TEST_F(ProxyServiceControllerTest, ChallengeWithoutFailureResponse) {
  proxy_service_->SetDecision(Decision::kDisguisedError);

  ASSERT_TRUE(HandleChallenge(MakeProxyProtectionSpace(),
                              /*failure_response=*/nil));

  ASSERT_TRUE(proxy_service_->last_auth_info().has_value());
  EXPECT_TRUE(proxy_service_->last_auth_info()->challenge.empty());
  EXPECT_FALSE(proxy_service_->last_response_headers());
  EXPECT_TRUE(proxy_service_->last_destination_url().is_empty());
}

// Test that a challenge for the pending navigation's URL that gets no
// credentials fails the navigation and records the error for it.
TEST_F(ProxyServiceControllerTest, PendingNavigationChallengeFailsNavigation) {
  base::HistogramTester histogram_tester;
  proxy_service_->SetDecision(Decision::kDisguisedError);
  std::unique_ptr<web::FakeNavigationContext> context =
      StartNavigation(GURL(base::SysNSStringToUTF8(kDestinationURL)));

  EXPECT_TRUE(HandleDefaultChallenge());
  ASSERT_TRUE(credentials_future_.IsReady());
  EXPECT_NSEQ(kEnterpriseProxyErrorDomain, credentials_future_.Get<2>().domain);
  EXPECT_TRUE(error_service_->TakeDisguisedError(context->GetNavigationId())
                  .has_value());
  histogram_tester.ExpectUniqueSample(
      kProxyAuthChallengeResultHistogram,
      SecureGatewayProxyAuthChallengeResult::kSecureGatewayError, 1);
}

// Tests that with enterprise proxy error handling disabled, a challenge for the
// pending navigation's URL that gets no credentials is cancelled instead of
// failing the navigation with the enterprise proxy error, but still records the
// error for it.
TEST_F(ProxyServiceControllerTest, ErrorHandlingDisabledDoesNotFailNavigation) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      enterprise_net::kEnterpriseProxyErrorHandling);
  base::HistogramTester histogram_tester;
  proxy_service_->SetDecision(Decision::kDisguisedError);
  std::unique_ptr<web::FakeNavigationContext> context =
      StartNavigation(GURL(base::SysNSStringToUTF8(kDestinationURL)));

  EXPECT_TRUE(HandleDefaultChallenge());
  ASSERT_TRUE(credentials_future_.IsReady());
  EXPECT_TRUE(IsCancellationError(credentials_future_.Get<2>()));
  EXPECT_TRUE(error_service_->TakeDisguisedError(context->GetNavigationId())
                  .has_value());
  histogram_tester.ExpectUniqueSample(
      kProxyAuthChallengeResultHistogram,
      SecureGatewayProxyAuthChallengeResult::kErrorHandlingDisabled, 1);
}

// Test that a challenge for the pending navigation that is resolved after an
// access token fetch, while the navigation is still pending, fails the
// navigation and records the error for it.
TEST_F(ProxyServiceControllerTest, ResolvedWhilePendingFailsNavigation) {
  proxy_service_->SetDecision(Decision::kNeedsCredentials);
  proxy_service_->SetFetchResult(CredentialFetchOutcome::kSignInRequired);
  proxy_service_->DeferReply();
  std::unique_ptr<web::FakeNavigationContext> context =
      StartNavigation(GURL(base::SysNSStringToUTF8(kDestinationURL)));

  ASSERT_TRUE(HandleDefaultChallenge());
  EXPECT_FALSE(credentials_future_.IsReady());
  proxy_service_->RunDeferredReply();

  ASSERT_TRUE(credentials_future_.IsReady());
  EXPECT_NSEQ(kEnterpriseProxyErrorDomain, credentials_future_.Get<2>().domain);
  EXPECT_TRUE(error_service_->TakeDisguisedError(context->GetNavigationId())
                  .has_value());
}

// Test that the fragment of the pending navigation's URL is ignored when
// attributing a challenge.
TEST_F(ProxyServiceControllerTest, AttributionIgnoresFragment) {
  proxy_service_->SetDecision(Decision::kDisguisedError);
  std::unique_ptr<web::FakeNavigationContext> context = StartNavigation(
      GURL(base::SysNSStringToUTF8(kDestinationURL) + kFragment));

  EXPECT_TRUE(HandleDefaultChallenge());
  ASSERT_TRUE(credentials_future_.IsReady());
  EXPECT_TRUE(error_service_->TakeDisguisedError(context->GetNavigationId())
                  .has_value());
}

// Test that a challenge for another URL than the pending navigation's, e.g. a
// subresource of the previous page, is not attributed to the navigation.
TEST_F(ProxyServiceControllerTest, OtherURLChallengeIsNotAttributed) {
  base::HistogramTester histogram_tester;
  proxy_service_->SetDecision(Decision::kDisguisedError);
  std::unique_ptr<web::FakeNavigationContext> context =
      StartNavigation(GURL(kOtherURL));

  EXPECT_TRUE(HandleDefaultChallenge());
  ASSERT_TRUE(credentials_future_.IsReady());
  EXPECT_TRUE(IsCancellationError(credentials_future_.Get<2>()));
  EXPECT_FALSE(error_service_->TakeDisguisedError(context->GetNavigationId())
                   .has_value());
  histogram_tester.ExpectUniqueSample(
      kProxyAuthChallengeResultHistogram,
      SecureGatewayProxyAuthChallengeResult::kNotAttributed, 1);
}

// Test that a challenge received after the navigation committed is not
// attributed to it, even for the navigation's URL.
TEST_F(ProxyServiceControllerTest, ChallengeAfterCommitIsNotAttributed) {
  proxy_service_->SetDecision(Decision::kDisguisedError);
  std::unique_ptr<web::FakeNavigationContext> context =
      StartNavigation(GURL(base::SysNSStringToUTF8(kDestinationURL)));
  context->SetHasCommitted(true);
  web_state_.OnNavigationFinished(context.get());

  EXPECT_TRUE(HandleDefaultChallenge());
  ASSERT_TRUE(credentials_future_.IsReady());
  EXPECT_TRUE(IsCancellationError(credentials_future_.Get<2>()));
  EXPECT_FALSE(error_service_->TakeDisguisedError(context->GetNavigationId())
                   .has_value());
}

// Test that a challenge without a failure response, so without a URL, is not
// attributed, even to a pending navigation without a URL.
TEST_F(ProxyServiceControllerTest, ChallengeWithoutURLIsNotAttributed) {
  proxy_service_->SetDecision(Decision::kDisguisedError);
  std::unique_ptr<web::FakeNavigationContext> context = StartNavigation(GURL());

  EXPECT_TRUE(HandleChallenge(MakeProxyProtectionSpace(),
                              /*failure_response=*/nil));
  ASSERT_TRUE(credentials_future_.IsReady());
  EXPECT_TRUE(IsCancellationError(credentials_future_.Get<2>()));
  EXPECT_FALSE(error_service_->TakeDisguisedError(context->GetNavigationId())
                   .has_value());
}

// Test that a challenge resolved after its navigation stopped being pending
// drops the error recorded for that navigation.
TEST_F(ProxyServiceControllerTest, ResolvedAfterNavigationFinishedDropsError) {
  base::HistogramTester histogram_tester;
  proxy_service_->SetDecision(Decision::kNeedsCredentials);
  proxy_service_->SetFetchResult(CredentialFetchOutcome::kSignInRequired);
  proxy_service_->DeferReply();
  std::unique_ptr<web::FakeNavigationContext> context =
      StartNavigation(GURL(base::SysNSStringToUTF8(kDestinationURL)));

  ASSERT_TRUE(HandleDefaultChallenge());
  web_state_.OnNavigationFinished(context.get());
  proxy_service_->RunDeferredReply();

  ASSERT_TRUE(credentials_future_.IsReady());
  EXPECT_TRUE(IsCancellationError(credentials_future_.Get<2>()));
  EXPECT_FALSE(error_service_->TakeDisguisedError(context->GetNavigationId())
                   .has_value());
  histogram_tester.ExpectUniqueSample(
      kProxyAuthChallengeResultHistogram,
      SecureGatewayProxyAuthChallengeResult::kErrorDropped, 1);
}

// Test that a challenge resolved after its navigation was replaced by a new one
// drops the error recorded for the replaced navigation.
TEST_F(ProxyServiceControllerTest, ResolvedAfterNavigationReplacedDropsError) {
  proxy_service_->SetDecision(Decision::kNeedsCredentials);
  proxy_service_->SetFetchResult(CredentialFetchOutcome::kSignInRequired);
  proxy_service_->DeferReply();
  std::unique_ptr<web::FakeNavigationContext> context =
      StartNavigation(GURL(base::SysNSStringToUTF8(kDestinationURL)));

  ASSERT_TRUE(HandleDefaultChallenge());
  std::unique_ptr<web::FakeNavigationContext> new_context =
      StartNavigation(GURL(kOtherURL));
  proxy_service_->RunDeferredReply();

  ASSERT_TRUE(credentials_future_.IsReady());
  EXPECT_TRUE(IsCancellationError(credentials_future_.Get<2>()));
  EXPECT_FALSE(error_service_->TakeDisguisedError(context->GetNavigationId())
                   .has_value());
  EXPECT_FALSE(
      error_service_->TakeDisguisedError(new_context->GetNavigationId())
          .has_value());
}

// Test that a challenge resolved after its WebState was destroyed drops the
// error recorded for the WebState's navigation.
TEST_F(ProxyServiceControllerTest, ResolvedAfterWebStateDestroyedDropsError) {
  base::HistogramTester histogram_tester;
  proxy_service_->SetDecision(Decision::kNeedsCredentials);
  proxy_service_->SetFetchResult(CredentialFetchOutcome::kSignInRequired);
  proxy_service_->DeferReply();
  std::unique_ptr<web::FakeWebState> web_state =
      std::make_unique<web::FakeWebState>();
  EnterpriseProxyTabHelper::CreateForWebState(
      web_state.get(), error_service_.get(),
      /*proxy_configuration_provider=*/nullptr);
  web::FakeNavigationContext context;
  context.SetUrl(GURL(base::SysNSStringToUTF8(kDestinationURL)));
  context.SetIsSameDocument(false);
  web_state->OnNavigationStarted(&context);

  ASSERT_TRUE(controller_->MaybeHandleProxyAuthChallenge(
      web_state.get(), MakeProxyProtectionSpace(), /*proposed_credential=*/nil,
      Make407Response(), credentials_future_.GetCallback()));
  web_state.reset();
  proxy_service_->RunDeferredReply();

  ASSERT_TRUE(credentials_future_.IsReady());
  EXPECT_TRUE(IsCancellationError(credentials_future_.Get<2>()));
  EXPECT_FALSE(error_service_->TakeDisguisedError(context.GetNavigationId())
                   .has_value());
  histogram_tester.ExpectUniqueSample(
      kProxyAuthChallengeResultHistogram,
      SecureGatewayProxyAuthChallengeResult::kErrorDropped, 1);
}

// Fixture for the startup gate tests, which require dynamic proxy routing, and
// so iOS 18.1+. Each test sets its expectations on `mock_proxy_service_` before
// creating the controller under test with `CreateController()`. When
// default-constructed, leaves `kEnterpriseProxyStartupGate` in its default
// state.
class ProxyServiceControllerDefaultStartupGateTest
    : public ProxyServiceControllerTest {
 public:
  explicit ProxyServiceControllerDefaultStartupGateTest(
      const std::vector<base::test::FeatureRef>& extra_enabled_features = {},
      const std::vector<base::test::FeatureRef>& disabled_features = {})
      : ProxyServiceControllerTest(extra_enabled_features, disabled_features) {}

 protected:
  void SetUp() override {
    ProxyServiceControllerTest::SetUp();
    if (!@available(iOS 18.1, *)) {
      GTEST_SKIP() << "Dynamic proxy routing requires iOS 18.1+.";
    }
  }

  // Creates the controller under test, observing `mock_proxy_service_` and
  // handing its rules to `gate_provider_`.
  ProxyServiceController& CreateController() {
    return gate_controller_.emplace(&mock_proxy_service_, &gate_error_service_,
                                    &gate_provider_);
  }

  NiceMock<enterprise_net::MockEnterpriseProxyService> mock_proxy_service_;
  enterprise_net::EnterpriseProxyErrorService gate_error_service_{
      &mock_proxy_service_};
  TestProxyConfigurationProvider gate_provider_{personal_profile_};
  // Declared last so that it is destroyed before the objects it observes.
  std::optional<ProxyServiceController> gate_controller_;
};

// Fixture for the startup gate tests with `kEnterpriseProxyStartupGate`
// enabled.
class ProxyServiceControllerStartupGateTest
    : public ProxyServiceControllerDefaultStartupGateTest {
 public:
  ProxyServiceControllerStartupGateTest()
      : ProxyServiceControllerDefaultStartupGateTest(
            /*extra_enabled_features=*/{kEnterpriseProxyStartupGate}) {}
};

// Fixture for the startup gate tests with `kEnterpriseProxyStartupGate`
// disabled.
class ProxyServiceControllerDisabledStartupGateTest
    : public ProxyServiceControllerDefaultStartupGateTest {
 public:
  ProxyServiceControllerDisabledStartupGateTest()
      : ProxyServiceControllerDefaultStartupGateTest(
            /*extra_enabled_features=*/{},
            /*disabled_features=*/{kEnterpriseProxyStartupGate}) {}
};

// Tests that no startup gate is created when the initial config is not in
// progress (no valid policy entry).
TEST_F(ProxyServiceControllerStartupGateTest, NoStartupGateWithoutValidPolicy) {
  EXPECT_CALL(mock_proxy_service_, GetDynamicRoutingConfig())
      .WillOnce(Return(net::ProxyConfig::DynamicRoutingConfig{}));
  EXPECT_CALL(mock_proxy_service_, HasDomainsPendingInitialRules()).Times(0);

  EXPECT_EQ(CreateController().GetStartupGate(), nullptr);
}

// Tests that `kEnterpriseProxyStartupGate` is enabled by default without
// feature overrides.
TEST_F(ProxyServiceControllerDefaultStartupGateTest,
       StartupGateEnabledByDefault) {
  EXPECT_CALL(mock_proxy_service_, GetDynamicRoutingConfig())
      .WillOnce(
          Return(CreateInProgressRoutingConfig(kFirstDestinationPattern)));
  EXPECT_CALL(mock_proxy_service_, HasDomainsPendingInitialRules())
      .WillOnce(Return(false));

  EXPECT_NE(CreateController().GetStartupGate(), nullptr);
  ASSERT_EQ(gate_provider_.rules().size(), 1u);
  EXPECT_EQ(gate_provider_.rules()[0].match_domains,
            std::vector<std::string>{std::string(kFirstDestinationPattern)});
}

// Tests that no startup gate is created when `kEnterpriseProxyStartupGate` is
// disabled, even if a valid policy entry is refreshing at startup, while
// initial cached rules are still forwarded to the provider.
TEST_F(ProxyServiceControllerDisabledStartupGateTest,
       NoStartupGateWhenKillSwitchDisabled) {
  EXPECT_CALL(mock_proxy_service_, GetDynamicRoutingConfig())
      .WillOnce(
          Return(CreateInProgressRoutingConfig(kFirstDestinationPattern)));
  EXPECT_CALL(mock_proxy_service_, HasDomainsPendingInitialRules()).Times(0);

  EXPECT_EQ(CreateController().GetStartupGate(), nullptr);
  ASSERT_EQ(gate_provider_.rules().size(), 1u);
  EXPECT_EQ(gate_provider_.rules()[0].match_domains,
            std::vector<std::string>{std::string(kFirstDestinationPattern)});
}

// Tests that when all domains have cached rules at startup, a closed gate is
// created and opens as soon as the initial push is applied, recording
// `CachedRules` metrics.
TEST_F(ProxyServiceControllerStartupGateTest,
       StartupGateOpensWhenCachedRulesApplied) {
  base::HistogramTester histogram_tester;
  EXPECT_CALL(mock_proxy_service_, GetDynamicRoutingConfig())
      .WillOnce(
          Return(CreateInProgressRoutingConfig(kFirstDestinationPattern)));
  EXPECT_CALL(mock_proxy_service_, HasDomainsPendingInitialRules())
      .WillOnce(Return(false));

  EnterpriseProxyStartupGate* gate = CreateController().GetStartupGate();
  ASSERT_NE(gate, nullptr);
  EXPECT_FALSE(gate->IsOpen());

  gate_provider_.ApplyProxyConfigurations();
  EXPECT_TRUE(gate->IsOpen());
  histogram_tester.ExpectUniqueSample(
      kStartupGateOpenReasonHistogram,
      EnterpriseProxyStartupGate::OpenReason::kRulesApplied, 1);
  histogram_tester.ExpectTotalCount(kStartupGateTimeToOpenCachedHistogram, 1);
}

// Tests that without cached rules, the gate stays closed when the empty initial
// push is applied and opens once the post-fetch push is applied.
TEST_F(ProxyServiceControllerStartupGateTest,
       StartupGateWaitsForFetchWithoutCachedRules) {
  base::HistogramTester histogram_tester;
  EXPECT_CALL(mock_proxy_service_, GetDynamicRoutingConfig())
      .WillOnce(Return(CreateInProgressEmptyRoutingConfig()))
      .WillOnce(Return(CreateSampleRoutingConfig(kFirstDestinationPattern)));
  EXPECT_CALL(mock_proxy_service_, HasDomainsPendingInitialRules())
      .WillOnce(Return(true))
      .WillOnce(Return(false));

  EnterpriseProxyStartupGate* gate = CreateController().GetStartupGate();
  ASSERT_NE(gate, nullptr);
  gate_provider_.ApplyProxyConfigurations();
  EXPECT_FALSE(gate->IsOpen());

  mock_proxy_service_.NotifyObservers();
  EXPECT_FALSE(gate->IsOpen());

  gate_provider_.ApplyProxyConfigurations();
  EXPECT_TRUE(gate->IsOpen());
  histogram_tester.ExpectTotalCount(kStartupGateTimeToOpenNoCachedHistogram, 1);
}

// Tests that when only a subset of configured PvDs has cached rules at startup,
// the gate stays closed when the partial initial push is applied, records
// `NoCachedRules`, and opens once the remaining PvD finishes fetching.
TEST_F(ProxyServiceControllerStartupGateTest,
       StartupGateWaitsWhenOnlySomeDomainsHaveCachedRules) {
  base::HistogramTester histogram_tester;
  EXPECT_CALL(mock_proxy_service_, GetDynamicRoutingConfig())
      .WillOnce(Return(CreateInProgressRoutingConfig(kFirstDestinationPattern)))
      .WillOnce(Return(CreateSampleRoutingConfig(kSecondDestinationPattern)));
  EXPECT_CALL(mock_proxy_service_, HasDomainsPendingInitialRules())
      .WillOnce(Return(true))
      .WillOnce(Return(false));

  EnterpriseProxyStartupGate* gate = CreateController().GetStartupGate();
  ASSERT_NE(gate, nullptr);
  gate_provider_.ApplyProxyConfigurations();
  EXPECT_FALSE(gate->IsOpen());

  mock_proxy_service_.NotifyObservers();
  gate_provider_.ApplyProxyConfigurations();
  EXPECT_TRUE(gate->IsOpen());
  histogram_tester.ExpectTotalCount(kStartupGateTimeToOpenCachedHistogram, 0);
  histogram_tester.ExpectTotalCount(kStartupGateTimeToOpenNoCachedHistogram, 1);
}

// Tests that any transient download failure (`kFailedTransient`) on a domain
// without cached rules keeps the gate closed even if another domain already
// supplied rules, and a subsequent successful refresh opens it.
TEST_F(ProxyServiceControllerStartupGateTest,
       StartupGateStaysClosedOnTransientFailureAndOpensOnForcedRefresh) {
  EXPECT_CALL(mock_proxy_service_, GetDynamicRoutingConfig())
      .WillOnce(Return(CreateInProgressEmptyRoutingConfig()))
      .WillOnce(Return(CreateSampleRoutingConfig(kFirstDestinationPattern)))
      .WillOnce(Return(CreateSampleRoutingConfig(kSecondDestinationPattern)));
  EXPECT_CALL(mock_proxy_service_, HasDomainsPendingInitialRules())
      .WillOnce(Return(true))
      .WillOnce(Return(true))
      .WillOnce(Return(false));

  EnterpriseProxyStartupGate* gate = CreateController().GetStartupGate();
  ASSERT_NE(gate, nullptr);

  // One PvD succeeds while another enters `kFailedTransient` with no rules.
  mock_proxy_service_.NotifyObservers();
  gate_provider_.ApplyProxyConfigurations();
  EXPECT_FALSE(gate->IsOpen());

  // Forced refresh succeeds for all domains and applies rules.
  mock_proxy_service_.NotifyObservers();
  gate_provider_.ApplyProxyConfigurations();
  EXPECT_TRUE(gate->IsOpen());
}

// Tests that an empty rule set opens the gate once applied when no domain is
// pending initial rules anymore, e.g. after a final download failure
// (`kFailedBlocked`) or after the policy is removed while waiting.
TEST_F(ProxyServiceControllerStartupGateTest,
       StartupGateOpensWhenEmptyConfigBecomesComplete) {
  EXPECT_CALL(mock_proxy_service_, GetDynamicRoutingConfig())
      .WillOnce(Return(CreateInProgressEmptyRoutingConfig()))
      .WillOnce(Return(net::ProxyConfig::DynamicRoutingConfig{}));
  EXPECT_CALL(mock_proxy_service_, HasDomainsPendingInitialRules())
      .WillOnce(Return(true))
      .WillOnce(Return(false));

  EnterpriseProxyStartupGate* gate = CreateController().GetStartupGate();
  ASSERT_NE(gate, nullptr);

  mock_proxy_service_.NotifyObservers();
  gate_provider_.ApplyProxyConfigurations();
  EXPECT_TRUE(gate->IsOpen());
}

// Tests that a complete push superseded by an incomplete push before being
// applied does not open the gate.
TEST_F(ProxyServiceControllerStartupGateTest,
       StartupGateIgnoresSupersededCompletePush) {
  EXPECT_CALL(mock_proxy_service_, GetDynamicRoutingConfig())
      .WillOnce(Return(CreateInProgressRoutingConfig(kFirstDestinationPattern)))
      .WillOnce(Return(CreateInProgressEmptyRoutingConfig()));
  EXPECT_CALL(mock_proxy_service_, HasDomainsPendingInitialRules())
      .WillOnce(Return(false))
      .WillOnce(Return(true));

  EnterpriseProxyStartupGate* gate = CreateController().GetStartupGate();
  ASSERT_NE(gate, nullptr);
  const web::ProxyConfigurationProvider::RequestId superseded_id =
      gate_provider_.last_request_id();

  // Policy entry edited before the first push was applied: new push is empty
  // and in progress.
  mock_proxy_service_.NotifyObservers();

  gate_provider_.SimulateConfigurationApplied(superseded_id);
  EXPECT_FALSE(gate->IsOpen());
  gate_provider_.ApplyProxyConfigurations();
  EXPECT_FALSE(gate->IsOpen());
}

// Tests that a notification carrying an older request ID does not open the
// gate.
TEST_F(ProxyServiceControllerStartupGateTest,
       StartupGateIgnoresOlderRequestId) {
  EXPECT_CALL(mock_proxy_service_, GetDynamicRoutingConfig())
      .WillOnce(Return(CreateInProgressEmptyRoutingConfig()))
      .WillOnce(Return(CreateSampleRoutingConfig(kFirstDestinationPattern)));
  EXPECT_CALL(mock_proxy_service_, HasDomainsPendingInitialRules())
      .WillOnce(Return(true))
      .WillOnce(Return(false));

  EnterpriseProxyStartupGate* gate = CreateController().GetStartupGate();
  ASSERT_NE(gate, nullptr);
  const web::ProxyConfigurationProvider::RequestId older_id =
      gate_provider_.last_request_id();

  mock_proxy_service_.NotifyObservers();

  gate_provider_.SimulateConfigurationApplied(older_id);
  EXPECT_FALSE(gate->IsOpen());

  gate_provider_.ApplyProxyConfigurations();
  EXPECT_TRUE(gate->IsOpen());
}

// Tests that the startup gate opens when its deadline expires.
TEST_F(ProxyServiceControllerStartupGateTest, StartupGateOpensAtDeadline) {
  base::HistogramTester histogram_tester;
  EXPECT_CALL(mock_proxy_service_, GetDynamicRoutingConfig())
      .WillOnce(Return(CreateInProgressEmptyRoutingConfig()));
  EXPECT_CALL(mock_proxy_service_, HasDomainsPendingInitialRules())
      .WillOnce(Return(true));

  EnterpriseProxyStartupGate* gate = CreateController().GetStartupGate();
  ASSERT_NE(gate, nullptr);

  task_environment_.FastForwardBy(EnterpriseProxyStartupGate::kDeadline);
  EXPECT_TRUE(gate->IsOpen());
  histogram_tester.ExpectUniqueSample(
      kStartupGateOpenReasonHistogram,
      EnterpriseProxyStartupGate::OpenReason::kDeadline, 1);
}

// Tests that after a deadline open, the controller keeps tracking until a
// complete rule set is applied (recording `TimeToRulesApplied`), and stops
// tracking afterwards.
TEST_F(ProxyServiceControllerStartupGateTest,
       StartupGateRecordsLateRulesAfterDeadlineAndStopsTracking) {
  base::HistogramTester histogram_tester;
  EXPECT_CALL(mock_proxy_service_, GetDynamicRoutingConfig())
      .WillOnce(Return(CreateInProgressEmptyRoutingConfig()))
      .WillOnce(Return(CreateSampleRoutingConfig(kFirstDestinationPattern)))
      .WillOnce(Return(net::ProxyConfig::DynamicRoutingConfig{}));
  EXPECT_CALL(mock_proxy_service_, HasDomainsPendingInitialRules())
      .WillOnce(Return(true))
      .WillOnce(Return(false));

  EnterpriseProxyStartupGate* gate = CreateController().GetStartupGate();
  ASSERT_NE(gate, nullptr);

  task_environment_.FastForwardBy(EnterpriseProxyStartupGate::kDeadline);
  ASSERT_TRUE(gate->IsOpen());

  task_environment_.FastForwardBy(base::Seconds(4));
  mock_proxy_service_.NotifyObservers();
  gate_provider_.ApplyProxyConfigurations();

  histogram_tester.ExpectUniqueTimeSample(
      kStartupGateTimeToRulesAppliedNoCachedHistogram,
      EnterpriseProxyStartupGate::kDeadline + base::Seconds(4), 1);

  // Tracking stopped: subsequent pushes do not query
  // `HasDomainsPendingInitialRules()`.
  mock_proxy_service_.NotifyObservers();
  gate_provider_.ApplyProxyConfigurations();
}

// Tests that `HasDomainsPendingInitialRules()` is queried once on construction
// and not queried again once a complete rule set has been applied.
TEST_F(ProxyServiceControllerStartupGateTest,
       DomainsPendingInitialRulesNotQueriedAfterCompleteRulesApplied) {
  EXPECT_CALL(mock_proxy_service_, GetDynamicRoutingConfig())
      .WillOnce(Return(CreateInProgressRoutingConfig(kFirstDestinationPattern)))
      .WillOnce(Return(net::ProxyConfig::DynamicRoutingConfig{}));
  EXPECT_CALL(mock_proxy_service_, HasDomainsPendingInitialRules())
      .WillOnce(Return(false));

  EnterpriseProxyStartupGate* gate = CreateController().GetStartupGate();
  ASSERT_NE(gate, nullptr);
  gate_provider_.ApplyProxyConfigurations();
  ASSERT_TRUE(gate->IsOpen());

  mock_proxy_service_.NotifyObservers();
  gate_provider_.ApplyProxyConfigurations();
}

// Tests that `Shutdown()` while waiting destroys the startup gate and drops the
// configuration-applied subscription.
TEST_F(ProxyServiceControllerStartupGateTest,
       ShutdownWhileWaitingDestroysStartupGate) {
  base::HistogramTester histogram_tester;
  EXPECT_CALL(mock_proxy_service_, GetDynamicRoutingConfig())
      .WillOnce(Return(CreateInProgressEmptyRoutingConfig()));
  EXPECT_CALL(mock_proxy_service_, HasDomainsPendingInitialRules())
      .WillOnce(Return(true));

  ProxyServiceController& controller = CreateController();
  ASSERT_NE(controller.GetStartupGate(), nullptr);

  controller.Shutdown();

  EXPECT_EQ(controller.GetStartupGate(), nullptr);
  gate_provider_.ApplyProxyConfigurations();
  task_environment_.FastForwardBy(EnterpriseProxyStartupGate::kDeadline);
  histogram_tester.ExpectTotalCount(kStartupGateOpenReasonHistogram, 0);
}

}  // namespace
