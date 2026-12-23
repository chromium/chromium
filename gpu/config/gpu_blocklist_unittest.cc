// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "gpu/config/gpu_blocklist.h"

#include <cstdint>
#include <set>
#include <utility>
#include <vector>

#include "build/build_config.h"
#include "gpu/config/gpu_driver_bug_list_autogen.h"
#include "gpu/config/gpu_feature_type.h"
#include "gpu/config/gpu_info.h"
#include "gpu/config/software_rendering_list_autogen.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/re2/src/re2/re2.h"

#if BUILDFLAG(IS_WIN)
#include <d3dcommon.h>
#endif

namespace gpu {

class GpuBlocklistTest : public testing::Test {
 public:
  GpuBlocklistTest() = default;
  ~GpuBlocklistTest() override = default;

  const GPUInfo& gpu_info() const { return gpu_info_; }

  void RunFeatureTest(GpuFeatureType feature_type) {
    const std::array<const int, 1> kFeatureListForEntry1 = {feature_type};
    const GpuControlList::Device kDevicesForEntry1[1] = {{0x0640, 0x0}};
    const std::array<GpuControlList::Entry, 1> kTestEntries = {{{
        1,                                  // id
        "Test entry",                       // description
        base::span(kFeatureListForEntry1),  // features
        base::span<const char* const>(),    // DisabledExtensions
        base::span<const char* const>(),    // DisabledWebGLExtensions
        base::span<const uint32_t>(),       // CrBugs
        {
            GpuControlList::kOsMacosx,  // os_type
            {GpuControlList::kUnknown, GpuControlList::kVersionStyleNumerical,
             GpuControlList::kVersionSchemaCommon, nullptr,
             nullptr},                             // os_version
            0x10de,                                // vendor_id
            base::span(kDevicesForEntry1),         // Devices
            GpuControlList::kMultiGpuCategoryAny,  // multi_gpu_category
            GpuControlList::kMultiGpuStyleNone,    // multi_gpu_style
            nullptr,                               // driver info
            nullptr,                               // GL strings
            nullptr,                               // machine model info
            nullptr,                               // Intel conditions
            nullptr,                               // more conditions
        },
        base::span<GpuControlList::Conditions>(),  // exceptions
    }}};
    std::unique_ptr<GpuBlocklist> blocklist =
        GpuBlocklist::Create(kTestEntries);
    std::set<int> type = blocklist->MakeDecision(GpuBlocklist::kOsMacosx,
                                                 "10.12.3", gpu_info(), {});
    EXPECT_EQ(1u, type.size());
    EXPECT_EQ(1u, type.count(feature_type));
  }

 protected:
  void SetUp() override {
    gpu_info_.gpu.vendor_id = 0x10de;
    gpu_info_.gpu.device_id = 0x0640;
    gpu_info_.gpu.driver_vendor = "NVIDIA";
    gpu_info_.gpu.driver_version = "1.6.18";
    gpu_info_.machine_model_name = "MacBookPro";
    gpu_info_.machine_model_version = "7.1";
    gpu_info_.gl_vendor = "NVIDIA Corporation";
    gpu_info_.gl_renderer = "NVIDIA GeForce GT 120 OpenGL Engine";
  }

