// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import <atomic>
#import <memory>
#import <optional>
#import <utility>

#import "base/functional/bind.h"
#import "base/functional/callback.h"
#import "base/scoped_observation.h"
#import "base/strings/stringprintf.h"
#import "base/strings/sys_string_conversions.h"
#import "base/test/ios/wait_util.h"
#import "base/test/scoped_feature_list.h"
#import "base/test/test_future.h"
#import "ios/web/common/features.h"
#import "ios/web/common/user_agent.h"
#import "ios/web/navigation/crw_wk_navigation_handler.h"
#import "ios/web/public/navigation/https_upgrade_type.h"
#import "ios/web/public/navigation/navigation_context.h"
#import "ios/web/public/navigation/navigation_item.h"
#import "ios/web/public/navigation/web_state_policy_decider.h"
#import "ios/web/public/test/fakes/fake_web_client.h"
#import "ios/web/public/test/navigation_test_util.h"
#import "ios/web/public/test/web_state_test_util.h"
#import "ios/web/public/test/web_view_content_test_util.h"
#import "ios/web/public/web_state_observer.h"
#import "ios/web/security/wk_web_view_security_util.h"
#import "ios/web/test/web_int_test.h"
#import "ios/web/util/error_translation_util.h"
#import "net/base/apple/url_conversions.h"
#import "net/test/embedded_test_server/default_handlers.h"
#import "net/test/embedded_test_server/embedded_test_server.h"
#import "net/test/embedded_test_server/http_request.h"
#import "net/test/embedded_test_server/http_response.h"
#import "url/origin.h"
#import "url/url_constants.h"

using base::test::ios::kWaitForPageLoadTimeout;
using web::HttpsUpgradeType;

namespace {

constexpr char kEchoURL[] = "/echo";
constexpr char kIframeURLPrefix[] = "/iframe?";
constexpr char kServerRedirectToJavaScriptURL[] =
    "/server-redirect?javascript:window.testExecuted=true;";
constexpr char kServerRedirectToDataURL[] =
    "/server-redirect?data:text/html,Blocked";
constexpr char kBlockedDataContent[] = "Blocked";

// A WebStateObserver that observes that the navigation is finished and keeps
// track of the error type (SSL or net error).
class FailedWebStateObserver : public web::WebStateObserver {
 public:
  // Type of the error that caused the navigation to fail.
  enum class ErrorType {
    kNone,
    // The navigation failed due to an SSL error such as an invalid certificate.
    kSSLError,
    // The navigation failed due to a net error such as an invalid hostname.
    kNetError
  };

  FailedWebStateObserver() = default;
  FailedWebStateObserver(const FailedWebStateObserver&) = delete;
  FailedWebStateObserver& operator=(const FailedWebStateObserver&) = delete;

  void SetOnDidFinishNavigation(base::OnceClosure closure) {
    on_did_finish_navigation_ = std::move(closure);
  }

  void DidFinishNavigation(
      web::WebState* web_state,
      web::NavigationContext* navigation_context) override {
    did_finish_ = true;
    failed_https_upgrade_type_ =
        navigation_context->GetFailedHttpsUpgradeType();

    DCHECK_EQ(ErrorType::kNone, error_type_);
    NSError* error = navigation_context->GetError();
    if (web::IsWKWebViewSSLCertError(error)) {
      error_type_ = ErrorType::kSSLError;
    } else {
      int error_code = 0;
      if (!web::GetNetErrorFromIOSErrorCode(
              error.code, &error_code,
              net::NSURLWithGURL(navigation_context->GetUrl()))) {
        error_code = net::ERR_FAILED;
      }
      if (error_code != net::OK) {
        error_type_ = ErrorType::kNetError;
      }
    }
    if (on_did_finish_navigation_) {
      std::move(on_did_finish_navigation_).Run();
    }
  }

  void WebStateDestroyed(web::WebState* web_state) override { NOTREACHED(); }

  bool did_finish() const { return did_finish_; }
  web::HttpsUpgradeType failed_https_upgrade_type() const {
    return failed_https_upgrade_type_;
  }
  ErrorType error_type() const { return error_type_; }

