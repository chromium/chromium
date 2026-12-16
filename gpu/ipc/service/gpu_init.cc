// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "gpu/ipc/service/gpu_init.h"

#include <cstdlib>
#include <cstring>
#include <optional>
#include <string>

#include "base/base_paths.h"
#include "base/check_op.h"
#include "base/command_line.h"
#include "base/debug/dump_without_crashing.h"
#include "base/feature_list.h"
#include "base/files/file_path.h"
#include "base/logging.h"
#include "base/memory/raw_ptr.h"
#include "base/metrics/field_trial_params.h"
#include "base/metrics/histogram_macros.h"
#include "base/path_service.h"
#include "base/strings/pattern.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_split.h"
#include "base/threading/scoped_blocking_call.h"
#include "base/trace_event/trace_event.h"
#include "build/build_config.h"
#include "build/chromecast_buildflags.h"
#include "build/chromeos_buildflags.h"
#include "components/crash/core/common/crash_key.h"
#include "components/viz/common/resources/shared_image_format.h"
#include "gpu/command_buffer/service/gpu_switches.h"
#include "gpu/config/gpu_driver_bug_list.h"
#include "gpu/config/gpu_driver_bug_workaround_type.h"
#include "gpu/config/gpu_driver_bug_workarounds.h"
#include "gpu/config/gpu_feature_type.h"
#include "gpu/config/gpu_finch_features.h"
#include "gpu/config/gpu_info_collector.h"
#include "gpu/config/gpu_preferences.h"
#include "gpu/config/gpu_switches.h"
#include "gpu/config/gpu_util.h"
#include "gpu/ipc/service/gpu_init_2.h"
#include "gpu/ipc/service/gpu_watchdog_thread.h"
#include "ui/base/ui_base_features.h"
#include "ui/gfx/switches.h"
#include "ui/gl/buildflags.h"
#include "ui/gl/gl_display.h"
#include "ui/gl/gl_features.h"
#include "ui/gl/gl_implementation.h"
#include "ui/gl/gl_surface.h"
#include "ui/gl/gl_switches.h"
#include "ui/gl/gl_utils.h"
#include "ui/gl/init/gl_factory.h"

#if BUILDFLAG(IS_MAC)
#include <GLES2/gl2.h>
#endif

#if BUILDFLAG(IS_OZONE)
#if BUILDFLAG(ENABLE_VULKAN)
#include "gpu/command_buffer/service/drm_modifiers_filter_vulkan.h"
#endif
#include "gpu/ipc/service/gpu_init_ozone.h"
#include "ui/ozone/public/drm_modifiers_filter.h"
#include "ui/ozone/public/ozone_platform.h"
#include "ui/ozone/public/ozone_switches.h"
#include "ui/ozone/public/surface_factory_ozone.h"
#endif

#if BUILDFLAG(IS_WIN)
#include "gpu/config/gpu_driver_bug_workarounds.h"
#include "services/on_device_model/ml_internal_buildflags.h"
#include "ui/gl/dc_surface_solid_color_pool.h"
#include "ui/gl/direct_composition_support.h"
#include "ui/gl/gl_angle_util_win.h"
#include "ui/gl/gl_surface_egl.h"

#if BUILDFLAG(SKIA_USE_DAWN)
#include "gpu/ipc/service/dawn_texture_solid_color_pool.h"
#endif

#if BUILDFLAG(ENABLE_ML_INTERNAL)
#include "services/webnn/public/mojom/features.mojom-features.h"  // nogncheck
#endif
#endif

#if BUILDFLAG(IS_ANDROID)
#include "base/process/process_info.h"
#include "gpu/config/gpu_crash_keys.h"
#include "ui/gfx/android/android_surface_control_compat.h"
#endif

#if BUILDFLAG(ENABLE_VULKAN)
#include "gpu/vulkan/init/vulkan_factory.h"
#include "gpu/vulkan/vulkan_implementation.h"
#include "gpu/vulkan/vulkan_instance.h"
#include "gpu/vulkan/vulkan_util.h"
#endif

#if !BUILDFLAG(IS_MAC)
#include "ui/gl/gl_fence_egl.h"
#endif

#if BUILDFLAG(USE_DAWN) || BUILDFLAG(SKIA_USE_DAWN)
#include "third_party/dawn/include/dawn/dawn_proc.h"          // nogncheck
#include "third_party/dawn/include/dawn/native/DawnNative.h"  // nogncheck
#endif

#if BUILDFLAG(SKIA_USE_DAWN)
#include "gpu/command_buffer/service/dawn_context_provider.h"
#include "third_party/dawn/include/dawn/webgpu_cpp.h"  // nogncheck
#endif

#if BUILDFLAG(SKIA_USE_DAWN) && BUILDFLAG(IS_CHROMEOS)
#include "gpu/command_buffer/service/drm_modifiers_filter_dawn.h"
#endif

namespace gpu {

namespace {
bool CollectGraphicsInfo(GPUInfo* gpu_info) {
  DCHECK(gpu_info);
  TRACE_EVENT("gpu,startup", "Collect Graphics Info");
  bool success = CollectContextGraphicsInfo(gpu_info);
  if (!success)
    LOG(ERROR) << "CollectGraphicsInfo failed.";
  return success;
}

void InitializeDawnProcs() {
#if BUILDFLAG(USE_DAWN) || BUILDFLAG(SKIA_USE_DAWN)
  TRACE_EVENT("gpu,startup", "gpu_init::InitializeDawnProcs");
  // Setup the global procs table for GPU process.
  dawnProcSetProcs(&dawn::native::GetProcs());
#endif  // BUILDFLAG(USE_DAWN) || BUILDFLAG(SKIA_USE_DAWN)
}

void InitializePlatformOverlaySettings(GPUInfo* gpu_info,
                                       const GpuFeatureInfo& gpu_feature_info) {
#if BUILDFLAG(IS_WIN)
  // This has to be called after a context is created, active GPU is identified,
  // and GPU driver bug workarounds are computed again. Otherwise the workaround
  // `disable_direct_composition_video_overlays` may not be correctly applied.
  // Also, this has to be called after falling back to SwiftShader decision is
  // finalized because this function depends on GL is ANGLE's GLES or not.
  gl::DirectCompositionOverlayWorkarounds workarounds = {
      .disable_sw_video_overlays = gpu_feature_info.IsWorkaroundEnabled(
          DISABLE_DIRECT_COMPOSITION_SW_VIDEO_OVERLAYS),
      .disable_decode_swap_chain =
          gpu_feature_info.IsWorkaroundEnabled(DISABLE_DECODE_SWAP_CHAIN),
      .enable_bgra8_overlays_with_yuv_overlay_support =
          gpu_feature_info.IsWorkaroundEnabled(
              gpu::ENABLE_BGRA8_OVERLAYS_WITH_YUV_OVERLAY_SUPPORT),
      .force_rgb10a2_overlay_support = gpu_feature_info.IsWorkaroundEnabled(
          gpu::FORCE_RGB10A2_OVERLAY_SUPPORT),
      .check_ycbcr_studio_g22_left_p709_for_nv12_support =
          gpu_feature_info.IsWorkaroundEnabled(
              gpu::CHECK_YCBCR_STUDIO_G22_LEFT_P709_FOR_NV12_SUPPORT),
      .disable_dcomp_texture =
          gpu_feature_info.IsWorkaroundEnabled(gpu::DISABLE_DCOMP_TEXTURE),
  };
  SetDirectCompositionOverlayWorkarounds(workarounds);

  DCHECK(gpu_info);
  CollectHardwareOverlayInfo(&gpu_info->overlay_info);
#elif BUILDFLAG(IS_ANDROID)
  if (gpu_info->gpu.vendor_string.find("Qualcomm") != std::string::npos) {
    gfx::SurfaceControl::EnableQualcommUBWC();
  }
#endif  // BUILDFLAG(IS_WIN)
}

#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_CASTOS)
bool CanAccessDeviceFile(const GPUInfo& gpu_info) {
#if BUILDFLAG(IS_LINUX)
  if (gpu_info.gpu.vendor_id != 0x10de ||  // NVIDIA
      gpu_info.gpu.driver_vendor != "NVIDIA")
    return true;

  base::ScopedBlockingCall scoped_blocking_call(FROM_HERE,
                                                base::BlockingType::WILL_BLOCK);
  if (access("/dev/nvidiactl", R_OK) != 0) {
    DVLOG(1) << "NVIDIA device file /dev/nvidiactl access denied";
    return false;
  }
  return true;
#else
  return true;
#endif  // BUILDFLAG(IS_LINUX)
}
#endif  // !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_CASTOS)

class GpuWatchdogInit {
 public:
  GpuWatchdogInit() = default;
  ~GpuWatchdogInit() {
    if (watchdog_ptr_)
      watchdog_ptr_->OnInitComplete();
  }

  void SetGpuWatchdogPtr(GpuWatchdogThread* ptr) { watchdog_ptr_ = ptr; }

