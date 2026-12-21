// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/web/model/enterprise_proxy_error_page_util.h"

#import <Foundation/Foundation.h>

#import <memory>
#import <optional>
#import <utility>

#import "base/functional/bind.h"
#import "base/ios/ns_error_util.h"
#import "base/memory/raw_ptr.h"
#import "base/strings/sys_string_conversions.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/scoped_feature_list.h"
#import "components/enterprise/net/core/enterprise_proxy_error_data.h"
#import "components/enterprise/net/core/enterprise_proxy_error_service.h"
#import "components/enterprise/net/core/features.h"
#import "components/enterprise/net/core/mock_enterprise_proxy_service.h"
#import "components/keyed_service/core/keyed_service.h"
#import "components/prefs/pref_service.h"
#import "components/strings/grit/components_strings.h"
#import "ios/chrome/browser/enterprise/proxy/model/enterprise_proxy_error.h"
#import "ios/chrome/browser/enterprise/proxy/model/enterprise_proxy_error_service_factory_ios.h"
#import "ios/chrome/browser/enterprise/proxy/model/enterprise_proxy_service_factory_ios.h"
#import "ios/chrome/browser/enterprise/proxy/model/enterprise_proxy_tab_helper.h"
#import "ios/chrome/browser/enterprise/proxy/model/fake_enterprise_proxy_tab_helper_delegate.h"
#import "ios/chrome/browser/enterprise/proxy/model/fake_proxy_configuration_provider.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/web/model/error_page_util.h"
#import "ios/components/security_interstitials/ios_blocking_page_tab_helper.h"
#import "ios/net/protocol_handler_util.h"
#import "ios/web/public/test/error_test_util.h"
#import "ios/web/public/test/fakes/fake_navigation_context.h"
#import "ios/web/public/test/fakes/fake_navigation_manager.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "net/base/net_errors.h"
#import "net/http/http_status_code.h"
#import "net/log/net_log_with_source.h"
#import "testing/gmock/include/gmock/gmock.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "ui/base/l10n/l10n_util.h"
#import "url/gurl.h"

namespace {

constexpr char kTestUrl[] = "https://destination.example.com/";
constexpr char kProxyUrl[] = "https://proxy.example.com/";
// Navigation failed with the enterprise proxy error.
constexpr int64_t kNavigationId = 1;
// Any code works, as only the domain of the enterprise proxy error matters.
constexpr NSInteger kEnterpriseProxyErrorCode = 1;
constexpr char kPageLoadResultRoutedHistogram[] =
    "Enterprise.SecureGateway.PageLoadResult.Routed";
constexpr char kErrorPageEventOtherHistogram[] =
    "Enterprise.SecureGateway.ErrorPage.Event.Other";
constexpr char kErrorPageEventAuthenticationHistogram[] =
    "Enterprise.SecureGateway.ErrorPage.Event.Authentication";
constexpr char kErrorPageEventAuthorizationHistogram[] =
    "Enterprise.SecureGateway.ErrorPage.Event.Authorization";

// Returns an error of `domain` with `code` for the request to `kTestUrl`.
NSError* CreateTestUrlError(NSErrorDomain domain, NSInteger code) {
  return [NSError errorWithDomain:domain
                             code:code
                         userInfo:@{
                           NSURLErrorFailingURLErrorKey : [NSURL
                               URLWithString:base::SysUTF8ToNSString(kTestUrl)]
                         }];
}

}  // namespace

// Fixture with the enterprise proxy services that the Secure Gateway
// interstitial needs.
class EnterpriseProxyErrorPageUtilTest : public PlatformTest {
 protected:
  EnterpriseProxyErrorPageUtilTest() {
    scoped_feature_list_.InitWithFeatures(
        {enterprise_net::kEnableDynamicRouteFetching,
         enterprise_net::kEnterpriseProxyErrorHandling},
        {});

    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        EnterpriseProxyServiceFactoryIOS::GetInstance(),
        base::BindOnce(&std::make_unique<testing::NiceMock<
                           enterprise_net::MockEnterpriseProxyService>>));
    builder.AddTestingFactory(
        EnterpriseProxyErrorServiceFactoryIOS::GetInstance(),
        EnterpriseProxyErrorServiceFactoryIOS::GetDefaultFactory());
    profile_ = std::move(builder).Build();
    error_service_ =
        EnterpriseProxyErrorServiceFactoryIOS::GetForProfile(profile_.get());

