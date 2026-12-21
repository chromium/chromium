// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/profiles/profile_key_android.h"

#include "base/memory/ptr_util.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_key.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/browser/profiles/android/jni_headers/ProfileKey_jni.h"

using jni_zero::AttachCurrentThread;
using jni_zero::JavaRef;
using jni_zero::ScopedJavaLocalRef;

ProfileKeyAndroid::ProfileKeyAndroid(ProfileKey* key) : key_(key) {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JProfileKey> jkey = Java_ProfileKey_create(
      env, reinterpret_cast<intptr_t>(this),
      reinterpret_cast<intptr_t>(static_cast<SimpleFactoryKey*>(key_)));
  obj_.Reset(env, jkey);
}

ProfileKeyAndroid::~ProfileKeyAndroid() {
  Java_ProfileKey_onNativeDestroyed(AttachCurrentThread(), obj_);
}

// static
ProfileKey* ProfileKeyAndroid::FromProfileKeyAndroid(JavaRef<JProfileKey> obj) {
  if (obj.is_null())
    return nullptr;

  ProfileKeyAndroid* profile_key_android = reinterpret_cast<ProfileKeyAndroid*>(
      Java_ProfileKey_getNativePointer(AttachCurrentThread(), obj));
  if (!profile_key_android)
    return nullptr;
  return profile_key_android->key_;
}

ScopedJavaLocalRef<JProfileKey> ProfileKeyAndroid::GetOriginalKey(JNIEnv* env) {
  ProfileKeyAndroid* original_key =
      key_->GetOriginalKey()->GetProfileKeyAndroid();
  CHECK(original_key, base::NotFatalUntil::M162);
  return original_key->GetJavaObject();
}

bool ProfileKeyAndroid::IsOffTheRecord(JNIEnv* env) {
  return key_->IsOffTheRecord();
}

ScopedJavaLocalRef<JProfileKey> ProfileKeyAndroid::GetJavaObject() {
  return ScopedJavaLocalRef<JProfileKey>(obj_);
}

DEFINE_JNI(ProfileKey)
