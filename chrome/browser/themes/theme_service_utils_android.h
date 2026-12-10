// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_THEMES_THEME_SERVICE_UTILS_ANDROID_H_
#define CHROME_BROWSER_THEMES_THEME_SERVICE_UTILS_ANDROID_H_

#include <optional>
#include <utility>

#include "third_party/skia/include/core/SkColor.h"
#include "ui/base/mojom/themes.mojom-forward.h"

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

#endif  // CHROME_BROWSER_THEMES_THEME_SERVICE_UTILS_ANDROID_H_
