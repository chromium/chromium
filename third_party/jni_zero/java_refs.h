// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// IWYU pragma: private, include "third_party/jni_zero/jni_zero.h"

#ifndef JNI_ZERO_JAVA_REFS_H_
#define JNI_ZERO_JAVA_REFS_H_

#include <jni.h>

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>
#include <vector>

#include "third_party/jni_zero/compiler_specific.h"
#include "third_party/jni_zero/jni_export.h"
#include "third_party/jni_zero/logging.h"

// Forward declaration of template class that contains @CalledByNative methods.
// Must live in a custom / unique namespace to ensure it doesn't collide with
// namespaces used from @JniType strings.
namespace jni_zero_internal {
template <typename T>
class _CalledByNatives;
template <typename T>
class _CalledByNativesStatics;
}  // namespace jni_zero_internal

namespace jni_zero::internal {
#if JNI_ZERO_DCHECK_IS_ON()
void ValidateThreadEnv(JNIEnv* env) noexcept;
#endif

// Returns the current thread's `JNIEnv*` as an integer, attaching the thread
// if needed. Callers should use `GetThreadEnv()` instead.
[[gnu::const]] uintptr_t GetThreadEnvRaw() noexcept;

// Returns the current thread's `JNIEnv*`, attaching the thread if needed.
inline JNIEnv* GetThreadEnv() noexcept {
  JNIEnv* env = reinterpret_cast<JNIEnv*>(GetThreadEnvRaw());
#if defined(__clang__)
  __builtin_assume(env != nullptr);
#endif
  return env;
}

// Variant of `AssumeThreadEnv()` for `@NativeMethods` entrypoints, where `env`
// is already guaranteed by the JVM to belong to the current thread.
inline void AssumeTrustedThreadEnv(JNIEnv* env) noexcept {
// Excluded under UBSan because `-fsanitize=builtin` evaluates
// `__builtin_assume`'s operand at runtime, preventing dead-code elimination of
// `GetThreadEnvRaw()`.
#if defined(__OPTIMIZE__) && defined(__clang__) && \
    !JNI_ZERO_HAS_FEATURE(undefined_behavior_sanitizer)
  // Sequence `env_int` before `GetThreadEnvRaw()` so `env_int` dominates the
  // call in SSA order and GVN replaces `GetThreadEnvRaw()` with `env_int`
  // (allowing dead-code elimination of the const call) rather than vice versa.
  uintptr_t env_int = reinterpret_cast<uintptr_t>(env);
  __builtin_assume(env_int == GetThreadEnvRaw());
#else
  (void)env;
#endif
}

// Allows dominated `GetThreadEnv()` and `AttachCurrentThread()` calls in the
// same function to reuse `env` (which must belong to the current thread).
inline void AssumeThreadEnv(JNIEnv* env) noexcept {
#if JNI_ZERO_DCHECK_IS_ON()
  ValidateThreadEnv(env);
#endif
  AssumeTrustedThreadEnv(env);
}

template <typename T>
struct _JniFuncMappings;

template <typename T>
concept IsJobject =
    std::is_pointer_v<T> && requires { sizeof(std::remove_pointer_t<T>); } &&
    std::derived_from<std::remove_pointer_t<T>, std::remove_pointer_t<jobject>>;

// The "jobject" type is basically the "any" type, so we use this concept to
// allow implicit casts from jobject -> subclass.
template <typename T, typename U>
concept IsConvertibleJObject =
    std::is_convertible_v<U, T> || std::same_as<U, jobject>;

template <typename T>
concept IsPrimitiveType = std::is_arithmetic_v<T>;

template <typename T>
struct _CanonicalJniPrimitiveType {
  using type = T;
};

template <>
struct _CanonicalJniPrimitiveType<uint8_t> {
  using type = int8_t;
};

template <>
struct _CanonicalJniPrimitiveType<char> {
  using type = int8_t;
};

template <>
struct _CanonicalJniPrimitiveType<char16_t> {
  using type = uint16_t;
};

template <>
struct _CanonicalJniPrimitiveType<uint32_t> {
  using type = int32_t;
};

template <>
struct _CanonicalJniPrimitiveType<uint64_t> {
  using type = int64_t;
};

template <typename T>
struct _JArrayElementType {
  using type = void;
};

template <>
struct _JArrayElementType<jbooleanArray> {
  using type = bool;
};

template <>
struct _JArrayElementType<jbyteArray> {
  using type = int8_t;
};

template <>
struct _JArrayElementType<jcharArray> {
  using type = uint16_t;
};

template <>
struct _JArrayElementType<jshortArray> {
  using type = int16_t;
};

template <>
struct _JArrayElementType<jintArray> {
  using type = int32_t;
};

template <>
struct _JArrayElementType<jlongArray> {
  using type = int64_t;
};

template <>
struct _JArrayElementType<jfloatArray> {
  using type = float;
};

template <>
struct _JArrayElementType<jdoubleArray> {
  using type = double;
};

template <>
struct _JArrayElementType<jobjectArray> {
  using type = jobject;
};

template <typename T>
  requires internal::IsJobject<T>
class _JObjectArray : public _jobjectArray {};

template <typename T>
  requires internal::IsJobject<T>
struct _JArrayElementType<_JObjectArray<T>*> {
  using type = T;
};

template <typename T>
concept IsJObjectArray = IsJobject<typename _JArrayElementType<T>::type>;

template <typename T>
concept IsJPrimitiveArray =
    IsPrimitiveType<typename _JArrayElementType<T>::type>;

template <typename T>
struct _JArrayHelper;

template <typename T>
  requires internal::IsJobject<T>
struct _JArrayHelper<T> {
  using type = _JObjectArray<T>;
};

template <>
struct _JArrayHelper<jobject> {
  using type = _jobjectArray;
};

template <>
struct _JArrayHelper<bool> {
  using type = _jbooleanArray;
};

template <>
struct _JArrayHelper<int8_t> {
  using type = _jbyteArray;
};

template <>
struct _JArrayHelper<uint16_t> {
  using type = _jcharArray;
};

template <>
struct _JArrayHelper<int16_t> {
  using type = _jshortArray;
};

template <>
struct _JArrayHelper<int32_t> {
  using type = _jintArray;
};

template <>
struct _JArrayHelper<int64_t> {
  using type = _jlongArray;
};

template <>
struct _JArrayHelper<float> {
  using type = _jfloatArray;
};

template <>
struct _JArrayHelper<double> {
  using type = _jdoubleArray;
};

// Subclasses the canonical JNI array struct (e.g. _jbyteArray for uint8_t)
// so that non-canonical primitive types (like uint8_t, uint32_t, char) retain
// their distinct C++ element type rather than collapsing into type aliases,
// while remaining implicitly convertible to their underlying JNI array type.
template <typename T>
  requires internal::IsPrimitiveType<T>
class _JPrimitiveArray
    : public _JArrayHelper<typename _CanonicalJniPrimitiveType<T>::type>::type {
};

// Primary template: non-canonical primitive types use _JPrimitiveArray to
// preserve their element type.
template <typename T>
struct _JArrayHelper {
  using type = _JPrimitiveArray<T>;
};

// Maps _JPrimitiveArray<T>* to its non-canonical element type T, allowing
// CreateViewCritical() to deduce and return JArrayViewCritical<T> directly.
template <typename T>
  requires internal::IsPrimitiveType<T>
struct _JArrayElementType<_JPrimitiveArray<T>*> {
  using type = T;
};

template <typename T>
using _JArray = typename _JArrayHelper<T>::type;

template <typename T>
using JArray = _JArray<T>*;
}  // namespace jni_zero::internal

