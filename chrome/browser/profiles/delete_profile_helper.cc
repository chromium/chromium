// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/profiles/delete_profile_helper.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/check_is_test.h"
#include "base/check_op.h"
#include "base/debug/crash_logging.h"
#include "base/debug/dump_without_crashing.h"
#include "base/feature_list.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/json/values_util.h"
#include "base/logging.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/thread_pool.h"
#include "build/build_config.h"
#include "chrome/browser/browser_features.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/download/download_core_service.h"
#include "chrome/browser/download/download_core_service_factory.h"
#include "chrome/browser/profiles/keep_alive/profile_keep_alive_types.h"
#include "chrome/browser/profiles/keep_alive/scoped_profile_keep_alive.h"
#include "chrome/browser/profiles/nuke_profile_directory_utils.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_attributes_entry.h"
#include "chrome/browser/profiles/profile_attributes_storage.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/profiles/profiles_state.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface_iterator.h"
#include "chrome/browser/ui/browser_window/public/profile_browser_collection.h"
#include "chrome/common/pref_names.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/scoped_user_pref_update.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/primary_account_mutator.h"

#if BUILDFLAG(IS_ANDROID)
#include "chrome/common/chrome_constants.h"
#else
#include "chrome/browser/lifetime/application_lifetime_desktop.h"
#include "chrome/browser/web_applications/os_integration/web_app_shortcut.h"
#include "components/keep_alive_registry/keep_alive_types.h"
#include "components/keep_alive_registry/scoped_keep_alive.h"
#endif

