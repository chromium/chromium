// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_MODEL_ACTOR_WEB_STATE_POLICY_DECIDER_H_
#define IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_MODEL_ACTOR_WEB_STATE_POLICY_DECIDER_H_

#import <optional>
#import <string>

#import "base/functional/callback.h"
#import "base/memory/raw_ptr.h"
#import "base/memory/weak_ptr.h"
#import "components/actor/public/mojom/actor_types.mojom-forward.h"
#import "components/origin_gating/core/gating_decision.h"
#import "components/origin_gating/core/origin_gating_checker.h"
#import "components/origin_gating/core/origin_gating_service.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_types.h"
#import "ios/web/public/navigation/web_state_policy_decider.h"

class GURL;

namespace actor {
// Context passed to `OriginGatingChecker::ComputeGatingDecision` for
// `GateableEvent::kNavigationResponse` checks so response-specific
// predicates can inspect the response MIME type.
struct NavigationResponseGatingContext
    : public origin_gating::GatingDecisionContext {
  explicit NavigationResponseGatingContext(
      std::optional<std::string> response_mime_type);
  ~NavigationResponseGatingContext() override;

  std::optional<std::string> response_mime_type;
};

// Callback invoked when a navigation is blocked by origin gating.
using NavigationBlockedCallback =
    base::RepeatingCallback<void(mojom::ActionResultCode)>;

// A policy decider that gates navigations on WebStates controlled by the
// ActorTask
class ActorWebStatePolicyDecider : public web::WebStatePolicyDecider {
 public:
  ActorWebStatePolicyDecider(
      web::WebState* web_state,
      origin_gating::OriginGatingService* gating_service,
      origin_gating::CheckerId gating_checker_id,
      ActorTaskId task_id,
      NavigationBlockedCallback navigation_blocked_callback);
  ~ActorWebStatePolicyDecider() override;

  ActorWebStatePolicyDecider(const ActorWebStatePolicyDecider&) = delete;
  ActorWebStatePolicyDecider& operator=(const ActorWebStatePolicyDecider&) =
      delete;

  // web::WebStatePolicyDecider:
  void ShouldAllowRequest(
      NSURLRequest* request,
      web::WebStatePolicyDecider::RequestInfo request_info,
      web::WebStatePolicyDecider::PolicyDecisionCallback callback) override;

  void ShouldAllowResponse(
      NSURLResponse* response,
      web::WebStatePolicyDecider::ResponseInfo response_info,
      web::WebStatePolicyDecider::PolicyDecisionCallback callback) override;

 private:
  // Evaluates `GateableEvent::kNavigationResponse` for a navigation from
  // `source_url` to `destination_url` with optional `response_mime_type`.
  void ComputeResponseGatingDecision(
      const GURL& source_url,
      const GURL& destination_url,
      std::optional<std::string> response_mime_type,
      web::WebStatePolicyDecider::PolicyDecisionCallback callback);

  // Handles the `kNavigationRequest` decision for
  // `PAGE_TRANSITION_FORWARD_BACK` navigations, chaining a response-level
  // check because WKWebView BFCache restorations skip `ShouldAllowResponse`.
  void OnForwardBackRequestGatingDecision(
      const GURL& source_url,
      const GURL& destination_url,
      web::WebStatePolicyDecider::PolicyDecisionCallback callback,
      std::unique_ptr<origin_gating::GatingDecisionContext> context,
      origin_gating::GatingDecision decision);

  void OnGatingDecisionComputed(
      web::WebStatePolicyDecider::PolicyDecisionCallback callback,
      std::unique_ptr<origin_gating::GatingDecisionContext> context,
      origin_gating::GatingDecision decision);

  raw_ptr<origin_gating::OriginGatingService> gating_service_ = nullptr;
  origin_gating::CheckerId gating_checker_id_;
  const ActorTaskId task_id_;
  NavigationBlockedCallback navigation_blocked_callback_;

  base::WeakPtrFactory<ActorWebStatePolicyDecider> weak_ptr_factory_{this};
};

}  // namespace actor

#endif  // IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_MODEL_ACTOR_WEB_STATE_POLICY_DECIDER_H_
