// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/viz/service/display_embedder/skia_output_device_vulkan.h"

#include <array>

#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gfx/geometry/rect.h"

namespace viz {
namespace {

TEST(SkiaOutputDeviceVulkanTest, PresentAccumulatesDamageOnOtherImages) {
  std::array<gfx::Rect, 3> damage;
  const gfx::Rect present_rect(10, 20, 30, 40);

  SkiaOutputDeviceVulkan::UpdateImageDamage(present_rect,
                                            /*presented_image_index=*/1,
                                            damage);

  EXPECT_EQ(damage[0], present_rect);
  EXPECT_EQ(damage[1], gfx::Rect());
  EXPECT_EQ(damage[2], present_rect);
}

TEST(SkiaOutputDeviceVulkanTest, PresentResetsDamageOfPresentedImage) {
  std::array<gfx::Rect, 3> damage = {
      gfx::Rect(0, 0, 5, 5), gfx::Rect(0, 0, 5, 5), gfx::Rect(0, 0, 5, 5)};
  const gfx::Rect present_rect(10, 20, 30, 40);

  SkiaOutputDeviceVulkan::UpdateImageDamage(present_rect,
                                            /*presented_image_index=*/0,
                                            damage);

  EXPECT_EQ(damage[0], gfx::Rect());
  gfx::Rect expected(0, 0, 5, 5);
  expected.Union(present_rect);
  EXPECT_EQ(damage[1], expected);
  EXPECT_EQ(damage[2], expected);
}

// crbug.com/399818727: an empty swap presents no image, so the pending
// damage of the still-acquired image must survive. Clearing it made later
// partial presents leave stale content (e.g. an old video frame) in other
// swapchain images, which flickered as the swapchain cycled.
TEST(SkiaOutputDeviceVulkanTest, EmptySwapPreservesPendingDamage) {
  const gfx::Rect pending(100, 100, 50, 50);
  std::array<gfx::Rect, 3> damage = {pending, pending, pending};

  SkiaOutputDeviceVulkan::UpdateImageDamage(gfx::Rect(),
                                            /*presented_image_index=*/1,
                                            damage);

  EXPECT_EQ(damage[0], pending);
  EXPECT_EQ(damage[1], pending);
  EXPECT_EQ(damage[2], pending);
}

}  // namespace
}  // namespace viz