namespace {

void RecordDeletedProfileStateIfNeeded(ProfileAttributesStorage& storage,
                                       ProfileAttributesEntry& entry) {
  // TODO(crbug.com/581791485): Revisit enabling `RecordDeletedProfileState()`
  // on Android once `Profile.DeleteProfileContext` window semantics are audited
  // for Android.
#if !BUILDFLAG(IS_ANDROID)
  storage.RecordDeletedProfileState(&entry);
#endif
}

void CloseBrowsersBeforeDeletion(Profile* profile,
                                 base::OnceClosure on_closed) {
#if BUILDFLAG(IS_ANDROID)
  // On Android, profile deletion is not cancellable by beforeunload handlers.
  // TODO(crbug.com/586893824): Invoke the Android API to permanently close open
  // windows and tabs for `profile` once implemented.
  std::move(on_closed).Run();
#else
  chrome::CloseAllBrowsersWithProfile(
      profile, /*skip_beforeunload=*/false,
      base::BindRepeating(
          [](base::OnceClosure& on_closed,
             const base::FilePath& /*profile_path*/) {
            // `CloseAllBrowsersWithProfile()` invokes `on_close_success` at
            // most once.
            CHECK(on_closed);
            std::move(on_closed).Run();
          },
          base::OwnedRef(std::move(on_closed))),
      base::BindRepeating(&CancelProfileDeletion));
#endif
}

void DeletePlatformShortcutsForProfile(const base::FilePath& profile_path) {
#if !BUILDFLAG(IS_ANDROID)
  web_app::internals::GetShortcutIOTaskRunner()->PostTask(
      FROM_HERE,
      base::BindOnce(&web_app::internals::DeleteAllShortcutsForProfile,
                     profile_path));
#endif
}

bool IsValidFallbackProfilePath(const base::FilePath& candidate_path,
                                const base::FilePath& profile_to_delete_dir) {
  return candidate_path != profile_to_delete_dir &&
         candidate_path != ProfileManager::GetGuestProfilePath() &&
         !IsProfileDirectoryMarkedForDeletion(candidate_path);
}

bool IsProtectedProfilePath(const base::FilePath& profile_path) {
#if BUILDFLAG(IS_ANDROID)
  // On Android, the initial ('Default') profile cannot be deleted.
  return profile_path.BaseName().value() == chrome::kInitialProfile;
#else
  return false;
#endif
}

base::FilePath FindFallbackProfilePath(
    ProfileManager& profile_manager,
    const base::FilePath& profile_to_delete_dir) {
#if BUILDFLAG(IS_ANDROID)
  // On Android, the initial ('Default') profile is never deleted. When no
  // other regular profile has an open window, always fall back to 'Default'
  // rather than cold-loading an idle secondary profile from storage.
  const base::FilePath default_profile_dir =
      profiles::GetDefaultProfileDir(profile_manager.user_data_dir());
  CHECK(IsValidFallbackProfilePath(default_profile_dir, profile_to_delete_dir));
  return default_profile_dir;
#else
  for (ProfileAttributesEntry* entry :
       profile_manager.GetProfileAttributesStorage()
           .GetAllProfilesAttributes()) {
    base::FilePath cur_path = entry->GetPath();
    // Make sure that this profile is not pending deletion.
    if (IsValidFallbackProfilePath(cur_path, profile_to_delete_dir)) {
      return cur_path;
    }
  }
  return base::FilePath();
#endif
}

// Called after a deleted profile was checked and cleaned up.
void ProfileCleanedUp(base::Value profile_path_value) {
  if (!g_browser_process || g_browser_process->IsShuttingDown()) {
    return;
  }
  PrefService* local_state = g_browser_process->local_state();
  {
    ScopedListPrefUpdate deleted_profiles(local_state, prefs::kProfilesDeleted);
    deleted_profiles->EraseValue(profile_path_value);
  }
  FlushLocalStateIfNeeded(local_state);
}

void PostNukeProfileFromDisk(const base::FilePath& profile_path) {
  base::ThreadPool::PostTask(
      FROM_HERE,
      {base::MayBlock(), base::TaskPriority::BEST_EFFORT,
       base::TaskShutdownBehavior::SKIP_ON_SHUTDOWN},
      base::BindOnce(
          &NukeProfileFromDisk, profile_path,
          base::BindOnce(&ProfileCleanedUp,
                         base::FilePathToValue(profile_path.BaseName()))));
}

// Helper function that deletes entries from the kProfilesLastActive pref list.
// It is called when every ephemeral profile is handled.
void RemoveFromLastActiveProfilesPrefList(const base::FilePath& path) {
  PrefService* local_state = g_browser_process->local_state();
  CHECK(local_state, base::NotFatalUntil::M162);
  ScopedListPrefUpdate update(local_state, prefs::kProfilesLastActive);
  base::ListValue& profile_list = update.Get();
  base::Value entry_value = base::Value(path.BaseName().AsUTF8Unsafe());
  profile_list.EraseValue(entry_value);
}

bool IsRegisteredAsEphemeral(ProfileAttributesStorage* storage,
                             const base::FilePath& profile_dir) {
  ProfileAttributesEntry* entry =
      storage->GetProfileAttributesWithPath(profile_dir);
  return entry && entry->IsEphemeral();
}

// Disables sync in order to prevent that browsing data deletions propagate
// across devices via sync.
void DisableSyncForProfileDeletion(Profile* profile) {
  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfileIfExists(profile);
  if (!identity_manager ||
      !identity_manager->HasPrimaryAccount(signin::ConsentLevel::kSignin)) {
    // Nothing to do as the user is signed out (hence sync is guaranteed to be
    // disabled).
    return;
  }

#if BUILDFLAG(IS_CHROMEOS)
  // On ChromeOS, profile deletion uses a different codepath but some
  // browser tests do exercise this code.
  CHECK_IS_TEST();
#else
  identity_manager->GetPrimaryAccountMutator()->ClearPrimaryAccount(
      signin_metrics::ProfileSignout::kSignoutDuringProfileDeletion);
#endif  // BUILDFLAG(IS_CHROMEOS)
}

}  // namespace

// Holds per-deletion state threaded through the asynchronous deletion flow.
struct DeleteProfileHelper::DeletionContext {
  DeletionContext(const base::FilePath& profile_dir,
                  ProfileLoadedCallback callback)
      : profile_dir(profile_dir),
#if !BUILDFLAG(IS_ANDROID)
        browser_keep_alive(std::make_unique<ScopedKeepAlive>(
            KeepAliveOrigin::PROFILE_MANAGER,
            KeepAliveRestartOption::DISABLED)),
#endif
        callback(std::move(callback)) {
  }
  DeletionContext(DeletionContext&&) = default;
  DeletionContext& operator=(DeletionContext&&) = default;
  ~DeletionContext() = default;

  void CheckValid() const {
#if !BUILDFLAG(IS_ANDROID)
    CHECK(browser_keep_alive, base::NotFatalUntil::M162);
#endif
  }

