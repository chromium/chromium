// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/profiles/profile_avatar_icon_util.h"

#include "base/memory/ref_counted_memory.h"
#include "base/test/bind.h"
#include "base/threading/thread.h"
#include "build/build_config.h"
#include "chrome/grit/theme_resources.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColor.h"
#include "third_party/skia/include/core/SkPixelRef.h"
#include "third_party/skia/include/core/SkRect.h"
#include "ui/base/resource/resource_bundle.h"
#include "ui/base/resource/resource_scale_factor.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/image/image_skia.h"
#include "ui/gfx/image/image_skia_rep.h"
#include "ui/gfx/image/image_skia_source.h"
#include "ui/gfx/image/image_unittest_util.h"

#if BUILDFLAG(IS_WIN)
#include <algorithm>

#include "base/win/windows_version.h"
#endif

namespace {

// Helper function to check that the image is sized properly
// and supports multiple pixel densities.
void VerifyScaling(gfx::Image& image, gfx::Size& size) {
  gfx::Size canvas_size(100, 100);
  gfx::Canvas canvas(canvas_size, 1.0f, false);
  gfx::Canvas canvas2(canvas_size, 2.0f, false);

  ASSERT_FALSE(gfx::test::IsEmpty(image));
  EXPECT_EQ(image.Size(), size);

  gfx::ImageSkia image_skia = *image.ToImageSkia();
  canvas.DrawImageInt(image_skia, 15, 10);
  EXPECT_TRUE(image.ToImageSkia()->HasRepresentation(1.0f));

  canvas2.DrawImageInt(image_skia, 15, 10);
  EXPECT_TRUE(image.ToImageSkia()->HasRepresentation(2.0f));
}

TEST(ProfileInfoUtilTest, SizedMenuIcon) {
  gfx::Image rect_picture(gfx::test::CreateImage(100, 50));

  gfx::Size size(30, 20);
  gfx::Image result =
      profiles::GetSizedAvatarIcon(rect_picture, size.width(), size.height());

  VerifyScaling(result, size);
}

gfx::Image RenderToolbarIcon(const gfx::Image& photo) {
  return profiles::GetSizedAvatarIcon(photo, 24, 24, profiles::SHAPE_CIRCLE);
}

TEST(AvatarThumbnailTest, ColdPhotoPreservesPixelsAndFullSizeAccess) {
  ui::test::ScopedSetSupportedResourceScaleFactors scales(
      {ui::k100Percent, ui::k200Percent});
  for (int height : {256, 144}) {
    SCOPED_TRACE(height);
    SkBitmap bitmap = gfx::test::CreateBitmap(256, height, SK_ColorTRANSPARENT);
    bitmap.erase(SK_ColorBLUE, SkIRect::MakeXYWH(17, 29, 103, 77));
    auto png = gfx::Image::CreateFrom1xBitmap(bitmap).As1xPNGBytes();
    gfx::Image cached = gfx::Image::CreateFrom1xPNGBytes(png);
    const gfx::Image icon = RenderToolbarIcon(cached);
    const gfx::Image expected =
        RenderToolbarIcon(gfx::Image::CreateFrom1xBitmap(bitmap));
    for (float scale : {1.f, 1.25f, 1.5f, 2.f}) {
      SCOPED_TRACE(scale);
      const auto& actual = icon.ToImageSkia()->GetRepresentation(scale);
      EXPECT_EQ(scale, actual.scale());
      EXPECT_TRUE(gfx::test::AreBitmapsEqual(
          expected.ToImageSkia()->GetRepresentation(scale).GetBitmap(),
          actual.GetBitmap()));
    }
    EXPECT_FALSE(cached.HasRepresentation(gfx::Image::kImageRepSkia));
    EXPECT_TRUE(gfx::test::AreBitmapsEqual(bitmap, *cached.ToSkBitmap()));
  }
}

TEST(AvatarThumbnailTest, DoesNotEvictOrPinAnAlreadyDecodedPhoto) {
  sk_sp<SkPixelRef> pixels;
  gfx::Image icon;
  ui::ImageModel model;
  {
    const gfx::Image photo =
        gfx::Image::CreateFrom1xBitmap(gfx::test::CreateBitmap(256));
    pixels = sk_ref_sp(photo.ToSkBitmap()->pixelRef());
    icon = RenderToolbarIcon(photo);
    model = profiles::GetSizedAvatarImageModel(ui::ImageModel::FromImage(photo),
                                               18);
    EXPECT_EQ(pixels.get(), photo.ToSkBitmap()->pixelRef());
  }
  EXPECT_TRUE(pixels->unique());
  EXPECT_EQ(gfx::Size(24, 24), icon.Size());
  EXPECT_EQ(gfx::Size(18, 18), model.Size());
}

TEST(AvatarThumbnailTest, PortraitKeepsOnlyTheVisibleRows) {
  sk_sp<SkPixelRef> pixels;
  gfx::Image circle;
  gfx::Image square;
  {
    SkBitmap bitmap = gfx::test::CreateBitmap(24, 144, SK_ColorGREEN);
    bitmap.erase(SK_ColorRED, SkIRect::MakeXYWH(0, 120, 24, 24));
    pixels = sk_ref_sp(bitmap.pixelRef());
    const auto photo = gfx::Image::CreateFrom1xBitmap(bitmap);
    circle = RenderToolbarIcon(photo);
    square = profiles::GetSizedAvatarIcon(photo, 24, 24);
  }
  EXPECT_TRUE(pixels->unique());
  EXPECT_EQ(SK_ColorRED, circle.AsBitmap().getColor(12, 12));
  EXPECT_EQ(SK_ColorGREEN, square.AsBitmap().getColor(12, 12));
}

TEST(AvatarThumbnailTest, CanHandTheSizedImageToAnotherSequence) {
  auto icon = RenderToolbarIcon(gfx::test::CreateImage(128, 128, SK_ColorBLUE))
                  .AsImageSkia();
  base::Thread reader("Read avatar");
  ASSERT_TRUE(reader.Start());
  SkColor center = SK_ColorTRANSPARENT;
  reader.task_runner()->PostTask(
      FROM_HERE, base::BindLambdaForTesting([&] {
        center = icon.GetRepresentation(1.25f).GetBitmap().getColor(15, 15);
      }));
  reader.FlushForTesting();
  EXPECT_EQ(SK_ColorBLUE, center);
}

TEST(AvatarThumbnailTest, EmptySourceDoesNotProduceAThumbnail) {
  class EmptySource : public gfx::ImageSkiaSource {
   public:
    gfx::ImageSkiaRep GetImageForScale(float) override { return {}; }
  };
  EXPECT_TRUE(RenderToolbarIcon(gfx::Image()).IsEmpty());
  const auto empty = ui::ImageModel::FromImageSkia(
      gfx::ImageSkia(std::make_unique<EmptySource>(), gfx::Size(128, 128)));
  const auto result = profiles::GetSizedAvatarImageModel(empty, 24);
  EXPECT_TRUE(result.IsEmpty());
  EXPECT_TRUE(result.Rasterize(nullptr).GetRepresentation(1.25f).is_null());
}

TEST(ProfileInfoUtilTest, WebUIIcon) {
  gfx::Image rect_picture(gfx::test::CreateImage(100, 50));
  gfx::Size size(profiles::kAvatarIconSize, profiles::kAvatarIconSize);
  gfx::Image result = profiles::GetAvatarIconForWebUI(rect_picture);

  VerifyScaling(result, size);
}

TEST(ProfileInfoUtilTest, TitleBarIcon) {
  int width = 100;
  int height = 40;

  // Test that an avatar icon isn't changed.
  const gfx::Image& profile_image(
      ui::ResourceBundle::GetSharedInstance().GetImageNamed(
          IDR_PROFILE_AVATAR_26));
  gfx::Image result =
      profiles::GetAvatarIconForTitleBar(profile_image, width, height);
  EXPECT_FALSE(gfx::test::IsEmpty(result));
  EXPECT_TRUE(gfx::test::AreImagesEqual(profile_image, result));
}

// The indices of the removed legacy avatar icons, below the placeholder avatar
// index, are not valid default avatar indices.
TEST(ProfileInfoUtilTest, LegacyAvatarIndicesAreInvalid) {
  const size_t placeholder_index = profiles::GetPlaceholderAvatarIndex();
  for (size_t i = 0; i < placeholder_index; ++i) {
    SCOPED_TRACE(i);
    EXPECT_FALSE(profiles::IsDefaultAvatarIconIndex(i));
    EXPECT_EQ(placeholder_index,
              profiles::GetSanitizedAvatarIndex(static_cast<int>(i)));
  }

  size_t icon_index = 0;
  EXPECT_FALSE(profiles::IsDefaultAvatarIconUrl(
      "chrome://theme/IDR_PROFILE_AVATAR_0", &icon_index));
  EXPECT_FALSE(profiles::IsDefaultAvatarIconUrl(
      "chrome://theme/IDR_PROFILE_AVATAR_25", &icon_index));
  EXPECT_EQ(placeholder_index, profiles::GetSanitizedAvatarIndex(0));

  EXPECT_TRUE(
      profiles::IsLegacyAvatarIconUrl("chrome://theme/IDR_PROFILE_AVATAR_0"));
  EXPECT_TRUE(
      profiles::IsLegacyAvatarIconUrl("chrome://theme/IDR_PROFILE_AVATAR_25"));
  EXPECT_FALSE(profiles::IsLegacyAvatarIconUrl(
      profiles::GetDefaultAvatarIconUrl(placeholder_index)));
  // Unknown indices beyond the known avatars are not legacy.
  EXPECT_FALSE(
      profiles::IsLegacyAvatarIconUrl("chrome://theme/IDR_PROFILE_AVATAR_999"));
  EXPECT_FALSE(profiles::IsLegacyAvatarIconUrl("chrome://theme/IDR_FOO_0"));
  EXPECT_FALSE(profiles::IsLegacyAvatarIconUrl(""));
}

TEST(ProfileInfoUtilTest, ValidAvatarIndices) {
  const size_t placeholder_index = profiles::GetPlaceholderAvatarIndex();
  for (size_t i = placeholder_index; i < profiles::GetDefaultAvatarIconCount();
       ++i) {
    SCOPED_TRACE(i);
    EXPECT_TRUE(profiles::IsDefaultAvatarIconIndex(i));
    EXPECT_EQ(i, profiles::GetSanitizedAvatarIndex(static_cast<int>(i)));

    size_t icon_index = 0;
    EXPECT_TRUE(profiles::IsDefaultAvatarIconUrl(
        profiles::GetDefaultAvatarIconUrl(i), &icon_index));
    EXPECT_EQ(i, icon_index);
  }

  EXPECT_FALSE(profiles::IsDefaultAvatarIconIndex(
      profiles::GetDefaultAvatarIconCount()));
  EXPECT_EQ(placeholder_index, profiles::GetSanitizedAvatarIndex(-1));
}

#if BUILDFLAG(IS_WIN)
TEST(ProfileInfoUtilTest, GetBadgedWinIconBitmapForAvatarHandlesNonSquare) {
  SkBitmap app_icon;
  app_icon.allocN32Pixels(profiles::kShortcutIconSizeWin,
                          profiles::kShortcutIconSizeWin);
  app_icon.eraseColor(SK_ColorBLUE);

  // Paint the outer non-square margins green and the centered square red so
  // pixel checks prove center-cropping rather than stretching or letterboxing.
  auto make_avatar = [](int width, int height) {
    SkBitmap bitmap;
    bitmap.allocN32Pixels(width, height);
    bitmap.eraseColor(SK_ColorGREEN);
    const int side = std::min(width, height);
    bitmap.erase(
        SK_ColorRED,
        SkIRect::MakeXYWH((width - side) / 2, (height - side) / 2, side, side));
    return bitmap;
  };

  const int badge_size = profiles::kProfileAvatarBadgeSizeWin;
  const int cutout_left = app_icon.width() - badge_size;
  const int cutout_top = base::win::GetVersion() >= base::win::Version::WIN11
                             ? 0
                             : app_icon.height() - badge_size;

  constexpr struct {
    int width;
    int height;
  } kTestCases[] = {{64, 64}, {64, 128}, {128, 64}};

  for (const auto& [width, height] : kTestCases) {
    SCOPED_TRACE(testing::Message() << width << "x" << height);
    SkBitmap badged = profiles::GetBadgedWinIconBitmapForAvatar(
        app_icon, make_avatar(width, height));
    ASSERT_EQ(badged.width(), app_icon.width());
    ASSERT_EQ(badged.height(), app_icon.height());

    // Center, left-interior, and top-interior of the circular cutout should all
    // come from the centered red square (not green margins or blue background).
    EXPECT_EQ(badged.getColor(cutout_left + badge_size / 2,
                              cutout_top + badge_size / 2),
              SK_ColorRED);
    EXPECT_EQ(badged.getColor(cutout_left + 3, cutout_top + badge_size / 2),
              SK_ColorRED);
    EXPECT_EQ(badged.getColor(cutout_left + badge_size / 2, cutout_top + 3),
              SK_ColorRED);
    // Corner outside the circular clip remains the blue app icon.
    EXPECT_EQ(badged.getColor(cutout_left, cutout_top), SK_ColorBLUE);
  }

  // An empty avatar should return the unbadged app icon unchanged.
  SkBitmap unbadged =
      profiles::GetBadgedWinIconBitmapForAvatar(app_icon, SkBitmap());
  EXPECT_TRUE(gfx::test::AreBitmapsEqual(unbadged, app_icon));
}
#endif  // BUILDFLAG(IS_WIN)

}  // namespace
