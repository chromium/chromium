// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ntp_customization/android_theme_color_payload_utils.h"

#include <cstdint>
#include <optional>

#include "base/base64.h"
#include "components/sync/protocol/theme_types.pb.h"
#include "components/sync/test/unknown_field_util.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace ntp_customization {
namespace {

constexpr uint32_t kTestColor = 0xFF8CABE4;

TEST(AndroidThemeColorPayloadUtilsTest, RoundTrip) {
  sync_pb::UserColorTheme user_color_theme;
  user_color_theme.set_color(kTestColor);
  user_color_theme.set_browser_color_variant(sync_pb::UserColorTheme::NEUTRAL);

  std::optional<sync_pb::UserColorTheme> decoded =
      DecodeColorPayload(EncodeColorPayload(user_color_theme));

  ASSERT_TRUE(decoded.has_value());
  EXPECT_EQ(decoded->color(), kTestColor);
  EXPECT_EQ(decoded->browser_color_variant(), sync_pb::UserColorTheme::NEUTRAL);
}

TEST(AndroidThemeColorPayloadUtilsTest, RoundTrip_KeepsUnknownField) {
  constexpr char kUnknownFieldValue[] = "unknown";
  sync_pb::UserColorTheme user_color_theme;
  user_color_theme.set_color(kTestColor);
  syncer::test::AddUnknownFieldToProto(user_color_theme, kUnknownFieldValue);

  std::optional<sync_pb::UserColorTheme> decoded =
      DecodeColorPayload(EncodeColorPayload(user_color_theme));

  ASSERT_TRUE(decoded.has_value());
  EXPECT_THAT(*decoded, syncer::test::HasUnknownField(kUnknownFieldValue));
}

TEST(AndroidThemeColorPayloadUtilsTest, RoundTrip_KeepsUnknownVariant) {
  // Simulate a color variant added by a newer version of Chrome.
  constexpr int kUnknownVariant = 99;
  sync_pb::UserColorTheme user_color_theme;
  user_color_theme.set_color(kTestColor);
  syncer::test::AddUnknownEnumFieldToProto(
      user_color_theme,
      sync_pb::UserColorTheme::kBrowserColorVariantFieldNumber,
      kUnknownVariant);

  std::optional<sync_pb::UserColorTheme> decoded =
      DecodeColorPayload(EncodeColorPayload(user_color_theme));

  ASSERT_TRUE(decoded.has_value());
  EXPECT_EQ(
      syncer::test::GetUnknownEnumFieldValueFromProto(
          *decoded, sync_pb::UserColorTheme::kBrowserColorVariantFieldNumber),
      kUnknownVariant);
}

TEST(AndroidThemeColorPayloadUtilsTest, Decode_RejectsInvalidPayload) {
  EXPECT_FALSE(DecodeColorPayload("").has_value());
  EXPECT_FALSE(DecodeColorPayload("not base64!").has_value());
  EXPECT_FALSE(
      DecodeColorPayload(base::Base64Encode("not a theme")).has_value());
  // Valid payload, but missing the color field.
  EXPECT_FALSE(DecodeColorPayload(EncodeColorPayload(sync_pb::UserColorTheme()))
                   .has_value());
}

}  // namespace
}  // namespace ntp_customization