  base::FilePath profile_dir;
#if !BUILDFLAG(IS_ANDROID)
  // Prevents browser shutdown from starting while browser windows are closing
  // or a fallback profile is loading asynchronously. Declared before
  // `profile_keep_alive` so the process keep-alive outlives the profile
  // keep-alive on destruction.
  std::unique_ptr<ScopedKeepAlive> browser_keep_alive;
#endif
  // Avoids unloading the profile during the deletion process; null if the
  // profile is not loaded.
  std::unique_ptr<ScopedProfileKeepAlive> profile_keep_alive;
  ProfileLoadedCallback callback;
};

DeleteProfileHelper::DeleteProfileHelper(ProfileManager& profile_manager)
    : profile_manager_(profile_manager) {}

DeleteProfileHelper::~DeleteProfileHelper() = default;

void DeleteProfileHelper::MaybeScheduleProfileForDeletion(
    const base::FilePath& profile_dir,
    ProfileLoadedCallback callback,
    ProfileMetrics::ProfileDelete deletion_source) {
  CHECK(profiles::IsMultipleProfilesEnabled());
  CHECK(!IsProtectedProfilePath(profile_dir));

  // Only profiles known to `ProfileAttributesStorage` can be deleted. Without
  // an entry, `LoadProfileByPath()` would fail and the directory of a possibly
  // live profile (e.g. Guest or System) would be nuked before crashing in
  // `RemoveProfile()`.
  ProfileAttributesStorage& storage =
      profile_manager_->GetProfileAttributesStorage();
  ProfileAttributesEntry* entry =
      storage.GetProfileAttributesWithPath(profile_dir);
  if (!entry) {
    return;
  }

  if (!ScheduleProfileDirectoryForDeletion(profile_dir)) {
    return;
  }

  RecordDeletedProfileStateIfNeeded(storage, *entry);
  ProfileMetrics::LogProfileDeleteUser(deletion_source);

  CHECK(!IsProfileDirectoryMarkedForDeletion(profile_dir),
        base::NotFatalUntil::M162);

  // When this is called all browser windows may be about to be destroyed
  // (but still exist in BrowserList), which means shutdown may be about to
  // start. `context.browser_keep_alive` ensures shutdown doesn't start.
  DeletionContext context(profile_dir, std::move(callback));
  Profile* profile = profile_manager_->GetProfileByPath(profile_dir);
  if (profile) {
    // Cancel all in-progress downloads before deleting the profile to prevent a
    // "Do you want to exit Google Chrome and cancel the downloads?" prompt
    // (crbug.com/40348586).
    if (DownloadCoreService* service =
            DownloadCoreServiceFactory::GetForBrowserContext(profile)) {
      service->CancelDownloads(
          DownloadCoreService::CancelDownloadsTrigger::kProfileDeletion);
      CHECK_EQ(0, service->BlockingShutdownCount(), base::NotFatalUntil::M162);
    }

    // Take a `ScopedProfileKeepAlive` for the deletion process to avoid the
    // profile from being randomly unloaded.
    context.profile_keep_alive = std::make_unique<ScopedProfileKeepAlive>(
        profile, ProfileKeepAliveOrigin::kProfileDeletionProcess);

    // Close all browser windows before deleting the profile. If the user
    // cancels the closing of any tab in an OnBeforeUnload event, profile
    // deletion is also cancelled. (crbug.com/40332478)
    CloseBrowsersBeforeDeletion(
        profile,
        base::BindOnce(
            &DeleteProfileHelper::EnsureActiveProfileExistsBeforeDeletion,
            base::Unretained(this), std::move(context)));
    return;
  }

  EnsureActiveProfileExistsBeforeDeletion(std::move(context));
}

void DeleteProfileHelper::ScheduleEphemeralProfileForDeletion(
    const base::FilePath& profile_dir,
    std::unique_ptr<ScopedProfileKeepAlive> keep_alive) {
  CHECK(IsRegisteredAsEphemeral(
            &profile_manager_->GetProfileAttributesStorage(), profile_dir),
        base::NotFatalUntil::M162);
  auto* browser_collection = ProfileBrowserCollection::GetForProfile(
      profile_manager_->GetProfileByPath(profile_dir));
  CHECK_EQ(0u, browser_collection ? browser_collection->GetSize() : 0u,
           base::NotFatalUntil::M162);
  std::optional<base::FilePath> new_active_profile_dir =
      profile_manager_->FindLastActiveProfile(base::BindRepeating(
          [](const base::FilePath& profile_dir, ProfileAttributesEntry* entry) {
            return entry->GetPath() != profile_dir;
          },
          profile_dir));
  if (!new_active_profile_dir.has_value())
    new_active_profile_dir =
        profile_manager_->GenerateNextProfileDirectoryPath();
  CHECK(!new_active_profile_dir->empty(), base::NotFatalUntil::M162);
  RemoveFromLastActiveProfilesPrefList(profile_dir);

  FinishDeletingProfile(profile_dir, new_active_profile_dir.value(),
                        std::move(keep_alive));
}

