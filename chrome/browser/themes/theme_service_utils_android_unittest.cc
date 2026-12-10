// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/themes/theme_service_utils_android.h"

#include <optional>
#include <utility>

#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/base/mojom/themes.mojom-shared.h"

namespace {

using ui::mojom::BrowserColorVariant;

struct AndroidPreset {
  int android_chrome_color_id;
  SkColor seed_color;
  BrowserColorVariant variant;
};

// The Customize Chrome presets that are also Android Chrome colors.
constexpr AndroidPreset kAndroidPresets[] = {
    // Blue
    {1, SkColorSetRGB(140, 171, 228), BrowserColorVariant::kTonalSpot},
    // Aqua
    {2, SkColorSetRGB(38, 166, 154), BrowserColorVariant::kTonalSpot},
    // Green
    {3, SkColorSetRGB(0, 255, 0), BrowserColorVariant::kTonalSpot},
    // Viridian
    {4, SkColorSetRGB(135, 186, 129), BrowserColorVariant::kNeutral},
    // Citron
    {5, SkColorSetRGB(250, 223, 115), BrowserColorVariant::kTonalSpot},
    // Orange
    {6, SkColorSetRGB(255, 128, 0), BrowserColorVariant::kTonalSpot},
    // Rose
    {7, SkColorSetRGB(243, 178, 190), BrowserColorVariant::kTonalSpot},
    // Fuchsia
    {8, SkColorSetRGB(255, 0, 255), BrowserColorVariant::kTonalSpot},
    // Violet
    {9, SkColorSetRGB(229, 213, 252), BrowserColorVariant::kTonalSpot},
};

TEST(ThemeServiceUtilsAndroidTest, IsValidAndroidChromeColorId) {
  EXPECT_FALSE(IsValidAndroidChromeColorId(-1));
  EXPECT_FALSE(IsValidAndroidChromeColorId(0));
  for (const AndroidPreset& preset : kAndroidPresets) {
    EXPECT_TRUE(IsValidAndroidChromeColorId(preset.android_chrome_color_id));
  }
  EXPECT_FALSE(IsValidAndroidChromeColorId(10));
}

TEST(ThemeServiceUtilsAndroidTest,
     GetAndroidChromeColorIdForSeed_AndroidPreset) {
  for (const AndroidPreset& preset : kAndroidPresets) {
    EXPECT_EQ(GetAndroidChromeColorIdForSeed(preset.seed_color, preset.variant),
              preset.android_chrome_color_id);
  }
}

TEST(ThemeServiceUtilsAndroidTest,
     GetAndroidChromeColorIdForSeed_NotAnAndroidPreset) {
  const SkColor blue_seed = kAndroidPresets[0].seed_color;

  // Customize Chrome's "Cool grey" has the seed of Blue with another variant.
  EXPECT_EQ(
      GetAndroidChromeColorIdForSeed(blue_seed, BrowserColorVariant::kNeutral),
      std::nullopt);
  // iOS's Rose preset (and desktop's Pink) uses Neutral instead of TonalSpot.
  EXPECT_EQ(GetAndroidChromeColorIdForSeed(kAndroidPresets[6].seed_color,
                                           BrowserColorVariant::kNeutral),
            std::nullopt);
  // The alpha channel is compared too.
  EXPECT_EQ(GetAndroidChromeColorIdForSeed(SkColorSetA(blue_seed, 0),
                                           BrowserColorVariant::kTonalSpot),
            std::nullopt);
  // A color that isn't a preset.
  EXPECT_EQ(GetAndroidChromeColorIdForSeed(SK_ColorRED,
                                           BrowserColorVariant::kTonalSpot),
            std::nullopt);
}

TEST(ThemeServiceUtilsAndroidTest, GetSeedForAndroidChromeColorId_ChromeColor) {
  for (const AndroidPreset& preset : kAndroidPresets) {
    EXPECT_EQ(GetSeedForAndroidChromeColorId(preset.android_chrome_color_id),
              std::pair(preset.seed_color, preset.variant));
  }
}

TEST(ThemeServiceUtilsAndroidTest,
     GetSeedForAndroidChromeColorId_NotAChromeColor) {
  EXPECT_EQ(GetSeedForAndroidChromeColorId(-1), std::nullopt);
  EXPECT_EQ(GetSeedForAndroidChromeColorId(0), std::nullopt);
  EXPECT_EQ(GetSeedForAndroidChromeColorId(10), std::nullopt);
}

}  // namespace
