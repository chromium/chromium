// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/enterprise/proxy/model/enterprise_proxy_tab_helper.h"

#import <Foundation/Foundation.h>

#import <memory>
#import <optional>
#import <string_view>
#import <utility>

#import "base/ios/ns_error_util.h"
#import "base/memory/raw_ptr.h"
#import "base/strings/sys_string_conversions.h"
#import "base/test/bind.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/scoped_feature_list.h"
#import "base/test/task_environment.h"
#import "base/test/test_future.h"
#import "base/time/time.h"
#import "components/enterprise/net/core/enterprise_proxy_error_data.h"
#import "components/enterprise/net/core/enterprise_proxy_error_service.h"
#import "components/enterprise/net/core/mock_enterprise_proxy_service.h"
#import "ios/chrome/browser/enterprise/proxy/model/enterprise_proxy_error.h"
#import "ios/chrome/browser/enterprise/proxy/model/enterprise_proxy_startup_gate.h"
#import "ios/chrome/browser/enterprise/proxy/model/fake_enterprise_proxy_tab_helper_delegate.h"
#import "ios/chrome/browser/enterprise/proxy/model/fake_proxy_configuration_provider.h"
#import "ios/chrome/browser/enterprise/proxy/model/features.h"
#import "ios/net/protocol_handler_util.h"
#import "ios/web/public/navigation/https_upgrade_type.h"
#import "ios/web/public/navigation/web_state_policy_decider.h"
#import "ios/web/public/test/fakes/fake_browser_state.h"
#import "ios/web/public/test/fakes/fake_navigation_context.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "net/base/net_errors.h"
#import "net/log/net_log_with_source.h"
#import "testing/gmock/include/gmock/gmock.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "ui/base/page_transition_types.h"
#import "url/gurl.h"

namespace {

constexpr char kStartHost[] = "start.example.com";
constexpr char kStartURL[] = "https://start.example.com/";
constexpr char kHttpURL[] = "http://plain.example.com/";
constexpr char kRedirectURL[] = "https://redirect.example.com/";
constexpr char kOtherURL[] = "https://other.example.com/";
constexpr char kProxyURL[] = "https://proxy.example.com/";
constexpr int kDisguisedErrorCode = 403;
constexpr char kPageLoadResultRoutedHistogram[] =
    "Enterprise.SecureGateway.PageLoadResult.Routed";
constexpr char kPageLoadResultDirectHistogram[] =
    "Enterprise.SecureGateway.PageLoadResult.Direct";
constexpr char kPageLoadNetErrorRoutedHistogram[] =
    "Enterprise.SecureGateway.PageLoadNetError.Routed";
constexpr char kPageLoadNetErrorDirectHistogram[] =
    "Enterprise.SecureGateway.PageLoadNetError.Direct";

// Navigation context of a navigation whose HTTPS upgrade failed.
class FailedHttpsUpgradeNavigationContext : public web::FakeNavigationContext {
 public:
  // web::FakeNavigationContext:
  web::HttpsUpgradeType GetFailedHttpsUpgradeType() const override {
    return web::HttpsUpgradeType::kHttpsOnlyMode;
  }
};

// Returns the error of a navigation that failed with the Secure Gateway error.
NSError* CreateSecureGatewayError() {
  return base::ios::ErrorWithAppendedUnderlyingError(
      [NSError errorWithDomain:NSURLErrorDomain
                          code:NSURLErrorUserCancelledAuthentication
                      userInfo:nil],
      [NSError errorWithDomain:kEnterpriseProxyErrorDomain
                          code:1
                      userInfo:nil]);
}

// Returns the error of a navigation that failed with `net_error`.
NSError* CreateNetError(int net_error) {
  return base::ios::ErrorWithAppendedUnderlyingError(
      [NSError errorWithDomain:NSURLErrorDomain
                          code:NSURLErrorCannotConnectToHost
                      userInfo:nil],
      [NSError errorWithDomain:net::kNSErrorDomain
                          code:net_error
                      userInfo:nil]);
}

constexpr std::string_view kHeldNavigationsHistogram =
    "Enterprise.SecureGateway.StartupGate.HeldNavigations";
constexpr std::string_view kBypassedNavigationsHistogram =
    "Enterprise.SecureGateway.StartupGate.BypassedNavigations";
constexpr std::string_view kHoldDurationHistogram =
    "Enterprise.SecureGateway.StartupGate.HoldDuration";

using RuleCacheState = EnterpriseProxyStartupGate::RuleCacheState;

// Simulates an async `WebStatePolicyDecider` whose callback is held in an
// external service outliving the `WebState`.
class CallbackRetainingDecider : public web::WebStatePolicyDecider {
 public:
  CallbackRetainingDecider(web::WebState* web_state,
                           PolicyDecisionCallback* out_callback)
      : web::WebStatePolicyDecider(web_state), out_callback_(out_callback) {}

  void ShouldAllowRequest(NSURLRequest*,
                          RequestInfo,
                          PolicyDecisionCallback callback) override {
    *out_callback_ = std::move(callback);
  }

 private:
  raw_ptr<PolicyDecisionCallback> out_callback_;
};

}  // namespace

class EnterpriseProxyTabHelperTest : public PlatformTest {
 protected:
  EnterpriseProxyTabHelperTest() {
    EnterpriseProxyTabHelper::CreateForWebState(&web_state_, &error_service_,
                                                &proxy_configuration_provider_);
    tab_helper_ = EnterpriseProxyTabHelper::FromWebState(&web_state_);
  }

  // Creates a `FakeWebState` whose `EnterpriseProxyTabHelper` is wired to
  // `gate` (which may be null).
  std::unique_ptr<web::FakeWebState> CreateWebStateWithGate(
      EnterpriseProxyStartupGate* gate) {
    auto web_state = std::make_unique<web::FakeWebState>();
    EnterpriseProxyTabHelper::CreateForWebState(
        web_state.get(), &error_service_, &proxy_configuration_provider_, gate);
    return web_state;
  }