void DeleteProfileHelper::CleanUpEphemeralProfiles() {
  base::FilePath last_used_profile_base_name =
      profile_manager_->GetLastUsedProfileBaseName();
  bool last_active_profile_deleted = false;
  std::vector<base::FilePath> profiles_to_delete;
  ProfileAttributesStorage& storage =
      profile_manager_->GetProfileAttributesStorage();
  std::vector<ProfileAttributesEntry*> entries =
      storage.GetAllProfilesAttributes();
  for (ProfileAttributesEntry* entry : entries) {
    base::FilePath profile_path = entry->GetPath();
    if (!entry->IsEphemeral() || IsProtectedProfilePath(profile_path)) {
      continue;
    }
    profiles_to_delete.push_back(profile_path);
    RemoveFromLastActiveProfilesPrefList(profile_path);
    if (profile_path.BaseName() == last_used_profile_base_name) {
      last_active_profile_deleted = true;
    }
  }

  // If the last active profile was ephemeral or all profiles are deleted due to
  // ephemeral, set a new one.
  if (last_active_profile_deleted ||
      (entries.size() == profiles_to_delete.size() &&
       !profiles_to_delete.empty())) {
#if BUILDFLAG(IS_ANDROID)
    // On Android, the initial ('Default') profile is never deleted and
    // `StartupData` already fell back to it before `PreProfileInit()`. Always
    // rewrite `prefs::kProfileLastUsed` to 'Default' (matching
    // `FindFallbackProfilePath()`) rather than picking an arbitrary secondary
    // profile or generating a new directory.
    profiles::SetLastUsedProfile(
        base::FilePath::FromASCII(chrome::kInitialProfile));
#else
    auto it =
        std::ranges::find_if_not(entries, &ProfileAttributesEntry::IsEphemeral);
    base::FilePath new_profile_path =
        it != entries.end()
            ? (*it)->GetPath()
            : profile_manager_->GenerateNextProfileDirectoryPath();
    profiles::SetLastUsedProfile(new_profile_path.BaseName());
#endif
  }

  for (const base::FilePath& profile_path : profiles_to_delete) {
    CHECK(!profile_manager_->GetProfileByPath(profile_path),
          base::NotFatalUntil::M162);
    PostNukeProfileFromDisk(profile_path);
    DeletePlatformShortcutsForProfile(profile_path);
    storage.RemoveProfile(profile_path);
  }
}

void DeleteProfileHelper::CleanUpDeletedProfiles() {
  PrefService* local_state = g_browser_process->local_state();
  CHECK(local_state, base::NotFatalUntil::M162);

  // Clone the list because calling `ProfileCleanedUp()` inside the loop will
  // modify the preference, which would invalidate an iterator over the
  // preference's internal list.
  base::ListValue deleted_profiles =
      local_state->GetList(prefs::kProfilesDeleted).Clone();

  for (base::Value& value : deleted_profiles) {
    std::optional<base::FilePath> profile_path = base::ValueToFilePath(value);
    bool is_valid_path = false;
    if (profile_path && !profile_path->IsAbsolute()) {
      profile_path = profile_manager_->user_data_dir().Append(*profile_path);
      // Although it should never happen, make sure this is a valid path in the
      // user_data_dir, so we don't accidentally delete something else.
      is_valid_path = profile_manager_->IsAllowedProfilePath(*profile_path);
    }

    if (is_valid_path) {
      CHECK(!profile_manager_->GetProfileByPath(*profile_path),
            base::NotFatalUntil::M162);
      PostNukeProfileFromDisk(*profile_path);
    } else {
      LOG(ERROR) << "Found invalid profile path in deleted_profiles: "
                 << (profile_path ? profile_path->AsUTF8Unsafe() : "unknown");
      ProfileCleanedUp(std::move(value));

      SCOPED_CRASH_KEY_STRING256(
          "DeleteProfileHelper", "profile_path",
          profile_path ? profile_path->AsUTF8Unsafe() : "unknown");
      SCOPED_CRASH_KEY_STRING256(
          "DeleteProfileHelper", "user_data_dir",
          profile_manager_->user_data_dir().AsUTF8Unsafe());
      SCOPED_CRASH_KEY_BOOL(
          "DeleteProfileHelper", "allowed_path",
          profile_path &&
              profile_manager_->IsAllowedProfilePath(*profile_path));
      base::debug::DumpWithoutCrashing();
    }
  }
}

