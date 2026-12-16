// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "gpu/config/gpu_util.h"

#include <string_view>

#include "build/build_config.h"
#include "gpu/config/gpu_feature_info.h"
#include "ui/gl/gpu_preference.h"

#if BUILDFLAG(IS_WIN)
#include <windows.h>
// Must be included after windows.h.
#include <psapi.h>
#endif  // BUILDFLAG(IS_WIN)

#include <vulkan/vulkan.h>

#include <memory>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "base/base_paths.h"
#include "base/byte_size.h"
#include "base/command_line.h"
#include "base/feature_list.h"
#include "base/files/file_path.h"
#include "base/logging.h"
#include "base/metrics/histogram_macros.h"
#include "base/metrics/sparse_histogram.h"
#include "base/notreached.h"
#include "base/path_service.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_split.h"
#include "base/strings/stringprintf.h"
#include "base/system/sys_info.h"
#include "base/trace_event/trace_event.h"
#include "gpu/config/device_perf_info.h"
#include "gpu/config/gpu_blocklist.h"
#include "gpu/config/gpu_crash_keys.h"
#include "gpu/config/gpu_driver_bug_list.h"
#include "gpu/config/gpu_driver_bug_workaround_type.h"
#include "gpu/config/gpu_feature_type.h"
#include "gpu/config/gpu_finch_features.h"
#include "gpu/config/gpu_info.h"
#include "gpu/config/gpu_info_collector.h"
#include "gpu/config/gpu_mode.h"
#include "gpu/config/gpu_preferences.h"
#include "gpu/config/gpu_switches.h"
#include "gpu/config/webgl_renderer_block_policy.h"
#include "gpu/vulkan/buildflags.h"
#include "services/webnn/public/mojom/features.mojom-features.h"
#include "skia/buildflags.h"
#include "ui/gfx/extension_set.h"
#include "ui/gl/buildflags.h"
#include "ui/gl/gl_display.h"
#include "ui/gl/gl_implementation.h"
#include "ui/gl/gl_switches.h"
#include "ui/gl/gl_utils.h"

#if BUILDFLAG(IS_ANDROID)
#include "base/android/device_info.h"
#include "base/no_destructor.h"
#include "base/synchronization/lock.h"
#include "ui/gfx/android/android_surface_control_compat.h"
#include "ui/gl/gl_surface_egl.h"
#include "ui/gl/init/gl_factory.h"
#endif  // BUILDFLAG(IS_ANDROID)

