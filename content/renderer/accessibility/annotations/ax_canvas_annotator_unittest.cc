// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/renderer/accessibility/annotations/ax_canvas_annotator.h"

#include <optional>

#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColor.h"
#include "third_party/skia/include/core/SkColorSpace.h"
#include "third_party/skia/include/core/SkImageInfo.h"
#include "third_party/skia/include/core/SkRect.h"
#include "third_party/skia/include/core/SkRefCnt.h"

namespace content {

TEST(AXCanvasAnnotatorBitmapTest,
     ConvertToBitmapN32AndResizeEncodesLinearFloat16ToSrgb) {
  // Linear-sRGB F16 mid-gray (0.25 linear -> ~0.537 sRGB, ~137) must convert
  // to sRGB N32 rather than raw linear values (~64). Write 0.25 into an
  // untagged F16 buffer first so `erase()` does not sRGB-decode the input, then
  // tag those pixels as linear sRGB.
  SkBitmap f16_bitmap;
  ASSERT_TRUE(f16_bitmap.tryAllocPixels(
      SkImageInfo::Make(4, 4, kRGBA_F16_SkColorType, kPremul_SkAlphaType)));
  f16_bitmap.erase(SkColor4f{0.25f, 0.25f, 0.25f, 1.0f}, f16_bitmap.bounds());
  f16_bitmap.setColorSpace(SkColorSpace::MakeSRGBLinear());

  std::optional<SkBitmap> converted =
      AXCanvasAnnotator::ConvertToBitmapN32AndResizeForTesting(f16_bitmap);
  ASSERT_TRUE(converted.has_value());
  EXPECT_EQ(converted->colorType(), kN32_SkColorType);
  EXPECT_EQ(converted->rowBytes(), converted->info().minRowBytes());
  EXPECT_GT(SkColorGetR(converted->getColor(0, 0)), 120u);
}

TEST(AXCanvasAnnotatorBitmapTest,
     ConvertToBitmapN32AndResizeEncodesLinearN32ToSrgb) {
  // Write raw byte value 64 (~0.25) into an untagged N32 buffer first because
  // `eraseColor()` interprets `SkColor` as sRGB and would auto-decode it into
  // ~13 if called directly on a linear-sRGB bitmap.
  SkBitmap n32_bitmap;
  ASSERT_TRUE(n32_bitmap.tryAllocPixels(SkImageInfo::MakeN32Premul(4, 4)));
  n32_bitmap.eraseColor(SkColorSetARGB(255, 64, 64, 64));
  n32_bitmap.setColorSpace(SkColorSpace::MakeSRGBLinear());

  std::optional<SkBitmap> converted =
      AXCanvasAnnotator::ConvertToBitmapN32AndResizeForTesting(n32_bitmap);
  ASSERT_TRUE(converted.has_value());
  ASSERT_NE(converted->colorSpace(), nullptr);
  EXPECT_TRUE(converted->colorSpace()->isSRGB());
  EXPECT_GT(SkColorGetR(converted->getColor(0, 0)), 120u);
}

TEST(AXCanvasAnnotatorBitmapTest,
     ConvertToBitmapN32AndResizePreservesDisplayP3N32) {
  sk_sp<SkColorSpace> display_p3 =
      SkColorSpace::MakeRGB(SkNamedTransferFn::kSRGB, SkNamedGamut::kDisplayP3);
  SkBitmap p3_bitmap;
  ASSERT_TRUE(
      p3_bitmap.tryAllocPixels(SkImageInfo::MakeN32Premul(4, 4, display_p3)));
  p3_bitmap.eraseColor(SkColorSetARGB(255, 100, 120, 140));
  const void* original_pixels = p3_bitmap.getPixels();

  std::optional<SkBitmap> result =
      AXCanvasAnnotator::ConvertToBitmapN32AndResizeForTesting(p3_bitmap);
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result->getPixels(), original_pixels);
}

TEST(AXCanvasAnnotatorBitmapTest,
     ConvertToBitmapN32AndResizeRepacksRowPadding) {
  constexpr SkColor kExpectedColor = SkColorSetARGB(255, 12, 34, 56);
  SkBitmap parent;
  ASSERT_TRUE(parent.tryAllocPixels(SkImageInfo::MakeN32Premul(8, 4)));
  parent.eraseColor(kExpectedColor);
  SkBitmap padded;
  ASSERT_TRUE(parent.extractSubset(&padded, SkIRect::MakeWH(4, 4)));

  std::optional<SkBitmap> repacked =
      AXCanvasAnnotator::ConvertToBitmapN32AndResizeForTesting(padded);
  ASSERT_TRUE(repacked.has_value());
  EXPECT_EQ(repacked->rowBytes(), repacked->info().minRowBytes());
  EXPECT_EQ(repacked->getColor(0, 0), kExpectedColor);
}

TEST(AXCanvasAnnotatorBitmapTest,
     ConvertToBitmapN32AndResizeConvertsUnpremulToPremul) {
  SkBitmap unpremul;
  ASSERT_TRUE(unpremul.tryAllocPixels(
      SkImageInfo::MakeN32(4, 4, kUnpremul_SkAlphaType)));
  unpremul.eraseColor(SkColorSetARGB(128, 200, 100, 50));

  std::optional<SkBitmap> converted =
      AXCanvasAnnotator::ConvertToBitmapN32AndResizeForTesting(unpremul);
  ASSERT_TRUE(converted.has_value());
  EXPECT_EQ(converted->alphaType(), kPremul_SkAlphaType);
}

TEST(AXCanvasAnnotatorBitmapTest,
     ConvertToBitmapN32AndResizeDownsamplesOversizedBitmap) {
  SkBitmap oversized;
  ASSERT_TRUE(oversized.tryAllocPixels(SkImageInfo::MakeN32Premul(4096, 2)));
  oversized.eraseColor(SK_ColorWHITE);

  std::optional<SkBitmap> resized =
      AXCanvasAnnotator::ConvertToBitmapN32AndResizeForTesting(oversized);
  ASSERT_TRUE(resized.has_value());
  EXPECT_EQ(resized->width(), 2048);
  EXPECT_EQ(resized->height(), 1);
  EXPECT_EQ(resized->rowBytes(), resized->info().minRowBytes());
}

}  // namespace content