using ::jni_zero::internal::JArray;
#define _JNI_ZERO_JArray_DEFINED

namespace jni_zero {

namespace internal {
// Out-of-line helpers marked NEVER_INLINE so ThinLTO keeps each call site to a
// single direct branch instead of inlining JNIEnv vtable loads/crash checks.
JNI_ZERO_NEVER_INLINE void PushLocalFrame(JNIEnv* env);
JNI_ZERO_NEVER_INLINE void PushLocalFrame(JNIEnv* env, int capacity);
JNI_ZERO_NEVER_INLINE void PopLocalFrame(JNIEnv* env);
JNI_ZERO_NEVER_INLINE jobject PopLocalFrame(JNIEnv* env, jobject result);
JNI_ZERO_NEVER_INLINE void ResetLocalFrameChunk(JNIEnv* env);
}  // namespace internal

// Creates a new local reference frame, in which at least a given number of
// local references can be created. Note that local references already created
// in previous local frames are still valid in the current local frame.
// Must be destroyed on the same thread on which it was created.
class ScopedJavaLocalFrame {
 public:
  JNI_ZERO_ALWAYS_INLINE ScopedJavaLocalFrame() {
    internal::PushLocalFrame(internal::GetThreadEnv());
  }
  JNI_ZERO_ALWAYS_INLINE explicit ScopedJavaLocalFrame(int capacity) {
    internal::PushLocalFrame(internal::GetThreadEnv(), capacity);
  }

  ScopedJavaLocalFrame(const ScopedJavaLocalFrame&) = delete;
  ScopedJavaLocalFrame& operator=(const ScopedJavaLocalFrame&) = delete;

  JNI_ZERO_ALWAYS_INLINE ~ScopedJavaLocalFrame() {
    if (!popped_) {
      internal::PopLocalFrame(internal::GetThreadEnv());
    }
  }

  // Pops the local frame and promotes |result| into the enclosing frame.
  // |result| is invalidated and the caller takes ownership of the returned
  // local ref. Subsequent destruction is a no-op.
  [[nodiscard]] JNI_ZERO_ALWAYS_INLINE jobject Pop(jobject result) {
    JNI_ZERO_DCHECK(!popped_);
    popped_ = true;
    return internal::PopLocalFrame(internal::GetThreadEnv(), result);
  }

  // Chunk size for container conversion loops: stays well below API 24-25's
  // 512 local-ref limit while amortizing PushLocalFrame/PopLocalFrame overhead.
  // Must be a power of 2 so `MaybeResetChunk` can check divisibility with a
  // bitmask (`count & (kChunkCapacity - 1)`) instead of integer division.
  static constexpr int kChunkCapacity = 64;
  static_assert(kChunkCapacity > 0 &&
                    (kChunkCapacity & (kChunkCapacity - 1)) == 0,
                "kChunkCapacity must be a power of 2");

  // Pops all local references in the current frame and pushes a fresh
  // `kChunkCapacity`-slot frame every `kChunkCapacity` slots (1-based `count`),
  // bounding peak local reference usage in large container loops. Callers must
  // construct `ScopedJavaLocalFrame` with `kChunkCapacity`.
  // ALWAYS_INLINE so `this` never escapes under -Oz, allowing LLVM to SROA
  // `ScopedJavaLocalFrame` into registers and constant-fold `if (!popped_)`.
  JNI_ZERO_ALWAYS_INLINE void MaybeResetChunk(size_t count) {
    JNI_ZERO_DCHECK(!popped_);
    JNI_ZERO_DCHECK(count > 0);
    if ((count & (kChunkCapacity - 1)) == 0) [[unlikely]] {
      internal::ResetLocalFrameChunk(internal::GetThreadEnv());
    }
  }

 private:
  bool popped_ = false;
};

namespace internal {
struct NoOpLocalFrame {
  explicit NoOpLocalFrame(int /*capacity*/) {}
  void MaybeResetChunk(size_t /*count*/) {}
};

template <bool kEnabled>
using ConditionalLocalFrame =
    std::conditional_t<kEnabled, ScopedJavaLocalFrame, NoOpLocalFrame>;
}  // namespace internal

// Forward declare the generic java reference template classes.
template <typename T = jobject>
  requires internal::IsJobject<T>
class JavaRef;

template <typename T = jobject>
class ScopedJavaLocalRef;

// Forward declaration of the JArrayView and JArrayViewCritical classes.
template <typename T>
class JArrayView;

template <typename T>
class JArrayViewCritical;

// Declared in jni_methods.h, which includes this header.
void CheckException(JNIEnv* env);

namespace internal {

template <typename T = jobject>
  requires IsJobject<T>
class JavaRefBase;

// Concept to check if the _CalledByNatives<T> specialization is defined.
template <typename T>
concept HasCalledByNatives =
    requires { sizeof(jni_zero_internal::_CalledByNatives<T>); };

template <typename T>
inline constexpr bool kIsNonOwningJavaRef = false;

template <typename T>
inline constexpr bool kIsNonOwningJavaRef<JavaRef<T>> = true;

template <typename T>
concept IsNonOwningJavaRef = kIsNonOwningJavaRef<std::remove_cvref_t<T>>;

// Shared base for JavaRef, ScopedJavaLocalRef, ScopedJavaGlobalRef, and
// LeakedJavaGlobalRef. Separated from JavaRef so JavaRef can be marked
// stack-allocated without propagating that restriction to owning refs.
template <>
class JNI_ZERO_TRIVIAL_ABI JavaRefBase<jobject> {
 public:
  using JavaType = jobject;

  // TODO(torne): maybe rename this to get() for consistency with unique_ptr
  // once there's fewer unnecessary uses of it in the codebase.
  jobject obj() const { return obj_; }

  explicit operator bool() const { return obj_ != nullptr; }

  // Deprecated. Just use bool conversion.
  // TODO(torne): replace usage and remove this.
  bool is_null() const { return obj_ == nullptr; }

  bool IsSameObject(JNIEnv* env, JavaRef<jobject> other) const;

