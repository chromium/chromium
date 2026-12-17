// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/optimization_guide/model_execution/on_device_model_metrics_provider.h"

#include "base/check.h"
#include "services/on_device_model/public/cpp/buildflags.h"

#if BUILDFLAG(USE_ON_DEVICE_MODEL_SERVICE)
#include "base/check_deref.h"
#include "base/metrics/histogram_functions.h"
#include "components/optimization_guide/core/model_execution/manifest_broker/asset_ledger.h"
#include "components/optimization_guide/core/model_execution/on_device_prefs.h"
#include "components/prefs/pref_service.h"
#endif

namespace optimization_guide {

#if BUILDFLAG(USE_ON_DEVICE_MODEL_SERVICE)
namespace {

using model_execution::prefs::
    GenAILocalFoundationalModelEnterprisePolicySettings;
using model_execution::prefs::
    GetGenAILocalFoundationalModelEnterprisePolicySettings;
using model_execution::prefs::localstate::kOnDeviceAiUserSettingsEnabled;

OnDeviceModelMetricsProvider::UserSettingState ComputeUserSettingState(
    const PrefService& local_state) {
  // Check the enterprise policy pref directly rather than
  // ManifestMonitor::IsAllowedByPolicy(), which also gates on
  // features::IsOnDeviceExecutionEnabled() and would conflate the feature kill
  // switch or 32-bit Windows exclusion with enterprise policy.
  if (GetGenAILocalFoundationalModelEnterprisePolicySettings(&local_state) !=
      GenAILocalFoundationalModelEnterprisePolicySettings::kAllowed) {
    return OnDeviceModelMetricsProvider::UserSettingState::kDisabledByPolicy;
  }

  const PrefService::Preference* pref =
      local_state.FindPreference(kOnDeviceAiUserSettingsEnabled);
  CHECK(pref);
  const bool enabled = local_state.GetBoolean(kOnDeviceAiUserSettingsEnabled);
  if (pref->IsDefaultValue()) {
    return enabled ? OnDeviceModelMetricsProvider::UserSettingState::
                         kEnabledByDefault
                   : OnDeviceModelMetricsProvider::UserSettingState::
                         kDisabledByDefault;
  }
  return enabled
             ? OnDeviceModelMetricsProvider::UserSettingState::kEnabledByUser
             : OnDeviceModelMetricsProvider::UserSettingState::kDisabledByUser;
}

}  // namespace
#endif  // BUILDFLAG(USE_ON_DEVICE_MODEL_SERVICE)

#if BUILDFLAG(USE_ON_DEVICE_MODEL_SERVICE)
OnDeviceModelMetricsProvider::OnDeviceModelMetricsProvider(
    const PrefService* local_state)
    : local_state_(CHECK_DEREF(local_state)) {}
#else
OnDeviceModelMetricsProvider::OnDeviceModelMetricsProvider(
    const PrefService* local_state) {
  CHECK(local_state);
}
#endif

OnDeviceModelMetricsProvider::~OnDeviceModelMetricsProvider() = default;

void OnDeviceModelMetricsProvider::ProvideCurrentSessionData(
    metrics::ChromeUserMetricsExtension* uma_proto) {
#if BUILDFLAG(USE_ON_DEVICE_MODEL_SERVICE)
  const UserSettingState state = ComputeUserSettingState(*local_state_);
  base::UmaHistogramEnumeration(
      "OptimizationGuide.OnDeviceModel.UserSettingState", state);

  // Also slice by clients that currently or previously installed a model so
  // unexposed desktop clients do not dilute experiment arm comparisons.
  if (AssetLedger::HasEverInstalledModel(*local_state_)) {
    base::UmaHistogramEnumeration(
        "OptimizationGuide.OnDeviceModel.UserSettingState.EverInstalled",
        state);
  }
#endif  // BUILDFLAG(USE_ON_DEVICE_MODEL_SERVICE)
}

}  // namespace optimization_guide
