// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "gpu/command_buffer/service/shared_memory_region_wrapper.h"

#include "base/containers/span.h"
#include "components/viz/common/resources/shared_image_format_utils.h"
#include "gpu/command_buffer/common/shared_image_usage.h"
#include "gpu/command_buffer/service/shared_image/shared_memory_image_backing_factory.h"
#include "gpu/config/gpu_preferences.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace gpu {
namespace {

gfx::GpuMemoryBufferHandle CreateGpuMemoryBufferHandle(
    const gfx::Size& size,
    viz::SharedImageFormat format) {
  return SharedMemoryImageBackingFactory::CreateGpuMemoryBufferHandle(size,
                                                                      format);
}

TEST(SharedMemoryRegionWrapperTest, SinglePlaneRGBA_8888) {
  constexpr gfx::Size size(100, 100);
  constexpr viz::SharedImageFormat format = viz::SinglePlaneFormat::kRGBA_8888;

  auto handle = CreateGpuMemoryBufferHandle(size, format);

  SharedMemoryRegionWrapper wrapper;
  EXPECT_TRUE(wrapper.Initialize(std::move(handle), size, format));
  EXPECT_EQ(wrapper.GetMemory(0).size(), 40000u);
}

TEST(SharedMemoryRegionWrapperTest, MultiPlaneY_UV_420) {
  constexpr gfx::Size size(100, 100);
  constexpr viz::SharedImageFormat format = viz::MultiPlaneFormat::kNV12;

  auto handle = CreateGpuMemoryBufferHandle(size, format);

  SharedMemoryRegionWrapper wrapper;
  EXPECT_TRUE(wrapper.Initialize(std::move(handle), size, format));

  base::span<const uint8_t> memory_planes = wrapper.GetMemoryPlanes();
  base::span<const uint8_t> memory_y_plane = wrapper.GetMemory(0);
  base::span<const uint8_t> memory_uv_plane = wrapper.GetMemory(1);

  // Y plane is 100*100*1 bytes and UV plane is 50*50*2 bytes after Y plane.
  EXPECT_EQ(memory_y_plane.data(), memory_planes.data());
  EXPECT_EQ(memory_y_plane.size(), 10000u);
  EXPECT_EQ(memory_uv_plane.data(), memory_planes.subspan(10000u).data());
  EXPECT_EQ(memory_uv_plane.size(), 5000u);
}

TEST(SharedMemoryRegionWrapperTest, MultiPlaneY_V_U_420) {
  constexpr gfx::Size size(100, 100);
  constexpr viz::SharedImageFormat format = viz::MultiPlaneFormat::kYV12;

  auto handle = CreateGpuMemoryBufferHandle(size, format);

  SharedMemoryRegionWrapper wrapper;
  EXPECT_TRUE(wrapper.Initialize(std::move(handle), size, format));

  base::span<const uint8_t> memory_planes = wrapper.GetMemoryPlanes();
  base::span<const uint8_t> memory_y_plane = wrapper.GetMemory(0);
  base::span<const uint8_t> memory_v_plane = wrapper.GetMemory(1);
  base::span<const uint8_t> memory_u_plane = wrapper.GetMemory(2);

  // Y plane is 100*100*1 bytes, V plane is 50*50*1 bytes after Y plane, and U
  // plane is 50*50*1 bytes after V plane.
  EXPECT_EQ(memory_y_plane.data(), memory_planes.data());
  EXPECT_EQ(memory_y_plane.size(), 10000u);
  EXPECT_EQ(memory_v_plane.data(), memory_planes.subspan(10000u).data());
  EXPECT_EQ(memory_v_plane.size(), 2500u);
  EXPECT_EQ(memory_u_plane.data(), memory_planes.subspan(12500u).data());
  EXPECT_EQ(memory_u_plane.size(), 2500u);
}

TEST(SharedMemoryRegionWrapperTest, BufferTooSmallWrongFormat) {
  constexpr gfx::Size size(100, 100);
  constexpr viz::SharedImageFormat format = viz::MultiPlaneFormat::kNV12;

  auto handle = CreateGpuMemoryBufferHandle(size, viz::SinglePlaneFormat::kR_8);

  SharedMemoryRegionWrapper wrapper;
  EXPECT_FALSE(wrapper.Initialize(std::move(handle), size, format));
}

TEST(SharedMemoryRegionWrapperTest, BufferTooSmallWrongSize) {
  constexpr gfx::Size size(100, 100);
  constexpr viz::SharedImageFormat format = viz::MultiPlaneFormat::kNV12;

  auto handle = CreateGpuMemoryBufferHandle(size, format);

  SharedMemoryRegionWrapper wrapper;
  EXPECT_FALSE(
      wrapper.Initialize(std::move(handle), gfx::Size(200, 200), format));
}

// Y210 has no SkColorType at the image size (each texel of its packed 4:2:2
// layout holds two pixels), so the backing can't wrap its memory in SkPixmaps.
TEST(SharedMemoryImageBackingFactoryTest, Y210Unsupported) {
  SharedMemoryImageBackingFactory factory;
  constexpr gfx::Size size(100, 100);
  EXPECT_TRUE(factory.CanCreateSharedImage(
      SHARED_IMAGE_USAGE_CPU_WRITE_ONLY, viz::SinglePlaneFormat::kY410, size,
      /*thread_safe=*/false, gfx::SHARED_MEMORY_BUFFER, GrContextType::kGL,
      {}));
  EXPECT_FALSE(factory.CanCreateSharedImage(
      SHARED_IMAGE_USAGE_CPU_WRITE_ONLY, viz::SinglePlaneFormat::kY210, size,
      /*thread_safe=*/false, gfx::SHARED_MEMORY_BUFFER, GrContextType::kGL,
      {}));
}

}  // namespace
}  // namespace gpu
