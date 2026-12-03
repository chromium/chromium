// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/capture_mode/camera_video_frame_handler.h"

#include <stddef.h>
#include <stdint.h>

#include <memory>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/read_only_shared_memory_region.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/unsafe_shared_memory_region.h"
#include "base/test/bind.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "components/viz/common/gpu/raster_context_provider.h"
#include "components/viz/common/resources/shared_image_format.h"
#include "components/viz/test/test_context_provider.h"
#include "components/viz/test/test_raster_interface.h"
#include "gpu/GLES2/gl2extchromium.h"
#include "gpu/command_buffer/client/client_shared_image.h"
#include "gpu/command_buffer/client/shared_image_interface.h"
#include "gpu/command_buffer/client/test_shared_image_interface.h"
#include "gpu/command_buffer/common/shared_image_capabilities.h"
#include "gpu/command_buffer/common/shared_image_usage.h"
#include "gpu/command_buffer/common/sync_token.h"
#include "gpu/config/gpu_feature_info.h"
#include "gpu/ipc/common/surface_handle.h"
#include "media/base/simple_sync_token_client.h"
#include "media/base/video_frame.h"
#include "media/capture/mojom/video_capture_buffer.mojom.h"
#include "services/video_capture/public/mojom/video_frame_handler.mojom.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/compositor/compositor.h"
#include "ui/gfx/buffer_types.h"
#include "ui/gfx/color_space.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"

#if BUILDFLAG(IS_WIN)
#include <algorithm>

#include "base/memory/shared_memory_mapping.h"
#include "ui/gfx/gpu_memory_buffer_handle.h"
#endif

namespace capture_mode {

namespace {

using ::testing::ElementsAre;

constexpr gfx::Size kSize(320, 240);
constexpr base::TimeDelta kTimestamp = base::Milliseconds(10);
constexpr double kFrameRate = 30.0;

class FakeContextFactory : public ui::ContextFactory {
 public:
  explicit FakeContextFactory(
      scoped_refptr<viz::RasterContextProvider> provider)
      : provider_(std::move(provider)) {}

  FakeContextFactory(const FakeContextFactory&) = delete;
  FakeContextFactory& operator=(const FakeContextFactory&) = delete;
  ~FakeContextFactory() override = default;

  // Sets the provider returned from now on, e.g. after a GPU context loss.
  void set_provider(scoped_refptr<viz::RasterContextProvider> provider) {
    provider_ = std::move(provider);
  }

  void CreateLayerTreeFrameSink(
      base::WeakPtr<ui::Compositor> compositor) override {}
  scoped_refptr<viz::RasterContextProvider>
  SharedMainThreadRasterContextProvider() override {
    return provider_;
  }
  void RemoveCompositor(ui::Compositor* compositor) override {}
  cc::TaskGraphRunner* GetTaskGraphRunner() override { return nullptr; }
  viz::FrameSinkId AllocateFrameSinkId() override { return viz::FrameSinkId(); }
  viz::SubtreeCaptureId AllocateSubtreeCaptureId() override {
    return viz::SubtreeCaptureId();
  }
  viz::HostFrameSinkManager* GetHostFrameSinkManager() override {
    return nullptr;
  }

