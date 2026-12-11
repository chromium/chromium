// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "android_webview/browser/metrics/aw_metrics_service_accessor.h"

#include <optional>

#include "android_webview/browser/metrics/aw_metrics_service_client.h"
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

struct ExperimentState {
  // Synchronizes access with ClearAllExternalExperimentsForTesting().
  base::Lock lock;
  std::optional<int> prefetch_experiment GUARDED_BY(lock);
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

  std::optional<int> previous_id;
  ExperimentState& state = GetExperimentState();
  {
    base::AutoLock lock(state.lock);
    if (state.prefetch_experiment == experiment_id) {
      return;
    }
    previous_id = state.prefetch_experiment;
    state.prefetch_experiment = experiment_id;
  }

  base::PassKey<AwMetricsServiceAccessor> pass_key;
  variations::SyntheticTrialRegistry* registry =
      service->GetSyntheticTrialRegistry();
  if (previous_id.has_value()) {
    registry->UnregisterExternalExperiments(pass_key, {*previous_id});
  }
  if (experiment_id.has_value()) {
    registry->RegisterExternalExperiments(
        pass_key, {*experiment_id},
        variations::SyntheticTrialRegistry::kDoNotOverrideExistingIds,
        variations::SyntheticTrialAnnotationMode::kNextLog);
  }
}

// static
void AwMetricsServiceAccessor::ClearAllExternalExperimentsForTesting() {
  ExperimentState& state = GetExperimentState();
  base::AutoLock lock(state.lock);
  state.prefetch_experiment.reset();
}

}  // namespace android_webview
