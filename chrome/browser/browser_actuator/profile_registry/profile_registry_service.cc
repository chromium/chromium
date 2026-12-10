// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/browser_actuator/profile_registry/profile_registry_service.h"

#include <cstdint>
#include <string>
#include <utility>

#include "base/apple/foundation_util.h"
#include "base/check.h"
#include "base/check_deref.h"
#include "base/check_is_test.h"
#include "base/containers/span.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/sequence_checker.h"
#include "base/task/sequenced_task_runner.h"
#include "chrome/browser/browser_actuator/local_actuation/local_actuation_service_name.h"
#include "chrome/browser/browser_actuator/profile_registry/profile_registry_keychain_store_mac.h"
#include "chrome/browser/browser_actuator/profile_registry/profile_registry_metrics.h"
#include "chrome/browser/profiles/nuke_profile_directory_utils.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_attributes_entry.h"
#include "chrome/browser/profiles/profile_attributes_storage.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/common/pref_names.h"
#include "components/browser_actuator/public/profile_registry/profile_registry_entry_serializer.h"
#include "components/browser_actuator/public/profile_registry/proto/chrome_profile_registry_entry.pb.h"
#include "components/prefs/pref_service.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/primary_account_change_event.h"
#include "components/sync_device_info/device_info.h"
#include "components/sync_device_info/device_info_sync_service.h"
#include "components/sync_device_info/local_device_info_provider.h"
#include "google_apis/gaia/gaia_id.h"

namespace browser_actuator {

namespace {

bool WriteOnKeychainSequence(const std::string& key,
                             const std::string& serialized_entry) {
  return WriteProfileRegistryEntryToKeychain(
      key, base::as_byte_span(serialized_entry));
}

bool DeleteOnKeychainSequence(const std::string& key,
                              ProfileRegistryDeleteReason reason) {
  const ProfileRegistryKeychainDeleteResult result =
      DeleteProfileRegistryEntryFromKeychain(key);
  if (result == ProfileRegistryKeychainDeleteResult::kDeleted) {
    RecordProfileRegistryDeleteReason(reason);
  }
  return result != ProfileRegistryKeychainDeleteResult::kFailed;
}

}  // namespace

ProfileRegistryService::ProfileRegistryService(
    Profile* profile,
    signin::IdentityManager* identity_manager,
    syncer::DeviceInfoSyncService* device_info_sync_service,
    ProfileManager* profile_manager)
    : profile_(profile),
      identity_manager_(identity_manager),
      device_info_sync_service_(device_info_sync_service),
      keychain_task_runner_(GetProfileRegistryKeychainTaskRunner()),
      profile_dir_(CHECK_DEREF(profile).GetPath().BaseName().value()),
      bundle_id_(base::apple::BaseBundleID()),
      mach_service_name_(
          GetLocalActuationInstallId(CHECK_DEREF(profile).GetPath().DirName())),
      keychain_key_(
          GetLocalActuationProfileKey(CHECK_DEREF(profile).GetPath())) {
  CHECK(identity_manager_);
  CHECK(device_info_sync_service_);

  if (IsProfileDirectoryMarkedForDeletion(profile_->GetPath())) {
    // Chrome loaded this profile only to finish deleting it.
    DeleteEntry(ProfileRegistryDeleteReason::kProfileDeleted);
    StopObserving();
    return;
  }

  identity_manager_observation_.Observe(identity_manager_);
  if (auto* tracker = device_info_sync_service_->GetDeviceInfoTracker()) {
    device_info_tracker_observation_.Observe(tracker);
  }
  if (profile_manager) {
    profile_manager_observation_.Observe(profile_manager);
    profile_attributes_storage_observation_.Observe(
        &profile_manager->GetProfileAttributesStorage());
  } else {
    CHECK_IS_TEST();
  }
  if (PrefService* prefs = profile_->GetPrefs()) {
    pref_change_registrar_.Init(prefs);
    // Cloud policy can set this pref after sign-in, once user policies load.
    pref_change_registrar_.Add(
        prefs::kForceEphemeralProfiles,
        base::BindRepeating(&ProfileRegistryService::MaybeUpdateEntry,
                            base::Unretained(this),
                            /*from_device_info_change=*/false));
  }
  MaybeUpdateEntry(/*from_device_info_change=*/false);
}

ProfileRegistryService::~ProfileRegistryService() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
}

