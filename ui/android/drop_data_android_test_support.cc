// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/android/drop_data_android_test_support.h"

#include "base/check.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "ui/android/ui_javatest_jni_headers/DropDataAndroidTestSupport_jni.h"

namespace ui {

jni_zero::ScopedJavaLocalRef<jstring> GetDropDataAndroidCustomData(
    jni_zero::JavaRef<JDropDataAndroid> j_drop_data) {
  CHECK(!j_drop_data.is_null());
  return Java_DropDataAndroidTestSupport_getCustomData(
      jni_zero::AttachCurrentThread(), j_drop_data);
}

bool HasDropDataAndroidCustomData(
    jni_zero::JavaRef<JDropDataAndroid> j_drop_data) {
  CHECK(!j_drop_data.is_null());
  return Java_DropDataAndroidTestSupport_hasCustomData(
      jni_zero::AttachCurrentThread(), j_drop_data);
}

jni_zero::ScopedJavaLocalRef<jstring> GetDropDataAndroidDragId(
    jni_zero::JavaRef<JDropDataAndroid> j_drop_data) {
  CHECK(!j_drop_data.is_null());
  return Java_DropDataAndroidTestSupport_getDragId(
      jni_zero::AttachCurrentThread(), j_drop_data);
}

}  // namespace ui

DEFINE_JNI(DropDataAndroidTestSupport)
