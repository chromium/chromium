// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/gtk/window_frame_provider_gtk.h"

#include "base/functional/callback_helpers.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/base/ui_base_types.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/rounded_corners_f.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gtk/gtk_util.h"

namespace gtk {

namespace {

void PaintFrame(WindowFrameProviderGtk& provider, float scale) {
  gfx::Canvas canvas(gfx::Size(200, 200), scale, /*is_opaque=*/false);
  provider.PaintWindowFrame(&canvas, gfx::Rect(0, 0, 200, 200),
                            /*top_area_height=*/40, /*focused=*/true,
                            gfx::Insets());
}

}  // namespace

// Painting at a non-1x scale before any metrics are cached must not use stale
// cache entries.
TEST(WindowFrameProviderGtkTest, PaintAtHighScaleBeforeMetricsCached) {
  for (bool tiled : {false, true}) {
    WindowFrameProviderGtk provider(ui::FrameType::kBrowser,
                                    /*solid_frame=*/false, tiled,
                                    /*maximized=*/false);
    PaintFrame(provider, 2.0f);
    PaintFrame(provider, 1.5f);
    PaintFrame(provider, 1.0f);
    EXPECT_GE(provider.GetFrameThicknessDip().left(), 0);
  }
}

// PaintWindowFrame() holds a reference from GetOrCreateAsset() while other
// scales may be added to the cache, so existing references must stay valid.
TEST(WindowFrameProviderGtkTest, AssetReferencesStayValid) {
  WindowFrameProviderGtk provider(ui::FrameType::kBrowser,
                                  /*solid_frame=*/false, /*tiled=*/false,
                                  /*maximized=*/false);
  const auto* asset = &provider.GetOrCreateAsset(2.0f);
  for (float scale : {1.0f, 1.25f, 1.5f, 1.75f, 3.0f}) {
    provider.GetOrCreateAsset(scale);
  }
  EXPECT_EQ(asset, &provider.GetOrCreateAsset(2.0f));
}

TEST(WindowFrameProviderGtkTest, GetCornerRadiiDipExtractsBottomRadii) {
  auto css_cleanup = AddGlobalCssForTesting(R"(
    window.csd,
    window.csd decoration,
    window.csd headerbar {
      border-radius: 10px 8px 14px 12px;
    }
  )");

  WindowFrameProviderGtk restored(ui::FrameType::kBrowser,
                                  /*solid_frame=*/false, /*tiled=*/false,
                                  /*maximized=*/false);
  EXPECT_EQ(gfx::RoundedCornersF(10, 8, 14, 12), restored.GetCornerRadiiDip());

  WindowFrameProviderGtk solid(ui::FrameType::kBrowser,
                               /*solid_frame=*/true, /*tiled=*/false,
                               /*maximized=*/false);
  EXPECT_TRUE(solid.GetCornerRadiiDip().IsEmpty());

  WindowFrameProviderGtk tiled(ui::FrameType::kBrowser,
                               /*solid_frame=*/false, /*tiled=*/true,
                               /*maximized=*/false);
  EXPECT_TRUE(tiled.GetCornerRadiiDip().IsEmpty());

  WindowFrameProviderGtk maximized(ui::FrameType::kBrowser,
                                   /*solid_frame=*/false, /*tiled=*/false,
                                   /*maximized=*/true);
  EXPECT_TRUE(maximized.GetCornerRadiiDip().IsEmpty());
}

TEST(WindowFrameProviderGtkTest,
     PaintWindowFrameLeavesBottomCornerInteriorTransparent) {
  auto css_cleanup = AddGlobalCssForTesting(R"(
    window.csd,
    window.csd decoration {
      border-radius: 12px;
      background-color: #ffffff;
      box-shadow: none;
      border: none;
      padding: 0;
      margin: 0;
    }
  )");

  WindowFrameProviderGtk provider(ui::FrameType::kBrowser,
                                  /*solid_frame=*/false, /*tiled=*/false,
                                  /*maximized=*/false);
  gfx::Canvas canvas(gfx::Size(200, 200), /*image_scale=*/1.0f,
                     /*is_opaque=*/false);
  provider.PaintWindowFrame(&canvas, gfx::Rect(0, 0, 200, 200),
                            /*top_area_height=*/40, /*focused=*/true,
                            gfx::Insets());
  const SkBitmap bitmap = canvas.GetBitmap();
  const gfx::Insets thickness = provider.GetFrameThicknessDip();
  // Pixels inside the bottom-left rounded corner must stay transparent so
  // anti-aliased dark rounded contents do not pick up a light halo.
  const int interior_x = thickness.left() + 12;
  const int interior_y = 200 - thickness.bottom() - 12;
  EXPECT_EQ(0u, SkColorGetA(bitmap.getColor(interior_x, interior_y)));
}

}  // namespace gtk
