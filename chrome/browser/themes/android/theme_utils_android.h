// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_THEMES_ANDROID_THEME_UTILS_ANDROID_H_
#define CHROME_BROWSER_THEMES_ANDROID_THEME_UTILS_ANDROID_H_

#include <optional>
#include <utility>

#include "third_party/skia/include/core/SkColor.h"
#include "ui/base/mojom/themes.mojom-forward.h"

// Four ARGB colors used by Android Java custom theme customization
// (`NtpThemeColorFromHexInfo` and `NtpBackgroundDataCustomizedColor`; the 9
// built-in `@NtpThemeColorId` presets use static XML resources instead) to
// apply a dynamic color theme to the Activity and tint the NTP surfaces.
struct AndroidCustomThemeColors {
  SkColor primary_light = SK_ColorTRANSPARENT;
  SkColor primary_dark = SK_ColorTRANSPARENT;
  SkColor background_light = SK_ColorTRANSPARENT;
  SkColor background_dark = SK_ColorTRANSPARENT;

  bool operator==(const AndroidCustomThemeColors&) const = default;
};

// Generates the light and dark primary and background colors for Android Java
// custom theme customization (`NtpThemeColorFromHexInfo` /
// `NtpBackgroundDataCustomizedColor`) from `seed_color` and `variant`
// (`kSystem` defaults to `kTonalSpot`).
AndroidCustomThemeColors GenerateAndroidCustomThemeColors(
    SkColor seed_color,
    ui::mojom::BrowserColorVariant variant);

// Generates the light and dark primary and background colors for Android Java
// custom theme customization using a neutral grayscale palette.
AndroidCustomThemeColors GenerateAndroidGrayscaleThemeColors();

// Returns whether `android_chrome_color_id` is one of Android's 9 Chrome colors
// (`@NtpThemeColorId`, 1..9).
bool IsValidAndroidChromeColorId(int android_chrome_color_id);

// Returns the Android Chrome color ID (`@NtpThemeColorId`, 1..9) of the
// Customize Chrome preset with this seed color and variant. Returns
// `std::nullopt` if no Android Chrome color matches.
std::optional<int> GetAndroidChromeColorIdForSeed(
    SkColor seed_color,
    ui::mojom::BrowserColorVariant variant);

// Returns the seed color and variant of the Customize Chrome preset for an
// Android Chrome color ID (`@NtpThemeColorId`). Returns `std::nullopt` if the
// ID isn't one of the 9 Chrome colors.
std::optional<std::pair<SkColor, ui::mojom::BrowserColorVariant>>
GetSeedForAndroidChromeColorId(int android_chrome_color_id);

#endif  // CHROME_BROWSER_THEMES_ANDROID_THEME_UTILS_ANDROID_H_
