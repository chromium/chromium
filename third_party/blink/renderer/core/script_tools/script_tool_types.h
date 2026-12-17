// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_SCRIPT_TOOLS_SCRIPT_TOOL_TYPES_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_SCRIPT_TOOLS_SCRIPT_TOOL_TYPES_H_

#include "base/functional/callback_forward.h"
#include "base/types/expected.h"
#include "third_party/blink/public/mojom/content_extraction/script_tools.mojom-blink-forward.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"

namespace blink {

using ScriptToolErrorCode = mojom::blink::ScriptToolErrorCode;

struct ScriptToolError {
  ScriptToolErrorCode code;
  // Only used for DevTools and `WebDocument::ExecuteNaturalLanguageTool()`.
  String message;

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

// Like `ScriptToolExecutedCallback`, but also gets the executed tool's natural
// language properties, as of when its execution started. They're null if the
// tool wasn't found.
using NaturalLanguageToolExecutedCallback =
    base::OnceCallback<void(mojom::blink::NaturalLanguagePropertiesPtr,
                            base::expected<String, ScriptToolError>)>;

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_SCRIPT_TOOLS_SCRIPT_TOOL_TYPES_H_
