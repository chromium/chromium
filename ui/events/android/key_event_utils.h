// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef UI_EVENTS_ANDROID_KEY_EVENT_UTILS_H_
#define UI_EVENTS_ANDROID_KEY_EVENT_UTILS_H_

#include <jni.h>

#include "third_party/jni_zero/jni_zero.h"
#include "ui/events/events_export.h"
#include "ui/events/keyevent_jni_headers/KeyEvent_shared_jni.h"

namespace ui {
namespace events {
namespace android {

EVENTS_EXPORT jni_zero::ScopedJavaLocalRef<JKeyEvent>
CreateKeyEvent(JNIEnv* env, int action, int key_code);

EVENTS_EXPORT int GetKeyEventUnicodeChar(JNIEnv* env,
                                         jni_zero::JavaRef<JKeyEvent> event,
                                         int meta_state);

EVENTS_EXPORT bool IsVirtualKeyboardEvent(JNIEnv* env,
                                          jni_zero::JavaRef<JKeyEvent> event);

}  // namespace android
}  // namespace events
}  // namespace ui

#endif  // UI_EVENTS_ANDROID_KEY_EVENT_UTILS_H_