 private:
  base::OnceClosure on_did_finish_navigation_;
  bool did_finish_ = false;
  web::HttpsUpgradeType failed_https_upgrade_type_ =
      web::HttpsUpgradeType::kNone;
  ErrorType error_type_ = ErrorType::kNone;
};

// A WebStateObserver that tracks the url of the visible item during
// DidRedirectNavigation.
class RedirectVisibleItemObserver : public web::WebStateObserver {
 public:
  explicit RedirectVisibleItemObserver(web::WebState* web_state) {
    scoped_observation_.Observe(web_state);
  }

  void DidRedirectNavigation(
      web::WebState* web_state,
      web::NavigationContext* navigation_context) override {
    web::NavigationItem* visible_item =
        web_state->GetNavigationManager()->GetVisibleItem();
    ASSERT_TRUE(visible_item);
    visible_url_during_redirect_ = visible_item->GetURL();
    did_redirect_ = true;
  }

  void WebStateDestroyed(web::WebState* web_state) override {
    scoped_observation_.Reset();
  }

  bool did_redirect() const { return did_redirect_; }
  const GURL& visible_url_during_redirect() const {
    return visible_url_during_redirect_;
  }

 private:
  base::ScopedObservation<web::WebState, web::WebStateObserver>
      scoped_observation_{this};
  bool did_redirect_ = false;
  GURL visible_url_during_redirect_;
};

// A WebStatePolicyDecider that records the RequestInfo for navigations to
// `target_url`.
class RequestInfoRecorder : public web::WebStatePolicyDecider {
 public:
  RequestInfoRecorder(web::WebState* web_state, GURL target_url)
      : web::WebStatePolicyDecider(web_state),
        target_url_(std::move(target_url)) {}

  void SetOnRequestRecorded(
      base::OnceCallback<void(web::WebStatePolicyDecider::RequestInfo)>
          callback) {
    on_request_recorded_ = std::move(callback);
  }

  void ShouldAllowRequest(
      NSURLRequest* request,
      web::WebStatePolicyDecider::RequestInfo request_info,
      web::WebStatePolicyDecider::PolicyDecisionCallback callback) override {
    if (net::GURLWithNSURL(request.URL) == target_url_) {
      if (on_request_recorded_) {
        std::move(on_request_recorded_).Run(request_info);
      }
      recorded_request_info_ = std::move(request_info);
    }
    std::move(callback).Run(
        web::WebStatePolicyDecider::PolicyDecision::Allow());
  }

  const std::optional<web::WebStatePolicyDecider::RequestInfo>&
  recorded_request_info() const {
    return recorded_request_info_;
  }

 private:
  GURL target_url_;
  base::OnceCallback<void(web::WebStatePolicyDecider::RequestInfo)>
      on_request_recorded_;
  std::optional<web::WebStatePolicyDecider::RequestInfo> recorded_request_info_;
};

}  // namespace

namespace web {

class CRWKNavigationHandlerIntTest : public WebIntTest {
 protected:
  CRWKNavigationHandlerIntTest()
      : https_server_(net::EmbeddedTestServer::TYPE_HTTPS) {
    net::test_server::RegisterDefaultHandlers(&server_);
    net::test_server::RegisterDefaultHandlers(&destination_server_);
    net::test_server::RegisterDefaultHandlers(&https_server_);
  }

  FakeWebClient* GetWebClient() override {
    return static_cast<FakeWebClient*>(WebIntTest::GetWebClient());
  }

  // Tests the failed HTTPS upgradestatus of a navigation. Navigates to `url`
  // using `https_upgrade_type` as the HTTPS upgrade type. Expects
  // GetFailedHTTPSUpgradeType() to be equal to `https_upgrade_type`.
  // Expects the navigation error to be of type `expected_error_type`.
  void TestFailedHttpsUpgrade(
      const GURL& url,
      HttpsUpgradeType https_upgrade_type,
      HttpsUpgradeType expected_failed_upgrade_type,
      FailedWebStateObserver::ErrorType expected_error_type) {
    web::NavigationManager::WebLoadParams params(url);
    params.transition_type = ui::PAGE_TRANSITION_TYPED;
    params.https_upgrade_type = https_upgrade_type;

    FailedWebStateObserver observer;
    base::ScopedObservation<WebState, WebStateObserver> scoped_observer(
        &observer);
    scoped_observer.Observe(web_state());
    web_state()->GetNavigationManager()->LoadURLWithParams(params);

    // Need to use a pointer to `observer` as the block wants to capture it by
    // value (even if marked with __block) which would not work.
    FailedWebStateObserver* observer_ptr = &observer;
    EXPECT_TRUE(
        base::test::ios::WaitUntilConditionOrTimeout(kWaitForPageLoadTimeout, ^{
          // Run the event loop, otherwise the HTTPS connection times out
          // instead of failing with an SSL error.
          base::RunLoop().RunUntilIdle();
          return observer_ptr->did_finish() &&
                 (observer_ptr->failed_https_upgrade_type() ==
                  expected_failed_upgrade_type);
        }));
    EXPECT_EQ(expected_error_type, observer.error_type());
  }

