// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/web/model/chrome_web_client.h"

#import <UIKit/UIKit.h>

#import <algorithm>
#import <memory>

#import "base/check_deref.h"
#import "base/feature_list.h"
#import "base/functional/bind.h"
#import "base/ios/ns_error_util.h"
#import "base/memory/raw_ptr.h"
#import "base/numerics/safe_conversions.h"
#import "base/run_loop.h"
#import "base/strings/string_split.h"
#import "base/strings/sys_string_conversions.h"
#import "base/test/ios/wait_util.h"
#import "base/test/scoped_feature_list.h"
#import "base/test/test_future.h"
#import "components/captive_portal/core/captive_portal_detector.h"
#import "components/content_settings/core/browser/host_content_settings_map.h"
#import "components/enterprise/net/core/enterprise_proxy_error_data.h"
#import "components/enterprise/net/core/enterprise_proxy_error_service.h"
#import "components/enterprise/net/core/features.h"
#import "components/enterprise/net/core/mock_enterprise_proxy_service.h"
#import "components/keyed_service/core/keyed_service.h"
#import "components/lookalikes/core/lookalike_url_util.h"
#import "components/reading_list/core/reading_list_entry.h"
#import "components/reading_list/core/reading_list_model.h"
#import "components/safe_browsing/core/common/features.h"
#import "components/safe_browsing/ios/browser/safe_browsing_url_allow_list.h"
#import "components/search_engines/template_url.h"
#import "components/search_engines/template_url_data.h"
#import "components/search_engines/template_url_service.h"
#import "components/security_interstitials/core/unsafe_resource.h"
#import "components/strings/grit/components_strings.h"
#import "components/supervised_user/core/browser/supervised_user_url_filtering_service.h"
#import "components/supervised_user/core/browser/supervised_user_utils.h"
#import "components/supervised_user/core/common/features.h"
#import "components/sync/base/features.h"
#import "components/universal_optout/features.h"
#import "components/universal_optout/prefs.h"
#import "ios/chrome/browser/cobrowse/model/aim_cobrowse_java_script_feature.h"
#import "ios/chrome/browser/cobrowse/model/cobrowse_util.h"
#import "ios/chrome/browser/content_settings/model/host_content_settings_map_factory.h"
#import "ios/chrome/browser/enterprise/proxy/model/enterprise_proxy_error.h"
#import "ios/chrome/browser/enterprise/proxy/model/enterprise_proxy_error_service_factory_ios.h"
#import "ios/chrome/browser/enterprise/proxy/model/enterprise_proxy_service_factory_ios.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_tab_helper.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_control_state.h"
#import "ios/chrome/browser/reading_list/model/reading_list_model_factory.h"
#import "ios/chrome/browser/reading_list/model/reading_list_test_utils.h"
#import "ios/chrome/browser/safe_browsing/model/safe_browsing_blocking_page.h"
#import "ios/chrome/browser/search_engines/model/template_url_service_factory.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/url/chrome_url_constants.h"
#import "ios/chrome/browser/shared/public/commands/parent_access_commands.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/shared/public/features/system_flags.h"
#import "ios/chrome/browser/ssl/model/captive_portal_tab_helper.h"
#import "ios/chrome/browser/supervised_user/model/supervised_user_error.h"
#import "ios/chrome/browser/supervised_user/model/supervised_user_error_container.h"
#import "ios/chrome/browser/sync/model/tab_context_decryption_token_java_script_feature.h"
#import "ios/chrome/browser/web/model/error_page_util.h"
#import "ios/chrome/browser/web_extension/model/extension_service.h"
#import "ios/chrome/browser/web_extension/model/extension_service_factory.h"
#import "ios/chrome/browser/web_extension/model/extension_service_impl.h"
#import "ios/components/security_interstitials/https_only_mode/https_only_mode_container.h"
#import "ios/components/security_interstitials/https_only_mode/https_only_mode_error.h"
#import "ios/components/security_interstitials/ios_blocking_page_tab_helper.h"
#import "ios/components/security_interstitials/lookalikes/lookalike_url_container.h"
#import "ios/components/security_interstitials/lookalikes/lookalike_url_error.h"
#import "ios/components/security_interstitials/safe_browsing/safe_browsing_error.h"
#import "ios/components/security_interstitials/safe_browsing/safe_browsing_unsafe_resource_container.h"
#import "ios/net/protocol_handler_util.h"
#import "ios/web/common/features.h"
#import "ios/web/common/web_view_creation_util.h"
#import "ios/web/public/extension/extension_controller.h"
#import "ios/web/public/test/error_test_util.h"
#import "ios/web/public/test/fakes/fake_navigation_manager.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/js_test_util.h"
#import "ios/web/public/test/scoped_testing_web_client.h"
#import "ios/web/public/test/web_task_environment.h"
#import "net/base/net_errors.h"
#import "net/http/http_status_code.h"
#import "net/log/net_log_with_source.h"
#import "net/ssl/ssl_info.h"
#import "net/test/cert_test_util.h"
#import "net/test/test_data_directory.h"
#import "services/network/public/cpp/weak_wrapper_shared_url_loader_factory.h"
#import "services/network/public/mojom/fetch_api.mojom.h"
#import "services/network/test/test_url_loader_factory.h"
#import "testing/gmock/include/gmock/gmock.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "ui/base/l10n/l10n_util.h"
#import "url/gurl.h"

using base::test::ios::kWaitForActionTimeout;
using base::test::ios::WaitUntilConditionOrTimeout;

