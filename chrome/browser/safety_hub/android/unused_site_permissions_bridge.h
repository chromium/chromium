// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_SAFETY_HUB_ANDROID_UNUSED_SITE_PERMISSIONS_BRIDGE_H_
#define CHROME_BROWSER_SAFETY_HUB_ANDROID_UNUSED_SITE_PERMISSIONS_BRIDGE_H_

#include <jni.h>

#include <vector>

#include "chrome/browser/safety_hub/android/jni_headers/PermissionsData_shared_jni.h"
#include "chrome/browser/ui/safety_hub/revoked_permissions_service.h"
#include "third_party/jni_zero/jni_zero.h"

class Profile;

// JNI helper methods to enable unit testing.
PermissionsData FromJavaPermissionsData(JNIEnv* env,
                                        jni_zero::JavaRef<jobject> jobject);

jni_zero::ScopedJavaLocalRef<jobject> ToJavaPermissionsData(
    JNIEnv* env,
    const PermissionsData& obj);

std::vector<PermissionsData> GetRevokedPermissions(Profile* profile);

void RegrantPermissions(Profile* profile, const std::string& primary_pattern);

void UndoRegrantPermissions(Profile* profile,
                            const PermissionsData& permissions_data);

void ClearRevokedPermissionsReviewList(Profile* profile);

void RestoreRevokedPermissionsReviewList(
    Profile* profile,
    const std::vector<PermissionsData>& permissions_data_list);

namespace jni_zero {

template <>
struct FromJniTrait<PermissionsData, JPermissionsData> {
  static PermissionsData Convert(JNIEnv* env,
                                 JavaRef<JPermissionsData> j_object) {
    return FromJavaPermissionsData(env, j_object);
  }
};

template <>
struct ToJniTrait<JPermissionsData, PermissionsData> {
  static ScopedJavaLocalRef<JPermissionsData> Convert(
      JNIEnv* env,
      const PermissionsData& obj) {
    return ToJavaPermissionsData(env, obj);
  }
};

}  // namespace jni_zero

#endif  // CHROME_BROWSER_SAFETY_HUB_ANDROID_UNUSED_SITE_PERMISSIONS_BRIDGE_H_
