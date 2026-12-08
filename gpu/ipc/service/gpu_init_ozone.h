// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef GPU_IPC_SERVICE_GPU_INIT_OZONE_H_
#define GPU_IPC_SERVICE_GPU_INIT_OZONE_H_

#include "base/memory/stack_allocated.h"
#include "gpu/ipc/service/gpu_ipc_service_export.h"
#include "gpu/vulkan/buildflags.h"
#include "skia/buildflags.h"

namespace gpu {

class DawnContextProvider;
struct GpuFeatureInfo;
struct GpuPreferences;
class VulkanImplementation;

namespace gpu_init_internal {

void InitializePlatformForGpu(bool enable_native_gpu_memory_buffers,
                              bool single_process);

GPU_IPC_SERVICE_EXPORT void MaybeDisableVulkanCompositing(
    GpuFeatureInfo& gpu_feature_info,
    GpuPreferences& gpu_preferences);

GPU_IPC_SERVICE_EXPORT void MaybeDisableWebGPUOnVulkanViaGLInterop(
    GpuFeatureInfo& gpu_feature_info);

void QueryNativePixmapSupport(GpuFeatureInfo& gpu_feature_info);

struct SetDrmModifiersFilterParams {
  STACK_ALLOCATED();

 public:
#if BUILDFLAG(ENABLE_VULKAN)
  VulkanImplementation* vulkan_implementation = nullptr;
#endif  // BUILDFLAG(ENABLE_VULKAN)

#if BUILDFLAG(SKIA_USE_DAWN)
  DawnContextProvider* dawn_context_provider = nullptr;
#endif  // BUILDFLAG(SKIA_USE_DAWN)
};

void AfterSandboxEntryAndSetDrmModifiersFilter(
    const GpuFeatureInfo& gpu_feature_info,
    const SetDrmModifiersFilterParams& params);

}  // namespace gpu_init_internal

}  // namespace gpu

#endif  // GPU_IPC_SERVICE_GPU_INIT_OZONE_H_