  // Asks `web_state` whether `url` may load and forwards the aggregated
  // decision to `decision_future`.
  void AskShouldAllowRequest(
      web::FakeWebState& web_state,
      std::string_view url,
      bool target_frame_is_main,
      base::test::TestFuture<web::WebStatePolicyDecider::PolicyDecision>&
          decision_future) {
    web_state.ShouldAllowRequest(
        [NSURLRequest
            requestWithURL:[NSURL URLWithString:base::SysUTF8ToNSString(url)]],
        web::WebStatePolicyDecider::RequestInfo(
            ui::PAGE_TRANSITION_TYPED, target_frame_is_main,
            /*target_frame_is_cross_origin=*/false,
            /*target_window_is_cross_origin=*/false,
            /*is_user_initiated=*/true,
            /*user_tapped_recently=*/false,
            /*source_frame_origin=*/std::nullopt),
        decision_future.GetCallback());
  }

  // Asks `web_state` whether a response for `url` may proceed and writes the
  // aggregated decision into `out_decision` when it arrives.
  void AskShouldAllowResponse(
      web::FakeWebState& web_state,
      std::string_view url,
      bool for_main_frame,
      std::optional<web::WebStatePolicyDecider::PolicyDecision>& out_decision) {
    NSURLResponse* response = [[NSURLResponse alloc]
                  initWithURL:[NSURL URLWithString:base::SysUTF8ToNSString(url)]
                     MIMEType:@"text/html"
        expectedContentLength:0
             textEncodingName:nil];
    web_state.ShouldAllowResponse(
        response, web::WebStatePolicyDecider::ResponseInfo(for_main_frame),
        base::BindLambdaForTesting(
            [&out_decision](
                web::WebStatePolicyDecider::PolicyDecision decision) {
              out_decision = decision;
            }));
  }

  // Returns a cross-document navigation context for `url`.
  std::unique_ptr<web::FakeNavigationContext> CreateNavigationContext(
      const GURL& url) {
    auto context = std::make_unique<web::FakeNavigationContext>();
    context->SetWebState(&web_state_);
    context->SetUrl(url);
    context->SetIsSameDocument(false);
    return context;
  }

  // Records a disguised error for `navigation_id` in `error_service_`.
  void RecordDisguisedError(int64_t navigation_id) {
    error_service_.RecordDisguisedError(
        navigation_id,
        enterprise_net::EnterpriseProxyErrorData(
            GURL(kStartURL), GURL(kProxyURL), kDisguisedErrorCode),
        net::NetLogWithSource());
  }

  // Starts and finishes a navigation to `url` in `web_state`, which commits,
  // or fails with `error` if it isn't nil.
  void LoadPage(web::FakeWebState& web_state,
                const GURL& url,
                NSError* error = nil) {
    std::unique_ptr<web::FakeNavigationContext> context =
        CreateNavigationContext(url);
    context->SetWebState(&web_state);
    web_state.OnNavigationStarted(context.get());
    context->SetError(error);
    context->SetHasCommitted(true);
    web_state.OnNavigationFinished(context.get());
  }

  // Starts and finishes a navigation to `url` in `web_state_`, which commits,
  // or fails with `error` if it isn't nil.
  void LoadPage(const GURL& url, NSError* error = nil) {
    LoadPage(web_state_, url, error);
  }

  web::WebTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  base::HistogramTester histogram_tester_;
  testing::NiceMock<enterprise_net::MockEnterpriseProxyService> proxy_service_;
  enterprise_net::EnterpriseProxyErrorService error_service_{&proxy_service_};
  web::FakeBrowserState browser_state_;
  // Outlive `web_state_`, whose tab helper points to them.
  FakeProxyConfigurationProvider proxy_configuration_provider_{&browser_state_};
  FakeEnterpriseProxyTabHelperDelegate delegate_;
  web::FakeWebState web_state_;
  raw_ptr<EnterpriseProxyTabHelper> tab_helper_ = nullptr;
};

// Fixture for the tests of a `WebState` whose `EnterpriseProxyTabHelper` is
// wired to a closed startup gate.
class EnterpriseProxyTabHelperClosedGateTest
    : public EnterpriseProxyTabHelperTest {
 protected:
  EnterpriseProxyStartupGate gate_{RuleCacheState::kNoCachedRules};
  // Declared after `gate_` so that it is destroyed first.
  std::unique_ptr<web::FakeWebState> gated_web_state_ =
      CreateWebStateWithGate(&gate_);
};

// Test that no navigation is pending before any navigation starts.
TEST_F(EnterpriseProxyTabHelperTest, NoPendingNavigationInitially) {
  EXPECT_FALSE(tab_helper_->pending_navigation_id().has_value());
  EXPECT_TRUE(tab_helper_->pending_navigation_url().is_empty());
}

// Test that starting a cross-document navigation records its ID and URL.
TEST_F(EnterpriseProxyTabHelperTest, TracksNavigationOnStart) {
  std::unique_ptr<web::FakeNavigationContext> context =
      CreateNavigationContext(GURL(kStartURL));
  web_state_.OnNavigationStarted(context.get());

  EXPECT_EQ(tab_helper_->pending_navigation_id(), context->GetNavigationId());
  EXPECT_EQ(tab_helper_->pending_navigation_url(), GURL(kStartURL));
}

// Test that same-document navigations are not tracked.
TEST_F(EnterpriseProxyTabHelperTest, IgnoresSameDocumentNavigation) {
  std::unique_ptr<web::FakeNavigationContext> context =
      CreateNavigationContext(GURL(kStartURL));
  context->SetIsSameDocument(true);
  web_state_.OnNavigationStarted(context.get());

  EXPECT_FALSE(tab_helper_->pending_navigation_id().has_value());
  EXPECT_TRUE(tab_helper_->pending_navigation_url().is_empty());
}

