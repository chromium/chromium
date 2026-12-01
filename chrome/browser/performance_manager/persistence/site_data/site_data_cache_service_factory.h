// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_PERFORMANCE_MANAGER_PERSISTENCE_SITE_DATA_SITE_DATA_CACHE_SERVICE_FACTORY_H_
#define CHROME_BROWSER_PERFORMANCE_MANAGER_PERSISTENCE_SITE_DATA_SITE_DATA_CACHE_SERVICE_FACTORY_H_

#include "base/no_destructor.h"
#include "base/threading/sequence_bound.h"
#include "base/types/pass_key.h"
#include "chrome/browser/profiles/profile_keyed_service_factory.h"

class Profile;

namespace performance_manager {

class SiteDataCacheService;
class SiteDataCacheFactory;
class SiteDataCacheServiceTest;

// BrowserContextKeyedServiceFactory that adorns each browser context with a
// SiteDataCacheService.
//
// There's several components to the SiteDataCache architecture, all living on
// the UI thread:
//   - SiteDataCacheService: A KeyedService that keeps the SiteDataCache of a
//     browser context alive for the duration of that context, and forwards
//     history deletions to it. There's one instance of this class per profile.
//   - SiteDataCacheServiceFactory: A KeyedService factory that adorns each
//     profile with a SiteDataCacheService. It owns a SiteDataCacheFactory,
//     which tracks the SiteDataCache of each browser context.
//
// The lifetime of these objects is the following:
//   - When a browser context is created, the SiteDataCacheServiceFactory
//     produces a SiteDataCacheService for it. If this is the first
//     SiteDataCacheService, the SiteDataCacheFactory is created. The
//     SiteDataCacheService then has the SiteDataCacheFactory create a
//     SiteDataCache for the browser context.
//   - When a browser context is destroyed, the corresponding
//     SiteDataCacheService is destroyed, which also destroys the corresponding
//     SiteDataCache.
//   - When the last SiteDataCacheService is destroyed, the SiteDataCacheFactory
//     is destroyed.
class SiteDataCacheServiceFactory : public ProfileKeyedServiceFactory {
 public:
  SiteDataCacheServiceFactory(const SiteDataCacheServiceFactory&) = delete;
  SiteDataCacheServiceFactory& operator=(const SiteDataCacheServiceFactory&) =
      delete;

  ~SiteDataCacheServiceFactory() override;

  static SiteDataCacheServiceFactory* GetInstance();

  // Returns the SiteDataCacheService for `profile` so that it can be directly
  // manipulated in tests.
  SiteDataCacheService* GetForProfileForTesting(Profile* profile);

 protected:
  friend class base::NoDestructor<SiteDataCacheServiceFactory>;
  friend class SiteDataCacheService;
  friend class SiteDataCacheServiceTest;

  SiteDataCacheServiceFactory();

  SiteDataCacheFactory* cache_factory() { return cache_factory_.get(); }

  // Should be called early in the creation of a SiteDataCacheService to make
  // sure that |cache_factory_| gets created.
  void OnBeforeServiceCreated(base::PassKey<SiteDataCacheService> key);

  // Should be called at the end of the destruction of a SiteDataCacheService to
  // release |cache_factory_| if there's no more profile needing it.
  void OnServiceDestroyed(base::PassKey<SiteDataCacheService> key);

 private:
  // BrowserContextKeyedServiceFactory:
  std::unique_ptr<KeyedService> BuildServiceInstanceForBrowserContext(
      content::BrowserContext* context) const override;
  bool ServiceIsCreatedWithBrowserContext() const override;
  bool ServiceIsNULLWhileTesting() const override;

  // The counterpart of this factory.
  // TODO(pmonette): Get rid of this separation now that the performance manager
  // lives on the UI thread.
  std::unique_ptr<SiteDataCacheFactory> cache_factory_;

  // The number of SiteDataCacheService currently in existence.
  size_t service_instance_count_ = 0;
};

}  // namespace performance_manager

#endif  // CHROME_BROWSER_PERFORMANCE_MANAGER_PERSISTENCE_SITE_DATA_SITE_DATA_CACHE_SERVICE_FACTORY_H_
