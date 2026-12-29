// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/jni_zero/jni_zero.h"

#include <sys/prctl.h>

#include <algorithm>
#include <array>
#include <cassert>
#include <type_traits>

#include "third_party/jni_zero/default_conversions.h"
#include "third_party/jni_zero/generate_jni/JniPtrImpl_jni.h"
#include "third_party/jni_zero/generate_jni/JniRawPtrImpl_jni.h"
#include "third_party/jni_zero/generate_jni/JniUniquePtrImpl_jni.h"
#include "third_party/jni_zero/generate_jni/JniZero_jni.h"
#include "third_party/jni_zero/jni_methods.h"
#include "third_party/jni_zero/jni_zero_internal.h"
#include "third_party/jni_zero/logging.h"
#include "third_party/jni_zero/system_jni_unchecked_exceptions/ClassLoader_jni.h"

#if defined(JNI_ZERO_MULTIPLEXING_ENABLED)
extern const int64_t kJniZeroHashWhole;
extern const int64_t kJniZeroHashPriority;
#endif

// Ensure the types we're using (bool, int32_t, etc) are compatible with the
// types used by jni (jboolean, jint, etc).
static_assert(sizeof(jboolean) == sizeof(bool));
static_assert(alignof(jboolean) <= alignof(bool));
static_assert(std::is_same<jbyte, int8_t>::value);
static_assert(std::is_same<jchar, uint16_t>::value);
static_assert(std::is_same<jshort, int16_t>::value);
static_assert(std::is_same<jint, int32_t>::value);
static_assert(std::is_same<jlong, int64_t>::value);
static_assert(std::is_same<jfloat, float>::value);
static_assert(std::is_same<jdouble, double>::value);

// Make sure our array type aliasing works.
static_assert(std::is_same<JArray<jobject>, jobjectArray>::value);
static_assert(std::is_same<JArray<bool>, jbooleanArray>::value);

namespace jni_zero {
namespace internal {
RawPtrWrapFn g_raw_ptr_wrap_fn = nullptr;
RawPtrReleaseFn g_raw_ptr_release_fn = nullptr;
}  // namespace internal

void SetRawPtrHooks(RawPtrWrapFn wrap_fn, RawPtrReleaseFn release_fn) {
  internal::g_raw_ptr_wrap_fn = wrap_fn;
  internal::g_raw_ptr_release_fn = release_fn;
}

namespace {


// Until we fully migrate base's jni_android, we will maintain a copy of this
// global here and will have base set this variable when it sets its own.
JavaVM* g_jvm = nullptr;

jclass (*g_class_resolver)(JNIEnv*, const char*) = nullptr;

LeakedJavaGlobalRef<JClassLoader> g_class_loader = nullptr;

void (*g_exception_handler_callback)(JNIEnv*) = nullptr;

jclass DefaultClassResolver(JNIEnv* env, const char* class_name) {
  JNI_ZERO_DCHECK(g_class_loader);
  auto j_class_name = jni_zero::AdoptRef(env, env->NewStringUTF(class_name));
  return g_class_loader->loadClass(env, j_class_name).Release();
}

jclass GetClassGlobalRef(JNIEnv* env, jobject obj) {
  return static_cast<jclass>(env->NewGlobalRef(env->GetObjectClass(obj)));
}

ScopedJavaLocalRef<jstring> CreationContextToJava(
    JNIEnv* env,
    const char* creation_context) {
  if (!creation_context) {
    return nullptr;
  }
  return AdoptRef(env, env->NewStringUTF(creation_context));
}

JNIEnv* AttachCurrentThreadImpl(JavaVMAttachArgs* args) {
  JNI_ZERO_DCHECK(g_jvm);
  JNIEnv* env = nullptr;
#if defined(JNI_ZERO_IS_ROBOLECTRIC)
  jint ret = g_jvm->AttachCurrentThread(reinterpret_cast<void**>(&env), args);
#else
  jint ret = g_jvm->AttachCurrentThread(&env, args);
#endif
  JNI_ZERO_CHECK(ret == JNI_OK);
  return env;
}

JNIEnv* AttachCurrentThreadWithNameImpl(const char* name) {
  JavaVMAttachArgs args{
      .version = JNI_VERSION_1_2,
      // SAFETY: `JavaVMAttachArgs::name` is `char*` in `<jni.h>` for C
      // compatibility; `AttachCurrentThread()` only reads the string.
      .name = const_cast<char*>(name),
      .group = nullptr,
  };
  return AttachCurrentThreadImpl(&args);
}

// Tracks whether the current thread has verified/completed JVM attachment so
// subsequent `AttachCurrentThread()` calls can skip slow `JavaVM::GetEnv()`
// while still preserving the OS thread name on first attachment.
constinit thread_local bool g_did_attach = false;

JNI_ZERO_NEVER_INLINE JNIEnv* AttachCurrentThreadSlow() {
  JNI_ZERO_DCHECK(g_jvm);
  JNIEnv* env = nullptr;
  g_jvm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_2);
  if (!env) {
    // 16 is the maximum size for thread names on Android.
    std::array<char, 16> thread_name;
    int err = prctl(PR_GET_NAME, thread_name.data());
    if (err < 0) {
      JNI_ZERO_ELOG("prctl(PR_GET_NAME)");
      env = AttachCurrentThreadImpl(nullptr);
    } else {
      env = AttachCurrentThreadWithNameImpl(thread_name.data());
    }
  }
  g_did_attach = true;
  return env;
}

}  // namespace

