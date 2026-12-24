// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/script_tools/model_context.h"

#include <type_traits>
#include <variant>

#include "base/check_deref.h"
#include "base/functional/callback_helpers.h"
#include "base/metrics/histogram_functions.h"
#include "base/task/single_thread_task_runner.h"
#include "base/time/time.h"
#include "base/unguessable_token.h"
#include "services/network/public/mojom/permissions_policy/permissions_policy_feature.mojom-shared.h"
#include "third_party/blink/public/common/associated_interfaces/associated_interface_provider.h"
#include "third_party/blink/public/common/script_tools/script_tool_utils.h"
#include "third_party/blink/public/mojom/frame/frame.mojom-blink.h"
#include "third_party/blink/public/platform/browser_interface_broker_proxy.h"
#include "third_party/blink/public/web/web_script_tool_types.h"
#include "third_party/blink/renderer/bindings/core/v8/capture_source_location.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise_resolver.h"
#include "third_party/blink/renderer/bindings/core/v8/serialization/serialized_script_value.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_core.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_model_context_get_tool_options.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_model_context_tool.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_natural_language_properties.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_script_runner.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_throw_dom_exception.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_tool_annotations.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_tool_execute_callback.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_tool_execute_callback_options.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_tool_execution_error.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_tool_manager_tool.h"
#include "third_party/blink/renderer/core/dom/abort_controller.h"
#include "third_party/blink/renderer/core/dom/abort_signal.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/dom_exception.h"
#include "third_party/blink/renderer/core/dom/events/event.h"
#include "third_party/blink/renderer/core/dom/scoped_abort_state.h"
#include "third_party/blink/renderer/core/event_target_names.h"
#include "third_party/blink/renderer/core/event_type_names.h"
#include "third_party/blink/renderer/core/events/tool_activated_event.h"
#include "third_party/blink/renderer/core/events/tool_cancel_event.h"
#include "third_party/blink/renderer/core/execution_context/agent.h"
#include "third_party/blink/renderer/core/execution_context/execution_context.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/html/html_script_element.h"
#include "third_party/blink/renderer/core/html/parser/html_parser_idioms.h"
#include "third_party/blink/renderer/core/inspector/console_message.h"
#include "third_party/blink/renderer/core/messaging/blink_cloneable_message.h"
#include "third_party/blink/renderer/core/probe/core_probes.h"
#include "third_party/blink/renderer/core/script_tools/dom_model_context.h"
#include "third_party/blink/renderer/core/script_tools/json_helpers.h"
#include "third_party/blink/renderer/core/script_tools/model_context_supplement.h"
#include "third_party/blink/renderer/core/script_tools/model_context_tool_invocation.h"
#include "third_party/blink/renderer/core/script_tools/script_tool_context.h"
#include "third_party/blink/renderer/core/script_tools/tool.h"
#include "third_party/blink/renderer/core/script_tools/tool_execution_error.h"
#include "third_party/blink/renderer/core/script_tools/tool_schema.h"
#include "third_party/blink/renderer/core/script_tools/tool_source_manager.h"
#include "third_party/blink/renderer/core/script_tools/utils.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/bindings/source_location.h"
#include "third_party/blink/renderer/platform/bindings/v8_binding.h"
#include "third_party/blink/renderer/platform/bindings/v8_throw_exception.h"
#include "third_party/blink/renderer/platform/heap/persistent.h"
#include "third_party/blink/renderer/platform/json/json_parser.h"
#include "third_party/blink/renderer/platform/json/json_values.h"
#include "third_party/blink/renderer/platform/runtime_enabled_features.h"
#include "third_party/blink/renderer/platform/scheduler/public/task_attribution_tracker.h"
#include "third_party/blink/renderer/platform/timer.h"
#include "third_party/blink/renderer/platform/weborigin/security_origin.h"
#include "third_party/blink/renderer/platform/wtf/functional.h"
#include "third_party/blink/renderer/platform/wtf/text/ascii_ctype.h"
#include "third_party/blink/renderer/platform/wtf/text/strcat.h"
#include "third_party/blink/renderer/platform/wtf/text/string_builder.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"
#include "v8/include/v8-container.h"
#include "v8/include/v8-json.h"

