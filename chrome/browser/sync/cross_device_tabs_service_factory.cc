// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/sync/cross_device_tabs_service_factory.h"

#include <memory>

#include "base/check.h"
#include "base/no_destructor.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_selections.h"
#include "chrome/browser/signin/account_preview_data_service_factory.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/sync/device_info_sync_service_factory.h"
#include "chrome/browser/sync/session_sync_service_factory.h"
#include "chrome/browser/sync/sync_service_factory.h"
#include "components/sync/service/sync_service.h"
#include "components/sync_device_info/device_info_sync_service.h"
#include "components/sync_sessions/cross_device_tabs_service.h"
#include "components/sync_sessions/cross_device_tabs_service_impl.h"

// static
sync_sessions::CrossDeviceTabsService*
CrossDeviceTabsServiceFactory::GetForProfile(Profile* profile) {
  return static_cast<sync_sessions::CrossDeviceTabsService*>(
      GetInstance()->GetServiceForBrowserContext(profile, /*create=*/true));
}

// static
CrossDeviceTabsServiceFactory* CrossDeviceTabsServiceFactory::GetInstance() {
  static base::NoDestructor<CrossDeviceTabsServiceFactory> instance;
  return instance.get();
}

CrossDeviceTabsServiceFactory::CrossDeviceTabsServiceFactory()
    : ProfileKeyedServiceFactory(
          "CrossDeviceTabsService",
          ProfileSelections::Builder()
              .WithRegular(ProfileSelection::kOriginalOnly)
              .WithAshInternals(ProfileSelection::kNone)
              .Build()) {
  DependsOn(AccountPreviewDataServiceFactory::GetInstance());
  DependsOn(DeviceInfoSyncServiceFactory::GetInstance());
  DependsOn(IdentityManagerFactory::GetInstance());
  // TODO(crbug.com/593074561): Replace this dependency once
  // `SessionSyncService` is deprecated and its remaining session sync logic
  // is split out.
  DependsOn(SessionSyncServiceFactory::GetInstance());
  DependsOn(SyncServiceFactory::GetInstance());
}

CrossDeviceTabsServiceFactory::~CrossDeviceTabsServiceFactory() = default;

std::unique_ptr<KeyedService>
CrossDeviceTabsServiceFactory::BuildServiceInstanceForBrowserContext(
    content::BrowserContext* context) const {
  Profile* profile = Profile::FromBrowserContext(context);
  syncer::SyncService* sync_service =
      SyncServiceFactory::GetForProfile(profile);
  if (!sync_service || sync_service->IsLocalSyncEnabled()) {
    return nullptr;
  }

  syncer::DeviceInfoSyncService* device_info_sync_service =
      DeviceInfoSyncServiceFactory::GetForProfile(profile);
  CHECK(device_info_sync_service);
  return std::make_unique<sync_sessions::CrossDeviceTabsServiceImpl>(
      profile->GetPrefs(), g_browser_process->local_state(), sync_service,
      IdentityManagerFactory::GetForProfile(profile),
      AccountPreviewDataServiceFactory::GetForProfile(profile),
      device_info_sync_service->GetDeviceInfoTracker(),
      SessionSyncServiceFactory::GetForProfile(profile));
}
