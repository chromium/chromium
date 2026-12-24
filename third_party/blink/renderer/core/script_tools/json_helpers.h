// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_SCRIPT_TOOLS_JSON_HELPERS_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_SCRIPT_TOOLS_JSON_HELPERS_H_

#include <memory>

#include "third_party/blink/renderer/core/core_export.h"
#include "third_party/blink/renderer/platform/wtf/forward.h"
#include "v8/include/v8-forward.h"

namespace blink {

enum class JSONParseErrorType;
class ExceptionState;
class JSONValue;
class ScriptObject;
class ScriptState;

// Serializes `input` with `JSON.stringify()`, which can run script (e.g.,
// getters and `toJSON()` methods). Returns a null string, after throwing on
// `exception_state`, if that throws or produces `undefined`.
String SerializeToJSONString(ScriptState* script_state,
                             ExceptionState& exception_state,
                             const ScriptObject& input,
                             const String& value_name);

// Serializes `input` and validates that it serializes to a JSON object (arrays
// included). Returns a null string, after throwing on `exception_state`, if
// serialization fails or produces a JSON primitive (e.g., via `toJSON()`).
// `input` must be a non-empty, non-null object.
String StringifyAndValidateInputIsJSONObject(ScriptState* script_state,
                                             ExceptionState& exception_state,
                                             const ScriptObject& input,
                                             const String& value_name);

// Parses `json_string`, which must be a JSON object (arrays included), into an
// object in `script_state`'s realm. Returns an empty `ScriptObject` on failure.
// A parse error is thrown as an exception on the isolate, which the caller must
// catch (e.g. with a `v8::TryCatch`).
ScriptObject JSONStringToScriptObject(ScriptState* script_state,
                                      const StringView& json_string);

// Serializes `value`, the value that a WebMCP tool's execution resolved with,
// to a JSON string, per
// https://infra.spec.whatwg.org/#serialize-a-javascript-value-to-a-json-string,
// except that `undefined`, e.g. from a tool that returns nothing, serializes to
// "null" (see https://github.com/webmachinelearning/webmcp/issues/419). This is
// how a tool's document reports every result, to every consumer.
//
// If serialization fails, returns a null `String`, and leaves an exception on
// the isolate for the caller to catch (e.g. with a `v8::TryCatch`). That
// happens when `JSON.stringify()` throws (e.g., for a cyclic object, a BigInt,
// or a throwing `toJSON()` or getter), or when JSON can't otherwise represent
// `value` (e.g., a function, a symbol, or an object whose `toJSON()` returns
// `undefined`), in which case this throws a `TypeError`. Values nested in
// objects and arrays follow `JSON.stringify()`'s usual rules instead (e.g., a
// property whose value is a function is left out).
String SerializeToolResultToJSON(ScriptState* script_state,
                                 v8::Local<v8::Value> value);

// Returns the string that `document.modelContext.executeTool()` resolves with,
// and that DevTools reports, for `result`, a tool's result as serialized by
// `SerializeToolResultToJSON()`. These consumers predate JSON results, and
// report a string result as the string itself (e.g., `hello` rather than
// `"hello"`), so this decodes `result` if it's the JSON of a string, keeping
// any unpaired surrogates, which `JSON.stringify()` escapes. Every other result
// is returned as is, which is what these consumers always got for objects,
// arrays, numbers, booleans, and null. So is a null `result`, which means that
// a declarative tool's form submission navigated.
String ToolResultToLegacyString(const String& result);

// Converts `value`, which must be the result of `JSON.parse()`, to a
// `JSONValue`, which script can't observe or change. This mirrors
// https://infra.spec.whatwg.org/#convert-a-json-derived-javascript-value-to-an-infra-value,
// and never runs script, since objects created by `JSON.parse()` only have own
// data properties. Returns null if `value` is nested too deeply, or contains a
// non-finite number (which `JSON.parse()` produces for numbers that overflow a
// double, like `1e400`).
std::unique_ptr<JSONValue> ConvertJSONDerivedValue(
    v8::Isolate* isolate,
    v8::Local<v8::Context> context,
    v8::Local<v8::Value> value);

// Parses `json`, which `JSON.stringify()` produced, into a `JSONValue`, with
// Blink's JSON parser, so that no script object is created along the way.
// Comments are not allowed, as `JSON.stringify()` doesn't produce any. The
// result nests at most as deep as `ConvertJSONDerivedValue()` allows. Returns
// null, with `error` set if given, if `json` nests deeper than that, or
// contains a string with an unpaired surrogate (which `JSON.stringify()`
// escapes, and Blink's parser rejects as ill-formed).
CORE_EXPORT std::unique_ptr<JSONValue> ParseSerializedJSON(
    const String& json,
    JSONParseErrorType* error = nullptr);

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_SCRIPT_TOOLS_JSON_HELPERS_H_
