// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "gpu/command_buffer/common/iosurface_validation.h"

#include <CoreFoundation/CoreFoundation.h>
#include <CoreVideo/CoreVideo.h>
#include <IOSurface/IOSurfaceRef.h>

#include <cstdint>
#include <string>
#include <vector>

#include "base/apple/scoped_cftyperef.h"
#include "components/viz/common/resources/shared_image_format.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/mac/io_surface.h"

namespace gpu {
namespace {

struct IOSurfacePlaneInfo {
  int width;
  int height;
  int bytes_per_element = 0;
  int bytes_per_row = 0;
  int element_width = 0;
  int element_height = 0;
};

void AddInt(CFMutableDictionaryRef dict, CFStringRef key, int32_t value) {
  base::apple::ScopedCFTypeRef<CFNumberRef> num(
      CFNumberCreate(nullptr, kCFNumberSInt32Type, &value));
  CFDictionaryAddValue(dict, key, num.get());
}

gfx::ScopedIOSurface CreateIOSurfaceWithPlanes(
    gfx::Size size,
    uint32_t format,
    const std::vector<IOSurfacePlaneInfo>& planes) {
  base::apple::ScopedCFTypeRef<CFMutableDictionaryRef> properties(
      CFDictionaryCreateMutable(kCFAllocatorDefault, 0,
                                &kCFTypeDictionaryKeyCallBacks,
                                &kCFTypeDictionaryValueCallBacks));
  AddInt(properties.get(), kIOSurfaceWidth, size.width());
  AddInt(properties.get(), kIOSurfaceHeight, size.height());
  AddInt(properties.get(), kIOSurfacePixelFormat, static_cast<int32_t>(format));

  if (!planes.empty()) {
    base::apple::ScopedCFTypeRef<CFMutableArrayRef> planes_array(
        CFArrayCreateMutable(kCFAllocatorDefault, planes.size(),
                             &kCFTypeArrayCallBacks));
    for (const auto& plane : planes) {
      base::apple::ScopedCFTypeRef<CFMutableDictionaryRef> plane_dict(
          CFDictionaryCreateMutable(kCFAllocatorDefault, 0,
                                    &kCFTypeDictionaryKeyCallBacks,
                                    &kCFTypeDictionaryValueCallBacks));
      AddInt(plane_dict.get(), kIOSurfacePlaneWidth, plane.width);
      AddInt(plane_dict.get(), kIOSurfacePlaneHeight, plane.height);
      if (plane.bytes_per_element > 0) {
        AddInt(plane_dict.get(), kIOSurfacePlaneBytesPerElement,
               plane.bytes_per_element);
      }
      if (plane.bytes_per_row > 0) {
        AddInt(plane_dict.get(), kIOSurfacePlaneBytesPerRow,
               plane.bytes_per_row);
      }
      if (plane.element_width > 0) {
        AddInt(plane_dict.get(), kIOSurfacePlaneElementWidth,
               plane.element_width);
      }
      if (plane.element_height > 0) {
        AddInt(plane_dict.get(), kIOSurfacePlaneElementHeight,
               plane.element_height);
      }
      CFArrayAppendValue(planes_array.get(), plane_dict.get());
    }
    CFDictionaryAddValue(properties.get(), kIOSurfacePlaneInfo,
                         planes_array.get());
  }

  return gfx::ScopedIOSurface(IOSurfaceCreate(properties.get()));
}

TEST(IOSurfaceValidationTest, InconsistentPlaneSize) {
  constexpr gfx::Size kSize(256, 256);

  // For NV12, the UV plane (plane 1) must be half the height of the Y plane.
  std::vector<IOSurfacePlaneInfo> planes = {{.width = 256, .height = 256},
                                            {.width = 128, .height = 1}};
  gfx::ScopedIOSurface io_surface = CreateIOSurfaceWithPlanes(
      kSize, kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange, planes);
  ASSERT_TRUE(io_surface);

  std::string error;
  EXPECT_FALSE(ValidateIOSurface(io_surface, viz::MultiPlaneFormat::kNV12,
                                 kSize, /*cpu_access=*/false, &error));
  EXPECT_EQ(error, "IOSurface plane size does not match specified size.");
}

TEST(IOSurfaceValidationTest, InconsistentPlaneStride) {
  constexpr gfx::Size kSize(256, 256);

  // Plane 1 stride is smaller than the minimum required (128 * 2 = 256).
  // Omit bytes_per_element so IOSurfaceCreate() itself accepts the surface.
  std::vector<IOSurfacePlaneInfo> planes = {
      {.width = 256, .height = 256, .bytes_per_row = 256},
      {.width = 128, .height = 128, .bytes_per_row = 128}};
  gfx::ScopedIOSurface io_surface = CreateIOSurfaceWithPlanes(
      kSize, kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange, planes);
  ASSERT_TRUE(io_surface);

  std::string error;
  EXPECT_FALSE(ValidateIOSurface(io_surface, viz::MultiPlaneFormat::kNV12,
                                 kSize, /*cpu_access=*/false, &error));
  EXPECT_EQ(error, "IOSurface bytes per row is too small.");
}

// Regression test for crbug.com/591439025: non-1x1 element dimensions allow
// creating an underallocated IOSurface whose reported width/height/stride still
// match the requested format.
TEST(IOSurfaceValidationTest, InconsistentPlaneElementDimensions) {
  constexpr gfx::Size kSize(256, 256);

  // Control: 1x1 element dimensions succeed.
  {
    std::vector<IOSurfacePlaneInfo> planes = {{.width = 256,
                                               .height = 256,
                                               .bytes_per_element = 1,
                                               .bytes_per_row = 256,
                                               .element_width = 1,
                                               .element_height = 1},
                                              {.width = 128,
                                               .height = 128,
                                               .bytes_per_element = 2,
                                               .bytes_per_row = 256}};
    gfx::ScopedIOSurface io_surface = CreateIOSurfaceWithPlanes(
        kSize, kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange, planes);
    ASSERT_TRUE(io_surface);
    EXPECT_TRUE(ValidateIOSurface(io_surface, viz::MultiPlaneFormat::kNV12,
                                  kSize, /*cpu_access=*/false, nullptr));
  }

  // Plane 0 element_height = 32 underallocates the luma plane and must fail.
  {
    std::vector<IOSurfacePlaneInfo> planes = {{.width = 256,
                                               .height = 256,
                                               .bytes_per_element = 1,
                                               .bytes_per_row = 256,
                                               .element_height = 32},
                                              {.width = 128,
                                               .height = 128,
                                               .bytes_per_element = 2,
                                               .bytes_per_row = 256}};
    gfx::ScopedIOSurface io_surface = CreateIOSurfaceWithPlanes(
        kSize, kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange, planes);
    ASSERT_TRUE(io_surface);
    std::string error;
    EXPECT_FALSE(ValidateIOSurface(io_surface, viz::MultiPlaneFormat::kNV12,
                                   kSize, /*cpu_access=*/false, &error));
    EXPECT_EQ(error, "IOSurface plane element dimensions must be 1x1.");
  }

  // Plane 0 element_width = 2 must also fail.
  {
    std::vector<IOSurfacePlaneInfo> planes = {{.width = 256,
                                               .height = 256,
                                               .bytes_per_element = 1,
                                               .bytes_per_row = 256,
                                               .element_width = 2},
                                              {.width = 128,
                                               .height = 128,
                                               .bytes_per_element = 2,
                                               .bytes_per_row = 256}};
    gfx::ScopedIOSurface io_surface = CreateIOSurfaceWithPlanes(
        kSize, kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange, planes);
    ASSERT_TRUE(io_surface);
    std::string error;
    EXPECT_FALSE(ValidateIOSurface(io_surface, viz::MultiPlaneFormat::kNV12,
                                   kSize, /*cpu_access=*/false, &error));
    EXPECT_EQ(error, "IOSurface plane element dimensions must be 1x1.");
  }
}

TEST(IOSurfaceValidationTest, SinglePlaneElementDimensions) {
  constexpr gfx::Size kSize(256, 256);

  auto create_bgra = [&](int element_width, int element_height) {
    base::apple::ScopedCFTypeRef<CFMutableDictionaryRef> properties(
        CFDictionaryCreateMutable(kCFAllocatorDefault, 0,
                                  &kCFTypeDictionaryKeyCallBacks,
                                  &kCFTypeDictionaryValueCallBacks));
    AddInt(properties.get(), kIOSurfaceWidth, kSize.width());
    AddInt(properties.get(), kIOSurfaceHeight, kSize.height());
    AddInt(properties.get(), kIOSurfacePixelFormat,
           static_cast<int32_t>(kCVPixelFormatType_32BGRA));
    AddInt(properties.get(), kIOSurfaceBytesPerElement, 4);
    AddInt(properties.get(), kIOSurfaceBytesPerRow, kSize.width() * 4);
    if (element_width > 0) {
      AddInt(properties.get(), kIOSurfaceElementWidth, element_width);
    }
    if (element_height > 0) {
      AddInt(properties.get(), kIOSurfaceElementHeight, element_height);
    }
    return gfx::ScopedIOSurface(IOSurfaceCreate(properties.get()));
  };

  // Control: 1x1 element dimensions succeed.
  {
    gfx::ScopedIOSurface io_surface = create_bgra(1, 1);
    ASSERT_TRUE(io_surface);
    EXPECT_TRUE(ValidateIOSurface(io_surface,
                                  viz::SinglePlaneFormat::kBGRA_8888, kSize,
                                  /*cpu_access=*/false, nullptr));
  }

  // element_height = 32 must fail.
  {
    gfx::ScopedIOSurface io_surface = create_bgra(0, 32);
    ASSERT_TRUE(io_surface);
    std::string error;
    EXPECT_FALSE(ValidateIOSurface(io_surface,
                                   viz::SinglePlaneFormat::kBGRA_8888, kSize,
                                   /*cpu_access=*/false, &error));
    EXPECT_EQ(error, "IOSurface plane element dimensions must be 1x1.");
  }

  // element_width = 2 must fail.
  {
    gfx::ScopedIOSurface io_surface = create_bgra(2, 0);
    ASSERT_TRUE(io_surface);
    std::string error;
    EXPECT_FALSE(ValidateIOSurface(io_surface,
                                   viz::SinglePlaneFormat::kBGRA_8888, kSize,
                                   /*cpu_access=*/false, &error));
    EXPECT_EQ(error, "IOSurface plane element dimensions must be 1x1.");
  }
}

}  // namespace
}  // namespace gpu