namespace {
const char kTestUrl[] = "http://chromium.test";
const char kGoogleTemplateURL[] =
    "https://www.google.com/search?q={searchTerms}";
const char kGoogleSearchURL[] = "https://www.google.com/search?q=test";
const char kGoogleRootURL[] = "https://www.google.com/";
const char kGoogleMapsSubdomainURL[] = "https://maps.google.com/maps?q=paris";
const char kGoogleMapsPathURL[] = "https://www.google.com/maps/place/Paris";
const char kGoogleDriveURL[] = "https://drive.google.com/file/d/123";
const char kGoogleDocsURL[] = "https://docs.google.com/document/d/123";
const char kExampleSearchEngineTemplateURL[] =
    "https://www.exampleSE.com/search?q={searchTerms}";
const char kExampleSearchEngineSearchURL[] =
    "https://www.exampleSE.com/search?q=test";
const char kExampleSearchEngineRootURL[] = "https://www.exampleSE.com/";
const char kNonDSEURL[] = "https://www.example.com/";

// Error used to test PrepareErrorPage method.
NSError* CreateTestError() {
  return web::testing::CreateTestNetError([NSError
      errorWithDomain:NSURLErrorDomain
                 code:NSURLErrorNetworkConnectionLost
             userInfo:@{
               NSURLErrorFailingURLErrorKey :
                   [NSURL URLWithString:base::SysUTF8ToNSString(kTestUrl)]
             }]);
}

// Navigation failed with the enterprise proxy error.
constexpr int64_t kEnterpriseProxyNavigationId = 1;
constexpr char kEnterpriseProxyUrl[] = "https://proxy.example.com/";
// Any code works, as `PrepareErrorPage()` only looks at the domain of the
// enterprise proxy error.
constexpr NSInteger kEnterpriseProxyErrorCode = 1;

// Creates a `FakeWebState` associated with `profile` and attaches the tab
// helpers required for supervised user interstitial error pages.
std::unique_ptr<web::FakeWebState> CreateSupervisedUserWebState(
    ProfileIOS* profile) {
  auto web_state = std::make_unique<web::FakeWebState>();
  web_state->SetBrowserState(profile);
  SupervisedUserErrorContainer::CreateForWebState(web_state.get());
  security_interstitials::IOSBlockingPageTabHelper::CreateForWebState(
      web_state.get());
  return web_state;
}

// Populates `web_state`'s `SupervisedUserErrorContainer` with a blocked
// main-frame filtering result for `url`.
void SetBlockedMainFrameErrorInfo(web::WebState* web_state, const GURL& url) {
  supervised_user::WebFilteringResult result = {
      .url = url,
      .behavior = supervised_user::FilteringBehavior::kBlock,
      .reason = supervised_user::FilteringBehaviorReason::DEFAULT,
  };
  SupervisedUserErrorContainer::FromWebState(web_state)
      ->SetSupervisedUserErrorInfo(
          std::make_unique<
              SupervisedUserErrorContainer::SupervisedUserErrorInfo>(
              result, /*is_main_frame=*/true));
}

// Calls `ChromeWebClient::PrepareErrorPage()` on `web_state` for a supervised
// user interstitial error at `url` and returns the generated HTML.
NSString* PrepareSupervisedUserErrorPageForWebState(web::WebState* web_state,
                                                    const GURL& url,
                                                    int64_t navigation_id = 0) {
  ChromeWebClient web_client;
  NSError* error =
      [NSError errorWithDomain:kSupervisedUserInterstitialErrorDomain
                          code:kSupervisedUserInterstitialErrorCode
                      userInfo:nil];
  base::test::TestFuture<NSString*> future;
  web_client.PrepareErrorPage(web_state, url, error, /*is_post=*/false,
                              /*is_off_the_record=*/false,
                              /*info=*/std::nullopt, navigation_id,
                              future.GetCallback());
  return future.Get();
}

// Prepares a supervised user interstitial error page for `profile` with an
// optional `parent_access_handler`, returning the generated HTML after tearing
// down the temporary `WebState` so teardown calls on `parent_access_handler`
// complete before `EXPECT_OCMOCK_VERIFY`.
NSString* PrepareSupervisedUserErrorPage(
    ProfileIOS* profile,
    id<ParentAccessCommands> parent_access_handler) {
  std::unique_ptr<web::FakeWebState> web_state =
      CreateSupervisedUserWebState(profile);
  if (parent_access_handler) {
    SupervisedUserErrorContainer::FromWebState(web_state.get())
        ->SetParentAccessBottomSheetHandler(parent_access_handler);
  }
  const GURL blocked_url(kTestUrl);
  SetBlockedMainFrameErrorInfo(web_state.get(), blocked_url);
  return PrepareSupervisedUserErrorPageForWebState(web_state.get(),
                                                   blocked_url);
}

}  // namespace

class ChromeWebClientTest : public PlatformTest {
 public:
  ChromeWebClientTest() {
    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        ios::TemplateURLServiceFactory::GetInstance(),
        ios::TemplateURLServiceFactory::GetDefaultFactory());
    builder.SetSharedURLLoaderFactory(
        test_url_loader_factory_.GetSafeWeakWrapper());
    profile_ = std::move(builder).Build();
  }

  ChromeWebClientTest(const ChromeWebClientTest&) = delete;
  ChromeWebClientTest& operator=(const ChromeWebClientTest&) = delete;

  ~ChromeWebClientTest() override = default;

  ProfileIOS* profile() { return profile_.get(); }

  // Sets `prefs::kAllowDinosaurEasterEgg` to `enabled`, calls
  // `PrepareErrorPage()` for a generic net error and verifies the returned
  // page matches `GetErrorPage()` for the same dinosaur easter egg state.
  void VerifyPrepareErrorPageForDinoEasterEgg(bool enabled) {
    profile()->GetPrefs()->SetBoolean(prefs::kAllowDinosaurEasterEgg, enabled);
    ChromeWebClient web_client;
    NSError* error = CreateTestError();
    base::test::TestFuture<NSString*> future;
    web::FakeWebState web_state;
    web_state.SetBrowserState(profile());
    web_client.PrepareErrorPage(&web_state, GURL(kTestUrl), error,
                                /*is_post=*/false,
                                /*is_off_the_record=*/false,
                                /*info=*/std::nullopt,
                                /*navigation_id=*/0, future.GetCallback());
    NSString* page = future.Get();
    EXPECT_NSEQ(GetErrorPage(GURL(kTestUrl), error, /*is_post=*/false,
                             /*is_off_the_record=*/false,
                             /*is_dino_easter_egg_enabled=*/enabled),
                page);
    const bool has_disabled_message = [page
        containsString:l10n_util::GetNSString(IDS_ERRORPAGE_FUN_DISABLED)];
    EXPECT_EQ(!enabled, has_disabled_message);
  }

 protected:
  web::WebTaskEnvironment environment_{
      web::WebTaskEnvironment::MainThreadType::IO};
  network::TestURLLoaderFactory test_url_loader_factory_;
  std::unique_ptr<TestProfileIOS> profile_;
};

TEST_F(ChromeWebClientTest, UserAgent) {
  std::vector<std::string> pieces;

  // Check if the pieces of the user agent string come in the correct order.
  ChromeWebClient web_client;
  std::string buffer = web_client.GetUserAgent(web::UserAgentType::MOBILE);

  pieces = base::SplitStringUsingSubstr(
      buffer, "Mozilla/5.0 (", base::TRIM_WHITESPACE, base::SPLIT_WANT_ALL);
  ASSERT_EQ(2u, pieces.size());
  buffer = pieces[1];
  EXPECT_EQ("", pieces[0]);

  pieces = base::SplitStringUsingSubstr(
      buffer, ") AppleWebKit/", base::TRIM_WHITESPACE, base::SPLIT_WANT_ALL);
  ASSERT_EQ(2u, pieces.size());
  buffer = pieces[1];
  std::string os_str = pieces[0];

  pieces =
      base::SplitStringUsingSubstr(buffer, " (KHTML, like Gecko) ",
                                   base::TRIM_WHITESPACE, base::SPLIT_WANT_ALL);
  ASSERT_EQ(2u, pieces.size());
  buffer = pieces[1];
  std::string webkit_version_str = pieces[0];

  pieces = base::SplitStringUsingSubstr(
      buffer, " Safari/", base::TRIM_WHITESPACE, base::SPLIT_WANT_ALL);
  ASSERT_EQ(2u, pieces.size());
  std::string product_str = pieces[0];
  std::string safari_version_str = pieces[1];

  // Not sure what can be done to better check the OS string, since it's highly
  // platform-dependent.
  EXPECT_FALSE(os_str.empty());

  EXPECT_FALSE(webkit_version_str.empty());
  EXPECT_FALSE(safari_version_str.empty());

  EXPECT_EQ(0u, product_str.find("CriOS/"));
}

