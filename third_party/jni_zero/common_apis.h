// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// IWYU pragma: private, include "third_party/jni_zero/jni_zero.h"

#ifndef JNI_ZERO_COMMON_APIS_H_
#define JNI_ZERO_COMMON_APIS_H_

#include <jni.h>
#include <stddef.h>
#include <stdint.h>

#include <concepts>
#include <span>
#include <utility>

#include "third_party/jni_zero/java_refs.h"
#include "third_party/jni_zero/type_conversions.h"

// IWYU pragma: begin_exports
#include "third_party/jni_zero/system_jni/Boolean_shared_jni.h"
#include "third_party/jni_zero/system_jni/Collection_shared_jni.h"
#include "third_party/jni_zero/system_jni/Double_shared_jni.h"
#include "third_party/jni_zero/system_jni/Float_shared_jni.h"
#include "third_party/jni_zero/system_jni/Integer_shared_jni.h"
#include "third_party/jni_zero/system_jni/List_shared_jni.h"
#include "third_party/jni_zero/system_jni/Long_shared_jni.h"
#include "third_party/jni_zero/system_jni/Map_shared_jni.h"
#include "third_party/jni_zero/system_jni/Runnable_shared_jni.h"
#include "third_party/jni_zero/system_jni/Set_shared_jni.h"
#include "third_party/jni_zero/system_jni_unchecked_exceptions/ByteBuffer_shared_jni.h"
// IWYU pragma: end_exports

