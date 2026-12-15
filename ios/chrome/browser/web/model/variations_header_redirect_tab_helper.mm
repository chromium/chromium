// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/web/model/variations_header_redirect_tab_helper.h"

#import <Foundation/Foundation.h>

#import <utility>

#import "base/check.h"
#import "base/functional/bind.h"
#import "base/location.h"
#import "base/strings/sys_string_conversions.h"
#import "base/task/sequenced_task_runner.h"
#import "components/variations/net/variations_http_headers.h"
#import "ios/web/public/browser_state.h"
#import "ios/web/public/navigation/navigation_context.h"
#import "ios/web/public/navigation/referrer.h"
#import "ios/web/public/web_state.h"
#import "net/base/apple/url_conversions.h"
#import "net/http/http_request_headers.h"
#import "url/gurl.h"

namespace {

// Builds clean `WebLoadParams` for re-issuing `request` to `url` without
// `X-Client-Data` or other request-specific Google headers.
web::NavigationManager::WebLoadParams BuildSanitizedLoadParams(
    NSURLRequest* request,
    const GURL& url) {
  web::NavigationManager::WebLoadParams params(url);

  // WebKit has already applied the source document's Referrer-Policy when
  // constructing `request`'s `Referer` header, so preserve it verbatim via
  // `ReferrerPolicyAlways` rather than double-filtering.
  static NSString* const kRefererHeaderName =
      base::SysUTF8ToNSString(net::HttpRequestHeaders::kReferer);
  NSString* referrer_value =
      [request valueForHTTPHeaderField:kRefererHeaderName];
  if (referrer_value.length > 0) {
    GURL referrer_url(base::SysNSStringToUTF8(referrer_value));
    if (referrer_url.is_valid()) {
      params.referrer = web::Referrer(referrer_url, web::ReferrerPolicyAlways);
    }
  }

  // Server redirects with 302/303 convert POST to GET, but if a POST body and
  // Content-Type are still present on `request` (e.g., 307/308), preserve them
  // while omitting `X-Client-Data`. `NavigationManagerImpl::LoadURLWithParams`
  // requires `Content-Type` whenever `post_data` is set.
  NSData* http_body = request.HTTPBody;
  if ([request.HTTPMethod isEqualToString:@"POST"] && http_body.length > 0) {
    static NSString* const kContentTypeHeaderName =
        base::SysUTF8ToNSString(net::HttpRequestHeaders::kContentType);
    NSString* content_type =
        [request valueForHTTPHeaderField:kContentTypeHeaderName];
    if (content_type.length > 0) {
      params.post_data = http_body;
      params.extra_headers = @{kContentTypeHeaderName : content_type};
    }
  }

  return params;
}

// Strips `PAGE_TRANSITION_FORWARD_BACK`, which `NavigationManagerImpl` forbids
// on `LoadURLWithParams()`.
ui::PageTransition SanitizeTransitionType(ui::PageTransition transition_type) {
  return ui::PageTransitionFromInt(transition_type &
                                   ~ui::PAGE_TRANSITION_FORWARD_BACK);
}

}  // namespace

VariationsHeaderRedirectTabHelper::VariationsHeaderRedirectTabHelper(
    web::WebState* web_state)
    : web::WebStatePolicyDecider(web_state) {
  observation_.Observe(web_state);
}

VariationsHeaderRedirectTabHelper::~VariationsHeaderRedirectTabHelper() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
}

