// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/actor/model/actor_web_state_policy_decider.h"

#import <memory>
#import <optional>

#import "base/test/scoped_feature_list.h"
#import "base/test/test_future.h"
#import "components/origin_gating/core/origin_gating_configuration.h"
#import "components/origin_gating/core/origin_gating_registration.h"
#import "components/origin_gating/core/origin_gating_service.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_types.h"
#import "ios/chrome/browser/intelligence/actor/util/actor_test_utils.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"

namespace actor {

namespace {

inline constexpr ActorTaskId kTestTaskId = ActorTaskId(42);

// Delegate that records the MIME type attached to
// `NavigationResponseGatingContext`.
class MimeCapturingOriginGatingDelegate
    : public FakeOriginGatingCheckerDelegate {
 public:
  MimeCapturingOriginGatingDelegate()
      : FakeOriginGatingCheckerDelegate(/*is_allowed=*/true) {}

  void OnNoVerdict(
      origin_gating::GatingDecisionContext* context,
      const origin_gating::GateableEvent& event,
      bool requires_user_confirmation,
      base::OnceCallback<void(NoVerdictResult)> callback) override {
    if (context) {
      captured_mime_type_ =
          static_cast<const NavigationResponseGatingContext*>(context)
              ->response_mime_type;
    }
    FakeOriginGatingCheckerDelegate::OnNoVerdict(
        context, event, requires_user_confirmation, std::move(callback));
  }

  const std::optional<std::string>& captured_mime_type() const {
    return captured_mime_type_;
  }

 private:
  std::optional<std::string> captured_mime_type_;
};

// Delegate that allows configuring separate decisions for
// `kNavigationRequest` and `kNavigationResponse` events and records which
// stages were evaluated.
class EventAwareOriginGatingDelegate : public FakeOriginGatingCheckerDelegate {
 public:
  EventAwareOriginGatingDelegate(bool allow_request, bool allow_response)
      : FakeOriginGatingCheckerDelegate(/*is_allowed=*/true),
        allow_request_(allow_request),
        allow_response_(allow_response) {}

  void OnNoVerdict(
      origin_gating::GatingDecisionContext* context,
      const origin_gating::GateableEvent& event,
      bool requires_user_confirmation,
      base::OnceCallback<void(NoVerdictResult)> callback) override {
    if (event.is_navigation_request()) {
      saw_navigation_request_ = true;
      std::move(callback).Run({.is_allowed = allow_request_,
                               .did_prompt_user = false,
                               .bypass_cache = true});
      return;
    }
    if (event.is_navigation_response()) {
      saw_navigation_response_ = true;
      if (context) {
        captured_response_mime_type_ =
            static_cast<const NavigationResponseGatingContext*>(context)
                ->response_mime_type;
      }
      std::move(callback).Run({.is_allowed = allow_response_,
                               .did_prompt_user = false,
                               .bypass_cache = true});
      return;
    }
    FakeOriginGatingCheckerDelegate::OnNoVerdict(
        context, event, requires_user_confirmation, std::move(callback));
  }

  bool saw_navigation_request() const { return saw_navigation_request_; }
  bool saw_navigation_response() const { return saw_navigation_response_; }
  const std::optional<std::string>& captured_response_mime_type() const {
    return captured_response_mime_type_;
  }

 private:
  const bool allow_request_;
  const bool allow_response_;
  bool saw_navigation_request_ = false;
  bool saw_navigation_response_ = false;
  std::optional<std::string> captured_response_mime_type_;
};
}  // namespace

class ActorWebStatePolicyDeciderTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();
    web_state_ = std::make_unique<web::FakeWebState>();
  }

  std::unique_ptr<origin_gating::OriginGatingRegistration>
  CreateCheckerRegistration(FakeOriginGatingCheckerDelegate& delegate) {
    return gating_service_->CreateAndRegisterChecker(
        delegate.GetWeakPtr(),
        origin_gating::OriginGatingConfiguration(
            /*predicates=*/{},
            origin_gating::OriginGatingConfiguration::CacheScope::kOrigin));
  }

  web::WebStatePolicyDecider::RequestInfo CreateRequestInfo(
      bool target_frame_is_main = true,
      ui::PageTransition transition_type =
          ui::PageTransition::PAGE_TRANSITION_LINK) {
    return web::WebStatePolicyDecider::RequestInfo(
        transition_type,
        /*target_frame_is_main=*/target_frame_is_main,
        /*target_frame_is_cross_origin=*/false,
        /*target_window_is_cross_origin=*/false,
        /*is_user_initiated=*/false,
        /*user_tapped_recently=*/false,
        /*source_frame_origin=*/std::nullopt);
  }

  web::WebStatePolicyDecider::ResponseInfo CreateResponseInfo(
      bool for_main_frame = true) {
    return web::WebStatePolicyDecider::ResponseInfo(
        /*for_main_frame=*/for_main_frame);
  }

  web::WebTaskEnvironment task_environment_;
  std::unique_ptr<origin_gating::OriginGatingService> gating_service_ =
      origin_gating::OriginGatingService::CreateForTesting();
  std::unique_ptr<web::FakeWebState> web_state_;
};

