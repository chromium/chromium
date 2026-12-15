// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/platform/graphics/static_bitmap_image_to_video_frame_copier.h"

#include <cstdint>
#include <memory>
#include <utility>

#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/scoped_refptr.h"
#include "base/test/bind.h"
#include "base/test/null_task_runner.h"
#include "base/test/task_environment.h"
#include "base/threading/platform_thread.h"
#include "components/viz/common/resources/shared_image_format.h"
#include "components/viz/test/test_context_provider.h"
#include "components/viz/test/test_raster_interface.h"
#include "gpu/command_buffer/client/client_shared_image.h"
#include "gpu/command_buffer/client/test_shared_image_interface.h"
#include "gpu/command_buffer/common/mailbox.h"
#include "gpu/command_buffer/common/shared_image_usage.h"
#include "media/base/video_frame.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/angle/include/GLES2/gl2.h"
#include "third_party/blink/public/platform/web_graphics_context_3d_provider.h"
#include "third_party/blink/renderer/platform/graphics/accelerated_static_bitmap_image.h"
#include "third_party/blink/renderer/platform/graphics/gpu/shared_gpu_context.h"
#include "third_party/blink/renderer/platform/graphics/skia/skia_utils.h"
#include "third_party/blink/renderer/platform/graphics/test/fake_web_graphics_context_3d_provider.h"
#include "third_party/blink/renderer/platform/graphics/web_graphics_context_3d_provider_wrapper.h"
#include "third_party/skia/include/core/SkAlphaType.h"
#include "third_party/skia/include/core/SkImageInfo.h"
#include "third_party/skia/include/gpu/ganesh/GrTypes.h"
#include "ui/gfx/color_space.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/hdr_metadata.h"

namespace blink {
namespace {

class CapturingReadbackRasterInterface : public viz::TestRasterInterface {
 public:
  void ReadbackARGBPixelsAsync(
      const gpu::Mailbox& source_mailbox,
      GLenum source_target,
      GrSurfaceOrigin source_origin,
      const gfx::Size& source_size,
      const gfx::Point& source_starting_point,
      const SkImageInfo& dst_info,
      GLuint dst_row_bytes,
      base::span<uint8_t> out,
      base::OnceCallback<void(bool)> readback_done) override {
    readback_done_ = std::move(readback_done);
  }

  base::OnceCallback<void(bool)> TakeReadbackDoneCallback() {
    return std::move(readback_done_);
  }

 private:
  base::OnceCallback<void(bool)> readback_done_;
};

class StaticBitmapImageToVideoFrameCopierTest : public ::testing::Test {
 protected:
  static constexpr gfx::Size kTestImageSize{4, 4};

  struct SyncFallbackResult {
    int factory_call_count = 0;
    bool did_call_frame_ready = false;
    bool is_copier_alive = false;
    scoped_refptr<media::VideoFrame> delivered_frame;
  };

  void SetUp() override {
    SharedGpuContext::Reset();
    test_sii_ = base::MakeRefCounted<gpu::TestSharedImageInterface>();
    image_context_provider_ = viz::TestContextProvider::CreateRaster();
    image_context_provider_->BindToCurrentSequence();
    image_context_wrapper_ =
        std::make_unique<WebGraphicsContext3DProviderWrapper>(
            std::make_unique<FakeWebGraphicsContext3DProvider>(
                image_context_provider_->GetTestRasterInterface(),
                /*cache=*/nullptr, image_context_provider_.get()));
  }

  void TearDown() override {
    SharedGpuContext::Reset();
    image_context_wrapper_.reset();
  }

  scoped_refptr<AcceleratedStaticBitmapImage> CreateAcceleratedImage(
      const gfx::Size& size) {
    auto client_si = test_sii_->CreateSharedImage(
        {GetN32FormatForCanvas(), size, gfx::ColorSpace::CreateSRGB(),
         kTopLeft_GrSurfaceOrigin, kPremul_SkAlphaType,
         gpu::SharedImageUsageSet(gpu::SHARED_IMAGE_USAGE_RASTER_READ),
         "StaticBitmapImageToVideoFrameCopierTest"},
        gpu::kNullSurfaceHandle);
    return AcceleratedStaticBitmapImage::CreateFromCanvasSharedImage(
        std::move(client_si), test_sii_->GenUnverifiedSyncToken(),
        kPremul_SkAlphaType, gfx::HDRMetadata(),
        image_context_wrapper_->GetWeakPtr(),
        base::PlatformThread::CurrentRef(),
        base::MakeRefCounted<base::NullTaskRunner>(), base::DoNothing());
  }

