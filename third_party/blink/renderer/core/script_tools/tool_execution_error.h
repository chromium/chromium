// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_SCRIPT_TOOLS_TOOL_EXECUTION_ERROR_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_SCRIPT_TOOLS_TOOL_EXECUTION_ERROR_H_

#include "base/types/pass_key.h"
#include "third_party/blink/renderer/bindings/core/v8/script_value.h"
#include "third_party/blink/renderer/bindings/core/v8/world_safe_v8_reference.h"
#include "third_party/blink/renderer/core/core_export.h"
#include "third_party/blink/renderer/core/dom/dom_exception.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"
#include "v8/include/v8-forward.h"
#include "v8/include/v8-local-handle.h"

namespace blink {

class ScriptState;

// https://webmachinelearning.github.io/webmcp/#tool-execution-error-interface
//
// The exception that `Tool::execute()` rejects with when the tool's
// `execute()` callback rejected. See `tool_execution_error.idl`.
class CORE_EXPORT ToolExecutionError final : public DOMException {
  DEFINE_WRAPPERTYPEINFO();

 public:
  using PassKey = base::PassKey<ToolExecutionError>;

  // Creates a `ToolExecutionError` with a stack property attached, for
  // rejecting a promise with. `cause` is the structured clone of the tool's
  // rejection reason, already deserialized in `isolate`'s current context, or
  // empty if the reason could not be cloned.
  static v8::Local<v8::Value> Create(v8::Isolate*,
                                     const String& message,
                                     ScriptValue cause);

  // Creates a `ToolExecutionError` from its serialization. `cause` is the
  // deserialized cause, which can be `undefined`.
  static ToolExecutionError* CreateForDeserialization(const String& message,
                                                      ScriptValue cause);

  // Use `Create()` instead. This is public only so that it can be used with
  // `MakeGarbageCollected<>`. `cause` is in the current realm, or empty.
  ToolExecutionError(PassKey,
                     const String& message,
                     v8::Isolate*,
                     v8::Local<v8::Value> cause);
  ~ToolExecutionError() override;

  ScriptValue cause(ScriptState*) const;

  void Trace(Visitor*) const override;

 private:
  // Empty if the rejection reason could not be structured-cloned, in which
  // case `cause()` returns `undefined`.
  WorldSafeV8Reference<v8::Value> cause_;
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_SCRIPT_TOOLS_TOOL_EXECUTION_ERROR_H_
