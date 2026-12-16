// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef UI_ANDROID_DROP_DATA_ANDROID_TEST_SUPPORT_H_
#define UI_ANDROID_DROP_DATA_ANDROID_TEST_SUPPORT_H_

#include "base/android/scoped_java_ref.h"

namespace ui {

// Test-only `jni_zero`-backed helpers for inspecting a non-null Java
// `DropDataAndroid` instance from native tests.
base::android::ScopedJavaLocalRef<jstring> GetDropDataAndroidCustomData(
    const base::android::JavaRef<jobject>& j_drop_data);
bool HasDropDataAndroidCustomData(
    const base::android::JavaRef<jobject>& j_drop_data);
base::android::ScopedJavaLocalRef<jstring> GetDropDataAndroidDragId(
    const base::android::JavaRef<jobject>& j_drop_data);

}  // namespace ui

#endif  // UI_ANDROID_DROP_DATA_ANDROID_TEST_SUPPORT_H_
