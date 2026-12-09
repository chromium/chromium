// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "chrome/browser/enterprise/platform_auth/extensible_enterprise_sso_ping.h"

#import <AuthenticationServices/AuthenticationServices.h>
#import <Foundation/Foundation.h>

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/apple/scoped_cftyperef.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/strings/strcat.h"
#include "base/strings/sys_string_conversions.h"
#include "base/synchronization/lock.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/thread_annotations.h"
#include "chrome/browser/enterprise/browser_management/management_service_factory.h"
#include "chrome/browser/enterprise/platform_auth/extensible_enterprise_sso_metadata.h"
#include "chrome/browser/enterprise/platform_auth/extensible_enterprise_sso_prefs_handler.h"
#include "chrome/browser/enterprise/platform_auth/platform_auth_features.h"
#include "chrome/browser/enterprise/platform_auth/platform_auth_provider_manager.h"
#include "chrome/browser/enterprise/platform_auth/scoped_cf_prefs_observer_override.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "components/policy/core/common/management/management_service.h"
#include "components/policy/core/common/management/scoped_management_service_override_for_testing.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_utils.h"
#import "net/base/apple/url_conversions.h"
#include "net/dns/mock_host_resolver.h"
#include "net/test/embedded_test_server/default_handlers.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#include "url/gurl.h"

namespace enterprise_auth {

namespace {

using ::testing::ElementsAre;
using ::testing::IsEmpty;

using RawConfig = CFPreferencesObserver::RawConfig;
using ScopedPropList = base::apple::ScopedCFTypeRef<CFPropertyListRef>;

constexpr char kIdpHost[] = "idp.example";
constexpr char kUnrelatedHost[] = "unrelated.example";

// Path of the configured URL. Served by the default `/echoheader` handler,
// which responds with the values of the request headers named in the query, one
// per line, or with `kHeaderNotSent` for the ones that were not sent.
constexpr char kConfiguredPath[] = "/echoheader";
constexpr char kHeaderNotSent[] = "None";

// A header that the SSO extension is allowed to set.
constexpr char kAuthHeaderName[] = "x-ping-auth";
constexpr char kAuthHeaderValue[] = "ping_auth_value";

constexpr char kSupportedResultHistogram[] =
    "Enterprise.ExtensibleEnterpriseSSO.Supported.Result";

constexpr NSString* kProtocolVersionField = @"chrome_sso_protocol_ver";
constexpr NSString* kAuthHeadersField = @"chrome_sso_auth_headers";

constexpr NSString* kValidAuthHeaders =
    @"{\"x-ping-auth\": \"ping_auth_value\"}";

}  // namespace

// End-to-end tests for the Ping SSO flow: a navigation to a URL of the MDM
// payload is deferred, the SSO extension is asked for headers, and the
// navigation resumes with the headers attached. Only the OS boundary is faked:
// the MDM payload is served by `FakeCFPreferencesObserver`, and
// `ASAuthorizationSingleSignOnProvider` and `ASAuthorizationController` are
// mocked to play the role of the SSO extension.
class ExtensibleEnterpriseSsoPingBrowserTest : public InProcessBrowserTest {
 protected:
  ExtensibleEnterpriseSsoPingBrowserTest()
      : cf_prefs_override_(base::BindRepeating(
            &ExtensibleEnterpriseSsoPingBrowserTest::CreateCFPrefsObserver,
            base::Unretained(this))) {}

  // InProcessBrowserTest:
  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();

    // Make sure no traffic goes out into the real network.
    host_resolver()->AddRule("*", "127.0.0.1");
    https_server_.SetCertHostnames({kIdpHost, kUnrelatedHost});
    net::test_server::RegisterDefaultHandlers(&https_server_);
    ASSERT_TRUE(https_server_.Start());

    MockSsoExtension();

    // Waits for the config read triggered on startup to be applied.
    content::RunAllTasksUntilIdle();

    // The config URL depends on the test server's port, so it can only be set
    // once the server is running.
    config_urls_ = std::vector<std::string>{
        https_server_.GetURL(kIdpHost, kConfiguredPath).spec()};
    ASSERT_TRUE(config_update_callback_);
    config_update_callback_.Run();
    content::RunAllTasksUntilIdle();
    ASSERT_TRUE(PlatformAuthProviderManager::GetInstance().IsEnabled());
  }

  void TearDownOnMainThread() override {
    // Drain any in-flight background capability checks before tearing down
    // mocks.
    content::RunAllTasksUntilIdle();
    for (id mock in mocks_) {
      [mock stopMocking];
    }
    [mocks_ removeAllObjects];
    controller_delegate_ = nil;
    InProcessBrowserTest::TearDownOnMainThread();
  }

