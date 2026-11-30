// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/host/glic_guest_navigation_throttle.h"

#include <algorithm>

#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/memory/weak_ptr.h"
#include "base/task/sequenced_task_runner.h"
#include "chrome/browser/glic/gemini_enterprise/geic_url_allowlist.h"
#include "chrome/browser/glic/host/glic_web_client_manager.h"
#include "chrome/browser/glic/host/glic_web_contents_manager.h"
#include "chrome/browser/glic/host/guest_util.h"
#include "chrome/browser/glic/host/guest_util_internal.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_provider_spec.h"
#include "chrome/browser/profiles/profile.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/navigation_throttle_registry.h"
#include "content/public/browser/web_contents.h"

namespace glic {

// static
void GlicGuestNavigationThrottle::MaybeCreateAndAdd(
    content::NavigationThrottleRegistry& registry) {
  if (!base::FeatureList::IsEnabled(features::kGlicDisconnectedWebview)) {
    return;
  }
  content::NavigationHandle& handle = registry.GetNavigationHandle();
  if (!handle.IsInPrimaryMainFrame() && !handle.IsInPrerenderedMainFrame()) {
    return;
  }
  if (!IsGlicGuest(handle.GetWebContents())) {
    return;
  }
  registry.AddThrottle(std::make_unique<GlicGuestNavigationThrottle>(registry));
}

GlicGuestNavigationThrottle::GlicGuestNavigationThrottle(
    content::NavigationThrottleRegistry& registry)
    : content::NavigationThrottle(registry) {}

GlicGuestNavigationThrottle::~GlicGuestNavigationThrottle() = default;

content::NavigationThrottle::ThrottleCheckResult
GlicGuestNavigationThrottle::WillStartRequest() {
  return CheckUrl(NavigationPhase::kStart);
}

content::NavigationThrottle::ThrottleCheckResult
GlicGuestNavigationThrottle::WillRedirectRequest() {
  return CheckUrl(NavigationPhase::kRedirect);
}

content::NavigationThrottle::ThrottleCheckResult
GlicGuestNavigationThrottle::WillProcessResponse() {
  const GURL& url = navigation_handle()->GetURL();
  content::BrowserContext* browser_context =
      navigation_handle()->GetWebContents()->GetBrowserContext();

  if (url.SchemeIsHTTPOrHTTPS() &&
      IsPairedWorkforceAuthOrigin(url::Origin::Create(url), browser_context)) {
    if (navigation_handle()->IsInPrimaryMainFrame()) {
      if (GlicWebClientManager* manager = GetWebClientManagerForWebContents(
              navigation_handle()->GetWebContents())) {
        manager->OnGuestNavigationBlocked(
            navigation_handle()->GetNavigationId(),
            mojom::GuestPageType::kSignInRequired, url);
      }
    }
    return CANCEL_AND_IGNORE;
  }

  return PROCEED;
}

content::NavigationThrottle::ThrottleCheckResult
GlicGuestNavigationThrottle::WillCommitWithoutUrlLoader() {
  return CheckUrl(NavigationPhase::kWithoutUrlLoader);
}

const char* GlicGuestNavigationThrottle::GetNameForLogging() {
  return "GlicGuestNavigationThrottle";
}

content::NavigationThrottle::ThrottleCheckResult
GlicGuestNavigationThrottle::CheckUrl(NavigationPhase phase) {
  const GURL& url = navigation_handle()->GetURL();
  content::BrowserContext* browser_context =
      navigation_handle()->GetWebContents()->GetBrowserContext();
  const url::Origin origin = url::Origin::Create(url);

  // `MaybeCreateAndAdd` attaches this throttle to both the primary main frame
  // and speculative prerendered main frames (`IsInPrerenderedMainFrame()`). If
  // a background prerender navigation is blocked, cancel the prerender silently
  // without notifying `GlicWebClientManager` (which would otherwise transition
  // the active primary page to an error state).
  GlicWebClientManager* manager =
      navigation_handle()->IsInPrimaryMainFrame()
          ? GetWebClientManagerForWebContents(
                navigation_handle()->GetWebContents())
          : nullptr;

  if (IsAdminBlockedUrl(url)) {
    if (manager) {
      manager->OnGuestNavigationBlocked(navigation_handle()->GetNavigationId(),
                                        mojom::GuestPageType::kDisabledByAdmin);
    }
    return CANCEL_AND_IGNORE;
  }

  if (url.SchemeIsHTTPOrHTTPS() &&
      IsPairedWorkforceAuthOrigin(origin, browser_context)) {
    if (geic::IsWorkforceAuthPortalInteractiveSignInPath(url.path())) {
      if (manager) {
        manager->OnGuestNavigationBlocked(
            navigation_handle()->GetNavigationId(),
            mojom::GuestPageType::kSignInRequired, url);
      }
      return CANCEL_AND_IGNORE;
    }
    return PROCEED;
  }

  // Once a navigation has visited the paired Workforce Auth Portal, only allow
  // redirects back to an API-allowed guest origin (e.g.
  // `/side-panel?...&csesidx=<N>`); any redirect to a third-party or 1P login
  // origin (such as `accounts.google.com` or `login.corp.google.com`) requires
  // interactive sign-in in a pop-out browser tab.
  if (!IsGuestOriginAllowed(origin, browser_context) ||
      (!IsOriginAllowedGlicApi(origin, browser_context) &&
       GetLastWorkforceAuthPortalUrl(*navigation_handle()).is_valid())) {
    if (manager) {
      const BlockedGuestNavigation blocked =
          ClassifyBlockedGuestNavigation(*navigation_handle());
      manager->OnGuestNavigationBlocked(navigation_handle()->GetNavigationId(),
                                        blocked.page_type, blocked.blocked_url);
    }
    return CANCEL_AND_IGNORE;
  }

  if (MaybeCanonicalizeGuestNavigation(phase, manager)) {
    return CANCEL_AND_IGNORE;
  }

  return PROCEED;
}

bool GlicGuestNavigationThrottle::MaybeCanonicalizeGuestNavigation(
    NavigationPhase phase,
    GlicWebClientManager* manager) {
  if (phase == NavigationPhase::kWithoutUrlLoader || !manager) {
    return false;
  }
  if (navigation_handle()->IsPost()) {
    return false;
  }
  content::WebContents* web_contents = navigation_handle()->GetWebContents();
  Profile* profile =
      Profile::FromBrowserContext(web_contents->GetBrowserContext());
  if (!profile) {
    return false;
  }
  // On initial start, only rewrite before a client connects.
  if (phase == NavigationPhase::kStart &&
      manager->HasActiveOrPendingWebClient()) {
    return false;
  }

  const GURL& url = navigation_handle()->GetURL();
  if (!IsOriginAllowedGlicApi(url::Origin::Create(url), profile)) {
    return false;
  }
  const GURL canonical_url =
      GetGlicProviderSpec(profile).CanonicalizeGuestNavigationUrl(url);
  if (!canonical_url.is_valid() || canonical_url == url) {
    return false;
  }

  // Restore `hl` and configured query params dropped by server redirects.
  const GURL target_url =
      ApplyGuestUrlQueryParams(profile, GetLocalizedGuestURL(canonical_url));
  if (!target_url.is_valid() || target_url == url) {
    return false;
  }

  // Guard against redirect loops (LoadURLWithParams resets net redirect caps).
  if (std::ranges::contains(navigation_handle()->GetRedirectChain(),
                            target_url) ||
      !manager->TryConsumeGuestCanonicalizationBudget()) {
    return false;
  }

  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(
                     [](base::WeakPtr<content::WebContents> contents,
                        const GURL& target_url) {
                       if (!contents) {
                         return;
                       }
                       content::NavigationController::LoadURLParams load_params(
                           target_url);
                       load_params.should_replace_current_entry = true;
                       contents->GetController().LoadURLWithParams(load_params);
                     },
                     web_contents->GetWeakPtr(), target_url));
  return true;
}

}  // namespace glic