// Test that a server redirect updates the pending URL and keeps the ID.
TEST_F(EnterpriseProxyTabHelperTest, FollowsRedirects) {
  std::unique_ptr<web::FakeNavigationContext> context =
      CreateNavigationContext(GURL(kStartURL));
  web_state_.OnNavigationStarted(context.get());

  context->SetUrl(GURL(kRedirectURL));
  web_state_.OnNavigationRedirected(context.get());

  EXPECT_EQ(tab_helper_->pending_navigation_id(), context->GetNavigationId());
  EXPECT_EQ(tab_helper_->pending_navigation_url(), GURL(kRedirectURL));
}

// Test that finishing the pending navigation drops its ID and URL.
TEST_F(EnterpriseProxyTabHelperTest, DropsNavigationOnFinish) {
  std::unique_ptr<web::FakeNavigationContext> context =
      CreateNavigationContext(GURL(kStartURL));
  web_state_.OnNavigationStarted(context.get());
  web_state_.OnNavigationFinished(context.get());

  EXPECT_FALSE(tab_helper_->pending_navigation_id().has_value());
  EXPECT_TRUE(tab_helper_->pending_navigation_url().is_empty());
}

// Test that a newer navigation replaces the pending one, and that finishing
// or redirecting the older navigation does not affect the newer one.
TEST_F(EnterpriseProxyTabHelperTest, IgnoresStaleNavigationEvents) {
  std::unique_ptr<web::FakeNavigationContext> first_context =
      CreateNavigationContext(GURL(kStartURL));
  web_state_.OnNavigationStarted(first_context.get());

  std::unique_ptr<web::FakeNavigationContext> second_context =
      CreateNavigationContext(GURL(kOtherURL));
  web_state_.OnNavigationStarted(second_context.get());

  first_context->SetUrl(GURL(kRedirectURL));
  web_state_.OnNavigationRedirected(first_context.get());
  web_state_.OnNavigationFinished(first_context.get());

  EXPECT_EQ(tab_helper_->pending_navigation_id(),
            second_context->GetNavigationId());
  EXPECT_EQ(tab_helper_->pending_navigation_url(), GURL(kOtherURL));
}

// Test that finishing a navigation drops only the disguised error recorded for
// it, including a navigation that was replaced by a newer one.
TEST_F(EnterpriseProxyTabHelperTest, RemovesRecordedErrorOnFinish) {
  std::unique_ptr<web::FakeNavigationContext> first_context =
      CreateNavigationContext(GURL(kStartURL));
  web_state_.OnNavigationStarted(first_context.get());
  std::unique_ptr<web::FakeNavigationContext> second_context =
      CreateNavigationContext(GURL(kOtherURL));
  web_state_.OnNavigationStarted(second_context.get());
  RecordDisguisedError(first_context->GetNavigationId());
  RecordDisguisedError(second_context->GetNavigationId());

  web_state_.OnNavigationFinished(first_context.get());

  EXPECT_FALSE(
      error_service_.TakeDisguisedError(first_context->GetNavigationId())
          .has_value());
  EXPECT_TRUE(
      error_service_.TakeDisguisedError(second_context->GetNavigationId())
          .has_value());

  // Taking the error above removed it, so it is recorded again.
  RecordDisguisedError(second_context->GetNavigationId());
  web_state_.OnNavigationFinished(second_context.get());

  EXPECT_FALSE(
      error_service_.TakeDisguisedError(second_context->GetNavigationId())
          .has_value());
}

// Test that destroying the WebState drops the disguised error recorded for its
// pending navigation, which then never finishes.
TEST_F(EnterpriseProxyTabHelperTest, RemovesPendingNavigationErrorOnDestroy) {
  std::unique_ptr<web::FakeWebState> web_state =
      CreateWebStateWithGate(/*gate=*/nullptr);
  web::FakeNavigationContext context;
  context.SetUrl(GURL(kStartURL));
  context.SetIsSameDocument(false);
  web_state->OnNavigationStarted(&context);
  RecordDisguisedError(context.GetNavigationId());

  web_state.reset();

  EXPECT_FALSE(
      error_service_.TakeDisguisedError(context.GetNavigationId()).has_value());
}

// Tests that the re-sign-in requests are forwarded to the delegate.
TEST_F(EnterpriseProxyTabHelperTest, ForwardsSignInToDelegate) {
  tab_helper_->SetDelegate(&delegate_);

  tab_helper_->SignIn();

  EXPECT_EQ(&delegate_, tab_helper_->delegate());
  EXPECT_EQ(1, delegate_.sign_in_count());
  EXPECT_EQ(&web_state_, delegate_.last_web_state());
}

// Tests that the re-sign-in requests are dropped once the delegate is reset.
TEST_F(EnterpriseProxyTabHelperTest, IgnoresSignInWithoutDelegate) {
  tab_helper_->SetDelegate(&delegate_);
  tab_helper_->SetDelegate(nullptr);

  tab_helper_->SignIn();

  EXPECT_EQ(nullptr, tab_helper_->delegate());
  EXPECT_EQ(0, delegate_.sign_in_count());
}

// Tests that a page load that WebKit proxies is recorded as routed, and the
// others as direct.
TEST_F(EnterpriseProxyTabHelperTest, RecordsPageLoadsByRoute) {
  base::HistogramTester histogram_tester;
  proxy_configuration_provider_.AddProxiedHost(kStartHost);

  LoadPage(GURL(kStartURL));
  LoadPage(GURL(kOtherURL));
  LoadPage(GURL(kRedirectURL));

  histogram_tester.ExpectUniqueSample(kPageLoadResultRoutedHistogram,
                                      SecureGatewayPageLoadResult::kSuccess, 1);
  histogram_tester.ExpectUniqueSample(kPageLoadResultDirectHistogram,
                                      SecureGatewayPageLoadResult::kSuccess, 2);
}

