// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/script_tools/json_helpers.h"

#include "third_party/blink/renderer/bindings/core/v8/script_value.h"
#include "third_party/blink/renderer/platform/bindings/script_state.h"
#include "third_party/blink/renderer/platform/bindings/v8_binding.h"
#include "third_party/blink/renderer/platform/bindings/v8_throw_exception.h"
#include "third_party/blink/renderer/platform/wtf/text/ascii_ctype.h"
#include "third_party/blink/renderer/platform/wtf/text/string_builder.h"
#include "third_party/blink/renderer/platform/wtf/text/string_view.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"
#include "v8/include/v8-json.h"
#include "v8/include/v8-local-handle.h"
#include "v8/include/v8-object.h"
#include "v8/include/v8-primitive.h"
#include "v8/include/v8-value.h"

namespace blink {

namespace {

// Decodes `json`, the JSON text of a string as `JSON.stringify()` produces it,
// into the string. Unlike `ParseJSON()`, this keeps unpaired surrogates, which
// `JSON.stringify()` emits as `\uXXXX` escapes. Returns a null `String` if
// `json` isn't such a text.
String DecodeJSONString(const String& json) {
  if (json.length() < 2 || json[0] != '"' || json[json.length() - 1] != '"') {
    return String();
  }
  StringBuilder decoded;
  decoded.ReserveCapacity(json.length() - 2);
  for (wtf_size_t i = 1; i < json.length() - 1; ++i) {
    UChar c = json[i];
    if (c != '\\') {
      if (c == '"' || c < 0x20) {
        return String();
      }
      decoded.Append(c);
      continue;
    }
    if (++i >= json.length() - 1) {
      return String();
    }
    switch (json[i]) {
      case '"':
      case '\\':
      case '/':
        decoded.Append(json[i]);
        break;
      case 'b':
        decoded.Append('\b');
        break;
      case 'f':
        decoded.Append('\f');
        break;
      case 'n':
        decoded.Append('\n');
        break;
      case 'r':
        decoded.Append('\r');
        break;
      case 't':
        decoded.Append('\t');
        break;
      case 'u': {
        if (i + 4 >= json.length() - 1) {
          return String();
        }
        UChar code_unit = 0;
        for (int k = 1; k <= 4; ++k) {
          UChar digit = json[i + k];
          if (!IsAsciiHexDigit(digit)) {
            return String();
          }
          code_unit = code_unit * 16 + ToAsciiHexValue(digit);
        }
        decoded.Append(code_unit);
        i += 4;
        break;
      }
      default:
        return String();
    }
  }
  return decoded.ReleaseString();
}

}  // namespace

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

String SerializeToolResultToJSON(ScriptState* script_state,
                                 v8::Local<v8::Value> value) {
  if (value->IsUndefined()) {
    return "null";
  }
  v8::Local<v8::String> json;
  if (!v8::JSON::Stringify(script_state->GetContext(), value).ToLocal(&json)) {
    // `JSON.stringify()` threw (e.g., for a cyclic object, a BigInt, or a
    // throwing `toJSON()` or getter), and the exception is on the isolate.
    return String();
  }
  String result = ToBlinkString<String>(script_state->GetIsolate(), json,
                                        kDoNotExternalize);
  // When `JSON.stringify()` returns undefined, because JSON can't represent
  // `value`, `v8::JSON::Stringify()` converts that to the string "undefined".
  // That's never valid JSON, so it can't be confused with a serialized value.
  if (result == "undefined") {
    V8ThrowException::ThrowTypeError(
        script_state->GetIsolate(),
        "The tool's result can't be serialized to JSON.");
    return String();
  }
  return result;
}

String ToolResultToLegacyString(const String& result) {
  // Of all JSON texts, only those of strings start with a quote.
  if (!result.starts_with('"')) {
    return result;
  }
  // `result` is only malformed if the tool's renderer is compromised, in which
  // case it's returned as is.
  String string = DecodeJSONString(result);
  return string.IsNull() ? result : string;
}

}  // namespace blink
