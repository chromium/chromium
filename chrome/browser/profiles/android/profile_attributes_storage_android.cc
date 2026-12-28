// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/profiles/android/profile_attributes_storage_android.h"

#include <optional>
#include <string>
#include <vector>

#include "base/android/jni_string.h"
#include "base/files/file_path.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/profiles/android/profile_resolver.h"
#include "chrome/browser/profiles/profile_attributes_entry.h"
#include "chrome/browser/profiles/profile_attributes_storage.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "content/public/browser/browser_thread.h"
#include "google_apis/gaia/gaia_id.h"
#include "third_party/jni_zero/default_conversions.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/gfx/android/java_bitmap.h"
#include "ui/gfx/image/image.h"

// Must come after all headers that specialize `FromJniType()` / `ToJniType()`.
#include "chrome/browser/profiles/android/jni_headers/ProfileAttributesEntry_jni.h"
#include "chrome/browser/profiles/android/jni_headers/ProfileAttributesStorage_jni.h"

namespace {

ProfileAttributesStorage* GetStorage() {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  ProfileManager* profile_manager = g_browser_process->profile_manager();
  return profile_manager ? &profile_manager->GetProfileAttributesStorage()
                         : nullptr;
}

ProfileAttributesEntry* GetEntry(const std::string& profile_path) {
  ProfileAttributesStorage* storage = GetStorage();
  return storage ? storage->GetProfileAttributesWithPath(
                       base::FilePath(profile_path))
                 : nullptr;
}

}  // namespace

ProfileAttributesStorageAndroid::ProfileAttributesStorageAndroid(
    ProfileAttributesStorage& storage) {
  java_object_.Reset(
      ProfileAttributesStorageJni::create(jni_zero::AttachCurrentThread()));
  storage_observation_.Observe(&storage);
}

ProfileAttributesStorageAndroid::~ProfileAttributesStorageAndroid() {
  java_object_->destroy(jni_zero::AttachCurrentThread());
}

void ProfileAttributesStorageAndroid::OnProfileAdded(
    const base::FilePath& profile_path) {
  java_object_->onProfileAdded(jni_zero::AttachCurrentThread(),
                               profile_path.value());
}

void ProfileAttributesStorageAndroid::OnProfileWasRemoved(
    const base::FilePath& profile_path,
    const std::u16string& profile_name) {
  java_object_->onProfileWasRemoved(jni_zero::AttachCurrentThread(),
                                    profile_path.value());
}

void ProfileAttributesStorageAndroid::OnProfileAuthInfoChanged(
    const base::FilePath& profile_path) {
  java_object_->onProfileAuthInfoChanged(jni_zero::AttachCurrentThread(),
                                         profile_path.value());
}

void ProfileAttributesStorageAndroid::OnProfileNameChanged(
    const base::FilePath& profile_path,
    const std::u16string& old_profile_name) {
  java_object_->onProfileNameChanged(jni_zero::AttachCurrentThread(),
                                     profile_path.value());
}

void ProfileAttributesStorageAndroid::OnProfileAvatarChanged(
    const base::FilePath& profile_path) {
  java_object_->onProfileAvatarChanged(jni_zero::AttachCurrentThread(),
                                       profile_path.value());
}

void ProfileAttributesStorageAndroid::OnProfileHighResAvatarLoaded(
    const base::FilePath& profile_path) {
  java_object_->onProfileAvatarChanged(jni_zero::AttachCurrentThread(),
                                       profile_path.value());
}

void ProfileAttributesStorageAndroid::OnProfileIsOmittedChanged(
    const base::FilePath& profile_path) {
  java_object_->onProfileIsOmittedChanged(jni_zero::AttachCurrentThread(),
                                          profile_path.value());
}

static std::vector<jni_zero::ScopedJavaLocalRef<JProfileAttributesEntry>>
JNI_ProfileAttributesStorage_GetAllProfilesAttributes(JNIEnv* env) {
  std::vector<jni_zero::ScopedJavaLocalRef<JProfileAttributesEntry>> entries;
  ProfileAttributesStorage* storage = GetStorage();
  if (!storage) {
    return entries;
  }
  for (const ProfileAttributesEntry* entry :
       storage->GetAllProfilesAttributes()) {
    entries.push_back(
        ProfileAttributesEntryJni::New(env, entry->GetPath().value()));
  }
  return entries;
}

static std::u16string JNI_ProfileAttributesStorage_ChooseNameForNewProfile() {
  ProfileAttributesStorage* storage = GetStorage();
  if (!storage) {
    return std::u16string();
  }
  return storage->ChooseNameForNewProfile();
}

static std::optional<std::string> JNI_ProfileAttributesEntry_GetBaseName(
    const std::string& profile_path) {
  ProfileAttributesEntry* entry = GetEntry(profile_path);
  if (!entry) {
    return std::nullopt;
  }
  return entry->GetPath().BaseName().value();
}

static std::vector<uint8_t> JNI_ProfileAttributesEntry_GetProfileTokenBytes(
    const std::string& profile_path) {
  ProfileAttributesEntry* entry = GetEntry(profile_path);
  if (!entry) {
    return {};
  }
  std::string token = profile_resolver::TokenizeProfilePath(entry->GetPath());
  return std::vector<uint8_t>(token.begin(), token.end());
}

static std::optional<GaiaId> JNI_ProfileAttributesEntry_GetGaiaId(
    const std::string& profile_path) {
  ProfileAttributesEntry* entry = GetEntry(profile_path);
  if (!entry) {
    return std::nullopt;
  }
  GaiaId gaia_id = entry->GetGAIAId();
  if (gaia_id.empty()) {
    return std::nullopt;
  }
  return gaia_id;
}

static std::optional<std::u16string> JNI_ProfileAttributesEntry_GetName(
    const std::string& profile_path) {
  ProfileAttributesEntry* entry = GetEntry(profile_path);
  if (!entry) {
    return std::nullopt;
  }
  return entry->GetName();
}

static SkBitmap JNI_ProfileAttributesEntry_GetGaiaPicture(
    const std::string& profile_path) {
  ProfileAttributesEntry* entry = GetEntry(profile_path);
  if (!entry || !entry->IsUsingGAIAPicture()) {
    return SkBitmap();
  }
  const gfx::Image* image = entry->GetGAIAPicture();
  if (!image || image->IsEmpty()) {
    return SkBitmap();
  }
  return image->AsBitmap();
}

static jboolean JNI_ProfileAttributesEntry_IsOmitted(
    const std::string& profile_path) {
  ProfileAttributesEntry* entry = GetEntry(profile_path);
  return entry && entry->IsOmitted();
}

DEFINE_JNI(ProfileAttributesEntry)
DEFINE_JNI(ProfileAttributesStorage)