  // Allows calling methods as another type, or to pass to a function as
  // another type, but does not allow assignment to a ScopedJavaLocalRef.
  // There is an rvalue version of this in ScopedJavaLocalRef that enables
  // assignment.
  template <typename To>
    requires IsJobject<To>
  const JavaRef<To>& As() const JNI_ZERO_LIFETIME_BOUND {
    return *reinterpret_cast<const JavaRef<To>*>(this);
  }

  // Convert this JavaRef<jobject> to the corresponding C++ type by
  // calling FromJniType.
  template <typename To>
    requires(!IsNonOwningJavaRef<To>)
  To ConvertTo() const {
    return FromJniType<To>(As<jobject>());
  }

 protected:
  constexpr JavaRefBase() = default;
  constexpr JavaRefBase(std::nullptr_t) {}
  constexpr JavaRefBase(const JavaRefBase&) = default;
  JavaRefBase& operator=(const JavaRefBase&) = delete;
  JavaRefBase& operator=(JavaRefBase&&) = default;
  ~JavaRefBase() = default;

#if JNI_ZERO_DCHECK_IS_ON()
  static void ValidateRef(JNIEnv* env, jobject obj);
#endif

  JavaRefBase(JNIEnv* env, jobject obj) : obj_(obj) {
    // Unconditional: under -fno-delete-null-pointer-checks, an `if (env)`
    // branch stays live and prevents __builtin_assume from dominating
    // subsequent GetThreadEnv() calls (e.g. ~ScopedJavaLocalRef()).
    AssumeThreadEnv(env);
#if JNI_ZERO_DCHECK_IS_ON()
    ValidateRef(env, obj);
#endif
  }

  // 1-arg overloads keep ScopedJava*Ref<T> methods branchless so LLVM inlines
  // them under -Oz (promoting refs to registers, folding Release*Ref(nullptr)
  // to zero instructions, and sharing a single non-template call otherwise).
  static jobject NewLocalRef(JNIEnv* env, jobject obj);
  static jobject NewLocalRef(jobject obj) {
    return obj ? NewLocalRef(GetThreadEnv(), obj) : nullptr;
  }
  static void ReleaseLocalRef(JNIEnv* env, jobject obj) noexcept;
  static void ReleaseLocalRef(jobject obj) noexcept {
    if (obj) {
      ReleaseLocalRef(GetThreadEnv(), obj);
    }
  }
  static jobject NewGlobalRef(JNIEnv* env, jobject obj);
  static jobject NewGlobalRef(jobject obj) {
    return obj ? NewGlobalRef(GetThreadEnv(), obj) : nullptr;
  }
  static void ReleaseGlobalRef(JNIEnv* env, jobject obj) noexcept;
  static void ReleaseGlobalRef(jobject obj) noexcept {
    if (obj) {
      ReleaseGlobalRef(GetThreadEnv(), obj);
    }
  }
  void SetNewLocalRef(JNIEnv* env, jobject obj);
  void SetNewLocalRef(jobject obj) {
    if (obj || obj_) {
      SetNewLocalRef(GetThreadEnv(), obj);
    }
  }
  void SetNewGlobalRef(JNIEnv* env, jobject obj);
  void SetNewGlobalRef(jobject obj) {
    if (obj || obj_) {
      SetNewGlobalRef(GetThreadEnv(), obj);
    }
  }

  jobject obj_ = nullptr;
};

// Shared typed/array methods parameterized on Base so JavaRef<T> (which
// inherits JavaRef<jobject> with IsStackAllocatedTypeMarker) and
// JavaRefBase<T> (inherited by owning refs) share a single implementation.
template <typename T, typename Base>
  requires IsJobject<T>
class JNI_ZERO_TRIVIAL_ABI JavaRefTypedBase : public Base {
 public:
  using JavaType = T;

  T obj() const { return static_cast<T>(this->obj_); }

  // Convert this JavaRef<T> to the corresponding C++ type by calling
  // FromJniType with the concrete JavaRef<T> type.
  template <typename To>
    requires(!IsNonOwningJavaRef<To>)
  To ConvertTo() const {
    return FromJniType<To>(this->template As<T>());
  }

  // Define this only when the _jni.h header has been #included.
  const jni_zero_internal::_CalledByNatives<T>* operator->() const
    requires HasCalledByNatives<T>
  {
    // CalledByNatives does the reverse reinterpret_cast<>.
    // This approach optimizes better than passing |this| as a parameter.
    return reinterpret_cast<const jni_zero_internal::_CalledByNatives<T>*>(
        this);
  }

  int32_t GetLength(JNIEnv* env) const
    requires std::is_convertible_v<T, jarray>
  {
    return env->GetArrayLength(this->obj());
  }

  size_t GetSize(JNIEnv* env) const
    requires std::is_convertible_v<T, jarray>
  {
    return static_cast<size_t>(GetLength(env));
  }

  ScopedJavaLocalRef<jobject> Get(JNIEnv* env, size_t index) const
    requires std::is_same_v<T, jobjectArray>;

  template <typename U>
  auto GetAs(JNIEnv* env, size_t index) const
    requires std::is_same_v<T, jobjectArray>
  {
    // Make GetAs<JFoo>() an alias of GetAs<ScopedJavaLocalRef<JFoo>>().
    if constexpr (IsJobject<U>) {
      return Get(env, index).template As<U>();
    } else {
      return Get(env, index).template ConvertTo<U>();
    }
  }

  void Set(JNIEnv* env, size_t index, JavaRef<jobject> value) const
    requires std::is_same_v<T, jobjectArray>;

  template <typename U>
  void CopyTo(JNIEnv* env, std::vector<ScopedJavaLocalRef<U>>* buf) const
    requires std::is_convertible_v<T, jobjectArray>;

  template <typename DestType>
    requires(IsPrimitiveType<typename _JArrayElementType<T>::type> &&
             sizeof(DestType) == sizeof(typename _JArrayElementType<T>::type))
  void CopyTo(JNIEnv* env, DestType* dest, size_t size) const {
    if (size == 0) {
      return;
    }
    using ElementType = typename _JArrayElementType<T>::type;
    _JniFuncMappings<ElementType>::GetArrayRegion(
        env, static_cast<JArray<ElementType>>(this->obj()), 0,
        static_cast<int32_t>(size), reinterpret_cast<ElementType*>(dest));
  }

  // JNI_ZERO_LIFETIME_BOUND is required because the lifetime of the JArrayView
  // cannot safely outlast the lifetime of |this|.
  auto CreateView(JNIEnv* env) const JNI_ZERO_LIFETIME_BOUND
    requires std::is_same_v<T, jobjectArray>
  {
    return JArrayView<jobject>(env, this->obj());
  }

