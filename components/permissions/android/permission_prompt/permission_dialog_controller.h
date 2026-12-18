// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_PERMISSIONS_ANDROID_PERMISSION_PROMPT_PERMISSION_DIALOG_CONTROLLER_H_
#define COMPONENTS_PERMISSIONS_ANDROID_PERMISSION_PROMPT_PERMISSION_DIALOG_CONTROLLER_H_

#include <jni.h>

#include "third_party/jni_zero/jni_zero.h"

namespace permissions {

// Wrapper class for the PermissionDialogController Java class.
// This class owns the JNI header inclusion to satisfy the JNI Zero
// single-inclusion rule.
class PermissionDialogController {
 public:
  static void CreateDialog(JNIEnv* env, jni_zero::JavaRef<jobject> delegate);

  static void ShowPermissionClapperQuietIcon(JNIEnv* env,
                                             jni_zero::JavaRef<jobject> window);

  static void DismissPermissionClapperQuietIcon(
      JNIEnv* env,
      jni_zero::JavaRef<jobject> window);

  static void ShowLoudClapperDialogResultIcon(JNIEnv* env,
                                              jni_zero::JavaRef<jobject> window,
                                              int content_setting);
};

}  // namespace permissions

#endif  // COMPONENTS_PERMISSIONS_ANDROID_PERMISSION_PROMPT_PERMISSION_DIALOG_CONTROLLER_H_
