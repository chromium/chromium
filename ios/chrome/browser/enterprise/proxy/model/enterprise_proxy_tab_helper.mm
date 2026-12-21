// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/enterprise/proxy/model/enterprise_proxy_tab_helper.h"

#import <Foundation/Foundation.h>

#import <optional>
#import <string_view>
#import <utility>

#import "base/check.h"
#import "base/check_deref.h"
#import "base/feature_list.h"
#import "base/functional/bind.h"
#import "base/functional/callback.h"
#import "base/ios/ns_error_util.h"
#import "base/location.h"
#import "base/metrics/histogram_functions.h"
#import "base/strings/strcat.h"
#import "base/task/sequenced_task_runner.h"
#import "components/enterprise/net/core/enterprise_proxy_error_service.h"
#import "ios/chrome/browser/enterprise/proxy/model/enterprise_proxy_error.h"
#import "ios/chrome/browser/enterprise/proxy/model/enterprise_proxy_startup_gate.h"
#import "ios/chrome/browser/enterprise/proxy/model/features.h"
#import "ios/components/webui/web_ui_url_constants.h"
#import "ios/net/protocol_handler_util.h"
#import "ios/web/public/navigation/https_upgrade_type.h"
#import "ios/web/public/navigation/navigation_context.h"
#import "ios/web/public/proxy/proxy_configuration_provider.h"
#import "ios/web/public/web_state.h"
#import "net/base/apple/url_conversions.h"
#import "ui/base/page_transition_types.h"
#import "url/url_constants.h"

namespace {

constexpr char kPageLoadResultHistogram[] =
    "Enterprise.SecureGateway.PageLoadResult";
constexpr char kPageLoadNetErrorHistogram[] =
    "Enterprise.SecureGateway.PageLoadNetError";
constexpr char kRoutedSuffix[] = ".Routed";
constexpr char kDirectSuffix[] = ".Direct";

// Histogram recording how long a released navigation waited on the startup
// gate.
constexpr std::string_view kHoldDurationHistogram =
    "Enterprise.SecureGateway.StartupGate.HoldDuration";

// Returns whether `url` is a document or internal browser navigation that
// replaces the main frame's load (`http(s)`, `about:`, `data:`, `file:`,
// `blob:`, or `chrome://`), as opposed to an external app scheme (`tel:`,
// `mailto:`, etc.) that also arrives with `target_frame_is_main` set without
// replacing the main-frame document load.
bool IsDocumentOrInternalNavigationUrl(const GURL& url) {
  return url.SchemeIsHTTPOrHTTPS() || url.SchemeIs(url::kAboutScheme) ||
         url.SchemeIs(url::kDataScheme) || url.SchemeIs(url::kFileScheme) ||
         url.SchemeIs(url::kBlobScheme) || url.SchemeIs(kChromeUIScheme);
}

}  // namespace

EnterpriseProxyTabHelper::EnterpriseProxyTabHelper(
    web::WebState* web_state,
    enterprise_net::EnterpriseProxyErrorService* error_service,
    const web::ProxyConfigurationProvider* proxy_configuration_provider,
    EnterpriseProxyStartupGate* startup_gate)
    : web::WebStatePolicyDecider(web_state),
      web_state_(*web_state),
      error_service_(CHECK_DEREF(error_service)),
      proxy_configuration_provider_(proxy_configuration_provider),
      startup_gate_(startup_gate ? startup_gate->GetWeakPtr() : nullptr) {
  web_state_observation_.Observe(web_state);
}

EnterpriseProxyTabHelper::~EnterpriseProxyTabHelper() {
  // A navigation still pending when the WebState is destroyed never finishes,
  // so `DidFinishNavigation()` can't drop the disguised error recorded for it.
  if (pending_navigation_id_.has_value()) {
    error_service_->RemoveDisguisedError(*pending_navigation_id_);
  }
}

void EnterpriseProxyTabHelper::SetDelegate(Delegate* delegate) {
  delegate_ = delegate;
}

void EnterpriseProxyTabHelper::SetProxyConfigurationProvider(
    const web::ProxyConfigurationProvider* proxy_configuration_provider) {
  CHECK(proxy_configuration_provider);
  // Tab helpers are attached again when a tab moves between Browsers, and a
  // WebState never changes profile, so the provider never changes once set.
  CHECK(!proxy_configuration_provider_ ||
        proxy_configuration_provider_ == proxy_configuration_provider);
  proxy_configuration_provider_ = proxy_configuration_provider;
}

