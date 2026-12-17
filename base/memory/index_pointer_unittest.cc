// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/memory/index_pointer.h"

#include <stdint.h>

#include <array>
#include <concepts>

#include "base/test/gtest_util.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace base {
namespace {

using subtle::IndexPointer;

constexpr int kSize256[256] = {};
constexpr int kSize257[257] = {};
constexpr std::array<int, 256> kArray256 = {};
constexpr std::array<int, 257> kArray257 = {};

static_assert(std::same_as<IndexPointer<kSize256>::IndexType, uint8_t>);
static_assert(std::same_as<IndexPointer<kSize257>::IndexType, uint16_t>);
static_assert(std::same_as<IndexPointer<kArray256>::IndexType, uint8_t>);
static_assert(std::same_as<IndexPointer<kArray257>::IndexType, uint16_t>);

TEST(IndexPointerTest, AccessAndConversion) {
  static constexpr int kCArray[] = {10, 20, 30};
  constexpr IndexPointer<kCArray> kPtr0(0);
  constexpr IndexPointer<kCArray> kPtr2(2);
  static_assert(*kPtr0 == 10);
  static_assert(*kPtr2 == 30);
  EXPECT_EQ(*kPtr0, 10);
  EXPECT_EQ(static_cast<const int*>(kPtr2), &kCArray[2]);

  static constexpr std::array kStdArray = {40, 50, 60};
  constexpr IndexPointer<kStdArray> kStdPtr1(1);
  static_assert(*kStdPtr1 == 50);
  EXPECT_EQ(*kStdPtr1, 50);
  EXPECT_EQ(static_cast<const int*>(kStdPtr1), &kStdArray[1]);
}

TEST(IndexPointerTestDeathTest, OutOfBounds) {
  static constexpr int kValues[] = {1, 2};
  EXPECT_CHECK_DEATH({ [[maybe_unused]] IndexPointer<kValues> bad(2); });
}

}  // namespace
}  // namespace base
