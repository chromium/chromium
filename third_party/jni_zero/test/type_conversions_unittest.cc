// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <array>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/jni_zero/default_conversions.h"
#include "third_party/jni_zero/jni_zero.h"

namespace test_jni {
class _JTestFoo : public _jobject {};
using JTestFoo = _JTestFoo*;

class _JTestBar : public _jobject {};
using JTestBar = _JTestBar*;

template <::jni_zero::internal::IsJobject T>
class _JTestOptional : public _jobject {};
template <typename T>
using JTestOptional = _JTestOptional<T>*;
}  // namespace test_jni

namespace jni_zero {
namespace {

struct IncompleteCppType;

struct TestFoo {
  int value = 0;
};

struct MoveOnlyFoo {
  explicit MoveOnlyFoo(int v) : value(v) {}
  MoveOnlyFoo(const MoveOnlyFoo&) = delete;
  MoveOnlyFoo& operator=(const MoveOnlyFoo&) = delete;
  MoveOnlyFoo(MoveOnlyFoo&&) = default;
  MoveOnlyFoo& operator=(MoveOnlyFoo&&) = default;
  int value = 0;
};

struct CustomInt {
  int value = 0;
};

struct CustomEnvInt {
  int value = 0;
};

struct CustomLocalHolder {
  ScopedJavaLocalRef<jobject> ref;
};

enum class TestEnum : int32_t {
  kZero = 0,
  kOne = 1,
  kTwo = 2,
};

int g_foo_to_jni_calls = 0;
int g_foo_from_jni_calls = 0;
int g_move_only_to_jni_calls = 0;
int g_custom_optional_to_jni_calls = 0;
int g_custom_optional_from_jni_calls = 0;

}  // namespace

template <>
struct ToJniTrait<test_jni::JTestFoo, TestFoo> {
  static ScopedJavaLocalRef<test_jni::JTestFoo> Convert(const TestFoo& from) {
    ++g_foo_to_jni_calls;
    return nullptr;
  }
};

template <>
struct FromJniTrait<TestFoo, test_jni::JTestFoo> {
  static TestFoo Convert(JavaRef<test_jni::JTestFoo> from) {
    ++g_foo_from_jni_calls;
    return TestFoo{42};
  }
};

template <>
struct ToJniTrait<test_jni::JTestFoo, MoveOnlyFoo> {
  static ScopedJavaLocalRef<test_jni::JTestFoo> Convert(MoveOnlyFoo&& from) {
    ++g_move_only_to_jni_calls;
    return nullptr;
  }
};

// Demonstrates a second conversion for std::optional<T> targeting a Java
// wrapper type (e.g. java.util.Optional<T>) instead of @Nullable T.
template <typename JE, typename T>
struct ToJniTrait<test_jni::_JTestOptional<JE>*, std::optional<T>> {
  static ScopedJavaLocalRef<test_jni::JTestOptional<JE>> Convert(
      const std::optional<T>& from) {
    ++g_custom_optional_to_jni_calls;
    return nullptr;
  }
};

template <typename T, typename JE>
struct FromJniTrait<std::optional<T>, test_jni::_JTestOptional<JE>*> {
  static std::optional<T> Convert(JavaRef<test_jni::JTestOptional<JE>> from) {
    ++g_custom_optional_from_jni_calls;
    return std::nullopt;
  }
};

// Demonstrates custom primitive traits targeting multiple JNI primitive types.
template <>
struct ToJniTrait<int32_t, CustomInt> {
  static int32_t Convert(const CustomInt& from) { return from.value; }
};

template <>
struct FromJniTrait<CustomInt, int32_t> {
  static CustomInt Convert(int32_t from) { return CustomInt{from}; }
};

template <>
struct ToJniTrait<int64_t, CustomInt> {
  static int64_t Convert(const CustomInt& from) {
    return static_cast<int64_t>(from.value) * 10;
  }
};

template <>
struct FromJniTrait<CustomInt, int64_t> {
  static CustomInt Convert(int64_t from) {
    return CustomInt{static_cast<int>(from / 10)};
  }
};

template <>
struct FromJniTrait<CustomEnvInt, int32_t> {
  static CustomEnvInt Convert(JNIEnv* env, int32_t from) {
    return CustomEnvInt{from + 1};
  }
};

template <>
struct ToJniTrait<int64_t, MoveOnlyFoo> {
  static int64_t Convert(MoveOnlyFoo&& from) {
    return static_cast<int64_t>(from.value);
  }
};

// CustomLocalHolder has a non-trivial destructor (holds ScopedJavaLocalRef)
// so kHoldsLocalRef defaults to true without needing a specialization.
template <>
struct FromJniTrait<CustomLocalHolder, JInteger> {
  static CustomLocalHolder Convert(JavaRef<JInteger> from) {
    return CustomLocalHolder{
        ScopedJavaLocalRef<jobject>(AttachCurrentThread(), from)};
  }
};

struct SelfValueType {
  using value_type = SelfValueType;
  const SelfValueType* begin() const;
  const SelfValueType* end() const;
  size_t size() const;
};

static_assert(internal::IsConvertibleContainer<SelfValueType>);
static_assert(!kHoldsLocalRef<SelfValueType>);

namespace {

// Models a container whose const iterator returns a proxy reference (such as
// std::vector<bool> under libc++ ABI v1, whereas Chromium uses ABI v2).
struct BoolProxyContainer {
  using value_type = bool;

