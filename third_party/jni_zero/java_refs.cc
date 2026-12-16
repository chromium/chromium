// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/jni_zero/java_refs.h"

#include <type_traits>

namespace jni_zero {

static_assert(sizeof(ScopedJavaLocalRef<jobject>) == sizeof(jobject));
static_assert(sizeof(ScopedJavaGlobalRef<jobject>) == sizeof(jobject));
static_assert(
    std::is_nothrow_move_constructible_v<ScopedJavaLocalRef<jobject>>);
static_assert(
    std::is_nothrow_move_constructible_v<ScopedJavaGlobalRef<jobject>>);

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

}  // namespace internal

// static
void ScopedJavaLocalFrame::ResetChunkImpl(JNIEnv* env) {
  env->PopLocalFrame(nullptr);
  internal::PushLocalFrame(env, kChunkCapacity);
}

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

ScopedJavaGlobalWeakRef::ScopedJavaGlobalWeakRef(
    const ScopedJavaGlobalWeakRef& orig) {
  Assign(orig);
}

ScopedJavaGlobalWeakRef::ScopedJavaGlobalWeakRef(JNIEnv* env,
                                                 JavaRef<jobject> obj)
    : obj_(env->NewWeakGlobalRef(obj.obj())) {}

void ScopedJavaGlobalWeakRef::reset() {
  if (obj_) {
    internal::GetThreadEnv()->DeleteWeakGlobalRef(obj_);
    obj_ = nullptr;
  }
}

ScopedJavaLocalRef<jobject> ScopedJavaGlobalWeakRef::get(JNIEnv* env) const {
  jobject real = obj_ ? real = env->NewLocalRef(obj_) : nullptr;
  return jni_zero::AdoptRef(env, real);
}

void ScopedJavaGlobalWeakRef::Assign(const ScopedJavaGlobalWeakRef& other) {
  if (&other == this) {
    return;
  }

  JNIEnv* env = internal::GetThreadEnv();
  if (obj_) {
    env->DeleteWeakGlobalRef(obj_);
  }

  obj_ = other.obj_ ? env->NewWeakGlobalRef(other.obj_) : nullptr;
}

}  // namespace jni_zero
