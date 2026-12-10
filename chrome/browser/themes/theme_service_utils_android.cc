// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/themes/theme_service_utils_android.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <iterator>
#include <optional>
#include <utility>

#include "base/check.h"
#include "chrome/browser/ui/webui/cr_components/theme_color_picker/customize_chrome_colors.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/base/mojom/themes.mojom-shared.h"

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