  template <typename ElementType = typename _JArrayElementType<T>::type>
    requires(IsPrimitiveType<ElementType> &&
             sizeof(ElementType) ==
                 sizeof(typename _JArrayElementType<T>::type))
  auto CreateViewCritical(JNIEnv* env) const JNI_ZERO_LIFETIME_BOUND {
    return JArrayViewCritical<ElementType>(
        env, reinterpret_cast<JArray<ElementType>>(this->obj()));
  }

 protected:
  using Base::Base;
  constexpr JavaRefTypedBase() = default;
  constexpr JavaRefTypedBase(const JavaRefTypedBase&) = default;
  JavaRefTypedBase& operator=(const JavaRefTypedBase&) = delete;
  JavaRefTypedBase& operator=(JavaRefTypedBase&&) = default;
  ~JavaRefTypedBase() = default;
};

template <typename T, typename Base>
  requires IsJobject<T>
class JNI_ZERO_TRIVIAL_ABI
    JavaRefTypedBase<_JObjectArray<T>*, Base> : public Base {
 public:
  using JavaType = JArray<T>;

  JArray<T> obj() const {
    return static_cast<JArray<T>>(JavaRefBase<jobject>::obj());
  }

  // Convert this JArray<T> reference to the corresponding C++ type by calling
  // FromJniType with the concrete JavaRef<JArray<T>> type.
  template <typename To>
    requires(!IsNonOwningJavaRef<To>)
  To ConvertTo() const {
    return FromJniType<To>(this->template As<JArray<T>>());
  }

  ScopedJavaLocalRef<T> Get(JNIEnv* env, size_t index) const;

  template <typename U>
  auto GetAs(JNIEnv* env, size_t index) const {
    // Make GetAs<JFoo>() an alias of GetAs<ScopedJavaLocalRef<JFoo>>().
    if constexpr (IsJobject<U>) {
      return Get(env, index).template As<U>();
    } else {
      return Get(env, index).template ConvertTo<U>();
    }
  }

  template <typename Ref>
    requires(std::is_base_of_v<JavaRefBase<jobject>, Ref> &&
             IsConvertibleJObject<T, typename Ref::JavaType>)
  void Set(JNIEnv* env, size_t index, const Ref& value) const {
    env->SetObjectArrayElement(this->obj(), static_cast<int32_t>(index),
                               value.obj());
    CheckException(env);
  }

  JArrayView<T> CreateView(JNIEnv* env) const JNI_ZERO_LIFETIME_BOUND {
    return JArrayView<T>(env, obj());
  }

 protected:
  using Base::Base;
  constexpr JavaRefTypedBase() = default;
  constexpr JavaRefTypedBase(const JavaRefTypedBase&) = default;
  JavaRefTypedBase& operator=(const JavaRefTypedBase&) = delete;
  JavaRefTypedBase& operator=(JavaRefTypedBase&&) = default;
  ~JavaRefTypedBase() = default;
};

template <typename T>
  requires IsJobject<T>
class JNI_ZERO_TRIVIAL_ABI JavaRefBase
    : public JavaRefTypedBase<T, JavaRefBase<jobject>> {
 protected:
  using JavaRefTypedBase<T, JavaRefBase<jobject>>::JavaRefTypedBase;
};

template <typename T>
  requires IsJobject<T>
class JNI_ZERO_TRIVIAL_ABI JavaRefBase<_JObjectArray<T>*>
    : public JavaRefTypedBase<_JObjectArray<T>*, JavaRefBase<jobjectArray>> {
 protected:
  using JavaRefTypedBase<_JObjectArray<T>*,
                         JavaRefBase<jobjectArray>>::JavaRefTypedBase;
};

}  // namespace internal

template <typename T>
concept IsJavaRef = requires { sizeof(std::remove_cvref_t<T>); } &&
                    std::is_base_of_v<jni_zero::internal::JavaRefBase<jobject>,
                                      std::remove_cvref_t<T>>;

// Non-owning parameter reference for Java objects. Accepts JavaRef<T>,
// ScopedJavaLocalRef<T>, ScopedJavaGlobalRef<T>, and LeakedJavaGlobalRef<T>
// without creating a new JNI reference.
//
// JavaRef<T> is valid only for the duration of the current JNI call; do not
// store it in fields or containers, or bind it into callbacks that outlive the
// call (use ScopedJavaGlobalRef<T> instead).
//
// Owning ref types inherit from internal::JavaRefBase<T> rather than
// JavaRef<T> so that JavaRef's stack-allocated marker, deleted operator new,
// and [[gsl::Pointer]] attribute do not propagate to owning refs.
template <>
class JNI_ZERO_TRIVIAL_ABI JNI_ZERO_GSL_POINTER
    JavaRef<jobject> : public internal::JavaRefBase<jobject> {
 public:
  // Checked by Chromium's find-bad-constructs StackAllocatedChecker to forbid
  // storing non-owning JavaRef<T> in non-stack-allocated fields/containers.
  using IsStackAllocatedTypeMarker [[maybe_unused]] = int;
  void* operator new(size_t) = delete;

  // Initializes a null reference.
  constexpr JavaRef() = default;

  // Allow nullptr to be converted to JavaRef. This avoids having to declare an
  // empty JavaRef just to pass null to a function, and makes C++ "nullptr" and
  // Java "null" equivalent.
  constexpr JavaRef(std::nullptr_t) {}

  constexpr JavaRef(const JavaRef& other JNI_ZERO_LIFETIME_BOUND) = default;
  JavaRef& operator=(const JavaRef&) = delete;

  ~JavaRef() = default;

  // Create a JavaRef that is not automatically released. Used for JNI
  // parameters (which should not be released).
  static JavaRef<jobject> CreateLeaky(JNIEnv* env, jobject obj) {
    return JavaRef<jobject>(env, obj);
  }

 protected:
  constexpr explicit JavaRef(const internal::JavaRefBase<jobject>& other)
      : internal::JavaRefBase<jobject>(other) {}
  JavaRef(JNIEnv* env, jobject obj)
      : internal::JavaRefBase<jobject>(env, obj) {}
};

template <typename T>
  requires internal::IsJobject<T>
class JNI_ZERO_TRIVIAL_ABI JNI_ZERO_GSL_POINTER JavaRef
    : public internal::JavaRefTypedBase<T, JavaRef<jobject>> {
 public:
  constexpr JavaRef() = default;
  constexpr JavaRef(std::nullptr_t) {}

  constexpr JavaRef(const JavaRef& other JNI_ZERO_LIFETIME_BOUND) = default;

  template <typename U>
    requires(std::is_convertible_v<U, T> && !std::is_same_v<U, T>)
  constexpr JavaRef(const JavaRef<U>& other JNI_ZERO_LIFETIME_BOUND)
      : internal::JavaRefTypedBase<T, JavaRef<jobject>>(other) {}

  template <typename U>
    requires(std::is_convertible_v<U, T> && !std::is_same_v<U, T> &&
             !std::is_base_of_v<JavaRef<T>, JavaRef<U>>)
  constexpr JavaRef(
      const internal::JavaRefBase<U>& other JNI_ZERO_LIFETIME_BOUND)
      : internal::JavaRefTypedBase<T, JavaRef<jobject>>(other) {}

  JavaRef& operator=(const JavaRef&) = delete;

  ~JavaRef() = default;

  // Create a JavaRef that is not automatically released. Used for JNI
  // parameters (which should not be released).
  template <typename U>
    requires internal::IsConvertibleJObject<T, U>
  static JavaRef<T> CreateLeaky(JNIEnv* env, U obj) {
    return JavaRef<T>(env, obj);
  }

 protected:
  JavaRef(JNIEnv* env, jobject obj)
      : internal::JavaRefTypedBase<T, JavaRef<jobject>>(env, obj) {}
};

// JavaRef specialization for JArray<T> where T is a jobject subclass.
template <typename T>
  requires internal::IsJobject<T>
class JNI_ZERO_TRIVIAL_ABI JNI_ZERO_GSL_POINTER
    JavaRef<internal::_JObjectArray<T>*>
    : public internal::JavaRefTypedBase<internal::_JObjectArray<T>*,
                                        JavaRef<jobjectArray>> {
 public:
  constexpr JavaRef() = default;
  constexpr JavaRef(std::nullptr_t) {}

  constexpr JavaRef(const JavaRef& other JNI_ZERO_LIFETIME_BOUND) = default;
  JavaRef& operator=(const JavaRef&) = delete;

  ~JavaRef() = default;

  template <typename U>
    requires internal::IsConvertibleJObject<JArray<T>, U>
  static JavaRef<JArray<T>> CreateLeaky(JNIEnv* env, U obj) {
    return JavaRef<internal::_JObjectArray<T>*>(env, obj);
  }

 protected:
  JavaRef(JNIEnv* env, jobject obj)
      : internal::JavaRefTypedBase<internal::_JObjectArray<T>*,
                                   JavaRef<jobjectArray>>(env, obj) {}
};

template <typename T>
JavaRef<T> CreateLeaky(JNIEnv* env, T obj) {
  return JavaRef<T>::CreateLeaky(env, obj);
}

// Holds a local reference to a Java object, scoped to the lifetime of this
// object.
// JNI local references are temporary, single-thread handles that are
// invalidated when returning to Java (or popping a ScopedJavaLocalFrame), and
// come from a small per-thread table. Use this class only as a stack-based
// object on the thread that created it; if the reference needs to outlive the
// current call stack (e.g. as a class member) or be used on another thread,
// use ScopedJavaGlobalRef instead.
template <typename T>
class JNI_ZERO_TRIVIAL_ABI JNI_ZERO_GSL_OWNER ScopedJavaLocalRef
    : public internal::JavaRefBase<T> {
 public:
  // Take ownership of a bare jobject. This does not create a new reference.
  // This should only be used by JNI helper functions, or in cases where code
  // must call JNIEnv methods directly.
  template <typename U>
    requires internal::IsConvertibleJObject<T, U>
  static ScopedJavaLocalRef Adopt(JNIEnv* env, U obj) {
    return ScopedJavaLocalRef(env, obj);
  }

  constexpr ScopedJavaLocalRef() {}
  constexpr ScopedJavaLocalRef(std::nullptr_t) {}

  // Copy constructor. This is required in addition to the copy conversion
  // constructor below.
  ScopedJavaLocalRef(const ScopedJavaLocalRef& other)
      : ScopedJavaLocalRef(
            static_cast<const internal::JavaRefBase<T>&>(other)) {}

  // Copy conversion constructor.
  template <typename U>
    requires internal::IsConvertibleJObject<T, U>
  ScopedJavaLocalRef(const ScopedJavaLocalRef<U>& other)
      : ScopedJavaLocalRef(
            static_cast<const internal::JavaRefBase<U>&>(other)) {}

  // Move constructor. This is required in addition to the move conversion
  // constructor below.
  ScopedJavaLocalRef(ScopedJavaLocalRef&& other) noexcept {
    this->obj_ = other.Release();
  }

  // Move conversion constructor.
  template <typename U>
    requires internal::IsConvertibleJObject<T, U>
  ScopedJavaLocalRef(ScopedJavaLocalRef<U>&& other) noexcept {
    this->obj_ = other.Release();
  }

  // Constructor for other JavaRef types.
  template <IsJavaRef Ref>
    requires internal::IsConvertibleJObject<T, typename Ref::JavaType>
  explicit ScopedJavaLocalRef(const Ref& other) {
    this->obj_ = internal::JavaRefBase<jobject>::NewLocalRef(other.obj());
  }

  template <IsJavaRef Ref>
    requires internal::IsConvertibleJObject<T, typename Ref::JavaType>
  ScopedJavaLocalRef(JNIEnv* env, const Ref& other) {
    internal::AssumeThreadEnv(env);
    this->obj_ = internal::JavaRefBase<jobject>::NewLocalRef(env, other.obj());
  }

  ~ScopedJavaLocalRef() {
    internal::JavaRefBase<jobject>::ReleaseLocalRef(this->obj_);
  }

  // Safe under -fno-strict-aliasing: all ref types are standard-layout with
  // jobject obj_ as their sole member in the shared JavaRefBase<jobject> base.
  operator const JavaRef<T>&() const JNI_ZERO_LIFETIME_BOUND {
    return *reinterpret_cast<const JavaRef<T>*>(this);
  }

  // Null assignment, for disambiguation.
  ScopedJavaLocalRef& operator=(std::nullptr_t) {
    Reset();
    return *this;
  }

  // Copy assignment.
  ScopedJavaLocalRef& operator=(const ScopedJavaLocalRef& other) {
    Reset(other);
    return *this;
  }

  // Move assignment.
  ScopedJavaLocalRef& operator=(ScopedJavaLocalRef&& other) noexcept {
    internal::JavaRefBase<jobject>::ReleaseLocalRef(
        std::exchange(this->obj_, other.Release()));
    return *this;
  }

  template <typename U>
    requires internal::IsConvertibleJObject<T, U>
  ScopedJavaLocalRef& operator=(ScopedJavaLocalRef<U>&& other) noexcept {
    internal::JavaRefBase<jobject>::ReleaseLocalRef(
        std::exchange(this->obj_, other.Release()));
    return *this;
  }

  // Assignment for other JavaRef types (including cross-type
  // ScopedJavaLocalRef<U>).
  template <IsJavaRef Ref>
    requires internal::IsConvertibleJObject<T, typename Ref::JavaType>
  ScopedJavaLocalRef& operator=(const Ref& other) {
    Reset(other);
    return *this;
  }

  void Reset() noexcept {
    internal::JavaRefBase<jobject>::ReleaseLocalRef(
        std::exchange(this->obj_, nullptr));
  }

  template <IsJavaRef Ref>
    requires internal::IsConvertibleJObject<T, typename Ref::JavaType>
  void Reset(const Ref& other) {
    internal::JavaRefBase<jobject>::SetNewLocalRef(other.obj());
  }

  // Releases the local reference to the caller. The caller *must* delete the
  // local reference when it is done with it. Note that calling a Java method
  // is *not* a transfer of ownership and Release() should not be used.
  T Release() noexcept {
    return static_cast<T>(std::exchange(this->obj_, nullptr));
  }

  // Alias for Release(). For use in templates when global refs are invalid.
  T ReleaseLocal() noexcept { return Release(); }

  using internal::JavaRefBase<T>::As;

  // Enables casting while assigning. E.g.:
  // ScopedJavaLocalRef<JFoo> foo = FuncThatReturnsJobject(env).As<JFoo>();
  template <typename To>
    requires internal::IsJobject<To>
  ScopedJavaLocalRef<To>&& As() && JNI_ZERO_LIFETIME_BOUND {
    return std::move(*reinterpret_cast<ScopedJavaLocalRef<To>*>(this));
  }

 private:
  ScopedJavaLocalRef(JNIEnv* env, jobject obj)
      : internal::JavaRefBase<T>(env, obj) {}
};

template <typename T>
ScopedJavaLocalRef<T> AdoptRef(JNIEnv* env, T obj) {
  return ScopedJavaLocalRef<T>::Adopt(env, obj);
}

// Holds a global reference to a Java object. The global reference is scoped
// to the lifetime of this object. This class does not hold onto any JNIEnv*
// passed to it, hence it is safe to use across threads (within the constraints
// imposed by the underlying Java object that it references).
//
// Android limits each process to 51,200 live JNI global references and aborts
// the process when that table overflows. Avoid holding one per instance in
// classes that can have hundreds of live instances or more. Potential
// alternatives are keeping the Java object alive from Java (e.g. in a static
// map keyed by an ID stored by native code, removing the entry when the native
// object is destroyed) or having Java pass the object to native when needed.
template <typename T = jobject>
class JNI_ZERO_TRIVIAL_ABI JNI_ZERO_GSL_OWNER ScopedJavaGlobalRef
    : public internal::JavaRefBase<T> {
 public:
  constexpr ScopedJavaGlobalRef() {}
  constexpr ScopedJavaGlobalRef(std::nullptr_t) {}

  // Copy constructor. This is required in addition to the copy conversion
  // constructor below.
  ScopedJavaGlobalRef(const ScopedJavaGlobalRef& other)
      : ScopedJavaGlobalRef(
            static_cast<const internal::JavaRefBase<T>&>(other)) {}

  // Copy conversion constructor.
  template <typename U>
    requires internal::IsConvertibleJObject<T, U>
  ScopedJavaGlobalRef(const ScopedJavaGlobalRef<U>& other)
      : ScopedJavaGlobalRef(
            static_cast<const internal::JavaRefBase<U>&>(other)) {}

  // Move constructor. This is required in addition to the move conversion
  // constructor below.
  ScopedJavaGlobalRef(ScopedJavaGlobalRef&& other) noexcept {
    this->obj_ = other.Release();
  }

  // Move conversion constructor.
  template <typename U>
    requires internal::IsConvertibleJObject<T, U>
  ScopedJavaGlobalRef(ScopedJavaGlobalRef<U>&& other) noexcept {
    this->obj_ = other.Release();
  }

  // Conversion constructor for other JavaRef types.
  template <IsJavaRef Ref>
    requires internal::IsConvertibleJObject<T, typename Ref::JavaType>
  explicit ScopedJavaGlobalRef(const Ref& other) {
    this->obj_ = internal::JavaRefBase<jobject>::NewGlobalRef(other.obj());
  }

  template <IsJavaRef Ref>
    requires internal::IsConvertibleJObject<T, typename Ref::JavaType>
  ScopedJavaGlobalRef(JNIEnv* env, const Ref& other) {
    internal::AssumeThreadEnv(env);
    this->obj_ = internal::JavaRefBase<jobject>::NewGlobalRef(env, other.obj());
  }

  ~ScopedJavaGlobalRef() {
    internal::JavaRefBase<jobject>::ReleaseGlobalRef(this->obj_);
  }

  // Safe under -fno-strict-aliasing: all ref types are standard-layout with
  // jobject obj_ as their sole member in the shared JavaRefBase<jobject> base.
  operator const JavaRef<T>&() const JNI_ZERO_LIFETIME_BOUND {
    return *reinterpret_cast<const JavaRef<T>*>(this);
  }

  // Null assignment, for disambiguation.
  ScopedJavaGlobalRef& operator=(std::nullptr_t) {
    Reset();
    return *this;
  }

  // Copy assignment.
  ScopedJavaGlobalRef& operator=(const ScopedJavaGlobalRef& other) {
    Reset(other);
    return *this;
  }

  // Move assignment.
  ScopedJavaGlobalRef& operator=(ScopedJavaGlobalRef&& other) noexcept {
    internal::JavaRefBase<jobject>::ReleaseGlobalRef(
        std::exchange(this->obj_, other.Release()));
    return *this;
  }

  template <typename U>
    requires internal::IsConvertibleJObject<T, U>
  ScopedJavaGlobalRef& operator=(ScopedJavaGlobalRef<U>&& other) noexcept {
    internal::JavaRefBase<jobject>::ReleaseGlobalRef(
        std::exchange(this->obj_, other.Release()));
    return *this;
  }

  // Assignment for other JavaRef types (including cross-type
  // ScopedJavaGlobalRef<U>).
  template <IsJavaRef Ref>
    requires internal::IsConvertibleJObject<T, typename Ref::JavaType>
  ScopedJavaGlobalRef& operator=(const Ref& other) {
    Reset(other);
    return *this;
  }

  void Reset() noexcept {
    internal::JavaRefBase<jobject>::ReleaseGlobalRef(
        std::exchange(this->obj_, nullptr));
  }

  template <IsJavaRef Ref>
    requires internal::IsConvertibleJObject<T, typename Ref::JavaType>
  void Reset(const Ref& other) {
    internal::JavaRefBase<jobject>::SetNewGlobalRef(other.obj());
  }

  template <IsJavaRef Ref>
    requires internal::IsConvertibleJObject<T, typename Ref::JavaType>
  void Reset(JNIEnv* env, const Ref& other) {
    internal::AssumeThreadEnv(env);
    internal::JavaRefBase<jobject>::SetNewGlobalRef(env, other.obj());
  }

  // Releases the global reference to the caller. The caller *must* delete the
  // global reference when it is done with it. Note that calling a Java method
  // is *not* a transfer of ownership and Release() should not be used.
  T Release() noexcept {
    return static_cast<T>(std::exchange(this->obj_, nullptr));
  }

  // Create a local reference.
  ScopedJavaLocalRef<T> AsLocalRef(JNIEnv* env) const {
    return ScopedJavaLocalRef<T>(env, *this);
  }

  using internal::JavaRefBase<T>::As;

  // Enables casting while assigning. E.g.:
  // ScopedJavaGlobalRef<JFoo> foo = FuncThatReturnsJobject(env).As<JFoo>();
  template <typename To>
    requires internal::IsJobject<To>
  ScopedJavaGlobalRef<To>&& As() && JNI_ZERO_LIFETIME_BOUND {
    return std::move(*reinterpret_cast<ScopedJavaGlobalRef<To>*>(this));
  }
};

namespace internal {
// Out-of-line helpers shared by all ScopedJavaGlobalWeakRef<T> instantiations
// to avoid duplicating JNI weak-ref calls per Java type.
jweak NewWeakGlobalRef(JNIEnv* env, jobject obj);
void ReleaseWeakGlobalRef(jweak obj) noexcept;
jobject NewLocalRefFromWeak(JNIEnv* env, jweak obj);
void AssignWeakGlobalRef(jweak& dst, jweak src);
}  // namespace internal

// Wrapper for working with weak references.
//
// Weak global references have their own table, which Android also limits to
// 51,200 entries per process. See ScopedJavaGlobalRef for guidance on classes
// with many live instances.
template <typename T = jobject>
  requires internal::IsJobject<T>
class ScopedJavaGlobalWeakRef {
 public:
  ScopedJavaGlobalWeakRef() = default;
  ScopedJavaGlobalWeakRef(const ScopedJavaGlobalWeakRef& orig) {
    internal::AssignWeakGlobalRef(obj_, orig.obj_);
  }
  ScopedJavaGlobalWeakRef(ScopedJavaGlobalWeakRef&& orig) noexcept
      : obj_(std::exchange(orig.obj_, nullptr)) {}
  ScopedJavaGlobalWeakRef(JNIEnv* env, JavaRef<T> obj) {
    internal::AssumeThreadEnv(env);
    obj_ = internal::NewWeakGlobalRef(env, obj.obj());
  }
  ~ScopedJavaGlobalWeakRef() { reset(); }

