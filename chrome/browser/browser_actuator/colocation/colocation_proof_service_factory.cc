// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/browser_actuator/colocation/colocation_proof_service_factory.h"

#include <memory>
#include <utility>

#include "base/check.h"
#include "base/check_is_test.h"
#include "base/feature_list.h"
#include "base/files/file_path.h"
#include "base/no_destructor.h"
#include "chrome/browser/browser_actuator/colocation/colocation_proof_service.h"
#include "chrome/browser/browser_actuator/colocation/colocation_proof_signer.h"
#include "chrome/browser/browser_actuator/local_actuation/local_actuation_names.h"
#include "chrome/browser/browser_actuator/local_actuation/local_actuation_service_name.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/profiles/profile_selections.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/sync/device_info_sync_service_factory.h"
#include "chrome/common/chrome_paths_internal.h"
#include "components/browser_actuator/public/features.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/network_time/network_time_tracker.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/sync_device_info/device_info_sync_service.h"
#include "content/public/browser/browser_context.h"
#include "crypto/apple/keychain_util.h"

namespace browser_actuator {

// static
ColocationProofService* ColocationProofServiceFactory::GetForProfile(
    Profile* profile) {
  CHECK(profile);
  return static_cast<ColocationProofService*>(
      GetInstance()->GetServiceForBrowserContext(profile, /*create=*/true));
}

// static
ColocationProofServiceFactory* ColocationProofServiceFactory::GetInstance() {
  static base::NoDestructor<ColocationProofServiceFactory> instance;
  return instance.get();
}

// static
void ColocationProofServiceFactory::SetSignerFactoryForTesting(
    SignerFactoryForTesting factory) {
  CHECK_IS_TEST();
  GetInstance()->signer_factory_for_testing_ = std::move(factory);
}

ColocationProofServiceFactory::ColocationProofServiceFactory()
    : ProfileKeyedServiceFactory("ColocationProofService",
                                 ProfileSelections::BuildForRegularProfile()) {
  DependsOn(DeviceInfoSyncServiceFactory::GetInstance());
  DependsOn(IdentityManagerFactory::GetInstance());
}

ColocationProofServiceFactory::~ColocationProofServiceFactory() = default;

bool ColocationProofServiceFactory::ServiceIsCreatedWithBrowserContext() const {
  return true;
}

std::unique_ptr<KeyedService>
ColocationProofServiceFactory::BuildServiceInstanceForBrowserContext(
    content::BrowserContext* context) const {
  if (!base::FeatureList::IsEnabled(kBrowserActuatorColocationProof) ||
      !chrome::IsUsingDefaultDataDirectory().value_or(false) ||
      !crypto::apple::ExecutableHasKeychainAccessGroupEntitlement(
          kLocalActuationKeychainAccessGroup)) {
    return nullptr;
  }

  Profile* profile = Profile::FromBrowserContext(context);
  CHECK(profile);
  // Profiles from the profile picker start ephemeral and omitted until setup
  // finishes; the service observes that state and gates writes itself.
  ProfileManager* profile_manager =
      g_browser_process ? g_browser_process->profile_manager() : nullptr;
  if (!profile_manager) {
    CHECK_IS_TEST();
    return nullptr;
  }
  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(profile);
  syncer::DeviceInfoSyncService* device_info_sync_service =
      DeviceInfoSyncServiceFactory::GetForProfile(profile);
  if (!identity_manager || !device_info_sync_service) {
    return nullptr;
  }

  std::unique_ptr<ColocationProofSigner> signer;
  if (signer_factory_for_testing_) {
    CHECK_IS_TEST();
    signer = signer_factory_for_testing_.Run(profile);
  }
  // TODO(crbug.com/534995082): Create the Secure Enclave signer here once it
  // and profile-deletion / DeviceInfo-loss proof removal land.
  if (!signer) {
    return nullptr;
  }

  network_time::NetworkTimeTracker* network_time_tracker =
      g_browser_process->network_time_tracker();
  // Must match the account of the profile's registry entry: readers look the
  // proof up by it.
  return std::make_unique<ColocationProofService>(
      GetLocalActuationProfileKey(profile->GetPath()), profile->GetPath(),
      profile->GetPrefs(), profile_manager, identity_manager,
      device_info_sync_service, network_time_tracker, std::move(signer));
}

}  // namespace browser_actuator
