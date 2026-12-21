// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chromeos/ash/experiences/arc/compat_mode/arc_resize_lock_shadow.h"

#include <memory>
#include <optional>

#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/compositor/layer.h"
#include "ui/compositor/layer_nine_patch.h"
#include "ui/decoration/decoration.h"
#include "ui/decoration/decoration_source.h"
#include "ui/gfx/color_palette.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/geometry/outsets.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/rounded_corners_f.h"
#include "ui/gfx/image/image_skia.h"

namespace arc {
namespace {

TEST(ArcResizeLockShadowTest, CreateAndLayerGeometry) {
  std::unique_ptr<ui::Decoration> decoration =
      ArcResizeLockShadow::Create(/*corner_radius=*/6);
  ArcResizeLockShadow* source = decoration->GetSourceAs<ArcResizeLockShadow>();
  ASSERT_TRUE(source);
  EXPECT_EQ("Decoration-ArcResizeLockShadow", decoration->name());
  EXPECT_EQ(6, source->corner_radius());
  EXPECT_EQ(6, source->thickness());
  EXPECT_EQ(SkColorSetA(gfx::kGoogleGrey900, 0x4D), source->color());

  decoration->SetRoundedCorners(gfx::RoundedCornersF(2));
  decoration->SetContentBounds(gfx::Rect(0, 0, 300, 200));
  EXPECT_EQ(gfx::Rect(-6, -6, 312, 212), decoration->layer()->bounds());

  ui::LayerNinePatch* border = decoration->decoration_layer_for_testing();
  ASSERT_TRUE(border);
  EXPECT_EQ(gfx::Rect(8, 8, 16, 16), border->border());

  decoration->SetContentBounds(gfx::Rect(0, 0, 400, 300));
  EXPECT_EQ(gfx::Rect(-6, -6, 412, 312), decoration->layer()->bounds());

  decoration->SetRoundedCorners(gfx::RoundedCornersF(12));
  EXPECT_EQ(gfx::Rect(18, 18, 36, 36), border->border());
}

TEST(ArcResizeLockShadowTest, DetailsAndNinePatchImage) {
  ArcResizeLockShadow source(/*corner_radius=*/16, /*thickness=*/6,
                             SkColorSetA(gfx::kGoogleGrey900, 0x4D));
  const std::optional<ui::decoration::DecorationSource::Details> details =
      source.GetDetails(gfx::Rect(0, 0, 300, 200), gfx::RoundedCornersF(12));
  ASSERT_TRUE(details.has_value());
  EXPECT_EQ(gfx::Outsets(6), details->appearance.margins);
  EXPECT_EQ(gfx::Insets(18), details->appearance.aperture_insets);
  EXPECT_EQ(gfx::Rect(12, 12, 276, 176), details->occlusion_rect);

  const SkBitmap* bitmap = details->appearance.nine_patch_image.bitmap();
  ASSERT_TRUE(bitmap);
  // Center aperture is clipped out, and outer border has 30% opacity baked in.
  EXPECT_EQ(SK_ColorTRANSPARENT,
            bitmap->getColor(details->appearance.aperture_insets.left(),
                             details->appearance.aperture_insets.top()));
  EXPECT_EQ(0x4Du, SkColorGetA(bitmap->getColor(
                       0, details->appearance.aperture_insets.top())));
}

TEST(ArcResizeLockShadowTest, CachesNinePatchImageByCornerRadius) {
  std::unique_ptr<ui::Decoration> unrounded =
      ArcResizeLockShadow::Create(/*corner_radius=*/6);
  std::unique_ptr<ui::Decoration> unrounded_same =
      ArcResizeLockShadow::Create(/*corner_radius=*/6);
  std::unique_ptr<ui::Decoration> rounded =
      ArcResizeLockShadow::Create(/*corner_radius=*/16);

  const gfx::Rect bounds(0, 0, 300, 200);
  const gfx::RoundedCornersF radii(12);
  const std::optional<ui::decoration::DecorationSource::Details>
      unrounded_details =
          unrounded->GetSourceAs<ArcResizeLockShadow>()->GetDetails(bounds,
                                                                    radii);
  const std::optional<ui::decoration::DecorationSource::Details>
      unrounded_same_details =
          unrounded_same->GetSourceAs<ArcResizeLockShadow>()->GetDetails(bounds,
                                                                         radii);
  const std::optional<ui::decoration::DecorationSource::Details>
      rounded_details = rounded->GetSourceAs<ArcResizeLockShadow>()->GetDetails(
          bounds, radii);
  ASSERT_TRUE(unrounded_details.has_value());
  ASSERT_TRUE(unrounded_same_details.has_value());
  ASSERT_TRUE(rounded_details.has_value());

  EXPECT_TRUE(
      unrounded_details->appearance.nine_patch_image.BackedBySameObjectAs(
          unrounded_same_details->appearance.nine_patch_image));
  EXPECT_FALSE(
      unrounded_details->appearance.nine_patch_image.BackedBySameObjectAs(
          rounded_details->appearance.nine_patch_image));
}

TEST(ArcResizeLockShadowTest, ApertureInsetsCoverOuterCornerRadius) {
  ArcResizeLockShadow source(/*corner_radius=*/16, /*thickness=*/6,
                             SkColorSetA(gfx::kGoogleGrey900, 0x4D));
  const std::optional<ui::decoration::DecorationSource::Details> details =
      source.GetDetails(gfx::Rect(0, 0, 300, 200),
                        gfx::RoundedCornersF(12, 12, 0, 0));
  ASSERT_TRUE(details.has_value());
  EXPECT_EQ(gfx::Insets::TLBR(18, 18, 16, 18),
            details->appearance.aperture_insets);
}

TEST(ArcResizeLockShadowTest, SmallBoundsReturnNullopt) {
  std::unique_ptr<ui::Decoration> decoration =
      ArcResizeLockShadow::Create(/*corner_radius=*/16);
  decoration->SetRoundedCorners(gfx::RoundedCornersF(12));
  decoration->SetContentBounds(gfx::Rect(0, 0, 10, 10));

  ArcResizeLockShadow* source = decoration->GetSourceAs<ArcResizeLockShadow>();
  EXPECT_FALSE(
      source->GetDetails(gfx::Rect(0, 0, 10, 10), gfx::RoundedCornersF(5))
          .has_value());
  EXPECT_FALSE(decoration->decoration_layer_for_testing()->visible());
}

}  // namespace
}  // namespace arc
