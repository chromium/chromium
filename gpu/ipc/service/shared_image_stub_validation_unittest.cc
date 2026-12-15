// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "gpu/ipc/service/shared_image_stub_validation.h"

#include <utility>

#include "base/memory/unsafe_shared_memory_region.h"
#include "components/viz/common/resources/shared_image_format.h"
#include "gpu/command_buffer/common/shared_image_info.h"
#include "gpu/command_buffer/common/shared_image_usage.h"
#include "services/viz/privileged/mojom/gl/gpu_client_type.mojom.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkAlphaType.h"
#include "third_party/skia/include/gpu/ganesh/GrTypes.h"
#include "ui/gfx/color_space.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/gpu_memory_buffer_handle.h"

namespace gpu {
namespace {

TEST(SharedImageStubValidationTest, NullGpuMemoryBufferHandleRejected) {
  gfx::GpuMemoryBufferHandle handle;
  EXPECT_FALSE(ValidateGpuMemoryBufferHandle(
      viz::mojom::GpuClientType::kRenderer, handle));
}

TEST(SharedImageStubValidationTest, SharedMemoryGpuMemoryBufferHandleAccepted) {
  auto region = base::UnsafeSharedMemoryRegion::Create(64);
  ASSERT_TRUE(region.IsValid());
  gfx::GpuMemoryBufferHandle handle(std::move(region));
  EXPECT_TRUE(ValidateGpuMemoryBufferHandle(
      viz::mojom::GpuClientType::kRenderer, handle));
}

TEST(SharedImageStubValidationTest, ValidClientInfoAccepted) {
  SharedImageMetadata metadata;
  metadata.format = viz::SinglePlaneFormat::kRGBA_8888;
  metadata.size = gfx::Size(64, 64);
  metadata.color_space = gfx::ColorSpace::CreateSRGB();
  metadata.surface_origin = kTopLeft_GrSurfaceOrigin;
  metadata.alpha_type = kPremul_SkAlphaType;
  metadata.usage =
      SHARED_IMAGE_USAGE_RASTER_READ | SHARED_IMAGE_USAGE_RASTER_WRITE;
  EXPECT_TRUE(
      ValidateClientInfo(viz::mojom::GpuClientType::kRenderer, metadata));
}

TEST(SharedImageStubValidationTest, InvalidClientInfoNotAccepted) {
  SharedImageMetadata metadata;
  metadata.format = viz::SinglePlaneFormat::kR_16;
  metadata.size = gfx::Size(64, 64);
  metadata.color_space = gfx::ColorSpace::CreateSRGB();
  metadata.surface_origin = kTopLeft_GrSurfaceOrigin;
  metadata.alpha_type = kPremul_SkAlphaType;
  metadata.usage =
      SHARED_IMAGE_USAGE_RASTER_READ | SHARED_IMAGE_USAGE_RASTER_WRITE;
  EXPECT_FALSE(
      ValidateClientInfo(viz::mojom::GpuClientType::kRenderer, metadata));
}

}  // namespace
}  // namespace gpu
