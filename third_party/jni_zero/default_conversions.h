// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// FromJniType / ToJniType conversions that are not #included from jni_zero.h
// (and are thus optional).
#ifndef JNI_ZERO_DEFAULT_CONVERSIONS_H_
#define JNI_ZERO_DEFAULT_CONVERSIONS_H_

#include <atomic>
#include <concepts>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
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
std::string FromJniByteArrayToString(JNIEnv* env, JavaRef<jbyteArray> j_array);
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

template <typename CharT, typename Traits, typename Alloc>
inline constexpr bool kHoldsLocalRef<std::basic_string<CharT, Traits, Alloc>> =
    false;

template <typename T>
inline constexpr bool kHoldsLocalRef<std::optional<T>> = kHoldsLocalRef<T>;

template <typename T, typename Deleter>
inline constexpr bool kHoldsLocalRef<std::unique_ptr<T, Deleter>> =
    kHoldsLocalRef<T>;

template <typename K, typename V>
inline constexpr bool kHoldsLocalRef<std::pair<K, V>> =
    kHoldsLocalRef<K> || kHoldsLocalRef<V>;

template <typename... Ts>
inline constexpr bool kHoldsLocalRef<std::tuple<Ts...>> =
    (kHoldsLocalRef<Ts> || ...);

template <typename C>
  requires(std::same_as<C, std::remove_cvref_t<C>> &&
           (internal::IsConvertibleContainer<C> || internal::IsMap<C>) &&
           !std::same_as<C, std::remove_cvref_t<typename C::value_type>>)
inline constexpr bool kHoldsLocalRef<C> =
    kHoldsLocalRef<typename C::value_type>;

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

// Java byte[] <-> std::string / std::string_view (raw bytes, no UTF-8
// conversion).
template <>
struct FromJniTrait<std::string, jbyteArray> {
  static std::string Convert(JNIEnv* env, JavaRef<jbyteArray> j_array) {
    return internal::FromJniByteArrayToString(env, j_array);
  }
};

template <typename T>
  requires(std::same_as<T, std::string> || std::same_as<T, std::string_view>)