namespace jni_zero {

namespace internal {

template <typename T>
struct _JCollectionElementType {
  using type = void;
};

template <typename T>
struct _JCollectionElementType<JCollection<T>> {
  using type = T;
};

template <typename T>
struct _JCollectionElementType<JList<T>> {
  using type = T;
};

template <typename T>
struct _JCollectionElementType<JSet<T>> {
  using type = T;
};

template <typename T>
concept IsJCollectionLike =
    IsJobject<typename _JCollectionElementType<T>::type>;

template <typename T>
concept IsJList =
    IsJCollectionLike<T> &&
    std::same_as<T, JList<typename _JCollectionElementType<T>::type>>;

template <typename T>
concept IsJCollection =
    IsJCollectionLike<T> &&
    std::same_as<T, JCollection<typename _JCollectionElementType<T>::type>>;

template <typename T>
struct _JMapTypes {
  static constexpr bool value = false;
};

template <typename K, typename V>
struct _JMapTypes<JMap<K, V>> {
  static constexpr bool value = true;
  using key_type = K;
  using value_type = V;
};

template <typename T>
concept IsJMap = _JMapTypes<T>::value;

}  // namespace internal

// A wrapper around NewStringUTF(), so technically accepts MUTF-8.
ScopedJavaLocalRef<jstring> NewAsciiString(JNIEnv* env, const char* str);

// Wraps Collection.toArray().
ScopedJavaLocalRef<jobjectArray> CollectionToArray(JNIEnv* env,
                                                   JavaRef<jobject> collection);
// Wraps Arrays.asList().
ScopedJavaLocalRef<jobject> ArrayToList(JNIEnv* env,
                                        JavaRef<jobjectArray> array);
// Serializes a Map to an array of key/values.
ScopedJavaLocalRef<jobjectArray> MapToArray(JNIEnv* env, JavaRef<jobject> map);
ScopedJavaLocalRef<jobject> ArrayToMap(JNIEnv* env,
                                       JavaRef<jobjectArray> array);

//
// java.lang.Runnable
//

// Does not accept "env" to allow it to be used with base::Bind(), and do not
// offer such an overload to not make &RunRunnable hard to work with.
void RunRunnable(JavaRef<JRunnable> runnable);

//
// java.util.List
//

ScopedJavaLocalRef<jobject> ListGet(JNIEnv* env,
                                    JavaRef<jobject> list,
                                    int32_t idx);

ScopedJavaLocalRef<jobject> ListSet(JNIEnv* env,
                                    JavaRef<jobject> list,
                                    int32_t idx,
                                    JavaRef<jobject> value);
// Typed helper that calls internal::ToJniArg<T> on the value before calling
// ListSet.
template <IsJavaRef RefType, typename V>
  requires internal::IsJList<typename RefType::JavaType>
inline ScopedJavaLocalRef<typename internal::_JCollectionElementType<
    typename RefType::JavaType>::type>
ListSet(JNIEnv* env, const RefType& list, int32_t idx, V&& value) {
  internal::AssumeThreadEnv(env);
  using T = typename internal::_JCollectionElementType<
      typename RefType::JavaType>::type;
  return ListSet(env, list.template As<jobject>(), idx,
                 internal::ToJniArg<T>(std::forward<V>(value)))
      .template As<T>();
}

//
// java.util.Collection
//
bool CollectionAdd(JNIEnv* env,
                   JavaRef<jobject> collection,
                   JavaRef<jobject> value);
// Typed helper that calls internal::ToJniArg<T> on the value before calling
// CollectionAdd.
template <IsJavaRef RefType, typename V>
  requires internal::IsJCollectionLike<typename RefType::JavaType>
inline bool CollectionAdd(JNIEnv* env, const RefType& collection, V&& value) {
  internal::AssumeThreadEnv(env);
  using T = typename internal::_JCollectionElementType<
      typename RefType::JavaType>::type;
  return CollectionAdd(env, collection.template As<jobject>(),
                       internal::ToJniArg<T>(std::forward<V>(value)));
}

bool CollectionRemove(JNIEnv* env,
                      JavaRef<jobject> collection,
                      JavaRef<jobject> value);

void CollectionClear(JNIEnv* env, JavaRef<jobject> collection);

bool CollectionContains(JNIEnv* env,
                        JavaRef<jobject> collection,
                        JavaRef<jobject> value);

int32_t CollectionSize(JNIEnv* env, JavaRef<jobject> collection);

//
// java.util.Map
//

ScopedJavaLocalRef<jobject> MapGet(JNIEnv* env,
                                   JavaRef<jobject> map,
                                   JavaRef<jobject> key);

ScopedJavaLocalRef<jobject> MapPut(JNIEnv* env,
                                   JavaRef<jobject> map,
                                   JavaRef<jobject> key,
                                   JavaRef<jobject> value);

// Typed helper that calls internal::ToJniArg<JK>/<JV> on the key and value
// before calling MapPut.
template <IsJavaRef RefType, typename K, typename V>
  requires internal::IsJMap<typename RefType::JavaType>
inline ScopedJavaLocalRef<
    typename internal::_JMapTypes<typename RefType::JavaType>::value_type>
MapPut(JNIEnv* env, const RefType& map, K&& key, V&& value) {
  internal::AssumeThreadEnv(env);
  using JK =
      typename internal::_JMapTypes<typename RefType::JavaType>::key_type;
  using JV =
      typename internal::_JMapTypes<typename RefType::JavaType>::value_type;
  return MapPut(env, map.template As<jobject>(),
                internal::ToJniArg<JK>(std::forward<K>(key)),
                internal::ToJniArg<JV>(std::forward<V>(value)))
      .template As<JV>();
}

bool MapContainsKey(JNIEnv* env, JavaRef<jobject> map, JavaRef<jobject> key);

ScopedJavaLocalRef<jobject> MapRemove(JNIEnv* env,
                                      JavaRef<jobject> map,
                                      JavaRef<jobject> key);

int32_t MapSize(JNIEnv* env, JavaRef<jobject> map);

//
// Boxed types
//
template <>
struct FromJniTrait<bool, JBoolean> {
  static bool Convert(JNIEnv* env, JavaRef<JBoolean> val);
};

template <>
struct ToJniTrait<JBoolean, bool> {
  static ScopedJavaLocalRef<JBoolean> Convert(JNIEnv* env, bool val);
};

template <>
struct FromJniTrait<int32_t, JInteger> {
  static int32_t Convert(JNIEnv* env, JavaRef<JInteger> val);
};

template <>
struct ToJniTrait<JInteger, int32_t> {
  static ScopedJavaLocalRef<JInteger> Convert(JNIEnv* env, int32_t val);
};

template <>
struct FromJniTrait<int64_t, JLong> {
  static int64_t Convert(JNIEnv* env, JavaRef<JLong> val);
};

template <>
struct ToJniTrait<JLong, int64_t> {
  static ScopedJavaLocalRef<JLong> Convert(JNIEnv* env, int64_t val);
};

template <>
struct FromJniTrait<float, JFloat> {
  static float Convert(JNIEnv* env, JavaRef<JFloat> val);
};

template <>
struct ToJniTrait<JFloat, float> {
  static ScopedJavaLocalRef<JFloat> Convert(JNIEnv* env, float val);
};

template <>
struct FromJniTrait<double, JDouble> {
  static double Convert(JNIEnv* env, JavaRef<JDouble> val);
};

template <>
struct ToJniTrait<JDouble, double> {
  static ScopedJavaLocalRef<JDouble> Convert(JNIEnv* env, double val);
};

//
// android.os.Process
//

bool ProcessIsIsolated(JNIEnv* env);

//
// java.nio.ByteBuffer
//

// Allocates a Java-owned direct ByteBuffer via ByteBuffer.allocateDirect().
// Crashes if `capacity` does not fit in int32_t. On a Java exception (e.g.
// OutOfMemoryError), calls CheckException() by default, or clears the exception
// and returns nullptr when `return_null_on_failure` is true.
ScopedJavaLocalRef<JByteBuffer> NewDirectByteBuffer(
    JNIEnv* env,
    size_t capacity,
    bool return_null_on_failure = false);

// Allocates a Java-owned direct ByteBuffer and copies `data` into it. Crashes
// if `data.size()` does not fit in int32_t. On a Java exception (e.g.
// OutOfMemoryError), calls CheckException() by default, or clears the exception
// and returns nullptr when `return_null_on_failure` is true.
ScopedJavaLocalRef<JByteBuffer> NewDirectByteBufferCopying(
    JNIEnv* env,
    std::span<const uint8_t> data,
    bool return_null_on_failure = false);

// Wraps JNIEnv::NewDirectByteBuffer() around caller-owned memory without
// copying. Crashes if `capacity` does not fit in int32_t or if `address` is
// null with non-zero `capacity`, and calls CheckException() on Java exceptions.
// The returned ByteBuffer is writable, and the caller must keep the backing
// memory valid for as long as the ByteBuffer may be accessed.
ScopedJavaLocalRef<JByteBuffer> NewDirectByteBufferNoCopy(JNIEnv* env,
                                                          void* address,
                                                          size_t capacity);
inline ScopedJavaLocalRef<JByteBuffer> NewDirectByteBufferNoCopy(
    JNIEnv* env,
    std::span<uint8_t> data) {
  return NewDirectByteBufferNoCopy(env, data.data(), data.size());
}

}  // namespace jni_zero

#endif  // JNI_ZERO_COMMON_APIS_H_