// Tests that a redirected page load is recorded with the route of its final
// URL.
TEST_F(EnterpriseProxyTabHelperTest, RecordsRedirectedPageLoadByFinalURL) {
  base::HistogramTester histogram_tester;
  proxy_configuration_provider_.AddProxiedHost("redirect.example.com");
  std::unique_ptr<web::FakeNavigationContext> context =
      CreateNavigationContext(GURL(kStartURL));
  web_state_.OnNavigationStarted(context.get());
  context->SetUrl(GURL(kRedirectURL));
  web_state_.OnNavigationRedirected(context.get());
  context->SetHasCommitted(true);
  web_state_.OnNavigationFinished(context.get());

  histogram_tester.ExpectUniqueSample(kPageLoadResultRoutedHistogram,
                                      SecureGatewayPageLoadResult::kSuccess, 1);
  histogram_tester.ExpectTotalCount(kPageLoadResultDirectHistogram, 0);
}

// Tests that nothing is recorded when WebKit has no proxy configuration, e.g.
// in a profile without routes.
TEST_F(EnterpriseProxyTabHelperTest, RecordsNothingWithoutProxyConfigurations) {
  base::HistogramTester histogram_tester;

  LoadPage(GURL(kStartURL));

  histogram_tester.ExpectTotalCount(kPageLoadResultRoutedHistogram, 0);
  histogram_tester.ExpectTotalCount(kPageLoadResultDirectHistogram, 0);
}

// Tests that nothing is recorded by a tab helper without a proxy configuration
// provider.
TEST_F(EnterpriseProxyTabHelperTest,
       RecordsNothingWithoutProxyConfigurationProvider) {
  base::HistogramTester histogram_tester;
  web::FakeWebState web_state;
  EnterpriseProxyTabHelper::CreateForWebState(
      &web_state, &error_service_, /*proxy_configuration_provider=*/nullptr);
  LoadPage(web_state, GURL(kStartURL));

  histogram_tester.ExpectTotalCount(kPageLoadResultRoutedHistogram, 0);
  histogram_tester.ExpectTotalCount(kPageLoadResultDirectHistogram, 0);
}

// Tests that a tab helper created without a proxy configuration provider, e.g.
// for a prerendered page, records the results of page loads once it is given
// one, e.g. when the prerendered page becomes a tab.
TEST_F(EnterpriseProxyTabHelperTest,
       RecordsPageLoadsOnceProxyConfigurationProviderIsSet) {
  base::HistogramTester histogram_tester;
  proxy_configuration_provider_.AddProxiedHost(kStartHost);
  web::FakeWebState web_state;
  EnterpriseProxyTabHelper::CreateForWebState(
      &web_state, &error_service_, /*proxy_configuration_provider=*/nullptr);
  EnterpriseProxyTabHelper* tab_helper =
      EnterpriseProxyTabHelper::FromWebState(&web_state);
  LoadPage(web_state, GURL(kStartURL));
  histogram_tester.ExpectTotalCount(kPageLoadResultRoutedHistogram, 0);

  tab_helper->SetProxyConfigurationProvider(&proxy_configuration_provider_);
  LoadPage(web_state, GURL(kStartURL));

  EXPECT_TRUE(tab_helper->RecordsPageLoadResultsForTesting());
  histogram_tester.ExpectUniqueSample(kPageLoadResultRoutedHistogram,
                                      SecureGatewayPageLoadResult::kSuccess, 1);
}

// Tests that nothing is recorded while `kSecureGatewayPageLoadMetrics` is
// disabled.
TEST_F(EnterpriseProxyTabHelperTest, RecordsNothingWhenDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(kSecureGatewayPageLoadMetrics);
  base::HistogramTester histogram_tester;
  proxy_configuration_provider_.AddProxiedHost(kStartHost);

  LoadPage(GURL(kStartURL));
  LoadPage(GURL(kOtherURL), CreateNetError(net::ERR_CONNECTION_REFUSED));

  histogram_tester.ExpectTotalCount(kPageLoadResultRoutedHistogram, 0);
  histogram_tester.ExpectTotalCount(kPageLoadResultDirectHistogram, 0);
  histogram_tester.ExpectTotalCount(kPageLoadNetErrorDirectHistogram, 0);
}

// Tests that a navigation failed with the Secure Gateway error is recorded as
// showing the Secure Gateway error page once it's created for the navigation,
// and as showing the generic error page otherwise.
TEST_F(EnterpriseProxyTabHelperTest, RecordsSecureGatewayErrorPages) {
  base::HistogramTester histogram_tester;
  proxy_configuration_provider_.AddProxiedHost(kStartHost);
  std::unique_ptr<web::FakeNavigationContext> context =
      CreateNavigationContext(GURL(kStartURL));
  web_state_.OnNavigationStarted(context.get());
  tab_helper_->OnSecureGatewayErrorPageCreated(context->GetNavigationId());
  context->SetError(CreateSecureGatewayError());
  web_state_.OnNavigationFinished(context.get());

  histogram_tester.ExpectUniqueSample(
      kPageLoadResultRoutedHistogram,
      SecureGatewayPageLoadResult::kSecureGatewayErrorPage, 1);

  LoadPage(GURL(kStartURL), CreateSecureGatewayError());

  histogram_tester.ExpectBucketCount(
      kPageLoadResultRoutedHistogram,
      SecureGatewayPageLoadResult::kGenericErrorPage, 1);
  histogram_tester.ExpectTotalCount(kPageLoadNetErrorRoutedHistogram, 0);
}

// Tests that a navigation failed with the Secure Gateway error is recorded as
// showing the generic error page when the Secure Gateway error page was created
// for another navigation.
TEST_F(EnterpriseProxyTabHelperTest,
       RecordsGenericErrorPageWhenCreatedForOtherNavigation) {
  base::HistogramTester histogram_tester;
  proxy_configuration_provider_.AddProxiedHost(kStartHost);
  std::unique_ptr<web::FakeNavigationContext> first_context =
      CreateNavigationContext(GURL(kStartURL));
  web_state_.OnNavigationStarted(first_context.get());
  tab_helper_->OnSecureGatewayErrorPageCreated(
      first_context->GetNavigationId());
  std::unique_ptr<web::FakeNavigationContext> second_context =
      CreateNavigationContext(GURL(kStartURL));
  web_state_.OnNavigationStarted(second_context.get());
  second_context->SetError(CreateSecureGatewayError());
  web_state_.OnNavigationFinished(second_context.get());

  histogram_tester.ExpectUniqueSample(
      kPageLoadResultRoutedHistogram,
      SecureGatewayPageLoadResult::kGenericErrorPage, 1);
}

