// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_OPTIMIZATION_GUIDE_CORE_MODEL_EXECUTION_PERFORMANCE_CLASS_H_
#define COMPONENTS_OPTIMIZATION_GUIDE_CORE_MODEL_EXECUTION_PERFORMANCE_CLASS_H_

#include <string_view>

#include "base/callback_list.h"
#include "base/component_export.h"
#include "base/feature_list.h"
#include "base/time/time.h"
#include "components/optimization_guide/proto/on_device_base_model_metadata.pb.h"
#include "components/optimization_guide/public/mojom/model_broker_debug.mojom-forward.h"
#include "components/prefs/pref_service.h"
#include "services/on_device_model/public/cpp/service_client.h"
#include "services/on_device_model/public/mojom/on_device_model.mojom-shared.h"

namespace optimization_guide {

// Whether the on-device service is launched after a delay on startup to log
// metrics.
BASE_DECLARE_FEATURE(kLogOnDeviceMetricsOnStartup);

// Whether performance class should be fetched each startup or just after a
// version update.
BASE_DECLARE_FEATURE(kOnDeviceModelFetchPerformanceClassEveryStartup);

// Returns the delay before logging on-device metrics on startup.
base::TimeDelta GetOnDeviceStartupMetricDelay();

// Performance class of this device.
//
// These values are persisted to logs and prefs. Entries should not be
// renumbered and numeric values should never be reused.
// LINT.IfChange(OnDeviceModelPerformanceClass)
enum class OnDeviceModelPerformanceClass : int {
  kUnknown = 0,

  // See on_device_model::mojom::PerformanceClass for explanation of these.
  kError = 1,
  kVeryLow = 2,
  kLow = 3,
  kMedium = 4,
  kHigh = 5,
  kVeryHigh = 6,

  // WARNING!: If you add a new performance class, please be aware of
  // `IsPerformanceClassCompatibleWithOnDeviceModel`.

  // The service crashed, so a valid value was not returned.
  kServiceCrash = 7,

  // GPU was blocklisted.
  kGpuBlocked = 8,

  // Native library failed to load.
  kFailedToLoadLibrary = 9,

  // GPU was blocked because the adapter is a software/CPU adapter.
  kGpuBlockedCpuAdapter = 10,

  // Unable to configure or query the WebGPU adapter.
  kGpuConfigError = 11,

  // This must be kept in sync with
  // OnDeviceModelPerformanceClass in optimization/enums.xml.

  // Insert new values before this line.
  kMaxValue = kGpuConfigError,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/optimization/enums.xml:OnDeviceModelPerformanceClass)

// Startup classification cache state recorded when `PerformanceClassifier` is
// constructed.
//
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(OnDeviceModelPerformanceClassStartupState)
enum class OnDeviceModelPerformanceClassStartupState {
  // Cached classification from the current browser version was reused.
  kCachedReused = 0,
  // No cached classification existed in Local State prefs (fresh profile).
  kNoCachedClassification = 1,
  // Cached classification existed, but the browser version changed.
  kVersionChanged = 2,
  // Re-evaluation was forced by
  // kOnDeviceModelFetchPerformanceClassEveryStartup.
  kForceFetchEveryStartup = 3,
  // Classification was overridden via command-line switch or Chrome for
  // Testing.
  kOverridden = 4,