  // Starts `server_` and `destination_server_`, verifies they have distinct
  // origins, and populates `start_url` and `destination_url` with their
  // respective echo endpoints.
  void StartCrossOriginServers(GURL* start_url, GURL* destination_url) {
    ASSERT_TRUE(server_.Start());
    ASSERT_TRUE(destination_server_.Start());

    *start_url = server_.GetURL(kEchoURL);
    *destination_url = destination_server_.GetURL(kEchoURL);

    ASSERT_NE(url::Origin::Create(*start_url),
              url::Origin::Create(*destination_url));
  }

  // Loads `start_url`, navigates via JavaScript to `script_url`, waits for
  // `expected_destination_url` to load, and populates `recorded_info` from the
  // policy request for `expected_destination_url`.
  void RecordRequestInfoForJavaScriptNavigation(
      const GURL& start_url,
      const GURL& script_url,
      const GURL& expected_destination_url,
      std::optional<WebStatePolicyDecider::RequestInfo>* recorded_info) {
    ASSERT_TRUE(LoadUrl(start_url));

    RequestInfoRecorder recorder(web_state(), expected_destination_url);
    NSString* script =
        [NSString stringWithFormat:@"window.location.href = '%@';",
                                   base::SysUTF8ToNSString(script_url.spec())];
    ASSERT_TRUE(ExecuteBlockAndWaitForLoad(expected_destination_url, ^{
      test::ExecuteJavaScript(script, web_state());
    }));
    *recorded_info = recorder.recorded_request_info();
  }

  base::test::ScopedFeatureList scoped_feature_list_;
  net::test_server::EmbeddedTestServer server_;
  net::EmbeddedTestServer destination_server_;
  net::EmbeddedTestServer https_server_;
};

// Tests that reloading a page with a different default User Agent updates the
// item.
TEST_F(CRWKNavigationHandlerIntTest, ReloadWithDifferentUserAgent) {
  FakeWebClient* web_client = GetWebClient();
  web_client->SetDefaultUserAgent(UserAgentType::MOBILE);

  ASSERT_TRUE(server_.Start());
  GURL url(server_.GetURL("/echo"));
  ASSERT_TRUE(LoadUrl(url));

  NavigationItem* item = web_state()->GetNavigationManager()->GetVisibleItem();
  EXPECT_EQ(UserAgentType::MOBILE, item->GetUserAgentType());

  web_client->SetDefaultUserAgent(UserAgentType::DESKTOP);

  web_state()->GetNavigationManager()->Reload(ReloadType::NORMAL,
                                              /* check_for_repost = */ true);

  EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForPageLoadTimeout, ^{
        NavigationItem* item_after_reload =
            web_state()->GetNavigationManager()->GetVisibleItem();
        return item_after_reload->GetUserAgentType() == UserAgentType::DESKTOP;
      }));
}

// Tests that reloading a failed page that should not have a User Agent doesn't
// trigger a DCHECK (preventing crbug.com/1360567).
TEST_F(CRWKNavigationHandlerIntTest, ReloadNONEUserAgentErrorPage) {
  FakeWebClient* web_client = GetWebClient();
  web_client->SetDefaultUserAgent(UserAgentType::MOBILE);

  GURL url("testwebui://extensions");
  ASSERT_TRUE(LoadUrl(url));

  NavigationItem* item = web_state()->GetNavigationManager()->GetVisibleItem();
  EXPECT_EQ(UserAgentType::NONE, item->GetUserAgentType());

  web_state()->GetNavigationManager()->Reload(ReloadType::NORMAL,
                                              /* check_for_repost = */ true);

  // Make sure the load has time to start.
  base::test::ios::SpinRunLoopWithMinDelay(base::Milliseconds(10));

  EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      base::test::ios::kWaitForPageLoadTimeout, ^{
        return !web_state()->IsLoading();
      }));
}

