// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/segmentation_platform/public/android/input_context_android.h"

#include <jni.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "base/android/jni_array.h"
#include "base/android/jni_string.h"
#include "base/check.h"
#include "base/memory/scoped_refptr.h"
#include "base/time/time.h"
#include "components/segmentation_platform/public/input_context.h"
#include "components/segmentation_platform/public/types/processed_value.h"
#include "third_party/jni_zero/jni_zero.h"
#include "url/android/gurl_android.h"
#include "url/gurl.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "components/segmentation_platform/public/jni_headers/InputContext_jni.h"

using jni_zero::JavaRef;

namespace segmentation_platform {

namespace {

// Takes a pair of java arrays with keys and values, converts them to native
// types and inserts then at the given InputContext. Keys are always strings.
// Values are converted from a java array of type JV (e.g. jintArray) to an
// std::vector<NV> where NV is a native value type (e.g. int). A function to
// convert from java array to vector of native values is required.
template <class JV, class NV>
void ConvertAndAddToInputContext(JNIEnv* env,
                                 InputContext* input_context,
                                 JavaRef<jobjectArray> java_keys,
                                 JavaRef<JV> java_values,
                                 void (*converter)(JNIEnv*,
                                                   JavaRef<JV>,
                                                   std::vector<NV>*)) {
  std::vector<std::string> native_keys;
  std::vector<NV> native_values;

  base::android::AppendJavaStringArrayToStringVector(env, java_keys,
                                                     &native_keys);
  converter(env, java_values, &native_values);

  CHECK(native_keys.size() == native_values.size())
      << "Key and value count must be equal: " << native_keys.size()
      << " != " << native_values.size();

  for (size_t i = 0; i < native_keys.size(); i++) {
    input_context->metadata_args.emplace(native_keys[i], native_values[i]);
  }
}

void JavaGURLArrayToGURLVector(JNIEnv* env,
                               JavaRef<jobjectArray> j_gurls,
                               std::vector<GURL>* ret) {
  *ret = jni_zero::FromJniType<std::vector<GURL>>(j_gurls.As<JArray<JGURL>>());
}

static void JavaLongArrayToBaseTimeVector(JNIEnv* env,
                                          JavaRef<jlongArray> java_values,
                                          std::vector<base::Time>* out_times) {
  std::vector<int64_t> time_values;
  base::android::JavaLongArrayToInt64Vector(env, java_values, &time_values);
  for (int64_t time_value : time_values) {
    out_times->emplace_back(
        base::Time::FromMillisecondsSinceUnixEpoch(time_value));
  }
}

}  // namespace

// static
scoped_refptr<InputContext> InputContextAndroid::ToNativeInputContext(
    JNIEnv* env,
    JavaRef<jobject> j_input_context) {
  if (!j_input_context) {
    return nullptr;
  }
  scoped_refptr<InputContext> input_context =
      base::MakeRefCounted<InputContext>();
  Java_InputContext_fillNativeInputContext(
      env, j_input_context, reinterpret_cast<intptr_t>(input_context.get()));

  return input_context;
}

void InputContextAndroid::FromJavaParams(JNIEnv* env,
                                         const int64_t input_context_ptr,
                                         JavaRef<jobjectArray> jboolean_keys,
                                         JavaRef<jbooleanArray> jboolean_values,
                                         JavaRef<jobjectArray> jint_keys,
                                         JavaRef<jintArray> jint_values,
                                         JavaRef<jobjectArray> jfloat_keys,
                                         JavaRef<jfloatArray> jfloat_values,
                                         JavaRef<jobjectArray> jdouble_keys,
                                         JavaRef<jdoubleArray> jdouble_values,
                                         JavaRef<jobjectArray> jstring_keys,
                                         JavaRef<jobjectArray> jstring_values,
                                         JavaRef<jobjectArray> jtime_keys,
                                         JavaRef<jlongArray> jtime_values,
                                         JavaRef<jobjectArray> jint64_keys,
                                         JavaRef<jlongArray> jint64_values,
                                         JavaRef<jobjectArray> jurl_keys,
                                         JavaRef<jobjectArray> jurl_values) {
  InputContext* input_context =
      reinterpret_cast<InputContext*>(input_context_ptr);

  ConvertAndAddToInputContext(env, input_context, jboolean_keys,
                              jboolean_values,
                              base::android::JavaBooleanArrayToBoolVector);
  ConvertAndAddToInputContext(env, input_context, jint_keys, jint_values,
                              base::android::JavaIntArrayToIntVector);
  ConvertAndAddToInputContext(env, input_context, jfloat_keys, jfloat_values,
                              base::android::JavaFloatArrayToFloatVector);
  ConvertAndAddToInputContext(env, input_context, jdouble_keys, jdouble_values,
                              base::android::JavaDoubleArrayToDoubleVector);
  ConvertAndAddToInputContext<jobjectArray, std::string>(
      env, input_context, jstring_keys, jstring_values,
      base::android::AppendJavaStringArrayToStringVector);
  ConvertAndAddToInputContext(env, input_context, jtime_keys, jtime_values,
                              JavaLongArrayToBaseTimeVector);
  ConvertAndAddToInputContext(env, input_context, jint64_keys, jint64_values,
                              base::android::JavaLongArrayToInt64Vector);
  ConvertAndAddToInputContext(env, input_context, jurl_keys, jurl_values,
                              JavaGURLArrayToGURLVector);
}

static void JNI_InputContext_FillNative(JNIEnv* env,
                                        const int64_t input_context_ptr,
                                        JavaRef<jobjectArray> jboolean_keys,
                                        JavaRef<jbooleanArray> jboolean_values,
                                        JavaRef<jobjectArray> jint_keys,
                                        JavaRef<jintArray> jint_values,
                                        JavaRef<jobjectArray> jfloat_keys,
                                        JavaRef<jfloatArray> jfloat_values,
                                        JavaRef<jobjectArray> jdouble_keys,
                                        JavaRef<jdoubleArray> jdouble_values,
                                        JavaRef<jobjectArray> jstring_keys,
                                        JavaRef<jobjectArray> jstring_values,
                                        JavaRef<jobjectArray> jtime_keys,
                                        JavaRef<jlongArray> jtime_values,
                                        JavaRef<jobjectArray> jint64_keys,
                                        JavaRef<jlongArray> jint64_values,
                                        JavaRef<jobjectArray> jurl_keys,
                                        JavaRef<jobjectArray> jurl_values) {
  segmentation_platform::InputContextAndroid::FromJavaParams(
      env, input_context_ptr, jboolean_keys, jboolean_values, jint_keys,
      jint_values, jfloat_keys, jfloat_values, jdouble_keys, jdouble_values,
      jstring_keys, jstring_values, jtime_keys, jtime_values, jint64_keys,
      jint64_values, jurl_keys, jurl_values);
}

}  // namespace segmentation_platform

DEFINE_JNI(InputContext)
