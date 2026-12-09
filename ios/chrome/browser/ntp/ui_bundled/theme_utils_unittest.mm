// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/ntp/ui_bundled/theme_utils.h"

#import "components/sync/protocol/theme_types.pb.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "ui/color/color_provider_key.h"

namespace {

using sync_pb::UserColorTheme;
using SchemeVariant = ui::ColorProviderKey::SchemeVariant;

using ThemeUtilsTest = PlatformTest;

// Tests that `ProtoEnumToSchemeVariant()` maps supported proto values and falls
// back to `kTonalSpot` for unsupported, unspecified, or unknown values.
TEST_F(ThemeUtilsTest, ProtoEnumToSchemeVariant) {
  EXPECT_EQ(ProtoEnumToSchemeVariant(UserColorTheme::TONAL_SPOT),
            SchemeVariant::kTonalSpot);
  EXPECT_EQ(ProtoEnumToSchemeVariant(UserColorTheme::NEUTRAL),
            SchemeVariant::kNeutral);
  EXPECT_EQ(ProtoEnumToSchemeVariant(UserColorTheme::VIBRANT),
            SchemeVariant::kVibrant);
  EXPECT_EQ(ProtoEnumToSchemeVariant(UserColorTheme::EXPRESSIVE),
            SchemeVariant::kExpressive);

  // Unsupported, unspecified, and unknown values fall back to `kTonalSpot`.
  EXPECT_EQ(ProtoEnumToSchemeVariant(UserColorTheme::SYSTEM),
            SchemeVariant::kTonalSpot);
  EXPECT_EQ(ProtoEnumToSchemeVariant(
                UserColorTheme::BROWSER_COLOR_VARIANT_UNSPECIFIED),
            SchemeVariant::kTonalSpot);
  EXPECT_EQ(ProtoEnumToSchemeVariant(
                static_cast<UserColorTheme::BrowserColorVariant>(999)),
            SchemeVariant::kTonalSpot);
}

// Tests that `SchemeVariantToProtoEnum()` maps all supported `SchemeVariant`
// values back to their corresponding proto enum values.
TEST_F(ThemeUtilsTest, SchemeVariantToProtoEnum) {
  EXPECT_EQ(SchemeVariantToProtoEnum(SchemeVariant::kTonalSpot),
            UserColorTheme::TONAL_SPOT);
  EXPECT_EQ(SchemeVariantToProtoEnum(SchemeVariant::kNeutral),
            UserColorTheme::NEUTRAL);
  EXPECT_EQ(SchemeVariantToProtoEnum(SchemeVariant::kVibrant),
            UserColorTheme::VIBRANT);
  EXPECT_EQ(SchemeVariantToProtoEnum(SchemeVariant::kExpressive),
            UserColorTheme::EXPRESSIVE);
}

}  // namespace
