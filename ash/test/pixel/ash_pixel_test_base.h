// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef ASH_TEST_PIXEL_ASH_PIXEL_TEST_BASE_H_
#define ASH_TEST_PIXEL_ASH_PIXEL_TEST_BASE_H_

#include <concepts>
#include <cstddef>
#include <optional>
#include <tuple>
#include <type_traits>
#include <utility>

#include "ash/test/ash_test_base.h"
#include "ash/test/pixel/ash_pixel_test_init_params.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace ash {

// Convenience base template for parameterized Ash pixel tests that wrap a
// `Base` fixture (deriving from `AshTestBase`) together with
// `testing::WithParamInterface`.
//
// - When `ExtraArgs...` is empty, the GTest parameter type is
//   `pixel_test::InitParams` (use with `INSTANTIATE_ASH_PIXEL_TEST_SUITE_P`).
// - When `ExtraArgs...` is non-empty, the GTest parameter type is
//   `std::tuple<pixel_test::InitParams, ExtraArgs...>` (use with
//   `INSTANTIATE_ASH_PIXEL_TEST_SUITE_WITH_PARAMS_P` and
//   `pixel_test::CombineVariants`).
//
// Automatically implements `CreatePixelTestInitParams()` and exposes static
// accessors (safe to call from constructor initializer lists, matching GTest's
// `GetParam()`):
//   - `GetPixelTestInitParams()`
//   - `GetExtraParam()` (when `sizeof...(ExtraArgs) == 1`)
//   - `GetExtraParam<kIndex>()` (0-indexed into `ExtraArgs`, hiding
//     `InitParams`)
//   - `GetExtraParam<T>()` (when `T` is unique among `ExtraArgs`)
//   - `GetExtraParams()` (returns `std::tuple<const ExtraArgs&...>` for
//     structured bindings)
//
// Example (custom base with extra param):
//   class MyShelfPixelTest : public AshPixelTestBaseT<ShelfTestBase, bool> {
//    public:
//     bool UseGuestMode() const { return GetExtraParam(); }
//   };
template <typename Base, typename... ExtraArgs>
class AshPixelTestBaseT
    : public Base,
      public testing::WithParamInterface<std::conditional_t<
          sizeof...(ExtraArgs) == 0,
          pixel_test::InitParams,
          std::tuple<pixel_test::InitParams, ExtraArgs...>>> {
  static_assert(std::is_base_of_v<AshTestBase, Base>,
                "Base must derive from AshTestBase");

  using ParamInterface = testing::WithParamInterface<
      std::conditional_t<sizeof...(ExtraArgs) == 0,
                         pixel_test::InitParams,
                         std::tuple<pixel_test::InitParams, ExtraArgs...>>>;

 public:
  using Base::Base;
  ~AshPixelTestBaseT() override = default;

  // AshTestBase:
  std::optional<pixel_test::InitParams> CreatePixelTestInitParams()
      const override {
    return GetPixelTestInitParams();
  }

  static const pixel_test::InitParams& GetPixelTestInitParams() {
    if constexpr (sizeof...(ExtraArgs) == 0) {
      return ParamInterface::GetParam();
    } else {
      return std::get<0>(ParamInterface::GetParam());
    }
  }

  // Returns the sole extra parameter when `sizeof...(ExtraArgs) == 1`.
  static const auto& GetExtraParam()
    requires(sizeof...(ExtraArgs) == 1)
  {
    return std::get<1>(ParamInterface::GetParam());
  }

  // Returns the `kIndex`-th extra parameter (0-indexed, excluding the leading
  // `pixel_test::InitParams`).
  template <size_t kIndex>
  static const auto& GetExtraParam()
    requires(sizeof...(ExtraArgs) > 0 && kIndex < sizeof...(ExtraArgs))
  {
    return std::get<kIndex + 1>(ParamInterface::GetParam());
  }

  // Returns the extra parameter of type `T` (requires `T` to be unique among
  // `ExtraArgs`).
  template <typename T>
  static const T& GetExtraParam()
    requires(sizeof...(ExtraArgs) > 0 &&
             !std::same_as<std::remove_cvref_t<T>, pixel_test::InitParams>)
  {
    return std::get<T>(ParamInterface::GetParam());
  }

  // Returns a tuple of const references to all extra parameters (excluding the
  // leading `pixel_test::InitParams`), convenient for structured bindings:
  //   const auto [first, second] = GetExtraParams();
  static std::tuple<const ExtraArgs&...> GetExtraParams()
    requires(sizeof...(ExtraArgs) > 0)
  {
    return []<size_t... kIndices>(std::index_sequence<kIndices...>) {
      const auto& param = ParamInterface::GetParam();
      return std::tie(std::get<kIndices + 1>(param)...);
    }(std::index_sequence_for<ExtraArgs...>{});
  }
};

// Convenience base for Ash pixel tests parameterized solely by
// `pixel_test::InitParams`.
//
// Example:
//   class MyFeaturePixelTest : public AshPixelTestBase {};
//
//   INSTANTIATE_ASH_PIXEL_TEST_SUITE_P(MyFeaturePixelTest,
//                                      pixel_test::DefaultUiVariants());
using AshPixelTestBase = AshPixelTestBaseT<AshTestBase>;

// Convenience base for Ash pixel tests parameterized by
// `std::tuple<pixel_test::InitParams, ExtraArgs...>`. Defined as a class
// template (rather than an alias template) so subclasses can refer to the
// injected-class-name `AshPixelTestWithParamsBase::SetUp()` without repeating
// template arguments.
//
// Example:
//   class MyFeaturePixelTest : public AshPixelTestWithParamsBase<bool> {
//    public:
//     bool IsEnabled() const { return GetExtraParam(); }
//   };
template <typename... ExtraArgs>
class AshPixelTestWithParamsBase
    : public AshPixelTestBaseT<AshTestBase, ExtraArgs...> {
 public:
  using AshPixelTestBaseT<AshTestBase, ExtraArgs...>::AshPixelTestBaseT;
};

}  // namespace ash

#endif  // ASH_TEST_PIXEL_ASH_PIXEL_TEST_BASE_H_
