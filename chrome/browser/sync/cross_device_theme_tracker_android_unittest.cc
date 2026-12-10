// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/sync/cross_device_theme_tracker_android.h"

#include <variant>

#include "chrome/browser/themes/android/theme_utils_android.h"
#include "components/sync/protocol/theme_android_specifics.pb.h"
#include "components/sync/protocol/theme_types.pb.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/base/mojom/themes.mojom-shared.h"

namespace themes {
namespace {

using ResolvedChromeColor = CrossDeviceThemeTrackerAndroid::ResolvedChromeColor;
using ResolvedCustomizedColor =
    CrossDeviceThemeTrackerAndroid::ResolvedCustomizedColor;
using ResolvedTheme = CrossDeviceThemeTrackerAndroid::ResolvedTheme;
using ResolvedThemeCollection =
    CrossDeviceThemeTrackerAndroid::ResolvedThemeCollection;

// Blue in Customize Chrome (`@NtpThemeColorId` 1).
constexpr SkColor kBlueSeed = SkColorSetRGB(140, 171, 228);
// iOS Rose / desktop Pink seed (uses Neutral rather than TonalSpot).
constexpr SkColor kPinkSeed = SkColorSetRGB(243, 178, 190);

TEST(CrossDeviceThemeTrackerAndroidResolveThemeTest, EmptySpecifics) {
  sync_pb::ThemeAndroidSpecifics specifics;
  EXPECT_TRUE(std::holds_alternative<std::monostate>(
      CrossDeviceThemeTrackerAndroid::ResolveTheme(specifics)));
}

TEST(CrossDeviceThemeTrackerAndroidResolveThemeTest, ChromeColorInfo) {
  sync_pb::ThemeAndroidSpecifics specifics;
  specifics.mutable_chrome_color_info()->set_theme_color_id(3);

  ResolvedTheme resolved =
      CrossDeviceThemeTrackerAndroid::ResolveTheme(specifics);
  EXPECT_EQ(resolved, ResolvedTheme(ResolvedChromeColor{
                          .color_id = 3, .is_daily_refresh = false}));

  specifics.mutable_chrome_color_info()
      ->set_last_daily_update_timestamp_unix_epoch_millis(1234);
  resolved = CrossDeviceThemeTrackerAndroid::ResolveTheme(specifics);
  EXPECT_EQ(resolved, ResolvedTheme(ResolvedChromeColor{
                          .color_id = 3, .is_daily_refresh = true}));
}

TEST(CrossDeviceThemeTrackerAndroidResolveThemeTest, UnknownChromeColorId) {
  // Without a fallback `user_color_theme`, an unknown ID is ignored safely.
  sync_pb::ThemeAndroidSpecifics specifics;
  specifics.mutable_chrome_color_info()->set_theme_color_id(10);
  EXPECT_TRUE(std::holds_alternative<std::monostate>(
      CrossDeviceThemeTrackerAndroid::ResolveTheme(specifics)));

  // With a `user_color_theme`, it falls back to a customized color.
  sync_pb::UserColorTheme* user_color = specifics.mutable_user_color_theme();
  user_color->set_color(SK_ColorRED);
  user_color->set_browser_color_variant(sync_pb::UserColorTheme::TONAL_SPOT);

  const AndroidCustomThemeColors expected_colors =
      GenerateAndroidCustomThemeColors(
          SK_ColorRED, ui::mojom::BrowserColorVariant::kTonalSpot);
  EXPECT_EQ(CrossDeviceThemeTrackerAndroid::ResolveTheme(specifics),
            ResolvedTheme(ResolvedCustomizedColor{
                .primary_light = expected_colors.primary_light,
                .primary_dark = expected_colors.primary_dark,
                .background_light = expected_colors.background_light,
                .background_dark = expected_colors.background_dark,
            }));
}

TEST(CrossDeviceThemeTrackerAndroidResolveThemeTest,
     UserColorTheme_MapsAndroidPreset) {
  sync_pb::ThemeAndroidSpecifics specifics;
  sync_pb::UserColorTheme* user_color = specifics.mutable_user_color_theme();
  user_color->set_color(kBlueSeed);
  user_color->set_browser_color_variant(sync_pb::UserColorTheme::TONAL_SPOT);

  EXPECT_EQ(CrossDeviceThemeTrackerAndroid::ResolveTheme(specifics),
            ResolvedTheme(
                ResolvedChromeColor{.color_id = 1, .is_daily_refresh = false}));
}

TEST(CrossDeviceThemeTrackerAndroidResolveThemeTest,
     UserColorTheme_NonPresetStaysCustomizedColor) {
  sync_pb::ThemeAndroidSpecifics specifics;
  sync_pb::UserColorTheme* user_color = specifics.mutable_user_color_theme();
  user_color->set_color(kPinkSeed);
  user_color->set_browser_color_variant(sync_pb::UserColorTheme::NEUTRAL);

  const AndroidCustomThemeColors expected_colors =
      GenerateAndroidCustomThemeColors(
          kPinkSeed, ui::mojom::BrowserColorVariant::kNeutral);
  EXPECT_EQ(CrossDeviceThemeTrackerAndroid::ResolveTheme(specifics),
            ResolvedTheme(ResolvedCustomizedColor{
                .primary_light = expected_colors.primary_light,
                .primary_dark = expected_colors.primary_dark,
                .background_light = expected_colors.background_light,
                .background_dark = expected_colors.background_dark,
            }));
}

TEST(CrossDeviceThemeTrackerAndroidResolveThemeTest,
     BackgroundImage_DoesNotMapPresetToChromeColor) {
  sync_pb::ThemeAndroidSpecifics specifics;
  sync_pb::NtpCustomBackground* bg = specifics.mutable_ntp_background();
  bg->set_url("https://example.com/bg.jpg");
  bg->set_collection_id("landscapes");
  bg->set_refresh_timestamp_unix_epoch_seconds(42);
  bg->set_attribution_line_1("Line 1");
  bg->set_attribution_line_2("Line 2");
  bg->set_attribution_action_url("https://example.com/info");
  sync_pb::UserColorTheme* user_color = specifics.mutable_user_color_theme();
  user_color->set_color(kBlueSeed);
  user_color->set_browser_color_variant(sync_pb::UserColorTheme::TONAL_SPOT);

  ResolvedThemeCollection expected;
  expected.url = "https://example.com/bg.jpg";
  expected.collection_id = "landscapes";
  expected.is_daily_refresh = true;
  expected.attribution_line_1 = "Line 1";
  expected.attribution_line_2 = "Line 2";
  expected.attribution_action_url = "https://example.com/info";
  expected.user_primary_color =
      GenerateAndroidCustomThemeColors(
          kBlueSeed, ui::mojom::BrowserColorVariant::kTonalSpot)
          .primary_light;

  EXPECT_EQ(CrossDeviceThemeTrackerAndroid::ResolveTheme(specifics),
            ResolvedTheme(expected));
}

TEST(CrossDeviceThemeTrackerAndroidResolveThemeTest,
     BackgroundImage_IgnoresChromeColorInfo) {
  sync_pb::ThemeAndroidSpecifics specifics;
  specifics.mutable_ntp_background()->set_url("https://example.com/bg.jpg");
  specifics.mutable_chrome_color_info()->set_theme_color_id(4);

  ResolvedThemeCollection expected;
  expected.url = "https://example.com/bg.jpg";
  EXPECT_EQ(CrossDeviceThemeTrackerAndroid::ResolveTheme(specifics),
            ResolvedTheme(expected));

  sync_pb::UserColorTheme* user_color = specifics.mutable_user_color_theme();
  user_color->set_color(kBlueSeed);
  user_color->set_browser_color_variant(sync_pb::UserColorTheme::TONAL_SPOT);
  expected.user_primary_color =
      GenerateAndroidCustomThemeColors(
          kBlueSeed, ui::mojom::BrowserColorVariant::kTonalSpot)
          .primary_light;
  EXPECT_EQ(CrossDeviceThemeTrackerAndroid::ResolveTheme(specifics),
            ResolvedTheme(expected));
}

}  // namespace
}  // namespace themes
