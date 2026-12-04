// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/agents/agent_service.h"

#include <algorithm>
#include <utility>

namespace agents {

AgentService::AgentService() = default;

AgentService::~AgentService() = default;

void AgentService::SetAgents(std::vector<Agent> agents) {
  agents_ = std::move(agents);
}

const Agent* AgentService::GetAgent(
    const extensions::ExtensionId& extension_id) const {
  auto it = std::ranges::find(agents_, extension_id, &Agent::extension_id);
  return it != agents_.end() ? &*it : nullptr;
}

}  // namespace agents