// Tests that an SSL or net error on a navigation that wasn't upgraded to HTTPS
// doesn't set the IsFailedHTTPSUpgrade() bit on the navigation context.
TEST_F(CRWKNavigationHandlerIntTest, FailedHTTPSUpgrade_NotUpgraded_SSLError) {
  ASSERT_TRUE(https_server_.Start());
  GURL url(https_server_.GetURL("/"));
  TestFailedHttpsUpgrade(url, HttpsUpgradeType::kNone, HttpsUpgradeType::kNone,
                         FailedWebStateObserver::ErrorType::kSSLError);
}

// Tests that an SSL error on a navigation that was upgraded to HTTPS
// sets the IsFailedHTTPSUpgrade() bit on the navigation context.
TEST_F(CRWKNavigationHandlerIntTest, FailedHTTPSUpgrade_Upgraded_SSLError) {
  ASSERT_TRUE(https_server_.Start());
  GURL url(https_server_.GetURL("/"));
  TestFailedHttpsUpgrade(url, HttpsUpgradeType::kHttpsOnlyMode,
                         HttpsUpgradeType::kHttpsOnlyMode,
                         FailedWebStateObserver::ErrorType::kSSLError);
}

// Tests that a net error on a navigation that wasn't upgraded to HTTPS
// doesn't set the IsFailedHTTPSUpgrade() bit on the navigation context.
// TODO(crbug.com/433316885): Re-enable this test.
TEST_F(CRWKNavigationHandlerIntTest,
       DISABLED_FailedHTTPSUpgrade_NotUpgraded_NetError) {
  GURL url("https://site.test");
  TestFailedHttpsUpgrade(url, HttpsUpgradeType::kNone, HttpsUpgradeType::kNone,
                         FailedWebStateObserver::ErrorType::kNetError);
}

// Tests that a net error on a navigation that was upgraded to HTTPS
// sets the IsFailedHTTPSUpgrade() bit on the navigation context.
// TODO(crbug.com/433316885): Re-enable this test.
TEST_F(CRWKNavigationHandlerIntTest,
       DISABLED_FailedHTTPSUpgrade_Upgraded_NetError) {
  GURL url("https://site.test");
  TestFailedHttpsUpgrade(url, HttpsUpgradeType::kHttpsOnlyMode,
                         HttpsUpgradeType::kHttpsOnlyMode,
                         FailedWebStateObserver::ErrorType::kNetError);
}

// Tests that a server redirect to a JavaScript URL does not proceed.
TEST_F(CRWKNavigationHandlerIntTest, ServerRedirectToJavaScriptURL) {
  ASSERT_TRUE(server_.Start());
  GURL initial_url = server_.GetURL(kEchoURL);
  ASSERT_TRUE(LoadUrl(initial_url));

  GURL redirect_url = server_.GetURL(kServerRedirectToJavaScriptURL);

  FailedWebStateObserver observer;
  base::ScopedObservation<WebState, WebStateObserver> scoped_observer(
      &observer);
  scoped_observer.Observe(web_state());

  base::test::TestFuture<void> future;
  observer.SetOnDidFinishNavigation(future.GetCallback());

  NavigationManager::WebLoadParams params(redirect_url);
  web_state()->GetNavigationManager()->LoadURLWithParams(params);

  EXPECT_TRUE(future.Wait());

  EXPECT_EQ(FailedWebStateObserver::ErrorType::kNetError,
            observer.error_type());
  EXPECT_NE(url::kJavaScriptScheme,
            web_state()->GetLastCommittedURL().scheme());
  EXPECT_NE(url::kJavaScriptScheme, web_state()->GetVisibleURL().scheme());
}

