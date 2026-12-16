// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/android/drop_data_android_test_support.h"

#include "base/android/jni_android.h"
#include "base/check.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "ui/android/ui_javatest_jni_headers/DropDataAndroidTestSupport_jni.h"

namespace ui {

base::android::ScopedJavaLocalRef<jstring> GetDropDataAndroidCustomData(
    const base::android::JavaRef<jobject>& j_drop_data) {
  CHECK(!j_drop_data.is_null());
  return Java_DropDataAndroidTestSupport_getCustomData(
      base::android::AttachCurrentThread(), j_drop_data);
}

bool HasDropDataAndroidCustomData(
    const base::android::JavaRef<jobject>& j_drop_data) {
  CHECK(!j_drop_data.is_null());
  return Java_DropDataAndroidTestSupport_hasCustomData(
      base::android::AttachCurrentThread(), j_drop_data);
}

base::android::ScopedJavaLocalRef<jstring> GetDropDataAndroidDragId(
    const base::android::JavaRef<jobject>& j_drop_data) {
  CHECK(!j_drop_data.is_null());
  return Java_DropDataAndroidTestSupport_getDragId(
      base::android::AttachCurrentThread(), j_drop_data);
}

}  // namespace ui

DEFINE_JNI(DropDataAndroidTestSupport)
