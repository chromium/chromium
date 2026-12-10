// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/browser_actuator/profile_registry/profile_registry_sweeper.h"

#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/apple/foundation_util.h"
#include "base/check.h"
#include "base/containers/map_util.h"
#include "base/feature_list.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/memory/scoped_refptr.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/task_traits.h"
#include "chrome/browser/browser_actuator/local_actuation/local_actuation_names.h"
#include "chrome/browser/browser_actuator/local_actuation/local_actuation_service_name.h"
#include "chrome/browser/browser_actuator/profile_registry/profile_registry_keychain_store_mac.h"
#include "chrome/browser/browser_actuator/profile_registry/profile_registry_metrics.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/profiles/profile_attributes_entry.h"
#include "chrome/browser/profiles/profile_attributes_storage.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/common/chrome_paths_internal.h"
#include "components/browser_actuator/public/features.h"
#include "components/browser_actuator/public/profile_registry/profile_registry_entry_serializer.h"
#include "components/browser_actuator/public/profile_registry/proto/chrome_profile_registry_entry.pb.h"
#include "content/public/browser/browser_task_traits.h"
#include "content/public/browser/browser_thread.h"
#include "crypto/apple/keychain_util.h"
#include "google_apis/gaia/gaia_id.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_map.h"

namespace browser_actuator {

namespace {

struct ProfileSnapshot {
  std::string profile_dir;
  std::string gaia_id;
  bool is_ephemeral = false;
};

// Returns why `entry` is stale relative to `snapshot`, or `std::nullopt` if
// it should be kept. `snapshot` may be null when no matching profile exists.
std::optional<ProfileRegistryDeleteReason> ClassifyStaleEntry(
    const ChromeProfileRegistryEntry& entry,
    const ProfileSnapshot* snapshot) {
  if (!snapshot) {
    return ProfileRegistryDeleteReason::kSweepOrphan;
  }
  if (snapshot->is_ephemeral) {
    return ProfileRegistryDeleteReason::kSweepEphemeral;
  }
  if (snapshot->gaia_id.empty()) {
    return ProfileRegistryDeleteReason::kSweepSignedOut;
  }
  if (snapshot->profile_dir != entry.profile_dir() ||
      snapshot->gaia_id != entry.gaia_id() || entry.client_id().empty()) {
    return ProfileRegistryDeleteReason::kSweepEntryMismatch;
  }
  return std::nullopt;
}

void SweepOnKeychainSequence(
    const std::string& bundle_id,
    const std::string& install_id,
    const absl::flat_hash_map<std::string, ProfileSnapshot>& snapshots_by_key) {
  std::optional<std::vector<ProfileRegistryKeychainItem>> items =
      ReadAllProfileRegistryEntriesFromKeychain();
  if (!items) {
    return;
  }
  int removed_count = 0;
  for (const ProfileRegistryKeychainItem& item : *items) {
    if (item.key.empty()) {
      continue;
    }
    std::optional<ChromeProfileRegistryEntry> entry =
        ParseProfileRegistryEntryFromAny(item.entry_bytes);
    if (!entry) {
      // A newer Chrome may have written an item that this version cannot
      // parse.
      continue;
    }
    // Other channels and user data directories own their items.
    // `mach_service_name` holds the install ID.
    if (entry->bundle_id() != bundle_id ||
        entry->mach_service_name() != install_id) {
      continue;
    }
    std::optional<ProfileRegistryDeleteReason> delete_reason =
        ClassifyStaleEntry(*entry,
                           base::FindOrNull(snapshots_by_key, item.key));
    if (!delete_reason) {
      continue;
    }
    if (DeleteProfileRegistryEntryFromKeychain(item.key) ==
        ProfileRegistryKeychainDeleteResult::kDeleted) {
      RecordProfileRegistryDeleteReason(*delete_reason);
      ++removed_count;
    }
  }
  RecordProfileRegistrySweepRemovedCount(removed_count);
}

void ScheduleSweep(const ProfileAttributesStorage& storage,
                   const base::FilePath& user_data_dir,
                   base::OnceClosure done) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  const base::FilePath install_dir = user_data_dir.StripTrailingSeparators();
  std::string bundle_id(base::apple::BaseBundleID());
  std::string install_id = GetLocalActuationInstallId(bundle_id, install_dir);

  absl::flat_hash_map<std::string, ProfileSnapshot> snapshots_by_key;
  for (const ProfileAttributesEntry* attr_entry :
       storage.GetAllProfilesAttributes()) {
    if (!attr_entry) {
      continue;
    }
    const base::FilePath& profile_path = attr_entry->GetPath();
    if (profile_path.DirName() != install_dir) {
      // A malformed profile key in Local State. Its key would not carry this
      // install's ID.
      continue;
    }
    snapshots_by_key.emplace(
        GetLocalActuationProfileKey(bundle_id, profile_path),
        ProfileSnapshot{profile_path.BaseName().value(),
                        attr_entry->GetGAIAId().ToString(),
                        attr_entry->IsEphemeral()});
  }

  base::OnceClosure sweep_task =
      base::BindOnce(&SweepOnKeychainSequence, std::move(bundle_id),
                     std::move(install_id), std::move(snapshots_by_key));
  scoped_refptr<base::SequencedTaskRunner> runner =
      GetProfileRegistryKeychainTaskRunner();
  if (done) {
    runner->PostTaskAndReply(FROM_HERE, std::move(sweep_task), std::move(done));
  } else {
    runner->PostTask(FROM_HERE, std::move(sweep_task));
  }
}

void SweepAfterStartupDelay() {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  // Null once browser shutdown has destroyed the `ProfileManager`.
  ProfileManager* profile_manager =
      g_browser_process ? g_browser_process->profile_manager() : nullptr;
  if (!profile_manager ||
      !crypto::apple::ExecutableHasKeychainAccessGroupEntitlement(
          kLocalActuationKeychainAccessGroup)) {
    return;
  }
  ScheduleSweep(profile_manager->GetProfileAttributesStorage(),
                profile_manager->user_data_dir(), base::OnceClosure());
}

}  // namespace

void MaybeSweepProfileRegistryOnStartup() {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  if (!base::FeatureList::IsEnabled(kBrowserActuatorProfileRegistry) ||
      !chrome::IsUsingDefaultDataDirectory().value_or(false)) {
    return;
  }
  content::GetUIThreadTaskRunner({base::TaskPriority::BEST_EFFORT})
      ->PostDelayedTask(FROM_HERE, base::BindOnce(&SweepAfterStartupDelay),
                        kProfileRegistryStartupSweepDelay);
}

void SweepProfileRegistryForTesting(const ProfileAttributesStorage& storage,
                                    const base::FilePath& user_data_dir,
                                    base::OnceClosure done) {
  CHECK(done);
  ScheduleSweep(storage, user_data_dir, std::move(done));
}

}  // namespace browser_actuator
