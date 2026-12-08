// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "gpu/ipc/service/gpu_init_ozone.h"

#include <algorithm>

#include "base/command_line.h"
#include "base/test/task_environment.h"
#include "gpu/config/gpu_feature_info.h"
#include "gpu/config/gpu_feature_type.h"
#include "gpu/config/gpu_info.h"
#include "gpu/config/gpu_preferences.h"
#include "gpu/config/gpu_util.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gl/buildflags.h"
#include "ui/ozone/public/ozone_platform.h"

namespace gpu {

TEST(GpuInitOzoneTest, MaybeDisableVulkanCompositing) {
  base::test::SingleThreadTaskEnvironment task_environment;
  ui::OzonePlatform::InitParams params;
  params.single_process = true;
  ui::OzonePlatform::InitializeForGPU(params);

  base::CommandLine command_line(base::CommandLine::NO_PROGRAM);
  GPUInfo gpu_info;
  GpuPreferences gpu_preferences;
  gpu_preferences.ignore_gpu_blocklist = true;
  gpu_preferences.gr_context_type = GrContextType::kVulkan;
  gpu_preferences.use_vulkan = VulkanImplementationName::kForcedNative;
  gpu_preferences.fallback_gr_context_types = {GrContextType::kVulkan,
                                               GrContextType::kGL};

  GpuFeatureInfo gpu_feature_info =
      ComputeGpuFeatureInfo(gpu_info, gpu_preferences, &command_line, nullptr);
  gpu_feature_info.status_values[GPU_FEATURE_TYPE_VULKAN] =
      kGpuFeatureStatusEnabled;

  gpu_init_internal::MaybeDisableVulkanCompositing(gpu_feature_info,
                                                   gpu_preferences);

  if (ui::OzonePlatform::RunningOnWaylandForTest()) {
    EXPECT_EQ(gpu_feature_info.status_values[GPU_FEATURE_TYPE_VULKAN],
              kGpuFeatureStatusDisabled);
    EXPECT_EQ(gpu_preferences.use_vulkan, VulkanImplementationName::kNone);
    EXPECT_FALSE(std::ranges::contains(
        gpu_preferences.fallback_gr_context_types, GrContextType::kVulkan));

    EXPECT_TRUE(TryFallbackGrContextTypesIfNeeded(
        gpu_feature_info, gpu_preferences, gpu_info, &command_line));
    EXPECT_EQ(gpu_preferences.gr_context_type, GrContextType::kGL);
    EXPECT_EQ(gpu_feature_info.status_values[GPU_FEATURE_TYPE_VULKAN],
              kGpuFeatureStatusDisabled);
#if BUILDFLAG(USE_WEBGPU_ON_VULKAN_VIA_GL_INTEROP)
    gpu_init_internal::MaybeDisableWebGPUOnVulkanViaGLInterop(gpu_feature_info);
    EXPECT_TRUE(gpu_feature_info.IsFeatureEnabled(
        GPU_FEATURE_TYPE_WEBGPU_ON_VK_VIA_GL_INTEROP));
#endif

    // Graphite-Vulkan keeps its Vulkan implementation.
    gpu_preferences.gr_context_type = GrContextType::kGraphiteVulkan;
    gpu_preferences.use_vulkan = VulkanImplementationName::kNative;
    gpu_init_internal::MaybeDisableVulkanCompositing(gpu_feature_info,
                                                     gpu_preferences);
    EXPECT_EQ(gpu_preferences.use_vulkan, VulkanImplementationName::kNative);
  } else {
    EXPECT_EQ(gpu_feature_info.status_values[GPU_FEATURE_TYPE_VULKAN],
              kGpuFeatureStatusEnabled);
    EXPECT_EQ(gpu_preferences.use_vulkan,
              VulkanImplementationName::kForcedNative);
    EXPECT_TRUE(std::ranges::contains(gpu_preferences.fallback_gr_context_types,
                                      GrContextType::kVulkan));
  }
}

}  // namespace gpu
