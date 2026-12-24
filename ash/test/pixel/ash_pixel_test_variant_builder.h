// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef ASH_TEST_PIXEL_ASH_PIXEL_TEST_VARIANT_BUILDER_H_
#define ASH_TEST_PIXEL_ASH_PIXEL_TEST_VARIANT_BUILDER_H_

#include <initializer_list>
#include <string_view>
#include <utility>
#include <vector>

#include "ash/public/cpp/shelf_types.h"
#include "ash/test/pixel/ash_pixel_test_init_params.h"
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

// Combines `variants` with one or more GTest parameter generators for suites
// parameterized by `std::tuple<InitParams, ExtraArgs...>`.
template <typename... Generators>
auto CombineVariants(std::vector<InitParams> variants,
                     Generators&&... extra_generators) {
  return ::testing::Combine(::testing::ValuesIn(std::move(variants)),
                            std::forward<Generators>(extra_generators)...);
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
// `std::tuple<ash::pixel_test::InitParams, ExtraArgs...>`, using `All` as the
// instantiation prefix and `ash::pixel_test::ParamNameGenerator(...)` to
// prepend `ToParamName(init_params)` to the name returned for the extra args.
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
