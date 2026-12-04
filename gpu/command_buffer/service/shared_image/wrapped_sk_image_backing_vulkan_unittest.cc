// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <utility>
#include <vector>

#include "base/functional/callback_helpers.h"
#include "base/memory/scoped_refptr.h"
#include "cc/test/pixel_comparator.h"
#include "cc/test/pixel_test_utils.h"
#include "components/viz/common/resources/shared_image_format.h"
#include "gpu/command_buffer/common/mailbox.h"
#include "gpu/command_buffer/common/shared_image_info.h"
#include "gpu/command_buffer/common/shared_image_usage.h"
#include "gpu/command_buffer/service/shared_context_state.h"
#include "gpu/command_buffer/service/shared_image/shared_image_backing.h"
#include "gpu/command_buffer/service/shared_image/shared_image_manager.h"
#include "gpu/command_buffer/service/shared_image/shared_image_representation.h"
#include "gpu/command_buffer/service/shared_image/shared_image_test_base.h"
#include "gpu/command_buffer/service/shared_image/wrapped_sk_image_backing_factory.h"
#include "gpu/command_buffer/service/vulkan_in_process_context_provider.h"
#include "gpu/ipc/common/surface_handle.h"
#include "gpu/vulkan/vulkan_device_queue.h"
#include "gpu/vulkan/vulkan_fence_helper.h"
#include "gpu/vulkan/vulkan_implementation.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkAlphaType.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkCanvas.h"
#include "third_party/skia/include/core/SkColor.h"
#include "third_party/skia/include/core/SkColorType.h"
#include "third_party/skia/include/core/SkImage.h"
#include "third_party/skia/include/core/SkImageInfo.h"
#include "third_party/skia/include/core/SkSurface.h"
#include "third_party/skia/include/core/SkSurfaceProps.h"
#include "third_party/skia/include/gpu/GpuTypes.h"
#include "third_party/skia/include/gpu/ganesh/GrBackendSemaphore.h"
#include "third_party/skia/include/gpu/ganesh/GrDirectContext.h"
#include "third_party/skia/include/gpu/ganesh/GrTypes.h"
#include "third_party/skia/include/gpu/ganesh/SkSurfaceGanesh.h"
#include "ui/gfx/color_space.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/skia_span_util.h"
#include "ui/gl/gl_context.h"
#include "ui/gl/gl_share_group.h"
#include "ui/gl/gl_surface.h"