void ProfileRegistryService::Shutdown() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // Leave the Keychain entry in place so it remains readable while Chrome is
  // closed.
  StopObserving();
}

void ProfileRegistryService::StopObserving() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  weak_ptr_factory_.InvalidateWeakPtrs();
  local_device_info_ready_subscription_ = {};
  identity_manager_observation_.Reset();
  device_info_tracker_observation_.Reset();
  profile_manager_observation_.Reset();
  profile_attributes_storage_observation_.Reset();
  pref_change_registrar_.Reset();
  profile_ = nullptr;
  identity_manager_ = nullptr;
  device_info_sync_service_ = nullptr;
}

void ProfileRegistryService::OnPrimaryAccountChanged(
    const signin::PrimaryAccountChangeEvent& event_details) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  switch (event_details.GetEventTypeFor(signin::ConsentLevel::kSignin)) {
    case signin::PrimaryAccountChangeEvent::Type::kSet: {
      const GaiaId& prev_gaia =
          event_details.GetPreviousState().primary_account.gaia;
      const GaiaId& curr_gaia =
          event_details.GetCurrentState().primary_account.gaia;
      if (!prev_gaia.empty() && prev_gaia != curr_gaia) {
        if (auto* provider =
                device_info_sync_service_
                    ? device_info_sync_service_->GetLocalDeviceInfoProvider()
                    : nullptr;
            provider && provider->GetLocalDeviceInfo()) {
          retired_client_id_ = provider->GetLocalDeviceInfo()->guid();
        }
        DeleteEntry(ProfileRegistryDeleteReason::kAccountSwitched);
      }
      MaybeUpdateEntry(/*from_device_info_change=*/false);
      break;
    }
    case signin::PrimaryAccountChangeEvent::Type::kCleared:
      retired_client_id_.clear();
      DeleteEntry(ProfileRegistryDeleteReason::kSignOut);
      break;
    case signin::PrimaryAccountChangeEvent::Type::kNone:
      break;
  }
}

void ProfileRegistryService::OnDeviceInfoChange() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  MaybeUpdateEntry(/*from_device_info_change=*/true);
}

void ProfileRegistryService::OnProfileMarkedForPermanentDeletion(
    Profile* profile) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (profile_ && profile == profile_) {
    DeleteEntry(ProfileRegistryDeleteReason::kProfileDeleted);
    // Later events during profile teardown must not publish the entry again.
    StopObserving();
  }
}

void ProfileRegistryService::OnProfileManagerDestroying() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // The browser is shutting down. The `ProfileManager` owns the
  // `ProfileAttributesStorage`, and without it a later event could publish a
  // profile that is still omitted.
  StopObserving();
}

void ProfileRegistryService::OnProfileIsOmittedChanged(
    const base::FilePath& profile_path) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (profile_ && profile_path == profile_->GetPath()) {
    MaybeUpdateEntry(/*from_device_info_change=*/false);
  }
}

void ProfileRegistryService::FlushForTesting(base::OnceClosure done) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  keychain_task_runner_->PostTaskAndReply(FROM_HERE, base::DoNothing(),
                                          std::move(done));
}

