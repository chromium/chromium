// Copyright 2011 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "gpu/config/gpu_util.h"

#include "base/command_line.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "gpu/config/gpu_blocklist.h"
#include "gpu/config/gpu_driver_bug_workaround_type.h"
#include "gpu/config/gpu_feature_info.h"
#include "gpu/config/gpu_feature_type.h"
#include "gpu/config/gpu_finch_features.h"
#include "gpu/config/gpu_info.h"
#include "gpu/config/gpu_mode.h"
#include "gpu/config/gpu_preferences.h"
#include "gpu/config/gpu_switches.h"
#include "skia/buildflags.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gl/buildflags.h"
#include "ui/gl/gl_implementation.h"
#include "ui/gl/gl_switches.h"

#if BUILDFLAG(IS_ANDROID)
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "ui/gl/gl_display.h"
#include "ui/gl/gl_utils.h"
#include "ui/gl/test/gl_surface_test_support.h"
#endif

namespace gpu {

namespace {
std::vector<uint32_t> GetActiveBlocklistEntryIDs() {
  GPUInfo gpu_info;
  base::CommandLine command_line(base::CommandLine::NO_PROGRAM);
  GpuFeatureInfo gpu_feature_info =
      ComputeGpuFeatureInfo(gpu_info, GpuPreferences(), &command_line, nullptr);
  std::unique_ptr<gpu::GpuBlocklist> blocklist(gpu::GpuBlocklist::Create());
  CHECK(blocklist.get());
  CHECK_GT(blocklist->max_entry_id(), 0u);

  std::vector<uint32_t> active_blocklist_entry_ids =
      blocklist->GetEntryIDsFromIndices(
          gpu_feature_info.applied_gpu_blocklist_entries);
  EXPECT_EQ(gpu_feature_info.applied_gpu_blocklist_entries.size(),
            active_blocklist_entry_ids.size());
  return active_blocklist_entry_ids;
}

#if BUILDFLAG(IS_WIN) && BUILDFLAG(SKIA_USE_DAWN)
class GpuUtilGraphiteQualcommTest : public testing::Test {
 protected:
  static constexpr uint32_t kQualcommVendorId = 0x4d4f4351;
  static constexpr uint32_t kNvidiaVendorId = 0x10de;

  void SetUp() override {
    gl::SetGLImplementationParts(
        gl::GLImplementationParts(gl::ANGLEImplementation::kD3D11));
  }

  void TearDown() override {
    gl::SetGLImplementationParts(original_gl_implementation_);
  }

  GpuFeatureStatus GetGraphiteStatus(base::CommandLine& command_line,
                                     uint32_t vendor_id) {
    GPUInfo gpu_info;
    gpu_info.gpu.vendor_id = vendor_id;
    GpuPreferences gpu_preferences;
    gpu_preferences.gr_context_type = GrContextType::kGraphiteDawn;
    gpu_preferences.ignore_gpu_blocklist = true;
    return ComputeGpuFeatureInfo(gpu_info, gpu_preferences, &command_line,
                                 nullptr)
        .status_values[GPU_FEATURE_TYPE_SKIA_GRAPHITE];
  }

 private:
  const gl::GLImplementationParts original_gl_implementation_ =
      gl::GetGLImplementationParts();
};

TEST_F(GpuUtilGraphiteQualcommTest, QualcommFeatureEnablesGraphite) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({features::kSkiaGraphiteWinQualcomm},
                                {features::kSkiaGraphite});
  base::CommandLine command_line(base::CommandLine::NO_PROGRAM);
  EXPECT_EQ(kGpuFeatureStatusEnabled,
            GetGraphiteStatus(command_line, kQualcommVendorId));
  EXPECT_EQ(kGpuFeatureStatusDisabled,
            GetGraphiteStatus(command_line, kNvidiaVendorId));

  command_line.AppendSwitch(switches::kDisableSkiaGraphite);
  EXPECT_EQ(kGpuFeatureStatusDisabled,
            GetGraphiteStatus(command_line, kQualcommVendorId));
}

TEST_F(GpuUtilGraphiteQualcommTest, GenericFeatureDoesNotEnableGraphite) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({features::kSkiaGraphite},
                                {features::kSkiaGraphiteWinQualcomm});
  base::CommandLine command_line(base::CommandLine::NO_PROGRAM);
  EXPECT_EQ(kGpuFeatureStatusDisabled,
            GetGraphiteStatus(command_line, kQualcommVendorId));