  // This must be kept in sync with
  // OnDeviceModelPerformanceClassStartupState in optimization/enums.xml.
  kMaxValue = kOverridden,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/optimization/enums.xml:OnDeviceModelPerformanceClassStartupState)

// Convert from mojo enum.
OnDeviceModelPerformanceClass ConvertToOnDeviceModelPerformanceClass(
    on_device_model::mojom::PerformanceClass performance_class);

// Stores the performance class in the preferences file.
void UpdatePerformanceClassPref(
    PrefService* local_state,
    OnDeviceModelPerformanceClass performance_class);

// Stores the current browser version in the preferences file to record that
// performance classification has completed for this version.
void UpdatePerformanceClassVersionPref(PrefService* local_state);

// Stores the device VRAM in the preferences file.
void UpdateVramPref(PrefService* local_state, uint64_t vram_mb);

// Stores the device info in the preferences file.
void UpdateDeviceInfoPrefs(
    PrefService* local_state,
    const on_device_model::mojom::DeviceInfo& device_info);

// Loads the performance class from the preferences file.
OnDeviceModelPerformanceClass PerformanceClassFromPref(
    const PrefService& local_state);

// Check if the performance class is in the allowlist.
bool IsPerformanceClassCompatible(
    std::string perf_classes_string,
    OnDeviceModelPerformanceClass performance_class);

// Get the name of the synthetic trial group for this performance class.
std::string_view SyntheticTrialGroupForPerformanceClass(
    OnDeviceModelPerformanceClass performance_class);

// Get the name of the synthetic trial group for this performance hint.
std::string_view SyntheticTrialGroupForPerformanceHint(
    proto::OnDeviceModelPerformanceHint performance_hint);

std::ostream& operator<<(std::ostream& out,
                         OnDeviceModelPerformanceClass performance_class);

// Computes performance class at most once, and allows observation of it's
// availability.
class PerformanceClassifier final {
 public:
  PerformanceClassifier(
      PrefService* local_state,
      base::SafeRef<on_device_model::ServiceClient> service_client);
  ~PerformanceClassifier();

  base::SafeRef<PerformanceClassifier> GetSafeRef() {
    return weak_ptr_factory_.GetSafeRef();
  }

  base::WeakPtr<PerformanceClassifier> GetWeakPtr() {
    return weak_ptr_factory_.GetWeakPtr();
  }

  // Ensures the performance class will be up to date and available when
  // `complete` runs.
  void EnsurePerformanceClassAvailable(base::OnceClosure complete);

  // Registers a callback to be called once performance class is available,
  // but does not trigger the computation. Returns true if it was already
  // available.
  bool ListenForPerformanceClassAvailable(base::OnceClosure available);

  // Schedules a call to EnsurePerformanceClassAvailable after a delay.
  void ScheduleEvaluation();

  // Whether the performance class has been determined yet.
  bool IsPerformanceClassAvailable() const {
    return performance_class_state_ == PerformanceClassState::kComplete;
  }

  // The below methods all require PerformanceClassAvailable and may give a
  // stale value otherwise.

  // Returns the latest performance class.
  OnDeviceModelPerformanceClass GetPerformanceClass() const;
  // Returns true if this device can run any foundational model.
  bool IsDeviceCapable() const;
  // Returns true if this device can run any GPU foundational model.
  bool IsDeviceGPUCapable() const;
  // Returns true if this is determined to be a low tier device.
  bool IsLowTierDevice() const;
  // Returns true if the device supports image input.
  bool SupportsImageInput() const;
  // Returns true if the device supports audio input.
  bool SupportsAudioInput() const;
  // Returns a list of performance hints this device supports in priority order,
  // with highest priority first.
  std::vector<proto::OnDeviceModelPerformanceHint> GetPossibleHints() const;

  on_device_model::Capabilities GetPossibleOnDeviceCapabilities() const;

  std::vector<mojom::BrokerPropertyInfoPtr> GetBrokerProperties() const;

  // Returns the device VRAM in MB saved in local state.
  uint64_t GetDeviceVramMb() const;

  // Called when performance class has finished evaluating.
  // Public for testing.
  void OnDeviceAndPerformanceInfo(
      on_device_model::mojom::DevicePerformanceInfoPtr perf_info,
      on_device_model::mojom::DeviceInfoPtr device_info);

 private:
  void OnServiceDisconnected(on_device_model::ServiceDisconnectReason reason);

  raw_ptr<PrefService> local_state_;

  base::SafeRef<on_device_model::ServiceClient> service_client_;

  // Active only while computing performance class.
  base::CallbackListSubscription service_disconnect_subscription_;

  enum class PerformanceClassState {
    kNotStarted,
    kComputing,
    kComplete,
  };
  PerformanceClassState performance_class_state_ =
      PerformanceClassState::kNotStarted;

  // Callbacks waiting for performance class to finish computing.
  base::OnceClosureList performance_class_callbacks_;

  // Used to get `weak_ptr_` to self.
  base::WeakPtrFactory<PerformanceClassifier> weak_ptr_factory_{this};
};

}  // namespace optimization_guide

#endif  // COMPONENTS_OPTIMIZATION_GUIDE_CORE_MODEL_EXECUTION_PERFORMANCE_CLASS_H_
