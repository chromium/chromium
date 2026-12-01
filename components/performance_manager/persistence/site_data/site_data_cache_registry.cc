// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/performance_manager/persistence/site_data/site_data_cache_registry.h"

#include "base/check.h"
#include "base/check_op.h"
#include "base/memory/raw_ptr.h"
#include "base/no_destructor.h"
#include "content/public/browser/browser_thread.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_map.h"

namespace performance_manager {

namespace {

using CacheMap =
    absl::flat_hash_map<base::UnguessableToken, raw_ptr<SiteDataCache>>;

CacheMap& GetCacheMap() {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  static base::NoDestructor<CacheMap> cache_map;
  return *cache_map;
}

}  // namespace

// static
void SiteDataCacheRegistry::Register(
    const base::UnguessableToken& browser_context_id,
    SiteDataCache* cache) {
  CHECK(cache);
  bool inserted = GetCacheMap().emplace(browser_context_id, cache).second;
  CHECK(inserted);
}

// static
void SiteDataCacheRegistry::Unregister(
    const base::UnguessableToken& browser_context_id) {
  size_t erased = GetCacheMap().erase(browser_context_id);
  CHECK_EQ(erased, 1u);
}

// static
SiteDataCache* SiteDataCacheRegistry::Get(
    const base::UnguessableToken& browser_context_id) {
  CacheMap& cache_map = GetCacheMap();
  auto it = cache_map.find(browser_context_id);
  return it != cache_map.end() ? it->second.get() : nullptr;
}

}  // namespace performance_manager
