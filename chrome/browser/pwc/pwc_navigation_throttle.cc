// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/pwc/pwc_navigation_throttle.h"

#include <memory>

#include "chrome/browser/pwc/privileged_web_contents.h"
#include "chrome/browser/pwc/pwc_component_policy.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/navigation_throttle_registry.h"
#include "content/public/browser/web_contents.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace pwc {

// static
void PwcNavigationThrottle::MaybeCreateAndAdd(
    content::NavigationThrottleRegistry& registry) {
  content::NavigationHandle& handle = registry.GetNavigationHandle();
  // Attach to all navigations in a PrivilegedWebContents:
  // - Main frames (primary and prerendered) are locked to the policy's
  //   HTTPS-only origin allowlist. Prerender coverage is defense in depth:
  //   prerender activation does not run navigation throttles, so if an
  //   off-allowlist page (e.g. https://blocked.com) were prerendered and later
  //   activated into the primary main frame it would bypass this throttle
  //   entirely. Cancelling the off-allowlist navigation while it is still
  //   prerendering closes that gap. (Ideally prerendering is also disabled
  //   outright for a PrivilegedWebContents; this throttle does not rely on
  //   that.)
  // - Subframes and other frame trees (e.g. fenced frames) are not held to the
  //   allowlist; see CheckUrl() for the nested-scheme restriction.
  if (!PrivilegedWebContents::FromWebContents(handle.GetWebContents())) {
    return;
  }
  registry.AddThrottle(std::make_unique<PwcNavigationThrottle>(registry));
}

PwcNavigationThrottle::PwcNavigationThrottle(
    content::NavigationThrottleRegistry& registry)
    : content::NavigationThrottle(registry) {}

PwcNavigationThrottle::~PwcNavigationThrottle() = default;

content::NavigationThrottle::ThrottleCheckResult
PwcNavigationThrottle::WillStartRequest() {
  return CheckUrl();
}

content::NavigationThrottle::ThrottleCheckResult
PwcNavigationThrottle::WillRedirectRequest() {
  return CheckUrl();
}

content::NavigationThrottle::ThrottleCheckResult
PwcNavigationThrottle::WillCommitWithoutUrlLoader() {
  // Navigations that commit without a URL loader (about:blank, about:srcdoc,
  // other empty-document schemes, same-document navigations) never reach
  // WillStartRequest(). None of the empty-document URLs are on the HTTPS-only
  // allowlist, so CheckUrl() cancels them in main frames (a same-document
  // navigation stays on the already-committed allowlisted URL and proceeds);
  // in non-main frames CheckUrl() lets them proceed. This closes the gap where
  // a subframe navigates the main frame to about:blank to move an
  // off-allowlist origin into the main frame.
  return CheckUrl();
}

content::NavigationThrottle::ThrottleCheckResult
PwcNavigationThrottle::CheckUrl() {
  content::NavigationHandle& handle = *navigation_handle();
  PrivilegedWebContents* privileged =
      PrivilegedWebContents::FromWebContents(handle.GetWebContents());
  // The throttle is only added for navigations in a PrivilegedWebContents
  // (see MaybeCreateAndAdd).
  CHECK(privileged);
  const GURL& url = handle.GetURL();
  if (!handle.IsInPrimaryMainFrame() && !handle.IsInPrerenderedMainFrame()) {
    // Subframes and other non-main frames may load arbitrary HTTP(S) content
    // (allowlisted HTTPS origins are trusted by design, and cross-origin
    // frames are origin-isolated), but must not commit nested-scheme (blob:,
    // filesystem:) documents: url::Origin::Create() unwraps them to their
    // inner origin, which would place them in the same origin-keyed privileged
    // SiteInstance and process as a main frame on that origin. Because a
    // PrivilegedWebContents shares the default StoragePartition's blob
    // registry with ordinary tabs, attacker-controlled bytes minted in an
    // ordinary tab could otherwise commit in the privileged main frame's
    // origin and process and script window.top.
    if (url.SchemeIsBlob() || url.SchemeIsFileSystem()) {
      return CANCEL_AND_IGNORE;
    }
    return PROCEED;
  }
  // Check the URL scheme before projecting to url::Origin: Origin::Create()
  // unwraps nested schemes (blob:, filesystem:) to their inner tuple, which
  // would otherwise pass the origin-level HTTPS check in IsNavigationAllowed().
  // IsNavigationAllowed() then structurally enforces HTTPS (unless the
  // component's delegate opts an HTTP dev origin in via
  // AllowsInsecureDevOrigin) in addition to the component's navigation
  // allowlist.
  if (!url.SchemeIsHTTPOrHTTPS() ||
      !privileged->policy().IsNavigationAllowed(url::Origin::Create(url))) {
    return CANCEL_AND_IGNORE;
  }
  return PROCEED;
}

const char* PwcNavigationThrottle::GetNameForLogging() {
  return "PwcNavigationThrottle";
}

}  // namespace pwc
