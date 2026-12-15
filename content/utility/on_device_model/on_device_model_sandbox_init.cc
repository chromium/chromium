// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/utility/on_device_model/on_device_model_sandbox_init.h"

#include "base/base_paths.h"
#include "base/files/file_path.h"
#include "base/logging.h"
#include "base/native_library.h"
#include "base/path_service.h"
#include "build/build_config.h"
#include "build/chromecast_buildflags.h"
#include "services/on_device_model/ml_internal_buildflags.h"

#if BUILDFLAG(ENABLE_ML_INTERNAL)
#include "services/on_device_model/ml/chrome_ml.h"      // nogncheck
#include "services/on_device_model/ml/gpu_blocklist.h"  // nogncheck
#endif

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
#include <dlfcn.h>
#include <errno.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>

#include "base/environment.h"
#include "base/files/file_enumerator.h"
#include "base/strings/stringprintf.h"
#include "content/common/gpu_pre_sandbox_hook_linux.h"
#include "gpu/config/gpu_info_collector.h"  // nogncheck
#include "sandbox/policy/features.h"
#include "sandbox/policy/linux/sandbox_linux.h"
#endif

#if !BUILDFLAG(IS_FUCHSIA) && \
    !(BUILDFLAG(IS_LINUX) && BUILDFLAG(ENABLE_CAST_RECEIVER))
#include "base/feature_list.h"
#include "third_party/dawn/include/dawn/dawn_proc.h"          // nogncheck
#include "third_party/dawn/include/dawn/native/DawnNative.h"  // nogncheck
#include "third_party/dawn/include/dawn/webgpu_cpp.h"         // nogncheck
#endif