 private:
  raw_ptr<GpuWatchdogThread, DanglingUntriaged> watchdog_ptr_ = nullptr;
};

void PauseGpuWatchdog(GpuWatchdogThread* watchdog_thread) {
  if (watchdog_thread) {
    watchdog_thread->PauseWatchdog();
  }
}
void ResumeGpuWatchdog(GpuWatchdogThread* watchdog_thread) {
  if (watchdog_thread) {
    watchdog_thread->ResumeWatchdog();
  }
}

// TODO(crbug.com/40700374): We currently do not handle
// VK_ERROR_DEVICE_LOST in in-process-gpu.
// Android WebView is allowed for now because it CHECKs on context loss.
void DisableInProcessGpuVulkan(GpuFeatureInfo* gpu_feature_info,
                               GpuPreferences* gpu_preferences) {
  if (gpu_feature_info->status_values[GPU_FEATURE_TYPE_VULKAN] ==
          kGpuFeatureStatusEnabled ||
      gpu_preferences->gr_context_type == GrContextType::kVulkan) {
    LOG(ERROR) << "Vulkan not supported with in process gpu";
    gpu_preferences->use_vulkan = VulkanImplementationName::kNone;
    gpu_feature_info->status_values[GPU_FEATURE_TYPE_VULKAN] =
        kGpuFeatureStatusDisabled;
    gpu_preferences->gr_context_type = GrContextType::kGL;
  }
}

bool ShouldDisableANGLEVulkanUpfront(const GpuPreferences& gpu_preferences) {
  if (gpu_preferences.gr_context_type == GrContextType::kGL) {
    return true;
  }
#if BUILDFLAG(SKIA_USE_DAWN)
  if (gpu_preferences.gr_context_type == GrContextType::kGraphiteDawn &&
      DawnContextProvider::GetDefaultBackendType() ==
          wgpu::BackendType::OpenGLES) {
    return true;
  }
#endif  // BUILDFLAG(SKIA_USE_DAWN)
  return false;
}

#if BUILDFLAG(IS_ANDROID)
// TODO(https://crbug.com/324468229): We currently do not handle Dawn device
// lost with in-process-gpu.
void DisableInProcessGpuGraphite(GpuFeatureInfo& gpu_feature_info,
                                 GpuPreferences& gpu_preferences) {
  if (gpu_feature_info.IsFeatureEnabled(GPU_FEATURE_TYPE_SKIA_GRAPHITE)) {
    DCHECK(gpu_preferences.gr_context_type == GrContextType::kGraphiteDawn ||
           gpu_preferences.gr_context_type == GrContextType::kGraphiteVulkan);
    LOG(ERROR) << "Graphite not supported with in process gpu";
    gpu_feature_info.status_values[GPU_FEATURE_TYPE_SKIA_GRAPHITE] =
        kGpuFeatureStatusDisabled;
    gpu_preferences.gr_context_type = GrContextType::kGL;
  }
}
#endif  // BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(ENABLE_VULKAN)
bool MatchGLInfo(const std::string& field, const std::string& patterns) {
  auto pattern_strings = base::SplitString(patterns, "|", base::TRIM_WHITESPACE,
                                           base::SPLIT_WANT_ALL);
  for (const auto& pattern : pattern_strings) {
    if (base::MatchPattern(field, pattern))
      return true;
  }
  return false;
}
#endif  // BUILDFLAG(ENABLE_VULKAN)

#if BUILDFLAG(IS_WIN)
uint64_t CHROME_LUID_to_uint64_t(const CHROME_LUID& luid) {
  uint64_t id64 = static_cast<uint32_t>(luid.HighPart);
  return (id64 << 32) | (luid.LowPart & 0xFFFFFFFF);
}
#endif  // BUILDFLAG(IS_WIN)

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)
const GPUInfo::GPUDevice* GetDefaultGPU(
    const GPUInfo& gpu_info,
    const GpuFeatureInfo& gpu_feature_info) {
  if (!gpu_feature_info.IsWorkaroundEnabled(FORCE_PHYSICAL_GPU_FOR_TESTING)) {
    // If no preference is set, return the default GPU.
    return &(gpu_info.gpu);
  }

  // Ensure default GPU is not a software renderer.
  if (!gpu_info.gpu.IsSoftwareRenderer()) {
    return &(gpu_info.gpu);
  } else if (auto it =
                 std::ranges::find_if(gpu_info.secondary_gpus,
                                      [](const GPUInfo::GPUDevice& device) {
                                        return !device.IsSoftwareRenderer();
                                      });
             it != gpu_info.secondary_gpus.end()) {
    return &(*it);
  } else {
    LOG(FATAL) << "No non-software renderer device available.";
  }
}

// GPU picking is only effective with ANGLE/Metal backend on Mac and
// on Windows with EGL.
// Returns the default GPU's system_device_id.
void SetupGLDisplayManagerEGL(const GPUInfo& gpu_info,
                              const GpuFeatureInfo& gpu_feature_info) {
  TRACE_EVENT("gpu,startup", "gpu_init::SetupGLDisplayManagerEGL");
  const GPUInfo::GPUDevice* gpu_high_perf =
      gpu_info.GetGpuByPreference(gl::GpuPreference::kHighPerformance);
  const GPUInfo::GPUDevice* gpu_low_power =
      gpu_info.GetGpuByPreference(gl::GpuPreference::kLowPower);
#if BUILDFLAG(IS_WIN)
  // On Windows the default GPU may not be the low power GPU.
  const GPUInfo::GPUDevice* gpu_default =
      GetDefaultGPU(gpu_info, gpu_feature_info);
  uint64_t system_device_id_high_perf =
      gpu_high_perf ? CHROME_LUID_to_uint64_t(gpu_high_perf->luid) : 0;
  uint64_t system_device_id_low_power =
      gpu_low_power ? CHROME_LUID_to_uint64_t(gpu_low_power->luid) : 0;
  uint64_t system_device_id_default =
      CHROME_LUID_to_uint64_t(gpu_default->luid);
#else  // IS_MAC
  const GPUInfo::GPUDevice* gpu_default =
      gpu_low_power ? gpu_low_power : GetDefaultGPU(gpu_info, gpu_feature_info);
  uint64_t system_device_id_high_perf =
      gpu_high_perf ? gpu_high_perf->system_device_id : 0;
  uint64_t system_device_id_low_power =
      gpu_low_power ? gpu_low_power->system_device_id : 0;
  uint64_t system_device_id_default = gpu_default->system_device_id;
#endif  // BUILDFLAG(IS_WIN)

  if (gpu_info.GpuCount() <= 1) {
    gl::SetGpuPreferenceEGL(gl::GpuPreference::kDefault,
                            system_device_id_default);
    return;
  }
  if (gpu_feature_info.IsWorkaroundEnabled(FORCE_LOW_POWER_GPU) &&
      system_device_id_low_power) {
    gl::SetGpuPreferenceEGL(gl::GpuPreference::kDefault,
                            system_device_id_low_power);
    return;
  }
  if (gpu_feature_info.IsWorkaroundEnabled(FORCE_HIGH_PERFORMANCE_GPU) &&
      system_device_id_high_perf) {
    gl::SetGpuPreferenceEGL(gl::GpuPreference::kDefault,
                            system_device_id_high_perf);
    return;
  }

  if (gpu_default == gpu_high_perf) {
    // If the default GPU is already the high performance GPU, then it's better
    // for Chrome to always use this GPU.
    gl::SetGpuPreferenceEGL(gl::GpuPreference::kDefault,
                            system_device_id_high_perf);
    return;
  }

  // Chrome uses the default GPU for internal rendering and the high
  // performance GPU for WebGL/WebGPU contexts that prefer high performance.
  // At this moment, a low power GPU different from the default GPU is not
  // supported.
  gl::SetGpuPreferenceEGL(gl::GpuPreference::kDefault,
                          system_device_id_default);
  if (system_device_id_high_perf) {
    gl::SetGpuPreferenceEGL(gl::GpuPreference::kHighPerformance,
                            system_device_id_high_perf);
  }
  return;
}
#endif  // IS_WIN || IS_MAC

}  // namespace

// static
std::unique_ptr<GpuInit> GpuInit::Create() {
  if (base::FeatureList::IsEnabled(features::kGpuInitOptimization)) {
    return std::make_unique<GpuInit2>();
  }
  return std::make_unique<GpuInitLegacy>();
}

GpuInitLegacy::GpuInitLegacy() = default;

GpuInitLegacy::~GpuInitLegacy() = default;

void GpuInitLegacy::set_sandbox_helper(GpuSandboxHelper* helper) {
  sandbox_helper_ = helper;
}

const GPUInfo& GpuInitLegacy::gpu_info() const {
  return gpu_info_;
}

const GpuFeatureInfo& GpuInitLegacy::gpu_feature_info() const {
  return gpu_feature_info_;
}

const gfx::GpuExtraInfo& GpuInitLegacy::gpu_extra_info() const {
  return gpu_extra_info_;
}

const std::optional<GPUInfo>& GpuInitLegacy::gpu_info_for_hardware_gpu() const {
  return gpu_info_for_hardware_gpu_;
}

const std::optional<GpuFeatureInfo>&
GpuInitLegacy::gpu_feature_info_for_hardware_gpu() const {
  return gpu_feature_info_for_hardware_gpu_;
}

const std::optional<DevicePerfInfo>& GpuInitLegacy::device_perf_info() const {
  return device_perf_info_;
}

const GpuPreferences& GpuInitLegacy::gpu_preferences() const {
  return gpu_preferences_;
}

std::unique_ptr<GpuWatchdogThread> GpuInitLegacy::TakeWatchdogThread() {
  return std::move(watchdog_thread_);
}