// Test that a permissible navigation request is allowed and do not stop the
// task.
TEST_F(ActorWebStatePolicyDeciderTest, AllowsPermissibleNavigation) {
  FakeOriginGatingCheckerDelegate delegate(/*is_allowed=*/true);
  std::unique_ptr<origin_gating::OriginGatingRegistration> registration =
      CreateCheckerRegistration(delegate);

  base::test::TestFuture<mojom::ActionResultCode> blocked_future;
  ActorWebStatePolicyDecider decider(web_state_.get(), gating_service_.get(),
                                     registration->id(), kTestTaskId,
                                     blocked_future.GetRepeatingCallback());

  NSURLRequest* request =
      [NSURLRequest requestWithURL:[NSURL URLWithString:@"https://safe.com"]];
  base::test::TestFuture<web::WebStatePolicyDecider::PolicyDecision>
      decision_future;

  decider.ShouldAllowRequest(request, CreateRequestInfo(),
                             decision_future.GetCallback());

  EXPECT_TRUE(decision_future.Get().ShouldAllowNavigation());
  EXPECT_FALSE(blocked_future.IsReady());
}

// Test that blocked navigations are cancelled and invoke StopTask with
// kBrowserFailure.
TEST_F(ActorWebStatePolicyDeciderTest, CancelsBlockedNavigationAndReportsCode) {
  FakeOriginGatingCheckerDelegate delegate(/*is_allowed=*/false);
  std::unique_ptr<origin_gating::OriginGatingRegistration> registration =
      CreateCheckerRegistration(delegate);

  base::test::TestFuture<mojom::ActionResultCode> blocked_future;
  ActorWebStatePolicyDecider decider(web_state_.get(), gating_service_.get(),
                                     registration->id(), kTestTaskId,
                                     blocked_future.GetRepeatingCallback());

  NSURLRequest* request = [NSURLRequest
      requestWithURL:[NSURL URLWithString:@"https://malicious.com"]];
  base::test::TestFuture<web::WebStatePolicyDecider::PolicyDecision>
      decision_future;

  decider.ShouldAllowRequest(request, CreateRequestInfo(),
                             decision_future.GetCallback());

  EXPECT_TRUE(decision_future.Get().ShouldCancelNavigation());
  EXPECT_EQ(blocked_future.Get(),
            mojom::ActionResultCode::kTriggeredNavigationBlocked);
}

// Tests that navigations are allowed when `kActorOriginGating` is disabled.
TEST_F(ActorWebStatePolicyDeciderTest, AllowsNavigationWhenFeatureDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(kActorOriginGating);

  // Even if the delegate would block, disabling the feature bypasses the check.
  FakeOriginGatingCheckerDelegate delegate(/*is_allowed=*/false);
  std::unique_ptr<origin_gating::OriginGatingRegistration> registration =
      CreateCheckerRegistration(delegate);

  base::test::TestFuture<mojom::ActionResultCode> blocked_future;
  ActorWebStatePolicyDecider decider(web_state_.get(), gating_service_.get(),
                                     registration->id(), kTestTaskId,
                                     blocked_future.GetRepeatingCallback());

  NSURLRequest* request = [NSURLRequest
      requestWithURL:[NSURL URLWithString:@"https://malicious.com"]];
  base::test::TestFuture<web::WebStatePolicyDecider::PolicyDecision>
      decision_future;

  decider.ShouldAllowRequest(request, CreateRequestInfo(),
                             decision_future.GetCallback());

  EXPECT_TRUE(decision_future.Get().ShouldAllowNavigation());
  EXPECT_FALSE(blocked_future.IsReady());
}