    web_state_.SetBrowserState(profile_.get());
    web_state_.SetNavigationManager(
        std::make_unique<web::FakeNavigationManager>());
    security_interstitials::IOSBlockingPageTabHelper::CreateForWebState(
        &web_state_);
  }

  // Records a disguised error of `category` for `navigation_id`.
  void RecordDisguisedError(
      int64_t navigation_id = kNavigationId,
      enterprise_net::EnterpriseProxyErrorData::ErrorCategory category =
          enterprise_net::EnterpriseProxyErrorData::ErrorCategory::kOther) {
    error_service_->RecordDisguisedError(
        navigation_id,
        enterprise_net::EnterpriseProxyErrorData(
            GURL(kTestUrl), GURL(kProxyUrl), net::HTTP_BAD_GATEWAY, category),
        net::NetLogWithSource());
  }

  // Returns the error of a request cancelled by the enterprise proxy error. As
  // in the web layer, the enterprise proxy error is appended as the final
  // underlying error of the error of the cancelled request.
  NSError* CreateEnterpriseProxyError() {
    return base::ios::ErrorWithAppendedUnderlyingError(
        web::testing::CreateTestNetError(
            CreateTestUrlError(NSURLErrorDomain, NSURLErrorCancelled)),
        [NSError errorWithDomain:kEnterpriseProxyErrorDomain
                            code:kEnterpriseProxyErrorCode
                        userInfo:nil]);
  }

  // Returns the error page HTML for `navigation_id`.
  NSString* GetErrorPageHtml(int64_t navigation_id = kNavigationId) {
    return GetEnterpriseProxyErrorPageHtml(
        &web_state_, GURL(kTestUrl), CreateEnterpriseProxyError(),
        /*is_post=*/false, /*is_off_the_record=*/false, navigation_id);
  }

  // Attaches to `web_state_` an `EnterpriseProxyTabHelper` whose proxy
  // configuration provider proxies `kTestUrl`.
  void CreateTabHelper() {
    proxy_configuration_provider_.emplace(profile_.get());
    proxy_configuration_provider_->AddProxiedHost(GURL(kTestUrl).GetHost());
    EnterpriseProxyTabHelper::CreateForWebState(
        &web_state_, error_service_, &proxy_configuration_provider_.value());
  }

  // Starts a navigation to `kTestUrl` in `web_state_`, and fails it with the
  // enterprise proxy error once its error page is prepared, as in the web
  // layer. A disguised error is recorded for it if `has_disguised_error`.
  void LoadPageFailingWithEnterpriseProxyError(bool has_disguised_error) {
    web::FakeNavigationContext context;
    context.SetWebState(&web_state_);
    context.SetUrl(GURL(kTestUrl));
    context.SetIsSameDocument(false);
    web_state_.OnNavigationStarted(&context);
    if (has_disguised_error) {
      RecordDisguisedError(context.GetNavigationId());
    }

    GetErrorPageHtml(context.GetNavigationId());
    context.SetError(CreateEnterpriseProxyError());
    context.SetHasCommitted(true);
    web_state_.OnNavigationFinished(&context);
  }

  // Returns the generic error page HTML for a failed tunnel connection.
  NSString* GetTunnelConnectionFailedPageHtml() {
    return GetErrorPage(GURL(kTestUrl),
                        CreateTestUrlError(net::kNSErrorDomain,
                                           net::ERR_TUNNEL_CONNECTION_FAILED),
                        /*is_post=*/false, /*is_off_the_record=*/false,
                        /*is_dino_easter_egg_enabled=*/true);
  }

  // Declared first so that the feature state is set before any other member
  // inspects it.
  base::test::ScopedFeatureList scoped_feature_list_;
  web::WebTaskEnvironment task_environment_;
  std::unique_ptr<TestProfileIOS> profile_;
  raw_ptr<enterprise_net::EnterpriseProxyErrorService> error_service_ = nullptr;
  // Outlive `web_state_`, whose tab helper points to both the provider and
  // delegate.
  std::optional<FakeProxyConfigurationProvider> proxy_configuration_provider_;
  FakeEnterpriseProxyTabHelperDelegate delegate_;
  web::FakeWebState web_state_;
};

