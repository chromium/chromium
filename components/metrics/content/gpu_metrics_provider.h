// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_METRICS_CONTENT_GPU_METRICS_PROVIDER_H_
#define COMPONENTS_METRICS_CONTENT_GPU_METRICS_PROVIDER_H_

#include <memory>

#include "components/metrics/cached_metrics_provider.h"

class PrefService;

namespace content {
class GpuDataManager;
}

namespace gpu {
struct GPUInfo;
}

namespace metrics {

class PersistentSystemProfile;
class SystemProfileProto;

// GPUMetricsProvider provides GPU-related metrics.
class GPUMetricsProvider : public CachedMetricsProvider {
 public:
  // When supplied, `persistent_system_profile` and `local_state` must outlive
  // this provider. They receive GPU info that was unavailable when UMA saved
  // its initial startup system profile.
  explicit GPUMetricsProvider(
      PersistentSystemProfile* persistent_system_profile = nullptr,
      PrefService* local_state = nullptr);

  GPUMetricsProvider(const GPUMetricsProvider&) = delete;
  GPUMetricsProvider& operator=(const GPUMetricsProvider&) = delete;

  ~GPUMetricsProvider() override;

  // MetricsProvider:
  void OnRecordingEnabled() override;
  void OnRecordingDisabled() override;
  void ProvideCurrentSessionData(
      ChromeUserMetricsExtension* uma_proto) override;

 protected:
  // CachedMetricsProvider:
  void ProvideSystemProfileMetricsFromCache(
      const SystemProfileProto& cached_system_profile,
      SystemProfileProto* system_profile_proto) override;
  void ProvideSystemProfileMetricsNormal(
      SystemProfileProto* system_profile_proto) override;

  // Virtual for testing.
  virtual gpu::GPUInfo GetGPUInfo() const;
  virtual content::GpuDataManager* GetGpuDataManager() const;

 private:
  class GpuInfoPersistence;

  std::unique_ptr<GpuInfoPersistence> gpu_info_persistence_;
};

}  // namespace metrics

#endif  // COMPONENTS_METRICS_CONTENT_GPU_METRICS_PROVIDER_H_
