// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// FromJniType / ToJniType conversions that are not #included from jni_zero.h
// (and are thus optional).
#ifndef JNI_ZERO_DEFAULT_CONVERSIONS_H_
#define JNI_ZERO_DEFAULT_CONVERSIONS_H_

#include <concepts>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include "third_party/jni_zero/common_apis.h"
#include "third_party/jni_zero/jni_zero.h"

namespace jni_zero {

namespace internal {
template <typename T>
std::vector<T> FromJniPrimitiveArray(JNIEnv* env, JavaRef<jarray> j_array);
template <typename T>
ScopedJavaLocalRef<jarray> ToJniPrimitiveArray(JNIEnv* env,
                                               std::span<const T> span);
ScopedJavaLocalRef<jbooleanArray> ToJniPrimitiveArray(
    JNIEnv* env,
    const std::vector<bool>& vec);
}  // namespace internal

#define DECLARE_PRIMITIVE_ARRAY_CONVERSIONS(T)                                \
  namespace internal {                                                        \
  template <>                                                                 \
  std::vector<T> FromJniPrimitiveArray<T>(JNIEnv * env,                       \
                                          JavaRef<jarray> j_array);           \
  template <>                                                                 \
  ScopedJavaLocalRef<jarray> ToJniPrimitiveArray<T>(JNIEnv * env,             \
                                                    std::span<const T> span); \
  }

DECLARE_PRIMITIVE_ARRAY_CONVERSIONS(int64_t)
DECLARE_PRIMITIVE_ARRAY_CONVERSIONS(uint64_t)
DECLARE_PRIMITIVE_ARRAY_CONVERSIONS(int32_t)
DECLARE_PRIMITIVE_ARRAY_CONVERSIONS(uint32_t)
DECLARE_PRIMITIVE_ARRAY_CONVERSIONS(int16_t)
DECLARE_PRIMITIVE_ARRAY_CONVERSIONS(uint16_t)
DECLARE_PRIMITIVE_ARRAY_CONVERSIONS(char16_t)
DECLARE_PRIMITIVE_ARRAY_CONVERSIONS(int8_t)
DECLARE_PRIMITIVE_ARRAY_CONVERSIONS(uint8_t)
DECLARE_PRIMITIVE_ARRAY_CONVERSIONS(char)
DECLARE_PRIMITIVE_ARRAY_CONVERSIONS(bool)
DECLARE_PRIMITIVE_ARRAY_CONVERSIONS(float)
DECLARE_PRIMITIVE_ARRAY_CONVERSIONS(double)

#undef DECLARE_PRIMITIVE_ARRAY_CONVERSIONS

// ============================================================================
// V2 ToJniTrait / FromJniTrait specializations
// ============================================================================

namespace internal {

template <typename T>
concept HasReserve = requires(T& t) { t.reserve(0); };

template <typename T>
concept HasPushBack =
    requires(T& t, typename T::value_type v) { t.push_back(std::move(v)); };

template <typename T>
concept HasInsert =
    requires(T& t, typename T::value_type v) { t.insert(std::move(v)); };

template <typename T>
concept IsMap = requires(const T& t) {
  typename T::key_type;
  typename T::mapped_type;
};

template <typename T>
concept IsContainer = requires(const T& t) {
  requires !IsMap<T>;
  typename T::value_type;
  t.begin();
  t.end();
  t.size();
};

template <typename T>
struct is_std_string_like : std::false_type {};

template <typename CharT, typename Traits, typename Alloc>
struct is_std_string_like<std::basic_string<CharT, Traits, Alloc>>
    : std::true_type {};

template <typename CharT, typename Traits>
struct is_std_string_like<std::basic_string_view<CharT, Traits>>
    : std::true_type {};

template <typename T>
concept IsStdStringLike = is_std_string_like<std::remove_cvref_t<T>>::value;

// Matches container types eligible for automatic JNI array/List/Collection
// conversions (excludes std::string / std::u16string / std::string_view).
template <typename T>
concept IsConvertibleContainer = IsContainer<T> && !IsStdStringLike<T>;

// TODO(agrieve): We should be able to at least define FromJniTrait() /
// ToJniTrait() for other container types by delegating to helpers that accept
// start/end pointers.
template <typename T>
concept IsEnumVector =
    IsContainer<T> && std::is_enum_v<typename T::value_type> && HasReserve<T> &&
    HasPushBack<T>;

template <typename JArrayType, typename T>
concept IsCompatiblePrimitiveArray =
    IsJPrimitiveArray<JArrayType> && IsPrimitiveType<T> &&
    std::same_as<typename _CanonicalJniPrimitiveType<T>::type,
                 typename _CanonicalJniPrimitiveType<
                     typename _JArrayElementType<JArrayType>::type>::type>;

}  // namespace internal

// Conversion from a Java object to std::optional<T>.
// A null Java reference results in std::nullopt.
// Non-owning JavaRef<T> is excluded because this overload cannot be
// lifetime-bound (owning T outlives j_object), so allowing
// std::optional<JavaRef<T>> would bypass lifetimebound dangling checks.
// JavaRef<T> is also already nullable.
template <typename T, typename JType>
  requires(internal::IsJobject<JType> && !internal::IsNonOwningJavaRef<T>)
struct FromJniTrait<std::optional<T>, JType> {
  static std::optional<T> Convert(JavaRef<JType> j_object) {
    if (!j_object) {
      return std::nullopt;
    }
    return FromJniType<T>(j_object);
  }
};

// Conversion from std::optional<T> to a Java object.
// std::nullopt results in a null Java reference.
template <typename JType, typename T>
  requires internal::IsJobject<JType>
struct ToJniTrait<JType, std::optional<T>> {
  template <typename Opt>
    requires std::same_as<std::remove_cvref_t<Opt>, std::optional<T>>
  static ScopedJavaLocalRef<JType> Convert(Opt&& opt_value) {
    if (!opt_value) {
      return nullptr;
    }
    return ToJniType<JType>(*std::forward<Opt>(opt_value));
  }

