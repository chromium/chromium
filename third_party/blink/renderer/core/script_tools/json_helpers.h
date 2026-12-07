// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_SCRIPT_TOOLS_JSON_HELPERS_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_SCRIPT_TOOLS_JSON_HELPERS_H_

#include "third_party/blink/renderer/platform/wtf/forward.h"

namespace blink {

class ScriptObject;
class ScriptState;

// Parses `json_string`, which must be a JSON object (arrays included), into an
// object in `script_state`'s realm. Returns an empty `ScriptObject` on failure.
// A parse error is thrown as an exception on the isolate, which the caller must
// catch (e.g. with a `v8::TryCatch`).
ScriptObject JSONStringToScriptObject(ScriptState* script_state,
                                      const StringView& json_string);

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_SCRIPT_TOOLS_JSON_HELPERS_H_
