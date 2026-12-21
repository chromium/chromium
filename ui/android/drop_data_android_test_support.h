// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef UI_ANDROID_DROP_DATA_ANDROID_TEST_SUPPORT_H_
#define UI_ANDROID_DROP_DATA_ANDROID_TEST_SUPPORT_H_

#include "third_party/jni_zero/jni_zero.h"
#include "ui/android/ui_javatest_jni_headers/DropDataAndroidTestSupport_shared_jni.h"

namespace ui {

// Test-only `jni_zero`-backed helpers for inspecting a non-null Java
// `DropDataAndroid` instance from native tests.
jni_zero::ScopedJavaLocalRef<jstring> GetDropDataAndroidCustomData(
    jni_zero::JavaRef<JDropDataAndroid> j_drop_data);
bool HasDropDataAndroidCustomData(
    jni_zero::JavaRef<JDropDataAndroid> j_drop_data);
jni_zero::ScopedJavaLocalRef<jstring> GetDropDataAndroidDragId(
    jni_zero::JavaRef<JDropDataAndroid> j_drop_data);

}  // namespace ui

#endif  // UI_ANDROID_DROP_DATA_ANDROID_TEST_SUPPORT_H_
