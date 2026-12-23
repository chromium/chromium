// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/ai/inspector_built_in_ai_agent.h"

#include "third_party/blink/renderer/core/inspector/protocol/protocol.h"

namespace blink {

InspectorBuiltInAIAgent::InspectorBuiltInAIAgent()
    : enabled_(&agent_state_, /*default_value=*/false) {}

InspectorBuiltInAIAgent::~InspectorBuiltInAIAgent() = default;

protocol::Response InspectorBuiltInAIAgent::enable() {
  enabled_.Set(true);
  return protocol::Response::Success();
}

protocol::Response InspectorBuiltInAIAgent::disable() {
  enabled_.Clear();
  return protocol::Response::Success();
}

}  // namespace blink
