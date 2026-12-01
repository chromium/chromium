// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_PERFORMANCE_MANAGER_PERSISTENCE_SITE_DATA_SITE_DATA_CACHE_REGISTRY_H_
#define COMPONENTS_PERFORMANCE_MANAGER_PERSISTENCE_SITE_DATA_SITE_DATA_CACHE_REGISTRY_H_

#include "base/unguessable_token.h"

namespace performance_manager {

class SiteDataCache;

// Keeps track of the SiteDataCache associated with each browser context, so
// that it can be retrieved from a browser context ID (e.g. by graph
// observers). The caches are owned by the embedder, which must unregister them
// before destroying them. Must be used on the UI thread.
class SiteDataCacheRegistry {
 public:
  SiteDataCacheRegistry() = delete;

  // Associates `cache` with `browser_context_id`. There must not already be a
  // cache associated with `browser_context_id`.
  static void Register(const base::UnguessableToken& browser_context_id,
                       SiteDataCache* cache);

  // Removes the association between `browser_context_id` and its cache. There
  // must be a cache associated with `browser_context_id`.
  static void Unregister(const base::UnguessableToken& browser_context_id);

  // Returns the cache associated with `browser_context_id`, or null if there
  // is none (e.g. for browser contexts that don't have keyed services).
  static SiteDataCache* Get(const base::UnguessableToken& browser_context_id);
};

}  // namespace performance_manager

#endif  // COMPONENTS_PERFORMANCE_MANAGER_PERSISTENCE_SITE_DATA_SITE_DATA_CACHE_REGISTRY_H_