// Tests that the Secure Gateway interstitial is shown for the disguised error
// recorded for the navigation, and that the error is taken.
TEST_F(EnterpriseProxyErrorPageUtilTest, SecureGatewayPage) {
  RecordDisguisedError();

  NSString* page = GetErrorPageHtml();

  NSString* heading =
      l10n_util::GetNSString(IDS_ENTERPRISE_PROXY_OTHER_ERROR_HEADING);
  EXPECT_TRUE([page containsString:heading]) << base::SysNSStringToUTF8(page);
  EXPECT_FALSE(error_service_->TakeDisguisedError(kNavigationId).has_value());
}

// Tests that the authentication page with its "Continue" button is shown when
// `EnterpriseProxyTabHelper` has a delegate.
TEST_F(EnterpriseProxyErrorPageUtilTest, AuthenticationPageWithDelegate) {
  base::HistogramTester histogram_tester;
  CreateTabHelper();
  EnterpriseProxyTabHelper::FromWebState(&web_state_)->SetDelegate(&delegate_);
  RecordDisguisedError(
      kNavigationId,
      enterprise_net::EnterpriseProxyErrorData::ErrorCategory::kAuthentication);

  NSString* page = GetErrorPageHtml();

  EXPECT_TRUE(
      [page containsString:l10n_util::GetNSString(
                               IDS_ENTERPRISE_PROXY_AUTHN_ERROR_HEADING)])
      << base::SysNSStringToUTF8(page);
  EXPECT_TRUE([page containsString:l10n_util::GetNSString(IDS_CONTINUE)])
      << base::SysNSStringToUTF8(page);
  histogram_tester.ExpectUniqueSample(
      kErrorPageEventAuthenticationHistogram,
      enterprise_net::SecureGatewayErrorPageEvent::kShown, 1);
  histogram_tester.ExpectTotalCount(kErrorPageEventOtherHistogram, 0);
}

// Tests that an authentication error is downgraded to the `kOther` "Go back"
// page when `EnterpriseProxyTabHelper` has no delegate (e.g. Lens overlay).
TEST_F(EnterpriseProxyErrorPageUtilTest,
       OtherPageForAuthenticationErrorWithoutDelegate) {
  base::HistogramTester histogram_tester;
  CreateTabHelper();
  RecordDisguisedError(
      kNavigationId,
      enterprise_net::EnterpriseProxyErrorData::ErrorCategory::kAuthentication);

  NSString* page = GetErrorPageHtml();

  EXPECT_TRUE(
      [page containsString:l10n_util::GetNSString(
                               IDS_ENTERPRISE_PROXY_OTHER_ERROR_HEADING)])
      << base::SysNSStringToUTF8(page);
  EXPECT_TRUE([page
      containsString:l10n_util::GetNSString(IDS_ENTERPRISE_BLOCK_GO_BACK)])
      << base::SysNSStringToUTF8(page);
  histogram_tester.ExpectUniqueSample(
      kErrorPageEventOtherHistogram,
      enterprise_net::SecureGatewayErrorPageEvent::kShown, 1);
  histogram_tester.ExpectTotalCount(kErrorPageEventAuthenticationHistogram, 0);
}

// Tests that an authentication error is downgraded to the `kOther` "Go back"
// page when `web_state_` has no `EnterpriseProxyTabHelper`.
TEST_F(EnterpriseProxyErrorPageUtilTest,
       OtherPageForAuthenticationErrorWithoutTabHelper) {
  base::HistogramTester histogram_tester;
  RecordDisguisedError(
      kNavigationId,
      enterprise_net::EnterpriseProxyErrorData::ErrorCategory::kAuthentication);

  NSString* page = GetErrorPageHtml();

  EXPECT_TRUE(
      [page containsString:l10n_util::GetNSString(
                               IDS_ENTERPRISE_PROXY_OTHER_ERROR_HEADING)])
      << base::SysNSStringToUTF8(page);
  EXPECT_TRUE([page
      containsString:l10n_util::GetNSString(IDS_ENTERPRISE_BLOCK_GO_BACK)])
      << base::SysNSStringToUTF8(page);
  histogram_tester.ExpectUniqueSample(
      kErrorPageEventOtherHistogram,
      enterprise_net::SecureGatewayErrorPageEvent::kShown, 1);
  histogram_tester.ExpectTotalCount(kErrorPageEventAuthenticationHistogram, 0);
}

