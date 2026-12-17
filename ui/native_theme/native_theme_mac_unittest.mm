// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/native_theme/native_theme_mac.h"

#include <optional>

#include "cc/paint/skia_paint_canvas.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/color/color_provider.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"
#include "ui/native_theme/native_theme.h"

namespace ui {
namespace {

// Paints the thumb of a vertical scrollbar at 2x on a `background`.
SkBitmap PaintThumb(SkColor background,
                    NativeTheme::PreferredColorScheme color_scheme,
                    bool is_overlay,
                    std::optional<SkColor> thumb_color = std::nullopt) {
  constexpr gfx::Rect kThumbRect(32, 200);
  SkBitmap bitmap;
  bitmap.allocN32Pixels(kThumbRect.width(), kThumbRect.height());
  bitmap.eraseColor(background);
  cc::SkiaPaintCanvas canvas(bitmap);

  NativeTheme::ScrollbarExtraParams params;
  params.is_overlay = is_overlay;
  params.scale_from_dip = 2.0f;
  params.thumb_color = thumb_color;
  const ColorProvider color_provider;
  NativeTheme::GetInstanceForNativeUi()->Paint(
      &canvas, &color_provider, NativeTheme::kScrollbarVerticalThumb,
      NativeTheme::kNormal, kThumbRect, NativeTheme::ExtraParams(params),
      /*forced_colors=*/false, color_scheme);
  return bitmap;
}

TEST(NativeThemeMacTest, ThumbSize) {
  EXPECT_EQ(NativeThemeMac::GetThumbMinSize(false, 1.0), gfx::Size(6, 18));
  EXPECT_EQ(NativeThemeMac::GetThumbMinSize(true, 1.0), gfx::Size(18, 6));
  EXPECT_EQ(NativeThemeMac::GetThumbMinSize(false, 2.0), gfx::Size(12, 36));
  EXPECT_EQ(NativeThemeMac::GetThumbMinSize(true, 2.0), gfx::Size(36, 12));
}

// The thumb of an overlay scrollbar has to be visible even if the content below
// it has the same color. The expected colors are those that AppKit produces.
TEST(NativeThemeMacTest, OverlayThumbOutline) {
  // The thumb's left edge is at x = 6, after the track's border and the inset.
  SkBitmap bitmap =
      PaintThumb(SK_ColorWHITE, NativeTheme::PreferredColorScheme::kDark,
                 /*is_overlay=*/true);
  EXPECT_EQ(SK_ColorWHITE, bitmap.getColor(3, 100));
  EXPECT_EQ(SkColorSetRGB(0xF5, 0xF5, 0xF5), bitmap.getColor(4, 100));
  EXPECT_EQ(SkColorSetRGB(0xCA, 0xCA, 0xCA), bitmap.getColor(5, 100));
  EXPECT_EQ(SK_ColorWHITE, bitmap.getColor(6, 100));

  bitmap = PaintThumb(SK_ColorBLACK, NativeTheme::PreferredColorScheme::kLight,
                      /*is_overlay=*/true);
  EXPECT_EQ(SK_ColorBLACK, bitmap.getColor(3, 100));
  EXPECT_EQ(SkColorSetRGB(0x26, 0x26, 0x26), bitmap.getColor(4, 100));
  EXPECT_EQ(SkColorSetRGB(0x26, 0x26, 0x26), bitmap.getColor(5, 100));
  EXPECT_EQ(SK_ColorBLACK, bitmap.getColor(6, 100));
}

TEST(NativeThemeMacTest, NoThumbOutline) {
  // Overlay scrollbars with a custom thumb color.
  SkBitmap bitmap =
      PaintThumb(SK_ColorWHITE, NativeTheme::PreferredColorScheme::kDark,
                 /*is_overlay=*/true, /*thumb_color=*/SK_ColorRED);
  EXPECT_EQ(SK_ColorWHITE, bitmap.getColor(5, 100));
  EXPECT_EQ(SK_ColorRED, bitmap.getColor(6, 100));

  // Scrollbars that are always shown. Their thumb starts at x = 8.
  bitmap = PaintThumb(SK_ColorWHITE, NativeTheme::PreferredColorScheme::kDark,
                      /*is_overlay=*/false);
  EXPECT_EQ(SK_ColorWHITE, bitmap.getColor(7, 100));
  EXPECT_NE(SK_ColorWHITE, bitmap.getColor(8, 100));
}

}  // namespace
}  // namespace ui