  // Non-const std::vector<bool>::iterator still yields a bit-reference proxy
  // under libc++ ABI v2.
  mutable std::vector<bool> data = {true, false, true};
  auto begin() const { return data.begin(); }
  auto end() const { return data.end(); }
  size_t size() const { return data.size(); }
  bool empty() const { return data.empty(); }
};

static_assert(internal::IsConvertibleContainer<BoolProxyContainer>);
static_assert(!std::same_as<
              std::remove_cvref_t<
                  decltype(*std::declval<const BoolProxyContainer&>().begin())>,
              bool>);

// ============================================================================
// Compile-time checks: incomplete-type safety
// ============================================================================
static_assert(!internal::IsJobject<IncompleteCppType>);
static_assert(!internal::IsJobject<IncompleteCppType*>);
static_assert(!internal::IsJobject<_jobject>);
static_assert(internal::IsJobject<jobject>);
static_assert(internal::IsJobject<jstring>);
static_assert(internal::IsJobject<test_jni::JTestFoo>);
static_assert(internal::IsJobject<JArray<int32_t>>);
static_assert(internal::IsJobject<JArray<test_jni::JTestFoo>>);
static_assert(!IsJavaRef<IncompleteCppType>);
static_assert(!internal::IsContainer<IncompleteCppType>);
static_assert(!internal::IsMap<IncompleteCppType>);
static_assert(kHoldsLocalRef<IncompleteCppType>);
static_assert(!kHoldsLocalRef<IncompleteCppType*>);
static_assert(!kHoldsLocalRef<int32_t>);
static_assert(!kHoldsLocalRef<std::string>);
static_assert(!kHoldsLocalRef<std::u16string>);
static_assert(!kHoldsLocalRef<std::string_view>);
static_assert(!kHoldsLocalRef<std::vector<int32_t>>);
static_assert(!kHoldsLocalRef<std::vector<std::string>>);
static_assert(!kHoldsLocalRef<std::unique_ptr<int32_t>>);
static_assert(kHoldsLocalRef<std::unique_ptr<ScopedJavaLocalRef<jobject>>>);
static_assert(!kHoldsLocalRef<ScopedJavaGlobalRef<jobject>>);
static_assert(!kHoldsLocalRef<ScopedJavaGlobalWeakRef<jobject>>);
static_assert(!kHoldsLocalRef<ScopedJavaGlobalWeakRef<test_jni::JTestFoo>>);
static_assert(kHoldsLocalRef<JavaRef<jobject>>);
static_assert(kHoldsLocalRef<ScopedJavaLocalRef<jobject>>);
static_assert(kHoldsLocalRef<ScopedJavaLocalRef<test_jni::JTestFoo>>);
static_assert(kHoldsLocalRef<std::optional<ScopedJavaLocalRef<jstring>>>);
static_assert(kHoldsLocalRef<std::optional<const ScopedJavaLocalRef<jstring>>>);
static_assert(kHoldsLocalRef<std::tuple<int32_t, ScopedJavaLocalRef<jobject>>>);
static_assert(kHoldsLocalRef<std::vector<ScopedJavaLocalRef<jobject>>>);
static_assert(kHoldsLocalRef<std::map<int32_t, ScopedJavaLocalRef<jobject>>>);
static_assert(kHoldsLocalRef<CustomLocalHolder>);

// ============================================================================
// Compile-time checks: type safety of ToJniTrait / FromJniTrait
// ============================================================================
static_assert(internal::HasToJniTrait<test_jni::JTestFoo, TestFoo>);
static_assert(internal::HasToJniTrait<test_jni::JTestFoo, const TestFoo*>);
static_assert(internal::HasToJniTrait<test_jni::JTestFoo, std::nullptr_t>);
static_assert(!internal::HasToJniTrait<test_jni::JTestBar, TestFoo>);
static_assert(!internal::HasToJniTrait<JInteger, TestFoo>);

static_assert(internal::HasFromJniObjectTrait<TestFoo, test_jni::JTestFoo>);
static_assert(!internal::HasFromJniObjectTrait<TestFoo, test_jni::JTestBar>);

// Primitive arrays enforce matching element canonical types, including
// non-canonical JArray<T> spellings such as JArray<uint8_t>.
static_assert(internal::HasToJniTrait<jintArray, std::vector<int32_t>>);
static_assert(internal::HasFromJniObjectTrait<std::vector<int32_t>, jintArray>);
static_assert(internal::HasToJniTrait<jbyteArray, std::vector<uint8_t>>);
static_assert(internal::HasToJniTrait<jbyteArray, std::span<const uint8_t>>);
static_assert(internal::HasToJniTrait<jbyteArray, std::string>);
static_assert(internal::HasToJniTrait<jbyteArray, std::string_view>);
static_assert(internal::HasFromJniObjectTrait<std::string, jbyteArray>);
static_assert(!internal::HasToJniTrait<jbyteArray, std::u16string>);
static_assert(internal::HasToJniTrait<JArray<uint8_t>, std::vector<uint8_t>>);
static_assert(
    internal::HasToJniTrait<JArray<uint8_t>, std::span<const uint8_t>>);
static_assert(
    internal::HasToJniTrait<JArray<uint8_t>, std::span<const int8_t>>);
static_assert(
    internal::HasFromJniObjectTrait<std::vector<uint8_t>, JArray<uint8_t>>);
static_assert(internal::HasToJniTrait<jbooleanArray, std::span<const bool>>);
static_assert(internal::HasToJniTrait<jbooleanArray, std::array<bool, 2>>);
static_assert(!internal::HasToJniTrait<jlongArray, std::vector<int32_t>>);
static_assert(!internal::HasToJniTrait<jbyteArray, std::vector<int32_t>>);
static_assert(
    !internal::HasFromJniObjectTrait<std::vector<int32_t>, jlongArray>);

// std::string is excluded from generic container array/list traits.
static_assert(!internal::HasToJniTrait<JArray<jstring>, std::string>);
static_assert(!internal::HasToJniTrait<JList<jstring>, std::string>);

// Collections: JList and JCollection support ToJniTrait; JSet is FromJni only.
static_assert(
    internal::HasToJniTrait<JList<test_jni::JTestFoo>, std::vector<TestFoo>>);
static_assert(internal::HasToJniTrait<JCollection<test_jni::JTestFoo>,
                                      std::vector<TestFoo>>);
static_assert(
    !internal::HasToJniTrait<JSet<test_jni::JTestFoo>, std::vector<TestFoo>>);
static_assert(internal::HasFromJniObjectTrait<std::vector<TestFoo>,
                                              JSet<test_jni::JTestFoo>>);

// Multiple conversions for the same C++ type coexist cleanly.
static_assert(internal::HasToJniTrait<JInteger, int32_t>);
static_assert(internal::HasFromJniObjectTrait<int32_t, JInteger>);
static_assert(internal::HasToJniTraitWithClass<JArray<test_jni::JTestFoo>,
                                               std::vector<TestFoo>>);
static_assert(
    internal::HasToJniTraitWithClass<JArray<JArray<test_jni::JTestFoo>>,
                                     std::vector<std::vector<TestFoo>>>);
static_assert(
    internal::HasToJniTraitWithClass<JArray<test_jni::JTestFoo>,
                                     std::optional<std::vector<TestFoo>>>);
static_assert(
    internal::HasToJniTrait<test_jni::JTestFoo, std::optional<TestFoo>>);
static_assert(
    internal::HasToJniTrait<test_jni::JTestOptional<test_jni::JTestFoo>,
                            std::optional<TestFoo>>);

// ============================================================================
// Compile-time checks: ScopedJavaLocalRef<JType> from ToJniType
// ============================================================================
static_assert(std::same_as<decltype(ToJniType<test_jni::JTestFoo>(TestFoo{})),
                           ScopedJavaLocalRef<test_jni::JTestFoo>>);
static_assert(std::same_as<
              decltype(ToJniType<test_jni::JTestFoo>(std::optional<TestFoo>{})),
              ScopedJavaLocalRef<test_jni::JTestFoo>>);
static_assert(std::same_as<decltype(ToJniType<test_jni::JTestFoo>(
                               static_cast<const TestFoo*>(nullptr))),
                           ScopedJavaLocalRef<test_jni::JTestFoo>>);
static_assert(std::same_as<decltype(ToJniType<JArray<test_jni::JTestFoo>>(
                               std::vector<TestFoo>{},
                               std::declval<jclass>())),
                           ScopedJavaLocalRef<JArray<test_jni::JTestFoo>>>);
static_assert(std::same_as<decltype(ToJniType<JList<test_jni::JTestFoo>>(
                               std::vector<TestFoo>{})),
                           ScopedJavaLocalRef<JList<test_jni::JTestFoo>>>);
static_assert(
    std::same_as<decltype(ToJniType<JMap<test_jni::JTestFoo, JInteger>>(
                     std::map<TestFoo, int32_t>{})),
                 ScopedJavaLocalRef<JMap<test_jni::JTestFoo, JInteger>>>);
static_assert(
    std::same_as<decltype(ToJniType<jintArray>(std::vector<int32_t>{})),
                 ScopedJavaLocalRef<jintArray>>);
static_assert(std::same_as<decltype(ToJniType<JInteger>(int32_t{0})),
                           ScopedJavaLocalRef<JInteger>>);
static_assert(std::same_as<decltype(ToJniType<int32_t>(int32_t{0})), int32_t>);

// internal::ToJniArg returns a reference for compatible JavaRef inputs
// (avoiding extra local refs) and ScopedJavaLocalRef<JType> for C++ inputs.
static_assert(
    std::same_as<
        decltype(internal::ToJniArg<test_jni::JTestFoo>(
            std::declval<const ScopedJavaLocalRef<test_jni::JTestFoo>&>())),
        const JavaRef<jobject>&>);
static_assert(
    std::same_as<decltype(internal::ToJniArg<test_jni::JTestFoo>(TestFoo{})),
                 ScopedJavaLocalRef<test_jni::JTestFoo>>);

// Typed ListSet and MapPut preserve concrete return types for both C++ values
// and JavaRef arguments.
static_assert(
    std::same_as<decltype(ListSet(
                     std::declval<JNIEnv*>(),
                     std::declval<const ScopedJavaLocalRef<JList<JInteger>>&>(),
                     0,
                     std::declval<const JavaRef<JInteger>&>())),
                 ScopedJavaLocalRef<JInteger>>);
static_assert(
    std::same_as<decltype(ListSet(
                     std::declval<JNIEnv*>(),
                     std::declval<const ScopedJavaLocalRef<JList<JInteger>>&>(),
                     0,
                     int32_t{42})),
                 ScopedJavaLocalRef<JInteger>>);
static_assert(
    std::same_as<
        decltype(MapPut(
            std::declval<JNIEnv*>(),
            std::declval<const ScopedJavaLocalRef<JMap<JInteger, JLong>>&>(),
            std::declval<const JavaRef<JInteger>&>(),
            std::declval<const JavaRef<JLong>&>())),
        ScopedJavaLocalRef<JLong>>);
static_assert(
    std::same_as<
        decltype(MapPut(
            std::declval<JNIEnv*>(),
            std::declval<const ScopedJavaLocalRef<JMap<JInteger, JLong>>&>(),
            int32_t{1},
            int64_t{2})),
        ScopedJavaLocalRef<JLong>>);

// Pure V2 types have no V1 fallback, so mismatched JTypes do not satisfy
// HasToJniTrait or HasFromJniObjectTrait.
static_assert(!internal::HasToJniTrait<jstring, int32_t>);
static_assert(!internal::HasFromJniObjectTrait<int32_t, jstring>);
static_assert(!internal::HasToJniTrait<jobject, TestFoo>);
static_assert(!internal::HasFromJniObjectTrait<TestFoo, jstring>);

class TypeConversionsTest : public testing::Test {
 protected:
  void SetUp() override {
    g_foo_to_jni_calls = 0;
    g_foo_from_jni_calls = 0;
    g_move_only_to_jni_calls = 0;
    g_custom_optional_to_jni_calls = 0;
    g_custom_optional_from_jni_calls = 0;
  }
};

TEST_F(TypeConversionsTest, PrimitivesAndEnums) {
  EXPECT_EQ(true, ToJniType<bool>(true));
  EXPECT_EQ(false, FromJniType<bool>(false));
  EXPECT_EQ(42, ToJniType<int32_t>(42));
  EXPECT_EQ(42, FromJniType<int32_t>(int32_t{42}));
  EXPECT_EQ(int64_t{99}, ToJniType<int64_t>(int64_t{99}));
  EXPECT_EQ(1, ToJniType<int32_t>(TestEnum::kOne));
  EXPECT_EQ(TestEnum::kTwo, FromJniType<TestEnum>(int32_t{2}));
}

TEST_F(TypeConversionsTest, CustomPrimitiveTraits) {
  CustomInt c{7};
  EXPECT_EQ(7, ToJniType<int32_t>(c));
  EXPECT_EQ(7, FromJniType<CustomInt>(int32_t{7}).value);
  EXPECT_EQ(int64_t{70}, ToJniType<int64_t>(c));
  EXPECT_EQ(7, FromJniType<CustomInt>(int64_t{70}).value);
}

TEST_F(TypeConversionsTest, NullPointerAndOptionalHandling) {
  ScopedJavaLocalRef<test_jni::JTestFoo> null_lit =
      ToJniType<test_jni::JTestFoo>(nullptr);
  EXPECT_FALSE(null_lit);
  EXPECT_EQ(0, g_foo_to_jni_calls);

  const TestFoo* null_ptr = nullptr;
  ScopedJavaLocalRef<test_jni::JTestFoo> from_null_ptr =
      ToJniType<test_jni::JTestFoo>(null_ptr);
  EXPECT_FALSE(from_null_ptr);
  EXPECT_EQ(0, g_foo_to_jni_calls);

  TestFoo value{5};
  ScopedJavaLocalRef<test_jni::JTestFoo> from_ptr =
      ToJniType<test_jni::JTestFoo>(&value);
  EXPECT_FALSE(from_ptr);
  EXPECT_EQ(1, g_foo_to_jni_calls);

  g_foo_to_jni_calls = 0;
  std::optional<TestFoo> empty_opt;
  ScopedJavaLocalRef<test_jni::JTestFoo> from_empty_opt =
      ToJniType<test_jni::JTestFoo>(empty_opt);
  EXPECT_FALSE(from_empty_opt);
  EXPECT_EQ(0, g_foo_to_jni_calls);

  JavaRef<test_jni::JTestFoo> null_ref;
  std::optional<TestFoo> roundtrip_opt =
      FromJniType<std::optional<TestFoo>>(null_ref);
  EXPECT_FALSE(roundtrip_opt.has_value());
  EXPECT_EQ(0, g_foo_from_jni_calls);
}

TEST_F(TypeConversionsTest, MoveOnlyTypesAndOptionals) {
  ScopedJavaLocalRef<test_jni::JTestFoo> res =
      ToJniType<test_jni::JTestFoo>(MoveOnlyFoo(1));
  EXPECT_FALSE(res);
  EXPECT_EQ(1, g_move_only_to_jni_calls);

  g_move_only_to_jni_calls = 0;
  std::optional<MoveOnlyFoo> opt(std::in_place, 2);
  ScopedJavaLocalRef<test_jni::JTestFoo> opt_res =
      ToJniType<test_jni::JTestFoo>(std::move(opt));
  EXPECT_FALSE(opt_res);
  EXPECT_EQ(1, g_move_only_to_jni_calls);

  EXPECT_EQ(int64_t{7}, ToJniType<int64_t>(MoveOnlyFoo(7)));
}

TEST_F(TypeConversionsTest, CustomOptionalTraitOverridesDefault) {
  std::optional<TestFoo> opt = TestFoo{1};
  ScopedJavaLocalRef<test_jni::JTestOptional<test_jni::JTestFoo>> j_opt =
      ToJniType<test_jni::JTestOptional<test_jni::JTestFoo>>(opt);
  EXPECT_FALSE(j_opt);
  EXPECT_EQ(1, g_custom_optional_to_jni_calls);
  EXPECT_EQ(0, g_foo_to_jni_calls);

  std::optional<TestFoo> cpp_opt = FromJniType<std::optional<TestFoo>>(j_opt);
  EXPECT_FALSE(cpp_opt.has_value());
  EXPECT_EQ(1, g_custom_optional_from_jni_calls);
  EXPECT_EQ(0, g_foo_from_jni_calls);
}

TEST_F(TypeConversionsTest, JavaRefIdentityConversions) {
  ScopedJavaLocalRef<test_jni::JTestFoo> null_foo;
  const JavaRef<test_jni::JTestFoo>& ref =
      FromJniType<const JavaRef<test_jni::JTestFoo>&>(null_foo);
  EXPECT_FALSE(ref);

  const JavaRef<jobject>& obj_ref =
      FromJniType<const JavaRef<jobject>&>(null_foo);
  EXPECT_FALSE(obj_ref);

  JavaRef<test_jni::JTestFoo> val_ref =
      FromJniType<JavaRef<test_jni::JTestFoo>>(null_foo);
  EXPECT_FALSE(val_ref);

  ScopedJavaLocalRef<test_jni::JTestFoo> moved_foo =
      ToJniType<test_jni::JTestFoo>(std::move(null_foo));
  EXPECT_FALSE(moved_foo);

  // const rvalues (produced by `std::move(param)` on `const T&` in generated
  // `@CalledByNative` wrappers) must compile cleanly for ToJniType.
  const ScopedJavaLocalRef<test_jni::JTestFoo> const_null_foo;
  EXPECT_FALSE(ToJniType<test_jni::JTestFoo>(std::move(const_null_foo)));

  // Owning-ref rvalue move transfer via FromJniType.
  ScopedJavaLocalRef<test_jni::JTestFoo> moved_from =
      FromJniType<ScopedJavaLocalRef<test_jni::JTestFoo>>(
          ScopedJavaLocalRef<test_jni::JTestFoo>());
  EXPECT_FALSE(moved_from);
}

// 1-arg ToJniType<JArray<...>> works without an explicit jclass only for
// built-in leaf types (jobject, jstring, jclass, the boxed primitives in
// common_apis.h, and primitive arrays).
static_assert(internal::HasBuiltinLeafClass<JBoolean>);
static_assert(internal::HasBuiltinLeafClass<JInteger>);
static_assert(internal::HasBuiltinLeafClass<JLong>);
static_assert(internal::HasBuiltinLeafClass<JFloat>);
static_assert(internal::HasBuiltinLeafClass<JDouble>);
static_assert(!internal::HasBuiltinLeafClass<test_jni::JTestFoo>);
static_assert(
    internal::HasToJniTrait<JArray<jobject>,
                            std::vector<ScopedJavaLocalRef<jobject>>>);
static_assert(
    internal::HasToJniTrait<JArray<jstring>,
                            std::vector<ScopedJavaLocalRef<jstring>>>);
static_assert(internal::HasToJniTrait<JArray<jclass>,
                                      std::vector<ScopedJavaLocalRef<jclass>>>);
static_assert(internal::HasToJniTrait<JArray<JArray<int32_t>>,
                                      std::vector<std::vector<int32_t>>>);

// ============================================================================
// Runtime JVM tests (skipped when no JVM is initialized).
// ============================================================================

TEST_F(TypeConversionsTest, JvmFromJniTypeAdoptsAndPrimitiveWithEnv) {
  if (!IsVMInitialized()) {
    GTEST_SKIP() << "Requires initialized JVM";
  }

  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JInteger> boxed = ToJniType<JInteger>(77);
  ASSERT_TRUE(boxed);
  jobject raw = boxed.Release();
  ScopedJavaLocalRef<JInteger> adopted =
      FromJniType<ScopedJavaLocalRef<JInteger>>(
          AdoptRef(env, static_cast<JInteger>(raw)));
  EXPECT_EQ(adopted.obj(), raw);
  EXPECT_EQ(77, FromJniType<int32_t>(adopted));

  // Legacy 2-arg FromJniType overloads with static type `JavaRef<jobject>`
  // must resolve to the JavaRef identity overloads rather than the V1 base.
  JavaRef<jobject> jobj_ref = adopted;
  EXPECT_EQ(FromJniType<JavaRef<jobject>>(env, jobj_ref).obj(), raw);
  ScopedJavaLocalRef<jobject> copied =
      FromJniType<ScopedJavaLocalRef<jobject>>(env, jobj_ref);
  EXPECT_TRUE(env->IsSameObject(copied.obj(), raw));

  CustomEnvInt env_int = FromJniType<CustomEnvInt>(int32_t{41});
  EXPECT_EQ(42, env_int.value);
}

template <typename JArrayType, typename ElemT>
void CheckPrimitiveArrayRoundTrip(const std::vector<ElemT>& input) {
  ScopedJavaLocalRef<JArrayType> j_arr = ToJniType<JArrayType>(input);
  ASSERT_TRUE(j_arr);
  std::vector<ElemT> roundtrip = FromJniType<std::vector<ElemT>>(j_arr);
  EXPECT_EQ(input, roundtrip);
}

void ExpectObjectClass(JNIEnv* env, jobject obj, const char* descriptor) {
  ScopedJavaLocalRef<jclass> expected_cls =
      ScopedJavaLocalRef<jclass>::Adopt(env, env->FindClass(descriptor));
  ASSERT_TRUE(expected_cls) << descriptor;
  ScopedJavaLocalRef<jclass> actual_cls =
      ScopedJavaLocalRef<jclass>::Adopt(env, env->GetObjectClass(obj));
  EXPECT_TRUE(env->IsSameObject(expected_cls.obj(), actual_cls.obj()))
      << descriptor;
}

template <typename JElem, typename ElemT>
void CheckObjectArrayRoundTrip(JNIEnv* env,
                               const std::vector<ElemT>& input,
                               const char* descriptor) {
  ScopedJavaLocalRef<JArray<JElem>> j_arr = ToJniType<JArray<JElem>>(input);
  ASSERT_TRUE(j_arr) << descriptor;
  ExpectObjectClass(env, j_arr.obj(), descriptor);
  EXPECT_EQ(input, FromJniType<std::vector<ElemT>>(j_arr)) << descriptor;
}

TEST_F(TypeConversionsTest, JvmPrimitiveArrays) {
  if (!IsVMInitialized()) {
    GTEST_SKIP() << "Requires initialized JVM";
  }

  CheckPrimitiveArrayRoundTrip<jbooleanArray, bool>({true, false});
  CheckPrimitiveArrayRoundTrip<jbyteArray, int8_t>({-1, 0, 127});
  CheckPrimitiveArrayRoundTrip<JArray<uint8_t>, uint8_t>({0, 255});
  CheckPrimitiveArrayRoundTrip<jcharArray, uint16_t>({65, 66});
  CheckPrimitiveArrayRoundTrip<jshortArray, int16_t>({-5, 5});
  CheckPrimitiveArrayRoundTrip<jintArray, int32_t>({-10, 42});
  CheckPrimitiveArrayRoundTrip<jlongArray, int64_t>({100, 200});
  CheckPrimitiveArrayRoundTrip<jfloatArray, float>({1.5f, -2.5f});
  CheckPrimitiveArrayRoundTrip<jdoubleArray, double>({3.25, -4.5});

  // Exercise contiguous span conversion and null handling for bool as well.
  std::array<bool, 3> bool_arr = {true, false, true};
  ScopedJavaLocalRef<jbooleanArray> j_bools =
      ToJniType<jbooleanArray>(std::span<const bool>(bool_arr));
  EXPECT_EQ((std::vector<bool>{true, false, true}),
            FromJniType<std::vector<bool>>(j_bools));
  EXPECT_TRUE(FromJniType<std::vector<bool>>(JavaRef<jbooleanArray>{}).empty());
}

TEST_F(TypeConversionsTest, JvmMultiDimensionalArrays) {
  if (!IsVMInitialized()) {
    GTEST_SKIP() << "Requires initialized JVM";
  }
  JNIEnv* env = AttachCurrentThread();

  // 2D byte[][] <-> std::vector<std::string> (raw bytes, including NUL and
  // non-UTF-8 bytes), plus 1D string_view and null jbyteArray.
  std::vector<std::string> byte_strs_in = {std::string("a\0b", 3), "",
                                           "\x80\xff"};
  ScopedJavaLocalRef<JArray<jbyteArray>> j_byte_strs =
      ToJniType<JArray<jbyteArray>>(byte_strs_in);
  ASSERT_TRUE(j_byte_strs);
  ExpectObjectClass(env, j_byte_strs.obj(), "[[B");
  EXPECT_EQ(byte_strs_in, (FromJniType<std::vector<std::string>>(j_byte_strs)));

  std::string_view raw_sv("\x00\x80\xff", 3);
  ScopedJavaLocalRef<jbyteArray> j_raw_sv = ToJniType<jbyteArray>(raw_sv);
  EXPECT_EQ(raw_sv, FromJniType<std::string>(j_raw_sv));
  EXPECT_TRUE(
      FromJniType<std::string>(ToJniType<jbyteArray>(std::string_view{}))
          .empty());
  EXPECT_TRUE(FromJniType<std::string>(JavaRef<jbyteArray>{}).empty());

  // 2D primitive array (int[][]): exercises GetPrimitiveArrayClass +
  // GetArrayClassForElementClass.
  std::vector<std::vector<int32_t>> int2d_in = {{1, 2}, {}, {3, 4, 5}};
  ScopedJavaLocalRef<JArray<JArray<int32_t>>> j_int2d =
      ToJniType<JArray<JArray<int32_t>>>(int2d_in);
  ASSERT_TRUE(j_int2d);
  ExpectObjectClass(env, j_int2d.obj(), "[[I");
  EXPECT_EQ(int2d_in,
            (FromJniType<std::vector<std::vector<int32_t>>>(j_int2d)));

  // 1-arg Class[] conversion via built-in jclass leaf class.
  std::vector<ScopedJavaLocalRef<jclass>> class_in;
  class_in.emplace_back(env, CreateLeaky(env, g_string_class));
  ScopedJavaLocalRef<JArray<jclass>> j_class_arr =
      ToJniType<JArray<jclass>>(class_in);
  ASSERT_TRUE(j_class_arr);
  ExpectObjectClass(env, j_class_arr.obj(), "[Ljava/lang/Class;");
  auto class_out =
      FromJniType<std::vector<ScopedJavaLocalRef<jclass>>>(j_class_arr);
  ASSERT_EQ(1u, class_out.size());
  EXPECT_TRUE(env->IsSameObject(g_string_class, class_out[0].obj()));

  std::vector<std::vector<ScopedJavaLocalRef<jstring>>> str2d_in;
  str2d_in.emplace_back();
  str2d_in[0].push_back(NewAsciiString(env, "alpha"));
  str2d_in[0].push_back(NewAsciiString(env, "beta"));
  str2d_in.emplace_back();
  str2d_in[1].push_back(NewAsciiString(env, "gamma"));

  // List<String[]> must allocate an Object[] outer list while keeping String[]
  // elements (and must not poison GetCachedArrayClassFromLeaf<JArray<jstring>>
  // before the 2D String[][] conversions below).
  ScopedJavaLocalRef<JList<JArray<jstring>>> j_list_of_str_arr =
      ToJniType<JList<JArray<jstring>>>(str2d_in);
  ASSERT_TRUE(j_list_of_str_arr);
  ScopedJavaLocalRef<jobject> first_elem = ListGet(env, j_list_of_str_arr, 0);
  ASSERT_TRUE(first_elem);
  ExpectObjectClass(env, first_elem.obj(), "[Ljava/lang/String;");

  ScopedJavaLocalRef<JArray<JArray<jstring>>> j_str2d =
      ToJniType<JArray<JArray<jstring>>>(str2d_in);
  ASSERT_TRUE(j_str2d);
  ExpectObjectClass(env, j_str2d.obj(), "[[Ljava/lang/String;");

  auto str2d_out =
      FromJniType<std::vector<std::vector<ScopedJavaLocalRef<jstring>>>>(
          j_str2d);
  ASSERT_EQ(2u, str2d_out.size());
  ASSERT_EQ(2u, str2d_out[0].size());
  ASSERT_EQ(1u, str2d_out[1].size());
  EXPECT_TRUE(env->IsSameObject(str2d_in[0][0].obj(), str2d_out[0][0].obj()));
  EXPECT_TRUE(env->IsSameObject(str2d_in[0][1].obj(), str2d_out[0][1].obj()));
  EXPECT_TRUE(env->IsSameObject(str2d_in[1][0].obj(), str2d_out[1][0].obj()));

  // Exercise 2-arg explicit-leaf-jclass ToJniType overload for both 1D and 2D
  // arrays (passing leaf g_string_class for String[][] derives String[].class).
  ScopedJavaLocalRef<JArray<jstring>> explicit_cls_arr =
      ToJniType<JArray<jstring>>(str2d_in[0], g_string_class);
  ASSERT_TRUE(explicit_cls_arr);
  EXPECT_EQ(2, explicit_cls_arr.GetLength(env));

  ScopedJavaLocalRef<JArray<JArray<jstring>>> explicit_cls_2d =
      ToJniType<JArray<JArray<jstring>>>(str2d_in, g_string_class);
  ASSERT_TRUE(explicit_cls_2d);
  ExpectObjectClass(env, explicit_cls_2d.obj(), "[[Ljava/lang/String;");
  EXPECT_EQ(2, explicit_cls_2d.GetLength(env));

  // Exercise 3D (dimensions > 1) explicit-leaf-jclass derivation & round-trip.
  std::vector<std::vector<std::vector<ScopedJavaLocalRef<jstring>>>> str3d_in;
  str3d_in.emplace_back();
  str3d_in[0].emplace_back();
  str3d_in[0][0].push_back(NewAsciiString(env, "x"));
  ScopedJavaLocalRef<JArray<JArray<JArray<jstring>>>> explicit_cls_3d =
      ToJniType<JArray<JArray<JArray<jstring>>>>(str3d_in, g_string_class);
  ASSERT_TRUE(explicit_cls_3d);
  ExpectObjectClass(env, explicit_cls_3d.obj(), "[[[Ljava/lang/String;");
  auto str3d_out = FromJniType<
      std::vector<std::vector<std::vector<ScopedJavaLocalRef<jstring>>>>>(
      explicit_cls_3d);
  ASSERT_EQ(1u, str3d_out.size());
  ASSERT_EQ(1u, str3d_out[0].size());
  ASSERT_EQ(1u, str3d_out[0][0].size());
  EXPECT_TRUE(
      env->IsSameObject(str3d_in[0][0][0].obj(), str3d_out[0][0][0].obj()));

  // Exercise erased-jobject non-caching branch with two distinct leaf classes.
  std::vector<std::vector<ScopedJavaLocalRef<jobject>>> erased_2d_in;
  erased_2d_in.emplace_back();
  erased_2d_in[0].push_back(NewAsciiString(env, "s"));
  ScopedJavaLocalRef<JArray<JArray<jobject>>> erased_as_str =
      ToJniType<JArray<JArray<jobject>>>(erased_2d_in, g_string_class);
  ASSERT_TRUE(erased_as_str);
  ExpectObjectClass(env, erased_as_str.obj(), "[[Ljava/lang/String;");

  ScopedJavaLocalRef<JArray<JArray<jobject>>> erased_as_obj =
      ToJniType<JArray<JArray<jobject>>>(erased_2d_in, g_object_class);
  ASSERT_TRUE(erased_as_obj);
  ExpectObjectClass(env, erased_as_obj.obj(), "[[Ljava/lang/Object;");
}

TEST_F(TypeConversionsTest, JvmBoxedPrimitivesAndOptionals) {
  if (!IsVMInitialized()) {
    GTEST_SKIP() << "Requires initialized JVM";
  }

  // V2 boxed primitives.
  EXPECT_EQ(true, FromJniType<bool>(ToJniType<JBoolean>(true)));
  EXPECT_EQ(42, FromJniType<int32_t>(ToJniType<JInteger>(42)));
  EXPECT_EQ(int64_t{123456789012LL},
            FromJniType<int64_t>(ToJniType<JLong>(int64_t{123456789012LL})));
  EXPECT_FLOAT_EQ(2.5f, FromJniType<float>(ToJniType<JFloat>(2.5f)));
  EXPECT_DOUBLE_EQ(-7.25, FromJniType<double>(ToJniType<JDouble>(-7.25)));

  // V2 std::optional<int32_t> -> @Nullable Integer.
  ScopedJavaLocalRef<JInteger> j_opt_val =
      ToJniType<JInteger>(std::optional<int32_t>(77));
  EXPECT_EQ(std::optional<int32_t>(77),
            FromJniType<std::optional<int32_t>>(j_opt_val));
  ScopedJavaLocalRef<JInteger> j_opt_empty =
      ToJniType<JInteger>(std::optional<int32_t>());
  EXPECT_FALSE(j_opt_empty);
  EXPECT_EQ(std::nullopt, FromJniType<std::optional<int32_t>>(j_opt_empty));
}

TEST_F(TypeConversionsTest, JvmBoxedPrimitiveArraysAndVectorBool) {
  if (!IsVMInitialized()) {
    GTEST_SKIP() << "Requires initialized JVM";
  }
  JNIEnv* env = AttachCurrentThread();

  CheckObjectArrayRoundTrip<JBoolean, bool>(env, {}, "[Ljava/lang/Boolean;");
  CheckObjectArrayRoundTrip<JBoolean, bool>(env, {true, false, true},
                                            "[Ljava/lang/Boolean;");
  CheckObjectArrayRoundTrip<JInteger, int32_t>(env, {-1, 0, 42},
                                               "[Ljava/lang/Integer;");
  CheckObjectArrayRoundTrip<JLong, int64_t>(env, {-5, 123456789012LL},
                                            "[Ljava/lang/Long;");
  CheckObjectArrayRoundTrip<JFloat, float>(env, {1.5f, -2.5f},
                                           "[Ljava/lang/Float;");
  CheckObjectArrayRoundTrip<JDouble, double>(env, {3.25, -7.25},
                                             "[Ljava/lang/Double;");

  // 2D boxed arrays derive the inner array class from the built-in leaf class.
  CheckObjectArrayRoundTrip<JArray<JInteger>, std::vector<int32_t>>(
      env, {{1, 2}, {}, {3}}, "[[Ljava/lang/Integer;");
  CheckObjectArrayRoundTrip<JArray<JBoolean>, std::vector<bool>>(
      env, {{true, false}, {}, {true}}, "[[Ljava/lang/Boolean;");

  // NewArray(env, const std::vector<bool>&, jclass) including empty and > 64
  // elements (crossing ScopedJavaLocalFrame::kChunkCapacity).
  ScopedJavaLocalRef<jclass> bool_cls = GetClass(env, "java/lang/Boolean");
  std::vector<bool> empty_bools;
  ScopedJavaLocalRef<JArray<JBoolean>> j_empty =
      NewArray<JBoolean>(env, empty_bools, bool_cls.obj());
  ASSERT_TRUE(j_empty);
  EXPECT_EQ(0, j_empty.GetLength(env));

  std::vector<bool> many_bools(70);
  for (size_t i = 0; i < many_bools.size(); ++i) {
    many_bools[i] = (i % 3 == 0);
  }
  ScopedJavaLocalRef<JArray<JBoolean>> j_many =
      NewArray<JBoolean>(env, many_bools, bool_cls.obj());
  ASSERT_TRUE(j_many);
  ExpectObjectClass(env, j_many.obj(), "[Ljava/lang/Boolean;");
  EXPECT_EQ(many_bools, FromJniType<std::vector<bool>>(j_many));

  ScopedJavaLocalRef<JList<JBoolean>> j_bool_list =
      ToJniType<JList<JBoolean>>(many_bools);
  ASSERT_TRUE(j_bool_list);
  EXPECT_EQ(many_bools, FromJniType<std::vector<bool>>(j_bool_list));

  // Proxy-reference container exercises the ABI-v1 std::vector<bool> path even
  // when std::vector<bool>::const_reference is plain bool.
  BoolProxyContainer proxy_bools;
  std::vector<bool> expected_proxy = {true, false, true};
  EXPECT_EQ(expected_proxy, FromJniType<std::vector<bool>>(
                                ToJniType<JArray<JBoolean>>(proxy_bools)));
  EXPECT_EQ(expected_proxy, FromJniType<std::vector<bool>>(
                                ToJniType<JList<JBoolean>>(proxy_bools)));
  EXPECT_EQ(expected_proxy,
            FromJniType<std::vector<bool>>(
                internal::NewObjectArrayFromRange<JBoolean, bool>(
                    env, proxy_bools, bool_cls.obj())));
}

TEST_F(TypeConversionsTest, JvmCollectionsMapsAndTypedApis) {
  if (!IsVMInitialized()) {
    GTEST_SKIP() << "Requires initialized JVM";
  }
  JNIEnv* env = AttachCurrentThread();

  // V2 JList round-trip + typed ListSet (C++ and JavaRef args).
  std::vector<int32_t> nums = {10, 20, 30};
  ScopedJavaLocalRef<JList<JInteger>> j_list = ToJniType<JList<JInteger>>(nums);
  ASSERT_TRUE(j_list);
  EXPECT_EQ(nums, FromJniType<std::vector<int32_t>>(j_list));

  // Large JList round-trip (> 512 elements) must not overflow the local
  // reference table.
  std::vector<int32_t> large_nums(600);
  for (int32_t i = 0; i < 600; ++i) {
    large_nums[i] = i * 3;
  }
  ScopedJavaLocalRef<JList<JInteger>> j_large_list =
      ToJniType<JList<JInteger>>(large_nums);
  ASSERT_TRUE(j_large_list);
  EXPECT_EQ(large_nums, FromJniType<std::vector<int32_t>>(j_large_list));

  ScopedJavaLocalRef<JInteger> prev1 = ListSet(env, j_list, 1, int32_t{200});
  EXPECT_EQ(20, FromJniType<int32_t>(prev1));

  ScopedJavaLocalRef<JInteger> j_300 = ToJniType<JInteger>(300);
  ScopedJavaLocalRef<JInteger> prev2 = ListSet(env, j_list, 2, j_300);
  EXPECT_EQ(30, FromJniType<int32_t>(prev2));
  EXPECT_EQ((std::vector<int32_t>{10, 200, 300}),
            FromJniType<std::vector<int32_t>>(j_list));

  // Typed CollectionAdd on a mutable ArrayList (ToJniType<JList> returns a
  // fixed-size Arrays.asList() wrapper).
  ScopedJavaLocalRef<jclass> array_list_cls =
      GetClass(env, "java/util/ArrayList");
  jmethodID array_list_ctor = MethodID::Get<MethodID::TYPE_INSTANCE>(
      env, array_list_cls.obj(), "<init>", "()V");
  ScopedJavaLocalRef<JList<JInteger>> j_mut_list =
      ScopedJavaLocalRef<JList<JInteger>>::Adopt(
          env, static_cast<JList<JInteger>>(
                   env->NewObject(array_list_cls.obj(), array_list_ctor)));
  EXPECT_TRUE(CollectionAdd(env, j_mut_list, int32_t{400}));
  ScopedJavaLocalRef<JInteger> j_500 = ToJniType<JInteger>(500);
  EXPECT_TRUE(CollectionAdd(env, j_mut_list, j_500));
  EXPECT_EQ((std::vector<int32_t>{400, 500}),
            FromJniType<std::vector<int32_t>>(j_mut_list));

  // V2 JSet FromJniTrait (constructed via java.util.HashSet).
  ScopedJavaLocalRef<jclass> hash_set_cls = GetClass(env, "java/util/HashSet");
  jmethodID hash_set_ctor = MethodID::Get<MethodID::TYPE_INSTANCE>(
      env, hash_set_cls.obj(), "<init>", "()V");
  ScopedJavaLocalRef<JSet<JInteger>> j_set =
      ScopedJavaLocalRef<JSet<JInteger>>::Adopt(
          env, static_cast<JSet<JInteger>>(
                   env->NewObject(hash_set_cls.obj(), hash_set_ctor)));
  EXPECT_TRUE(CollectionAdd(env, j_set, int32_t{7}));
  EXPECT_TRUE(CollectionAdd(env, j_set, j_300));
  EXPECT_EQ((std::set<int32_t>{7, 300}), FromJniType<std::set<int32_t>>(j_set));

  // V2 JMap round-trip + typed MapPut (C++ and JavaRef args).
  std::map<int32_t, int64_t> in_map = {{1, 100}, {2, 200}};
  ScopedJavaLocalRef<JMap<JInteger, JLong>> j_map =
      ToJniType<JMap<JInteger, JLong>>(in_map);
  ASSERT_TRUE(j_map);
  EXPECT_EQ(in_map, (FromJniType<std::map<int32_t, int64_t>>(j_map)));

  ScopedJavaLocalRef<JLong> old_v1 =
      MapPut(env, j_map, int32_t{1}, int64_t{111});
  EXPECT_EQ(int64_t{100}, FromJniType<int64_t>(old_v1));

  ScopedJavaLocalRef<JInteger> j_k2 = ToJniType<JInteger>(2);
  ScopedJavaLocalRef<JLong> j_v2 = ToJniType<JLong>(int64_t{222});
  ScopedJavaLocalRef<JLong> old_v2 = MapPut(env, j_map, j_k2, j_v2);
  EXPECT_EQ(int64_t{200}, FromJniType<int64_t>(old_v2));

  std::map<int32_t, int64_t> expected_map = {{1, 111}, {2, 222}};
  EXPECT_EQ(expected_map, (FromJniType<std::map<int32_t, int64_t>>(j_map)));

  // Move-only elements forward through typed ListSet, CollectionAdd, and
  // MapPut.
  ScopedJavaLocalRef<JList<test_jni::JTestFoo>> j_foo_list =
      ScopedJavaLocalRef<JList<test_jni::JTestFoo>>::Adopt(
          env, static_cast<JList<test_jni::JTestFoo>>(
                   env->NewObject(array_list_cls.obj(), array_list_ctor)));
  g_move_only_to_jni_calls = 0;
  EXPECT_TRUE(CollectionAdd(env, j_foo_list, MoveOnlyFoo{10}));
  EXPECT_FALSE(ListSet(env, j_foo_list, 0, MoveOnlyFoo{20}));
  ScopedJavaLocalRef<jclass> hash_map_cls = GetClass(env, "java/util/HashMap");
  jmethodID hash_map_ctor = MethodID::Get<MethodID::TYPE_INSTANCE>(
      env, hash_map_cls.obj(), "<init>", "()V");
  ScopedJavaLocalRef<JMap<test_jni::JTestFoo, test_jni::JTestFoo>> j_foo_map =
      ScopedJavaLocalRef<JMap<test_jni::JTestFoo, test_jni::JTestFoo>>::Adopt(
          env, static_cast<JMap<test_jni::JTestFoo, test_jni::JTestFoo>>(
                   env->NewObject(hash_map_cls.obj(), hash_map_ctor)));
  EXPECT_FALSE(MapPut(env, j_foo_map, MoveOnlyFoo{30}, MoveOnlyFoo{40}));
  EXPECT_EQ(4, g_move_only_to_jni_calls);

  // Large JMap round-trip (> 512 entries * 2) must not overflow the local
  // reference table.
  std::map<int32_t, int64_t> large_map;
  for (int32_t i = 0; i < 300; ++i) {
    large_map.emplace(i, int64_t{i} * 100);
  }
  ScopedJavaLocalRef<JMap<JInteger, JLong>> j_large_map =
      ToJniType<JMap<JInteger, JLong>>(large_map);
  ASSERT_TRUE(j_large_map);
  EXPECT_EQ(large_map, (FromJniType<std::map<int32_t, int64_t>>(j_large_map)));

  // Exercise mixed JMap where only ValueType retains ScopedJavaLocalRefs (key
  // temporary local refs must still be deleted without leaking).
  std::map<int32_t, ScopedJavaLocalRef<jstring>> mixed_in;
  mixed_in.emplace(1, NewAsciiString(env, "val1"));
  mixed_in.emplace(2, NewAsciiString(env, "val2"));
  ScopedJavaLocalRef<JMap<JInteger, jstring>> j_mixed_map =
      ToJniType<JMap<JInteger, jstring>>(mixed_in);
  auto mixed_out =
      FromJniType<std::map<int32_t, ScopedJavaLocalRef<jstring>>>(j_mixed_map);
  ASSERT_EQ(2u, mixed_out.size());
  EXPECT_TRUE(env->IsSameObject(mixed_in[1].obj(), mixed_out[1].obj()));
  EXPECT_TRUE(env->IsSameObject(mixed_in[2].obj(), mixed_out[2].obj()));
}

TEST_F(TypeConversionsTest, PushLocalFrameFailureCrashes) {
  JNINativeInterface funcs{};
  funcs.PushLocalFrame = [](JNIEnv*, jint) -> jint {
    std::fprintf(stderr, "push_local_frame_failed\n");
    return JNI_ERR;
  };
  funcs.PopLocalFrame = [](JNIEnv*, jobject) -> jobject { return nullptr; };
  JNIEnv fake_env{&funcs};

  EXPECT_DEATH_IF_SUPPORTED(
      { internal::PushLocalFrame(&fake_env, 16); }, "push_local_frame_failed");

  // Also verify ResetLocalFrameChunk crashes if the re-push fails.
  EXPECT_DEATH_IF_SUPPORTED(
      { internal::ResetLocalFrameChunk(&fake_env); },
      "push_local_frame_failed");
}

class ScopedLocalFrameCounterHook {
 public:
  explicit ScopedLocalFrameCounterHook(JNIEnv* env)
      : env_(env), orig_funcs_(env->functions), hooked_funcs_(*env->functions) {
    active_ = this;
    hooked_funcs_.PushLocalFrame = [](JNIEnv* e, jint cap) -> jint {
      ++active_->push_calls_;
      return active_->orig_funcs_->PushLocalFrame(e, cap);
    };
    hooked_funcs_.PopLocalFrame = [](JNIEnv* e, jobject res) -> jobject {
      ++active_->pop_calls_;
      return active_->orig_funcs_->PopLocalFrame(e, res);
    };
    hooked_funcs_.DeleteLocalRef = [](JNIEnv* e, jobject obj) {
      ++active_->delete_local_ref_calls_;
      active_->orig_funcs_->DeleteLocalRef(e, obj);
    };
    env_->functions = &hooked_funcs_;
  }

