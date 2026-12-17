// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_OPTIMIZATION_GUIDE_MODEL_EXECUTION_ON_DEVICE_MODEL_METRICS_PROVIDER_H_
#define CHROME_BROWSER_OPTIMIZATION_GUIDE_MODEL_EXECUTION_ON_DEVICE_MODEL_METRICS_PROVIDER_H_

#include "components/metrics/metrics_provider.h"
#include "services/on_device_model/public/cpp/buildflags.h"

#if BUILDFLAG(USE_ON_DEVICE_MODEL_SERVICE)
#include "base/memory/raw_ref.h"
#endif

class PrefService;

namespace metrics {
class ChromeUserMetricsExtension;
}  // namespace metrics

namespace optimization_guide {

// Records steady-state on-device AI user setting state on every current-session
// UMA log upload on builds with USE_ON_DEVICE_MODEL_SERVICE (and is a no-op
// otherwise). Emitting via MetricsProvider instead of once at browser startup
// captures long-running desktop sessions across short experiment ramp steps,
// avoids startup races with asynchronous cloud-policy initialization, and
// avoids duplicate emissions if OptimizationGuideGlobalState is re-created.
class OnDeviceModelMetricsProvider : public metrics::MetricsProvider {
 public:
  // These values are persisted to logs. Entries should not be renumbered and
  // numeric values should never be reused.
  //
  // Separates default-off from explicit user-disabled (5 states rather than 3)
  // because OptimizationGuideGlobalFeature sets kOnDeviceAiUserSettingsEnabled
  // to default-off on pre-Stable channels and unbranded builds without an
  // installed model.
  //
  // LINT.IfChange(OnDeviceAiUserSettingState)
  enum class UserSettingState {
    kDisabledByPolicy = 0,
    kEnabledByDefault = 1,
    kEnabledByUser = 2,
    kDisabledByDefault = 3,
    kDisabledByUser = 4,
    kMaxValue = kDisabledByUser,
  };
  // LINT.ThenChange(//tools/metrics/histograms/metadata/optimization/enums.xml:OnDeviceAiUserSettingState)

  // `local_state` must be non-null and outlive this provider.
  explicit OnDeviceModelMetricsProvider(const PrefService* local_state);
  ~OnDeviceModelMetricsProvider() override;

  OnDeviceModelMetricsProvider(const OnDeviceModelMetricsProvider&) = delete;
  OnDeviceModelMetricsProvider& operator=(const OnDeviceModelMetricsProvider&) =
      delete;

  // metrics::MetricsProvider:
  void ProvideCurrentSessionData(
      metrics::ChromeUserMetricsExtension* uma_proto) override;

#if BUILDFLAG(USE_ON_DEVICE_MODEL_SERVICE)
 private:
  const raw_ref<const PrefService> local_state_;
#endif
};

}  // namespace optimization_guide

#endif  // CHROME_BROWSER_OPTIMIZATION_GUIDE_MODEL_EXECUTION_ON_DEVICE_MODEL_METRICS_PROVIDER_H_
