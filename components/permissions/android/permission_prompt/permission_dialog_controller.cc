// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/permissions/android/permission_prompt/permission_dialog_controller.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "components/permissions/android/jni_headers/PermissionDialogController_jni.h"

namespace permissions {

// static
void PermissionDialogController::CreateDialog(
    JNIEnv* env,
    jni_zero::JavaRef<JPermissionDialogDelegate> delegate) {
  PermissionDialogControllerJni::createDialog(env, delegate);
}

// static
void PermissionDialogController::ShowPermissionClapperQuietIcon(
    JNIEnv* env,
    jni_zero::JavaRef<JWindowAndroid> window) {
  PermissionDialogControllerJni::showPermissionClapperQuietIcon(env, window);
}

// static
void PermissionDialogController::DismissPermissionClapperQuietIcon(
    JNIEnv* env,
    jni_zero::JavaRef<JWindowAndroid> window) {
  PermissionDialogControllerJni::dismissPermissionClapperQuietIcon(env, window);
}

// static
void PermissionDialogController::ShowLoudClapperDialogResultIcon(
    JNIEnv* env,
    jni_zero::JavaRef<JWindowAndroid> window,
    int content_setting) {
  PermissionDialogControllerJni::showLoudClapperDialogResultIcon(
      env, window, content_setting);
}

}  // namespace permissions

DEFINE_JNI(PermissionDialogController)
