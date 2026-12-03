// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TTC_CORE_PAGE_CONTEXT_UTIL_H_
#define CHROME_BROWSER_TTC_CORE_PAGE_CONTEXT_UTIL_H_

#include <optional>

#include "base/functional/callback_forward.h"
#include "components/ttc/app/public/page_context_types.h"
#include "third_party/blink/public/mojom/content_extraction/ai_page_content.mojom-forward.h"

class GURL;

namespace actor {
class EnterprisePolicyChecker;
}

namespace ttc {

// Returns the synchronous `PageRestrictionReason` when `url` has an
// unsupported scheme or host (only the New Tab Page and HTTP(S) pages are
// supported), or when `enterprise_policy_checker` explicitly blocks `url`.
// Returns `std::nullopt` when asynchronous checks are needed.
std::optional<PageRestrictionReason> GetPageRestrictionForUrlSync(
    const GURL& url,
    const actor::EnterprisePolicyChecker* enterprise_policy_checker);

// Evaluates whether TTC must withhold page context for a page at `url`, and
// invokes `callback` with the `PageRestrictionReason`, or `std::nullopt` when
// page context may be shared.
//
// Unlike `GetPageRestrictionForUrlSync()`, this also checks the actor safety
// lists (`actor::SafetyListManager`) asynchronously, evaluated as a navigation
// from `url` to itself. The safety list check fails open: if the lists have
// not been loaded (or failed to parse), the URL is not blocked by them.
void GetPageRestrictionForUrl(
    const GURL& url,
    const actor::EnterprisePolicyChecker* enterprise_policy_checker,
    base::OnceCallback<void(std::optional<PageRestrictionReason>)> callback);

// Builds TTC's canonical actionable `AIPageContentOptions` with
// `on_critical_path = true` (all TTC APC fetches are user-triggered), applying
// the `ShouldAnnotatedPageContentExcludeAdRelated()` policy consistently across
// page-context refreshes and tool-time clicks.
blink::mojom::AIPageContentOptionsPtr CreateActionablePageContentOptions();

}  // namespace ttc

#endif  // CHROME_BROWSER_TTC_CORE_PAGE_CONTEXT_UTIL_H_
