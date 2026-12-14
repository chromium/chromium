// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/tabs/common/tab_agent_activity_shader.h"

#include "cc/paint/paint_flags.h"
#include "cc/paint/paint_shader.h"
#include "cc/paint/skia_paint_canvas.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColor.h"
#include "third_party/skia/include/core/SkRefCnt.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/gfx/geometry/rounded_corners_f.h"
#include "ui/gfx/geometry/skia_conversions.h"
#include "ui/gfx/image/image_unittest_util.h"

namespace {

int CountNonTransparentPixels(const SkBitmap& bitmap) {
  int count = 0;
  for (int y = 0; y < bitmap.height(); ++y) {
    for (int x = 0; x < bitmap.width(); ++x) {
      if (SkColorGetA(bitmap.getColor(x, y)) > 0) {
        ++count;
      }
    }
  }
  return count;
}

SkBitmap RasterizeShader(const sk_sp<cc::PaintShader>& shader,
                         const TabAgentActivityPaintParams& params,
                         int width = 200,
                         int height = 40) {
  SkBitmap bitmap;
  bitmap.allocN32Pixels(width, height);
  bitmap.eraseColor(SK_ColorTRANSPARENT);
  cc::SkiaPaintCanvas paint_canvas(bitmap);
  cc::PaintFlags flags;
  flags.setAntiAlias(true);
  flags.setShader(shader);
  paint_canvas.drawRect(gfx::RectFToSkRect(params.paint_bounds), flags);
  return bitmap;
}

TabAgentActivityPaintParams DefaultOuterParams() {
  return TabAgentActivityPaintParams{
      .paint_bounds = gfx::RectF(6.0f, 0.0f, 188.0f, 40.0f),
      .shape_rect = gfx::RectF(12.0f, 6.0f, 176.0f, 28.0f),
      .shape_radii = gfx::RoundedCornersF(10.0f),
      .mode = TabAgentActivityPaintParams::RenderMode::kOuterGlow,
      .fade_left_edge = true,
      .fade_right_edge = true,
  };
}

TabAgentActivityPaintParams DefaultInnerParams() {
  return TabAgentActivityPaintParams{
      .paint_bounds = gfx::RectF(0.0f, 0.0f, 200.0f, 36.0f),
      .shape_rect = gfx::RectF(0.0f, 0.0f, 200.0f, 36.0f),
      .shape_radii = gfx::RoundedCornersF(8.0f),
      .mode = TabAgentActivityPaintParams::RenderMode::kInnerRim,
  };
}

TEST(TabAgentActivityShaderTest, CompilesAndEnforcesModeAndStateInvariants) {
  using RenderMode = TabAgentActivityPaintParams::RenderMode;

  TabAgentActivityPalette palette;
  sk_sp<cc::PaintShader> first_shader;
  bool verified_cache_reuse = false;

  for (RenderMode mode : {RenderMode::kOuterGlow, RenderMode::kInnerRim}) {
    const TabAgentActivityPaintParams params = mode == RenderMode::kOuterGlow
                                                   ? DefaultOuterParams()
                                                   : DefaultInnerParams();
    for (tabs::AgentActivityState state : {tabs::AgentActivityState::kViewing,
                                           tabs::AgentActivityState::kWorking,
                                           tabs::AgentActivityState::kPaused}) {
      sk_sp<cc::PaintShader> shader = BuildTabAgentActivityShader(
          state, params, palette, /*time_seconds=*/1.25f, /*opacity=*/1.0f,
          /*static_pose=*/false, /*pixel_scale=*/2.0f);
      ASSERT_NE(shader, nullptr);
      if (!first_shader) {
        first_shader = shader;
      } else if (!verified_cache_reuse) {
        // Process-wide seed shader shares the compiled SkRuntimeEffect.
        EXPECT_TRUE(
            shader->MatchingCachedRuntimeEffectForTesting(*first_shader));
        verified_cache_reuse = true;
      }

      SkBitmap bitmap = RasterizeShader(shader, params);
      EXPECT_GT(CountNonTransparentPixels(bitmap), 0);

      if (mode == RenderMode::kOuterGlow) {
        // Outer glow must leave the pill interior transparent.
        EXPECT_EQ(SkColorGetA(bitmap.getColor(100, 20)), 0u);
        if (state == tabs::AgentActivityState::kViewing) {
          // Viewing stays bottom-only; top edge above pill is transparent while
          // bottom edge below pill is visible.
          EXPECT_EQ(SkColorGetA(bitmap.getColor(100, 3)), 0u);
          EXPECT_GT(SkColorGetA(bitmap.getColor(100, 35)), 0u);
        }
      } else {
        // Inner rim clips strictly inside the rounded corners.
        EXPECT_EQ(SkColorGetA(bitmap.getColor(0, 0)), 0u);
        if (state == tabs::AgentActivityState::kViewing) {
          EXPECT_EQ(SkColorGetA(bitmap.getColor(100, 1)), 0u);
        }
      }
    }
  }

  // Dark-mode branch produces visibly different shading from light mode.
  TabAgentActivityPalette dark_palette = palette;
  dark_palette.is_dark = true;
  sk_sp<cc::PaintShader> light_working = BuildTabAgentActivityShader(
      tabs::AgentActivityState::kWorking, DefaultOuterParams(), palette, 1.25f,
      1.0f, /*static_pose=*/true, 2.0f);
  sk_sp<cc::PaintShader> dark_working = BuildTabAgentActivityShader(
      tabs::AgentActivityState::kWorking, DefaultOuterParams(), dark_palette,
      1.25f, 1.0f, /*static_pose=*/true, 2.0f);
  ASSERT_NE(light_working, nullptr);
  ASSERT_NE(dark_working, nullptr);
  SkBitmap light_bitmap = RasterizeShader(light_working, DefaultOuterParams());
  SkBitmap dark_bitmap = RasterizeShader(dark_working, DefaultOuterParams());
  EXPECT_GT(CountNonTransparentPixels(dark_bitmap), 0);
  EXPECT_FALSE(gfx::test::AreBitmapsEqual(light_bitmap, dark_bitmap));

  // `static_pose = true` freezes all time-varying terms across states, while
  // `static_pose = false` animates over time.
  for (tabs::AgentActivityState state :
       {tabs::AgentActivityState::kViewing, tabs::AgentActivityState::kWorking,
        tabs::AgentActivityState::kPaused}) {
    sk_sp<cc::PaintShader> static_t1 =
        BuildTabAgentActivityShader(state, DefaultOuterParams(), palette, 0.5f,
                                    1.0f, /*static_pose=*/true, 1.0f);
    sk_sp<cc::PaintShader> static_t2 =
        BuildTabAgentActivityShader(state, DefaultOuterParams(), palette, 2.5f,
                                    1.0f, /*static_pose=*/true, 1.0f);
    ASSERT_NE(static_t1, nullptr);
    ASSERT_NE(static_t2, nullptr);
    EXPECT_TRUE(gfx::test::AreBitmapsEqual(
        RasterizeShader(static_t1, DefaultOuterParams()),
        RasterizeShader(static_t2, DefaultOuterParams())));
  }
  sk_sp<cc::PaintShader> anim_t1 = BuildTabAgentActivityShader(
      tabs::AgentActivityState::kWorking, DefaultOuterParams(), palette, 0.5f,
      1.0f, /*static_pose=*/false, 1.0f);
  sk_sp<cc::PaintShader> anim_t2 = BuildTabAgentActivityShader(
      tabs::AgentActivityState::kWorking, DefaultOuterParams(), palette, 2.0f,
      1.0f, /*static_pose=*/false, 1.0f);
  ASSERT_NE(anim_t1, nullptr);
  ASSERT_NE(anim_t2, nullptr);
  EXPECT_FALSE(gfx::test::AreBitmapsEqual(
      RasterizeShader(anim_t1, DefaultOuterParams()),
      RasterizeShader(anim_t2, DefaultOuterParams())));

  // Zero opacity renders transparent; kNone or empty rects return nullptr.
  sk_sp<cc::PaintShader> transparent_shader = BuildTabAgentActivityShader(
      tabs::AgentActivityState::kWorking, DefaultOuterParams(), palette, 1.0f,
      /*opacity=*/0.0f, false, 1.0f);
  ASSERT_NE(transparent_shader, nullptr);
  EXPECT_EQ(CountNonTransparentPixels(
                RasterizeShader(transparent_shader, DefaultOuterParams())),
            0);

  EXPECT_EQ(BuildTabAgentActivityShader(tabs::AgentActivityState::kNone,
                                        DefaultOuterParams(), palette, 0.0f,
                                        1.0f, false, 1.0f),
            nullptr);

  TabAgentActivityPaintParams empty_bounds = DefaultOuterParams();
  empty_bounds.paint_bounds = gfx::RectF();
  EXPECT_EQ(BuildTabAgentActivityShader(tabs::AgentActivityState::kWorking,
                                        empty_bounds, palette, 0.0f, 1.0f,
                                        false, 1.0f),
            nullptr);

  TabAgentActivityPaintParams empty_shape = DefaultOuterParams();
  empty_shape.shape_rect = gfx::RectF();
  EXPECT_EQ(BuildTabAgentActivityShader(tabs::AgentActivityState::kWorking,
                                        empty_shape, palette, 0.0f, 1.0f, false,
                                        1.0f),
            nullptr);
}

TEST(TabAgentActivityShaderTest, EdgeFeatheringSplitSeamAndTinyGeometry) {
  TabAgentActivityPalette palette;

  // Tiny closing-tab geometry rasterizes cleanly without NaN/div-by-zero.
  TabAgentActivityPaintParams tiny_tab{
      .paint_bounds = gfx::RectF(0.0f, 0.0f, 13.0f, 40.0f),
      .shape_rect = gfx::RectF(6.0f, 6.0f, 1.0f, 28.0f),
      .shape_radii = gfx::RoundedCornersF(0.0f),
      .mode = TabAgentActivityPaintParams::RenderMode::kOuterGlow,
      .fade_left_edge = true,
      .fade_right_edge = true,
  };
  sk_sp<cc::PaintShader> tiny_shader =
      BuildTabAgentActivityShader(tabs::AgentActivityState::kWorking, tiny_tab,
                                  palette, 1.0f, 1.0f, false, 1.0f);
  ASSERT_NE(tiny_shader, nullptr);
  EXPECT_GT(CountNonTransparentPixels(RasterizeShader(tiny_shader, tiny_tab)),
            0);

  // Top-edge bevel clearance (1.0..2.5 DIP) suppresses tinting at y=0 while
  // preserving glow above the pill at y=3; outer horizontal edge (3 DIP)
  // feathers cleanly from x=6 to x=10; interior split overhang prevents
  // vertical AA fringe at (99, 20) while leaving top glow at (99, 3)
  // unfeathered.
  TabAgentActivityPaintParams left_split{
      .paint_bounds = gfx::RectF(6.0f, 0.0f, 94.0f, 40.0f),
      .shape_rect = gfx::RectF(12.0f, 6.0f, 90.0f, 28.0f),
      .shape_radii = gfx::RoundedCornersF(10.0f, 0.0f, 0.0f, 10.0f),
      .mode = TabAgentActivityPaintParams::RenderMode::kOuterGlow,
      .fade_left_edge = true,
      .fade_right_edge = false,
  };
  sk_sp<cc::PaintShader> split_shader =
      BuildTabAgentActivityShader(tabs::AgentActivityState::kPaused, left_split,
                                  palette, 1.5f, 1.0f, true, 1.0f);
  ASSERT_NE(split_shader, nullptr);
  SkBitmap split_bitmap = RasterizeShader(split_shader, left_split);
  EXPECT_EQ(SkColorGetA(split_bitmap.getColor(50, 0)), 0u);
  EXPECT_GT(SkColorGetA(split_bitmap.getColor(50, 3)), 0u);
  EXPECT_EQ(SkColorGetA(split_bitmap.getColor(99, 20)), 0u);

  TabAgentActivityPaintParams unfaded_left = left_split;
  unfaded_left.fade_left_edge = false;
  sk_sp<cc::PaintShader> unfaded_left_shader = BuildTabAgentActivityShader(
      tabs::AgentActivityState::kPaused, unfaded_left, palette, 1.5f, 1.0f,
      true, 1.0f);
  ASSERT_NE(unfaded_left_shader, nullptr);
  SkBitmap unfaded_left_bitmap =
      RasterizeShader(unfaded_left_shader, unfaded_left);
  EXPECT_LT(SkColorGetA(split_bitmap.getColor(6, 20)),
            SkColorGetA(unfaded_left_bitmap.getColor(6, 20)));

  // Even at peak paused pulse without horizontal edge feathering, outer-glow
  // halo naturally decays well below pill-adjacent intensity by the 6 DIP
  // paint-bounds edge so the edge fade never creates a visible box cutoff.
  sk_sp<cc::PaintShader> peak_unfaded_shader = BuildTabAgentActivityShader(
      tabs::AgentActivityState::kPaused, unfaded_left, palette,
      /*time_seconds=*/2.8f, 1.0f, /*static_pose=*/false, 1.0f);
  ASSERT_NE(peak_unfaded_shader, nullptr);
  SkBitmap peak_unfaded_bitmap =
      RasterizeShader(peak_unfaded_shader, unfaded_left);
  const SkAlpha pill_adjacent_alpha =
      SkColorGetA(peak_unfaded_bitmap.getColor(11, 20));
  const SkAlpha outer_edge_alpha =
      SkColorGetA(peak_unfaded_bitmap.getColor(6, 20));
  EXPECT_GT(pill_adjacent_alpha, 100u);
  EXPECT_LT(outer_edge_alpha * 6, pill_adjacent_alpha);

  TabAgentActivityPaintParams faded_right = left_split;
  faded_right.fade_right_edge = true;
  sk_sp<cc::PaintShader> faded_right_shader =
      BuildTabAgentActivityShader(tabs::AgentActivityState::kPaused,
                                  faded_right, palette, 1.5f, 1.0f, true, 1.0f);
  ASSERT_NE(faded_right_shader, nullptr);
  SkBitmap faded_right_bitmap =
      RasterizeShader(faded_right_shader, faded_right);
  EXPECT_GT(SkColorGetA(split_bitmap.getColor(99, 3)),
            SkColorGetA(faded_right_bitmap.getColor(99, 3)));
}

}  // namespace
