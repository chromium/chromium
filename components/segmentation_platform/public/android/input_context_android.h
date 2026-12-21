// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_SEGMENTATION_PLATFORM_PUBLIC_ANDROID_INPUT_CONTEXT_ANDROID_H_
#define COMPONENTS_SEGMENTATION_PLATFORM_PUBLIC_ANDROID_INPUT_CONTEXT_ANDROID_H_

#include <jni.h>
#include <stddef.h>

#include "base/gtest_prod_util.h"
#include "components/segmentation_platform/public/input_context.h"
#include "third_party/jni_zero/jni_zero.h"

namespace segmentation_platform {

// Android implementation of InputContext, contains methods to convert a Java
// InputContext into a native InputContext along with all its keys and values.
class InputContextAndroid {
 public:
  static scoped_refptr<InputContext> ToNativeInputContext(
      JNIEnv* env,
      jni_zero::JavaRef<jobject> j_input_context);

  static void FromJavaParams(JNIEnv* env,
                             const int64_t target,
                             jni_zero::JavaRef<JArray<jstring>> jboolean_keys,
                             jni_zero::JavaRef<jbooleanArray> jboolean_values,
                             jni_zero::JavaRef<JArray<jstring>> jint_keys,
                             jni_zero::JavaRef<jintArray> jint_values,
                             jni_zero::JavaRef<JArray<jstring>> jfloat_keys,
                             jni_zero::JavaRef<jfloatArray> jfloat_values,
                             jni_zero::JavaRef<JArray<jstring>> jdouble_keys,
                             jni_zero::JavaRef<jdoubleArray> jdouble_values,
                             jni_zero::JavaRef<JArray<jstring>> jstring_keys,
                             jni_zero::JavaRef<JArray<jstring>> jstring_values,
                             jni_zero::JavaRef<JArray<jstring>> jtime_keys,
                             jni_zero::JavaRef<jlongArray> jtime_values,
                             jni_zero::JavaRef<JArray<jstring>> jint64_keys,
                             jni_zero::JavaRef<jlongArray> jint64_values,
                             jni_zero::JavaRef<JArray<jstring>> jurl_keys,
                             jni_zero::JavaRef<jobjectArray> jurl_values);

 private:
  FRIEND_TEST_ALL_PREFIXES(InputContextAndroidTest, FromJavaParams);
};

}  // namespace segmentation_platform

#endif  // COMPONENTS_SEGMENTATION_PLATFORM_PUBLIC_ANDROID_INPUT_CONTEXT_ANDROID_H_
