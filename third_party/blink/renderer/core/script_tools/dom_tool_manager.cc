// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/script_tools/dom_tool_manager.h"

#include "third_party/blink/renderer/bindings/core/v8/v8_tool_manager_tool.h"

namespace blink {

DOMToolManager::DOMToolManager(ModelContext& model_context)
    : model_context_(model_context) {}

ScriptPromise<IDLUndefined> DOMToolManager::registerTool(
    ScriptState* script_state,
    ToolManagerTool* tool) {
  return model_context_->RegisterTool(
      script_state, tool, tool->exposedToOrigins(),
      tool->composedUnderAncestorOrigins(),
      tool->hasSignal() ? tool->signal() : nullptr);
}

ScriptPromise<IDLUndefined> DOMToolManager::resumeTool(
    ScriptState* script_state,
    const String& token,
    V8ToolExecuteCallback* callback) {
  return model_context_->ResumeTool(script_state, token, callback);
}

void DOMToolManager::waitForToolsUntil(ScriptState* script_state,
                                       ScriptPromise<IDLAny> promise,
                                       ExceptionState& exception_state) {
  model_context_->WaitForToolsUntil(script_state, promise, exception_state);
}

void DOMToolManager::Trace(Visitor* visitor) const {
  visitor->Trace(model_context_);
  ScriptWrappable::Trace(visitor);
}

}  // namespace blink