// Tests that a navigation that the web layer finishes a second time, because it
// failed after it committed, is only recorded once, with its first result.
TEST_F(EnterpriseProxyTabHelperTest, RecordsPageLoadOnce) {
  base::HistogramTester histogram_tester;
  proxy_configuration_provider_.AddProxiedHost(kStartHost);
  std::unique_ptr<web::FakeNavigationContext> context =
      CreateNavigationContext(GURL(kStartURL));
  web_state_.OnNavigationStarted(context.get());
  context->SetHasCommitted(true);
  web_state_.OnNavigationFinished(context.get());
  context->SetError(CreateNetError(net::ERR_CONNECTION_RESET));
  web_state_.OnNavigationFinished(context.get());

  histogram_tester.ExpectUniqueSample(kPageLoadResultRoutedHistogram,
                                      SecureGatewayPageLoadResult::kSuccess, 1);
  histogram_tester.ExpectTotalCount(kPageLoadNetErrorRoutedHistogram, 0);
}

// Tests that a navigation failed with a net error is recorded with that net
// error, for both routes.
TEST_F(EnterpriseProxyTabHelperTest, RecordsOtherErrorsWithTheirNetError) {
  base::HistogramTester histogram_tester;
  proxy_configuration_provider_.AddProxiedHost(kStartHost);

  LoadPage(GURL(kStartURL), CreateNetError(net::ERR_CONNECTION_REFUSED));
  LoadPage(GURL(kOtherURL), CreateNetError(net::ERR_NAME_NOT_RESOLVED));

  histogram_tester.ExpectUniqueSample(kPageLoadResultRoutedHistogram,
                                      SecureGatewayPageLoadResult::kNetError,
                                      1);
  histogram_tester.ExpectUniqueSample(kPageLoadNetErrorRoutedHistogram,
                                      -net::ERR_CONNECTION_REFUSED, 1);
  histogram_tester.ExpectUniqueSample(kPageLoadResultDirectHistogram,
                                      SecureGatewayPageLoadResult::kNetError,
                                      1);
  histogram_tester.ExpectUniqueSample(kPageLoadNetErrorDirectHistogram,
                                      -net::ERR_NAME_NOT_RESOLVED, 1);
}

// Tests that a navigation cancelled to show another interstitial, whose error
// isn't a net error, isn't recorded.
TEST_F(EnterpriseProxyTabHelperTest, IgnoresOtherInterstitials) {
  base::HistogramTester histogram_tester;
  proxy_configuration_provider_.AddProxiedHost(kStartHost);

  LoadPage(GURL(kStartURL), base::ios::ErrorWithAppendedUnderlyingError(
                                CreateNetError(net::ERR_FAILED),
                                [NSError errorWithDomain:@"other_interstitial"
                                                    code:1
                                                userInfo:nil]));

  histogram_tester.ExpectTotalCount(kPageLoadResultRoutedHistogram, 0);
  histogram_tester.ExpectTotalCount(kPageLoadNetErrorRoutedHistogram, 0);
}

// Tests that navigations that neither commit nor fail, e.g. cancelled ones and
// downloads, same-document navigations, and back/forward navigations, whose
// page WebKit may restore from its cache, aren't recorded.
TEST_F(EnterpriseProxyTabHelperTest, IgnoresNavigationsWithoutPageLoad) {
  base::HistogramTester histogram_tester;
  proxy_configuration_provider_.AddProxiedHost(kStartHost);
  std::unique_ptr<web::FakeNavigationContext> cancelled_context =
      CreateNavigationContext(GURL(kStartURL));
  web_state_.OnNavigationStarted(cancelled_context.get());
  web_state_.OnNavigationFinished(cancelled_context.get());
  std::unique_ptr<web::FakeNavigationContext> download_context =
      CreateNavigationContext(GURL(kStartURL));
  download_context->SetIsDownload(true);
  web_state_.OnNavigationStarted(download_context.get());
  web_state_.OnNavigationFinished(download_context.get());
  std::unique_ptr<web::FakeNavigationContext> same_document_context =
      CreateNavigationContext(GURL(kStartURL));
  same_document_context->SetIsSameDocument(true);
  same_document_context->SetHasCommitted(true);
  web_state_.OnNavigationStarted(same_document_context.get());
  web_state_.OnNavigationFinished(same_document_context.get());
  std::unique_ptr<web::FakeNavigationContext> back_forward_context =
      CreateNavigationContext(GURL(kStartURL));
  back_forward_context->SetPageTransition(ui::PageTransitionFromInt(
      ui::PAGE_TRANSITION_LINK | ui::PAGE_TRANSITION_FORWARD_BACK));
  back_forward_context->SetHasCommitted(true);
  web_state_.OnNavigationStarted(back_forward_context.get());
  web_state_.OnNavigationFinished(back_forward_context.get());

  histogram_tester.ExpectTotalCount(kPageLoadResultRoutedHistogram, 0);
  histogram_tester.ExpectTotalCount(kPageLoadResultDirectHistogram, 0);
}

// Tests that a navigation whose HTTPS upgrade failed isn't recorded, as it
// falls back to HTTP in another navigation.
TEST_F(EnterpriseProxyTabHelperTest, IgnoresFailedHttpsUpgrades) {
  base::HistogramTester histogram_tester;
  proxy_configuration_provider_.AddProxiedHost(kStartHost);
  FailedHttpsUpgradeNavigationContext context;
  context.SetWebState(&web_state_);
  context.SetUrl(GURL(kStartURL));
  context.SetIsSameDocument(false);
  web_state_.OnNavigationStarted(&context);
  context.SetError(CreateNetError(net::ERR_CONNECTION_REFUSED));
  web_state_.OnNavigationFinished(&context);

  histogram_tester.ExpectTotalCount(kPageLoadResultRoutedHistogram, 0);
  histogram_tester.ExpectTotalCount(kPageLoadNetErrorRoutedHistogram, 0);
}