#if BUILDFLAG(SKIA_USE_DAWN)
std::unique_ptr<DawnContextProvider> GpuInitLegacy::TakeDawnContextProvider() {
  return std::move(dawn_context_provider_);
}
#endif

scoped_refptr<gl::GLSurface> GpuInitLegacy::TakeDefaultOffscreenSurface() {
  return std::move(default_offscreen_surface_);
}

bool GpuInitLegacy::init_successful() const {
  return init_successful_;
}

VulkanImplementation* GpuInitLegacy::vulkan_implementation() {
#if BUILDFLAG(ENABLE_VULKAN)
  return vulkan_implementation_.get();
#else
  return nullptr;
#endif
}

bool GpuInitLegacy::InitializeAndStartSandbox(
    base::CommandLine* command_line,
    const GpuPreferences& gpu_preferences) {
  TRACE_EVENT("gpu,startup", "gpu::GpuInit::InitializeAndStartSandbox");
#if BUILDFLAG(IS_CHROMEOS)
  LOG(WARNING) << "Starting gpu initialization.";
#endif  //  BUILDFLAG(IS_CHROMEOS)
  gpu_preferences_ = gpu_preferences;

  // Record the number of recent GPU process crashes as a crash key so that it
  // is included in crash reports if this GPU process terminates unexpectedly.
  if (command_line->HasSwitch(switches::kGpuRecentCrashCount)) {
    static crash_reporter::CrashKeyString<16> crash_key("gpu_recent_crash_count");
    crash_key.Set(
        command_line->GetSwitchValueASCII(switches::kGpuRecentCrashCount));
  }
#if BUILDFLAG(IS_ANDROID)
  crash_keys::gpu_uid_in_isolated_range.Set(
      base::IsCurrentProcessUidInIsolatedRange() ? "true" : "false");
#endif  // BUILDFLAG(IS_ANDROID)
  // Blocklist decisions based on basic GPUInfo may not be final. It might
  // need more context based GPUInfo. In such situations, switching to
  // SwiftShader needs to wait until creating a context.
  bool needs_more_info = true;
#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_CASTOS)
  needs_more_info = false;
  CollectBasicGraphicsInfo(command_line, &gpu_info_);

  // Set keys for crash logging based on preliminary gpu info, in case we
  // crash during feature collection.
  SetKeysForCrashLogging(gpu_info_);
#if defined(SUBPIXEL_FONT_RENDERING_DISABLED)
  gpu_info_.subpixel_font_rendering = false;
#else
  gpu_info_.subpixel_font_rendering = true;
#endif  // defined(SUBPIXEL_FONT_RENDERING_DISABLED)

  if (gpu_preferences_.enable_perf_data_collection) {
    // This is only enabled on the info collection GPU process.
    DevicePerfInfo device_perf_info;
    CollectDevicePerfInfo(&device_perf_info, /*in_browser_process=*/false);
    device_perf_info_ = device_perf_info;
  }

  if (!CanAccessDeviceFile(gpu_info_))
    return false;

  // Compute blocklist and driver bug workaround decisions based on basic GPU
  // info.
  gpu_feature_info_ = ComputeGpuFeatureInfo(gpu_info_, gpu_preferences_,
                                            command_line, &needs_more_info);

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)
  SetupGLDisplayManagerEGL(gpu_info_, gpu_feature_info_);
#endif  // IS_WIN || IS_MAC
#endif  // !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_CASTOS)

  GpuDriverBugWorkarounds workarounds(
      gpu_feature_info_.enabled_gpu_driver_bug_workarounds);
  gpu_info_.in_process_gpu = false;

  DCHECK_EQ(gl::GetGLImplementation(), gl::kGLImplementationNone);
  gl_use_swiftshader_ = EnableSwiftShaderIfNeeded(
      command_line, gpu_feature_info_,
      gpu_preferences_.disable_software_rasterizer, needs_more_info);

  bool enable_watchdog = !gpu_preferences_.disable_gpu_watchdog &&
                         !command_line->HasSwitch(switches::kHeadless);

  // Disable the watchdog in debug builds because they tend to only be run by
  // developers who will not appreciate the watchdog killing the GPU process.
#ifndef NDEBUG
  enable_watchdog = false;
#endif

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
  bool gpu_sandbox_start_early = gpu_preferences_.gpu_sandbox_start_early;
#else   // !(BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS))
  // For some reasons MacOSX's VideoToolbox might crash when called after
  // initializing GL, see crbug.com/1047643 and crbug.com/871280. On other
  // operating systems like Windows and Android the pre-sandbox steps have
  // always been executed before initializing GL so keep it this way.
  bool gpu_sandbox_start_early = true;
#endif  // BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)

  // PreSandbox is mainly for resource handling and not related to the GPU
  // driver, it doesn't need the GPU watchdog. The loadLibrary may take long
  // time that killing and restarting the GPU process will not help.
  if (gpu_sandbox_start_early) {
    // The sandbox will be started earlier than usual (i.e. before GL) so
    // execute the pre-sandbox steps now.
    sandbox_helper_->PreSandboxStartup(gpu_preferences, workarounds,
                                       &gpu_info_);
  }

  // watchdog_init will call watchdog OnInitComplete() at the end of this
  // function.
  GpuWatchdogInit watchdog_init;

  // Don't start watchdog immediately, to allow developers to switch to VT2 on
  // startup.
  constexpr bool delayed_watchdog_enable = BUILDFLAG(IS_CHROMEOS);

  // Start the GPU watchdog only after anything that is expected to be time
  // consuming has completed, otherwise the process is liable to be aborted.
  if (enable_watchdog && !delayed_watchdog_enable) {
    TRACE_EVENT("gpu,startup", "Create GpuWatchdog");
    watchdog_thread_ =
        GpuWatchdogThread::Create(gpu_preferences_.watchdog_starts_backgrounded,
                                  gl_use_swiftshader_, "GpuWatchdog");
    watchdog_init.SetGpuWatchdogPtr(watchdog_thread_.get());
  }

  bool attempted_startsandbox = false;
#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
  // On Chrome OS ARM Mali, GPU driver userspace creates threads when
  // initializing a GL context, so start the sandbox early.
  // TODO(zmo): Need to collect OS version before this.
  if (gpu_preferences_.gpu_sandbox_start_early) {
    gpu_info_.sandboxed = sandbox_helper_->EnsureSandboxInitialized(
        watchdog_thread_.get(), &gpu_info_, gpu_preferences_);
    attempted_startsandbox = true;
  }
#endif  // BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(IS_OZONE)
  // Initialize Ozone GPU after the watchdog in case it hangs. The sandbox
  // may also have started at this point.
  ui::OzonePlatform::InitParams params;
  params.single_process = false;
  params.enable_native_gpu_memory_buffers =
      gpu_preferences_.enable_native_gpu_memory_buffers;

#if BUILDFLAG(IS_CHROMEOS)
  params.allow_sync_and_real_buffer_page_flip_testing = true;
#endif  // BUILDFLAG(IS_CHROMEOS)
  ui::OzonePlatform::InitializeForGPU(params);
#endif  // BUILDFLAG(IS_OZONE)

  gl::GLDisplay* gl_display = nullptr;

  // Pause watchdog. LoadLibrary in GLBindings may take long time.
  PauseGpuWatchdog(watchdog_thread_.get());

  if (ShouldDisableANGLEVulkanUpfront(gpu_preferences_)) {
    // ANGLE's Vulkan backend is not thread-safe without share group locks
    // when Skia uses GL. Disable ANGLE/Vulkan before initializing GL.
    // https://crbug.com/577276072
    gl::DisableANGLEVulkan();
  }

  if (!gl::init::InitializeStaticGLBindingsOneOff()) {
    VLOG(1) << "gl::init::InitializeStaticGLBindingsOneOff failed";
    return false;
  }
  if (gl::GetGLImplementation() != gl::kGLImplementationDisabled) {
    gl_display = gl::init::InitializeGLNoExtensionsOneOff(
        /*init_bindings*/ false, gl::GpuPreference::kDefault);
    if (!gl_display) {
      VLOG(1) << "gl::init::InitializeGLNoExtensionsOneOff failed";
      return false;
    }
  }

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
  // The ContentSandboxHelper is currently the only one implementation of
  // GpuSandboxHelper and it has no dependency. Except on Linux where
  // VaapiWrapper checks the GL implementation to determine which display
  // to use. So call PreSandboxStartup after GL initialization. But make
  // sure the watchdog is paused as loadLibrary may take a long time and
  // restarting the GPU process will not help.
  if (!attempted_startsandbox) {
    // The sandbox is not started yet.
    sandbox_helper_->PreSandboxStartup(gpu_preferences, workarounds,
                                       &gpu_info_);
  }
#endif  // BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)

  ResumeGpuWatchdog(watchdog_thread_.get());

  auto impl = gl::GetGLImplementationParts();
  bool gl_disabled = impl == gl::kGLImplementationDisabled;

#if BUILDFLAG(ENABLE_VALIDATING_COMMAND_DECODER)
  bool is_swangle = impl == gl::ANGLEImplementation::kSwiftShader;
  // Compute passthrough decoder status before ComputeGpuFeatureInfo below.
  // Do this after GL is initialized so extensions can be queried.
  // Using SwANGLE forces the passthrough command decoder.
  gpu_preferences_.use_passthrough_cmd_decoder |= is_swangle;
  gpu_info_.passthrough_cmd_decoder =
      gpu_preferences_.use_passthrough_cmd_decoder;
