// Copyright 2025 The Abseil Authors
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//     https://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.

#include "absl/strings/resize_and_overwrite.h"

#include <algorithm>
#include <cstddef>
#include <string>

#include "gtest/gtest.h"
#include "absl/base/config.h"
#include "absl/base/dynamic_annotations.h"
#include "absl/base/macros.h"
#include "absl/log/absl_check.h"

namespace {

struct ResizeAndOverwriteParam {
  size_t initial_size;
  size_t requested_capacity;
  size_t final_size;
};

using StringResizeAndOverwriteTest =
    ::testing::TestWithParam<ResizeAndOverwriteParam>;

TEST_P(StringResizeAndOverwriteTest, StringResizeAndOverwrite) {
  const auto& param = GetParam();
  std::string s(param.initial_size, 'a');
  absl::StringResizeAndOverwrite(
      s, param.requested_capacity, [&](char* p, size_t n) {
        ABSL_CHECK_EQ(n, param.requested_capacity);
        if (param.final_size >= param.initial_size) {
          // Append case.
          std::fill(p + param.initial_size, p + param.final_size, 'b');
        } else if (param.final_size > 0) {
          // Truncate case.
          p[param.final_size - 1] = 'b';
        }
        p[param.final_size] = '\0';
        return param.final_size;
      });

  std::string expected;
  if (param.final_size >= param.initial_size) {
    // Append case.
    expected = std::string(param.initial_size, 'a') +
               std::string(param.final_size - param.initial_size, 'b');
  } else if (param.final_size > 0) {
    // Truncate case.
    expected = std::string(param.final_size - 1, 'a') + std::string("b");
  }

  EXPECT_EQ(s, expected);
  EXPECT_EQ(s.c_str()[param.final_size], '\0');
}

TEST_P(StringResizeAndOverwriteTest, StringResizeAndOverwriteFallback) {
  const auto& param = GetParam();
  std::string s(param.initial_size, 'a');
  absl::strings_internal::StringResizeAndOverwriteFallback(
      s, param.requested_capacity, [&](char* p, size_t n) {
        ABSL_CHECK_EQ(n, param.requested_capacity);
        if (param.final_size >= param.initial_size) {
          // Append case.
          std::fill(p + param.initial_size, p + param.final_size, 'b');
        } else if (param.final_size > 0) {
          // Truncate case.
          p[param.final_size - 1] = 'b';
        }
        p[param.final_size] = '\0';
        return param.final_size;
      });

  std::string expected;
  if (param.final_size >= param.initial_size) {
    // Append case.
    expected = std::string(param.initial_size, 'a') +
               std::string(param.final_size - param.initial_size, 'b');
  } else if (param.final_size > 0) {
    // Truncate case.
    expected = std::string(param.final_size - 1, 'a') + std::string("b");
  }

  EXPECT_EQ(s, expected);
  EXPECT_EQ(s.c_str()[param.final_size], '\0');
}

#ifdef ABSL_HAVE_MEMORY_SANITIZER
constexpr bool kMSan = true;
#else
constexpr bool kMSan = false;
#endif

TEST_P(StringResizeAndOverwriteTest, Initialized) {
  if (!kMSan) {
    GTEST_SKIP() << "Skipping test without MSan.";
  }

  const auto& param = GetParam();
  std::string s(param.initial_size, 'a');

  auto op = [&]() {
    absl::StringResizeAndOverwrite(s, param.requested_capacity,
                                   [&](char*, size_t) {
                                     // Fail to initialize the buffer in full.
                                     return param.final_size;
                                   });
  };

  if (param.initial_size < param.final_size) {
    EXPECT_DEATH_IF_SUPPORTED(op(),
                              "MemorySanitizer: use-of-uninitialized-value");
  } else {
    // The string is fully initialized from the initial constructor.
    op();
    EXPECT_EQ(s, std::string(param.final_size, 'a'));
    EXPECT_EQ(s[param.final_size], '\0');
  }
}

// clang-format off
INSTANTIATE_TEST_SUITE_P(StringResizeAndOverwriteTestSuite,
                         StringResizeAndOverwriteTest,
                         ::testing::ValuesIn<ResizeAndOverwriteParam>({
                             // Append cases.
                             {0,  10,  0},
                             {0,  10,  1},
                             {0,  10,  5},
                             {10, 10, 10},
                             {10, 15, 11},
                             {10, 15, 15},
                             {10, 20, 10},
                             {10, 20, 15},
                             {10, 40, 11},
                             {10, 40, 40},
                             {10, 50, 40},
                             {30, 35, 31},
                             {30, 35, 35},
                             {30, 45, 35},
                             {10, 30, 15},
                             // Truncate cases.
                             {15, 15, 10},
                             {40, 40, 35},
                             {40, 30, 10},
                             {10, 15, 0},
                         }));
// clang-format on

// Regression test for linear MSan verification on repeated small appends;
// pre-reserving avoids O(n^2) reallocations from precise growth.
TEST(StringResizeAndOverwriteTest, RepeatedSmallAppends) {
  constexpr size_t kNumAppends = 20000;
  std::string s;
  s.reserve(kNumAppends);
  for (size_t i = 0; i < kNumAppends; ++i) {
    absl::StringResizeAndOverwrite(s, i + 1, [i](char* p, size_t n) {
      p[i] = static_cast<char>('a' + (i % 26));
      return n;
    });
  }
  EXPECT_EQ(s.size(), kNumAppends);
  EXPECT_EQ(s.front(), 'a');
  EXPECT_EQ(s.back(), static_cast<char>('a' + ((kNumAppends - 1) % 26)));
}

TEST(StringResizeAndOverwriteCallbackTest, RvalueRefArguments) {
  // Use a functor struct rather than a captureless lambda to avoid an MSVC
  // /std:c++20 (/Zc:lambda) bug with rvalue-reference lambda parameters.
  struct Callback {
    size_t operator()(char*&& p, size_t&& n) const {
      EXPECT_EQ(n, 5);
      std::fill(p, p + 3, 'a');
      return size_t{3};
    }
  };
  std::string s;
  absl::StringResizeAndOverwrite(s, 5, Callback{});
  EXPECT_EQ(s, "aaa");
}

bool IsHardened() {
  bool hardened = false;
  ABSL_HARDENING_ASSERT([&hardened]() {
    hardened = true;
    return true;
  }());
  return hardened;
}

void ExpectReusedCapacityUninitializedLastByteDies(size_t grown_size,
                                                   size_t initial_size,
                                                   size_t requested_size,
                                                   size_t final_size) {
  std::string s(grown_size, 'a');
  s.resize(initial_size);
  ASSERT_GE(s.capacity(), requested_size);
  EXPECT_DEATH_IF_SUPPORTED(absl::StringResizeAndOverwrite(
                                s, requested_size,
                                [initial_size, final_size](char* p, size_t) {
                                  // Initialize `[initial_size, final_size - 1)`
                                  // and leave only `p[final_size - 1]`
                                  // unwritten to verify that the entire newly
                                  // grown range is poisoned and checked.
                                  std::fill(p + initial_size,
                                            p + final_size - 1, 'b');
                                  return final_size;
                                }),
                            "MemorySanitizer: use-of-uninitialized-value");
}

TEST(StringResizeAndOverwriteDeathTest,
     ReusedSsoCapacityUninitializedLastByte) {
  if (!kMSan) {
    GTEST_SKIP() << "Skipping test without MSan.";
  }
  ExpectReusedCapacityUninitializedLastByteDies(
      /*grown_size=*/10, /*initial_size=*/5, /*requested_size=*/10,
      /*final_size=*/10);
}

TEST(StringResizeAndOverwriteDeathTest,
     ReusedHeapCapacityUninitializedLastByte) {
  if (!kMSan) {
    GTEST_SKIP() << "Skipping test without MSan.";
  }
  ExpectReusedCapacityUninitializedLastByteDies(
      /*grown_size=*/64, /*initial_size=*/10, /*requested_size=*/50,
      /*final_size=*/50);
}

TEST(StringResizeAndOverwriteDeathTest,
     ReusedHeapCapacityShorterReturnUninitializedLastByte) {
  if (!kMSan) {
    GTEST_SKIP() << "Skipping test without MSan.";
  }
  ExpectReusedCapacityUninitializedLastByteDies(
      /*grown_size=*/64, /*initial_size=*/10, /*requested_size=*/50,
      /*final_size=*/30);
}

TEST(StringResizeAndOverwriteDeathTest, OutOfBoundsReturn) {
  if (!IsHardened()) {
    GTEST_SKIP() << "Skipping test without hardening.";
  }
  std::string s;
  EXPECT_DEATH_IF_SUPPORTED(
      absl::StringResizeAndOverwrite(s, 5, [](char*, size_t) { return -1; }),
      "");
  EXPECT_DEATH_IF_SUPPORTED(absl::StringResizeAndOverwrite(
                                s, 5, [](char*, size_t) { return size_t{6}; }),
                            "");
}

}  // namespace
