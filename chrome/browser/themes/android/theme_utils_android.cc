// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/themes/android/theme_utils_android.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <iterator>
#include <memory>
#include <optional>
#include <utility>

#include "base/check.h"
#include "chrome/browser/ui/webui/cr_components/theme_color_picker/customize_chrome_colors.h"
#include "components/themes/theme_utils.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/base/mojom/themes.mojom-shared.h"
#include "ui/color/color_provider_key.h"
#include "ui/color/dynamic_color/palette.h"
#include "ui/color/dynamic_color/palette_factory.h"

namespace {

// The Customize Chrome color ID (`DynamicColorInfo::id`) of each Android Chrome
// color. The entry at index `i` is for `@NtpThemeColorId` `i + 1`.
// LINT.IfChange(AndroidChromeColorIdToDynamicColorId)
constexpr std::array<int, 9> kAndroidChromeColorIdToDynamicColorId = {
    2,   // 1: NTP_COLORS_BLUE
    5,   // 2: NTP_COLORS_AQUA
    6,   // 3: NTP_COLORS_GREEN
    7,   // 4: NTP_COLORS_VIRIDIAN
    8,   // 5: NTP_COLORS_CITRON
    9,   // 6: NTP_COLORS_ORANGE
    11,  // 7: NTP_COLORS_ROSE
    13,  // 8: NTP_COLORS_FUCHSIA
    14,  // 9: NTP_COLORS_VIOLET
};
// clang-format off
// LINT.ThenChange(//chrome/browser/ntp_customization/java/src/org/chromium/chrome/browser/ntp_customization/theme/chrome_colors/NtpThemeColorInfo.java:NtpThemeColorId, //chrome/browser/ui/webui/cr_components/theme_color_picker/customize_chrome_colors.cc:DynamicCustomizeChromeColors)
// clang-format on

}  // namespace

AndroidCustomThemeColors GenerateAndroidCustomThemeColors(
    SkColor seed_color,
    ui::mojom::BrowserColorVariant variant) {
  std::unique_ptr<ui::Palette> palette = ui::GeneratePalette(
      seed_color, themes::BrowserColorVariantToSchemeVariant(variant).value_or(
                      ui::ColorProviderKey::SchemeVariant::kTonalSpot));
  // Why `primary_dark` uses Tone 67 instead of Tone 80:
  // Java's `DynamicColorsOptions.Builder.setContentBasedSource()` constructs a
  // `SchemeContent` (Fidelity) palette, which pins `colorPrimaryContainer` to
  // the input seed's tone and enforces a `ToneDeltaPair` constraint keeping
  // `colorPrimary` at least 10 tone units further from the surface. Passing
  // Tone 67 (`palette->primary().get(67)`) satisfies `80 - 67 = 13 >= 10`, so
  // Java's dark-mode `colorPrimary` lands at Tone 80 (matching C++
  // `kColorSysPrimary` and the 9 presets in `one_off_colors.xml`), whereas
  // passing Tone 80 pushes Java's dark-mode `colorPrimary` up to Tone 90
  // (washed out).
  //
  // Android NTP cards use `colorSurface` (Tone 98) in light mode and
  // `colorSurfaceContainer` (Tone 12) in dark mode. The NTP background uses
  // Tone 92 (`colorSurfaceContainerHigh`) in light mode and Tone 6
  // (`colorSurface`) in dark mode so card borders stay visible.
  return AndroidCustomThemeColors{
      .primary_light = palette->primary().get(40),
      .primary_dark = palette->primary().get(67),
      .background_light = palette->neutral().get(92),
      .background_dark = palette->neutral().get(6),
  };
}

AndroidCustomThemeColors GenerateAndroidGrayscaleThemeColors() {
  // Android's Java theme layer has no dedicated grayscale mode—it only accepts
  // a 4-color custom hex quad and synthesizes the rest of the Material 3 theme
  // via `DynamicColorsOptions.Builder.setContentBasedSource()`. Meanwhile,
  // C++'s grayscale theme (`AddBaselinePalette` +
  // `AddGrayscaleSysColorOverrides`) is implemented as `ColorMixer` overrides
  // rather than a seed-generated `ui::Palette`. Approximate it with a chroma-0
  // neutral palette so Java receives achromatic (R == G == B) colors without a
  // tint, using Tone 67 for `primary_dark` to match
  // `GenerateAndroidCustomThemeColors()` and Neutral 92 / 6 for the NTP
  // background to match Android's default NTP surface tones.
  ui::TonalPalette grayscale(/*hue=*/0.0, /*chroma=*/0.0);
  return AndroidCustomThemeColors{
      .primary_light = grayscale.get(40),
      .primary_dark = grayscale.get(67),
      .background_light = grayscale.get(92),
      .background_dark = grayscale.get(6),
  };
}

bool IsValidAndroidChromeColorId(int android_chrome_color_id) {
  return android_chrome_color_id >= 1 &&
         static_cast<size_t>(android_chrome_color_id) <=
             kAndroidChromeColorIdToDynamicColorId.size();
}

std::optional<int> GetAndroidChromeColorIdForSeed(
    SkColor seed_color,
    ui::mojom::BrowserColorVariant variant) {
  auto dynamic_color_it = std::ranges::find_if(
      kDynamicCustomizeChromeColors, [&](const DynamicColorInfo& info) {
        return info.color == seed_color && info.variant == variant;
      });
  if (dynamic_color_it == kDynamicCustomizeChromeColors.end()) {
    return std::nullopt;
  }

  auto android_chrome_color_id_it = std::ranges::find(
      kAndroidChromeColorIdToDynamicColorId, dynamic_color_it->id);
  if (android_chrome_color_id_it ==
      kAndroidChromeColorIdToDynamicColorId.end()) {
    return std::nullopt;
  }

  return static_cast<int>(
      std::distance(kAndroidChromeColorIdToDynamicColorId.begin(),
                    android_chrome_color_id_it) +
      1);
}

std::optional<std::pair<SkColor, ui::mojom::BrowserColorVariant>>
GetSeedForAndroidChromeColorId(int android_chrome_color_id) {
  if (!IsValidAndroidChromeColorId(android_chrome_color_id)) {
    return std::nullopt;
  }

  const size_t index = static_cast<size_t>(android_chrome_color_id - 1);
  int dynamic_color_id = kAndroidChromeColorIdToDynamicColorId[index];
  auto dynamic_color_it = std::ranges::find(
      kDynamicCustomizeChromeColors, dynamic_color_id, &DynamicColorInfo::id);
  CHECK(dynamic_color_it != kDynamicCustomizeChromeColors.end());
  return std::pair{dynamic_color_it->color, dynamic_color_it->variant};
}
