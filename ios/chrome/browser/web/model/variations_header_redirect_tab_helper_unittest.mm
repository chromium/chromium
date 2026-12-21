// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/web/model/variations_header_redirect_tab_helper.h"

#import <Foundation/Foundation.h>

#import <memory>
#import <optional>
#import <string>
#import <string_view>
#import <utility>
#import <vector>

#import "base/functional/bind.h"
#import "base/location.h"
#import "base/memory/raw_ptr.h"
#import "base/memory/scoped_refptr.h"
#import "base/memory/weak_ptr.h"
#import "base/run_loop.h"
#import "base/sequence_checker.h"
#import "base/strings/string_util.h"
#import "base/strings/sys_string_conversions.h"
#import "base/task/bind_post_task.h"
#import "base/task/sequenced_task_runner.h"
#import "base/test/ios/wait_util.h"
#import "base/test/scoped_command_line.h"
#import "base/test/scoped_feature_list.h"
#import "base/test/test_future.h"
#import "components/google/core/common/google_switches.h"
#import "components/prefs/pref_service.h"
#import "components/variations/net/variations_http_headers.h"
#import "ios/chrome/browser/https_upgrades/model/https_only_mode_upgrade_tab_helper.h"
#import "ios/chrome/browser/https_upgrades/model/https_upgrade_service_factory.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/test/ios_chrome_test_with_web_state.h"
#import "ios/components/security_interstitials/https_only_mode/feature.h"
#import "ios/components/security_interstitials/https_only_mode/https_only_mode_container.h"
#import "ios/components/security_interstitials/https_only_mode/https_upgrade_service.h"
#import "ios/web/public/browser_state.h"
#import "ios/web/public/navigation/navigation_item.h"
#import "ios/web/public/navigation/navigation_manager.h"
#import "ios/web/public/navigation/referrer.h"
#import "ios/web/public/navigation/web_state_policy_decider.h"
#import "ios/web/public/security/certificate_policy_cache.h"
#import "ios/web/public/test/fakes/fake_navigation_context.h"
#import "ios/web/public/test/fakes/fake_navigation_manager.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "ios/web/public/thread/web_task_traits.h"
#import "ios/web/public/thread/web_thread.h"
#import "net/cert/cert_status_flags.h"
#import "net/cert/x509_certificate.h"
#import "net/http/http_status_code.h"
#import "net/test/embedded_test_server/embedded_test_server.h"
#import "net/test/embedded_test_server/http_request.h"
#import "net/test/embedded_test_server/http_response.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "ui/base/page_transition_types.h"
#import "url/gurl.h"

namespace {

constexpr char kTestVariationsHeaderValue[] = "CIW2yQEIpLbJAQipncoBCKijygE=";

constexpr char kRedirectToNonGooglePath[] = "/redirect_to_non_google";
constexpr char kRedirectToGooglePath[] = "/redirect_to_google";
constexpr char kRedirectToHttpPath[] = "/redirect_to_http";
constexpr char kMultiHopFirstPath[] = "/multi_hop_1";
constexpr char kMultiHopSecondPath[] = "/multi_hop_2";
constexpr char kGoogleDestinationPath[] = "/google_dest";
constexpr char kNonGoogleDestinationPath[] = "/non_google_dest";
constexpr char kHttpDestinationPath[] = "/http_dest";

struct RecordedRequest {
  std::string relative_url;
  std::optional<std::string> client_data_header;
};

// Records HTTP requests observed by `EmbeddedTestServer` on the test's main
// sequence (bound via `base::BindPostTaskToCurrentDefault`).
class RequestRecorder {
 public:
  void Record(const net::test_server::HttpRequest& request) {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    RecordedRequest entry;
    entry.relative_url = request.relative_url;
    for (const auto& [name, value] : request.headers) {
      if (base::EqualsCaseInsensitiveASCII(name,
                                           variations::kClientDataHeader)) {
        entry.client_data_header = value;
        break;
      }
    }
    requests_.push_back(std::move(entry));
  }

  std::vector<RecordedRequest> RequestsForPath(std::string_view path) const {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    std::vector<RecordedRequest> matches;
    for (const auto& request : requests_) {
      if (request.relative_url == path) {
        matches.push_back(request);
      }
    }
    return matches;
  }

  base::WeakPtr<RequestRecorder> GetWeakPtr() {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    return weak_ptr_factory_.GetWeakPtr();
  }