#else
  // Use passthrough command decoder if validating was not compiled.
  gpu_info_.passthrough_cmd_decoder = true;
  gpu_preferences_.use_passthrough_cmd_decoder = true;
#endif  // BUILDFLAG(ENABLE_VALIDATING_COMMAND_DECODER)

#if BUILDFLAG(IS_CHROMEOS)
  // TODO(b/233238923): While passthrough is rolling out on CrOS, it's useful
  // to know whether a bug report is for a session with passthrough enabled.
  // Remove this logging when passthrough is fully launched on CrOS.
  if (gpu_preferences_.use_passthrough_cmd_decoder) {
    LOG(WARNING) << "Using passthrough command decoder. NOTE: This log is "
        << "to help triage feedback reports and does not by itself mean there "
        << "is an issue.";
  }
#endif  // BUILDFLAG(IS_CHROMEOS)

  // We need to collect GL strings (VENDOR, RENDERER) for blocklisting purposes.
  if (!gl_disabled) {
    if (!gl_use_swiftshader_) {
      if (!CollectGraphicsInfo(&gpu_info_)) {
        VLOG(1) << "gpu::CollectGraphicsInfo failed";
        return false;
      }

      SetKeysForCrashLogging(gpu_info_);
      gpu_feature_info_ = ComputeGpuFeatureInfo(gpu_info_, gpu_preferences_,
                                                command_line, nullptr);
      gl_use_swiftshader_ = EnableSwiftShaderIfNeeded(
          command_line, gpu_feature_info_,
          gpu_preferences_.disable_software_rasterizer, false);
      if (gl_use_swiftshader_) {
        SaveHardwareGpuInfoAndGpuFeatureInfo();
        gl::init::ShutdownGL(gl_display, true);
        if (watchdog_thread_.get()) {
          // Recreate watchdog for software rasterizer.
          watchdog_thread_ = nullptr;
          watchdog_init.SetGpuWatchdogPtr(nullptr);
          watchdog_thread_ = GpuWatchdogThread::Create(
              gpu_preferences_.watchdog_starts_backgrounded,
              /*software_rendering=*/true, "GpuWatchdog");
          watchdog_init.SetGpuWatchdogPtr(watchdog_thread_.get());
        }
        gl_display = gl::init::InitializeGLNoExtensionsOneOff(
            /*init_bindings=*/true, gl::GpuPreference::kDefault);
        if (!gl_display) {
          VLOG(1)
              << "gl::init::InitializeGLNoExtensionsOneOff with SwiftShader "
              << "failed";
          return false;
        }
      }
    } else {  // gl_use_swiftshader_ == true
      switch (gpu_preferences_.use_vulkan) {
        case VulkanImplementationName::kNative: {
          // Collect GPU info, so we can use blocklist to disable vulkan if it
          // is needed.
          GPUInfo gpu_info;
          if (!CollectGraphicsInfo(&gpu_info)) {
            VLOG(1) << "gpu::CollectGraphicsInfo failed";
            return false;
          }
          auto gpu_feature_info = ComputeGpuFeatureInfo(
              gpu_info, gpu_preferences_, command_line, nullptr);
          gpu_feature_info_.status_values[GPU_FEATURE_TYPE_VULKAN] =
              gpu_feature_info.status_values[GPU_FEATURE_TYPE_VULKAN];
          break;
        }
        case VulkanImplementationName::kForcedNative:
        case VulkanImplementationName::kSwiftshader:
          gpu_feature_info_.status_values[GPU_FEATURE_TYPE_VULKAN] =
              kGpuFeatureStatusEnabled;
          break;
        case VulkanImplementationName::kNone:
          gpu_feature_info_.status_values[GPU_FEATURE_TYPE_VULKAN] =
              kGpuFeatureStatusDisabled;
          break;
      }
    }
  }

#if BUILDFLAG(IS_OZONE)
  gpu_init_internal::MaybeDisableVulkanCompositing(gpu_feature_info_,
                                                   gpu_preferences_);
#endif  // BUILDFLAG(IS_OZONE)

  // Try to fall back to a valid GrContextType after GpuFeatureInfo is
  // computed. For example, if the gpu_preferences_.gr_context_type is
  // kGraphiteDawn but the GpuFeatureInfo indicates Graphite is blocklisted or
  // the feature is not enabled, we will fall back to the next context type in
  // gpu_preferences_.fallback_gr_context_types
  if (!TryFallbackGrContextTypesIfNeeded(gpu_feature_info_, gpu_preferences_,
                                         gpu_info_, command_line)) {
    VLOG(1) << "All gr_context_type fallbacks exhausted";
    return false;
  }
  if (ShouldRestartWithoutANGLEVulkan()) {
    // ANGLE's Vulkan backend is not thread-safe without share group locks
    // when Skia falls back to GL. Fail initialization so the browser
    // restarts the GPU process in HARDWARE_GL mode without ANGLE/Vulkan.
    // https://crbug.com/577276072
    VLOG(1) << "Exiting GPU process to reinitialize ANGLE without Vulkan";
    return false;
  }
  gpu_preferences_.perform_graphite_precompilation =
      gpu_feature_info_.status_values[GPU_FEATURE_TYPE_SKIA_GRAPHITE] ==
          kGpuFeatureStatusEnabled &&
      features::IsSkiaGraphitePrecompilationEnabled(command_line);

#if BUILDFLAG(IS_WIN)
  {
    if (gpu_preferences_.gr_context_type == GrContextType::kGraphiteDawn &&
        features::SkiaGraphiteDawnBackendValidation()) {
      // Enable ANGLE debug layer for Graphite backend validation, sharing the
      // D3D11 device between ANGLE and Dawn. Requires GL reinit.
      gl::init::ShutdownGL(gl_display, true);
      gl::GLDisplayEGL::EnableANGLEDebugLayer();
      gl_display = gl::init::InitializeGLNoExtensionsOneOff(
          /*init_bindings=*/true, gl::GpuPreference::kDefault);
      if (!gl_display) {
        VLOG(1) << "gl::init::InitializeGLNoExtensionsOneOff failed "
                   "after enabling ANGLE debug layer";
        return false;
      }
    }

    // On Windows, MITIGATION_FORCE_MS_SIGNED_BINS is used which disallows
    // loading any .dll that is not signed by Microsoft. Preload the SwiftShader
    // .dll so it may be accessed later. This is needed for WebGPU to
    // initialize a software fallback adapter. Also do the same for DXC,
    // which WebGPU may use on D3D12 devices.
    // Don't handle errors as failure here is non-fatal. Loading either DLL
    // again at a later point will fail as well.
    PauseGpuWatchdog(watchdog_thread_.get());

    base::FilePath module_path;
    if (base::PathService::Get(base::DIR_MODULE, &module_path)) {
      // Preload vk_swiftshader.dll when SwiftShader may be needed:
      // - IsSwiftShaderAllowed() covers ANGLE/GL flags like
      //   --enable-unsafe-swiftshader and --use-angle=swiftshader.
      // - use_webgpu_adapter covers --use-webgpu-adapter=swiftshader for
      //   WebGPU fallback adapter selection.
      // - DefaultForceFallbackAdapter() covers Graphite/Dawn using
      //   SwiftShader via --skia-graphite-dawn-backend=swiftshader.
      if (features::IsSwiftShaderAllowed(command_line) ||
          gpu_preferences_.use_webgpu_adapter ==
              WebGPUAdapterName::kSwiftShader ||
          DawnContextProvider::DefaultForceFallbackAdapter()) {
        TRACE_EVENT("gpu,startup", "Load vk_swiftshader.dll");
        base::LoadNativeLibrary(module_path.Append(L"vk_swiftshader.dll"),
                                nullptr);
      }

#if defined(DAWN_USE_BUILT_DXC)
      {
        TRACE_EVENT("gpu,startup", "Load dxcompiler.dll");
        base::LoadNativeLibrary(module_path.Append(L"dxcompiler.dll"), nullptr);
      }
#endif

#if BUILDFLAG(ENABLE_ML_INTERNAL)
      if (base::FeatureList::IsEnabled(
              webnn::mojom::features::kWebMachineLearningNeuralNetwork)) {
        // Ensure that optimization_guide_internal.dll is loaded before the
        // sandbox is initialized as this provides a GPU delegate used as a
        // fallback when Windows ML is not available.
        TRACE_EVENT("gpu,startup", "Load optimization_guide_internal.dll");
        base::LoadNativeLibrary(
            module_path.Append(L"optimization_guide_internal.dll"), nullptr);
      }
#endif
    }

    ResumeGpuWatchdog(watchdog_thread_.get());
  }
#endif  // BUILDFLAG(IS_WIN)


#if BUILDFLAG(USE_WEBGPU_ON_VULKAN_VIA_GL_INTEROP)
#if BUILDFLAG(IS_OZONE)
  if (!ui::OzonePlatform::GetInstance()
           ->GetPlatformProperties()
           .webgpu_on_vulkan_via_gl_interop) {
    gpu_feature_info_
        .status_values[GPU_FEATURE_TYPE_WEBGPU_ON_VK_VIA_GL_INTEROP] =
        kGpuFeatureStatusDisabled;
  }