// Tests PrepareErrorPage wth non-post, not Off The Record error.
TEST_F(ChromeWebClientTest, PrepareErrorPageNonPostNonOtr) {
  ChromeWebClient web_client;
  NSError* error = CreateTestError();
  __block bool callback_called = false;
  __block NSString* page = nil;
  base::OnceCallback<void(NSString*)> callback =
      base::BindOnce(^(NSString* error_html) {
        callback_called = true;
        page = error_html;
      });
  web::FakeWebState web_state;
  web_state.SetBrowserState(profile());
  web_client.PrepareErrorPage(&web_state, GURL(kTestUrl), error,
                              /*is_post=*/false,
                              /*is_off_the_record=*/false,
                              /*info=*/std::nullopt,
                              /*navigation_id=*/0, std::move(callback));
  EXPECT_TRUE(WaitUntilConditionOrTimeout(kWaitForActionTimeout, ^bool {
    base::RunLoop().RunUntilIdle();
    return callback_called;
  }));
  EXPECT_NSEQ(GetErrorPage(GURL(kTestUrl), error, /*is_post=*/false,
                           /*is_off_the_record=*/false,
                           /*is_dino_easter_egg_enabled=*/true),
              page);
}

// Tests PrepareErrorPage with post, not Off The Record error.
TEST_F(ChromeWebClientTest, PrepareErrorPagePostNonOtr) {
  ChromeWebClient web_client;
  NSError* error = CreateTestError();
  __block bool callback_called = false;
  __block NSString* page = nil;
  base::OnceCallback<void(NSString*)> callback =
      base::BindOnce(^(NSString* error_html) {
        callback_called = true;
        page = error_html;
      });
  web::FakeWebState web_state;
  web_state.SetBrowserState(profile());
  web_client.PrepareErrorPage(&web_state, GURL(kTestUrl), error,
                              /*is_post=*/true,
                              /*is_off_the_record=*/false,
                              /*info=*/std::nullopt,
                              /*navigation_id=*/0, std::move(callback));
  EXPECT_TRUE(WaitUntilConditionOrTimeout(kWaitForActionTimeout, ^bool {
    base::RunLoop().RunUntilIdle();
    return callback_called;
  }));
  EXPECT_NSEQ(GetErrorPage(GURL(kTestUrl), error, /*is_post=*/true,
                           /*is_off_the_record=*/false,
                           /*is_dino_easter_egg_enabled=*/true),
              page);
}

// Tests PrepareErrorPage with non-post, Off The Record error.
TEST_F(ChromeWebClientTest, PrepareErrorPageNonPostOtr) {
  ChromeWebClient web_client;
  NSError* error = CreateTestError();
  __block bool callback_called = false;
  __block NSString* page = nil;
  base::OnceCallback<void(NSString*)> callback =
      base::BindOnce(^(NSString* error_html) {
        callback_called = true;
        page = error_html;
      });
  web::FakeWebState web_state;
  web_state.SetBrowserState(profile());
  web_client.PrepareErrorPage(&web_state, GURL(kTestUrl), error,
                              /*is_post=*/false,
                              /*is_off_the_record=*/true,
                              /*info=*/std::nullopt,
                              /*navigation_id=*/0, std::move(callback));
  EXPECT_TRUE(WaitUntilConditionOrTimeout(kWaitForActionTimeout, ^bool {
    base::RunLoop().RunUntilIdle();
    return callback_called;
  }));
  EXPECT_NSEQ(GetErrorPage(GURL(kTestUrl), error, /*is_post=*/false,
                           /*is_off_the_record=*/true,
                           /*is_dino_easter_egg_enabled=*/true),
              page);
}

// Tests PrepareErrorPage with post, Off The Record error.
TEST_F(ChromeWebClientTest, PrepareErrorPagePostOtr) {
  ChromeWebClient web_client;
  NSError* error = CreateTestError();
  __block bool callback_called = false;
  __block NSString* page = nil;
  base::OnceCallback<void(NSString*)> callback =
      base::BindOnce(^(NSString* error_html) {
        callback_called = true;
        page = error_html;
      });
  web::FakeWebState web_state;
  web_state.SetBrowserState(profile());
  web_client.PrepareErrorPage(&web_state, GURL(kTestUrl), error,
                              /*is_post=*/true,
                              /*is_off_the_record=*/true,
                              /*info=*/std::nullopt,
                              /*navigation_id=*/0, std::move(callback));
  EXPECT_TRUE(WaitUntilConditionOrTimeout(kWaitForActionTimeout, ^bool {
    base::RunLoop().RunUntilIdle();
    return callback_called;
  }));
  EXPECT_NSEQ(GetErrorPage(GURL(kTestUrl), error, /*is_post=*/true,
                           /*is_off_the_record=*/true,
                           /*is_dino_easter_egg_enabled=*/true),
              page);
}

// Tests `PrepareErrorPage()` when dinosaur easter egg is disabled via pref.
TEST_F(ChromeWebClientTest, PrepareErrorPageWithDinoDisabled) {
  VerifyPrepareErrorPageForDinoEasterEgg(/*enabled=*/false);
}

// Tests `PrepareErrorPage()` when dinosaur easter egg is enabled via pref.
TEST_F(ChromeWebClientTest, PrepareErrorPageWithDinoEnabled) {
  VerifyPrepareErrorPageForDinoEasterEgg(/*enabled=*/true);
}

// Tests PrepareErrorPage with SSLInfo, which results in an SSL committed
// interstitial.
TEST_F(ChromeWebClientTest, PrepareErrorPageWithSSLInfo) {
  net::SSLInfo info;
  info.cert =
      net::ImportCertFromFile(net::GetTestCertsDirectory(), "ok_cert.pem");
  info.is_fatal_cert_error = false;
  info.cert_status = net::CERT_STATUS_COMMON_NAME_INVALID;
  std::optional<net::SSLInfo> ssl_info = info;
  ChromeWebClient web_client;
  NSError* error =
      [NSError errorWithDomain:NSURLErrorDomain
                          code:NSURLErrorServerCertificateHasUnknownRoot
                      userInfo:nil];
  __block bool callback_called = false;
  __block NSString* page = nil;
  base::OnceCallback<void(NSString*)> callback =
      base::BindOnce(^(NSString* error_html) {
        callback_called = true;
        page = error_html;
      });
  web::FakeWebState web_state;
  security_interstitials::IOSBlockingPageTabHelper::CreateForWebState(
      &web_state);

  // Configure the test SharedURLLoaderFactory so that the captive portal
  // detector doesn't make an actual network request.
  test_url_loader_factory_.AddResponse(
      captive_portal::CaptivePortalDetector::GetDefaultUrl(), "",
      net::HTTP_NO_CONTENT);

  CaptivePortalTabHelper::CreateForWebState(&web_state);
  web_state.SetBrowserState(profile());
  web_client.PrepareErrorPage(&web_state, GURL(kTestUrl), error,
                              /*is_post=*/false,
                              /*is_off_the_record=*/false,
                              /*info=*/ssl_info,
                              /*navigation_id=*/0, std::move(callback));
  EXPECT_TRUE(WaitUntilConditionOrTimeout(kWaitForActionTimeout, ^bool {
    base::RunLoop().RunUntilIdle();
    return callback_called;
  }));
  NSString* error_string = base::SysUTF8ToNSString(
      net::ErrorToShortString(net::ERR_CERT_COMMON_NAME_INVALID));
  EXPECT_TRUE([page containsString:error_string]);
}

