// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/platform/graphics/static_bitmap_image_transform.h"

#include <memory>
#include <utility>

#include "base/containers/span.h"
#include "base/functional/callback_helpers.h"
#include "base/test/null_task_runner.h"
#include "base/test/task_environment.h"
#include "cc/test/fake_paint_image_generator.h"
#include "components/viz/test/test_context_provider.h"
#include "components/viz/test/test_raster_interface.h"
#include "gpu/command_buffer/client/test_shared_image_interface.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/renderer/platform/graphics/accelerated_static_bitmap_image.h"
#include "third_party/blink/renderer/platform/graphics/gpu/shared_gpu_context.h"
#include "third_party/blink/renderer/platform/graphics/image_data_buffer.h"
#include "third_party/blink/renderer/platform/graphics/image_orientation.h"
#include "third_party/blink/renderer/platform/graphics/paint/paint_image.h"
#include "third_party/blink/renderer/platform/graphics/skia/skia_utils.h"
#include "third_party/blink/renderer/platform/graphics/test/gpu_test_utils.h"
#include "third_party/blink/renderer/platform/graphics/unaccelerated_static_bitmap_image.h"
#include "third_party/blink/renderer/platform/image-encoders/image_encoder_utils.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColor.h"
#include "third_party/skia/include/core/SkImage.h"
#include "third_party/skia/include/core/SkImageInfo.h"
#include "third_party/skia/include/core/SkPixmap.h"
#include "third_party/skia/include/core/SkRect.h"
#include "third_party/skia/include/core/SkRefCnt.h"
#include "third_party/skia/include/core/SkSize.h"
#include "ui/gfx/skia_span_util.h"

namespace blink {
namespace {

class StaticBitmapImageTransformTest : public ::testing::Test {
 protected:
  void SetUp() override {
    test_sii_ = base::MakeRefCounted<gpu::TestSharedImageInterface>();
    SharedGpuContext::Reset();
    test_context_provider_ = viz::TestContextProvider::CreateRaster();
    InitializeSharedGpuContext(test_context_provider_.get());
  }

  void TearDown() override { SharedGpuContext::Reset(); }

  scoped_refptr<AcceleratedStaticBitmapImage> CreateAccelerated(
      gfx::Size size,
      viz::SharedImageFormat format,
      SkAlphaType alpha_type,
      gfx::ColorSpace color_space,
      gfx::HDRMetadata hdr_metadata = gfx::HDRMetadata()) {
    auto client_si = test_sii_->CreateSharedImage(
        {format, size, color_space, kTopLeft_GrSurfaceOrigin, alpha_type,
         gpu::SharedImageUsageSet(gpu::SHARED_IMAGE_USAGE_DISPLAY_READ |
                                  gpu::SHARED_IMAGE_USAGE_RASTER_READ),
         "CanvasResourceRaster"},
        gpu::kNullSurfaceHandle);
    return AcceleratedStaticBitmapImage::CreateFromCanvasSharedImage(
        std::move(client_si), test_sii_->GenUnverifiedSyncToken(), alpha_type,
        hdr_metadata, SharedGpuContext::ContextProviderWrapper(),
        base::PlatformThread::CurrentRef(),
        base::MakeRefCounted<base::NullTaskRunner>(), base::DoNothing());
  }