struct ToJniTrait<jbyteArray, T> {
  static ScopedJavaLocalRef<jbyteArray> Convert(JNIEnv* env,
                                                std::string_view str) {
    return internal::ToJniPrimitiveArray<char>(
               env, std::span<const char>(str.data(), str.size()))
        .As<jbyteArray>();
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

namespace internal {

// Converts a raw local ref `j_elem` to `CppType`. When `kInFrame` is true, an
// enclosing `ScopedJavaLocalFrame` will bulk-free `j_elem` on pop/reset, so we
// wrap it with `CreateLeaky` to avoid a per-element `DeleteLocalRef`.
template <bool kInFrame, typename CppType, typename JType>
inline CppType FromJniInFrame(JNIEnv* env, JType j_elem) {
  if constexpr (kInFrame) {
    return FromJniType<CppType>(JavaRef<JType>::CreateLeaky(env, j_elem));
  } else {
    return FromJniType<CppType>(AdoptRef(env, j_elem));
  }
}

}  // namespace internal

// Java object array -> C++ container.
template <internal::IsConvertibleContainer ContainerType, typename JArrayType>
  requires(internal::IsJObjectArray<JArrayType> &&
           (internal::HasPushBack<ContainerType> ||
            internal::HasInsert<ContainerType>))
struct FromJniTrait<ContainerType, JArrayType> {
  using JElementType = typename internal::_JArrayElementType<JArrayType>::type;
  using ElementType = std::remove_const_t<typename ContainerType::value_type>;

  static ContainerType Convert(JNIEnv* env, JavaRef<JArrayType> j_object) {
    internal::AssumeThreadEnv(env);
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
    // Skip the chunked local frame if converted elements may retain JNI local
    // refs (e.g. `JavaRef<T>`, `ScopedJavaLocalRef<T>`,
    // `std::optional<ScopedJavaLocalRef<T>>`,
    // `std::vector<ScopedJavaLocalRef<T>>`, or non-trivially-destructible
    // custom types that have not specialized `kHoldsLocalRef<T> = false`),
    // since popping the frame would invalidate them.
    constexpr bool kRetainsLocalRef = kHoldsLocalRef<ElementType>;
    internal::ConditionalLocalFrame<!kRetainsLocalRef> frame(
        ScopedJavaLocalFrame::kChunkCapacity);
    for (jsize i = 0; i < array_jsize;) {
      auto j_elem =
          static_cast<JElementType>(env->GetObjectArrayElement(j_array, i));
      ElementType elem =
          internal::FromJniInFrame<!kRetainsLocalRef, ElementType>(env, j_elem);
      if constexpr (internal::HasPushBack<ContainerType>) {
        ret.push_back(std::move(elem));
      } else {
        ret.insert(std::move(elem));
      }
      frame.MaybeResetChunk(static_cast<size_t>(++i));
    }
    return ret;
  }
};

namespace internal {

// LINT.IfChange(BuiltinClass)
enum class BuiltinClass : uint8_t {
  kClass,
  kBoolean,
  kInteger,
  kLong,
  kFloat,
  kDouble,
  kBooleanArray,
  kByteArray,
  kCharArray,
  kShortArray,
  kIntArray,
  kLongArray,
  kFloatArray,
  kDoubleArray,
  kCount,
};
// LINT.ThenChange(//third_party/jni_zero/jni_zero.cc:BuiltinClass)

ScopedJavaLocalRef<jclass> GetArrayClassForElementClass(JNIEnv* env,
                                                        jclass element_class,
                                                        size_t dimensions);

jclass GetArrayClassForElementClass(JNIEnv* env,
                                    jclass element_class,
                                    std::atomic<jclass>* atomic_class_id,
                                    size_t dimensions);

jclass GetBuiltinClass(JNIEnv* env, BuiltinClass which);

template <typename JType>
concept HasBuiltinLeafClass =
    std::same_as<JType, jobject> || std::same_as<JType, jstring> ||
    std::same_as<JType, jclass> || std::same_as<JType, JBoolean> ||
    std::same_as<JType, JInteger> || std::same_as<JType, JLong> ||
    std::same_as<JType, JFloat> || std::same_as<JType, JDouble> ||
    IsJPrimitiveArray<JType>;

template <typename JType>
  requires HasBuiltinLeafClass<JType>
inline jclass GetBuiltinLeafClass(JNIEnv* env) {
  if constexpr (std::same_as<JType, jobject>) {
    return g_object_class;
  } else if constexpr (std::same_as<JType, jstring>) {
    return g_string_class;
  } else if constexpr (std::same_as<JType, jclass>) {
    return GetBuiltinClass(env, BuiltinClass::kClass);
  } else if constexpr (std::same_as<JType, JBoolean>) {
    return GetBuiltinClass(env, BuiltinClass::kBoolean);
  } else if constexpr (std::same_as<JType, JInteger>) {
    return GetBuiltinClass(env, BuiltinClass::kInteger);
  } else if constexpr (std::same_as<JType, JLong>) {
    return GetBuiltinClass(env, BuiltinClass::kLong);
  } else if constexpr (std::same_as<JType, JFloat>) {
    return GetBuiltinClass(env, BuiltinClass::kFloat);
  } else if constexpr (std::same_as<JType, JDouble>) {
    return GetBuiltinClass(env, BuiltinClass::kDouble);
  } else {
    using Elem = typename _CanonicalJniPrimitiveType<
        typename _JArrayElementType<JType>::type>::type;
    if constexpr (std::same_as<Elem, bool>) {
      return GetBuiltinClass(env, BuiltinClass::kBooleanArray);
    } else if constexpr (std::same_as<Elem, int8_t>) {
      return GetBuiltinClass(env, BuiltinClass::kByteArray);
    } else if constexpr (std::same_as<Elem, uint16_t>) {
      return GetBuiltinClass(env, BuiltinClass::kCharArray);
    } else if constexpr (std::same_as<Elem, int16_t>) {
      return GetBuiltinClass(env, BuiltinClass::kShortArray);
    } else if constexpr (std::same_as<Elem, int32_t>) {
      return GetBuiltinClass(env, BuiltinClass::kIntArray);
    } else if constexpr (std::same_as<Elem, int64_t>) {
      return GetBuiltinClass(env, BuiltinClass::kLongArray);
    } else if constexpr (std::same_as<Elem, float>) {
      return GetBuiltinClass(env, BuiltinClass::kFloatArray);
    } else if constexpr (std::same_as<Elem, double>) {
      return GetBuiltinClass(env, BuiltinClass::kDoubleArray);
    } else {
      static_assert(sizeof(Elem) == 0, "Unsupported primitive array type.");
    }
  }
}

template <typename JType>
struct _LeafArrayElementType {
  using type = JType;
  static constexpr size_t kDimensions = 0;
};

template <typename JArrayType>
  requires IsJObjectArray<JArrayType>
struct _LeafArrayElementType<JArrayType> {
  using Inner =
      _LeafArrayElementType<typename _JArrayElementType<JArrayType>::type>;
  using type = typename Inner::type;
  static constexpr size_t kDimensions = Inner::kDimensions + 1;
};

// Derives and caches the array jclass for |JElementType| (where
// IsJObjectArray<JElementType> and leaf type is concrete, not jobject) from
// |leaf_clazz|.
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunique-object-duplication"
template <typename JElementType>
  requires IsJObjectArray<JElementType>
inline jclass GetCachedArrayClassFromLeaf(JNIEnv* env, jclass leaf_clazz) {
  static std::atomic<jclass> cached_class(nullptr);
  jclass ret = cached_class.load(std::memory_order_acquire);
  if (!ret) {
    ret = GetArrayClassForElementClass(
        env, leaf_clazz, &cached_class,
        _LeafArrayElementType<JElementType>::kDimensions);
  }
  return ret;
}
#pragma clang diagnostic pop

}  // namespace internal

// C++ container -> Java object array.
template <typename JArrayType, internal::IsConvertibleContainer ContainerType>
  requires internal::IsJObjectArray<JArrayType>
struct ToJniTrait<JArrayType, ContainerType> {
  using JElementType = typename internal::_JArrayElementType<JArrayType>::type;
  using ElementType = std::remove_const_t<typename ContainerType::value_type>;

  // |leaf_clazz| is the leaf (non-array) element class (e.g. `Foo.class` for
  // both `Foo[]` and `Foo[][]`), allowing multi-dimensional app-class arrays to
  // avoid string-based FindClass lookups under R8.
  static ScopedJavaLocalRef<JArrayType> Convert(JNIEnv* env,
                                                const ContainerType& collection,
                                                jclass leaf_clazz) {
    internal::AssumeThreadEnv(env);
    jsize array_jsize = static_cast<jsize>(collection.size());
    ScopedJavaLocalRef<jclass> local_elem_clazz;
    jclass elem_clazz = leaf_clazz;
    if constexpr (internal::IsJObjectArray<JElementType>) {
      using LeafType =
          typename internal::_LeafArrayElementType<JElementType>::type;
      if constexpr (!std::same_as<LeafType, jobject>) {
        elem_clazz = internal::GetCachedArrayClassFromLeaf<JElementType>(
            env, leaf_clazz);
      } else {
        // Erased `jobject` leaves may differ across callers, so avoid caching.
        local_elem_clazz = internal::GetArrayClassForElementClass(
            env, leaf_clazz,
            internal::_LeafArrayElementType<JElementType>::kDimensions);
        elem_clazz = local_elem_clazz.obj();
      }
    }
    ScopedJavaLocalRef<JArrayType> j_array =
        AdoptRef(env, static_cast<JArrayType>(env->NewObjectArray(
                          array_jsize, elem_clazz, nullptr)));
    CheckException(env);
    if (array_jsize == 0) {
      return j_array;
    }

    // Skip the local frame when elements are already `JavaRef`s, since
    // `ToJniInFrame` borrows them directly without allocating new local refs.
    internal::ConditionalLocalFrame<!IsJavaRef<ElementType>> frame(
        ScopedJavaLocalFrame::kChunkCapacity);
    jsize i = 0;
    for (auto&& raw_value : collection) {
      // Materialize proxy references (e.g. std::vector<bool> under libc++ ABI
      // v1) as ElementType without copying real element references.
      const ElementType& value = raw_value;
      if constexpr (internal::IsJObjectArray<JElementType> &&
                    internal::HasToJniTraitWithClass<JElementType,
                                                     decltype(value)>) {
        env->SetObjectArrayElement(
            j_array.obj(), i,
            ToJniType<JElementType>(value, leaf_clazz).Release());
      } else {
        env->SetObjectArrayElement(j_array.obj(), i,
                                   internal::ToJniInFrame<JElementType>(value));
      }
      frame.MaybeResetChunk(static_cast<size_t>(++i));
    }
    return j_array;
  }

  // Intentionally supports only built-in leaf element types (jobject, jstring,
  // jclass, the boxed primitives in common_apis.h, and primitive arrays) so
  // that R8 class renaming cannot break dynamic class lookups. Non-built-in
  // object arrays must pass an explicit element jclass to the 3-arg Convert()
  // via ToJniType<JArray<T>>(vec, clazz).
  static ScopedJavaLocalRef<JArrayType> Convert(
      JNIEnv* env,
      const ContainerType& collection) {
    using LeafType = typename internal::_LeafArrayElementType<JArrayType>::type;
    if constexpr (internal::HasBuiltinLeafClass<LeafType>) {
      return Convert(env, collection,
                     internal::GetBuiltinLeafClass<LeafType>(env));
    } else {
      static_assert(
          internal::HasBuiltinLeafClass<LeafType>,
          "ToJniType<JArray<T>> requires an explicit element jclass argument "
          "for non-builtin element types.");
      return nullptr;
    }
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
  using ElementType = std::remove_const_t<typename ContainerType::value_type>;

  static ScopedJavaLocalRef<JCollectionType> Convert(
      JNIEnv* env,
      const ContainerType& collection) {
    internal::AssumeThreadEnv(env);
    if (collection.size() == 0) {
      return g_empty_list.AsLocalRef(env).template As<JCollectionType>();
    }
    jsize array_jsize = static_cast<jsize>(collection.size());
    ScopedJavaLocalRef<jobjectArray> arr = AdoptRef(
        env, env->NewObjectArray(array_jsize, g_object_class, nullptr));
    CheckException(env);
    {
      // Skip the local frame when elements are already `JavaRef`s, since
      // `ToJniInFrame` borrows them directly without allocating new local refs.
      internal::ConditionalLocalFrame<!IsJavaRef<ElementType>> elem_frame(
          ScopedJavaLocalFrame::kChunkCapacity);
      jsize i = 0;
      for (auto&& raw_value : collection) {
        // Materialize proxy references (e.g. std::vector<bool> under libc++ ABI
        // v1) as ElementType without copying real element references.
        const ElementType& value = raw_value;
        env->SetObjectArrayElement(arr.obj(), i,
                                   internal::ToJniInFrame<JElementType>(value));
        elem_frame.MaybeResetChunk(static_cast<size_t>(++i));
      }
    }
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
    internal::AssumeThreadEnv(env);
    ContainerType ret;
    if (!j_object) {
      return ret;
    }
    ScopedJavaLocalRef<jobjectArray> j_array = MapToArray(env, j_object);
    jsize array_jsize = env->GetArrayLength(j_array.obj());
    if (array_jsize == 0) {
      return ret;
    }
    if constexpr (internal::HasReserve<ContainerType>) {
      ret.reserve(static_cast<size_t>(array_jsize) / 2);
    }
    // Skip the chunked local frame if converted keys or values may retain JNI
    // local refs (see `kHoldsLocalRef`), since popping the frame would
    // invalidate them.
    constexpr bool kRetainsLocalRef =
        kHoldsLocalRef<KeyType> || kHoldsLocalRef<ValueType>;
    internal::ConditionalLocalFrame<!kRetainsLocalRef> elem_frame(
        ScopedJavaLocalFrame::kChunkCapacity);
    for (jsize i = 0; i < array_jsize;) {
      auto j_key =
          static_cast<JKeyType>(env->GetObjectArrayElement(j_array.obj(), i));
      auto j_val = static_cast<JValueType>(
          env->GetObjectArrayElement(j_array.obj(), i + 1));
      ret.emplace(
          internal::FromJniInFrame<!kRetainsLocalRef, KeyType>(env, j_key),
          internal::FromJniInFrame<!kRetainsLocalRef, ValueType>(env, j_val));
      i += 2;
      elem_frame.MaybeResetChunk(static_cast<size_t>(i));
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
  using KeyType = std::remove_const_t<typename ContainerType::key_type>;
  using ValueType = std::remove_const_t<typename ContainerType::mapped_type>;

  static ScopedJavaLocalRef<JMapType> Convert(JNIEnv* env,
                                              const ContainerType& map) {
    internal::AssumeThreadEnv(env);
    jsize map_jsize = static_cast<jsize>(map.size());
    if (map_jsize == 0) {
      return g_empty_map.AsLocalRef(env).template As<JMapType>();
    }
    jsize array_jsize = map_jsize * 2;
    ScopedJavaLocalRef<jobjectArray> j_array = AdoptRef(
        env, env->NewObjectArray(array_jsize, g_object_class, nullptr));
    CheckException(env);

    {
      // Skip the local frame when both keys and values are already `JavaRef`s,
      // since `ToJniInFrame` borrows them directly without allocating new local
      // refs.
      internal::ConditionalLocalFrame<!(IsJavaRef<KeyType> &&
                                        IsJavaRef<ValueType>)>
          elem_frame(ScopedJavaLocalFrame::kChunkCapacity);
      jsize i = 0;
      for (auto const& [key, value] : map) {
        env->SetObjectArrayElement(j_array.obj(), i++,
                                   internal::ToJniInFrame<JKeyType>(key));
        env->SetObjectArrayElement(j_array.obj(), i++,
                                   internal::ToJniInFrame<JValueType>(value));
        elem_frame.MaybeResetChunk(static_cast<size_t>(i));
      }
    }
    return ArrayToMap(env, j_array).template As<JMapType>();
  }
};

}  // namespace jni_zero
#endif  // JNI_ZERO_DEFAULT_CONVERSIONS_H_