  command_line.AppendSwitch(switches::kEnableSkiaGraphite);
  EXPECT_EQ(kGpuFeatureStatusEnabled,
            GetGraphiteStatus(command_line, kQualcommVendorId));
}
#endif  // BUILDFLAG(IS_WIN) && BUILDFLAG(SKIA_USE_DAWN)
}  // namespace

TEST(GpuUtilTest, GetGpuFeatureInfo_WorkaroundFromCommandLine) {
  {
    base::CommandLine command_line(base::CommandLine::NO_PROGRAM);
    GPUInfo gpu_info;
    GpuFeatureInfo gpu_feature_info = ComputeGpuFeatureInfo(
        gpu_info, GpuPreferences(), &command_line, nullptr);
    EXPECT_FALSE(gpu_feature_info.IsWorkaroundEnabled(
        USE_GPU_DRIVER_WORKAROUND_FOR_TESTING));
  }

  {
    base::CommandLine command_line(base::CommandLine::NO_PROGRAM);
    command_line.AppendSwitchASCII(GpuDriverBugWorkaroundTypeToString(
                                       USE_GPU_DRIVER_WORKAROUND_FOR_TESTING),
                                   "1");
    GPUInfo gpu_info;
    GpuFeatureInfo gpu_feature_info = ComputeGpuFeatureInfo(
        gpu_info, GpuPreferences(), &command_line, nullptr);
    EXPECT_TRUE(gpu_feature_info.IsWorkaroundEnabled(
        USE_GPU_DRIVER_WORKAROUND_FOR_TESTING));
  }

  {
    base::CommandLine command_line(base::CommandLine::NO_PROGRAM);
    command_line.AppendSwitchASCII(switches::kGpuDriverBugListTestGroup, "1");
    // See gpu/config/gpu_driver_bug_list.json, test_group 1, entry 215.
    GPUInfo gpu_info;
    GpuFeatureInfo gpu_feature_info = ComputeGpuFeatureInfo(
        gpu_info, GpuPreferences(), &command_line, nullptr);
    EXPECT_TRUE(gpu_feature_info.IsWorkaroundEnabled(
        USE_GPU_DRIVER_WORKAROUND_FOR_TESTING));
  }

  {
    base::CommandLine command_line(base::CommandLine::NO_PROGRAM);
    command_line.AppendSwitchASCII(switches::kGpuDriverBugListTestGroup, "1");
    command_line.AppendSwitchASCII(GpuDriverBugWorkaroundTypeToString(
                                       USE_GPU_DRIVER_WORKAROUND_FOR_TESTING),
                                   "0");
    // See gpu/config/gpu_driver_bug_list.json, test_group 1, entry 215.
    GPUInfo gpu_info;
    GpuFeatureInfo gpu_feature_info = ComputeGpuFeatureInfo(
        gpu_info, GpuPreferences(), &command_line, nullptr);
    EXPECT_FALSE(gpu_feature_info.IsWorkaroundEnabled(
        USE_GPU_DRIVER_WORKAROUND_FOR_TESTING));
  }
}

