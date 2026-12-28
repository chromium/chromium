// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef ASH_TEST_PIXEL_ASH_PIXEL_TEST_VARIANT_BUILDER_H_
#define ASH_TEST_PIXEL_ASH_PIXEL_TEST_VARIANT_BUILDER_H_

#include <initializer_list>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include "ash/public/cpp/shelf_types.h"
#include "ash/test/pixel/ash_pixel_test_init_params.h"
#include "base/check.h"
#include "base/containers/span.h"
#include "base/location.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace ash::pixel_test {

// Builds deduplicated lists of `InitParams` for parameterized Ash pixel tests,
// supporting both Cartesian axis expansion and selective (non-Cartesian)
// variant slices.
//
// Example (selective matrix: 4 base variants + 2 targeted slices = 6 runs):
//   pixel_test::VariantBuilder::DefaultUiVariants()
//       .AddVariant({.color_mode = ColorMode::kDark,
//                    .system_blur_enabled = true,
//                    .under_rtl = true})
//       .AddVariant({.color_mode = ColorMode::kDark,
//                    .system_blur_enabled = true,
//                    .display_spec = "800x600*2"})
//       .Build();
class VariantBuilder {
 public:
  VariantBuilder();
  VariantBuilder(const VariantBuilder&);
  VariantBuilder& operator=(const VariantBuilder&);
  VariantBuilder(VariantBuilder&&) noexcept;
  VariantBuilder& operator=(VariantBuilder&&) noexcept;
  ~VariantBuilder();

  // Returns a builder seeded with the 4-variant baseline matrix:
  // {Dark, Light} x {Blur, NoBlur}.
  static VariantBuilder DefaultUiVariants();

  // Cartesian axis expanders: each expands all currently accumulated variants
  // across the provided axis values (seeding with a default `InitParams{}` if
  // empty). Incompatible cross-axis combinations (such as tablet mode with
  // left/right shelf alignment) are skipped; CHECK-fails if an expansion
  // produces no valid variants.
  VariantBuilder& WithColorModes(std::initializer_list<ColorMode> modes = {
                                     ColorMode::kDark, ColorMode::kLight});
  VariantBuilder& WithSystemBlur(std::initializer_list<bool> values = {true,
                                                                       false});
  VariantBuilder& WithRtl(std::initializer_list<bool> values = {false, true});
  VariantBuilder& WithTabletMode(std::initializer_list<bool> values = {false,
                                                                       true});
  VariantBuilder& WithDisplaySpecs(
      std::initializer_list<std::string_view> specs);
  VariantBuilder& WithShelfAlignments(
      std::initializer_list<ShelfAlignment> alignments = {
          ShelfAlignment::kBottom, ShelfAlignment::kLeft,
          ShelfAlignment::kRight});

  // Appends a single selective variant without Cartesian expansion.
  VariantBuilder& AddVariant(InitParams params);

  // Appends `variants` without Cartesian expansion.
  VariantBuilder& AddVariants(std::vector<InitParams> variants);

  // Validates every variant (`IsValidInitParams`), deduplicates identical
  // `InitParams` preserving insertion order, and verifies that all generated
  // parameter names (`ToParamName`) are unique. `location` is included in CHECK
  // diagnostics to identify the offending call site (e.g., an
  // `INSTANTIATE_TEST_SUITE_P` registration).
  std::vector<InitParams> Build(
      const base::Location& location = base::Location::Current()) const;

 private:
  std::vector<InitParams> variants_;
};

// Convenience helper returning the 4-variant baseline matrix:
// {Dark, Light} x {Blur, NoBlur}.
std::vector<InitParams> DefaultUiVariants();

