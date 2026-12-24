// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/script_tools/tool.h"

#include "third_party/blink/renderer/bindings/core/v8/script_value.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_tool_annotations.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_tool_execute_options.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/dom_exception.h"
#include "third_party/blink/renderer/core/execution_context/execution_context.h"
#include "third_party/blink/renderer/core/frame/dom_window.h"
#include "third_party/blink/renderer/core/frame/frame.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/script_tools/json_helpers.h"
#include "third_party/blink/renderer/core/script_tools/model_context.h"
#include "third_party/blink/renderer/core/script_tools/model_context_supplement.h"
#include "third_party/blink/renderer/platform/bindings/script_state.h"
#include "third_party/blink/renderer/platform/bindings/v8_binding.h"
#include "third_party/blink/renderer/platform/weborigin/security_origin.h"
#include "v8/include/v8-exception.h"

namespace blink {

namespace {

V8ToolEffect ToV8ToolEffect(mojom::blink::ToolEffect effect) {
  switch (effect) {
    case mojom::blink::ToolEffect::kUnknown:
      return V8ToolEffect(V8ToolEffect::Enum::kUnknown);
    case mojom::blink::ToolEffect::kNone:
      return V8ToolEffect(V8ToolEffect::Enum::kNone);
    case mojom::blink::ToolEffect::kModifies:
      return V8ToolEffect(V8ToolEffect::Enum::kModifies);
    case mojom::blink::ToolEffect::kConsequential:
      return V8ToolEffect(V8ToolEffect::Enum::kConsequential);
  }
  NOTREACHED();
}

V8ToolOutputTrust ToV8ToolOutputTrust(
    mojom::blink::ToolOutputTrust output_trust) {
  switch (output_trust) {
    case mojom::blink::ToolOutputTrust::kUnknown:
      return V8ToolOutputTrust(V8ToolOutputTrust::Enum::kUnknown);
    case mojom::blink::ToolOutputTrust::kTrusted:
      return V8ToolOutputTrust(V8ToolOutputTrust::Enum::kTrusted);
    case mojom::blink::ToolOutputTrust::kUntrusted:
      return V8ToolOutputTrust(V8ToolOutputTrust::Enum::kUntrusted);
  }
  NOTREACHED();
}

V8ToolAudience ToV8ToolAudience(mojom::blink::ToolAudience audience) {
  switch (audience) {
    case mojom::blink::ToolAudience::kUnknown:
      return V8ToolAudience(V8ToolAudience::Enum::kUnknown);
    case mojom::blink::ToolAudience::kUser:
      return V8ToolAudience(V8ToolAudience::Enum::kUser);
    case mojom::blink::ToolAudience::kDeveloper:
      return V8ToolAudience(V8ToolAudience::Enum::kDeveloper);
  }
  NOTREACHED();
}

}  // namespace

// static
Tool* Tool::TryCreate(ScriptState& script_state,
                      const mojom::blink::ExposedScriptTool& exposed_tool) {
  CHECK(script_state.ContextIsValid());

  // The frame can be gone if its document was discarded since the browser sent
  // `exposed_tool`.
  Frame* frame = Frame::ResolveFrame(exposed_tool.tool_owner_frame_token);
  if (!frame) {
    return nullptr;
  }

  // Parsing the schemas below should never fail: `registerTool()` only accepts
  // schemas whose serialization `JSONStringToScriptObject()` parses back to an
  // object, and Blink generates declarative tools' schemas as JSON objects. But
  // these schemas come from the browser, which relays them from whichever
  // renderer registered the tool, and a compromised renderer can send anything.
  // So return null for a tool whose schema doesn't parse instead of CHECKing: a
  // bad tool from another process must not crash this one.
  ScriptValue input_schema;
  ScriptValue output_schema;
  if (const mojom::blink::NaturalLanguageProperties*
          natural_language_properties =
              exposed_tool.tool->natural_language_properties.get()) {
    if (!natural_language_properties->input_schema.IsNull()) {
      v8::TryCatch try_catch(script_state.GetIsolate());
      input_schema = JSONStringToScriptObject(
          &script_state, natural_language_properties->input_schema);
      if (try_catch.HasCaught() || input_schema.IsEmpty()) {
        return nullptr;
      }
    }

    if (!natural_language_properties->output_schema.IsNull()) {
      v8::TryCatch try_catch(script_state.GetIsolate());
      output_schema = JSONStringToScriptObject(
          &script_state, natural_language_properties->output_schema);
      if (try_catch.HasCaught() || output_schema.IsEmpty()) {
        return nullptr;
      }
    }
  }

  return MakeGarbageCollected<Tool>(
      PassKey(), ExecutionContext::From(&script_state), frame->DomWindow(),
      exposed_tool.origin, exposed_tool.tool->Clone(), input_schema,
      output_schema);
}

Tool::Tool(PassKey,
           ExecutionContext* context,
           DOMWindow* source,
           scoped_refptr<const SecurityOrigin> origin,
           mojom::blink::ScriptToolPtr script_tool,
           const ScriptValue& input_schema,
           const ScriptValue& output_schema)
    : ExecutionContextClient(context),
      source_(source),
      origin_(std::move(origin)),
      script_tool_(std::move(script_tool)) {
  CHECK(source_);
  CHECK(origin_);
  CHECK(script_tool_);
  // The browser only accepts (and therefore only returns) tools that were
  // registered with a `tool_id`.
  CHECK(script_tool_->tool_id);
  const mojom::blink::NaturalLanguageProperties* natural_language_properties =
      script_tool_->natural_language_properties.get();
  CHECK_EQ(!natural_language_properties ||
               natural_language_properties->input_schema.IsNull(),
           input_schema.IsEmpty());
  if (!input_schema.IsEmpty()) {
    input_schema_.Reset(input_schema.GetIsolate(), input_schema.V8Value());
  }
  CHECK_EQ(!natural_language_properties ||
               natural_language_properties->output_schema.IsNull(),
           output_schema.IsEmpty());
  if (!output_schema.IsEmpty()) {
    output_schema_.Reset(output_schema.GetIsolate(), output_schema.V8Value());
  }
}

Tool::~Tool() = default;

void Tool::Trace(Visitor* visitor) const {
  visitor->Trace(source_);
  visitor->Trace(input_schema_);
  visitor->Trace(output_schema_);
  ScriptWrappable::Trace(visitor);
  ExecutionContextClient::Trace(visitor);
}

const String& Tool::name() const {
  return script_tool_->name;
}

const String& Tool::description() const {
  // A tool without natural language properties is exposed to script with an
  // empty description.
  if (!script_tool_->natural_language_properties) {
    return g_empty_string;
  }
  return script_tool_->natural_language_properties->description;
}

const String& Tool::title() const {
  // A null title in mojo is exposed to script as "".
  if (!script_tool_->natural_language_properties) {
    return g_empty_string;
  }
  return script_tool_->natural_language_properties->title;
}

DOMWindow* Tool::source() const {
  // Instead of just returning `source_` directly, return `null` if `source_`
  // exists but its frame is detached. In this case, `source_` is doomed to be
  // garbage collected soon but is technically still non-null, but we don't
  // want to expose garbage collection timing quirks to script.
  DOMWindow* window = source_.Get();
  return window && window->GetFrame() ? window : nullptr;
}

String Tool::origin() const {
  return origin_->ToString();
}

ScriptObject Tool::inputSchema(ScriptState* script_state) const {
  v8::Isolate* isolate = script_state->GetIsolate();
  if (input_schema_.IsEmpty()) {
    return ScriptObject::CreateNull(isolate);
  }
  return ScriptObject(isolate, input_schema_.Get(isolate));
}

ScriptObject Tool::outputSchema(ScriptState* script_state) const {
  v8::Isolate* isolate = script_state->GetIsolate();
  if (output_schema_.IsEmpty()) {
    return ScriptObject::CreateNull(isolate);
  }
  return ScriptObject(isolate, output_schema_.Get(isolate));
}

ScriptObject Tool::annotations(ScriptState* script_state) const {
  const mojom::blink::NaturalLanguageProperties* natural_language_properties =
      script_tool_->natural_language_properties.get();
  if (!natural_language_properties ||
      !natural_language_properties->annotations) {
    return ScriptObject::CreateNull(script_state->GetIsolate());
  }

  const mojom::blink::ScriptToolAnnotations& script_tool_annotations =
      *natural_language_properties->annotations;
  auto* annotations = ToolAnnotations::Create();
  annotations->setEffectHint(ToV8ToolEffect(script_tool_annotations.effect));
  annotations->setOutputTrustHint(
      ToV8ToolOutputTrust(script_tool_annotations.output_trust));
  annotations->setAudienceHint(
      ToV8ToolAudience(script_tool_annotations.audience));
  return ScriptObject::From(script_state, annotations);
}

ScriptPromise<IDLAny> Tool::execute(ScriptState* script_state,
                                    ScriptObject input_object,
                                    const ToolExecuteOptions* options) {
  // The caller is the document of this `Tool`'s relevant global object, which
  // is where the `Tool` was handed out. `GetExecutionContext()` is null once
  // that context is destroyed, and is otherwise a window since `Tool` is only
  // exposed to windows.
  auto* window = To<LocalDOMWindow>(GetExecutionContext());
  if (!window) {
    return ScriptPromise<IDLAny>::RejectWithDOMException(
        script_state,
        MakeGarbageCollected<DOMException>(DOMExceptionCode::kInvalidStateError,
                                           "The document is not active."));
  }
  // `script_state` is this `Tool`'s relevant realm, which is the realm it was
  // created in, so the promise's realm lives as long as the caller's
  // `ModelContext`.
  DCHECK_EQ(ExecutionContext::From(script_state), GetExecutionContext());
  return ModelContextSupplement::modelContext(*window->document())
      ->ExecuteRemoteTool<IDLAny>(
          script_state, this, input_object,
          options && options->hasSignal() ? options->signal() : nullptr);
}

}  // namespace blink
