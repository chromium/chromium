// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/saved_tab_groups/internal/android/versioning_message_controller_android.h"

#include <utility>

#include "base/android/callback_android.h"
#include "base/android/jni_string.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after headers that provide symbols used by @JniType.
#include "components/saved_tab_groups/internal/jni_headers/VersioningMessageControllerImpl_jni.h"

namespace tab_groups {
using MessageType = VersioningMessageController::MessageType;

VersioningMessageControllerAndroid::VersioningMessageControllerAndroid(
    VersioningMessageController* versioning_message_controller)
    : versioning_message_controller_(versioning_message_controller) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  java_obj_.Reset(env, VersioningMessageControllerImplJni::create(
                           env, reinterpret_cast<int64_t>(this)));
}

VersioningMessageControllerAndroid::~VersioningMessageControllerAndroid() {
  java_obj_->clearNativePtr(jni_zero::AttachCurrentThread());
}

jni_zero::ScopedJavaLocalRef<JVersioningMessageControllerImpl>
VersioningMessageControllerAndroid::GetJavaObject() {
  return jni_zero::ScopedJavaLocalRef<JVersioningMessageControllerImpl>(
      java_obj_);
}

bool VersioningMessageControllerAndroid::IsInitialized() {
  return versioning_message_controller_->IsInitialized();
}

bool VersioningMessageControllerAndroid::ShouldShowMessageUi(
    int32_t j_message_type) {
  MessageType message_type = static_cast<MessageType>(j_message_type);
  return versioning_message_controller_->ShouldShowMessageUi(message_type);
}

void VersioningMessageControllerAndroid::ShouldShowMessageUiAsync(
    int32_t j_message_type,
    base::OnceCallback<void(bool)> callback) {
  MessageType message_type = static_cast<MessageType>(j_message_type);
  versioning_message_controller_->ShouldShowMessageUiAsync(message_type,
                                                           std::move(callback));
}

void VersioningMessageControllerAndroid::OnMessageUiShown(
    int32_t j_message_type) {
  MessageType message_type = static_cast<MessageType>(j_message_type);
  versioning_message_controller_->OnMessageUiShown(message_type);
}

void VersioningMessageControllerAndroid::OnMessageUiDismissed(
    int32_t j_message_type) {
  MessageType message_type = static_cast<MessageType>(j_message_type);
  versioning_message_controller_->OnMessageUiDismissed(message_type);
}

}  // namespace tab_groups

DEFINE_JNI(VersioningMessageControllerImpl)
