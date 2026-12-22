// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_PERMISSIONS_ANDROID_PERMISSION_PROMPT_PERMISSION_CLAPPER_QUIET_ICON_DELEGATE_H_
#define COMPONENTS_PERMISSIONS_ANDROID_PERMISSION_PROMPT_PERMISSION_CLAPPER_QUIET_ICON_DELEGATE_H_

// Provides JWindowAndroid without adding a //ui/android public_dep.
#include "components/permissions/android/jni_headers/PermissionDialogController_shared_jni.h"
#include "third_party/jni_zero/jni_zero.h"

namespace content {
class WebContents;
}

namespace permissions {

// Delegate class for PermissionClapperQuietIcon.
// This class manages the lifecycle of the Java-side Omnibox icon.
// It shows the icon on construction and dismisses it on destruction.
class PermissionClapperQuietIconDelegate {
 public:
  explicit PermissionClapperQuietIconDelegate(
      content::WebContents* web_contents);
  ~PermissionClapperQuietIconDelegate();

  PermissionClapperQuietIconDelegate(
      const PermissionClapperQuietIconDelegate&) = delete;
  PermissionClapperQuietIconDelegate& operator=(
      const PermissionClapperQuietIconDelegate&) = delete;

 private:
  jni_zero::ScopedJavaGlobalRef<JWindowAndroid> GetJavaWindow(
      content::WebContents* web_contents);
  jni_zero::ScopedJavaGlobalRef<JWindowAndroid> java_window_;
};

}  // namespace permissions

#endif  // COMPONENTS_PERMISSIONS_ANDROID_PERMISSION_PROMPT_PERMISSION_CLAPPER_QUIET_ICON_DELEGATE_H_
