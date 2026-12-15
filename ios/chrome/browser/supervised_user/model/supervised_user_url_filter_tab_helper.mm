// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/supervised_user/model/supervised_user_url_filter_tab_helper.h"

#import <utility>

#import "base/functional/callback.h"
#import "base/memory/weak_ptr.h"
#import "base/strings/sys_string_conversions.h"
#import "components/supervised_user/core/browser/supervised_user_interstitial.h"
#import "components/supervised_user/core/browser/supervised_user_url_filtering_service.h"
#import "components/supervised_user/core/browser/supervised_user_utils.h"
#import "components/supervised_user/core/common/features.h"
#import "components/supervised_user/core/common/supervised_user_constants.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/supervised_user/model/supervised_user_capabilities.h"
#import "ios/chrome/browser/supervised_user/model/supervised_user_error.h"
#import "ios/chrome/browser/supervised_user/model/supervised_user_error_container.h"
#import "ios/chrome/browser/supervised_user/model/supervised_user_url_filtering_service_factory.h"
#import "ios/net/protocol_handler_util.h"
#import "net/base/apple/url_conversions.h"
#import "net/base/net_errors.h"
#import "url/gurl.h"

using PolicyDecision = web::WebStatePolicyDecider::PolicyDecision;

namespace {

supervised_user::WebFilterMetricsOptions GetWebFilterMetricsOptions(
    web::WebStatePolicyDecider::RequestInfo request_info) {
  return {
      .transition_type = request_info.transition_type,
      .filtering_context =
          supervised_user::FilteringContext::kNavigationThrottle,
  };
}

void OnURLFilteringDone(
    base::WeakPtr<web::WebState> weak_web_state,
    bool is_main_frame,
    web::WebStatePolicyDecider::PolicyDecisionCallback policy_decision_callback,
    supervised_user::WebFilteringResult result) {
  // Allow navigation by default.
  PolicyDecision decision = PolicyDecision::Allow();
  web::WebState* web_state = weak_web_state.get();

  if (!web_state) {
    // Cancel the request if the corresponding `web_state` is destroyed.
    decision = PolicyDecision::Cancel();
  } else if (result.IsBlocked()) {
    if (is_main_frame) {
      SupervisedUserErrorContainer* container =
          SupervisedUserErrorContainer::FromWebState(web_state);
      CHECK(container);
      container->SetSupervisedUserErrorInfo(
          std::make_unique<
              SupervisedUserErrorContainer::SupervisedUserErrorInfo>(
              std::move(result)));
      decision = CreateSupervisedUserInterstitialErrorDecision();
    } else {
      // Supervised user interstitials are only displayed for main-frame
      // navigations on iOS. Cancel blocked subframes directly without
      // overwriting pending main-frame error container state.
      decision = PolicyDecision::Cancel();
    }
  }
  std::move(policy_decision_callback).Run(decision);
}

}  // namespace

SupervisedUserURLFilterTabHelper::SupervisedUserURLFilterTabHelper(
    web::WebState* web_state)
    : web::WebStatePolicyDecider(web_state) {}

SupervisedUserURLFilterTabHelper::~SupervisedUserURLFilterTabHelper() = default;

void SupervisedUserURLFilterTabHelper::ShouldAllowRequest(
    NSURLRequest* request,
    web::WebStatePolicyDecider::RequestInfo request_info,
    web::WebStatePolicyDecider::PolicyDecisionCallback callback) {
  ProfileIOS* profile =
      ProfileIOS::FromBrowserState(web_state()->GetBrowserState());

  // `SupervisedUserUrlFilteringService` is not created for the off-the-record
  // profile.
  if (profile->IsOffTheRecord()) {
    std::move(callback).Run(PolicyDecision::Allow());
    return;
  }

  // `SupervisedUserUrlFilteringService` short-circuits if the profile is not
  // supervised.
  supervised_user::SupervisedUserUrlFilteringService* url_filtering_service =
      supervised_user::SupervisedUserUrlFilteringServiceFactory::GetForProfile(
          profile);

  // Set up the callback taking filtering results, and perform URL filtering.
  GURL request_url = net::GURLWithNSURL(request.URL);
  if (request_info.target_frame_is_main) {
    last_checked_main_frame_url_ = request_url;
  }
  url_filtering_service->GetFilteringBehavior(
      request_url, /*skip_manual_parent_filter=*/false,
      base::BindOnce(&OnURLFilteringDone, web_state()->GetWeakPtr(),
                     request_info.target_frame_is_main, std::move(callback)),
      GetWebFilterMetricsOptions(request_info));
}

void SupervisedUserURLFilterTabHelper::ShouldAllowResponse(
    NSURLResponse* response,
    web::WebStatePolicyDecider::ResponseInfo response_info,
    web::WebStatePolicyDecider::PolicyDecisionCallback callback) {
  if (!response_info.for_main_frame) {
    std::move(callback).Run(PolicyDecision::Allow());
    return;
  }

  ProfileIOS* profile =
      ProfileIOS::FromBrowserState(web_state()->GetBrowserState());
  if (profile->IsOffTheRecord()) {
    std::move(callback).Run(PolicyDecision::Allow());
    return;
  }

  // On server redirects, `WKWebView` can skip
  // `decidePolicyForNavigationAction:` for the redirect target (see
  // crbug.com/504218160). Re-check main-frame responses whose URL was not
  // already checked in `ShouldAllowRequest()`.
  GURL response_url = net::GURLWithNSURL(response.URL);
  if (response_url.EqualsIgnoringRef(last_checked_main_frame_url_)) {
    std::move(callback).Run(PolicyDecision::Allow());
    return;
  }

  last_checked_main_frame_url_ = response_url;
  supervised_user::SupervisedUserUrlFilteringService* url_filtering_service =
      supervised_user::SupervisedUserUrlFilteringServiceFactory::GetForProfile(
          profile);
  url_filtering_service->GetFilteringBehavior(
      response_url, /*skip_manual_parent_filter=*/false,
      base::BindOnce(&OnURLFilteringDone, web_state()->GetWeakPtr(),
                     /*is_main_frame=*/true, std::move(callback)),
      {.filtering_context =
           supervised_user::FilteringContext::kNavigationThrottle});
}