namespace gpu {
namespace {

constexpr GrSurfaceOrigin kSurfaceOrigin = kTopLeft_GrSurfaceOrigin;
constexpr auto kColorSpace = gfx::ColorSpace::CreateSRGB();

class WrappedSkImageBackingDrDcVulkanTest : public SharedImageTestBase {};

// Verify that when a thread-safe WrappedSkImageBacking created on the GPU main
// context is wrapped for write access on the DrDC context, the underlying
// backend texture is retained until the DrDC command buffer has been submitted
// and completed on the GPU.
TEST_F(WrappedSkImageBackingDrDcVulkanTest,
       CrossContextWriteRetainsTextureUntilDrDcSubmitCompletes) {
  ASSERT_NO_FATAL_FAILURE(InitializeContext(GrContextType::kVulkan));

  auto* main_device_queue = vulkan_context_provider_->GetDeviceQueue();
  auto drdc_device_queue = std::make_unique<VulkanDeviceQueue>(
      vulkan_implementation_->GetVulkanInstance());
  ASSERT_TRUE(drdc_device_queue->InitializeForCompositorGpuThread(
      main_device_queue->GetVulkanPhysicalDevice(),
      main_device_queue->GetVulkanDevice(), main_device_queue->GetVulkanQueue(),
      main_device_queue->GetVulkanQueueLockContext(),
      main_device_queue->GetVulkanQueueIndex(),
      main_device_queue->enabled_extensions(),
      main_device_queue->enabled_device_features_2(),
      main_device_queue->vma_allocator()));
  auto drdc_vk_context_provider =
      VulkanInProcessContextProvider::CreateForCompositorGpuThread(
          vulkan_implementation_.get(), std::move(drdc_device_queue),
          /*sync_cpu_memory_limit=*/0);
  ASSERT_TRUE(drdc_vk_context_provider);

  auto drdc_context_state = base::MakeRefCounted<SharedContextState>(
      base::MakeRefCounted<gl::GLShareGroup>(), gl_surface_, gl_context_,
      /*use_virtualized_gl_contexts=*/false, base::DoNothing(),
      GrContextType::kVulkan, drdc_vk_context_provider.get(),
      /*dawn_context_provider=*/nullptr, /*peak_memory_monitor=*/nullptr,
      /*direct_rendering_display_compositor_enabled=*/true,
      /*created_on_compositor_gpu_thread=*/true);
  ASSERT_TRUE(
      drdc_context_state->InitializeSkia(gpu_preferences_, gpu_workarounds_));

  auto backing_factory =
      std::make_unique<WrappedSkImageBackingFactory>(context_state_);
  constexpr gfx::Size kSize(64, 64);
  constexpr auto kFormat = viz::SinglePlaneFormat::kRGBA_8888;
  constexpr SharedImageUsageSet kDrDcUsage =
      SHARED_IMAGE_USAGE_DISPLAY_READ | SHARED_IMAGE_USAGE_DISPLAY_WRITE;
  const Mailbox mailbox = Mailbox::Generate();

  auto backing = backing_factory->CreateSharedImage(
      mailbox,
      {kFormat, kSize, kColorSpace, kSurfaceOrigin, kPremul_SkAlphaType,
       kDrDcUsage, "DrDcCrossContextWriteTest"},
      kNullSurfaceHandle, /*is_thread_safe=*/true);
  ASSERT_TRUE(backing);

  std::unique_ptr<SharedImageRepresentationFactoryRef> shared_image =
      shared_image_manager_.Register(std::move(backing), &memory_type_tracker_);

  // Record and flush a clear on `drdc_context_state` before submitting.
  auto drdc_rep = shared_image_representation_factory_.ProduceSkia(
      mailbox, drdc_context_state);
  ASSERT_TRUE(drdc_rep);
  std::vector<GrBackendSemaphore> begin_semaphores;
  std::vector<GrBackendSemaphore> end_semaphores;
  auto scoped_write = drdc_rep->BeginScopedWriteAccess(
      /*final_msaa_count=*/1, SkSurfaceProps(), &begin_semaphores,
      &end_semaphores, SharedImageRepresentation::AllowUnclearedAccess::kYes);
  ASSERT_TRUE(scoped_write);
  scoped_write->surface()->getCanvas()->clear(SkColors::kGreen);
  drdc_context_state->gr_context()->flush(scoped_write->surface());
  scoped_write.reset();
  drdc_rep.reset();

  // Drop the SharedImage reference and run cleanup on the GPU main context.
  shared_image.reset();
  context_state_->FlushAndSubmit(/*sync_to_cpu=*/true);
  main_device_queue->GetFenceHelper()->PerformImmediateCleanup();

  // Submit `drdc_context_state`'s recorded work and run cleanup on both
  // contexts.
  EXPECT_TRUE(drdc_context_state->gr_context()->submit(GrSyncCpu::kYes));
  drdc_context_state->gr_context()->checkAsyncWorkCompletion();
  drdc_vk_context_provider->GetDeviceQueue()
      ->GetFenceHelper()
      ->PerformImmediateCleanup();

  context_state_->FlushAndSubmit(/*sync_to_cpu=*/true);
  main_device_queue->GetFenceHelper()->PerformImmediateCleanup();

  drdc_context_state.reset();
  drdc_vk_context_provider->Destroy();
}

// Verify that when a thread-safe WrappedSkImageBacking created on the GPU main
// context is read via ScopedReadAccess::CreateSkImage() on the DrDC context,
// the underlying backend texture is retained until the DrDC command buffer has
// been submitted and completed on the GPU, and the caller's release proc still
// runs.
TEST_F(WrappedSkImageBackingDrDcVulkanTest,
       CrossContextReadRetainsTextureUntilDrDcSubmitCompletes) {
  ASSERT_NO_FATAL_FAILURE(InitializeContext(GrContextType::kVulkan));

  auto* main_device_queue = vulkan_context_provider_->GetDeviceQueue();
  auto drdc_device_queue = std::make_unique<VulkanDeviceQueue>(
      vulkan_implementation_->GetVulkanInstance());
  ASSERT_TRUE(drdc_device_queue->InitializeForCompositorGpuThread(
      main_device_queue->GetVulkanPhysicalDevice(),
      main_device_queue->GetVulkanDevice(), main_device_queue->GetVulkanQueue(),
      main_device_queue->GetVulkanQueueLockContext(),
      main_device_queue->GetVulkanQueueIndex(),
      main_device_queue->enabled_extensions(),
      main_device_queue->enabled_device_features_2(),
      main_device_queue->vma_allocator()));
  auto drdc_vk_context_provider =
      VulkanInProcessContextProvider::CreateForCompositorGpuThread(
          vulkan_implementation_.get(), std::move(drdc_device_queue),
          /*sync_cpu_memory_limit=*/0);
  ASSERT_TRUE(drdc_vk_context_provider);

  auto drdc_context_state = base::MakeRefCounted<SharedContextState>(
      base::MakeRefCounted<gl::GLShareGroup>(), gl_surface_, gl_context_,
      /*use_virtualized_gl_contexts=*/false, base::DoNothing(),
      GrContextType::kVulkan, drdc_vk_context_provider.get(),
      /*dawn_context_provider=*/nullptr, /*peak_memory_monitor=*/nullptr,
      /*direct_rendering_display_compositor_enabled=*/true,
      /*created_on_compositor_gpu_thread=*/true);
  ASSERT_TRUE(
      drdc_context_state->InitializeSkia(gpu_preferences_, gpu_workarounds_));

  auto backing_factory =
      std::make_unique<WrappedSkImageBackingFactory>(context_state_);
  constexpr gfx::Size kSize(64, 64);
  constexpr auto kFormat = viz::SinglePlaneFormat::kRGBA_8888;
  constexpr SharedImageUsageSet kDrDcUsage =
      SHARED_IMAGE_USAGE_DISPLAY_READ | SHARED_IMAGE_USAGE_DISPLAY_WRITE;
  const Mailbox mailbox = Mailbox::Generate();

  SkBitmap src_bitmap = MakeRedBitmap(kRGBA_8888_SkColorType, kSize);
  auto backing = backing_factory->CreateSharedImage(
      mailbox,
      {kFormat, kSize, kColorSpace, kSurfaceOrigin, kPremul_SkAlphaType,
       kDrDcUsage, "DrDcCrossContextReadTest"},
      /*is_thread_safe=*/true, gfx::SkPixmapToSpan(src_bitmap.pixmap()));
  ASSERT_TRUE(backing);

  std::unique_ptr<SharedImageRepresentationFactoryRef> shared_image =
      shared_image_manager_.Register(std::move(backing), &memory_type_tracker_);

  // Sample the SharedImage on `drdc_context_state` via CreateSkImage() and
  // flush without submitting yet.
  auto drdc_target = SkSurfaces::RenderTarget(
      drdc_context_state->gr_context(), skgpu::Budgeted::kYes,
      SkImageInfo::Make(kSize.width(), kSize.height(), kRGBA_8888_SkColorType,
                        kPremul_SkAlphaType));
  ASSERT_TRUE(drdc_target);

  bool caller_release_called = false;
  auto caller_release_proc = [](void* context) {
    *static_cast<bool*>(context) = true;
  };
  {
    auto drdc_rep = shared_image_representation_factory_.ProduceSkia(
        mailbox, drdc_context_state);
    ASSERT_TRUE(drdc_rep);
    std::vector<GrBackendSemaphore> begin_semaphores;
    std::vector<GrBackendSemaphore> end_semaphores;
    auto scoped_read =
        drdc_rep->BeginScopedReadAccess(&begin_semaphores, &end_semaphores);
    ASSERT_TRUE(scoped_read);
    auto sk_image = scoped_read->CreateSkImage(
        drdc_context_state.get(), caller_release_proc, &caller_release_called);
    ASSERT_TRUE(sk_image);
    drdc_target->getCanvas()->drawImage(sk_image, 0, 0);
    drdc_context_state->gr_context()->flush(drdc_target.get());
  }

  // Drop the SharedImage reference and run cleanup on the GPU main context
  // before `drdc_context_state` submits.
  shared_image.reset();
  context_state_->FlushAndSubmit(/*sync_to_cpu=*/true);
  EXPECT_FALSE(caller_release_called);

  // Submit `drdc_context_state`'s recorded work and verify both the caller
  // release proc ran and the sampled pixels are intact.
  EXPECT_TRUE(drdc_context_state->gr_context()->submit(GrSyncCpu::kYes));
  drdc_context_state->gr_context()->checkAsyncWorkCompletion();
  EXPECT_TRUE(caller_release_called);

  SkBitmap dst_bitmap;
  dst_bitmap.allocPixels(src_bitmap.info());
  ASSERT_TRUE(drdc_target->readPixels(dst_bitmap, 0, 0));
  EXPECT_TRUE(
      cc::MatchesBitmap(dst_bitmap, src_bitmap, cc::ExactPixelComparator()));

  drdc_target.reset();
  drdc_context_state.reset();
  drdc_vk_context_provider->Destroy();
}

}  // namespace
}  // namespace gpu
