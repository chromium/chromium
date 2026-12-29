// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/jni_zero/java_refs.h"

#include <type_traits>

namespace jni_zero {

static_assert(sizeof(ScopedJavaLocalRef<jobject>) == sizeof(jobject));
static_assert(sizeof(ScopedJavaGlobalRef<jobject>) == sizeof(jobject));
static_assert(sizeof(ScopedJavaGlobalWeakRef<jobject>) == sizeof(jweak));
static_assert(
    std::is_nothrow_move_constructible_v<ScopedJavaLocalRef<jobject>>);
static_assert(
    std::is_nothrow_move_constructible_v<ScopedJavaGlobalRef<jobject>>);
static_assert(
    std::is_nothrow_move_constructible_v<ScopedJavaGlobalWeakRef<jobject>>);

namespace {
// LINT.IfChange(kDefaultLocalFrameCapacity)
const int kDefaultLocalFrameCapacity = 16;
// LINT.ThenChange(//third_party/jni_zero/codegen/called_by_native_header.py:kDefaultLocalFrameCapacity)
}  // namespace

namespace internal {

void PushLocalFrame(JNIEnv* env) {
  PushLocalFrame(env, kDefaultLocalFrameCapacity);
}

void PushLocalFrame(JNIEnv* env, int capacity) {
  int failed = env->PushLocalFrame(capacity);
  if (failed) [[unlikely]] {
    // Must abort so a subsequent PopLocalFrame() does not pop the caller's
    // frame.
    JNI_ZERO_IMMEDIATE_CRASH();
  }
}

void PopLocalFrame(JNIEnv* env) {
  env->PopLocalFrame(nullptr);
}

jobject PopLocalFrame(JNIEnv* env, jobject result) {
  return env->PopLocalFrame(result);
}

void ResetLocalFrameChunk(JNIEnv* env) {
  env->PopLocalFrame(nullptr);
  PushLocalFrame(env, ScopedJavaLocalFrame::kChunkCapacity);
}

}  // namespace internal

#if JNI_ZERO_DCHECK_IS_ON()
// static
void internal::JavaRefBase<jobject>::ValidateRef(JNIEnv* env, jobject obj) {
  if (obj) {
    JNI_ZERO_DCHECK(env);
    if (!env->ExceptionCheck()) {
      JNI_ZERO_DCHECK(env->GetObjectRefType(obj) != JNIInvalidRefType);
    }
  }
}
#endif

// static
jobject internal::JavaRefBase<jobject>::NewLocalRef(JNIEnv* env, jobject obj) {
  return obj ? env->NewLocalRef(obj) : nullptr;
}

// static
void internal::JavaRefBase<jobject>::ReleaseLocalRef(JNIEnv* env,
                                                     jobject obj) noexcept {
#if JNI_ZERO_DCHECK_IS_ON()
  if (!env->ExceptionCheck()) {
    JNI_ZERO_DCHECK(env->GetObjectRefType(obj) == JNILocalRefType);
  }
#endif
  env->DeleteLocalRef(obj);
}

// static
jobject internal::JavaRefBase<jobject>::NewGlobalRef(JNIEnv* env, jobject obj) {
  return obj ? env->NewGlobalRef(obj) : nullptr;
}

// static
void internal::JavaRefBase<jobject>::ReleaseGlobalRef(JNIEnv* env,
                                                      jobject obj) noexcept {
  env->DeleteGlobalRef(obj);
}

void internal::JavaRefBase<jobject>::SetNewLocalRef(JNIEnv* env, jobject obj) {
  if (obj) {
    obj = env->NewLocalRef(obj);
  }
  if (obj_) {
    ReleaseLocalRef(env, obj_);
  }
  obj_ = obj;
}

void internal::JavaRefBase<jobject>::SetNewGlobalRef(JNIEnv* env, jobject obj) {
  if (obj) {
    obj = env->NewGlobalRef(obj);
  }
  if (obj_) {
    env->DeleteGlobalRef(obj_);
  }
  obj_ = obj;
}

jweak internal::NewWeakGlobalRef(JNIEnv* env, jobject obj) {
  return obj ? env->NewWeakGlobalRef(obj) : nullptr;
}

void internal::ReleaseWeakGlobalRef(jweak obj) noexcept {
  if (obj) {
    GetThreadEnv()->DeleteWeakGlobalRef(obj);
  }
}

jobject internal::NewLocalRefFromWeak(JNIEnv* env, jweak obj) {
  return obj ? env->NewLocalRef(obj) : nullptr;
}

void internal::AssignWeakGlobalRef(jweak& dst, jweak src) {
  // Handles both self-assignment (each live instance uniquely owns its jweak)
  // and empty-to-empty copies without calling GetThreadEnv() when no JVM is
  // initialized.
  if (dst == src) {
    return;
  }

  JNIEnv* env = GetThreadEnv();
  jweak new_ref = src ? env->NewWeakGlobalRef(src) : nullptr;
  if (dst) {
    env->DeleteWeakGlobalRef(dst);
  }
  dst = new_ref;
}

}  // namespace jni_zero
