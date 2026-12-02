// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/enterprise/proxy/model/enterprise_proxy_tab_helper.h"

#import <Foundation/Foundation.h>

#import <memory>

#import "base/ios/ns_error_util.h"
#import "base/memory/raw_ptr.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/scoped_feature_list.h"
#import "components/enterprise/net/core/enterprise_proxy_error_data.h"
#import "components/enterprise/net/core/enterprise_proxy_error_service.h"
#import "components/enterprise/net/core/mock_enterprise_proxy_service.h"
#import "ios/chrome/browser/enterprise/proxy/model/enterprise_proxy_error.h"
#import "ios/chrome/browser/enterprise/proxy/model/fake_enterprise_proxy_tab_helper_delegate.h"
#import "ios/chrome/browser/enterprise/proxy/model/fake_proxy_configuration_provider.h"
#import "ios/chrome/browser/enterprise/proxy/model/features.h"
#import "ios/net/protocol_handler_util.h"
#import "ios/web/public/navigation/https_upgrade_type.h"
#import "ios/web/public/test/fakes/fake_browser_state.h"
#import "ios/web/public/test/fakes/fake_navigation_context.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "net/base/net_errors.h"
#import "net/log/net_log_with_source.h"
#import "testing/gmock/include/gmock/gmock.h"
#import "testing/platform_test.h"
#import "ui/base/page_transition_types.h"
#import "url/gurl.h"

namespace {

constexpr char kStartHost[] = "start.example.com";
constexpr char kStartURL[] = "https://start.example.com/";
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

}  // namespace

class EnterpriseProxyTabHelperTest : public PlatformTest {
 protected:
  EnterpriseProxyTabHelperTest() {
    EnterpriseProxyTabHelper::CreateForWebState(&web_state_, &error_service_,
                                                &proxy_configuration_provider_);
    tab_helper_ = EnterpriseProxyTabHelper::FromWebState(&web_state_);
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

  // Starts and finishes a navigation to `url` in `web_state_`, which commits,
  // or fails with `error` if it isn't nil.
  void LoadPage(const GURL& url, NSError* error = nil) {
    std::unique_ptr<web::FakeNavigationContext> context =
        CreateNavigationContext(url);
    web_state_.OnNavigationStarted(context.get());
    context->SetError(error);
    context->SetHasCommitted(true);
    web_state_.OnNavigationFinished(context.get());
  }

  testing::NiceMock<enterprise_net::MockEnterpriseProxyService> proxy_service_;
  enterprise_net::EnterpriseProxyErrorService error_service_{&proxy_service_};
  web::FakeBrowserState browser_state_;
  // Outlive `web_state_`, whose tab helper points to them.
  FakeProxyConfigurationProvider proxy_configuration_provider_{&browser_state_};
  FakeEnterpriseProxyTabHelperDelegate delegate_;
  web::FakeWebState web_state_;
  raw_ptr<EnterpriseProxyTabHelper> tab_helper_ = nullptr;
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
      std::make_unique<web::FakeWebState>();
  EnterpriseProxyTabHelper::CreateForWebState(web_state.get(), &error_service_,
                                              &proxy_configuration_provider_);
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
  std::unique_ptr<web::FakeNavigationContext> context =
      CreateNavigationContext(GURL(kStartURL));
  context->SetWebState(&web_state);
  web_state.OnNavigationStarted(context.get());
  context->SetHasCommitted(true);
  web_state.OnNavigationFinished(context.get());

  histogram_tester.ExpectTotalCount(kPageLoadResultRoutedHistogram, 0);
  histogram_tester.ExpectTotalCount(kPageLoadResultDirectHistogram, 0);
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