 private:
  SEQUENCE_CHECKER(sequence_checker_);
  std::vector<RecordedRequest> requests_;
  base::WeakPtrFactory<RequestRecorder> weak_ptr_factory_{this};
};

// Builds a URL with `base_url`'s scheme and port, replacing host and path.
GURL ReplaceHostAndPath(const GURL& base_url,
                        std::string_view host,
                        std::string_view path) {
  GURL::Replacements replacements;
  replacements.SetHostStr(host);
  replacements.SetPathStr(path);
  return base_url.ReplaceComponents(replacements);
}

// Handles HTTP test server requests by returning a `BasicHttpResponse` with
// 200 OK for `kHttpDestinationPath`, or `nullptr` for unhandled paths.
std::unique_ptr<net::test_server::HttpResponse> HandleHttpRequest(
    const net::test_server::HttpRequest& request) {
  if (request.relative_url == kHttpDestinationPath) {
    auto response = std::make_unique<net::test_server::BasicHttpResponse>();
    response->set_code(net::HTTP_OK);
    response->set_content_type("text/html");
    response->set_content("<html><body>HTTP OK</body></html>");
    return response;
  }
  return nullptr;
}

// Handles HTTPS test server requests by returning a `BasicHttpResponse`
// (302 Found for redirect paths, redirecting `kRedirectToHttpPath` to
// `http_destination_url`, or 200 OK for destination paths), or `nullptr` for
// unhandled paths.
std::unique_ptr<net::test_server::HttpResponse> HandleHttpsRequest(
    const GURL& http_destination_url,
    const net::test_server::HttpRequest& request) {
  std::optional<GURL> redirect_target;
  if (request.relative_url == kRedirectToNonGooglePath ||
      request.relative_url == kMultiHopSecondPath) {
    redirect_target = ReplaceHostAndPath(request.base_url, "localhost",
                                         kNonGoogleDestinationPath);
  } else if (request.relative_url == kRedirectToGooglePath) {
    redirect_target = ReplaceHostAndPath(request.base_url, "127.0.0.1",
                                         kGoogleDestinationPath);
  } else if (request.relative_url == kRedirectToHttpPath) {
    redirect_target = http_destination_url;
  } else if (request.relative_url == kMultiHopFirstPath) {
    redirect_target =
        ReplaceHostAndPath(request.base_url, "127.0.0.1", kMultiHopSecondPath);
  }
  if (redirect_target.has_value()) {
    auto response = std::make_unique<net::test_server::BasicHttpResponse>();
    response->set_code(net::HTTP_FOUND);
    response->AddCustomHeader("Location", redirect_target->spec());
    return response;
  }
  if (request.relative_url == kGoogleDestinationPath ||
      request.relative_url == kNonGoogleDestinationPath ||
      request.relative_url == kHttpDestinationPath) {
    auto response = std::make_unique<net::test_server::BasicHttpResponse>();
    response->set_code(net::HTTP_OK);
    response->set_content_type("text/html");
    response->set_content("<html><body>OK</body></html>");
    return response;
  }
  return nullptr;
}

// Initializes `kHttpsUpgrades` before `IOSChromeTestWithWebState` constructs
// `WebTaskEnvironment` and starts background threads.
struct HttpsUpgradesFeatureInitializer {
  HttpsUpgradesFeatureInitializer() {
    scoped_feature_list.InitAndEnableFeature(
        security_interstitials::features::kHttpsUpgrades);
  }
  base::test::ScopedFeatureList scoped_feature_list;
};

}  // namespace

// Unit tests for `VariationsHeaderRedirectTabHelper` using `FakeWebState`.
class VariationsHeaderRedirectTabHelperTest : public PlatformTest {
 protected:
  VariationsHeaderRedirectTabHelperTest() {
    profile_ = TestProfileIOS::Builder().Build();
    web_state_.SetBrowserState(profile_.get());
    auto navigation_manager = std::make_unique<web::FakeNavigationManager>();
    navigation_manager_ = navigation_manager.get();
    web_state_.SetNavigationManager(std::move(navigation_manager));
    VariationsHeaderRedirectTabHelper::CreateForWebState(&web_state_);
  }

  web::WebStatePolicyDecider::PolicyDecision EvaluateRequest(
      NSURLRequest* request,
      bool target_frame_is_main = true,
      ui::PageTransition transition = ui::PAGE_TRANSITION_LINK) {
    const web::WebStatePolicyDecider::RequestInfo info(
        transition, target_frame_is_main,
        /*target_frame_is_cross_origin=*/false,
        /*target_window_is_cross_origin=*/false,
        /*is_user_initiated=*/false, /*user_tapped_recently=*/false,
        /*source_frame_origin=*/std::nullopt);
    base::test::TestFuture<web::WebStatePolicyDecider::PolicyDecision> future;
    web_state_.ShouldAllowRequest(request, info, future.GetCallback());
    return future.Take();
  }

  NSMutableURLRequest* MakeRequest(
      NSString* url_spec,
      NSString* client_data_header_name = @"X-Client-Data") {
    NSMutableURLRequest* request =
        [NSMutableURLRequest requestWithURL:[NSURL URLWithString:url_spec]];
    if (client_data_header_name) {
      [request setValue:base::SysUTF8ToNSString(kTestVariationsHeaderValue)
          forHTTPHeaderField:client_data_header_name];
    }
    return request;
  }

  std::unique_ptr<web::FakeNavigationContext> StartNavigation(
      const GURL& url,
      ui::PageTransition transition = ui::PAGE_TRANSITION_TYPED,
      bool is_renderer_initiated = false,
      bool is_same_document = false) {
    auto context = std::make_unique<web::FakeNavigationContext>();
    context->SetUrl(url);
    context->SetPageTransition(transition);
    context->SetIsRendererInitiated(is_renderer_initiated);
    context->SetIsSameDocument(is_same_document);
    web_state_.OnNavigationStarted(context.get());
    return context;
  }

  void FinishNavigation(web::FakeNavigationContext* context) {
    web_state_.OnNavigationFinished(context);
  }

  void FlushPostedTasks() {
    base::RunLoop run_loop;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }

  web::WebTaskEnvironment task_environment_;
  std::unique_ptr<TestProfileIOS> profile_;
  web::FakeWebState web_state_;
  raw_ptr<web::FakeNavigationManager> navigation_manager_ = nullptr;
};