namespace gpu {

namespace {

#if BUILDFLAG(IS_WIN)
// These values are persistent to logs. Entries should not be renumbered and
// numeric values should never be reused.
// This should match enum D3D11FeatureLevel in
//  \tools\metrics\histograms\enums.xml
enum class D3D11FeatureLevel {
  kUnknown = 0,
  k9_1 = 4,
  k9_2 = 5,
  k9_3 = 6,
  k10_0 = 7,
  k10_1 = 8,
  k11_0 = 9,
  k11_1 = 10,
  k12_0 = 11,
  k12_1 = 12,
  k12_2 = 13,
  kMaxValue = k12_2,
};

inline D3D11FeatureLevel ConvertToHistogramD3D11FeatureLevel(
    D3D_FEATURE_LEVEL d3d11_feature_level) {
  switch (d3d11_feature_level) {
    case D3D_FEATURE_LEVEL_1_0_CORE:
      return D3D11FeatureLevel::kUnknown;
    case D3D_FEATURE_LEVEL_9_1:
      return D3D11FeatureLevel::k9_1;
    case D3D_FEATURE_LEVEL_9_2:
      return D3D11FeatureLevel::k9_2;
    case D3D_FEATURE_LEVEL_9_3:
      return D3D11FeatureLevel::k9_3;
    case D3D_FEATURE_LEVEL_10_0:
      return D3D11FeatureLevel::k10_0;
    case D3D_FEATURE_LEVEL_10_1:
      return D3D11FeatureLevel::k10_1;
    case D3D_FEATURE_LEVEL_11_0:
      return D3D11FeatureLevel::k11_0;
    case D3D_FEATURE_LEVEL_11_1:
      return D3D11FeatureLevel::k11_1;
    case D3D_FEATURE_LEVEL_12_0:
      return D3D11FeatureLevel::k12_0;
    case D3D_FEATURE_LEVEL_12_1:
      return D3D11FeatureLevel::k12_1;
    case D3D_FEATURE_LEVEL_12_2:
      return D3D11FeatureLevel::k12_2;
    default:
      NOTREACHED();
  }
}
#endif  // BUILDFLAG(IS_WIN)

GpuFeatureStatus GetVulkanFeatureStatus(
    const std::set<int>& blocklisted_features,
    const GpuPreferences& gpu_preferences,
    const base::CommandLine* command_line) {
#if BUILDFLAG(ENABLE_VULKAN)
  // Only blocklist native vulkan.
  if (gpu_preferences.use_vulkan == VulkanImplementationName::kNative &&
      blocklisted_features.count(GPU_FEATURE_TYPE_VULKAN))
    return kGpuFeatureStatusBlocklisted;

  if (gpu_preferences.gr_context_type != GrContextType::kVulkan) {
    return kGpuFeatureStatusDisabled;
  }

  if (gpu_preferences.use_vulkan == VulkanImplementationName::kNone)
    return kGpuFeatureStatusDisabled;

  // TODO(crbug.com/522211393): If Graphite is enabled but SKIA_USE_DAWN is not
  // defined, we fall back to GL instead of Vulkan. This was an old behavior,
  // failing to keep it would lead to test failures.
#if !BUILDFLAG(SKIA_USE_DAWN)
  if (features::IsSkiaGraphiteEnabled(command_line)) {
    return kGpuFeatureStatusDisabled;
  }
#endif

  return kGpuFeatureStatusEnabled;
#else
  return kGpuFeatureStatusDisabled;
#endif
}

GpuFeatureStatus GetGpuRasterizationFeatureStatus(
    const std::set<int>& blocklisted_features,
    const base::CommandLine& command_line,
    bool use_swift_shader) {
  if (command_line.HasSwitch(switches::kDisableGpuRasterization))
    return kGpuFeatureStatusDisabled;
  else if (command_line.HasSwitch(switches::kEnableGpuRasterization))
    return kGpuFeatureStatusEnabled;

  // If swiftshader is being used, the blocklist should be ignored.
  if (!use_swift_shader &&
      blocklisted_features.count(GPU_FEATURE_TYPE_GPU_TILE_RASTERIZATION)) {
    return kGpuFeatureStatusBlocklisted;
  }

  // Enable gpu rasterization for vulkan, unless it is overridden by
  // commandline.
  auto* feature_list = base::FeatureList::GetInstance();
  if (features::IsUsingVulkan() &&
      (!feature_list || !feature_list->IsFeatureOverriddenFromCommandLine(
                            features::kDefaultEnableGpuRasterization.name,
                            base::FeatureList::OVERRIDE_DISABLE_FEATURE))) {
    return kGpuFeatureStatusEnabled;
  }

  // Gpu Rasterization on platforms that are not fully enabled is controlled by
  // a finch experiment.
  if (!base::FeatureList::IsEnabled(features::kDefaultEnableGpuRasterization))
    return kGpuFeatureStatusDisabled;

  return kGpuFeatureStatusEnabled;
}

GpuFeatureStatus GetWebGLFeatureStatus(
    const std::set<int>& blocklisted_features,
    bool use_swift_shader,
    bool is_webgl_blocked) {
  if (use_swift_shader)
    return kGpuFeatureStatusEnabled;
  if (is_webgl_blocked) {
    return kGpuFeatureStatusDisabled;
  }
  if (blocklisted_features.count(GPU_FEATURE_TYPE_ACCELERATED_WEBGL))
    return kGpuFeatureStatusBlocklisted;
  return kGpuFeatureStatusEnabled;
}

GpuFeatureStatus GetWebGL2FeatureStatus(
    const std::set<int>& blocklisted_features,
    bool use_swift_shader,
    bool is_webgl_blocked) {
  if (use_swift_shader)
    return kGpuFeatureStatusEnabled;
  if (is_webgl_blocked) {
    return kGpuFeatureStatusDisabled;
  }
  if (blocklisted_features.count(GPU_FEATURE_TYPE_ACCELERATED_WEBGL2))
    return kGpuFeatureStatusBlocklisted;
  return kGpuFeatureStatusEnabled;
}

GpuFeatureStatus GetWebGPUFeatureStatus(
    const std::set<int>& blocklisted_features,
    const GpuPreferences& gpu_preferences,
    bool use_swift_shader) {
  if (!gpu_preferences.enable_webgpu) {
    return kGpuFeatureStatusDisabled;
  }
  if (use_swift_shader)
    return kGpuFeatureStatusSoftware;
  if (blocklisted_features.count(GPU_FEATURE_TYPE_ACCELERATED_WEBGPU))
    return kGpuFeatureStatusSoftware;
  return kGpuFeatureStatusEnabled;
}

GpuFeatureStatus GetWebGPUOnVulkanViaGLInterop(
    const std::set<int>& blocklisted_features,
    const GpuPreferences& gpu_preferences,
    bool use_swift_shader) {
  if (use_swift_shader ||
      gpu_preferences.gr_context_type != GrContextType::kGL) {
    return kGpuFeatureStatusDisabled;
  }

#if BUILDFLAG(USE_WEBGPU_ON_VULKAN_VIA_GL_INTEROP)
  if (features::IsForceEnableWebGpuInterop()) {
    return kGpuFeatureStatusEnabled;
  }

  if (gpu_preferences.use_webgpu_adapter == WebGPUAdapterName::kOpenGLES) {
    return kGpuFeatureStatusDisabled;
  }
#endif

  if (blocklisted_features.count(
          GPU_FEATURE_TYPE_WEBGPU_ON_VK_VIA_GL_INTEROP)) {
    return kGpuFeatureStatusDisabled;
  }
#if BUILDFLAG(USE_WEBGPU_ON_VULKAN_VIA_GL_INTEROP)
  return kGpuFeatureStatusEnabled;
#else
  return kGpuFeatureStatusDisabled;
#endif
}

GpuFeatureStatus Get2DCanvasFeatureStatus(
    const std::set<int>& blocklisted_features,
    bool use_swift_shader) {
  if (use_swift_shader) {
    // This is for testing only. Chrome should exercise the GPU accelerated
    // path on top of SwiftShader driver.
    return kGpuFeatureStatusEnabled;
  }
  if (blocklisted_features.count(GPU_FEATURE_TYPE_ACCELERATED_2D_CANVAS))
    return kGpuFeatureStatusSoftware;
  return kGpuFeatureStatusEnabled;
}

GpuFeatureStatus GetAcceleratedVideoDecodeFeatureStatus(
    const std::set<int>& blocklisted_features,
    bool use_swift_shader) {
  if (use_swift_shader) {
    // This is for testing only. Chrome should exercise the GPU accelerated
    // path on top of SwiftShader driver.
    return kGpuFeatureStatusEnabled;
  }
  if (blocklisted_features.count(GPU_FEATURE_TYPE_ACCELERATED_VIDEO_DECODE))
    return kGpuFeatureStatusBlocklisted;
  return kGpuFeatureStatusEnabled;
}

GpuFeatureStatus GetAcceleratedVideoEncodeFeatureStatus(
    const std::set<int>& blocklisted_features,
    bool use_swift_shader) {
  if (use_swift_shader) {
    // This is for testing only. Chrome should exercise the GPU accelerated
    // path on top of SwiftShader driver.
    return kGpuFeatureStatusEnabled;
  }
  if (blocklisted_features.count(GPU_FEATURE_TYPE_ACCELERATED_VIDEO_ENCODE))
    return kGpuFeatureStatusBlocklisted;
  return kGpuFeatureStatusEnabled;
}

GpuFeatureStatus GetGLFeatureStatus(const std::set<int>& blocklisted_features,
                                    bool use_swift_shader) {
  if (use_swift_shader) {
    // This is for testing only. Chrome should exercise the GPU accelerated
    // path on top of SwiftShader driver.
    return kGpuFeatureStatusEnabled;
  }
  if (blocklisted_features.count(GPU_FEATURE_TYPE_ACCELERATED_GL))
    return kGpuFeatureStatusBlocklisted;
  return kGpuFeatureStatusEnabled;
}

GpuFeatureStatus GetSkiaGraphiteFeatureStatus(
    const std::set<int>& blocklisted_features,
    const GpuPreferences& gpu_preferences,
    const base::CommandLine* command_line,
    const GPUInfo& gpu_info) {
  if (blocklisted_features.count(GPU_FEATURE_TYPE_SKIA_GRAPHITE)) {
    return kGpuFeatureStatusBlocklisted;
  }
  if (gpu_preferences.gr_context_type != GrContextType::kGraphiteDawn &&
      gpu_preferences.gr_context_type != GrContextType::kGraphiteVulkan) {
    return kGpuFeatureStatusDisabled;
  }
  const bool can_use_graphite = [command_line]() -> bool {
#if BUILDFLAG(IS_APPLE)
    constexpr gl::ANGLEImplementation kRequired =
        gl::ANGLEImplementation::kMetal;
#elif BUILDFLAG(IS_WIN)
    constexpr gl::ANGLEImplementation kRequired =
        gl::ANGLEImplementation::kD3D11;
#else
    constexpr gl::ANGLEImplementation kRequired =
        gl::ANGLEImplementation::kNone;
#endif
    // Allow SwiftShader for testing.
    if (gl::GetANGLEImplementation() == gl::ANGLEImplementation::kSwiftShader) {
      return true;
    }
    if (kRequired == gl::ANGLEImplementation::kNone ||
        gl::GetANGLEImplementation() == kRequired) {
      return true;
    }
    if (command_line->HasSwitch(switches::kEnableSkiaGraphite)) {
      return true;
    }
    return false;
  }();
  if (!can_use_graphite) {
    return kGpuFeatureStatusDisabled;
  }
#if BUILDFLAG(SKIA_USE_DAWN)
  const bool is_graphite_enabled = [&] {
#if BUILDFLAG(IS_WIN)
    if (!command_line->HasSwitch(switches::kDisableSkiaGraphite) &&
        !command_line->HasSwitch(switches::kEnableSkiaGraphite)) {
      const uint32_t vendor_id = gpu_info.active_gpu().vendor_id;
      if (vendor_id == 0x8086) {
        return features::IsSkiaGraphiteWinIntelEnabled();
      }
      if (vendor_id == 0x4d4f4351) {
        return features::IsSkiaGraphiteWinQualcommEnabled();
      }
    }
#endif
    return features::IsSkiaGraphiteEnabled(command_line);
  }();

  if (is_graphite_enabled) {
    return kGpuFeatureStatusEnabled;
  }
#endif  // BUILDFLAG(SKIA_USE_DAWN)
  return kGpuFeatureStatusDisabled;
}

GpuFeatureStatus GetWebNNFeatureStatus(
    const std::set<int>& blocklisted_features) {
  if (!base::FeatureList::IsEnabled(
          webnn::mojom::features::kWebMachineLearningNeuralNetwork)) {
    return kGpuFeatureStatusDisabled;
  }
  if (blocklisted_features.count(GPU_FEATURE_TYPE_WEBNN)) {
    return kGpuFeatureStatusSoftware;
  }
  return kGpuFeatureStatusEnabled;
}

GpuFeatureStatus GetDrDCFeatureStatus(const std::set<int>& blocklisted_features,
                                      GpuFeatureStatus graphite_status) {
  if (blocklisted_features.count(
          GPU_FEATURE_TYPE_DIRECT_RENDERING_DISPLAY_COMPOSITOR)) {
    return kGpuFeatureStatusDisabled;
  }

#if BUILDFLAG(IS_MAC)
  // GetSkiaGraphiteFeatureStatus should be called before reaching here.
  DCHECK_NE(kGpuFeatureStatusUndefined, graphite_status);
  if (graphite_status != gpu::kGpuFeatureStatusEnabled) {
    return kGpuFeatureStatusDisabled;
  }
#endif

  return features::ShouldEnableDrDc() ? kGpuFeatureStatusEnabled
                                      : kGpuFeatureStatusDisabled;
}

void SetProcessGlWorkaroundsFromGpuFeatures(
    const GpuFeatureInfo& gpu_feature_info) {
  const auto is_enabled =
      [&gpu_feature_info](const gpu::GpuDriverBugWorkaroundType& type) {
        return gpu_feature_info.IsWorkaroundEnabled(type);
      };

  gl::GlWorkarounds workarounds = {
      .disable_d3d11 = is_enabled(DISABLE_D3D11),
#if BUILDFLAG(IS_WIN)
      .disable_direct_composition_video_overlays =
          is_enabled(DISABLE_DIRECT_COMPOSITION_VIDEO_OVERLAYS),
      .disable_vp_auto_hdr = is_enabled(DISABLE_VP_AUTO_HDR),
#endif
  };

  gl::SetGlWorkarounds(workarounds);
}

// Adjust gpu feature status based on enabled gpu driver bug workarounds.
void AdjustGpuFeatureStatusToWorkarounds(GpuFeatureInfo* gpu_feature_info,
                                         const GPUInfo& gpu_info) {
  if (gpu_feature_info->IsWorkaroundEnabled(DISABLE_D3D11)) {
    gpu_feature_info->status_values[GPU_FEATURE_TYPE_ACCELERATED_WEBGL2] =
        kGpuFeatureStatusBlocklisted;
  }
  // If disable_webnn_for_gpu workaround is enabled for the GPU device, we need
  // to check to see if there is a NPU device available before setting the WebNN
  // gpu feature status to software.
  if (gpu_feature_info->IsWorkaroundEnabled(DISABLE_WEBNN_FOR_GPU) &&
      gpu_info.npus.empty()) {
    gpu_feature_info->status_values[GPU_FEATURE_TYPE_WEBNN] =
        kGpuFeatureStatusSoftware;
  }
}

// Estimates roughly user total disk space by counting in the drives where
// the exe is, where the temporary space is, where the user home is.
// If total space and free space are of the same size, they are considered
// the same drive. There could be corner cases this estimation is far from
// the actual total disk space, but for histogram purpose, limited numbers
// of outliers do not matter.
uint32_t EstimateAmountOfTotalDiskSpaceMB() {
  const base::BasePathKey kPathKeys[] = {base::DIR_EXE, base::DIR_TEMP,
                                         base::DIR_HOME};
  std::vector<base::ByteSize> total_space_vector, free_space_vector;
  base::ByteSize sum;
  for (const auto& path_key : kPathKeys) {
    base::FilePath path;
    if (base::PathService::Get(path_key, &path)) {
      std::optional<base::SysInfo::DiskSpaceInfo> disk_space =
          base::SysInfo::AmountOfDiskSpace(path);
      if (!disk_space.has_value()) {
        continue;
      }
      bool duplicated = false;
      for (size_t ii = 0; ii < total_space_vector.size(); ++ii) {
        if (disk_space->total == total_space_vector[ii] &&
            disk_space->available == free_space_vector[ii]) {
          duplicated = true;
          break;
        }
      }
      if (!duplicated) {
        total_space_vector.push_back(disk_space->total);
        free_space_vector.push_back(disk_space->available);
        sum += disk_space->total;
      }
    }
  }
  return static_cast<uint32_t>(sum.InMiB());
}

// Only record Intel NPU.
void RecordNpuHistogram(uint32_t vendor_id, uint32_t device_id) {
  switch (vendor_id) {
    case 0x8086:
      base::SparseHistogram::FactoryGet(
          "NPU.Intel.DeviceId", base::HistogramBase::kUmaTargetedHistogramFlag)
          ->Add(device_id);
      break;
    default:
      // Do nothing if vendor is not recognized.
      break;
  }
}

#if BUILDFLAG(IS_WIN)
uint32_t GetSystemCommitLimitMb() {
  PERFORMANCE_INFORMATION perf_info = {sizeof(perf_info)};
  if (::GetPerformanceInfo(&perf_info, sizeof(perf_info))) {
    uint64_t limit = perf_info.CommitLimit;
    limit *= perf_info.PageSize;
    limit /= 1024 * 1024;
    return static_cast<uint32_t>(limit);
  }
  return 0u;
}
#endif  // BUILDFLAG(IS_WIN)

#if BUILDFLAG(IS_ANDROID)
GPUInfo* g_gpu_info_cache = nullptr;
GpuFeatureInfo* g_gpu_feature_info_cache = nullptr;
#endif  // BUILDFLAG(IS_ANDROID)

void SetKeysForCrashLoggingForNpu(const GPUInfo& gpu_info) {
  if (gpu_info.npus.empty()) {
    return;
  }

  // For now, only log the first NPU device.
  const GPUInfo::GPUDevice& npu = gpu_info.npus[0];
  if (npu.vendor_id) {
    crash_keys::npu_vendor_id.Set(base::StringPrintf("0x%04x", npu.vendor_id));
  }
  if (npu.device_id) {
    crash_keys::npu_device_id.Set(base::StringPrintf("0x%04x", npu.device_id));
  }

#if !BUILDFLAG(IS_ANDROID)
  crash_keys::npu_count.Set(base::StringPrintf("%d", gpu_info.npus.size()));
#endif  // !BUILDFLAG(IS_ANDROID)

  crash_keys::npu_driver_version.Set(npu.driver_version);
}

}  // namespace

GpuFeatureInfo ComputeGpuFeatureInfoWithNoGpu() {
  GpuFeatureInfo gpu_feature_info;
  gpu_feature_info.status_values[GPU_FEATURE_TYPE_ACCELERATED_2D_CANVAS] =
      kGpuFeatureStatusSoftware;
  gpu_feature_info.status_values[GPU_FEATURE_TYPE_ACCELERATED_WEBGL] =
      kGpuFeatureStatusDisabled;
  gpu_feature_info.status_values[GPU_FEATURE_TYPE_ACCELERATED_VIDEO_DECODE] =
      kGpuFeatureStatusDisabled;
  gpu_feature_info.status_values[GPU_FEATURE_TYPE_ACCELERATED_VIDEO_ENCODE] =
      kGpuFeatureStatusDisabled;
  gpu_feature_info.status_values[GPU_FEATURE_TYPE_GPU_TILE_RASTERIZATION] =
      kGpuFeatureStatusDisabled;
  gpu_feature_info.status_values[GPU_FEATURE_TYPE_ACCELERATED_WEBGL2] =
      kGpuFeatureStatusDisabled;
  gpu_feature_info.status_values[GPU_FEATURE_TYPE_ACCELERATED_GL] =
      kGpuFeatureStatusDisabled;
  gpu_feature_info.status_values[GPU_FEATURE_TYPE_VULKAN] =
      kGpuFeatureStatusDisabled;
  gpu_feature_info.status_values[GPU_FEATURE_TYPE_ACCELERATED_WEBGPU] =
      kGpuFeatureStatusSoftware;
  gpu_feature_info.status_values[GPU_FEATURE_TYPE_SKIA_GRAPHITE] =
      kGpuFeatureStatusDisabled;
  gpu_feature_info.status_values[GPU_FEATURE_TYPE_WEBNN] =
      kGpuFeatureStatusSoftware;
  gpu_feature_info
      .status_values[GPU_FEATURE_TYPE_DIRECT_RENDERING_DISPLAY_COMPOSITOR] =
      kGpuFeatureStatusDisabled;
  gpu_feature_info.status_values[GPU_FEATURE_TYPE_WEBGPU_ON_VK_VIA_GL_INTEROP] =
      kGpuFeatureStatusDisabled;
#if DCHECK_IS_ON()
  for (int ii = 0; ii < NUMBER_OF_GPU_FEATURE_TYPES; ++ii) {
    DCHECK_NE(kGpuFeatureStatusUndefined, gpu_feature_info.status_values[ii]);
  }
#endif
  return gpu_feature_info;
}

GpuFeatureInfo ComputeGpuFeatureInfoForSoftwareGL() {
  GpuFeatureInfo gpu_feature_info;
  gpu_feature_info.status_values[GPU_FEATURE_TYPE_ACCELERATED_2D_CANVAS] =
      kGpuFeatureStatusSoftware;
  gpu_feature_info.status_values[GPU_FEATURE_TYPE_ACCELERATED_WEBGL] =
      kGpuFeatureStatusSoftware;
  gpu_feature_info.status_values[GPU_FEATURE_TYPE_ACCELERATED_VIDEO_DECODE] =
      kGpuFeatureStatusDisabled;
  gpu_feature_info.status_values[GPU_FEATURE_TYPE_ACCELERATED_VIDEO_ENCODE] =
      kGpuFeatureStatusDisabled;
  gpu_feature_info.status_values[GPU_FEATURE_TYPE_GPU_TILE_RASTERIZATION] =
      kGpuFeatureStatusDisabled;
  gpu_feature_info.status_values[GPU_FEATURE_TYPE_ACCELERATED_WEBGL2] =
      kGpuFeatureStatusSoftware;
  gpu_feature_info.status_values[GPU_FEATURE_TYPE_ACCELERATED_GL] =
      kGpuFeatureStatusDisabled;
  gpu_feature_info.status_values[GPU_FEATURE_TYPE_VULKAN] =
      kGpuFeatureStatusDisabled;
  gpu_feature_info.status_values[GPU_FEATURE_TYPE_ACCELERATED_WEBGPU] =
      kGpuFeatureStatusSoftware;
  gpu_feature_info.status_values[GPU_FEATURE_TYPE_SKIA_GRAPHITE] =
      kGpuFeatureStatusDisabled;
  gpu_feature_info.status_values[GPU_FEATURE_TYPE_WEBNN] =
      kGpuFeatureStatusSoftware;
  gpu_feature_info
      .status_values[GPU_FEATURE_TYPE_DIRECT_RENDERING_DISPLAY_COMPOSITOR] =
      kGpuFeatureStatusDisabled;
  gpu_feature_info.status_values[GPU_FEATURE_TYPE_WEBGPU_ON_VK_VIA_GL_INTEROP] =
      kGpuFeatureStatusDisabled;
#if DCHECK_IS_ON()
  for (int ii = 0; ii < NUMBER_OF_GPU_FEATURE_TYPES; ++ii) {
    DCHECK_NE(kGpuFeatureStatusUndefined, gpu_feature_info.status_values[ii]);
  }
#endif
  return gpu_feature_info;
}

GpuFeatureInfo ComputeGpuFeatureInfo(const GPUInfo& gpu_info,
                                     const GpuPreferences& gpu_preferences,
                                     base::CommandLine* command_line,
                                     bool* needs_more_info) {
  TRACE_EVENT("gpu,startup", "gpu_util::ComputeGpuFeatureInfo");
  bool use_software_gl = false;
  bool blocklist_needs_more_info = false;

  std::optional<gl::GLImplementationParts> requested_impl =
      gl::GetRequestedGLImplementationFromCommandLine(command_line);
  if (requested_impl) {
    if (*requested_impl == gl::kGLImplementationNone)
      return ComputeGpuFeatureInfoWithNoGpu();

    use_software_gl = gl::IsSoftwareGLImplementation(*requested_impl);
    if (use_software_gl) {
      std::string use_angle =
          command_line->GetSwitchValueASCII(switches::kUseANGLE);
      if (use_angle == gl::kANGLEImplementationSwiftShaderForWebGLName ||
          use_angle == gl::kANGLEImplementationD3D11WarpForWebGLName) {
        return ComputeGpuFeatureInfoForSoftwareGL();
      }
    }
  }

  if (gpu_preferences.use_vulkan ==
      gpu::VulkanImplementationName::kSwiftshader) {
    use_software_gl = true;
  }

  GpuFeatureInfo gpu_feature_info;
  std::set<int> blocklisted_features;
  if (!gpu_preferences.ignore_gpu_blocklist &&
      !command_line->HasSwitch(switches::kUseGpuInTests)) {
    std::unique_ptr<GpuBlocklist> list(GpuBlocklist::Create());
    if (gpu_preferences.log_gpu_control_list_decisions)
      list->EnableControlListLogging("gpu_blocklist");
    unsigned target_test_group = 0u;
    if (command_line->HasSwitch(switches::kGpuBlocklistTestGroup)) {
      std::string test_group_string =
          command_line->GetSwitchValueASCII(switches::kGpuBlocklistTestGroup);
      if (!base::StringToUint(test_group_string, &target_test_group))
        target_test_group = 0u;
    } else if (base::FeatureList::IsEnabled(
                   ::features::kGPUBlockListTestGroup)) {
      target_test_group = ::features::kGPUBlockListTestGroupId.Get();
    }
    blocklisted_features = list->MakeDecision(
        GpuControlList::kOsAny, std::string(), gpu_info, target_test_group,
        gpu_preferences.ignored_gpu_blocklist_entries);
    gpu_feature_info.applied_gpu_blocklist_entries = list->GetActiveEntries();
    blocklist_needs_more_info = list->needs_more_info();
  }

  if (needs_more_info) {
    *needs_more_info = blocklist_needs_more_info;
  }

#if !BUILDFLAG(IS_CHROMEOS)
  gpu_feature_info.status_values[GPU_FEATURE_TYPE_GPU_TILE_RASTERIZATION] =
      GetGpuRasterizationFeatureStatus(blocklisted_features, *command_line,
                                       use_software_gl);
#else
  // TODO(penghuang): call GetGpuRasterizationFeatureStatus() with
  // |use_software_gl|.
  gpu_feature_info.status_values[GPU_FEATURE_TYPE_GPU_TILE_RASTERIZATION] =
      GetGpuRasterizationFeatureStatus(blocklisted_features, *command_line,
                                       /*use_software_gl=*/false);
#endif
  const bool is_webgl_blocked = !use_software_gl && IsWebGLBlocked(gpu_info);
  gpu_feature_info.status_values[GPU_FEATURE_TYPE_ACCELERATED_WEBGL] =
      GetWebGLFeatureStatus(blocklisted_features, use_software_gl,
                            is_webgl_blocked);
  gpu_feature_info.status_values[GPU_FEATURE_TYPE_ACCELERATED_WEBGL2] =
      GetWebGL2FeatureStatus(blocklisted_features, use_software_gl,
                             is_webgl_blocked);
  gpu_feature_info.status_values[GPU_FEATURE_TYPE_ACCELERATED_WEBGPU] =
      GetWebGPUFeatureStatus(blocklisted_features, gpu_preferences,
                             use_software_gl);

  gpu_feature_info.status_values[GPU_FEATURE_TYPE_WEBGPU_ON_VK_VIA_GL_INTEROP] =
      GetWebGPUOnVulkanViaGLInterop(blocklisted_features, gpu_preferences,
                                    use_software_gl);

  gpu_feature_info.status_values[GPU_FEATURE_TYPE_ACCELERATED_2D_CANVAS] =
      Get2DCanvasFeatureStatus(blocklisted_features, use_software_gl);
  gpu_feature_info.status_values[GPU_FEATURE_TYPE_ACCELERATED_VIDEO_DECODE] =
      GetAcceleratedVideoDecodeFeatureStatus(blocklisted_features,
                                             use_software_gl);
  gpu_feature_info.status_values[GPU_FEATURE_TYPE_ACCELERATED_VIDEO_ENCODE] =
      GetAcceleratedVideoEncodeFeatureStatus(blocklisted_features,
                                             use_software_gl);
  gpu_feature_info.status_values[GPU_FEATURE_TYPE_ACCELERATED_GL] =
      GetGLFeatureStatus(blocklisted_features, use_software_gl);
  gpu_feature_info.status_values[GPU_FEATURE_TYPE_VULKAN] =
      GetVulkanFeatureStatus(blocklisted_features, gpu_preferences,
                             command_line);
  gpu_feature_info.status_values[GPU_FEATURE_TYPE_SKIA_GRAPHITE] =
      GetSkiaGraphiteFeatureStatus(blocklisted_features, gpu_preferences,
                                   command_line, gpu_info);
  gpu_feature_info.status_values[GPU_FEATURE_TYPE_WEBNN] =
      GetWebNNFeatureStatus(blocklisted_features);
  gpu_feature_info
      .status_values[GPU_FEATURE_TYPE_DIRECT_RENDERING_DISPLAY_COMPOSITOR] =
      GetDrDCFeatureStatus(
          blocklisted_features,
          gpu_feature_info.status_values[GPU_FEATURE_TYPE_SKIA_GRAPHITE]);
#if DCHECK_IS_ON()
  for (int ii = 0; ii < NUMBER_OF_GPU_FEATURE_TYPES; ++ii) {
    DCHECK_NE(kGpuFeatureStatusUndefined, gpu_feature_info.status_values[ii]);
  }
#endif

  gfx::ExtensionSet all_disabled_extensions;
  std::string disabled_gl_extensions_value =
      command_line->GetSwitchValueASCII(switches::kDisableGLExtensions);
  if (!disabled_gl_extensions_value.empty()) {
    std::vector<std::string_view> command_line_disabled_extensions =
        base::SplitStringPiece(disabled_gl_extensions_value, ", ;",
                               base::KEEP_WHITESPACE,
                               base::SPLIT_WANT_NONEMPTY);
    all_disabled_extensions.insert(command_line_disabled_extensions.begin(),
                                   command_line_disabled_extensions.end());
  }

  std::set<int> enabled_driver_bug_workarounds;
  std::vector<std::string> driver_bug_disabled_extensions;
  if (!command_line->HasSwitch(switches::kDisableGpuDriverBugWorkarounds)) {
    std::unique_ptr<gpu::GpuDriverBugList> list(GpuDriverBugList::Create());
    unsigned target_test_group = 0u;
    if (command_line->HasSwitch(switches::kGpuDriverBugListTestGroup)) {
      std::string test_group_string = command_line->GetSwitchValueASCII(
          switches::kGpuDriverBugListTestGroup);
      if (!base::StringToUint(test_group_string, &target_test_group))
        target_test_group = 0u;
    } else if (base::FeatureList::IsEnabled(
                   ::features::kGPUDriverBugListTestGroup)) {
      target_test_group = ::features::kGPUDriverBugListTestGroupId.Get();
    }
    enabled_driver_bug_workarounds = list->MakeDecision(
        GpuControlList::kOsAny, std::string(), gpu_info, target_test_group,
        gpu_preferences.ignored_gpu_blocklist_entries);
#if BUILDFLAG(IS_ANDROID)
    // On Android Desktop, site isolation is active. enable
    // enable_webgl_timer_query_extensions.
    if (base::android::device_info::is_desktop()) {
      enabled_driver_bug_workarounds.insert(
          gpu::ENABLE_WEBGL_TIMER_QUERY_EXTENSIONS);
    }
#endif
    gpu_feature_info.applied_gpu_driver_bug_list_entries =
        list->GetActiveEntries();

    driver_bug_disabled_extensions = list->GetDisabledExtensions();
    all_disabled_extensions.insert(driver_bug_disabled_extensions.begin(),
                                   driver_bug_disabled_extensions.end());

    // Disabling WebGL extensions only occurs via the blocklist, so
    // the logic is simpler.
    gfx::ExtensionSet disabled_webgl_extensions;
    std::vector<std::string> disabled_webgl_extension_list =
        list->GetDisabledWebGLExtensions();
    disabled_webgl_extensions.insert(disabled_webgl_extension_list.begin(),
                                     disabled_webgl_extension_list.end());
    gpu_feature_info.disabled_webgl_extensions =
        gfx::MakeExtensionString(disabled_webgl_extensions);
  }
  gpu::GpuDriverBugList::AppendWorkaroundsFromCommandLine(
      &enabled_driver_bug_workarounds, *command_line);

  gpu_feature_info.enabled_gpu_driver_bug_workarounds.insert(
      gpu_feature_info.enabled_gpu_driver_bug_workarounds.begin(),
      enabled_driver_bug_workarounds.begin(),
      enabled_driver_bug_workarounds.end());

  if (all_disabled_extensions.size()) {
    gpu_feature_info.disabled_extensions =
        gfx::MakeExtensionString(all_disabled_extensions);
  }

  AdjustGpuFeatureStatusToWorkarounds(&gpu_feature_info, gpu_info);

  SetProcessGlWorkaroundsFromGpuFeatures(gpu_feature_info);

  return gpu_feature_info;
}

GrContextType GpuModeToGrContextType(GpuMode mode) {
  switch (mode) {
    case GpuMode::HARDWARE_GL:
      return GrContextType::kGL;
    case GpuMode::HARDWARE_VULKAN:
      return GrContextType::kVulkan;
    case GpuMode::HARDWARE_GRAPHITE:
      return base::CommandLine::ForCurrentProcess()->HasSwitch(
                 switches::kSkiaGraphiteVulkanBackend)
                 ? GrContextType::kGraphiteVulkan
                 : GrContextType::kGraphiteDawn;
    case GpuMode::UNKNOWN:
    case GpuMode::SOFTWARE_GL:
    case GpuMode::DISPLAY_COMPOSITOR:
      return GrContextType::kNone;
  }
}

bool IsGrContextTypeSupported(GrContextType gr_context_type,
                              const GpuFeatureInfo& gpu_feature_info) {
  switch (gr_context_type) {
    case GrContextType::kGraphiteDawn:
    case GrContextType::kGraphiteVulkan:
      return gpu_feature_info.status_values[GPU_FEATURE_TYPE_SKIA_GRAPHITE] ==
             kGpuFeatureStatusEnabled;
    case GrContextType::kVulkan:
      return gpu_feature_info.status_values[GPU_FEATURE_TYPE_VULKAN] ==
             kGpuFeatureStatusEnabled;
    case GrContextType::kGL:
      return gpu_feature_info.status_values[GPU_FEATURE_TYPE_ACCELERATED_GL] ==
             kGpuFeatureStatusEnabled;
    case GrContextType::kNone:
      return true;
  }
}

bool TryFallbackGrContextTypesIfNeeded(GpuFeatureInfo& gpu_feature_info,
                                       GpuPreferences& gpu_preferences,
                                       const GPUInfo& gpu_info,
                                       base::CommandLine* command_line) {
  while (true) {
    const bool supported = IsGrContextTypeSupported(
        gpu_preferences.gr_context_type, gpu_feature_info);
    if (supported || gpu_preferences.fallback_gr_context_types.empty()) {
      return supported;
    }
    // Switch to the next fallback type and re-evaluate the blocklist.
    gpu_preferences.gr_context_type =
        gpu_preferences.fallback_gr_context_types.front();
    gpu_preferences.fallback_gr_context_types.pop_front();
    gpu_feature_info =
        ComputeGpuFeatureInfo(gpu_info, gpu_preferences, command_line, nullptr);
  }
}

void SetKeysForCrashLogging(const GPUInfo& gpu_info) {
  SetKeysForCrashLoggingForNpu(gpu_info);

  const GPUInfo::GPUDevice& active_gpu = gpu_info.active_gpu();

  // Don't record vendor/device ids on Android when running with GL.
  constexpr bool record_zero_ids = !BUILDFLAG(IS_ANDROID);
  if (record_zero_ids || active_gpu.vendor_id) {
    crash_keys::gpu_vendor_id.Set(
        base::StringPrintf("0x%04x", active_gpu.vendor_id));
  }
  if (record_zero_ids || active_gpu.device_id) {
    crash_keys::gpu_device_id.Set(
        base::StringPrintf("0x%04x", active_gpu.device_id));
  }
#if !BUILDFLAG(IS_ANDROID)
  crash_keys::gpu_count.Set(base::StringPrintf("%d", gpu_info.GpuCount()));
#endif  // !BUILDFLAG(IS_ANDROID)
#if BUILDFLAG(IS_WIN)
  crash_keys::gpu_sub_sys_id.Set(
      base::StringPrintf("0x%08x", active_gpu.sub_sys_id));
  crash_keys::gpu_revision.Set(base::StringPrintf("%u", active_gpu.revision));
#endif  // BUILDFLAG(IS_WIN)
  crash_keys::gpu_driver_version.Set(active_gpu.driver_version);
  crash_keys::gpu_pixel_shader_version.Set(gpu_info.pixel_shader_version);
  crash_keys::gpu_vertex_shader_version.Set(gpu_info.vertex_shader_version);
  crash_keys::gpu_generation_intel.Set(base::StringPrintf(
      "%d", static_cast<int>(GetIntelGpuGeneration(gpu_info))));
#if BUILDFLAG(IS_MAC)
  crash_keys::gpu_gl_version.Set(gpu_info.gl_version);
#elif BUILDFLAG(IS_POSIX)
  crash_keys::gpu_vendor.Set(gpu_info.gl_vendor);
  crash_keys::gpu_renderer.Set(gpu_info.gl_renderer);
#endif
}

#if BUILDFLAG(IS_ANDROID)
void CacheGPUInfo(const GPUInfo& gpu_info) {
  DCHECK(!g_gpu_info_cache);
  g_gpu_info_cache = new GPUInfo;
  *g_gpu_info_cache = gpu_info;
}

bool PopGPUInfoCache(GPUInfo* gpu_info) {
  if (!g_gpu_info_cache)
    return false;
  *gpu_info = *g_gpu_info_cache;
  delete g_gpu_info_cache;
  g_gpu_info_cache = nullptr;
  return true;
}

void CacheGpuFeatureInfo(const GpuFeatureInfo& gpu_feature_info) {
  DCHECK(!g_gpu_feature_info_cache);
  g_gpu_feature_info_cache = new GpuFeatureInfo;
  *g_gpu_feature_info_cache = gpu_feature_info;
}

bool PopGpuFeatureInfoCache(GpuFeatureInfo* gpu_feature_info) {
  if (!g_gpu_feature_info_cache)
    return false;
  *gpu_feature_info = *g_gpu_feature_info_cache;
  delete g_gpu_feature_info_cache;
  g_gpu_feature_info_cache = nullptr;
  return true;
}

gl::GLDisplay* InitializeGLThreadSafe(base::CommandLine* command_line,
                                      const GpuPreferences& gpu_preferences,
                                      GPUInfo* out_gpu_info,
                                      GpuFeatureInfo* out_gpu_feature_info) {
  static base::NoDestructor<base::Lock> gl_bindings_initialization_lock;
  base::AutoLock auto_lock(*gl_bindings_initialization_lock);
  DCHECK(command_line);
  DCHECK(out_gpu_info && out_gpu_feature_info);
  bool gpu_info_cached = PopGPUInfoCache(out_gpu_info);
  bool gpu_feature_info_cached = PopGpuFeatureInfoCache(out_gpu_feature_info);
  DCHECK_EQ(gpu_info_cached, gpu_feature_info_cached);
  if (gpu_info_cached) {
    // GL bindings have already been initialized in another thread.
    DCHECK_NE(gl::kGLImplementationNone, gl::GetGLImplementation());
    return gl::GetDefaultDisplayEGL();
  }

  if (!command_line->HasSwitch(switches::kWebViewDrawFunctorUsesVulkan)) {
    // Android in-process GPU does not use Vulkan, and WebView only uses Vulkan
    // when kWebViewDrawFunctorUsesVulkan is set; otherwise Skia uses GL.
    // Disable ANGLE/Vulkan before initializing GL so the cached GPUInfo and
    // GpuFeatureInfo match the GL backend. https://crbug.com/577276072
    gl::DisableANGLEVulkan();
  }

  gl::GLDisplay* gl_display = nullptr;
  if (gl::GetGLImplementation() == gl::kGLImplementationNone) {
    // Some tests initialize bindings by themselves.
    gl_display = gl::init::InitializeGLNoExtensionsOneOff(
        /*init_bindings=*/true,
        /*gpu_preference=*/gl::GpuPreference::kDefault);
    if (!gl_display) {
      VLOG(1) << "gl::init::InitializeGLNoExtensionsOneOff failed";
      return nullptr;
    }
  } else {
    gl_display = gl::GetDefaultDisplayEGL();
  }
  out_gpu_info->gl_implementation_parts = gl::GetGLImplementationParts();
  out_gpu_info->passthrough_cmd_decoder =
      gpu_preferences.use_passthrough_cmd_decoder;
  CollectContextGraphicsInfo(out_gpu_info);
  *out_gpu_feature_info = ComputeGpuFeatureInfo(*out_gpu_info, gpu_preferences,
                                                command_line, nullptr);
  if (!out_gpu_feature_info->disabled_extensions.empty()) {
    gl::init::SetDisabledExtensionsPlatform(
        out_gpu_feature_info->disabled_extensions);
  }
  if (!gl::init::InitializeExtensionSettingsOneOffPlatform(gl_display)) {
    VLOG(1) << "gl::init::InitializeExtensionSettingsOneOffPlatform failed";
    return nullptr;
  }
  CacheGPUInfo(*out_gpu_info);
  CacheGpuFeatureInfo(*out_gpu_feature_info);
  return gl_display;
}
#endif  // BUILDFLAG(IS_ANDROID)

bool NeedsSoftwareGLFallback(const GpuFeatureInfo& gpu_feature_info) {
  // Falling back to software GL (SwiftShader or WARP) moves the whole GPU
  // process to software and disables GPU compositing. WebGL explicitly disabled
  // (e.g. by `features::kBlockWebGL`) must not trigger that; WebGL is blocked
  // instead.
  const GpuFeatureStatus webgl_status =
      gpu_feature_info.status_values[GPU_FEATURE_TYPE_ACCELERATED_WEBGL];
  const bool webgl_needs_software = webgl_status != kGpuFeatureStatusEnabled &&
                                    webgl_status != kGpuFeatureStatusDisabled;
  return webgl_needs_software ||
         gpu_feature_info.status_values[GPU_FEATURE_TYPE_ACCELERATED_GL] !=
             kGpuFeatureStatusEnabled;
}

bool EnableSwiftShaderIfNeeded(base::CommandLine* command_line,
                               const GpuFeatureInfo& gpu_feature_info,
                               bool disable_software_rasterizer,
                               bool blocklist_needs_more_info) {
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)
  if (gpu_feature_info.IsWorkaroundEnabled(FORCE_PHYSICAL_GPU_FOR_TESTING)) {
    return false;
  }
#endif  // IS_WIN || IS_MAC

#if BUILDFLAG(ENABLE_SWIFTSHADER)
  if (disable_software_rasterizer || blocklist_needs_more_info)
    return false;
  // Don't overwrite user preference.
  if (gl::GetRequestedGLImplementationFromCommandLine(command_line)
          .has_value()) {
    return false;
  }
  if (NeedsSoftwareGLFallback(gpu_feature_info)) {
    gl::SetSoftwareWebGLCommandLineSwitches(command_line);
    return true;
  }
  return false;
#else
  return false;
#endif
}