class ChromeWebClientTest_V4V5 : public ChromeWebClientTest,
                                 public ::testing::WithParamInterface<bool> {
 public:
  ChromeWebClientTest_V4V5() {
    feature_list_.InitWithFeatureState(safe_browsing::kLocalListsUseSBv5,
                                       GetParam());
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

INSTANTIATE_TEST_SUITE_P(All,
                         ChromeWebClientTest_V4V5,
                         ::testing::Bool(),
                         testing::PrintToStringParamName());

// Tests PrepareErrorPage for a safe browsing error, which results in a
// committed safe browsing interstitial.
TEST_P(ChromeWebClientTest_V4V5, PrepareErrorPageForSafeBrowsingError) {
  // Store an unsafe resource in `web_state`'s container.
  web::FakeWebState web_state;
  web_state.SetBrowserState(profile());
  SafeBrowsingUrlAllowList::CreateForWebState(&web_state);
  SafeBrowsingUnsafeResourceContainer::CreateForWebState(&web_state);
  security_interstitials::IOSBlockingPageTabHelper::CreateForWebState(
      &web_state);

  security_interstitials::UnsafeResource resource;
  resource.threat_type =
      safe_browsing::SBThreatType::SB_THREAT_TYPE_URL_PHISHING;
  resource.url = GURL("http://www.chromium.test");
  resource.weak_web_state = web_state.GetWeakPtr();
  // Added to ensure that `threat_source` isn't considered UNKNOWN in this case.
  resource.threat_source =
      GetParam() ? safe_browsing::ThreatSource::LOCAL_PVER5_LOCAL_BLOCKLIST
                 : safe_browsing::ThreatSource::LOCAL_PVER4;
  SafeBrowsingUrlAllowList::FromWebState(&web_state)
      ->AddPendingUnsafeNavigationDecision(resource.url, resource.threat_type);
  SafeBrowsingUnsafeResourceContainer::FromWebState(&web_state)
      ->StoreMainFrameUnsafeResource(resource);

  NSError* error =
      [NSError errorWithDomain:kSafeBrowsingErrorDomain
                          code:base::checked_cast<NSInteger>(
                                   SafeBrowsingErrorCode::kUnsafeResource)
                      userInfo:nil];
  __block bool callback_called = false;
  __block NSString* page = nil;
  base::OnceCallback<void(NSString*)> callback =
      base::BindOnce(^(NSString* error_html) {
        callback_called = true;
        page = error_html;
      });

  ChromeWebClient web_client;
  web_client.PrepareErrorPage(&web_state, GURL(kTestUrl), error,
                              /*is_post=*/false,
                              /*is_off_the_record=*/false,
                              /*info=*/std::optional<net::SSLInfo>(),
                              /*navigation_id=*/0, std::move(callback));

  EXPECT_TRUE(callback_called);
  NSString* error_string = l10n_util::GetNSString(IDS_SAFEBROWSING_HEADING);
  EXPECT_TRUE([page containsString:error_string]);
}

// Tests PrepareErrorPage with a Reading List entry, which would normally
// trigger the offline page bypass, but with a Safe Browsing error (which is a
// security error), so the Safe Browsing interstitial should NOT be bypassed and
// must be displayed instead.

// Tests PrepareErrorPage for a safe browsing enterprise block error, which
// results in a committed enterprise interstitial.
TEST_F(ChromeWebClientTest,
       PrepareErrorPageForSafeBrowsingEnterpriseBlockError) {
  // Store an unsafe resource in `web_state`'s container.
  web::FakeWebState web_state;
  web_state.SetBrowserState(profile());
  SafeBrowsingUrlAllowList::CreateForWebState(&web_state);
  SafeBrowsingUnsafeResourceContainer::CreateForWebState(&web_state);
  security_interstitials::IOSBlockingPageTabHelper::CreateForWebState(
      &web_state);

  security_interstitials::UnsafeResource resource;
  resource.threat_type =
      safe_browsing::SBThreatType::SB_THREAT_TYPE_MANAGED_POLICY_BLOCK;
  resource.url = GURL("http://www.chromium.test");
  resource.weak_web_state = web_state.GetWeakPtr();
  // Added to ensure that `threat_source` isn't considered UNKNOWN in this case.
  resource.threat_source = safe_browsing::ThreatSource::URL_REAL_TIME_CHECK;
  SafeBrowsingUrlAllowList::FromWebState(&web_state)
      ->AddPendingUnsafeNavigationDecision(resource.url, resource.threat_type);
  SafeBrowsingUnsafeResourceContainer::FromWebState(&web_state)
      ->StoreMainFrameUnsafeResource(resource);

  NSError* error = [NSError
      errorWithDomain:kSafeBrowsingErrorDomain
                 code:(NSInteger)SafeBrowsingErrorCode::kEnterpriseBlock
             userInfo:nil];
  __block bool callback_called = false;
  __block NSString* page = nil;
  base::OnceCallback<void(NSString*)> callback =
      base::BindOnce(^(NSString* error_html) {
        callback_called = true;
        page = error_html;
      });

  ChromeWebClient web_client;
  web_client.PrepareErrorPage(&web_state, GURL(kTestUrl), error,
                              /*is_post=*/false,
                              /*is_off_the_record=*/false,
                              /*info=*/std::optional<net::SSLInfo>(),
                              /*navigation_id=*/0, std::move(callback));

  EXPECT_TRUE(callback_called);
  NSString* error_string = l10n_util::GetNSString(IDS_ENTERPRISE_BLOCK_HEADING);
  EXPECT_TRUE([page containsString:error_string]);
}

// Tests PrepareErrorPage for a safe browsing enterprise warn error, which
// results in a committed enterprise interstitial.
TEST_F(ChromeWebClientTest,
       PrepareErrorPageForSafeBrowsingEnterpriseWarnError) {
  // Store an unsafe resource in `web_state`'s container.
  web::FakeWebState web_state;
  web_state.SetBrowserState(profile());
  SafeBrowsingUrlAllowList::CreateForWebState(&web_state);
  SafeBrowsingUnsafeResourceContainer::CreateForWebState(&web_state);
  security_interstitials::IOSBlockingPageTabHelper::CreateForWebState(
      &web_state);

  security_interstitials::UnsafeResource resource;
  resource.threat_type =
      safe_browsing::SBThreatType::SB_THREAT_TYPE_MANAGED_POLICY_WARN;
  resource.url = GURL("http://www.chromium.test");
  resource.weak_web_state = web_state.GetWeakPtr();
  // Added to ensure that `threat_source` isn't considered UNKNOWN in this case.
  resource.threat_source = safe_browsing::ThreatSource::URL_REAL_TIME_CHECK;
  SafeBrowsingUrlAllowList::FromWebState(&web_state)
      ->AddPendingUnsafeNavigationDecision(resource.url, resource.threat_type);
  SafeBrowsingUnsafeResourceContainer::FromWebState(&web_state)
      ->StoreMainFrameUnsafeResource(resource);

  NSError* error =
      [NSError errorWithDomain:kSafeBrowsingErrorDomain
                          code:(NSInteger)SafeBrowsingErrorCode::kEnterpriseWarn
                      userInfo:nil];
  __block bool callback_called = false;
  __block NSString* page = nil;
  base::OnceCallback<void(NSString*)> callback =
      base::BindOnce(^(NSString* error_html) {
        callback_called = true;
        page = error_html;
      });

  ChromeWebClient web_client;
  web_client.PrepareErrorPage(&web_state, GURL(kTestUrl), error,
                              /*is_post=*/false,
                              /*is_off_the_record=*/false,
                              /*info=*/std::optional<net::SSLInfo>(),
                              /*navigation_id=*/0, std::move(callback));

  EXPECT_TRUE(callback_called);
  NSString* error_string = l10n_util::GetNSString(IDS_ENTERPRISE_WARN_HEADING);
  EXPECT_TRUE([page containsString:error_string]);
}

// Tests PrepareErrorPage for a lookalike error, which results in a
// committed lookalike interstitial.
TEST_F(ChromeWebClientTest, PrepareErrorPageForLookalikeUrlError) {
  web::FakeWebState web_state;
  web_state.SetBrowserState(profile());
  LookalikeUrlContainer::CreateForWebState(&web_state);
  security_interstitials::IOSBlockingPageTabHelper::CreateForWebState(
      &web_state);
  auto navigation_manager = std::make_unique<web::FakeNavigationManager>();
  web_state.SetNavigationManager(std::move(navigation_manager));

  LookalikeUrlContainer::FromWebState(&web_state)
      ->SetLookalikeUrlInfo(
          GURL("https://www.safe.test"), GURL(kTestUrl),
          lookalikes::LookalikeUrlMatchType::kSkeletonMatchTop5k);

  NSError* error = [NSError errorWithDomain:kLookalikeUrlErrorDomain
                                       code:kLookalikeUrlErrorCode
                                   userInfo:nil];
  __block bool callback_called = false;
  __block NSString* page = nil;
  base::OnceCallback<void(NSString*)> callback =
      base::BindOnce(^(NSString* error_html) {
        callback_called = true;
        page = error_html;
      });

  ChromeWebClient web_client;
  web_client.PrepareErrorPage(&web_state, GURL(kTestUrl), error,
                              /*is_post=*/false,
                              /*is_off_the_record=*/false,
                              /*info=*/std::optional<net::SSLInfo>(),
                              /*navigation_id=*/0, std::move(callback));

  EXPECT_TRUE(callback_called);
  NSString* error_string =
      l10n_util::GetNSString(IDS_LOOKALIKE_URL_PRIMARY_PARAGRAPH);
  EXPECT_TRUE([page containsString:error_string])
      << base::SysNSStringToUTF8(page);
}

// Tests PrepareErrorPage for a lookalike error with no suggested URL,
// which results in a committed lookalike interstitial that has a 'Close page'
// button instead of 'Back to safety' (when there is no back item).
TEST_F(ChromeWebClientTest, PrepareErrorPageForLookalikeUrlErrorNoSuggestion) {
  web::FakeWebState web_state;
  web_state.SetBrowserState(profile());
  LookalikeUrlContainer::CreateForWebState(&web_state);
  security_interstitials::IOSBlockingPageTabHelper::CreateForWebState(
      &web_state);
  auto navigation_manager = std::make_unique<web::FakeNavigationManager>();
  web_state.SetNavigationManager(std::move(navigation_manager));

  LookalikeUrlContainer::FromWebState(&web_state)
      ->SetLookalikeUrlInfo(
          GURL(""), GURL(kTestUrl),
          lookalikes::LookalikeUrlMatchType::kSkeletonMatchTop5k);

  NSError* error = [NSError errorWithDomain:kLookalikeUrlErrorDomain
                                       code:kLookalikeUrlErrorCode
                                   userInfo:nil];
  __block bool callback_called = false;
  __block NSString* page = nil;
  base::OnceCallback<void(NSString*)> callback =
      base::BindOnce(^(NSString* error_html) {
        callback_called = true;
        page = error_html;
      });

  ChromeWebClient web_client;
  web_client.PrepareErrorPage(&web_state, GURL(kTestUrl), error,
                              /*is_post=*/false,
                              /*is_off_the_record=*/false,
                              /*info=*/std::optional<net::SSLInfo>(),
                              /*navigation_id=*/0, std::move(callback));

  EXPECT_TRUE(callback_called);
  NSString* close_page_string =
      l10n_util::GetNSString(IDS_LOOKALIKE_URL_CLOSE_PAGE);
  NSString* back_to_safety_string =
      l10n_util::GetNSString(IDS_LOOKALIKE_URL_BACK_TO_SAFETY);
  EXPECT_TRUE([page containsString:close_page_string])
      << base::SysNSStringToUTF8(page);
  EXPECT_FALSE([page containsString:back_to_safety_string])
      << base::SysNSStringToUTF8(page);
}

// Tests PrepareErrorPage for a HTTPS-Only Mode error, which results in a
// committed HTTPS-Only Mode interstitial that has a 'Go back'.
TEST_F(ChromeWebClientTest, PrepareErrorPageForHttpsOnlyModeError) {
  web::FakeWebState web_state;
  web_state.SetBrowserState(profile());
  HttpsOnlyModeContainer::CreateForWebState(&web_state);
  security_interstitials::IOSBlockingPageTabHelper::CreateForWebState(
      &web_state);
  auto navigation_manager = std::make_unique<web::FakeNavigationManager>();
  web_state.SetNavigationManager(std::move(navigation_manager));

  HttpsOnlyModeContainer::FromWebState(&web_state)->SetHttpUrl(GURL(kTestUrl));

  NSError* error = [NSError errorWithDomain:kHttpsOnlyModeErrorDomain
                                       code:kHttpsOnlyModeErrorCode
                                   userInfo:nil];
  __block bool callback_called = false;
  __block NSString* page = nil;
  base::OnceCallback<void(NSString*)> callback =
      base::BindOnce(^(NSString* error_html) {
        callback_called = true;
        page = error_html;
      });

  ChromeWebClient web_client;
  web_client.PrepareErrorPage(&web_state, GURL(kTestUrl), error,
                              /*is_post=*/false,
                              /*is_off_the_record=*/false,
                              /*info=*/std::optional<net::SSLInfo>(),
                              /*navigation_id=*/0, std::move(callback));

  EXPECT_TRUE(callback_called);
  NSString* back_to_safety_string =
      l10n_util::GetNSString(IDS_HTTPS_ONLY_MODE_BACK_BUTTON);
  EXPECT_TRUE([page containsString:back_to_safety_string])
      << base::SysNSStringToUTF8(page);
}

// Tests `PrepareErrorPage()` for a supervised user error without a
// `ParentAccessCommands` handler disables local web approvals.
TEST_F(ChromeWebClientTest,
       PrepareErrorPageForSupervisedUserErrorWithoutHandler) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(supervised_user::kLocalWebApprovals);

  NSString* page = PrepareSupervisedUserErrorPage(profile(), nil);
  ASSERT_TRUE(page);
  EXPECT_TRUE([page containsString:@"\"isLocalWebApprovalsEnabled\":false"]);
}

// Tests `PrepareErrorPage()` for a supervised user error with a
// `ParentAccessCommands` handler enables local web approvals.
TEST_F(ChromeWebClientTest, PrepareErrorPageForSupervisedUserErrorWithHandler) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(supervised_user::kLocalWebApprovals);

  id mock_parent_access_handler =
      OCMStrictProtocolMock(@protocol(ParentAccessCommands));
  OCMExpect([mock_parent_access_handler hideParentAccessBottomSheet]);

  NSString* page =
      PrepareSupervisedUserErrorPage(profile(), mock_parent_access_handler);
  ASSERT_TRUE(page);
  EXPECT_TRUE([page containsString:@"\"isLocalWebApprovalsEnabled\":true"]);
  EXPECT_OCMOCK_VERIFY(mock_parent_access_handler);
}