// Requests without `X-Client-Data` are always allowed untouched.
TEST_F(VariationsHeaderRedirectTabHelperTest,
       AllowsRequestWithoutVariationsHeader) {
  NSMutableURLRequest* request =
      MakeRequest(@"https://example.com/", /*client_data_header_name=*/nil);
  auto policy = EvaluateRequest(request);
  EXPECT_TRUE(policy.ShouldAllowNavigation());
  FlushPostedTasks();
  EXPECT_FALSE(navigation_manager_->LoadURLWithParamsWasCalled());
}

// Requests with `X-Client-Data` to valid HTTPS Google-associated domains are
// allowed without cancelling or re-issuing.
TEST_F(VariationsHeaderRedirectTabHelperTest,
       AllowsGoogleHttpsRequestWithVariationsHeader) {
  auto context = StartNavigation(GURL("https://google.com/"));
  for (NSString* url : @[
         @"https://www.google.com/search?q=test",
         @"https://www.youtube.com/watch?v=123",
         @"https://www.googleadservices.com/pagead/aclk",
       ]) {
    auto policy = EvaluateRequest(MakeRequest(url));
    EXPECT_TRUE(policy.ShouldAllowNavigation()) << base::SysNSStringToUTF8(url);
  }
  FlushPostedTasks();
  EXPECT_FALSE(navigation_manager_->LoadURLWithParamsWasCalled());
}

// A redirect during an in-progress navigation to a non-Google host cancels the
// tainted request, waits for `DidFinishNavigation`, and re-issues the load
// without `X-Client-Data` while preserving transition, renderer-initiated
// status, and Referer.
TEST_F(VariationsHeaderRedirectTabHelperTest,
       CancelsAndReissuesRedirectToNonGoogleHost) {
  auto context = StartNavigation(
      GURL("https://www.google.com/url?q=https://example.com/"),
      ui::PAGE_TRANSITION_TYPED, /*is_renderer_initiated=*/false);

  NSMutableURLRequest* redirect_request =
      MakeRequest(@"https://example.com/landing");
  [redirect_request setValue:@"https://www.google.com/"
          forHTTPHeaderField:@"Referer"];
  [redirect_request setValue:@"lens-cap"
          forHTTPHeaderField:@"X-Lens-Capabilities"];

  auto policy = EvaluateRequest(redirect_request, /*target_frame_is_main=*/true,
                                ui::PAGE_TRANSITION_CLIENT_REDIRECT);
  EXPECT_FALSE(policy.ShouldAllowNavigation());

  // The re-issued load must wait until `DidFinishNavigation` fires for the
  // cancelled navigation.
  FlushPostedTasks();
  EXPECT_FALSE(navigation_manager_->LoadURLWithParamsWasCalled());

  FinishNavigation(context.get());
  FlushPostedTasks();

  ASSERT_TRUE(navigation_manager_->LoadURLWithParamsWasCalled());
  auto params = navigation_manager_->GetLastLoadURLWithParams();
  ASSERT_TRUE(params.has_value());
  EXPECT_EQ(GURL("https://example.com/landing"), params->url);
  EXPECT_TRUE(ui::PageTransitionTypeIncludingQualifiersIs(
      params->transition_type, ui::PAGE_TRANSITION_TYPED));
  EXPECT_FALSE(params->is_renderer_initiated);
  EXPECT_EQ(GURL("https://www.google.com/"), params->referrer.url);
  EXPECT_EQ(web::ReferrerPolicyAlways, params->referrer.policy);
  EXPECT_FALSE(params->extra_headers);
}

// Header matching must be case-insensitive (`x-client-data`).
TEST_F(VariationsHeaderRedirectTabHelperTest, StripsLowercaseVariationsHeader) {
  auto context = StartNavigation(GURL("https://www.google.com/"));

  NSMutableURLRequest* request =
      MakeRequest(@"https://example.com/", @"x-client-data");
  auto policy = EvaluateRequest(request);
  EXPECT_FALSE(policy.ShouldAllowNavigation());

  FinishNavigation(context.get());
  FlushPostedTasks();

  ASSERT_TRUE(navigation_manager_->LoadURLWithParamsWasCalled());
  auto params = navigation_manager_->GetLastLoadURLWithParams();
  ASSERT_TRUE(params.has_value());
  EXPECT_EQ(GURL("https://example.com/"), params->url);
  EXPECT_FALSE(params->extra_headers);
}

// Redirects downgrading from HTTPS Google to HTTP Google must strip
// `X-Client-Data`.
TEST_F(VariationsHeaderRedirectTabHelperTest,
       StripsVariationsHeaderOnHttpDowngradeRedirect) {
  auto context = StartNavigation(GURL("https://www.google.com/"));

  auto policy = EvaluateRequest(MakeRequest(@"http://www.google.com/"));
  EXPECT_FALSE(policy.ShouldAllowNavigation());

  FinishNavigation(context.get());
  FlushPostedTasks();

  ASSERT_TRUE(navigation_manager_->LoadURLWithParamsWasCalled());
  auto params = navigation_manager_->GetLastLoadURLWithParams();
  ASSERT_TRUE(params.has_value());
  EXPECT_EQ(GURL("http://www.google.com/"), params->url);
  EXPECT_FALSE(params->extra_headers);
}

