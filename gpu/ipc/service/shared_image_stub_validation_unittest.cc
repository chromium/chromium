// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "gpu/ipc/service/shared_image_stub_validation.h"

#include <utility>

#include "base/memory/unsafe_shared_memory_region.h"
#include "build/build_config.h"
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

#if BUILDFLAG(IS_MAC)
#include <CoreFoundation/CoreFoundation.h>
#include <CoreVideo/CoreVideo.h>
#include <IOSurface/IOSurfaceRef.h>

#include <cstdint>

#include "base/apple/scoped_cftyperef.h"
#include "ui/gfx/mac/io_surface.h"
#endif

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

#if BUILDFLAG(IS_MAC)
gfx::GpuMemoryBufferHandle CreateNV12IOSurfaceHandle(uint32_t pixel_format) {
  auto add_int = [](CFMutableDictionaryRef dict, CFStringRef key,
                    int32_t value) {
    base::apple::ScopedCFTypeRef<CFNumberRef> num(
        CFNumberCreate(nullptr, kCFNumberSInt32Type, &value));
    CFDictionaryAddValue(dict, key, num.get());
  };

  base::apple::ScopedCFTypeRef<CFMutableDictionaryRef> props(
      CFDictionaryCreateMutable(kCFAllocatorDefault, 0,
                                &kCFTypeDictionaryKeyCallBacks,
                                &kCFTypeDictionaryValueCallBacks));
  add_int(props.get(), kIOSurfaceWidth, 64);
  add_int(props.get(), kIOSurfaceHeight, 64);
  add_int(props.get(), kIOSurfacePixelFormat,
          static_cast<int32_t>(pixel_format));
  base::apple::ScopedCFTypeRef<CFMutableArrayRef> planes(
      CFArrayCreateMutable(kCFAllocatorDefault, 2, &kCFTypeArrayCallBacks));
  for (int i = 0; i < 2; ++i) {
    base::apple::ScopedCFTypeRef<CFMutableDictionaryRef> plane(
        CFDictionaryCreateMutable(kCFAllocatorDefault, 0,
                                  &kCFTypeDictionaryKeyCallBacks,
                                  &kCFTypeDictionaryValueCallBacks));
    add_int(plane.get(), kIOSurfacePlaneWidth, i == 0 ? 64 : 32);
    add_int(plane.get(), kIOSurfacePlaneHeight, i == 0 ? 64 : 32);
    add_int(plane.get(), kIOSurfacePlaneBytesPerElement, i == 0 ? 1 : 2);
    add_int(plane.get(), kIOSurfacePlaneBytesPerRow, 64);
    CFArrayAppendValue(planes.get(), plane.get());
  }
  CFDictionaryAddValue(props.get(), kIOSurfacePlaneInfo, planes.get());
  gfx::ScopedIOSurface io_surface(IOSurfaceCreate(props.get()));
  return io_surface ? gfx::GpuMemoryBufferHandle(std::move(io_surface))
                    : gfx::GpuMemoryBufferHandle();
}

TEST(SharedImageStubValidationTest, UncompressedIOSurfaceAccepted) {
  gfx::GpuMemoryBufferHandle handle = CreateNV12IOSurfaceHandle(
      kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange);
  ASSERT_FALSE(handle.is_null());
  EXPECT_TRUE(ValidateGpuMemoryBufferHandle(
      viz::mojom::GpuClientType::kRenderer, handle));
  EXPECT_TRUE(ValidateGpuMemoryBufferHandle(viz::mojom::GpuClientType::kBrowser,
                                            handle));
}

// Scoped to macOS because GpuMemoryBufferHandle(ScopedIOSurface) exports the
// IOSurface via mach_make_memory_entry_64 on iOS, which is unsupported for
// non-CPU-accessible compressed formats.
TEST(SharedImageStubValidationTest, CompressedIOSurfaceRejected) {
  gfx::GpuMemoryBufferHandle handle = CreateNV12IOSurfaceHandle(
      kCVPixelFormatType_Lossless_420YpCbCr8BiPlanarVideoRange);
  ASSERT_FALSE(handle.is_null());
  EXPECT_FALSE(ValidateGpuMemoryBufferHandle(
      viz::mojom::GpuClientType::kRenderer, handle));
  EXPECT_FALSE(ValidateGpuMemoryBufferHandle(
      viz::mojom::GpuClientType::kBrowser, handle));
}
#endif  // BUILDFLAG(IS_MAC)

}  // namespace
}  // namespace gpu
