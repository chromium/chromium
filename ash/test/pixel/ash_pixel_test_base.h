// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef ASH_TEST_PIXEL_ASH_PIXEL_TEST_BASE_H_
#define ASH_TEST_PIXEL_ASH_PIXEL_TEST_BASE_H_

#include <optional>

#include "ash/test/ash_test_base.h"
#include "ash/test/pixel/ash_pixel_test_init_params.h"
#include "base/test/task_environment.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace ash {

// Convenience base class for Ash pixel tests parameterized solely by
// `pixel_test::InitParams`. Eliminates boilerplate for
// `CreatePixelTestInitParams()` and `testing::WithParamInterface`.
//
// Example:
//   class MyFeaturePixelTest : public AshPixelTestBase {};
//
//   INSTANTIATE_TEST_SUITE_P(
//       All,
//       MyFeaturePixelTest,
//       testing::ValuesIn(pixel_test::DefaultUiVariants()),
//       pixel_test::ParamNameGenerator());
class AshPixelTestBase
    : public AshTestBase,
      public testing::WithParamInterface<pixel_test::InitParams> {
 public:
  AshPixelTestBase();
  explicit AshPixelTestBase(
      base::test::TaskEnvironment::TimeSource time_source);
  AshPixelTestBase(const AshPixelTestBase&) = delete;
  AshPixelTestBase& operator=(const AshPixelTestBase&) = delete;
  ~AshPixelTestBase() override;

  // AshTestBase:
  std::optional<pixel_test::InitParams> CreatePixelTestInitParams()
      const override;
};

}  // namespace ash

#endif  // ASH_TEST_PIXEL_ASH_PIXEL_TEST_BASE_H_