namespace blink {

STATIC_ASSERT_ENUM(ScriptToolErrorCode::kInvalidToolName,
                   WebScriptToolErrorCode::kInvalidToolName);
STATIC_ASSERT_ENUM(ScriptToolErrorCode::kInvalidInputArguments,
                   WebScriptToolErrorCode::kInvalidInputArguments);
STATIC_ASSERT_ENUM(ScriptToolErrorCode::kMissingRequiredSubmitButton,
                   WebScriptToolErrorCode::kMissingRequiredSubmitButton);
STATIC_ASSERT_ENUM(ScriptToolErrorCode::kToolInvocationFailed,
                   WebScriptToolErrorCode::kToolInvocationFailed);
STATIC_ASSERT_ENUM(ScriptToolErrorCode::kToolCancelled,
                   WebScriptToolErrorCode::kToolCancelled);

namespace {

const char kInactiveDocumentErrorMessage[] = "The document is not active.";
const char kTargetFrameNotAccessibleErrorMessage[] =
    "Target frame is not accessible.";
const char kNotFoundErrorMessage[] =
    "The requested tool was not found or is not accessible.";
const char kDataErrorMessage[] = "Invalid tool input arguments.";
const char kDataCloneErrorMessage[] =
    "The tool's document could not deserialize the input.";
const char kLockedToAgentClusterErrorMessage[] =
    "Values that can't leave an agent cluster, like a SharedArrayBuffer or a "
    "WebAssembly.Module, can't be passed between a tool and its caller yet. "
    "See crbug.com/599870740.";
const char kOperationErrorMessage[] = "Tool execution failed.";
const char kAbortErrorMessage[] = "Tool execution aborted.";

// How long a promise passed to `waitForToolsUntil()` can keep this document's
// tools not ready, so a promise that never settles doesn't keep them not ready
// for the document's lifetime. Matches the default of the timeout used by the
// actor stack in the browser when the agent initiates an observation.
constexpr base::TimeDelta kWaitForToolsPromiseExpiry = base::Seconds(10);
const char kWaitForToolsPromiseExpiredMessage[] =
    "WebMCP: A promise passed to waitForToolsUntil() did not settle within 10 "
    "seconds, so it no longer keeps this page's tools not ready.";

// A schema from a tool's `naturalLanguageProperties`, as `SerializeSchema()`
// produces it.
struct SerializedSchema {
  // The schema's JSON serialization, which is stored, and exposed to agents.
  String json;
  // `json`, parsed into a `JSONValue` that script can't observe or change.
  // Registration runs all of its checks on this, so that they check exactly
  // what agents see. Always a JSON object.
  std::unique_ptr<JSONValue> value;
};

// Serializes `schema` (the only step that can run script) and parses that
// serialization into a `JSONValue` with Blink's JSON parser rather than
// `JSON.parse()`, so that nothing after serialization touches a script object.
// Returns `std::nullopt`, after throwing on `exception_state`, if `schema`
// doesn't serialize to a JSON object, is nested too deeply, or contains a
// string that isn't well-formed UTF-16 (which Blink's parser rejects, unlike
// `JSON.parse()`).
std::optional<SerializedSchema> SerializeSchema(ScriptState* script_state,
                                                ExceptionState& exception_state,
                                                const ScriptObject& schema,
                                                const String& schema_name) {
  String json =
      SerializeToJSONString(script_state, exception_state, schema, schema_name);
  if (!json) {
    return std::nullopt;
  }
  JSONParseErrorType error;
  std::unique_ptr<JSONValue> value = ParseSerializedJSON(json, &error);
  if (!value) {
    // `json` is `JSON.stringify()` output, so parsing only fails for these.
    // The limit on a schema's own nesting (`kMaxSchemaDepth`) is lower, and
    // `ToolSchema::Compile()` checks it; this is the JSON parser's backstop,
    // which data in a schema (e.g., a "const") can hit.
    exception_state.ThrowTypeError(
        "invalid " + schema_name +
        (error == JSONParseErrorType::kTooMuchNesting
             ? ": is nested too deeply"
             : ": contains a string that isn't well-formed UTF-16"));
    return std::nullopt;
  }
  // A tool schema's root must be an object; `toJSON()` can return anything.
  if (value->GetType() != JSONValue::kTypeObject) {
    exception_state.ThrowTypeError("invalid " + schema_name +
                                   ": does not serialize to a JSON object");
    return std::nullopt;
  }
  return SerializedSchema{std::move(json), std::move(value)};
}

mojom::blink::ToolEffect ToMojoToolEffect(const V8ToolEffect& effect) {
  switch (effect.AsEnum()) {
    case V8ToolEffect::Enum::kUnknown:
      return mojom::blink::ToolEffect::kUnknown;
    case V8ToolEffect::Enum::kNone:
      return mojom::blink::ToolEffect::kNone;
    case V8ToolEffect::Enum::kModifies:
      return mojom::blink::ToolEffect::kModifies;
    case V8ToolEffect::Enum::kConsequential:
      return mojom::blink::ToolEffect::kConsequential;
  }
  NOTREACHED();
}

mojom::blink::ToolOutputTrust ToMojoToolOutputTrust(
    const V8ToolOutputTrust& output_trust) {
  switch (output_trust.AsEnum()) {
    case V8ToolOutputTrust::Enum::kUnknown:
      return mojom::blink::ToolOutputTrust::kUnknown;
    case V8ToolOutputTrust::Enum::kTrusted:
      return mojom::blink::ToolOutputTrust::kTrusted;
    case V8ToolOutputTrust::Enum::kUntrusted:
      return mojom::blink::ToolOutputTrust::kUntrusted;
  }
  NOTREACHED();
}

mojom::blink::ToolAudience ToMojoToolAudience(const V8ToolAudience& audience) {
  switch (audience.AsEnum()) {
    case V8ToolAudience::Enum::kUnknown:
      return mojom::blink::ToolAudience::kUnknown;
    case V8ToolAudience::Enum::kUser:
      return mojom::blink::ToolAudience::kUser;
    case V8ToolAudience::Enum::kDeveloper:
      return mojom::blink::ToolAudience::kDeveloper;
  }
  NOTREACHED();
}

mojom::blink::ScriptToolAnnotationsPtr ToMojoAnnotations(
    const ToolAnnotations& annotations) {
  return mojom::blink::ScriptToolAnnotations::New(
      ToMojoToolEffect(annotations.effectHint()),
      ToMojoToolOutputTrust(annotations.outputTrustHint()),
      ToMojoToolAudience(annotations.audienceHint()));
}

// Returns the promise that `registerTool()` returns when the tool's
// `schema_name` (so far, only "inputSchema") is not a valid WebMCP JSON schema
// (which accepts a subset of the ordinary JSON Schema vocabulary).
ScriptPromise<IDLUndefined> RejectWithInvalidSchema(
    ScriptState* script_state,
    const char* schema_name,
    const ToolSchema::CompileError& error) {
  const String message = ToolSchema::FormatCompileError(schema_name, error);
  // A keyword or dialect that WebMCP does not support is not necessarily a
  // mistake (it may be valid JSON Schema), so it gets its own exception type.
  if (error.type == ToolSchema::CompileErrorType::kUnsupported) {
    return ScriptPromise<IDLUndefined>::RejectWithDOMException(
        script_state, MakeGarbageCollected<DOMException>(
                          DOMExceptionCode::kNotSupportedError, message));
  }
  return ScriptPromise<IDLUndefined>::Reject(
      script_state,
      V8ThrowException::CreateTypeError(script_state->GetIsolate(), message));
}

String ComputeScriptToolResult(const Document& document) {
  StringBuilder builder;
  builder.Append("[");

  bool first = true;
  for (HTMLScriptElement& script_element :
       Traversal<HTMLScriptElement>::DescendantsOf(document)) {
    if (static_cast<ScriptElementBase&>(script_element).TypeAttributeValue() !=
        "application/ld+json") {
      continue;
    }

    const String& json_raw = script_element.textContent();
    if (json_raw.empty()) {
      continue;
    }

    JSONParseError error;
    std::unique_ptr<JSONValue> parsed_json =
        ParseJSONWithCommentsDeprecated(json_raw, &error);
    if (!parsed_json) {
      LOG(ERROR) << "JSON parsing failed : " << error.message;
      continue;
    }

    if (!first) {
      builder.Append(",");
    }

    builder.Append(parsed_json->ToJSONString());
    first = false;
  }

  builder.Append("]");
  return builder.ReleaseString();
}

// Returns the key for `token` in `ModelContext::pending_resumptions_`.
String ContinuationTokenKey(const ContinuationToken& token) {
  return String::FromUtf8(token.value().AsLowercaseString());
}

// Returns the `message` of the `ToolExecutionError` that `Tool::execute()`
// rejects with when a tool's `execute()` callback rejects with `reason`:
// `reason`'s `message` property if `reason` is an object and that property is
// not `undefined`, otherwise the string conversion of `reason` itself. This
// runs script (getters, `toString()`) in the tool's own realm, which is also
// where `reason` was created. Returns the empty string if that script throws.
String ToolRejectionMessage(ScriptState* script_state,
                            v8::Local<v8::Value> reason) {
  v8::Isolate* isolate = script_state->GetIsolate();
  v8::Local<v8::Context> context = script_state->GetContext();
  v8::TryCatch try_catch(isolate);
  v8::Local<v8::Value> value = reason;
  if (reason->IsObject()) {
    v8::Local<v8::Value> message;
    if (!reason.As<v8::Object>()
             ->Get(context, V8AtomicString(isolate, "message"))
             .ToLocal(&message)) {
      return g_empty_string;
    }
    if (!message->IsUndefined()) {
      value = message;
    }
  }
  v8::Local<v8::String> string;
  if (!value->ToString(context).ToLocal(&string)) {
    return g_empty_string;
  }
  return ToCoreString(isolate, string);
}

// Sets the `stack` of every Error in `value` to `undefined`, so that
// serializing `value` omits them. `value` must have just been deserialized, so
// that it only has data properties (no getters, setters, or Proxies), and
// visiting it runs no script. Returns false if that fails.
bool ClearErrorStacks(ScriptState* script_state, v8::Local<v8::Value> value) {
  v8::Isolate* isolate = script_state->GetIsolate();
  v8::Local<v8::Context> context = script_state->GetContext();
  v8::Local<v8::String> stack_key = V8AtomicString(isolate, "stack");
  v8::Local<v8::String> cause_key = V8AtomicString(isolate, "cause");
  // Marks the objects visited so far, since an object can be reachable more
  // than once, even from itself.
  v8::Local<v8::Private> visited = v8::Private::New(isolate);
  v8::LocalVector<v8::Value> pending(isolate, {value});
  while (!pending.empty()) {
    v8::Local<v8::Value> current = pending.back();
    pending.pop_back();
    if (!current->IsObject()) {
      continue;
    }
    v8::Local<v8::Object> object = current.As<v8::Object>();
    bool was_visited;
    if (!object->HasPrivate(context, visited).To(&was_visited)) {
      return false;
    }
    if (was_visited) {
      continue;
    }
    if (object->SetPrivate(context, visited, v8::True(isolate)).IsNothing()) {
      return false;
    }

    if (object->IsNativeError()) {
      // This calls the Error's own `stack` setter, which V8 implements.
      if (object->Set(context, stack_key, v8::Undefined(isolate)).IsNothing()) {
        return false;
      }
      // Besides `message` and `stack`, a deserialized Error can only have a
      // (non-enumerable) `cause`.
      bool has_cause;
      if (!object->HasOwnProperty(context, cause_key).To(&has_cause)) {
        return false;
      }
      if (has_cause) {
        v8::Local<v8::Value> cause;
        if (!object->Get(context, cause_key).ToLocal(&cause)) {
          return false;
        }
        pending.push_back(cause);
      }
      continue;
    }

    if (object->IsMap() || object->IsSet()) {
      // For a Map, this interleaves its keys and values.
      v8::Local<v8::Array> entries = object->IsMap()
                                         ? object.As<v8::Map>()->AsArray()
                                         : object.As<v8::Set>()->AsArray();
      for (uint32_t i = 0; i < entries->Length(); ++i) {
        v8::Local<v8::Value> entry;
        if (!entries->Get(context, i).ToLocal(&entry)) {
          return false;
        }
        pending.push_back(entry);
      }
      continue;
    }

    if (object->IsApiWrapper()) {
      // Of the platform objects that can be serialized, only a
      // `ToolExecutionError` holds a JavaScript value.
      if (ToolExecutionError* tool_execution_error =
              V8ToolExecutionError::ToWrappable(isolate, object)) {
        pending.push_back(tool_execution_error->cause(script_state).V8Value());
      }
      continue;
    }

    // These hold no other values, but can have many indexed properties.
    if (object->IsArrayBuffer() || object->IsArrayBufferView() ||
        object->IsSharedArrayBuffer() || object->IsStringObject()) {
      continue;
    }

    // Arrays and plain objects.
    v8::Local<v8::Array> keys;
    if (!object
             ->GetOwnPropertyNames(
                 context, static_cast<v8::PropertyFilter>(v8::ONLY_ENUMERABLE |
                                                          v8::SKIP_SYMBOLS))
             .ToLocal(&keys)) {
      return false;
    }
    for (uint32_t i = 0; i < keys->Length(); ++i) {
      v8::Local<v8::Value> key;
      v8::Local<v8::Value> property;
      if (!keys->Get(context, i).ToLocal(&key) ||
          !object->Get(context, key).ToLocal(&property)) {
        return false;
      }
      pending.push_back(property);
    }
  }
  return true;
}

// Structured-serializes `reason`, a tool's rejection reason, without the
// `stack` of any Error in it, so that it can be cloned into the
// `Tool::execute()` caller's realm as `ToolExecutionError.cause`. Returns null
// if `reason` is not serializable or is locked to this agent cluster (values
// like SharedArrayBuffer or WebAssembly.Module can't cross the browser process
// in a `CloneableMessage`; see `ReactWithStructuredResult()` and
// crbug.com/599870740).
//
// Like `ToolRejectionMessage()`, serializing `reason` runs script (e.g.,
// getters on it), but only in the tool's own realm. The caller's realm only
// deserializes the result, which runs no script.
//
// Stacks are omitted because they can reveal the tool owner's script URLs to a
// cross-origin caller. V8 always serializes them, so this serializes `reason`,
// deserializes that into a clone that no script sees, clears the stacks of the
// Errors in the clone, and serializes the clone instead.
//
// TODO(crbug.com/598673476): Omitting stacks is pending privacy review of
// https://github.com/webmachinelearning/webmcp/pull/423. If it sticks, replace
// this round trip with a V8 serializer option to omit them.
scoped_refptr<SerializedScriptValue> SerializeToolRejectionReason(
    ScriptState* script_state,
    v8::Local<v8::Value> reason) {
  v8::Isolate* isolate = script_state->GetIsolate();
  v8::TryCatch try_catch(isolate);
  scoped_refptr<SerializedScriptValue> serialized =
      SerializedScriptValue::Serialize(
          isolate, reason, SerializedScriptValue::SerializeOptions(),
          PassThroughException(isolate));
  if (try_catch.HasCaught() || !serialized ||
      serialized->IsLockedToAgentCluster()) {
    return nullptr;
  }
  // Only objects can hold Errors.
  if (!reason->IsObject()) {
    return serialized;
  }
  // Script in `reason` can have detached this document, whose reply the
  // browser then ignores, so don't bother deserializing.
  if (!script_state->ContextIsValid()) {
    return nullptr;
  }
  // `Deserialize()` returns null if it fails.
  v8::Local<v8::Value> clone = serialized->Deserialize(isolate);
  if (clone->IsNull() || !ClearErrorStacks(script_state, clone)) {
    return nullptr;
  }
  serialized = SerializedScriptValue::Serialize(
      isolate, clone, SerializedScriptValue::SerializeOptions(),
      PassThroughException(isolate));
  if (try_catch.HasCaught()) {
    return nullptr;
  }
  return serialized;
}

// Resolves `resolver` with `result`, the JSON result that the tool's document
// sent, or with null if `result` is null, which means that a declarative
// tool's form submission navigated. An `executeTool()` promise resolves with
// a string, as `ToolResultToLegacyString()` describes.
void ResolveWithToolResult(
    ScriptPromiseResolver<IDLNullable<IDLString>>* resolver,
    const String& result) {
  resolver->Resolve(ToolResultToLegacyString(result));
}

// A `Tool.execute()` promise resolves with the JSON value that `result`
// represents, created in the promise's realm.
void ResolveWithToolResult(ScriptPromiseResolver<IDLAny>* resolver,
                           const String& result) {
  ScriptState* script_state = resolver->GetScriptState();
  ScriptState::Scope scope(script_state);
  v8::Isolate* isolate = script_state->GetIsolate();
  if (result.IsNull()) {
    resolver->Resolve(ScriptValue::CreateNull(isolate));
    return;
  }

  // The tool's document serialized its result to JSON (see
  // `SerializeToolResultToJSON()`), so parse it into a JSON value in the
  // promise's realm. Parsing runs no script, and only fails if the tool's
  // renderer is compromised.
  v8::TryCatch try_catch(isolate);
  v8::Local<v8::Value> value;
  if (!v8::JSON::Parse(script_state->GetContext(), V8String(isolate, result))
           .ToLocal(&value)) {
    resolver->RejectWithDOMException(DOMExceptionCode::kOperationError,
                                     kOperationErrorMessage);
    return;
  }
  resolver->Resolve(value);
}

// Wraps `value`, structured-serialized in `context`, for another document, like
// `BroadcastChannel::PostMessageInternal()` does.
// TODO(crbug.com/590603017): Share this with MessagePort, BroadcastChannel, and
// ServiceWorker(Client), e.g. as a BlinkCloneableMessage factory.
BlinkCloneableMessage ToCloneableMessage(
    scoped_refptr<SerializedScriptValue> value,
    const ExecutionContext& context) {
  BlinkCloneableMessage message;
  message.message = std::move(value);
  message.sender_origin = context.GetSecurityOrigin()->IsolatedCopy();
  message.sender_agent_cluster_id = context.GetAgentClusterID();
  message.locked_to_sender_agent_cluster =
      message.message->IsLockedToAgentCluster();
  return message;
}

// Deserializes `message`, which another document sent, in `script_state`'s
// realm. Returns an empty value if `message` can't be deserialized there:
//  - it holds values that only a same-origin document may receive (e.g., a
//    FileSystemHandle) and the sender is cross-origin;
//  - it is locked to the sender's agent cluster (e.g., contains a
//    SharedArrayBuffer) and this is a different one; or
//  - it contains a platform object whose interface isn't exposed here.
// These are the checks that `MessagePort::CreateMessageEvent()` makes before
// it dispatches a "message" rather than a "messageerror" event. As there,
// `sender_origin` comes from the sender's renderer; the browser independently
// refuses to redeem a FileSystemHandle's transfer token for another origin.
v8::Local<v8::Value> DeserializeCloneableMessage(
    ScriptState* script_state,
    const BlinkCloneableMessage& message) {
  ExecutionContext* context = ExecutionContext::From(script_state);
  if (message.message->IsOriginCheckRequired() &&
      (!message.sender_origin || !message.sender_origin->IsSameOriginWith(
                                     context->GetSecurityOrigin()))) {
    return v8::Local<v8::Value>();
  }
  if (message.locked_to_sender_agent_cluster &&
      !context->IsSameAgentCluster(message.sender_agent_cluster_id)) {
    return v8::Local<v8::Value>();
  }
  if (!message.message->CanDeserializeIn(context)) {
    return v8::Local<v8::Value>();
  }
  // `Deserialize()` returns null, not an empty handle, for malformed data,
  // which only a compromised renderer sends.
  v8::Local<v8::Value> value =
      message.message->Deserialize(script_state->GetIsolate());
  if (message.message->HasDeserializationError()) {
    return v8::Local<v8::Value>();
  }
  return value;
}

// Adapts `callback` to an execution whose result is always JSON: one of a tool
// with natural language properties.
ToolExecutedWithPayloadCallback ToJSONResultCallback(
    ScriptToolExecutedCallback callback) {
  return blink::BindOnce(
      [](ScriptToolExecutedCallback callback,
         base::expected<ToolPayload, ScriptToolError> result) {
        if (!result.has_value()) {
          std::move(callback).Run(base::unexpected(std::move(result).error()));
          return;
        }
        // Only tools without natural language properties have structured
        // results.
        std::move(callback).Run(std::get<String>(std::move(result).value()));
      },
      std::move(callback));
}

// Converts a tool's result for `blink.mojom.ScriptToolData`. A null JSON
// result, from a declarative tool whose form submission navigated, becomes a
// null `ScriptToolData`.
mojom::blink::ScriptToolDataPtr ToScriptToolData(ToolPayload result) {
  if (String* json = std::get_if<String>(&result)) {
    return json->IsNull() ? nullptr
                          : mojom::blink::ScriptToolData::NewJson(*json);
  }
  return mojom::blink::ScriptToolData::NewStructured(
      std::get<BlinkCloneableMessage>(std::move(result)));
}

// A `Tool.execute()` promise for a tool without natural language properties
// resolves with a structured clone of the tool's result, created in the
// promise's realm. (`executeTool()` only sends JSON, so it never gets one.)
void ResolveWithToolResult(ScriptPromiseResolver<IDLAny>* resolver,
                           const BlinkCloneableMessage& result) {
  ScriptState* script_state = resolver->GetScriptState();
  ScriptState::Scope scope(script_state);
  v8::Local<v8::Value> value =
      DeserializeCloneableMessage(script_state, result);
  if (value.IsEmpty()) {
    resolver->RejectWithDOMException(
        DOMExceptionCode::kDataCloneError,
        "The tool's result could not be deserialized in this realm.");
    return;
  }
  resolver->Resolve(value);
}

// Converts the `composedUnderAncestorOrigins` registration option to mojom. `*`
// is only allowed as the list's only entry. Returns null if the list has an
// entry that isn't a secure origin.
mojom::blink::CompositionUnderAncestorsPtr ToCompositionUnderAncestors(
    const Vector<String>& composition_under_ancestors) {
  if (composition_under_ancestors.empty()) {
    return mojom::blink::CompositionUnderAncestors::NewScope(
        mojom::blink::ScriptToolsAllowedOrigins::kSameOrigin);
  }
  if (composition_under_ancestors.size() == 1 &&
      composition_under_ancestors[0] == "*") {
    return mojom::blink::CompositionUnderAncestors::NewScope(
        mojom::blink::ScriptToolsAllowedOrigins::kAll);
  }
  std::optional<OriginList> origins =
      ParseScriptToolOriginList(composition_under_ancestors);
  if (!origins) {
    return nullptr;
  }
  return mojom::blink::CompositionUnderAncestors::NewOrigins(
      std::move(*origins));
}

}  // namespace

class ModelContext::ToolUnregisterAbortAlgorithm final
    : public AbortSignal::Algorithm {
 public:
  ToolUnregisterAbortAlgorithm(ModelContext* model_context,
                               const ScriptToolToken& tool_id,
                               ScriptPromiseResolverBase* resolver,
                               AbortSignal* signal)
      : model_context_(model_context),
        tool_id_(tool_id),
        resolver_(resolver),
        signal_(signal) {}

  void Run() override {
    model_context_->UnregisterTool(tool_id_);
    resolver_->Reject(signal_->reason(resolver_->GetScriptState()));
  }

  void Trace(Visitor* visitor) const override {
    visitor->Trace(model_context_);
    visitor->Trace(resolver_);
    visitor->Trace(signal_);
    AbortSignal::Algorithm::Trace(visitor);
  }

 private:
  Member<ModelContext> model_context_;
  // The specific tool this algorithm was created for. Keyed by id rather than
  // by name, so that this can only ever unregister that exact tool.
  const ScriptToolToken tool_id_;
  // Never null. The `ScriptPromiseResolverBase` that `this` must reject when
  // `signal_` is aborted (as notified by `Run()` above).
  Member<ScriptPromiseResolverBase> resolver_;
  // Never null. We have to store the `signal_` that `this` is associated with
  // in order to get the abort reason.
  Member<AbortSignal> signal_;
};

class ModelContext::ToolFunctionFinishedCallback
    : public ThenCallable<IDLAny, ToolFunctionFinishedCallback> {
 public:
  // `structured_result` is true if the execution's input was a structured
  // clone, in which case its result is one too.
  explicit ToolFunctionFinishedCallback(
      ModelContext* model_context,
      const ToolInvocationToken& invocation_id,
      bool success,
      bool structured_result)
      : model_context_(model_context),
        invocation_id_(invocation_id),
        success_(success),
        structured_result_(structured_result) {}
  ~ToolFunctionFinishedCallback() override = default;

  void React(ScriptState* script_state, ScriptValue value) {
    if (!success_) {
      HandleFailure(script_state, value, /*is_tool_rejection=*/true);
      return;
    }
    if (structured_result_) {
      ReactWithStructuredResult(script_state, value);
    } else {
      ReactWithJSONResult(script_state, value);
    }
  }

  void Trace(Visitor* visitor) const override {
    ThenCallable<IDLAny, ToolFunctionFinishedCallback>::Trace(visitor);
    visitor->Trace(model_context_);
  }

 private:
  // Reports `value`, which the tool's execution fulfilled with, as JSON, which
  // every consumer of a tool with natural language properties gets.
  void ReactWithJSONResult(ScriptState* script_state, ScriptValue value) {
    // Serializing to JSON runs script, and fails for values that JSON can't
    // represent. See `SerializeToolResultToJSON()`. That script can also
    // detach this document, which `HandleFailure()` and `OnToolExecuted()`
    // tolerate: the browser then ignores the reply.
    v8::TryCatch try_catch(script_state->GetIsolate());
    String result = SerializeToolResultToJSON(script_state, value.V8Value());
    if (result.IsNull()) {
      CHECK(try_catch.HasCaught());
      HandleFailure(
          script_state,
          ScriptValue(script_state->GetIsolate(), try_catch.Exception()),
          /*is_tool_rejection=*/false);
      return;
    }
    model_context_->OnToolExecuted(invocation_id_, result);
  }

  // Reports `value`, which the tool's execution fulfilled with, as a structured
  // clone, which `Tool.execute()` deserializes in the caller's realm.
  void ReactWithStructuredResult(ScriptState* script_state, ScriptValue value) {
    v8::Isolate* isolate = script_state->GetIsolate();
    v8::TryCatch try_catch(isolate);
    // Serializing runs script (e.g., getters), and fails for values that can't
    // be cloned, like functions and DOM nodes.
    scoped_refptr<SerializedScriptValue> serialized =
        SerializedScriptValue::Serialize(
            isolate, value.V8Value(), SerializedScriptValue::SerializeOptions(),
            PassThroughException(isolate));
    if (try_catch.HasCaught()) {
      HandleFailure(script_state, ScriptValue(isolate, try_catch.Exception()),
                    /*is_tool_rejection=*/false);
      return;
    }
    // That script can also have detached this document, whose reply the
    // browser then ignores (it settles the call with an "AbortError").
    ExecutionContext* context = model_context_->GetExecutionContext();
    if (!context) {
      return;
    }
    // Values that can't leave an agent cluster, like a SharedArrayBuffer or a
    // WebAssembly.Module, can't cross the browser process either: a
    // `CloneableMessage` doesn't carry them, so the caller would deserialize
    // `null`. Fail here instead, where the tool's author can see why. The spec
    // lets a tool in the caller's agent cluster receive them, as
    // `postMessage()` does; this is a limitation of routing every call through
    // the browser.
    // TODO(crbug.com/599870740): Deliver them within an agent cluster.
    if (serialized->IsLockedToAgentCluster()) {
      HandleFailure(
          script_state,
          ScriptValue(isolate, V8ThrowDOMException::CreateOrEmpty(
                                   isolate, DOMExceptionCode::kDataCloneError,
                                   kLockedToAgentClusterErrorMessage)),
          /*is_tool_rejection=*/false);
      return;
    }
    model_context_->OnToolExecuted(
        invocation_id_, ToCloneableMessage(std::move(serialized), *context));
  }

  // `is_tool_rejection` is true when `value` is the reason the tool's
  // `execute()` callback rejected with, as opposed to an exception thrown while
  // serializing its fulfillment value.
  void HandleFailure(ScriptState* script_state,
                     ScriptValue value,
                     bool is_tool_rejection) {
    // Script that ran before this (e.g., a getter in the tool's result) can
    // have detached this document, whose reply the browser then ignores (it
    // settles the call with an "AbortError"), so there's nothing to report.
    ExecutionContext* context = model_context_->GetExecutionContext();
    if (!context) {
      return;
    }
    v8::Isolate* isolate = script_state->GetIsolate();
    v8::Local<v8::Message> message =
        v8::Exception::CreateMessage(isolate, value.V8Value());
    String message_text = ToCoreStringWithNullCheck(isolate, message->Get());
    if (message_text.empty()) {
      message_text = "Unknown error";
    }
    SourceLocation* location = CaptureSourceLocation(isolate, message, context);

    context->AddConsoleMessage(MakeGarbageCollected<ConsoleMessage>(
        mojom::blink::ConsoleMessageSource::kJavaScript,
        mojom::blink::ConsoleMessageLevel::kError,
        "WebMCP tool execution failed: " + message_text, location));

    // Forward the tool's rejection reason to the caller as a
    // `ToolExecutionError`. Platform failures, like an unserializable result,
    // keep rejecting the caller with an `OperationError`.
    std::optional<ToolRejection> rejection;
    if (is_tool_rejection && RuntimeEnabledFeatures::WebMCPv2Enabled(context)) {
      // Both steps run script, so compute them in spec order. That script can
      // detach this document, which is fine: nothing below needs its frame,
      // and the browser settles the call with an "AbortError" when the
      // document goes away, so it ignores the reply below.
      String rejection_message =
          ToolRejectionMessage(script_state, value.V8Value());
      scoped_refptr<SerializedScriptValue> rejection_reason =
          SerializeToolRejectionReason(script_state, value.V8Value());
      rejection.emplace(std::move(rejection_message),
                        std::move(rejection_reason),
                        context->GetSecurityOrigin()->IsolatedCopy(),
                        context->GetAgentClusterID());
    }

    model_context_->OnToolExecuted(
        invocation_id_, base::unexpected(std::make_pair(value, script_state)),
        std::move(rejection));
  }

  Member<ModelContext> model_context_;
  const ToolInvocationToken invocation_id_;
  const bool success_;
  const bool structured_result_;
};

class ModelContext::PendingWaitForToolsPromise final
    : public ThenCallable<IDLAny, PendingWaitForToolsPromise> {
 public:
  // `source_location` is where `waitForToolsUntil()` was called.
  PendingWaitForToolsPromise(
      ModelContext* model_context,
      scoped_refptr<base::SingleThreadTaskRunner> task_runner,
      SourceLocation* source_location)
      : model_context_(model_context),
        source_location_(source_location),
        expiry_timer_(std::move(task_runner),
                      this,
                      &PendingWaitForToolsPromise::OnExpiryTimerFired) {
    expiry_timer_.StartOneShot(kWaitForToolsPromiseExpiry, FROM_HERE);
  }

  void React(ScriptState*, ScriptValue) {
    expiry_timer_.Stop();
    model_context_->StopWaitingOnPromise(this);
  }

  void Trace(Visitor* visitor) const override {
    ThenCallable<IDLAny, PendingWaitForToolsPromise>::Trace(visitor);
    visitor->Trace(model_context_);
    visitor->Trace(source_location_);
    visitor->Trace(expiry_timer_);
  }

 private:
  void OnExpiryTimerFired(TimerBase*) {
    if (!model_context_->StopWaitingOnPromise(this) ||
        !model_context_->document_->IsActive()) {
      return;
    }
    model_context_->GetExecutionContext()->AddConsoleMessage(
        MakeGarbageCollected<ConsoleMessage>(
            mojom::blink::ConsoleMessageSource::kJavaScript,
            mojom::blink::ConsoleMessageLevel::kWarning,
            kWaitForToolsPromiseExpiredMessage, source_location_));
  }

  Member<ModelContext> model_context_;
  Member<SourceLocation> source_location_;
  HeapTaskRunnerTimer<PendingWaitForToolsPromise> expiry_timer_;
};

// static
bool ModelContext::IsDeclarativeWebMCPEnabled(const ExecutionContext* context) {
  return RuntimeEnabledFeatures::DeclarativeWebMCPEnabled(context) &&
         RuntimeEnabledFeatures::WebMCPEnabled(context);
}

ModelContext::ModelContext(Document& document)
    : document_(document),
      task_runner_(document.GetTaskRunner(TaskType::kUserInteraction)),
      script_tool_host_remote_(document.GetExecutionContext()),
      model_context_host_remote_(document.GetExecutionContext()),
      model_context_receiver_(this, document.GetExecutionContext()) {
  // Documents without a frame can share another document's execution context,
  // but must not bind to that document's browser host.
  if (!document.GetFrame()) {
    return;
  }
  // ModelContextHost is navigation-associated so updates to the tool set in the
  // browser are properly ordered with updates to the Document's navigation
  // lifecycle.
  document.GetFrame()->GetRemoteNavigationAssociatedInterfaces()->GetInterface(
      model_context_host_remote_.BindNewEndpointAndPassReceiver(task_runner_));
  model_context_host_remote_->BindModelContext(
      model_context_receiver_.BindNewEndpointAndPassRemote(task_runner_));
}

void ModelContext::ForEachNaturalLanguageTool(
    base::FunctionRef<void(const ToolData&)> func) const {
  for (const ToolData* tool_data : ListTools()) {
    if (tool_data->HasNaturalLanguageProperties()) {
      func(*tool_data);
    }
  }
}

ScriptPromise<IDLUndefined> ModelContext::RegisterTool(
    ScriptState* script_state,
    ToolManagerTool* tool,
    const Vector<String>& exposed_to,
    const Vector<String>& composition_under_ancestors,
    AbortSignal* signal) {
  const String& name = tool->name();
  if (DOMException* exception = CheckCanRegisterTool(name)) {
    return ScriptPromise<IDLUndefined>::RejectWithDOMException(script_state,
                                                               exception);
  }

  if (!tool->hasNaturalLanguageProperties()) {
    return FinishRegisteringTool(script_state, name,
                                 /*natural_language_properties=*/nullptr,
                                 /*input_schema_for_validation=*/nullptr,
                                 tool->execute(), exposed_to,
                                 composition_under_ancestors, signal);
  }

  const NaturalLanguageProperties* natural_language_properties =
      tool->naturalLanguageProperties();
  if (StripLeadingAndTrailingHtmlSpaces(
          natural_language_properties->description())
          .empty()) {
    return ScriptPromise<IDLUndefined>::RejectWithDOMException(
        script_state,
        MakeGarbageCollected<DOMException>(DOMExceptionCode::kInvalidStateError,
                                           "Description is required"));
  }

  std::optional<SerializedSchema> input_schema = SerializeSchema(
      script_state, PassThroughException(script_state->GetIsolate()),
      natural_language_properties->inputSchema(), "input schema");
  if (!input_schema) {
    // Exception already thrown by `SerializeSchema()`.
    return EmptyPromise();
  }

  // TODO(crbug.com/548055072): Check the `outputSchema` too, with the CL that
  // validates tool output against it.
  const String output_schema = StringifyAndValidateInputIsJSONObject(
      script_state, PassThroughException(script_state->GetIsolate()),
      natural_language_properties->outputSchema(), "output schema");
  if (!output_schema) {
    // Exception already thrown by `StringifyAndValidateInputIsJSONObject()`.
    return EmptyPromise();
  }

  if (DOMException* exception = RecheckCanRegisterTool(name)) {
    return ScriptPromise<IDLUndefined>::RejectWithDOMException(script_state,
                                                               exception);
  }

  // Check the `inputSchema` against the subset of JSON Schema that WebMCP
  // supports. This reads its parsed serialization, rather than the object that
  // script passed in, so it checks exactly the schema that agents see, and
  // runs no script.
  auto compiled_input_schema =
      ToolSchema::Compile(script_state->GetIsolate(), *input_schema->value,
                          ToolSchema::RootRequirement::kObjectType);
  if (!compiled_input_schema.has_value()) {
    return RejectWithInvalidSchema(script_state, "inputSchema",
                                   compiled_input_schema.error());
  }

  auto mojo_natural_language_properties =
      mojom::blink::NaturalLanguageProperties::New();
  // If `title` is not provided, the null string is treated as a nullable
  // member by mojo.
  mojo_natural_language_properties->title =
      natural_language_properties->hasTitle()
          ? natural_language_properties->title()
          : String();
  mojo_natural_language_properties->description =
      natural_language_properties->description();
  mojo_natural_language_properties->input_schema = input_schema->json;
  mojo_natural_language_properties->output_schema = output_schema;
  if (natural_language_properties->hasAnnotations()) {
    mojo_natural_language_properties->annotations =
        ToMojoAnnotations(*natural_language_properties->annotations());
  }
  return FinishRegisteringTool(script_state, name,
                               std::move(mojo_natural_language_properties),
                               compiled_input_schema.value(), tool->execute(),
                               exposed_to, composition_under_ancestors, signal);
}

ScriptPromise<IDLUndefined> ModelContext::LegacyRegisterTool(
    ScriptState* script_state,
    ModelContextTool* tool,
    const Vector<String>& exposed_to,
    AbortSignal* signal) {
  const String& name = tool->name();
  if (DOMException* exception = CheckCanRegisterTool(name)) {
    return ScriptPromise<IDLUndefined>::RejectWithDOMException(script_state,
                                                               exception);
  }

  if (StripLeadingAndTrailingHtmlSpaces(tool->description()).empty()) {
    return ScriptPromise<IDLUndefined>::RejectWithDOMException(
        script_state,
        MakeGarbageCollected<DOMException>(DOMExceptionCode::kInvalidStateError,
                                           "Description is required"));
  }

  // Unlike `ToolManager`'s, legacy tools' schemas are optional.
  String input_schema;
  if (tool->hasInputSchema()) {
    input_schema = StringifyAndValidateInputIsJSONObject(
        script_state, PassThroughException(script_state->GetIsolate()),
        tool->inputSchema(), "input schema");
    if (!input_schema) {
      // Exception already thrown by `StringifyAndValidateInputIsJSONObject()`.
      return EmptyPromise();
    }
  }

  String output_schema;
  if (tool->hasOutputSchema()) {
    output_schema = StringifyAndValidateInputIsJSONObject(
        script_state, PassThroughException(script_state->GetIsolate()),
        tool->outputSchema(), "output schema");
    if (!output_schema) {
      // Exception already thrown by `StringifyAndValidateInputIsJSONObject()`.
      return EmptyPromise();
    }
  }

  if (DOMException* exception = RecheckCanRegisterTool(name)) {
    return ScriptPromise<IDLUndefined>::RejectWithDOMException(script_state,
                                                               exception);
  }

  auto natural_language_properties =
      mojom::blink::NaturalLanguageProperties::New();
  // If `title` is not provided, the null string is treated as a nullable
  // member by mojo.
  natural_language_properties->title =
      tool->hasTitle() ? tool->title() : String();
  natural_language_properties->description = tool->description();
  natural_language_properties->input_schema = input_schema;
  natural_language_properties->output_schema = output_schema;
  return FinishRegisteringTool(
      script_state, name, std::move(natural_language_properties),
      /*input_schema_for_validation=*/nullptr, tool->execute(), exposed_to,
      // `document.modelContext` tools can be composed under any ancestor.
      /*composition_under_ancestors=*/{"*"}, signal);
}

DOMException* ModelContext::CheckCanRegisterTool(const String& name) const {
  if (!document_->IsActive()) {
    return MakeGarbageCollected<DOMException>(
        DOMExceptionCode::kInvalidStateError, kInactiveDocumentErrorMessage);
  }

  if (FindToolDataByName(name)) {
    return MakeGarbageCollected<DOMException>(
        DOMExceptionCode::kInvalidStateError, "Duplicate tool name");
  }

  if (!IsValidScriptToolName(name.Utf8())) {
    return MakeGarbageCollected<DOMException>(
        DOMExceptionCode::kInvalidStateError, "Invalid tool name");
  }

  return nullptr;
}

DOMException* ModelContext::RecheckCanRegisterTool(const String& name) const {
  // Serializing the tool's schemas can run script that makes the document
  // inactive, for example by removing its iframe. The rest of registration
  // requires an active document (e.g., it uses `model_context_host_remote_`),
  // so check again.
  if (!document_->IsActive()) {
    return MakeGarbageCollected<DOMException>(
        DOMExceptionCode::kInvalidStateError, kInactiveDocumentErrorMessage);
  }

  // Likewise, that script could have registered a tool with the same name, so
  // check for a duplicate again. Otherwise, the browser would receive two tools
  // with the same name from this document, and kill the renderer.
  if (FindToolDataByName(name)) {
    return MakeGarbageCollected<DOMException>(
        DOMExceptionCode::kInvalidStateError, "Duplicate tool name");
  }

  return nullptr;
}

ScriptPromise<IDLUndefined> ModelContext::FinishRegisteringTool(
    ScriptState* script_state,
    const String& name,
    mojom::blink::NaturalLanguagePropertiesPtr natural_language_properties,
    const ToolSchema* input_schema_for_validation,
    V8ToolExecuteCallback* execute,
    const Vector<String>& exposed_to,
    const Vector<String>& composition_under_ancestors,
    AbortSignal* signal) {
  auto* resolver =
      MakeGarbageCollected<ScriptPromiseResolver<IDLUndefined>>(script_state);
  ScriptPromise promise = resolver->Promise();

  if (signal && signal->aborted()) {
    resolver->Reject(signal->reason(script_state));
    return promise;
  }

  std::optional<OriginList> exposed_origins =
      ParseScriptToolOriginList(exposed_to);
  if (!exposed_origins) {
    resolver->RejectWithDOMException(
        DOMExceptionCode::kSecurityError,
        "Only secure origins are allowed in the exposedToOrigins list.");
    return promise;
  }

  mojom::blink::CompositionUnderAncestorsPtr composition =
      ToCompositionUnderAncestors(composition_under_ancestors);
  if (!composition) {
    resolver->RejectWithDOMException(DOMExceptionCode::kSecurityError,
                                     "Only secure origins are allowed in the "
                                     "composedUnderAncestorOrigins list.");
    return promise;
  }

  // Mint the tool's identity up-front, so that the unregistration abort
  // algorithm below can be bound to this specific tool.
  const ScriptToolToken tool_id;

  AbortSignal::AlgorithmHandle* abort_handle = nullptr;
  if (signal) {
    CHECK(!signal->aborted());

    // Grab the `AlgorithmHandle` and tie its lifetime to `ToolData` farther
    // below.
    abort_handle =
        signal->AddAlgorithm(MakeGarbageCollected<ToolUnregisterAbortAlgorithm>(
            this, tool_id, resolver, signal));
  }

  auto script_tool = mojom::blink::ScriptTool::New();
  script_tool->tool_id = tool_id;
  script_tool->name = name;
  script_tool->natural_language_properties =
      std::move(natural_language_properties);

  auto* tool_data = MakeGarbageCollected<ToolData>(
      base::PassKey<ModelContext>(), std::move(script_tool),
      /*v8_tool_function=*/execute,
      CaptureSourceLocation(ExecutionContext::From(script_state)), abort_handle,
      input_schema_for_validation);

  tool_map_.insert(tool_id, tool_data);
  model_context_host_remote_->RegisterScriptTool(
      tool_data->ScriptTool().Clone(), std::move(*exposed_origins),
      std::move(composition),
      blink::BindOnce(
          [](ScriptPromiseResolver<IDLUndefined>* resolver) {
            resolver->Resolve();
          },
          WrapPersistent(resolver)));

  // DevTools only shows tools with natural language properties.
  if (tool_data->HasNaturalLanguageProperties()) {
    probe::WebMCPToolAdded(document_, *tool_data);
  }
  MaybeRecordToolCount();

  return promise;
}

void ModelContext::UnregisterTool(const ScriptToolToken& tool_id) {
  // The tool must still be registered:
  //  - An imperative tool's `AbortSignal` aborts at most once, and nothing
  //    else unregisters imperative tools.
  //  - A form only holds onto a declarative tool that was successfully
  //    registered with the `ModelContext` of its document, and unregisters it
  //    from that same `ModelContext`.
  auto it = tool_map_.find(tool_id);
  CHECK(it != tool_map_.end());

  if (it->value->HasNaturalLanguageProperties()) {
    probe::WebMCPToolRemoved(document_, *it->value);
  }
  tool_map_.erase(it);
  // An inactive document (e.g., one whose frame was removed) has no browser
  // host to notify: its `model_context_host_remote_` is reset when its
  // execution context is destroyed. This is reachable, e.g., by aborting an
  // imperative tool's `AbortSignal` after the registering document's iframe is
  // removed, or by removing a declarative tool's form from a removed iframe's
  // document, e.g., to adopt it into another document.
  if (document_->IsActive()) {
    model_context_host_remote_->UnregisterScriptTool(tool_id);
  }
}

void ModelContext::WaitForToolsUntil(ScriptState* script_state,
                                     ScriptPromise<IDLAny> promise,
                                     ExceptionState& exception_state) {
  if (!document_->IsActive()) {
    exception_state.ThrowDOMException(DOMExceptionCode::kInvalidStateError,
                                      kInactiveDocumentErrorMessage);
    return;
  }

  // An already-settled promise has nothing to wait for.
  if (promise.V8Promise()->State() != v8::Promise::kPending) {
    promise.MarkAsHandled();
    return;
  }

  if (pending_wait_for_tools_.empty()) {
    model_context_host_remote_->SetScriptToolsReady(/*ready=*/false);
  }
  auto* pending = MakeGarbageCollected<PendingWaitForToolsPromise>(
      this, task_runner_,
      CaptureSourceLocation(document_->GetExecutionContext()));
  pending_wait_for_tools_.insert(pending);
  promise.Then(script_state, pending, pending);
}

bool ModelContext::StopWaitingOnPromise(PendingWaitForToolsPromise* pending) {
  auto it = pending_wait_for_tools_.find(pending);
  if (it == pending_wait_for_tools_.end()) {
    return false;
  }
  pending_wait_for_tools_.erase(it);
  if (pending_wait_for_tools_.empty() && document_->IsActive()) {
    model_context_host_remote_->SetScriptToolsReady(/*ready=*/true);
  }
  return true;
}

void ModelContext::OnToolFailed(ToolExecutedWithPayloadCallback callback,
                                const ToolInvocationToken& invocation_id,
                                ScriptToolError&& error,
                                bool is_natural_language_tool) {
  if (is_natural_language_tool) {
    probe::WebMCPToolFailed(document_, error, invocation_id,
                            /*exception=*/std::nullopt);
  }
  task_runner_->PostTask(
      FROM_HERE,
      blink::BindOnce(std::move(callback), base::unexpected(std::move(error))));
}

std::optional<ScriptToolToken> ModelContext::FindNaturalLanguageTool(
    const mojom::blink::ScriptToolSelector& tool) const {
  const ToolData* tool_data = tool.is_id()
                                  ? FindToolDataById(tool.get_id())
                                  : FindToolDataByName(tool.get_name());
  if (!tool_data || !tool_data->HasNaturalLanguageProperties()) {
    return std::nullopt;
  }
  return tool_data->Id();
}

bool ModelContext::ExecuteNaturalLanguageTool(
    ToolInvocationToken invocation_id,
    const ScriptToolToken& tool_id,
    const String& input_arguments,
    NaturalLanguageToolExecutedCallback callback) {
  // Callers only learn the ids of tools with natural language properties. If
  // the tool is no longer registered, `ExecuteToolInternal()` reports the
  // failure.
  const ToolData* tool_data = FindToolDataById(tool_id);
  CHECK(!tool_data || tool_data->HasNaturalLanguageProperties());
  mojom::blink::NaturalLanguagePropertiesPtr natural_language_properties =
      tool_data ? tool_data->ScriptTool().natural_language_properties.Clone()
                : nullptr;
  return ExecuteToolInternal(
      invocation_id, tool_id, input_arguments,
      ToJSONResultCallback(blink::BindOnce(
          std::move(callback), std::move(natural_language_properties))));
}

bool ModelContext::ExecuteNaturalLanguageToolByName(
    ToolInvocationToken invocation_id,
    const String& name,
    const String& input_arguments,
    NaturalLanguageToolExecutedCallback callback) {
  if (std::optional<ScriptToolToken> tool_id = FindNaturalLanguageTool(
          *mojom::blink::ScriptToolSelector::NewName(name))) {
    return ExecuteNaturalLanguageTool(invocation_id, *tool_id, input_arguments,
                                      std::move(callback));
  }
  probe::WebMCPToolExecuted(document_, name, /*tool_id=*/std::nullopt,
                            input_arguments, invocation_id);
  OnToolFailed(
      ToJSONResultCallback(blink::BindOnce(
          std::move(callback), mojom::blink::NaturalLanguagePropertiesPtr())),
      invocation_id,
      ScriptToolError(ScriptToolErrorCode::kInvalidToolName,
                      StrCat({"Tool not found: ", name})),
      /*is_natural_language_tool=*/true);
  return false;
}

bool ModelContext::ExecuteToolInternal(
    ToolInvocationToken invocation_id,
    const ScriptToolToken& tool_id,
    ToolPayload input,
    ToolExecutedWithPayloadCallback tool_executed_cb) {
  // Tools with natural language properties take JSON, and only they are
  // reported to DevTools.
  const bool is_natural_language_tool = std::holds_alternative<String>(input);
  const String input_arguments =
      is_natural_language_tool ? std::get<String>(input) : String();
  CHECK(document_->GetFrame());
  // Creating the AbortController via the main world's ScriptState is safe even
  // when tool callbacks execute in an isolated world, since DOM objects belong
  // to the shared ExecutionContext and V8 wrappers are created on demand in the
  // callback's world.
  ScriptState* script_state = ToScriptStateForMainWorld(document_->GetFrame());
  CHECK(script_state->ContextIsValid());
  AbortController* abort_controller = nullptr;
  {
    ScriptState::Scope scope(script_state);
    abort_controller = AbortController::Create(script_state);
  }
  CHECK(abort_controller);

  // Look the tool's name up before the probe below, so that DevTools reports
  // the name.
  auto it = tool_map_.find(tool_id);
  if (it == tool_map_.end()) {
    // There's no name to report for a tool we can't find, so the probe only
    // gets the id. DevTools is trusted with the id, but the error message
    // below is surfaced to the `executeTool()` caller, and the id is not
    // web-exposed, so keep the message generic.
    if (is_natural_language_tool) {
      probe::WebMCPToolExecuted(document_, /*name=*/String(), tool_id,
                                input_arguments, invocation_id);
    }
    OnToolFailed(std::move(tool_executed_cb), invocation_id,
                 ScriptToolError(ScriptToolErrorCode::kInvalidToolName,
                                 "The tool is no longer registered."),
                 is_natural_language_tool);
    return false;
  }

  const String name = it->value->Name();
  CHECK_EQ(it->value->HasNaturalLanguageProperties(), is_natural_language_tool);
  // DevTools only shows tools with natural language properties.
  if (is_natural_language_tool) {
    probe::WebMCPToolExecuted(document_, name, tool_id, input_arguments,
                              invocation_id);
  }

  if (V8ToolExecuteCallback* v8_tool_function =
          it->value->GetV8ToolExecuteCallback()) {
    if (!ExecuteV8Tool(v8_tool_function, invocation_id, tool_id, name,
                       std::move(input), it->value->InputSchemaForValidation(),
                       abort_controller, /*is_resumed=*/false,
                       std::move(tool_executed_cb))) {
      return false;
    }
  } else {
    // Declarative tools always have natural language properties.
    CHECK(is_natural_language_tool);
    ExecuteDeclarativeTool(it->value->DeclarativeTool(), invocation_id, tool_id,
                           input_arguments, abort_controller,
                           std::move(tool_executed_cb));
  }

  // Fire the `toolactivated` event *after* activating the tool, but potentially
  // *before* the tool call finishes. Importantly, if the tool is a declarative
  // WebMCP tool, the form will be filled out synchronously above in
  // ExecuteDeclarativeTool(), so by the time the event is fired, the form will
  // be populated.
  // This is a synchronous, non-cancelable event.
  DispatchToolActivatedEvent(name);

  return true;
}

bool ModelContext::CancelTool(ToolInvocationToken invocation_id) {
  CHECK(document_->IsActive());

  // It's possible for `invocation_id` to not match any pending execution, for
  // example, if the tool execution finishes before a tool caller's signal to
  // cancel execution comes in.
  auto it = pending_executions_.find(invocation_id);
  if (it == pending_executions_.end()) {
    return false;
  }
  String tool_name = it->value->tool_name;
  std::optional<ScriptToolToken> tool_id = it->value->tool_id;

  // It's possible that `invocation_id` matches an existing ID in
  // `pending_executions_`, but that `tool_id` is not found in `tool_map_`.
  // This can only happen for imperative tools. Consider this race:
  //   1. The caller document of an imperative tool aborts its execution. This
  //      sends an IPC to this method.
  //   2. Before this method runs, the tool is unregistered. Imperative tool
  //      unregistration synchronously removes the tool from `tool_map_`,
  //      but leaves pending executions in `pending_executions_`. Pending
  //      executions are cleaned up asynchronously in an IPC sent by the
  //      unregistration flow.
  //   3. This method finally runs, which finds a pending execution, but no
  //      registered tool. The imperative path below can proceed OK!
  //
  // Note that this kind of `tool_id` and `pending_executions_` desync cannot
  // happen for declarative tools. Whenever a declarative tool is unregistered,
  // it immediately invokes its `done_callback_` which removes the entry from
  // `pending_executions_`, and removes the tool from `tool_map_` at the same
  // time.
  auto tool_it = tool_id ? tool_map_.find(*tool_id) : tool_map_.end();
  if (tool_it != tool_map_.end() && tool_it->value->DeclarativeTool()) {
    // For declarative tools, we can forcefully cancel the internal state
    // machine and make the declarative tool "resolve" with an error. This will
    // synchronously run the `HTMLFormMcpTool::done_callback_`, which handles
    // removing the execution from `pending_executions_`.
    tool_it->value->DeclarativeTool()->CancelTool();
    CHECK(!pending_executions_.Contains(invocation_id));
  } else {
    // For imperative tools, we cannot forcefully reject the Promise that the
    // tool returned. Instead, we remove the pending execution, manually run its
    // callback to notify the browser of cancellation, and abort the signal that
    // the tool execution function is observing. When the tool's returned
    // Promise eventually settles, it will be safely ignored.
    PendingExecution* pending_execution =
        pending_executions_.Take(invocation_id);
    CHECK(pending_execution);
    CHECK(pending_execution->abort_controller);
    CHECK(pending_execution->callback);

    ScriptState* script_state =
        ToScriptStateForMainWorld(document_->GetFrame());
    if (script_state && script_state->ContextIsValid()) {
      ScriptState::Scope scope(script_state);
      pending_execution->abort_controller->abort(script_state);
    }

    // This invokes a DevTools probe which can enter script and detach the
    // document.
    OnToolFailed(std::move(pending_execution->callback), invocation_id,
                 ScriptToolError(ScriptToolErrorCode::kToolCancelled),
                 pending_execution->is_natural_language_tool);
  }

  // Dispatch the synchronous toolcancel event for both types of tools.
  DispatchToolCancelEvent(tool_name);

  return true;
}

void ModelContext::GetCrossDocumentScriptToolResult(
    const ToolInvocationToken& invocation_id,
    CrossDocumentScriptToolResultCallback result_callback) {
  if (document_->HasFinishedParsing()) {
    String result = ComputeScriptToolResult(*document_);
    probe::WebMCPToolResponded(document_, result, invocation_id);
    std::move(result_callback).Run(result);
    return;
  }

  cross_document_result_callbacks_.push_back(blink::BindOnce(
      [](CrossDocumentScriptToolResultCallback original_callback,
         const ToolInvocationToken& invocation_id, Document* document,
         String result) {
        probe::WebMCPToolResponded(document, result, invocation_id);
        std::move(original_callback).Run(result);
      },
      std::move(result_callback), invocation_id,
      WrapPersistent(document_.Get())));
}

void ModelContext::DidFinishParsing() {
  if (cross_document_result_callbacks_.empty()) {
    return;
  }

  auto result = ComputeScriptToolResult(*document_);
  for (auto& callback : cross_document_result_callbacks_) {
    std::move(callback).Run(result);
  }
  cross_document_result_callbacks_.clear();
}

// This overload is used for declaratively-created WebMCP tools. It passes
// the input argument JSON string to the corresponding <form> object, and
// submits the form. The result comes back one of two ways:
//   - if the form `submit` event is not preventDefaulted, then the browser
//     marks the navigation as coming from an agent-initiated submission. The
//     renderer for the navigated page will then look for a <script> with the
//     agent response type, and pass its contents back to OnToolExecuted().
//   - if the form `submit` event is preventDefaulted, and the
//     respondWith() function is called on the event, the passed Promise
//     will contain the response, once it resolves. (If the event is prevented,
//     but respondWith() isn't called, an error is reported back to the agent.)
void ModelContext::ExecuteDeclarativeTool(
    DeclarativeWebMCPTool* tool,
    ToolInvocationToken invocation_id,
    const ScriptToolToken& tool_id,
    const String& input_arguments,
    AbortController* abort_controller,
    ToolExecutedWithPayloadCallback tool_executed_cb) {
  CHECK(abort_controller);

  std::optional<scheduler::TaskAttributionTracker::TaskScope> task_scope;
  if (auto* tracker = document_->GetAgent().isolate()
                          ? scheduler::TaskAttributionTracker::From(
                                document_->GetAgent().isolate())
                          : nullptr) {
    task_scope = tracker->SetTaskStateVariable(
        MakeGarbageCollected<ScriptToolContext>(invocation_id));
  }

  pending_executions_.insert(
      invocation_id, MakeGarbageCollected<PendingExecution>(
                         tool->ToolName(), tool_id, std::move(tool_executed_cb),
                         abort_controller, /*is_resumed=*/false,
                         /*is_natural_language_tool=*/true));

  tool->ExecuteTool(
      invocation_id, input_arguments,
      blink::BindOnce(
          [](Document* document, ToolInvocationToken invocation_id,
             base::expected<String, ScriptToolError> result) {
            CHECK(document);
            ModelContext* model_context =
                ModelContextSupplement::modelContext(*document);
            CHECK(model_context);
            if (result.has_value()) {
              // A null string indicates a cross-document navigation, in which
              // case we don't want to emit a toolResponded event here. The
              // new document will handle the response.
              if (!result->IsNull()) {
                probe::WebMCPToolResponded(document, *result, invocation_id);
              }
            } else {
              probe::WebMCPToolFailed(document, result.error(), invocation_id,
                                      /*exception=*/std::nullopt);
            }
            PendingExecution* pending_execution =
                model_context->pending_executions_.Take(invocation_id);
            if (pending_execution) {
              std::move(pending_execution->callback)
                  .Run(base::expected<ToolPayload, ScriptToolError>(
                      std::move(result)));
            }
          },
          WrapWeakPersistent(document_.Get()), invocation_id));
}

// This overload is used for JS-provided tool functions. It converts `input` to
// an object, calls the function, receives a Promise, waits for the promise to
// resolve, serializes the result the same way that `input` was (as JSON, or as
// a structured clone), and passes it to OnToolExecuted().
bool ModelContext::ExecuteV8Tool(
    V8ToolExecuteCallback* tool_function,
    ToolInvocationToken invocation_id,
    std::optional<ScriptToolToken> tool_id,
    const String& name,
    ToolPayload input,
    const ToolSchema* input_schema_for_validation,
    AbortController* abort_controller,
    bool is_resumed,
    ToolExecutedWithPayloadCallback tool_executed_cb) {
  UseCounter::Count(document_, WebFeature::kModelContextExecuteImperativeTool);
  CHECK(abort_controller);
  const bool is_natural_language_tool = std::holds_alternative<String>(input);

  ScriptState* script_state = tool_function->CallbackRelevantScriptState();
  ScriptState::Scope scope(script_state);
  v8::Isolate* isolate = script_state->GetIsolate();
  v8::TryCatch try_catch(isolate);

  const bool structured = !is_natural_language_tool;
  ScriptObject script_object;
  if (structured) {
    // `Tool.execute()` only sends objects, so a deserialized value that isn't
    // one can only come from a misbehaving renderer.
    v8::Local<v8::Value> value = DeserializeCloneableMessage(
        script_state, std::get<BlinkCloneableMessage>(input));
    if (!value.IsEmpty() && value->IsObject()) {
      script_object = ScriptObject(isolate, value);
    }
  } else {
    script_object =
        JSONStringToScriptObject(script_state, std::get<String>(input));
  }
  ScriptValue script_value = script_object;

  if (try_catch.HasCaught() || script_value.IsEmpty()) {
    // For structured input, the browser reports this to the caller as a
    // "DataCloneError" (see `ExecuteRemoteScriptToolError`).
    OnToolFailed(
        std::move(tool_executed_cb), invocation_id,
        ScriptToolError(ScriptToolErrorCode::kInvalidInputArguments,
                        structured ? "Failed to deserialize input arguments"
                                   : "Failed to parse input arguments"),
        is_natural_language_tool);
    return false;
  }

  // Validate exactly the value that `tool_function` would be invoked with, so
  // that the two can never disagree about what the input is.
  if (input_schema_for_validation) {
    CHECK(!structured);
    Vector<ToolSchema::ValidationError> errors =
        input_schema_for_validation->Validate(script_state,
                                              script_value.V8Value());
    if (!errors.empty()) {
      const String details = ToolSchema::FormatValidationErrors(errors);
      GetExecutionContext()->AddConsoleMessage(
          MakeGarbageCollected<ConsoleMessage>(
              mojom::blink::ConsoleMessageSource::kJavaScript,
              mojom::blink::ConsoleMessageLevel::kWarning,
              StrCat({"WebMCP: The tool \"", name,
                      "\" was not executed, because its input does not match "
                      "its inputSchema: ",
                      details})));
      OnToolFailed(
          std::move(tool_executed_cb), invocation_id,
          ScriptToolError(ScriptToolErrorCode::kInvalidInputArguments,
                          StrCat({"Input arguments do not match the tool's "
                                  "inputSchema: ",
                                  details})),
          is_natural_language_tool);
      return false;
    }
  }

  std::optional<scheduler::TaskAttributionTracker::TaskScope> task_scope;
  if (auto* tracker =
          scheduler::TaskAttributionTracker::From(script_state->GetIsolate())) {
    task_scope = tracker->SetTaskStateVariable(
        MakeGarbageCollected<ScriptToolContext>(invocation_id));
  }

  // Insert into `pending_executions_` before invoking `tool_function` so that
  // synchronous calls to `options.invocation.requestToken()` inside the
  // callback can find the active execution.
  pending_executions_.insert(
      invocation_id,
      MakeGarbageCollected<PendingExecution>(
          name, tool_id, std::move(tool_executed_cb), abort_controller,
          is_resumed, is_natural_language_tool));

  ToolExecuteCallbackOptions* execute_options =
      ToolExecuteCallbackOptions::Create();
  execute_options->setSignal(abort_controller->signal());
  if (RuntimeEnabledFeatures::WebMCPContinuationsEnabled(
          GetExecutionContext())) {
    execute_options->setInvocation(
        MakeGarbageCollected<ModelContextToolInvocation>(this, invocation_id));
  }
  v8::Maybe<ScriptPromise<IDLAny>> maybe_result =
      tool_function->Invoke(nullptr, std::move(script_object), execute_options);

  ScriptPromise<IDLAny> result;
  // If the callback couldn't be run for some reason, treat it as an empty
  // promise rejected with an abort exception.
  if (maybe_result.IsNothing()) {
    result = ScriptPromise<IDLAny>::RejectWithDOMException(
        script_state, MakeGarbageCollected<DOMException>(
                          DOMExceptionCode::kAbortError, kAbortErrorMessage));
  } else {
    result = maybe_result.FromJust();
  }

  result.Then(script_state,
              MakeGarbageCollected<ToolFunctionFinishedCallback>(
                  this, invocation_id, true, structured),
              MakeGarbageCollected<ToolFunctionFinishedCallback>(
                  this, invocation_id, false, structured));
  return true;
}

bool ModelContext::RegisterDeclarativeTool(
    DeclarativeWebMCPTool* declarative_tool) {
  // The form code must ensure the document has a frame before calling this.
  // Frameless documents do not have a bound ModelContextHost.
  if (FindToolDataByName(declarative_tool->ToolName())) {
    return false;
  }

  if (!IsValidScriptToolName(declarative_tool->ToolName().Utf8())) {
    return false;
  }
  UseCounter::Count(document_,
                    WebFeature::kModelContextRegisterDeclarativeTool);

  const ScriptToolToken& tool_id = declarative_tool->ToolId();

  auto script_tool = mojom::blink::ScriptTool::New();
  script_tool->tool_id = tool_id;
  script_tool->name = declarative_tool->ToolName();
  script_tool->natural_language_properties =
      mojom::blink::NaturalLanguageProperties::New();
  script_tool->natural_language_properties->description =
      declarative_tool->ToolDescription();
  script_tool->natural_language_properties->title =
      declarative_tool->ToolTitle();
  script_tool->natural_language_properties->input_schema =
      declarative_tool->ComputeInputSchema();

  auto* tool_data = MakeGarbageCollected<ToolData>(
      base::PassKey<ModelContext>(), std::move(script_tool), declarative_tool);

  tool_map_.insert(tool_id, tool_data);
  model_context_host_remote_->RegisterScriptTool(
      tool_data->ScriptTool().Clone(),
      /*exposed_origins=*/Vector<scoped_refptr<const SecurityOrigin>>(),
      // Like `document.modelContext` tools, declarative tools can be composed
      // under any ancestor.
      mojom::blink::CompositionUnderAncestors::NewScope(
          mojom::blink::ScriptToolsAllowedOrigins::kAll),
      base::DoNothing());
  probe::WebMCPToolAdded(document_, *tool_data);
  MaybeRecordToolCount();
  return true;
}

void ModelContext::OnToolExecuted(
    const ToolInvocationToken& invocation_id,
    base::expected<ToolPayload, std::pair<ScriptValue, ScriptState*>> result,
    std::optional<ToolRejection> rejection) {
  PendingExecution* pending_execution = pending_executions_.Take(invocation_id);
  if (!pending_execution) {
    return;
  }
  CHECK(pending_execution->callback);

  // TODO(crbug.com/582206288): If this execution minted a continuation token,
  // report the handoff to DevTools instead of this step's own result, which is
  // not the final result of the tool call.
  if (result.has_value()) {
    CHECK(!rejection);
    if (pending_execution->is_natural_language_tool) {
      // Tools with natural language properties have JSON results.
      probe::WebMCPToolResponded(document_, std::get<String>(result.value()),
                                 invocation_id);
    }
    std::move(pending_execution->callback).Run(std::move(result).value());
  } else {
    ScriptToolError error(ScriptToolErrorCode::kToolInvocationFailed);
    error.rejection = std::move(rejection);
    if (pending_execution->is_natural_language_tool) {
      probe::WebMCPToolFailed(document_, error, invocation_id, result.error());
    }
    std::move(pending_execution->callback).Run(base::unexpected(error));
  }
}

void ModelContext::MaybeRecordToolCount() {
  if (!will_record_tool_count_) {
    will_record_tool_count_ = true;
    task_runner_->PostDelayedTask(
        FROM_HERE,
        blink::BindOnce(
            [](ModelContext* context) {
              if (context) {
                base::UmaHistogramCounts100(
                    "Blink.ModelContext.DelayedToolCount",
                    context->tool_map_.size());
              }
            },
            WrapWeakPersistent(this)),
        base::Seconds(10));
  }
}

void ModelContext::PauseExecution() {
  // The form code must ensure the document is active before calling this.
  // Pausing execution requires a browser connection for the document's frame.
  if (!script_tool_host_remote_.is_bound()) {
    document_->GetExecutionContext()->GetBrowserInterfaceBroker().GetInterface(
        script_tool_host_remote_.BindNewPipeAndPassReceiver(task_runner_));
  }
  script_tool_host_remote_->PauseExecution();
}

void ModelContext::SetObservedFrameTokens(
    Vector<FrameToken> observed_frame_tokens) {
  if (document_->IsActive()) {
    model_context_host_remote_->SetObservedFrameTokens(
        std::move(observed_frame_tokens));
  }
}

void ModelContext::NotifyToolChange() {
  if (DOMModelContext* dom_model_context =
          ModelContextSupplement::DOMModelContextIfExists(*document_)) {
    dom_model_context->DispatchEvent(
        *Event::Create(event_type_names::kToolchange));
  }
}

void ModelContext::NotifyObservedScriptToolsChanged(
    const FrameToken& observed_frame_token,
    Vector<mojom::blink::ExposedScriptToolPtr> tools) {
  if (!document_->IsActive() || !document_->domWindow()) {
    return;
  }
  // The browser only notifies tokens sent with `SetObservedFrameTokens()`,
  // which only the manager calls. The manager is a supplement of the window,
  // so it outlives this document when the window is reused for a new one.
  CHECK_DEREF(ToolSourceManager::FromIfExists(*document_->domWindow()))
      .OnObservedFrameToolsChanged(observed_frame_token, std::move(tools));
}

void ModelContext::ExecuteScriptTool(const ToolInvocationToken& invocation_id,
                                     const ScriptToolToken& tool_id,
                                     mojom::blink::ScriptToolDataPtr input,
                                     ExecuteScriptToolCallback callback) {
  // The browser only routes JSON input to tools with natural language
  // properties, and structured input to other tools.
  ToolPayload payload = input->is_json()
                            ? ToolPayload(input->get_json())
                            : ToolPayload(std::move(input->get_structured()));
  ExecuteToolInternal(
      invocation_id, tool_id, std::move(payload),
      blink::BindOnce(
          [](ExecuteScriptToolCallback callback,
             base::expected<ToolPayload, ScriptToolError> result) {
            if (result.has_value()) {
              std::move(callback).Run(
                  ToScriptToolData(std::move(result).value()), std::nullopt,
                  nullptr);
              return;
            }
            mojom::blink::ScriptToolRejectionPtr rejection;
            if (result.error().rejection) {
              const ToolRejection& tool_rejection = *result.error().rejection;
              rejection = mojom::blink::ScriptToolRejection::New();
              rejection->message = tool_rejection.message;
              if (tool_rejection.reason) {
                // Mirrors `BroadcastChannel::PostMessageInternal()`.
                BlinkCloneableMessage reason;
                reason.message = tool_rejection.reason;
                reason.sender_origin = tool_rejection.sender_origin;
                reason.sender_agent_cluster_id =
                    tool_rejection.sender_agent_cluster_id;
                // Currently false while `SerializeToolRejectionReason()`
                // rejects agent-cluster-locked values (crbug.com/599870740).
                reason.locked_to_sender_agent_cluster =
                    reason.message->IsLockedToAgentCluster();
                rejection->reason = std::move(reason);
              }
            }
            std::move(callback).Run(nullptr, result.error().code,
                                    std::move(rejection));
          },
          std::move(callback)));
}

void ModelContext::ResumeScriptTool(const ToolInvocationToken& invocation_id,
                                    const ContinuationToken& token,
                                    const String& tool_name,
                                    const String& input_arguments,
                                    ResumeScriptToolCallback callback) {
  auto it = pending_resumptions_.find(ContinuationTokenKey(token));
  if (it == pending_resumptions_.end()) {
    std::move(callback).Run(
        String(), mojom::blink::ScriptToolErrorCode::kToolInvocationFailed);
    return;
  }
  // The browser sends the `RedeemContinuationToken()` reply before this
  // message on the same channel, and each message is dispatched in its own
  // task. So the `resumeTool()` Promise has already been resolved, and its
  // reactions ran at the microtask checkpoint at the end of that task.
  CHECK(!it->value->resolver);
  PendingResumption* pending_resumption =
      pending_resumptions_.Take(ContinuationTokenKey(token));
  RunResumedScriptTool(pending_resumption->execute_callback, invocation_id,
                       token, tool_name, input_arguments, std::move(callback));
}

void ModelContext::RunResumedScriptTool(
    V8ToolExecuteCallback* v8_tool_function,
    const ToolInvocationToken& invocation_id,
    const ContinuationToken& token,
    const String& tool_name,
    const String& input_arguments,
    ResumeScriptToolCallback callback) {
  if (!v8_tool_function || !document_->GetFrame()) {
    std::move(callback).Run(
        String(), mojom::blink::ScriptToolErrorCode::kToolInvocationFailed);
    return;
  }

  ScriptState* script_state = ToScriptStateForMainWorld(document_->GetFrame());
  CHECK(script_state->ContextIsValid());
  AbortController* abort_controller = nullptr;
  {
    ScriptState::Scope scope(script_state);
    abort_controller = AbortController::Create(script_state);
  }
  CHECK(abort_controller);

  probe::WebMCPToolExecuted(document_, tool_name, /*tool_id=*/std::nullopt,
                            input_arguments, invocation_id);

  // The input already matched the `inputSchema` of the tool that was invoked
  // in the first step, if it has one, so it isn't validated again here.
  ExecuteV8Tool(v8_tool_function, invocation_id,
                /*tool_id=*/std::nullopt, tool_name, input_arguments,
                /*input_schema_for_validation=*/nullptr, abort_controller,
                /*is_resumed=*/true,
                ToJSONResultCallback(blink::BindOnce(
                    [](ResumeScriptToolCallback callback,
                       base::expected<String, ScriptToolError> result) {
                      if (result.has_value()) {
                        std::move(callback).Run(result.value(), std::nullopt);
                      } else {
                        // TODO(crbug.com/509555636): Forward
                        // `result.error().rejection` too, so that a resumed
                        // tool's rejection reaches the caller as a
                        // `ToolExecutionError`. Until then, the browser
                        // reports it as an "OperationError".
                        std::move(callback).Run(String(), result.error().code);
                      }
                    },
                    std::move(callback))));

  DispatchToolActivatedEvent(tool_name);
}

void ModelContext::DispatchToolActivatedEvent(const String& tool_name) {
  if (DOMModelContext* dom_model_context =
          ModelContextSupplement::DOMModelContextIfExists(*document_)) {
    dom_model_context->DispatchEvent(*ToolActivatedEvent::Create(
        event_type_names::kToolactivated, tool_name));
  }
}

void ModelContext::DispatchToolCancelEvent(const String& tool_name) {
  if (DOMModelContext* dom_model_context =
          ModelContextSupplement::DOMModelContextIfExists(*document_)) {
    dom_model_context->DispatchEvent(
        *ToolCancelEvent::Create(event_type_names::kToolcancel, tool_name));
  }
}

void ModelContext::CancelScriptTool(const ToolInvocationToken& invocation_id) {
  CancelTool(invocation_id);
}

HeapVector<Member<const ToolData>> ModelContext::ListTools() const {
  HeapVector<Member<const ToolData>> tools;
  tools.ReserveInitialCapacity(tool_map_.size());

  for (const auto& entry : tool_map_) {
    ToolData* tool_data = entry.value;
    CHECK(tool_data);
    tools.push_back(tool_data);
  }

  std::sort(tools.begin(), tools.end(),
            [](const ToolData* a, const ToolData* b) {
              return CodeUnitCompareLessThan(a->Name(), b->Name());
            });

  return tools;
}

ToolData* ModelContext::FindToolDataByName(const String& name) const {
  for (const auto& entry : tool_map_) {
    if (entry.value->Name() == name) {
      return entry.value.Get();
    }
  }
  return nullptr;
}

ToolData* ModelContext::FindToolDataById(const ScriptToolToken& tool_id) const {
  auto it = tool_map_.find(tool_id);
  return it == tool_map_.end() ? nullptr : it->value.Get();
}

ExecutionContext* ModelContext::GetExecutionContext() const {
  return document_ ? document_->GetExecutionContext() : nullptr;
}

ScriptPromise<IDLSequence<Tool>> ModelContext::LegacyGetTools(
    ScriptState* script_state,
    const ModelContextGetToolOptions* options) {
  if (!document_->IsActive()) {
    return ScriptPromise<IDLSequence<Tool>>::RejectWithDOMException(
        script_state,
        MakeGarbageCollected<DOMException>(DOMExceptionCode::kInvalidStateError,
                                           kInactiveDocumentErrorMessage));
  }

  OriginList from_origins;
  if (options && options->hasFromOrigins()) {
    std::optional<OriginList> parsed_origins =
        ParseScriptToolOriginList(options->fromOrigins());
    if (!parsed_origins) {
      return ScriptPromise<IDLSequence<Tool>>::RejectWithDOMException(
          script_state, MakeGarbageCollected<DOMException>(
                            DOMExceptionCode::kSecurityError,
                            "Only secure origins are allowed in the "
                            "fromOrigins list."));
    }
    from_origins = std::move(*parsed_origins);
  }

  auto* resolver =
      MakeGarbageCollected<ScriptPromiseResolver<IDLSequence<Tool>>>(
          script_state);
  ScriptPromise promise = resolver->Promise();

  model_context_host_remote_->GetScriptTools(
      std::move(from_origins),
      blink::BindOnce(&ModelContext::OnGetScriptToolsCompleted,
                      WrapWeakPersistent(this), WrapPersistent(resolver)));

  return promise;
}

void ModelContext::OnGetScriptToolsCompleted(
    ScriptPromiseResolver<IDLSequence<Tool>>* resolver,
    Vector<mojom::blink::ExposedScriptToolPtr> tools) {
  HeapVector<Member<Tool>> result_tools;
  result_tools.ReserveInitialCapacity(tools.size());

  // Parsing each tool's input and output schemas, and handing the parsed values
  // to `Tool`, both require the resolver's context to be entered.
  ScriptState* script_state = resolver->GetScriptState();
  ScriptState::Scope scope(script_state);

  for (const auto& exposed_tool : tools) {
    if (Tool* tool = Tool::TryCreate(*script_state, *exposed_tool)) {
      result_tools.push_back(tool);
    }
  }

  resolver->Resolve(result_tools);
}

template <ToolExecutionResultIDLType IDLResolvedType>
ScriptPromise<IDLResolvedType> ModelContext::ExecuteRemoteTool(
    ScriptState* script_state,
    Tool* tool,
    ScriptObject input_object,
    AbortSignal* signal) {
  if (!document_->IsActive()) {
    return ScriptPromise<IDLResolvedType>::RejectWithDOMException(
        script_state,
        MakeGarbageCollected<DOMException>(DOMExceptionCode::kInvalidStateError,
                                           kInactiveDocumentErrorMessage));
  }

  // Per Web IDL, an omitted or explicitly-undefined optional argument is
  // "missing", which is represented by `IsEmpty()`. We treat a "missing"
  // optional input object as the empty object.
  v8::Isolate* isolate = script_state->GetIsolate();
  if (input_object.IsEmpty()) {
    input_object = ScriptObject(isolate, v8::Object::New(isolate));
  }
  // `Tool.execute()` structured-clones the input of tools without natural
  // language properties, like `postMessage()` does. Everything else is JSON.
  const bool structured = std::is_same_v<IDLResolvedType, IDLAny> &&
                          !tool->HasNaturalLanguageProperties();
  if constexpr (!std::is_same_v<IDLResolvedType, IDLAny>) {
    // `executeTool()` only sends JSON, which tools without natural language
    // properties don't take. The browser enforces this too, for compromised
    // renderers.
    if (!tool->HasNaturalLanguageProperties()) {
      return ScriptPromise<IDLResolvedType>::RejectWithDOMException(
          script_state,
          MakeGarbageCollected<DOMException>(
              DOMExceptionCode::kInvalidStateError,
              "executeTool() can't execute a tool without natural language "
              "properties. Use Tool.execute() instead."));
    }
  }
  scoped_refptr<SerializedScriptValue> serialized_input;
  String input_arguments;
  if (structured) {
    serialized_input = SerializedScriptValue::Serialize(
        isolate, input_object.V8Object(),
        SerializedScriptValue::SerializeOptions(),
        PassThroughException(isolate));
    if (!serialized_input) {
      // Exception already thrown by `SerializedScriptValue::Serialize()`.
      return EmptyPromise();
    }
    // See `ReactWithStructuredResult()`; TODO(crbug.com/599870740).
    if (serialized_input->IsLockedToAgentCluster()) {
      V8ThrowDOMException::Throw(isolate, DOMExceptionCode::kDataCloneError,
                                 kLockedToAgentClusterErrorMessage);
      return EmptyPromise();
    }
  } else {
    input_arguments = StringifyAndValidateInputIsJSONObject(
        script_state, PassThroughException(isolate), input_object,
        "input object");
    if (!input_arguments) {
      // Exception already thrown by `StringifyAndValidateInputIsJSONObject()`.
      return EmptyPromise();
    }
  }
  // Serializing the input runs script (e.g., getters and `toJSON()`), which
  // can detach this document.
  if (!document_->IsActive()) {
    return ScriptPromise<IDLResolvedType>::RejectWithDOMException(
        script_state,
        MakeGarbageCollected<DOMException>(DOMExceptionCode::kInvalidStateError,
                                           kInactiveDocumentErrorMessage));
  }
  mojom::blink::ScriptToolDataPtr input =
      structured
          ? mojom::blink::ScriptToolData::NewStructured(ToCloneableMessage(
                std::move(serialized_input), *GetExecutionContext()))
          : mojom::blink::ScriptToolData::NewJson(input_arguments);

  auto* resolver = MakeGarbageCollected<ScriptPromiseResolver<IDLResolvedType>>(
      script_state);
  ScriptPromise promise = resolver->Promise();

  // `source` is null if it was garbage collected, and its frame is missing if
  // the window was disconnected, i.e., the registering document was detached or
  // discarded in the gap between tool retrieval and tool execution.
  DOMWindow* source = tool->source();
  Frame* target_frame = source ? source->GetFrame() : nullptr;
  if (!target_frame) {
    resolver->RejectWithDOMException(DOMExceptionCode::kInvalidStateError,
                                     kTargetFrameNotAccessibleErrorMessage);
    return promise;
  }
  blink::FrameToken frame_token = target_frame->GetFrameToken();

  // Because the document is active, we know `local_frame` is non-null.
  LocalFrame* local_frame = document_->GetFrame();
  CHECK(local_frame);

  ToolInvocationToken invocation_id;

  std::unique_ptr<ScopedAbortState> scoped_abort_state;
  if (signal) {
    if (signal->aborted()) {
      resolver->Reject(signal->reason(resolver->GetScriptState()));
      return promise;
    }

    auto* handle = signal->AddAlgorithm(blink::BindOnce(
        [](ModelContext* self, ScriptPromiseResolver<IDLResolvedType>* resolver,
           ScriptState* script_state, AbortSignal* signal,
           const ToolInvocationToken& invocation_id) {
          if (resolver->GetScriptState() &&
              resolver->GetScriptState()->ContextIsValid()) {
            resolver->Reject(signal->reason(script_state));
          }
          if (self && self->model_context_host_remote_.is_bound()) {
            self->model_context_host_remote_->CancelRemoteScriptTool(
                invocation_id);
          }
        },
        WrapWeakPersistent(this), WrapPersistent(resolver),
        WrapPersistent(script_state), WrapPersistent(signal), invocation_id));

    scoped_abort_state = std::make_unique<ScopedAbortState>(signal, handle);
  }

  model_context_host_remote_->ExecuteRemoteScriptTool(
      invocation_id, tool->ToolId(), frame_token, tool->GetSecurityOrigin(),
      std::move(input),
      blink::BindOnce(
          &ModelContext::OnExecuteScriptToolCompleted<IDLResolvedType>,
          WrapWeakPersistent(this), WrapPersistent(resolver),
          std::move(scoped_abort_state)));
  return promise;
}

template <ToolExecutionResultIDLType IDLResolvedType>
void ModelContext::OnExecuteScriptToolCompleted(
    ScriptPromiseResolver<IDLResolvedType>* resolver,
    std::unique_ptr<ScopedAbortState> abort_state,
    mojom::blink::ScriptToolDataPtr result,
    std::optional<mojom::blink::ExecuteRemoteScriptToolError> error,
    mojom::blink::ScriptToolRejectionPtr rejection) {
  // For the execution result to have been received from the browser process
  // over mojo, the frame/Document that sent the execution must not be detached,
  // and the same goes for the `resolver` that is tied to those objects.
  CHECK(resolver->GetScriptState() &&
        resolver->GetScriptState()->ContextIsValid());

  if (!error.has_value()) {
    // The browser only forwards a result in the same encoding as the input,
    // and `executeTool()` only sends JSON, so only a `Tool.execute()` promise
    // can get a structured result.
    if constexpr (std::is_same_v<IDLResolvedType, IDLAny>) {
      if (result && result->is_structured()) {
        ResolveWithToolResult(resolver, result->get_structured());
        return;
      }
    }
    ResolveWithToolResult(resolver, result ? result->get_json() : String());
    return;
  }

  switch (*error) {
    case mojom::blink::ExecuteRemoteScriptToolError::kInvalidStateError:
      resolver->RejectWithDOMException(DOMExceptionCode::kInvalidStateError,
                                       kTargetFrameNotAccessibleErrorMessage);
      break;
    case mojom::blink::ExecuteRemoteScriptToolError::kNotFoundError:
      resolver->RejectWithDOMException(DOMExceptionCode::kNotFoundError,
                                       kNotFoundErrorMessage);
      break;
    case mojom::blink::ExecuteRemoteScriptToolError::kDataError:
      resolver->RejectWithDOMException(DOMExceptionCode::kDataError,
                                       kDataErrorMessage);
      break;
    case mojom::blink::ExecuteRemoteScriptToolError::kDataCloneError:
      resolver->RejectWithDOMException(DOMExceptionCode::kDataCloneError,
                                       kDataCloneErrorMessage);
      break;
    case mojom::blink::ExecuteRemoteScriptToolError::kOperationError:
      resolver->RejectWithDOMException(DOMExceptionCode::kOperationError,
                                       kOperationErrorMessage);
      break;
    case mojom::blink::ExecuteRemoteScriptToolError::kAbortError:
      resolver->RejectWithDOMException(DOMExceptionCode::kAbortError,
                                       kAbortErrorMessage);
      break;
    case mojom::blink::ExecuteRemoteScriptToolError::kToolExecutionError: {
      // The browser only reports this error along with a rejection.
      CHECK(rejection);
      // The target only sends a rejection when `WebMCPv2` is enabled there.
      // Renderers normally agree on `WebMCPv2`, but don't rely on that here:
      // if `ToolExecutionError` isn't exposed to this document, reject with an
      // "OperationError" as before.
      if (!RuntimeEnabledFeatures::WebMCPv2Enabled(GetExecutionContext())) {
        resolver->RejectWithDOMException(DOMExceptionCode::kOperationError,
                                         kOperationErrorMessage);
        break;
      }
      ScriptState* script_state = resolver->GetScriptState();
      ScriptState::Scope scope(script_state);
      v8::Isolate* isolate = script_state->GetIsolate();
      // Clone the tool's rejection reason into this realm, per
      // https://webmachinelearning.github.io/webmcp/#dom-modelcontext-executetool.
      // `cause` stays empty, and thus `undefined`, if the target could not
      // serialize the reason, or if it can't be deserialized here:
      //  - it holds values that only a same-origin document may receive (e.g.,
      //    a FileSystemHandle) and the tool's document is cross-origin;
      //  - it is locked to the target's agent cluster (e.g., contains a
      //    SharedArrayBuffer) and this is a different one; or
      //  - it contains a platform object whose interface isn't exposed here.
      // These are the checks that `MessagePort::CreateMessageEvent()` makes
      // before it dispatches a "message" rather than a "messageerror" event.
      // As there, `sender_origin` comes from the sender's renderer; the
      // browser independently refuses to redeem a FileSystemHandle's transfer
      // token for another origin.
      ScriptValue cause;
      if (rejection->reason) {
        // Deserializing runs no script, so this document is still active.
        v8::Local<v8::Value> value =
            DeserializeCloneableMessage(script_state, *rejection->reason);
        if (!value.IsEmpty()) {
          cause = ScriptValue(isolate, value);
        }
      }
      resolver->Reject(ToolExecutionError::Create(isolate, rejection->message,
                                                  std::move(cause)));
      break;
    }
  }
}

template ScriptPromise<IDLNullable<IDLString>>
ModelContext::ExecuteRemoteTool<IDLNullable<IDLString>>(ScriptState*,
                                                        Tool*,
                                                        ScriptObject,
                                                        AbortSignal*);
template ScriptPromise<IDLAny> ModelContext::ExecuteRemoteTool<IDLAny>(
    ScriptState*,
    Tool*,
    ScriptObject,
    AbortSignal*);

ScriptPromise<IDLString> ModelContext::RequestContinuationToken(
    base::PassKey<ModelContextToolInvocation>,
    ScriptState* script_state,
    const ToolInvocationToken& invocation_id,
    bool& did_request_token) {
  if (!document_->IsActive()) {
    return ScriptPromise<IDLString>::RejectWithDOMException(
        script_state,
        MakeGarbageCollected<DOMException>(DOMExceptionCode::kInvalidStateError,
                                           kInactiveDocumentErrorMessage));
  }

  auto it = pending_executions_.find(invocation_id);
  if (it == pending_executions_.end()) {
    return ScriptPromise<IDLString>::RejectWithDOMException(
        script_state,
        MakeGarbageCollected<DOMException>(
            DOMExceptionCode::kInvalidStateError,
            "Cannot request a continuation token for a tool that is not "
            "currently running."));
  }
  // Chained continuations (requesting a continuation token from a resumed
  // continuation step) are not yet supported.
  if (it->value->is_resumed) {
    return ScriptPromise<IDLString>::RejectWithDOMException(
        script_state,
        MakeGarbageCollected<DOMException>(
            DOMExceptionCode::kInvalidStateError,
            "Cannot request a continuation token from a resumed tool "
            "continuation."));
  }
  // A continuation replays the execution's input, which only works for JSON,
  // so only tools with natural language properties get tokens. The browser
  // enforces this too, for compromised renderers.
  if (!it->value->is_natural_language_tool) {
    return ScriptPromise<IDLString>::RejectWithDOMException(
        script_state,
        MakeGarbageCollected<DOMException>(
            DOMExceptionCode::kInvalidStateError,
            "Cannot request a continuation token for a tool without natural "
            "language properties."));
  }
  if (did_request_token) {
    return ScriptPromise<IDLString>::RejectWithDOMException(
        script_state,
        MakeGarbageCollected<DOMException>(
            DOMExceptionCode::kInvalidStateError,
            "Cannot request more than one continuation token per tool "
            "invocation."));
  }

  did_request_token = true;

  auto* resolver =
      MakeGarbageCollected<ScriptPromiseResolver<IDLString>>(script_state);
  ScriptPromise<IDLString> promise = resolver->Promise();

  model_context_host_remote_->RequestContinuationToken(
      invocation_id,
      blink::BindOnce(&ModelContext::OnRequestContinuationTokenCompleted,
                      WrapWeakPersistent(this), WrapPersistent(resolver),
                      invocation_id));
  return promise;
}

void ModelContext::OnRequestContinuationTokenCompleted(
    ScriptPromiseResolver<IDLString>* resolver,
    const ToolInvocationToken& invocation_id,
    const std::optional<ContinuationToken>& token) {
  if (!token.has_value()) {
    resolver->RejectWithDOMException(DOMExceptionCode::kInvalidStateError,
                                     "Failed to create continuation token.");
    return;
  }

  // Expose the continuation token in canonical RFC 4122 version 4 UUID format
  // (`8-4-4-4-12` lowercase hexadecimal with hyphens).
  resolver->Resolve(ContinuationTokenKey(*token));
}

ScriptPromise<IDLUndefined> ModelContext::ResumeTool(
    ScriptState* script_state,
    const String& token_str,
    V8ToolExecuteCallback* callback) {
  if (!document_->IsActive()) {
    return ScriptPromise<IDLUndefined>::RejectWithDOMException(
        script_state,
        MakeGarbageCollected<DOMException>(DOMExceptionCode::kInvalidStateError,
                                           kInactiveDocumentErrorMessage));
  }

  ContinuationToken token(base::Uuid::ParseLowercase(token_str.Utf8()));
  if (!IsValidContinuationToken(token) ||
      pending_resumptions_.Contains(ContinuationTokenKey(token))) {
    return ScriptPromise<IDLUndefined>::RejectWithDOMException(
        script_state, MakeGarbageCollected<DOMException>(
                          DOMExceptionCode::kInvalidAccessError,
                          "Invalid or already redeemed continuation token."));
  }

  auto* resolver =
      MakeGarbageCollected<ScriptPromiseResolver<IDLUndefined>>(script_state);
  ScriptPromise<IDLUndefined> promise = resolver->Promise();

  pending_resumptions_.insert(
      ContinuationTokenKey(token),
      MakeGarbageCollected<PendingResumption>(callback, resolver));

  model_context_host_remote_->RedeemContinuationToken(
      token, blink::BindOnce(&ModelContext::OnRedeemContinuationTokenCompleted,
                             WrapWeakPersistent(this), token));
  return promise;
}

void ModelContext::OnRedeemContinuationTokenCompleted(
    const ContinuationToken& token,
    bool accepted) {
  auto it = pending_resumptions_.find(ContinuationTokenKey(token));
  if (it == pending_resumptions_.end()) {
    return;
  }
  ScriptPromiseResolver<IDLUndefined>* resolver = it->value->resolver.Release();
  if (!accepted) {
    pending_resumptions_.erase(it);
    if (resolver) {
      resolver->RejectWithDOMException(
          DOMExceptionCode::kInvalidAccessError,
          "Continuation token could not be redeemed.");
    }
    return;
  }

  if (resolver) {
    resolver->Resolve();
  }
  // Keep the entry in `pending_resumptions_`. `ResumeScriptTool()` arrives in a
  // later task and runs the callback.
}

void ModelContext::PendingResumption::Trace(Visitor* visitor) const {
  visitor->Trace(execute_callback);
  visitor->Trace(resolver);
}

void ModelContext::PendingExecution::Trace(Visitor* visitor) const {
  visitor->Trace(abort_controller);
}

void ModelContext::Trace(Visitor* visitor) const {
  visitor->Trace(tool_map_);
  visitor->Trace(pending_resumptions_);
  visitor->Trace(pending_executions_);
  visitor->Trace(document_);
  visitor->Trace(script_tool_host_remote_);
  visitor->Trace(model_context_host_remote_);
  visitor->Trace(model_context_receiver_);
  visitor->Trace(pending_wait_for_tools_);
}

const String& ToolData::Name() const {
  return script_tool_->name;
}

SourceLocation* ToolData::GetSourceLocation() const {
  return source_location_;
}

Element* ToolData::BackingFormElement() const {
  return declarative_tool_ ? declarative_tool_->FormElement() : nullptr;
}

void ToolData::Trace(Visitor* visitor) const {
  visitor->Trace(v8_tool_function_);
  visitor->Trace(declarative_tool_);
  visitor->Trace(source_location_);
  visitor->Trace(abort_algorithm_handle_);
  visitor->Trace(input_schema_for_validation_);
}

bool ToolData::RefreshDeclarativeInputSchema() {
  if (declarative_tool_) {
    String new_schema = declarative_tool_->ComputeInputSchema();
    // Declarative tools always have natural language properties.
    CHECK(script_tool_->natural_language_properties);
    String& input_schema =
        script_tool_->natural_language_properties->input_schema;
    if (new_schema != input_schema) {
      input_schema = new_schema;
      return true;
    }
  }
  return false;
}

}  // namespace blink