TEST(GpuUtilTest, GetGpuFeatureInfo_WorkaroundFromFeatureFlag) {
  {
    GPUInfo gpu_info;
    base::CommandLine command_line(base::CommandLine::NO_PROGRAM);
    GpuFeatureInfo gpu_feature_info = ComputeGpuFeatureInfo(
        gpu_info, GpuPreferences(), &command_line, nullptr);
    EXPECT_FALSE(gpu_feature_info.IsWorkaroundEnabled(
        USE_GPU_DRIVER_WORKAROUND_FOR_TESTING));
  }
  {
    base::test::ScopedFeatureList enable_feature;
    enable_feature.InitAndEnableFeatureWithParameters(
        features::kGPUDriverBugListTestGroup, {{"test_group", "1"}});
    // See gpu/config/gpu_driver_bug_list.json, test_group 1, entry 215.
    GPUInfo gpu_info;
    base::CommandLine command_line(base::CommandLine::NO_PROGRAM);
    GpuFeatureInfo gpu_feature_info = ComputeGpuFeatureInfo(
        gpu_info, GpuPreferences(), &command_line, nullptr);
    EXPECT_TRUE(gpu_feature_info.IsWorkaroundEnabled(
        USE_GPU_DRIVER_WORKAROUND_FOR_TESTING));
  }

  {
    base::test::ScopedFeatureList enable_feature;
    enable_feature.InitAndEnableFeature(features::kGPUDriverBugListTestGroup);
    // See gpu/config/gpu_driver_bug_list.json, test_group 1, entry 215.
    GPUInfo gpu_info;
    base::CommandLine command_line(base::CommandLine::NO_PROGRAM);
    GpuFeatureInfo gpu_feature_info = ComputeGpuFeatureInfo(
        gpu_info, GpuPreferences(), &command_line, nullptr);
    EXPECT_FALSE(gpu_feature_info.IsWorkaroundEnabled(
        USE_GPU_DRIVER_WORKAROUND_FOR_TESTING));
  }
}  // namespace

TEST(GpuUtilTest, GetGpuFeatureInfo_SoftwareRenderingFromFeatureFlag) {
  {
    std::vector<uint32_t> active_blocklist_entry_ids =
        GetActiveBlocklistEntryIDs();
    // See software_rendering_list.json, test_group 1, entry 152.
    EXPECT_EQ(std::count(active_blocklist_entry_ids.begin(),
                         active_blocklist_entry_ids.end(), 152),
              0);
    EXPECT_EQ(std::count(active_blocklist_entry_ids.begin(),
                         active_blocklist_entry_ids.end(), 153),
              0);
  }
  {
    base::test::ScopedFeatureList enable_feature;
    enable_feature.InitAndEnableFeatureWithParameters(
        features::kGPUBlockListTestGroup, {{"test_group", "1"}});
    std::vector<uint32_t> active_blocklist_entry_ids =
        GetActiveBlocklistEntryIDs();
    // See software_rendering_list.json, test_group 1, entry 152.
    EXPECT_EQ(std::count(active_blocklist_entry_ids.begin(),
                         active_blocklist_entry_ids.end(), 152),
              1);
    // See software_rendering_list.json, test_group 2, entry 153
    EXPECT_EQ(std::count(active_blocklist_entry_ids.begin(),
                         active_blocklist_entry_ids.end(), 153),
              0);
  }
}

// Graphite is enabled; no fallback should occur.
TEST(GpuUtilTest, GrContextType_GraphiteValidNoFallback) {
  base::CommandLine command_line(base::CommandLine::NO_PROGRAM);
  GPUInfo gpu_info;
  GpuPreferences gpu_preferences;
  gpu_preferences.gr_context_type = GrContextType::kGraphiteDawn;
  gpu_preferences.fallback_gr_context_types = {GrContextType::kGL};

  GpuFeatureInfo gpu_feature_info =
      ComputeGpuFeatureInfo(gpu_info, gpu_preferences, &command_line, nullptr);
  gpu_feature_info.status_values[GPU_FEATURE_TYPE_SKIA_GRAPHITE] =
      kGpuFeatureStatusEnabled;

  EXPECT_TRUE(TryFallbackGrContextTypesIfNeeded(
      gpu_feature_info, gpu_preferences, gpu_info, &command_line));
  EXPECT_EQ(gpu_preferences.gr_context_type, GrContextType::kGraphiteDawn);
  ASSERT_EQ(gpu_preferences.fallback_gr_context_types.size(), 1u);
  EXPECT_EQ(gpu_preferences.fallback_gr_context_types[0], GrContextType::kGL);
}

