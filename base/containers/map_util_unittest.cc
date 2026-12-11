// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef BASE_CONTAINERS_MAP_UTIL_UNITTEST_CC_
#define BASE_CONTAINERS_MAP_UTIL_UNITTEST_CC_

#include "base/containers/map_util.h"

#include <compare>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <utility>

#include "base/containers/flat_map.h"
#include "base/containers/transparent_hash.h"
#include "base/containers/unique_ptr_adapters.h"
#include "base/memory/raw_ptr.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace base {

namespace {

using testing::AllOf;
using testing::Eq;
using testing::Pointee;

constexpr char kKey[] = "key";
constexpr char kValue[] = "value";
constexpr char kMissingKey[] = "missing_key";

using StringToStringMap = base::flat_map<std::string, std::string>;
using StringToStringPtrMap = base::flat_map<std::string, std::string*>;
using StringToConstStringPtrMap =
    base::flat_map<std::string, const std::string*>;
using StringToStringUniquePtrMap =
    base::flat_map<std::string, std::unique_ptr<std::string>>;
using StringToConstStringUniquePtrMap =
    base::flat_map<std::string, std::unique_ptr<const std::string>>;

TEST(MapUtilTest, FindOrNull) {
  StringToStringMap mapping({{kKey, kValue}});

  EXPECT_THAT(FindOrNull(mapping, kKey), Pointee(Eq(kValue)));
  EXPECT_EQ(FindOrNull(mapping, kMissingKey), nullptr);

  // The following should be able to infer the type of the key from the map's
  // type.
  base::flat_map<std::pair<int, std::string>, std::string> pair_mapping;
  EXPECT_EQ(FindOrNull(pair_mapping, {3, "foo"}), nullptr);

  // Homogeneous keys are supported.
  std::pair<int, std::string> homogeneous_key(3, "bar");
  EXPECT_EQ(FindOrNull(pair_mapping, homogeneous_key), nullptr);

  // Heterogenous keys are supported.
  std::pair<int, const char*> heterogenous_key(3, "bar");
  EXPECT_EQ(FindOrNull(pair_mapping, heterogenous_key), nullptr);
}

TEST(MapUtilTest, FindPtrOrNullForPointers) {
  std::string val(kValue);
  StringToStringPtrMap mapping({{kKey, &val}});

  EXPECT_EQ(FindPtrOrNull(mapping, kKey), &val);
  EXPECT_EQ(FindPtrOrNull(mapping, kMissingKey), nullptr);

  // The following should be able to infer the type of the key from the map's
  // type.
  base::flat_map<std::pair<int, std::string>, std::string*> pair_mapping;
  EXPECT_EQ(FindPtrOrNull(pair_mapping, {3, "foo"}), nullptr);
}

// Homogeneous keys are supported.
static_assert(
    std::is_same_v<
        std::string*,
        std::invoke_result_t<
            decltype(FindPtrOrNull<base::flat_map<std::pair<int, std::string>,
                                                  std::string*>>),
            base::flat_map<std::pair<int, std::string>, std::string*>&,
            std::pair<int, std::string>>>);

// Heterogenous keys are supported.
static_assert(
    std::is_same_v<
        std::string*,
        std::invoke_result_t<
            decltype(FindPtrOrNull<base::flat_map<std::pair<int, std::string>,
                                                  std::string*>>),
            base::flat_map<std::pair<int, std::string>, std::string*>&,
            std::pair<int, const char*>>>);

TEST(MapUtilTest, FindPtrOrNullForPointerLikeValues) {
  StringToStringUniquePtrMap mapping;
  mapping.insert({kKey, std::make_unique<std::string>(kValue)});

  EXPECT_THAT(FindPtrOrNull(mapping, kKey), Pointee(Eq(kValue)));
  EXPECT_EQ(FindPtrOrNull(mapping, kMissingKey), nullptr);
}

// FindPtrOrNull const-correctness:
// Mutable raw pointers:
static_assert(
    std::is_same_v<
        std::string*,
        std::invoke_result_t<decltype(FindPtrOrNull<StringToStringPtrMap>),
                             StringToStringPtrMap&,
                             std::string>>);
static_assert(
    std::is_same_v<
        std::string*,
        std::invoke_result_t<decltype(FindPtrOrNull<StringToStringPtrMap>),
                             const StringToStringPtrMap&,
                             std::string>>);
// Const raw pointers:
static_assert(
    std::is_same_v<
        const std::string*,
        std::invoke_result_t<decltype(FindPtrOrNull<StringToConstStringPtrMap>),
                             StringToConstStringPtrMap&,
                             std::string>>);
static_assert(
    std::is_same_v<
        const std::string*,
        std::invoke_result_t<decltype(FindPtrOrNull<StringToConstStringPtrMap>),
                             const StringToConstStringPtrMap&,
                             std::string>>);
// Mutable smart pointers:
static_assert(
    std::is_same_v<std::string*,
                   std::invoke_result_t<
                       decltype(FindPtrOrNull<StringToStringUniquePtrMap>),
                       StringToStringUniquePtrMap&,
                       std::string>>);
static_assert(
    std::is_same_v<std::string*,
                   std::invoke_result_t<
                       decltype(FindPtrOrNull<StringToStringUniquePtrMap>),
                       const StringToStringUniquePtrMap&,
                       std::string>>);
// Const smart pointers:
static_assert(
    std::is_same_v<const std::string*,
                   std::invoke_result_t<
                       decltype(FindPtrOrNull<StringToConstStringUniquePtrMap>),
                       StringToConstStringUniquePtrMap&,
                       std::string>>);
static_assert(
    std::is_same_v<const std::string*,
                   std::invoke_result_t<
                       decltype(FindPtrOrNull<StringToConstStringUniquePtrMap>),
                       const StringToConstStringUniquePtrMap&,
                       std::string>>);

struct LeftVsRightValue {
  enum RefType {
    UNKNOWN,
    EMPLACED,
    LVALUE,
    RVALUE,
  };