// Bare `kSubdomainsOnly` apexes (such as `android.com` and `gstatic.com`) and
// look-alike hosts must not receive `X-Client-Data`.
TEST_F(VariationsHeaderRedirectTabHelperTest,
       StripsVariationsHeaderOnBareSubdomainsOnlyAndLookalikeDomains) {
  const GURL initial_url("https://www.google.com/");
  for (NSString* disallowed_url : @[
         @"https://android.com/",
         @"https://gstatic.com/",
         @"https://google.com.evil.com/",
       ]) {
    const std::string disallowed_url_utf8 =
        base::SysNSStringToUTF8(disallowed_url);
    auto context = StartNavigation(initial_url);
    auto policy = EvaluateRequest(MakeRequest(disallowed_url));
    EXPECT_FALSE(policy.ShouldAllowNavigation()) << disallowed_url_utf8;
    FinishNavigation(context.get());
    FlushPostedTasks();

    ASSERT_TRUE(navigation_manager_->LoadURLWithParamsWasCalled());
    auto params = navigation_manager_->GetLastLoadURLWithParams();
    ASSERT_TRUE(params.has_value());
    EXPECT_EQ(GURL(disallowed_url_utf8), params->url);
    EXPECT_FALSE(params->extra_headers);
  }
}

// Incognito WebStates must strip `X-Client-Data` even for HTTPS Google URLs.
TEST_F(VariationsHeaderRedirectTabHelperTest,
       StripsVariationsHeaderInIncognitoEvenForGoogleUrl) {
  web_state_.SetBrowserState(profile_->GetOffTheRecordProfile());
  auto context = StartNavigation(GURL("https://www.google.com/"));

  auto policy = EvaluateRequest(MakeRequest(@"https://www.google.com/search"));
  EXPECT_FALSE(policy.ShouldAllowNavigation());

  FinishNavigation(context.get());
  FlushPostedTasks();

  ASSERT_TRUE(navigation_manager_->LoadURLWithParamsWasCalled());
  auto params = navigation_manager_->GetLastLoadURLWithParams();
  ASSERT_TRUE(params.has_value());
  EXPECT_EQ(GURL("https://www.google.com/search"), params->url);
  EXPECT_FALSE(params->extra_headers);
}

// Subframe requests and non-HTTP(S) schemes are not cancelled or re-issued into
// the main frame.
TEST_F(VariationsHeaderRedirectTabHelperTest,
       IgnoresSubframesAndNonHttpSchemes) {
  EXPECT_TRUE(EvaluateRequest(MakeRequest(@"https://example.com/frame"),
                              /*target_frame_is_main=*/false)
                  .ShouldAllowNavigation());
  EXPECT_TRUE(EvaluateRequest(MakeRequest(@"mailto:user@example.com"))
                  .ShouldAllowNavigation());
  EXPECT_TRUE(
      EvaluateRequest(MakeRequest(@"about:blank")).ShouldAllowNavigation());
  FlushPostedTasks();
  EXPECT_FALSE(navigation_manager_->LoadURLWithParamsWasCalled());
}

// If an initial main-frame request (before `DidStartNavigation`) carries
// `X-Client-Data` to an ineligible URL, it is cancelled and re-issued via a
// posted task without waiting for `DidFinishNavigation`.
TEST_F(VariationsHeaderRedirectTabHelperTest,
       CancelsAndReissuesInitialRequestWithoutInProgressNavigation) {
  auto policy =
      EvaluateRequest(MakeRequest(@"https://example.com/initial"),
                      /*target_frame_is_main=*/true, ui::PAGE_TRANSITION_TYPED);
  EXPECT_FALSE(policy.ShouldAllowNavigation());

  FlushPostedTasks();

  ASSERT_TRUE(navigation_manager_->LoadURLWithParamsWasCalled());
  auto params = navigation_manager_->GetLastLoadURLWithParams();
  ASSERT_TRUE(params.has_value());
  EXPECT_EQ(GURL("https://example.com/initial"), params->url);
  EXPECT_TRUE(ui::PageTransitionTypeIncludingQualifiersIs(
      params->transition_type, ui::PAGE_TRANSITION_TYPED));
  EXPECT_FALSE(params->extra_headers);
}

// If a new navigation starts before a queued sanitized load executes, the
// stale load is cancelled and does not hijack the newer navigation.
TEST_F(VariationsHeaderRedirectTabHelperTest, NewNavigationCancelsPendingLoad) {
  auto context = StartNavigation(GURL("https://www.google.com/"));

  auto policy = EvaluateRequest(MakeRequest(@"https://example.com/stale"));
  EXPECT_FALSE(policy.ShouldAllowNavigation());

  FinishNavigation(context.get());
  // Before the posted task runs, a new navigation begins.
  auto newer_context = StartNavigation(GURL("https://other.example/"));
  FlushPostedTasks();

  EXPECT_FALSE(navigation_manager_->LoadURLWithParamsWasCalled());
}

// Preserves POST body and Content-Type when both are present on a redirected
// POST request while still stripping `X-Client-Data`.
TEST_F(VariationsHeaderRedirectTabHelperTest,
       PreservesPostBodyAndContentTypeWithoutVariationsHeader) {
  auto context = StartNavigation(GURL("https://www.google.com/upload"));

  NSMutableURLRequest* request = MakeRequest(@"https://example.com/upload");
  request.HTTPMethod = @"POST";
  NSData* body = [@"payload=1" dataUsingEncoding:NSUTF8StringEncoding];
  request.HTTPBody = body;
  [request setValue:@"application/x-www-form-urlencoded"
      forHTTPHeaderField:@"Content-Type"];

  auto policy = EvaluateRequest(request);
  EXPECT_FALSE(policy.ShouldAllowNavigation());

  FinishNavigation(context.get());
  FlushPostedTasks();

  ASSERT_TRUE(navigation_manager_->LoadURLWithParamsWasCalled());
  auto params = navigation_manager_->GetLastLoadURLWithParams();
  ASSERT_TRUE(params.has_value());
  EXPECT_NSEQ(body, params->post_data);
  EXPECT_NSEQ(@{@"Content-Type" : @"application/x-www-form-urlencoded"},
              params->extra_headers);
}