  scoped_refptr<gpu::TestSharedImageInterface> test_sii_;
  base::test::SingleThreadTaskEnvironment task_environment_;
  scoped_refptr<viz::TestContextProvider> test_context_provider_;
};

TEST_F(StaticBitmapImageTransformTest, ConvertColorSpace) {
  // Create an sRGB StaticBitmapImage.
  auto image =
      CreateAccelerated(gfx::Size(100, 100), GetN32FormatForCanvas(),
                        kPremul_SkAlphaType, gfx::ColorSpace::CreateSRGB());
  image->SetOrientation(ImageOrientationEnum::kOriginRightTop);

  // A no-op color space conversion should not create a copy.
  auto image_srgb = StaticBitmapImageTransform::ConvertToColorSpace(
      image, gfx::ColorSpace::CreateSRGB());
  EXPECT_EQ(image_srgb, image);

  // A non-no-op color space conversion should create a copy, and the copy
  // should have been done by the GPU and preserve EXIF orientation.
  auto image_p3 = StaticBitmapImageTransform::ConvertToColorSpace(
      image, gfx::ColorSpace::CreateDisplayP3D65());
  EXPECT_NE(image_p3, image);
  EXPECT_TRUE(image_p3->IsTextureBacked());
  EXPECT_EQ(image_p3->Orientation(), ImageOrientationEnum::kOriginRightTop);
}

TEST_F(StaticBitmapImageTransformTest, HdrMetadataMakeUnaccelerated) {
  gfx::HDRMetadata hdr_metadata;
  hdr_metadata.SetExtendedRangeWithHeadroom(2.f);
  auto image = CreateAccelerated(gfx::Size(100, 100), GetN32FormatForCanvas(),
                                 kPremul_SkAlphaType,
                                 gfx::ColorSpace::CreateSRGB(), hdr_metadata);
  EXPECT_EQ(image->GetHdrMetadata(), hdr_metadata);

  // MakeUnaccelerated should preserve HDR metadata.
  auto unaccelerated = image->MakeUnaccelerated();
  ASSERT_TRUE(unaccelerated);
  EXPECT_FALSE(unaccelerated->IsTextureBacked());
  EXPECT_EQ(unaccelerated->GetHdrMetadata(), hdr_metadata);
}

TEST_F(StaticBitmapImageTransformTest, HdrMetadataTransform) {
  gfx::HDRMetadata hdr_metadata;
  hdr_metadata.SetExtendedRangeWithHeadroom(2.f);
  auto image = CreateAccelerated(gfx::Size(100, 100), GetN32FormatForCanvas(),
                                 kPremul_SkAlphaType,
                                 gfx::ColorSpace::CreateSRGB(), hdr_metadata);
  EXPECT_EQ(image->GetHdrMetadata(), hdr_metadata);

  // Accelerated blit transform should preserve HDR metadata.
  auto image_p3 = StaticBitmapImageTransform::ConvertToColorSpace(
      image, gfx::ColorSpace::CreateDisplayP3D65());
  ASSERT_TRUE(image_p3);
  EXPECT_TRUE(image_p3->IsTextureBacked());
  EXPECT_EQ(image_p3->GetHdrMetadata(), hdr_metadata);

  auto unaccelerated = image->MakeUnaccelerated();
  ASSERT_TRUE(unaccelerated);

  // Unaccelerated blit transform should preserve HDR metadata.
  auto unaccelerated_p3 = StaticBitmapImageTransform::ConvertToColorSpace(
      unaccelerated, gfx::ColorSpace::CreateDisplayP3D65());
  ASSERT_TRUE(unaccelerated_p3);
  EXPECT_FALSE(unaccelerated_p3->IsTextureBacked());
  EXPECT_EQ(unaccelerated_p3->GetHdrMetadata(), hdr_metadata);

  // Pixmap transform (unpremul) should preserve HDR metadata.
  StaticBitmapImageTransform::Params options;
  options.source_rect = gfx::Rect(100, 100);
  options.dest_size = gfx::Size(100, 100);
  options.premultiply_alpha = false;
  auto unpremul = StaticBitmapImageTransform::Apply(unaccelerated, options);
  ASSERT_TRUE(unpremul);
  EXPECT_EQ(unpremul->GetHdrMetadata(), hdr_metadata);
}

scoped_refptr<UnacceleratedStaticBitmapImage> CreateFourQuadrantImage(
    int coded_width,
    int coded_height,
    ImageOrientationEnum orientation,
    SkAlphaType alpha_type) {
  SkBitmap bitmap;
  bitmap.allocPixels(
      SkImageInfo::MakeN32(coded_width, coded_height, alpha_type));
  const int half_w = coded_width / 2;
  const int half_h = coded_height / 2;
  bitmap.erase(SK_ColorRED, SkIRect::MakeXYWH(0, 0, half_w, half_h));
  bitmap.erase(SK_ColorGREEN,
               SkIRect::MakeXYWH(half_w, 0, coded_width - half_w, half_h));
  bitmap.erase(SK_ColorBLUE,
               SkIRect::MakeXYWH(0, half_h, half_w, coded_height - half_h));
  bitmap.erase(SK_ColorYELLOW,
               SkIRect::MakeXYWH(half_w, half_h, coded_width - half_w,
                                 coded_height - half_h));
  bitmap.setImmutable();
  return UnacceleratedStaticBitmapImage::Create(
      SkImages::RasterFromBitmap(bitmap), orientation);
}

// Tests that `ReadPixelsWithOrientation` covers all 8 EXIF orientations for
// unpremultiplied readback, premul/unpremul raster readback, and invalid
// destination validation.
TEST_F(StaticBitmapImageTransformTest, ReadPixelsWithOrientation) {
  struct OrientationCase {
    ImageOrientationEnum orientation;
    gfx::Size expected_size;
    SkColor tl;
    SkColor tr;
    SkColor bl;
    SkColor br;
  };
  constexpr OrientationCase kCases[] = {
      {ImageOrientationEnum::kOriginTopLeft, gfx::Size(8, 4), SK_ColorRED,
       SK_ColorGREEN, SK_ColorBLUE, SK_ColorYELLOW},
      {ImageOrientationEnum::kOriginTopRight, gfx::Size(8, 4), SK_ColorGREEN,
       SK_ColorRED, SK_ColorYELLOW, SK_ColorBLUE},
      {ImageOrientationEnum::kOriginBottomRight, gfx::Size(8, 4),
       SK_ColorYELLOW, SK_ColorBLUE, SK_ColorGREEN, SK_ColorRED},
      {ImageOrientationEnum::kOriginBottomLeft, gfx::Size(8, 4), SK_ColorBLUE,
       SK_ColorYELLOW, SK_ColorRED, SK_ColorGREEN},
      {ImageOrientationEnum::kOriginLeftTop, gfx::Size(4, 8), SK_ColorRED,
       SK_ColorBLUE, SK_ColorGREEN, SK_ColorYELLOW},
      {ImageOrientationEnum::kOriginRightTop, gfx::Size(4, 8), SK_ColorBLUE,
       SK_ColorRED, SK_ColorYELLOW, SK_ColorGREEN},
      {ImageOrientationEnum::kOriginRightBottom, gfx::Size(4, 8),
       SK_ColorYELLOW, SK_ColorGREEN, SK_ColorBLUE, SK_ColorRED},
      {ImageOrientationEnum::kOriginLeftBottom, gfx::Size(4, 8), SK_ColorGREEN,
       SK_ColorYELLOW, SK_ColorRED, SK_ColorBLUE},
  };

  for (const auto& tc : kCases) {
    SCOPED_TRACE(static_cast<int>(tc.orientation));
    auto image =
        CreateFourQuadrantImage(8, 4, tc.orientation, kUnpremul_SkAlphaType);
    SkBitmap dst;
    dst.allocPixels(SkImageInfo::MakeN32(tc.expected_size.width(),
                                         tc.expected_size.height(),
                                         kUnpremul_SkAlphaType));
    ASSERT_TRUE(image->ReadPixelsWithOrientation(dst.pixmap()));

    const int max_x = tc.expected_size.width() - 1;
    const int max_y = tc.expected_size.height() - 1;
    EXPECT_EQ(dst.getColor(0, 0), tc.tl);
    EXPECT_EQ(dst.getColor(max_x, 0), tc.tr);
    EXPECT_EQ(dst.getColor(0, max_y), tc.bl);
    EXPECT_EQ(dst.getColor(max_x, max_y), tc.br);
  }

  // Skia `SkSurfaces::WrapPixels` path: premul -> premul and premul -> unpremul
  // (verifying actual unpremultiplication of semi-transparent green).
  auto premul_image = CreateFourQuadrantImage(
      8, 4, ImageOrientationEnum::kOriginRightTop, kPremul_SkAlphaType);
  SkBitmap premul_dst;
  premul_dst.allocPixels(SkImageInfo::MakeN32Premul(4, 8));
  ASSERT_TRUE(premul_image->ReadPixelsWithOrientation(premul_dst.pixmap()));
  EXPECT_EQ(premul_dst.getColor(0, 0), SK_ColorBLUE);
  EXPECT_EQ(premul_dst.getColor(3, 0), SK_ColorRED);
  EXPECT_EQ(premul_dst.getColor(0, 7), SK_ColorYELLOW);
  EXPECT_EQ(premul_dst.getColor(3, 7), SK_ColorGREEN);

  SkBitmap premul_src;
  premul_src.allocPixels(SkImageInfo::MakeN32Premul(4, 2));
  premul_src.eraseColor(SK_ColorTRANSPARENT);
  premul_src.erase(SkColorSetARGB(0x80, 0x00, 0x80, 0x00),
                   SkIRect::MakeXYWH(0, 0, 2, 1));
  premul_src.setImmutable();
  auto translucent_premul = UnacceleratedStaticBitmapImage::Create(
      SkImages::RasterFromBitmap(premul_src),
      ImageOrientationEnum::kOriginRightTop);
  SkBitmap unpremul_dst;
  unpremul_dst.allocPixels(SkImageInfo::MakeN32(2, 4, kUnpremul_SkAlphaType));
  ASSERT_TRUE(
      translucent_premul->ReadPixelsWithOrientation(unpremul_dst.pixmap()));
  // Coded TL (0, 0) maps to oriented TR (1, 0) under EXIF 6.
  EXPECT_EQ(SkColorGetA(unpremul_dst.getColor(1, 0)), 0x80u);
  EXPECT_NEAR(SkColorGetG(unpremul_dst.getColor(1, 0)), 0x80u, 2u);

  // Invalid destinations (mismatched size on both default and non-default
  // orientations, null address, invalid rowBytes) and failing lazy decodes.
  const SkImageInfo oriented_info =
      SkImageInfo::MakeN32(4, 8, kUnpremul_SkAlphaType);
  SkBitmap wrong_size;
  wrong_size.allocPixels(SkImageInfo::MakeN32Premul(8, 4));
  EXPECT_FALSE(premul_image->ReadPixelsWithOrientation(wrong_size.pixmap()));
  auto default_image = CreateFourQuadrantImage(
      8, 4, ImageOrientationEnum::kOriginTopLeft, kPremul_SkAlphaType);
  SkBitmap smaller_dst;
  smaller_dst.allocPixels(SkImageInfo::MakeN32Premul(4, 2));
  EXPECT_FALSE(default_image->ReadPixelsWithOrientation(smaller_dst.pixmap()));
  EXPECT_FALSE(premul_image->ReadPixelsWithOrientation(
      SkPixmap(oriented_info, nullptr, oriented_info.minRowBytes())));
  uint8_t tiny_buffer[16] = {};
  EXPECT_FALSE(premul_image->ReadPixelsWithOrientation(
      SkPixmap(oriented_info, tiny_buffer, /*rowBytes=*/4)));

  auto failing_generator =
      sk_make_sp<cc::FakePaintImageGenerator>(SkImageInfo::MakeN32Premul(8, 4));
  failing_generator->SetForceFailDecode();
  auto lazy_failing_image = UnacceleratedStaticBitmapImage::Create(
      PaintImageBuilder::WithDefault()
          .set_id(PaintImage::GetNextId())
          .set_paint_image_generator(std::move(failing_generator))
          .TakePaintImage(),
      ImageOrientationEnum::kOriginRightTop);
  EXPECT_FALSE(
      lazy_failing_image->ReadPixelsWithOrientation(premul_dst.pixmap()));
}

// Tests that `ReadPixelsWithOrientation` preserves zero-alpha unpremultiplied
// RGB bytes across color-type swizzle (RGBA -> BGRA), color-space conversion
// (sRGB -> Display P3), and `kOpaque` destinations.
TEST_F(StaticBitmapImageTransformTest,
       ReadPixelsWithOrientationPreservesUnpremulZeroAlpha) {
  SkBitmap src_bitmap;
  src_bitmap.allocPixels(
      SkImageInfo::Make(4, 2, kRGBA_8888_SkColorType, kUnpremul_SkAlphaType));
  src_bitmap.eraseColor(SK_ColorTRANSPARENT);

  constexpr uint8_t kZeroAlphaRgba[4] = {200, 100, 50, 0};
  gfx::SkPixmapToWritableSpan(src_bitmap.pixmap())
      .first(4u)
      .copy_from(kZeroAlphaRgba);
  src_bitmap.setImmutable();

  auto image = UnacceleratedStaticBitmapImage::Create(
      SkImages::RasterFromBitmap(src_bitmap),
      ImageOrientationEnum::kOriginRightTop);

  SkBitmap dst_bitmap;
  dst_bitmap.allocPixels(
      SkImageInfo::Make(2, 4, kBGRA_8888_SkColorType, kUnpremul_SkAlphaType));
  ASSERT_TRUE(image->ReadPixelsWithOrientation(dst_bitmap.pixmap()));

  // Under EXIF 6 (90 deg CW), coded (0, 0) maps to (1, 0) with BGRA channel
  // order.
  base::span<const uint8_t> dst_zero_alpha =
      gfx::SkPixmapToSpan(dst_bitmap.pixmap()).subspan(1u * 4u, 4u);
  EXPECT_EQ(dst_zero_alpha[0], 50u);
  EXPECT_EQ(dst_zero_alpha[1], 100u);
  EXPECT_EQ(dst_zero_alpha[2], 200u);
  EXPECT_EQ(dst_zero_alpha[3], 0u);

  // Color-space conversion (sRGB -> Display P3) must apply without
  // premultiplying away zero-alpha RGB bytes.
  SkBitmap dst_p3;
  dst_p3.allocPixels(SkImageInfo::Make(
      2, 4, kRGBA_8888_SkColorType, kUnpremul_SkAlphaType,
      gfx::ColorSpace::CreateDisplayP3D65().ToSkColorSpace()));
  ASSERT_TRUE(image->ReadPixelsWithOrientation(dst_p3.pixmap()));
  base::span<const uint8_t> dst_p3_pixel =
      gfx::SkPixmapToSpan(dst_p3.pixmap()).subspan(1u * 4u, 4u);
  EXPECT_GT(dst_p3_pixel[0], 0u);
  EXPECT_LT(dst_p3_pixel[0], 200u);
  EXPECT_GT(dst_p3_pixel[1], 100u);
  EXPECT_EQ(dst_p3_pixel[3], 0u);

  // Reading an unpremultiplied source into a `kOpaque` destination must
  // preserve unpremultiplied RGB bytes just like the default-orientation path.
  SkBitmap dst_opaque;
  dst_opaque.allocPixels(
      SkImageInfo::Make(2, 4, kRGBA_8888_SkColorType, kOpaque_SkAlphaType));
  ASSERT_TRUE(image->ReadPixelsWithOrientation(dst_opaque.pixmap()));
  base::span<const uint8_t> dst_opaque_pixel =
      gfx::SkPixmapToSpan(dst_opaque.pixmap()).subspan(1u * 4u, 4u);
  EXPECT_EQ(dst_opaque_pixel[0], 200u);
  EXPECT_EQ(dst_opaque_pixel[1], 100u);
  EXPECT_EQ(dst_opaque_pixel[2], 50u);
}

// Tests that `ImageDataBuffer::Create` applies EXIF orientation to a
// `StaticBitmapImage` so pixel buffers have oriented dimensions and corners.
TEST_F(StaticBitmapImageTransformTest, ImageDataBufferRespectsOrientation) {
  auto image = CreateFourQuadrantImage(
      8, 4, ImageOrientationEnum::kOriginRightTop, kPremul_SkAlphaType);
  std::unique_ptr<ImageDataBuffer> buffer = ImageDataBuffer::Create(image);
  ASSERT_TRUE(buffer);

  const SkColorInfo expected_color_info =
      ImageEncoderUtils::GetColorInfoForEncoder(
          image->PaintImageForCurrentFrame().GetSkImageInfo().colorInfo(),
          image->GetHdrMetadata());
  const SkImageInfo expected_info =
      SkImageInfo::Make(SkISize::Make(4, 8), expected_color_info);
  ASSERT_EQ(buffer->PixelData().size(), expected_info.computeMinByteSize());

  SkPixmap pixmap(expected_info, buffer->PixelData().data(),
                  expected_info.minRowBytes());
  EXPECT_EQ(pixmap.getColor(0, 0), SK_ColorBLUE);
  EXPECT_EQ(pixmap.getColor(3, 0), SK_ColorRED);
  EXPECT_EQ(pixmap.getColor(0, 7), SK_ColorYELLOW);
  EXPECT_EQ(pixmap.getColor(3, 7), SK_ColorGREEN);
}

}  // namespace
}  // namespace blink