  std::unique_ptr<CFPreferencesObserver> CreateCFPrefsObserver() {
    return std::make_unique<FakeCFPreferencesObserver>(
        config_update_callback_,
        base::BindRepeating(&ExtensibleEnterpriseSsoPingBrowserTest::GetConfig,
                            base::Unretained(this)));
  }

  // Runs on a background sequence when the prefs handler reads the config.
  RawConfig GetConfig() {
    if (!config_urls_.has_value()) {
      return RawConfig();
    }
    return RawConfig{
        .extension_id = base::SysUTF8ToCFStringRef(kPingSsoExtensionId),
        .team_id = base::SysUTF8ToCFStringRef(kPingSsoTeamId),
        .hosts = ScopedPropList(),
        .urls = StringsToPropList(config_urls_.value()),
    };
  }

  id ClassMock(Class cls) {
    id mock = OCMClassMock(cls);
    [mocks_ addObject:mock];
    return mock;
  }

  // Fakes the OS side of the SSO flow. The provider reports that it can
  // authorize every URL, and records the ones it is asked about in
  // `requested_urls_`. The controller records in `request_` the request Chrome
  // makes, and completes it with `authorization_`, or fails it with `os_error_`
  // if set.
  void MockSsoExtension() {
    // The provider hands out a real request, created before the class is
    // mocked, so that the payload Chrome puts in it can be inspected.
    request_ = [[ASAuthorizationSingleSignOnProvider
        authorizationProviderWithIdentityProviderURL:net::NSURLWithGURL(
                                                         IdpUrl())]
        createRequest];

    id mock_sso_provider =
        ClassMock([ASAuthorizationSingleSignOnProvider class]);
    // Captured unretained to avoid a retain cycle between the mock and its stub
    // block; `mocks_` keeps the mock alive until teardown.
    __unsafe_unretained id unretained_mock_sso_provider = mock_sso_provider;
    OCMStub([mock_sso_provider
                authorizationProviderWithIdentityProviderURL:[OCMArg any]])
        .andDo(^(NSInvocation* invocation) {
          __unsafe_unretained NSURL* url = nil;
          [invocation getArgument:&url atIndex:2];
          RecordRequestedUrl(net::GURLWithNSURL(url));
          __unsafe_unretained id result = unretained_mock_sso_provider;
          [invocation setReturnValue:&result];
        });
    OCMStub([mock_sso_provider canPerformAuthorization]).andReturn(YES);
    OCMStub([mock_sso_provider url]).andReturn(net::NSURLWithGURL(IdpUrl()));
    OCMStub([mock_sso_provider createRequest]).andReturn(request_);

    mock_controller_ = ClassMock([ASAuthorizationController class]);
    OCMStub([mock_controller_ alloc]).andReturn(mock_controller_);
    OCMStub([mock_controller_ initWithAuthorizationRequests:[OCMArg any]])
        .andReturn(mock_controller_);
    OCMStub([mock_controller_
        setDelegate:[OCMArg checkWithBlock:^BOOL(id delegate) {
          controller_delegate_ = delegate;
          return YES;
        }]]);
    OCMStub([mock_controller_ performRequests]).andDo(^(NSInvocation*) {
      CompleteRequest();
    });
  }

  // Plays the SSO extension answering the request made by Chrome.
  void CompleteRequest() {
    ++performed_request_count_;
    ASSERT_TRUE(controller_delegate_);
    if (os_error_) {
      [controller_delegate_ authorizationController:mock_controller_
                               didCompleteWithError:os_error_];
      return;
    }
    ASSERT_TRUE(authorization_);
    [controller_delegate_ authorizationController:mock_controller_
                     didCompleteWithAuthorization:authorization_];
  }

  // Makes the SSO extension answer with a response that has `header_fields`.
  void SetSsoExtensionResponse(NSDictionary* header_fields) {
    NSHTTPURLResponse* response =
        [[NSHTTPURLResponse alloc] initWithURL:net::NSURLWithGURL(IdpUrl())
                                    statusCode:200
                                   HTTPVersion:@"HTTP/1.1"
                                  headerFields:header_fields];
    id mock_credential =
        ClassMock([ASAuthorizationSingleSignOnCredential class]);
    OCMStub([mock_credential authenticatedResponse]).andReturn(response);
    authorization_ = ClassMock([ASAuthorization class]);
    OCMStub([authorization_ credential]).andReturn(mock_credential);
  }

  // The URL of the IdP, which echoes the request headers the tests care about.
  GURL IdpUrl() const {
    // A header that the SSO extension must not be able to set, because its name
    // doesn't start with "x-".
    static constexpr char kForbiddenHeaderName[] = "authorization";
    return https_server_.GetURL(
        kIdpHost, base::StrCat({kConfiguredPath, "?", kAuthHeaderName, "&",
                                kForbiddenHeaderName}));
  }