 private:
  scoped_refptr<viz::RasterContextProvider> provider_;
};

// Creates a bound raster context provider whose shared images can back the
// produced frames, which on Windows requires GPU rasterization and D3D shared
// image support.
scoped_refptr<viz::TestContextProvider> CreateContextProvider() {
  auto provider = viz::TestContextProvider::CreateRaster();
  provider->BindToCurrentSequence();
  provider->GetWritableGpuFeatureInfo()
      .status_values[gpu::GPU_FEATURE_TYPE_GPU_TILE_RASTERIZATION] =
      gpu::kGpuFeatureStatusEnabled;
  auto capabilities = provider->SharedImageInterface()->GetCapabilities();
  capabilities.shared_image_d3d = true;
  provider->SharedImageInterface()->SetCapabilities(capabilities);
  return provider;
}

// Creates a ready frame of the given `pixel_format` and `coded_size`.
video_capture::mojom::ReadyFrameInBufferPtr CreateReadyFrame(
    media::VideoPixelFormat pixel_format,
    const gfx::Size& coded_size = kSize) {
  media::VideoFrameMetadata metadata;
  metadata.frame_rate = kFrameRate;
  auto info = media::mojom::VideoFrameInfo::New(
      kTimestamp, metadata, pixel_format, coded_size, gfx::Rect(coded_size),
      /*natural_size=*/coded_size, /*is_premapped=*/false,
      gfx::ColorSpace::CreateREC709(), /*strides=*/nullptr);
  return video_capture::mojom::ReadyFrameInBuffer::New(
      /*buffer_id=*/0, /*frame_feedback_id=*/0, std::move(info));
}

// Exports `shared_image` in a `VideoBufferHandle` like the video capture
// service delivers it, along with its creation sync token, which the export
// verifies.
media::mojom::VideoBufferHandlePtr ExportSharedImageHandle(
    gpu::ClientSharedImage& shared_image,
    bool is_rewritten_in_place,
    bool with_buffer_handle) {
  auto exported_shared_image = shared_image.Export(with_buffer_handle);
  return media::mojom::VideoBufferHandle::NewSharedImageHandle(
      media::mojom::SharedImageBufferHandleSet::New(
          std::move(exported_shared_image), shared_image.creation_sync_token(),
          is_rewritten_in_place));
}

class CameraVideoFrameHandlerTest : public testing::Test {
 protected:
  CameraVideoFrameHandlerTest() {
    // Pinned so the tests don't depend on the features' default states.
    feature_list_.InitFromCommandLine("UiGpuRasterization",
                                      "UseAutomaticSyncTokenManagement");
    provider_ = CreateContextProvider();
    context_factory_.set_provider(provider_);
  }

  // Creates a `VideoBufferHandle` holding a shared image handle. The Windows
  // D3D11 video capture path reuses its shared images between frames and
  // rewrites them in place, while other producers deliver write-once ones.
  media::mojom::VideoBufferHandlePtr CreateSharedImageHandle(
      bool is_rewritten_in_place = true,
      gpu::SharedImageUsageSet usage = gpu::SHARED_IMAGE_USAGE_RASTER_READ |
                                       gpu::SHARED_IMAGE_USAGE_DISPLAY_READ) {
    auto producer_shared_image = shared_image_interface()->CreateSharedImage(
        {viz::MultiPlaneFormat::kNV12, kSize, gfx::ColorSpace(), usage,
         "CameraVideoFrameTest"},
        gpu::kNullSurfaceHandle, gfx::BufferUsage::GPU_READ);
    CHECK(producer_shared_image);
    producer_shared_images_.push_back(producer_shared_image);
    return ExportSharedImageHandle(*producer_shared_image,
                                   is_rewritten_in_place,
                                   /*with_buffer_handle=*/false);
  }

#if BUILDFLAG(IS_WIN)
  // Creates a `VideoBufferHandle` like the Windows D3D11 video capture path
  // does: the exported shared image carries a DXGI handle with the region the
  // producer pre-maps the frames into, here filled with `premapped_value`.
  media::mojom::VideoBufferHandlePtr CreatePremappableSharedImageHandle(
      uint8_t premapped_value) {
    auto region = base::UnsafeSharedMemoryRegion::Create(
        media::VideoFrame::AllocationSize(media::PIXEL_FORMAT_NV12, kSize));
    CHECK(region.IsValid());
    base::WritableSharedMemoryMapping mapping = region.Map();
    std::ranges::fill(mapping.GetMemoryAsSpan<uint8_t>(), premapped_value);

    auto producer_shared_image = shared_image_interface()->CreateSharedImage(
        {viz::MultiPlaneFormat::kNV12, kSize, gfx::ColorSpace(),
         gpu::SHARED_IMAGE_USAGE_RASTER_READ |
             gpu::SHARED_IMAGE_USAGE_DISPLAY_READ,
         "CameraVideoFrameTest"},
        gpu::kNullSurfaceHandle, gfx::BufferUsage::SCANOUT_VEA_CPU_READ,
        gfx::GpuMemoryBufferHandle(
            gfx::DXGIHandle::CreateFakeForTest().CloneWithRegion(
                std::move(region))));
    CHECK(producer_shared_image);
    producer_shared_images_.push_back(producer_shared_image);
    return ExportSharedImageHandle(*producer_shared_image,
                                   /*is_rewritten_in_place=*/true,
                                   /*with_buffer_handle=*/true);
  }
#endif