IntelGpuSeriesType GetIntelGpuSeriesType(uint32_t vendor_id,
                                         uint32_t device_id) {
  // Note that this function's output should only depend on vendor_id and
  // device_id of a GPU. This is because we record a histogram on the output
  // and we don't want to expose an extra bit other than the already recorded
  // vendor_id and device_id.
  if (vendor_id == 0x8086) {  // Intel
    // The device IDs of Intel GPU are based on following Mesa source files:
    // include/pci_ids/i965_pci_ids.h and iris_pci_ids.h
    uint32_t masked_device_id = device_id & 0xFF00;
    switch (masked_device_id) {
      case 0x2900:
        return IntelGpuSeriesType::kBroadwater;
      case 0x2A00:
        if (device_id == 0x2A02 || device_id == 0x2A12)
          return IntelGpuSeriesType::kBroadwater;
        if (device_id == 0x2A42)
          return IntelGpuSeriesType::kEaglelake;
        break;
      case 0x2E00:
        return IntelGpuSeriesType::kEaglelake;
      case 0x0000:
        return IntelGpuSeriesType::kIronlake;
      case 0x0100:
        if (device_id == 0x0152 || device_id == 0x0156 || device_id == 0x015A ||
            device_id == 0x0162 || device_id == 0x0166 || device_id == 0x016A)
          return IntelGpuSeriesType::kIvybridge;
        if (device_id == 0x0155 || device_id == 0x0157)
          return IntelGpuSeriesType::kBaytrail;
        return IntelGpuSeriesType::kSandybridge;
      case 0x0F00:
        return IntelGpuSeriesType::kBaytrail;
      case 0x0A00:
        if (device_id == 0x0A84)
          return IntelGpuSeriesType::kApollolake;
        return IntelGpuSeriesType::kHaswell;
      case 0x0400:
      case 0x0C00:
      case 0x0D00:
        return IntelGpuSeriesType::kHaswell;
      case 0x2200:
        return IntelGpuSeriesType::kCherrytrail;
      case 0x1600:
        return IntelGpuSeriesType::kBroadwell;
      case 0x5A00:
        if (device_id == 0x5A85 || device_id == 0x5A84)
          return IntelGpuSeriesType::kApollolake;
        return IntelGpuSeriesType::kCannonlake;
      case 0x1900:
        return IntelGpuSeriesType::kSkylake;
      case 0x1A00:
        return IntelGpuSeriesType::kApollolake;
      case 0x3100:
        return IntelGpuSeriesType::kGeminilake;
      case 0x5900:
        if (device_id == 0x591C)
          return IntelGpuSeriesType::kAmberlake;
        return IntelGpuSeriesType::kKabylake;
      case 0x8700:
        if (device_id == 0x87C0)
          return IntelGpuSeriesType::kKabylake;
        if (device_id == 0x87CA)
          return IntelGpuSeriesType::kCoffeelake;
        break;
      case 0x3E00:
        if (device_id == 0x3EA0 || device_id == 0x3EA1 || device_id == 0x3EA2
            || device_id == 0x3EA4 || device_id == 0x3EA3)
          return IntelGpuSeriesType::kWhiskeylake;
        return IntelGpuSeriesType::kCoffeelake;
      case 0x9B00:
        return IntelGpuSeriesType::kCometlake;
      case 0x8A00:
        return IntelGpuSeriesType::kIcelake;
      case 0x4500:
        return IntelGpuSeriesType::kElkhartlake;
      case 0x4E00:
        return IntelGpuSeriesType::kJasperlake;
      case 0x9A00:
        return IntelGpuSeriesType::kTigerlake;
      case 0x4c00:
        return IntelGpuSeriesType::kRocketlake;
      case 0x4900:
        return IntelGpuSeriesType::kDG1;
      case 0x4600:
        return IntelGpuSeriesType::kAlderlake;
      case 0x4F00:
      case 0x5600:
        return IntelGpuSeriesType::kAlchemist;
      case 0xA700:
        return IntelGpuSeriesType::kRaptorlake;
      case 0x7D00:
      case 0xB600:
        if (device_id == 0x7D41 || device_id == 0x7D51 || device_id == 0x7D67 ||
            device_id == 0x7DD1 || device_id == 0xB640) {
          return IntelGpuSeriesType::kArrowlake;
        }
        return IntelGpuSeriesType::kMeteorlake;
      case 0x6400:
        return IntelGpuSeriesType::kLunarlake;
      case 0xE200:
        return IntelGpuSeriesType::kBattlemage;
      case 0xB000:
        return IntelGpuSeriesType::kPantherlake;
      default:
        break;
    }
  }
  return IntelGpuSeriesType::kUnknown;
}

