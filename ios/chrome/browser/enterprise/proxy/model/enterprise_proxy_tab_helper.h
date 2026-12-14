// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_ENTERPRISE_PROXY_MODEL_ENTERPRISE_PROXY_TAB_HELPER_H_
#define IOS_CHROME_BROWSER_ENTERPRISE_PROXY_MODEL_ENTERPRISE_PROXY_TAB_HELPER_H_

#import <Foundation/Foundation.h>

#import <cstdint>
#import <optional>

#import "base/memory/raw_ptr.h"
#import "base/memory/raw_ref.h"
#import "base/memory/weak_ptr.h"
#import "base/scoped_observation.h"
#import "base/time/time.h"
#import "ios/web/public/navigation/web_state_policy_decider.h"
#import "ios/web/public/web_state_observer.h"
#import "ios/web/public/web_state_user_data.h"
#import "url/gurl.h"

class EnterpriseProxyStartupGate;

namespace enterprise_net {
class EnterpriseProxyErrorService;
}  // namespace enterprise_net

namespace web {
class NavigationContext;
class ProxyConfigurationProvider;
class WebState;
}  // namespace web

// Results of the main-frame page loads in profiles with Secure Gateway routes,
// recorded in the "Enterprise.SecureGateway.PageLoadResult.*" histograms.
//
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(SecureGatewayPageLoadResult)
enum class SecureGatewayPageLoadResult {
  // The page committed, whatever its HTTP status.
  kSuccess = 0,
  // The navigation failed with the Secure Gateway error, and shows the Secure
  // Gateway error page.
  kSecureGatewayErrorPage = 1,
  // The navigation failed with the Secure Gateway error, but shows the generic
  // error page, e.g. because no disguised error was recorded for it.
  kGenericErrorPage = 2,
  // The navigation failed with a net error, which Chrome may also give to the
  // navigations that it blocks before loading them, e.g. for the URL blocklist.
  kNetError = 3,
  kMaxValue = kNetError,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/enterprise/enums.xml:EnterpriseSecureGatewayPageLoadResult)