// Omits `post_data` if a POST request has a body but no `Content-Type` header,
// since `NavigationManagerImpl::LoadURLWithParams` requires `Content-Type`
// whenever `post_data` is set.
TEST_F(VariationsHeaderRedirectTabHelperTest,
       OmitsPostDataWhenContentTypeMissing) {
  auto context = StartNavigation(GURL("https://www.google.com/upload"));

  NSMutableURLRequest* request = MakeRequest(@"https://example.com/upload");
  request.HTTPMethod = @"POST";
  request.HTTPBody = [@"payload=1" dataUsingEncoding:NSUTF8StringEncoding];

  auto policy = EvaluateRequest(request);
  EXPECT_FALSE(policy.ShouldAllowNavigation());

  FinishNavigation(context.get());
  FlushPostedTasks();

  ASSERT_TRUE(navigation_manager_->LoadURLWithParamsWasCalled());
  auto params = navigation_manager_->GetLastLoadURLWithParams();
  ASSERT_TRUE(params.has_value());
  EXPECT_FALSE(params->post_data);
  EXPECT_FALSE(params->extra_headers);
}

// Strips `PAGE_TRANSITION_FORWARD_BACK` from re-issued loads so
// `NavigationManagerImpl::LoadURLWithParams` does not hit its DCHECK.
TEST_F(VariationsHeaderRedirectTabHelperTest,
       StripsForwardBackQualifierOnReissuedLoad) {
  const ui::PageTransition forward_back_typed = ui::PageTransitionFromInt(
      ui::PAGE_TRANSITION_TYPED | ui::PAGE_TRANSITION_FORWARD_BACK);
  auto context =
      StartNavigation(GURL("https://www.google.com/"), forward_back_typed);

  auto policy = EvaluateRequest(MakeRequest(@"https://example.com/back"));
  EXPECT_FALSE(policy.ShouldAllowNavigation());

  FinishNavigation(context.get());
  FlushPostedTasks();

  ASSERT_TRUE(navigation_manager_->LoadURLWithParamsWasCalled());
  auto params = navigation_manager_->GetLastLoadURLWithParams();
  ASSERT_TRUE(params.has_value());
  EXPECT_EQ(GURL("https://example.com/back"), params->url);
  EXPECT_FALSE(params->transition_type & ui::PAGE_TRANSITION_FORWARD_BACK);
  EXPECT_TRUE(ui::PageTransitionCoreTypeIs(params->transition_type,
                                           ui::PAGE_TRANSITION_TYPED));
}

// After `RenderProcessGone`, subsequent initial ineligible requests are
// re-issued immediately without waiting for a `DidFinishNavigation` that will
// never arrive.
TEST_F(VariationsHeaderRedirectTabHelperTest,
       ReissuesIneligibleRequestImmediatelyAfterRenderProcessGone) {
  auto context = StartNavigation(GURL("https://www.google.com/"));
  web_state_.OnRenderProcessGone();

  auto policy =
      EvaluateRequest(MakeRequest(@"https://example.com/after_crash"),
                      /*target_frame_is_main=*/true, ui::PAGE_TRANSITION_TYPED);
  EXPECT_FALSE(policy.ShouldAllowNavigation());

  FlushPostedTasks();

  ASSERT_TRUE(navigation_manager_->LoadURLWithParamsWasCalled());
  auto params = navigation_manager_->GetLastLoadURLWithParams();
  ASSERT_TRUE(params.has_value());
  EXPECT_EQ(GURL("https://example.com/after_crash"), params->url);
}

// A late `DidFinishNavigation` from an older navigation neither triggers nor
// cancels the sanitized load queued for the newer navigation.
TEST_F(VariationsHeaderRedirectTabHelperTest,
       StaleNavigationFinishDoesNotTriggerNewerLoad) {
  auto first_context = StartNavigation(GURL("https://www.google.com/first"));
  auto second_context = StartNavigation(GURL("https://www.google.com/second"));

  auto policy = EvaluateRequest(MakeRequest(@"https://example.com/from_2nd"));
  EXPECT_FALSE(policy.ShouldAllowNavigation());

  // Finishing the stale first navigation must not trigger the second's load.
  FinishNavigation(first_context.get());
  FlushPostedTasks();
  EXPECT_FALSE(navigation_manager_->LoadURLWithParamsWasCalled());

  // Finishing the matching second navigation triggers the sanitized load.
  FinishNavigation(second_context.get());
  FlushPostedTasks();
  ASSERT_TRUE(navigation_manager_->LoadURLWithParamsWasCalled());
  auto params = navigation_manager_->GetLastLoadURLWithParams();
  ASSERT_TRUE(params.has_value());
  EXPECT_EQ(GURL("https://example.com/from_2nd"), params->url);
}

