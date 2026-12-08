// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/platform/graphics/canvas_non_2d_resource_provider.h"

#include "base/test/bind.h"
#include "base/test/task_environment.h"
#include "build/build_config.h"
#include "cc/base/math_util.h"
#include "cc/paint/paint_canvas.h"
#include "cc/paint/paint_flags.h"
#include "cc/paint/paint_image.h"
#include "cc/test/fake_paint_image_generator.h"
#include "cc/test/stub_decode_cache.h"
#include "components/viz/common/resources/release_callback.h"
#include "components/viz/common/resources/transferable_resource.h"
#include "components/viz/test/test_context_provider.h"
#include "components/viz/test/test_raster_interface.h"
#include "gpu/command_buffer/common/shared_image_usage.h"
#include "gpu/config/gpu_finch_features.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/renderer/platform/graphics/flush_for_image_listener.h"
#include "third_party/blink/renderer/platform/graphics/gpu/shared_gpu_context.h"
#include "third_party/blink/renderer/platform/graphics/paint/paint_image.h"
#include "third_party/blink/renderer/platform/graphics/skia/skia_utils.h"
#include "third_party/blink/renderer/platform/graphics/static_bitmap_image.h"
#include "third_party/blink/renderer/platform/graphics/test/gpu_compositing_test_platform.h"
#include "third_party/blink/renderer/platform/graphics/test/gpu_test_utils.h"
#include "third_party/blink/renderer/platform/graphics/test/test_webgraphics_shared_image_interface_provider.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkImage.h"
#include "ui/gfx/buffer_types.h"

namespace blink {
namespace {

template <typename T>
SkImageInfo GetSkImageInfo(T* provider) {
  return SkImageInfo::Make(
      provider->Size().width(), provider->Size().height(),
      viz::ToClosestSkColorType(provider->GetSharedImageFormatForTesting()),
      provider->GetAlphaTypeForTesting(),
      provider->GetColorSpaceForTesting().ToSkColorSpace());
}

constexpr int kMaxTextureSize = 1024;

class ImageTrackingDecodeCache : public cc::StubDecodeCache {
 public:
  ImageTrackingDecodeCache() = default;
  ~ImageTrackingDecodeCache() override { EXPECT_EQ(num_locked_images_, 0); }

  cc::DecodedDrawImage GetDecodedImageForDraw(
      const cc::DrawImageWithTarget& image) override {
    EXPECT_FALSE(disallow_cache_use_);

    ++num_locked_images_;
    ++max_locked_images_;
    decoded_images_.push_back(image);
    SkBitmap bitmap;
    bitmap.allocPixelsFlags(SkImageInfo::MakeN32Premul(10, 10),
                            SkBitmap::kZeroPixels_AllocFlag);
    sk_sp<SkImage> sk_image = SkImages::RasterFromBitmap(bitmap);
    return cc::DecodedDrawImage(
        sk_image, nullptr, SkSize::Make(0, 0), SkSize::Make(1, 1),
        cc::PaintFlags::FilterQuality::kLow, !budget_exceeded_);
  }

  void set_budget_exceeded(bool exceeded) { budget_exceeded_ = exceeded; }
  void set_disallow_cache_use(bool disallow) { disallow_cache_use_ = disallow; }

  void DrawWithImageFinished(
      const cc::DrawImageWithTarget& image,
      const cc::DecodedDrawImage& decoded_image) override {
    EXPECT_FALSE(disallow_cache_use_);
    num_locked_images_--;
  }

  const Vector<cc::DrawImageWithTarget>& decoded_images() const {
    return decoded_images_;
  }
  int num_locked_images() const { return num_locked_images_; }
  int max_locked_images() const { return max_locked_images_; }

 private:
  Vector<cc::DrawImageWithTarget> decoded_images_;
  int num_locked_images_ = 0;
  int max_locked_images_ = 0;
  bool budget_exceeded_ = false;
  bool disallow_cache_use_ = false;
};

}  // namespace

class CanvasNon2DResourceProviderTest : public testing::Test {
 public:
  void SetUp() override {
    test_context_provider_ = viz::TestContextProvider::CreateRaster();
    auto* test_raster = test_context_provider_->UnboundTestRasterInterface();
    test_raster->set_max_texture_size(kMaxTextureSize);
    test_raster->set_texture_format_bgra8888(true);
    test_raster->set_texture_half_float_linear(true);

    gpu::SharedImageCapabilities shared_image_caps;
    shared_image_caps.supports_scanout_shared_images = true;
    test_context_provider_->SharedImageInterface()->SetCapabilities(
        shared_image_caps);

    InitializeSharedGpuContext(test_context_provider_.get(),
                               &image_decode_cache_);
  }

