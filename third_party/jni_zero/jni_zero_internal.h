// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef JNI_ZERO_JNI_ZERO_INTERNAL_H
#define JNI_ZERO_JNI_ZERO_INTERNAL_H

#include <jni.h>

#include <atomic>
#include <cstdarg>
#include <cstdint>
#include <type_traits>
#include <utility>  // for std::forward

#include "third_party/jni_zero/compiler_specific.h"
#include "third_party/jni_zero/default_conversions.h"
#include "third_party/jni_zero/jni_export.h"
#include "third_party/jni_zero/jni_zero.h"
#include "third_party/jni_zero/logging.h"

namespace jni_zero::internal {

extern RawPtrWrapFn g_raw_ptr_wrap_fn;
extern RawPtrReleaseFn g_raw_ptr_release_fn;

inline jlong WrapRawPtr(jlong ptr) {
  if (ptr && g_raw_ptr_wrap_fn) {
    g_raw_ptr_wrap_fn(static_cast<uintptr_t>(ptr));
  }
  return ptr;
}

ScopedJavaLocalRef<jobject> CreateJavaJniPtr(JNIEnv* env, jlong ptr);

// Generated glue wraps the description of the method that hands a pointer to
// Java in this, so that leak reports can name it without the strings ending up
// in release binaries.
#if JNI_ZERO_DCHECK_IS_ON()
#define JNI_ZERO_SAFE_PTR_CONTEXT(context) context
#else
#define JNI_ZERO_SAFE_PTR_CONTEXT(context) nullptr
#endif

// |creation_context| is appended to LifetimeAssert failures for the created
// object. @CalledByNative glue sets it because the Java stack at creation time
// ends at the outermost Java->native call rather than at the method that
// received the pointer.
ScopedJavaLocalRef<jobject> CreateJavaJniUniquePtr(
    JNIEnv* env,
    jlong ptr,
    jlong deleter,
    const char* creation_context = nullptr);

ScopedJavaLocalRef<jobject> CreateJavaJniRawPtr(
    JNIEnv* env,
    jlong ptr,
    const char* creation_context = nullptr);

void ReleaseJavaJniPtr(JNIEnv* env, JavaRef<jobject> obj);

jlong GetJavaJniPtrRawValue(JNIEnv* env, JavaRef<jobject> obj);

inline void HandleRegistrationError(JNIEnv* env,
                                    jclass clazz,
                                    const char* filename) {
  JNI_ZERO_ELOG("RegisterNatives failed in %s", filename);
}

// A 32 bit number could be an address on stack. Random 64 bit marker on the
// stack is much less likely to be present on stack.
inline constexpr uint64_t kJniStackMarkerValue = 0xbdbdef1bebcade1b;

// The method will initialize |atomic_class_id| to contain a global ref to the
// class. And will return that ref on subsequent calls.
// CHECKS that the class lookup succeeds.
jclass LazyGetClass(JNIEnv* env,
                    const char* class_name,
                    std::atomic<jclass>* atomic_class_id);

jclass GetClassInternal(JNIEnv* env, const char* class_name);

// This class is a wrapper for JNIEnv Get(Static)FieldID.
class FieldID {
 public:
  enum Type {
    TYPE_STATIC,
    TYPE_INSTANCE,
  };

  // Returns the field ID for the field with the specified name and signature.
  // This method triggers a fatal assertion if the field could not be found.
  template <Type type>
  static jfieldID Get(JNIEnv* env,
                      jclass clazz,
                      const char* field_name,
                      const char* jni_signature);

