// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/android/profile_key_util.h"

#include "chrome/browser/android/profile_key_startup_accessor.h"
#include "chrome/browser/profiles/profile_key.h"
#include "chrome/browser/profiles/profile_key_android.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/browser/profiles/android/jni_headers/ProfileKeyUtil_jni.h"

using jni_zero::ScopedJavaLocalRef;

namespace android {
namespace {

Profile* GetProfile() {
  Profile* profile = ProfileManager::GetLastUsedProfile();
  CHECK(profile, base::NotFatalUntil::M161);
  return profile;
}

}  // namespace

ProfileKey* GetLastUsedRegularProfileKey() {
  ProfileKey* key = ProfileKeyStartupAccessor::GetInstance()->profile_key();
  if (!key)
    key = GetProfile()->GetProfileKey();
  CHECK(key && !key->IsOffTheRecord(), base::NotFatalUntil::M161);
  return key;
}

}  // namespace android

// static
static ScopedJavaLocalRef<jobject>
JNI_ProfileKeyUtil_GetLastUsedRegularProfileKey(JNIEnv* env) {
  ProfileKey* key = ::android::GetLastUsedRegularProfileKey();
  if (!key) {
    NOTREACHED() << "ProfileKey not found.";
  }

  ProfileKeyAndroid* profile_key_android = key->GetProfileKeyAndroid();
  if (!profile_key_android) {
    NOTREACHED() << "ProfileKeyAndroid not found.";
  }

  return profile_key_android->GetJavaObject();
}

DEFINE_JNI(ProfileKeyUtil)
