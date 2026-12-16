// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_OPTIMIZATION_GUIDE_CORE_MODEL_EXECUTION_MANIFEST_BROKER_SOLUTION_STATES_H_
#define COMPONENTS_OPTIMIZATION_GUIDE_CORE_MODEL_EXECUTION_MANIFEST_BROKER_SOLUTION_STATES_H_

#include <string>

#include "base/containers/flat_map.h"
#include "components/optimization_guide/core/model_execution/model_broker_impl.h"
#include "components/optimization_guide/proto/manifest.pb.h"

namespace optimization_guide {

// Runtime config-loading and active-consumer state for a single SolutionRecipe.
struct SolutionState {
  SolutionState();
  ~SolutionState();
  SolutionState(const SolutionState& other) = delete;
  SolutionState& operator=(const SolutionState& other) = delete;
  SolutionState(SolutionState&& other);
  SolutionState& operator=(SolutionState&& other);

  enum Status {
    kNotLoaded,
    kLoading,
    kFailed,
    kReady,
  };
  Status status = kNotLoaded;
  proto::SolutionConfig config;
  // Fresh ID minted by `ModelBrokerImpl` on each config load so reloads
  // issue a distinct solution identity.
  ModelBrokerImpl::Solution::Id id;
  // Number of living `Solution` instances backed by this recipe (current or
  // draining).
  int active_count = 0;
};

// Runtime states keyed by `SolutionRecipeId` for solutions in a manifest.
struct SolutionStates {
  explicit SolutionStates(const proto::Recipes& recipes);
  ~SolutionStates();
  SolutionStates(const SolutionStates& other) = delete;
  SolutionStates& operator=(const SolutionStates& other) = delete;
  SolutionStates(SolutionStates&& other);
  SolutionStates& operator=(SolutionStates&& other);

  bool IsConfigReady(const std::string& solution_id) const;
  bool IsInUse(const std::string& solution_id) const;

  base::flat_map<std::string, SolutionState> states;
};

}  // namespace optimization_guide

#endif  // COMPONENTS_OPTIMIZATION_GUIDE_CORE_MODEL_EXECUTION_MANIFEST_BROKER_SOLUTION_STATES_H_