namespace on_device_model {

namespace {

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
constexpr uint32_t kVendorIdAMD = 0x1002;
constexpr uint32_t kVendorIdIntel = 0x8086;
constexpr uint32_t kVendorIdNVIDIA = 0x10DE;
constexpr uint32_t kVendorIdVirtIO = 0x1AF4;

void UpdateSandboxOptionsForGpu(
    const gpu::GPUInfo::GPUDevice& device,
    sandbox::policy::SandboxLinux::Options& options) {
  switch (device.vendor_id) {
    case kVendorIdAMD:
      options.use_amd_specific_policies = true;
      break;
    case kVendorIdIntel:
      options.use_intel_specific_policies = true;
      break;
    case kVendorIdNVIDIA:
      options.use_nvidia_specific_policies = true;
      break;
    case kVendorIdVirtIO:
      options.use_virtio_specific_policies = true;
      break;
    default:
      break;
  }
}

// Permissions needed by Vulkan drivers after the sandbox is engaged, not
// granted by content::FilePermissionsForGpu() on non-ChromeOS Linux:
// - DRM render nodes, opened read-write by vkCreateDevice() (e.g. Mesa ANV
//   anv_CreateDevice()).
// - The render nodes' sysfs directories, read by libdrm to identify devices.
// - amdgpu.ids, read by libdrm_amdgpu to name AMD GPUs.
// - The /dev/dri directory, listed with opendir() by libdrm's
//   drmGetDeviceFromDevId(), which Mesa RADV radv_CreateDevice() calls since
//   Mesa 26.2 to reopen the render node. Before that, drmGetDeviceFromDevId()
//   calls readlink() on /sys/dev/char/<major>:<minor>/device/subsystem, which
//   needs COMMAND_READLINK (see PreSandboxHook()).
void AddVulkanDriverPermissions(
    std::vector<sandbox::syscall_broker::BrokerFilePermission>& permissions) {
  permissions.push_back(
      sandbox::syscall_broker::BrokerFilePermission::ReadOnly("/dev/dri"));
  base::FileEnumerator enumerator(base::FilePath("/dev/dri/"),
                                  /*recursive=*/false,
                                  base::FileEnumerator::FILES, "renderD*");
  for (base::FilePath path = enumerator.Next(); !path.empty();
       path = enumerator.Next()) {
    permissions.push_back(
        sandbox::syscall_broker::BrokerFilePermission::ReadWrite(path.value()));
    struct stat st;
    if (stat(path.value().c_str(), &st) == 0) {
      permissions.push_back(
          sandbox::syscall_broker::BrokerFilePermission::ReadOnlyRecursive(
              base::StringPrintf("/sys/dev/char/%u:%u/", major(st.st_rdev),
                                 minor(st.st_rdev))));
    }
  }
  permissions.push_back(sandbox::syscall_broker::BrokerFilePermission::ReadOnly(
      "/usr/share/libdrm/amdgpu.ids"));
}
#endif

#if !BUILDFLAG(IS_FUCHSIA) && \
    !(BUILDFLAG(IS_LINUX) && BUILDFLAG(ENABLE_CAST_RECEIVER))
// If this feature is enabled, a WebGPU device is created for each valid
// adapter. This makes sure any relevant drivers or other libs are loaded before
// enabling the sandbox.
BASE_FEATURE(kOnDeviceModelWarmDrivers,
#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_WIN)
             base::FEATURE_ENABLED_BY_DEFAULT
#else
             base::FEATURE_DISABLED_BY_DEFAULT
#endif
);
#endif

bool ShouldWarmDrivers() {
#if BUILDFLAG(IS_FUCHSIA) || \
    (BUILDFLAG(IS_LINUX) && BUILDFLAG(ENABLE_CAST_RECEIVER))
  return false;
#else
  bool is_gpu_not_blocklisted = true;
#if BUILDFLAG(ENABLE_ML_INTERNAL)
  ml::DeviceInfo device_info =
      ml::QueryDeviceInfo(*ml::ChromeML::Get(), /*log_histogram=*/false);
  is_gpu_not_blocklisted =
      device_info.gpu_blocked_reason == ml::GpuBlockedReason::kNotBlocked;
#endif
  return base::FeatureList::IsEnabled(kOnDeviceModelWarmDrivers) &&
         is_gpu_not_blocklisted;
#endif
}

bool g_pre_sandbox_init_called = false;

}  // namespace

bool PreSandboxInit() {
  g_pre_sandbox_init_called = true;

#if BUILDFLAG(ENABLE_ML_INTERNAL)
  // Ensure the library is loaded before the sandbox is initialized.
  if (!ml::ChromeML::Get()) {
    LOG(ERROR) << "Unable to load ChromeML.";
    return false;
  }
#endif

#if defined(DAWN_USE_BUILT_DXC) && BUILDFLAG(IS_WIN)
  base::FilePath module_path;
  if (base::PathService::Get(base::DIR_MODULE, &module_path)) {
    // Preload DXC requirements if enabled.
    base::LoadNativeLibrary(module_path.Append(L"dxil.dll"), nullptr);
    base::LoadNativeLibrary(module_path.Append(L"dxcompiler.dll"), nullptr);
  }
#endif

  if (ShouldWarmDrivers()) {
    // Warm any relevant drivers before attempting to bring up the sandbox. For
    // good measure we initialize a device instance for any adapter with an
    // appropriate backend on top of any integrated or discrete GPU.
#if !BUILDFLAG(IS_FUCHSIA) && \
    !(BUILDFLAG(IS_LINUX) && BUILDFLAG(ENABLE_CAST_RECEIVER))
    dawnProcSetProcs(&dawn::native::GetProcs());
    auto instance = std::make_unique<dawn::native::Instance>();
    const wgpu::RequestAdapterOptions adapter_options{
#if BUILDFLAG(IS_WIN)
        .backendType = wgpu::BackendType::D3D12,
#elif BUILDFLAG(IS_APPLE)
        .backendType = wgpu::BackendType::Metal,
#else
        .backendType = wgpu::BackendType::Vulkan,
#endif
    };
    std::vector<dawn::native::Adapter> adapters =
        instance->EnumerateAdapters(&adapter_options);
    for (auto& nativeAdapter : adapters) {
      wgpu::Adapter adapter = wgpu::Adapter(nativeAdapter.Get());
      wgpu::AdapterInfo info;
      adapter.GetInfo(&info);
      if (info.adapterType == wgpu::AdapterType::IntegratedGPU ||
          info.adapterType == wgpu::AdapterType::DiscreteGPU) {
        const wgpu::DeviceDescriptor descriptor;
        wgpu::Device device{nativeAdapter.CreateDevice(&descriptor)};
        if (device) {
          device.Destroy();
        }
      }
    }
#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
    // Pin the Vulkan loader selected by Dawn. Must run while `instance` is in
    // scope: it holds the loader via VulkanInstance::mVulkanLib, dlopen()ed
    // with RTLD_NOW and dlclose()d on destruction
    // (third_party/dawn/src/dawn/common/DynamicLib.cpp). RTLD_NOLOAD finds it
    // by SONAME without loading anything; RTLD_NODELETE keeps it loaded after
    // `instance` is destroyed, so later dlopen("libvulkan.so.1") calls (e.g.
    // content::LoadLibrariesForGpu()) reuse it instead of loading another copy.
    dlopen("libvulkan.so.1", RTLD_NOW | RTLD_NOLOAD | RTLD_NODELETE);
#endif
#endif
  }
  return true;
}

bool WasPreSandboxInitCalled() {
  return g_pre_sandbox_init_called;
}

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
void AddSandboxLinuxOptions(sandbox::policy::SandboxLinux::Options& options) {
  // Make sure any necessary vendor-specific options are set.
  gpu::GPUInfo info;
  gpu::CollectBasicGraphicsInfo(&info);
  UpdateSandboxOptionsForGpu(info.gpu, options);
  for (const auto& gpu : info.secondary_gpus) {
    UpdateSandboxOptionsForGpu(gpu, options);
  }

  // PreSandboxInit() loads GPU drivers which can open directories and leave
  // background worker threads running. Skip checking for open directories which
  // is only needed for the chroot layer.
  options.check_for_open_directories = false;

  if (base::FeatureList::IsEnabled(
          sandbox::policy::features::
              kOnDeviceModelExecutionMultiThreadedSandbox)) {
    // Allow threads during sandbox init. Seccomp-BPF will be applied via TSYNC.
    options.allow_threads_during_sandbox_init = true;
  }
}

bool PreSandboxHook(bool run_pre_sandbox_init,
                    sandbox::policy::SandboxLinux::Options options) {
  std::vector<sandbox::syscall_broker::BrokerFilePermission> file_permissions =
      content::FilePermissionsForGpu(options);
  file_permissions.push_back(
      sandbox::syscall_broker::BrokerFilePermission::ReadOnly(
          "/sys/devices/system/cpu/online"));
  AddVulkanDriverPermissions(file_permissions);

  // libdrm's drmGetDeviceFromDevId(), called by Mesa RADV's vkCreateDevice()
  // since Mesa 26.2, resolves the render node's sysfs subsystem link with
  // readlink(). The broker only allows readlink() on paths in
  // `file_permissions` that are readable, such as the render nodes' sysfs
  // directories added by AddVulkanDriverPermissions().
  sandbox::syscall_broker::BrokerCommandSet command_set =
      content::CommandSetForGPU(options);
  command_set.set(sandbox::syscall_broker::COMMAND_READLINK);
  sandbox::policy::SandboxLinux::GetInstance()->StartBrokerProcess(
      command_set, file_permissions, options);

  // Disable Mesa's on-disk shader cache before driver init: the sandbox blocks
  // flock() and ~/.cache access. Setting MESA_SHADER_CACHE_DISABLE (Mesa >=
  // 22.1) suppresses the deprecation warning for MESA_GLSL_CACHE_DISABLE.
  base::Environment env;
  env.SetVar("MESA_SHADER_CACHE_DISABLE", "true");
  env.SetVar("MESA_GLSL_CACHE_DISABLE", "true");

  if (run_pre_sandbox_init) {
    // Now that the broker process has been forked from a single-threaded
    // process, warm drivers and load internal libraries. Any threads spawned
    // here will be synchronized and covered when StartSeccompBPF() applies the
    // Seccomp-BPF filter via TSYNC immediately following this hook.
    //
    // Must run before content::LoadLibrariesForGpu(), whose
    // dlopen("libvulkan.so.1") would otherwise load a loader other than Dawn's
    // (e.g. the system one in non-component builds). Dawn would then load
    // "<module_dir>/libvulkan.so.1" as a second copy.
    if (!PreSandboxInit()) {
      return false;
    }
  }

  if (!content::LoadLibrariesForGpu(options)) {
    return false;
  }

  errno = 0;
  return true;
}
#endif

bool Shutdown() {
  return true;
}

}  // namespace on_device_model
