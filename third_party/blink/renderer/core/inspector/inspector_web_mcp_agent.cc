// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
#include "third_party/blink/renderer/core/inspector/inspector_web_mcp_agent.h"

#include "base/functional/callback_helpers.h"
#include "base/types/pass_key.h"
#include "base/unguessable_token.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/inspector/identifiers_factory.h"
#include "third_party/blink/renderer/core/inspector/inspected_frames.h"
#include "third_party/blink/renderer/core/inspector/protocol/web_mcp.h"
#include "third_party/blink/renderer/core/inspector/v8_inspector_string.h"
#include "third_party/blink/renderer/core/script_tools/model_context_supplement.h"
#include "third_party/blink/renderer/core/script_tools/script_tool_types.h"
#include "third_party/blink/renderer/platform/wtf/text/string_utf8_adaptor.h"
#include "third_party/inspector_protocol/crdtp/json.h"

namespace blink {
InspectorWebMCPAgent::InspectorWebMCPAgent(InspectedFrames* inspected_frames)
    : inspected_frames_(inspected_frames),
      enabled_(&agent_state_, /*default_value=*/false) {}
InspectorWebMCPAgent::~InspectorWebMCPAgent() = default;

void InspectorWebMCPAgent::Trace(Visitor* visitor) const {
  visitor->Trace(inspected_frames_);
  InspectorBaseAgent::Trace(visitor);
}

void blink::InspectorWebMCPAgent::Restore() {
  if (enabled_.Get()) {
    enable();
  }
}

ModelContext* InspectorWebMCPAgent::GetModelContext(LocalFrame* frame) {
  if (!frame) {
    return nullptr;
  }
  auto* document = frame->GetDocument();
  if (!document) {
    return nullptr;
  }
  return ModelContextSupplement::GetIfExists(*document);
}

namespace {
std::unique_ptr<protocol::Value> ParseJSON(const String& value) {
  if (!value) {
    return protocol::DictionaryValue::create();
  }
  std::vector<uint8_t> cbor;

  if (value.Is8Bit()) {
    // 8-bit Blink strings are Latin-1, while ConvertJSONToCBOR(span<uint8_t>)
    // expects UTF-8. StringUtf8Adaptor avoids copying when the string is ASCII
    // and transcodes Latin-1 (U+0080-U+00FF) to UTF-8 when needed.
    StringUtf8Adaptor utf8(value);
    crdtp::json::ConvertJSONToCBOR(
        crdtp::span<uint8_t>(base::as_byte_span(utf8)), &cbor);
  } else {
    crdtp::json::ConvertJSONToCBOR(crdtp::span<uint16_t>(value.SpanUint16()),
                                   &cbor);
  }
  auto parsed_value = protocol::Value::parseBinary(cbor.data(), cbor.size());
  if (parsed_value) {
    return parsed_value;
  }
  return protocol::StringValue::create(value);
}

std::unique_ptr<protocol::WebMCP::Annotation> BuildAnnotations(
    const mojom::blink::ScriptToolAnnotations* annotations,
    Element* element) {
  auto builder = protocol::WebMCP::Annotation::create();
  bool has_annotations = false;
  if (annotations) {
    // TODO(crbug.com/600177617): Expose the annotation enums in the protocol
    // instead of converting them to booleans. Until then, an "unknown" value
    // leaves the corresponding booleans unset.
    switch (annotations->effect) {
      case mojom::blink::ToolEffect::kUnknown:
        break;
      case mojom::blink::ToolEffect::kNone:
        builder.setReadOnly(true);
        builder.setConsequential(false);
        break;
      case mojom::blink::ToolEffect::kModifies:
        builder.setReadOnly(false);
        builder.setConsequential(false);
        break;
      case mojom::blink::ToolEffect::kConsequential:
        builder.setReadOnly(false);
        builder.setConsequential(true);
        break;
    }
    if (annotations->output_trust != mojom::blink::ToolOutputTrust::kUnknown) {
      builder.setUntrustedContent(annotations->output_trust ==
                                  mojom::blink::ToolOutputTrust::kUntrusted);
    }
    if (annotations->audience != mojom::blink::ToolAudience::kUnknown) {
      builder.setDebugging(annotations->audience ==
                           mojom::blink::ToolAudience::kDeveloper);
    }
    has_annotations = true;
  }
  if (element && element->FastHasAttribute(html_names::kToolautosubmitAttr)) {
    builder.setAutosubmit(true);
    has_annotations = true;
  }
  return has_annotations ? builder.build() : nullptr;
}
}  // namespace

std::unique_ptr<protocol::WebMCP::Tool> InspectorWebMCPAgent::BuildProtocolTool(
    LocalFrame* frame,
    const ToolData& tool_data) {
  DCHECK(frame);
  CHECK(tool_data.HasNaturalLanguageProperties());

  const mojom::blink::NaturalLanguageProperties& natural_language_properties =
      *tool_data.ScriptTool().natural_language_properties;
  auto tool = protocol::WebMCP::Tool::create()
                  .setToolId(String(tool_data.Id().ToString()))
                  .setName(tool_data.Name())
                  .setDescription(natural_language_properties.description)
                  .setFrameId(IdentifiersFactory::FrameId(frame))
                  .build();
  if (auto input_schema = natural_language_properties.input_schema) {
    if (auto parsed =
            protocol::DictionaryValue::cast(ParseJSON(input_schema))) {
      tool->setInputSchema(std::move(parsed));
    }
  }
  if (auto output_schema = natural_language_properties.output_schema) {
    if (auto parsed =
            protocol::DictionaryValue::cast(ParseJSON(output_schema))) {
      tool->setOutputSchema(std::move(parsed));
    }
  }

  if (auto annotations =
          BuildAnnotations(natural_language_properties.annotations.get(),
                           tool_data.BackingFormElement())) {
    tool->setAnnotations(std::move(annotations));
  }
  if (auto* node = tool_data.BackingFormElement()) {
    tool->setBackendNodeId(IdentifiersFactory::IntIdForNode(node));
  }
  if (auto* source_location = tool_data.GetSourceLocation()) {
    tool->setStackTrace(source_location->BuildInspectorObject());
  }
  return tool;
}

protocol::Response InspectorWebMCPAgent::enable() {
  enabled_.Set(true);
  instrumenting_agents_->AddInspectorWebMCPAgent(this);

