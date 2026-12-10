// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/browser_actuator/profile_registry/profile_registry_service_factory.h"

#include <memory>
#include <optional>

#include "base/check.h"
#include "base/feature_list.h"
#include "base/no_destructor.h"
#include "chrome/browser/browser_actuator/local_actuation/local_actuation_names.h"
#include "chrome/browser/browser_actuator/profile_registry/profile_registry_metrics.h"
#include "chrome/browser/browser_actuator/profile_registry/profile_registry_service.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/profiles/profile_selections.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/sync/device_info_sync_service_factory.h"
#include "chrome/common/chrome_paths_internal.h"
#include "components/browser_actuator/public/features.h"
#include "components/keyed_service/core/keyed_service.h"
#include "content/public/browser/browser_context.h"
#include "crypto/apple/keychain_util.h"

namespace browser_actuator {

// static
ProfileRegistryService* ProfileRegistryServiceFactory::GetForProfile(
    Profile* profile) {
  CHECK(profile);
  return static_cast<ProfileRegistryService*>(
      GetInstance()->GetServiceForBrowserContext(profile, /*create=*/true));
}

// static
ProfileRegistryServiceFactory* ProfileRegistryServiceFactory::GetInstance() {
  static base::NoDestructor<ProfileRegistryServiceFactory> instance;
  return instance.get();
}

ProfileRegistryServiceFactory::ProfileRegistryServiceFactory()
    : ProfileKeyedServiceFactory("ProfileRegistryService",
                                 ProfileSelections::BuildForRegularProfile()) {
  DependsOn(DeviceInfoSyncServiceFactory::GetInstance());
  DependsOn(IdentityManagerFactory::GetInstance());
}

ProfileRegistryServiceFactory::~ProfileRegistryServiceFactory() = default;

bool ProfileRegistryServiceFactory::ServiceIsCreatedWithBrowserContext() const {
  return true;
}

std::unique_ptr<KeyedService>
ProfileRegistryServiceFactory::BuildServiceInstanceForBrowserContext(
    content::BrowserContext* context) const {
  if (!base::FeatureList::IsEnabled(kBrowserActuatorProfileRegistry)) {
    return nullptr;
  }
  if (!chrome::IsUsingDefaultDataDirectory().value_or(false)) {
    RecordProfileRegistryServiceCreationResult(
        ProfileRegistryServiceCreationResult::kNonDefaultUserDataDir);
    return nullptr;
  }
  if (!crypto::apple::ExecutableHasKeychainAccessGroupEntitlement(
          kLocalActuationKeychainAccessGroup)) {
    RecordProfileRegistryServiceCreationResult(
        ProfileRegistryServiceCreationResult::kMissingKeychainEntitlement);
    return nullptr;
  }

  Profile* profile = Profile::FromBrowserContext(context);
  if (!profile) {
    RecordProfileRegistryServiceCreationResult(
        ProfileRegistryServiceCreationResult::kMissingDependencies);
    return nullptr;
  }

  ProfileManager* profile_manager =
      g_browser_process ? g_browser_process->profile_manager() : nullptr;

  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(profile);
  syncer::DeviceInfoSyncService* device_info_sync_service =
      DeviceInfoSyncServiceFactory::GetForProfile(profile);
  if (!identity_manager || !device_info_sync_service) {
    RecordProfileRegistryServiceCreationResult(
        ProfileRegistryServiceCreationResult::kMissingDependencies);
    return nullptr;
  }

  RecordProfileRegistryServiceCreationResult(
      ProfileRegistryServiceCreationResult::kCreated);
  return std::make_unique<ProfileRegistryService>(
      profile, identity_manager, device_info_sync_service, profile_manager);
}

}  // namespace browser_actuator