// Graphite is blocklisted; should fall back to GL.
TEST(GpuUtilTest, GrContextType_GraphiteFallbackToGL) {
  base::CommandLine command_line(base::CommandLine::NO_PROGRAM);
  GPUInfo gpu_info;
  GpuPreferences gpu_preferences;
  gpu_preferences.gr_context_type = GrContextType::kGraphiteDawn;
  gpu_preferences.fallback_gr_context_types = {GrContextType::kGL};

  GpuFeatureInfo gpu_feature_info =
      ComputeGpuFeatureInfo(gpu_info, gpu_preferences, &command_line, nullptr);
  gpu_feature_info.status_values[GPU_FEATURE_TYPE_SKIA_GRAPHITE] =
      kGpuFeatureStatusBlocklisted;

  EXPECT_TRUE(TryFallbackGrContextTypesIfNeeded(
      gpu_feature_info, gpu_preferences, gpu_info, &command_line));
  EXPECT_EQ(gpu_preferences.gr_context_type, GrContextType::kGL);
  EXPECT_TRUE(gpu_preferences.fallback_gr_context_types.empty());
}

// Graphite is blocklisted and no fallback is available;
// TryFallbackGrContextTypesIfNeeded should return false.
TEST(GpuUtilTest, GrContextType_GraphiteNoFallbackAvailable) {
  base::CommandLine command_line(base::CommandLine::NO_PROGRAM);
  GPUInfo gpu_info;
  GpuPreferences gpu_preferences;
  gpu_preferences.gr_context_type = GrContextType::kGraphiteDawn;

  GpuFeatureInfo gpu_feature_info =
      ComputeGpuFeatureInfo(gpu_info, gpu_preferences, &command_line, nullptr);
  gpu_feature_info.status_values[GPU_FEATURE_TYPE_SKIA_GRAPHITE] =
      kGpuFeatureStatusBlocklisted;

  EXPECT_FALSE(TryFallbackGrContextTypesIfNeeded(
      gpu_feature_info, gpu_preferences, gpu_info, &command_line));
  EXPECT_EQ(gpu_preferences.gr_context_type, GrContextType::kGraphiteDawn);
}

// Graphite is blocklisted with fallbacks [kVulkan, kGL] (kGL tried first);
// should stop at GL, leaving kVulkan in the fallback list.
TEST(GpuUtilTest, GrContextType_GraphiteFallbackToGLWithVulkanRemaining) {
  base::CommandLine command_line(base::CommandLine::NO_PROGRAM);
  GPUInfo gpu_info;
  GpuPreferences gpu_preferences;
  gpu_preferences.gr_context_type = GrContextType::kGraphiteDawn;
  // kGL at front (tried first), kVulkan at back.
  gpu_preferences.fallback_gr_context_types = {GrContextType::kGL,
                                               GrContextType::kVulkan};

  GpuFeatureInfo gpu_feature_info =
      ComputeGpuFeatureInfo(gpu_info, gpu_preferences, &command_line, nullptr);
  gpu_feature_info.status_values[GPU_FEATURE_TYPE_SKIA_GRAPHITE] =
      kGpuFeatureStatusBlocklisted;

  EXPECT_TRUE(TryFallbackGrContextTypesIfNeeded(
      gpu_feature_info, gpu_preferences, gpu_info, &command_line));
  EXPECT_EQ(gpu_preferences.gr_context_type, GrContextType::kGL);
  ASSERT_EQ(gpu_preferences.fallback_gr_context_types.size(), 1u);
  EXPECT_EQ(gpu_preferences.fallback_gr_context_types[0],
            GrContextType::kVulkan);
}

TEST(GpuUtilTest, BlockWebGLDisablesWebGL) {
  GPUInfo gpu_info;
  base::CommandLine command_line(base::CommandLine::NO_PROGRAM);
  {
    GpuFeatureInfo gpu_feature_info = ComputeGpuFeatureInfo(
        gpu_info, GpuPreferences(), &command_line, nullptr);
    EXPECT_NE(
        gpu_feature_info.status_values[GPU_FEATURE_TYPE_ACCELERATED_WEBGL],
        kGpuFeatureStatusDisabled);
    EXPECT_NE(
        gpu_feature_info.status_values[GPU_FEATURE_TYPE_ACCELERATED_WEBGL2],
        kGpuFeatureStatusDisabled);
  }
  {
    base::test::ScopedFeatureList feature_list(features::kBlockWebGL);
    GpuFeatureInfo gpu_feature_info = ComputeGpuFeatureInfo(
        gpu_info, GpuPreferences(), &command_line, nullptr);
    EXPECT_EQ(
        gpu_feature_info.status_values[GPU_FEATURE_TYPE_ACCELERATED_WEBGL],
        kGpuFeatureStatusDisabled);
    EXPECT_EQ(
        gpu_feature_info.status_values[GPU_FEATURE_TYPE_ACCELERATED_WEBGL2],
        kGpuFeatureStatusDisabled);
  }
}

