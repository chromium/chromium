// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/themes/theme_service_utils.h"

#include <utility>

#include "testing/gtest/include/gtest/gtest.h"

namespace {

TEST(ThemeServiceUtilsTest, EnumConversions) {
  constexpr std::pair<ThemeService::BrowserColorScheme,
                      sync_pb::ThemeSpecifics::BrowserColorScheme>
      kSchemes[] = {
          {ThemeService::BrowserColorScheme::kSystem,
           sync_pb::ThemeSpecifics_BrowserColorScheme_SYSTEM},
          {ThemeService::BrowserColorScheme::kLight,
           sync_pb::ThemeSpecifics_BrowserColorScheme_LIGHT},
          {ThemeService::BrowserColorScheme::kDark,
           sync_pb::ThemeSpecifics_BrowserColorScheme_DARK},
      };
  for (const auto& [scheme, proto_scheme] : kSchemes) {
    EXPECT_EQ(BrowserColorSchemeToProtoEnum(scheme), proto_scheme);
    EXPECT_EQ(ProtoEnumToBrowserColorScheme(proto_scheme), scheme);
  }
  EXPECT_EQ(
      ProtoEnumToBrowserColorScheme(
          sync_pb::
              ThemeSpecifics_BrowserColorScheme_BROWSER_COLOR_SCHEME_UNSPECIFIED),
      ThemeService::BrowserColorScheme::kSystem);
}

}  // namespace
