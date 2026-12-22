// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/permissions/android/permission_prompt/permission_clapper_quiet_icon_delegate.h"

#include "components/permissions/android/permission_prompt/permission_dialog_controller.h"
#include "content/public/browser/web_contents.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/android/window_android.h"

namespace permissions {

PermissionClapperQuietIconDelegate::PermissionClapperQuietIconDelegate(
    content::WebContents* web_contents) {
  java_window_ = GetJavaWindow(web_contents);

  if (java_window_) {
    JNIEnv* env = jni_zero::AttachCurrentThread();
    PermissionDialogController::ShowPermissionClapperQuietIcon(env,
                                                               java_window_);
  }
}

PermissionClapperQuietIconDelegate::~PermissionClapperQuietIconDelegate() {
  if (java_window_) {
    JNIEnv* env = jni_zero::AttachCurrentThread();
    PermissionDialogController::DismissPermissionClapperQuietIcon(env,
                                                                  java_window_);
  }
}

jni_zero::ScopedJavaGlobalRef<JWindowAndroid>
PermissionClapperQuietIconDelegate::GetJavaWindow(
    content::WebContents* web_contents) {
  if (!web_contents || !web_contents->GetTopLevelNativeWindow()) {
    return nullptr;
  }
  return jni_zero::ScopedJavaGlobalRef<JWindowAndroid>(
      web_contents->GetTopLevelNativeWindow()->GetJavaObject());
}

}  // namespace permissions
