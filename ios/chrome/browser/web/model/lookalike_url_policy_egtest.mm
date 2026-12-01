// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import <TargetConditionals.h>

#import <atomic>
#import <memory>
#import <string>

#import "base/functional/bind.h"
#import "base/memory/ref_counted.h"
#import "base/memory/scoped_refptr.h"
#import "base/strings/stringprintf.h"
#import "base/test/ios/wait_util.h"
#import "base/values.h"
#import "components/omnibox/common/omnibox_features.h"
#import "components/policy/policy_constants.h"
#import "components/strings/grit/components_strings.h"
#import "ios/chrome/browser/policy/model/policy_earl_grey_utils.h"
#import "ios/chrome/browser/web/model/lookalike_url_app_interface.h"
#import "ios/chrome/test/earl_grey/chrome_earl_grey.h"
#import "ios/chrome/test/earl_grey/chrome_test_case.h"
#import "ios/components/security_interstitials/https_only_mode/feature.h"
#import "ios/testing/earl_grey/disabled_test_macros.h"
#import "ios/testing/earl_grey/earl_grey_test.h"
#import "ios/testing/embedded_test_server_handlers.h"
#import "net/base/host_port_pair.h"
#import "net/test/embedded_test_server/embedded_test_server.h"
#import "net/test/embedded_test_server/http_request.h"
#import "net/test/embedded_test_server/request_handler_util.h"
#import "ui/base/l10n/l10n_util.h"
#import "url/gurl.h"

namespace {

constexpr char kLookalikeHost[] = "xn--googl-fsa.com";
#if TARGET_OS_SIMULATOR
constexpr char kLookalikePolicyPagePath[] = "/lookalike_policy.html";

// Increments `counter` whenever `request` targets `kLookalikePolicyPagePath`.
void CountPageRequest(
    scoped_refptr<base::RefCountedData<std::atomic<int>>> counter,
    const net::test_server::HttpRequest& request) {
  if (request.relative_url == kLookalikePolicyPagePath) {
    counter->data.fetch_add(1);
  }
}
#endif  // TARGET_OS_SIMULATOR

}  // namespace

// Tests the `LookalikeWarningAllowlistDomains` enterprise policy against the
// production `LookalikeUrlTabHelper` decider. `_pageRequests` is shared
// cross-thread with `EmbeddedTestServer`'s request monitor callback via atomic
// increments; all other test state is accessed only on the main thread.
@interface LookalikeURLPolicyTestCase : ChromeTestCase {
  std::unique_ptr<net::EmbeddedTestServer> _proxyServer;
  scoped_refptr<base::RefCountedData<std::atomic<int>>> _pageRequests;
  GURL _lookalikeURL;
  std::string _interstitialText;
}
@end

@implementation LookalikeURLPolicyTestCase

#pragma mark - ChromeTestCase

- (AppLaunchConfiguration)appConfigurationForTestCase {
  AppLaunchConfiguration config;
  config.relaunch_policy = NoForceRelaunchAndResetState;
  config.features_disabled.push_back(
      security_interstitials::features::kHttpsUpgrades);
  config.features_disabled.push_back(omnibox::kDefaultTypedNavigationsToHttps);
  return config;
}

- (void)setUp {
  [super setUp];
#if TARGET_OS_SIMULATOR
  _pageRequests =
      base::MakeRefCounted<base::RefCountedData<std::atomic<int>>>();

  net::EmbeddedTestServer::MonitorRequestCallback monitorCallback =
      base::BindRepeating(&CountPageRequest, _pageRequests);
  static constexpr char kLookalikePolicyPageHTML[] =
      "<html><body>Lookalike policy test page</body></html>";
  net::EmbeddedTestServer::HandleRequestCallback pageHandler =
      base::BindRepeating(&net::test_server::HandlePrefixedRequest,
                          kLookalikePolicyPagePath,
                          base::BindRepeating(&testing::HandlePageWithHtml,
                                              kLookalikePolicyPageHTML));

  net::EmbeddedTestServer* testServer = self.testServer;
  testServer->RegisterRequestMonitor(monitorCallback);
  testServer->RegisterRequestHandler(pageHandler);
  GREYAssertTrue(testServer->Start(), @"Test server failed to start.");
  const uint16_t testServerPort = testServer->port();

  _proxyServer = std::make_unique<net::EmbeddedTestServer>();
  __weak __typeof(self) weakSelf = self;
  [self addTeardownBlock:^{
    [weakSelf resetProxyServer];
  }];
  _proxyServer->RegisterRequestMonitor(monitorCallback);
  _proxyServer->RegisterRequestHandler(pageHandler);
  _proxyServer->EnableConnectProxy(
      {net::HostPortPair(kLookalikeHost, testServerPort)});
  GREYAssertTrue(_proxyServer->Start(), @"Proxy test server failed to start.");

  [LookalikeUrlAppInterface setUpBlankSafetyTipConfig];
  [self addTeardownBlock:^{
    [LookalikeUrlAppInterface resetSafetyTipConfig];
  }];
  _lookalikeURL =
      GURL(base::StringPrintf("http://%s:%d%s", kLookalikeHost, testServerPort,
                              kLookalikePolicyPagePath));
  _interstitialText =
      l10n_util::GetStringUTF8(IDS_LOOKALIKE_URL_PRIMARY_PARAGRAPH);
#endif  // TARGET_OS_SIMULATOR
}

