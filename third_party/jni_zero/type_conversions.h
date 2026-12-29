// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// IWYU pragma: private, include "third_party/jni_zero/jni_zero.h"

// FromJniType / ToJniType conversions that are #included from jni_zero.h
#ifndef JNI_ZERO_TYPE_CONVERSIONS_H_
#define JNI_ZERO_TYPE_CONVERSIONS_H_

#include <jni.h>

#include <concepts>
#include <cstddef>
#include <type_traits>
#include <utility>

#include "third_party/jni_zero/compiler_specific.h"
#include "third_party/jni_zero/java_refs.h"

#define JNI_ZERO_ENABLE_TYPE_CONVERSIONS 1

namespace jni_zero {

#define JNI_ZERO_CONVERSION_FAILED_MSG(name)                               \
  "Failed to find a " name                                                 \
  " specialization for the given type. Did you forget to include the "     \
  "header file that declares it?\n"                                        \
  "If this error originates from a generated _jni.h file, make sure that " \
  "the header that declares the specialization is #included before the "   \
  "_jni.h one."

// Primary template for C++ -> Java type conversions.
// Specialize this struct for a (JType, CppType) pair, returning
// `ScopedJavaLocalRef<JType>` for object types (or `JType` for primitives).
// `JNIEnv*` may be omitted if the conversion does not need it (e.g. primitives
// or pure wrappers like std::optional):
//
//   template <>
//   struct ToJniTrait<JMyClass, MyCppType> {
//     static ScopedJavaLocalRef<JMyClass> Convert(JNIEnv* env,
//                                                 const MyCppType& from);
//   };
template <typename JType, typename CppType>
struct ToJniTrait;

// Primary template for Java -> C++ type conversions.
// Specialize this struct for a (CppType, JType) pair, accepting
// `JavaRef<JType>` by value for object types (or `JType` for primitives).
// `JNIEnv*` may be omitted if the conversion does not need it:
//
//   template <>
//   struct FromJniTrait<MyCppType, JMyClass> {
//     static MyCppType Convert(JNIEnv* env, JavaRef<JMyClass> from);
//   };
template <typename CppType, typename JType>
struct FromJniTrait;

namespace internal {

template <typename JType, typename CppType, typename... ExtraArgs>
concept HasToJniTraitWithEnv =
    requires(JNIEnv* env, CppType&& from, ExtraArgs... extra) {
      ToJniTrait<JType, std::decay_t<CppType>>::Convert(
          env, std::forward<CppType>(from), extra...);
    };

template <typename JType, typename CppType, typename... ExtraArgs>
concept HasToJniTraitWithoutEnv = requires(CppType&& from, ExtraArgs... extra) {
  ToJniTrait<JType, std::decay_t<CppType>>::Convert(std::forward<CppType>(from),
                                                    extra...);
};

template <typename JType, typename CppType, typename... ExtraArgs>
concept HasToJniTrait = HasToJniTraitWithEnv<JType, CppType, ExtraArgs...> ||
                        HasToJniTraitWithoutEnv<JType, CppType, ExtraArgs...>;

template <typename JType, typename CppType>
concept HasToJniTraitWithClass = HasToJniTrait<JType, CppType, jclass>;

template <typename CppType, typename JType>
concept HasFromJniObjectTraitWithEnv =
    IsJobject<JType> && requires(JNIEnv* env, JavaRef<JType> from) {
      FromJniTrait<CppType, JType>::Convert(env, from);
    };

template <typename CppType, typename JType>
concept HasFromJniObjectTraitWithoutEnv =
    IsJobject<JType> && requires(JavaRef<JType> from) {
      FromJniTrait<CppType, JType>::Convert(from);
    };

template <typename CppType, typename JType>
concept HasFromJniObjectTrait = HasFromJniObjectTraitWithEnv<CppType, JType> ||
                                HasFromJniObjectTraitWithoutEnv<CppType, JType>;

template <typename CppType, typename JType>
concept HasFromJniPrimitiveTraitWithEnv =
    IsPrimitiveType<JType> && requires(JNIEnv* env, JType from) {
      FromJniTrait<CppType, JType>::Convert(env, from);
    };

template <typename CppType, typename JType>
concept HasFromJniPrimitiveTraitWithoutEnv =
    IsPrimitiveType<JType> &&
    requires(JType from) { FromJniTrait<CppType, JType>::Convert(from); };

template <typename JType, typename CppType, typename... ExtraArgs>
inline decltype(auto) InvokeToJniTrait(JNIEnv* env,
                                       CppType&& from,
                                       ExtraArgs... extra) {
  using DecayedCpp = std::decay_t<CppType>;
  if constexpr (HasToJniTraitWithEnv<JType, CppType, ExtraArgs...>) {
    return ToJniTrait<JType, DecayedCpp>::Convert(
        env, std::forward<CppType>(from), extra...);
  } else {
    return ToJniTrait<JType, DecayedCpp>::Convert(std::forward<CppType>(from),
                                                  extra...);
  }
}

template <typename JType, typename CppType, typename... ExtraArgs>
inline decltype(auto) InvokeToJniTrait(CppType&& from, ExtraArgs... extra) {
  using DecayedCpp = std::decay_t<CppType>;
  if constexpr (HasToJniTraitWithEnv<JType, CppType, ExtraArgs...>) {
    return ToJniTrait<JType, DecayedCpp>::Convert(
        GetThreadEnv(), std::forward<CppType>(from), extra...);
  } else {
    return ToJniTrait<JType, DecayedCpp>::Convert(std::forward<CppType>(from),
                                                  extra...);
  }
}

template <typename CppType, typename JType>
inline decltype(auto) InvokeFromJniObjectTrait(JNIEnv* env,
                                               JavaRef<JType> obj) {
  if constexpr (HasFromJniObjectTraitWithEnv<CppType, JType>) {
    return FromJniTrait<CppType, JType>::Convert(env, obj);
  } else {
    return FromJniTrait<CppType, JType>::Convert(obj);
  }
}

template <typename CppType, typename JType>
inline decltype(auto) InvokeFromJniObjectTrait(JavaRef<JType> obj) {
  if constexpr (HasFromJniObjectTraitWithEnv<CppType, JType>) {
    return FromJniTrait<CppType, JType>::Convert(GetThreadEnv(), obj);
  } else {
    return FromJniTrait<CppType, JType>::Convert(obj);
  }
}

template <typename T>
concept IsTriviallyDestructibleComplete =
    requires { sizeof(T); } && std::is_trivially_destructible_v<T>;

}  // namespace internal

// True when a C++ value of type `T` may hold JNI local references (e.g.
// `JavaRef<...>`, `ScopedJavaLocalRef<...>`, or a struct/container holding one)
// that must outlive an enclosing `ScopedJavaLocalFrame`. Defaults to true for
// any incomplete or non-trivially-destructible type for safety; trivially
// destructible types (primitives, enums, pointers, POD structs) and global refs
// default to false (STL specializations for strings, `std::optional`,
// `std::unique_ptr`, `std::pair`, `std::tuple`, and containers live in
// `default_conversions.h`). Specialize to false for non-trivial custom types
// that do not hold any local refs.
template <typename T>
inline constexpr bool kHoldsLocalRef =
    !internal::IsTriviallyDestructibleComplete<std::remove_cvref_t<T>>;

template <typename T>
  requires(!std::same_as<T, std::remove_cvref_t<T>>)
inline constexpr bool kHoldsLocalRef<T> =
    kHoldsLocalRef<std::remove_cvref_t<T>>;

template <typename T>
inline constexpr bool kHoldsLocalRef<JavaRef<T>> = true;

template <typename T>
inline constexpr bool kHoldsLocalRef<ScopedJavaGlobalRef<T>> = false;

template <typename T>
inline constexpr bool kHoldsLocalRef<ScopedJavaGlobalWeakRef<T>> = false;

// Allow null literal conversions to any jobject subclass.
template <typename JType>
  requires internal::IsJobject<JType>
struct ToJniTrait<JType, std::nullptr_t> {
  static ScopedJavaLocalRef<JType> Convert(std::nullptr_t) { return nullptr; }
};

// Allow conversions using raw pointers by wrapping non-pointer ToJniTrait
// specializations. Exact specializations for pointer types (e.g.
// ToJniTrait<jstring, const char*> or ToJniTrait<JProfile, Profile*>) take
// precedence over this partial specialization.
template <typename JType, typename T>
  requires internal::IsJobject<JType> &&
           internal::HasToJniTrait<JType, const std::remove_cv_t<T>&>
struct ToJniTrait<JType, T*> {
  static ScopedJavaLocalRef<JType> Convert(T* value) {
    if (!value) {
      return nullptr;
    }
    return internal::InvokeToJniTrait<JType>(*value);
  }
};

// ============================================================================
// Legacy V1 conversion templates (deprecated; prefer specializing ToJniTrait /
// FromJniTrait). Retained to allow incremental migration across repositories.
// TODO(crbug.com/495461275): Remove once all V1 conversions are migrated.
// ============================================================================

// Base template that is resolved only when other specializations are missing.
// Kept unconstrained so constrained overloads (IsJavaRef, non-decayed types)
// are strictly more specialized and explicit V1 specializations continue to
// match.
template <typename T>
inline T FromJniType(JNIEnv* env, const JavaRef<jobject>& obj) {
  if constexpr (internal::HasFromJniObjectTrait<T, jobject>) {
    return internal::InvokeFromJniObjectTrait<T, jobject>(env, obj);
  } else {
    static_assert(sizeof(T) == 0,
                  JNI_ZERO_CONVERSION_FAILED_MSG("FromJniType"));
  }
}

// Handles non-JavaRef types that are passed by reference or have cv-qualifiers
// by decaying them to their base type and calling the base FromJniType.
template <typename T>
  requires(!IsJavaRef<T> && !std::same_as<T, std::decay_t<T>>)
inline auto FromJniType(JNIEnv* env, const JavaRef<jobject>& obj) {
  return FromJniType<std::decay_t<T>>(env, obj);
}

// Base template that is resolved only when other specializations are missing.
template <typename T>
  requires(!internal::IsPrimitiveType<T> && !internal::IsJobject<T>)
inline ScopedJavaLocalRef<jobject> ToJniType(JNIEnv* env, const T& obj) {
  if constexpr (internal::HasToJniTrait<jobject, const T&>) {
    return internal::InvokeToJniTrait<jobject>(env, obj);
  } else {
    static_assert(sizeof(T) == 0, JNI_ZERO_CONVERSION_FAILED_MSG("ToJniType"));
  }
}

// Allow legacy V1 conversions using pointers by wrapping non-pointer V1
// conversions.
template <typename T>
  requires(!internal::IsJobject<T>)
inline ScopedJavaLocalRef<jobject> ToJniType(JNIEnv* env, T* value) {
  if constexpr (internal::HasToJniTrait<jobject, T*>) {
    return internal::InvokeToJniTrait<jobject>(env, value);
  } else {
    if (!value) {
      return nullptr;
    }
    return ToJniType(env, *value);
  }
}

// ============================================================================
// V2 conversion wrappers (caller specifies destination type).
// ============================================================================

// Converts a C++ value to a ScopedJavaLocalRef<JType>.
template <typename JType, typename CppType>
  requires internal::IsJobject<JType>
inline ScopedJavaLocalRef<JType> ToJniType(CppType&& from) {
  using DecayedCpp = std::decay_t<CppType>;
  if constexpr (internal::HasToJniTrait<JType, CppType>) {
    return internal::InvokeToJniTrait<JType>(std::forward<CppType>(from));
  } else if constexpr (IsJavaRef<DecayedCpp>) {
    using SrcJType = typename DecayedCpp::JavaType;
    static_assert(internal::IsConvertibleJObject<JType, SrcJType>,
                  "Cannot convert between incompatible JavaRef types.");
    if constexpr (std::same_as<CppType, ScopedJavaLocalRef<SrcJType>>) {
      return ScopedJavaLocalRef<JType>(std::move(from));
    } else {
      return ScopedJavaLocalRef<JType>(from);
    }
  } else if constexpr (internal::IsJObjectArray<JType> &&
                       internal::HasToJniTraitWithClass<JType, CppType>) {
    static_assert(
        sizeof(CppType) == 0,
        "ToJniType<JArray<T>> requires an explicit element jclass argument "
        "for non-builtin element types.");
    return nullptr;
  } else {
    // Legacy V1 fallback for types not yet migrated to ToJniTrait.
    // TODO(crbug.com/495461275): Remove once all V1 conversions are migrated.
    return ToJniType(internal::GetThreadEnv(), std::forward<CppType>(from))
        .template As<JType>();
  }
}

// Converts a C++ container (or std::optional thereof) to a Java object array
// using an explicit element jclass (e.g. passed from Java for R8-obfuscated
// element classes).
template <typename JArrayType, typename CppType>
  requires internal::IsJObjectArray<JArrayType>
inline ScopedJavaLocalRef<JArrayType> ToJniType(CppType&& from, jclass clazz) {
  static_assert(internal::HasToJniTraitWithClass<JArrayType, CppType>,
                JNI_ZERO_CONVERSION_FAILED_MSG("ToJniTrait"));
  return internal::InvokeToJniTrait<JArrayType>(std::forward<CppType>(from),
                                                clazz);
}

namespace internal {

// Converts |from| to a Java object argument suitable for passing to a
// `JavaRef<jobject>` parameter. If |from| is already a compatible JavaRef,
// returns a non-owning reference to it directly without creating a new local
// ref (so the returned reference must not outlive |from|).
template <typename JType, IsJavaRef RefType>
  requires IsJobject<JType>
inline const JavaRef<jobject>& ToJniArg(
    const RefType& from JNI_ZERO_LIFETIME_BOUND) {
  static_assert(IsConvertibleJObject<JType, typename RefType::JavaType>,
                "Cannot convert between incompatible JavaRef types.");
  return from.template As<jobject>();
}

template <typename JType, typename CppType>
  requires(IsJobject<JType> && !IsJavaRef<std::remove_cvref_t<CppType>>)
inline ScopedJavaLocalRef<JType> ToJniArg(CppType&& from) {
  return ToJniType<JType>(std::forward<CppType>(from));
}

// Converts `from` to a raw `JType` inside an active `ScopedJavaLocalFrame`:
// borrows compatible `JavaRef` inputs directly (no extra local ref) and
// releases newly converted `ScopedJavaLocalRef`s so the enclosing local frame
// frees them in bulk on pop/reset. Takes `const CppType&` so wrapper types
// holding an outer-frame ref (e.g. `std::optional<ScopedJavaLocalRef<T>>`)
// copy into a fresh inner-frame ref instead of moving the outer-frame ref,
// which `.Release()` would otherwise leak past `PopLocalFrame`.
template <typename JType, typename CppType>
  requires IsJobject<JType>
inline JType ToJniInFrame(const CppType& from) {
  if constexpr (IsJavaRef<CppType>) {
    return static_cast<JType>(ToJniArg<JType>(from).obj());
  } else {
    return ToJniType<JType>(from).Release();
  }
}

template <typename JArrayType, typename CppType>
  requires IsJObjectArray<JArrayType>
inline JArrayType ToJniInFrame(const CppType& from, jclass clazz) {
  return ToJniType<JArrayType>(from, clazz).Release();
}

}  // namespace internal

// Converts a C++ value to a JNI primitive type.
template <typename JType, typename CppType>
  requires internal::IsPrimitiveType<JType>
inline JType ToJniType(CppType&& from) {
  using DecayedCpp = std::decay_t<CppType>;
  if constexpr (internal::HasToJniTrait<JType, CppType>) {
    return internal::InvokeToJniTrait<JType>(std::forward<CppType>(from));
  } else if constexpr (std::is_arithmetic_v<DecayedCpp> ||
                       std::is_enum_v<DecayedCpp>) {
    return static_cast<JType>(from);
  } else {
    static_assert(sizeof(CppType) == 0,
                  JNI_ZERO_CONVERSION_FAILED_MSG("ToJniTrait"));
  }
}

// Converts a JavaRef of type JType to CppType.
template <typename CppType, IsJavaRef RefType>
  requires(!IsJavaRef<CppType>)
inline std::decay_t<CppType> FromJniType(const RefType& obj) {
  using DecayedCpp = std::decay_t<CppType>;
  using JType = typename RefType::JavaType;
  if constexpr (internal::HasFromJniObjectTrait<DecayedCpp, JType>) {
    return internal::InvokeFromJniObjectTrait<DecayedCpp, JType>(
        obj.template As<JType>());
  } else if constexpr (internal::HasFromJniObjectTrait<DecayedCpp, jobject>) {
    return internal::InvokeFromJniObjectTrait<DecayedCpp, jobject>(
        obj.template As<jobject>());
  } else {
    // Legacy V1 fallback for types not yet migrated to FromJniTrait.
    // TODO(crbug.com/495461275): Remove once all V1 conversions are migrated.
    return FromJniType<DecayedCpp>(internal::GetThreadEnv(),
                                   obj.template As<jobject>());
  }
}

// Legacy 2-arg forwarder for existing call sites passing JNIEnv*.
template <typename CppType, IsJavaRef RefType>
  requires(!IsJavaRef<CppType> &&
           !std::same_as<typename RefType::JavaType, jobject>)
inline std::decay_t<CppType> FromJniType(JNIEnv* env, const RefType& obj) {
  internal::AssumeThreadEnv(env);
  return FromJniType<CppType>(obj);
}

// Converts a JNI primitive value to CppType.
template <typename CppType, typename JType>
  requires(!IsJavaRef<CppType> && internal::IsPrimitiveType<JType>)
inline std::decay_t<CppType> FromJniType(JType from) {
  using DecayedCpp = std::decay_t<CppType>;
  if constexpr (internal::HasFromJniPrimitiveTraitWithEnv<DecayedCpp, JType>) {
    return FromJniTrait<DecayedCpp, JType>::Convert(internal::GetThreadEnv(),
                                                    from);
  } else if constexpr (internal::HasFromJniPrimitiveTraitWithoutEnv<DecayedCpp,
                                                                    JType>) {
    return FromJniTrait<DecayedCpp, JType>::Convert(from);
  } else if constexpr (std::is_arithmetic_v<DecayedCpp> ||
                       std::is_enum_v<DecayedCpp>) {
    return static_cast<DecayedCpp>(from);
  } else {
    static_assert(sizeof(CppType) == 0,
                  JNI_ZERO_CONVERSION_FAILED_MSG("FromJniTrait"));
  }
}

template <typename CppType, typename JType>
  requires(!IsJavaRef<CppType> && internal::IsPrimitiveType<JType>)
inline std::decay_t<CppType> FromJniType(JNIEnv* env, JType from) {
  if constexpr (internal::HasFromJniPrimitiveTraitWithEnv<std::decay_t<CppType>,
                                                          JType>) {
    internal::AssumeThreadEnv(env);
  }
  return FromJniType<CppType>(from);
}

#undef JNI_ZERO_CONVERSION_FAILED_MSG

}  // namespace jni_zero

#endif  // JNI_ZERO_TYPE_CONVERSIONS_H_