void ProfileRegistryService::MaybeUpdateEntry(bool from_device_info_change) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!identity_manager_ || !device_info_sync_service_) {
    return;
  }
  // Check `IsOmitted()` and `kForceEphemeralProfiles` rather than
  // `IsEphemeral()`, which has no observer and is cleared after `IsOmitted()`
  // in `FinalizeNewProfileSetup()`. A profile is only omitted during creation
  // or deletion (handled above), so no item exists to delete here.
  if (IsProfileOmitted()) {
    // `OnProfileIsOmittedChanged()` runs this again once the profile is shown.
    return;
  }
  if (IsProfileForcedEphemeral()) {
    // Chrome deletes this profile at the next startup without loading it.
    if (may_have_keychain_entry_) {
      DeleteEntry(ProfileRegistryDeleteReason::kForcedEphemeral);
    }
    return;
  }

  const CoreAccountInfo account =
      identity_manager_->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin);
  if (account.gaia.empty()) {
    if (may_have_keychain_entry_) {
      DeleteEntry(ProfileRegistryDeleteReason::kSignOut);
    }
    return;
  }

  auto* local_provider =
      device_info_sync_service_->GetLocalDeviceInfoProvider();
  if (!local_provider) {
    return;
  }

  const syncer::DeviceInfo* local_info = local_provider->GetLocalDeviceInfo();
  if (!local_info || local_info->guid().empty() ||
      local_info->guid() == retired_client_id_) {
    // `last_serialized_entry_` alone misses an item from an earlier session
    // and one that a failed write left unchanged.
    if (!last_serialized_entry_.empty() ||
        (from_device_info_change && !local_info && may_have_keychain_entry_)) {
      DeleteEntry(ProfileRegistryDeleteReason::kLocalDeviceInfoCleared);
    }
    // `RegisterOnInitializedCallback()` requires `GetLocalDeviceInfo()` to be
    // null. If it still holds `retired_client_id_`, Sync clears it and calls
    // `OnDeviceInfoChange()`, which runs `MaybeUpdateEntry()` again.
    if (!local_info) {
      retired_client_id_.clear();
      if (!local_device_info_ready_subscription_) {
        local_device_info_ready_subscription_ =
            local_provider->RegisterOnInitializedCallback(base::BindRepeating(
                &ProfileRegistryService::OnLocalDeviceInfoInitialized,
                weak_ptr_factory_.GetWeakPtr()));
      }
    }
    return;
  }

  retired_client_id_.clear();
  local_device_info_ready_subscription_ = {};

  ChromeProfileRegistryEntry entry;
  entry.set_gaia_id(account.gaia.ToString());
  entry.set_profile_dir(profile_dir_);
  entry.set_bundle_id(bundle_id_);
  entry.set_mach_service_name(mach_service_name_);
  entry.set_client_id(local_info->guid());

  std::string serialized_entry = SerializeProfileRegistryEntryAsAny(entry);
  if (last_serialized_entry_ == serialized_entry) {
    return;
  }
  last_serialized_entry_ = serialized_entry;
  may_have_keychain_entry_ = true;

  keychain_task_runner_->PostTaskAndReplyWithResult(
      FROM_HERE,
      base::BindOnce(&WriteOnKeychainSequence, keychain_key_,
                     std::move(serialized_entry)),
      base::BindOnce(&ProfileRegistryService::OnEntryWritten,
                     weak_ptr_factory_.GetWeakPtr(), ++keychain_generation_));
}

bool ProfileRegistryService::IsProfileOmitted() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  ProfileAttributesStorage* storage =
      profile_attributes_storage_observation_.GetSource();
  if (!storage || !profile_) {
    return false;
  }
  const ProfileAttributesEntry* entry =
      storage->GetProfileAttributesWithPath(profile_->GetPath());
  return entry && entry->IsOmitted();
}

bool ProfileRegistryService::IsProfileForcedEphemeral() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  const PrefService* prefs = profile_ ? profile_->GetPrefs() : nullptr;
  return prefs && prefs->GetBoolean(prefs::kForceEphemeralProfiles);
}

void ProfileRegistryService::OnLocalDeviceInfoInitialized() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  local_device_info_ready_subscription_ = {};
  MaybeUpdateEntry(/*from_device_info_change=*/false);
}

void ProfileRegistryService::OnEntryWritten(uint64_t generation,
                                            bool succeeded) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // Ignore failures superseded by a newer write or delete.
  if (!succeeded && generation == keychain_generation_) {
    last_serialized_entry_.clear();
  }
}

void ProfileRegistryService::OnEntryDeleted(uint64_t generation,
                                            bool succeeded) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // Ignore failures superseded by a newer write or delete.
  if (!succeeded && generation == keychain_generation_) {
    may_have_keychain_entry_ = true;
  }
}

void ProfileRegistryService::DeleteEntry(ProfileRegistryDeleteReason reason) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  local_device_info_ready_subscription_ = {};
  last_serialized_entry_.clear();
  may_have_keychain_entry_ = false;
  keychain_task_runner_->PostTaskAndReplyWithResult(
      FROM_HERE,
      base::BindOnce(&DeleteOnKeychainSequence, keychain_key_, reason),
      base::BindOnce(&ProfileRegistryService::OnEntryDeleted,
                     weak_ptr_factory_.GetWeakPtr(), ++keychain_generation_));
}

}  // namespace browser_actuator