IntelGpuGeneration GetIntelGpuGeneration(uint32_t vendor_id,
                                         uint32_t device_id) {
  if (vendor_id == 0x8086) {
    IntelGpuSeriesType gpu_series = GetIntelGpuSeriesType(vendor_id, device_id);
    switch (gpu_series) {
      case IntelGpuSeriesType::kBroadwater:
      case IntelGpuSeriesType::kEaglelake:
        return IntelGpuGeneration::kGen4;
      case IntelGpuSeriesType::kIronlake:
        return IntelGpuGeneration::kGen5;
      case IntelGpuSeriesType::kSandybridge:
        return IntelGpuGeneration::kGen6;
      case IntelGpuSeriesType::kBaytrail:
      case IntelGpuSeriesType::kIvybridge:
      case IntelGpuSeriesType::kHaswell:
        return IntelGpuGeneration::kGen7;
      case IntelGpuSeriesType::kCherrytrail:
      case IntelGpuSeriesType::kBroadwell:
        return IntelGpuGeneration::kGen8;
      case IntelGpuSeriesType::kApollolake:
      case IntelGpuSeriesType::kSkylake:
      case IntelGpuSeriesType::kGeminilake:
      case IntelGpuSeriesType::kKabylake:
      case IntelGpuSeriesType::kAmberlake:
      case IntelGpuSeriesType::kCoffeelake:
      case IntelGpuSeriesType::kWhiskeylake:
      case IntelGpuSeriesType::kCometlake:
        return IntelGpuGeneration::kGen9;
      case IntelGpuSeriesType::kCannonlake:
        return IntelGpuGeneration::kGen10;
      case IntelGpuSeriesType::kIcelake:
      case IntelGpuSeriesType::kElkhartlake:
      case IntelGpuSeriesType::kJasperlake:
        return IntelGpuGeneration::kGen11;
      case IntelGpuSeriesType::kTigerlake:
      case IntelGpuSeriesType::kRocketlake:
      case IntelGpuSeriesType::kDG1:
      case IntelGpuSeriesType::kAlderlake:
      case IntelGpuSeriesType::kAlchemist:
      case IntelGpuSeriesType::kRaptorlake:
      case IntelGpuSeriesType::kMeteorlake:
      case IntelGpuSeriesType::kArrowlake:
        return IntelGpuGeneration::kXe;
      case IntelGpuSeriesType::kLunarlake:
      case IntelGpuSeriesType::kBattlemage:
        return IntelGpuGeneration::kXe2;
      case IntelGpuSeriesType::kPantherlake:
        return IntelGpuGeneration::kXe3;
      default:
        return IntelGpuGeneration::kUnknownIntel;
    }
  }
  return IntelGpuGeneration::kNonIntel;
}