void JNI_JniZero_SetJniClassLoader(JNIEnv* env,
                                   jni_zero::JavaRef<jobject> classLoader) {
  SetClassLoader(env, classLoader);
}

jclass g_class_loader_class = nullptr;
jclass g_object_class = nullptr;
jclass g_string_class = nullptr;
LeakedJavaGlobalRef<jstring> g_empty_string = nullptr;
LeakedJavaGlobalRef<jobject> g_empty_list = nullptr;
LeakedJavaGlobalRef<jobject> g_empty_map = nullptr;

namespace internal {

#if JNI_ZERO_DCHECK_IS_ON()
JNI_ZERO_NEVER_INLINE void ValidateThreadEnv(JNIEnv* env) noexcept {
  JNI_ZERO_DCHECK(env);
  if (g_jvm) {
    JNIEnv* current_env = nullptr;
    g_jvm->GetEnv(reinterpret_cast<void**>(&current_env), JNI_VERSION_1_2);
    JNI_ZERO_DCHECK(env == current_env);
  }
}
#endif

// Why `[[gnu::const]]` + `uintptr_t` + `JNI_ZERO_NEVER_INLINE`:
// - Marking `GetThreadEnvRaw()` `[[gnu::const]]` (LLVM `memory(none)`) lets the
//   optimizer CSE repeated `GetThreadEnv()` / `AttachCurrentThread()` calls
//   across opaque JNI/C++ calls, hoist them out of loops, and dead-code-
//   eliminate them when unused or replaced via `AssumeThreadEnv()`. Safe
//   because `AttachCurrentThread()` is `[[nodiscard]]` and production threads
//   only call `DetachCurrentThread()` at thread exit.
// - LLVM's GVN refuses to propagate pointer equality (`GetThreadEnv() == env`)
//   between dynamic `ptr` SSA values due to pointer-provenance rules, whereas
//   integer equality (`uintptr_t`) propagates freely and InstCombine folds the
//   resulting `inttoptr(ptrtoint(env))` back to `env`.
// - `JNI_ZERO_NEVER_INLINE` keeps ThinLTO from inlining the non-const attach
//   calls before GVN eliminates `GetThreadEnvRaw()`, and avoids duplicating the
//   multi-instruction Android TLSDESC sequence at every un-assumed call site.
[[gnu::const]] JNI_ZERO_NEVER_INLINE uintptr_t GetThreadEnvRaw() noexcept {
  if (!g_did_attach) [[unlikely]] {
    return reinterpret_cast<uintptr_t>(AttachCurrentThreadSlow());
  }
  return reinterpret_cast<uintptr_t>(AttachCurrentThreadImpl(nullptr));
}

}  // namespace internal

JNIEnv* AttachCurrentThreadWithName(const std::string& thread_name) {
  JNIEnv* env = AttachCurrentThreadWithNameImpl(thread_name.c_str());
  g_did_attach = true;
  return env;
}

void DetachCurrentThread() {
  // Ignore errors: `DetachCurrentThread()` fails when the native thread was
  // never attached. Only touch TLS when actually detaching to avoid emulated
  // TLS allocations on unattached threads for Android API < 29.
  if (g_jvm && g_jvm->DetachCurrentThread() == JNI_OK) {
    g_did_attach = false;
  }
}