// Tests that `PrepareErrorPage()` returns `nil` without crashing when no
// supervised user error info is stored.
TEST_F(ChromeWebClientTest,
       PrepareErrorPageForSupervisedUserErrorWithoutPendingErrorInfo) {
  std::unique_ptr<web::FakeWebState> web_state =
      CreateSupervisedUserWebState(profile());
  EXPECT_NSEQ(PrepareSupervisedUserErrorPageForWebState(web_state.get(),
                                                        GURL(kTestUrl)),
              nil);
}

// Tests that `PrepareErrorPage()` reads supervised user error info
// non-destructively so a subsequent lookup still renders the error page.
TEST_F(ChromeWebClientTest,
       PrepareErrorPageForSupervisedUserErrorPreservesErrorInfo) {
  std::unique_ptr<web::FakeWebState> web_state =
      CreateSupervisedUserWebState(profile());
  const GURL blocked_url(kTestUrl);
  SetBlockedMainFrameErrorInfo(web_state.get(), blocked_url);

  for (int64_t navigation_id : {1, 2}) {
    NSString* page = PrepareSupervisedUserErrorPageForWebState(
        web_state.get(), blocked_url, navigation_id);
    ASSERT_TRUE(page);
    EXPECT_TRUE([page containsString:@"\"isMainFrame\":true"]);
  }

  SupervisedUserErrorContainer* container =
      SupervisedUserErrorContainer::FromWebState(web_state.get());
  ASSERT_TRUE(container);
  ASSERT_TRUE(container->supervised_user_error_info());
  EXPECT_EQ(container->supervised_user_error_info()->filtering_result().url,
            blocked_url);
}