  ScopedLocalFrameCounterHook(const ScopedLocalFrameCounterHook&) = delete;
  ScopedLocalFrameCounterHook& operator=(const ScopedLocalFrameCounterHook&) =
      delete;

  ~ScopedLocalFrameCounterHook() {
    env_->functions = orig_funcs_;
    active_ = nullptr;
  }

  void Reset() {
    push_calls_ = 0;
    pop_calls_ = 0;
    delete_local_ref_calls_ = 0;
  }

  int push_calls() const { return push_calls_; }
  int pop_calls() const { return pop_calls_; }
  int delete_local_ref_calls() const { return delete_local_ref_calls_; }

 private:
  int push_calls_ = 0;
  int pop_calls_ = 0;
  int delete_local_ref_calls_ = 0;
  static inline ScopedLocalFrameCounterHook* active_ = nullptr;
  JNIEnv* env_;
  const JNINativeInterface* orig_funcs_;
  JNINativeInterface hooked_funcs_;
};

TEST_F(TypeConversionsTest, JvmLocalFrameChunkingCounts) {
  if (!IsVMInitialized()) {
    GTEST_SKIP() << "Requires initialized JVM";
  }
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<jclass> int_cls = GetClass(env, "java/lang/Integer");

  // 130 elements -> initial push + 2 resets (at 64 and 128) = 3 pushes/pops,
  // with 0 per-element DeleteLocalRef calls.
  std::vector<int32_t> nums(130);
  for (int32_t i = 0; i < 130; ++i) {
    nums[i] = i;
  }

  // Warm up LazyGetClass / JNI method caches before counting DeleteLocalRef
  // calls so this test passes when run standalone (--gtest_filter).
  {
    std::vector<int32_t> warmup_vec = {0};
    auto warmup_arr = ToJniType<JArray<JInteger>>(warmup_vec, int_cls.obj());
    EXPECT_EQ(warmup_vec, FromJniType<std::vector<int32_t>>(warmup_arr));

    auto warmup_list = ToJniType<JList<JInteger>>(warmup_vec);
    EXPECT_EQ(warmup_vec, FromJniType<std::vector<int32_t>>(warmup_list));

    std::map<int32_t, int64_t> warmup_map = {{0, 0}};
    auto warmup_jmap = ToJniType<JMap<JInteger, JLong>>(warmup_map);
    EXPECT_EQ(warmup_map,
              (FromJniType<std::map<int32_t, int64_t>>(warmup_jmap)));
  }

  ScopedLocalFrameCounterHook hook(env);
  {
    ScopedJavaLocalRef<JArray<JInteger>> j_arr =
        ToJniType<JArray<JInteger>>(nums, int_cls.obj());
    EXPECT_EQ(3, hook.push_calls());
    EXPECT_EQ(3, hook.pop_calls());
    EXPECT_EQ(0, hook.delete_local_ref_calls());

    hook.Reset();
    EXPECT_EQ(nums, FromJniType<std::vector<int32_t>>(j_arr));
    EXPECT_EQ(3, hook.push_calls());
    EXPECT_EQ(3, hook.pop_calls());
    EXPECT_EQ(0, hook.delete_local_ref_calls());

    // ScopedJavaGlobalRef does not retain local refs, so FromJniType uses
    // 64-slot chunking, while ToJniType skips the frame (borrows existing
    // refs).
    hook.Reset();
    auto global_refs =
        FromJniType<std::vector<ScopedJavaGlobalRef<JInteger>>>(j_arr);
    ASSERT_EQ(130u, global_refs.size());
    EXPECT_EQ(3, hook.push_calls());
    EXPECT_EQ(3, hook.pop_calls());
    EXPECT_EQ(0, hook.delete_local_ref_calls());

    hook.Reset();
    ScopedJavaLocalRef<JArray<JInteger>> j_from_globals =
        ToJniType<JArray<JInteger>>(global_refs, int_cls.obj());
    EXPECT_EQ(0, hook.push_calls());
    EXPECT_EQ(0, hook.pop_calls());
    EXPECT_EQ(0, hook.delete_local_ref_calls());
    EXPECT_EQ(nums, FromJniType<std::vector<int32_t>>(j_from_globals));

    // kHoldsLocalRef<CustomLocalHolder> bypasses the chunked local frame so
    // retained ScopedJavaLocalRefs survive conversion.
    hook.Reset();
    auto holders = FromJniType<std::vector<CustomLocalHolder>>(j_arr);
    ASSERT_EQ(130u, holders.size());
    EXPECT_EQ(0, hook.push_calls());
    EXPECT_EQ(0, hook.pop_calls());
    EXPECT_EQ(0, FromJniType<int32_t>(holders.front().ref.As<JInteger>()));
    EXPECT_EQ(129, FromJniType<int32_t>(holders.back().ref.As<JInteger>()));
  }

  // 2D object array releases inner arrays into the enclosing frame (0
  // DeleteLocalRef calls).
  {
    std::vector<std::vector<int32_t>> matrix = {{1, 2}, {3, 4}};
    // Warm up element array class cache.
    (void)ToJniType<JArray<JArray<JInteger>>>(matrix, int_cls.obj());
    hook.Reset();
    ScopedJavaLocalRef<JArray<JArray<JInteger>>> j_matrix =
        ToJniType<JArray<JArray<JInteger>>>(matrix, int_cls.obj());
    EXPECT_EQ(3, hook.push_calls());
    EXPECT_EQ(3, hook.pop_calls());
    EXPECT_EQ(0, hook.delete_local_ref_calls());
    EXPECT_EQ(matrix, FromJniType<std::vector<std::vector<int32_t>>>(j_matrix));
  }

  // NewArray in jni_wrappers.h uses the same 64-slot chunking.
  hook.Reset();
  {
    ScopedJavaLocalRef<JArray<JInteger>> j_new_arr =
        NewArray<JInteger>(env, std::span<const int32_t>(nums), int_cls.obj());
    EXPECT_EQ(3, hook.push_calls());
    EXPECT_EQ(3, hook.pop_calls());
    EXPECT_EQ(0, hook.delete_local_ref_calls());
    EXPECT_EQ(nums, FromJniType<std::vector<int32_t>>(j_new_arr));
  }

  // JList uses 64-slot chunking with 1 DeleteLocalRef for the staging array.
  hook.Reset();
  {
    ScopedJavaLocalRef<JList<JInteger>> j_list =
        ToJniType<JList<JInteger>>(nums);
    EXPECT_EQ(3, hook.push_calls());
    EXPECT_EQ(3, hook.pop_calls());
    EXPECT_EQ(1, hook.delete_local_ref_calls());
    ScopedJavaLocalRef<jstring> sentinel = NewAsciiString(env, "list_sentinel");
    EXPECT_EQ(JNILocalRefType, env->GetObjectRefType(j_list.obj()));

    hook.Reset();
    EXPECT_EQ(nums, FromJniType<std::vector<int32_t>>(j_list));
    EXPECT_EQ(3, hook.push_calls());
    EXPECT_EQ(3, hook.pop_calls());
    EXPECT_EQ(1, hook.delete_local_ref_calls());
  }

  // 65 map entries = 130 key/value slots -> 3 pushes/pops, and only 1
  // DeleteLocalRef for the temporary staging jobjectArray (not 130).
  std::map<int32_t, int64_t> map_in;
  for (int32_t i = 0; i < 65; ++i) {
    map_in.emplace(i, int64_t{i} * 10);
  }
  hook.Reset();
  {
    ScopedJavaLocalRef<JMap<JInteger, JLong>> j_map =
        ToJniType<JMap<JInteger, JLong>>(map_in);
    EXPECT_EQ(3, hook.push_calls());
    EXPECT_EQ(3, hook.pop_calls());
    EXPECT_EQ(1, hook.delete_local_ref_calls());
    // Returned j_map must belong to the caller's frame, not the popped
    // elem_frame (verify it stays a valid local ref after another allocation).
    ScopedJavaLocalRef<jstring> sentinel = NewAsciiString(env, "sentinel");
    EXPECT_EQ(JNILocalRefType, env->GetObjectRefType(j_map.obj()));

    hook.Reset();
    EXPECT_EQ(map_in, (FromJniType<std::map<int32_t, int64_t>>(j_map)));
    EXPECT_EQ(3, hook.push_calls());
    EXPECT_EQ(3, hook.pop_calls());
    EXPECT_EQ(1, hook.delete_local_ref_calls());
  }
}

TEST_F(TypeConversionsTest, JvmCalledByNativeLocalFrameHelpers) {
  if (!IsVMInitialized()) {
    GTEST_SKIP() << "Requires initialized JVM";
  }
  JNIEnv* env = AttachCurrentThread();
  ScopedLocalFrameCounterHook hook(env);

  // 2-arg ToJniInFrame (object array with explicit jclass) and
  // ScopedJavaLocalFrame::Pop(result) promoting a non-null result without a
  // second PopLocalFrame on destruction.
  jobject promoted = nullptr;
  hook.Reset();
  {
    std::vector<ScopedJavaLocalRef<jstring>> items;
    items.push_back(NewAsciiString(env, "one"));
    items.push_back(NewAsciiString(env, "two"));
    ScopedJavaLocalFrame frame;
    jclass string_clazz = env->FindClass("java/lang/String");
    JArray<jstring> raw_arr =
        internal::ToJniInFrame<JArray<jstring>>(items, string_clazz);
    ASSERT_NE(nullptr, raw_arr);
    promoted = frame.Pop(raw_arr);
  }
  EXPECT_EQ(1, hook.push_calls());
  EXPECT_EQ(1, hook.pop_calls());
  ScopedJavaLocalRef<JArray<jstring>> outer_arr =
      ScopedJavaLocalRef<JArray<jstring>>::Adopt(
          env, static_cast<JArray<jstring>>(promoted));
  ASSERT_NE(nullptr, outer_arr.obj());
  EXPECT_EQ(JNILocalRefType, env->GetObjectRefType(outer_arr.obj()));
  EXPECT_EQ(2, env->GetArrayLength(outer_arr.obj()));

  // ScopedJavaLocalFrame::Pop(nullptr) returns nullptr cleanly with 1 pop.
  hook.Reset();
  {
    ScopedJavaLocalFrame frame;
    EXPECT_EQ(nullptr, frame.Pop(nullptr));
  }
  EXPECT_EQ(1, hook.push_calls());
  EXPECT_EQ(1, hook.pop_calls());

  // Passing a std::optional<ScopedJavaLocalRef<jstring>> into ToJniInFrame
  // binds as const& and copies into the active frame rather than releasing the
  // outer-frame ref (outer ref stays owned and is deleted when the optional is
  // destroyed).
  hook.Reset();
  {
    std::optional<ScopedJavaLocalRef<jstring>> outer_opt =
        NewAsciiString(env, "outer");
    {
      ScopedJavaLocalFrame frame;
      jstring inner_raw = internal::ToJniInFrame<jstring>(std::move(outer_opt));
      EXPECT_NE(nullptr, inner_raw);
      ASSERT_TRUE(outer_opt.has_value());  // NOLINT(bugprone-use-after-move)
      EXPECT_NE(nullptr, outer_opt->obj());
    }
    EXPECT_EQ(0, hook.delete_local_ref_calls());
  }
  EXPECT_EQ(1, hook.delete_local_ref_calls());
}

}  // namespace
}  // namespace jni_zero
