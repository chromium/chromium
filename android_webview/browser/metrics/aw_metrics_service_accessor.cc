// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "android_webview/browser/metrics/aw_metrics_service_accessor.h"

#include <optional>
#include <vector>

#include "android_webview/browser/metrics/aw_metrics_service_client.h"
#include "android_webview/common/aw_features.h"
#include "base/containers/flat_set.h"
#include "base/feature_list.h"
#include "base/no_destructor.h"
#include "base/synchronization/lock.h"
#include "base/thread_annotations.h"
#include "base/trace_event/trace_event.h"
#include "base/types/pass_key.h"
#include "components/variations/synthetic_trial_registry.h"
#include "components/variations/synthetic_trials.h"
#include "content/public/browser/browser_thread.h"

namespace android_webview {
namespace {

// Note: Prefetch experiment IDs (`RegisterPrefetchExternalExperiment`) track
// their own active ID and explicitly skip unregistering any ID in
// `pre_startup_experiments` so Prefetch never clobbers pre-startup API trials
// even if IDs ever collided.
struct ExperimentState {
  // Synchronizes access with ClearAllExternalExperimentsForTesting().
  base::Lock lock;
  std::optional<int> prefetch_experiment GUARDED_BY(lock);
  base::flat_set<int> pre_startup_experiments GUARDED_BY(lock);
};

ExperimentState& GetExperimentState() {
  static base::NoDestructor<ExperimentState> state;
  return *state;
}

}  // namespace

// static
void AwMetricsServiceAccessor::RegisterPrefetchExternalExperiment(
    std::optional<int> experiment_id) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  TRACE_EVENT0("android_webview",
               "AwMetricsServiceAccessor::RegisterPrefetchExternalExperiment");

  metrics::MetricsService* service =
      AwMetricsServiceClient::GetInstance()->GetMetricsService();
  if (!service) {
    return;
  }

  std::optional<int> previous_id_to_unregister;
  std::optional<int> new_id_to_register;
  ExperimentState& state = GetExperimentState();
  {
    base::AutoLock lock(state.lock);
    std::optional<int> effective_id =
        (experiment_id.has_value() &&
         state.pre_startup_experiments.contains(*experiment_id))
            ? std::nullopt
            : experiment_id;
    if (state.prefetch_experiment == effective_id) {
      return;
    }
    if (state.prefetch_experiment.has_value() &&
        !state.pre_startup_experiments.contains(*state.prefetch_experiment)) {
      previous_id_to_unregister = state.prefetch_experiment;
    }
    state.prefetch_experiment = effective_id;
    new_id_to_register = effective_id;
  }

  base::PassKey<AwMetricsServiceAccessor> pass_key;
  variations::SyntheticTrialRegistry* registry =
      service->GetSyntheticTrialRegistry();
  if (previous_id_to_unregister.has_value()) {
    registry->UnregisterExternalExperiments(pass_key,
                                            {*previous_id_to_unregister});
  }
  if (new_id_to_register.has_value()) {
    registry->RegisterExternalExperiments(
        pass_key, {*new_id_to_register},
        variations::SyntheticTrialRegistry::kDoNotOverrideExistingIds,
        variations::SyntheticTrialAnnotationMode::kNextLog);
  }
}

// static
void AwMetricsServiceAccessor::RegisterPreStartupExternalExperiments(
    const std::vector<int>& experiment_ids) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  if (!base::FeatureList::IsEnabled(features::kWebViewSyntheticTrialsApi) ||
      !features::kWebViewSyntheticTrialsApiApplyAtStartup.Get()) {
    return;
  }

  TRACE_EVENT0(
      "android_webview",
      "AwMetricsServiceAccessor::RegisterPreStartupExternalExperiments");

  if (experiment_ids.empty()) {
    return;
  }

  metrics::MetricsService* service =
      AwMetricsServiceClient::GetInstance()->GetMetricsService();
  if (!service) {
    return;
  }

  {
    ExperimentState& state = GetExperimentState();
    base::AutoLock lock(state.lock);
    state.pre_startup_experiments.insert(experiment_ids.begin(),
                                         experiment_ids.end());
  }

  service->GetSyntheticTrialRegistry()->RegisterExternalExperiments(
      base::PassKey<AwMetricsServiceAccessor>(), experiment_ids,
      variations::SyntheticTrialRegistry::kDoNotOverrideExistingIds,
      variations::SyntheticTrialAnnotationMode::kCurrentLog);
}

// static
void AwMetricsServiceAccessor::ClearAllExternalExperimentsForTesting() {
  ExperimentState& state = GetExperimentState();
  base::AutoLock lock(state.lock);
  state.prefetch_experiment.reset();
  state.pre_startup_experiments.clear();
}

}  // namespace android_webview