#endif  // BUILDFLAG(IS_OZONE)

  if (gpu_feature_info_
          .status_values[GPU_FEATURE_TYPE_WEBGPU_ON_VK_VIA_GL_INTEROP] ==
      kGpuFeatureStatusEnabled) {
    if (gpu_preferences_.use_vulkan == gpu::VulkanImplementationName::kNone) {
      gpu_preferences_.use_vulkan = gpu::VulkanImplementationName::kNative;
    }
    gpu_preferences_.enable_webgpu_on_vk_via_gl_interop = true;
  }
#endif  // BUILDFLAG(USE_WEBGPU_ON_VULKAN_VIA_GL_INTEROP)

  bool try_vulkan_init =
      gpu_feature_info_.IsFeatureEnabled(GPU_FEATURE_TYPE_VULKAN) ||
      gpu_feature_info_.IsFeatureEnabled(
          GPU_FEATURE_TYPE_WEBGPU_ON_VK_VIA_GL_INTEROP) ||
      (gpu_feature_info_.IsFeatureEnabled(GPU_FEATURE_TYPE_SKIA_GRAPHITE) &&
       gpu_preferences_.gr_context_type == GrContextType::kGraphiteVulkan);

  if (!try_vulkan_init || !InitializeVulkan()) {
    gpu_preferences_.use_vulkan = VulkanImplementationName::kNone;
    gpu_preferences_.enable_webgpu_on_vk_via_gl_interop = false;
    gpu_feature_info_.status_values[GPU_FEATURE_TYPE_VULKAN] =
        kGpuFeatureStatusDisabled;
    gpu_feature_info_
        .status_values[GPU_FEATURE_TYPE_WEBGPU_ON_VK_VIA_GL_INTEROP] =
        kGpuFeatureStatusDisabled;
    if (gpu_preferences_.gr_context_type == GrContextType::kGraphiteVulkan) {
      gpu_feature_info_.status_values[GPU_FEATURE_TYPE_SKIA_GRAPHITE] =
          kGpuFeatureStatusDisabled;
    }
    if (gpu_preferences_.gr_context_type == GrContextType::kVulkan ||
        gpu_preferences_.gr_context_type == GrContextType::kGraphiteVulkan) {
#if BUILDFLAG(IS_FUCHSIA)
      // Fuchsia uses ANGLE for GL which requires Vulkan, so don't fall
      // back to GL if Vulkan init fails.
      LOG(FATAL) << "Vulkan initialization failed";
#else
      gpu_preferences_.gr_context_type = GrContextType::kGL;
#endif  // BUILDFLAG(IS_FUCHSIA)
    }
  } else {
    // TODO(crbug.com/40700374): It would be better to cleanly tear
    // down and recreate the VkDevice on VK_ERROR_DEVICE_LOST. Until that
    // happens, we will exit_on_context_lost to ensure there are no leaks.
    gpu_feature_info_.enabled_gpu_driver_bug_workarounds.push_back(
        EXIT_ON_CONTEXT_LOST);
  }

  // Collect GPU process info
  if (!gl_disabled) {
    if (!CollectGpuExtraInfo(&gpu_extra_info_, gpu_preferences)) {
      VLOG(1) << "gpu::CollectGpuExtraInfo failed";
      return false;
    }
  }

  if (!gl_disabled) {
    if (!gpu_feature_info_.disabled_extensions.empty()) {
      gl::init::SetDisabledExtensionsPlatform(
          gpu_feature_info_.disabled_extensions);
    }
    if (!gl::init::InitializeExtensionSettingsOneOffPlatform(gl_display)) {
      VLOG(1) << "gl::init::InitializeExtensionSettingsOneOffPlatform failed";
      return false;
    }
    default_offscreen_surface_ =
        gl::init::CreateOffscreenGLSurface(gl_display, gfx::Size());
    if (!default_offscreen_surface_) {
      VLOG(1) << "gl::init::CreateOffscreenGLSurface failed";
      return false;
    }
  }

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
  // Driver may create a compatibility profile context when collect graphics
  // information on Linux platform. Try to collect graphics information
  // based on core profile context after disabling platform extensions.
  if (!gl_disabled && !gl_use_swiftshader_) {
    if (!CollectGraphicsInfo(&gpu_info_)) {
      return false;
    }
    SetKeysForCrashLogging(gpu_info_);
    gpu_feature_info_ = ComputeGpuFeatureInfo(gpu_info_, gpu_preferences_,
                                              command_line, nullptr);
    gl_use_swiftshader_ = EnableSwiftShaderIfNeeded(
        command_line, gpu_feature_info_,
        gpu_preferences_.disable_software_rasterizer, false);
    if (gl_use_swiftshader_) {
      VLOG(1) << "Quit GPU process launch to fallback to SwiftShader cleanly "
              << "on Linux";
      return false;
    }
  }
#endif  // BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(IS_OZONE)
  // We need to get supported formats before sandboxing to avoid an known
  // issue which breaks the camera preview. (b/166850715)
  {
    TRACE_EVENT("gpu,startup", "ui::ozone::CanImportNativePixmap");
    auto* surface_factory =
        ui::OzonePlatform::GetInstance()->GetSurfaceFactoryOzone();
    auto* gl_ozone = surface_factory->GetCurrentGLOzone();
    if (gl_ozone) {
      gpu_feature_info_.supports_nv12_gl_native_pixmap =
          gl_ozone->CanImportNativePixmap(viz::MultiPlaneFormat::kNV12);
      gpu_feature_info_.supports_p010_gl_native_pixmap =
          gl_ozone->CanImportNativePixmap(viz::MultiPlaneFormat::kP010);
    }
  }
#endif  // BUILDFLAG(IS_OZONE)

  if (gl_use_swiftshader_) {
    AdjustInfoToSwiftShader();
  }
  if (gl_disabled) {
    // GL is disabled in display compositor mode, typically due to repeated GPU
    // crashes. Disable WebNN to ensure stability in this state.
    gpu_feature_info_.status_values[GPU_FEATURE_TYPE_WEBNN] =
        kGpuFeatureStatusDisabled;
  }

  if (kGpuFeatureStatusEnabled !=
      gpu_feature_info_
          .status_values[GPU_FEATURE_TYPE_ACCELERATED_VIDEO_DECODE]) {
    gpu_preferences_.disable_accelerated_video_decode = true;
  }

  if (kGpuFeatureStatusEnabled !=
      gpu_feature_info_
          .status_values[GPU_FEATURE_TYPE_ACCELERATED_VIDEO_ENCODE]) {
    gpu_preferences_.disable_accelerated_video_encode = true;
  }

  bool recreate_watchdog = false;
  if (!gl_use_swiftshader_ && command_line->HasSwitch(switches::kUseGL)) {
    std::string use_gl = command_line->GetSwitchValueASCII(switches::kUseGL);
    std::string use_angle =
        command_line->GetSwitchValueASCII(switches::kUseANGLE);
    if (use_gl == gl::kGLImplementationANGLEName &&
        (use_angle == gl::kANGLEImplementationSwiftShaderName ||
         use_angle == gl::kANGLEImplementationSwiftShaderForWebGLName)) {
      gl_use_swiftshader_ = true;
      if (watchdog_thread_) {
        recreate_watchdog = true;
      }
    }
  }
#if BUILDFLAG(IS_LINUX) || \
    (BUILDFLAG(IS_CHROMEOS) && !BUILDFLAG(IS_CHROMEOS_DEVICE))
  if (!gl_disabled && !gl_use_swiftshader_ && std::getenv("RUNNING_UNDER_RR")) {
    // https://rr-project.org/ is a Linux-only record-and-replay debugger that
    // is unhappy when things like GPU drivers write directly into the
    // process's address space.  Using swiftshader helps ensure that doesn't
    // happen and keeps Chrome and linux-chromeos usable with rr.
    gl_use_swiftshader_ = true;
    if (watchdog_thread_) {
      recreate_watchdog = true;
    }
  }
#endif  // IS_LINUX || (IS_CHROMEOS && !IS_CHROMEOS_DEVICE)
  gpu_info_.gl_implementation_parts = gl::GetGLImplementationParts();
  bool software_rendering = false;
  if (gl_use_swiftshader_ ||
      gl::IsSoftwareGLImplementation(gl::GetGLImplementationParts())) {
    software_rendering = true;
  } else if (gl_disabled) {
    DCHECK(!recreate_watchdog);
    watchdog_thread_ = nullptr;
    watchdog_init.SetGpuWatchdogPtr(nullptr);
  } else if (enable_watchdog && delayed_watchdog_enable) {
    recreate_watchdog = true;
  }
  if (recreate_watchdog) {
    watchdog_thread_ = nullptr;
    watchdog_init.SetGpuWatchdogPtr(nullptr);
    watchdog_thread_ =
        GpuWatchdogThread::Create(gpu_preferences_.watchdog_starts_backgrounded,
                                  software_rendering, "GpuWatchdog");
    watchdog_init.SetGpuWatchdogPtr(watchdog_thread_.get());
  }

  if (!gpu_info_.sandboxed && !attempted_startsandbox) {
    gpu_info_.sandboxed = sandbox_helper_->EnsureSandboxInitialized(
        watchdog_thread_.get(), &gpu_info_, gpu_preferences_);
  }

  InitializeDawnProcs();

  if (gpu_preferences_.gr_context_type == GrContextType::kGraphiteDawn) {
    if (!InitializeDawn()) {
      auto& graphite_feature =
          gpu_feature_info_.status_values[GPU_FEATURE_TYPE_SKIA_GRAPHITE];
#if BUILDFLAG(IS_ANDROID)
      // On Android it's expected most users don't support Vulkan so dawn
      // initialization will fail. Immediately fallback to Ganesh/GL for those
      // users to avoid regressing startup time.
      if (graphite_feature == kGpuFeatureStatusEnabled) {
        graphite_feature = kGpuFeatureStatusDisabled;
      }
#else
      if (graphite_feature == kGpuFeatureStatusEnabled) {
        return false;
      }
      // SkiaGraphite is disabled by software_rendering_list.json
#endif  // BUILDFLAG(IS_ANDROID)
      gpu_preferences_.gr_context_type = GrContextType::kGL;
    }
  } else if (gpu_preferences_.gr_context_type ==
             GrContextType::kGraphiteVulkan) {
    // Vulkan was already initialized earlier in the function.
    CHECK(gpu_feature_info_.IsFeatureEnabled(GPU_FEATURE_TYPE_SKIA_GRAPHITE));
  }

  if (ShouldRestartWithoutANGLEVulkan()) {
    VLOG(1) << "Exiting GPU process to reinitialize ANGLE without Vulkan";
    return false;
  }

