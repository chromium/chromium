// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/strings/string_table.h"

#include <stdint.h>

#include <algorithm>
#include <array>
#include <concepts>
#include <iterator>
#include <optional>
#include <ranges>
#include <string_view>
#include <vector>

#include "base/test/gtest_util.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace base {
namespace {

constexpr std::string_view kStaticNames[] = {"alpha", "beta", "gamma"};

TEST(StringTableTest, OffsetTypeBoundaries) {
  static_assert(std::same_as<StringTable<char, 0, 0>::OffsetType, uint8_t>);
  static_assert(std::same_as<StringTable<char, 255, 1>::OffsetType, uint8_t>);
  static_assert(std::same_as<StringTable<char, 256, 1>::OffsetType, uint16_t>);
  static_assert(
      std::same_as<StringTable<char, 65535, 1>::OffsetType, uint16_t>);
  static_assert(
      std::same_as<StringTable<char, 65536, 1>::OffsetType, uint32_t>);
  static_assert(sizeof(StringTable<char, 256, 2>) ==
                3 * sizeof(uint16_t) + 256);

  static constexpr char kBuf255[255] = {};
  static constexpr char kBuf256[256] = {};
  static constexpr std::string_view kViews255[] = {
      std::string_view(kBuf255, sizeof(kBuf255))};
  static constexpr std::string_view kViews256[] = {
      std::string_view(kBuf256, sizeof(kBuf256))};
  constexpr auto kTable255 = MakeStringTable<kViews255>();
  constexpr auto kTable256 = MakeStringTable<kViews256>();
  static_assert(std::same_as<decltype(kTable255)::OffsetType, uint8_t>);
  static_assert(std::same_as<decltype(kTable256)::OffsetType, uint16_t>);
  EXPECT_EQ(kTable255[0].size(), 255u);
  EXPECT_EQ(kTable256[0].size(), 256u);
}

TEST(StringTableTest, ConstructionAndAccess) {
  constexpr StringTable<char, 11, 3> kNames("AliceBobEve", {0, 5, 8, 11});
  static_assert(kNames[1] == "Bob");
  EXPECT_EQ(kNames.size(), 3u);
  EXPECT_FALSE(kNames.empty());
  EXPECT_THAT(kNames, testing::ElementsAre("Alice", "Bob", "Eve"));

  constexpr StringTable<char, 11, 3, true> kSorted("AliceBobEve",
                                                   {0, 5, 8, 11});
  EXPECT_EQ(kSorted[1], "Bob");

  constexpr StringTable<char16_t, 6, 3> kWideNames(u"JPUSDE", {0, 2, 4, 6});
  EXPECT_THAT(kWideNames, testing::ElementsAre(u"JP", u"US", u"DE"));

  static constexpr std::string_view kRawUnsorted[] = {"zoo", "ant", "zoo",
                                                      "bat"};
  constexpr auto kFromArray = MakeStringTable<kRawUnsorted>();
  EXPECT_THAT(kFromArray, testing::ElementsAre("zoo", "ant", "zoo", "bat"));

  constexpr auto kCArray = MakeStringTable<kStaticNames>();
  EXPECT_THAT(kCArray, testing::ElementsAre("alpha", "beta", "gamma"));

  static constexpr std::u16string_view kRawWide[] = {u"Canada", u"Japan"};
  constexpr auto kWide = MakeStringTable<kRawWide>();
  EXPECT_THAT(kWide, testing::ElementsAre(u"Canada", u"Japan"));

  struct Entry {
    std::string_view key;
    int value;
  };
  static constexpr Entry kEntries[] = {{"first", 1}, {"second", 2}};
  constexpr auto kProjected = MakeStringTable<kEntries, &Entry::key>();
  EXPECT_THAT(kProjected, testing::ElementsAre("first", "second"));
}

TEST(StringTableTest, EmptyTableAndEmptyStrings) {
  static constexpr StringTable<char, 0, 0, true> kEmpty("", {0});
  static_assert(kEmpty.empty());
  static_assert(kEmpty.IndexOf("a") == std::nullopt);
  EXPECT_EQ(kEmpty.size(), 0u);
  EXPECT_EQ(kEmpty.begin(), kEmpty.end());
  EXPECT_EQ(kEmpty.IndexOf("a"), std::nullopt);

  static constexpr std::array<std::string_view, 0> kEmptyInput{};
  constexpr auto kEmptyFromArray = MakeStringTable<kEmptyInput>();
  static_assert(kEmptyFromArray.empty());
  EXPECT_EQ(kEmptyFromArray.IndexOf(""), std::nullopt);

  EXPECT_THAT((StringTable<char, 0, 2>("", {0, 0, 0})),
              testing::ElementsAre("", ""));
  static constexpr std::string_view kRawAllEmpty[] = {"", ""};
  constexpr auto kAllEmpty = MakeStringTable<kRawAllEmpty>();
  EXPECT_THAT(kAllEmpty, testing::ElementsAre("", ""));
  EXPECT_EQ(kAllEmpty.IndexOf(""), 0u);
  EXPECT_EQ(kAllEmpty.IndexOf("a"), std::nullopt);

  static constexpr std::string_view kRawMixed[] = {"", "a", "", "bc", ""};
  constexpr auto kMixed = MakeStringTable<kRawMixed>();
  EXPECT_THAT(kMixed, testing::ElementsAre("", "a", "", "bc", ""));
  EXPECT_EQ(
      std::ranges::distance(kMixed.begin(), std::ranges::find(kMixed, "bc")),
      3);
  EXPECT_EQ(std::ranges::find(kMixed, "missing"), kMixed.end());
}

TEST(StringTableTest, Iteration) {
  static constexpr StringTable<char, 15, 5> kWords("antbatcatdogeel",
                                                   {0, 3, 6, 9, 12, 15});
  static_assert(std::forward_iterator<decltype(kWords)::Iterator>);
  static_assert(std::ranges::forward_range<decltype(kWords)>);
  static_assert(std::ranges::sized_range<decltype(kWords)>);
  static_assert(std::forward_iterator<StringTable<char16_t, 0, 0>::Iterator>);
  static_assert(std::ranges::forward_range<const StringTable<char16_t, 0, 0>>);

  auto it = kWords.cbegin();
  EXPECT_EQ(*it++, "ant");
  EXPECT_EQ(*it, "bat");
  EXPECT_EQ(*++it, "cat");

  std::vector<std::string_view> collected;
  for (std::string_view s : kWords) {
    collected.push_back(s);
  }
  EXPECT_THAT(collected,
              testing::ElementsAre("ant", "bat", "cat", "dog", "eel"));

  auto found = std::ranges::find(kWords, "dog");
  ASSERT_NE(found, kWords.end());
  EXPECT_EQ(*found, "dog");
}

TEST(StringTableTest, IndexOf) {
  static constexpr std::string_view kRawSorted[] = {"ant", "bat", "cat", "dog",
                                                    "eel"};
  static constexpr auto kSorted = MakeStringTable<kRawSorted>();
  static_assert(kSorted.IndexOf("cat") == 2);
  static_assert(kSorted.IndexOf("cow") == std::nullopt);
  EXPECT_EQ(kSorted.IndexOf("ant"), 0u);
  EXPECT_EQ(kSorted.IndexOf("cat"), 2u);
  EXPECT_EQ(kSorted.IndexOf("eel"), 4u);
  EXPECT_EQ(kSorted.IndexOf(""), std::nullopt);
  EXPECT_EQ(kSorted.IndexOf("aaa"), std::nullopt);
  EXPECT_EQ(kSorted.IndexOf("cow"), std::nullopt);
  EXPECT_EQ(kSorted.IndexOf("zzz"), std::nullopt);

  static constexpr std::string_view kRawDups[] = {"ant", "bat", "bat", "bat",
                                                  "cat"};
  static constexpr auto kDups = MakeStringTable<kRawDups>();
  static_assert(kDups.IndexOf("bat") == 1);
  EXPECT_EQ(kDups.IndexOf("bat"), 1u);
  EXPECT_EQ(kDups.IndexOf("bad"), std::nullopt);

  static constexpr StringTable<char, 6, 2, true> kExplicit("antbat", {0, 3, 6});
  EXPECT_EQ(kExplicit.IndexOf("bat"), 1u);
  EXPECT_EQ(kExplicit.IndexOf("cat"), std::nullopt);

  static constexpr std::u16string_view kRawWide[] = {u"DE", u"JP", u"US"};
  static constexpr auto kWide = MakeStringTable<kRawWide>();
  static_assert(kWide.IndexOf(u"JP") == 1);
  EXPECT_EQ(kWide.IndexOf(u"DE"), 0u);
  EXPECT_EQ(kWide.IndexOf(u"US"), 2u);
  EXPECT_EQ(kWide.IndexOf(u"FR"), std::nullopt);
}

TEST(StringTableTestDeathTest, OutOfBoundsAndMismatchedIterators) {
  static constexpr StringTable<char, 8, 2> kNames("AliceBob", {0, 5, 8});
  static constexpr StringTable<char, 8, 2> kOther("CatDoggy", {0, 3, 8});
  using Iter = decltype(kNames)::Iterator;

  EXPECT_CHECK_DEATH({ [[maybe_unused]] auto v = kNames[2]; });
  EXPECT_CHECK_DEATH({ [[maybe_unused]] auto v = *kNames.end(); });
  EXPECT_CHECK_DEATH({
    Iter it = kNames.end();
    ++it;
  });
  EXPECT_CHECK_DEATH(
      { [[maybe_unused]] bool b = kNames.begin() == kOther.begin(); });
}

}  // namespace
}  // namespace base
