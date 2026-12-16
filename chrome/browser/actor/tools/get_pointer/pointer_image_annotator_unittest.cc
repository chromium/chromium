// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/tools/get_pointer/pointer_image_annotator.h"

#include <stddef.h>
#include <stdint.h>

#include <cmath>
#include <limits>
#include <optional>
#include <vector>

#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/task/thread_pool.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "chrome/browser/actor/tools/get_pointer/pointer_snapshot.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/gfx/codec/jpeg_codec.h"
#include "ui/gfx/geometry/point_f.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/rect_f.h"

namespace actor {
namespace {

// A 2x viewport of 400x300 DIPs, filled with a flat blue.
constexpr float kScaleFactor = 2.0f;
constexpr SkColor kPageColor = SkColorSetRGB(0x20, 0x60, 0xE0);

SkBitmap MakeViewport() {
  SkBitmap bitmap;
  bitmap.allocN32Pixels(800, 600, /*isOpaque=*/true);
  bitmap.eraseColor(kPageColor);
  return bitmap;
}

SkBitmap Decode(const std::vector<uint8_t>& jpeg) {
  SkBitmap bitmap = gfx::JPEGCodec::Decode(jpeg);
  EXPECT_FALSE(bitmap.isNull());
  return bitmap;
}

// JPEG is lossy, and the marks are antialiased, so classify colors loosely.
bool IsReddish(SkColor c) {
  return SkColorGetR(c) > 180 && SkColorGetG(c) < 100 && SkColorGetB(c) < 100;
}
bool IsWhitish(SkColor c) {
  return SkColorGetR(c) > 200 && SkColorGetG(c) > 200 && SkColorGetB(c) > 200;
}
// The halo is a thin white ring over the page; antialiasing and JPEG leave it
// a pale blue, lighter than the page and not red.
bool IsLightened(SkColor c) {
  return SkColorGetR(c) > 100 && SkColorGetG(c) > 130;
}
bool IsPageColor(SkColor c) {
  return SkColorGetR(c) < 80 && SkColorGetG(c) > 60 && SkColorGetG(c) < 140 &&
         SkColorGetB(c) > 180;
}

int CountReddish(const SkBitmap& image, const gfx::Rect& rect) {
  int count = 0;
  for (int y = rect.y(); y < rect.bottom(); ++y) {
    for (int x = rect.x(); x < rect.right(); ++x) {
      count += IsReddish(image.getColor(x, y));
    }
  }
  return count;
}

TEST(PointerImageAnnotatorTest, CropsToDevicePixelsAndMarksThePoint) {
  // Crop (50, 40)-(250, 140) DIP, i.e. 400x200 px; the point at (150, 90)
  // DIP is its center, (200, 100) px.
  const gfx::PointF point(150, 90);
  std::optional<std::vector<uint8_t>> jpeg =
      AnnotatePointerImage(MakeViewport(), gfx::Rect(50, 40, 200, 100),
                           base::span_from_ref(point), kScaleFactor);
  ASSERT_TRUE(jpeg);
  const SkBitmap image = Decode(*jpeg);
  EXPECT_EQ(image.width(), 400);
  EXPECT_EQ(image.height(), 200);

  // The crosshair's arms are red out to 24 DIP = 48 px from the point; the
  // ring is at 14 DIP = 28 px with a white halo just outside it, visible
  // between the arms.
  EXPECT_TRUE(IsReddish(image.getColor(200, 100)));
  EXPECT_TRUE(IsReddish(image.getColor(240, 100)));
  EXPECT_TRUE(IsReddish(image.getColor(200, 60)));
  EXPECT_TRUE(IsLightened(image.getColor(200 + 22, 100 + 22)));
  // Away from the mark the page shows through unchanged.
  EXPECT_TRUE(IsPageColor(image.getColor(20, 20)));
  EXPECT_TRUE(IsPageColor(image.getColor(380, 180)));
  // A single point gets no badge: below the ring is still page.
  EXPECT_TRUE(IsPageColor(image.getColor(200, 100 + 58)));
}

// Several points get numbered badges. Runs on the thread pool, as the tool
// will.
TEST(PointerImageAnnotatorTest, SeveralPointsGetBadgesOffTheUiThread) {
  base::test::TaskEnvironment task_environment;
  const std::vector<gfx::PointF> points = {{100, 80}, {300, 200}};
  base::test::TestFuture<std::optional<std::vector<uint8_t>>> future;
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE,
      base::BindOnce(&AnnotatePointerImage, MakeViewport(),
                     gfx::Rect(0, 0, 400, 300), points, kScaleFactor),
      future.GetCallback());
  ASSERT_TRUE(future.Get());
  const SkBitmap image = Decode(*future.Get());
  EXPECT_EQ(image.width(), 800);
  EXPECT_EQ(image.height(), 600);