#if BUILDFLAG(IS_WIN)
  {
    Microsoft::WRL::ComPtr<ID3D11Device> d3d11_device;
    Microsoft::WRL::ComPtr<ID3D12CommandQueue> d3d12_command_queue;
    gl::SolidColorPoolFactory solid_color_factory;
    if (dawn_context_provider_) {
      d3d11_device = dawn_context_provider_->GetD3D11Device();
      d3d12_command_queue = dawn_context_provider_->GetD3D12CommandQueue();
#if BUILDFLAG(SKIA_USE_DAWN)
      // When Skia is on Graphite-D3D12, use Dawn (the same `wgpu::Device`
      // and `ID3D12CommandQueue` Skia is using) to fill solid-color
      // overlays.
      if (d3d12_command_queue &&
          base::FeatureList::IsEnabled(features::kDCompOnD3D12)) {
        solid_color_factory = CreateDawnTextureSolidColorPoolFactory(
            dawn_context_provider_->GetDevice(), d3d12_command_queue);
      }
#endif  // BUILDFLAG(SKIA_USE_DAWN)
    } else {
      d3d11_device = gl::QueryD3D11DeviceObjectFromANGLE();
    }
    if (!solid_color_factory) {
      // Use DComp surfaces if Dawn or DComp Textures are not available.
      solid_color_factory =
          gl::CreateDCSurfaceSolidColorPoolFactory(d3d11_device);
    }
    gl::TryInitializeDirectComposition(std::move(d3d11_device),
                                       std::move(d3d12_command_queue),
                                       std::move(solid_color_factory));
  }
#endif  // BUILDFLAG(IS_WIN)

  InitializePlatformOverlaySettings(&gpu_info_, gpu_feature_info_);

  init_successful_ = true;
  SetSkiaBackendType();
#if BUILDFLAG(IS_OZONE)
  ui::OzonePlatform::GetInstance()->AfterSandboxEntry();
  [[maybe_unused]] auto* factory =
      ui::OzonePlatform::GetInstance()->GetSurfaceFactoryOzone();
  bool filter_set = false;
#if BUILDFLAG(ENABLE_VULKAN)
  if (gpu_feature_info_.status_values[GPU_FEATURE_TYPE_VULKAN] ==
          kGpuFeatureStatusEnabled &&
      factory->SupportsDrmModifiersFilter()) {
    CHECK(!filter_set);
    DCHECK(vulkan_implementation_ &&
           vulkan_implementation_->GetVulkanInstance() &&
           vulkan_implementation_->GetVulkanInstance()->vk_instance() !=
               VK_NULL_HANDLE);
    factory->SetDrmModifiersFilter(std::make_unique<DrmModifiersFilterVulkan>(
        vulkan_implementation_.get()));
    filter_set = true;
  }
#endif  // BUILDFLAG(ENABLE_VULKAN)
#if BUILDFLAG(SKIA_USE_DAWN) && BUILDFLAG(IS_CHROMEOS)
  if (dawn_context_provider_ && factory->SupportsDrmModifiersFilter()) {
    CHECK(!filter_set);
    factory->SetDrmModifiersFilter(std::make_unique<DrmModifiersFilterDawn>(
        dawn_context_provider_->GetDevice().GetAdapter()));
    filter_set = true;
  }
#endif  // BUILDFLAG(SKIA_USE_DAWN) && BUILDFLAG(IS_CHROMEOS)
#endif  // BUILDFLAG(IS_OZONE)

  RecordUMA();
  if (!watchdog_thread_) {
    watchdog_init.SetGpuWatchdogPtr(nullptr);
  }

#if !BUILDFLAG(IS_MAC)
  if (gpu_feature_info_.IsWorkaroundEnabled(CHECK_EGL_FENCE_BEFORE_WAIT)) {
    gl::GLFenceEGL::CheckEGLFenceBeforeWait();
  }

  if (gpu_feature_info_.IsWorkaroundEnabled(FLUSH_BEFORE_CREATE_FENCE)) {
    gl::GLFenceEGL::FlushBeforeCreateFence();
  }
#endif  // !BUILDFLAG(IS_MAC)

  return true;
}

