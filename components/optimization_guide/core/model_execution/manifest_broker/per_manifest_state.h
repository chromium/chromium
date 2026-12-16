// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_OPTIMIZATION_GUIDE_CORE_MODEL_EXECUTION_MANIFEST_BROKER_PER_MANIFEST_STATE_H_
#define COMPONENTS_OPTIMIZATION_GUIDE_CORE_MODEL_EXECUTION_MANIFEST_BROKER_PER_MANIFEST_STATE_H_

#include "base/functional/callback_forward.h"
#include "base/memory/raw_ref.h"
#include "components/optimization_guide/core/model_execution/manifest_broker/asset_priorities.h"
#include "components/optimization_guide/core/model_execution/manifest_broker/manifest.h"
#include "components/optimization_guide/core/model_execution/manifest_broker/manifest_solution_factory.h"
#include "components/optimization_guide/core/model_execution/manifest_broker/solution_states.h"

namespace on_device_model {
class ServiceClient;
}  // namespace on_device_model

namespace optimization_guide {

class ModelBrokerImpl;
class OnDeviceModelAccessController;
class PerformanceClassifier;
class UsageTracker;

// Owns all runtime state scoped to a single selected `Manifest`.
//
// Children are ordered by initialization and lifetime dependencies so
// downstream objects (`solution_factory_`, `asset_priorities_`,
// `solution_states_`) are torn down before the state they reference.
class PerManifestState {
 public:
  PerManifestState(Manifest manifest,
                   UsageTracker& usage_tracker,
                   ModelBrokerImpl& broker_impl,
                   on_device_model::ServiceClient& service_client,
                   OnDeviceModelAccessController& access_controller,
                   PerformanceClassifier& performance_classifier,
                   base::OnceClosure on_init_complete,
                   base::RepeatingClosure on_solutions_updated);
  ~PerManifestState();

  PerManifestState(const PerManifestState&) = delete;
  PerManifestState& operator=(const PerManifestState&) = delete;

  const Manifest& manifest() const { return manifest_; }
  const SolutionStates& solution_states() const { return solution_states_; }
  const AssetPriorities& asset_priorities() const { return asset_priorities_; }
  ManifestSolutionFactory& solution_factory() { return solution_factory_; }
  const ManifestSolutionFactory& solution_factory() const {
    return solution_factory_;
  }

  // Recomputes `asset_priorities_` from `manifest_` and `usage_tracker_`.
  void UpdatePriorities();

 private:
  const raw_ref<UsageTracker> usage_tracker_;
  const Manifest manifest_;
  SolutionStates solution_states_;
  AssetPriorities asset_priorities_;
  ManifestSolutionFactory solution_factory_;
};

}  // namespace optimization_guide

#endif  // COMPONENTS_OPTIMIZATION_GUIDE_CORE_MODEL_EXECUTION_MANIFEST_BROKER_PER_MANIFEST_STATE_H_
