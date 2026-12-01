// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/performance_manager/persistence/site_data/site_data_cache_service_factory.h"

#include "base/no_destructor.h"
#include "chrome/browser/history/history_service_factory.h"
#include "chrome/browser/performance_manager/persistence/site_data/site_data_cache_service.h"
#include "chrome/browser/profiles/profile.h"
#include "content/public/browser/browser_context.h"

namespace performance_manager {

// static
SiteDataCacheServiceFactory* SiteDataCacheServiceFactory::GetInstance() {
  static base::NoDestructor<SiteDataCacheServiceFactory> instance;
  return instance.get();
}

SiteDataCacheService* SiteDataCacheServiceFactory::GetForProfileForTesting(
    Profile* profile) {
  return static_cast<SiteDataCacheService*>(
      GetServiceForBrowserContext(profile, /*create=*/true));
}

SiteDataCacheServiceFactory::SiteDataCacheServiceFactory()
    : ProfileKeyedServiceFactory(
          "SiteDataCacheService",
          ProfileSelections::Builder()
              .WithRegular(ProfileSelection::kOwnInstance)
              .WithGuest(ProfileSelection::kOwnInstance)
              // TODO(crbug.com/41488885): Check if this service is needed for
              // Ash Internals.
              .WithAshInternals(ProfileSelection::kOwnInstance)
              .Build()) {
  DependsOn(HistoryServiceFactory::GetInstance());
}

SiteDataCacheServiceFactory::~SiteDataCacheServiceFactory() = default;

std::unique_ptr<KeyedService>
SiteDataCacheServiceFactory::BuildServiceInstanceForBrowserContext(
    content::BrowserContext* context) const {
  return std::make_unique<SiteDataCacheService>(context);
}

bool SiteDataCacheServiceFactory::ServiceIsCreatedWithBrowserContext() const {
  // It's fine to initialize this service when the browser context
  // gets created so the database will be ready when we need it.
  return true;
}

bool SiteDataCacheServiceFactory::ServiceIsNULLWhileTesting() const {
  // Unit tests that need a SiteDataCacheService create it directly.
  return true;
}

}  // namespace performance_manager
