// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/events/android/key_event_utils.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "ui/events/keyevent_jni_headers/KeyEvent_jni.h"

namespace ui {
namespace events {
namespace android {

jni_zero::ScopedJavaLocalRef<JKeyEvent> CreateKeyEvent(JNIEnv* env,
                                                       int action,
                                                       int key_code) {
  return KeyEventJni::New(env, action, key_code);
}

int GetKeyEventUnicodeChar(JNIEnv* env,
                           jni_zero::JavaRef<JKeyEvent> event,
                           int meta_state) {
  return event->getUnicodeChar(env, meta_state);
}

bool IsVirtualKeyboardEvent(JNIEnv* env, jni_zero::JavaRef<JKeyEvent> event) {
  int flags = event->getFlags(env);
  return (flags & KeyEventJni::FLAG_SOFT_KEYBOARD) != 0;
}

}  // namespace android
}  // namespace events
}  // namespace ui