void VariationsHeaderRedirectTabHelper::ShouldAllowRequest(
    NSURLRequest* request,
    web::WebStatePolicyDecider::RequestInfo request_info,
    web::WebStatePolicyDecider::PolicyDecisionCallback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  static NSString* const kClientDataHeaderName =
      base::SysUTF8ToNSString(variations::kClientDataHeader);
  if (!request_info.target_frame_is_main ||
      ![request valueForHTTPHeaderField:kClientDataHeaderName]) {
    std::move(callback).Run(PolicyDecision::Allow());
    return;
  }

  const GURL url = net::GURLWithNSURL(request.URL);
  if (!url.is_valid() || !url.SchemeIsHTTPOrHTTPS()) {
    std::move(callback).Run(PolicyDecision::Allow());
    return;
  }

  web::BrowserState* browser_state = web_state()->GetBrowserState();
  CHECK(browser_state);
  if (variations::ShouldAppendVariationsHeader(
          url,
          variations::InIncognitoFromBool(browser_state->IsOffTheRecord()))) {
    std::move(callback).Run(PolicyDecision::Allow());
    return;
  }

  web::NavigationManager::WebLoadParams params =
      BuildSanitizedLoadParams(request, url);

  if (active_navigation_id_.has_value()) {
    params.transition_type =
        SanitizeTransitionType(navigation_transition_type_);
    params.is_renderer_initiated = navigation_is_renderer_initiated_;
    // Wait for `DidFinishNavigation` of the cancelled provisional load before
    // starting the sanitized navigation so other `WebStateObserver`s cleanly
    // reset their in-progress state.
    pending_load_params_ = std::move(params);
    std::move(callback).Run(PolicyDecision::Cancel());
    return;
  }

  params.transition_type = SanitizeTransitionType(request_info.transition_type);
  params.is_renderer_initiated = false;
  // Cancelling an initial request (before `DidStartNavigation`) does not fire
  // `DidFinishNavigation`, so schedule the sanitized load directly after
  // cancellation finishes unwinding. Chain via `.Then()` with a WeakPtr because
  // running `callback` with `PolicyDecision::Cancel()` may synchronously close
  // the WebState (e.g., for tabs with `HasOpener()` before user interaction)
  // and destroy `this`.
  std::move(callback)
      .Then(
          base::BindOnce(&VariationsHeaderRedirectTabHelper::PostSanitizedLoad,
                         load_weak_factory_.GetWeakPtr(), std::move(params)))
      .Run(PolicyDecision::Cancel());
}

void VariationsHeaderRedirectTabHelper::WebStateDestroyed() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  WebStateDestroyed(web_state());
}

void VariationsHeaderRedirectTabHelper::DidStartNavigation(
    web::WebState* web_state,
    web::NavigationContext* navigation_context) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (navigation_context->IsSameDocument()) {
    return;
  }
  // A new navigation supersedes any pending sanitized load.
  pending_load_params_.reset();
  load_weak_factory_.InvalidateWeakPtrs();
  active_navigation_id_ = navigation_context->GetNavigationId();
  navigation_transition_type_ = navigation_context->GetPageTransition();
  navigation_is_renderer_initiated_ = navigation_context->IsRendererInitiated();
}

void VariationsHeaderRedirectTabHelper::DidFinishNavigation(
    web::WebState* web_state,
    web::NavigationContext* navigation_context) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (navigation_context->IsSameDocument()) {
    return;
  }
  if (!active_navigation_id_.has_value() ||
      *active_navigation_id_ != navigation_context->GetNavigationId()) {
    return;
  }
  active_navigation_id_.reset();
  if (!pending_load_params_.has_value()) {
    return;
  }
  web::NavigationManager::WebLoadParams params =
      std::move(*pending_load_params_);
  pending_load_params_.reset();
  PostSanitizedLoad(std::move(params));
}

void VariationsHeaderRedirectTabHelper::RenderProcessGone(
    web::WebState* web_state) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  ResetNavigationState();
}

void VariationsHeaderRedirectTabHelper::WebStateDestroyed(
    web::WebState* web_state) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  observation_.Reset();
  ResetNavigationState();
}

void VariationsHeaderRedirectTabHelper::PostSanitizedLoad(
    web::NavigationManager::WebLoadParams params) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  load_weak_factory_.InvalidateWeakPtrs();
  // Defer `LoadURLWithParams()` until the current `ShouldAllowRequest` or
  // `DidFinishNavigation` dispatch finishes unwinding, avoiding re-entrant
  // navigation starts while letting any intervening navigation supersede the
  // queued load.
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(&VariationsHeaderRedirectTabHelper::ExecuteSanitizedLoad,
                     load_weak_factory_.GetWeakPtr(), std::move(params)));
}

void VariationsHeaderRedirectTabHelper::ExecuteSanitizedLoad(
    web::NavigationManager::WebLoadParams params) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!web_state() || web_state()->IsBeingDestroyed()) {
    return;
  }
  web_state()->GetNavigationManager()->LoadURLWithParams(params);
}

void VariationsHeaderRedirectTabHelper::ResetNavigationState() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  active_navigation_id_.reset();
  pending_load_params_.reset();
  load_weak_factory_.InvalidateWeakPtrs();
}