// Test that navigations are cancelled when the checker is null.
TEST_F(ActorWebStatePolicyDeciderTest, CancelsNavigationWhenCheckerIsNull) {
  base::test::TestFuture<mojom::ActionResultCode> blocked_future;
  ActorWebStatePolicyDecider decider(web_state_.get(),
                                     /*gating_service=*/nullptr,
                                     origin_gating::CheckerId(), kTestTaskId,
                                     blocked_future.GetRepeatingCallback());

  NSURLRequest* request = [NSURLRequest
      requestWithURL:[NSURL URLWithString:@"https://malicious.com"]];
  base::test::TestFuture<web::WebStatePolicyDecider::PolicyDecision>
      decision_future;

  decider.ShouldAllowRequest(request, CreateRequestInfo(),
                             decision_future.GetCallback());

  EXPECT_TRUE(decision_future.Get().ShouldCancelNavigation());
  EXPECT_EQ(blocked_future.Get(),
            mojom::ActionResultCode::kTriggeredNavigationBlocked);
}

// Test that subframe navigations are allowed without gating.
TEST_F(ActorWebStatePolicyDeciderTest, AllowsSubframeNavigation) {
  FakeOriginGatingCheckerDelegate delegate(/*is_allowed=*/false);
  std::unique_ptr<origin_gating::OriginGatingRegistration> registration =
      CreateCheckerRegistration(delegate);

  base::test::TestFuture<mojom::ActionResultCode> blocked_future;
  ActorWebStatePolicyDecider decider(web_state_.get(), gating_service_.get(),
                                     registration->id(), kTestTaskId,
                                     blocked_future.GetRepeatingCallback());

  NSURLRequest* request = [NSURLRequest
      requestWithURL:[NSURL URLWithString:@"https://malicious.com"]];
  base::test::TestFuture<web::WebStatePolicyDecider::PolicyDecision>
      decision_future;

  decider.ShouldAllowRequest(request,
                             CreateRequestInfo(/*target_frame_is_main*/ false),
                             decision_future.GetCallback());

  EXPECT_TRUE(decision_future.Get().ShouldAllowNavigation());
  EXPECT_FALSE(blocked_future.IsReady());
}

// Test that invalid URLs are rejected.
TEST_F(ActorWebStatePolicyDeciderTest, CancelsInvalidUrl) {
  FakeOriginGatingCheckerDelegate delegate(/*is_allowed=*/true);
  std::unique_ptr<origin_gating::OriginGatingRegistration> registration =
      CreateCheckerRegistration(delegate);

  base::test::TestFuture<mojom::ActionResultCode> blocked_future;
  ActorWebStatePolicyDecider decider(web_state_.get(), gating_service_.get(),
                                     registration->id(), kTestTaskId,
                                     blocked_future.GetRepeatingCallback());

  NSURLRequest* request =
      [NSURLRequest requestWithURL:[NSURL URLWithString:@""]];
  base::test::TestFuture<web::WebStatePolicyDecider::PolicyDecision>
      decision_future;

  decider.ShouldAllowRequest(request, CreateRequestInfo(),
                             decision_future.GetCallback());

  EXPECT_TRUE(decision_future.Get().ShouldCancelNavigation());
  EXPECT_FALSE(blocked_future.IsReady());
}

// Tests that `AUTO_TOPLEVEL` navigations are gated in `ShouldAllowRequest`.
TEST_F(ActorWebStatePolicyDeciderTest, CancelsBlockedAutoToplevelNavigation) {
  FakeOriginGatingCheckerDelegate delegate(/*is_allowed=*/false);
  std::unique_ptr<origin_gating::OriginGatingRegistration> registration =
      CreateCheckerRegistration(delegate);

  base::test::TestFuture<mojom::ActionResultCode> blocked_future;
  ActorWebStatePolicyDecider decider(web_state_.get(), gating_service_.get(),
                                     registration->id(), kTestTaskId,
                                     blocked_future.GetRepeatingCallback());

  NSURLRequest* request = [NSURLRequest
      requestWithURL:[NSURL URLWithString:@"https://malicious.com"]];
  base::test::TestFuture<web::WebStatePolicyDecider::PolicyDecision>
      decision_future;

  decider.ShouldAllowRequest(
      request,
      CreateRequestInfo(/*target_frame_is_main=*/true,
                        ui::PageTransition::PAGE_TRANSITION_AUTO_TOPLEVEL),
      decision_future.GetCallback());

  EXPECT_TRUE(decision_future.Get().ShouldCancelNavigation());
  EXPECT_EQ(blocked_future.Get(),
            mojom::ActionResultCode::kTriggeredNavigationBlocked);
}

