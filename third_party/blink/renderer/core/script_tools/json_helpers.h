// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_SCRIPT_TOOLS_JSON_HELPERS_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_SCRIPT_TOOLS_JSON_HELPERS_H_

#include "third_party/blink/renderer/platform/wtf/forward.h"
#include "v8/include/v8-forward.h"

namespace blink {

class ScriptObject;
class ScriptState;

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

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_SCRIPT_TOOLS_JSON_HELPERS_H_
