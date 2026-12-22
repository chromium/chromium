// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ash/boca/on_task/on_task_locked_session_navigation_throttle.h"

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "ash/shell.h"
#include "ash/webui/boca_ui/url_constants.h"
#include "base/base64.h"
#include "base/memory/scoped_refptr.h"
#include "base/strings/escape.h"
#include "chrome/browser/ash/boca/on_task/on_task_locked_session_window_tracker.h"
#include "chromeos/ash/components/boca/boca_role_util.h"
#include "chromeos/ash/components/boca/on_task/on_task_blocklist.h"
#include "chromeos/ash/components/browser_context_helper/browser_context_helper.h"
#include "chromeos/ash/components/browser_context_helper/browser_context_types.h"
#include "chromeos/ash/components/browser_delegate/browser_controller.h"
#include "chromeos/ash/components/browser_delegate/browser_delegate.h"
#include "components/google/core/common/google_util.h"
#include "components/login_detection/login_detection_util.h"
#include "components/sessions/content/session_tab_helper.h"
#include "components/sessions/core/session_id.h"
#include "components/user_manager/user_manager.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/navigation_throttle.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/common/url_constants.h"
#include "extensions/common/extension_urls.h"
#include "net/base/url_util.h"
#include "net/http/http_request_headers.h"
#include "services/network/public/cpp/data_element.h"
#include "services/network/public/cpp/resource_request_body.h"
#include "ui/base/page_transition_types.h"
#include "url/gurl.h"
#include "url/third_party/mozilla/url_parse.h"