// WebGL that already runs on software GL is not blocked by `kBlockWebGL`.
TEST(GpuUtilTest, BlockWebGLAllowsSoftwareGL) {
  base::test::ScopedFeatureList feature_list(features::kBlockWebGL);
  GPUInfo gpu_info;
  base::CommandLine command_line(base::CommandLine::NO_PROGRAM);
  command_line.AppendSwitchASCII(switches::kUseGL,
                                 gl::kGLImplementationANGLEName);
  command_line.AppendSwitchASCII(switches::kUseANGLE,
                                 gl::kANGLEImplementationSwiftShaderName);
  GpuFeatureInfo gpu_feature_info =
      ComputeGpuFeatureInfo(gpu_info, GpuPreferences(), &command_line, nullptr);
  EXPECT_EQ(gpu_feature_info.status_values[GPU_FEATURE_TYPE_ACCELERATED_WEBGL],
            kGpuFeatureStatusEnabled);
  EXPECT_EQ(gpu_feature_info.status_values[GPU_FEATURE_TYPE_ACCELERATED_WEBGL2],
            kGpuFeatureStatusEnabled);
}

// WebGL disabled by `kBlockWebGL` must not move the GPU process to software GL
// (SwiftShader or WARP), which would disable GPU compositing.
TEST(GpuUtilTest, BlockWebGLDoesNotFallBackToSoftwareGL) {
  GpuFeatureInfo gpu_feature_info;
  gpu_feature_info.status_values[GPU_FEATURE_TYPE_ACCELERATED_GL] =
      kGpuFeatureStatusEnabled;
  gpu_feature_info.status_values[GPU_FEATURE_TYPE_ACCELERATED_WEBGL] =
      kGpuFeatureStatusDisabled;
  {
    base::test::ScopedFeatureList feature_list(features::kBlockWebGL);
    EXPECT_FALSE(NeedsSoftwareGLFallback(gpu_feature_info));
    base::CommandLine command_line(base::CommandLine::NO_PROGRAM);
    EXPECT_FALSE(EnableSwiftShaderIfNeeded(
        &command_line, gpu_feature_info, /*disable_software_rasterizer=*/false,
        /*blocklist_needs_more_info=*/false));
    EXPECT_FALSE(command_line.HasSwitch(switches::kUseGL));

    // If accelerated GL itself is not enabled, software fallback still applies.
    GpuFeatureInfo no_gl_feature_info = gpu_feature_info;
    no_gl_feature_info.status_values[GPU_FEATURE_TYPE_ACCELERATED_GL] =
        kGpuFeatureStatusBlocklisted;
    EXPECT_TRUE(NeedsSoftwareGLFallback(no_gl_feature_info));
  }
  {
    // Blocklisted WebGL (from `software_rendering_list.json`) still falls back.
    GpuFeatureInfo blocklisted_feature_info = gpu_feature_info;
    blocklisted_feature_info.status_values[GPU_FEATURE_TYPE_ACCELERATED_WEBGL] =
        kGpuFeatureStatusBlocklisted;
    EXPECT_TRUE(NeedsSoftwareGLFallback(blocklisted_feature_info));
#if BUILDFLAG(ENABLE_SWIFTSHADER)
    base::CommandLine command_line(base::CommandLine::NO_PROGRAM);
    EXPECT_TRUE(EnableSwiftShaderIfNeeded(&command_line,
                                          blocklisted_feature_info,
                                          /*disable_software_rasterizer=*/false,
                                          /*blocklist_needs_more_info=*/false));
#endif  // BUILDFLAG(ENABLE_SWIFTSHADER)
  }
}