IntelGpuGeneration GetIntelGpuGeneration(const GPUInfo& gpu_info) {
  const uint32_t kIntelVendorId = 0x8086;
  IntelGpuGeneration latest = IntelGpuGeneration::kNonIntel;
  std::vector<uint32_t> intel_device_ids;
  if (gpu_info.gpu.vendor_id == kIntelVendorId)
    intel_device_ids.push_back(gpu_info.gpu.device_id);
  for (const auto& gpu : gpu_info.secondary_gpus) {
    if (gpu.vendor_id == kIntelVendorId)
      intel_device_ids.push_back(gpu.device_id);
  }
  if (intel_device_ids.empty())
    return latest;
  latest = IntelGpuGeneration::kUnknownIntel;
  for (uint32_t device_id : intel_device_ids) {
    IntelGpuGeneration gen =
        gpu::GetIntelGpuGeneration(kIntelVendorId, device_id);
    if (gen > latest) {
      latest = gen;
    }
  }
  return latest;
}

void CollectDevicePerfInfo(DevicePerfInfo* device_perf_info,
                           bool in_browser_process) {
  DCHECK(device_perf_info);
  device_perf_info->total_physical_memory_mb = static_cast<uint32_t>(
      base::SysInfo::AmountOfTotalPhysicalMemory().InMiB());
  if (!in_browser_process)
    device_perf_info->total_disk_space_mb = EstimateAmountOfTotalDiskSpaceMB();
  device_perf_info->hardware_concurrency =
      static_cast<uint32_t>(std::thread::hardware_concurrency());

#if BUILDFLAG(IS_WIN)
  device_perf_info->system_commit_limit_mb = GetSystemCommitLimitMb();
  if (!in_browser_process) {
    D3D_FEATURE_LEVEL d3d11_feature_level = D3D_FEATURE_LEVEL_1_0_CORE;
    bool has_discrete_gpu = false;
    if (CollectD3D11FeatureInfo(&d3d11_feature_level, &has_discrete_gpu)) {
      device_perf_info->d3d11_feature_level = d3d11_feature_level;
      device_perf_info->has_discrete_gpu =
          has_discrete_gpu ? HasDiscreteGpu::kYes : HasDiscreteGpu::kNo;
    }
  }
#endif
}