  // Returns what the IdP responds with when it receives `auth_header_value` and
  // `forbidden_header_value` in the headers echoed by `IdpUrl()`. The handler
  // echoes the headers ordered by name, not in the order of the query.
  static std::string IdpResponse(const std::string& auth_header_value,
                                 const std::string& forbidden_header_value) {
    return base::StrCat({forbidden_header_value, "\n", auth_header_value});
  }

  content::WebContents* web_contents() {
    return browser()->GetTabStripModel()->GetActiveWebContents();
  }

  // Returns the response of the IdP to the last navigation.
  std::string GetPageText() {
    return content::EvalJs(web_contents(), "document.body.innerText")
        .ExtractString();
  }

  void RecordRequestedUrl(const GURL& url) {
    base::AutoLock lock(requested_urls_lock_);
    requested_urls_.push_back(url);
  }

  std::vector<GURL> GetRequestedUrls() const {
    base::AutoLock lock(requested_urls_lock_);
    return requested_urls_;
  }

  std::optional<std::vector<std::string>> config_urls_;
  base::RepeatingClosure config_update_callback_;

  mutable base::Lock requested_urls_lock_;
  std::vector<GURL> requested_urls_ GUARDED_BY(requested_urls_lock_);
  int performed_request_count_ = 0;
  ASAuthorizationSingleSignOnRequest* request_ = nil;
  ASAuthorization* authorization_ = nil;
  NSError* os_error_ = nil;
  id mock_controller_ = nil;
  id<ASAuthorizationControllerDelegate> controller_delegate_ = nil;
  NSMutableArray* mocks_ = [NSMutableArray array];

  base::test::ScopedFeatureList feature_list_{kPingSso};
  policy::ScopedManagementServiceOverrideForTesting platform_management_{
      policy::ManagementServiceFactory::GetForPlatform(),
      policy::EnterpriseManagementAuthority::COMPUTER_LOCAL};
  net::EmbeddedTestServer https_server_{net::EmbeddedTestServer::TYPE_HTTPS};
  const ScopedCFPreferenceObserverOverride cf_prefs_override_;
};

// Tests that the headers returned by the SSO extension are attached to the
// navigation, and that the request sent to the extension has the payload
// defined by the protocol.
IN_PROC_BROWSER_TEST_F(ExtensibleEnterpriseSsoPingBrowserTest,
                       AuthHeadersAttachedToNavigation) {
  base::HistogramTester histogram_tester;
  SetSsoExtensionResponse(@{
    kProtocolVersionField : @"1",
    kAuthHeadersField : kValidAuthHeaders,
  });

  ASSERT_TRUE(content::NavigateToURL(web_contents(), IdpUrl()));

  EXPECT_EQ(GetPageText(), IdpResponse(kAuthHeaderValue, kHeaderNotSent));
  EXPECT_THAT(GetRequestedUrls(), ElementsAre(IdpUrl()));
  EXPECT_EQ(performed_request_count_, 1);

  NSArray* expected_options = @[
    [NSURLQueryItem queryItemWithName:@"chrome_sso_url"
                                value:base::SysUTF8ToNSString(IdpUrl().spec())],
    [NSURLQueryItem queryItemWithName:@"chrome_sso_protocol_ver" value:@"1"],
  ];
  EXPECT_NSEQ(request_.requestedOperation, @"chrome_sso_get_headers");
  EXPECT_NSEQ(request_.authorizationOptions, expected_options);
  EXPECT_FALSE(request_.userInterfaceEnabled);

  histogram_tester.ExpectUniqueSample(kSupportedResultHistogram, true, 1);
}

// Tests that the headers are attached when the IdP is reached through a
// redirect, and that the hop before it is not sent to the SSO extension.
IN_PROC_BROWSER_TEST_F(ExtensibleEnterpriseSsoPingBrowserTest,
                       AuthHeadersAttachedToRedirect) {
  SetSsoExtensionResponse(@{
    kProtocolVersionField : @"1",
    kAuthHeadersField : kValidAuthHeaders,
  });
  const GURL redirect_url = https_server_.GetURL(
      kUnrelatedHost, base::StrCat({"/server-redirect?", IdpUrl().spec()}));

  ASSERT_TRUE(content::NavigateToURL(web_contents(), redirect_url, IdpUrl()));

  EXPECT_EQ(GetPageText(), IdpResponse(kAuthHeaderValue, kHeaderNotSent));
  EXPECT_THAT(GetRequestedUrls(), ElementsAre(IdpUrl()));
  EXPECT_EQ(performed_request_count_, 1);
}

