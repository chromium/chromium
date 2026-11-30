// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_BROWSER_ACTUATOR_PROFILE_REGISTRY_PROFILE_REGISTRY_SERVICE_H_
#define CHROME_BROWSER_BROWSER_ACTUATOR_PROFILE_REGISTRY_PROFILE_REGISTRY_SERVICE_H_

#include <cstdint>
#include <string>

#include "base/callback_list.h"
#include "base/functional/callback_forward.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "base/sequence_checker.h"
#include "base/task/sequenced_task_runner.h"
#include "chrome/browser/profiles/profile_manager_observer.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/sync_device_info/device_info_tracker.h"

class Profile;
class ProfileManager;

namespace signin {
class PrimaryAccountChangeEvent;
}  // namespace signin

namespace syncer {
class DeviceInfoSyncService;
}  // namespace syncer

namespace browser_actuator {

// Publishes a `ChromeProfileRegistryEntry` for its profile to the Keychain
// while the profile has a primary account and local sync `DeviceInfo`. Deletes
// the entry when either goes away or the profile is deleted. The entry stays
// in place across browser shutdown.
class ProfileRegistryService : public KeyedService,
                               public signin::IdentityManager::Observer,
                               public syncer::DeviceInfoTracker::Observer,
                               public ProfileManagerObserver {
 public:
  // `profile`, `identity_manager`, and `device_info_sync_service` must be
  // non-null and outlive `Shutdown()`. `profile_manager` may be null in
  // tests and need not outlive `Shutdown()`.
  ProfileRegistryService(
      Profile* profile,
      signin::IdentityManager* identity_manager,
      syncer::DeviceInfoSyncService* device_info_sync_service,
      ProfileManager* profile_manager);

  ProfileRegistryService(const ProfileRegistryService&) = delete;
  ProfileRegistryService& operator=(const ProfileRegistryService&) = delete;

  ~ProfileRegistryService() override;

  // KeyedService:
  void Shutdown() override;

  // signin::IdentityManager::Observer:
  void OnPrimaryAccountChanged(
      const signin::PrimaryAccountChangeEvent& event_details) override;

  // syncer::DeviceInfoTracker::Observer:
  void OnDeviceInfoChange() override;

  // ProfileManagerObserver:
  void OnProfileMarkedForPermanentDeletion(Profile* profile) override;
  void OnProfileManagerDestroying() override;

  // Runs `done` after all queued Keychain tasks finish.
  void FlushForTesting(base::OnceClosure done);

 private:
  // Writes this profile's entry if the profile is signed in and has local
  // `DeviceInfo`. Deletes it if the profile is signed out or Sync cleared
  // local `DeviceInfo`. Pass true for `from_device_info_change` only from
  // `OnDeviceInfoChange()`, where missing local `DeviceInfo` means cleared
  // rather than still loading.
  void MaybeUpdateEntry(bool from_device_info_change);
  void OnLocalDeviceInfoInitialized();
  // Clears the write cache if the latest queued write (`generation`) failed.
  void OnEntryWritten(uint64_t generation, bool succeeded);
  // Restores `may_have_keychain_entry_` if the latest queued delete
  // (`generation`) failed.
  void OnEntryDeleted(uint64_t generation, bool succeeded);
  // Deletes this profile's Keychain item.
  void DeleteEntry();
  // Drops all observers and pending callbacks.
  void StopObserving();

  raw_ptr<Profile> profile_;
  raw_ptr<signin::IdentityManager> identity_manager_;
  raw_ptr<syncer::DeviceInfoSyncService> device_info_sync_service_;
  scoped_refptr<base::SequencedTaskRunner> keychain_task_runner_;

  // Fields of this profile's entry that never change.
  const std::string profile_dir_;
  const std::string bundle_id_;
  const std::string mach_service_name_;
  // `kSecAttrAccount` of this profile's Keychain item.
  const std::string keychain_key_;

  // Serialized entry of the last queued write, or empty after a failed write
  // or a delete. A `DeviceInfo` notification that leaves the entry unchanged
  // queues no write.
  std::string last_serialized_entry_;
  // Client ID of the previous primary account after a direct account switch.
  // No entry is written with it; Sync replaces it with a new one.
  std::string retired_client_id_;
  // Whether the Keychain may hold an item for this profile. Starts true so a
  // signed-out startup, or a Sync clear before this session writes, removes
  // an earlier session's item.
  bool may_have_keychain_entry_ = true;
  // Number of Keychain writes and deletes queued so far.
  uint64_t keychain_generation_ = 0;

  base::CallbackListSubscription local_device_info_ready_subscription_;
  base::ScopedObservation<signin::IdentityManager,
                          signin::IdentityManager::Observer>
      identity_manager_observation_{this};
  base::ScopedObservation<syncer::DeviceInfoTracker,
                          syncer::DeviceInfoTracker::Observer>
      device_info_tracker_observation_{this};
  base::ScopedObservation<ProfileManager, ProfileManagerObserver>
      profile_manager_observation_{this};

  SEQUENCE_CHECKER(sequence_checker_);

  base::WeakPtrFactory<ProfileRegistryService> weak_ptr_factory_{this};
};

}  // namespace browser_actuator

#endif  // CHROME_BROWSER_BROWSER_ACTUATOR_PROFILE_REGISTRY_PROFILE_REGISTRY_SERVICE_H_
