// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_SYNC_CROSS_DEVICE_TABS_SERVICE_FACTORY_H_
#define CHROME_BROWSER_SYNC_CROSS_DEVICE_TABS_SERVICE_FACTORY_H_

#include <memory>

#include "chrome/browser/profiles/profile_keyed_service_factory.h"

class Profile;

namespace base {
template <typename T>
class NoDestructor;
}  // namespace base

namespace sync_sessions {
class CrossDeviceTabsService;
}  // namespace sync_sessions

// Singleton that owns all `CrossDeviceTabsService` instances and associates
// them with regular `Profile`s where a `SyncService` is available (for example,
// not disabled via `--disable-sync`) and local sync is disabled.
class CrossDeviceTabsServiceFactory : public ProfileKeyedServiceFactory {
 public:
  static sync_sessions::CrossDeviceTabsService* GetForProfile(Profile* profile);
  static CrossDeviceTabsServiceFactory* GetInstance();

  CrossDeviceTabsServiceFactory(const CrossDeviceTabsServiceFactory&) = delete;
  CrossDeviceTabsServiceFactory& operator=(
      const CrossDeviceTabsServiceFactory&) = delete;

 private:
  friend base::NoDestructor<CrossDeviceTabsServiceFactory>;

  CrossDeviceTabsServiceFactory();
  ~CrossDeviceTabsServiceFactory() override;

  // BrowserContextKeyedServiceFactory:
  std::unique_ptr<KeyedService> BuildServiceInstanceForBrowserContext(
      content::BrowserContext* context) const override;
};

#endif  // CHROME_BROWSER_SYNC_CROSS_DEVICE_TABS_SERVICE_FACTORY_H_