// Tests that the page loads of URLs that aren't HTTP(S) aren't recorded, even
// when WebKit would proxy their host.
TEST_F(EnterpriseProxyTabHelperTest, IgnoresNonHttpPageLoads) {
  base::HistogramTester histogram_tester;
  proxy_configuration_provider_.AddProxiedHost("newtab");

  LoadPage(GURL("chrome://newtab/"));
  LoadPage(GURL("about:blank"));

  histogram_tester.ExpectTotalCount(kPageLoadResultRoutedHistogram, 0);
  histogram_tester.ExpectTotalCount(kPageLoadResultDirectHistogram, 0);
}

// Tests that main-frame HTTP(S) requests are allowed synchronously when there
// is no startup gate, or when the startup gate is already open.
TEST_F(EnterpriseProxyTabHelperTest,
       AllowsRequestsImmediatelyWithNullOrOpenGate) {
  // Null gate (`web_state_`).
  base::test::TestFuture<web::WebStatePolicyDecider::PolicyDecision>
      null_gate_decision;
  AskShouldAllowRequest(web_state_, kStartURL, /*target_frame_is_main=*/true,
                        null_gate_decision);
  ASSERT_TRUE(null_gate_decision.IsReady());
  EXPECT_TRUE(null_gate_decision.Get().ShouldAllowNavigation());

  // Already-open gate.
  EnterpriseProxyStartupGate gate(RuleCacheState::kCachedRules);
  gate.OnRulesApplied();
  std::unique_ptr<web::FakeWebState> web_state = CreateWebStateWithGate(&gate);

  base::test::TestFuture<web::WebStatePolicyDecider::PolicyDecision>
      open_gate_decision;
  AskShouldAllowRequest(*web_state, kStartURL, /*target_frame_is_main=*/true,
                        open_gate_decision);
  ASSERT_TRUE(open_gate_decision.IsReady());
  EXPECT_TRUE(open_gate_decision.Get().ShouldAllowNavigation());
  histogram_tester_.ExpectUniqueSample(kHeldNavigationsHistogram, 0, 1);
  histogram_tester_.ExpectTotalCount(kHoldDurationHistogram, 0);
}

// Tests that sub-frame requests and non-HTTP(S) schemes are allowed
// synchronously even while the startup gate is closed.
TEST_F(EnterpriseProxyTabHelperClosedGateTest,
       AllowsSubFramesAndNonHttpSchemesWhileGateClosed) {
  base::test::TestFuture<web::WebStatePolicyDecider::PolicyDecision>
      sub_frame_decision;
  AskShouldAllowRequest(*gated_web_state_, kStartURL,
                        /*target_frame_is_main=*/false, sub_frame_decision);
  ASSERT_TRUE(sub_frame_decision.IsReady());
  EXPECT_TRUE(sub_frame_decision.Get().ShouldAllowNavigation());

  for (std::string_view url :
       {"about:blank", "chrome://version", "data:text/html,hi",
        "file:///tmp/test.html", "tel:12345"}) {
    SCOPED_TRACE(url);
    base::test::TestFuture<web::WebStatePolicyDecider::PolicyDecision> decision;
    AskShouldAllowRequest(*gated_web_state_, url, /*target_frame_is_main=*/true,
                          decision);
    ASSERT_TRUE(decision.IsReady());
    EXPECT_TRUE(decision.Get().ShouldAllowNavigation());
  }

  gate_.OnRulesApplied();
  histogram_tester_.ExpectUniqueSample(kHeldNavigationsHistogram, 0, 1);
  histogram_tester_.ExpectTotalCount(kHoldDurationHistogram, 0);
}

// Tests that main-frame HTTP and HTTPS requests are held while the gate is
// closed and released with `Allow` as posted tasks once the gate opens.
TEST_F(EnterpriseProxyTabHelperClosedGateTest,
       HoldsMainFrameHttpAndHttpsRequestsUntilGateOpens) {
  std::unique_ptr<web::FakeWebState> http_web_state =
      CreateWebStateWithGate(&gate_);

  base::test::TestFuture<web::WebStatePolicyDecider::PolicyDecision>
      https_decision;
  AskShouldAllowRequest(*gated_web_state_, kStartURL,
                        /*target_frame_is_main=*/true, https_decision);
  EXPECT_FALSE(https_decision.IsReady());

  task_environment_.FastForwardBy(base::Milliseconds(500));
  base::test::TestFuture<web::WebStatePolicyDecider::PolicyDecision>
      http_decision;
  AskShouldAllowRequest(*http_web_state, kHttpURL,
                        /*target_frame_is_main=*/true, http_decision);
  EXPECT_FALSE(http_decision.IsReady());

  task_environment_.FastForwardBy(base::Milliseconds(1000));
  gate_.OnRulesApplied();
  // Decisions are never released synchronously inside `OnRulesApplied()`.
  EXPECT_FALSE(https_decision.IsReady());
  EXPECT_FALSE(http_decision.IsReady());

  EXPECT_TRUE(https_decision.Get().ShouldAllowNavigation());
  EXPECT_TRUE(http_decision.Get().ShouldAllowNavigation());

  histogram_tester_.ExpectUniqueSample(kHeldNavigationsHistogram, 2, 1);
  histogram_tester_.ExpectTotalCount(kHoldDurationHistogram, 2);
  histogram_tester_.ExpectTimeBucketCount(kHoldDurationHistogram,
                                          base::Milliseconds(1500), 1);
  histogram_tester_.ExpectTimeBucketCount(kHoldDurationHistogram,
                                          base::Milliseconds(1000), 1);
}

