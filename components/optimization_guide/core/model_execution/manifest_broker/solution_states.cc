// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/optimization_guide/core/model_execution/manifest_broker/solution_states.h"

#include <utility>
#include <vector>

namespace optimization_guide {

SolutionState::SolutionState() = default;
SolutionState::~SolutionState() = default;
SolutionState::SolutionState(SolutionState&& other) = default;
SolutionState& SolutionState::operator=(SolutionState&& other) = default;

SolutionStates::SolutionStates(const proto::Recipes& recipes) {
  std::vector<std::pair<std::string, SolutionState>> entries;
  entries.reserve(recipes.solutions().size());
  for (const auto& [name, recipe] : recipes.solutions()) {
    entries.emplace_back(name, SolutionState());
  }
  states = base::flat_map<std::string, SolutionState>(std::move(entries));
}

SolutionStates::~SolutionStates() = default;
SolutionStates::SolutionStates(SolutionStates&& other) = default;
SolutionStates& SolutionStates::operator=(SolutionStates&& other) = default;

bool SolutionStates::IsConfigReady(const std::string& solution_id) const {
  auto it = states.find(solution_id);
  return it != states.end() && it->second.status == SolutionState::kReady;
}

bool SolutionStates::IsInUse(const std::string& solution_id) const {
  auto it = states.find(solution_id);
  return it != states.end() && it->second.active_count > 0;
}

}  // namespace optimization_guide