// Same-document navigations must not clobber the active navigation or pending
// sanitized load.
TEST_F(VariationsHeaderRedirectTabHelperTest,
       SameDocumentNavigationDoesNotClobberActiveNavigation) {
  auto context = StartNavigation(GURL("https://www.google.com/"));
  auto policy = EvaluateRequest(MakeRequest(@"https://example.com/dest"));
  EXPECT_FALSE(policy.ShouldAllowNavigation());

  auto same_document_context = StartNavigation(
      GURL("https://www.google.com/#frag"), ui::PAGE_TRANSITION_LINK,
      /*is_renderer_initiated=*/true,
      /*is_same_document=*/true);
  FinishNavigation(same_document_context.get());
  FlushPostedTasks();
  EXPECT_FALSE(navigation_manager_->LoadURLWithParamsWasCalled());

  FinishNavigation(context.get());
  FlushPostedTasks();
  ASSERT_TRUE(navigation_manager_->LoadURLWithParamsWasCalled());
  auto params = navigation_manager_->GetLastLoadURLWithParams();
  ASSERT_TRUE(params.has_value());
  EXPECT_EQ(GURL("https://example.com/dest"), params->url);
}

// Safely handles synchronous WebState destruction inside
// `PolicyDecision::Cancel()` without UAF or scheduling a load.
TEST_F(VariationsHeaderRedirectTabHelperTest,
       DoesNotCrashWhenCancelDestroysWebState) {
  std::optional<web::FakeWebState> transient_web_state(std::in_place);
  transient_web_state->SetBrowserState(profile_.get());
  transient_web_state->SetNavigationManager(
      std::make_unique<web::FakeNavigationManager>());
  VariationsHeaderRedirectTabHelper::CreateForWebState(&*transient_web_state);

  const web::WebStatePolicyDecider::RequestInfo info(
      ui::PAGE_TRANSITION_TYPED, /*target_frame_is_main=*/true,
      /*target_frame_is_cross_origin=*/false,
      /*target_window_is_cross_origin=*/false,
      /*is_user_initiated=*/false, /*user_tapped_recently=*/false,
      /*source_frame_origin=*/std::nullopt);
  bool callback_called = false;
  web::WebStatePolicyDecider* policy_decider =
      VariationsHeaderRedirectTabHelper::FromWebState(&*transient_web_state);
  policy_decider->ShouldAllowRequest(
      MakeRequest(@"https://example.com/initial"), info,
      base::BindOnce(
          [](std::optional<web::FakeWebState>* owned_web_state, bool* called,
             web::WebStatePolicyDecider::PolicyDecision decision) {
            *called = true;
            EXPECT_FALSE(decision.ShouldAllowNavigation());
            owned_web_state->reset();
          },
          &transient_web_state, &callback_called));
  EXPECT_TRUE(callback_called);
  EXPECT_FALSE(transient_web_state.has_value());
  FlushPostedTasks();
}

// Real `WKWebView` + `net::EmbeddedTestServer` integration tests verifying
// end-to-end that `X-Client-Data` attached via `WebLoadParams.extra_headers` is
// stripped before any HTTP request is transmitted to a non-Google or HTTP
// redirect target, while preserved across Google HTTPS redirects.
class VariationsHeaderRedirectTabHelperWebViewTest
    : public IOSChromeTestWithWebState {
 protected:
  void SetUp() override {
    IOSChromeTestWithWebState::SetUp();

    http_server_.RegisterRequestMonitor(
        base::BindPostTaskToCurrentDefault(base::BindRepeating(
            &RequestRecorder::Record, http_recorder_.GetWeakPtr())));
    http_server_.RegisterRequestHandler(
        base::BindRepeating(&HandleHttpRequest));
    ASSERT_TRUE(http_server_.Start());

    const GURL http_destination_url =
        http_server_.GetURL("127.0.0.1", kHttpDestinationPath);
    https_server_.RegisterRequestMonitor(
        base::BindPostTaskToCurrentDefault(base::BindRepeating(
            &RequestRecorder::Record, https_recorder_.GetWeakPtr())));
    https_server_.RegisterRequestHandler(
        base::BindRepeating(&HandleHttpsRequest, http_destination_url));
    ASSERT_TRUE(https_server_.Start());

    // Treat `https://127.0.0.1:<port>` as a Google domain while leaving
    // `https://localhost:<port>` as a non-Google third-party host.
    scoped_command_line_.GetProcessCommandLine()->AppendSwitchASCII(
        switches::kGoogleBaseURL,
        https_server_.GetURL("127.0.0.1", "/").spec());

    // Trust the embedded test server's self-signed certificate on both hosts
    // so `WKWebView` completes TLS handshakes without cert errors.
    scoped_refptr<web::CertificatePolicyCache> policy_cache =
        web::BrowserState::GetCertificatePolicyCache(profile());
    scoped_refptr<net::X509Certificate> cert = https_server_.GetCertificate();
    base::RunLoop allow_cert_loop;
    web::GetIOThreadTaskRunner({})->PostTaskAndReply(
        FROM_HERE,
        base::BindOnce(
            [](scoped_refptr<web::CertificatePolicyCache> cache,
               scoped_refptr<net::X509Certificate> server_cert) {
              cache->AllowCertForHost(server_cert.get(), "127.0.0.1",
                                      net::CERT_STATUS_ALL_ERRORS);
              cache->AllowCertForHost(server_cert.get(), "localhost",
                                      net::CERT_STATUS_ALL_ERRORS);
            },
            policy_cache, cert),
        allow_cert_loop.QuitClosure());
    allow_cert_loop.Run();

    web_state()->GetView();
    web_state()->SetKeepRenderProcessAlive(true);
    AttachAdditionalTabHelpersBeforeVariationsHelper();
    VariationsHeaderRedirectTabHelper::CreateForWebState(web_state());
  }

  virtual void AttachAdditionalTabHelpersBeforeVariationsHelper() {
    // No-op. Subclasses override to attach tab helpers before
    // `VariationsHeaderRedirectTabHelper`.
  }

  void LoadWithVariationsHeaderAndWaitForCommit(
      const GURL& start_url,
      const GURL& expected_final_url) {
    const RequestRecorder* expected_recorder =
        expected_final_url.SchemeIsCryptographic() ? &https_recorder_
                                                   : &http_recorder_;
    web::WebState* current_web_state = web_state();
    web::NavigationManager* navigation_manager =
        current_web_state->GetNavigationManager();
    web::NavigationManager::WebLoadParams params(start_url);
    params.transition_type = ui::PAGE_TRANSITION_TYPED;
    params.extra_headers = @{
      base::SysUTF8ToNSString(variations::kClientDataHeader) :
          base::SysUTF8ToNSString(kTestVariationsHeaderValue)
    };
    navigation_manager->LoadURLWithParams(params);

    const std::string expected_path(expected_final_url.path());
    ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
        base::test::ios::kWaitForPageLoadTimeout,
        /*run_message_loop=*/true, ^{
          web::NavigationItem* item =
              navigation_manager->GetLastCommittedItem();
          return !current_web_state->IsLoading() && item &&
                 item->GetURL() == expected_final_url &&
                 !expected_recorder->RequestsForPath(expected_path).empty();
        }));
  }

  base::test::ScopedCommandLine scoped_command_line_;
  // Recorders must outlive the embedded test servers so posted monitor tasks
  // never race with server teardown (destroyed in reverse declaration order).
  RequestRecorder http_recorder_;
  RequestRecorder https_recorder_;
  // `http_server_` is declared before `https_server_` so `https_server_` shuts
  // down first.
  net::EmbeddedTestServer http_server_{
      net::test_server::EmbeddedTestServer::TYPE_HTTP};
  net::EmbeddedTestServer https_server_{
      net::test_server::EmbeddedTestServer::TYPE_HTTPS};
};