// Tests that when a newer main-frame HTTP(S) request arrives while one is
// already held, the older request is answered `Cancel` via a posted task at
// once, and only the newest request is released with `Allow` when the gate
// opens.
TEST_F(EnterpriseProxyTabHelperClosedGateTest,
       NewerRequestCancelsSupersededHeldRequest) {
  base::test::TestFuture<web::WebStatePolicyDecider::PolicyDecision>
      first_decision;
  AskShouldAllowRequest(*gated_web_state_, kStartURL,
                        /*target_frame_is_main=*/true, first_decision);
  EXPECT_FALSE(first_decision.IsReady());

  task_environment_.FastForwardBy(base::Milliseconds(400));
  base::test::TestFuture<web::WebStatePolicyDecider::PolicyDecision>
      second_decision;
  AskShouldAllowRequest(*gated_web_state_, kOtherURL,
                        /*target_frame_is_main=*/true, second_decision);
  // Cancellation of the superseded request is posted, never synchronous.
  EXPECT_FALSE(first_decision.IsReady());
  EXPECT_FALSE(second_decision.IsReady());

  EXPECT_TRUE(first_decision.Get().ShouldCancelNavigation());
  EXPECT_FALSE(second_decision.IsReady());
  ASSERT_FALSE(gate_.IsOpen());

  task_environment_.FastForwardBy(base::Milliseconds(600));
  gate_.OnRulesApplied();

  EXPECT_TRUE(second_decision.Get().ShouldAllowNavigation());
  histogram_tester_.ExpectUniqueSample(kHeldNavigationsHistogram, 2, 1);
  histogram_tester_.ExpectUniqueTimeSample(kHoldDurationHistogram,
                                           base::Milliseconds(600), 1);
}

// Tests that a main-frame document/internal non-HTTP(S) request (`about:`,
// `chrome://`, etc., which takes the fast-path `Allow`) cancels a superseded
// held HTTP(S) request, and that a subsequent HTTP(S) request while the gate is
// still closed is still held and released once.
TEST_F(EnterpriseProxyTabHelperClosedGateTest,
       DocumentSchemeMainFrameRequestCancelsSupersededHeldRequest) {
  base::test::TestFuture<web::WebStatePolicyDecider::PolicyDecision>
      first_decision;
  AskShouldAllowRequest(*gated_web_state_, kStartURL,
                        /*target_frame_is_main=*/true, first_decision);
  ASSERT_FALSE(first_decision.IsReady());

  base::test::TestFuture<web::WebStatePolicyDecider::PolicyDecision>
      blank_decision;
  AskShouldAllowRequest(*gated_web_state_, "about:blank",
                        /*target_frame_is_main=*/true, blank_decision);
  ASSERT_TRUE(blank_decision.IsReady());
  EXPECT_TRUE(blank_decision.Get().ShouldAllowNavigation());
  EXPECT_FALSE(first_decision.IsReady());
  EXPECT_TRUE(first_decision.Get().ShouldCancelNavigation());

  // Hold a second HTTP(S) request, then supersede it with `chrome://newtab`.
  base::test::TestFuture<web::WebStatePolicyDecider::PolicyDecision>
      second_decision;
  AskShouldAllowRequest(*gated_web_state_, kHttpURL,
                        /*target_frame_is_main=*/true, second_decision);
  ASSERT_FALSE(second_decision.IsReady());

  base::test::TestFuture<web::WebStatePolicyDecider::PolicyDecision>
      ntp_decision;
  AskShouldAllowRequest(*gated_web_state_, "chrome://newtab",
                        /*target_frame_is_main=*/true, ntp_decision);
  ASSERT_TRUE(ntp_decision.IsReady());
  EXPECT_TRUE(ntp_decision.Get().ShouldAllowNavigation());
  EXPECT_TRUE(second_decision.Get().ShouldCancelNavigation());
  ASSERT_FALSE(gate_.IsOpen());

  // Another HTTP(S) request while still closed waits on the gate without
  // registering a duplicate wake-up.
  task_environment_.FastForwardBy(base::Milliseconds(300));
  base::test::TestFuture<web::WebStatePolicyDecider::PolicyDecision>
      third_decision;
  AskShouldAllowRequest(*gated_web_state_, kOtherURL,
                        /*target_frame_is_main=*/true, third_decision);
  EXPECT_FALSE(third_decision.IsReady());

  task_environment_.FastForwardBy(base::Milliseconds(700));
  gate_.OnRulesApplied();
  EXPECT_TRUE(third_decision.Get().ShouldAllowNavigation());

  histogram_tester_.ExpectUniqueSample(kHeldNavigationsHistogram, 3, 1);
  histogram_tester_.ExpectUniqueTimeSample(kHoldDurationHistogram,
                                           base::Milliseconds(700), 1);
}

// Tests that external app-scheme requests (`tel:`, `mailto:`) arriving with
// `target_frame_is_main` set are allowed synchronously without canceling an
// in-flight held HTTP(S) request.
TEST_F(EnterpriseProxyTabHelperClosedGateTest,
       ExternalSchemeMainFrameRequestDoesNotCancelHeldRequest) {
  base::test::TestFuture<web::WebStatePolicyDecider::PolicyDecision>
      held_decision;
  AskShouldAllowRequest(*gated_web_state_, kStartURL,
                        /*target_frame_is_main=*/true, held_decision);
  ASSERT_FALSE(held_decision.IsReady());

  for (std::string_view external_url : {"tel:12345", "mailto:a@example.com"}) {
    SCOPED_TRACE(external_url);
    base::test::TestFuture<web::WebStatePolicyDecider::PolicyDecision>
        external_decision;
    AskShouldAllowRequest(*gated_web_state_, external_url,
                          /*target_frame_is_main=*/true, external_decision);
    ASSERT_TRUE(external_decision.IsReady());
    EXPECT_TRUE(external_decision.Get().ShouldAllowNavigation());
    EXPECT_FALSE(held_decision.IsReady());
  }

  task_environment_.FastForwardBy(base::Milliseconds(500));
  gate_.OnRulesApplied();
  EXPECT_TRUE(held_decision.Get().ShouldAllowNavigation());
  histogram_tester_.ExpectUniqueSample(kHeldNavigationsHistogram, 1, 1);
  histogram_tester_.ExpectUniqueTimeSample(kHoldDurationHistogram,
                                           base::Milliseconds(500), 1);
}

