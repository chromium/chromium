// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/themes/android/theme_utils_android.h"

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

TEST(ThemeUtilsAndroidTest, GenerateAndroidCustomThemeColors) {
  constexpr SkColor kBlueSeed = SkColorSetRGB(0x8C, 0xAB, 0xE4);
  AndroidCustomThemeColors tonal_spot = GenerateAndroidCustomThemeColors(
      kBlueSeed, BrowserColorVariant::kTonalSpot);
  // Expect Tone 67 (`#81A4E2`) rather than Tone 80 (`#AAC7FF`) for
  // `primary_dark`. Expect Tone 92 for `background_light` and Tone 6 for
  // `background_dark`.
  EXPECT_EQ(tonal_spot, (AndroidCustomThemeColors{
                            .primary_light = SkColorSetRGB(0x3A, 0x5E, 0x98),
                            .primary_dark = SkColorSetRGB(0x81, 0xA4, 0xE2),
                            .background_light = SkColorSetRGB(0xE7, 0xE8, 0xEE),
                            .background_dark = SkColorSetRGB(0x11, 0x13, 0x18),
                        }));

  // `kSystem` defaults to `kTonalSpot` with themed backgrounds.
  EXPECT_EQ(
      GenerateAndroidCustomThemeColors(kBlueSeed, BrowserColorVariant::kSystem),
      tonal_spot);

  // Other variants generate distinct palettes.
  EXPECT_NE(GenerateAndroidCustomThemeColors(kBlueSeed,
                                             BrowserColorVariant::kNeutral),
            tonal_spot);
  EXPECT_NE(GenerateAndroidCustomThemeColors(kBlueSeed,
                                             BrowserColorVariant::kVibrant),
            tonal_spot);
  EXPECT_NE(GenerateAndroidCustomThemeColors(kBlueSeed,
                                             BrowserColorVariant::kExpressive),
            tonal_spot);

  // Pure black seed color steps to (1, 1, 1) to produce a blue primary rather
  // than libmonet's pink fallback (`#904760` / `#E08AA5`).
  AndroidCustomThemeColors black_colors = GenerateAndroidCustomThemeColors(
      SK_ColorBLACK, BrowserColorVariant::kTonalSpot);
  EXPECT_EQ(black_colors,
            (AndroidCustomThemeColors{
                .primary_light = SkColorSetRGB(0x00, 0x68, 0x74),
                .primary_dark = SkColorSetRGB(0x4D, 0xB1, 0xBF),
                .background_light = SkColorSetRGB(0xE3, 0xE9, 0xEA),
                .background_dark = SkColorSetRGB(0x0E, 0x14, 0x15),
            }));
  EXPECT_EQ(black_colors,
            GenerateAndroidCustomThemeColors(SkColorSetRGB(0x01, 0x01, 0x01),
                                             BrowserColorVariant::kTonalSpot));
}

TEST(ThemeUtilsAndroidTest, GenerateAndroidGrayscaleThemeColors) {
  AndroidCustomThemeColors grayscale = GenerateAndroidGrayscaleThemeColors();
  for (SkColor color :
       {grayscale.primary_light, grayscale.primary_dark,
        grayscale.background_light, grayscale.background_dark}) {
    EXPECT_EQ(SkColorGetR(color), SkColorGetG(color));
    EXPECT_EQ(SkColorGetG(color), SkColorGetB(color));
  }
  EXPECT_LT(SkColorGetR(grayscale.background_dark),
            SkColorGetR(grayscale.primary_light));
  EXPECT_LT(SkColorGetR(grayscale.primary_light),
            SkColorGetR(grayscale.primary_dark));
  EXPECT_LT(SkColorGetR(grayscale.primary_dark),
            SkColorGetR(grayscale.background_light));
}

TEST(ThemeUtilsAndroidTest, IsValidAndroidChromeColorId) {
  EXPECT_FALSE(IsValidAndroidChromeColorId(-1));
  EXPECT_FALSE(IsValidAndroidChromeColorId(0));
  for (const AndroidPreset& preset : kAndroidPresets) {
    EXPECT_TRUE(IsValidAndroidChromeColorId(preset.android_chrome_color_id));
  }
  EXPECT_FALSE(IsValidAndroidChromeColorId(10));
}

TEST(ThemeUtilsAndroidTest, GetAndroidChromeColorIdForSeed_AndroidPreset) {
  for (const AndroidPreset& preset : kAndroidPresets) {
    EXPECT_EQ(GetAndroidChromeColorIdForSeed(preset.seed_color, preset.variant),
              preset.android_chrome_color_id);
  }
}

TEST(ThemeUtilsAndroidTest, GetAndroidChromeColorIdForSeed_NotAnAndroidPreset) {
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

TEST(ThemeUtilsAndroidTest, GetSeedForAndroidChromeColorId_ChromeColor) {
  for (const AndroidPreset& preset : kAndroidPresets) {
    EXPECT_EQ(GetSeedForAndroidChromeColorId(preset.android_chrome_color_id),
              std::pair(preset.seed_color, preset.variant));
  }
}

TEST(ThemeUtilsAndroidTest, GetSeedForAndroidChromeColorId_NotAChromeColor) {
  EXPECT_EQ(GetSeedForAndroidChromeColorId(-1), std::nullopt);
  EXPECT_EQ(GetSeedForAndroidChromeColorId(0), std::nullopt);
  EXPECT_EQ(GetSeedForAndroidChromeColorId(10), std::nullopt);
}

}  // namespace