// End-to-end WKWebView test: a server-side 302 redirect from an HTTPS Google
// host to a non-Google host delivers `X-Client-Data` on the Google hop, cancels
// the redirected request before it hits the wire, and completes the navigation
// to the non-Google destination with zero `X-Client-Data` leakage.
TEST_F(VariationsHeaderRedirectTabHelperWebViewTest,
       RedirectFromGoogleToNonGoogleStripsHeader) {
  const GURL start_url =
      https_server_.GetURL("127.0.0.1", kRedirectToNonGooglePath);
  const GURL final_url =
      https_server_.GetURL("localhost", kNonGoogleDestinationPath);

  LoadWithVariationsHeaderAndWaitForCommit(start_url, final_url);

  const auto hop1_requests =
      https_recorder_.RequestsForPath(kRedirectToNonGooglePath);
  ASSERT_EQ(1u, hop1_requests.size());
  EXPECT_EQ(kTestVariationsHeaderValue, hop1_requests[0].client_data_header);

  const auto hop2_requests =
      https_recorder_.RequestsForPath(kNonGoogleDestinationPath);
  ASSERT_EQ(1u, hop2_requests.size());
  EXPECT_FALSE(hop2_requests[0].client_data_header.has_value());
}

// End-to-end WKWebView test: a server-side 302 redirect between two eligible
// HTTPS Google URLs preserves `X-Client-Data` on both hops without cancelling.
TEST_F(VariationsHeaderRedirectTabHelperWebViewTest,
       RedirectFromGoogleToGooglePreservesHeader) {
  const GURL start_url =
      https_server_.GetURL("127.0.0.1", kRedirectToGooglePath);
  const GURL final_url =
      https_server_.GetURL("127.0.0.1", kGoogleDestinationPath);

  LoadWithVariationsHeaderAndWaitForCommit(start_url, final_url);

  const auto hop1_requests =
      https_recorder_.RequestsForPath(kRedirectToGooglePath);
  ASSERT_EQ(1u, hop1_requests.size());
  EXPECT_EQ(kTestVariationsHeaderValue, hop1_requests[0].client_data_header);

  const auto hop2_requests =
      https_recorder_.RequestsForPath(kGoogleDestinationPath);
  ASSERT_EQ(1u, hop2_requests.size());
  EXPECT_EQ(kTestVariationsHeaderValue, hop2_requests[0].client_data_header);
}

// End-to-end WKWebView test: a server-side 302 redirect downgrading from HTTPS
// Google to plaintext HTTP strips `X-Client-Data` before the HTTP request is
// transmitted.
TEST_F(VariationsHeaderRedirectTabHelperWebViewTest,
       RedirectFromGoogleHttpsToHttpStripsHeader) {
  const GURL start_url = https_server_.GetURL("127.0.0.1", kRedirectToHttpPath);
  const GURL final_url = http_server_.GetURL("127.0.0.1", kHttpDestinationPath);

  LoadWithVariationsHeaderAndWaitForCommit(start_url, final_url);

  const auto hop1_requests =
      https_recorder_.RequestsForPath(kRedirectToHttpPath);
  ASSERT_EQ(1u, hop1_requests.size());
  EXPECT_EQ(kTestVariationsHeaderValue, hop1_requests[0].client_data_header);

  const auto hop2_requests =
      http_recorder_.RequestsForPath(kHttpDestinationPath);
  ASSERT_EQ(1u, hop2_requests.size());
  EXPECT_FALSE(hop2_requests[0].client_data_header.has_value());
}