void EnterpriseProxyTabHelper::SignIn() {
  // The delegate is missing for the WebStates that aren't tabs, like the Lens
  // overlay and AI Mode ones (which are shown the `kOther` "Go back" error page
  // instead), and for a tab that is no longer in a `Browser`, e.g. when a tap
  // is delivered after the tab was detached.
  if (!delegate_) {
    return;
  }
  delegate_->SignIn(&web_state_.get());
}

void EnterpriseProxyTabHelper::OnSecureGatewayErrorPageCreated(
    int64_t navigation_id) {
  secure_gateway_error_page_navigation_id_ = navigation_id;
}

void EnterpriseProxyTabHelper::ShouldAllowRequest(
    NSURLRequest* request,
    RequestInfo request_info,
    PolicyDecisionCallback callback) {
  const bool startup_gate_closed = IsStartupGateClosed();
  // Allows sub-frame requests right away, and avoids converting the URL in the
  // steady state, when there is neither a held request to supersede nor a
  // closed gate to hold this one.
  if (!request_info.target_frame_is_main ||
      (!held_decision_ && !startup_gate_closed)) {
    std::move(callback).Run(PolicyDecision::Allow());
    return;
  }

  const GURL url = net::GURLWithNSURL(request.URL);
  if (held_decision_ && IsDocumentOrInternalNavigationUrl(url)) {
    // Running `Cancel()` can synchronously re-enter ios/web and close the
    // `WebState`, so post the cancellation of the superseded navigation.
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(std::move(held_decision_), PolicyDecision::Cancel()));
  }

  if (!startup_gate_closed || !url.SchemeIsHTTPOrHTTPS()) {
    std::move(callback).Run(PolicyDecision::Allow());
    return;
  }

  startup_gate_->RecordHeldNavigation();
  held_decision_ = std::move(callback);
  hold_start_time_ = base::TimeTicks::Now();
  if (!waiting_for_gate_) {
    waiting_for_gate_ = true;
    startup_gate_->WaitUntilOpen(
        base::BindOnce(&EnterpriseProxyTabHelper::OnStartupGateOpened,
                       weak_ptr_factory_.GetWeakPtr()));
  }
}

void EnterpriseProxyTabHelper::ShouldAllowResponse(
    NSURLResponse* response,
    ResponseInfo response_info,
    PolicyDecisionCallback callback) {
  if (IsStartupGateClosed() && response_info.for_main_frame &&
      net::GURLWithNSURL(response.URL).SchemeIsHTTPOrHTTPS()) {
    startup_gate_->RecordBypassedNavigation();
  }
  std::move(callback).Run(PolicyDecision::Allow());
}

void EnterpriseProxyTabHelper::WebStateDestroyed() {
  if (held_decision_) {
    std::move(held_decision_).Run(PolicyDecision::Cancel());
  }
}

void EnterpriseProxyTabHelper::DidStartNavigation(
    web::WebState* web_state,
    web::NavigationContext* navigation_context) {
  // Same-document navigations never reach the network, so they cannot trigger
  // a proxy authentication challenge.
  if (navigation_context->IsSameDocument()) {
    return;
  }
  pending_navigation_id_ = navigation_context->GetNavigationId();
  pending_navigation_url_ = navigation_context->GetUrl();
}

void EnterpriseProxyTabHelper::DidRedirectNavigation(
    web::WebState* web_state,
    web::NavigationContext* navigation_context) {
  if (!IsPendingNavigation(navigation_context)) {
    return;
  }
  pending_navigation_url_ = navigation_context->GetUrl();
}

void EnterpriseProxyTabHelper::DidFinishNavigation(
    web::WebState* web_state,
    web::NavigationContext* navigation_context) {
  // Drops the disguised error recorded for this navigation if nothing took it,
  // e.g. the navigation was stopped. A navigation that shows an error page
  // finishes only after `PrepareErrorPage()` ran, so the Secure Gateway error
  // page has already taken its error. Runs before the pending check so that
  // replaced navigations are covered.
  error_service_->RemoveDisguisedError(navigation_context->GetNavigationId());
  RecordPageLoadResult(navigation_context);

  // A newer navigation may have replaced the pending one before an older
  // navigation finishes, so only clear state for the tracked navigation.
  if (!IsPendingNavigation(navigation_context)) {
    return;
  }
  pending_navigation_id_.reset();
  pending_navigation_url_ = GURL();
}

void EnterpriseProxyTabHelper::WebStateDestroyed(web::WebState* web_state) {
  web_state_observation_.Reset();
}