void InitVM(JavaVM* vm) {
  if (g_jvm) {
    JNI_ZERO_CHECK(vm == g_jvm);
    return;
  }
  g_jvm = vm;
  // Call non-const `AttachCurrentThreadSlow()` directly so the compiler cannot
  // reorder `[[gnu::const]]` `GetThreadEnvRaw()` above `g_jvm = vm`.
  JNIEnv* env = AttachCurrentThreadSlow();
#if defined(JNI_ZERO_MULTIPLEXING_ENABLED)
  JniZeroJni::crashIfMultiplexingMisaligned(env, kJniZeroHashWhole,
                                            kJniZeroHashPriority);
#else
  // Mark as used when multiplexing not enabled.
  (void)&Java_JniZero_crashIfMultiplexingMisaligned;
#endif
  ScopedJavaLocalRef<JArray<jobject>> globals =
      JniZeroJni::init(env, internal::g_raw_ptr_release_fn != nullptr);
  jobject empty_list = env->GetObjectArrayElement(globals.obj(), 0);
  jobject empty_map = env->GetObjectArrayElement(globals.obj(), 1);
  jobject jni_class_loader = env->GetObjectArrayElement(globals.obj(), 2);

  // Leak a few local refs since JNI will clean them up for us anyways.
  g_empty_list.Reset(env, CreateLeaky(env, empty_list));
  g_empty_map.Reset(env, CreateLeaky(env, empty_map));
  g_empty_string.Reset(env, CreateLeaky(env, env->NewString(nullptr, 0)));

  g_string_class = GetClassGlobalRef(env, g_empty_string.obj());
  g_class_loader_class = GetClassGlobalRef(env, jni_class_loader);
  g_object_class = static_cast<jclass>(
      env->NewGlobalRef(env->GetSuperclass(g_string_class)));

  if (!g_class_resolver) {
    // Use ClassLoader.loadClass() rather than env->FindClass() because
    // env->FindClass() uses the bootstrap classloader for threads created by
    // native code (which leads to classes not being able to be found).
    if (!g_class_loader) {
      g_class_loader.Reset(env, CreateLeaky(env, jni_class_loader));
    }
    g_class_resolver = &DefaultClassResolver;
  }
}

void DisableJvmForTesting() {
  g_jvm = nullptr;
}

JavaVM* GetVM() {
  return g_jvm;
}

bool HasException(JNIEnv* env) {
  return env->ExceptionCheck() != JNI_FALSE;
}

bool ClearException(JNIEnv* env) {
  if (!HasException(env)) {
    return false;
  }
  env->ExceptionDescribe();
  env->ExceptionClear();
  return true;
}

void SetExceptionHandler(void (*callback)(JNIEnv*)) {
  g_exception_handler_callback = callback;
}

void CheckException(JNIEnv* env) {
  if (!HasException(env)) {
    return;
  }

  if (g_exception_handler_callback) {
    return g_exception_handler_callback(env);
  }
  env->ExceptionDescribe();
  JNI_ZERO_FLOG("jni_zero crashing due to uncaught Java exception");
}

void SetClassResolver(jclass (*resolver)(JNIEnv*, const char*)) {
  g_class_resolver = resolver;
}

void SetClassLoader(JNIEnv* env, JavaRef<jobject> class_loader) {
  JNI_ZERO_DCHECK(class_loader);
  // g_class_loader is used by codegen to resolve classes. Rather than
  // introduce a lock when resolving classes, leak the old ref.
  // https://crbug.com/542753540
  g_class_loader.ResetAndLeak(env, class_loader);
}

ScopedJavaLocalRef<jclass> GetClass(JNIEnv* env, const char* class_name) {
  return jni_zero::AdoptRef(
      env, jni_zero::internal::GetClassInternal(env, class_name));
}

template <MethodID::Type type>
jmethodID MethodID::Get(JNIEnv* env,
                        jclass clazz,
                        const char* method_name,
                        const char* jni_signature) {
  auto get_method_ptr = type == MethodID::TYPE_STATIC
                            ? &JNIEnv::GetStaticMethodID
                            : &JNIEnv::GetMethodID;
  jmethodID id = (env->*get_method_ptr)(clazz, method_name, jni_signature);
  if (ClearException(env) || !id) {
    JNI_ZERO_FLOG("Failed to find class %smethod %s %s",
                  (type == TYPE_STATIC ? "static " : ""), method_name,
                  jni_signature);
  }
  return id;
}

// If |atomic_method_id| set, it'll return immediately. Otherwise, it'll call
// into ::Get() above. If there's a race, it's ok since the values are the same
// (and the duplicated effort will happen only once).
template <MethodID::Type type>
jmethodID MethodID::LazyGet(JNIEnv* env,
                            jclass clazz,
                            const char* method_name,
                            const char* jni_signature,
                            std::atomic<jmethodID>* atomic_method_id) {
  const jmethodID value = atomic_method_id->load(std::memory_order_acquire);
  if (value) {
    return value;
  }
  jmethodID id = MethodID::Get<type>(env, clazz, method_name, jni_signature);
  atomic_method_id->store(id, std::memory_order_release);
  return id;
}