  void TearDown() override { SharedGpuContext::Reset(); }

 protected:
  gpu::SyncToken GetSyncToken(const ExportedCanvasResource* resource) {
    return resource->GetSyncTokenForTesting();
  }

  test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  ImageTrackingDecodeCache image_decode_cache_;
  scoped_refptr<viz::TestContextProvider> test_context_provider_;
  ScopedTestingPlatformSupport<GpuCompositingTestPlatform> platform_;
};

TEST_F(CanvasNon2DResourceProviderTest, BeginExternalOverwrite) {
  const gpu::SharedImageUsageSet shared_image_usage_flags =
      gpu::SHARED_IMAGE_USAGE_DISPLAY_READ | gpu::SHARED_IMAGE_USAGE_SCANOUT;

  auto provider = CanvasNon2DResourceProvider::Create(
      gfx::Size(10, 10), GetN32FormatForCanvas(), kPremul_SkAlphaType,
      gfx::ColorSpace::CreateSRGB(), gfx::HDRMetadata(),
      shared_image_usage_flags);

  gpu::SyncToken sync_token;

  // The same ClientSharedImage should be returned from sequential calls to
  // BeginExternalOverwrite().
  auto client_si = provider->BeginExternalOverwrite(sync_token);
  provider->EndExternalWrite(sync_token);
  auto client_si_from_second_call =
      provider->BeginExternalOverwrite(sync_token);
  EXPECT_EQ(client_si_from_second_call, client_si);
}

TEST_F(CanvasNon2DResourceProviderTest, AcceleratedOverlay) {
  const gfx::Size kSize(10, 10);
  const SkImageInfo kInfo =
      SkImageInfo::MakeN32Premul(10, 10, SkColorSpace::MakeSRGB());

  const gpu::SharedImageUsageSet shared_image_usage_flags =
      gpu::SHARED_IMAGE_USAGE_DISPLAY_READ | gpu::SHARED_IMAGE_USAGE_SCANOUT;

  auto provider = CanvasNon2DResourceProvider::Create(
      kSize, GetN32FormatForCanvas(), kPremul_SkAlphaType,
      gfx::ColorSpace::CreateSRGB(), gfx::HDRMetadata(),
      shared_image_usage_flags);

  EXPECT_EQ(provider->Size(), kSize);
  EXPECT_TRUE(provider && provider->IsValid());
  EXPECT_FALSE(provider->IsSoftware());
  EXPECT_TRUE(provider->GetSharedImageUsageFlagsForTesting().Has(
      gpu::SHARED_IMAGE_USAGE_SCANOUT));
  // As it is an accelerated canvas, it will internally force it to BGRA8 on
  // MacOS when scanout is used, or RGBA8 otherwise.
#if BUILDFLAG(IS_MAC)
  EXPECT_TRUE(GetSkImageInfo(provider.get()) ==
              kInfo.makeColorType(kBGRA_8888_SkColorType));
#else
  EXPECT_TRUE(GetSkImageInfo(provider.get()) ==
              kInfo.makeColorType(kRGBA_8888_SkColorType));
#endif
}

TEST_F(CanvasNon2DResourceProviderTest, Texture) {
  const gfx::Size kSize(10, 10);
  const SkImageInfo kInfo =
      SkImageInfo::MakeN32Premul(10, 10, SkColorSpace::MakeSRGB());

  auto provider = CanvasNon2DResourceProvider::Create(
      kSize, GetN32FormatForCanvas(), kPremul_SkAlphaType,
      gfx::ColorSpace::CreateSRGB(), gfx::HDRMetadata(),
      gpu::SharedImageUsageSet());

  EXPECT_EQ(provider->Size(), kSize);
  EXPECT_TRUE(provider && provider->IsValid());
  EXPECT_FALSE(provider->IsSoftware());
  EXPECT_FALSE(provider->GetSharedImageUsageFlagsForTesting().Has(
      gpu::SHARED_IMAGE_USAGE_SCANOUT));
  // As it is an accelerated canvas, it will internally force it to kRGBA8
  EXPECT_EQ(GetSkImageInfo(provider.get()),
            kInfo.makeColorType(kRGBA_8888_SkColorType));
}

TEST_F(CanvasNon2DResourceProviderTest, EndExternalWrite) {
  const gpu::SharedImageUsageSet shared_image_usage_flags =
      gpu::SHARED_IMAGE_USAGE_DISPLAY_READ | gpu::SHARED_IMAGE_USAGE_SCANOUT;
  auto provider = CanvasNon2DResourceProvider::Create(
      gfx::Size(10, 10), GetN32FormatForCanvas(), kPremul_SkAlphaType,
      gfx::ColorSpace::CreateSRGB(), gfx::HDRMetadata(),
      shared_image_usage_flags);

  gpu::SyncToken external_write_sync_token(gpu::CommandBufferNamespace::GPU_IO,
                                           gpu::CommandBufferId(), 42);

  provider->EndExternalWrite(external_write_sync_token);

  // EndExternalWrite() should update the acquire sync token for subsequent
  // writes and set the release sync token for compositor reads.
  gpu::SyncToken acquire_sync_token;
  provider->BeginExternalOverwrite(acquire_sync_token);
  EXPECT_EQ(acquire_sync_token, external_write_sync_token);

  auto resource = provider->ProduceCanvasResource();
  EXPECT_EQ(GetSyncToken(resource.get()), external_write_sync_token);
}

TEST_F(CanvasNon2DResourceProviderTest, SoftwareSharedImage_GPUCompositing) {
  std::unique_ptr<WebGraphicsSharedImageInterfaceProvider>
      test_web_shared_image_interface_provider =
          TestWebGraphicsSharedImageInterfaceProvider::Create();

  EXPECT_FALSE(CanvasNon2DResourceProvider::CreateForSoftwareCompositor(
      gfx::Size(10, 10), GetN32FormatForCanvas(), kPremul_SkAlphaType,
      gfx::ColorSpace::CreateSRGB(), gfx::HDRMetadata(),
      test_web_shared_image_interface_provider.get()));
}

TEST_F(CanvasNon2DResourceProviderTest, SoftwareSharedImage_SWCompositing) {
  platform_->SetGpuCompositingDisabled(true);

  const gfx::Size kSize(10, 10);
  const SkImageInfo kInfo =
      SkImageInfo::MakeN32Premul(10, 10, SkColorSpace::MakeSRGB());
  std::unique_ptr<WebGraphicsSharedImageInterfaceProvider>
      test_web_shared_image_interface_provider =
          TestWebGraphicsSharedImageInterfaceProvider::Create();

  auto provider = CanvasNon2DResourceProvider::CreateForSoftwareCompositor(
      kSize, GetN32FormatForCanvas(), kPremul_SkAlphaType,
      gfx::ColorSpace::CreateSRGB(), gfx::HDRMetadata(),
      test_web_shared_image_interface_provider.get());

  EXPECT_EQ(provider->Size(), kSize);
  EXPECT_TRUE(provider && provider->IsValid());
  EXPECT_TRUE(provider->IsSoftware());
  EXPECT_TRUE(GetSkImageInfo(provider.get()) == kInfo);
}

TEST_F(CanvasNon2DResourceProviderTest,
       DimensionsExceedMaxTextureSize_SharedImage) {
  auto provider = CanvasNon2DResourceProvider::Create(
      gfx::Size(kMaxTextureSize - 1, kMaxTextureSize), GetN32FormatForCanvas(),
      kPremul_SkAlphaType, gfx::ColorSpace::CreateSRGB(), gfx::HDRMetadata(),
      gpu::SharedImageUsageSet());
  EXPECT_TRUE(provider && provider->IsValid());
  provider = CanvasNon2DResourceProvider::Create(
      gfx::Size(kMaxTextureSize, kMaxTextureSize), GetN32FormatForCanvas(),
      kPremul_SkAlphaType, gfx::ColorSpace::CreateSRGB(), gfx::HDRMetadata(),
      gpu::SharedImageUsageSet());
  EXPECT_TRUE(provider && provider->IsValid());
  provider = CanvasNon2DResourceProvider::Create(
      gfx::Size(kMaxTextureSize + 1, kMaxTextureSize), GetN32FormatForCanvas(),
      kPremul_SkAlphaType, gfx::ColorSpace::CreateSRGB(), gfx::HDRMetadata(),
      gpu::SharedImageUsageSet());
  // The provider should not be created if the texture size is greater than
  // the maximum value.
  EXPECT_FALSE(provider);
}

// Tests that consecutive software snapshots reuse `PaintImage::ContentId` and
// retain the non-zero `SkImage::uniqueID()` when unmodified.
TEST_F(CanvasNon2DResourceProviderTest,
       SoftwareSnapshotReusesContentIdWhenUnmodified) {
  platform_->SetGpuCompositingDisabled(true);

  const gfx::Size kSize(10, 10);
  std::unique_ptr<WebGraphicsSharedImageInterfaceProvider>
      test_web_shared_image_interface_provider =
          TestWebGraphicsSharedImageInterfaceProvider::Create();

  auto provider = CanvasNon2DResourceProvider::CreateForSoftwareCompositor(
      kSize, GetN32FormatForCanvas(), kPremul_SkAlphaType,
      gfx::ColorSpace::CreateSRGB(), gfx::HDRMetadata(),
      test_web_shared_image_interface_provider.get());
  ASSERT_TRUE(provider && provider->IsValid());
  EXPECT_EQ(provider->GetSnapshotSkImageIdForTesting(), 0u);

  scoped_refptr<StaticBitmapImage> snapshot1 = provider->Snapshot();
  ASSERT_TRUE(snapshot1);
  sk_sp<SkImage> sk_image1 =
      snapshot1->PaintImageForCurrentFrame().GetSwSkImage();
  ASSERT_TRUE(sk_image1);
  EXPECT_NE(sk_image1->uniqueID(), 0u);
  EXPECT_EQ(provider->GetSnapshotSkImageIdForTesting(), sk_image1->uniqueID());

  scoped_refptr<StaticBitmapImage> snapshot2 = provider->Snapshot();
  ASSERT_TRUE(snapshot2);
  EXPECT_EQ(provider->GetSnapshotSkImageIdForTesting(), sk_image1->uniqueID());
  EXPECT_EQ(snapshot2->PaintImageForCurrentFrame().GetContentIdForFrame(0u),
            snapshot1->PaintImageForCurrentFrame().GetContentIdForFrame(0u));
}

// Tests that flushing a PaintRecord to the software surface resets the
// remembered `SkImage::uniqueID()` to `0u` and mints a new
// `PaintImage::ContentId` on the next snapshot.
TEST_F(CanvasNon2DResourceProviderTest,
       SoftwareSnapshotResetsSkImageIdOnFlush) {
  platform_->SetGpuCompositingDisabled(true);

  const gfx::Size kSize(10, 10);
  std::unique_ptr<WebGraphicsSharedImageInterfaceProvider>
      test_web_shared_image_interface_provider =
          TestWebGraphicsSharedImageInterfaceProvider::Create();

  auto provider = CanvasNon2DResourceProvider::CreateForSoftwareCompositor(
      kSize, GetN32FormatForCanvas(), kPremul_SkAlphaType,
      gfx::ColorSpace::CreateSRGB(), gfx::HDRMetadata(),
      test_web_shared_image_interface_provider.get());
  ASSERT_TRUE(provider && provider->IsValid());

  scoped_refptr<StaticBitmapImage> snapshot1 = provider->Snapshot();
  ASSERT_TRUE(snapshot1);
  ASSERT_NE(provider->GetSnapshotSkImageIdForTesting(), 0u);

  scoped_refptr<ExportedCanvasResource> resource =
      provider->DoExternalOverdrawAndProduceResource(
          [](cc::PaintCanvas& canvas) {
            cc::PaintFlags flags;
            flags.setColor(SkColors::kGreen);
            canvas.drawRect(SkRect::MakeWH(1, 1), flags);
          });
  ASSERT_TRUE(resource);
  EXPECT_EQ(provider->GetSnapshotSkImageIdForTesting(), 0u);

  scoped_refptr<StaticBitmapImage> snapshot2 = provider->Snapshot();
  ASSERT_TRUE(snapshot2);
  sk_sp<SkImage> sk_image2 =
      snapshot2->PaintImageForCurrentFrame().GetSwSkImage();
  ASSERT_TRUE(sk_image2);
  EXPECT_NE(sk_image2->uniqueID(), 0u);
  EXPECT_EQ(provider->GetSnapshotSkImageIdForTesting(), sk_image2->uniqueID());
  EXPECT_NE(snapshot2->PaintImageForCurrentFrame().GetContentIdForFrame(0u),
            snapshot1->PaintImageForCurrentFrame().GetContentIdForFrame(0u));
}

TEST_F(CanvasNon2DResourceProviderTest,
       SubnormalFloatsDisabledDuringSoftwareRaster) {
  platform_->SetGpuCompositingDisabled(true);
  const gfx::Size kSize(10, 10);
  std::unique_ptr<WebGraphicsSharedImageInterfaceProvider>
      test_web_shared_image_interface_provider =
          TestWebGraphicsSharedImageInterfaceProvider::Create();
  auto provider = CanvasNon2DResourceProvider::CreateForSoftwareCompositor(
      kSize, GetN32FormatForCanvas(), kPremul_SkAlphaType,
      gfx::ColorSpace::CreateSRGB(), gfx::HDRMetadata(),
      test_web_shared_image_interface_provider.get());
  ASSERT_TRUE(provider && provider->IsValid());
  ASSERT_TRUE(provider->IsSoftware());

  auto generator = sk_make_sp<cc::FakePaintImageGenerator>(
      SkImageInfo::MakeN32Premul(10, 10), base::BindLambdaForTesting([]() {
        EXPECT_TRUE(cc::ScopedSubnormalFloatDisabler::
                        IsUnsupportedOrActiveForTesting());
      }));
  PaintImage paint_image = PaintImageBuilder::WithDefault()
                               .set_id(PaintImage::GetNextId())
                               .set_paint_image_generator(generator)
                               .TakePaintImage();
  ASSERT_TRUE(
      cc::ScopedSubnormalFloatDisabler::IsUnsupportedOrInactiveForTesting());
  provider->DoExternalOverdrawAndProduceResource([&](cc::PaintCanvas& canvas) {
    canvas.drawImage(paint_image, 0, 0, SkSamplingOptions(), nullptr);
  });
  EXPECT_EQ(generator->frames_decoded().size(), 1u);
  EXPECT_TRUE(
      cc::ScopedSubnormalFloatDisabler::IsUnsupportedOrInactiveForTesting());
}

TEST_F(CanvasNon2DResourceProviderTest,
       OnFlushForImageReleasesCachedSnapshotOnMatchingContentId) {
  auto provider = CanvasNon2DResourceProvider::Create(
      gfx::Size(10, 10), GetN32FormatForCanvas(), kPremul_SkAlphaType,
      gfx::ColorSpace::CreateSRGB(), gfx::HDRMetadata(),
      gpu::SharedImageUsageSet());
  ASSERT_TRUE(provider && provider->IsValid());

  scoped_refptr<StaticBitmapImage> snapshot = provider->Snapshot();
  ASSERT_TRUE(snapshot);
  EXPECT_FALSE(snapshot->HasOneRef());

  const cc::PaintImage::ContentId content_id =
      snapshot->PaintImageForCurrentFrame().GetContentIdForFrame(0u);
  ASSERT_NE(content_id, cc::PaintImage::kInvalidContentId);

  // An unrelated flush notification must leave `cached_snapshot_` intact.
  FlushForImageListener::Get()->NotifyFlushForImage(
      cc::PaintImage::GetNextContentId());
  EXPECT_FALSE(snapshot->HasOneRef());

  // A matching flush notification must drop `cached_snapshot_`.
  FlushForImageListener::Get()->NotifyFlushForImage(content_id);
  EXPECT_TRUE(snapshot->HasOneRef());
}

}  // namespace blink