// Tests that an authorization error is not downgraded to `kOther` when
// `EnterpriseProxyTabHelper` has no delegate.
TEST_F(EnterpriseProxyErrorPageUtilTest, AuthorizationPageWithoutDelegate) {
  base::HistogramTester histogram_tester;
  CreateTabHelper();
  RecordDisguisedError(
      kNavigationId,
      enterprise_net::EnterpriseProxyErrorData::ErrorCategory::kAuthorization);

  NSString* page = GetErrorPageHtml();

  EXPECT_TRUE(
      [page containsString:l10n_util::GetNSString(
                               IDS_ENTERPRISE_PROXY_AUTHZ_ERROR_HEADING)])
      << base::SysNSStringToUTF8(page);
  EXPECT_TRUE([page
      containsString:l10n_util::GetNSString(IDS_ENTERPRISE_BLOCK_GO_BACK)])
      << base::SysNSStringToUTF8(page);
  histogram_tester.ExpectUniqueSample(
      kErrorPageEventAuthorizationHistogram,
      enterprise_net::SecureGatewayErrorPageEvent::kShown, 1);
  histogram_tester.ExpectTotalCount(kErrorPageEventOtherHistogram, 0);
}

// Tests that the generic error page for a failed tunnel connection is shown
// when no disguised error is recorded for the navigation.
TEST_F(EnterpriseProxyErrorPageUtilTest, GenericPageWithoutRecordedError) {
  EXPECT_NSEQ(GetTunnelConnectionFailedPageHtml(), GetErrorPageHtml());
}

// Tests that the generic error page for a failed tunnel connection is shown
// when enterprise proxy error handling is disabled, as the Secure Gateway
// interstitial has no parameters then, and that the disguised error recorded
// for the navigation is still taken.
TEST_F(EnterpriseProxyErrorPageUtilTest, GenericPageWithErrorHandlingDisabled) {
  base::test::ScopedFeatureList disabled_feature_list;
  disabled_feature_list.InitAndDisableFeature(
      enterprise_net::kEnterpriseProxyErrorHandling);
  RecordDisguisedError();

  EXPECT_NSEQ(GetTunnelConnectionFailedPageHtml(), GetErrorPageHtml());
  EXPECT_FALSE(error_service_->TakeDisguisedError(kNavigationId).has_value());
}

// Tests that the generic error page disables the dinosaur easter egg when
// `prefs::kAllowDinosaurEasterEgg` is `false`.
TEST_F(EnterpriseProxyErrorPageUtilTest, GenericPageWithDinoDisabled) {
  profile_->GetPrefs()->SetBoolean(prefs::kAllowDinosaurEasterEgg, false);

  NSString* page = GetErrorPageHtml();

  EXPECT_NSEQ(
      GetErrorPage(GURL(kTestUrl),
                   CreateTestUrlError(net::kNSErrorDomain,
                                      net::ERR_TUNNEL_CONNECTION_FAILED),
                   /*is_post=*/false, /*is_off_the_record=*/false,
                   /*is_dino_easter_egg_enabled=*/false),
      page);
  EXPECT_TRUE(
      [page containsString:l10n_util::GetNSString(IDS_ERRORPAGE_FUN_DISABLED)]);
}

// Tests that the Secure Gateway interstitial lets `EnterpriseProxyTabHelper`
// record that the navigation shows it, once the navigation finishes.
TEST_F(EnterpriseProxyErrorPageUtilTest, SecureGatewayPageResultIsRecorded) {
  base::HistogramTester histogram_tester;
  CreateTabHelper();

  LoadPageFailingWithEnterpriseProxyError(/*has_disguised_error=*/true);

  histogram_tester.ExpectUniqueSample(
      kPageLoadResultRoutedHistogram,
      SecureGatewayPageLoadResult::kSecureGatewayErrorPage, 1);
}

// Tests that `EnterpriseProxyTabHelper` records that the navigation shows the
// generic error page when no disguised error is recorded for it.
TEST_F(EnterpriseProxyErrorPageUtilTest, GenericPageResultIsRecorded) {
  base::HistogramTester histogram_tester;
  CreateTabHelper();

  LoadPageFailingWithEnterpriseProxyError(/*has_disguised_error=*/false);

  histogram_tester.ExpectUniqueSample(
      kPageLoadResultRoutedHistogram,
      SecureGatewayPageLoadResult::kGenericErrorPage, 1);
}