// Tests that a server redirect to a data URL does not proceed.
TEST_F(CRWKNavigationHandlerIntTest, ServerRedirectToDataURL) {
  ASSERT_TRUE(server_.Start());
  GURL initial_url = server_.GetURL(kEchoURL);
  ASSERT_TRUE(LoadUrl(initial_url));

  GURL redirect_url = server_.GetURL(kServerRedirectToDataURL);

  FailedWebStateObserver observer;
  base::ScopedObservation<WebState, WebStateObserver> scoped_observer(
      &observer);
  scoped_observer.Observe(web_state());

  base::test::TestFuture<void> future;
  observer.SetOnDidFinishNavigation(future.GetCallback());

  NavigationManager::WebLoadParams params(redirect_url);
  web_state()->GetNavigationManager()->LoadURLWithParams(params);

  EXPECT_TRUE(future.Wait());

  EXPECT_EQ(FailedWebStateObserver::ErrorType::kNetError,
            observer.error_type());
  EXPECT_NE(url::kDataScheme, web_state()->GetLastCommittedURL().scheme());
  EXPECT_NE(url::kDataScheme, web_state()->GetVisibleURL().scheme());
  EXPECT_FALSE(test::IsWebViewContainingText(web_state(), kBlockedDataContent));
}

// Tests that GetVisibleItem() does not expose uncommitted redirect destinations
// during provisional redirects, preventing address bar spoofing.
TEST_F(CRWKNavigationHandlerIntTest, VisibleItemDuringServerRedirect) {
  ASSERT_TRUE(server_.Start());
  GURL destination_url(server_.GetURL("/echoall"));
  GURL redirect_url(
      server_.GetURL("/server-redirect?" + destination_url.spec()));

  RedirectVisibleItemObserver observer(web_state());
  ASSERT_TRUE(LoadUrl(redirect_url));

  EXPECT_TRUE(observer.did_redirect());
  // The visible item during provisional redirect must remain the initial
  // requested URL to prevent address bar spoofing.
  EXPECT_EQ(redirect_url, observer.visible_url_during_redirect());

  // Once committed, the visible and last committed items reflect the
  // destination.
  NavigationItem* visible_item =
      web_state()->GetNavigationManager()->GetVisibleItem();
  ASSERT_TRUE(visible_item);
  EXPECT_EQ(destination_url, visible_item->GetURL());
  EXPECT_EQ(destination_url, visible_item->GetVirtualURL());

  NavigationItem* committed_item =
      web_state()->GetNavigationManager()->GetLastCommittedItem();
  ASSERT_TRUE(committed_item);
  EXPECT_EQ(destination_url, committed_item->GetURL());
  EXPECT_EQ(destination_url, committed_item->GetVirtualURL());

  // Updating the committed item's URL must also update `GetVirtualURL()`,
  // verifying that committing a redirect does not pin a separate virtual URL.
  committed_item->SetURL(redirect_url);
  EXPECT_EQ(redirect_url, committed_item->GetVirtualURL());
}

// Tests that committing a server redirect clears any custom virtual URL that
// was set on the initial load request.
TEST_F(CRWKNavigationHandlerIntTest, ServerRedirectClearsCustomVirtualURL) {
  ASSERT_TRUE(server_.Start());
  GURL destination_url(server_.GetURL("/echoall"));
  GURL redirect_url(
      server_.GetURL("/server-redirect?" + destination_url.spec()));
  GURL custom_virtual_url("https://virtual.example/");

  NavigationManager::WebLoadParams params(redirect_url);
  params.virtual_url = custom_virtual_url;
  web_state()->GetNavigationManager()->LoadURLWithParams(params);
  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      kWaitForPageLoadTimeout, ^bool {
        return !web_state()->IsLoading() &&
               web_state()->GetLastCommittedURL() == destination_url;
      }));

  NavigationItem* committed_item =
      web_state()->GetNavigationManager()->GetLastCommittedItem();
  ASSERT_TRUE(committed_item);
  EXPECT_EQ(destination_url, committed_item->GetURL());
  EXPECT_EQ(destination_url, committed_item->GetVirtualURL());
  EXPECT_EQ(destination_url, web_state()->GetVisibleURL());
}