  ScopedJavaGlobalWeakRef& operator=(const ScopedJavaGlobalWeakRef& rhs) {
    internal::AssignWeakGlobalRef(obj_, rhs.obj_);
    return *this;
  }
  ScopedJavaGlobalWeakRef& operator=(ScopedJavaGlobalWeakRef&& rhs) noexcept {
    std::swap(obj_, rhs.obj_);
    return *this;
  }

  ScopedJavaLocalRef<T> get(JNIEnv* env) const {
    return jni_zero::AdoptRef(
        env, static_cast<T>(internal::NewLocalRefFromWeak(env, obj_)));
  }

  // Returns true if the weak reference has not been initialized to point at
  // an object (or has had reset() called).
  // Do not call this to test if the object referred to still exists! The weak
  // reference remains initialized even if the target object has been collected.
  bool is_uninitialized() const { return obj_ == nullptr; }

  void reset() noexcept {
    internal::ReleaseWeakGlobalRef(std::exchange(obj_, nullptr));
  }

 private:
  jweak obj_ = nullptr;
};

// A global JavaRef that will never be released.
template <typename T = jobject>
class JNI_ZERO_TRIVIAL_ABI LeakedJavaGlobalRef
    : public internal::JavaRefBase<T> {
 public:
  constexpr LeakedJavaGlobalRef() = default;
  constexpr LeakedJavaGlobalRef(std::nullptr_t) {}

  LeakedJavaGlobalRef(const LeakedJavaGlobalRef& other) = delete;
  LeakedJavaGlobalRef& operator=(const LeakedJavaGlobalRef&) = delete;
  LeakedJavaGlobalRef(LeakedJavaGlobalRef&& other) = default;
  LeakedJavaGlobalRef& operator=(LeakedJavaGlobalRef&&) = default;
  ~LeakedJavaGlobalRef() = default;

  // Safe under -fno-strict-aliasing: all ref types are standard-layout with
  // jobject obj_ as their sole member in the shared JavaRefBase<jobject> base.
  operator const JavaRef<T>&() const JNI_ZERO_LIFETIME_BOUND {
    return *reinterpret_cast<const JavaRef<T>*>(this);
  }

  void Reset() noexcept {
    internal::JavaRefBase<jobject>::ReleaseGlobalRef(
        std::exchange(this->obj_, nullptr));
  }

  template <IsJavaRef Ref>
    requires internal::IsConvertibleJObject<T, typename Ref::JavaType>
  void Reset(JNIEnv* env, const Ref& j_object) {
    internal::AssumeThreadEnv(env);
    internal::JavaRefBase<jobject>::SetNewGlobalRef(env, j_object.obj());
  }

  template <IsJavaRef Ref>
    requires internal::IsConvertibleJObject<T, typename Ref::JavaType>
  void ResetAndLeak(JNIEnv* env, const Ref& j_object) {
    internal::AssumeThreadEnv(env);
    this->obj_ =
        internal::JavaRefBase<jobject>::NewGlobalRef(env, j_object.obj());
  }

  // Create a local reference.
  ScopedJavaLocalRef<T> AsLocalRef(JNIEnv* env) const {
    return ScopedJavaLocalRef<T>(env, *this);
  }
};

namespace internal {

inline bool JavaRefBase<jobject>::IsSameObject(JNIEnv* env,
                                               JavaRef<jobject> other) const {
  return env->IsSameObject(obj_, other.obj());
}

template <typename T, typename Base>
  requires IsJobject<T>
inline void JavaRefTypedBase<T, Base>::Set(JNIEnv* env,
                                           size_t index,
                                           JavaRef<jobject> value) const
  requires std::is_same_v<T, jobjectArray>
{
  env->SetObjectArrayElement(this->obj(), static_cast<int32_t>(index),
                             value.obj());
  CheckException(env);
}

template <typename T, typename Base>
  requires IsJobject<T>
inline ScopedJavaLocalRef<jobject> JavaRefTypedBase<T, Base>::Get(
    JNIEnv* env,
    size_t index) const
  requires std::is_same_v<T, jobjectArray>
{
  jobject obj =
      env->GetObjectArrayElement(this->obj(), static_cast<int32_t>(index));
  return jni_zero::AdoptRef(env, obj);
}

template <typename T, typename Base>
  requires IsJobject<T>
template <typename U>
inline void JavaRefTypedBase<T, Base>::CopyTo(
    JNIEnv* env,
    std::vector<ScopedJavaLocalRef<U>>* buf) const
  requires std::is_convertible_v<T, jobjectArray>
{
  jobjectArray arr = this->obj();
  int32_t length = this->GetLength(env);
  for (int32_t i = 0; i < length; i++) {
    jobject obj = env->GetObjectArrayElement(arr, i);
    buf->push_back(ScopedJavaLocalRef<U>::Adopt(env, static_cast<U>(obj)));
  }
}

template <typename T, typename Base>
  requires IsJobject<T>
inline ScopedJavaLocalRef<T> JavaRefTypedBase<_JObjectArray<T>*, Base>::Get(
    JNIEnv* env,
    size_t index) const {
  jobject obj =
      env->GetObjectArrayElement(this->obj(), static_cast<int32_t>(index));
  return jni_zero::AdoptRef(env, static_cast<T>(obj));
}

}  // namespace internal

// Identity overloads for FromJniType when the destination type is already a
// JavaRef.

// Casts an existing JavaRef to a const lvalue reference to a compatible
// non-owning JavaRef (e.g. JavaRef<T>&) without creating a new JNI reference.
template <typename T, typename RefType>
  requires(IsJavaRef<T> && IsJavaRef<RefType> &&
           std::is_lvalue_reference_v<T> && internal::IsNonOwningJavaRef<T>)
inline const JavaRef<typename std::remove_cvref_t<T>::JavaType>& FromJniType(
    const RefType& obj JNI_ZERO_LIFETIME_BOUND) {
  using DestJType = typename std::remove_cvref_t<T>::JavaType;
  using SrcJType = typename RefType::JavaType;
  static_assert(internal::IsConvertibleJObject<DestJType, SrcJType>,
                "Cannot convert between incompatible JavaRef types.");
  static_assert(std::is_const_v<std::remove_reference_t<T>>,
                "JavaRef reference conversions must be const.");
  return obj.template As<DestJType>();
}

// Casts an existing JavaRef to a compatible non-owning JavaRef by value
// without creating a new JNI reference.
template <typename T, typename RefType>
  requires(IsJavaRef<T> && IsJavaRef<RefType> &&
           !std::is_lvalue_reference_v<T> && internal::IsNonOwningJavaRef<T>)
inline std::remove_cvref_t<T> FromJniType(
    const RefType& obj JNI_ZERO_LIFETIME_BOUND) {
  using DestJType = typename std::remove_cvref_t<T>::JavaType;
  using SrcJType = typename RefType::JavaType;
  static_assert(internal::IsConvertibleJObject<DestJType, SrcJType>,
                "Cannot convert between incompatible JavaRef types.");
  return obj.template As<DestJType>();
}

// Disallow binding an lvalue reference return to a temporary JavaRef, or
// converting a temporary owning JavaRef (e.g. AdoptRef()) into a non-owning
// JavaRef (which would dangle once the temporary is destroyed).
template <typename T, typename RefType>
  requires(IsJavaRef<T> && IsJavaRef<RefType> &&
           internal::IsNonOwningJavaRef<T> &&
           (std::is_lvalue_reference_v<T> ||
            !internal::IsNonOwningJavaRef<RefType>))
void FromJniType(const RefType&&) = delete;

// Legacy 2-arg forwarders for non-owning JavaRef conversions passing JNIEnv*.
// The concrete `const JavaRef<jobject>&` overload matches type_conversions.h's
// unconstrained V1 base template so C++20 partial ordering ranks it strictly
// more specialized when the argument has static type `JavaRef<jobject>`.
template <typename T>
  requires(IsJavaRef<T> && internal::IsNonOwningJavaRef<T>)
inline decltype(auto) FromJniType(JNIEnv* env,
                                  const JavaRef<jobject>& obj
                                      JNI_ZERO_LIFETIME_BOUND) {
  return FromJniType<T>(obj);
}

template <typename T, typename RefType>
  requires(IsJavaRef<T> && IsJavaRef<RefType> &&
           !std::same_as<RefType, JavaRef<jobject>> &&
           internal::IsNonOwningJavaRef<T>)
inline decltype(auto) FromJniType(JNIEnv* env,
                                  const RefType& obj JNI_ZERO_LIFETIME_BOUND) {
  return FromJniType<T>(obj);
}

// Converts an existing JavaRef to an owning JavaRef (ScopedJavaLocalRef or
// ScopedJavaGlobalRef). Moving an rvalue owning ref into a compatible ref of
// the same kind transfers ownership without creating a new JNI reference; all
// other conversions create a new JNI reference of the requested kind.
template <typename T, typename RefType>
  requires(IsJavaRef<T> && IsJavaRef<RefType> &&
           !internal::IsNonOwningJavaRef<T>)
inline std::remove_cvref_t<T> FromJniType(RefType&& obj) {
  using DecayedT = std::remove_cvref_t<T>;
  using DestJType = typename DecayedT::JavaType;
  using SrcJType = typename std::remove_cvref_t<RefType>::JavaType;
  static_assert(internal::IsConvertibleJObject<DestJType, SrcJType>,
                "Cannot convert between incompatible JavaRef types.");
  static_assert(!std::same_as<DecayedT, LeakedJavaGlobalRef<DestJType>>,
                "Cannot convert to LeakedJavaGlobalRef; use "
                "ScopedJavaLocalRef or ScopedJavaGlobalRef.");
  if constexpr (!std::same_as<DecayedT, LeakedJavaGlobalRef<DestJType>>) {
    return DecayedT(std::forward<RefType>(obj));
  }
}

// Legacy 2-arg forwarders for owning JavaRef conversions passing JNIEnv*.
template <typename T>
  requires(IsJavaRef<T> && !internal::IsNonOwningJavaRef<T>)
inline std::remove_cvref_t<T> FromJniType(JNIEnv* env,
                                          const JavaRef<jobject>& obj) {
  internal::AssumeThreadEnv(env);
  return FromJniType<T>(obj);
}

template <typename T, typename RefType>
  requires(IsJavaRef<T> && IsJavaRef<RefType> &&
           !std::same_as<RefType, JavaRef<jobject>> &&
           !internal::IsNonOwningJavaRef<T>)
inline std::remove_cvref_t<T> FromJniType(JNIEnv* env, const RefType& obj) {
  internal::AssumeThreadEnv(env);
  return FromJniType<T>(obj);
}

}  // namespace jni_zero

#if defined(JNI_ZERO_BUILD_WITH_CHROMIUM)
namespace base::internal {
template <typename T>
struct StorageTraits;

template <typename T>
struct StorageTraits<jni_zero::JavaRef<T>> {
  using Type = jni_zero::JavaRef<T>;
  static constexpr bool value = [] {
    static_assert(
        sizeof(T) == 0,
        "JavaRef<T> is a non-owning reference and cannot be bound in a "
        "callback. Bind ScopedJavaGlobalRef<T> instead.");
    return false;
  }();
};
}  // namespace base::internal
#endif

#endif  // JNI_ZERO_JAVA_REFS_H_
