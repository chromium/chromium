// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef ASH_TEST_PIXEL_ASH_PIXEL_TEST_BASE_H_
#define ASH_TEST_PIXEL_ASH_PIXEL_TEST_BASE_H_

#include <optional>
#include <tuple>
#include <type_traits>

#include "ash/test/ash_test_base.h"
#include "ash/test/pixel/ash_pixel_test_init_params.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace ash {

// Convenience base template for parameterized Ash pixel tests that wrap a
// `Base` fixture (deriving from `AshTestBase`) together with
// `testing::WithParamInterface`.
//
// - When `ExtraParam` is `void` (default), the GTest parameter type is
//   `pixel_test::InitParams` (use with `INSTANTIATE_ASH_PIXEL_TEST_SUITE_P`).
// - When `ExtraParam` is non-void, the GTest parameter type is
//   `std::tuple<pixel_test::InitParams, ExtraParam>` (use with
//   `INSTANTIATE_ASH_PIXEL_TEST_SUITE_WITH_PARAMS_P` and
//   `pixel_test::CombineVariants`). For suites with multiple feature-specific
//   axes, bundle them in a named `struct` (built with
//   `pixel_test::ParamBuilder<T>`) for type safety instead of positional
//   tuples.
//
// Automatically implements `CreatePixelTestInitParams()` and exposes static
// accessors (safe to call from constructor initializer lists, matching GTest's
// `GetParam()`):
//   - `GetPixelTestInitParams()`
//   - `GetExtraParam()` (when `ExtraParam` is non-void)
//
// Example (custom base with extra param):
//   using MyShelfPixelTest =
//       AshPixelTestBaseT<ShelfTestBase, /*use_guest_mode=*/bool>;
template <typename Base, typename ExtraParam = void>
class AshPixelTestBaseT : public Base,
                          public testing::WithParamInterface<
                              std::tuple<pixel_test::InitParams, ExtraParam>> {
  static_assert(std::is_base_of_v<AshTestBase, Base>,
                "Base must derive from AshTestBase");

  using ParamInterface = testing::WithParamInterface<
      std::tuple<pixel_test::InitParams, ExtraParam>>;

 public:
  using Base::Base;
  ~AshPixelTestBaseT() override = default;

  // AshTestBase:
  std::optional<pixel_test::InitParams> CreatePixelTestInitParams()
      const override {
    return GetPixelTestInitParams();
  }

  static const pixel_test::InitParams& GetPixelTestInitParams() {
    return std::get<0>(ParamInterface::GetParam());
  }

  static const ExtraParam& GetExtraParam() {
    return std::get<1>(ParamInterface::GetParam());
  }
};

// Specialization for suites parameterized solely by `pixel_test::InitParams`.
template <typename Base>
class AshPixelTestBaseT<Base, void>
    : public Base, public testing::WithParamInterface<pixel_test::InitParams> {
  static_assert(std::is_base_of_v<AshTestBase, Base>,
                "Base must derive from AshTestBase");

  using ParamInterface = testing::WithParamInterface<pixel_test::InitParams>;

 public:
  using Base::Base;
  ~AshPixelTestBaseT() override = default;

  // AshTestBase:
  std::optional<pixel_test::InitParams> CreatePixelTestInitParams()
      const override {
    return GetPixelTestInitParams();
  }

  static const pixel_test::InitParams& GetPixelTestInitParams() {
    return ParamInterface::GetParam();
  }
};

// Convenience base for Ash pixel tests parameterized solely by
// `pixel_test::InitParams`.
//
// Example:
//   using MyFeaturePixelTest = AshPixelTestBase;
//
//   INSTANTIATE_ASH_PIXEL_TEST_SUITE_P(MyFeaturePixelTest,
//                                      pixel_test::DefaultUiVariants());
using AshPixelTestBase = AshPixelTestBaseT<AshTestBase>;

// Convenience base for Ash pixel tests parameterized by
// `std::tuple<pixel_test::InitParams, ExtraParam>`. Defined as a class
// template (rather than an alias template) so subclasses can refer to the
// injected-class-name `AshPixelTestWithParamsBase::SetUp()` without repeating
// template arguments.
//
// Example:
//   struct MyParams {
//     bool has_icon = false;
//     bool has_button = false;
//   };
//   using MyFeaturePixelTest = AshPixelTestWithParamsBase<MyParams>;
template <typename ExtraParam>
class AshPixelTestWithParamsBase
    : public AshPixelTestBaseT<AshTestBase, ExtraParam> {
  static_assert(!std::is_void_v<ExtraParam>,
                "Use AshPixelTestBase when there is no extra parameter");

 public:
  using AshPixelTestBaseT<AshTestBase, ExtraParam>::AshPixelTestBaseT;
};

}  // namespace ash

#endif  // ASH_TEST_PIXEL_ASH_PIXEL_TEST_BASE_H_
