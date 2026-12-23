// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_MODULES_AI_INSPECTOR_BUILT_IN_AI_AGENT_H_
#define THIRD_PARTY_BLINK_RENDERER_MODULES_AI_INSPECTOR_BUILT_IN_AI_AGENT_H_

#include "third_party/blink/renderer/core/inspector/inspector_base_agent.h"
#include "third_party/blink/renderer/core/inspector/protocol/built_in_ai.h"
#include "third_party/blink/renderer/core/inspector/protocol/protocol.h"
#include "third_party/blink/renderer/modules/ai/built_in_ai_override_controller.h"
#include "third_party/blink/renderer/modules/modules_export.h"
#include "third_party/blink/renderer/platform/heap/member.h"

namespace blink {

class InspectedFrames;
class WorkerGlobalScope;

// Implements the experimental `BuiltInAI` Chrome DevTools Protocol domain for
// an inspected local-root frame (`InspectedFrames`) or `WorkerGlobalScope`.
class MODULES_EXPORT InspectorBuiltInAIAgent final
    : public InspectorBaseAgent<protocol::BuiltInAI::Metainfo> {
 public:
  // Retains `inspected_frames` or `worker_global_scope` as a `Member<>`.
  // Exactly one of them may be non-null for the inspected target.
  InspectorBuiltInAIAgent(InspectedFrames* inspected_frames,
                          WorkerGlobalScope* worker_global_scope);
  InspectorBuiltInAIAgent(const InspectorBuiltInAIAgent&) = delete;
  InspectorBuiltInAIAgent& operator=(const InspectorBuiltInAIAgent&) = delete;
  ~InspectorBuiltInAIAgent() override;

  // InspectorBaseAgent:
  void Trace(Visitor* visitor) const override;
  void Restore() override;

  // protocol::BuiltInAI::Backend:
  protocol::Response enable() override;
  protocol::Response disable() override;

 private:
  BuiltInAIOverrideController* GetController();

  Member<InspectedFrames> inspected_frames_;
  Member<WorkerGlobalScope> worker_global_scope_;
  Member<BuiltInAIOverrideController::Session> session_;
  InspectorAgentState::Boolean enabled_;
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_MODULES_AI_INSPECTOR_BUILT_IN_AI_AGENT_H_
