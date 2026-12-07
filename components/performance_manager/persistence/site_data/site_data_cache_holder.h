// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_PERFORMANCE_MANAGER_PERSISTENCE_SITE_DATA_SITE_DATA_CACHE_HOLDER_H_
#define COMPONENTS_PERFORMANCE_MANAGER_PERSISTENCE_SITE_DATA_SITE_DATA_CACHE_HOLDER_H_

namespace content {
class BrowserContext;
}

namespace performance_manager {

class SiteDataCache;

// Attaches the SiteDataCache of a browser context to that context (as user
// data), so that it can be retrieved by code that only has access to the
// browser context (e.g. graph observers). The caches are owned by the embedder,
// which must clear them before destroying them. Must be used on the UI thread.
class SiteDataCacheHolder {
 public:
  SiteDataCacheHolder() = delete;

  // Attaches `cache` to `browser_context`. There must not already be a cache
  // attached to `browser_context`.
  static void Set(content::BrowserContext* browser_context,
                  SiteDataCache* cache);

  // Detaches the cache from `browser_context`. There must be a cache attached
  // to `browser_context`.
  static void Clear(content::BrowserContext* browser_context);

  // Returns the cache attached to `browser_context`, or null if there is none
  // (e.g. for browser contexts that don't have keyed services).
  static SiteDataCache* Get(content::BrowserContext* browser_context);
};

}  // namespace performance_manager

#endif  // COMPONENTS_PERFORMANCE_MANAGER_PERSISTENCE_SITE_DATA_SITE_DATA_CACHE_HOLDER_H_
