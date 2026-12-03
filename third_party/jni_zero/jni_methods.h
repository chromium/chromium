// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// IWYU pragma: private, include "third_party/jni_zero/jni_zero.h"

#ifndef JNI_ZERO_JNI_METHODS_H_
#define JNI_ZERO_JNI_METHODS_H_

#include <jni.h>

#include <atomic>
#include <string>

#include "third_party/jni_zero/java_refs.h"

namespace jni_zero {

// Initializes the global JVM.
void InitVM(JavaVM* vm);

// Returns the global JVM, or nullptr if it has not been initialized.
JavaVM* GetVM();

// Deprecated: kept for external callers; use `GetVM() != nullptr`.
inline bool IsVMInitialized() {
  return GetVM() != nullptr;
}

// Do not allow any future native->java calls.
// This is necessary in gtest DEATH_TESTS to prevent
// GetJavaStackTraceIfPresent() from accessing a defunct JVM (due to fork()).
// https://crbug.com/1484834
void DisableJvmForTesting();

// Gets or creates the `JNIEnv*` for the current thread. Preserves the
// thread name when attaching (unlike JNI's `AttachCurrentThread()`).
[[nodiscard(
    "Discarded calls may be optimized away; use AttachCurrentThreadWithName() "
    "if only attaching")]] inline JNIEnv*
AttachCurrentThread() {
  return internal::GetThreadEnv();
}

// Same as `AttachCurrentThread()` except uses the given thread name when
// attaching.
JNIEnv* AttachCurrentThreadWithName(const std::string& thread_name);

// Detaches the current thread from VM if it is attached (no-op otherwise).
// Callers that detach and re-attach on the same thread must not call
// `AttachCurrentThread()` both before and after detaching in the same inlined
// function frame.
void DetachCurrentThread();

// Deprecated: kept for external callers; use `DetachCurrentThread()`.
inline void DetachFromVM() {
  DetachCurrentThread();
}

// Sets a callback to be called when an uncaught Java exception occurs during
// a JNI operation or a @CalledByNative method.
void SetExceptionHandler(void (*callback)(JNIEnv*));

// Returns true if an exception is pending in the provided JNIEnv*.
bool HasException(JNIEnv* env);

// If an exception is pending in the provided JNIEnv*, this function clears it
// and returns true.
bool ClearException(JNIEnv* env);

// If there's any pending exception, this function will call the set exception
// handler, or if none are set, it will fatally LOG.
void CheckException(JNIEnv* env);

// Overrides the default classloading logic. The string parameter will be in
// the form "java.lang.String".
void SetClassResolver(jclass (*resolver)(JNIEnv*, const char*));

// When SetClassResolver() is not used, overrides the ClassLoader used for
// resolving java classes.
void SetClassLoader(JNIEnv* env, const JavaRef<jobject>& class_loader);

// Finds the class named |class_name| and returns it.
// Returns null if the class is not found, and leaves the Java exception
// pending. You must call ClearException() if you want to not crash when the
// class is not found.
ScopedJavaLocalRef<jclass> GetClass(JNIEnv* env, const char* class_name);

// This class is a wrapper for JNIEnv Get(Static)MethodID.
class MethodID {
 public:
  enum Type {
    TYPE_STATIC,
    TYPE_INSTANCE,
  };

  // Returns the method ID for the method with the specified name and signature.
  // This method triggers a fatal assertion if the method could not be found.
  template <Type type>
  static jmethodID Get(JNIEnv* env,
                       jclass clazz,
                       const char* method_name,
                       const char* jni_signature);

  // The caller is responsible to zero-initialize |atomic_method_id|.
  // It's fine to simultaneously call this on multiple threads referencing the
  // same |atomic_method_id|.
  template <Type type>
  static jmethodID LazyGet(JNIEnv* env,
                           jclass clazz,
                           const char* method_name,
                           const char* jni_signature,
                           std::atomic<jmethodID>* atomic_method_id);
};
}  // namespace jni_zero

#endif  // JNI_ZERO_JNI_METHODS_H
