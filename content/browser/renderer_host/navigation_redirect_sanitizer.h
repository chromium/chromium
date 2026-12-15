// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_BROWSER_RENDERER_HOST_NAVIGATION_REDIRECT_SANITIZER_H_
#define CONTENT_BROWSER_RENDERER_HOST_NAVIGATION_REDIRECT_SANITIZER_H_

#include <string_view>

#include "base/containers/span.h"
#include "content/common/content_export.h"
#include "third_party/blink/public/mojom/navigation/navigation_params.mojom-forward.h"
#include "third_party/blink/public/mojom/navigation/prefetched_signed_exchange_info.mojom-forward.h"

namespace content {

// Rebuilds a single `NavigationRedirectParams` entry from an allowlist of
// fields consumed by the renderer process, dropping all other headers, parsed
// headers, and metadata by default. Matching `rel=alternate` SXG `Link`
// entries from `prefetched_signed_exchanges` are preserved on the final entry
// only.
CONTENT_EXPORT blink::mojom::NavigationRedirectParamsPtr
BuildSanitizedRedirectParams(
    const blink::mojom::NavigationRedirectParams& original,
    bool is_final_entry,
    bool sanitize_final_url,
    std::string_view final_referrer,
    base::span<const blink::mojom::PrefetchedSignedExchangeInfoPtr>
        prefetched_signed_exchanges);

}  // namespace content

#endif  // CONTENT_BROWSER_RENDERER_HOST_NAVIGATION_REDIRECT_SANITIZER_H_