void EnterpriseProxyTabHelper::OnStartupGateOpened() {
  waiting_for_gate_ = false;
  if (!held_decision_) {
    return;
  }
  PolicyDecisionCallback callback = std::move(held_decision_);
  base::UmaHistogramMediumTimes(kHoldDurationHistogram,
                                base::TimeTicks::Now() - hold_start_time_);
  // Running `callback` may close the `WebState` and destroy `this`, so do not
  // touch `this` afterwards.
  std::move(callback).Run(PolicyDecision::Allow());
}

bool EnterpriseProxyTabHelper::IsStartupGateClosed() const {
  return startup_gate_ && !startup_gate_->IsOpen();
}

bool EnterpriseProxyTabHelper::IsPendingNavigation(
    web::NavigationContext* navigation_context) const {
  return pending_navigation_id_ == navigation_context->GetNavigationId();
}

void EnterpriseProxyTabHelper::RecordPageLoadResult(
    web::NavigationContext* navigation_context) {
  const int64_t navigation_id = navigation_context->GetNavigationId();
  const bool has_secure_gateway_error_page =
      secure_gateway_error_page_navigation_id_ == navigation_id;
  if (has_secure_gateway_error_page) {
    secure_gateway_error_page_navigation_id_.reset();
  }

  if (!proxy_configuration_provider_ ||
      !base::FeatureList::IsEnabled(kSecureGatewayPageLoadMetrics) ||
      recorded_navigation_id_ == navigation_id) {
    return;
  }
  // Only the HTTP(S) page loads go through proxies.
  const GURL& url = navigation_context->GetUrl();
  if (!url.is_valid() || !url.SchemeIsHTTPOrHTTPS()) {
    return;
  }
  // Same-document navigations load no page, and WebKit may restore the page of
  // a back/forward navigation from its cache, without loading it. Navigations
  // that neither commit nor fail, e.g. cancelled ones and downloads, have no
  // result. A failed HTTPS upgrade falls back to HTTP in another navigation.
  NSError* error = navigation_context->GetError();
  if (navigation_context->IsSameDocument() ||
      (navigation_context->GetPageTransition() &
       ui::PAGE_TRANSITION_FORWARD_BACK) ||
      (!error && !navigation_context->HasCommitted()) ||
      navigation_context->GetFailedHttpsUpgradeType() !=
          web::HttpsUpgradeType::kNone) {
    return;
  }

  SecureGatewayPageLoadResult result = SecureGatewayPageLoadResult::kSuccess;
  std::optional<int> net_error;
  if (error) {
    // The final underlying error is the error that the navigation was cancelled
    // with, if any, e.g. the Secure Gateway error, or else the net error of the
    // failed load.
    NSError* final_error = base::ios::GetFinalUnderlyingErrorFromError(error);
    NSErrorDomain final_error_domain = final_error.domain;
    if ([final_error_domain isEqualToString:kEnterpriseProxyErrorDomain]) {
      result = has_secure_gateway_error_page
                   ? SecureGatewayPageLoadResult::kSecureGatewayErrorPage
                   : SecureGatewayPageLoadResult::kGenericErrorPage;
    } else if ([final_error_domain isEqualToString:net::kNSErrorDomain]) {
      result = SecureGatewayPageLoadResult::kNetError;
      net_error = static_cast<int>(final_error.code);
    } else {
      // Cancelled to show another interstitial, e.g. by Safe Browsing, which
      // says nothing about the route.
      return;
    }
  }

  // The route is told for the final URL, after redirects, with the proxy
  // configurations that WebKit has when the navigation finishes.
  std::string_view suffix;
  switch (proxy_configuration_provider_->GetProxyRoute(url)) {
    case web::ProxyConfigurationProvider::ProxyRoute::kNoProxyConfigurations:
      return;
    case web::ProxyConfigurationProvider::ProxyRoute::kProxied:
      suffix = kRoutedSuffix;
      break;
    case web::ProxyConfigurationProvider::ProxyRoute::kDirect:
      suffix = kDirectSuffix;
      break;
  }
  recorded_navigation_id_ = navigation_id;
  base::UmaHistogramEnumeration(
      base::StrCat({kPageLoadResultHistogram, suffix}), result);
  if (net_error.has_value()) {
    // Net errors are negative, and recorded as positive values.
    base::UmaHistogramSparse(base::StrCat({kPageLoadNetErrorHistogram, suffix}),
                             -*net_error);
  }
}