void GpuInitLegacy::InitializeInProcess(base::CommandLine* command_line,
                                        const GpuPreferences& gpu_preferences) {
  gpu_preferences_ = gpu_preferences;
  init_successful_ = true;

#if BUILDFLAG(IS_ANDROID)
  DCHECK(!EnableSwiftShaderIfNeeded(
      command_line, gpu_feature_info_,
      gpu_preferences_.disable_software_rasterizer, false));

  gl::GLDisplay* gl_display = InitializeGLThreadSafe(
      command_line, gpu_preferences_, &gpu_info_, &gpu_feature_info_);

  if (!gl_display) {
    LOG(FATAL) << "gpu::InitializeGLThreadSafe() failed.";
  }

  if (command_line->HasSwitch(switches::kWebViewDrawFunctorUsesVulkan)) {
    if (gpu_feature_info_.status_values[GPU_FEATURE_TYPE_SKIA_GRAPHITE] ==
        kGpuFeatureStatusEnabled) {
      gpu_feature_info_.status_values[GPU_FEATURE_TYPE_SKIA_GRAPHITE] =
          kGpuFeatureStatusDisabled;
    }
    gpu_feature_info_.status_values[GPU_FEATURE_TYPE_VULKAN] =
        kGpuFeatureStatusEnabled;
    gpu_preferences_.gr_context_type = GrContextType::kVulkan;
    bool result = InitializeVulkan();
    // There is no fallback for webview.
    CHECK(result);
  } else {
    // Try to fall back to a valid GrContextType after GpuFeatureInfo is
    // computed.
    if (!TryFallbackGrContextTypesIfNeeded(gpu_feature_info_, gpu_preferences_,
                                           gpu_info_, command_line)) {
      LOG(FATAL) << "All gr_context_type fallbacks exhausted";
    }
    DisableInProcessGpuVulkan(&gpu_feature_info_, &gpu_preferences_);
    DisableInProcessGpuGraphite(gpu_feature_info_, gpu_preferences_);
  }

  default_offscreen_surface_ =
      gl::init::CreateOffscreenGLSurface(gl_display, gfx::Size());
#else  // !BUILDFLAG(IS_ANDROID)
#if BUILDFLAG(IS_OZONE)
  ui::OzonePlatform::InitParams params;
  params.single_process = true;

#if BUILDFLAG(IS_CHROMEOS)
  params.allow_sync_and_real_buffer_page_flip_testing = true;
#endif  // BUILDFLAG(IS_CHROMEOS)
  ui::OzonePlatform::InitializeForGPU(params);
#endif  // BUILDFLAG(IS_OZONE)

  bool needs_more_info = true;

#if !BUILDFLAG(IS_CASTOS) && !BUILDFLAG(IS_CAST_ANDROID)
  needs_more_info = false;
  CollectBasicGraphicsInfo(command_line, &gpu_info_);
#if defined(SUBPIXEL_FONT_RENDERING_DISABLED)
  gpu_info_.subpixel_font_rendering = false;
#else
  gpu_info_.subpixel_font_rendering = true;
#endif  // defined(SUBPIXEL_FONT_RENDERING_DISABLED)
  gpu_feature_info_ = ComputeGpuFeatureInfo(gpu_info_, gpu_preferences_,
                                            command_line, &needs_more_info);
#endif  // !BUILDFLAG(IS_CASTOS) && !BUILDFLAG(IS_CAST_ANDROID)

  gl::GLDisplay* gl_display = nullptr;

  gl_use_swiftshader_ = EnableSwiftShaderIfNeeded(
      command_line, gpu_feature_info_,
      gpu_preferences_.disable_software_rasterizer, needs_more_info);
  // Non-Android in-process GPU disables Vulkan and cannot restart on fallback.
  // Disable ANGLE/Vulkan upfront so ANGLE never runs Vulkan alongside Skia/GL.
  // https://crbug.com/577276072
  gl::DisableANGLEVulkan();
  gl_display = gl::init::InitializeGLNoExtensionsOneOff(
      /*init_bindings=*/true,
      /*gpu_preference=*/gl::GpuPreference::kDefault);
  if (!gl_display) {
    VLOG(1) << "gl::init::InitializeGLNoExtensionsOneOff failed";
    return;
  }
  bool gl_disabled = gl::GetGLImplementation() == gl::kGLImplementationDisabled;

#if BUILDFLAG(IS_LINUX) || \
    (BUILDFLAG(IS_CHROMEOS) && !BUILDFLAG(IS_CHROMEOS_DEVICE))
  if (!gl_disabled && !gl_use_swiftshader_ && std::getenv("RUNNING_UNDER_RR")) {
    // https://rr-project.org/ is a Linux-only record-and-replay debugger that
    // is unhappy when things like GPU drivers write directly into the
    // process's address space.  Using swiftshader helps ensure that doesn't
    // happen and keeps Chrome and linux-chromeos usable with rr.
    gl_use_swiftshader_ = true;
  }
#endif  // IS_LINUX || (IS_CHROMEOS && !IS_CHROMEOS_DEVICE)
  gpu_info_.gl_implementation_parts = gl::GetGLImplementationParts();

  if (!gl_disabled && !gl_use_swiftshader_) {
    CollectContextGraphicsInfo(&gpu_info_);
    gpu_feature_info_ = ComputeGpuFeatureInfo(gpu_info_, gpu_preferences_,
                                              command_line, nullptr);
    gl_use_swiftshader_ = EnableSwiftShaderIfNeeded(
        command_line, gpu_feature_info_,
        gpu_preferences_.disable_software_rasterizer, false);
    if (gl_use_swiftshader_) {
      SaveHardwareGpuInfoAndGpuFeatureInfo();
      gl::init::ShutdownGL(gl_display, true);
      gl_display = gl::init::InitializeGLNoExtensionsOneOff(
          /*init_bindings=*/true,
          /*gpu_preference=*/gl::GpuPreference::kDefault);
      if (!gl_display) {
        VLOG(1) << "gl::init::InitializeGLNoExtensionsOneOff failed "
                << "with SwiftShader";
        return;
      }
    }
  }

  if (!gl_disabled) {
    if (!gpu_feature_info_.disabled_extensions.empty()) {
      gl::init::SetDisabledExtensionsPlatform(
          gpu_feature_info_.disabled_extensions);
    }
    if (!gl::init::InitializeExtensionSettingsOneOffPlatform(gl_display)) {
      VLOG(1) << "gl::init::InitializeExtensionSettingsOneOffPlatform failed";
    }
    default_offscreen_surface_ =
        gl::init::CreateOffscreenGLSurface(gl_display, gfx::Size());
    if (!default_offscreen_surface_) {
      VLOG(1) << "gl::init::CreateOffscreenGLSurface failed";
    }
  }

  InitializePlatformOverlaySettings(&gpu_info_, gpu_feature_info_);

  if (!gl_disabled) {
    if (!CollectGpuExtraInfo(&gpu_extra_info_, gpu_preferences)) {
      VLOG(1) << "gpu::CollectGpuExtraInfo failed";
    }
  }

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
  // Driver may create a compatibility profile context when collect graphics
  // information on Linux platform. Try to collect graphics information
  // based on core profile context after disabling platform extensions.
  if (!gl_disabled && !gl_use_swiftshader_) {
    CollectContextGraphicsInfo(&gpu_info_);
    gpu_feature_info_ = ComputeGpuFeatureInfo(gpu_info_, gpu_preferences_,
                                              command_line, nullptr);
    gl_use_swiftshader_ = EnableSwiftShaderIfNeeded(
        command_line, gpu_feature_info_,
        gpu_preferences_.disable_software_rasterizer, false);
    if (gl_use_swiftshader_) {
      SaveHardwareGpuInfoAndGpuFeatureInfo();
      gl::init::ShutdownGL(gl_display, true);
      gl_display = gl::init::InitializeGLNoExtensionsOneOff(
          /*init_bindings=*/true,
          /*gpu_preference=*/gl::GpuPreference::kDefault);
      if (!gl_display) {
        VLOG(1) << "gl::init::InitializeGLNoExtensionsOneOff failed "
                << "with SwiftShader";
        return;
      }
    }
  }
#endif  // BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)

  if (gl_use_swiftshader_) {
    AdjustInfoToSwiftShader();
  }
  if (gl_disabled) {
    // GL is disabled in display compositor mode, typically due to repeated GPU
    // crashes. Disable WebNN to ensure stability in this state.
    gpu_feature_info_.status_values[GPU_FEATURE_TYPE_WEBNN] =
        kGpuFeatureStatusDisabled;
  }

#if BUILDFLAG(IS_OZONE)
  auto* surface_factory =
      ui::OzonePlatform::GetInstance()->GetSurfaceFactoryOzone();
  auto* gl_ozone = surface_factory->GetCurrentGLOzone();
  if (gl_ozone) {
    gpu_feature_info_.supports_nv12_gl_native_pixmap =
        gl_ozone->CanImportNativePixmap(viz::MultiPlaneFormat::kNV12);
    gpu_feature_info_.supports_p010_gl_native_pixmap =
        gl_ozone->CanImportNativePixmap(viz::MultiPlaneFormat::kP010);
  }
#endif  // BUILDFLAG(IS_OZONE)

  // We try to fall back to a valid GrContextType after GpuFeatureInfo is
  // computed.
  if (!TryFallbackGrContextTypesIfNeeded(gpu_feature_info_, gpu_preferences_,
                                         gpu_info_, command_line)) {
    LOG(FATAL) << "All gr_context_type fallbacks exhausted";
  }
  DisableInProcessGpuVulkan(&gpu_feature_info_, &gpu_preferences_);
#endif  // BUILDFLAG(IS_ANDROID)

  InitializeDawnProcs();
#if !BUILDFLAG(IS_ANDROID)
  if (gpu_preferences_.gr_context_type == GrContextType::kGraphiteDawn) {
    if (!InitializeDawn()) {
      if (gpu_feature_info_.status_values[GPU_FEATURE_TYPE_SKIA_GRAPHITE] !=
          kGpuFeatureStatusEnabled) {
        // SkiaGraphite is disabled by software_rendering_list.json
        gpu_preferences_.gr_context_type = GrContextType::kGL;
      } else {
        LOG(FATAL) << "InitializeDawn() failed!";
      }
    }
  }
#endif  // BUILDFLAG(IS_ANDROID)

  SetSkiaBackendType();
  RecordUMA();
}

void GpuInitLegacy::RecordUMA() {
  // Don't record UMA from the GPU info collection process as it's not
  // represenative of a real GPU process launch.
  if (gpu_preferences_.enable_perf_data_collection) {
    return;
  }

#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_CASTOS)
  IntelGpuSeriesType intel_gpu_series_type = GetIntelGpuSeriesType(
      gpu_info_.active_gpu().vendor_id, gpu_info_.active_gpu().device_id);
  UMA_HISTOGRAM_ENUMERATION("GPU.IntelGpuSeriesType", intel_gpu_series_type);
#endif  // !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_CASTOS)

  UMA_HISTOGRAM_ENUMERATION("GPU.GLImplementation", gl::GetGLImplementation());

#if BUILDFLAG(IS_WIN)
  UMA_HISTOGRAM_BOOLEAN("GPU.DirectComposition.Supported",
                        gl::DirectCompositionSupported());
#endif

  UMA_HISTOGRAM_BOOLEAN("GPU.Sandboxed", gpu_info_.sandboxed);
  // Record the Skia backend type on GPU initialization.
  UMA_HISTOGRAM_ENUMERATION("GPU.SkiaBackendType", gpu_info_.skia_backend_type);
}

void GpuInitLegacy::SaveHardwareGpuInfoAndGpuFeatureInfo() {
  gpu_info_for_hardware_gpu_ = gpu_info_;
  gpu_feature_info_for_hardware_gpu_ = gpu_feature_info_;
}

void GpuInitLegacy::AdjustInfoToSwiftShader() {
  gpu_feature_info_ = ComputeGpuFeatureInfoForSoftwareGL();
  CollectContextGraphicsInfo(&gpu_info_);
}

bool GpuInitLegacy::ShouldRestartWithoutANGLEVulkan() const {
  if (gl::GetANGLEImplementation() != gl::ANGLEImplementation::kVulkan) {
    return false;
  }
  if (gpu_preferences_.gr_context_type == GrContextType::kGL) {
    return true;
  }
#if BUILDFLAG(SKIA_USE_DAWN)
  if (gpu_preferences_.gr_context_type == GrContextType::kGraphiteDawn &&
      dawn_context_provider_ &&
      dawn_context_provider_->backend_type() == wgpu::BackendType::OpenGLES) {
    return true;
  }
#endif  // BUILDFLAG(SKIA_USE_DAWN)
  return false;
}

