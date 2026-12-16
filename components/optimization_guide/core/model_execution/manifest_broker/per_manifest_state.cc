// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/optimization_guide/core/model_execution/manifest_broker/per_manifest_state.h"

#include <utility>

#include "base/functional/callback.h"
#include "components/optimization_guide/core/model_execution/usage_tracker.h"

namespace optimization_guide {

PerManifestState::PerManifestState(
    Manifest manifest,
    UsageTracker& usage_tracker,
    ModelBrokerImpl& broker_impl,
    on_device_model::ServiceClient& service_client,
    OnDeviceModelAccessController& access_controller,
    PerformanceClassifier& performance_classifier,
    base::OnceClosure on_init_complete,
    base::RepeatingClosure on_solutions_updated)
    : usage_tracker_(usage_tracker),
      manifest_(std::move(manifest)),
      solution_states_(manifest_.GetRecipes()),
      asset_priorities_(manifest_, *usage_tracker_),
      solution_factory_(manifest_,
                        solution_states_,
                        broker_impl,
                        *usage_tracker_,
                        service_client,
                        access_controller,
                        performance_classifier,
                        std::move(on_init_complete),
                        std::move(on_solutions_updated)) {}

PerManifestState::~PerManifestState() = default;

void PerManifestState::UpdatePriorities() {
  asset_priorities_ = AssetPriorities(manifest_, *usage_tracker_);
}

}  // namespace optimization_guide