// Tests that `FORWARD_BACK` navigations are gated in `ShouldAllowRequest`.
TEST_F(ActorWebStatePolicyDeciderTest, CancelsBlockedForwardBackNavigation) {
  FakeOriginGatingCheckerDelegate delegate(/*is_allowed=*/false);
  std::unique_ptr<origin_gating::OriginGatingRegistration> registration =
      CreateCheckerRegistration(delegate);

  base::test::TestFuture<mojom::ActionResultCode> blocked_future;
  ActorWebStatePolicyDecider decider(web_state_.get(), gating_service_.get(),
                                     registration->id(), kTestTaskId,
                                     blocked_future.GetRepeatingCallback());

  NSURLRequest* request = [NSURLRequest
      requestWithURL:[NSURL URLWithString:@"https://malicious.com"]];
  base::test::TestFuture<web::WebStatePolicyDecider::PolicyDecision>
      decision_future;

  const ui::PageTransition forward_back_transition = ui::PageTransitionFromInt(
      ui::PageTransition::PAGE_TRANSITION_TYPED |
      ui::PageTransition::PAGE_TRANSITION_FORWARD_BACK);

  decider.ShouldAllowRequest(
      request,
      CreateRequestInfo(/*target_frame_is_main=*/true, forward_back_transition),
      decision_future.GetCallback());

  EXPECT_TRUE(decision_future.Get().ShouldCancelNavigation());
  EXPECT_EQ(blocked_future.Get(),
            mojom::ActionResultCode::kTriggeredNavigationBlocked);
}

// Test that redirected FORWARD_BACK navigations are not bypassed and are
// gated.
TEST_F(ActorWebStatePolicyDeciderTest, CancelsRedirectedForwardBackNavigation) {
  FakeOriginGatingCheckerDelegate delegate(/*is_allowed=*/false);
  std::unique_ptr<origin_gating::OriginGatingRegistration> registration =
      CreateCheckerRegistration(delegate);

  base::test::TestFuture<mojom::ActionResultCode> blocked_future;
  ActorWebStatePolicyDecider decider(web_state_.get(), gating_service_.get(),
                                     registration->id(), kTestTaskId,
                                     blocked_future.GetRepeatingCallback());

  NSURLRequest* request = [NSURLRequest
      requestWithURL:[NSURL URLWithString:@"https://malicious.com"]];
  base::test::TestFuture<web::WebStatePolicyDecider::PolicyDecision>
      decision_future;

  const ui::PageTransition redirected_forward_back_transition =
      ui::PageTransitionFromInt(
          ui::PageTransition::PAGE_TRANSITION_TYPED |
          ui::PageTransition::PAGE_TRANSITION_FORWARD_BACK |
          ui::PageTransition::PAGE_TRANSITION_SERVER_REDIRECT);

  decider.ShouldAllowRequest(
      request,
      CreateRequestInfo(/*target_frame_is_main=*/true,
                        redirected_forward_back_transition),
      decision_future.GetCallback());

  EXPECT_TRUE(decision_future.Get().ShouldCancelNavigation());
  EXPECT_EQ(blocked_future.Get(),
            mojom::ActionResultCode::kTriggeredNavigationBlocked);
}