  // The caller is responsible to zero-initialize |atomic_field_id|.
  // It's fine to simultaneously call this on multiple threads referencing the
  // same |atomic_field_id|.
  template <Type type>
  static jfieldID LazyGet(JNIEnv* env,
                          jclass clazz,
                          const char* field_name,
                          const char* jni_signature,
                          std::atomic<jfieldID>* atomic_field_id);
};

template <FieldID::Type type>
inline void InitializeFieldID(JNIEnv* env,
                              jclass clazz,
                              const char* field_name,
                              const char* jni_signature,
                              std::atomic<jfieldID>* atomic_field_id) {
  FieldID::LazyGet<type>(env, clazz, field_name, jni_signature,
                         atomic_field_id);
}

// Returns a shared jmethodID cache slot for the |kIndex|-th method of
// |ErasedClass| so generic wrapper instantiations share one lookup and remain
// ICF-mergeable.
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunique-object-duplication"
template <typename ErasedClass, int kIndex>
inline std::atomic<jmethodID>* CachedMethodId() {
  // Function-local static rather than an inline variable so uncalled methods
  // (e.g. from-jar wrappers) do not emit .bss symbols.
  static std::atomic<jmethodID> cached_method_id(nullptr);
  return &cached_method_id;
}
#pragma clang diagnostic pop

struct CalledByNativeDescriptor {
  uint16_t class_index;
  uint16_t name_offset;
  uint32_t descriptor_offset;
};

// Tables used for CalledByNative multiplexing. These will exist only when
// enable_jni_multiplexing=true, and are defined by the generate_final_jni()
// target.
extern const char kClassNameStringPool[];
extern const char kMethodNameStringPool[];
extern const char kDescriptorStringPool[];
extern const uint16_t kClassNameOffsets[];
extern std::atomic<jclass> cached_jclasses[];
extern const CalledByNativeDescriptor kCbnDescriptors[];
extern std::atomic<jmethodID> cached_method_ids[];

inline jclass LazyGetClassMuxed(JNIEnv* env, uint16_t class_index) {
  // SAFETY: class_index is a bounded constant generated by jni_zero.
  jclass ret = JNI_ZERO_UNSAFE_BUFFERS(
      cached_jclasses[class_index].load(std::memory_order_acquire));
  if (ret == nullptr) {
    uint16_t offset = JNI_ZERO_UNSAFE_BUFFERS(kClassNameOffsets[class_index]);
    const char* class_name =
        JNI_ZERO_UNSAFE_BUFFERS(&kClassNameStringPool[offset]);
    return JNI_ZERO_UNSAFE_BUFFERS(
        LazyGetClass(env, class_name, &cached_jclasses[class_index]));
  }
  return ret;
}

// Context about the JNI call with exception checked to be stored in stack.
template <bool checked>
class JniJavaCallContext {
 public:
  JNI_ZERO_ALWAYS_INLINE JniJavaCallContext() {
// TODO(ssid): Implement for other architectures.
#if defined(__arm__) || defined(__aarch64__)
    // This assumes that this method does not increment the stack pointer.
    asm volatile("mov %0, sp" : "=r"(sp_));
#else
    sp_ = 0;
#endif
  }

  // Force no inline to reduce code size.
  template <MethodID::Type type>
  JNI_ZERO_NEVER_INLINE void Init(JNIEnv* env,
                                  jclass clazz,
                                  const char* method_name,
                                  const char* jni_signature,
                                  std::atomic<jmethodID>* atomic_method_id) {
    env_ = env;
    clazz_ = clazz;
    JNI_ZERO_DCHECK(clazz_);

    // marker_ is volatile to prevent the compiler from optimizing out this
    // write, which is scanned on the stack by crash reporting tools.
    marker_ = kJniStackMarkerValue;
    // Gets PC of the calling function.
    pc_ = reinterpret_cast<uintptr_t>(__builtin_return_address(0));

    method_id_ = MethodID::LazyGet<type>(env, clazz, method_name, jni_signature,
                                         atomic_method_id);
  }

