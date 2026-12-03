// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/agents/agent_service.h"

#include <utility>

namespace agents {

AgentService::AgentService() = default;

AgentService::~AgentService() = default;

void AgentService::SetAgents(std::vector<Agent> agents) {
  agents_ = std::move(agents);
}

}  // namespace agents
