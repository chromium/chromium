// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_AGENTS_AGENT_SERVICE_H_
#define CHROME_BROWSER_AGENTS_AGENT_SERVICE_H_

#include "components/keyed_service/core/keyed_service.h"

namespace agents {

// Profile-scoped service for agents. Currently an empty shell.
class AgentService : public KeyedService {
 public:
  AgentService();
  AgentService(const AgentService&) = delete;
  AgentService& operator=(const AgentService&) = delete;
  ~AgentService() override;
};

}  // namespace agents

#endif  // CHROME_BROWSER_AGENTS_AGENT_SERVICE_H_
