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
    return model_context_->RegisterTool(script_state, tool->name(),
                                        /*natural_language_properties=*/nullptr,
                                        tool->execute(), exposed_to, signal);
  }

  const NaturalLanguageProperties* properties =
      tool->naturalLanguageProperties();
  const ModelContext::NaturalLanguageProperties natural_language_properties{
      .title = properties->hasTitle() ? properties->title() : String(),
      .description = properties->description(),
      .input_schema = properties->inputSchema(),
      .output_schema = properties->outputSchema(),
      .annotations =
          properties->hasAnnotations() ? properties->annotations() : nullptr,
  };
  return model_context_->RegisterTool(script_state, tool->name(),
                                      &natural_language_properties,
                                      tool->execute(), exposed_to, signal);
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