// Tests that a main-frame request arriving after the gate opens, before the
// posted wake-up task runs, cancels the superseded held request instead of
// letting the wake-up answer it with `Allow`.
TEST_F(EnterpriseProxyTabHelperClosedGateTest,
       PostOpenMainFrameRequestBeforeWakeUpCancelsSupersededHeldRequest) {
  base::test::TestFuture<web::WebStatePolicyDecider::PolicyDecision>
      first_decision;
  AskShouldAllowRequest(*gated_web_state_, kStartURL,
                        /*target_frame_is_main=*/true, first_decision);
  ASSERT_FALSE(first_decision.IsReady());

  // Gate opens, posting `OnStartupGateOpened()` without running it yet.
  gate_.OnRulesApplied();
  ASSERT_FALSE(first_decision.IsReady());

  base::test::TestFuture<web::WebStatePolicyDecider::PolicyDecision>
      second_decision;
  AskShouldAllowRequest(*gated_web_state_, kOtherURL,
                        /*target_frame_is_main=*/true, second_decision);
  ASSERT_TRUE(second_decision.IsReady());
  EXPECT_TRUE(second_decision.Get().ShouldAllowNavigation());

  base::test::TestFuture<void> wake_up_drained;
  gate_.WaitUntilOpen(wake_up_drained.GetCallback());
  ASSERT_TRUE(wake_up_drained.Wait());

  EXPECT_TRUE(first_decision.Get().ShouldCancelNavigation());
  histogram_tester_.ExpectTotalCount(kHoldDurationHistogram, 0);
}

// Tests that destroying the `WebState` while a request is held explicitly runs
// `Cancel` in `WebStateDestroyed()` (immediately short-circuiting the decision
// tracker even if another async decider retains its callback beyond `WebState`
// destruction), and opening the gate afterwards is a no-op.
TEST_F(EnterpriseProxyTabHelperClosedGateTest,
       DestroyingWebStateWhileHoldingCancelsWithoutCrash) {
  web::WebStatePolicyDecider::PolicyDecisionCallback external_callback;
  std::optional<CallbackRetainingDecider> other_decider(
      std::in_place, gated_web_state_.get(), &external_callback);

  base::test::TestFuture<web::WebStatePolicyDecider::PolicyDecision> decision;
  AskShouldAllowRequest(*gated_web_state_, kStartURL,
                        /*target_frame_is_main=*/true, decision);
  ASSERT_TRUE(external_callback);
  ASSERT_FALSE(decision.IsReady());

  gated_web_state_.reset();
  other_decider.reset();
  // `external_callback` is still alive, proving `WebStateDestroyed()` actively
  // ran `Cancel()` rather than relying on passive callback destruction.
  ASSERT_TRUE(external_callback);
  ASSERT_TRUE(decision.IsReady());
  EXPECT_TRUE(decision.Get().ShouldCancelNavigation());

  base::test::TestFuture<void> gate_opened;
  gate_.WaitUntilOpen(gate_opened.GetCallback());
  gate_.OnRulesApplied();
  ASSERT_TRUE(gate_opened.Wait());

  histogram_tester_.ExpectUniqueSample(kHeldNavigationsHistogram, 1, 1);
  histogram_tester_.ExpectTotalCount(kHoldDurationHistogram, 0);
}

// Tests that a main-frame HTTP(S) response while the gate is closed is counted
// as a bypass and allowed synchronously, whereas sub-frame/non-HTTP(S)
// responses and responses after the gate opens are not counted.
TEST_F(EnterpriseProxyTabHelperClosedGateTest,
       CountsMainFrameHttpResponsesWhileGateClosedAsBypass) {
  std::optional<web::WebStatePolicyDecider::PolicyDecision> bypassed_https;
  AskShouldAllowResponse(*gated_web_state_, kStartURL, /*for_main_frame=*/true,
                         bypassed_https);
  ASSERT_TRUE(bypassed_https.has_value());
  EXPECT_TRUE(bypassed_https->ShouldAllowNavigation());

  std::optional<web::WebStatePolicyDecider::PolicyDecision> bypassed_http;
  AskShouldAllowResponse(*gated_web_state_, kHttpURL, /*for_main_frame=*/true,
                         bypassed_http);
  ASSERT_TRUE(bypassed_http.has_value());
  EXPECT_TRUE(bypassed_http->ShouldAllowNavigation());

  // Sub-frame and non-HTTP(S) responses while closed do not count as bypasses.
  std::optional<web::WebStatePolicyDecider::PolicyDecision> sub_frame_response;
  AskShouldAllowResponse(*gated_web_state_, kStartURL, /*for_main_frame=*/false,
                         sub_frame_response);
  ASSERT_TRUE(sub_frame_response.has_value());
  EXPECT_TRUE(sub_frame_response->ShouldAllowNavigation());

  std::optional<web::WebStatePolicyDecider::PolicyDecision> non_http_response;
  AskShouldAllowResponse(*gated_web_state_, "about:blank",
                         /*for_main_frame=*/true, non_http_response);
  ASSERT_TRUE(non_http_response.has_value());
  EXPECT_TRUE(non_http_response->ShouldAllowNavigation());

  gate_.OnRulesApplied();
  histogram_tester_.ExpectUniqueSample(kBypassedNavigationsHistogram, 2, 1);

  // Responses after the gate opens are still allowed synchronously.
  std::optional<web::WebStatePolicyDecider::PolicyDecision> post_open_response;
  AskShouldAllowResponse(*gated_web_state_, kStartURL, /*for_main_frame=*/true,
                         post_open_response);
  ASSERT_TRUE(post_open_response.has_value());
  EXPECT_TRUE(post_open_response->ShouldAllowNavigation());
}
