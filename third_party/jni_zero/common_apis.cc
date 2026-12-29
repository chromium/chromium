// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/jni_zero/common_apis.h"

#include <cstring>
#include <utility>

#include "third_party/jni_zero/generate_jni/CommonApis_jni.h"
#include "third_party/jni_zero/jni_unique_ptr.h"
#include "third_party/jni_zero/jni_zero.h"
#include "third_party/jni_zero/jni_zero_internal.h"
#include "third_party/jni_zero/system_jni/Arrays_jni.h"
#include "third_party/jni_zero/system_jni/Boolean_jni.h"
#include "third_party/jni_zero/system_jni/Collection_jni.h"
#include "third_party/jni_zero/system_jni/Double_jni.h"
#include "third_party/jni_zero/system_jni/Float_jni.h"
#include "third_party/jni_zero/system_jni/Integer_jni.h"
#include "third_party/jni_zero/system_jni/List_jni.h"
#include "third_party/jni_zero/system_jni/Long_jni.h"
#include "third_party/jni_zero/system_jni/Map_jni.h"
#include "third_party/jni_zero/system_jni/Process_jni.h"
#include "third_party/jni_zero/system_jni/Runnable_jni.h"
#include "third_party/jni_zero/system_jni_unchecked_exceptions/ByteBuffer_jni.h"

