// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_SAFE_BROWSING_SUSPICIOUS_SITE_WARNINGS_SUSPICIOUS_SITE_UI_H_
#define CHROME_BROWSER_SAFE_BROWSING_SUSPICIOUS_SITE_WARNINGS_SUSPICIOUS_SITE_UI_H_

#include "components/security_interstitials/core/unsafe_resource.h"
#include "url/gurl.h"

namespace content {
class WebContents;
}

namespace safe_browsing {

// Shows the suspicious site warning for |web_contents| and |resource|.
// Implemented by platform-specific controllers.
void ShowSuspiciousSiteWarning(
    content::WebContents* web_contents,
    const security_interstitials::UnsafeResource& resource);

// Shows the suspicious site warning bubble for |web_contents|. Implemented in
// platform-specific UI files.
void ShowSuspiciousSiteBubble(content::WebContents* web_contents);

// Returns `web_contents`' last committed URL when valid and host-bearing (or
// when `kSuspiciousSiteWarningPersistOnNonHttpNavigation` is disabled). For
// hostless non-HTTP(S) documents (e.g., `blob:`, `about:blank`, `data:`),
// falls back to the primary main frame's HTTP(S) origin or opaque precursor
// tuple URL so host-keyed allowlisting and site comparisons still have a host.
GURL GetEffectiveSuspiciousSiteUrl(content::WebContents* web_contents);

// Fallback "Back to safety" navigation used by Desktop UI surfaces when no
// `SuspiciousSiteControllerDesktop` is attached. Walks backward past same-site
// and persisted non-HTTP(S) entries, or navigates to the New Tab Page.
void NavigateBackFromSuspiciousSiteFallback(content::WebContents* web_contents);

}  // namespace safe_browsing

#endif  // CHROME_BROWSER_SAFE_BROWSING_SUSPICIOUS_SITE_WARNINGS_SUSPICIOUS_SITE_UI_H_
