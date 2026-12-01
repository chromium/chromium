// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// IWYU pragma: private, include "third_party/jni_zero/jni_zero.h"

#ifndef JNI_ZERO_COMMON_APIS_H_
#define JNI_ZERO_COMMON_APIS_H_

#include <jni.h>
#include <stdint.h>

#include "third_party/jni_zero/java_refs.h"
#include "third_party/jni_zero/type_conversions.h"

namespace jni_zero {

// A wrapper around NewStringUTF(), so technically accepts MUTF-8.
ScopedJavaLocalRef<jstring> NewAsciiString(JNIEnv* env, const char* str);

// Wraps Collection.toArray().
ScopedJavaLocalRef<jobjectArray> CollectionToArray(
    JNIEnv* env,
    const JavaRef<jobject>& collection);
// Wraps Arrays.asList().
ScopedJavaLocalRef<jobject> ArrayToList(JNIEnv* env,
                                        const JavaRef<jobjectArray>& array);
// Serializes a Map to an array of key/values.
ScopedJavaLocalRef<jobjectArray> MapToArray(JNIEnv* env,
                                            const JavaRef<jobject>& map);
ScopedJavaLocalRef<jobject> ArrayToMap(JNIEnv* env,
                                       const JavaRef<jobjectArray>& array);

//
// java.lang.Runnable
//

// Does not accept "env" to allow it to be used with base::Bind(), and do not
// offer such an overload to not make &RunRunnable hard to work with.
void RunRunnable(const JavaRef<>& runnable);

//
// java.util.List
//

ScopedJavaLocalRef<jobject> ListGet(JNIEnv* env,
                                    const JavaRef<jobject>& list,
                                    int32_t idx);

ScopedJavaLocalRef<jobject> ListSet(JNIEnv* env,
                                    const JavaRef<jobject>& list,
                                    int32_t idx,
                                    const JavaRef<jobject>& value);
// Helper that calls ToJniType on the value before calling ListSet.
template <typename V>
  requires(!IsJavaRef<V>)
inline ScopedJavaLocalRef<jobject> ListSet(JNIEnv* env,
                                           const JavaRef<jobject>& list,
                                           int32_t idx,
                                           const V& value) {
  return ListSet(env, list, idx, ToJniType(env, value));
}

//
// java.util.Collection
//
bool CollectionAdd(JNIEnv* env,
                   const JavaRef<jobject>& collection,
                   const JavaRef<jobject>& value);
// Helper that calls ToJniType on the value before calling CollectionAdd.
template <typename V>
  requires(!IsJavaRef<V>)
inline ScopedJavaLocalRef<jobject>
CollectionAdd(JNIEnv* env, const JavaRef<jobject>& collection, const V& value) {
  return CollectionAdd(env, collection, ToJniType(env, value));
}

bool CollectionRemove(JNIEnv* env,
                      const JavaRef<jobject>& collection,
                      const JavaRef<jobject>& value);

void CollectionClear(JNIEnv* env, const JavaRef<jobject>& collection);

bool CollectionContains(JNIEnv* env,
                        const JavaRef<jobject>& collection,
                        const JavaRef<jobject>& value);

int32_t CollectionSize(JNIEnv* env, const JavaRef<jobject>& collection);

//
// java.util.Map
//

ScopedJavaLocalRef<jobject> MapGet(JNIEnv* env,
                                   const JavaRef<jobject>& map,
                                   const JavaRef<jobject>& key);

ScopedJavaLocalRef<jobject> MapPut(JNIEnv* env,
                                   const JavaRef<jobject>& map,
                                   const JavaRef<jobject>& key,
                                   const JavaRef<jobject>& value);

// Helper that calls ToJniType on the key and value before calling MapPut.
template <typename K, typename V>
  requires(!IsJavaRef<K> || !IsJavaRef<V>)
inline ScopedJavaLocalRef<jobject> MapPut(JNIEnv* env,
                                          const JavaRef<jobject>& map,
                                          const K& key,
                                          const V& value) {
  return MapPut(env, map, ToJniType(env, key), ToJniType(env, value));
}

bool MapContainsKey(JNIEnv* env,
                    const JavaRef<jobject>& map,
                    const JavaRef<jobject>& key);

ScopedJavaLocalRef<jobject> MapRemove(JNIEnv* env,
                                      const JavaRef<jobject>& map,
                                      const JavaRef<jobject>& key);

int32_t MapSize(JNIEnv* env, const JavaRef<jobject>& map);
//
// Boxed types
//
bool FromJavaBoolean(JNIEnv* env, const JavaRef<jobject>& val);

ScopedJavaLocalRef<jobject> ToJavaBoolean(JNIEnv* env, bool val);

int32_t FromJavaInteger(JNIEnv* env, const JavaRef<jobject>& val);

ScopedJavaLocalRef<jobject> ToJavaInteger(JNIEnv* env, int32_t val);

int64_t FromJavaLong(JNIEnv* env, const JavaRef<jobject>& val);

ScopedJavaLocalRef<jobject> ToJavaLong(JNIEnv* env, int64_t val);

float FromJavaFloat(JNIEnv* env, const JavaRef<jobject>& val);

ScopedJavaLocalRef<jobject> ToJavaFloat(JNIEnv* env, float val);

double FromJavaDouble(JNIEnv* env, const JavaRef<jobject>& val);

ScopedJavaLocalRef<jobject> ToJavaDouble(JNIEnv* env, double val);

//
// android.os.Process
//

bool ProcessIsIsolated(JNIEnv* env);

//
// java.nio.ByteBuffer
//

// This returns nullptr in the case of an exception.
ScopedJavaLocalRef<jobject> ByteBufferAllocateDirect(JNIEnv* env, int size);

}  // namespace jni_zero

#endif  // JNI_ZERO_COMMON_APIS_H_
