// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/script_tools/tool_execution_error.h"

#include "third_party/blink/renderer/bindings/core/v8/v8_throw_dom_exception.h"
#include "third_party/blink/renderer/platform/bindings/exception_code.h"
#include "third_party/blink/renderer/platform/bindings/script_state.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"

namespace blink {

// static
v8::Local<v8::Value> ToolExecutionError::Create(v8::Isolate* isolate,
                                                const String& message,
                                                ScriptValue cause) {
  auto* dom_exception = MakeGarbageCollected<ToolExecutionError>(
      PassKey(), message, isolate,
      cause.IsEmpty() ? v8::Local<v8::Value>() : cause.V8Value());
  return V8ThrowDOMException::AttachStackProperty(isolate, dom_exception);
}

// static
ToolExecutionError* ToolExecutionError::CreateForDeserialization(
    const String& message,
    ScriptValue cause) {
  return MakeGarbageCollected<ToolExecutionError>(
      PassKey(), message, cause.GetIsolate(), cause.V8Value());
}

ToolExecutionError::ToolExecutionError(PassKey,
                                       const String& message,
                                       v8::Isolate* isolate,
                                       v8::Local<v8::Value> cause)
    : DOMException(DOMExceptionCode::kToolExecutionError, message),
      cause_(isolate, cause) {}

ToolExecutionError::~ToolExecutionError() = default;

ScriptValue ToolExecutionError::cause(ScriptState* script_state) const {
  v8::Isolate* isolate = script_state->GetIsolate();
  if (cause_.IsEmpty()) {
    return ScriptValue(isolate, v8::Undefined(isolate));
  }
  // Other worlds, like an extension's isolated world, get a clone, as with
  // `MessageEvent.data`.
  return ScriptValue(isolate, cause_.GetAcrossWorld(script_state));
}

void ToolExecutionError::Trace(Visitor* visitor) const {
  visitor->Trace(cause_);
  DOMException::Trace(visitor);
}

}  // namespace blink
