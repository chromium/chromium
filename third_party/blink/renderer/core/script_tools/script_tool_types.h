// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_SCRIPT_TOOLS_SCRIPT_TOOL_TYPES_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_SCRIPT_TOOLS_SCRIPT_TOOL_TYPES_H_

#include <optional>
#include <variant>

#include "base/functional/callback_forward.h"
#include "base/types/expected.h"
#include "base/unguessable_token.h"
#include "third_party/blink/public/mojom/content_extraction/script_tools.mojom-blink-forward.h"
#include "third_party/blink/renderer/bindings/core/v8/serialization/serialized_script_value.h"
#include "third_party/blink/renderer/core/messaging/blink_cloneable_message.h"
#include "third_party/blink/renderer/platform/weborigin/security_origin.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"

namespace blink {

using ScriptToolErrorCode = mojom::blink::ScriptToolErrorCode;

// Why an imperative tool's `execute()` callback rejected. See
// `blink.mojom.ScriptToolRejection`, which this becomes on the wire.
struct ToolRejection {
  // Derived from the rejection reason; never null.
  String message;
  // The structured serialization of the rejection reason, or null if it could
  // not be serialized.
  scoped_refptr<SerializedScriptValue> reason;
  // The origin and agent cluster of the document that `reason` was serialized
  // in, for the `blink.mojom.CloneableMessage` that carries it.
  scoped_refptr<const SecurityOrigin> sender_origin;
  base::UnguessableToken sender_agent_cluster_id;
};

struct ScriptToolError {
  ScriptToolErrorCode code;
  // Only used for DevTools and `WebDocument::ExecuteNaturalLanguageTool()`.
  String message;
  // Set only when `code` is `kToolInvocationFailed` because the tool's
  // `execute()` callback rejected. Forwarded to the `Tool::execute()` caller
  // as a `ToolExecutionError`.
  std::optional<ToolRejection> rejection;

  explicit ScriptToolError(ScriptToolErrorCode code, String message = String())
      : code(code), message(std::move(message)) {}

  bool operator==(const ScriptToolError& other) const {
    return code == other.code;
  }
  bool operator==(ScriptToolErrorCode other_code) const {
    return code == other_code;
  }
};

using ScriptToolExecutedCallback =
    base::OnceCallback<void(base::expected<String, ScriptToolError>)>;

// A tool's input or result, as `blink.mojom.ScriptToolData` carries it between
// documents: JSON for tools with natural language properties, and a structured
// clone for imperative tools without them. A null JSON result means that a
// declarative tool's form submission navigated.
using ToolPayload = std::variant<String, BlinkCloneableMessage>;

// Like `ScriptToolExecutedCallback`, but for executions whose result may be a
// structured clone.
using ToolExecutedWithPayloadCallback =
    base::OnceCallback<void(base::expected<ToolPayload, ScriptToolError>)>;

// Like `ScriptToolExecutedCallback`, but also gets the executed tool's natural
// language properties, as of when its execution started. They're null if the
// tool wasn't found.
using NaturalLanguageToolExecutedCallback =
    base::OnceCallback<void(mojom::blink::NaturalLanguagePropertiesPtr,
                            base::expected<String, ScriptToolError>)>;

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_SCRIPT_TOOLS_SCRIPT_TOOL_TYPES_H_