// Test that redirected AUTO_TOPLEVEL navigations are not bypassed and are
// gated.
TEST_F(ActorWebStatePolicyDeciderTest,
       CancelsRedirectedAutoToplevelNavigation) {
  FakeOriginGatingCheckerDelegate delegate(/*is_allowed=*/false);
  std::unique_ptr<origin_gating::OriginGatingRegistration> registration =
      CreateCheckerRegistration(delegate);

  base::test::TestFuture<mojom::ActionResultCode> blocked_future;
  ActorWebStatePolicyDecider decider(web_state_.get(), gating_service_.get(),
                                     registration->id(), kTestTaskId,
                                     blocked_future.GetRepeatingCallback());

  NSURLRequest* request = [NSURLRequest
      requestWithURL:[NSURL URLWithString:@"https://malicious.com"]];
  base::test::TestFuture<web::WebStatePolicyDecider::PolicyDecision>
      decision_future;

  const ui::PageTransition redirected_transition = ui::PageTransitionFromInt(
      ui::PageTransition::PAGE_TRANSITION_AUTO_TOPLEVEL |
      ui::PageTransition::PAGE_TRANSITION_SERVER_REDIRECT);

  decider.ShouldAllowRequest(
      request,
      CreateRequestInfo(/*target_frame_is_main=*/true, redirected_transition),
      decision_future.GetCallback());

  EXPECT_TRUE(decision_future.Get().ShouldCancelNavigation());
  EXPECT_EQ(blocked_future.Get(),
            mojom::ActionResultCode::kTriggeredNavigationBlocked);
}

// Tests that `FORWARD_BACK` navigations evaluate response-level gating during
// `ShouldAllowRequest` (covering WKWebView BFCache restorations that skip
// `ShouldAllowResponse`).
TEST_F(ActorWebStatePolicyDeciderTest,
       ForwardBackRequestEvaluatesResponseGating) {
  EventAwareOriginGatingDelegate delegate(/*allow_request=*/true,
                                          /*allow_response=*/false);
  std::unique_ptr<origin_gating::OriginGatingRegistration> registration =
      CreateCheckerRegistration(delegate);

  base::test::TestFuture<mojom::ActionResultCode> blocked_future;
  ActorWebStatePolicyDecider decider(web_state_.get(), gating_service_.get(),
                                     registration->id(), kTestTaskId,
                                     blocked_future.GetRepeatingCallback());

  NSURLRequest* request = [NSURLRequest
      requestWithURL:[NSURL URLWithString:@"https://malicious.com"]];
  const ui::PageTransition forward_back_transition = ui::PageTransitionFromInt(
      ui::PageTransition::PAGE_TRANSITION_LINK |
      ui::PageTransition::PAGE_TRANSITION_FORWARD_BACK);
  base::test::TestFuture<web::WebStatePolicyDecider::PolicyDecision>
      decision_future;

  decider.ShouldAllowRequest(
      request,
      CreateRequestInfo(/*target_frame_is_main=*/true, forward_back_transition),
      decision_future.GetCallback());

  EXPECT_TRUE(decision_future.Get().ShouldCancelNavigation());
  EXPECT_EQ(blocked_future.Get(),
            mojom::ActionResultCode::kTriggeredNavigationBlocked);
  EXPECT_TRUE(delegate.saw_navigation_request());
  EXPECT_TRUE(delegate.saw_navigation_response());
  EXPECT_EQ(delegate.captured_response_mime_type(), std::nullopt);
}

// Tests that `FORWARD_BACK` navigations to `about:blank` allow after
// `kNavigationRequest` without invoking `kNavigationResponse`.
TEST_F(ActorWebStatePolicyDeciderTest,
       ForwardBackAboutBlankSkipsResponseGating) {
  EventAwareOriginGatingDelegate delegate(/*allow_request=*/true,
                                          /*allow_response=*/false);
  std::unique_ptr<origin_gating::OriginGatingRegistration> registration =
      CreateCheckerRegistration(delegate);

  base::test::TestFuture<mojom::ActionResultCode> blocked_future;
  ActorWebStatePolicyDecider decider(web_state_.get(), gating_service_.get(),
                                     registration->id(), kTestTaskId,
                                     blocked_future.GetRepeatingCallback());

  NSURLRequest* request =
      [NSURLRequest requestWithURL:[NSURL URLWithString:@"about:blank"]];
  const ui::PageTransition forward_back_transition = ui::PageTransitionFromInt(
      ui::PageTransition::PAGE_TRANSITION_TYPED |
      ui::PageTransition::PAGE_TRANSITION_FORWARD_BACK);
  base::test::TestFuture<web::WebStatePolicyDecider::PolicyDecision>
      decision_future;

  decider.ShouldAllowRequest(
      request,
      CreateRequestInfo(/*target_frame_is_main=*/true, forward_back_transition),
      decision_future.GetCallback());

  EXPECT_TRUE(decision_future.Get().ShouldAllowNavigation());
  EXPECT_FALSE(blocked_future.IsReady());
  EXPECT_TRUE(delegate.saw_navigation_request());
  EXPECT_FALSE(delegate.saw_navigation_response());
}

