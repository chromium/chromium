// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/ai/inspector_built_in_ai_agent.h"

#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/inspector/inspected_frames.h"
#include "third_party/blink/renderer/core/inspector/protocol/protocol.h"
#include "third_party/blink/renderer/core/workers/worker_global_scope.h"
#include "third_party/blink/renderer/modules/ai/built_in_ai_override_controller.h"
#include "third_party/blink/renderer/platform/heap/visitor.h"

namespace blink {

InspectorBuiltInAIAgent::InspectorBuiltInAIAgent(
    InspectedFrames* inspected_frames,
    WorkerGlobalScope* worker_global_scope)
    : inspected_frames_(inspected_frames),
      worker_global_scope_(worker_global_scope),
      enabled_(&agent_state_, /*default_value=*/false) {}

InspectorBuiltInAIAgent::~InspectorBuiltInAIAgent() = default;

void InspectorBuiltInAIAgent::Trace(Visitor* visitor) const {
  visitor->Trace(inspected_frames_);
  visitor->Trace(worker_global_scope_);
  visitor->Trace(session_);
  InspectorBaseAgent::Trace(visitor);
}

BuiltInAIOverrideController* InspectorBuiltInAIAgent::GetController() {
  if (inspected_frames_) {
    if (LocalFrame* root = inspected_frames_->Root()) {
      return &BuiltInAIOverrideController::From(*root);
    }
    return nullptr;
  }
  if (worker_global_scope_) {
    return &BuiltInAIOverrideController::From(*worker_global_scope_);
  }
  return nullptr;
}

void InspectorBuiltInAIAgent::Restore() {
  if (enabled_.Get()) {
    if (BuiltInAIOverrideController* controller = GetController()) {
      session_ = controller->EnableSession();
    }
  }
}

protocol::Response InspectorBuiltInAIAgent::enable() {
  if (enabled_.Get()) {
    return protocol::Response::Success();
  }
  enabled_.Set(true);
  if (BuiltInAIOverrideController* controller = GetController()) {
    session_ = controller->EnableSession();
  }
  return protocol::Response::Success();
}

protocol::Response InspectorBuiltInAIAgent::disable() {
  if (!enabled_.Get()) {
    return protocol::Response::Success();
  }
  enabled_.Clear();
  if (session_) {
    session_->Close();
    session_ = nullptr;
  }
  return protocol::Response::Success();
}

}  // namespace blink
