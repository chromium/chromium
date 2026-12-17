// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/profiles/profile_manager_android.h"

#include <string>
#include <utility>
#include <vector>

#include "base/android/callback_android.h"
#include "base/android/jni_string.h"
#include "base/files/file_path.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/profiles/delete_profile_helper.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_attributes_entry.h"
#include "chrome/browser/profiles/profile_attributes_storage.h"
#include "chrome/browser/profiles/profile_avatar_icon_util.h"
#include "chrome/browser/profiles/profile_destroyer.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/profiles/profile_metrics.h"
#include "chrome/browser/profiles/profiles_state.h"
#include "chrome/common/chrome_constants.h"
#include "chrome/common/pref_names.h"
#include "components/prefs/pref_service.h"
#include "content/public/browser/browser_thread.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/browser/profiles/android/jni_headers/ProfileManager_jni.h"

using jni_zero::ScopedJavaLocalRef;

ProfileManagerAndroid::ProfileManagerAndroid(ProfileManager* manager) {
  profile_manager_observation_.Observe(manager);
}

ProfileManagerAndroid::~ProfileManagerAndroid() = default;

void ProfileManagerAndroid::OnProfileAdded(Profile* profile) {
  // profiles::SetLastUsedProfile() can run before a new profile (e.g. from
  // --profile-directory) is in ProfileAttributesStorage, writing the initial
  // profile to SharedPreferences instead. Re-sync here after
  // AddProfileToStorage() has run if this profile matches kProfileLastUsed.
  PrefService* local_state = g_browser_process->local_state();
  if (profiles::IsMultipleProfilesEnabled() &&
      local_state->GetFilePath(prefs::kProfileLastUsed) ==
          profile->GetBaseName()) {
    profiles::WriteLastUsedProfileBaseName(
        profiles::GetLastUsedProfileBaseNameForStartup(*local_state));
  }
  Java_ProfileManager_onProfileAdded(jni_zero::AttachCurrentThread(),
                                     profile->GetJavaObject());
}

void ProfileManagerAndroid::OnProfileMarkedForPermanentDeletion(
    Profile* profile) {}

// static
static ScopedJavaLocalRef<jobject> JNI_ProfileManager_GetLastUsedRegularProfile(
    JNIEnv* env) {
  Profile* profile = ProfileManager::GetLastUsedProfile();
  if (!profile) {
    NOTREACHED() << "Profile not found.";
  }
  return profile->GetJavaObject();
}

// static
static std::vector<Profile*> JNI_ProfileManager_GetLoadedProfiles(JNIEnv* env) {
  return g_browser_process->profile_manager()->GetLoadedProfiles();
}

static Profile* JNI_ProfileManager_GetProfileByPath(const std::string& path) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  ProfileManager* profile_manager =
      g_browser_process ? g_browser_process->profile_manager() : nullptr;
  return profile_manager
             ? profile_manager->GetProfileByPath(base::FilePath(path))
             : nullptr;
}

static Profile* JNI_ProfileManager_GetDefaultProfile() {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  ProfileManager* profile_manager =
      g_browser_process ? g_browser_process->profile_manager() : nullptr;
  return profile_manager
             ? profile_manager->GetProfileByPath(profiles::GetDefaultProfileDir(
                   profile_manager->user_data_dir()))
             : nullptr;
}

static void JNI_ProfileManager_LoadDefaultProfile(
    base::OnceCallback<void(Profile*)> initialized_callback) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  ProfileManager* profile_manager =
      g_browser_process ? g_browser_process->profile_manager() : nullptr;
  if (!profile_manager) {
    std::move(initialized_callback).Run(nullptr);
    return;
  }
  profile_manager->LoadProfileByPath(
      profiles::GetDefaultProfileDir(profile_manager->user_data_dir()),
      /*incognito=*/false, std::move(initialized_callback));
}

// static
static void JNI_ProfileManager_CreateMultiProfileAsync(
    JNIEnv* env,
    const std::u16string& name,
    base::OnceCallback<void(Profile*)> initialized_callback) {
  ProfileManager::CreateMultiProfileAsync(
      name, profiles::GetPlaceholderAvatarIndex(), /* is_hidden= */ false,
      std::move(initialized_callback));
}

// static
static void JNI_ProfileManager_OnProfileActivated(JNIEnv* env,
                                                  Profile* profile) {
  if (!profile) {
    return;
  }
  g_browser_process->profile_manager()->SetProfileAsLastUsed(profile);
}

// static
static void JNI_ProfileManager_DestroyWhenAppropriate(JNIEnv* env,
                                                      Profile* profile) {
  CHECK(profile) << "Attempting to destroy a null profile.";
  CHECK(profile->IsOffTheRecord())
      << "Only OTR profiles can be destroyed from Java as regular profiles are "
         "owned by the C++ ProfileManager.";
  // Don't delete the Profile directly because the corresponding
  // RenderViewHost might not be deleted yet.
  ProfileDestroyer::DestroyOTRProfileWhenAppropriate(profile);
}

// static
static bool JNI_ProfileManager_DeleteSecondaryProfilesForTesting(JNIEnv* env) {
  if (!profiles::IsMultipleProfilesEnabled() || !g_browser_process ||
      !g_browser_process->profile_manager()) {
    return true;
  }
  ProfileManager* profile_manager = g_browser_process->profile_manager();
  auto get_secondary_paths = [&]() {
    std::vector<base::FilePath> paths;
    for (const ProfileAttributesEntry* entry :
         profile_manager->GetProfileAttributesStorage()
             .GetAllProfilesAttributes()) {
      if (entry->GetPath().BaseName().value() != chrome::kInitialProfile) {
        paths.push_back(entry->GetPath());
      }
    }
    return paths;
  };
  std::vector<base::FilePath> paths_to_delete = get_secondary_paths();
  if (paths_to_delete.empty()) {
    return true;
  }
  for (const base::FilePath& path : paths_to_delete) {
    profile_manager->GetDeleteProfileHelper().MaybeScheduleProfileForDeletion(
        path, base::DoNothing(), ProfileMetrics::DELETE_PROFILE_SETTINGS);
  }
  return get_secondary_paths().empty();
}

DEFINE_JNI(ProfileManager)