void DeleteProfileHelper::EnsureActiveProfileExistsBeforeDeletion(
    DeletionContext context) {
  context.CheckValid();
  // In case we delete non-active profile and current profile is valid, proceed.
  const base::FilePath last_used_profile_path =
      profile_manager_->GetLastUsedProfileDir();
  Profile* last_used_profile =
      profile_manager_->GetProfileByPath(last_used_profile_path);
  if (last_used_profile &&
      IsValidFallbackProfilePath(last_used_profile_path, context.profile_dir)) {
    FinishDeletingProfile(context.profile_dir, last_used_profile_path,
                          std::move(context.profile_keep_alive));
    return;
  }

  // Search for an active browser and use its profile as active if possible.
  bool found = false;
  ForEachCurrentBrowserWindowInterfaceOrderedByActivation(
      [this, &context, &found](BrowserWindowInterface* browser) {
        Profile* const profile = browser->GetProfile();
        const base::FilePath cur_path = profile->GetPath();
        if (IsValidFallbackProfilePath(cur_path, context.profile_dir)) {
          OnNewActiveProfileInitialized(cur_path, std::move(context), profile);
          found = true;
        }
        return !found;
      });
  if (found) {
    return;
  }

  // There no valid browsers to fallback, search for any existing valid profile.
  base::FilePath fallback_profile_path =
      FindFallbackProfilePath(*profile_manager_, context.profile_dir);

  // If we're deleting the last profile, then create a new profile in its place.
  // Load existing profile otherwise.
  if (fallback_profile_path.empty()) {
    fallback_profile_path =
        profile_manager_->GenerateNextProfileDirectoryPath();
    // A new profile about to be created.
    ProfileMetrics::LogProfileAddNewProfile(
        ProfileMetrics::ProfileAdd::kLastDeletedProfile);
  }

  // Create and/or load fallback profile.
  profile_manager_->CreateProfileAsync(
      fallback_profile_path,
      base::BindOnce(&DeleteProfileHelper::OnNewActiveProfileInitialized,
                     base::Unretained(this), fallback_profile_path,
                     std::move(context)));
}

bool DeleteProfileHelper::CanDeleteWithoutLoading(
    const base::FilePath& profile_dir) const {
#if BUILDFLAG(IS_ANDROID)
  // On Android, skip loading an unloaded profile into memory:
  // - Sync sign-out is only needed when `Profile::Wipe()` runs on a loaded
  //   profile (to keep local deletions from syncing to the server), and OS
  //   device accounts are preserved on profile deletion.
  // - Per-profile data (cookies, history, storage, `Preferences`, partitioned
  //   cache) lives under `profile_dir` (or its cache subdir) and is removed by
  //   `NukeProfileFromDisk()`, with no desktop shortcuts/app shims to remove;
  //   out-of-directory Java state is cleaned up by profile identifier without
  //   needing a `Profile*`.
  // - Loading the profile would open its databases and defer disk deletion to
  //   the next startup, whereas an unloaded profile holds no file locks and
  //   can be nuked immediately. Profiles that are mid-async-load or pending
  //   destruction may still have open files and are not treated as unloaded.
  return !profile_manager_->HasProfileInstanceOrPendingDestruction(profile_dir);
#else
  return false;
#endif
}

