// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/script_tools/dom_tool_manager.h"

#include "third_party/blink/renderer/bindings/core/v8/v8_natural_language_properties.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_tool_manager_register_tool_options.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_tool_manager_tool.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/event_target_names.h"

namespace blink {

DOMToolManager::DOMToolManager(Document& document, ModelContext& model_context)
    : document_(document), model_context_(model_context) {}

ScriptPromise<IDLUndefined> DOMToolManager::registerTool(
    ScriptState* script_state,
    ToolManagerTool* tool,
    ToolManagerRegisterToolOptions* options) {
  const Vector<String>& exposed_to = options->exposedTo();
  AbortSignal* signal = options->hasSignal() ? options->signal() : nullptr;

  if (!tool->hasNaturalLanguageProperties()) {
    return model_context_->RegisterTool(
        script_state, tool->name(), /*title=*/String(),
        /*description=*/String(), /*input_schema=*/ScriptObject(),
        /*output_schema=*/ScriptObject(), /*annotations=*/nullptr,
        tool->execute(), exposed_to, signal);
  }

  const NaturalLanguageProperties* properties =
      tool->naturalLanguageProperties();
  return model_context_->RegisterTool(
      script_state, tool->name(),
      properties->hasTitle() ? properties->title() : String(),
      properties->description(), properties->inputSchema(),
      properties->outputSchema(),
      properties->hasAnnotations() ? properties->annotations() : nullptr,
      tool->execute(), exposed_to, signal);
}

ScriptPromise<IDLUndefined> DOMToolManager::resumeTool(
    ScriptState* script_state,
    const String& token,
    V8ToolExecuteCallback* callback) {
  return model_context_->resumeTool(script_state, token, callback);
}

void DOMToolManager::waitForToolsUntil(ScriptState* script_state,
                                       ScriptPromise<IDLAny> promise,
                                       ExceptionState& exception_state) {
  model_context_->waitForToolsUntil(script_state, promise, exception_state);
}

const AtomicString& DOMToolManager::InterfaceName() const {
  return event_target_names::kToolManager;
}

ExecutionContext* DOMToolManager::GetExecutionContext() const {
  return document_->GetExecutionContext();
}

void DOMToolManager::Trace(Visitor* visitor) const {
  visitor->Trace(document_);
  visitor->Trace(model_context_);
  EventTarget::Trace(visitor);
}

}  // namespace blink
