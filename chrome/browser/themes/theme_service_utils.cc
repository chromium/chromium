// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/themes/theme_service_utils.h"

#include <optional>

#include "chrome/common/pref_names.h"
#include "components/prefs/pref_service.h"
#include "third_party/skia/include/core/SkColor.h"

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
