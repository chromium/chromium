// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/enterprise/proxy/model/enterprise_proxy_tab_helper.h"

#import <Foundation/Foundation.h>

#import <optional>
#import <string_view>

#import "base/check_deref.h"
#import "base/feature_list.h"
#import "base/ios/ns_error_util.h"
#import "base/metrics/histogram_functions.h"
#import "base/strings/strcat.h"
#import "components/enterprise/net/core/enterprise_proxy_error_service.h"
#import "ios/chrome/browser/enterprise/proxy/model/enterprise_proxy_error.h"
#import "ios/chrome/browser/enterprise/proxy/model/features.h"
#import "ios/net/protocol_handler_util.h"
#import "ios/web/public/navigation/https_upgrade_type.h"
#import "ios/web/public/navigation/navigation_context.h"
#import "ios/web/public/proxy/proxy_configuration_provider.h"
#import "ios/web/public/web_state.h"
#import "ui/base/page_transition_types.h"

namespace {

constexpr char kPageLoadResultHistogram[] =
    "Enterprise.SecureGateway.PageLoadResult";
constexpr char kPageLoadNetErrorHistogram[] =
    "Enterprise.SecureGateway.PageLoadNetError";
constexpr char kRoutedSuffix[] = ".Routed";
constexpr char kDirectSuffix[] = ".Direct";

}  // namespace

EnterpriseProxyTabHelper::EnterpriseProxyTabHelper(
    web::WebState* web_state,
    enterprise_net::EnterpriseProxyErrorService* error_service,
    const web::ProxyConfigurationProvider* proxy_configuration_provider)
    : web_state_(*web_state),
      error_service_(CHECK_DEREF(error_service)),
      proxy_configuration_provider_(proxy_configuration_provider) {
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

void EnterpriseProxyTabHelper::SignIn() {
  // The delegate is missing for the WebStates that aren't tabs, like the Lens
  // overlay and AI Mode ones, which are handled separately
  // (crbug.com/578096267), and for a tab that is no longer in a `Browser`, e.g.
  // when a tap is delivered after the tab was detached.
  if (!delegate_) {
    return;
  }
  delegate_->SignIn(&web_state_.get());
}

void EnterpriseProxyTabHelper::OnSecureGatewayErrorPageCreated(
    int64_t navigation_id) {
  secure_gateway_error_page_navigation_id_ = navigation_id;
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
