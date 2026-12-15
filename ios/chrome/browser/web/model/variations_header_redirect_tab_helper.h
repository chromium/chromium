// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_WEB_MODEL_VARIATIONS_HEADER_REDIRECT_TAB_HELPER_H_
#define IOS_CHROME_BROWSER_WEB_MODEL_VARIATIONS_HEADER_REDIRECT_TAB_HELPER_H_

#import <cstdint>
#import <optional>

#import "base/memory/weak_ptr.h"
#import "base/scoped_observation.h"
#import "base/sequence_checker.h"
#import "ios/web/public/navigation/navigation_manager.h"
#import "ios/web/public/navigation/web_state_policy_decider.h"
#import "ios/web/public/web_state_observer.h"
#import "ios/web/public/web_state_user_data.h"
#import "ui/base/page_transition_types.h"

namespace web {
class WebState;
}  // namespace web

// A tab helper that prevents the `X-Client-Data` variations header attached to
// `WKWebView` navigation requests (via
// `web_navigation_util::VariationHeadersForURL`) from leaking across
// server-side redirects to non-Google or non-HTTPS URLs (or in Incognito). When
// a main-frame navigation carries `X-Client-Data` to an ineligible destination,
// this helper cancels the navigation in `ShouldAllowRequest` (subject to
// WebKit's `decidePolicyForNavigationAction:` redirect coverage; see
// crbug.com/504218160) and re-issues it without `X-Client-Data`.
class VariationsHeaderRedirectTabHelper
    : public web::WebStatePolicyDecider,
      public web::WebStateObserver,
      public web::WebStateUserData<VariationsHeaderRedirectTabHelper> {
 public:
  ~VariationsHeaderRedirectTabHelper() override;

  VariationsHeaderRedirectTabHelper(const VariationsHeaderRedirectTabHelper&) =
      delete;
  VariationsHeaderRedirectTabHelper& operator=(
      const VariationsHeaderRedirectTabHelper&) = delete;

 private:
  explicit VariationsHeaderRedirectTabHelper(web::WebState* web_state);

  // web::WebStatePolicyDecider:
  void ShouldAllowRequest(
      NSURLRequest* request,
      web::WebStatePolicyDecider::RequestInfo request_info,
      web::WebStatePolicyDecider::PolicyDecisionCallback callback) override;
  void WebStateDestroyed() override;

  // web::WebStateObserver:
  void DidStartNavigation(web::WebState* web_state,
                          web::NavigationContext* navigation_context) override;
  void DidFinishNavigation(web::WebState* web_state,
                           web::NavigationContext* navigation_context) override;
  void RenderProcessGone(web::WebState* web_state) override;
  void WebStateDestroyed(web::WebState* web_state) override;

  // Posts a task to re-issue the navigation with `params` (which omits
  // `X-Client-Data`).
  void PostSanitizedLoad(web::NavigationManager::WebLoadParams params);

  // Executes a previously scheduled sanitized load if `web_state()` is still
  // alive.
  void ExecuteSanitizedLoad(web::NavigationManager::WebLoadParams params);

  // Clears tracked navigation state and cancels any queued sanitized load.
  void ResetNavigationState();

  SEQUENCE_CHECKER(sequence_checker_);

  // Navigation ID of the active non-same-document main-frame navigation
  // (between `DidStartNavigation` and the matching `DidFinishNavigation` or
  // `RenderProcessGone`).
  std::optional<int64_t> active_navigation_id_;

  // Transition type and renderer-initiated flag captured from the active
  // navigation's `DidStartNavigation` so re-issued loads preserve them.
  ui::PageTransition navigation_transition_type_ = ui::PAGE_TRANSITION_LINK;
  bool navigation_is_renderer_initiated_ = false;

  // When a redirect during an in-progress navigation is cancelled to strip
  // `X-Client-Data`, the sanitized load parameters are held here until
  // `DidFinishNavigation` completes for that navigation.
  std::optional<web::NavigationManager::WebLoadParams> pending_load_params_;

  // Observation of the associated `WebState` for navigation lifecycle events;
  // reset in `WebStateDestroyed`.
  base::ScopedObservation<web::WebState, web::WebStateObserver> observation_{
      this};

  // WeakPtr factory for queued sanitized loads; invalidated whenever a new
  // navigation starts, a newer load is posted, the render process terminates,
  // or the `WebState` is destroyed so stale tasks are dropped.
  base::WeakPtrFactory<VariationsHeaderRedirectTabHelper> load_weak_factory_{
      this};

  friend class web::WebStateUserData<VariationsHeaderRedirectTabHelper>;
};

#endif  // IOS_CHROME_BROWSER_WEB_MODEL_VARIATIONS_HEADER_REDIRECT_TAB_HELPER_H_