  // Each point is marked and has a white badge 18 DIP below it, 22 DIP tall,
  // with its number in red in the middle.
  for (const gfx::PointF& point : points) {
    const int x = point.x() * kScaleFactor;
    const int y = point.y() * kScaleFactor;
    EXPECT_TRUE(IsReddish(image.getColor(x, y))) << point.ToString();
    EXPECT_TRUE(IsWhitish(image.getColor(x - 15, y + 40))) << point.ToString();
    EXPECT_TRUE(IsWhitish(image.getColor(x + 15, y + 40))) << point.ToString();
    EXPECT_GT(CountReddish(image, gfx::Rect(x - 15, y + 36, 30, 44)), 0)
        << point.ToString();
  }
}

TEST(PointerImageAnnotatorTest, CropIsClippedToTheViewport) {
  // A crop running off the bottom right is cut to the part inside; one
  // entirely outside, or an empty one, gives nothing.
  const gfx::PointF point(390, 290);
  std::optional<std::vector<uint8_t>> jpeg =
      AnnotatePointerImage(MakeViewport(), gfx::Rect(300, 250, 200, 100),
                           base::span_from_ref(point), kScaleFactor);
  ASSERT_TRUE(jpeg);
  const SkBitmap image = Decode(*jpeg);
  EXPECT_EQ(image.width(), 200);
  EXPECT_EQ(image.height(), 100);
  EXPECT_TRUE(IsReddish(image.getColor(180, 80)));

  EXPECT_FALSE(AnnotatePointerImage(MakeViewport(),
                                    gfx::Rect(450, 350, 100, 100),
                                    base::span_from_ref(point), kScaleFactor));
  EXPECT_FALSE(AnnotatePointerImage(MakeViewport(), gfx::Rect(),
                                    base::span_from_ref(point), kScaleFactor));
  EXPECT_FALSE(AnnotatePointerImage(SkBitmap(), gfx::Rect(0, 0, 10, 10),
                                    base::span_from_ref(point), kScaleFactor));
}

// A badge that would run off the bottom of the image goes above its point
// instead, and a point that is not a number is left out.
TEST(PointerImageAnnotatorTest, BadgeStaysInsideTheImage) {
  const std::vector<gfx::PointF> points = {
      {100, 290}, {300, 100}, {std::nanf(""), 50}};
  std::optional<std::vector<uint8_t>> jpeg = AnnotatePointerImage(
      MakeViewport(), gfx::Rect(0, 0, 400, 300), points, kScaleFactor);
  ASSERT_TRUE(jpeg);
  const SkBitmap image = Decode(*jpeg);

  // The first point is 10 DIP from the bottom. Its badge, 22 DIP tall and
  // 18 DIP away, is above it: 36 to 80 px up.
  const int x = 200;
  const int y = 580;
  EXPECT_TRUE(IsWhitish(image.getColor(x - 15, y - 76)));
  EXPECT_TRUE(IsWhitish(image.getColor(x + 15, y - 76)));
  EXPECT_GT(CountReddish(image, gfx::Rect(x - 15, y - 80, 30, 44)), 0);
}

TEST(PointerImageAnnotatorTest, BadScaleGivesNothing) {
  const gfx::PointF point(5, 5);
  for (float scale_factor :
       {0.0f, -1.0f, std::nanf(""), std::numeric_limits<float>::infinity()}) {
    EXPECT_FALSE(AnnotatePointerImage(MakeViewport(), gfx::Rect(0, 0, 10, 10),
                                      base::span_from_ref(point), scale_factor))
        << scale_factor;
  }
}

TEST(PointerImageAnnotatorTest, StackLabeledPointerImagesStacksVertically) {
  auto encode_solid = [](int width, int height, SkColor color) {
    SkBitmap bmp;
    bmp.allocN32Pixels(width, height, /*isOpaque=*/true);
    bmp.eraseColor(color);
    return *gfx::JPEGCodec::Encode(bmp, 90);
  };
  const std::vector<uint8_t> blue_jpeg = encode_solid(400, 200, kPageColor);
  const SkColor kGreen = SkColorSetRGB(0x20, 0xC0, 0x40);
  const std::vector<uint8_t> green_jpeg = encode_solid(300, 160, kGreen);

  const std::vector<LabeledPointerImage> inputs = {
      {.label = "1. this", .jpeg = blue_jpeg, .scale_factor = kScaleFactor},
      {.label = "2. that", .jpeg = green_jpeg, .scale_factor = kScaleFactor},
  };
  std::optional<std::vector<uint8_t>> stacked_jpeg =
      StackLabeledPointerImages(inputs);
  ASSERT_TRUE(stacked_jpeg);
  const SkBitmap image = Decode(*stacked_jpeg);

  // At 2x scale: header is 52 px, separator is 4 px.
  constexpr int kHeaderPx = 52;
  constexpr int kSeparatorPx = 4;
  EXPECT_EQ(image.width(), 400);
  EXPECT_EQ(image.height(), kHeaderPx + 200 + kSeparatorPx + kHeaderPx + 160);

  // First header is white with red label text; first crop is blue.
  EXPECT_TRUE(IsWhitish(image.getColor(380, 10)));
  EXPECT_GT(CountReddish(image, gfx::Rect(0, 0, 200, kHeaderPx)), 0);
  EXPECT_TRUE(IsPageColor(image.getColor(200, kHeaderPx + 100)));

  // Second header is white with red label text; second crop is green.
  const int second_header_y = kHeaderPx + 200 + kSeparatorPx;
  EXPECT_TRUE(IsWhitish(image.getColor(380, second_header_y + 10)));
  EXPECT_GT(CountReddish(image, gfx::Rect(0, second_header_y, 200, kHeaderPx)),
            0);
  const SkColor second_crop_pixel =
      image.getColor(150, second_header_y + kHeaderPx + 80);
  EXPECT_GT(SkColorGetG(second_crop_pixel), 150);
  EXPECT_LT(SkColorGetR(second_crop_pixel), 80);
}

TEST(PointerImageAnnotatorTest, StackLabeledPointerImagesRejectsInvalidInput) {
  EXPECT_FALSE(StackLabeledPointerImages({}));

  const std::vector<uint8_t> garbage = {1, 2, 3};
  const LabeledPointerImage bad_jpeg = {
      .label = "1. this", .jpeg = garbage, .scale_factor = 1.0f};
  EXPECT_FALSE(StackLabeledPointerImages(base::span_from_ref(bad_jpeg)));

  SkBitmap bmp;
  bmp.allocN32Pixels(20, 20, /*isOpaque=*/true);
  bmp.eraseColor(kPageColor);
  const std::vector<uint8_t> valid_jpeg = *gfx::JPEGCodec::Encode(bmp, 90);
  for (float bad_scale : {0.0f, -1.0f, 101.0f, std::nanf(""),
                          std::numeric_limits<float>::infinity()}) {
    const LabeledPointerImage bad = {
        .label = "1. this", .jpeg = valid_jpeg, .scale_factor = bad_scale};
    EXPECT_FALSE(StackLabeledPointerImages(base::span_from_ref(bad)))
        << bad_scale;
  }

  // More than `kMaxPointerSnapshotsPerResult` images exceeds the stack count
  // bound.
  std::vector<LabeledPointerImage> too_many;
  for (size_t i = 0; i <= kMaxPointerSnapshotsPerResult; ++i) {
    too_many.push_back(
        {.label = "1. this", .jpeg = valid_jpeg, .scale_factor = 1.0f});
  }
  EXPECT_FALSE(StackLabeledPointerImages(too_many));

  // Total stacked height above 8192 px exceeds the pixel-height bound.
  SkBitmap tall_bmp;
  tall_bmp.allocN32Pixels(20, 2100, /*isOpaque=*/true);
  tall_bmp.eraseColor(kPageColor);
  const std::vector<uint8_t> tall_jpeg = *gfx::JPEGCodec::Encode(tall_bmp, 90);
  const std::vector<LabeledPointerImage> too_tall = {
      {.label = "1. this", .jpeg = tall_jpeg, .scale_factor = 1.0f},
      {.label = "2. that", .jpeg = tall_jpeg, .scale_factor = 1.0f},
      {.label = "3. here", .jpeg = tall_jpeg, .scale_factor = 1.0f},
      {.label = "4. there", .jpeg = tall_jpeg, .scale_factor = 1.0f},
  };
  EXPECT_FALSE(StackLabeledPointerImages(too_tall));
}

TEST(PointerImageAnnotatorTest,
     AnnotatePointerAreaImageDrawsRoundedBoxAndRejectsInvalidArea) {
  const gfx::Rect crop_dip(50, 40, 200, 100);
  const gfx::RectF area_dip(100, 60, 100, 60);
  std::optional<std::vector<uint8_t>> jpeg = AnnotatePointerAreaImage(
      MakeViewport(), crop_dip, area_dip, kScaleFactor);
  ASSERT_TRUE(jpeg);

  const SkBitmap image = Decode(*jpeg);
  EXPECT_EQ(image.width(), 400);
  EXPECT_EQ(image.height(), 200);
  // Center stays untouched page color (no crosshair at the centroid).
  EXPECT_TRUE(IsPageColor(image.getColor(200, 100)));
  // Box edges at x=[100,300], y=[40,160] px are drawn in red with white halo.
  EXPECT_GT(CountReddish(image, gfx::Rect(195, 36, 10, 8)), 0);
  EXPECT_GT(CountReddish(image, gfx::Rect(195, 156, 10, 8)), 0);
  EXPECT_GT(CountReddish(image, gfx::Rect(96, 95, 8, 10)), 0);
  EXPECT_GT(CountReddish(image, gfx::Rect(296, 95, 8, 10)), 0);
  EXPECT_TRUE(IsLightened(image.getColor(200, 43)));
  EXPECT_TRUE(IsLightened(image.getColor(200, 37)));

  EXPECT_FALSE(AnnotatePointerAreaImage(MakeViewport(), crop_dip, gfx::RectF(),
                                        kScaleFactor));
  EXPECT_FALSE(AnnotatePointerAreaImage(MakeViewport(), crop_dip,
                                        gfx::RectF(100, 60, std::nanf(""), 60),
                                        kScaleFactor));
  // Area outside the crop returns nullopt instead of clamping to an edge.
  EXPECT_FALSE(AnnotatePointerAreaImage(
      MakeViewport(), crop_dip, gfx::RectF(10, 10, 20, 20), kScaleFactor));
  // Crop smaller than twice the halo padding returns nullopt.
  EXPECT_FALSE(AnnotatePointerAreaImage(MakeViewport(), gfx::Rect(0, 0, 3, 3),
                                        gfx::RectF(0, 0, 3, 3), kScaleFactor));
}

TEST(PointerImageAnnotatorTest,
     AnnotatePointerAreaImageRendersEdgeClippedThinScrub) {
  const gfx::Rect crop_dip(50, 0, 200, 100);
  // 1-DIP horizontal scrub hugging the top edge inside the 2-DIP halo pad.
  const gfx::RectF thin_edge_scrub(100, 0.5f, 80, 1.0f);
  std::optional<std::vector<uint8_t>> jpeg = AnnotatePointerAreaImage(
      MakeViewport(), crop_dip, thin_edge_scrub, kScaleFactor);
  ASSERT_TRUE(jpeg);

  const SkBitmap image = Decode(*jpeg);
  EXPECT_EQ(image.width(), 400);
  EXPECT_EQ(image.height(), 200);
  EXPECT_GT(CountReddish(image, gfx::Rect(100, 0, 160, 16)), 0);
  EXPECT_TRUE(IsPageColor(image.getColor(200, 100)));
}

TEST(PointerImageAnnotatorTest,
     AnnotatePointerAreaImageDownscalesTallAreaCropsProportionally) {
  // 800x800 DIP viewport at 3x scale = 2400x2400 px, exceeding 1440 px height.
  constexpr float kHiDpiScale = 3.0f;
  SkBitmap viewport;
  viewport.allocN32Pixels(2400, 2400, /*isOpaque=*/true);
  viewport.eraseColor(kPageColor);

  const gfx::Rect crop_dip(0, 0, 400, 800);
  const gfx::RectF area_dip(100, 100, 200, 600);
  std::optional<std::vector<uint8_t>> jpeg =
      AnnotatePointerAreaImage(viewport, crop_dip, area_dip, kHiDpiScale);
  ASSERT_TRUE(jpeg);

  const SkBitmap image = Decode(*jpeg);
  EXPECT_EQ(image.height(), 1440);
  // Aspect ratio 1:2 (1200x2400 -> 720x1440).
  EXPECT_EQ(image.width(), 720);
  EXPECT_GT(CountReddish(image, gfx::Rect(150, 150, 420, 40)), 0);
  EXPECT_TRUE(IsPageColor(image.getColor(360, 720)));
}

}  // namespace
}  // namespace actor
