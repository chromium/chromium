// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/messages/android/test/messages_test_helper.h"

#include <jni.h>

#include <cstdint>

#include "base/functional/callback.h"
#include "components/messages/android/message_wrapper.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "components/messages/android/test/jni_headers/MessagesTestHelper_jni.h"

namespace messages {

MessagesTestHelper::MessagesTestHelper() {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  jobj_ = MessagesTestHelperJni::init(env, reinterpret_cast<int64_t>(this));
}

MessagesTestHelper::~MessagesTestHelper() = default;

int MessagesTestHelper::GetMessageCount(ui::WindowAndroid* window_android) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  return MessagesTestHelperJni::getMessageCount(
      env, window_android->GetJavaObject());
}

int MessagesTestHelper::GetMessageIdentifier(ui::WindowAndroid* window_android,
                                             int index) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  return MessagesTestHelperJni::getMessageIdentifier(
      env, window_android->GetJavaObject(), index);
}

int64_t MessagesTestHelper::GetNativePtr(
    jni_zero::JavaRef<JMessageWrapper> message_wrapper) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  return reinterpret_cast<int64_t>(
      MessagesTestHelperJni::getNativePtr(env, message_wrapper));
}

void MessagesTestHelper::AttachTestMessageDispatcherForTesting(
    ui::WindowAndroid* window_android) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  jobj_->attachTestMessageDispatcherForTesting(env,
                                               window_android->GetJavaObject());
}

void MessagesTestHelper::ResetMessageDispatcherForTesting() {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  jobj_->resetMessageDispatcherForTesting(env);
}

void MessagesTestHelper::WaitForMessageEnqueued(base::OnceClosure callback) {
  on_message_enqueued_callback_ = std::move(callback);
}

void MessagesTestHelper::OnMessageEnqueued() {
  if (on_message_enqueued_callback_) {
    std::move(on_message_enqueued_callback_).Run();
  }
}

}  // namespace messages

DEFINE_JNI(MessagesTestHelper)
