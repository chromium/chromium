// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/themes/theme_service_utils.h"

#include <memory>
#include <optional>

#include "chrome/common/pref_names.h"
#include "components/prefs/pref_service.h"
#include "components/themes/theme_utils.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/color/color_provider_key.h"
#include "ui/color/dynamic_color/palette.h"
#include "ui/color/dynamic_color/palette_factory.h"

bool CurrentThemeIsGrayscale(const PrefService* pref_service) {
  return pref_service->GetBoolean(prefs::kGrayscaleThemeEnabled);
}

std::optional<SkColor> CurrentThemeUserColor(const PrefService* pref_service) {
  const SkColor user_color = pref_service->GetInteger(prefs::kUserColor);
  return user_color == SK_ColorTRANSPARENT ? std::nullopt
                                           : std::make_optional(user_color);
}

sync_pb::ThemeSpecifics::BrowserColorScheme BrowserColorSchemeToProtoEnum(
    ThemeService::BrowserColorScheme color_scheme) {
  switch (color_scheme) {
    case ThemeService::BrowserColorScheme::kSystem:
      return sync_pb::ThemeSpecifics_BrowserColorScheme_SYSTEM;
    case ThemeService::BrowserColorScheme::kLight:
      return sync_pb::ThemeSpecifics_BrowserColorScheme_LIGHT;
    case ThemeService::BrowserColorScheme::kDark:
      return sync_pb::ThemeSpecifics_BrowserColorScheme_DARK;
  }
}

ThemeService::BrowserColorScheme ProtoEnumToBrowserColorScheme(
    sync_pb::ThemeSpecifics::BrowserColorScheme color_scheme) {
  switch (color_scheme) {
    case sync_pb::ThemeSpecifics_BrowserColorScheme_SYSTEM:
      return ThemeService::BrowserColorScheme::kSystem;
    case sync_pb::ThemeSpecifics_BrowserColorScheme_LIGHT:
      return ThemeService::BrowserColorScheme::kLight;
    case sync_pb::ThemeSpecifics_BrowserColorScheme_DARK:
      return ThemeService::BrowserColorScheme::kDark;
    case sync_pb::
        ThemeSpecifics_BrowserColorScheme_BROWSER_COLOR_SCHEME_UNSPECIFIED:
      return ThemeService::BrowserColorScheme::kSystem;
  }
}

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
  return AndroidCustomThemeColors{
      .primary_light = palette->primary().get(40),
      .primary_dark = palette->primary().get(67),
      .background_light = palette->neutral().get(98),
      .background_dark = palette->secondary().get(25),
  };
}