void GpuInitLegacy::SetSkiaBackendType() {
  CHECK(init_successful_);
  CHECK_EQ(gpu_info_.skia_backend_type, SkiaBackendType::kNone);
  auto skia_backend_type = SkiaBackendType::kUnknown;
  switch (gpu_preferences_.gr_context_type) {
    case gpu::GrContextType::kNone:
      skia_backend_type = SkiaBackendType::kNone;
      break;
    case gpu::GrContextType::kGL:
      skia_backend_type = SkiaBackendType::kGaneshGL;
      break;
    case gpu::GrContextType::kVulkan:
      skia_backend_type = SkiaBackendType::kGaneshVulkan;
      break;
    case gpu::GrContextType::kGraphiteDawn: {
#if BUILDFLAG(SKIA_USE_DAWN)
      // The caller must ensure `dawn_context_provider_`'s creation, else the
      // GrContextType must be updated to fallback.
      CHECK(dawn_context_provider_);
      switch (dawn_context_provider_->backend_type()) {
        case wgpu::BackendType::Vulkan:
          skia_backend_type = SkiaBackendType::kGraphiteDawnVulkan;
          break;
        case wgpu::BackendType::D3D11:
          skia_backend_type = SkiaBackendType::kGraphiteDawnD3D11;
          break;
        case wgpu::BackendType::D3D12:
          skia_backend_type = SkiaBackendType::kGraphiteDawnD3D12;
          break;
        case wgpu::BackendType::Metal:
          skia_backend_type = SkiaBackendType::kGraphiteDawnMetal;
          break;
        case wgpu::BackendType::OpenGLES:
          skia_backend_type = SkiaBackendType::kGraphiteDawnOpenGLES;
          break;
        default:
          break;
      }
      break;
#else
      NOTREACHED();
#endif  // BUILDFLAG(SKIA_USE_DAWN)
    }
    case gpu::GrContextType::kGraphiteVulkan:
      skia_backend_type = SkiaBackendType::kGraphiteVulkan;
      break;
  }

  if (skia_backend_type == SkiaBackendType::kGaneshGL ||
      skia_backend_type == SkiaBackendType::kGraphiteDawnOpenGLES) {
    // ANGLE's Vulkan backend is not thread-safe without share group locks
    // when Skia uses GL. https://crbug.com/577276072
    CHECK_NE(gl::GetANGLEImplementation(), gl::ANGLEImplementation::kVulkan);
  }

  gpu_info_.skia_backend_type = skia_backend_type;
  // Record SkiaBackendType as gr-context-type crash key.
  static crash_reporter::CrashKeyString<24> crash_key("gr-context-type");
  crash_key.Set(SkiaBackendTypeToString(skia_backend_type));
}

bool GpuInitLegacy::InitializeDawn() {
#if BUILDFLAG(SKIA_USE_DAWN)
  TRACE_EVENT("gpu,startup", "gpu::GpuInit::InitializeDawn");
  if (gpu_feature_info_.status_values[GPU_FEATURE_TYPE_SKIA_GRAPHITE] !=
          kGpuFeatureStatusEnabled &&
      !gpu::DawnContextProvider::DefaultForceFallbackAdapter()) {
    // Return false, if skia_graphite is blocked in
    // gpu/config/software_rendering_list.json. Unless dawn is using the
    // fallback adaptor (SwiftShader) for testing.
    return false;
  }

#if BUILDFLAG(IS_ANDROID)
  auto validate_adapter_fn = [this](wgpu::BackendType backend_type,
                                    wgpu::Adapter adapter) {
    if (backend_type == wgpu::BackendType::Vulkan) {
      // Check if the GPU and driver version are suitable for using Vulkan
      // based hardware acceleration.
      wgpu::AdapterInfo adapter_info;
      wgpu::AdapterPropertiesVk adapter_properties_vk;
      adapter_info.nextInChain = &adapter_properties_vk;
      adapter.GetInfo(&adapter_info);

      VulkanPhysicalDeviceProperties device_properties;
      device_properties.device_name = adapter_info.device;
      device_properties.vendor_id = adapter_info.vendorID;
      device_properties.device_id = adapter_info.deviceID;
      device_properties.driver_version = adapter_properties_vk.driverVersion;

      if (!CheckVulkanCompatibilities(device_properties, gpu_info_)) {
        return false;
      }

      gpu_info_.hardware_supports_vulkan = true;

      // Limit the use of Vulkan's vendorID and deviceID to Android. This is
      // because other platforms, for example, Linux, collect such information
      // somewhere else and we don't want to overwrite it.
      gpu_info_.gpu.vendor_id = device_properties.vendor_id;
      gpu_info_.gpu.device_id = device_properties.device_id;
    }
    return true;
  };
#else
  auto validate_adapter_fn = DawnContextProvider::DefaultValidateAdapterFn;
#endif  // BUILDFLAG(IS_ANDROID)

  static BASE_FEATURE(kGraphiteDawnReportWorkerTaskProgressToWatchdog,
                      base::FEATURE_ENABLED_BY_DEFAULT);

  gl::ProgressReporter* progress_reporter = nullptr;
  if (base::FeatureList::IsEnabled(
          kGraphiteDawnReportWorkerTaskProgressToWatchdog)) {
    // TODO(crbug.com/439913491): Wire this up for the DrDC thread watchdog.
    progress_reporter = watchdog_thread_.get();
  }

  dawn_context_provider_ =
      DawnContextProvider::Create(gpu_preferences_, gpu_feature_info_,
                                  progress_reporter, validate_adapter_fn);
  if (dawn_context_provider_) {
    return true;
  }
#endif  // BUILDFLAG(SKIA_USE_DAWN)

  LOG(ERROR) << "Failed to create Dawn context provider for Graphite";
  return false;
}

bool GpuInitLegacy::InitializeVulkan() {
#if BUILDFLAG(ENABLE_VULKAN)
  TRACE_EVENT("gpu,startup", "gpu::GpuInit::InitializeVulkan");
  DCHECK(gpu_feature_info_.IsFeatureEnabled(GPU_FEATURE_TYPE_VULKAN) ||
         gpu_feature_info_.IsFeatureEnabled(GPU_FEATURE_TYPE_SKIA_GRAPHITE) ||
         gpu_feature_info_.IsFeatureEnabled(
             GPU_FEATURE_TYPE_WEBGPU_ON_VK_VIA_GL_INTEROP));
  DCHECK_NE(gpu_preferences_.use_vulkan, VulkanImplementationName::kNone);
  bool vulkan_use_swiftshader =
      gpu_preferences_.use_vulkan == VulkanImplementationName::kSwiftshader;
  bool forced_native =
      gpu_preferences_.use_vulkan == VulkanImplementationName::kForcedNative;
  bool use_swiftshader = gl_use_swiftshader_ || vulkan_use_swiftshader;

  if (!use_swiftshader && !forced_native) {
    // This can be used as a finch kill switch in case Vulkan is accidentally
    // enabled on a device that it doesn't work properly with.
    const base::FeatureParam<std::string> disable_by_renderer(
        &features::kVulkan, "disable_by_gl_renderer", "");
    if (MatchGLInfo(gpu_info_.gl_renderer, disable_by_renderer.Get())) {
      return false;
    }
  }

#if BUILDFLAG(IS_OZONE)
  // Vulkan does not support implicit sync.
  if (base::CommandLine::ForCurrentProcess()->HasSwitch(
          switches::kDisableExplicitDmaFences)) {
    LOG(WARNING)
        << "Disabling Vulkan because explicit DMA fences are disabled.";
    return false;
  }
#endif

  vulkan_implementation_ = CreateVulkanImplementation(
      vulkan_use_swiftshader, gpu_preferences_.enable_vulkan_protected_memory);
  if (!vulkan_implementation_ ||
      !vulkan_implementation_->InitializeVulkanInstance(
          !gpu_preferences_.disable_vulkan_surface)) {
    LOG(ERROR) << "Failed to create and initialize Vulkan implementation.";
    vulkan_implementation_ = nullptr;
    CHECK(!gpu_preferences_.disable_vulkan_fallback_to_gl_for_testing);
  }

  // Vulkan info is no longer collected in gpu/config/gpu_info_collector_win.cc
  // Histogram GPU.SupportsVulkan and GPU.VulkanVersion were marked as expired.
  // TODO(magchen): Add back these two histograms here and re-enable them in
  // histograms.xml when we start Vulkan finch on Windows.

  if (!vulkan_implementation_) {
    return false;
  }

  auto& vulkan_info =
      vulkan_implementation_->GetVulkanInstance()->vulkan_info();
  if (vulkan_info.physical_devices.empty()) {
    return false;
  }

  VulkanPhysicalDeviceProperties device_properties =
      MakeVulkanPhysicalDeviceProperties(
          vulkan_info.physical_devices.front().properties);
  if (!use_swiftshader && !forced_native &&
      !CheckVulkanCompatibilities(device_properties, gpu_info_)) {
    vulkan_implementation_.reset();
    return false;
  }

  gpu_info_.hardware_supports_vulkan = true;
  gpu_info_.vulkan_info =
      vulkan_implementation_->GetVulkanInstance()->vulkan_info();
  // Limit the use of Vulkan's vendorID and deviceID to Android.
  // This is because other platforms, for example, Linux, collect such
  // information somewhere else and we don't want to overwrite it.
#if BUILDFLAG(IS_ANDROID)
  gpu_info_.gpu.vendor_id = device_properties.vendor_id;
  gpu_info_.gpu.device_id = device_properties.device_id;
#endif  // BUILDFLAG(IS_ANDROID)

  return true;
#else   // !BUILDFLAG(ENABLE_VULKAN)
  return false;
#endif  // BUILDFLAG(ENABLE_VULKAN)
}

}  // namespace gpu
