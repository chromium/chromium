// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/platform/peerconnection/two_keys_adapter_map.h"

#include <cstdint>
#include <limits>
#include <utility>
#include <vector>

#include "base/test/gtest_util.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/renderer/platform/wtf/text/string_hash.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"

namespace blink {

class TwoKeysAdapterMapTest : public ::testing::Test {
 public:
  struct MoveOnlyValue {
    explicit MoveOnlyValue(String str) : str(std::move(str)) {}
    MoveOnlyValue(MoveOnlyValue&& other) : str(std::move(other.str)) {}
    MoveOnlyValue& operator=(MoveOnlyValue&& other) {
      str = std::move(other.str);
      return *this;
    }

    String str;
  };

  TwoKeysAdapterMap<String, String, MoveOnlyValue> map_;
};

TEST_F(TwoKeysAdapterMapTest, ShouldInitiallyBeEmpty) {
  EXPECT_EQ(0u, map_.PrimarySize());
  EXPECT_EQ(0u, map_.SecondarySize());
  EXPECT_FALSE(map_.FindByPrimary("invalid"));
  EXPECT_FALSE(map_.FindBySecondary("invalid"));
}

TEST_F(TwoKeysAdapterMapTest, InsertPrimaryShouldAllowLookup) {
  map_.Insert("aPrimary", MoveOnlyValue("aValue"));
  EXPECT_EQ(1u, map_.PrimarySize());
  EXPECT_EQ(0u, map_.SecondarySize());
  EXPECT_TRUE(map_.FindByPrimary("aPrimary"));
  EXPECT_EQ("aValue", map_.FindByPrimary("aPrimary")->str);
}

TEST_F(TwoKeysAdapterMapTest, SetSecondaryKeyShouldAllowLookup) {
  map_.Insert("aPrimary", MoveOnlyValue("aValue"));
  map_.SetSecondaryKey("aPrimary", "aSecondary");
  EXPECT_EQ(1u, map_.SecondarySize());
  EXPECT_TRUE(map_.FindBySecondary("aSecondary"));
  EXPECT_EQ("aValue", map_.FindBySecondary("aSecondary")->str);
}

TEST_F(TwoKeysAdapterMapTest, EraseByPrimaryShouldRemoveElement) {
  map_.Insert("aPrimary", MoveOnlyValue("aValue"));
  map_.SetSecondaryKey("aPrimary", "aSecondary");
  EXPECT_TRUE(map_.EraseByPrimary("aPrimary"));
  EXPECT_EQ(0u, map_.PrimarySize());
  EXPECT_EQ(0u, map_.SecondarySize());
  EXPECT_FALSE(map_.FindByPrimary("aPrimary"));
  EXPECT_FALSE(map_.FindBySecondary("aSecondary"));
}

TEST_F(TwoKeysAdapterMapTest, EraseBySecondaryShouldRemoveElement) {
  map_.Insert("aPrimary", MoveOnlyValue("aValue"));
  map_.SetSecondaryKey("aPrimary", "aSecondary");
  EXPECT_TRUE(map_.EraseBySecondary("aSecondary"));
  EXPECT_EQ(0u, map_.PrimarySize());
  EXPECT_EQ(0u, map_.SecondarySize());
  EXPECT_FALSE(map_.FindByPrimary("aPrimary"));
  EXPECT_FALSE(map_.FindBySecondary("aSecondary"));
}

TEST_F(TwoKeysAdapterMapTest, EraseInvalidElementShouldReturnFalse) {
  EXPECT_FALSE(map_.EraseByPrimary("invalid"));
  EXPECT_FALSE(map_.EraseBySecondary("invalid"));
}

TEST_F(TwoKeysAdapterMapTest,
       RehashWith64BitAndPointerKeysPreservesLookupsAndPointerStability) {
  TwoKeysAdapterMap<uint64_t, int*, MoveOnlyValue> int_map;
  const std::vector<uint64_t> keys = {
      1u,
      2u,
      3u,
      4u,
      0x7fffffffULL,
      0x80000000ULL,
      0xfffffffeULL,
      0xffffffffULL,
      0x100000000ULL,
      0x100000001ULL,
      0x100000002ULL,
      0x100000003ULL,
      0x100000004ULL,
      0x100000005ULL,
      0x100000006ULL,
      0x100000007ULL,
      0x100000008ULL,
      0x100000009ULL,
      0x10000000aULL,
      0x10000000bULL,
  };
  std::vector<int> secondary_storage(keys.size(), 0);
  std::vector<MoveOnlyValue*> inserted_ptrs;
  inserted_ptrs.reserve(keys.size());

  for (size_t i = 0; i < keys.size(); ++i) {
    MoveOnlyValue* ptr =
        int_map.Insert(keys[i], MoveOnlyValue(String::Number(keys[i])));
    ASSERT_NE(ptr, nullptr);
    inserted_ptrs.push_back(ptr);
    int_map.SetSecondaryKey(keys[i], &secondary_storage[i]);
  }

  EXPECT_EQ(keys.size(), int_map.PrimarySize());
  EXPECT_EQ(keys.size(), int_map.SecondarySize());

  for (size_t i = 0; i < keys.size(); ++i) {
    MoveOnlyValue* by_primary = int_map.FindByPrimary(keys[i]);
    MoveOnlyValue* by_secondary =
        int_map.FindBySecondary(&secondary_storage[i]);
    ASSERT_NE(by_primary, nullptr);
    ASSERT_NE(by_secondary, nullptr);
    EXPECT_EQ(by_primary, inserted_ptrs[i]);
    EXPECT_EQ(by_secondary, inserted_ptrs[i]);
    EXPECT_EQ(by_primary->str, String::Number(keys[i]));
  }

  for (size_t i = 0; i < keys.size() / 2; ++i) {
    EXPECT_TRUE(int_map.EraseByPrimary(keys[i]));
    EXPECT_EQ(nullptr, int_map.FindByPrimary(keys[i]));
    EXPECT_EQ(nullptr, int_map.FindBySecondary(&secondary_storage[i]));
  }
  for (size_t i = keys.size() / 2; i < keys.size(); ++i) {
    EXPECT_TRUE(int_map.EraseBySecondary(&secondary_storage[i]));
    EXPECT_EQ(nullptr, int_map.FindByPrimary(keys[i]));
    EXPECT_EQ(nullptr, int_map.FindBySecondary(&secondary_storage[i]));
  }
  EXPECT_TRUE(int_map.empty());
  EXPECT_EQ(0u, int_map.PrimarySize());
  EXPECT_EQ(0u, int_map.SecondarySize());
}

TEST_F(TwoKeysAdapterMapTest, InvalidKeysReturnNullOrFalseOnLookupAndErase) {
  TwoKeysAdapterMap<uint64_t, int*, MoveOnlyValue> int_map;
  constexpr uint64_t kMaxUint64 = std::numeric_limits<uint64_t>::max();
  int* const kInvalidPtr = reinterpret_cast<int*>(-1);

  // Invalid-key lookups/erasures on empty map.
  EXPECT_EQ(nullptr, int_map.FindByPrimary(0u));
  EXPECT_EQ(nullptr, int_map.FindByPrimary(kMaxUint64));
  EXPECT_EQ(nullptr, int_map.FindBySecondary(nullptr));
  EXPECT_EQ(nullptr, int_map.FindBySecondary(kInvalidPtr));
  EXPECT_FALSE(int_map.EraseByPrimary(0u));
  EXPECT_FALSE(int_map.EraseByPrimary(kMaxUint64));
  EXPECT_FALSE(int_map.EraseBySecondary(nullptr));
  EXPECT_FALSE(int_map.EraseBySecondary(kInvalidPtr));

  // Invalid-key lookups/erasures on non-empty map leave live entries intact.
  int secondary_val = 0;
  int_map.Insert(42u, MoveOnlyValue("live"));
  int_map.SetSecondaryKey(42u, &secondary_val);

  EXPECT_EQ(nullptr, int_map.FindByPrimary(0u));
  EXPECT_EQ(nullptr, int_map.FindByPrimary(kMaxUint64));
  EXPECT_EQ(nullptr, int_map.FindBySecondary(nullptr));
  EXPECT_EQ(nullptr, int_map.FindBySecondary(kInvalidPtr));
  EXPECT_FALSE(int_map.EraseByPrimary(0u));
  EXPECT_FALSE(int_map.EraseByPrimary(kMaxUint64));
  EXPECT_FALSE(int_map.EraseBySecondary(nullptr));
  EXPECT_FALSE(int_map.EraseBySecondary(kInvalidPtr));

  ASSERT_NE(nullptr, int_map.FindByPrimary(42u));
  EXPECT_EQ("live", int_map.FindByPrimary(42u)->str);
  ASSERT_NE(nullptr, int_map.FindBySecondary(&secondary_val));
  EXPECT_EQ("live", int_map.FindBySecondary(&secondary_val)->str);
  EXPECT_EQ(1u, int_map.PrimarySize());
  EXPECT_EQ(1u, int_map.SecondarySize());

  // Null String is an invalid key; empty non-null String is valid.
  EXPECT_EQ(nullptr, map_.FindByPrimary(String()));
  EXPECT_EQ(nullptr, map_.FindBySecondary(String()));
  EXPECT_FALSE(map_.EraseByPrimary(String()));
  EXPECT_FALSE(map_.EraseBySecondary(String()));

  map_.Insert(String(""), MoveOnlyValue("empty_string_value"));
  map_.SetSecondaryKey(String(""), String(""));
  EXPECT_EQ(nullptr, map_.FindByPrimary(String()));
  EXPECT_EQ(nullptr, map_.FindBySecondary(String()));
  EXPECT_FALSE(map_.EraseByPrimary(String()));
  EXPECT_FALSE(map_.EraseBySecondary(String()));
  ASSERT_NE(nullptr, map_.FindByPrimary(String("")));
  EXPECT_EQ("empty_string_value", map_.FindByPrimary(String(""))->str);
  ASSERT_NE(nullptr, map_.FindBySecondary(String("")));
  EXPECT_EQ("empty_string_value", map_.FindBySecondary(String(""))->str);
}

TEST_F(TwoKeysAdapterMapTest,
       InsertAndSetSecondaryKeyRejectInvalidOrDuplicateKeys) {
  using IntPtrMap = TwoKeysAdapterMap<uint64_t, int*, MoveOnlyValue>;
  constexpr uint64_t kMaxUint64 = std::numeric_limits<uint64_t>::max();
  int* const kInvalidPtr = reinterpret_cast<int*>(-1);

  EXPECT_CHECK_DEATH({
    IntPtrMap int_map;
    int_map.Insert(0u, MoveOnlyValue("zero"));
  });
  EXPECT_CHECK_DEATH({
    IntPtrMap int_map;
    int_map.Insert(kMaxUint64, MoveOnlyValue("max"));
  });
  EXPECT_CHECK_DEATH({ map_.Insert(String(), MoveOnlyValue("null_string")); });
  EXPECT_CHECK_DEATH({
    IntPtrMap int_map;
    int_map.Insert(1u, MoveOnlyValue("first"));
    int_map.Insert(1u, MoveOnlyValue("duplicate"));
  });
  EXPECT_CHECK_DEATH({
    IntPtrMap int_map;
    int secondary = 0;
    int_map.SetSecondaryKey(0u, &secondary);
  });
  EXPECT_CHECK_DEATH({
    IntPtrMap int_map;
    int secondary = 0;
    int_map.SetSecondaryKey(kMaxUint64, &secondary);
  });
  EXPECT_CHECK_DEATH({
    IntPtrMap int_map;
    int secondary = 0;
    int_map.SetSecondaryKey(99u, &secondary);
  });
  EXPECT_CHECK_DEATH({
    IntPtrMap int_map;
    int_map.Insert(1u, MoveOnlyValue("first"));
    int_map.SetSecondaryKey(1u, nullptr);
  });
  EXPECT_CHECK_DEATH({
    IntPtrMap int_map;
    int_map.Insert(1u, MoveOnlyValue("first"));
    int_map.SetSecondaryKey(1u, kInvalidPtr);
  });
  EXPECT_CHECK_DEATH({
    map_.Insert("primary", MoveOnlyValue("value"));
    map_.SetSecondaryKey("primary", String());
  });
  EXPECT_CHECK_DEATH({
    IntPtrMap int_map;
    int secondary = 0;
    int_map.Insert(1u, MoveOnlyValue("first"));
    int_map.Insert(2u, MoveOnlyValue("second"));
    int_map.SetSecondaryKey(1u, &secondary);
    int_map.SetSecondaryKey(2u, &secondary);
  });
  EXPECT_CHECK_DEATH({
    IntPtrMap int_map;
    int secondary1 = 0;
    int secondary2 = 0;
    int_map.Insert(1u, MoveOnlyValue("first"));
    int_map.SetSecondaryKey(1u, &secondary1);
    int_map.SetSecondaryKey(1u, &secondary2);
  });
}

}  // namespace blink