TEST(GpuUtilTest, BlockWebGLOnGpuBlocklistOnlyDisablesMatchingGpus) {
  GPUInfo powervr_info;
  powervr_info.gl_vendor = "Imagination Technologies";
  powervr_info.gl_renderer = "PowerVR Rogue GE8320";
  GPUInfo other_info;
  other_info.gl_vendor = "ARM";
  other_info.gl_renderer = "Mali-G78";
  // Isolate from platform-specific `software_rendering_list.json` entries (e.g.
  // Android rules that already blocklist WebGL for PowerVR or empty driver
  // versions).
  GpuPreferences gpu_preferences;
  gpu_preferences.ignore_gpu_blocklist = true;
  base::CommandLine command_line(base::CommandLine::NO_PROGRAM);
  {
    GpuFeatureInfo gpu_feature_info = ComputeGpuFeatureInfo(
        powervr_info, gpu_preferences, &command_line, nullptr);
    EXPECT_EQ(
        gpu_feature_info.status_values[GPU_FEATURE_TYPE_ACCELERATED_WEBGL],
        kGpuFeatureStatusEnabled);
  }
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeatureWithParameters(
        features::kBlockWebGL, {{"blocklist_only", "true"}});
    GpuFeatureInfo powervr_feature_info = ComputeGpuFeatureInfo(
        powervr_info, gpu_preferences, &command_line, nullptr);
    EXPECT_EQ(
        powervr_feature_info.status_values[GPU_FEATURE_TYPE_ACCELERATED_WEBGL],
        kGpuFeatureStatusDisabled);
    EXPECT_EQ(
        powervr_feature_info.status_values[GPU_FEATURE_TYPE_ACCELERATED_WEBGL2],
        kGpuFeatureStatusDisabled);

    // Blocking WebGL on the blocklist must not fall back to software GL.
    EXPECT_FALSE(NeedsSoftwareGLFallback(powervr_feature_info));
    EXPECT_FALSE(
        EnableSwiftShaderIfNeeded(&command_line, powervr_feature_info,
                                  /*disable_software_rasterizer=*/false,
                                  /*blocklist_needs_more_info=*/false));

    // Non-matching GPUs remain enabled, and if blocklisted by
    // `software_rendering_list.json` still fall back to software GL.
    GpuFeatureInfo other_feature_info = ComputeGpuFeatureInfo(
        other_info, gpu_preferences, &command_line, nullptr);
    EXPECT_EQ(
        other_feature_info.status_values[GPU_FEATURE_TYPE_ACCELERATED_WEBGL],
        kGpuFeatureStatusEnabled);
    EXPECT_EQ(
        other_feature_info.status_values[GPU_FEATURE_TYPE_ACCELERATED_WEBGL2],
        kGpuFeatureStatusEnabled);

    other_feature_info.status_values[GPU_FEATURE_TYPE_ACCELERATED_WEBGL] =
        kGpuFeatureStatusBlocklisted;
    EXPECT_TRUE(NeedsSoftwareGLFallback(other_feature_info));
  }
}

TEST(GpuUtilTest, IgnoredGpuBlocklistEntriesDoNotAffectDriverBugList) {
  base::CommandLine command_line(base::CommandLine::NO_PROGRAM);
  // See gpu/config/gpu_driver_bug_list.json, test_group 1, entry 215.
  command_line.AppendSwitchASCII(switches::kGpuDriverBugListTestGroup, "1");
  GpuPreferences gpu_preferences;
  gpu_preferences.ignored_gpu_blocklist_entries = {215};
  GPUInfo gpu_info;
  GpuFeatureInfo gpu_feature_info =
      ComputeGpuFeatureInfo(gpu_info, gpu_preferences, &command_line, nullptr);
  EXPECT_TRUE(gpu_feature_info.IsWorkaroundEnabled(
      USE_GPU_DRIVER_WORKAROUND_FOR_TESTING));
}

