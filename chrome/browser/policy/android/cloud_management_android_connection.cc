// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/policy/android/cloud_management_android_connection.h"

#include "base/android/jni_string.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after headers that provide symbols used by @JniType.
#include "chrome/browser/policy/android/util_jni/CloudManagementAndroidConnection_jni.h"

namespace policy {
namespace android {

std::string GetClientId() {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  return CloudManagementAndroidConnectionJni::getInstance(env)->getClientId(
      env);
}

}  // namespace android
}  // namespace policy

DEFINE_JNI(CloudManagementAndroidConnection)
