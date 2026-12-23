// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_MODULES_AI_INSPECTOR_BUILT_IN_AI_AGENT_H_
#define THIRD_PARTY_BLINK_RENDERER_MODULES_AI_INSPECTOR_BUILT_IN_AI_AGENT_H_

#include "third_party/blink/renderer/core/inspector/inspector_base_agent.h"
#include "third_party/blink/renderer/core/inspector/protocol/built_in_ai.h"
#include "third_party/blink/renderer/core/inspector/protocol/protocol.h"
#include "third_party/blink/renderer/modules/modules_export.h"

namespace blink {

// Implements the experimental `BuiltInAI` Chrome DevTools Protocol domain for
// page and worker targets.
class MODULES_EXPORT InspectorBuiltInAIAgent final
    : public InspectorBaseAgent<protocol::BuiltInAI::Metainfo> {
 public:
  InspectorBuiltInAIAgent();
  InspectorBuiltInAIAgent(const InspectorBuiltInAIAgent&) = delete;
  InspectorBuiltInAIAgent& operator=(const InspectorBuiltInAIAgent&) = delete;
  ~InspectorBuiltInAIAgent() override;

  // protocol::BuiltInAI::Backend:
  protocol::Response enable() override;
  protocol::Response disable() override;

 private:
  InspectorAgentState::Boolean enabled_;
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_MODULES_AI_INSPECTOR_BUILT_IN_AI_AGENT_H_