  // Creates a holder for `buffer_handle` that produces frames with
  // `context_factory_`.
  std::unique_ptr<BufferHandleHolder> CreateHolder(
      media::mojom::VideoBufferHandlePtr buffer_handle) {
    return BufferHandleHolder::Create(
        std::move(buffer_handle), &context_factory_,
        base::BindLambdaForTesting([this] { ++require_mapped_frame_count_; }));
  }

  gpu::TestSharedImageInterface* shared_image_interface() {
    return provider_->SharedImageInterface();
  }

  // Releases `frame` with a new sync token, like a consumer does once it is
  // done reading it, and returns that token.
  gpu::SyncToken ReleaseFrame(scoped_refptr<media::VideoFrame> frame) {
    const gpu::SyncToken release_sync_token =
        shared_image_interface()->GenUnverifiedSyncToken();
    media::SimpleSyncTokenClient client(release_sync_token);
    frame->UpdateReleaseSyncToken(&client);
    return release_sync_token;
  }

  base::test::ScopedFeatureList feature_list_;
  scoped_refptr<viz::TestContextProvider> provider_;
  FakeContextFactory context_factory_{/*provider=*/nullptr};
  int require_mapped_frame_count_ = 0;

  // Kept alive like the video capture service does while buffers are in use.
  std::vector<scoped_refptr<gpu::ClientSharedImage>> producer_shared_images_;
};

TEST_F(CameraVideoFrameHandlerTest, SharedImageHandleWithoutGpuDropsFrames) {
  auto holder = BufferHandleHolder::Create(CreateSharedImageHandle(),
                                           /*context_factory=*/nullptr,
                                           base::DoNothing());
  ASSERT_TRUE(holder);

  EXPECT_FALSE(
      holder->OnFrameReadyInBuffer(CreateReadyFrame(media::PIXEL_FORMAT_NV12)));
}

TEST_F(CameraVideoFrameHandlerTest,
       SharedImageHandleWithoutContextProviderDropsFrames) {
  context_factory_.set_provider(nullptr);
  auto holder = CreateHolder(CreateSharedImageHandle());
  ASSERT_TRUE(holder);

  EXPECT_FALSE(
      holder->OnFrameReadyInBuffer(CreateReadyFrame(media::PIXEL_FORMAT_NV12)));
}

TEST_F(CameraVideoFrameHandlerTest, SharedImageHandleProducesFrame) {
  auto holder = CreateHolder(CreateSharedImageHandle());
  ASSERT_TRUE(holder);

  auto frame =
      holder->OnFrameReadyInBuffer(CreateReadyFrame(media::PIXEL_FORMAT_NV12));
  ASSERT_TRUE(frame);
  EXPECT_EQ(frame->format(), media::PIXEL_FORMAT_NV12);
  EXPECT_EQ(frame->coded_size(), kSize);
  EXPECT_TRUE(frame->HasSharedImage());
  EXPECT_EQ(frame->timestamp(), kTimestamp);
  EXPECT_TRUE(frame->metadata().read_lock_fences_enabled);
  EXPECT_EQ(frame->metadata().frame_rate, kFrameRate);
}

TEST_F(CameraVideoFrameHandlerTest,
       SharedImageHandleDropsFramesOfUnsupportedPixelFormat) {
  auto holder = CreateHolder(CreateSharedImageHandle());

  EXPECT_FALSE(
      holder->OnFrameReadyInBuffer(CreateReadyFrame(media::PIXEL_FORMAT_I420)));
}

TEST_F(CameraVideoFrameHandlerTest, SharedImageHandleDropsFramesOfAnotherSize) {
  auto holder = CreateHolder(CreateSharedImageHandle());

  EXPECT_FALSE(holder->OnFrameReadyInBuffer(
      CreateReadyFrame(media::PIXEL_FORMAT_NV12, gfx::Size(640, 480))));
}

TEST_F(CameraVideoFrameHandlerTest,
       SharedImageHandleDropsFramesOfAnotherFormat) {
  // The shared image is NV12.
  auto holder = CreateHolder(CreateSharedImageHandle());

  EXPECT_FALSE(
      holder->OnFrameReadyInBuffer(CreateReadyFrame(media::PIXEL_FORMAT_ARGB)));
}

TEST_F(CameraVideoFrameHandlerTest,
       SharedImageHandleWithoutRasterUsageDropsFrames) {
  auto holder = CreateHolder(CreateSharedImageHandle(
      /*is_rewritten_in_place=*/true,
      gpu::SharedImageUsageSet(gpu::SHARED_IMAGE_USAGE_DISPLAY_READ)));

  EXPECT_FALSE(
      holder->OnFrameReadyInBuffer(CreateReadyFrame(media::PIXEL_FORMAT_NV12)));
}

TEST_F(CameraVideoFrameHandlerTest,
       WriteOnceSharedImageFrameWaitsOnProducerSyncToken) {
  auto buffer_handle = CreateSharedImageHandle(/*is_rewritten_in_place=*/false);
  const gpu::SyncToken producer_sync_token =
      buffer_handle->get_shared_image_handle()->sync_token;
  ASSERT_TRUE(producer_sync_token.verified_flush());
  auto holder = CreateHolder(std::move(buffer_handle));

  auto frame =
      holder->OnFrameReadyInBuffer(CreateReadyFrame(media::PIXEL_FORMAT_NV12));
  ASSERT_TRUE(frame);
  EXPECT_EQ(frame->acquire_sync_token(), producer_sync_token);
  EXPECT_EQ(shared_image_interface()->num_update_shared_image_no_fence_calls(),
            0u);
}

TEST_F(CameraVideoFrameHandlerTest,
       RewrittenSharedImageIsUpdatedBeforeEachFrame) {
  auto holder = CreateHolder(CreateSharedImageHandle());

  gpu::SyncToken release_sync_token;
  for (size_t i = 1; i <= 3; ++i) {
    auto frame = holder->OnFrameReadyInBuffer(
        CreateReadyFrame(media::PIXEL_FORMAT_NV12));
    ASSERT_TRUE(frame);
    EXPECT_EQ(
        shared_image_interface()->num_update_shared_image_no_fence_calls(), i);
    EXPECT_TRUE(frame->acquire_sync_token().HasData());
    EXPECT_TRUE(frame->acquire_sync_token().verified_flush());
    release_sync_token = ReleaseFrame(std::move(frame));
  }

  // The import is destroyed once the last frame's reads are done.
  holder.reset();
  EXPECT_THAT(shared_image_interface()->MostRecentDestroyTokens(),
              ElementsAre(release_sync_token));
}

TEST_F(CameraVideoFrameHandlerTest,
       FrameOutlivingHolderOrdersSharedImageDestruction) {
  auto holder = CreateHolder(CreateSharedImageHandle());
  auto frame =
      holder->OnFrameReadyInBuffer(CreateReadyFrame(media::PIXEL_FORMAT_NV12));
  ASSERT_TRUE(frame);

  // The buffer is retired while a consumer still holds the frame.
  holder.reset();

  // The import is destroyed once the frame's reads are done.
  const gpu::SyncToken release_sync_token = ReleaseFrame(std::move(frame));
  EXPECT_THAT(shared_image_interface()->MostRecentDestroyTokens(),
              ElementsAre(release_sync_token));
}

TEST_F(CameraVideoFrameHandlerTest, SharedImageIsReimportedAfterContextLoss) {
  auto holder = CreateHolder(CreateSharedImageHandle());
  auto frame =
      holder->OnFrameReadyInBuffer(CreateReadyFrame(media::PIXEL_FORMAT_NV12));
  ASSERT_TRUE(frame);

  auto new_provider = CreateContextProvider();
  context_factory_.set_provider(new_provider);
  provider_->GetTestRasterInterface()->LoseContextCHROMIUM(
      GL_GUILTY_CONTEXT_RESET_ARB, GL_INNOCENT_CONTEXT_RESET_ARB);

  // A frame from the lost context is released after the loss. Its release
  // sync token orders the destruction of the lost context's import instead of
  // the next update of the backing.
  const gpu::SyncToken release_sync_token = ReleaseFrame(std::move(frame));
  EXPECT_THAT(shared_image_interface()->MostRecentDestroyTokens(),
              ElementsAre(release_sync_token));

  // The next frame is produced from an import into the new context.
  frame =
      holder->OnFrameReadyInBuffer(CreateReadyFrame(media::PIXEL_FORMAT_NV12));
  ASSERT_TRUE(frame);
  EXPECT_TRUE(new_provider->SharedImageInterface()->CheckSharedImageExists(
      frame->shared_image()->mailbox()));
  EXPECT_EQ(new_provider->SharedImageInterface()
                ->num_update_shared_image_no_fence_calls(),
            1u);
}

TEST_F(CameraVideoFrameHandlerTest,
       SharedImageFramesAreDroppedWhileContextIsLost) {
  auto holder = CreateHolder(CreateSharedImageHandle());
  ASSERT_TRUE(
      holder->OnFrameReadyInBuffer(CreateReadyFrame(media::PIXEL_FORMAT_NV12)));

  context_factory_.set_provider(nullptr);
  provider_->GetTestRasterInterface()->LoseContextCHROMIUM(
      GL_GUILTY_CONTEXT_RESET_ARB, GL_INNOCENT_CONTEXT_RESET_ARB);

  EXPECT_FALSE(
      holder->OnFrameReadyInBuffer(CreateReadyFrame(media::PIXEL_FORMAT_NV12)));
}

#if BUILDFLAG(IS_WIN)
TEST_F(CameraVideoFrameHandlerTest,
       SharedImageWithoutD3DSupportRequiresPremappedFrames) {
  auto capabilities = shared_image_interface()->GetCapabilities();
  capabilities.shared_image_d3d = false;
  shared_image_interface()->SetCapabilities(capabilities);
  auto holder = CreateHolder(CreateSharedImageHandle());

  EXPECT_FALSE(
      holder->OnFrameReadyInBuffer(CreateReadyFrame(media::PIXEL_FORMAT_NV12)));
  EXPECT_EQ(require_mapped_frame_count_, 1);
}

TEST_F(CameraVideoFrameHandlerTest,
       SharedImageWithoutGpuRasterizationUsesPremappedFrames) {
  constexpr uint8_t kPremappedValue = 0x42;
  provider_->GetWritableGpuFeatureInfo()
      .status_values[gpu::GPU_FEATURE_TYPE_GPU_TILE_RASTERIZATION] =
      gpu::kGpuFeatureStatusDisabled;
  auto holder =
      CreateHolder(CreatePremappableSharedImageHandle(kPremappedValue));

  // Frames that aren't pre-mapped are dropped, and pre-mapped ones requested.
  EXPECT_FALSE(
      holder->OnFrameReadyInBuffer(CreateReadyFrame(media::PIXEL_FORMAT_NV12)));
  EXPECT_EQ(require_mapped_frame_count_, 1);

  // Pre-mapped frames are produced from the pre-mapped region.
  auto ready_frame = CreateReadyFrame(media::PIXEL_FORMAT_NV12);
  ready_frame->frame_info->is_premapped = true;
  auto frame = holder->OnFrameReadyInBuffer(std::move(ready_frame));
  ASSERT_TRUE(frame);
  EXPECT_FALSE(frame->HasSharedImage());
  EXPECT_EQ(frame->data_span(media::VideoFrame::Plane::kY)[0], kPremappedValue);
  EXPECT_EQ(frame->metadata().frame_rate, kFrameRate);
  EXPECT_EQ(require_mapped_frame_count_, 1);
}

TEST_F(CameraVideoFrameHandlerTest,
       PremappedFramesWithoutPremappedRegionAreDropped) {
  provider_->GetWritableGpuFeatureInfo()
      .status_values[gpu::GPU_FEATURE_TYPE_GPU_TILE_RASTERIZATION] =
      gpu::kGpuFeatureStatusDisabled;
  // The shared image is exported without a buffer handle.
  auto holder = CreateHolder(CreateSharedImageHandle());

  for (int i = 0; i < 2; ++i) {
    auto ready_frame = CreateReadyFrame(media::PIXEL_FORMAT_NV12);
    ready_frame->frame_info->is_premapped = true;
    EXPECT_FALSE(holder->OnFrameReadyInBuffer(std::move(ready_frame)));
  }
  EXPECT_EQ(require_mapped_frame_count_, 0);
}
#endif

TEST_F(CameraVideoFrameHandlerTest, UnrecognizedHandleTypeDropsFrames) {
  // Any handle type produced by the video capture service that this consumer
  // does not support must not crash the browser process; its frames are
  // dropped.
  auto region = base::ReadOnlySharedMemoryRegion::Create(16).region;

  auto holder = BufferHandleHolder::Create(
      media::mojom::VideoBufferHandle::NewReadOnlyShmemRegion(
          std::move(region)),
      /*context_factory=*/nullptr, base::DoNothing());
  ASSERT_TRUE(holder);

  EXPECT_FALSE(
      holder->OnFrameReadyInBuffer(CreateReadyFrame(media::PIXEL_FORMAT_I420)));
}

TEST_F(CameraVideoFrameHandlerTest, UnsafeShmemHandleProducesFrame) {
  const size_t allocation_size =
      media::VideoFrame::AllocationSize(media::PIXEL_FORMAT_I420, kSize);
  auto region = base::UnsafeSharedMemoryRegion::Create(allocation_size);
  ASSERT_TRUE(region.IsValid());

  auto holder = BufferHandleHolder::Create(
      media::mojom::VideoBufferHandle::NewUnsafeShmemRegion(std::move(region)),
      /*context_factory=*/nullptr, base::DoNothing());
  ASSERT_TRUE(holder);

  auto frame =
      holder->OnFrameReadyInBuffer(CreateReadyFrame(media::PIXEL_FORMAT_I420));
  ASSERT_TRUE(frame);
  EXPECT_EQ(frame->format(), media::PIXEL_FORMAT_I420);
  EXPECT_EQ(frame->coded_size(), kSize);
}

TEST_F(CameraVideoFrameHandlerTest, UnsafeShmemHandleDropsFramesThatDontFit) {
  const size_t allocation_size =
      media::VideoFrame::AllocationSize(media::PIXEL_FORMAT_I420, kSize);
  auto region = base::UnsafeSharedMemoryRegion::Create(allocation_size);
  ASSERT_TRUE(region.IsValid());

  auto holder = BufferHandleHolder::Create(
      media::mojom::VideoBufferHandle::NewUnsafeShmemRegion(std::move(region)),
      /*context_factory=*/nullptr, base::DoNothing());
  ASSERT_TRUE(holder);

  // The frame described by the producer is larger than the buffer.
  EXPECT_FALSE(holder->OnFrameReadyInBuffer(
      CreateReadyFrame(media::PIXEL_FORMAT_I420, gfx::Size(640, 480))));
}

}  // namespace

}  // namespace capture_mode