namespace jni_zero {

ScopedJavaLocalRef<jstring> NewAsciiString(JNIEnv* env, const char* str) {
  jstring ret = env->NewStringUTF(str);
  CheckException(env);
  return ScopedJavaLocalRef<jstring>::Adopt(env, ret);
}

ScopedJavaLocalRef<jobjectArray> CollectionToArray(
    JNIEnv* env,
    JavaRef<jobject> collection) {
  return JNI_Collection::Java_Collection_toArray(env, collection);
}

ScopedJavaLocalRef<jobject> ArrayToList(JNIEnv* env,
                                        JavaRef<jobjectArray> array) {
  return JNI_Arrays::Java_Arrays_asList(env, array);
}

ScopedJavaLocalRef<jobjectArray> MapToArray(JNIEnv* env, JavaRef<jobject> map) {
  return Java_CommonApis_mapToArray(env, map);
}

ScopedJavaLocalRef<jobject> ArrayToMap(JNIEnv* env,
                                       JavaRef<jobjectArray> array) {
  return Java_CommonApis_arrayToMap(env, array);
}

//
// java.lang.Runnable
//

void RunRunnable(JavaRef<JRunnable> runnable) {
  JNI_Runnable::Java_Runnable_run(AttachCurrentThread(), runnable);
}

//
// java.util.List
//

ScopedJavaLocalRef<jobject> ListGet(JNIEnv* env,
                                    JavaRef<jobject> list,
                                    int32_t idx) {
  return JNI_List::Java_List_get(env, list, idx);
}

ScopedJavaLocalRef<jobject> ListSet(JNIEnv* env,
                                    JavaRef<jobject> list,
                                    int32_t idx,
                                    JavaRef<jobject> value) {
  return JNI_List::Java_List_set(env, list, idx, value);
}

//
// java.util.Collection
//

bool CollectionAdd(JNIEnv* env,
                   JavaRef<jobject> collection,
                   JavaRef<jobject> value) {
  return JNI_Collection::Java_Collection_add(env, collection, value);
}

bool CollectionRemove(JNIEnv* env,
                      JavaRef<jobject> collection,
                      JavaRef<jobject> value) {
  return JNI_Collection::Java_Collection_remove(env, collection, value);
}

void CollectionClear(JNIEnv* env, JavaRef<jobject> collection) {
  JNI_Collection::Java_Collection_clear(env, collection);
}

bool CollectionContains(JNIEnv* env,
                        JavaRef<jobject> collection,
                        JavaRef<jobject> value) {
  return JNI_Collection::Java_Collection_contains(env, collection, value);
}

int32_t CollectionSize(JNIEnv* env, JavaRef<jobject> collection) {
  return JNI_Collection::Java_Collection_size(env, collection);
}

//
// java.util.Map
//

ScopedJavaLocalRef<jobject> MapGet(JNIEnv* env,
                                   JavaRef<jobject> map,
                                   JavaRef<jobject> key) {
  return JNI_Map::Java_Map_get(env, map, key);
}

ScopedJavaLocalRef<jobject> MapPut(JNIEnv* env,
                                   JavaRef<jobject> map,
                                   JavaRef<jobject> key,
                                   JavaRef<jobject> value) {
  return JNI_Map::Java_Map_put(env, map, key, value);
}

bool MapContainsKey(JNIEnv* env, JavaRef<jobject> map, JavaRef<jobject> key) {
  return JNI_Map::Java_Map_containsKey(env, map, key);
}

ScopedJavaLocalRef<jobject> MapRemove(JNIEnv* env,
                                      JavaRef<jobject> map,
                                      JavaRef<jobject> key) {
  return JNI_Map::Java_Map_remove(env, map, key);
}

int32_t MapSize(JNIEnv* env, JavaRef<jobject> map) {
  return JNI_Map::Java_Map_size(env, map);
}

//
// Boxed types
//

bool FromJniTrait<bool, JBoolean>::Convert(JNIEnv* env, JavaRef<JBoolean> val) {
  return JNI_Boolean::Java_Boolean_booleanValue(env, val);
}

ScopedJavaLocalRef<JBoolean> ToJniTrait<JBoolean, bool>::Convert(JNIEnv* env,
                                                                 bool val) {
  return BooleanJni::valueOf(env, val);
}

int32_t FromJniTrait<int32_t, JInteger>::Convert(JNIEnv* env,
                                                 JavaRef<JInteger> val) {
  return JNI_Integer::Java_Integer_intValue(env, val);
}

ScopedJavaLocalRef<JInteger> ToJniTrait<JInteger, int32_t>::Convert(
    JNIEnv* env,
    int32_t val) {
  return IntegerJni::valueOf(env, val);
}

int64_t FromJniTrait<int64_t, JLong>::Convert(JNIEnv* env, JavaRef<JLong> val) {
  return JNI_Long::Java_Long_longValue(env, val);
}

ScopedJavaLocalRef<JLong> ToJniTrait<JLong, int64_t>::Convert(JNIEnv* env,
                                                              int64_t val) {
  return LongJni::valueOf(env, val);
}

float FromJniTrait<float, JFloat>::Convert(JNIEnv* env, JavaRef<JFloat> val) {
  return JNI_Float::Java_Float_floatValue(env, val);
}

ScopedJavaLocalRef<JFloat> ToJniTrait<JFloat, float>::Convert(JNIEnv* env,
                                                              float val) {
  return FloatJni::valueOf(env, val);
}

double FromJniTrait<double, JDouble>::Convert(JNIEnv* env,
                                              JavaRef<JDouble> val) {
  return JNI_Double::Java_Double_doubleValue(env, val);
}

ScopedJavaLocalRef<JDouble> ToJniTrait<JDouble, double>::Convert(JNIEnv* env,
                                                                 double val) {
  return DoubleJni::valueOf(env, val);
}

//
// android.os.Process
//

bool ProcessIsIsolated(JNIEnv* env) {
  return JNI_Process::Java_Process_isIsolated(env);
}

//
// java.nio.ByteBuffer
//

ScopedJavaLocalRef<JByteBuffer>
NewDirectByteBuffer(JNIEnv* env, size_t capacity, bool return_null_on_failure) {
  // jni_zero builds standalone, so it cannot use base::checked_cast here.
  JNI_ZERO_CHECK(std::in_range<int32_t>(capacity));
  ScopedJavaLocalRef<JByteBuffer> ret =
      ByteBufferJni::allocateDirect(env, static_cast<int32_t>(capacity));
  if (return_null_on_failure) {
    ClearException(env);
  } else {
    CheckException(env);
  }
  return ret;
}

ScopedJavaLocalRef<JByteBuffer> NewDirectByteBufferCopying(
    JNIEnv* env,
    std::span<const uint8_t> data,
    bool return_null_on_failure) {
  ScopedJavaLocalRef<JByteBuffer> ret =
      NewDirectByteBuffer(env, data.size(), return_null_on_failure);
  if (ret && !data.empty()) {
    void* dst = env->GetDirectBufferAddress(ret.obj());
    JNI_ZERO_CHECK(dst != nullptr);
    // SAFETY: `ret` was just allocated by ByteBuffer.allocateDirect() with
    // capacity `data.size()`, `dst` is non-null, `data` is non-empty, and the
    // new buffer cannot overlap `data`.
    JNI_ZERO_UNSAFE_BUFFERS(std::memcpy(dst, data.data(), data.size()));
  }
  return ret;
}

ScopedJavaLocalRef<JByteBuffer> NewDirectByteBufferNoCopy(JNIEnv* env,
                                                          void* address,
                                                          size_t capacity) {
  // java.nio.Buffer capacity is a signed 32-bit int even though
  // JNIEnv::NewDirectByteBuffer() takes jlong.
  JNI_ZERO_CHECK(std::in_range<int32_t>(capacity));
  // ART aborts on a null address with non-zero capacity; check here so
  // OpenJDK/Robolectric fail fast at construction time too.
  JNI_ZERO_CHECK(address != nullptr || capacity == 0);
  jobject buffer =
      env->NewDirectByteBuffer(address, static_cast<jlong>(capacity));
  CheckException(env);
  return AdoptRef(env, static_cast<JByteBuffer>(buffer));
}

static void JNI_CommonApis_DeleteDeleterBasePtr(JNIEnv* env,
                                                int64_t ptr,
                                                int64_t deleter_ptr) {
  JNI_ZERO_DCHECK(ptr != 0);
  JNI_ZERO_DCHECK(deleter_ptr != 0);
  const auto* deleter = reinterpret_cast<const DeleterBase*>(deleter_ptr);
  deleter->Destroy(reinterpret_cast<void*>(ptr));
}

static void JNI_CommonApis_ReleaseRawPtr(JNIEnv* env, int64_t ptr) {
  JNI_ZERO_DCHECK(ptr != 0);
  if (internal::g_raw_ptr_release_fn) {
    internal::g_raw_ptr_release_fn(static_cast<uintptr_t>(ptr));
  }
}

}  // namespace jni_zero

DEFINE_JNI(CommonApis)