// Tests that `ReloadWithUserAgentType` after a one-shot cross-origin client
// redirect does not preserve the post-redirect URL as the visible virtual URL
// when the original URL renders content on reload (crbug.com/569663251).
TEST_F(CRWKNavigationHandlerIntTest,
       ReloadWithUserAgentAfterClientRedirectClearsVirtualURL) {
  net::EmbeddedTestServer destination_server;
  net::test_server::RegisterDefaultHandlers(&destination_server);
  ASSERT_TRUE(destination_server.Start());
  const GURL destination_url = destination_server.GetURL("localhost", "/echo");

  server_.RegisterRequestHandler(base::BindRepeating(
      [](std::atomic<int>* count, const GURL& target,
         const net::test_server::HttpRequest& request)
          -> std::unique_ptr<net::test_server::HttpResponse> {
        if (request.relative_url != "/one-shot-client-redirect") {
          return nullptr;
        }
        auto response = std::make_unique<net::test_server::BasicHttpResponse>();
        response->set_content_type("text/html; charset=utf-8");
        if (count->fetch_add(1) == 0) {
          response->set_content(base::StringPrintf(
              "<!doctype html><html><head><script>"
              "location.replace('%s');"
              "</script></head><body>Redirecting</body></html>",
              target.spec().c_str()));
        } else {
          response->set_content("<!doctype html><html><body>Reloaded Original "
                                "Page</body></html>");
        }
        return response;
      },
      base::Owned(std::make_unique<std::atomic<int>>(0)), destination_url));
  ASSERT_TRUE(server_.Start());

  const GURL original_url = server_.GetURL("/one-shot-client-redirect");
  test::LoadUrl(web_state(), original_url);
  ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
      kWaitForPageLoadTimeout, ^bool {
        return !web_state()->IsLoading() &&
               web_state()->GetLastCommittedURL() == destination_url;
      }));
  ASSERT_TRUE(web_state()->GetNavigationManager()->GetLastCommittedItem());
  EXPECT_EQ(original_url, web_state()
                              ->GetNavigationManager()
                              ->GetLastCommittedItem()
                              ->GetOriginalRequestURL());

  web_state()->GetNavigationManager()->ReloadWithUserAgentType(
      UserAgentType::DESKTOP);
  ASSERT_TRUE(test::WaitForWebViewContainingText(web_state(),
                                                 "Reloaded Original Page"));

  NavigationItem* visible_item =
      web_state()->GetNavigationManager()->GetVisibleItem();
  ASSERT_TRUE(visible_item);
  EXPECT_EQ(original_url, visible_item->GetURL());
  EXPECT_EQ(original_url, visible_item->GetVirtualURL());
  EXPECT_EQ(original_url, web_state()->GetVisibleURL());

  NavigationItem* committed_item =
      web_state()->GetNavigationManager()->GetLastCommittedItem();
  ASSERT_TRUE(committed_item);
  EXPECT_EQ(original_url, committed_item->GetURL());
  EXPECT_EQ(original_url, committed_item->GetVirtualURL());
}

// Tests that a cross-origin JavaScript navigation populates `RequestInfo` with
// the originating page's `source_frame_origin`.
TEST_F(CRWKNavigationHandlerIntTest,
       RequestInfoSourceFrameOriginForJavaScriptNavigation) {
  GURL start_url;
  GURL destination_url;
  ASSERT_NO_FATAL_FAILURE(
      StartCrossOriginServers(&start_url, &destination_url));

  std::optional<WebStatePolicyDecider::RequestInfo> recorded_info;
  ASSERT_NO_FATAL_FAILURE(RecordRequestInfoForJavaScriptNavigation(
      start_url, destination_url, destination_url, &recorded_info));
  ASSERT_TRUE(recorded_info.has_value());
  EXPECT_EQ(recorded_info->source_frame_origin, url::Origin::Create(start_url));
}

// Tests that a browser-initiated navigation after another page is committed
// still populates `source_frame_origin` with the previously committed page's
// origin.
TEST_F(CRWKNavigationHandlerIntTest,
       RequestInfoSourceFrameOriginForBrowserInitiatedNavigation) {
  GURL start_url;
  GURL destination_url;
  ASSERT_NO_FATAL_FAILURE(
      StartCrossOriginServers(&start_url, &destination_url));
  ASSERT_TRUE(LoadUrl(start_url));

  RequestInfoRecorder recorder(web_state(), destination_url);
  ASSERT_TRUE(LoadUrl(destination_url));
  ASSERT_TRUE(recorder.recorded_request_info().has_value());
  EXPECT_EQ(recorder.recorded_request_info()->source_frame_origin,
            url::Origin::Create(start_url));
}

