// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/script_tools/json_helpers.h"

#include "third_party/blink/renderer/bindings/core/v8/script_value.h"
#include "third_party/blink/renderer/platform/bindings/script_state.h"
#include "third_party/blink/renderer/platform/bindings/v8_binding.h"
#include "third_party/blink/renderer/platform/wtf/text/string_view.h"
#include "v8/include/v8-json.h"
#include "v8/include/v8-local-handle.h"
#include "v8/include/v8-object.h"
#include "v8/include/v8-primitive.h"
#include "v8/include/v8-value.h"

namespace blink {

ScriptObject JSONStringToScriptObject(ScriptState* script_state,
                                      const StringView& json_string) {
  v8::Local<v8::String> v8_json_string =
      V8String(script_state->GetIsolate(), json_string);

  v8::Local<v8::Value> parsed_value;
  if (!v8::JSON::Parse(script_state->GetContext(), v8_json_string)
           .ToLocal(&parsed_value)) {
    return ScriptObject();
  }

  // `v8::JSON::Parse()` parses any valid JSON primitive, which means
  // `parsed_value` could be a Number, a String, etc. We want to explicitly
  // reject non-objects. Note that arrays are considered objects by v8 and
  // ECMAScript; see
  // `external/wpt/webmcp/imperative/object-arguments.https.html`.
  if (!parsed_value->IsObject()) {
    return ScriptObject();
  }

  v8::Local<v8::Object> v8_object = v8::Local<v8::Object>::Cast(parsed_value);
  return ScriptObject(script_state->GetIsolate(), v8_object);
}

}  // namespace blink
