// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TTC_CORE_PAGE_CONTEXT_UTIL_H_
#define CHROME_BROWSER_TTC_CORE_PAGE_CONTEXT_UTIL_H_

#include <optional>

#include "base/functional/callback_forward.h"
#include "components/ttc/app/public/page_context_types.h"
#include "third_party/blink/public/mojom/content_extraction/ai_page_content.mojom-forward.h"
#include "third_party/blink/public/mojom/content_extraction/ai_page_content_metadata.mojom-forward.h"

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
// invokes `callback` asynchronously with the `PageRestrictionReason`, or
// `std::nullopt` when page context may be shared.
//
// Unlike `GetPageRestrictionForUrlSync()`, this also checks the actor safety
// lists (`actor::SafetyListManager`, evaluated as a navigation from `url` to
// itself) and `optimization_guide::PageContextEligibility` asynchronously.
// `enterprise_policy_checker` may be null, in which case enterprise policy
// checks are skipped; when non-null, `kExplicitlyAllowed` overrides the actor
// safety lists while still evaluating `PageContextEligibility`.
// When `page_metadata` is non-null, `IsPageContextEligible()` evaluates the
// main frame, subframes, and any meta tags present in `page_metadata`. When
// `page_metadata` is null (e.g. PDFs, failed APC fetches, or
// `PointerSnapshotCache`), `CheckPageEligibility()` evaluates `url` and fails
// open on `kConditionalOnMetaTags` (matching current HTML behavior while meta
// tags are not extracted). Both checks fail open when their backing data or
// library is unavailable.
void GetPageRestrictionForUrl(
    const GURL& url,
    const actor::EnterprisePolicyChecker* enterprise_policy_checker,
    blink::mojom::PageMetadataPtr page_metadata,
    base::OnceCallback<void(std::optional<PageRestrictionReason>)> callback);

// Evaluates whether navigating from `source_url` to `destination_url` is
// restricted, and invokes `callback` asynchronously with the
// `PageRestrictionReason`, or `std::nullopt` when allowed.
//
// Checks scheme/host support on `destination_url`, then
// `enterprise_policy_checker` if non-null (`kExplicitlyBlocked` returns
// `kEnterprisePolicy`, and `kExplicitlyAllowed` short-circuits and overrides
// actor safety lists; enterprise policy checks are skipped when null), then
// `actor::SafetyListManager::Find(source_url, destination_url)`
// asynchronously. The safety list check fails open: if the lists have not been
// loaded (or failed to parse), the URL is not blocked by them.
void GetPageRestrictionForNavigation(
    const GURL& source_url,
    const GURL& destination_url,
    const actor::EnterprisePolicyChecker* enterprise_policy_checker,
    base::OnceCallback<void(std::optional<PageRestrictionReason>)> callback);

// Builds TTC's canonical actionable `AIPageContentOptions` with
// `on_critical_path = true` (all TTC APC fetches are user-triggered), applying
// the `ShouldAnnotatedPageContentExcludeAdRelated()` policy consistently across
// page-context refreshes and tool-time clicks.
blink::mojom::AIPageContentOptionsPtr CreateActionablePageContentOptions();

}  // namespace ttc

#endif  // CHROME_BROWSER_TTC_CORE_PAGE_CONTEXT_UTIL_H_