// Tests that a header the SSO extension is not allowed to set is dropped, while
// the valid one next to it is still attached.
IN_PROC_BROWSER_TEST_F(ExtensibleEnterpriseSsoPingBrowserTest,
                       ForbiddenHeaderNotAttached) {
  SetSsoExtensionResponse(@{
    kProtocolVersionField : @"1",
    kAuthHeadersField : @"{\"x-ping-auth\": \"ping_auth_value\","
                        @" \"authorization\": \"forbidden_value\"}",
  });

  ASSERT_TRUE(content::NavigateToURL(web_contents(), IdpUrl()));

  EXPECT_EQ(GetPageText(), IdpResponse(kAuthHeaderValue, kHeaderNotSent));
}

// Tests that the navigation proceeds without headers when the SSO extension
// reports an error, even if it also returned headers.
IN_PROC_BROWSER_TEST_F(ExtensibleEnterpriseSsoPingBrowserTest,
                       ExtensionErrorAttachesNoHeaders) {
  static constexpr NSString* kErrorField = @"chrome_sso_error";
  base::HistogramTester histogram_tester;
  SetSsoExtensionResponse(@{
    kProtocolVersionField : @"1",
    kAuthHeadersField : kValidAuthHeaders,
    kErrorField : @"error_message",
  });

  ASSERT_TRUE(content::NavigateToURL(web_contents(), IdpUrl()));

  EXPECT_EQ(GetPageText(), IdpResponse(kHeaderNotSent, kHeaderNotSent));
  EXPECT_EQ(performed_request_count_, 1);
  histogram_tester.ExpectUniqueSample(kSupportedResultHistogram, false, 1);
  histogram_tester.ExpectUniqueSample(kPingFailureReasonHistogram,
                                      PingSsoFailureReason::kExtensionError, 1);
}

// Tests that the navigation proceeds without headers when the SSO extension
// doesn't echo the protocol version of the request.
IN_PROC_BROWSER_TEST_F(ExtensibleEnterpriseSsoPingBrowserTest,
                       ProtocolVersionMismatchAttachesNoHeaders) {
  base::HistogramTester histogram_tester;
  SetSsoExtensionResponse(@{
    kProtocolVersionField : @"2",
    kAuthHeadersField : kValidAuthHeaders,
  });

  ASSERT_TRUE(content::NavigateToURL(web_contents(), IdpUrl()));

  EXPECT_EQ(GetPageText(), IdpResponse(kHeaderNotSent, kHeaderNotSent));
  EXPECT_EQ(performed_request_count_, 1);
  histogram_tester.ExpectUniqueSample(kSupportedResultHistogram, false, 1);
  histogram_tester.ExpectUniqueSample(
      kPingFailureReasonHistogram,
      PingSsoFailureReason::kUnexpectedProtocolVersion, 1);
}

// Tests that the navigation proceeds without headers when the OS fails the SSO
// request.
IN_PROC_BROWSER_TEST_F(ExtensibleEnterpriseSsoPingBrowserTest,
                       OsErrorAttachesNoHeaders) {
  base::HistogramTester histogram_tester;
  os_error_ = [NSError errorWithDomain:ASAuthorizationErrorDomain
                                  code:ASAuthorizationErrorNotInteractive
                              userInfo:nil];

  ASSERT_TRUE(content::NavigateToURL(web_contents(), IdpUrl()));

  EXPECT_EQ(GetPageText(), IdpResponse(kHeaderNotSent, kHeaderNotSent));
  EXPECT_EQ(performed_request_count_, 1);
  histogram_tester.ExpectUniqueSample(kSupportedResultHistogram, false, 1);
  histogram_tester.ExpectUniqueSample(kPingFailureReasonHistogram,
                                      PingSsoFailureReason::kOsError, 1);
}

// Tests that a navigation to a URL outside the MDM payload is never sent to the
// SSO extension.
IN_PROC_BROWSER_TEST_F(ExtensibleEnterpriseSsoPingBrowserTest,
                       UnconfiguredUrlIsNotSentToExtension) {
  SetSsoExtensionResponse(@{
    kProtocolVersionField : @"1",
    kAuthHeadersField : kValidAuthHeaders,
  });
  const GURL url = https_server_.GetURL(
      kUnrelatedHost, base::StrCat({kConfiguredPath, "?", kAuthHeaderName}));

  ASSERT_TRUE(content::NavigateToURL(web_contents(), url));

  EXPECT_EQ(GetPageText(), kHeaderNotSent);
  EXPECT_THAT(GetRequestedUrls(), IsEmpty());
  EXPECT_EQ(performed_request_count_, 0);
}

}  // namespace enterprise_auth