// Per-`WebState` helper for Enterprise Proxy (Secure Gateway):
// - Holds main-frame HTTP(S) navigations while the profile's
//   `EnterpriseProxyStartupGate` is closed, releasing them once it opens, and
//   counts main-frame HTTP(S) responses that arrive before it opens.
// - Tracks the pending cross-document main-frame navigation for authentication
//   challenges: records the navigation ID and URL when the navigation starts,
//   follows server redirects, drops both once that navigation finishes, and
//   cleans up any unused disguised error when a navigation finishes or when the
//   helper is destroyed.
// - Forwards re-sign-in requests from the Secure Gateway interstitial to its
//   delegate.
// - In profiles with Secure Gateway routes, records the result of the
//   main-frame page loads, split by the route that WebKit takes to load them,
//   which `web::ProxyConfigurationProvider` tells.
class EnterpriseProxyTabHelper
    : public web::WebStateObserver,
      public web::WebStatePolicyDecider,
      public web::WebStateUserData<EnterpriseProxyTabHelper> {
 public:
  // Handles the Secure Gateway re-sign-in requests.
  class Delegate {
   public:
    virtual ~Delegate() = default;

    // Called when the user asks to sign in again from the authentication
    // interstitial displayed in `web_state`.
    virtual void SignIn(web::WebState* web_state) = 0;
  };

  EnterpriseProxyTabHelper(const EnterpriseProxyTabHelper&) = delete;
  EnterpriseProxyTabHelper& operator=(const EnterpriseProxyTabHelper&) = delete;

  ~EnterpriseProxyTabHelper() override;

  // Returns the ID of the pending cross-document main frame navigation, or
  // `std::nullopt` if there is none.
  std::optional<int64_t> pending_navigation_id() const {
    return pending_navigation_id_;
  }

  // Returns the URL of the pending cross-document main frame navigation,
  // updated on server redirects. Empty if there is no pending navigation.
  const GURL& pending_navigation_url() const { return pending_navigation_url_; }

  // Returns the delegate handling the re-sign-in requests, or `nullptr` if
  // there is none.
  Delegate* delegate() const { return delegate_; }

  // Returns whether the results of the page loads are recorded, as a proxy
  // configuration provider was given.
  bool RecordsPageLoadResultsForTesting() const {
    return proxy_configuration_provider_ != nullptr;
  }

  // Sets the `delegate` handling the re-sign-in requests. `delegate` isn't
  // owned and must be reset to `nullptr` before it is destroyed.
  void SetDelegate(Delegate* delegate);

  // Sets the `proxy_configuration_provider` telling the route of the page
  // loads, which starts recording their results, e.g. once a prerendered page
  // or a link preview becomes a tab. `proxy_configuration_provider` isn't owned
  // and must outlive this tab helper. It must not be null, and must be the
  // provider already set, if any.
  void SetProxyConfigurationProvider(
      const web::ProxyConfigurationProvider* proxy_configuration_provider);

  // Forwards a re-sign-in request to the delegate. Does nothing if there is no
  // delegate.
  void SignIn();

  // Called when the Secure Gateway error page is created for the navigation
  // `navigation_id`. By the time that navigation finishes, its disguised error
  // is gone, so this is how its page load result tells the Secure Gateway error
  // page from the generic one.
  void OnSecureGatewayErrorPageCreated(int64_t navigation_id);

  // web::WebStatePolicyDecider:
  void ShouldAllowRequest(NSURLRequest* request,
                          RequestInfo request_info,
                          PolicyDecisionCallback callback) override;
  void ShouldAllowResponse(NSURLResponse* response,
                           ResponseInfo response_info,
                           PolicyDecisionCallback callback) override;
  void WebStateDestroyed() override;

  // web::WebStateObserver:
  void DidStartNavigation(web::WebState* web_state,
                          web::NavigationContext* navigation_context) override;
  void DidRedirectNavigation(
      web::WebState* web_state,
      web::NavigationContext* navigation_context) override;
  void DidFinishNavigation(web::WebState* web_state,
                           web::NavigationContext* navigation_context) override;
  void WebStateDestroyed(web::WebState* web_state) override;

 private:
  friend class web::WebStateUserData<EnterpriseProxyTabHelper>;

  // `error_service` must not be null. Without `proxy_configuration_provider`,
  // no page load result is recorded until `SetProxyConfigurationProvider()`.
  // Both outlive the WebStates of their profile: `error_service` is a profile
  // keyed service, and `proxy_configuration_provider` is `BrowserState` user
  // data. `startup_gate` may be null when no startup gate exists for the
  // profile.
  EnterpriseProxyTabHelper(
      web::WebState* web_state,
      enterprise_net::EnterpriseProxyErrorService* error_service,
      const web::ProxyConfigurationProvider* proxy_configuration_provider,
      EnterpriseProxyStartupGate* startup_gate = nullptr);

  // Releases `held_decision_` with `Allow()` once `startup_gate_` opens.
  void OnStartupGateOpened();

  // Returns whether a startup gate exists and is still closed.
  bool IsStartupGateClosed() const;

  // Returns whether `navigation_context` is the pending navigation.
  bool IsPendingNavigation(web::NavigationContext* navigation_context) const;

  // Records the result of the page load of `navigation_context`, which
  // finished, if `proxy_configuration_provider_` tells its route.
  void RecordPageLoadResult(web::NavigationContext* navigation_context);

  // The `WebState` this tab helper is attached to. A `const raw_ref` because it
  // is never null and never changes, and it outlives this tab helper: as
  // `WebState` user data, the tab helper is destroyed by `~WebStateImpl()`
  // while the `WebState` is still valid.
  const raw_ref<web::WebState> web_state_;
  // Service that holds the disguised errors recorded for navigations.
  const raw_ref<enterprise_net::EnterpriseProxyErrorService> error_service_;
  // Tells the route of the page loads. Null in the WebStates that aren't tabs,
  // e.g. prerendered pages, link previews and Reader mode, and in tests, until
  // `SetProxyConfigurationProvider()` is called once such a WebState becomes a
  // tab.
  raw_ptr<const web::ProxyConfigurationProvider> proxy_configuration_provider_;
  // Handles the re-sign-in requests. Not owned.
  raw_ptr<Delegate> delegate_ = nullptr;
  // ID of the currently pending cross-document main-frame navigation, if any.
  std::optional<int64_t> pending_navigation_id_;
  // Current URL of `pending_navigation_id_`, updated across server redirects.
  GURL pending_navigation_url_;
  // The last navigation that the Secure Gateway error page was created for.
  // Reset when that navigation finishes.
  std::optional<int64_t> secure_gateway_error_page_navigation_id_;
  // The last navigation whose page load result was recorded. The web layer
  // finishes a navigation that fails after it committed a second time, and only
  // its first result is recorded.
  std::optional<int64_t> recorded_navigation_id_;
  // Profile startup gate while initial proxy rules are refreshing; null when no
  // gate exists or after `ProxyServiceController::Shutdown()`.
  base::WeakPtr<EnterpriseProxyStartupGate> startup_gate_;
  // Decision callback of the currently held main-frame HTTP(S) request, if any.
  PolicyDecisionCallback held_decision_;
  // Timestamp when `held_decision_` started waiting on `startup_gate_`.
  base::TimeTicks hold_start_time_;
  // True while a `WaitUntilOpen()` wake-up task is pending on `startup_gate_`.
  bool waiting_for_gate_ = false;

  base::ScopedObservation<web::WebState, web::WebStateObserver>
      web_state_observation_{this};
  base::WeakPtrFactory<EnterpriseProxyTabHelper> weak_ptr_factory_{this};
};

#endif  // IOS_CHROME_BROWSER_ENTERPRISE_PROXY_MODEL_ENTERPRISE_PROXY_TAB_HELPER_H_
