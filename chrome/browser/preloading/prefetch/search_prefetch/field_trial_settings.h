// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_PRELOADING_PREFETCH_SEARCH_PREFETCH_FIELD_TRIAL_SETTINGS_H_
#define CHROME_BROWSER_PRELOADING_PREFETCH_SEARCH_PREFETCH_FIELD_TRIAL_SETTINGS_H_

#include "base/feature_list.h"
#include "base/metrics/field_trial_params.h"
#include "base/time/time.h"

class GURL;
struct AutocompleteMatch;

namespace content {
class BrowserContext;
}  // namespace content

BASE_DECLARE_FEATURE(kSearchPrefetchServicePrefetching);

BASE_DECLARE_FEATURE(kSearchPrefetchOnlyAllowDefaultMatchPreloading);

BASE_DECLARE_FEATURE(kSearchPrefetchWithNoVarySearchDiskCache);

BASE_DECLARE_FEATURE(kSearchPrefetchBeaconLogging);

BASE_DECLARE_FEATURE(kSearchPrefetchPreloadServingMetrics);

// Whether to record legacy search prefetch in PreloadServingMetrics.
bool IsSearchPrefetchPreloadServingMetricsEnabled();

// Whether the search prefetch service actually initiates prefetches.
bool SearchPrefetchServicePrefetchingIsEnabled();

// The amount of time a response is considered valid after the prefetch starts.
base::TimeDelta SearchPrefetchCachingLimit();

// The number of prefetches that can be initiated (but not served) within a time
// period as long as |SearchPrefetchCachingLimit()|
size_t SearchPrefetchMaxAttemptsPerCachingDuration();

// The amount of time that a network error will cause the search prefetch
// service to stop prefetching responses.
base::TimeDelta SearchPrefetchErrorBackoffDuration();

// The max number of stored cached prefetch responses. This is stored as a list
// of navigation URLs to prefetch URLs.
size_t SearchPrefetchMaxCacheEntries();
// Overrides the max cache size for testing. This should be used only when tests
// need to override the cache size dynamically. Otherwise, the cache size should
// be set through base::ScopedFeatureList.
void SetSearchPrefetchMaxCacheEntriesForTesting(size_t cache_site);

BASE_DECLARE_FEATURE(kSearchNavigationPrefetch);

// If enabled, search prefetch can ignore battery and data saver modes for
// on-press navigation prefetches. This is because the navigation is highly
// likely to happen soon, so prefetching doesn't waste resources
// (crbug.com/495481378).
BASE_DECLARE_FEATURE(kSearchPrefetchIgnoreSaverModesOnPress);

// Feature params for the "pf" query param for suggest prefetch and navigation
// prefetch respectively. This param allows the search server to treat the
// requests differently based on the source.
extern const base::FeatureParam<std::string> kSuggestPrefetchParam;
extern const base::FeatureParam<std::string> kNavigationPrefetchParam;

// An experimental feature to measure if starting search prefetches during
// navigation events provides benefit over the typical navigation flow.
bool IsSearchNavigationPrefetchEnabled();

// A flavor of navigation prefetch that triggers when the user changes the
// selected index in omnibox to a search suggestion via arrow buttons. This is
// for Desktop only.
bool IsUpOrDownArrowPrefetchEnabled();

// A flavor of navigation prefetch that triggers when the user pushes the mouse
// down on a Search suggestion. This is for Desktop only.
bool IsSearchMouseDownPrefetchEnabled();

// A flavor of navigation prefetch that triggers when the user touches down on a
// Search suggestion. This is for Android only.
bool IsTouchDownPrefetchEnabled();

// Whether Omnibox prefetch and prerender should be restricted to the suggestion
// being the default match.
bool OnlyAllowDefaultMatchPreloading();
bool IsNoVarySearchDiskCacheEnabled();
// TODO(https://crbug.com/413557424): Remove the DryRun mode once the
// investigation is done.
bool CacheAliasLoaderDryRunModeEnabled();

// Whether to enable beacon tracking for search prefetch.
bool IsSearchPrefetchBeaconLoggingEnabled(
    const GURL& url,
    content::BrowserContext* browser_context);

// Allows the omnibox search prefetch in Incognito.
//
// Note SearchPrefetchService partially supports Incognito profile. For now,
// it supports the on-press triggered search prefetch only. Other prefetches
// must not be triggered in Incognito. crbug.com/394716358 for more details.
bool IsPrefetchIncognitoEnabled();

// When this feature is enabled, SearchPrefetchService will send a request to
// the network service to preload shared dictionary from the disk storage for
// the AutocompleteResult's `destination_url`.
BASE_DECLARE_FEATURE(kAutocompleteDictionaryPreload);

// The amount of time preloaded dictionary is kept alive.
extern const base::FeatureParam<base::TimeDelta>
    kAutocompletePreloadedDictionaryTimeout;

// Default comma-separated list of unsupported search mode query parameters.
// Entries of the form "key=value1=value2" match when `key` has any of the
// listed values. Entries without "=" match whenever `key` is present in the
// query string regardless of value.
inline constexpr char kDefaultUnsupportedSearchPrefetchModes[] =
    "udm=50,imgn=1,amc=1,cinpts,aai,nem,vsrid,vsint";

BASE_DECLARE_FEATURE(kSuppressPrefetchForUnsupportedSearchMode);
extern const base::FeatureParam<std::string> kUnsupportedSearchPrefetchModes;

bool ShouldSuppressPrefetchForUnsupportedMode(const AutocompleteMatch& match);
bool ShouldSuppressPrefetchForUnsupportedMode(const GURL& url);

// Returns true iff preloading should be suppressed for unsupported search modes
// specified in `unsupported_modes_param`.
//
// Internal helper function shared by `SearchPrefetch` and `SearchPreload`.
bool ShouldSuppressPreloadForUnsupportedModeInternal(
    const AutocompleteMatch& match,
    std::string_view unsupported_modes_param);
bool ShouldSuppressPreloadForUnsupportedModeInternal(
    const GURL& url,
    std::string_view unsupported_modes_param);

#endif  // CHROME_BROWSER_PRELOADING_PREFETCH_SEARCH_PREFETCH_FIELD_TRIAL_SETTINGS_H_