// End-to-end WKWebView test: in a multi-hop chain (Google HTTPS -> Google
// HTTPS -> non-Google HTTPS), `X-Client-Data` is kept on both Google hops and
// stripped before the third-party hop.
TEST_F(VariationsHeaderRedirectTabHelperWebViewTest,
       MultiHopGoogleToGoogleToNonGoogleStripsHeaderAtNonGoogleHop) {
  const GURL start_url = https_server_.GetURL("127.0.0.1", kMultiHopFirstPath);
  const GURL final_url =
      https_server_.GetURL("localhost", kNonGoogleDestinationPath);

  LoadWithVariationsHeaderAndWaitForCommit(start_url, final_url);

  const auto hop1_requests =
      https_recorder_.RequestsForPath(kMultiHopFirstPath);
  ASSERT_EQ(1u, hop1_requests.size());
  EXPECT_EQ(kTestVariationsHeaderValue, hop1_requests[0].client_data_header);

  const auto hop2_requests =
      https_recorder_.RequestsForPath(kMultiHopSecondPath);
  ASSERT_EQ(1u, hop2_requests.size());
  EXPECT_EQ(kTestVariationsHeaderValue, hop2_requests[0].client_data_header);

  const auto hop3_requests =
      https_recorder_.RequestsForPath(kNonGoogleDestinationPath);
  ASSERT_EQ(1u, hop3_requests.size());
  EXPECT_FALSE(hop3_requests[0].client_data_header.has_value());
}

// End-to-end WKWebView fixture verifying interoperability with
// `HttpsOnlyModeUpgradeTabHelper` attached before
// `VariationsHeaderRedirectTabHelper` (matching `AttachTabHelpers`).
// `HttpsUpgradesFeatureInitializer` is listed first so `ScopedFeatureList`
// initializes before `IOSChromeTestWithWebState::task_environment_` and
// destroys after it.
class VariationsHeaderRedirectTabHelperHttpsUpgradesWebViewTest
    : private HttpsUpgradesFeatureInitializer,
      public VariationsHeaderRedirectTabHelperWebViewTest {
 protected:
  void AttachAdditionalTabHelpersBeforeVariationsHelper() override {
    PrefService* prefs = profile()->GetPrefs();
    prefs->SetBoolean(prefs::kHttpsOnlyModeEnabled, false);

    HttpsUpgradeService* service =
        HttpsUpgradeServiceFactory::GetForProfile(profile());
    service->SetHttpsPortForTesting(https_server_.port(),
                                    /*use_fake_https_for_testing=*/false);
    service->SetFallbackHttpPortForTesting(http_server_.port());

    HttpsOnlyModeContainer::CreateForWebState(web_state());
    HttpsOnlyModeUpgradeTabHelper::CreateForWebState(web_state(), prefs,
                                                     service);
  }
};

// When `HttpsOnlyModeUpgradeTabHelper` is attached before
// `VariationsHeaderRedirectTabHelper` and HTTPS-Upgrades is enabled, an
// HTTPS->HTTP redirect is upgraded to HTTPS before any cleartext HTTP request
// hits the wire, and the upgraded load omits `X-Client-Data`.
TEST_F(VariationsHeaderRedirectTabHelperHttpsUpgradesWebViewTest,
       RedirectToHttpUpgradesWithoutCleartextOrVariationsHeader) {
  const GURL start_url = https_server_.GetURL("127.0.0.1", kRedirectToHttpPath);
  const GURL upgraded_final_url =
      https_server_.GetURL("127.0.0.1", kHttpDestinationPath);

  LoadWithVariationsHeaderAndWaitForCommit(start_url, upgraded_final_url);

  const auto hop1_requests =
      https_recorder_.RequestsForPath(kRedirectToHttpPath);
  ASSERT_EQ(1u, hop1_requests.size());
  EXPECT_EQ(kTestVariationsHeaderValue, hop1_requests[0].client_data_header);

  // Zero cleartext HTTP requests must hit the wire.
  EXPECT_TRUE(http_recorder_.RequestsForPath(kHttpDestinationPath).empty());

  const auto upgraded_requests =
      https_recorder_.RequestsForPath(kHttpDestinationPath);
  ASSERT_EQ(1u, upgraded_requests.size());
  EXPECT_FALSE(upgraded_requests[0].client_data_header.has_value());
}

// When the HTTP destination host is allowlisted for HTTP in
// `HttpsUpgradeService`, `HttpsOnlyModeUpgradeTabHelper` allows the redirect
// and `VariationsHeaderRedirectTabHelper` strips `X-Client-Data` before the
// HTTP request is transmitted.
TEST_F(VariationsHeaderRedirectTabHelperHttpsUpgradesWebViewTest,
       RedirectToAllowlistedHttpStripsVariationsHeader) {
  HttpsUpgradeService* service =
      HttpsUpgradeServiceFactory::GetForProfile(profile());
  service->AllowHttpForHost("127.0.0.1");

  const GURL start_url = https_server_.GetURL("127.0.0.1", kRedirectToHttpPath);
  const GURL final_url = http_server_.GetURL("127.0.0.1", kHttpDestinationPath);

  LoadWithVariationsHeaderAndWaitForCommit(start_url, final_url);

  const auto hop1_requests =
      https_recorder_.RequestsForPath(kRedirectToHttpPath);
  ASSERT_EQ(1u, hop1_requests.size());
  EXPECT_EQ(kTestVariationsHeaderValue, hop1_requests[0].client_data_header);

  const auto hop2_requests =
      http_recorder_.RequestsForPath(kHttpDestinationPath);
  ASSERT_EQ(1u, hop2_requests.size());
  EXPECT_FALSE(hop2_requests[0].client_data_header.has_value());
}