  template <typename Opt>
    requires(
        std::same_as<std::remove_cvref_t<Opt>, std::optional<T>> &&
        internal::HasToJniTraitWithClass<JType, decltype(*std::declval<Opt>())>)
  static ScopedJavaLocalRef<JType> Convert(Opt&& opt_value, jclass clazz) {
    if (!opt_value) {
      return nullptr;
    }
    return ToJniType<JType>(*std::forward<Opt>(opt_value), clazz);
  }
};

// Java primitive array -> std::vector<T>.
template <typename T, typename JArrayType>
  requires internal::IsCompatiblePrimitiveArray<JArrayType, T>
struct FromJniTrait<std::vector<T>, JArrayType> {
  static std::vector<T> Convert(JNIEnv* env, JavaRef<JArrayType> j_array) {
    return internal::FromJniPrimitiveArray<T>(env, j_array);
  }
};

// std::vector<bool> -> Java boolean[] (specialized separately because
// std::vector<bool> is bit-packed and lacks .data()).
template <typename JArrayType>
  requires internal::IsCompatiblePrimitiveArray<JArrayType, bool>
struct ToJniTrait<JArrayType, std::vector<bool>> {
  static ScopedJavaLocalRef<JArrayType> Convert(JNIEnv* env,
                                                const std::vector<bool>& vec) {
    return internal::ToJniPrimitiveArray(env, vec).template As<JArrayType>();
  }
};

// Contiguous primitive container (e.g. std::vector<T>, std::span, base::span,
// std::array) -> Java primitive array.
template <typename JArrayType, internal::IsConvertibleContainer ContainerType>
  requires(
      internal::IsCompatiblePrimitiveArray<
          JArrayType,
          std::remove_const_t<typename ContainerType::value_type>> &&
      requires(const ContainerType& c) {
        {
          c.data()
        } -> std::convertible_to<
            const std::remove_const_t<typename ContainerType::value_type>*>;
      })
struct ToJniTrait<JArrayType, ContainerType> {
  using ElemType = std::remove_const_t<typename ContainerType::value_type>;