void RecordDevicePerfInfoHistograms() {
  std::optional<DevicePerfInfo> device_perf_info = GetDevicePerfInfo();
  if (!device_perf_info.has_value())
    return;
  UMA_HISTOGRAM_COUNTS_1000("Hardware.TotalDiskSpace",
                            device_perf_info->total_disk_space_mb / 1024);
#if BUILDFLAG(IS_WIN)
  UMA_HISTOGRAM_ENUMERATION("GPU.D3D11FeatureLevel",
                            ConvertToHistogramD3D11FeatureLevel(
                                device_perf_info->d3d11_feature_level));
#endif  // BUILDFLAG(IS_WIN)
  UMA_HISTOGRAM_ENUMERATION("GPU.IntelGpuGeneration",
                            device_perf_info->intel_gpu_generation);
  UMA_HISTOGRAM_BOOLEAN("GPU.SoftwareRendering",
                        device_perf_info->software_rendering);
}

void RecordNpuHistograms(const GPUInfo& gpu_info) {
  for (const auto& npu : gpu_info.npus) {
    RecordNpuHistogram(npu.vendor_id, npu.device_id);
  }
}

#if BUILDFLAG(IS_WIN)
unsigned int DirectCompositionRootSurfaceBufferCount(
    GrContextType gr_context_type) {
  if (switches::GetFakeVsyncIntervalFromCommandLine().has_value()) {
    // We assume 2 swapchain buffers are intended for a standard 60Hz display.
    // If we are simulating a high refresh rate, we increase the buffer count
    // to 10 to prevent blocking on presentation if the actual hardware
    // display refresh rate is slower.
    // Note: The simulated refresh rate is used here as a heuristic for
    // debugging high refresh rate behaviors and does not need to be exact.
    return 10u;
  }
  if (gr_context_type == GrContextType::kGraphiteDawn &&
      features::SkiaGraphiteTripleBufferedDCompRootSurface()) {
    return 3u;
  }
  return 2u;
}