// Fixture with the enterprise proxy services that the enterprise proxy error
// page needs.
class ChromeWebClientEnterpriseProxyTest : public PlatformTest {
 protected:
  ChromeWebClientEnterpriseProxyTest() {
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

  // Runs `PrepareErrorPage()` for `kEnterpriseProxyNavigationId`, failed with
  // the enterprise proxy error, and returns the error page HTML. The web layer
  // appends that error as the final underlying error of a net error.
  NSString* PrepareEnterpriseProxyErrorPage() {
    __block NSString* page = nil;
    ChromeWebClient web_client;
    web_client.PrepareErrorPage(
        &web_state_, GURL(kTestUrl),
        base::ios::ErrorWithAppendedUnderlyingError(
            CreateTestError(),
            [NSError errorWithDomain:kEnterpriseProxyErrorDomain
                                code:kEnterpriseProxyErrorCode
                            userInfo:nil]),
        /*is_post=*/false,
        /*is_off_the_record=*/false,
        /*info=*/std::nullopt, kEnterpriseProxyNavigationId,
        base::BindOnce(^(NSString* error_html) {
          page = error_html;
        }));
    return page;
  }

  // Declared first so that the feature state is set before any other member
  // inspects it.
  base::test::ScopedFeatureList scoped_feature_list_;
  web::WebTaskEnvironment task_environment_;
  std::unique_ptr<TestProfileIOS> profile_;
  raw_ptr<enterprise_net::EnterpriseProxyErrorService> error_service_ = nullptr;
  web::FakeWebState web_state_;
};

// Tests that `PrepareErrorPage` shows the Secure Gateway interstitial for an
// enterprise proxy error, and takes the disguised error recorded for the
// navigation.
TEST_F(ChromeWebClientEnterpriseProxyTest,
       PrepareErrorPageForEnterpriseProxyError) {
  error_service_->RecordDisguisedError(
      kEnterpriseProxyNavigationId,
      enterprise_net::EnterpriseProxyErrorData(
          GURL(kTestUrl), GURL(kEnterpriseProxyUrl), net::HTTP_BAD_GATEWAY,
          enterprise_net::EnterpriseProxyErrorData::ErrorCategory::kOther),
      net::NetLogWithSource());

  NSString* page = PrepareEnterpriseProxyErrorPage();

  NSString* heading =
      l10n_util::GetNSString(IDS_ENTERPRISE_PROXY_OTHER_ERROR_HEADING);
  EXPECT_TRUE([page containsString:heading]) << base::SysNSStringToUTF8(page);
  EXPECT_FALSE(error_service_->TakeDisguisedError(kEnterpriseProxyNavigationId)
                   .has_value());
}

// Tests that `PrepareErrorPage` shows the generic error page for a failed
// tunnel connection for an enterprise proxy error when no disguised error is
// recorded for the navigation.
TEST_F(ChromeWebClientEnterpriseProxyTest,
       PrepareErrorPageForEnterpriseProxyErrorWithoutRecordedError) {
  NSString* page = PrepareEnterpriseProxyErrorPage();

  ASSERT_TRUE(page);
  NSString* error_string = base::SysUTF8ToNSString(
      net::ErrorToShortString(net::ERR_TUNNEL_CONNECTION_FAILED));
  EXPECT_TRUE([page containsString:error_string])
      << base::SysNSStringToUTF8(page);
}

// Tests the default user agent for different views.
TEST_F(ChromeWebClientTest, DefaultUserAgent) {
  ChromeWebClient web_client;
  web::FakeWebState web_state;
  web_state.SetBrowserState(profile());

  scoped_refptr<HostContentSettingsMap> settings_map(
      ios::HostContentSettingsMapFactory::GetForProfile(profile()));
  settings_map->SetContentSettingCustomScope(
      ContentSettingsPattern::Wildcard(), ContentSettingsPattern::Wildcard(),
      ContentSettingsType::REQUEST_DESKTOP_SITE, CONTENT_SETTING_BLOCK);

  EXPECT_EQ(web::UserAgentType::MOBILE,
            web_client.GetDefaultUserAgent(&web_state, GURL()));

  settings_map->SetContentSettingCustomScope(
      ContentSettingsPattern::Wildcard(), ContentSettingsPattern::Wildcard(),
      ContentSettingsType::REQUEST_DESKTOP_SITE, CONTENT_SETTING_ALLOW);

  EXPECT_EQ(web::UserAgentType::DESKTOP,
            web_client.GetDefaultUserAgent(&web_state, GURL()));
}

// Tests if two online URLs are correctly processed.
TEST_F(ChromeWebClientTest, IsPointingToSameDocumentOnline) {
  ChromeWebClient web_client;
  GURL same_url1 = GURL("http://chromium.org/foo");
  GURL same_url2 = GURL("http://chromium.org/foo");

  EXPECT_TRUE(web_client.IsPointingToSameDocument(same_url1, same_url2));

  GURL different_url1 = GURL("http://chromium.org/foo");
  GURL different_url2 = GURL("http://chromium.org/bar");

  EXPECT_FALSE(
      web_client.IsPointingToSameDocument(different_url1, different_url2));
}

// Tests if URLs with one empty is working as expected.
TEST_F(ChromeWebClientTest, IsPointingToSameDocumentEmpty) {
  ChromeWebClient web_client;
  GURL online_url = GURL("http://chromium.org/foo");

  EXPECT_FALSE(web_client.IsPointingToSameDocument(GURL(), online_url));
}

// Tests that GetJavaScriptFeatures includes AimCobrowseJavaScriptFeature when
// kAimCobrowse is enabled, even if the user is not eligible for AIM Cobrowse.
// JavaScript features are configured only once per profile, while eligibility
// can change later in the session.
TEST_F(ChromeWebClientTest,
       GetJavaScriptFeatures_AimCobrowseIncludedWhenNotEligible) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(kAimCobrowse);
  [[NSUserDefaults standardUserDefaults] setBool:YES
                                          forKey:@"ForceDisableAIMEligibility"];
  EXPECT_TRUE(experimental_flags::ShouldForceDisableComposeboxAIM());
  EXPECT_FALSE(IsAimCobrowseEligible(profile()));

