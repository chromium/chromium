// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_PRELOADING_PRELOADING_UTILS_H_
#define CHROME_BROWSER_PRELOADING_PRELOADING_UTILS_H_

#include <string>

class GURL;
class PrefService;

namespace content {
class BrowserContext;
}  // namespace content

namespace net {
class HttpRequestHeaders;
}  // namespace net

// This file is used to manage some static functions and constants for
// preloading. Some typical cases can be:
// * Indicates whether a preloading-related feature is enabled.
// * Stores the constants to avoid hardcoded strings.
namespace preloading_utils {

// LINT.IfChange(PreloadingEmbedderTriggerType)
extern const char kBookmarkBarMetricSuffix[];
extern const char kNewTabPageMetricSuffix[];
// LINT.ThenChange(//tools/metrics/histograms/metadata/navigation/histograms.xml:PagePreloadingTriggerType,
// //tools/metrics/histograms/metadata/page/histograms.xml:PagePreloadingTriggerType,
// //tools/metrics/histograms/metadata/prefetch/histograms.xml:TriggerTypeAndEagerness)

bool ShouldAllowPrefetchRedirection(
    content::BrowserContext& browser_context,
    const GURL& url,
    const std::string& embedder_histogram_suffix);

// Attaches privacy opt-out headers (`DNT: 1` and `Sec-GPC: 1`) to `headers`
// when the corresponding user prefs and feature flags are enabled and
// `features::kPrefetchPrivacyHeaders` is active. Uses `SetHeaderIfMissing` so
// existing headers are preserved.
void AddPrefetchPrivacyHeaders(const PrefService* prefs,
                               net::HttpRequestHeaders& headers);

}  // namespace preloading_utils

#endif  // CHROME_BROWSER_PRELOADING_PRELOADING_UTILS_H_
