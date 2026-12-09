// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_BROWSER_PRELOADING_PREFETCH_PRE_PREFETCH_HEADERS_CACHE_H_
#define CONTENT_BROWSER_PRELOADING_PREFETCH_PRE_PREFETCH_HEADERS_CACHE_H_

#include <map>
#include <tuple>

#include "services/network/public/cpp/http_request_headers_update_params.h"
#include "url/origin.h"

namespace content {

class BrowserContext;

// The subset of `PrefetchRequest` members that `PrePrefetchService` has to
// distinguish when looking up `PrePrefetchHeadersCache` entries. There are
// other `PrefetchRequest` members that can affect header construction generally
// (e.g., `browser_context`, `prefetch_type`, `referring_web_contents`), but
// they are not included here since they are fixed values among the requests
// handled by this `PrePrefetchService`. `additional_headers` are not included
// in `PrePrefetchHeadersCache` entries (see
// `MakeInitialResourceRequestForPrePrefetch()`), so it is also omitted here.
struct PrePrefetchHeadersCacheKey {
  url::Origin origin;
  bool javascript_enabled = false;
  bool should_append_variations_header = true;

  bool operator<(const PrePrefetchHeadersCacheKey& other) const {
    return std::tie(origin, javascript_enabled,
                    should_append_variations_header) <
           std::tie(other.origin, other.javascript_enabled,
                    other.should_append_variations_header);
  }
};

// Caches the UI-thread-dependent parts of the PrePrefetch request headers per
// `PrePrefetchHeadersCacheKey`, so that PrePrefetches can be started on non-UI
// threads without a thread hop to the UI thread.
using PrePrefetchHeadersCache =
    std::map<PrePrefetchHeadersCacheKey,
             network::HttpRequestHeadersUpdateParams>;

// Computes the `PrePrefetchHeadersCache` entry (i.e. the UI-thread-dependent
// parts of the PrePrefetch request headers) for `key` on the UI thread.
network::HttpRequestHeadersUpdateParams
ComputePrePrefetchHeadersCacheEntryOnUIThread(
    BrowserContext* browser_context,
    const PrePrefetchHeadersCacheKey& key);

}  // namespace content

#endif  // CONTENT_BROWSER_PRELOADING_PREFETCH_PRE_PREFETCH_HEADERS_CACHE_H_
