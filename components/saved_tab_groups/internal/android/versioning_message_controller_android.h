// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_SAVED_TAB_GROUPS_INTERNAL_ANDROID_VERSIONING_MESSAGE_CONTROLLER_ANDROID_H_
#define COMPONENTS_SAVED_TAB_GROUPS_INTERNAL_ANDROID_VERSIONING_MESSAGE_CONTROLLER_ANDROID_H_

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "components/saved_tab_groups/internal/jni_headers/VersioningMessageControllerImpl_shared_jni.h"
#include "components/saved_tab_groups/public/versioning_message_controller.h"
#include "third_party/jni_zero/jni_zero.h"

namespace tab_groups {

// Helper class responsible for bridging the VersioningMessageController between
// C++ and Java.
class VersioningMessageControllerAndroid {
 public:
  explicit VersioningMessageControllerAndroid(
      VersioningMessageController* versioning_message_controller);
  ~VersioningMessageControllerAndroid();

  jni_zero::ScopedJavaLocalRef<JVersioningMessageControllerImpl>
  GetJavaObject();

  bool IsInitialized();
  bool ShouldShowMessageUi(int32_t j_message_type);
  void ShouldShowMessageUiAsync(int32_t j_message_type,
                                base::OnceCallback<void(bool)> callback);
  void OnMessageUiShown(int32_t j_message_type);
  void OnMessageUiDismissed(int32_t j_message_type);

 private:
  // A reference to the Java counterpart of this class.  See
  // VersioningMessageControllerImpl.java.
  jni_zero::ScopedJavaGlobalRef<JVersioningMessageControllerImpl> java_obj_;

  // Not owned. This is safe because the JNI bridge is destroyed and the
  // native pointer in Java is cleared whenever native is destroyed. Hence there
  // will be no subsequent unsafe calls to native.
  raw_ptr<VersioningMessageController> versioning_message_controller_;
};

}  // namespace tab_groups

#endif  // COMPONENTS_SAVED_TAB_GROUPS_INTERNAL_ANDROID_VERSIONING_MESSAGE_CONTROLLER_ANDROID_H_