#pragma mark - Tests

// Tests that navigating to a lookalike URL shows the lookalike warning
// interstitial when `LookalikeWarningAllowlistDomains` is unset.
- (void)testLookalikeWarningShownWhenPolicyUnset {
#if !TARGET_OS_SIMULATOR
  EARL_GREY_TEST_SKIPPED(@"Proxy routing is only testable on simulators.");
#endif
  [self loadLookalikeURLThroughProxy];
  [ChromeEarlGrey waitForWebStateContainingText:_interstitialText];
}

// Tests that navigating to a lookalike URL loads the page without an
// interstitial when its domain is listed in `LookalikeWarningAllowlistDomains`.
- (void)testLookalikeAllowedWhenPolicyAllowlisted {
#if !TARGET_OS_SIMULATOR
  EARL_GREY_TEST_SKIPPED(@"Proxy routing is only testable on simulators.");
#endif
  static constexpr char kLookalikePolicyPageText[] =
      "Lookalike policy test page";
  policy_test_utils::SetPolicy(
      base::Value(base::ListValue().Append(kLookalikeHost)),
      policy::key::kLookalikeWarningAllowlistDomains);

  [self loadLookalikeURLThroughProxy];
  [ChromeEarlGrey waitForWebStateContainingText:kLookalikePolicyPageText];
  [ChromeEarlGrey waitForWebStateNotContainingText:_interstitialText];
}

// Tests that navigating to a lookalike URL still shows the lookalike warning
// interstitial when `LookalikeWarningAllowlistDomains` only lists another
// domain.
- (void)testLookalikePolicyUnlistedHostStillWarns {
#if !TARGET_OS_SIMULATOR
  EARL_GREY_TEST_SKIPPED(@"Proxy routing is only testable on simulators.");
#endif
  static constexpr char kUnlistedHost[] = "example.com";
  policy_test_utils::SetPolicy(
      base::Value(base::ListValue().Append(kUnlistedHost)),
      policy::key::kLookalikeWarningAllowlistDomains);

  [self loadLookalikeURLThroughProxy];
  [ChromeEarlGrey waitForWebStateContainingText:_interstitialText];
}

#pragma mark - Private

#if TARGET_OS_SIMULATOR
// Shuts down and destroys `_proxyServer` in the test runner process.
- (void)resetProxyServer {
  _proxyServer.reset();
}
#endif  // TARGET_OS_SIMULATOR

// Routes `kLookalikeHost` through `_proxyServer`, starts loading
// `_lookalikeURL`, and asserts that the request reached the test servers.
- (void)loadLookalikeURLThroughProxy {
  [LookalikeUrlAppInterface routeHost:@(kLookalikeHost)
               throughHTTPProxyAtPort:_proxyServer->port()];
  [self addTeardownBlock:^{
    [LookalikeUrlAppInterface clearProxyConfiguration];
  }];
  [ChromeEarlGrey loadURL:_lookalikeURL waitForCompletion:NO];
  scoped_refptr<base::RefCountedData<std::atomic<int>>> pageRequests =
      _pageRequests;
  GREYAssertTrue(base::test::ios::WaitUntilConditionOrTimeout(
                     base::test::ios::kWaitForPageLoadTimeout,
                     ^{
                       return pageRequests->data.load() > 0;
                     }),
                 @"The lookalike request never reached the test servers "
                 @"(proxy bypassed).");
}

@end