  // Starts an async ARGB readback on an accelerated image, marks the shared GPU
  // context lost, and fails the async callback so `ReadARGBPixelsSync()`
  // re-establishes `SharedGpuContext`. `on_shared_context_recreated`, if
  // provided, runs inside the context-provider factory during that recreation.
  void RunAsyncReadbackSyncFallback(
      const gfx::Size& size,
      base::OnceCallback<
          void(std::unique_ptr<StaticBitmapImageToVideoFrameCopier>&)>
          on_shared_context_recreated,
      SyncFallbackResult& out_result) {
    auto capturing_raster =
        std::make_unique<CapturingReadbackRasterInterface>();
    CapturingReadbackRasterInterface* raw_capturing_raster =
        capturing_raster.get();
    auto initial_shared_provider =
        viz::TestContextProvider::CreateRaster(std::move(capturing_raster));
    initial_shared_provider->BindToCurrentSequence();

    auto recreated_shared_provider = viz::TestContextProvider::CreateRaster();
    recreated_shared_provider->BindToCurrentSequence();

    auto copier = std::make_unique<StaticBitmapImageToVideoFrameCopier>(
        /*accelerated_frame_pool_enabled=*/false);

    base::ScopedClosureRunner reset_shared_gpu(
        base::BindOnce(&SharedGpuContext::Reset));
    SharedGpuContext::SetContextProviderFactoryForTesting(
        base::BindLambdaForTesting(
            [&]() -> std::unique_ptr<WebGraphicsContext3DProvider> {
              ++out_result.factory_call_count;
              if (out_result.factory_call_count == 1) {
                return std::make_unique<FakeWebGraphicsContext3DProvider>(
                    raw_capturing_raster, /*cache=*/nullptr,
                    initial_shared_provider.get());
              }
              if (on_shared_context_recreated) {
                std::move(on_shared_context_recreated).Run(copier);
              }
              return std::make_unique<FakeWebGraphicsContext3DProvider>(
                  recreated_shared_provider->GetTestRasterInterface(),
                  /*cache=*/nullptr, recreated_shared_provider.get());
            }));

    auto image = CreateAcceleratedImage(size);
    copier->Convert(
        image, /*can_discard_alpha=*/false,
        SharedGpuContext::ContextProviderWrapper(),
        base::BindLambdaForTesting([&](scoped_refptr<media::VideoFrame> frame) {
          out_result.did_call_frame_ready = true;
          out_result.delivered_frame = std::move(frame);
        }));

    auto readback_done = raw_capturing_raster->TakeReadbackDoneCallback();
    ASSERT_TRUE(readback_done);
    ASSERT_EQ(out_result.factory_call_count, 1);
    EXPECT_FALSE(out_result.did_call_frame_ready);

    // Mark the shared GPU context lost so the sync fallback's
    // `PaintImageForCurrentFrame()` re-establishes `SharedGpuContext`.
    raw_capturing_raster->set_context_lost(true);

    std::move(readback_done).Run(/*success=*/false);
    out_result.is_copier_alive = copier != nullptr;
  }

  base::test::SingleThreadTaskEnvironment task_environment_;
  scoped_refptr<gpu::TestSharedImageInterface> test_sii_;
  scoped_refptr<viz::TestContextProvider> image_context_provider_;
  std::unique_ptr<WebGraphicsContext3DProviderWrapper> image_context_wrapper_;
};

TEST_F(StaticBitmapImageToVideoFrameCopierTest,
       ReadARGBPixelsSyncFallbackDeliversFrameWhenAlive) {
  SyncFallbackResult result;
  ASSERT_NO_FATAL_FAILURE(RunAsyncReadbackSyncFallback(
      kTestImageSize, base::NullCallback(), result));

  EXPECT_EQ(result.factory_call_count, 2);
  EXPECT_TRUE(result.is_copier_alive);
  EXPECT_TRUE(result.did_call_frame_ready);
  ASSERT_TRUE(result.delivered_frame);
  EXPECT_EQ(result.delivered_frame->visible_rect().size(), kTestImageSize);
}

// Regression test for crbug.com/590435427.
TEST_F(StaticBitmapImageToVideoFrameCopierTest,
       ReadARGBPixelsSyncHandlesCopierDestructionDuringPaintImage) {
  SyncFallbackResult result;
  ASSERT_NO_FATAL_FAILURE(RunAsyncReadbackSyncFallback(
      kTestImageSize,
      base::BindOnce(
          [](std::unique_ptr<StaticBitmapImageToVideoFrameCopier>& copier) {
            // Simulates `viz::Gpu::EstablishGpuChannelSync()` flushing a
            // pending callback that triggers Oilpan sweeping and destroys the
            // owning `HTMLCanvasElement` (and thus `copier`).
            copier.reset();
          }),
      result));

  EXPECT_EQ(result.factory_call_count, 2);
  EXPECT_FALSE(result.is_copier_alive);
  EXPECT_FALSE(result.did_call_frame_ready);
  EXPECT_EQ(result.delivered_frame, nullptr);
}

}  // namespace
}  // namespace blink
