// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef ASH_TEST_PIXEL_ASH_PIXEL_TEST_INIT_PARAMS_H_
#define ASH_TEST_PIXEL_ASH_PIXEL_TEST_INIT_PARAMS_H_

#include <iosfwd>
#include <optional>
#include <string>

#include "ash/public/cpp/shelf_types.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace ash::pixel_test {

// Lists the wallpaper types supported during the pixel test setup.
enum class WallpaperInitType {
  // Initializes a regular wallpaper.
  kRegular,

  // Initializes a policy wallpaper.
  kPolicy
};

// Lists the color modes supported during the pixel test setup.
enum class ColorMode {
  kDark,
  kLight,
};

// The params that control the pixel test setup. This is an aggregate so
// designated initializers can be used, e.g.:
//   {.color_mode = ColorMode::kLight, .system_blur_enabled = false}
//
// Unset optional fields retain Ash pixel-test defaults: Dark mode, system blur
// enabled, LTR layout, clamshell mode, default 800x600@1x display, and bottom
// shelf alignment.
struct InitParams {
  WallpaperInitType wallpaper_init_type = WallpaperInitType::kRegular;

  // Color mode (dark or light). Defaults to `ColorMode::kDark` when unset.
  std::optional<ColorMode> color_mode;

  // Whether system background blur is enabled. Defaults to true when unset.
  std::optional<bool> system_blur_enabled;

  // If true, the system UI layout follows right-to-left order. Defaults to
  // false (LTR) when unset.
  std::optional<bool> under_rtl;

  // Whether tablet mode is enabled. Defaults to false (clamshell) when unset.
  std::optional<bool> tablet_mode_enabled;

  // Raw display spec string passed to `DisplayManagerTestApi::UpdateDisplay()`
  // (e.g. "1200x800*2" or "800x600*1,800x600*2"). Uses the default display when
  // unset.
  std::optional<std::string> display_spec;

  // Shelf alignment applied to all root windows. Must be unset or `kBottom`
  // when `tablet_mode_enabled` is true.
  std::optional<ShelfAlignment> shelf_alignment;

  friend bool operator==(const InitParams&, const InitParams&) = default;
};

// Returns true if `params` describes a valid combination of settings.
bool IsValidInitParams(const InitParams& params);

// Formats `params` into a canonical, GTest-safe (`[a-zA-Z0-9_]+`) parameter
// name in deterministic axis order:
//   Dark|Light -> Blur|NoBlur -> RTL|LTR -> Tablet|Clamshell ->
//   sanitized display_spec -> ShelfAlignment -> PolicyWallpaper.
//
// Unset optional fields emit no token so adding selective slices later never
// renames existing baselines. Returns "Default" when all fields are default.
std::string ToParamName(const InitParams& params);

// GTest parameter name generator for `INSTANTIATE_TEST_SUITE_P` suites
// parameterized by `pixel_test::InitParams`.
struct ParamNameGenerator {
  std::string operator()(const testing::TestParamInfo<InitParams>& info) const;
};

// GTest printer for readable failure diagnostics.
void PrintTo(const InitParams& params, std::ostream* os);

}  // namespace ash::pixel_test

#endif  // ASH_TEST_PIXEL_ASH_PIXEL_TEST_INIT_PARAMS_H_