  ChromeWebClient web_client;
  auto features = web_client.GetJavaScriptFeatures(profile());
  EXPECT_TRUE(std::ranges::contains(
      features, AimCobrowseJavaScriptFeature::GetInstance()));

  [[NSUserDefaults standardUserDefaults]
      removeObjectForKey:@"ForceDisableAIMEligibility"];
}

// Tests that GetJavaScriptFeatures excludes AimCobrowseJavaScriptFeature when
// kAimCobrowse is disabled.
TEST_F(ChromeWebClientTest,
       GetJavaScriptFeatures_AimCobrowseExcludedWhenDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(kAimCobrowse);

  ChromeWebClient web_client;
  auto features = web_client.GetJavaScriptFeatures(profile());
  EXPECT_FALSE(std::ranges::contains(
      features, AimCobrowseJavaScriptFeature::GetInstance()));
}

// Tests that GetJavaScriptFeatures excludes AimCobrowseJavaScriptFeature for
// the off-the-record profile, even when kAimCobrowse is enabled.
TEST_F(ChromeWebClientTest,
       GetJavaScriptFeatures_AimCobrowseExcludedWhenOffTheRecord) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(kAimCobrowse);

  ChromeWebClient web_client;
  auto features =
      web_client.GetJavaScriptFeatures(profile()->GetOffTheRecordProfile());
  EXPECT_FALSE(std::ranges::contains(
      features, AimCobrowseJavaScriptFeature::GetInstance()));
}

// Tests that GetUniversalOptOutState reflects the kUniversalOptOutEnabled
// and kUniversalOptOutEligible prefs.
TEST_F(ChromeWebClientTest, GetUniversalOptOutState) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      /*enabled_features=*/
      {universal_optout::features::kUniversalOptOut,
       universal_optout::features::kUniversalOptOutExtension,
       universal_optout::features::kUniversalOptOutSettings},
      /*disabled_features=*/{});

  ChromeWebClient web_client;
  profile()->GetPrefs()->SetBoolean(
      universal_optout::prefs::kUniversalOptOutEligible, false);
  profile()->GetPrefs()->SetBoolean(
      universal_optout::prefs::kUniversalOptOutEnabled, false);
  EXPECT_EQ(web::UniversalOptOutState::kNotEligible,
            web_client.GetUniversalOptOutState(profile()));

  profile()->GetPrefs()->SetBoolean(
      universal_optout::prefs::kUniversalOptOutEligible, true);
  EXPECT_EQ(web::UniversalOptOutState::kEligible,
            web_client.GetUniversalOptOutState(profile()));

  profile()->GetPrefs()->SetBoolean(
      universal_optout::prefs::kUniversalOptOutEnabled, true);
  EXPECT_EQ(web::UniversalOptOutState::kEnabled,
            web_client.GetUniversalOptOutState(profile()));

  // Test experimental flag override: Forced Off overrides both eligible and
  // enabled states to kNotEligible.
  {
    profile()->GetPrefs()->SetBoolean(
        universal_optout::prefs::kUniversalOptOutEligible, true);
    profile()->GetPrefs()->SetBoolean(
        universal_optout::prefs::kUniversalOptOutEnabled, false);
    [[NSUserDefaults standardUserDefaults]
        setInteger:static_cast<NSInteger>(
                       experimental_flags::UniversalOptOutEligibilityOverride::
                           kForcedOff)
            forKey:@"UniversalOptOutEligibilityOverride"];
    EXPECT_EQ(web::UniversalOptOutState::kNotEligible,
              web_client.GetUniversalOptOutState(profile()));

    profile()->GetPrefs()->SetBoolean(
        universal_optout::prefs::kUniversalOptOutEnabled, true);
    EXPECT_EQ(web::UniversalOptOutState::kNotEligible,
              web_client.GetUniversalOptOutState(profile()));
  }

  // Test experimental flag override: Forced On makes an ineligible profile
  // eligible (or enabled if preference is set).
  {
    profile()->GetPrefs()->SetBoolean(
        universal_optout::prefs::kUniversalOptOutEligible, false);
    profile()->GetPrefs()->SetBoolean(
        universal_optout::prefs::kUniversalOptOutEnabled, false);
    [[NSUserDefaults standardUserDefaults]
        setInteger:static_cast<NSInteger>(
                       experimental_flags::UniversalOptOutEligibilityOverride::
                           kForcedOn)
            forKey:@"UniversalOptOutEligibilityOverride"];
    EXPECT_EQ(web::UniversalOptOutState::kEligible,
              web_client.GetUniversalOptOutState(profile()));

    profile()->GetPrefs()->SetBoolean(
        universal_optout::prefs::kUniversalOptOutEnabled, true);
    EXPECT_EQ(web::UniversalOptOutState::kEnabled,
              web_client.GetUniversalOptOutState(profile()));
  }

  [[NSUserDefaults standardUserDefaults]
      removeObjectForKey:@"UniversalOptOutEligibilityOverride"];
}

// Tests that GetExtensionController returns nullptr when no ExtensionService is
// registered, and returns the controller from ExtensionService when available.
TEST_F(ChromeWebClientTest, GetExtensionController) API_AVAILABLE(ios(18.4)) {
  ChromeWebClient web_client;
  EXPECT_EQ(nullptr, web_client.GetExtensionController(nullptr));
  EXPECT_EQ(nullptr, web_client.GetExtensionController(profile()));

  TestProfileIOS::Builder builder;
  builder.AddTestingFactory(
      ExtensionServiceFactory::GetInstance(),
      base::BindOnce([](ProfileIOS& profile) {
        auto service = std::make_unique<ExtensionServiceImpl>(
            CHECK_DEREF(profile.GetPrefs()),
            web::ExtensionController::Create());
        service->Initialize(web::UniversalOptOutState::kEnabled);
        return service;
      }));
  auto profile_with_service = std::move(builder).Build();
  ExtensionService* service =
      ExtensionServiceFactory::GetForProfile(profile_with_service.get());
  ASSERT_TRUE(service);
  EXPECT_EQ(service->GetExtensionController(),
            web_client.GetExtensionController(profile_with_service.get()));
}

