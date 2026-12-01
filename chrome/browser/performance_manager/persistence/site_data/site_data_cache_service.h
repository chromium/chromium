// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_PERFORMANCE_MANAGER_PERSISTENCE_SITE_DATA_SITE_DATA_CACHE_SERVICE_H_
#define CHROME_BROWSER_PERFORMANCE_MANAGER_PERSISTENCE_SITE_DATA_SITE_DATA_CACHE_SERVICE_H_

#include "base/functional/callback_forward.h"
#include "base/memory/raw_ptr.h"
#include "base/scoped_observation.h"
#include "components/history/core/browser/history_service.h"
#include "components/history/core/browser/history_service_observer.h"
#include "components/keyed_service/core/keyed_service.h"

namespace content {
class BrowserContext;
}

namespace performance_manager {

// Ties the lifetime of the SiteDataCache of a browser context to the lifetime
// of that context, and clears site data from the cache when history is deleted.
// See SiteDataCacheServiceFactory for an overview of the architecture.
//
// Instances of this class are expected to live on the UI thread.
class SiteDataCacheService : public KeyedService,
                             public history::HistoryServiceObserver {
 public:
  explicit SiteDataCacheService(content::BrowserContext* browser_context);

  SiteDataCacheService(const SiteDataCacheService&) = delete;
  SiteDataCacheService& operator=(const SiteDataCacheService&) = delete;

  ~SiteDataCacheService() override;

  bool IsDataCacheRecordingForTesting();

  void WaitUntilCacheInitializedForTesting();

  void ClearAllSiteDataForTesting() { ClearAllSiteData(); }

  // history::HistoryServiceObserver:
  void OnHistoryDeletions(history::HistoryService* history_service,
                          const history::DeletionInfo& deletion_info) override;
  void HistoryServiceBeingDeleted(
      history::HistoryService* history_service) override;

 private:
  // Implementation of OnURLsDeleted(), in a separate method so it can be called
  // directly by ClearAllSiteDataForTesting().
  void ClearAllSiteData();

  // The browser context associated with this cache.
  raw_ptr<content::BrowserContext> browser_context_;

  base::ScopedObservation<history::HistoryService,
                          history::HistoryServiceObserver>
      history_observation_{this};
};

}  // namespace performance_manager

#endif  // CHROME_BROWSER_PERFORMANCE_MANAGER_PERSISTENCE_SITE_DATA_SITE_DATA_CACHE_SERVICE_H_
