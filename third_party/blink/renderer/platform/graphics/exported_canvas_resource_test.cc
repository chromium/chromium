// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/platform/graphics/exported_canvas_resource.h"

#include <array>

#include "base/functional/callback_helpers.h"
#include "base/test/task_environment.h"
#include "components/viz/common/resources/shared_image_format.h"
#include "components/viz/common/resources/transferable_resource.h"
#include "gpu/command_buffer/client/test_shared_image_interface.h"
#include "gpu/command_buffer/common/shared_image_usage.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/renderer/platform/graphics/static_bitmap_image.h"
#include "third_party/skia/include/core/SkColor.h"
#include "third_party/skia/include/core/SkImage.h"
#include "third_party/skia/include/core/SkPixmap.h"
#include "ui/gfx/skia_span_util.h"

namespace blink {

TEST(ExportedCanvasResourceTest, UnacceleratedBitmapOutputsTopLeftPixels) {
  base::test::TaskEnvironment task_environment;
  auto sii = base::MakeRefCounted<gpu::TestSharedImageInterface>();

  // BGRA_8888 byte order: {B, G, R, A}.
  constexpr std::array<uint8_t, 4> kRedBgra = {0, 0, 255, 255};
  constexpr std::array<uint8_t, 4> kBlueBgra = {255, 0, 0, 255};

  auto make_resource = [&](GrSurfaceOrigin origin,
                           const std::array<uint8_t, 4>& row0_bgra,
                           const std::array<uint8_t, 4>& row1_bgra) {
    auto si = sii->CreateSharedImageForSoftwareCompositor(
        {viz::SinglePlaneFormat::kBGRA_8888, gfx::Size(1, 2),
         gfx::ColorSpace::CreateSRGB(), origin, kPremul_SkAlphaType,
         gpu::SHARED_IMAGE_USAGE_CPU_WRITE_ONLY, "Test"});
    {
      auto mapping = si->Map();
      EXPECT_TRUE(mapping);
      SkPixmap pixmap = mapping->GetSkPixmapForPlane(0);
      auto bytes = gfx::SkPixmapToWritableSpan(pixmap);
      bytes.first(4u).copy_from(row0_bgra);
      bytes.subspan(pixmap.rowBytes(), 4u).copy_from(row1_bgra);
    }
    return base::MakeRefCounted<ExportedCanvasResource>(
        std::move(si), gpu::SyncToken(),
        viz::TransferableResource::ResourceSource::kTest, gfx::HDRMetadata(),
        /*provider=*/nullptr, /*accelerated_raster=*/false,
        /*wait_sync_token=*/base::NullCallback(),
        /*release_callback=*/base::DoNothing(),
        /*use_legacy_external_canvas_resource_bitmap_path=*/false);
  };

  // Top-left source: row 0 = red, row 1 = blue -> preserved as-is.
  auto top_left_bitmap =
      make_resource(kTopLeft_GrSurfaceOrigin, kRedBgra, kBlueBgra)->Bitmap();
  ASSERT_NE(top_left_bitmap, nullptr);
  EXPECT_EQ(ImageOrientationEnum::kOriginTopLeft,
            top_left_bitmap->Orientation().Orientation());
  SkPixmap top_left_pixmap;
  ASSERT_TRUE(
      top_left_bitmap->PaintImageForCurrentFrame().GetSwSkImage()->peekPixels(
          &top_left_pixmap));
  EXPECT_EQ(SK_ColorRED, top_left_pixmap.getColor(0, 0));
  EXPECT_EQ(SK_ColorBLUE, top_left_pixmap.getColor(0, 1));

  // Bottom-left source: row 0 (bottom) = blue, row 1 (top) = red -> flipped to
  // top-left (row 0 = red, row 1 = blue) with kOriginTopLeft orientation.
  auto bottom_left_bitmap =
      make_resource(kBottomLeft_GrSurfaceOrigin, kBlueBgra, kRedBgra)->Bitmap();
  ASSERT_NE(bottom_left_bitmap, nullptr);
  EXPECT_EQ(ImageOrientationEnum::kOriginTopLeft,
            bottom_left_bitmap->Orientation().Orientation());
  SkPixmap bottom_left_pixmap;
  ASSERT_TRUE(bottom_left_bitmap->PaintImageForCurrentFrame()
                  .GetSwSkImage()
                  ->peekPixels(&bottom_left_pixmap));
  EXPECT_EQ(SK_ColorRED, bottom_left_pixmap.getColor(0, 0));
  EXPECT_EQ(SK_ColorBLUE, bottom_left_pixmap.getColor(0, 1));
}

}  // namespace blink