  static ScopedJavaLocalRef<JArrayType> Convert(JNIEnv* env,
                                                const ContainerType& c) {
    return internal::ToJniPrimitiveArray<ElemType>(
               env, std::span<const ElemType>(c.data(), c.size()))
        .template As<JArrayType>();
  }
};

// Java int[] -> std::vector<Enum>.
template <internal::IsEnumVector ContainerType>
struct FromJniTrait<ContainerType, jintArray> {
  static ContainerType Convert(JNIEnv* env, JavaRef<jintArray> j_array) {
    std::vector<int32_t> int_vec =
        internal::FromJniPrimitiveArray<int32_t>(env, j_array);
    ContainerType ret;
    ret.reserve(int_vec.size());
    for (int32_t val : int_vec) {
      ret.push_back(static_cast<typename ContainerType::value_type>(val));
    }
    return ret;
  }
};

// std::vector<Enum> -> Java int[].
template <internal::IsEnumVector ContainerType>
struct ToJniTrait<jintArray, ContainerType> {
  static ScopedJavaLocalRef<jintArray> Convert(JNIEnv* env,
                                               const ContainerType& vec) {
    static_assert(sizeof(typename ContainerType::value_type) <= 4);
    std::vector<int32_t> int_vec;
    int_vec.reserve(vec.size());
    for (auto val : vec) {
      int_vec.push_back(static_cast<int32_t>(val));
    }
    return internal::ToJniPrimitiveArray<int32_t>(env, int_vec)
        .template As<jintArray>();
  }
};

// Java object array -> C++ container.
template <internal::IsConvertibleContainer ContainerType, typename JArrayType>
  requires(internal::IsJObjectArray<JArrayType> &&
           (internal::HasPushBack<ContainerType> ||
            internal::HasInsert<ContainerType>))
struct FromJniTrait<ContainerType, JArrayType> {
  using JElementType = typename internal::_JArrayElementType<JArrayType>::type;
  using ElementType = std::remove_const_t<typename ContainerType::value_type>;

  static ContainerType Convert(JNIEnv* env, JavaRef<JArrayType> j_object) {
    ContainerType ret;
    // If nullptr is a valid option, std::optional<> should be used. Without
    // std::optional<>, it's convenient to map null -> empty container. If null
    // is an invalid value, then the lack of @Nullable should catch this.
    if (!j_object) {
      return ret;
    }
    jobjectArray j_array = static_cast<jobjectArray>(j_object.obj());
    jsize array_jsize = env->GetArrayLength(j_array);
    if (array_jsize == 0) {
      return ret;
    }

    if constexpr (internal::HasReserve<ContainerType>) {
      ret.reserve(static_cast<size_t>(array_jsize));
    }
    for (jsize i = 0; i < array_jsize; ++i) {
      auto j_elem =
          static_cast<JElementType>(env->GetObjectArrayElement(j_array, i));
      if constexpr (internal::HasPushBack<ContainerType>) {
        ret.push_back(FromJniType<ElementType>(AdoptRef(env, j_elem)));
      } else {
        ret.insert(FromJniType<ElementType>(AdoptRef(env, j_elem)));
      }
    }
    return ret;
  }
};

// C++ container -> Java object array.
template <typename JArrayType, internal::IsConvertibleContainer ContainerType>
  requires internal::IsJObjectArray<JArrayType>
struct ToJniTrait<JArrayType, ContainerType> {
  using JElementType = typename internal::_JArrayElementType<JArrayType>::type;

  static ScopedJavaLocalRef<JArrayType> Convert(JNIEnv* env,
                                                const ContainerType& collection,
                                                jclass clazz) {
    jsize array_jsize = static_cast<jsize>(collection.size());
    ScopedJavaLocalRef<JArrayType> j_array =
        AdoptRef(env, static_cast<JArrayType>(
                          env->NewObjectArray(array_jsize, clazz, nullptr)));
    CheckException(env);
    jsize i = 0;
    for (auto&& value : collection) {
      env->SetObjectArrayElement(j_array.obj(), i++,
                                 internal::ToJniArg<JElementType>(value).obj());
    }
    return j_array;
  }
};

// Java Collection / List / Set -> C++ container.
template <internal::IsConvertibleContainer ContainerType,
          typename JCollectionType>
  requires(internal::IsJCollectionLike<JCollectionType> &&
           (internal::HasPushBack<ContainerType> ||
            internal::HasInsert<ContainerType>))
struct FromJniTrait<ContainerType, JCollectionType> {
  using JElementType =
      typename internal::_JCollectionElementType<JCollectionType>::type;