// Tests that non-`FORWARD_BACK` requests only evaluate `kNavigationRequest`
// during `ShouldAllowRequest`.
TEST_F(ActorWebStatePolicyDeciderTest,
       NonForwardBackRequestOnlyEvaluatesRequestGating) {
  EventAwareOriginGatingDelegate delegate(/*allow_request=*/true,
                                          /*allow_response=*/false);
  std::unique_ptr<origin_gating::OriginGatingRegistration> registration =
      CreateCheckerRegistration(delegate);

  base::test::TestFuture<mojom::ActionResultCode> blocked_future;
  ActorWebStatePolicyDecider decider(web_state_.get(), gating_service_.get(),
                                     registration->id(), kTestTaskId,
                                     blocked_future.GetRepeatingCallback());

  NSURLRequest* request =
      [NSURLRequest requestWithURL:[NSURL URLWithString:@"https://safe.com"]];
  base::test::TestFuture<web::WebStatePolicyDecider::PolicyDecision>
      decision_future;

  decider.ShouldAllowRequest(
      request,
      CreateRequestInfo(/*target_frame_is_main=*/true,
                        ui::PageTransition::PAGE_TRANSITION_AUTO_TOPLEVEL),
      decision_future.GetCallback());

  EXPECT_TRUE(decision_future.Get().ShouldAllowNavigation());
  EXPECT_FALSE(blocked_future.IsReady());
  EXPECT_TRUE(delegate.saw_navigation_request());
  EXPECT_FALSE(delegate.saw_navigation_response());
}

// Test that a permissible navigation response is allowed and does not report
// blocking.
TEST_F(ActorWebStatePolicyDeciderTest, AllowsPermissibleResponse) {
  FakeOriginGatingCheckerDelegate delegate(/*is_allowed*/ true);
  std::unique_ptr<origin_gating::OriginGatingRegistration> registration =
      CreateCheckerRegistration(delegate);

  base::test::TestFuture<mojom::ActionResultCode> blocked_future;
  ActorWebStatePolicyDecider decider(web_state_.get(), gating_service_.get(),
                                     registration->id(), kTestTaskId,
                                     blocked_future.GetRepeatingCallback());

  NSURLResponse* response = [[NSURLResponse alloc]
                initWithURL:[NSURL URLWithString:@"https://safe.com"]
                   MIMEType:@"text/html"
      expectedContentLength:0
           textEncodingName:nil];
  base::test::TestFuture<web::WebStatePolicyDecider::PolicyDecision>
      decision_future;

  decider.ShouldAllowResponse(response,
                              CreateResponseInfo(/*for_main_frame*/ true),
                              decision_future.GetCallback());

  EXPECT_TRUE(decision_future.Get().ShouldAllowNavigation());
  EXPECT_FALSE(blocked_future.IsReady());
}

// Test that blocked responses are cancelled and report
// kTriggeredNavigationBlocked.
TEST_F(ActorWebStatePolicyDeciderTest, CancelsBlockedResponseAndReportsCode) {
  FakeOriginGatingCheckerDelegate delegate(/*is_allowed*/ false);
  std::unique_ptr<origin_gating::OriginGatingRegistration> registration =
      CreateCheckerRegistration(delegate);

  base::test::TestFuture<mojom::ActionResultCode> blocked_future;
  ActorWebStatePolicyDecider decider(web_state_.get(), gating_service_.get(),
                                     registration->id(), kTestTaskId,
                                     blocked_future.GetRepeatingCallback());

  NSURLResponse* response = [[NSURLResponse alloc]
                initWithURL:[NSURL URLWithString:@"https://malicious.com"]
                   MIMEType:@"text/html"
      expectedContentLength:0
           textEncodingName:nil];
  base::test::TestFuture<web::WebStatePolicyDecider::PolicyDecision>
      decision_future;

  decider.ShouldAllowResponse(response,
                              CreateResponseInfo(/*for_main_frame=*/true),
                              decision_future.GetCallback());

  EXPECT_TRUE(decision_future.Get().ShouldCancelNavigation());
  EXPECT_EQ(blocked_future.Get(),
            mojom::ActionResultCode::kTriggeredNavigationBlocked);
}