  template <MethodID::Type type>
  JNI_ZERO_NEVER_INLINE void InitMuxed(JNIEnv* env, uint16_t index) {
    env_ = env;

    // marker_ is volatile to prevent the compiler from optimizing out this
    // write, which is scanned on the stack by crash reporting tools.
    marker_ = kJniStackMarkerValue;
    // Gets PC of the calling function.
    pc_ = reinterpret_cast<uintptr_t>(__builtin_return_address(0));

    // SAFETY: index and string pool offsets are bounded constants generated
    // by the jni_zero toolchain from registration tables.
    const auto& desc = JNI_ZERO_UNSAFE_BUFFERS(kCbnDescriptors[index]);
    clazz_ = LazyGetClassMuxed(env, desc.class_index);
    JNI_ZERO_DCHECK(clazz_);
    method_id_ = JNI_ZERO_UNSAFE_BUFFERS(
        cached_method_ids[index].load(std::memory_order_acquire));
    if (method_id_ == nullptr) {
      const char* method_name =
          JNI_ZERO_UNSAFE_BUFFERS(&kMethodNameStringPool[desc.name_offset]);
      const char* jni_signature = JNI_ZERO_UNSAFE_BUFFERS(
          &kDescriptorStringPool[desc.descriptor_offset]);
      method_id_ = MethodID::Get<type>(env, clazz_, method_name, jni_signature);
      JNI_ZERO_UNSAFE_BUFFERS(cached_method_ids[index].store(
          method_id_, std::memory_order_release));
    }
  }

  JNI_ZERO_NEVER_INLINE ~JniJavaCallContext() {
    // Reset to prevent spurious marker finds in stack scans. Volatile ensures
    // the compiler does not optimize this out as a dead store.
    marker_ = 0;
    if (checked) {
      CheckException(env_);
    }
  }

  jmethodID method_id() const { return method_id_; }
  jclass clazz() const { return clazz_; }

 private:
  volatile uint64_t marker_;
  uintptr_t sp_;
  uintptr_t pc_;
  JNIEnv* env_;
  jclass clazz_;
  jmethodID method_id_;
};

// Combines JniJavaCallContext::InitMuxed, env->Call*MethodV, and
// ~JniJavaCallContext into a single out-of-line variadic helper per JNI return
// type. This avoids allocating JniJavaCallContext and spilling arguments across
// InitMuxed at every @CalledByNative call site.
// |index| is uint32_t (not uint16_t) because passing a promoted type as the
// last fixed parameter before `...` is UB under va_start (-Wvarargs).
template <bool checked, auto CallFn>
JNI_ZERO_NEVER_INLINE auto CallInstanceMethodMuxed(JNIEnv* env,
                                                   jobject obj,
                                                   uint32_t index,
                                                   ...) {
  JniJavaCallContext<checked> call_context;
  call_context.template InitMuxed<MethodID::TYPE_INSTANCE>(
      env, static_cast<uint16_t>(index));
  va_list args;
  va_start(args, index);
  if constexpr (std::is_void_v<decltype((env->*CallFn)(
                    obj, call_context.method_id(), args))>) {
    (env->*CallFn)(obj, call_context.method_id(), args);
    va_end(args);
  } else {
    auto ret = (env->*CallFn)(obj, call_context.method_id(), args);
    va_end(args);
    return ret;
  }
}

template <bool checked, MethodID::Type type, auto CallFn>
JNI_ZERO_NEVER_INLINE auto CallStaticMethodMuxed(JNIEnv* env,
                                                 uint32_t index,
                                                 ...) {
  JniJavaCallContext<checked> call_context;
  call_context.template InitMuxed<type>(env, static_cast<uint16_t>(index));
  va_list args;
  va_start(args, index);
  if constexpr (std::is_void_v<decltype((env->*CallFn)(
                    call_context.clazz(), call_context.method_id(), args))>) {
    (env->*CallFn)(call_context.clazz(), call_context.method_id(), args);
    va_end(args);
  } else {
    auto ret =
        (env->*CallFn)(call_context.clazz(), call_context.method_id(), args);
    va_end(args);
    return ret;
  }
}

}  // namespace jni_zero::internal

#endif  // JNI_ZERO_JNI_ZERO_INTERNAL_H