  static ContainerType Convert(JNIEnv* env,
                               JavaRef<JCollectionType> j_collection) {
    if (!j_collection) {
      return {};
    }
    ScopedJavaLocalRef<jobjectArray> arr = CollectionToArray(env, j_collection);
    return FromJniTrait<ContainerType, JArray<JElementType>>::Convert(
        env, arr.As<JArray<JElementType>>());
  }
};

// C++ container -> Java List / Collection.
template <typename JCollectionType,
          internal::IsConvertibleContainer ContainerType>
  requires(internal::IsJList<JCollectionType> ||
           internal::IsJCollection<JCollectionType>)
struct ToJniTrait<JCollectionType, ContainerType> {
  using JElementType =
      typename internal::_JCollectionElementType<JCollectionType>::type;

  static ScopedJavaLocalRef<JCollectionType> Convert(
      JNIEnv* env,
      const ContainerType& collection) {
    if (collection.size() == 0) {
      return g_empty_list.AsLocalRef(env).template As<JCollectionType>();
    }
    ScopedJavaLocalRef<JArray<JElementType>> arr =
        ToJniTrait<JArray<JElementType>, ContainerType>::Convert(
            env, collection, g_object_class);
    return ArrayToList(env, arr).template As<JCollectionType>();
  }
};

// Java Map -> C++ map-like container.
template <internal::IsMap ContainerType, typename JMapType>
  requires internal::IsJMap<JMapType>
struct FromJniTrait<ContainerType, JMapType> {
  using JKeyType = typename internal::_JMapTypes<JMapType>::key_type;
  using JValueType = typename internal::_JMapTypes<JMapType>::value_type;
  using KeyType = typename ContainerType::key_type;
  using ValueType = typename ContainerType::mapped_type;

  static ContainerType Convert(JNIEnv* env, JavaRef<JMapType> j_object) {
    ContainerType ret;
    if (!j_object) {
      return ret;
    }
    internal::AssumeThreadEnv(env);
    ScopedJavaLocalRef<jobjectArray> j_array = MapToArray(env, j_object);
    jsize array_jsize = env->GetArrayLength(j_array.obj());
    if (array_jsize == 0) {
      return ret;
    }
    if constexpr (internal::HasReserve<ContainerType>) {
      ret.reserve(static_cast<size_t>(array_jsize) / 2);
    }
    for (jsize i = 0; i < array_jsize; i += 2) {
      ret.emplace(FromJniType<KeyType>(AdoptRef(
                      env, static_cast<JKeyType>(
                               env->GetObjectArrayElement(j_array.obj(), i)))),
                  FromJniType<ValueType>(AdoptRef(
                      env, static_cast<JValueType>(env->GetObjectArrayElement(
                               j_array.obj(), i + 1)))));
    }
    return ret;
  }
};

// C++ map-like container -> Java Map.
template <typename JMapType, internal::IsMap ContainerType>
  requires internal::IsJMap<JMapType>
struct ToJniTrait<JMapType, ContainerType> {
  using JKeyType = typename internal::_JMapTypes<JMapType>::key_type;
  using JValueType = typename internal::_JMapTypes<JMapType>::value_type;

  static ScopedJavaLocalRef<JMapType> Convert(JNIEnv* env,
                                              const ContainerType& map) {
    jsize map_jsize = static_cast<jsize>(map.size());
    if (map_jsize == 0) {
      return g_empty_map.AsLocalRef(env).template As<JMapType>();
    }
    jsize array_jsize = map_jsize * 2;
    ScopedJavaLocalRef<jobjectArray> j_array = AdoptRef(
        env, env->NewObjectArray(array_jsize, g_object_class, nullptr));
    CheckException(env);

    jsize i = 0;
    for (auto const& [key, value] : map) {
      env->SetObjectArrayElement(j_array.obj(), i++,
                                 internal::ToJniArg<JKeyType>(key).obj());
      env->SetObjectArrayElement(j_array.obj(), i++,
                                 internal::ToJniArg<JValueType>(value).obj());
    }
    return ArrayToMap(env, j_array).template As<JMapType>();
  }
};

}  // namespace jni_zero
#endif  // JNI_ZERO_DEFAULT_CONVERSIONS_H_