// Tests that a cross-origin HTTP 302 server redirect initiated from JavaScript
// preserves the originating page's `source_frame_origin` in `RequestInfo`.
TEST_F(CRWKNavigationHandlerIntTest,
       RequestInfoSourceFrameOriginAcrossServerRedirect) {
  GURL start_url;
  GURL destination_url;
  ASSERT_NO_FATAL_FAILURE(
      StartCrossOriginServers(&start_url, &destination_url));
  const GURL redirect_url = destination_server_.GetURL("/server-redirect-302?" +
                                                       destination_url.spec());

  std::optional<WebStatePolicyDecider::RequestInfo> recorded_info;
  ASSERT_NO_FATAL_FAILURE(RecordRequestInfoForJavaScriptNavigation(
      start_url, redirect_url, destination_url, &recorded_info));
  ASSERT_TRUE(recorded_info.has_value());
  EXPECT_EQ(recorded_info->source_frame_origin, url::Origin::Create(start_url));
}

// Tests that a cross-origin subframe navigation initiated by the main frame
// populates `RequestInfo` with the main frame's `source_frame_origin` and marks
// the target frame as cross-origin.
TEST_F(CRWKNavigationHandlerIntTest,
       RequestInfoForCrossOriginSubframeNavigation) {
  GURL start_url;
  GURL destination_url;
  ASSERT_NO_FATAL_FAILURE(
      StartCrossOriginServers(&start_url, &destination_url));
  const GURL iframe_host_url =
      server_.GetURL(kIframeURLPrefix + destination_url.spec());
  ASSERT_TRUE(LoadUrl(iframe_host_url));

  RequestInfoRecorder recorder(web_state(), start_url);
  base::test::TestFuture<WebStatePolicyDecider::RequestInfo> future;
  recorder.SetOnRequestRecorded(future.GetCallback());

  NSString* script =
      [NSString stringWithFormat:@"window.frames[0].location.href = '%@';",
                                 base::SysUTF8ToNSString(start_url.spec())];
  test::ExecuteJavaScript(script, web_state());

  ASSERT_TRUE(future.Wait());
  const WebStatePolicyDecider::RequestInfo recorded_info = future.Take();
  EXPECT_EQ(recorded_info.source_frame_origin, url::Origin::Create(start_url));
  EXPECT_FALSE(recorded_info.target_frame_is_main);
  EXPECT_TRUE(recorded_info.target_frame_is_cross_origin);
}

// Tests that a navigation initiated by a cross-origin subframe populates
// `RequestInfo` with the subframe's `source_frame_origin` rather than the main
// frame's or target URL's origin.
TEST_F(CRWKNavigationHandlerIntTest,
       RequestInfoForCrossOriginSubframeInitiatedNavigation) {
  GURL start_url;
  GURL destination_url;
  ASSERT_NO_FATAL_FAILURE(
      StartCrossOriginServers(&start_url, &destination_url));
  const GURL iframe_redirect_url =
      destination_server_.GetURL("/client-redirect?" + start_url.spec());
  const GURL iframe_host_url =
      server_.GetURL(kIframeURLPrefix + iframe_redirect_url.spec());

  RequestInfoRecorder recorder(web_state(), start_url);
  base::test::TestFuture<WebStatePolicyDecider::RequestInfo> future;
  recorder.SetOnRequestRecorded(future.GetCallback());

  ASSERT_TRUE(LoadUrl(iframe_host_url));
  ASSERT_TRUE(future.Wait());
  const WebStatePolicyDecider::RequestInfo recorded_info = future.Take();
  EXPECT_EQ(recorded_info.source_frame_origin,
            url::Origin::Create(iframe_redirect_url));
  EXPECT_FALSE(recorded_info.target_frame_is_main);
  EXPECT_FALSE(recorded_info.target_frame_is_cross_origin);
}

}  // namespace web
