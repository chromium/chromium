// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/passwords/model/password_tab_helper.h"

#import <Foundation/Foundation.h>

#import <optional>
#import <string>
#import <string_view>
#import <utility>

#import "base/memory/raw_ptr.h"
#import "base/strings/sys_string_conversions.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/metrics/user_action_tester.h"
#import "base/test/test_future.h"
#import "components/password_manager/core/browser/manage_passwords_referrer.h"
#import "components/password_manager/core/browser/password_manager_constants.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/settings_commands.h"
#import "ios/web/public/navigation/navigation_manager.h"
#import "ios/web/public/test/fakes/fake_web_client.h"
#import "ios/web/public/test/scoped_testing_web_client.h"
#import "ios/web/public/test/web_task_environment.h"
#import "net/test/embedded_test_server/default_handlers.h"
#import "net/test/embedded_test_server/embedded_test_server.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "ui/base/page_transition_types.h"
#import "url/gurl.h"
#import "url/origin.h"

namespace {

constexpr std::string_view kManagePasswordsReferrerHistogram =
    "PasswordManager.ManagePasswordsReferrer";
constexpr std::string_view kOpenPasswordManagerUserAction =
    "MobileWebsiteOpenPasswordManager";

// Test parameters for `PasswordTabHelperTest`. Defaults represent a valid
// navigation that opens Password Settings. Uses string views rather than `GURL`
// or `url::Origin` so test cases can be instantiated before test suite
// initialization without touching URL scheme registries.
struct NavigationTestParams {
  std::string test_name;
  std::string_view url = password_manager::kManageMyPasswordsURL;
  ui::PageTransition transition_type = ui::PAGE_TRANSITION_LINK;
  bool target_frame_is_main = true;
  bool target_frame_is_cross_origin = false;
  bool target_window_is_cross_origin = false;
  // `std::nullopt` produces no source frame origin; any string is passed to
  // `url::Origin::Create(GURL(...))` (e.g., `""` produces an opaque origin).
  std::optional<std::string_view> source_frame_origin_url =
      password_manager::kReferrerURL;
  // Derives an opaque origin from `source_frame_origin_url`.
  bool derive_opaque_source_frame_origin = false;
  bool web_state_visible = true;
  bool has_dispatcher = true;
  bool has_pending_navigation = false;
  bool expect_redirect = false;
};

class PasswordTabHelperTest
    : public PlatformTest,
      public ::testing::WithParamInterface<NavigationTestParams> {
 public:
  PasswordTabHelperTest()
      : web_client_(std::make_unique<web::FakeWebClient>()) {
    profile_ = TestProfileIOS::Builder().Build();

    web::WebState::CreateParams params(profile_.get());
    web_state_ = web::WebState::Create(params);

    PasswordTabHelper::CreateForWebState(web_state_.get());
  }

  void SetUp() override {
    PlatformTest::SetUp();

    id dispatcher = [[CommandDispatcher alloc] init];
    id mockSettingsCommandHandler =
        OCMStrictProtocolMock(@protocol(SettingsCommands));
    dispatcher_ = mockSettingsCommandHandler;
    [dispatcher startDispatchingToTarget:mockSettingsCommandHandler
                             forProtocol:@protocol(SettingsCommands)];

    helper_ = PasswordTabHelper::FromWebState(web_state_.get());
    ASSERT_TRUE(helper_);

    helper_->SetDispatcher(dispatcher);
    web_state_->WasShown();
  }

 protected:
  // Invokes `PasswordTabHelper::ShouldAllowRequest` with a `RequestInfo` built
  // from `params` (`is_user_initiated` and `user_tapped_recently` are always
  // `false`) and returns the synchronous policy decision, or `std::nullopt` if
  // the callback was not invoked synchronously.
  std::optional<web::WebStatePolicyDecider::PolicyDecision>
  RunShouldAllowRequest(const NavigationTestParams& params) {
    NSURLRequest* request = [NSURLRequest
        requestWithURL:[NSURL
                           URLWithString:base::SysUTF8ToNSString(params.url)]];
    std::optional<url::Origin> source_frame_origin =
        params.source_frame_origin_url.transform(
            [&params](std::string_view url) {
              url::Origin origin = url::Origin::Create(GURL(url));
              return params.derive_opaque_source_frame_origin
                         ? origin.DeriveNewOpaqueOrigin()
                         : origin;
            });
    web::WebStatePolicyDecider::RequestInfo request_info(
        params.transition_type, params.target_frame_is_main,
        params.target_frame_is_cross_origin,
        params.target_window_is_cross_origin,
        /*is_user_initiated=*/false,
        /*user_tapped_recently=*/false, std::move(source_frame_origin));

    base::test::TestFuture<web::WebStatePolicyDecider::PolicyDecision> future;
    helper_->ShouldAllowRequest(request, std::move(request_info),
                                future.GetCallback());
    if (!future.IsReady()) {
      return std::nullopt;
    }
    return future.Take();
  }

  web::ScopedTestingWebClient web_client_;
  web::WebTaskEnvironment task_environment_{
      web::WebTaskEnvironment::MainThreadType::IO};
  std::unique_ptr<TestProfileIOS> profile_;
  std::unique_ptr<web::WebState> web_state_;
  raw_ptr<PasswordTabHelper> helper_ = nullptr;
  id dispatcher_;
};

// Tests that `PasswordTabHelper::ShouldAllowRequest` only opens Password
// Settings and cancels the navigation when all preconditions are satisfied.
TEST_P(PasswordTabHelperTest, ShouldAllowRequest) {
  const NavigationTestParams& params = GetParam();

  if (!params.web_state_visible) {
    web_state_->WasHidden();
  }
  if (!params.has_dispatcher) {
    helper_->SetDispatcher(nil);
  }

  std::optional<net::EmbeddedTestServer> test_server;
  if (params.has_pending_navigation) {
    net::EmbeddedTestServer& server = test_server.emplace();
    net::test_server::RegisterDefaultHandlers(&server);
    ASSERT_TRUE(server.Start());
    web::NavigationManager::WebLoadParams load_params(server.GetURL("/echo"));
    web_state_->GetNavigationManager()->LoadURLWithParams(load_params);
    ASSERT_TRUE(web_state_->GetNavigationManager()->GetPendingItem());
  }

  base::HistogramTester histogram_tester;
  base::UserActionTester user_action_tester;
  if (params.expect_redirect) {
    OCMExpect([dispatcher_ showSavedPasswordsSettingsFromViewController:nil]);
  }

  std::optional<web::WebStatePolicyDecider::PolicyDecision> request_policy =
      RunShouldAllowRequest(params);
  if (params.has_pending_navigation) {
    // Stop the pending load before `ASSERT_TRUE` can return early so
    // `web_state_` stops before `test_server` is destroyed.
    web_state_->Stop();
  }
  ASSERT_TRUE(request_policy.has_value());

  EXPECT_OCMOCK_VERIFY(dispatcher_);
  EXPECT_EQ(request_policy->ShouldCancelNavigation(), params.expect_redirect);

  if (params.expect_redirect) {
    histogram_tester.ExpectUniqueSample(
        kManagePasswordsReferrerHistogram,
        password_manager::ManagePasswordsReferrer::kPasswordsGoogleWebsite, 1);
  } else {
    histogram_tester.ExpectTotalCount(kManagePasswordsReferrerHistogram, 0);
  }
  EXPECT_EQ(user_action_tester.GetActionCount(kOpenPasswordManagerUserAction),
            params.expect_redirect ? 1 : 0);
}

INSTANTIATE_TEST_SUITE_P(
    All,
    PasswordTabHelperTest,
    ::testing::ValuesIn<NavigationTestParams>({
        {.test_name = "RedirectsFromReferrerOrigin", .expect_redirect = true},
        {.test_name = "RedirectsFromManagePasswordsOrigin",
         .source_frame_origin_url = password_manager::kManageMyPasswordsURL,
         .expect_redirect = true},
        {.test_name = "RedirectsWhenClientRedirectFromAllowedOrigin",
         .transition_type = ui::PAGE_TRANSITION_CLIENT_REDIRECT,
         .source_frame_origin_url = password_manager::kManageMyPasswordsURL,
         .expect_redirect = true},
        {.test_name = "NoRedirectWhenWrongLink", .url = "https://example.com/"},
        {.test_name = "NoRedirectWhenWrongTransition",
         .transition_type = ui::PAGE_TRANSITION_TYPED},
        {.test_name = "NoRedirectWhenForwardBackTransition",
         .transition_type = ui::PAGE_TRANSITION_FORWARD_BACK},
        {.test_name = "NoRedirectWhenFromAddressBarTransition",
         .transition_type = ui::PageTransitionFromInt(
             ui::PAGE_TRANSITION_LINK | ui::PAGE_TRANSITION_FROM_ADDRESS_BAR)},
        {.test_name = "NoRedirectWhenFromApiTransition",
         .transition_type = ui::PageTransitionFromInt(
             ui::PAGE_TRANSITION_LINK | ui::PAGE_TRANSITION_FROM_API)},
        {.test_name = "NoRedirectWhenServerRedirectTransition",
         .transition_type = ui::PageTransitionFromInt(
             ui::PAGE_TRANSITION_LINK | ui::PAGE_TRANSITION_SERVER_REDIRECT)},
        {.test_name = "NoRedirectWhenMissingSourceFrameOrigin",
         .source_frame_origin_url = std::nullopt},
        {.test_name = "NoRedirectWhenOpaqueSourceFrameOrigin",
         .source_frame_origin_url = ""},
        {.test_name = "NoRedirectWhenDerivedOpaqueSourceFrameOrigin",
         .derive_opaque_source_frame_origin = true},
        {.test_name = "NoRedirectWhenDisallowedSourceFrameOrigin",
         .source_frame_origin_url = "https://example.com/"},
        {.test_name = "NoRedirectWhenHttpReferrerSourceFrameOrigin",
         .source_frame_origin_url = "http://passwords.google/"},
        {.test_name = "NoRedirectWhenHttpManagePasswordsSourceFrameOrigin",
         .source_frame_origin_url = "http://passwords.google.com/"},
        {.test_name = "NoRedirectWhenSubdomainSourceFrameOrigin",
         .source_frame_origin_url = "https://sub.passwords.google.com/"},
        {.test_name = "NoRedirectWhenNonDefaultPortSourceFrameOrigin",
         .source_frame_origin_url = "https://passwords.google.com:8443/"},
        {.test_name = "NoRedirectWhenSubframe", .target_frame_is_main = false},
        {.test_name = "NoRedirectWhenCrossOriginTargetFrame",
         .target_frame_is_cross_origin = true},
        {.test_name = "NoRedirectWhenCrossOriginTargetWindow",
         .target_window_is_cross_origin = true},
        {.test_name = "NoRedirectWhenWebStateHidden",
         .web_state_visible = false},
        {.test_name = "NoRedirectWhenMissingDispatcher",
         .has_dispatcher = false},
        {.test_name = "NoRedirectWhenPendingNavigation",
         .has_pending_navigation = true},
        {.test_name = "NoRedirectWhenPendingNavigationClientRedirect",
         .transition_type = ui::PAGE_TRANSITION_CLIENT_REDIRECT,
         .source_frame_origin_url = password_manager::kManageMyPasswordsURL,
         .has_pending_navigation = true},
    }),
    [](const ::testing::TestParamInfo<NavigationTestParams>& info) {
      return info.param.test_name;
    });

}  // namespace
