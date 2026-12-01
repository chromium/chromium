// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_PERFORMANCE_MANAGER_PERSISTENCE_SITE_DATA_SITE_DATA_CACHE_SERVICE_FACTORY_H_
#define CHROME_BROWSER_PERFORMANCE_MANAGER_PERSISTENCE_SITE_DATA_SITE_DATA_CACHE_SERVICE_FACTORY_H_

#include <memory>

#include "base/no_destructor.h"
#include "chrome/browser/profiles/profile_keyed_service_factory.h"

class Profile;

namespace performance_manager {

class SiteDataCacheService;

// Adorns each profile with a SiteDataCacheService.
class SiteDataCacheServiceFactory : public ProfileKeyedServiceFactory {
 public:
  SiteDataCacheServiceFactory(const SiteDataCacheServiceFactory&) = delete;
  SiteDataCacheServiceFactory& operator=(const SiteDataCacheServiceFactory&) =
      delete;

  static SiteDataCacheServiceFactory* GetInstance();

  // Returns the SiteDataCacheService for `profile` so that it can be directly
  // manipulated in tests.
  SiteDataCacheService* GetForProfileForTesting(Profile* profile);

 private:
  friend class base::NoDestructor<SiteDataCacheServiceFactory>;

  SiteDataCacheServiceFactory();
  ~SiteDataCacheServiceFactory() override;

  // BrowserContextKeyedServiceFactory:
  std::unique_ptr<KeyedService> BuildServiceInstanceForBrowserContext(
      content::BrowserContext* context) const override;
  bool ServiceIsCreatedWithBrowserContext() const override;
  bool ServiceIsNULLWhileTesting() const override;
};

}  // namespace performance_manager

#endif  // CHROME_BROWSER_PERFORMANCE_MANAGER_PERSISTENCE_SITE_DATA_SITE_DATA_CACHE_SERVICE_FACTORY_H_