std::string DirectMLFeatureLevelToString(uint32_t directml_feature_level) {
  if (directml_feature_level == 0) {
    return "Not supported";
  } else {
    return base::StringPrintf("%d.%d", (directml_feature_level >> 12) & 0xF,
                              (directml_feature_level >> 8) & 0xF);
  }
}

std::string D3DFeatureLevelToString(uint32_t d3d_feature_level) {
  if (d3d_feature_level == 0) {
    return "Not supported";
  } else {
    return base::StringPrintf("D3D %d.%d", (d3d_feature_level >> 12) & 0xF,
                              (d3d_feature_level >> 8) & 0xF);
  }
}

std::string D3DFeatureLevelToNumberString(uint32_t d3d_feature_level) {
  if (d3d_feature_level == 0) {
    return "0.0";
  }
  return base::StringPrintf("%d.%d", (d3d_feature_level >> 12) & 0xF,
                            (d3d_feature_level >> 8) & 0xF);
}

std::string VulkanVersionToString(uint32_t vulkan_version) {
  if (vulkan_version == 0) {
    return "Not supported";
  } else {
    // Vulkan version number VK_MAKE_VERSION(major, minor, patch)
    // (((major) << 22) | ((minor) << 12) | (patch))
    return base::StringPrintf(
        "Vulkan API %d.%d.%d", (vulkan_version >> 22) & 0x3FF,
        (vulkan_version >> 12) & 0x3FF, vulkan_version & 0xFFF);
  }
}
#endif  // BUILDFLAG(IS_WIN)

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)
// GPU picking is only effective with ANGLE/Metal backend on Mac and
// on Windows with EGL.
void TrySetNonSoftwareDevicePreferenceForTesting(
    gl::GpuPreference gpu_preference) {
  // `SetGpuPreferenceEGL` fails when a preference was previously already set.
  if (GetSystemDeviceIdEGLForTesting(gpu_preference) != 0) {  // IN-TEST
    return;
  }

  GPUInfo gpu_info;
  CHECK(CollectBasicGraphicsInfo(&gpu_info));

  uint64_t non_software_renderer_device_id = 0;
  if (!gpu_info.active_gpu().IsSoftwareRenderer()) {
    non_software_renderer_device_id = gpu_info.active_gpu().system_device_id;
  } else if (auto it =
                 std::ranges::find_if(gpu_info.secondary_gpus,
                                      [](const GPUInfo::GPUDevice& device) {
                                        return !device.IsSoftwareRenderer();
                                      });
             it != gpu_info.secondary_gpus.end()) {
    non_software_renderer_device_id = it->system_device_id;
  }

  if (non_software_renderer_device_id != 0) {
    SetGpuPreferenceEGL(gpu_preference, non_software_renderer_device_id);
  } else {
    LOG(WARNING) << "No hardware renderer device available. Tests that require "
                    "one may fail.";
  }
}
#endif

}  // namespace gpu
