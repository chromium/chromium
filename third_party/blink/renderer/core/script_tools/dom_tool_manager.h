// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_SCRIPT_TOOLS_DOM_TOOL_MANAGER_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_SCRIPT_TOOLS_DOM_TOOL_MANAGER_H_

#include "third_party/blink/renderer/bindings/core/v8/script_promise.h"
#include "third_party/blink/renderer/core/core_export.h"
#include "third_party/blink/renderer/core/dom/events/event_target.h"
#include "third_party/blink/renderer/core/script_tools/model_context.h"

namespace blink {

class Document;
class ExceptionState;
class ToolManagerRegisterToolOptions;
class ToolManagerTool;
class V8ToolExecuteCallback;

// Implements the `ToolManager` Web IDL interface (`window.toolManager`).
class CORE_EXPORT DOMToolManager final : public EventTarget {
  DEFINE_WRAPPERTYPEINFO();

 public:
  DOMToolManager(Document& document, ModelContext& model_context);

  DEFINE_ATTRIBUTE_EVENT_LISTENER(toolactivated, kToolactivated)
  DEFINE_ATTRIBUTE_EVENT_LISTENER(toolcancel, kToolcancel)

  ScriptPromise<IDLUndefined> registerTool(
      ScriptState* script_state,
      ToolManagerTool* tool,
      ToolManagerRegisterToolOptions* options);
  ScriptPromise<IDLUndefined> resumeTool(ScriptState* script_state,
                                         const String& token,
                                         V8ToolExecuteCallback* callback);
  void waitForToolsUntil(ScriptState* script_state,
                         ScriptPromise<IDLAny> promise,
                         ExceptionState& exception_state);

  void Trace(Visitor*) const override;

 private:
  // EventTarget:
  const AtomicString& InterfaceName() const override;
  ExecutionContext* GetExecutionContext() const override;

  Member<Document> document_;
  Member<ModelContext> model_context_;
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_SCRIPT_TOOLS_DOM_TOOL_MANAGER_H_
