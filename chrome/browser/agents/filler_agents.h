// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_AGENTS_FILLER_AGENTS_H_
#define CHROME_BROWSER_AGENTS_FILLER_AGENTS_H_

#include <vector>

#include "chrome/browser/agents/agent.h"

namespace agents {

// TODO(andreaorru): Temporary. Returns hard-coded filler agents so that agents
// UI can be developed before agents are backed by installed extensions. Remove
// once AgentService is populated from extensions.
std::vector<Agent> CreateFillerAgents();

}  // namespace agents

#endif  // CHROME_BROWSER_AGENTS_FILLER_AGENTS_H_
