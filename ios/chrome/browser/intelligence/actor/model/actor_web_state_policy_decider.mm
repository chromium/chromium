// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/actor/model/actor_web_state_policy_decider.h"

#import <optional>
#import <string>
#import <utility>

#import "base/strings/string_util.h"
#import "base/strings/sys_string_conversions.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/web/public/web_state.h"
#import "net/base/apple/url_conversions.h"

namespace {

// Extracts and lowercases the MIME type from `response`, or returns
// `std::nullopt` if absent or empty.
std::optional<std::string> ExtractMimeType(NSURLResponse* response) {
  NSString* mime_type = response.MIMEType;
  if (mime_type.length == 0) {
    return std::nullopt;
  }
  return base::ToLowerASCII(base::SysNSStringToUTF8(mime_type));
}

}  // namespace

namespace actor {

NavigationResponseGatingContext::NavigationResponseGatingContext(
    std::optional<std::string> response_mime_type)
    : response_mime_type(std::move(response_mime_type)) {}
NavigationResponseGatingContext::~NavigationResponseGatingContext() = default;

ActorWebStatePolicyDecider::ActorWebStatePolicyDecider(
    web::WebState* web_state,
    origin_gating::OriginGatingService* gating_service,
    origin_gating::CheckerId gating_checker_id,
    ActorTaskId task_id,
    NavigationBlockedCallback navigation_blocked_callback)
    : web::WebStatePolicyDecider(web_state),
      gating_service_(gating_service),
      gating_checker_id_(gating_checker_id),
      navigation_blocked_callback_(std::move(navigation_blocked_callback)) {}

ActorWebStatePolicyDecider::~ActorWebStatePolicyDecider() = default;

void ActorWebStatePolicyDecider::ShouldAllowRequest(
    NSURLRequest* request,
    web::WebStatePolicyDecider::RequestInfo request_info,
    web::WebStatePolicyDecider::PolicyDecisionCallback callback) {
  // If the feature is disabled, bypass origin gating.
  if (!IsActorOriginGatingForImplicitNavigationEnabled()) {
    std::move(callback).Run(PolicyDecision::Allow());
    return;
  }

  // Only gate primary main frame navigations.
  if (!request_info.target_frame_is_main) {
    std::move(callback).Run(PolicyDecision::Allow());
    return;
  }

  const GURL destination_url = net::GURLWithNSURL(request.URL);
  if (!destination_url.is_valid()) {
    std::move(callback).Run(PolicyDecision::Cancel());
    return;
  }

  origin_gating::OriginGatingChecker* gating_checker =
      gating_service_ ? gating_service_->GetChecker(gating_checker_id_)
                      : nullptr;

  // Feature is enabled: checker is required. Fail closed if missing.
  if (!gating_checker) {
    if (navigation_blocked_callback_) {
      navigation_blocked_callback_.Run(
          mojom::ActionResultCode::kTriggeredNavigationBlocked);
    }
    std::move(callback).Run(PolicyDecision::Cancel());
    return;
  }

  const GURL source_url =
      web_state() ? web_state()->GetLastCommittedURL() : GURL();
  auto context = std::make_unique<origin_gating::GatingDecisionContext>();
  const bool is_forward_back =
      (request_info.transition_type &
       ui::PageTransition::PAGE_TRANSITION_FORWARD_BACK) != 0;

  origin_gating::GatingDecisionCallback decision_callback =
      is_forward_back
          ? base::BindOnce(
                &ActorWebStatePolicyDecider::OnForwardBackRequestGatingDecision,
                weak_ptr_factory_.GetWeakPtr(), source_url, destination_url,
                std::move(callback))
          : base::BindOnce(
                &ActorWebStatePolicyDecider::OnGatingDecisionComputed,
                weak_ptr_factory_.GetWeakPtr(), std::move(callback));

  gating_checker->ComputeGatingDecision(
      std::move(context),
      origin_gating::GateableEvent(origin_gating::NavigationRequestEvent{
          .source = source_url, .destination = destination_url}),
      std::move(decision_callback));
}

void ActorWebStatePolicyDecider::ShouldAllowResponse(
    NSURLResponse* response,
    web::WebStatePolicyDecider::ResponseInfo response_info,
    web::WebStatePolicyDecider::PolicyDecisionCallback callback) {
  // If the feature is disabled, bypass origin gating.
  if (!IsActorOriginGatingForImplicitNavigationEnabled()) {
    std::move(callback).Run(PolicyDecision::Allow());
    return;
  }

  // Only gate when the response target frame is the main frame.
  if (!response_info.for_main_frame) {
    std::move(callback).Run(PolicyDecision::Allow());
    return;
  }

  const GURL destination_url = net::GURLWithNSURL(response.URL);
  if (!destination_url.is_valid()) {
    std::move(callback).Run(PolicyDecision::Cancel());
    return;
  }

  const GURL source_url =
      web_state() ? web_state()->GetLastCommittedURL() : GURL();
  ComputeResponseGatingDecision(source_url, destination_url,
                                ExtractMimeType(response), std::move(callback));
}

void ActorWebStatePolicyDecider::ComputeResponseGatingDecision(
    const GURL& source_url,
    const GURL& destination_url,
    std::optional<std::string> response_mime_type,
    web::WebStatePolicyDecider::PolicyDecisionCallback callback) {
  origin_gating::OriginGatingChecker* gating_checker =
      gating_service_ ? gating_service_->GetChecker(gating_checker_id_)
                      : nullptr;

  if (!gating_checker) {
    if (navigation_blocked_callback_) {
      navigation_blocked_callback_.Run(
          mojom::ActionResultCode::kTriggeredNavigationBlocked);
    }
    std::move(callback).Run(PolicyDecision::Cancel());
    return;
  }

  auto context = std::make_unique<NavigationResponseGatingContext>(
      std::move(response_mime_type));

  gating_checker->ComputeGatingDecision(
      std::move(context),
      origin_gating::GateableEvent(origin_gating::NavigationResponseEvent{
          .source = source_url, .destination = destination_url}),
      base::BindOnce(&ActorWebStatePolicyDecider::OnGatingDecisionComputed,
                     weak_ptr_factory_.GetWeakPtr(), std::move(callback)));
}

void ActorWebStatePolicyDecider::OnForwardBackRequestGatingDecision(
    const GURL& source_url,
    const GURL& destination_url,
    web::WebStatePolicyDecider::PolicyDecisionCallback callback,
    std::unique_ptr<origin_gating::GatingDecisionContext> context,
    origin_gating::GatingDecision decision) {
  if (!decision.is_allowed) {
    OnGatingDecisionComputed(std::move(callback), std::move(context),
                             std::move(decision));
    return;
  }

  // `about:blank` has an opaque origin and is explicitly allowed via
  // `kAllowAboutBlank` on `kNavigationRequest`; do not pass it into
  // `kNavigationResponse` where opaque origins fail closed.
  if (destination_url.IsAboutBlank()) {
    std::move(callback).Run(PolicyDecision::Allow());
    return;
  }

  // WKWebView BFCache restorations fire `ShouldAllowRequest` but skip
  // `ShouldAllowResponse`, so run response-level gating now (without a MIME
  // type). If the navigation later hits the network, approved origins are
  // cached so `ShouldAllowResponse` still checks MIME type without prompting
  // again.
  ComputeResponseGatingDecision(source_url, destination_url,
                                /*response_mime_type=*/std::nullopt,
                                std::move(callback));
}

void ActorWebStatePolicyDecider::OnGatingDecisionComputed(
    web::WebStatePolicyDecider::PolicyDecisionCallback callback,
    std::unique_ptr<origin_gating::GatingDecisionContext> context,
    origin_gating::GatingDecision decision) {
  if (decision.is_allowed) {
    std::move(callback).Run(PolicyDecision::Allow());
    return;
  }

  // Notify the task/engine that the triggered navigation was blocked
  if (navigation_blocked_callback_) {
    navigation_blocked_callback_.Run(
        mojom::ActionResultCode::kTriggeredNavigationBlocked);
  }

  // Tell WebKit to cancel the HTTP/navigation request.
  std::move(callback).Run(PolicyDecision::Cancel());
}
}  // namespace actor
