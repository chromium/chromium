// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/script_tools/json_helpers.h"

#include <cmath>
#include <memory>

#include "third_party/blink/renderer/bindings/core/v8/script_value.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/bindings/script_state.h"
#include "third_party/blink/renderer/platform/bindings/to_blink_string.h"
#include "third_party/blink/renderer/platform/bindings/v8_binding.h"
#include "third_party/blink/renderer/platform/bindings/v8_throw_exception.h"
#include "third_party/blink/renderer/platform/json/json_parser.h"
#include "third_party/blink/renderer/platform/json/json_values.h"
#include "third_party/blink/renderer/platform/wtf/text/ascii_ctype.h"
#include "third_party/blink/renderer/platform/wtf/text/string_builder.h"
#include "third_party/blink/renderer/platform/wtf/text/string_view.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"
#include "v8/include/v8-container.h"
#include "v8/include/v8-context.h"
#include "v8/include/v8-exception.h"
#include "v8/include/v8-isolate.h"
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

// The maximum nesting of arrays and objects that
// `ConvertJSONDerivedValue()` converts.
constexpr int kMaxValueDepth = 256;

std::unique_ptr<JSONValue> ConvertJSONDerivedValueInternal(
    v8::Isolate* isolate,
    v8::Local<v8::Context> context,
    v8::Local<v8::Value> value,
    int depth) {
  if (depth > kMaxValueDepth) {
    return nullptr;
  }
  v8::HandleScope handle_scope(isolate);

  if (value->IsNull()) {
    return JSONValue::Null();
  }
  if (value->IsBoolean()) {
    return std::make_unique<JSONBasicValue>(value.As<v8::Boolean>()->Value());
  }
  if (value->IsNumber()) {
    const double number = value.As<v8::Number>()->Value();
    // Check for IEEE 754 overflow.
    if (!std::isfinite(number)) {
      return nullptr;
    }
    return std::make_unique<JSONBasicValue>(number);
  }
  if (value->IsString()) {
    String string = ToBlinkString<String>(isolate, value.As<v8::String>(),
                                          kDoNotExternalize);
    // Keep empty strings non-null: `ScriptRegexp::Match()` treats a null
    // `String` as no match, so a valid empty value would fail `pattern` checks.
    return std::make_unique<JSONString>(string.IsNull() ? g_empty_string
                                                        : string);
  }
  if (value->IsArray()) {
    v8::Local<v8::Array> array = value.As<v8::Array>();
    auto result = std::make_unique<JSONArray>();
    for (uint32_t i = 0; i < array->Length(); ++i) {
      v8::HandleScope iteration_scope(isolate);
      v8::Local<v8::Value> element;
      if (!array->Get(context, i).ToLocal(&element)) {
        return nullptr;
      }
      std::unique_ptr<JSONValue> converted_element =
          ConvertJSONDerivedValueInternal(isolate, context, element, depth + 1);
      if (!converted_element) {
        return nullptr;
      }
      result->PushValue(std::move(converted_element));
    }
    return result;
  }
  if (!value->IsObject()) {
    // `JSON.parse()` produces no other kinds of values.
    return nullptr;
  }

  v8::Local<v8::Object> object = value.As<v8::Object>();
  v8::Local<v8::Array> keys;
  if (!object
           ->GetOwnPropertyNames(context,
                                 static_cast<v8::PropertyFilter>(
                                     v8::ONLY_ENUMERABLE | v8::SKIP_SYMBOLS),
                                 v8::KeyConversionMode::kConvertToString)
           .ToLocal(&keys)) {
    return nullptr;
  }
  auto result = std::make_unique<JSONObject>();
  for (uint32_t i = 0; i < keys->Length(); ++i) {
    v8::HandleScope iteration_scope(isolate);
    v8::Local<v8::Value> key;
    if (!keys->Get(context, i).ToLocal(&key)) {
      return nullptr;
    }
    // `kConvertToString` above.
    CHECK(key->IsString());
    v8::Local<v8::Value> property;
    if (!object->Get(context, key).ToLocal(&property)) {
      return nullptr;
    }
    std::unique_ptr<JSONValue> converted_property =
        ConvertJSONDerivedValueInternal(isolate, context, property, depth + 1);
    if (!converted_property) {
      return nullptr;
    }
    String name =
        ToBlinkString<String>(isolate, key.As<v8::String>(), kDoNotExternalize);
    result->SetValue(name.IsNull() ? g_empty_string : name,
                     std::move(converted_property));
  }
  return result;
}

}  // namespace