  auto tools = std::make_unique<protocol::Array<protocol::WebMCP::Tool>>();
  if (auto* frame = inspected_frames_->Root()) {
    if (auto* model_context = GetModelContext(frame)) {
      model_context->ForEachNaturalLanguageTool(
          base::PassKey<InspectorWebMCPAgent>(), [&](const ToolData& tool) {
            tools->push_back(BuildProtocolTool(frame, tool));
          });
    }
  }
  if (!tools->empty()) {
    GetFrontend()->toolsAdded(std::move(tools));
  }
  return protocol::Response::Success();
}

protocol::Response InspectorWebMCPAgent::disable() {
  enabled_.Set(false);
  instrumenting_agents_->RemoveInspectorWebMCPAgent(this);
  return protocol::Response::Success();
}

protocol::Response InspectorWebMCPAgent::cancelInvocation(
    const String& invocationId) {
  std::optional<ToolInvocationToken> invocation_id =
      base::UnguessableToken::DeserializeFromString(invocationId.Ascii())
          .transform([](const base::UnguessableToken& token) {
            return ToolInvocationToken(token);
          });
  if (!invocation_id) {
    return protocol::Response::InvalidParams("Invalid invocation id");
  }

  // Find the model context. Since we don't have the frame ID, we have to
  // iterate over all frames.
  bool cancelled = false;
  for (LocalFrame* frame : *inspected_frames_) {
    if (auto* model_context = GetModelContext(frame)) {
      if (model_context->CancelTool(*invocation_id)) {
        cancelled = true;
        break;
      }
    }
  }

  if (!cancelled) {
    return protocol::Response::InvalidParams(
        "No pending execution for invocation id");
  }

  return protocol::Response::Success();
}

void InspectorWebMCPAgent::WebMCPToolAdded(Document* document,
                                           const ToolData& tool) {
  LocalFrame* frame = document->GetFrame();
  if (!enabled_.Get() || !frame) {
    return;
  }
  auto tools = std::make_unique<protocol::Array<protocol::WebMCP::Tool>>();
  tools->push_back(BuildProtocolTool(frame, tool));
  GetFrontend()->toolsAdded(std::move(tools));
}

void InspectorWebMCPAgent::WebMCPToolRemoved(Document* document,
                                             const ToolData& tool) {
  LocalFrame* frame = document->GetFrame();
  if (!enabled_.Get() || !frame) {
    return;
  }
  auto tools =
      std::make_unique<protocol::Array<protocol::WebMCP::RemovedTool>>();
  tools->push_back(protocol::WebMCP::RemovedTool::create()
                       .setToolId(String(tool.Id().ToString()))
                       .setName(tool.Name())
                       .setFrameId(IdentifiersFactory::FrameId(frame))
                       .build());
  GetFrontend()->toolsRemoved(std::move(tools));
}

void InspectorWebMCPAgent::WebMCPToolExecuted(
    Document* document,
    const String& name,
    const std::optional<ScriptToolToken>& tool_id,
    const String& input_arguments,
    const ToolInvocationToken& invocation_id) {
  if (!enabled_.Get()) {
    return;
  }
  if (LocalFrame* frame = document->GetFrame()) {
    std::optional<String> protocol_name =
        name.IsNull() ? std::nullopt : std::make_optional(name);
    std::optional<String> protocol_tool_id =
        tool_id ? std::make_optional<String>(tool_id->ToString())
                : std::nullopt;
    GetFrontend()->toolInvoked(
        IdentifiersFactory::FrameId(frame), String(invocation_id.ToString()),
        input_arguments, std::move(protocol_name), std::move(protocol_tool_id));
  }
}

void InspectorWebMCPAgent::WebMCPToolResponded(
    Document* document,
    const String& result,
    const ToolInvocationToken& invocation_id) {
  if (!enabled_.Get()) {
    return;
  }
  GetFrontend()->toolResponded(
      String(invocation_id.ToString()),
      protocol::WebMCP::InvocationStatusEnum::Completed, ParseJSON(result));
}

void InspectorWebMCPAgent::WebMCPToolFailed(
    Document* document,
    const ScriptToolError& error,
    const ToolInvocationToken& invocation_id,
    std::optional<std::pair<ScriptValue, ScriptState*>> exception) {
  if (!enabled_.Get()) {
    return;
  }
  const char* status = error.code == ScriptToolErrorCode::kToolCancelled
                           ? protocol::WebMCP::InvocationStatusEnum::Canceled
                           : protocol::WebMCP::InvocationStatusEnum::Error;
  std::unique_ptr<v8_inspector::protocol::Runtime::API::RemoteObject>
      remote_object;
  if (exception && !exception->first.IsEmpty()) {
    ScriptState* script_state = exception->second;
    ScriptState::Scope scope(script_state);
    remote_object = V8Session()->wrapObject(script_state->GetContext(),
                                            exception->first.V8Value(),
                                            v8_inspector::StringView(), false);
  }

  GetFrontend()->toolResponded(String(invocation_id.ToString()), status,
                               nullptr, error.message,
                               std::move(remote_object));
}
}  // namespace blink
