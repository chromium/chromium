// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/android/jni_array.h"

#include <cstdint>
#include <string>
#include <vector>

#include "base/android/jni_string.h"
#include "base/check_op.h"
#include "base/containers/span.h"
#include "base/strings/string_view_util.h"
#include "third_party/jni_zero/default_conversions.h"
#include "third_party/jni_zero/jni_zero.h"

namespace base::android {

jni_zero::ScopedJavaLocalRef<jbyteArray> ToJavaByteArray(JNIEnv* env,
                                                         const uint8_t* bytes,
                                                         size_t len) {
  return ToJavaByteArray(
      env,
      // SAFETY: required from caller, see UNSAFE_BUFFER_USAGE in header.
      UNSAFE_BUFFERS(base::span(bytes, len)));
}

jni_zero::ScopedJavaLocalRef<jbyteArray> ToJavaByteArray(
    JNIEnv* env,
    base::span<const uint8_t> bytes) {
  return jni_zero::NewArray<uint8_t>(env, bytes);
}

jni_zero::ScopedJavaLocalRef<jbyteArray> ToJavaByteArray(JNIEnv* env,
                                                         std::string_view str) {
  return ToJavaByteArray(env, base::as_byte_span(str));
}

jni_zero::ScopedJavaLocalRef<jbooleanArray> ToJavaBooleanArray(
    JNIEnv* env,
    const std::vector<bool>& bools) {
  return jni_zero::NewArray(env, bools);
}

jni_zero::ScopedJavaLocalRef<jbooleanArray> ToJavaBooleanArray(
    JNIEnv* env,
    base::span<const bool> bools) {
  return jni_zero::NewArray<bool>(env, bools);
}

jni_zero::ScopedJavaLocalRef<jintArray> ToJavaIntArray(
    JNIEnv* env,
    base::span<const int32_t> ints) {
  return jni_zero::NewArray<int32_t>(env, ints);
}

jni_zero::ScopedJavaLocalRef<jlongArray> ToJavaLongArray(
    JNIEnv* env,
    base::span<const int64_t> longs) {
  return jni_zero::NewArray<int64_t>(env, longs);
}

jni_zero::ScopedJavaLocalRef<jfloatArray> ToJavaFloatArray(
    JNIEnv* env,
    base::span<const float> floats) {
  return jni_zero::NewArray<float>(env, floats);
}

jni_zero::ScopedJavaLocalRef<jdoubleArray> ToJavaDoubleArray(
    JNIEnv* env,
    base::span<const double> doubles) {
  return jni_zero::NewArray<double>(env, doubles);
}

jni_zero::ScopedJavaLocalRef<jobjectArray> ToJavaArrayOfObjects(
    JNIEnv* env,
    jclass clazz,
    base::span<const jni_zero::ScopedJavaLocalRef<jobject>> v) {
  return jni_zero::NewArray<jobject>(env, v, clazz);
}

jni_zero::ScopedJavaLocalRef<jobjectArray> ToJavaArrayOfObjects(
    JNIEnv* env,
    base::span<const jni_zero::ScopedJavaLocalRef<jobject>> v) {
  return jni_zero::NewObjectArray<jni_zero::ScopedJavaLocalRef<jobject>>(env,
                                                                         v);
}

jni_zero::ScopedJavaLocalRef<jobjectArray> ToTypedJavaArrayOfObjects(
    JNIEnv* env,
    base::span<const jni_zero::ScopedJavaLocalRef<jobject>> v,
    jclass type) {
  return jni_zero::NewArray<jobject>(env, v, type);
}

jni_zero::ScopedJavaLocalRef<jobjectArray> ToJavaArrayOfByteArray(
    JNIEnv* env,
    base::span<const std::string> v) {
  jni_zero::ScopedJavaLocalRef<jclass> byte_array_clazz =
      jni_zero::GetClass(env, "[B");
  jni_zero::ScopedJavaLocalRef<jobjectArray> joa =
      jni_zero::NewArray<jobject>(env, v.size(), byte_array_clazz.obj());
  for (size_t i = 0; i < v.size(); ++i) {
    jni_zero::ScopedJavaLocalRef<jbyteArray> byte_array =
        ToJavaByteArray(env, v[i]);
    joa.Set(env, i, byte_array);
  }
  return joa;
}

jni_zero::ScopedJavaLocalRef<jobjectArray> ToJavaArrayOfByteArray(
    JNIEnv* env,
    base::span<const std::vector<uint8_t>> v) {
  jni_zero::ScopedJavaLocalRef<jclass> byte_array_clazz =
      jni_zero::GetClass(env, "[B");
  jni_zero::ScopedJavaLocalRef<jobjectArray> joa =
      jni_zero::NewArray<jobject>(env, v.size(), byte_array_clazz.obj());
  for (size_t i = 0; i < v.size(); ++i) {
    jni_zero::ScopedJavaLocalRef<jbyteArray> byte_array =
        ToJavaByteArray(env, v[i]);
    joa.Set(env, i, byte_array);
  }
  return joa;
}

jni_zero::ScopedJavaLocalRef<jobjectArray> ToJavaArrayOfStrings(
    JNIEnv* env,
    base::span<const std::string> v) {
  return jni_zero::NewStringArray<std::string>(env, v);
}

jni_zero::ScopedJavaLocalRef<jobjectArray> ToJavaArrayOfStringArray(
    JNIEnv* env,
    base::span<const std::vector<std::string>> vec_outer) {
  jni_zero::ScopedJavaLocalRef<jclass> string_array_clazz =
      jni_zero::GetClass(env, "[Ljava/lang/String;");

  jni_zero::ScopedJavaLocalRef<jobjectArray> joa = jni_zero::NewArray<jobject>(
      env, vec_outer.size(), string_array_clazz.obj());

  for (size_t i = 0; i < vec_outer.size(); ++i) {
    jni_zero::ScopedJavaLocalRef<jobjectArray> inner =
        ToJavaArrayOfStrings(env, vec_outer[i]);
    joa.Set(env, i, inner);
  }

  return joa;
}

jni_zero::ScopedJavaLocalRef<jobjectArray> ToJavaArrayOfStringArray(
    JNIEnv* env,
    base::span<const std::vector<std::u16string>> vec_outer) {
  jni_zero::ScopedJavaLocalRef<jclass> string_array_clazz =
      jni_zero::GetClass(env, "[Ljava/lang/String;");

  jni_zero::ScopedJavaLocalRef<jobjectArray> joa = jni_zero::NewArray<jobject>(
      env, vec_outer.size(), string_array_clazz.obj());

  for (size_t i = 0; i < vec_outer.size(); ++i) {
    jni_zero::ScopedJavaLocalRef<jobjectArray> inner =
        ToJavaArrayOfStrings(env, vec_outer[i]);
    joa.Set(env, i, inner);
  }

  return joa;
}

jni_zero::ScopedJavaLocalRef<jobjectArray> ToJavaArrayOfStrings(
    JNIEnv* env,
    base::span<const std::u16string> v) {
  return jni_zero::NewStringArray<std::u16string>(env, v);
}

void AppendJavaStringArrayToStringVector(JNIEnv* env,
                                         jni_zero::JavaRef<jobjectArray> array,
                                         std::vector<std::u16string>* out) {
  DCHECK(out);
  if (!array) {
    return;
  }
  size_t len = array.GetSize(env);
  if (!len) {
    return;
  }
  size_t old_size = out->size();
  out->resize(old_size + len);
  span<std::u16string> back = span(*out).last(len);
  const auto& string_array = array.As<JArray<jstring>>();
  for (size_t i = 0; i < len; ++i) {
    back[i] = string_array.GetAs<std::u16string>(env, i);
  }
}

void AppendJavaStringArrayToStringVector(JNIEnv* env,
                                         jni_zero::JavaRef<jobjectArray> array,
                                         std::vector<std::string>* out) {
  DCHECK(out);
  if (!array) {
    return;
  }
  size_t len = array.GetSize(env);
  if (!len) {
    return;
  }
  size_t old_size = out->size();
  out->resize(old_size + len);
  span<std::string> back = span(*out).last(len);
  const auto& string_array = array.As<JArray<jstring>>();
  for (size_t i = 0; i < len; ++i) {
    back[i] = string_array.GetAs<std::string>(env, i);
  }
}

void AppendJavaByteArrayToByteVector(JNIEnv* env,
                                     jni_zero::JavaRef<jbyteArray> byte_array,
                                     std::vector<uint8_t>* out) {
  DCHECK(out);
  if (!byte_array) {
    return;
  }
  size_t len = byte_array.GetSize(env);
  if (!len) {
    return;
  }
  size_t old_size = out->size();
  out->resize(old_size + len);
  byte_array.CopyTo(env, span(*out).subspan(old_size).data(), len);
}

void JavaByteArrayToByteVector(JNIEnv* env,
                               jni_zero::JavaRef<jbyteArray> byte_array,
                               std::vector<uint8_t>* out) {
  DCHECK(out);
  DCHECK(byte_array);
  size_t len = byte_array.GetSize(env);
  out->resize(len);
  byte_array.CopyTo(env, out->data(), len);
}

size_t JavaByteArrayToByteSpan(JNIEnv* env,
                               jni_zero::JavaRef<jbyteArray> byte_array,
                               base::span<uint8_t> dest) {
  CHECK(byte_array);
  size_t len = byte_array.GetSize(env);
  CHECK_GE(dest.size(), len);
  byte_array.CopyTo(env, dest.data(), len);
  return len;
}

void JavaByteArrayToString(JNIEnv* env,
                           jni_zero::JavaRef<jbyteArray> byte_array,
                           std::string* out) {
  DCHECK(out);
  CHECK(byte_array);
  size_t len = byte_array.GetSize(env);
  out->resize(len);
  byte_array.CopyTo(env, out->data(), len);
}

void JavaBooleanArrayToBoolVector(
    JNIEnv* env,
    jni_zero::JavaRef<jbooleanArray> boolean_array,
    std::vector<bool>* out) {
  DCHECK(out);
  if (!boolean_array) {
    return;
  }
  *out = jni_zero::FromJniType<std::vector<bool>>(boolean_array);
}

void JavaIntArrayToIntVector(JNIEnv* env,
                             jni_zero::JavaRef<jintArray> int_array,
                             std::vector<int>* out) {
  DCHECK(out);
  size_t len = int_array.GetSize(env);
  out->resize(len);
  int_array.CopyTo(env, out->data(), len);
}

void JavaLongArrayToInt64Vector(JNIEnv* env,
                                jni_zero::JavaRef<jlongArray> long_array,
                                std::vector<int64_t>* out) {
  JavaLongArrayToLongVector(env, long_array, out);
}

void JavaLongArrayToLongVector(JNIEnv* env,
                               jni_zero::JavaRef<jlongArray> long_array,
                               std::vector<int64_t>* out) {
  DCHECK(out);
  size_t len = long_array.GetSize(env);
  out->resize(len);
  long_array.CopyTo(env, out->data(), len);
}

void JavaFloatArrayToFloatVector(JNIEnv* env,
                                 jni_zero::JavaRef<jfloatArray> float_array,
                                 std::vector<float>* out) {
  DCHECK(out);
  size_t len = float_array.GetSize(env);
  out->resize(len);
  float_array.CopyTo(env, out->data(), len);
}

void JavaDoubleArrayToDoubleVector(JNIEnv* env,
                                   jni_zero::JavaRef<jdoubleArray> double_array,
                                   std::vector<double>* out) {
  DCHECK(out);
  size_t len = double_array.GetSize(env);
  out->resize(len);
  double_array.CopyTo(env, out->data(), len);
}

void JavaArrayOfByteArrayToStringVector(JNIEnv* env,
                                        jni_zero::JavaRef<jobjectArray> array,
                                        std::vector<std::string>* out) {
  DCHECK(out);
  size_t len = array.GetSize(env);
  out->resize(len);
  for (size_t i = 0; i < len; ++i) {
    jni_zero::ScopedJavaLocalRef<jbyteArray> bytes_array =
        array.GetAs<jbyteArray>(env, i);
    JavaByteArrayToString(env, bytes_array, &(*out)[i]);
  }
}

void JavaArrayOfByteArrayToBytesVector(JNIEnv* env,
                                       jni_zero::JavaRef<jobjectArray> array,
                                       std::vector<std::vector<uint8_t>>* out) {
  DCHECK(out);
  const size_t len = array.GetSize(env);
  out->resize(len);
  for (size_t i = 0; i < len; ++i) {
    jni_zero::ScopedJavaLocalRef<jbyteArray> bytes_array =
        array.GetAs<jbyteArray>(env, i);
    JavaByteArrayToByteVector(env, bytes_array, &(*out)[i]);
  }
}

void Java2dStringArrayTo2dStringVector(
    JNIEnv* env,
    jni_zero::JavaRef<jobjectArray> array,
    std::vector<std::vector<std::u16string>>* out) {
  DCHECK(out);
  size_t len = array.GetSize(env);
  out->resize(len);
  for (size_t i = 0; i < len; ++i) {
    jni_zero::ScopedJavaLocalRef<jobjectArray> strings_array =
        array.GetAs<jobjectArray>(env, i);
    (*out)[i].clear();
    AppendJavaStringArrayToStringVector(env, strings_array, &(*out)[i]);
  }
}

void Java2dStringArrayTo2dStringVector(
    JNIEnv* env,
    jni_zero::JavaRef<jobjectArray> array,
    std::vector<std::vector<std::string>>* out) {
  DCHECK(out);
  size_t len = array.GetSize(env);
  out->resize(len);
  for (size_t i = 0; i < len; ++i) {
    jni_zero::ScopedJavaLocalRef<jobjectArray> strings_array =
        array.GetAs<jobjectArray>(env, i);
    (*out)[i].clear();
    AppendJavaStringArrayToStringVector(env, strings_array, &(*out)[i]);
  }
}

void JavaArrayOfIntArrayToIntVector(JNIEnv* env,
                                    jni_zero::JavaRef<jobjectArray> array,
                                    std::vector<std::vector<int>>* out) {
  DCHECK(out);
  size_t len = array.GetSize(env);
  out->resize(len);
  for (size_t i = 0; i < len; ++i) {
    jni_zero::ScopedJavaLocalRef<jintArray> int_array =
        array.GetAs<jintArray>(env, i);
    JavaIntArrayToIntVector(env, int_array, &(*out)[i]);
  }
}

}  // namespace base::android