namespace ash {  // namespace
namespace {

using ::boca::LockedNavigationOptions;

// Returns whether all the given query parameters are found in the URL.
bool DoAllQueryParamsExist(const std::set<std::string>& request_params,
                           const GURL& url) {
  if (!url.has_query()) {
    return false;
  }
  for (const auto& param : request_params) {
    std::string param_value;
    if (!net::GetValueForKeyInQuery(url, param, &param_value)) {
      return false;
    }
  }
  return true;
}

// Extracts and percent-decodes `target_key` from a URL query string or
// `application/x-www-form-urlencoded` body. Set `replace_plus_with_space` to
// false for GET query SAML payloads so unencoded `+` characters in Base64 are
// preserved.
std::optional<std::string> ExtractUrlEncodedParam(
    std::string_view encoded_params,
    std::string_view target_key,
    bool replace_plus_with_space) {
  url::Component query(encoded_params);
  url::Component key;
  url::Component value;
  while (url::ExtractQueryKeyValue(encoded_params, &query, &key, &value)) {
    if (key.AsViewOn(encoded_params) == target_key) {
      return base::UnescapeBinaryURLComponent(
          value.AsViewOn(encoded_params),
          replace_plus_with_space ? base::UnescapeRule::REPLACE_PLUS_WITH_SPACE
                                  : base::UnescapeRule::NORMAL);
    }
  }
  return std::nullopt;
}

// Extracts an `application/x-www-form-urlencoded` parameter from an active POST
// form submission body.
std::optional<std::string> ExtractFormPostParam(
    content::NavigationHandle* navigation_handle,
    std::string_view key) {
  if (navigation_handle->GetRequestMethod() !=
          net::HttpRequestHeaders::kPostMethod ||
      !navigation_handle->IsFormSubmission()) {
    return std::nullopt;
  }
  scoped_refptr<network::ResourceRequestBody> post_data =
      navigation_handle->GetPostData();
  if (!post_data || !post_data->elements()) {
    return std::nullopt;
  }

  // Upper bound on POST form body size inspected on the UI thread, leaving
  // headroom for signed SAML assertions while avoiding stalls on large POSTs.
  static constexpr size_t kMaxSamlPostBodyBytes = 256 * 1024;
  std::string body;
  for (const network::DataElement& element : *post_data->elements()) {
    if (element.type() != network::DataElement::Tag::kBytes) {
      return std::nullopt;
    }
    const std::string_view data_chunk =
        element.As<network::DataElementBytes>().AsStringView();
    if (body.size() + data_chunk.size() > kMaxSamlPostBodyBytes) {
      return std::nullopt;
    }
    body.append(data_chunk);
  }
  if (body.empty()) {
    return std::nullopt;
  }

  return ExtractUrlEncodedParam(body, key, /*replace_plus_with_space=*/true);
}

// Validates that `encoded_payload` is a non-trivial Base64 SAML payload.
bool IsValidSamlPayload(std::string_view encoded_payload) {
  // Minimum decoded payload size to reject trivial spoofed SAML markers (e.g.,
  // `?SAMLRequest=1`) while staying well below real SAML 2.0 payloads.
  static constexpr size_t kMinSamlDecodedPayloadBytes = 32;
  std::string decoded;
  return base::Base64Decode(encoded_payload, &decoded,
                            base::Base64DecodePolicy::kForgiving) &&
         decoded.size() >= kMinSamlDecodedPayloadBytes;
}

// Returns whether the url is the start of an Oauth login.
// TODO(b/541544177): Harden `login_detection_util` to offer all indicators
// needed to reliably detect an OAuth login start.
bool IsOauthLoginStart(const GURL& url) {
  if (!url.SchemeIsHTTPOrHTTPS()) {
    return false;
  }
  std::set<std::string> params =
      login_detection::GetOAuthLoginStartQueryParams();
  params.insert("response_type");
  return DoAllQueryParamsExist(params, url);
}

// Returns whether the url is the completion of an Oauth login.
bool IsOauthLoginComplete(const GURL& url) {
  return DoAllQueryParamsExist(
      login_detection::GetOAuthLoginCompleteQueryParams(), url);
}

// Returns whether `url` (or an active form POST on `navigation_handle`, if
// provided) carries a valid SAML 2.0 `param_name` (`SAMLRequest` or
// `SAMLResponse`) via SAML's HTTP-Redirect or HTTP-POST binding (including
// across HTTP 307/308 POST redirects). `url` is passed separately because
// `MaybeInitTabAuthFlowFromInitialRedirect()` checks historical
// `NavigationEntry` redirect-chain URLs where no `NavigationHandle` exists.
bool HasValidSamlParam(const GURL& url,
                       content::NavigationHandle* navigation_handle,
                       std::string_view param_name) {
  if (!url.SchemeIsHTTPOrHTTPS()) {
    return false;
  }
  if (navigation_handle) {
    if (std::optional<std::string> post_payload =
            ExtractFormPostParam(navigation_handle, param_name);
        post_payload.has_value() && IsValidSamlPayload(*post_payload)) {
      return true;
    }
  }
  if (!url.has_query()) {
    return false;
  }
  std::optional<std::string> query_payload = ExtractUrlEncodedParam(
      url.query(), param_name, /*replace_plus_with_space=*/false);
  return query_payload.has_value() && IsValidSamlPayload(*query_payload);
}

bool IsAuthLoginStart(const GURL& url,
                      content::NavigationHandle* navigation_handle = nullptr) {
  static constexpr char kSamlRequestParam[] = "SAMLRequest";
  return IsOauthLoginStart(url) ||
         HasValidSamlParam(url, navigation_handle, kSamlRequestParam);
}

bool IsAuthLoginStart(content::NavigationHandle* navigation_handle) {
  return IsAuthLoginStart(navigation_handle->GetURL(), navigation_handle);
}

bool IsAuthLoginComplete(content::NavigationHandle* navigation_handle) {
  static constexpr char kSamlResponseParam[] = "SAMLResponse";
  const GURL& url = navigation_handle->GetURL();
  return IsOauthLoginComplete(url) ||
         HasValidSamlParam(url, navigation_handle, kSamlResponseParam);
}

// Lazily initializes in-tab auth flow tracking if a teacher-pushed parent tab's
// initial load (started while `can_start_navigation_throttle` is briefly false
// in `CreateBackgroundTabWithUrl`, so no throttle attached to that first
// navigation) redirected directly to a SAML/OAuth IdP.
void MaybeInitTabAuthFlowFromInitialRedirect(
    content::WebContents* tab,
    const OnTaskBlocklist* on_task_blocklist,
    LockedSessionWindowTracker* window_tracker) {
  if (!tab || window_tracker->HasTabAuthFlow(tab) ||
      !on_task_blocklist->IsParentTab(tab)) {
    return;
  }
  if (on_task_blocklist->GetRestrictionLevelForTab(tab) ==
      LockedNavigationOptions::OPEN_NAVIGATION) {
    return;
  }
  content::NavigationEntry* const entry =
      tab->GetController().GetLastCommittedEntry();
  if (!entry) {
    return;
  }
  const GURL original_url = on_task_blocklist->GetOriginalURLForTab(tab);
  if (!original_url.is_valid() ||
      entry->GetOriginalRequestURL() != original_url) {
    return;
  }
  const GURL committed_url = tab->GetLastCommittedURL();
  if (!committed_url.SchemeIsHTTPOrHTTPS() ||
      OnTaskBlocklist::IsURLInDomain(committed_url, original_url)) {
    return;
  }
  std::vector<GURL> initial_participants;
  bool saw_auth_start = false;
  for (const GURL& hop : entry->GetRedirectChain()) {
    if (!saw_auth_start && IsAuthLoginStart(hop)) {
      saw_auth_start = true;
    }
    if (saw_auth_start && hop.SchemeIsHTTPOrHTTPS() &&
        !OnTaskBlocklist::IsURLInDomain(hop, original_url)) {
      initial_participants.push_back(hop);
    }
  }
  if (!saw_auth_start && IsAuthLoginStart(committed_url)) {
    saw_auth_start = true;
  }
  if (saw_auth_start) {
    window_tracker->OnAuthFlowStarted(tab, /*browser=*/nullptr, committed_url,
                                      initial_participants);
  }
}

bool IsChromeWebStoreURL(const GURL& url) {
  return (url.GetHost() == extension_urls::GetWebstoreLaunchURL().GetHost()) ||
         (url.GetHost() == extension_urls::GetNewWebstoreLaunchURL().GetHost());
}

content::WebContents* GetWebContentsForTabId(BrowserDelegate* browser,
                                             SessionID tab_id) {
  if (!browser || !tab_id.is_valid()) {
    return nullptr;
  }
  for (size_t i = 0; i < browser->GetWebContentsCount(); ++i) {
    content::WebContents* web_contents = browser->GetWebContentsAt(i);
    if (web_contents &&
        sessions::SessionTabHelper::IdForTab(web_contents) == tab_id) {
      return web_contents;
    }
  }
  return nullptr;
}

bool IsTabInBrowser(BrowserDelegate* browser, content::WebContents* tab) {
  if (!browser || !tab) {
    return false;
  }
  return GetWebContentsForTabId(
             browser, sessions::SessionTabHelper::IdForTab(tab)) != nullptr;
}

bool IsBocaAppHostURL(const GURL& url) {
  return (url.SchemeIs(content::kChromeUIUntrustedScheme) &&
          url.GetHost() == boca::kChromeBocaAppHost);
}

// Resolves and returns the parent tab for the navigating tab. Abstracts out the
// complex logic around identifying the parent tab for background navigations,
// especially those that spawn new tabs.
content::WebContents* GetParentTab(content::NavigationHandle* navigation_handle,
                                   OnTaskBlocklist* on_task_blocklist,
                                   LockedSessionWindowTracker* window_tracker) {
  content::WebContents* navigating_tab = navigation_handle->GetWebContents();
  if (on_task_blocklist->IsParentTab(navigating_tab)) {
    return nullptr;
  }
  BrowserDelegate* const tracked_browser = window_tracker->browser();
  content::WebContents* parent_tab =
      navigating_tab->GetFirstWebContentsInLiveOriginalOpenerChain();
  if (!IsTabInBrowser(tracked_browser, parent_tab) ||
      parent_tab == navigating_tab) {
    parent_tab = nullptr;
  }
  if (!parent_tab) {
    // Normally happens when the site uses noopener on links. We fall back to
    // the one tracked by the blocklist if there is one instead.
    const SessionID parent_tab_id =
        on_task_blocklist->GetParentTabId(navigating_tab);
    if (parent_tab_id.is_valid()) {
      parent_tab = GetWebContentsForTabId(tracked_browser, parent_tab_id);
    }

    // If there is none tracked by the blocklist (mostly for new uncommitted
    // background navigations that spawn new tabs), we try to derive this via
    // initiator routing ids and frame tokens.
    if (!parent_tab &&
        navigation_handle->GetInitiatorFrameToken().has_value()) {
      content::RenderFrameHost* const initiator_rfh =
          content::RenderFrameHost::FromFrameToken(
              content::GlobalRenderFrameHostToken(
                  navigation_handle->GetInitiatorProcessId(),
                  navigation_handle->GetInitiatorFrameToken().value()));
      if (initiator_rfh) {
        parent_tab = content::WebContents::FromRenderFrameHost(initiator_rfh);
        if (!IsTabInBrowser(tracked_browser, parent_tab) ||
            parent_tab == navigating_tab) {
          parent_tab = nullptr;
        }
      }
    }

    // Fall back to the active tab for new tabs spawned without an in-app opener
    // or initiator (e.g. `chrome.tabs.create` from an extension popup/service
    // worker or browser context-menu actions like "Search Google for...") so
    // they inherit the active tab's restriction instead of `OPEN_NAVIGATION`.
    const SessionID navigating_tab_id =
        sessions::SessionTabHelper::IdForTab(navigating_tab);
    if (!parent_tab && tracked_browser &&
        !on_task_blocklist->child_tab_to_nav_filters().contains(
            navigating_tab_id)) {
      content::WebContents* const active_tab =
          tracked_browser->GetActiveWebContents();
      if (active_tab != navigating_tab) {
        parent_tab = active_tab;
      }
    }
  }
  return parent_tab;
}

}  // namespace

OnTaskLockedSessionNavigationThrottle::OnTaskLockedSessionNavigationThrottle(
    content::NavigationThrottleRegistry& registry)
    : content::NavigationThrottle(registry) {}

OnTaskLockedSessionNavigationThrottle::
    ~OnTaskLockedSessionNavigationThrottle() = default;

const char* OnTaskLockedSessionNavigationThrottle::GetNameForLogging() {
  return "OnTaskLockedSessionNavigationThrottle";
}

// static
void OnTaskLockedSessionNavigationThrottle::MaybeCreateAndAdd(
    content::NavigationThrottleRegistry& registry) {
  content::NavigationHandle& handle = registry.GetNavigationHandle();
  if (!ash::boca_util::IsEnabled(
          ash::BrowserContextHelper::Get()->GetUserByBrowserContext(
              handle.GetWebContents()->GetBrowserContext()))) {
    return;
  }

  LockedSessionWindowTracker* const window_tracker =
      LockedSessionWindowTrackerFactory::GetForBrowserContext(
          handle.GetWebContents()->GetBrowserContext());
  // We do not need to create the throttle when we are not currently observing a
  // window that needs to be in locked mode, or if the navigation throttle is
  // not ready to start (where we are adding new tabs), or if the navigation is
  // occurring outside the outermost main frame (such as subframes on the page
  // so resources can still load), or if it is a same document navigation (where
  // we are not navigating to a new page).
  if (!window_tracker || !window_tracker->browser() ||
      !window_tracker->can_start_navigation_throttle()) {
    return;
  }

  if (!handle.IsInOutermostMainFrame()) {
    return;
  }

  if (handle.IsSameDocument()) {
    return;
  }

  BrowserDelegate* const content_browser =
      BrowserController::GetInstance()->GetBrowserForTab(
          handle.GetWebContents());

  // Ensure we only apply the nav throttle on OnTask SWA navigations.
  if (content_browser &&
      (content_browser != window_tracker->browser() &&
       content_browser->GetType() != BrowserType::kAppPopup)) {
    return;
  }
  window_tracker->ObserveWebContents(handle.GetWebContents());
  registry.AddThrottle(
      base::WrapUnique(new OnTaskLockedSessionNavigationThrottle(registry)));
}

void OnTaskLockedSessionNavigationThrottle::MaybeShowBlockedURLToast() {
  // Display the toast when the navigation is user-initiated. Note that
  // `HasUserGesture` does not capture browser-initiated navigations. The
  // negation of `IsRendererInitiated` tells us whether the navigation is
  // browser-generated.
  if (navigation_handle()->HasUserGesture() ||
      !navigation_handle()->IsRendererInitiated()) {
    LockedSessionWindowTracker* const window_tracker =
        LockedSessionWindowTrackerFactory::GetForBrowserContext(
            navigation_handle()->GetWebContents()->GetBrowserContext());

    // TODO: b/377767192 - Add tests to for scenarios regarding tab browser
    // instance changes
    if (window_tracker && !IsOutsideOnTaskAppNavigation()) {
      window_tracker->ShowURLBlockedToast();
    }
  }
}

bool OnTaskLockedSessionNavigationThrottle::MaybeProceedForOneLevelDeep(
    content::WebContents* tab,
    const GURL& url) {
  LockedSessionWindowTracker* const window_tracker =
      LockedSessionWindowTrackerFactory::GetForBrowserContext(
          navigation_handle()->GetWebContents()->GetBrowserContext());
  if (!window_tracker) {
    return false;
  }

  // Google search sometimes redirects to the captcha page. We let this
  // navigation proceed by default.
  if (google_util::IsGoogleDomainUrl(
          url, google_util::SubdomainPermission::DISALLOW_SUBDOMAIN,
          google_util::PortPermission::ALLOW_NON_STANDARD_PORTS) &&
      url.path().starts_with("/sorry/")) {
    return true;
  }

  OnTaskBlocklist* const on_task_blocklist =
      window_tracker->on_task_blocklist();
  if (!on_task_blocklist->CanPerformOneLevelNavigation(tab)) {
    return false;
  }
  on_task_blocklist->MaybeSetURLRestrictionLevel(
      navigation_handle()->GetWebContents(), url,
      LockedNavigationOptions::BLOCK_NAVIGATION);
  return true;
}

bool OnTaskLockedSessionNavigationThrottle::
    ShouldBlockSensitiveUrlNavigation() {
  // Block download urls, files, urls via post request (form submission being
  // an exception), blob urls, non-boca app chrome urls, and other local
  // schemes.
  const GURL& url = navigation_handle()->GetURL();
  return (navigation_handle()->IsDownload() ||
          (navigation_handle()->GetRequestMethod() !=
               net::HttpRequestHeaders::kGetMethod &&
           !navigation_handle()->IsFormSubmission()) ||
          (!url.SchemeIsHTTPOrHTTPS() && !IsBocaAppHostURL(url)) ||
          IsChromeWebStoreURL(url));
}

bool OnTaskLockedSessionNavigationThrottle::IsOutsideOnTaskAppNavigation() {
  // TODO(b/377347487): Add test for Navigations that happen outside the OnTask
  // SWA but attach the tab to the OnTask SWA subsequently.
  BrowserDelegate* const content_browser =
      BrowserController::GetInstance()->GetBrowserForTab(
          navigation_handle()->GetWebContents());
  LockedSessionWindowTracker* const window_tracker =
      LockedSessionWindowTrackerFactory::GetForBrowserContext(
          navigation_handle()->GetWebContents()->GetBrowserContext());
  // Handle the case where the creation of the tab is in the OnTask app
  // context, but is moved to a different browser right after (such as open link
  // in chrome window context menu).
  if (!content_browser ||
      (content_browser != window_tracker->browser() &&
       content_browser->GetType() != BrowserType::kAppPopup)) {
    return true;
  }
  return false;
}

content::NavigationThrottle::ThrottleCheckResult
OnTaskLockedSessionNavigationThrottle::CheckRestrictions() {
  // If there is a client side redirect, let those through.
  if (navigation_handle()->GetNavigationEntry() &&
      (navigation_handle()->GetNavigationEntry()->GetTransitionType() &
       ui::PageTransition::PAGE_TRANSITION_CLIENT_REDIRECT)) {
    return PROCEED;
  }

  content::WebContents* const navigating_tab =
      navigation_handle()->GetWebContents();
  if (!navigating_tab) {
    return CANCEL;
  }

  LockedSessionWindowTracker* const window_tracker =
      LockedSessionWindowTrackerFactory::GetForBrowserContext(
          navigating_tab->GetBrowserContext());
  OnTaskBlocklist* const on_task_blocklist =
      window_tracker->on_task_blocklist();

  // Resolve and register parent child tab association early on to simplify
  // downstream blocklist processing.
  content::WebContents* const parent_tab =
      GetParentTab(navigation_handle(), on_task_blocklist, window_tracker);
  if (parent_tab) {
    on_task_blocklist->SetParentForTab(navigating_tab, parent_tab);
  }

  BrowserDelegate* const content_browser =
      BrowserController::GetInstance()->GetBrowserForTab(navigating_tab);

  if (IsOutsideOnTaskAppNavigation()) {
    // `Navigate()` starts `LoadURLWithParams()` on a newly created
    // `WebContents` before inserting it into the target browser's
    // `TabStripModel` (e.g., `chrome.windows.create({type: "popup", url})`).
    // Remember if this detached navigation carried auth-start parameters so
    // `WillRedirectRequest()` / `WillProcessResponse()` can authorize the
    // `kAppPopup` once the tab is attached.
    if (!content_browser && IsAuthLoginStart(navigation_handle())) {
      saw_auth_start_before_attach_ = true;
    }
    return PROCEED;
  }

  if (ShouldBlockSensitiveUrlNavigation() &&
      !window_tracker->oauth_in_progress()) {
    MaybeShowBlockedURLToast();
    return CANCEL;
  }

  const GURL& url = navigation_handle()->GetURL();

  // There is no nav restriction associated with the home tab so the blocklist
  // may enforce nav restrictions based on the previous active tab. We allow all
  // requests to the home URL to go through for now.
  // TODO(crbug.com/413468168) - Associate a nav restriction with the home tab.
  if (IsBocaAppHostURL(url)) {
    return PROCEED;
  }

  const bool is_popup_navigation =
      content_browser && content_browser->GetType() == BrowserType::kAppPopup;
  const bool is_valid_content_tab =
      navigating_tab->GetLastCommittedURL().is_valid() &&
      !IsBocaAppHostURL(navigating_tab->GetLastCommittedURL());

  if (!is_popup_navigation && !window_tracker->HasTabAuthFlow(navigating_tab)) {
    MaybeInitTabAuthFlowFromInitialRedirect(navigating_tab, on_task_blocklist,
                                            window_tracker);
  }

  // Checks if the navigation completes an actively tracked OAuth or SAML login
  // (in either an auth popup or an active in-tab auth flow). For in-tab flows,
  // `LockedSessionWindowTracker::UpdateOrClearTabAuthFlowOnCommit` clears the
  // tracked flow once the tab commits back on its allowed site.
  if (IsAuthLoginComplete(navigation_handle()) &&
      window_tracker->TryContinueAuthFlow(navigating_tab, content_browser, url,
                                          /*is_auth_complete=*/true)) {
    should_redirects_pass_ = true;
    return PROCEED;
  }

  // Checks if the navigation starts an OAuth or SAML login. Allow these to
  // proceed when triggered in an OAuth/SAML popup or an already-committed
  // content tab.
  if ((IsAuthLoginStart(navigation_handle()) ||
       (is_popup_navigation && saw_auth_start_before_attach_)) &&
      (is_popup_navigation || is_valid_content_tab) &&
      window_tracker->OnAuthFlowStarted(navigating_tab, content_browser, url)) {
    saw_auth_start_before_attach_ = false;
    // Set `should_redirects_pass_` to true so redirect chains initiated by
    // the auth start request can proceed.
    should_redirects_pass_ = true;
    return PROCEED;
  }

  // If the navigation is taking place in a popup and isn't recognized as an
  // auth navigation, still give it a chance to finish. If by the end of the
  // navigation we haven't determined that it is an auth login flow, the
  // window_tracker will close the popup.
  if (is_popup_navigation && !window_tracker->CanOpenNewPopup()) {
    return PROCEED;
  }

  // Allow follow-up interactions on the active IdP/broker domain (e.g., login
  // form submit, MFA, broker IdP selection) during an in-tab auth flow, bounded
  // by the per-tab hop limit.
  if (window_tracker->TryContinueAuthFlow(navigating_tab, content_browser, url,
                                          /*is_auth_complete=*/false)) {
    should_redirects_pass_ = true;
    return PROCEED;
  }

  // Allow redirects triggered as separate navigation requests to go through so
  // they do not count towards the 1LD quota. We do not extend this to other
  // navigation restrictions to prevent users from circumventing said
  // restrictions.
  if (navigation_handle()->GetRedirectChain().size() > 1 &&
      on_task_blocklist->IsTabRestrictionOneLevelDeep(navigating_tab)) {
    return PROCEED;
  }

  // This is a page reload, let the navigation pass since if we were able to get
  // to this page, then it was already filtered. This is so that one level deep
  // navigation can still reload the current page even though we have already
  // navigated one level deeper into the page.
  // Note: this throttle allows reloads that redirect to a different URL; if
  // that URL needs to be blocked by another blocklist, such as the one imposed
  // by the device admin panel, this would be enforced by a different
  // NavigationThrottle.
  if (on_task_blocklist->IsTabRestrictionOneLevelDeep(navigating_tab) &&
      navigation_handle()->GetReloadType() != content::ReloadType::NONE &&
      navigating_tab->GetLastCommittedURL().is_valid()) {
    should_redirects_pass_ = true;
    return PROCEED;
  }

  // Check for history navigations via the back and forward shortcuts or via
  // the context menu. Back needs to be explicitly allowed to go back in the
  // case this was a one level deep navigation and we do not want to block
  // the navigation from going back.
  if (on_task_blocklist->IsTabRestrictionOneLevelDeep(navigating_tab) &&
      navigation_handle()->GetNavigationEntry() &&
      navigation_handle()->GetNavigationEntry()->GetTransitionType() &
          ui::PageTransition::PAGE_TRANSITION_FORWARD_BACK) {
    content::NavigationController& controller = navigating_tab->GetController();
    int current_index = controller.GetLastCommittedEntryIndex();
    int pending_index = controller.GetPendingEntryIndex();
    if (pending_index < current_index) {
      should_redirects_pass_ = true;
      return PROCEED;
    }
  }

  policy::URLBlocklist::URLBlocklistState blocklist_state =
      on_task_blocklist->GetURLBlocklistState(url, navigating_tab);
  if (blocklist_state ==
      policy::URLBlocklist::URLBlocklistState::URL_IN_BLOCKLIST) {
    MaybeShowBlockedURLToast();
    return content::NavigationThrottle::CANCEL;
  }

  if (blocklist_state ==
      policy::URLBlocklist::URLBlocklistState::URL_IN_ALLOWLIST) {
    // If this navigation occurs on a tab restricted to one level deep
    // navigations, it will only be allowed if the tab hasn't performed a one
    // level deep navigation yet, which is true if the tab's last committed URL
    // hasn't changed from when the restrictions were enabled. Navigations in
    // newly opened tabs, such as when ctrl-clicking a link, also count as
    // navigating one level deep. For those cases, restrict the new tab to the
    // exact URL for subsequent navigations. The exact URL matching will occur
    // in `on_task_blocklist->CanPerformOneLevelNavigation()`. The budget needs
    // to be accounted for from the parent tab for such newly spawned child
    // tabs.
    content::WebContents* budget_tab = navigating_tab;
    const SessionID budget_tab_id =
        sessions::SessionTabHelper::IdForTab(budget_tab);
    if (!on_task_blocklist->IsParentTab(navigating_tab) &&
        !on_task_blocklist->child_tab_to_nav_filters().contains(
            budget_tab_id)) {
      // Newly spawned child tab.
      budget_tab = parent_tab;
    }

    LockedNavigationOptions::NavigationType tab_restriction =
        on_task_blocklist->GetRestrictionLevelForTab(navigating_tab);
    if (tab_restriction == LockedNavigationOptions::LIMITED_NAVIGATION) {
      if (!MaybeProceedForOneLevelDeep(budget_tab, url)) {
        MaybeShowBlockedURLToast();
        return content::NavigationThrottle::CANCEL;
      }
    } else if (tab_restriction ==
               LockedNavigationOptions::
                   SAME_DOMAIN_OPEN_OTHER_DOMAIN_LIMITED_NAVIGATION) {
      // We need to account for several scenarios here, because a navigation
      // needs to be allowed if it is within the same domain as the original URL
      // in the parent tab, but conditionally allowed to go one level deep (1LD)
      // if it has not already (in the same parent tab or a child tab). Domain
      // checks happen against the original URL of the parent tab, but 1LD
      // checks need to cover three possibilities:
      // 1. Navigation on the same parent tab.
      // 2. Navigation on a new child tab (spawned through ctrl+click for
      // instance).
      // 3. Navigation on a pre-existing child tab that may or may not have
      // already met the 1LD requirement.
      SessionID original_tab_id = SessionID::InvalidValue();
      if (budget_tab) {
        original_tab_id = sessions::SessionTabHelper::IdForTab(budget_tab);
      }

      const GURL source_url =
          on_task_blocklist->GetOneLevelDeepOriginalURL(original_tab_id);
      if (source_url.is_valid()) {
        if (OnTaskBlocklist::IsURLInDomain(url, source_url)) {
          // Same domain navigation.
          on_task_blocklist->MaybeSetURLRestrictionLevel(
              navigating_tab, url,
              LockedNavigationOptions::
                  SAME_DOMAIN_OPEN_OTHER_DOMAIN_LIMITED_NAVIGATION);
        } else if (on_task_blocklist->IsParentTab(navigating_tab) &&
                   !MaybeProceedForOneLevelDeep(navigating_tab, url)) {
          // Cannot go 1LD on the same parent tab.
          MaybeShowBlockedURLToast();
          return content::NavigationThrottle::CANCEL;
        } else if (const SessionID nav_tab_id =
                       sessions::SessionTabHelper::IdForTab(navigating_tab);
                   on_task_blocklist->child_tab_to_nav_filters().contains(
                       nav_tab_id) &&
                   on_task_blocklist->child_tab_to_nav_filters().at(
                       nav_tab_id) ==
                       LockedNavigationOptions::BLOCK_NAVIGATION) {
          // Cannot go 1LD on a pre-existing child tab.
          MaybeShowBlockedURLToast();
          return content::NavigationThrottle::CANCEL;
        } else if (!MaybeProceedForOneLevelDeep(budget_tab, url)) {
          // Disallowed 1LD navigation on a new child tab.
          MaybeShowBlockedURLToast();
          return content::NavigationThrottle::CANCEL;
        }
      }
    } else {
      // Set the restrictions for this new url if possible with the parent tab's
      // restrictions. This will be skipped if the tab which this
      // navigation is occurring in is already set.
      on_task_blocklist->MaybeSetURLRestrictionLevel(navigating_tab, url,
                                                     tab_restriction);
    }
    should_redirects_pass_ = true;
    return PROCEED;
  }
  MaybeShowBlockedURLToast();
  return content::NavigationThrottle::CANCEL;
}

content::NavigationThrottle::ThrottleCheckResult
OnTaskLockedSessionNavigationThrottle::WillStartRequest() {
  return CheckRestrictions();
}

content::NavigationThrottle::ThrottleCheckResult
OnTaskLockedSessionNavigationThrottle::WillProcessResponse() {
  LockedSessionWindowTracker* const window_tracker =
      LockedSessionWindowTrackerFactory::GetForBrowserContext(
          navigation_handle()->GetWebContents()->GetBrowserContext());

  // This check is needed other SWA launches during unlocked that needs to
  // process navigation responses.
  // TODO: b/377767192 - Add tests to for scenarios regarding tab browser
  // instance changes

  if (IsOutsideOnTaskAppNavigation() || should_redirects_pass_) {
    return PROCEED;
  }
  if (ShouldBlockSensitiveUrlNavigation() &&
      !window_tracker->oauth_in_progress()) {
    MaybeShowBlockedURLToast();
    return CANCEL;
  }
  return CheckRestrictions();
}

content::NavigationThrottle::ThrottleCheckResult
OnTaskLockedSessionNavigationThrottle::WillRedirectRequest() {
  content::WebContents* const navigating_tab =
      navigation_handle()->GetWebContents();
  BrowserDelegate* const content_browser =
      BrowserController::GetInstance()->GetBrowserForTab(navigating_tab);
  LockedSessionWindowTracker* const window_tracker =
      LockedSessionWindowTrackerFactory::GetForBrowserContext(
          navigating_tab->GetBrowserContext());
  const GURL& url = navigation_handle()->GetURL();

  // Never allow redirects to sensitive URLs (e.g., Chrome Web Store or
  // non-HTTP(S) schemes) outside an authorized OAuth/SAML popup, even when
  // `should_redirects_pass_` is set.
  if (!IsOutsideOnTaskAppNavigation() && !window_tracker->oauth_in_progress() &&
      ShouldBlockSensitiveUrlNavigation()) {
    MaybeShowBlockedURLToast();
    return content::NavigationThrottle::CANCEL;
  }

  if (content_browser && content_browser->GetType() == BrowserType::kAppPopup) {
    // After the auth flow is completed, we let the `OnBrowserClosed` observer
    // from the `window_tracker` set `oauth_in_progress` to false since a
    // request may have returned with the auth code/assertion and marked as
    // complete, and it may take some time for the redirect to the landing page
    // to happen.
    if (IsAuthLoginComplete(navigation_handle())) {
      return PROCEED;
    }

    // Checks to see if the popup window is starting an OAuth or SAML login
    // (including when the initial auth-start URL began before the popup's
    // `WebContents` was inserted into the `kAppPopup` tab strip).
    if (IsAuthLoginStart(navigation_handle()) ||
        saw_auth_start_before_attach_) {
      saw_auth_start_before_attach_ = false;
      window_tracker->OnAuthFlowStarted(navigating_tab, content_browser, url);
      return PROCEED;
    }
    if (window_tracker->oauth_in_progress()) {
      return content::NavigationThrottle::PROCEED;
    }
    MaybeShowBlockedURLToast();
    return content::NavigationThrottle::CANCEL;
  }

  // Only short-circuit non-auth redirects when `should_redirects_pass_` is set.
  // Redirects carrying auth start/completion markers (e.g., an allowed SP
  // `/login` page 302-redirecting to an IdP) must still fall through to
  // `CheckRestrictions()` so in-tab auth tracking is updated.
  if (should_redirects_pass_ && !IsAuthLoginStart(navigation_handle()) &&
      !IsAuthLoginComplete(navigation_handle())) {
    return PROCEED;
  }
  // This catch all case is to catch navigations where we identify a case where
  // we should not always pass all redirects (such as blob schemes or page
  // reload in case of server redirects).
  return CheckRestrictions();
}

}  // namespace ash