void DeleteProfileHelper::FinishDeletingProfile(
    const base::FilePath& profile_dir,
    const base::FilePath& new_active_profile_dir,
    std::unique_ptr<ScopedProfileKeepAlive> keep_alive) {
  // Update the last used profile pref before closing browser windows. This
  // way the correct last used profile is set for any notification observers.
  profiles::SetLastUsedProfile(new_active_profile_dir.BaseName());

  if (CanDeleteWithoutLoading(profile_dir)) {
    MarkProfileDirectoryForDeletion(profile_dir);
    FinalizeProfileDeletion(profile_dir, std::move(keep_alive),
                            /*profile=*/nullptr);
    return;
  }

  // `LoadProfileByPath()` must precede `MarkProfileDirectoryForDeletion()`
  // because `CanCreateProfileAtPath()` rejects already-marked paths (for an
  // already-loaded profile, `FinalizeProfileDeletion()` runs synchronously
  // inside `LoadProfileByPath()` and marks the directory there).
  // Subtle case: if `profile_dir` is in `profiles_pending_destruction_` (e.g.
  // window-close unload in flight), `CreateProfileAsync()` queues the request
  // until `ProfileDestroyer` closes all DBs; when replayed, it sees the path
  // is now marked and runs `FinalizeProfileDeletion(nullptr)` to nuke from
  // disk without reloading the profile.
  profile_manager_->LoadProfileByPath(
      profile_dir, false,
      base::BindOnce(&DeleteProfileHelper::FinalizeProfileDeletion,
                     base::Unretained(this), profile_dir,
                     std::move(keep_alive)));
  if (!IsProfileDirectoryMarkedForDeletion(profile_dir)) {
    // Prevents CreateProfileAsync from re-creating the profile.
    MarkProfileDirectoryForDeletion(profile_dir);
  }
}

void DeleteProfileHelper::FinalizeProfileDeletion(
    const base::FilePath& profile_dir,
    std::unique_ptr<ScopedProfileKeepAlive> keep_alive,
    Profile* profile) {
  ProfileAttributesStorage& storage =
      profile_manager_->GetProfileAttributesStorage();

  if (!IsProfileDirectoryMarkedForDeletion(profile_dir)) {
    // Ensure RemoveProfile() knows to nuke the profile directory after it's
    // done.
    MarkProfileDirectoryForDeletion(profile_dir);
  }

  if (profile) {
    // TODO(estade): Migrate additional code in this block to observe
    // ProfileManager instead of handling shutdown here.
    profile_manager_->NotifyOnProfileMarkedForPermanentDeletion(profile);

    // Sign out from doomed profile to avoid that RemoveBrowsingDataForProfile()
    // would result in deletions being propagated to the server (and other
    // devices) via sync.
    DisableSyncForProfileDeletion(profile);

    // The Profile Data doesn't get wiped until Chrome closes. Since we promised
    // that the user's data would be removed, do so immediately.
    //
    // With DestroyProfileOnBrowserClose, this adds a KeepAlive. So the Profile*
    // only gets deleted *after* browsing data is removed. This also clears some
    // keepalives in the process, e.g. due to background extensions getting
    // uninstalled.
    profiles::RemoveBrowsingDataForProfile(profile_dir);

    // Clean-up pref data that won't be cleaned up by deleting the profile dir.
    profile->GetPrefs()->OnStoreDeletionFromDisk();
  } else {
    // We failed to load the profile (or skipped loading an unloaded profile),
    // so it is safe to delete its directory from disk immediately.
    PostNukeProfileFromDisk(profile_dir);
  }

  // TODO(crbug.com/581791485): On Android, also delete per-profile state stored
  // outside `profile_dir` (multi-instance metadata, `app_tabs/`, tab
  // thumbnails, per-profile SharedPreferences, and notifications) once the API
  // is available.
  storage.RemoveProfile(profile_dir);
  FlushLocalStateIfNeeded(g_browser_process->local_state());

  if (profile &&
      base::FeatureList::IsEnabled(features::kDestroyProfileOnBrowserClose)) {
    // Allow the Profile* to be deleted, even if it had no browser windows.
    profile_manager_->ClearFirstBrowserWindowKeepAlive(profile);
  }
}

void DeleteProfileHelper::OnNewActiveProfileInitialized(
    const base::FilePath& new_active_profile_path,
    DeletionContext context,
    Profile* loaded_profile) {
  context.CheckValid();
  // TODO(crbug.com/576495582): CHECK-exclusion: Convert to a CHECK once we are
  // confident it won't be triggered.
  DCHECK(loaded_profile);
  if (IsProfileDirectoryMarkedForDeletion(new_active_profile_path)) {
    // If the profile we tried to load as the next active profile has been
    // deleted, then retry deleting this profile to redo the logic to load
    // the next available profile.
    EnsureActiveProfileExistsBeforeDeletion(std::move(context));
    return;
  }

  FinishDeletingProfile(context.profile_dir, new_active_profile_path,
                        std::move(context.profile_keep_alive));
  std::move(context.callback).Run(loaded_profile);
}
