// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/platform/geometry/math_functions.h"

#include <limits>

#include "testing/gtest/include/gtest/gtest.h"

namespace blink {

namespace {

TEST(MathFunctionsTest, CalcMixNormalizesWeights) {
  constexpr double omitted[] = {2, -1, 4, -1};
  EXPECT_DOUBLE_EQ(3, EvaluateCalcMix<double>(omitted));
  constexpr double remainder[] = {10, 50, 20, -1, 40, -1};
  EXPECT_DOUBLE_EQ(20, EvaluateCalcMix<double>(remainder));
  constexpr double overfull[] = {4, 75, 8, 75, 10, -1};
  EXPECT_DOUBLE_EQ(6, EvaluateCalcMix<double>(overfull));
  constexpr double underfull[] = {10, 25, 20, 0};
  EXPECT_DOUBLE_EQ(2.5, EvaluateCalcMix<double>(underfull));
}

TEST(MathFunctionsTest, CalcMixPreservesNonFiniteArithmeticAndSignedZero) {
  constexpr double infinity = std::numeric_limits<double>::infinity();
  constexpr double zero_weight[] = {infinity, 0, 1, 100};
  EXPECT_TRUE(std::isnan(EvaluateCalcMix<double>(zero_weight)));
  constexpr double nan_weight[] = {1, std::numeric_limits<double>::quiet_NaN()};
  EXPECT_TRUE(std::isnan(EvaluateCalcMix<double>(nan_weight)));
  constexpr double negative_zero[] = {-0.0, 50, -0.0, 50};
  EXPECT_TRUE(std::signbit(EvaluateCalcMix<double>(negative_zero)));
}

enum class TestOperatorType {
  kRoundNearest,
  kRoundUp,
  kRoundDown,
  kRoundToZero,
  kMod,
  kRem,
};

TEST(MathFunctionsTest, EvaluateSteppedValueFunction_SmallB) {
  struct {
    double a;
    double b;
    double expected;
  } tests[] = {
      {42.0, std::numeric_limits<double>::min(), 42.0},
      {42.0, std::numeric_limits<double>::denorm_min(), 42.0},
      {42.0, std::numeric_limits<double>::epsilon(), 42.0},

      {std::numeric_limits<double>::min(), std::numeric_limits<double>::min(),
       std::numeric_limits<double>::min()},
      {std::numeric_limits<double>::min(),
       std::numeric_limits<double>::denorm_min(),
       std::numeric_limits<double>::min()},
      {std::numeric_limits<double>::min(),
       std::numeric_limits<double>::epsilon(), 0.0},

      {std::numeric_limits<double>::denorm_min(),
       std::numeric_limits<double>::min(), 0.0},
      {std::numeric_limits<double>::denorm_min(),
       std::numeric_limits<double>::denorm_min(),
       std::numeric_limits<double>::denorm_min()},
      {std::numeric_limits<double>::denorm_min(),
       std::numeric_limits<double>::epsilon(), 0.0},

      {-42.0, std::numeric_limits<double>::min(), -42.0},
      {-42.0, std::numeric_limits<double>::denorm_min(), -42.0},
      {-42.0, std::numeric_limits<double>::epsilon(), -42.0},

      {-std::numeric_limits<double>::min(), std::numeric_limits<double>::min(),
       -std::numeric_limits<double>::min()},
      {-std::numeric_limits<double>::min(),
       std::numeric_limits<double>::denorm_min(),
       -std::numeric_limits<double>::min()},
      {-std::numeric_limits<double>::min(),
       std::numeric_limits<double>::epsilon(), -0.0},

      {-std::numeric_limits<double>::denorm_min(),
       std::numeric_limits<double>::min(), -0.0},
      {-std::numeric_limits<double>::denorm_min(),
       std::numeric_limits<double>::denorm_min(),
       -std::numeric_limits<double>::denorm_min()},
      {-std::numeric_limits<double>::denorm_min(),
       std::numeric_limits<double>::epsilon(), -0.0},
  };
  for (const auto& test : tests) {
    EXPECT_EQ(EvaluateSteppedValueFunction(TestOperatorType::kRoundNearest,
                                           test.a, test.b),
              test.expected)
        << "a=" << test.a << " b=" << test.b;
  }
}

}  // namespace

}  // namespace blink
