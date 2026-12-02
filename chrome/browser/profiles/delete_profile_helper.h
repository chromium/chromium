// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_PROFILES_DELETE_PROFILE_HELPER_H_
#define CHROME_BROWSER_PROFILES_DELETE_PROFILE_HELPER_H_

#include <memory>

#include "base/functional/callback_forward.h"
#include "base/memory/raw_ref.h"
#include "chrome/browser/profiles/profile_metrics.h"

namespace base {
class FilePath;
}

class Profile;
class ProfileManager;
class ScopedProfileKeepAlive;

// This class offers helper functions for profile deletion. Note that
// `DeleteProfileHelper` does not delete actual C++ Profile objects; that is
// managed by `ScopedProfileKeepAlive` and `ProfileManager::RemoveProfile()`.
//
// The `DeleteProfileHelper` is responsible for:
// - Deleting the profile as a user-visible concept: removing it from
//   `ProfileAttributesStorage` and wiping the user data on disk.
// - Ensuring another profile is created or loaded before the last one is
//   deleted.
//
// Lifecycle of a profile deletion:
// 1. Scheduling: `MaybeScheduleProfileForDeletion()` adds the path to
//    `ProfilesToDelete()` map (stage: SCHEDULING).
// 2. Marking: Once browsers are closed, `MarkProfileDirectoryForDeletion()`
//    updates the stage to MARKED, appends the basename to the
//    `kProfilesDeleted` Local State pref, and marks the profile as ephemeral
//    in `ProfileAttributesStorage`.
// 3. Cleanup (by runtime state in `FinishDeletingProfile()`):
//    - Loaded (`Profile*` in memory): Runs `FinalizeProfileDeletion(profile)`
//      synchronously (Sync sign-out, browsing-data wipe, etc.).
//    - Mid-async-load: Attaches `FinalizeProfileDeletion` to `init_callbacks`
//      and marks `MARKED` so cleanup runs as soon as initialization finishes.
//    - Pending destruction (`profiles_pending_destruction_`): Queues behind
//      `ProfileDestroyer` via `CreateProfileAsync()` and marks `MARKED`; once
//      `~ProfileImpl()` closes DB files, replay sees `MARKED` and runs
//      `FinalizeProfileDeletion(nullptr)` without reloading the profile.
//    - Unloaded: Loaded from disk on desktop for polite cleanup; skipped on
//      Android (`CanDeleteWithoutLoading()`), running
//      `FinalizeProfileDeletion(nullptr)` immediately.
// 4. Orphaning: `storage.RemoveProfile()` removes the profile from the known
//    attributes. The directory is now "orphaned" on disk but still tracked in
//    the `kProfilesDeleted` preference.
// 5. Disk Deletion:
//    - On load failure (or on Android when loading an unloaded profile is
//      skipped): Nuked immediately.
//    - On load success: Nuked on the next startup to avoid file locks while the
//      Profile object is still alive in memory.
//
// Startup Fail-safes:
// To survive crashes, `PreProfileInit()` calls two methods:
// - `CleanUpEphemeralProfiles()`: Scans storage for profiles marked ephemeral.
//   This handles profiles where deletion was interrupted before they could be
//   removed from storage (step 4).
// - `CleanUpDeletedProfiles()`: Reconstructs absolute paths from
//   `kProfilesDeleted` and nukes them. This is the primary way directories are
//   cleaned up after a successful "polite" session, or if storage was
//   corrupted.
class DeleteProfileHelper {
 public:
  using ProfileLoadedCallback = base::OnceCallback<void(Profile*)>;

  explicit DeleteProfileHelper(ProfileManager& profile_manager);

  ~DeleteProfileHelper();

  DeleteProfileHelper(const DeleteProfileHelper&) = delete;
  DeleteProfileHelper& operator=(const DeleteProfileHelper&) = delete;

  // Schedules the profile at `profile_dir` to be deleted. Multiple profiles
  // must be enabled, and on Android `profile_dir` must not be the initial
  // ('Default') profile. Silently exits without invoking `callback` if the
  // profile is not registered in `ProfileAttributesStorage`, deletion is
  // already in progress, or deletion is cancelled via `OnBeforeUnload`.
  //
  // If the current last-used profile cannot remain active (e.g., it is the
  // profile being deleted, unloaded, or already marked for deletion), selects
  // or loads a fallback active profile (creating a new profile on desktop if
  // deleting the last profile, or falling back to the initial ('Default')
  // profile on Android when no other open window remains) and invokes
  // `callback` with it. Otherwise `callback` is not invoked. May trigger a
  // profile load to ensure polite cleanup of profile-specific data (e.g.,
  // Sync).
  void MaybeScheduleProfileForDeletion(
      const base::FilePath& profile_dir,
      ProfileLoadedCallback callback,
      ProfileMetrics::ProfileDelete deletion_source);

  // Schedules an ephemeral profile at `profile_dir` for deletion. No new
  // profiles are created.
  void ScheduleEphemeralProfileForDeletion(
      const base::FilePath& profile_dir,
      std::unique_ptr<ScopedProfileKeepAlive> keep_alive);

  // Fail-safe cleanup methods called on startup to remove directories left
  // behind by a crash. These only perform disk operations and do not load the
  // profiles.
  // `CleanUpEphemeralProfiles()` nukes profiles marked as ephemeral in the
  // `ProfileAttributesStorage`.
  // `CleanUpDeletedProfiles()` nukes directories listed in the
  // `kProfilesDeleted` preference.
  void CleanUpEphemeralProfiles();
  void CleanUpDeletedProfiles();

 private:
  // Holds per-deletion state threaded through the asynchronous deletion flow.
  struct DeletionContext;

  // Continues the scheduled profile deletion after closing all the profile's
  // browsers tabs. Creates a new profile if the profile to be deleted is the
  // last non-supervised profile.
  void EnsureActiveProfileExistsBeforeDeletion(DeletionContext context);

  // Returns whether `profile_dir` is an unloaded profile whose deletion can
  // skip loading a `Profile` instance into memory.
  bool CanDeleteWithoutLoading(const base::FilePath& profile_dir) const;

  // Schedules the profile at the given path to be deleted on shutdown,
  // and marks the new profile as active.
  void FinishDeletingProfile(
      const base::FilePath& profile_dir,
      const base::FilePath& new_active_profile_dir,
      std::unique_ptr<ScopedProfileKeepAlive> keep_alive);
  // Marks `profile_dir` for deletion, cleans up in-memory state if `profile`
  // is non-null (or nukes from disk immediately if null due to load failure or
  // skipping load on Android), and removes it from `ProfileAttributesStorage`.
  void FinalizeProfileDeletion(
      const base::FilePath& profile_dir,
      std::unique_ptr<ScopedProfileKeepAlive> keep_alive,
      Profile* profile);

  // If the `loaded_profile` has been loaded successfully and isn't already
  // scheduled for deletion, then finishes adding `context.profile_dir` to
  // the queue of profiles to be deleted, updates the `kProfileLastUsed`
  // preference based on `new_active_profile_path`, and invokes
  // `context.callback`.
  void OnNewActiveProfileInitialized(
      const base::FilePath& new_active_profile_path,
      DeletionContext context,
      Profile* loaded_profile);

  const raw_ref<ProfileManager>
      profile_manager_;  // Owns the `DeleteProfileHelper`.
};

#endif  // CHROME_BROWSER_PROFILES_DELETE_PROFILE_HELPER_H_