  explicit LeftVsRightValue(int n) : ref_type(EMPLACED), value(n) {}
  LeftVsRightValue(LeftVsRightValue&& n) : ref_type(RVALUE), value(n.value) {}
  LeftVsRightValue(const LeftVsRightValue& n)
      : ref_type(LVALUE), value(n.value) {}

  LeftVsRightValue& operator=(LeftVsRightValue&& n) {
    ref_type = RVALUE;
    value = n.value;
    return *this;
  }

  LeftVsRightValue& operator=(const LeftVsRightValue& n) {
    ref_type = LVALUE;
    value = n.value;
    return *this;
  }

  friend bool operator<(const LeftVsRightValue& lhs,
                        const LeftVsRightValue& rhs) {
    return lhs.value < rhs.value;
  }

  RefType ref_type = UNKNOWN;
  int value = 0;
};

TEST(MapUtilTest, InsertOrAssign) {
  using StringToValueMap = std::map<std::string, LeftVsRightValue, std::less<>>;
  StringToValueMap map;

  // Heterogenous keys - all of types comparable with std::string.
  const char key1[] = "This is key 1. It is very long";
  std::string_view key2 = "This is key 2. It is also very long";
  std::string key3 = "This is key 3. It, like keys 1 and 2, is long";

  // Insert a new key with a value that is an implicit rvalue.
  auto it = InsertOrAssign(map, key1, LeftVsRightValue(1));
  EXPECT_EQ(it->second.ref_type, LeftVsRightValue::RVALUE);
  EXPECT_EQ(it->second.value, 1);

  // Update that key with a value that is an implicit rvalue.
  it = InsertOrAssign(map, key1, LeftVsRightValue(2));
  EXPECT_EQ(it->second.ref_type, LeftVsRightValue::RVALUE);
  EXPECT_EQ(it->second.value, 2);

  // Insert new key with a value that is an explicit rvalue.
  LeftVsRightValue v3(3);
  it = InsertOrAssign(map, key2, std::move(v3));
  EXPECT_EQ(it->second.ref_type, LeftVsRightValue::RVALUE);
  EXPECT_EQ(it->second.value, 3);

  // Update that key with a value that is an explicit rvalue.
  LeftVsRightValue v4(4);
  it = InsertOrAssign(map, key2, std::move(v4));
  EXPECT_EQ(it->second.ref_type, LeftVsRightValue::RVALUE);
  EXPECT_EQ(it->second.value, 4);

  // Insert new key with a value that is an lvalue.
  LeftVsRightValue v5(5);
  it = InsertOrAssign(map, key3, v5);
  EXPECT_EQ(it->second.ref_type, LeftVsRightValue::LVALUE);
  EXPECT_EQ(it->second.value, 5);

  // Update that key with a value that is an lvalue.
  LeftVsRightValue v6(6);
  it = InsertOrAssign(map, key3, v6);
  EXPECT_EQ(it->second.ref_type, LeftVsRightValue::LVALUE);
  EXPECT_EQ(it->second.value, 6);
}

TEST(MapUtilTest, InsertOrAssignInferKeyType) {
  // The following should be able to infer the type of the key from the map's
  // type.
  base::flat_map<std::pair<int, std::string>, std::string> pair_mapping;
  auto it = InsertOrAssign(pair_mapping, {3, "foo"}, "bar");
  ASSERT_NE(it, pair_mapping.end());
  EXPECT_EQ(it->second, "bar");
}

struct NonMovableValue {
  NonMovableValue() = default;
  NonMovableValue(const NonMovableValue&) = delete;
  NonMovableValue& operator=(const NonMovableValue&) = delete;
  int value = 0;
};

TEST(MapUtilTest, GetOrCreate) {
  std::map<std::string, NonMovableValue, std::less<>> map;

  const char key1[] = "This is key 1. It is very long";
  std::string_view key2 = "This is key 2. It is also very long";
  std::string key3 = "This is key 3. It, like keys 1 and 2, is long";

  // Insert default-constructed entries for missing keys.
  NonMovableValue& v1 = GetOrCreate(map, key1);
  EXPECT_EQ(v1.value, 0);
  v1.value = 10;

  NonMovableValue& v2 = GetOrCreate(map, key2);
  EXPECT_EQ(v2.value, 0);
  v2.value = 20;

  NonMovableValue& v3 = GetOrCreate(map, key3);
  EXPECT_EQ(v3.value, 0);
  v3.value = 30;

  // Existing keys return the existing entry without overwriting it.
  EXPECT_EQ(GetOrCreate(map, key1).value, 10);
  EXPECT_EQ(GetOrCreate(map, key2).value, 20);
  EXPECT_EQ(GetOrCreate(map, key3).value, 30);

  // Verify lvalue vs rvalue key forwarding and key_comp() comparison (without
  // operator!=).
  std::map<LeftVsRightValue, int> key_map;
  GetOrCreate(key_map, LeftVsRightValue(1)) = 100;
  EXPECT_EQ(key_map.begin()->first.ref_type, LeftVsRightValue::RVALUE);
  EXPECT_EQ(GetOrCreate(key_map, LeftVsRightValue(1)), 100);

  LeftVsRightValue lvalue_key(2);
  GetOrCreate(key_map, lvalue_key) = 200;
  EXPECT_EQ(key_map.find(lvalue_key)->first.ref_type, LeftVsRightValue::LVALUE);
  EXPECT_EQ(GetOrCreate(key_map, lvalue_key), 200);
}

TEST(MapUtilTest, GetOrCreateWithFactory) {
  std::map<std::string, std::unique_ptr<int>, std::less<>> map;

  std::string_view key = "This is a long heterogeneous key";
  int factory_calls = 0;

  // Missing key invokes the factory.
  std::unique_ptr<int>& val = GetOrCreate(map, key, [&] {
    ++factory_calls;
    return std::make_unique<int>(42);
  });
  EXPECT_EQ(factory_calls, 1);
  ASSERT_NE(val, nullptr);
  EXPECT_EQ(*val, 42);

  // Existing key returns the existing entry without invoking the factory.
  std::unique_ptr<int>& existing = GetOrCreate(map, key, [&] {
    ++factory_calls;
    return std::make_unique<int>(99);
  });
  EXPECT_EQ(factory_calls, 1);
  EXPECT_EQ(existing.get(), val.get());
  EXPECT_EQ(*existing, 42);

  std::map<LeftVsRightValue, int> key_map;
  EXPECT_EQ(GetOrCreate(key_map, LeftVsRightValue(1), [] { return 100; }), 100);
  EXPECT_EQ(key_map.begin()->first.ref_type, LeftVsRightValue::RVALUE);
}

TEST(MapUtilTest, GetOrCreateInferKeyType) {
  base::flat_map<std::pair<int, std::string>, std::string> pair_mapping;
  GetOrCreate(pair_mapping, {3, "foo"}) = "bar";
  EXPECT_EQ(GetOrCreate(pair_mapping, {3, "foo"}), "bar");

  EXPECT_EQ(GetOrCreate(pair_mapping, {4, "baz"}, [] { return "qux"; }), "qux");
}

TEST(MapUtilTest, EraseKey) {
  std::map<std::string, int, std::less<>> map{{"alpha", 1}, {"beta", 2}};
  std::string_view sv = "alpha";
  EXPECT_EQ(EraseKey(map, sv), 1u);
  EXPECT_EQ(EraseKey(map, sv), 0u);
  EXPECT_THAT(map, testing::ElementsAre(testing::Pair("beta", 2)));

  std::unordered_map<std::string, int, TransparentHashAs<std::string_view>,
                     TransparentEqualAs<std::string_view>>
      unordered_map{{"alpha", 1}, {"beta", 2}};
  EXPECT_EQ(EraseKey(unordered_map, sv), 1u);
  EXPECT_EQ(EraseKey(unordered_map, sv), 0u);
  EXPECT_THAT(unordered_map, testing::ElementsAre(testing::Pair("beta", 2)));

  std::unordered_set<std::string, TransparentHashAs<std::string_view>,
                     TransparentEqualAs<std::string_view>>
      unordered_set{"alpha", "beta"};
  EXPECT_EQ(EraseKey(unordered_set, sv), 1u);
  EXPECT_EQ(EraseKey(unordered_set, sv), 0u);
  EXPECT_THAT(unordered_set, testing::ElementsAre("beta"));

  std::set<std::unique_ptr<int>, UniquePtrComparator> set;
  auto owned1 = std::make_unique<int>(42);
  auto owned2 = std::make_unique<int>(99);
  int* ptr1 = owned1.get();
  int* ptr2 = owned2.get();
  set.insert(std::move(owned1));
  set.insert(std::move(owned2));
  EXPECT_EQ(EraseKey(set, ptr1), 1u);
  EXPECT_EQ(EraseKey(set, ptr1), 0u);
  EXPECT_EQ(set.size(), 1u);
  EXPECT_TRUE(set.contains(ptr2));

  // Heterogeneous erase of `raw_ptr<int>` map keys. Use `const int*` so the
  // lookup key is not implicitly convertible to `raw_ptr<int>`, ensuring
  // heterogeneous lookup is actually exercised.
  auto val_a = std::make_unique<int>(1);
  auto val_b = std::make_unique<int>(2);
  const int* ptr_a = val_a.get();
  std::map<raw_ptr<int>, int> raw_ptr_map{{val_a.get(), 10}, {val_b.get(), 20}};
  EXPECT_EQ(EraseKey(raw_ptr_map, ptr_a), 1u);
  EXPECT_EQ(EraseKey(raw_ptr_map, ptr_a), 0u);
  EXPECT_THAT(raw_ptr_map,
              testing::ElementsAre(testing::Pair(val_b.get(), 20)));

  std::unordered_map<raw_ptr<int>, int> raw_ptr_unordered_map{
      {val_a.get(), 10}, {val_b.get(), 20}};
  EXPECT_EQ(EraseKey(raw_ptr_unordered_map, ptr_a), 1u);
  EXPECT_EQ(EraseKey(raw_ptr_unordered_map, ptr_a), 0u);
  EXPECT_THAT(raw_ptr_unordered_map,
              testing::ElementsAre(testing::Pair(val_b.get(), 20)));

  // Braced-init-list key type inference via default
  // `Key = Container::key_type`.
  std::map<std::pair<int, std::string>, int> pair_map{{{3, "foo"}, 7}};
  EXPECT_EQ(EraseKey(pair_map, {3, "foo"}), 1u);
  EXPECT_EQ(EraseKey(pair_map, {3, "foo"}), 0u);
  EXPECT_TRUE(pair_map.empty());
}

template <typename Container, typename Key>
concept CanEraseKey = requires(Container& container, const Key& key) {
  EraseKey(container, key);
};

struct NonDefaultConstructible {
  explicit NonDefaultConstructible(int v) : value(v) {}
  auto operator<=>(const NonDefaultConstructible&) const = default;
  int value;
};

static_assert(
    CanEraseKey<std::map<std::string, int, std::less<>>, std::string_view>);
static_assert(CanEraseKey<std::map<int, NonDefaultConstructible>, int>);
static_assert(
    CanEraseKey<std::set<NonDefaultConstructible>, NonDefaultConstructible>);
static_assert(CanEraseKey<std::map<int, NonMovableValue>, int>);
static_assert(
    CanEraseKey<std::set<std::unique_ptr<int>, UniquePtrComparator>, int*>);
static_assert(CanEraseKey<std::map<raw_ptr<int>, int>, const int*>);
static_assert(CanEraseKey<std::unordered_map<raw_ptr<int>, int>, const int*>);
static_assert(!CanEraseKey<std::multimap<int, int>, int>);
static_assert(!CanEraseKey<std::multiset<int>, int>);
static_assert(!CanEraseKey<std::unordered_multimap<int, int>, int>);
static_assert(!CanEraseKey<std::unordered_multiset<int>, int>);
static_assert(!CanEraseKey<const std::map<int, int>, int>);
static_assert(!CanEraseKey<const std::set<int>, int>);
static_assert(!CanEraseKey<std::string, char>);

}  // namespace

}  // namespace base

#endif  // BASE_CONTAINERS_MAP_UTIL_UNITTEST_CC_