#if BUILDFLAG(IS_ANDROID)
TEST(GpuUtilTest, InitializeGLThreadSafeDisablesVulkanWithoutWebViewSwitch) {
  base::ScopedClosureRunner reset_angle_vulkan(base::BindOnce(
      &gl::SetANGLEVulkanDisabledForTesting, gl::IsANGLEVulkanDisabled()));
  gl::GLDisplay* display =
      gl::GLSurfaceTestSupport::InitializeOneOffWithStubBindings();
  base::ScopedClosureRunner shutdown_gl(
      base::BindOnce(&gl::GLSurfaceTestSupport::ShutdownGL, display));

  auto clear_caches = []() {
    GPUInfo cached_gpu_info;
    GpuFeatureInfo cached_gpu_feature_info;
    PopGPUInfoCache(&cached_gpu_info);
    PopGpuFeatureInfoCache(&cached_gpu_feature_info);
  };
  base::ScopedClosureRunner cleanup_caches{base::BindOnce(clear_caches)};

  clear_caches();
  {
    base::CommandLine command_line(base::CommandLine::NO_PROGRAM);
    gl::SetANGLEVulkanDisabledForTesting(false);
    GPUInfo gpu_info;
    GpuFeatureInfo gpu_feature_info;
    EXPECT_NE(nullptr, InitializeGLThreadSafe(&command_line, GpuPreferences(),
                                              &gpu_info, &gpu_feature_info));
    EXPECT_TRUE(gl::IsANGLEVulkanDisabled());
  }

  clear_caches();
  {
    base::CommandLine command_line(base::CommandLine::NO_PROGRAM);
    command_line.AppendSwitch(switches::kWebViewDrawFunctorUsesVulkan);
    gl::SetANGLEVulkanDisabledForTesting(false);
    GPUInfo gpu_info;
    GpuFeatureInfo gpu_feature_info;
    EXPECT_NE(nullptr, InitializeGLThreadSafe(&command_line, GpuPreferences(),
                                              &gpu_info, &gpu_feature_info));
    EXPECT_FALSE(gl::IsANGLEVulkanDisabled());
  }
}

// Verifies ComputeGpuFeatureInfo() wires gpu_preferences'
// ignored_gpu_blocklist_entries through to GetWebGL{,2}FeatureStatus() for
// entry 191 (complementing GpuBlocklistTest.DisableWebGLOnImaginationGLES,
// which exercises GpuBlocklist::MakeDecision() directly).
TEST(GpuUtilTest, IgnorePowerVRWebGLBlocklistEntry) {
  GPUInfo gpu_info;
  gpu_info.in_process_gpu = false;
  gpu_info.gl_vendor = "Google Inc. (Imagination Technologies)";
  gpu_info.gl_renderer =
      "ANGLE (Imagination Technologies, PowerVR D-Series DXT-48-1536, "
      "OpenGL ES 3.2 build 25.3@6908880)";
  gpu_info.gl_version = "OpenGL ES 3.0.0 (ANGLE 2.1.0)";
  base::CommandLine command_line(base::CommandLine::NO_PROGRAM);

  {
    GpuFeatureInfo gpu_feature_info = ComputeGpuFeatureInfo(
        gpu_info, GpuPreferences(), &command_line, nullptr);
    EXPECT_EQ(
        gpu_feature_info.status_values[GPU_FEATURE_TYPE_ACCELERATED_WEBGL],
        kGpuFeatureStatusBlocklisted);
    EXPECT_EQ(
        gpu_feature_info.status_values[GPU_FEATURE_TYPE_ACCELERATED_WEBGL2],
        kGpuFeatureStatusBlocklisted);
  }
  {
    GpuPreferences gpu_preferences;
    gpu_preferences.ignored_gpu_blocklist_entries = {191};
    GpuFeatureInfo gpu_feature_info = ComputeGpuFeatureInfo(
        gpu_info, gpu_preferences, &command_line, nullptr);
    EXPECT_EQ(
        gpu_feature_info.status_values[GPU_FEATURE_TYPE_ACCELERATED_WEBGL],
        kGpuFeatureStatusEnabled);
    EXPECT_EQ(
        gpu_feature_info.status_values[GPU_FEATURE_TYPE_ACCELERATED_WEBGL2],
        kGpuFeatureStatusEnabled);
  }
}
#endif  // BUILDFLAG(IS_ANDROID)

}  // namespace gpu
