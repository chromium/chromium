// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_PERFORMANCE_MANAGER_PERSISTENCE_SITE_DATA_SITE_DATA_CACHE_SERVICE_H_
#define CHROME_BROWSER_PERFORMANCE_MANAGER_PERSISTENCE_SITE_DATA_SITE_DATA_CACHE_SERVICE_H_

#include <memory>

#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/scoped_observation.h"
#include "components/history/core/browser/history_service.h"
#include "components/history/core/browser/history_service_observer.h"
#include "components/keyed_service/core/keyed_service.h"

namespace content {
class BrowserContext;
}

namespace performance_manager {

class SiteDataCache;
class SiteDataCacheImpl;

// Owns the SiteDataCache of a browser context, registers it in the
// SiteDataCacheHolder and clears it when history is deleted. Off the record
// browser contexts that have this service get a NonRecordingSiteDataCache that
// reads from the cache of their parent browser context.
class SiteDataCacheService : public KeyedService,
                             public history::HistoryServiceObserver {
 public:
  explicit SiteDataCacheService(content::BrowserContext* browser_context);

  SiteDataCacheService(const SiteDataCacheService&) = delete;
  SiteDataCacheService& operator=(const SiteDataCacheService&) = delete;

  ~SiteDataCacheService() override;

  bool IsDataCacheRecordingForTesting() const;

  void WaitUntilCacheInitializedForTesting();

  void ClearAllSiteDataForTesting() { ClearAllSiteData(); }

  // Replaces the cache owned by this service with `cache`.
  void SetCacheForTesting(std::unique_ptr<SiteDataCacheImpl> cache);

  // history::HistoryServiceObserver:
  void OnHistoryDeletions(history::HistoryService* history_service,
                          const history::DeletionInfo& deletion_info) override;
  void HistoryServiceBeingDeleted(
      history::HistoryService* history_service) override;

 private:
  // Implementation of OnURLsDeleted(), in a separate method so it can be called
  // directly by ClearAllSiteDataForTesting().
  void ClearAllSiteData();

  const raw_ref<content::BrowserContext> browser_context_;

  std::unique_ptr<SiteDataCache> cache_;

  // Points to `cache_` if it's a recording cache, null otherwise.
  raw_ptr<SiteDataCacheImpl> recording_cache_ = nullptr;

  base::ScopedObservation<history::HistoryService,
                          history::HistoryServiceObserver>
      history_observation_{this};
};

}  // namespace performance_manager

#endif  // CHROME_BROWSER_PERFORMANCE_MANAGER_PERSISTENCE_SITE_DATA_SITE_DATA_CACHE_SERVICE_H_