// Builds Cartesian combinations of a typed parameter struct for parameterized
// Ash pixel tests without positional tuple coupling.
//
// Example:
//   struct MyParams {
//     bool has_icon = false;
//     bool has_button = false;
//   };
//
//   pixel_test::ParamBuilder<MyParams>()
//       .WithBool(&MyParams::has_icon)
//       .WithBool(&MyParams::has_button)
//       .Build();
template <typename T>
class ParamBuilder {
 public:
  // Expands every accumulated `T` across `values` for member `field` (seeding
  // with `T{}` if empty). Accepts braced lists, C-arrays, `std::vector`,
  // `std::array`, or `base::span`.
  template <typename FieldT>
  ParamBuilder& With(FieldT T::* field,
                     base::span<const std::type_identity_t<FieldT>> values) {
    CHECK(!values.empty());
    if (params_.empty()) {
      params_.push_back(T{});
    }
    std::vector<T> expanded;
    expanded.reserve(params_.size() * values.size());
    for (const T& base : params_) {
      for (const auto& value : values) {
        T copy = base;
        copy.*field = value;
        expanded.push_back(std::move(copy));
      }
    }
    params_ = std::move(expanded);
    return *this;
  }

  // Shorthand for `With(field, {false, true})`, matching `testing::Bool()`.
  ParamBuilder& WithBool(bool T::* field) { return With(field, {false, true}); }

  std::vector<T> Build() const { return params_; }

 private:
  std::vector<T> params_;
};

// Combines `variants` with a GTest parameter generator or a
// `std::vector<ExtraParam>` (e.g., from `ParamBuilder<T>::Build()`) for suites
// parameterized by `std::tuple<InitParams, ExtraParam>`.
template <typename ExtraGenerator>
auto CombineVariants(std::vector<InitParams> variants,
                     const ExtraGenerator& extra_generator) {
  return ::testing::Combine(::testing::ValuesIn(std::move(variants)),
                            extra_generator);
}

template <typename T>
auto CombineVariants(std::vector<InitParams> variants,
                     const std::vector<T>& extra_params) {
  return ::testing::Combine(::testing::ValuesIn(std::move(variants)),
                            ::testing::ValuesIn(extra_params));
}

}  // namespace ash::pixel_test

// Instantiates a parameterized Ash pixel test suite whose param type is
// `ash::pixel_test::InitParams`, using `All` as the instantiation prefix and
// `ash::pixel_test::ParamNameGenerator()` for index-free baseline naming.
//
// Example:
//   INSTANTIATE_ASH_PIXEL_TEST_SUITE_P(MyFeaturePixelTest,
//                                      pixel_test::DefaultUiVariants());
#define INSTANTIATE_ASH_PIXEL_TEST_SUITE_P(TestSuiteName, ...) \
  INSTANTIATE_TEST_SUITE_P(All, TestSuiteName,                 \
                           ::testing::ValuesIn(__VA_ARGS__),   \
                           ::ash::pixel_test::ParamNameGenerator())

// Instantiates a parameterized Ash pixel test suite whose param type is
// `std::tuple<ash::pixel_test::InitParams, ExtraParam>`, using `All` as the
// instantiation prefix and `ash::pixel_test::ParamNameGenerator(...)` to
// prepend `ToParamName(init_params)` to the name returned for the extra param.
//
// Example:
//   INSTANTIATE_ASH_PIXEL_TEST_SUITE_WITH_PARAMS_P(
//       MyFeaturePixelTest,
//       pixel_test::CombineVariants(
//           pixel_test::VariantBuilder().WithSystemBlur().Build(),
//           testing::Bool()),
//       [](bool enabled) { return enabled ? "Enabled" : "Disabled"; });
#define INSTANTIATE_ASH_PIXEL_TEST_SUITE_WITH_PARAMS_P(TestSuiteName,        \
                                                       combined_params, ...) \
  INSTANTIATE_TEST_SUITE_P(All, TestSuiteName, combined_params,              \
                           ::ash::pixel_test::ParamNameGenerator(__VA_ARGS__))

#endif  // ASH_TEST_PIXEL_ASH_PIXEL_TEST_VARIANT_BUILDER_H_
