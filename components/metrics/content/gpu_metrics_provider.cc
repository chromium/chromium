// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/metrics/content/gpu_metrics_provider.h"

#include <utility>

#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/histogram_macros.h"
#include "base/scoped_observation.h"
#include "base/sequence_checker.h"
#include "build/build_config.h"
#include "components/metrics/environment_recorder.h"
#include "components/metrics/persistent_system_profile.h"
#include "content/public/browser/browser_task_traits.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/gpu_data_manager.h"
#include "content/public/browser/gpu_data_manager_observer.h"
#include "gpu/config/gpu_info.h"
#include "third_party/metrics_proto/system_profile.pb.h"

namespace metrics {

namespace {

void PopulateGraphics(const gpu::GPUInfo& gpu_info,
                      SystemProfileProto::Hardware::Graphics& graphics) {
  const gpu::GPUInfo::GPUDevice& active_gpu = gpu_info.active_gpu();
  graphics.set_vendor_id(active_gpu.vendor_id);
  graphics.set_device_id(active_gpu.device_id);
  graphics.set_driver_version(active_gpu.driver_version);
  graphics.set_gl_vendor(gpu_info.gl_vendor);
  graphics.set_gl_renderer(gpu_info.gl_renderer);
}

}  // namespace

class GPUMetricsProvider::GpuInfoPersistence
    : public content::GpuDataManagerObserver {
 public:
  GpuInfoPersistence(PersistentSystemProfile* persistent_profile,
                     PrefService* local_state)
      : persistent_profile_(persistent_profile), local_state_(local_state) {}

  void StartObserving(content::GpuDataManager* manager) {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    // Register before MetricsService::EnableRecording() takes its initial GPU
    // snapshot so an asynchronous GPU update cannot slip in between.
    if (!observation_.IsObserving()) {
      observation_.Observe(manager);
    }
  }

  void StopObserving() {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    observation_.Reset();
    weak_factory_.InvalidateWeakPtrs();
  }

 private:
  void OnGpuInfoUpdate() override {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    const gpu::GPUInfo gpu_info = observation_.GetSource()->GetGPUInfo();
    if (!gpu_info.IsInitialized()) {
      return;
    }

    SystemProfileProto::Hardware::Graphics graphics;
    PopulateGraphics(gpu_info, graphics);
    if (!HasInitializedGpuInfo(graphics)) {
      return;
    }
    if (persistent_profile_) {
      persistent_profile_->RecordGpuInfo(graphics);
    }
    if (local_state_) {
      // Defer the Local State profile rewrite until after startup to avoid
      // decoding and re-encoding the profile on the UI thread during startup.
      // Independent recovery logs can use the allocator update even if the
      // browser exits before this task runs.
      content::GetUIThreadTaskRunner({base::TaskPriority::BEST_EFFORT})
          ->PostTask(
              FROM_HERE,
              base::BindOnce(&GpuInfoPersistence::UpdateLocalState,
                             weak_factory_.GetWeakPtr(), std::move(graphics)));
    }
    observation_.Reset();
  }

  void UpdateLocalState(SystemProfileProto::Hardware::Graphics graphics) {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    EnvironmentRecorder(local_state_).RecordGpuInfoToPrefsIfNeeded(graphics);
  }

  const raw_ptr<PersistentSystemProfile> persistent_profile_;
  const raw_ptr<PrefService> local_state_;
  base::ScopedObservation<content::GpuDataManager,
                          content::GpuDataManagerObserver>
      observation_{this};
  SEQUENCE_CHECKER(sequence_checker_);
  base::WeakPtrFactory<GpuInfoPersistence> weak_factory_{this};
};

GPUMetricsProvider::GPUMetricsProvider(
    PersistentSystemProfile* persistent_system_profile,
    PrefService* local_state) {
  if (persistent_system_profile || local_state) {
    gpu_info_persistence_ = std::make_unique<GpuInfoPersistence>(
        persistent_system_profile, local_state);
  }
}

GPUMetricsProvider::~GPUMetricsProvider() = default;

void GPUMetricsProvider::OnRecordingEnabled() {
  if (gpu_info_persistence_) {
    gpu_info_persistence_->StartObserving(GetGpuDataManager());
  }
}

void GPUMetricsProvider::OnRecordingDisabled() {
  if (gpu_info_persistence_) {
    gpu_info_persistence_->StopObserving();
  }
}

void GPUMetricsProvider::ProvideSystemProfileMetricsFromCache(
    const SystemProfileProto& cached_system_profile,
    SystemProfileProto* system_profile_proto) {
  if (cached_system_profile.hardware().has_gpu()) {
    *system_profile_proto->mutable_hardware()->mutable_gpu() =
        cached_system_profile.hardware().gpu();
  }
}

void GPUMetricsProvider::ProvideSystemProfileMetricsNormal(
    SystemProfileProto* system_profile_proto) {
  const gpu::GPUInfo& gpu_info = GetGPUInfo();
  if (!gpu_info.IsInitialized()) {
    return;
  }

  SystemProfileProto::Hardware::Graphics* gpu =
      system_profile_proto->mutable_hardware()->mutable_gpu();
  PopulateGraphics(gpu_info, *gpu);
  if (gpu_info_persistence_ && HasInitializedGpuInfo(*gpu)) {
    // A full profile is being recorded with initialized GPU info.
    gpu_info_persistence_->StopObserving();
  }
}

void GPUMetricsProvider::ProvideCurrentSessionData(
    ChromeUserMetricsExtension* uma_proto) {
#if BUILDFLAG(IS_ANDROID)
  const gpu::GPUInfo& gpu_info = GetGPUInfo();

  // It's intentional that GPU.HardwareSupportsVulkan isn't logged for the
  // previous session. The value is unlikely to change between sessions but
  // previous session data is recorded before GPU service is launched and
  // current session value is known.
  if (gpu_info.IsInitialized()) {
    UMA_HISTOGRAM_BOOLEAN("GPU.HardwareSupportsVulkan",
                          gpu_info.hardware_supports_vulkan);
  }
#endif
}

gpu::GPUInfo GPUMetricsProvider::GetGPUInfo() const {
  return GetGpuDataManager()->GetGPUInfo();
}

content::GpuDataManager* GPUMetricsProvider::GetGpuDataManager() const {
  return content::GpuDataManager::GetInstance();
}

}  // namespace metrics