// Various template instantiations.
template jmethodID MethodID::Get<MethodID::TYPE_STATIC>(
    JNIEnv* env,
    jclass clazz,
    const char* method_name,
    const char* jni_signature);

template jmethodID MethodID::Get<MethodID::TYPE_INSTANCE>(
    JNIEnv* env,
    jclass clazz,
    const char* method_name,
    const char* jni_signature);

template jmethodID MethodID::LazyGet<MethodID::TYPE_STATIC>(
    JNIEnv* env,
    jclass clazz,
    const char* method_name,
    const char* jni_signature,
    std::atomic<jmethodID>* atomic_method_id);

template jmethodID MethodID::LazyGet<MethodID::TYPE_INSTANCE>(
    JNIEnv* env,
    jclass clazz,
    const char* method_name,
    const char* jni_signature,
    std::atomic<jmethodID>* atomic_method_id);

namespace internal {
template <FieldID::Type type>
jfieldID FieldID::Get(JNIEnv* env,
                      jclass clazz,
                      const char* field_name,
                      const char* jni_signature) {
  auto get_field_ptr = type == FieldID::TYPE_STATIC ? &JNIEnv::GetStaticFieldID
                                                    : &JNIEnv::GetFieldID;
  jfieldID id = (env->*get_field_ptr)(clazz, field_name, jni_signature);
  if (ClearException(env) || !id) {
    JNI_ZERO_FLOG("Failed to find class %sfield %s %s",
                  (type == TYPE_STATIC ? "static " : ""), field_name,
                  jni_signature);
  }
  return id;
}

template <FieldID::Type type>
jfieldID FieldID::LazyGet(JNIEnv* env,
                          jclass clazz,
                          const char* field_name,
                          const char* jni_signature,
                          std::atomic<jfieldID>* atomic_field_id) {
  const jfieldID value = atomic_field_id->load(std::memory_order_acquire);
  if (value) {
    return value;
  }
  jfieldID id = FieldID::Get<type>(env, clazz, field_name, jni_signature);
  atomic_field_id->store(id, std::memory_order_release);
  return id;
}

template jfieldID FieldID::Get<FieldID::TYPE_STATIC>(JNIEnv* env,
                                                     jclass clazz,
                                                     const char* field_name,
                                                     const char* jni_signature);

template jfieldID FieldID::Get<FieldID::TYPE_INSTANCE>(
    JNIEnv* env,
    jclass clazz,
    const char* field_name,
    const char* jni_signature);

template jfieldID FieldID::LazyGet<FieldID::TYPE_STATIC>(
    JNIEnv* env,
    jclass clazz,
    const char* field_name,
    const char* jni_signature,
    std::atomic<jfieldID>* atomic_field_id);

template jfieldID FieldID::LazyGet<FieldID::TYPE_INSTANCE>(
    JNIEnv* env,
    jclass clazz,
    const char* field_name,
    const char* jni_signature,
    std::atomic<jfieldID>* atomic_field_id);

jclass GetClassInternal(JNIEnv* env, const char* class_name) {
  if (g_class_resolver != nullptr) {
    return g_class_resolver(env, class_name);
  }

  // This code should be hit only before (or during) InitVM().
  std::string slash_name(class_name);
  std::replace(slash_name.begin(), slash_name.end(), '.', '/');
  return env->FindClass(slash_name.c_str());
}

namespace {

jclass CacheGlobalClassRef(JNIEnv* env,
                           jclass local_clazz,
                           std::atomic<jclass>* atomic_class_id) {
  jclass global_ref = static_cast<jclass>(env->NewGlobalRef(local_clazz));
  jclass expected = nullptr;
  if (atomic_class_id->compare_exchange_strong(expected, global_ref,
                                               std::memory_order_acq_rel)) {
    // Intentionally leak the global ref since it is stored as a raw pointer in
    // |atomic_class_id|.
    return global_ref;
  }
  env->DeleteGlobalRef(global_ref);
  return expected;
}

}  // namespace

jclass LazyGetClass(JNIEnv* env,
                    const char* class_name,
                    std::atomic<jclass>* atomic_class_id) {
  jclass ret = atomic_class_id->load(std::memory_order_acquire);
  if (ret == nullptr) {
    auto local_ref = jni_zero::AdoptRef(env, GetClassInternal(env, class_name));
    ret = CacheGlobalClassRef(env, local_ref.obj(), atomic_class_id);
  }
  return ret;
}

// Derives the `dimensions`-deep array jclass for `element_class` by allocating
// 0-length arrays and querying GetObjectClass(). The allocation overhead is
// negligible (and typically cached), and this is simpler than deriving the
// array descriptor string and calling FindClass().
ScopedJavaLocalRef<jclass> GetArrayClassForElementClass(JNIEnv* env,
                                                        jclass element_class,
                                                        size_t dimensions) {
  JNI_ZERO_DCHECK(dimensions >= 1);
  ScopedJavaLocalRef<jclass> local_clazz;
  jclass cur_clazz = element_class;
  for (size_t i = 0; i < dimensions; ++i) {
    auto empty_arr =
        jni_zero::AdoptRef(env, env->NewObjectArray(0, cur_clazz, nullptr));
    CheckException(env);
    local_clazz = jni_zero::AdoptRef(env, env->GetObjectClass(empty_arr.obj()));
    cur_clazz = local_clazz.obj();
  }
  return local_clazz;
}

jclass GetArrayClassForElementClass(JNIEnv* env,
                                    jclass element_class,
                                    std::atomic<jclass>* atomic_class_id,
                                    size_t dimensions) {
  auto local_clazz =
      GetArrayClassForElementClass(env, element_class, dimensions);
  return CacheGlobalClassRef(env, local_clazz.obj(), atomic_class_id);
}

jclass GetBuiltinClass(JNIEnv* env, BuiltinClass which) {
  // LINT.IfChange(BuiltinClass)
  static constexpr std::array<const char*,
                              static_cast<size_t>(BuiltinClass::kCount)>
      kDescriptors = {
          "java/lang/Class",
          "java/lang/Boolean",
          "java/lang/Integer",
          "java/lang/Long",
          "java/lang/Float",
          "java/lang/Double",
          "[Z",
          "[B",
          "[C",
          "[S",
          "[I",
          "[J",
          "[F",
          "[D",
      };
  // LINT.ThenChange(//third_party/jni_zero/default_conversions.h:BuiltinClass)
  static std::array<std::atomic<jclass>,
                    static_cast<size_t>(BuiltinClass::kCount)>
      cached{};
  size_t idx = static_cast<size_t>(which);
  jclass ret = cached[idx].load(std::memory_order_acquire);
  if (!ret) {
    auto local_clazz =
        jni_zero::AdoptRef(env, env->FindClass(kDescriptors[idx]));
    CheckException(env);
    ret = CacheGlobalClassRef(env, local_clazz.obj(), &cached[idx]);
  }
  return ret;
}

ScopedJavaLocalRef<jobject> CreateJavaJniPtr(JNIEnv* env, jlong ptr) {
  if (!ptr) {
    return nullptr;
  }
  return Java_JniPtrImpl_Constructor(env, ptr);
}

ScopedJavaLocalRef<jobject> CreateJavaJniUniquePtr(
    JNIEnv* env,
    jlong ptr,
    jlong deleter,
    const char* creation_context) {
  if (!ptr) {
    return nullptr;
  }
  return Java_JniUniquePtrImpl_Constructor(
      env, ptr, deleter, CreationContextToJava(env, creation_context));
}

ScopedJavaLocalRef<jobject> CreateJavaJniRawPtr(JNIEnv* env,
                                                jlong ptr,
                                                const char* creation_context) {
  if (!ptr) {
    return nullptr;
  }
  return Java_JniRawPtrImpl_Constructor(
      env, WrapRawPtr(ptr), CreationContextToJava(env, creation_context));
}

void ReleaseJavaJniPtr(JNIEnv* env, JavaRef<jobject> obj) {
  if (obj.is_null()) {
    return;
  }
  // Called straight after the Java method returns, so an exception may still be
  // pending. Generated calls treat a pending exception as fatal, so stash it.
  ScopedJavaLocalRef<jthrowable> pending;
  if (env->ExceptionCheck()) {
    pending = AdoptRef(env, env->ExceptionOccurred());
    env->ExceptionClear();
  }
  Java_JniPtrImpl_release(env, obj);
  if (pending) {
    env->Throw(pending.obj());
  }
}

jlong GetJavaJniPtrRawValue(JNIEnv* env, JavaRef<jobject> obj) {
  if (obj.is_null()) {
    return 0;
  }
  return Java_JniZero_getNativePtr(env, obj);
}

}  // namespace internal
}  // namespace jni_zero

DEFINE_JNI(JniZero)