String SerializeToJSONString(ScriptState* script_state,
                             ExceptionState& exception_state,
                             const ScriptObject& input,
                             const String& value_name) {
  v8::Local<v8::String> value;
  TryRethrowScope rethrow_scope(script_state->GetIsolate(), exception_state);
  if (!v8::JSON::Stringify(script_state->GetContext(), input.V8Object())
           .ToLocal(&value)) {
    CHECK(rethrow_scope.HasCaught());
    return String();
  }
  String result = ToBlinkString<String>(script_state->GetIsolate(), value,
                                        kDoNotExternalize);
  // JSON.stringify() can fail to produce a string in one of two ways:
  //   1. It can throw an exception (as with unserializable objects), which is
  //   handled by `rethrow_scope` above; or
  //   2. It can return the `undefined` JavaScript value, which stringifies as
  //   the String literal "undefined". We need to check for this, and consider
  //   it a failure.
  // This matches the semantics of
  // https://infra.spec.whatwg.org/#serialize-a-javascript-value-to-a-json-string,
  // which the spec uses in
  // https://webmachinelearning.github.io/webmcp/#dom-modelcontext-registertool.
  if (result == "undefined") {
    exception_state.ThrowTypeError("invalid " + value_name +
                                   ": toJSON() returns undefined");
    return String();
  }
  return result;
}

String StringifyAndValidateInputIsJSONObject(ScriptState* script_state,
                                             ExceptionState& exception_state,
                                             const ScriptObject& input,
                                             const String& value_name) {
  String result =
      SerializeToJSONString(script_state, exception_state, input, value_name);
  if (!result) {
    return String();
  }
  // `SerializeToJSONString()` returns valid compact JSON (no leading
  // whitespace), so JSON objects and arrays always start with '{' or '['.
  if (result.empty() || (result[0] != '{' && result[0] != '[')) {
    exception_state.ThrowTypeError("invalid " + value_name +
                                   ": does not serialize to a JSON object");
    return String();
  }
  return result;
}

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

std::unique_ptr<JSONValue> ConvertJSONDerivedValue(
    v8::Isolate* isolate,
    v8::Local<v8::Context> context,
    v8::Local<v8::Value> value) {
  // Objects created by `JSON.parse()` only have own data properties, so reading
  // them never runs script. Enforce that with a
  // `DisallowJavascriptExecutionScope`, under which script throws instead of
  // running, so a `ToLocal()` in `ConvertJSONDerivedValueInternal()` fails,
  // and so does the conversion, if this ever stops being true.
  v8::TryCatch try_catch(isolate);
  v8::Isolate::DisallowJavascriptExecutionScope disallow_script(
      isolate, v8::Isolate::DisallowJavascriptExecutionScope::THROW_ON_FAILURE);
  return ConvertJSONDerivedValueInternal(isolate, context, value, /*depth=*/0);
}

std::unique_ptr<JSONValue> ParseSerializedJSON(const String& json,
                                               JSONParseErrorType* error) {
  JSONCommentState comments = JSONCommentState::kDisallowed;
  JSONParseError parse_error;
  // `ParseJSON()` allows nesting depths in [0, max_depth).
  std::unique_ptr<JSONValue> value =
      ParseJSON(json, comments, /*max_depth=*/kMaxValueDepth + 1, &parse_error);
  if (error) {
    *error = parse_error.type;
  }
  return value;
}

}  // namespace blink
