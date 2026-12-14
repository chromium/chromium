// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef SERVICES_ON_DEVICE_MODEL_ML_GPU_BLOCKLIST_H_
#define SERVICES_ON_DEVICE_MODEL_ML_GPU_BLOCKLIST_H_

#include <cstdint>
#include <string>

#include "base/component_export.h"
#include "base/feature_list.h"
#include "build/blink_buildflags.h"
#include "services/on_device_model/ml/chrome_ml.h"
#include "services/on_device_model/public/mojom/on_device_model.mojom-shared.h"

#if BUILDFLAG(USE_BLINK)
namespace gpu {
struct GPUInfo;
}  // namespace gpu
#endif

namespace ml {

using GpuBlockedReason = on_device_model::mojom::GpuBlockedReason;

struct DeviceInfo {
  GpuBlockedReason gpu_blocked_reason = GpuBlockedReason::kGpuConfigError;
  int32_t vendor_id = 0;
  int32_t device_id = 0;
  std::string driver_version;
  bool supports_fp16 = false;
};

COMPONENT_EXPORT(ON_DEVICE_MODEL_ML)
BASE_DECLARE_FEATURE(kOnDeviceModelAllowGpuForTesting);

// Logs the GPU blocklist check result to UMA.
COMPONENT_EXPORT(ON_DEVICE_MODEL_ML)
void LogGpuBlocked(GpuBlockedReason reason);

// Returns GPU device info. If `log_histogram` is true a histogram
// will be logged with the result of the check.
COMPONENT_EXPORT(ON_DEVICE_MODEL_ML)
DeviceInfo QueryDeviceInfo(const ChromeML& api, bool log_histogram);

#if BUILDFLAG(USE_BLINK)
// Evaluates the GPU blocklist using `gpu_info` for the initial `gpu::GPUInfo`
// check before calling `api.QueryGPUAdapter()`, without reading/writing the
// cache or logging histograms.
COMPONENT_EXPORT(ON_DEVICE_MODEL_ML)
DeviceInfo QueryDeviceInfoWithGpuInfo(const ChromeML& api,
                                      const gpu::GPUInfo& gpu_info);
#endif

}  // namespace ml

#endif  // SERVICES_ON_DEVICE_MODEL_ML_GPU_BLOCKLIST_H_
