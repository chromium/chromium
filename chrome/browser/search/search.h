// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_SEARCH_SEARCH_H_
#define CHROME_BROWSER_SEARCH_SEARCH_H_

#include <optional>

#include "build/build_config.h"

class GURL;
class Profile;

namespace content {
class BrowserContext;
class NavigationEntry;
class SecurityPrincipal;
class WebContents;
}

namespace url {
class Origin;
}

namespace search {

// UserData key to tag RenderProcessHosts hosting the NTP in chrome/.
extern const void* const kIsNTPProcessKey;

// Returns whether Google is selected as the default search engine.
bool DefaultSearchProviderIsGoogle(Profile* profile);

// SECURITY: These are exact-match predicates. Besides UI and metrics
// classification, they back security decisions, including (non-exhaustively)
// the permission embedding-origin bypass and DSE canonicalization, the
// permission-prompt omnibox-state bypass, one-time-permission exclusion,
// webRequest hiding, the Unbounded Element allowlist, process-per-site and
// actor gating. IsNTPURL(), IsInstantNTPURL(), and IsNTPSecurityPrincipal()
// compose these predicates, so changing them also changes site-isolation and
// navigation decisions such as
// ChromeContentBrowserClient::ShouldStayInParentProcessForNTP() and
// OverrideNavigationParams().
//  - `GURL` overloads compare `url`'s own scheme and host. They do not unwrap
//    `blob:` or `filesystem:` inner URLs.
//  - `url::Origin` overloads (chrome://newtab and chrome://new-tab-page only)
//    return false for every opaque origin, including opaque origins whose
//    precursor is an NTP origin.
//  - `Is*SecurityPrincipal()` functions compare the principal's site URL
//    scheme and host.
// Do not broaden these predicates (e.g. to `chrome-untrusted://` or
// `chrome-extension://` origins). If another surface must be treated as an
// NTP, add a separately named predicate and opt call sites in individually,
// with security review for the security-sensitive ones.

// Returns true if `url`, `origin`, or `security_principal` has the
// `chrome://newtab` scheme and host (on desktop, the virtual URL for
// regular-profile NTPs and the committed URL for generic/incognito/guest
// fallback NTPs; when checking a NavigationEntry's actual URL for an NTP tab,
// callers typically also check `search::NavEntryIsInstantNTP`).
bool IsNewTabOrigin(const GURL& url);
bool IsNewTabOrigin(const url::Origin& origin);
bool IsNewTabSecurityPrincipal(
    const content::SecurityPrincipal& security_principal);

// Returns true if `url`, `origin`, or `security_principal` has the 1P WebUI
// New Tab Page scheme and host (`chrome://new-tab-page`).
bool IsNewTabPageOrigin(const GURL& url);
bool IsNewTabPageOrigin(const url::Origin& origin);
bool IsNewTabPageSecurityPrincipal(
    const content::SecurityPrincipal& security_principal);

// Returns true if `url` or `security_principal` has the 3P WebUI New Tab Page
// scheme and host (`chrome://new-tab-page-third-party`).
bool IsThirdPartyNewTabPageOrigin(const GURL& url);
bool IsThirdPartyNewTabPageSecurityPrincipal(
    const content::SecurityPrincipal& security_principal);

// Returns true if `url` or `security_principal` has the remote New Tab Page
// scheme and host (`chrome-search://remote-ntp`).
bool IsRemoteNTPOrigin(const GURL& url);
bool IsRemoteNTPSecurityPrincipal(
    const content::SecurityPrincipal& security_principal);

// Returns true if `url` has any of the three top-level `chrome://` WebUI New
// Tab Page hosts (`chrome://newtab`, `chrome://new-tab-page`, or
// `chrome://new-tab-page-third-party`). Does not match `chrome-untrusted://`.
bool IsWebUINewTabPageOrigin(const GURL& url);

// Returns true if |url| corresponds to a New Tab page or its service worker.
bool IsNTPOrRelatedURL(const GURL& url, Profile* profile);

// Returns whether a |url| corresponds to a New Tab page.
bool IsNTPURL(const GURL& url);

// Returns whether |security_principal|'s effective site represents a New Tab
// page.
bool IsNTPSecurityPrincipal(
    const content::SecurityPrincipal& security_principal);

// Returns true if the active navigation entry of |contents| is a New Tab page
// rendered in an Instant process. This is the last committed entry if it
// exists, and otherwise the visible entry.
bool IsInstantNTP(content::WebContents* contents);

// Same as IsInstantNTP but uses |nav_entry| to determine the URL for the page
// instead of using the visible entry.
bool NavEntryIsInstantNTP(content::WebContents* contents,
                          content::NavigationEntry* nav_entry);

// Returns true if |url| corresponds to a New Tab page that would get rendered
// in an Instant process.
bool IsInstantNTPURL(const GURL& url, Profile* profile);

// Returns whether the Web UI NTP is enabled for Desktop Android. In all other
// cases and platforms, it returns false.
bool IsWebUiNtpEnabledForDesktopAndroid();

// Returns true if |url| corresponds to a Split View New Tab page.
bool IsSplitViewNewTabPage(const GURL& url);

// Returns the New Tab page URL for the given |profile|.
GURL GetNewTabPageURL(Profile* profile);

// Returns true if |url| should be rendered in the Instant renderer process.
// Use this version for navigation URLs (before effective URL translation),
// e.g. in GetEffectiveURL where the URL has not yet been converted to a
// chrome-search:// site URL.
bool ShouldAssignURLToInstantRenderer(const GURL& url, Profile* profile);

// Returns true if |security_principal| instance should be rendered in the
// Instant renderer process. Use this version when working with SiteInstances
// or SecurityPrincipal(after effective URL translation), where instant URLs
// have already been converted to chrome-search:// scheme.
bool ShouldAssignSecurityPrincipalToInstantRenderer(
    const content::SecurityPrincipal& security_principal,
    Profile* profile);

// Returns true if |security_principal| represents an Instant NTP URL
// (chrome-search://remote-ntp) that should use process-per-site mode.
bool ShouldUseProcessPerSiteForSecurityPrincipal(
    const content::SecurityPrincipal& security_principal,
    Profile* profile);

// Returns the "effective URL" based on the input |url|. |url| must be an
// Instant URL, i.e. ShouldAssignURLToInstantRenderer must return true. The
// returned URL facilitates grouping process-per-site. The |url| is transformed,
// for example, from
//
//   https://www.google.com/search?espv=1&q=tractors
//
// to the privileged URL
//
//   chrome-search://www.google.com/search?espv=1&q=tractors
//
// Notice the scheme change.
//
// If the input is already a privileged URL then std::nullopt is returned.
//
// If |url| is that of the online NTP, its host is replaced with "remote-ntp".
// This forces the NTP and search results pages to have different SiteIntances,
// and hence different processes.
std::optional<GURL> GetEffectiveURLForInstant(const GURL& url,
                                              Profile* profile);

// Rewrites |url| to the actual NTP URL to use if
//   1. |url| is "chrome://newtab" or starts with "chrome-search://local-ntp",
//   2. InstantExtended is enabled, and
//   3. |browser_context| doesn't correspond to an incognito profile.
// chrome://new-tab-page or chrome://new-tab-page-third-party to handle
// unexplained usage.
bool HandleNewTabURLRewrite(GURL* url,
                            content::BrowserContext* browser_context);
// Reverses the operation from HandleNewTabURLRewrite.
bool HandleNewTabURLReverseRewrite(GURL* url,
                                   content::BrowserContext* browser_context);

}  // namespace search

#endif  // CHROME_BROWSER_SEARCH_SEARCH_H_
