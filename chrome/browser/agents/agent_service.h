// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_AGENTS_AGENT_SERVICE_H_
#define CHROME_BROWSER_AGENTS_AGENT_SERVICE_H_

#include <vector>

#include "chrome/browser/agents/agent.h"
#include "components/keyed_service/core/keyed_service.h"
#include "extensions/common/extension_id.h"

namespace agents {

// Profile-scoped service that owns the list of agents.
class AgentService : public KeyedService {
 public:
  AgentService();
  AgentService(const AgentService&) = delete;
  AgentService& operator=(const AgentService&) = delete;
  ~AgentService() override;

  const std::vector<Agent>& agents() const { return agents_; }
  void SetAgents(std::vector<Agent> agents);

  // Returns the agent backed by `extension_id`, or nullptr if there is none.
  // The returned pointer is invalidated by SetAgents().
  const Agent* GetAgent(const extensions::ExtensionId& extension_id) const;

 private:
  std::vector<Agent> agents_;
};

}  // namespace agents

#endif  // CHROME_BROWSER_AGENTS_AGENT_SERVICE_H_