// Test that responses in subframes are allowed without gating check.
TEST_F(ActorWebStatePolicyDeciderTest, ResponseNonMainFrameAllowed) {
  FakeOriginGatingCheckerDelegate delegate(/*is_allowed*/ false);
  std::unique_ptr<origin_gating::OriginGatingRegistration> registration =
      CreateCheckerRegistration(delegate);

  base::test::TestFuture<mojom::ActionResultCode> blocked_future;
  ActorWebStatePolicyDecider decider(web_state_.get(), gating_service_.get(),
                                     registration->id(), kTestTaskId,
                                     blocked_future.GetRepeatingCallback());

  NSURLResponse* response = [[NSURLResponse alloc]
                initWithURL:[NSURL URLWithString:@"https://malicious.com"]
                   MIMEType:@"text/html"
      expectedContentLength:0
           textEncodingName:nil];
  base::test::TestFuture<web::WebStatePolicyDecider::PolicyDecision>
      decision_future;

  decider.ShouldAllowResponse(response,
                              CreateResponseInfo(/*for_main_frame*/ false),
                              decision_future.GetCallback());

  EXPECT_TRUE(decision_future.Get().ShouldAllowNavigation());
  EXPECT_FALSE(blocked_future.IsReady());
}

// Tests that `ShouldAllowResponse` extracts and lowercases `response.MIMEType`
// into `NavigationResponseGatingContext`.
TEST_F(ActorWebStatePolicyDeciderTest,
       ShouldAllowResponseExtractsLowercasedMimeType) {
  MimeCapturingOriginGatingDelegate delegate;
  std::unique_ptr<origin_gating::OriginGatingRegistration> registration =
      CreateCheckerRegistration(delegate);

  base::test::TestFuture<mojom::ActionResultCode> blocked_future;
  ActorWebStatePolicyDecider decider(web_state_.get(), gating_service_.get(),
                                     registration->id(), kTestTaskId,
                                     blocked_future.GetRepeatingCallback());

  NSURLResponse* response = [[NSURLResponse alloc]
                initWithURL:[NSURL URLWithString:@"https://safe.com/data"]
                   MIMEType:@"Application/JSON"
      expectedContentLength:0
           textEncodingName:nil];
  base::test::TestFuture<web::WebStatePolicyDecider::PolicyDecision>
      decision_future;

  decider.ShouldAllowResponse(response,
                              CreateResponseInfo(/*for_main_frame=*/true),
                              decision_future.GetCallback());

  EXPECT_TRUE(decision_future.Get().ShouldAllowNavigation());
  EXPECT_EQ(delegate.captured_mime_type(), "application/json");
}

// Tests that `ShouldAllowResponse` passes `std::nullopt` when the response has
// an empty MIME type.
TEST_F(ActorWebStatePolicyDeciderTest,
       ShouldAllowResponseHandlesEmptyMimeType) {
  MimeCapturingOriginGatingDelegate delegate;
  std::unique_ptr<origin_gating::OriginGatingRegistration> registration =
      CreateCheckerRegistration(delegate);

  base::test::TestFuture<mojom::ActionResultCode> blocked_future;
  ActorWebStatePolicyDecider decider(web_state_.get(), gating_service_.get(),
                                     registration->id(), kTestTaskId,
                                     blocked_future.GetRepeatingCallback());

  // Note: passing `MIMEType:nil` to `NSURLResponse` defaults to
  // `"application/octet-stream"` in Foundation, so use `@""` for an empty MIME
  // type.
  NSURLResponse* response = [[NSURLResponse alloc]
                initWithURL:[NSURL URLWithString:@"https://safe.com/data"]
                   MIMEType:@""
      expectedContentLength:0
           textEncodingName:nil];
  base::test::TestFuture<web::WebStatePolicyDecider::PolicyDecision>
      decision_future;

  decider.ShouldAllowResponse(response,
                              CreateResponseInfo(/*for_main_frame=*/true),
                              decision_future.GetCallback());

  EXPECT_TRUE(decision_future.Get().ShouldAllowNavigation());
  EXPECT_EQ(delegate.captured_mime_type(), std::nullopt);
}
}  // namespace actor