// Tests that `ShouldBlockUniversalLinksForURL` returns true for URLs matching
// the Default Search Engine's domain or host and false otherwise.
TEST_F(ChromeWebClientTest, ShouldBlockUniversalLinksForURL) {
  ChromeWebClient web_client;
  web::FakeWebState web_state;

  EXPECT_FALSE(web_client.ShouldBlockUniversalLinksForURL(
      nullptr, GURL(kGoogleSearchURL)));
  EXPECT_FALSE(web_client.ShouldBlockUniversalLinksForURL(
      &web_state, GURL(kGoogleSearchURL)));

  web_state.SetBrowserState(profile());
  EXPECT_FALSE(web_client.ShouldBlockUniversalLinksForURL(&web_state, GURL()));

  TemplateURLService* template_url_service =
      ios::TemplateURLServiceFactory::GetForProfile(profile());
  ASSERT_TRUE(template_url_service);
  template_url_service->Load();

  TemplateURLData google_data;
  google_data.SetShortName(u"Google");
  google_data.SetKeyword(u"google.com");
  google_data.SetURL(kGoogleTemplateURL);
  TemplateURL* google_url =
      template_url_service->Add(std::make_unique<TemplateURL>(google_data));
  ASSERT_TRUE(google_url);
  template_url_service->SetUserSelectedDefaultSearchProvider(google_url);

  EXPECT_TRUE(web_client.ShouldBlockUniversalLinksForURL(
      &web_state, GURL(kGoogleSearchURL)));
  EXPECT_TRUE(web_client.ShouldBlockUniversalLinksForURL(&web_state,
                                                         GURL(kGoogleRootURL)));
  EXPECT_FALSE(web_client.ShouldBlockUniversalLinksForURL(
      &web_state, GURL(kGoogleMapsSubdomainURL)));
  EXPECT_FALSE(web_client.ShouldBlockUniversalLinksForURL(
      &web_state, GURL(kGoogleMapsPathURL)));
  EXPECT_FALSE(web_client.ShouldBlockUniversalLinksForURL(
      &web_state, GURL(kGoogleDriveURL)));
  EXPECT_FALSE(web_client.ShouldBlockUniversalLinksForURL(
      &web_state, GURL(kGoogleDocsURL)));
  EXPECT_FALSE(web_client.ShouldBlockUniversalLinksForURL(
      &web_state, GURL(kExampleSearchEngineSearchURL)));
  EXPECT_FALSE(
      web_client.ShouldBlockUniversalLinksForURL(&web_state, GURL(kNonDSEURL)));

  TemplateURLData example_search_engine_data;
  example_search_engine_data.SetShortName(u"ExampleSearchEngine");
  example_search_engine_data.SetKeyword(u"exampleSE.com");
  example_search_engine_data.SetURL(kExampleSearchEngineTemplateURL);
  TemplateURL* example_search_engine_url = template_url_service->Add(
      std::make_unique<TemplateURL>(example_search_engine_data));
  ASSERT_TRUE(example_search_engine_url);
  template_url_service->SetUserSelectedDefaultSearchProvider(
      example_search_engine_url);

  EXPECT_TRUE(web_client.ShouldBlockUniversalLinksForURL(
      &web_state, GURL(kExampleSearchEngineSearchURL)));
  EXPECT_TRUE(web_client.ShouldBlockUniversalLinksForURL(
      &web_state, GURL(kExampleSearchEngineRootURL)));
  EXPECT_FALSE(web_client.ShouldBlockUniversalLinksForURL(
      &web_state, GURL(kGoogleSearchURL)));
}

// Tests that `ShouldBlockUniversalLinksForURL` blocks Universal Links for
// HTTP(S) URLs only on tabs actively controlled by the actor.
TEST_F(ChromeWebClientTest,
       ShouldBlockUniversalLinksForURLWhenActorControlled) {
  ChromeWebClient web_client;
  web::FakeWebState actor_web_state;
  actor_web_state.SetBrowserState(profile());
  ActorTabHelper::CreateForWebState(&actor_web_state);
  ActorTabHelper* actor_tab_helper =
      ActorTabHelper::FromWebState(&actor_web_state);
  ASSERT_NE(nullptr, actor_tab_helper);

  web::FakeWebState other_web_state;
  other_web_state.SetBrowserState(profile());
  ActorTabHelper::CreateForWebState(&other_web_state);

  const GURL target_url("https://www.linkedin.com/in/example");

  EXPECT_FALSE(
      web_client.ShouldBlockUniversalLinksForURL(&actor_web_state, target_url));
  EXPECT_FALSE(
      web_client.ShouldBlockUniversalLinksForURL(&other_web_state, target_url));

  actor_tab_helper->SetControlState(actor::ActorControlState::kActorControlled);
  EXPECT_TRUE(
      web_client.ShouldBlockUniversalLinksForURL(&actor_web_state, target_url));
  // Non-HTTP(S) schemes are handled outside Universal Links.
  EXPECT_FALSE(web_client.ShouldBlockUniversalLinksForURL(
      &actor_web_state, GURL("linkedin://profile/example")));
  // Unrelated tabs are unaffected.
  EXPECT_FALSE(
      web_client.ShouldBlockUniversalLinksForURL(&other_web_state, target_url));

  // Pausing (user takeover) and stopping restore normal Universal Links.
  actor_tab_helper->SetControlState(actor::ActorControlState::kUserControlled);
  EXPECT_FALSE(
      web_client.ShouldBlockUniversalLinksForURL(&actor_web_state, target_url));

  actor_tab_helper->SetControlState(actor::ActorControlState::kInactive);
  EXPECT_FALSE(
      web_client.ShouldBlockUniversalLinksForURL(&actor_web_state, target_url));

  // Unrealized WebStates safely fall through without crashing or blocking.
  web::FakeWebState unrealized_web_state;
  unrealized_web_state.SetBrowserState(profile());
  unrealized_web_state.SetIsRealized(false);
  EXPECT_FALSE(web_client.ShouldBlockUniversalLinksForURL(&unrealized_web_state,
                                                          target_url));
}

// Tests that `GetJavaScriptFeatures` includes or excludes
// `TabContextDecryptionTokenJavaScriptFeature` based on
// `syncer::kSyncEncryptedTabContext`.
TEST_F(ChromeWebClientTest, GetJavaScriptFeatures_TabContextDecryptionToken) {
  ChromeWebClient web_client;
  {
    base::test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitAndEnableFeature(syncer::kSyncEncryptedTabContext);
    auto features = web_client.GetJavaScriptFeatures(profile());
    EXPECT_TRUE(std::ranges::contains(
        features, TabContextDecryptionTokenJavaScriptFeature::GetInstance()));
  }
  {
    base::test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitAndDisableFeature(syncer::kSyncEncryptedTabContext);
    auto features = web_client.GetJavaScriptFeatures(profile());
    EXPECT_FALSE(std::ranges::contains(
        features, TabContextDecryptionTokenJavaScriptFeature::GetInstance()));
  }
}