 private:
  GPUInfo gpu_info_;
};

#define GPU_BLOCKLIST_FEATURE_TEST(test_name, feature_type) \
  TEST_F(GpuBlocklistTest, test_name) { RunFeatureTest(feature_type); }

GPU_BLOCKLIST_FEATURE_TEST(Accelerated2DCanvas,
                           GPU_FEATURE_TYPE_ACCELERATED_2D_CANVAS)

GPU_BLOCKLIST_FEATURE_TEST(AcceleratedWebGL, GPU_FEATURE_TYPE_ACCELERATED_WEBGL)

GPU_BLOCKLIST_FEATURE_TEST(AcceleratedVideoDecode,
                           GPU_FEATURE_TYPE_ACCELERATED_VIDEO_DECODE)

GPU_BLOCKLIST_FEATURE_TEST(AcceleratedVideoEncode,
                           GPU_FEATURE_TYPE_ACCELERATED_VIDEO_ENCODE)

GPU_BLOCKLIST_FEATURE_TEST(GpuRasterization,
                           GPU_FEATURE_TYPE_GPU_TILE_RASTERIZATION)

GPU_BLOCKLIST_FEATURE_TEST(WebGL2, GPU_FEATURE_TYPE_ACCELERATED_WEBGL2)

GPU_BLOCKLIST_FEATURE_TEST(GL, GPU_FEATURE_TYPE_ACCELERATED_GL)

GPU_BLOCKLIST_FEATURE_TEST(Vulkan, GPU_FEATURE_TYPE_VULKAN)

GPU_BLOCKLIST_FEATURE_TEST(AcceleratedWebGPU,
                           GPU_FEATURE_TYPE_ACCELERATED_WEBGPU)

GPU_BLOCKLIST_FEATURE_TEST(SkiaGraphite, GPU_FEATURE_TYPE_SKIA_GRAPHITE)

GPU_BLOCKLIST_FEATURE_TEST(WebNN, GPU_FEATURE_TYPE_WEBNN)

GPU_BLOCKLIST_FEATURE_TEST(CompositorGpuThread,
                           GPU_FEATURE_TYPE_DIRECT_RENDERING_DISPLAY_COMPOSITOR)

#if BUILDFLAG(IS_WIN)
TEST_F(GpuBlocklistTest, SkiaGraphiteQualcommDriverException) {
  GPUInfo info;
  info.gpu.vendor_id = 0x4d4f4351;
  info.gpu.device_id = 0x36334330;
  info.d3d11_feature_level = D3D_FEATURE_LEVEL_11_1;
  auto list = GpuBlocklist::Create();
  auto is_blocked = [&]() {
    return list->MakeDecision(GpuControlList::kOsWin, "10.0", info, {})
        .contains(GPU_FEATURE_TYPE_SKIA_GRAPHITE);
  };

  // The driver baseline covers existing Snapdragon X devices and unknown
  // device IDs without requiring a new exception for each generation.
  for (uint32_t device_id :
       {0x37314430u, 0x36334330u, 0x35464630u, 0x36334630u, 0x12345678u}) {
    SCOPED_TRACE(device_id);
    info.gpu.device_id = device_id;
    // The driver exception matters only below D3D11 feature level 12.0.
    for (D3D_FEATURE_LEVEL feature_level :
         {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_12_0}) {
      SCOPED_TRACE(feature_level);
      info.d3d11_feature_level = feature_level;
      info.gpu.driver_version = "31.0.121.1";
      EXPECT_FALSE(is_blocked());
      info.gpu.driver_version = "31.0.117.0";
      EXPECT_FALSE(is_blocked());
      info.gpu.driver_version = "31.0.116.9999";
      EXPECT_EQ(feature_level == D3D_FEATURE_LEVEL_11_1, is_blocked());
    }
  }

  // The Qualcomm exception must not apply to other vendors.
  info.gpu.device_id = 0x36334330;
  info.gpu.vendor_id = 0x10de;
  info.gpu.driver_version = "31.0.121.1";
  info.d3d11_feature_level = D3D_FEATURE_LEVEL_12_0;
  EXPECT_FALSE(is_blocked());
  info.d3d11_feature_level = D3D_FEATURE_LEVEL_11_1;
  EXPECT_TRUE(is_blocked());
}

TEST_F(GpuBlocklistTest, NeedsMoreInfoOnWin) {
  auto software_rendering_list =
      GpuBlocklist::Create(GetSoftwareRenderingListEntries());
  auto gpu_driver_bug_list = GpuBlocklist::Create(GetGpuDriverBugListEntries());

  // Synthetic GPUInfo matching CollectBasicGraphicsInfo() on Windows.
  GPUInfo info;
  info.gpu.vendor_id = 0x10de;
  info.gpu.device_id = 0x0640;
  info.gpu.driver_version = "31.0.15.4601";

  auto needs_more_info = [&]() {
    software_rendering_list->MakeDecision(GpuControlList::kOsWin, "10.0", info,
                                          {});
    gpu_driver_bug_list->MakeDecision(GpuControlList::kOsWin, "10.0", info, {});
    return software_rendering_list->needs_more_info() ||
           gpu_driver_bug_list->needs_more_info();
  };

  // Basic GPUInfo without d3d11_feature_level.
  EXPECT_TRUE(needs_more_info());

  // Single GPU with d3d11_feature_level specified.
  info.d3d11_feature_level = D3D_FEATURE_LEVEL_12_0;
  EXPECT_FALSE(needs_more_info());

  // Dual GPU with d3d11_feature_level specified, but active GPU not specified.
  GPUInfo::GPUDevice secondary_gpu;
  secondary_gpu.vendor_id = 0x8086;
  secondary_gpu.device_id = 0x0166;
  secondary_gpu.driver_version = "31.0.101.2111";
  info.secondary_gpus.push_back(secondary_gpu);
  EXPECT_TRUE(needs_more_info());

  // Dual GPU with active GPU specified.
  info.gpu.active = true;
  EXPECT_FALSE(needs_more_info());
}
#endif  // BUILDFLAG(IS_WIN)

#if BUILDFLAG(IS_MAC)
TEST_F(GpuBlocklistTest, NeedsMoreInfoOnMac) {
  auto software_rendering_list =
      GpuBlocklist::Create(GetSoftwareRenderingListEntries());
  auto gpu_driver_bug_list = GpuBlocklist::Create(GetGpuDriverBugListEntries());

  // Synthetic GPUInfo matching CollectBasicGraphicsInfo() on Mac.
  GPUInfo info;
  info.gpu.vendor_id = 0x10de;
  info.gpu.device_id = 0x0640;
  info.gpu.driver_vendor = "NVIDIA";
  info.gpu.driver_version = "1.6.18";
  info.machine_model_name = "MacBookPro";
  info.machine_model_version = "7.1";

  auto needs_more_info = [&]() {
    software_rendering_list->MakeDecision(GpuControlList::kOsMacosx, "10.12.3",
                                          info, {});
    gpu_driver_bug_list->MakeDecision(GpuControlList::kOsMacosx, "10.12.3",
                                      info, {});
    return software_rendering_list->needs_more_info() ||
           gpu_driver_bug_list->needs_more_info();
  };

  // Single GPU with basic GPUInfo.
  EXPECT_FALSE(needs_more_info());

  // Dual GPU with active GPU not specified.
  GPUInfo::GPUDevice secondary_gpu;
  secondary_gpu.vendor_id = 0x8086;
  secondary_gpu.device_id = 0x0166;
  secondary_gpu.driver_vendor = "Intel";
  secondary_gpu.driver_version = "1.6.18";
  info.secondary_gpus.push_back(secondary_gpu);
  EXPECT_TRUE(needs_more_info());

  // Dual GPU with active GPU specified.
  info.gpu.active = true;
  EXPECT_FALSE(needs_more_info());
}
#endif  // BUILDFLAG(IS_MAC)

#if BUILDFLAG(IS_ANDROID)
// Entry 191 relies on nested ANGLE/Vulkan GL_RENDERER string unwrapping to
// distinguish PowerVR GLES from Chrome ANGLE/Vulkan and Android's system
// ANGLE/Vulkan driver; test the exact matching and exception behavior here.
TEST_F(GpuBlocklistTest, DisableWebGLOnImaginationGLES) {
  auto list = GpuBlocklist::Create();
  auto is_webgl_blocked = [&](const GPUInfo& info,
                              const std::vector<uint32_t>& ignored = {}) {
    std::set<int> features =
        list->MakeDecision(GpuControlList::kOsAndroid, "16.0", info, ignored);
    return std::pair<bool, bool>{
        features.contains(GPU_FEATURE_TYPE_ACCELERATED_WEBGL),
        features.contains(GPU_FEATURE_TYPE_ACCELERATED_WEBGL2)};
  };

  // Chrome ANGLE-on-GLES over Imagination's PowerVR GLES driver (e.g. Pixel
  // 10).
  {
    GPUInfo info;
    info.in_process_gpu = false;
    info.gl_vendor = "Google Inc. (Imagination Technologies)";
    info.gl_renderer =
        "ANGLE (Imagination Technologies, PowerVR D-Series DXT-48-1536, "
        "OpenGL ES 3.2 build 25.3@6908880)";
    info.gl_version = "OpenGL ES 3.0.0 (ANGLE 2.1.0)";
    EXPECT_EQ(is_webgl_blocked(info), std::pair(true, true));

    // Ignoring entry 191 re-enables WebGL while keeping other entries (e.g.
    // entry 189 disabling Skia Graphite on PowerVR) active.
    EXPECT_EQ(is_webgl_blocked(info, {191}), std::pair(false, false));
    std::set<int> features_with_ignore =
        list->MakeDecision(GpuControlList::kOsAndroid, "16.0", info, {191});
    EXPECT_TRUE(features_with_ignore.contains(GPU_FEATURE_TYPE_SKIA_GRAPHITE));
  }

  // Native Imagination GLES driver without ANGLE wrapper.
  {
    GPUInfo info;
    info.in_process_gpu = false;
    info.gl_vendor = "Imagination Technologies";
    info.gl_renderer = "PowerVR D-Series DXT-48-1536";
    info.gl_version = "OpenGL ES 3.2 build 25.3@6908880";
    EXPECT_EQ(is_webgl_blocked(info), std::pair(true, true));
  }

  // When gl_renderer is empty, the ANGLE Vulkan exception must not match
  // prematurely; WebGL stays blocked and needs_more_info() is signaled.
  {
    GPUInfo info;
    info.in_process_gpu = false;
    info.gl_vendor = "Imagination Technologies";
    EXPECT_EQ(is_webgl_blocked(info), std::pair(true, true));
    EXPECT_TRUE(list->needs_more_info());
  }

  // Chrome directly using ANGLE's Vulkan backend on Imagination GPU.
  {
    GPUInfo info;
    info.in_process_gpu = false;
    info.gl_vendor = "Google Inc. (Imagination Technologies)";
    info.gl_renderer =
        "ANGLE (Imagination Technologies, Vulkan 1.4.317 (PowerVR D-Series "
        "DXT-48-1536 (0x71061212)), PowerVR D-Series Vulkan Driver-1.662.3024)";
    info.gl_version = "OpenGL ES 3.0.0 (ANGLE 2.1.0)";
    EXPECT_EQ(is_webgl_blocked(info), std::pair(false, false));

    // Still allowed via ANGLE Vulkan exception even if gl_vendor is unwrapped.
    info.gl_vendor = "Imagination Technologies";
    EXPECT_EQ(is_webgl_blocked(info), std::pair(false, false));
  }

  // System GLES driver is ANGLE's Vulkan backend (e.g. Pixel 11), wrapped by
  // Chrome's ANGLE-on-GLES backend.
  {
    GPUInfo info;
    info.in_process_gpu = false;
    info.gl_vendor = "Google Inc. (Google Inc. (Imagination Technologies))";
    info.gl_renderer =
        "ANGLE (Google Inc. (Imagination Technologies), "
        "ANGLE (Imagination Technologies Vulkan 1.4.317 (PowerVR C-Series "
        "CXTP-48-1536 MC1 (0x70061042)) PowerVR C-Series Vulkan "
        "Driver-1.662.3024), OpenGL ES 3.2.0 (ANGLE 2.1.0))";
    info.gl_version = "OpenGL ES 3.0.0 (ANGLE 2.1.0)";
    EXPECT_EQ(is_webgl_blocked(info), std::pair(false, false));

    // Still allowed via nested ANGLE Vulkan renderer exception even if the
    // system ANGLE vendor omits the "Google Inc." prefix.
    info.gl_renderer =
        "ANGLE (Imagination Technologies, "
        "ANGLE (Imagination Technologies Vulkan 1.4.317 (PowerVR C-Series "
        "CXTP-48-1536 MC1 (0x70061042)) PowerVR C-Series Vulkan "
        "Driver-1.662.3024), OpenGL ES 3.2.0 (ANGLE 2.1.0))";
    EXPECT_EQ(is_webgl_blocked(info), std::pair(false, false));
  }

  // Non-Imagination Android GPU (e.g. Pixel 9 Mali) is unaffected.
  {
    GPUInfo info;
    info.in_process_gpu = false;
    info.gl_vendor = "Google Inc. (ARM)";
    info.gl_renderer = "ANGLE (ARM, Mali-G715, OpenGL ES 3.2 v1.r51p0)";
    info.gl_version = "OpenGL ES 3.0.0 (ANGLE 2.1.0)";
    EXPECT_EQ(is_webgl_blocked(info), std::pair(false, false));
  }
}
#endif  // BUILDFLAG(IS_ANDROID)

// Test for invariant "Assume the newly last added entry has the largest ID".
// See GpuControlList::GpuControlList.
// It checks software_rendering_list.json
TEST_F(GpuBlocklistTest, TestBlocklistIsValid) {
  std::unique_ptr<GpuBlocklist> list(GpuBlocklist::Create());
  uint32_t max_entry_id = list->max_entry_id();

  std::vector<uint32_t> indices(list->num_entries());
  int current = 0;
  std::generate(indices.begin(), indices.end(),
                [&current]() { return current++; });

  auto entries = list->GetEntryIDsFromIndices(indices);
  auto real_max_entry_id = *std::max_element(entries.begin(), entries.end());
  EXPECT_EQ(real_max_entry_id, max_entry_id);
}

void TestBlockList(base::span<const GpuControlList::Entry> entries) {
  for (const auto& entry : entries) {
    if (const auto* gl_strings = entry.conditions.gl_strings) {
      if (gl_strings->gl_vendor) {
        EXPECT_TRUE(RE2(gl_strings->gl_vendor).ok())
            << "gl_vendor=" << gl_strings->gl_vendor;
      }
      if (gl_strings->gl_renderer) {
        EXPECT_TRUE(RE2(gl_strings->gl_renderer).ok())
            << "gl_renderer=" << gl_strings->gl_renderer;
      }
      if (gl_strings->gl_extensions) {
        EXPECT_TRUE(RE2(gl_strings->gl_extensions).ok())
            << "gl_extensions=" << gl_strings->gl_extensions;
      }
      if (gl_strings->gl_version) {
        EXPECT_TRUE(RE2(gl_strings->gl_version).ok())
            << "gl_version=" << gl_strings->gl_version;
      }
    }
    for (const auto& conditions : entry.exceptions) {
      if (const auto* gl_strings = conditions.gl_strings) {
        if (gl_strings->gl_vendor) {
          EXPECT_TRUE(RE2(gl_strings->gl_vendor).ok())
              << "gl_vendor=" << gl_strings->gl_vendor;
        }
        if (gl_strings->gl_renderer) {
          EXPECT_TRUE(RE2(gl_strings->gl_renderer).ok())
              << "gl_renderer=" << gl_strings->gl_renderer;
        }
        if (gl_strings->gl_extensions) {
          EXPECT_TRUE(RE2(gl_strings->gl_extensions).ok())
              << "gl_extensions=" << gl_strings->gl_extensions;
        }
        if (gl_strings->gl_version) {
          EXPECT_TRUE(RE2(gl_strings->gl_version).ok())
              << "gl_version=" << gl_strings->gl_version;
        }
      }
    }
  }
}

// It checks software_rendering_list.json
TEST_F(GpuBlocklistTest, VerifyGLStrings) {
  TestBlockList(GetSoftwareRenderingListEntries());
  TestBlockList(GetGpuDriverBugListEntries());
}

}  // namespace gpu
