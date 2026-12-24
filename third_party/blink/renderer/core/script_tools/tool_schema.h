// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_SCRIPT_TOOLS_TOOL_SCHEMA_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_SCRIPT_TOOLS_TOOL_SCHEMA_H_

#include <memory>

#include "base/types/expected.h"
#include "base/types/pass_key.h"
#include "third_party/blink/renderer/core/core_export.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_vector.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/heap/member.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"
#include "third_party/blink/renderer/platform/wtf/vector.h"
#include "v8/include/v8-forward.h"

namespace blink {

class JSONValue;
class ScriptRegexp;
class ScriptState;

// A WebMCP tool schema (a tool's `inputSchema` or `outputSchema`) that has
// been checked against the subset of JSON Schema 2020-12 that WebMCP supports,
// and compiled so that values can be validated against it. See
// https://github.com/webmachinelearning/webmcp/issues/92.
//
// The supported subset is closed: a schema that uses any keyword outside of it
// is rejected, rather than having that keyword ignored as JSON Schema would
// otherwise do. "$schema" is only accepted in the root schema, and only naming
// JSON Schema 2020-12. So every schema that `Compile()` accepts is a valid JSON
// Schema 2020-12 schema, and for every such schema, `Validate()` reaches the
// same verdict as a conforming JSON Schema 2020-12 validator, except that:
//   - a value whose validation exceeds the limits in tool_schema.cc and
//     json_helpers.cc is invalid, whatever its subschemas' results (e.g., even
//     under "not"), and
//   - TODO(crbug.com/548055072): a "pattern" whose evaluation exceeds
//     `ScriptRegexp`'s backtrack limit or throws (e.g., Irregexp backtrack
//     stack overflow) currently counts as not matching, since
//     `ScriptRegexp::Match()` reports both as -1, so under "not" or "oneOf",
//     it can make an invalid value valid. It should make the value invalid,
//     like the other limits.
//
// "multipleOf" divides exactly the decimals that ECMAScript's
// Number::toString() gives the value and the divisor, so, e.g., 19.99 is a
// multiple of 0.01, even though dividing their doubles doesn't give an integer.
//
// Neither compiling nor validating runs page script, which `Compile()`,
// `Validate()`, and `ValidateJSON()` enforce with a `ScriptForbiddenScope`.
class CORE_EXPORT ToolSchema final : public GarbageCollected<ToolSchema> {
 public:
  enum class CompileErrorType {
    // The schema is not a valid JSON Schema (e.g., a keyword has a value of the
    // wrong type), or does not meet a WebMCP-specific requirement.
    kMalformed,
    // The schema uses a keyword, or a "$schema" dialect, that WebMCP does not
    // support.
    kUnsupported,
    // The schema exceeds WebMCP's limits on schema size or nesting.
    kLimitExceeded,
  };

  struct CompileError {
    CompileErrorType type;
    // A JSON Pointer (RFC 6901) to the offending part of the schema.
    String schema_location;
    String message;
  };

  struct ValidationError {
    // A JSON Pointer (RFC 6901) to the offending part of the validated value.
    String instance_location;
    String message;
  };

  // What `Compile()` requires of a root schema, besides being an object, which
  // every tool schema must be, since tool schemas are exposed to script as
  // objects.
  enum class RootRequirement {
    kNone,
    // `"type": "object"`, which MCP requires of a tool's `inputSchema`, since
    // tool arguments are always objects.
    kObjectType,
  };

  // The maximum number of errors that `Validate()` reports.
  static constexpr wtf_size_t kMaxReportedErrors = 10;

  // Compiles `schema`, a tool schema produced by `ParseSerializedJSON()`
  // (see json_helpers.h). If `schema` has several problems, the error is about
  // the first one found: the root requirements are checked first, and then
  // each (sub)schema's keywords, in order, depth-first. Since keywords are in
  // the order that `JSON.stringify()` serialized them, so are the errors.
  static base::expected<ToolSchema*, CompileError> Compile(
      v8::Isolate* isolate,
      const JSONValue& schema,
      RootRequirement root_requirement);

  // Validates `value`, which must be the result of `JSON.parse()` in
  // `script_state`'s realm. Returns an empty vector if `value` is valid, and at
  // most `kMaxReportedErrors` errors otherwise.
  Vector<ValidationError> Validate(ScriptState* script_state,
                                   v8::Local<v8::Value> value) const;
  Vector<ValidationError> ValidateJSONForTesting(
      const JSONValue& instance) const {
    return ValidateJSON(instance);
  }

  // Returns a human-readable description of `error` in the schema named
  // `schema_name`, e.g., "Invalid inputSchema at /properties/a/someOf:
  // \"someOf\" is not a supported keyword."
  static String FormatCompileError(const char* schema_name,
                                   const CompileError& error);

  // Returns a human-readable description of `errors`, e.g.,
  // "/quantity must be >= 1; (root) must have required property 'name'". The
  // property names and patterns that it quotes are truncated, and so is the
  // whole description, past a few kilobytes.
  static String FormatValidationErrors(const Vector<ValidationError>& errors);

  // A compiled (sub)schema. Defined in tool_schema.cc.
  struct Node;

  ToolSchema(base::PassKey<ToolSchema>,
             std::unique_ptr<const Node> root,
             HeapVector<Member<ScriptRegexp>> regexps);
  ~ToolSchema();

  void Trace(Visitor* visitor) const;

 private:
  Vector<ValidationError> ValidateJSON(const JSONValue& instance) const;

  std::unique_ptr<const Node> root_;
  // The compiled `pattern` keywords in the schema, which `Node`s refer to by
  // index. Compiled once at registration, and reused by every validation.
  HeapVector<Member<ScriptRegexp>> regexps_;
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_SCRIPT_TOOLS_TOOL_SCHEMA_H_
