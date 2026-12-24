// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/script_tools/tool_schema.h"

#include <string>

#include "base/test/task_environment.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_testing.h"
#include "third_party/blink/renderer/core/script_tools/json_helpers.h"
#include "third_party/blink/renderer/platform/json/json_values.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"
#include "third_party/blink/renderer/platform/wtf/text/strcat.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"

namespace blink {

namespace {

// Tests `ToolSchema` on its own, on `JSONValue`s, without a page. The
// web-observable behavior is covered by external/wpt/webmcp/imperative/; these
// tests pin the exact errors, so that a schema or value that's rejected for
// the wrong reason (e.g., a limit instead of a keyword) is noticed.
class ToolSchemaTest : public testing::Test {
 protected:
  // Compiles `schema_json` as an `inputSchema`, which must succeed.
  ToolSchema* Compile(const char* schema_json) {
    V8TestingScope scope;
    std::unique_ptr<JSONValue> schema = ParseSerializedJSON(schema_json);
    CHECK(schema) << schema_json;
    auto compiled = ToolSchema::Compile(
        scope.GetIsolate(), *schema, ToolSchema::RootRequirement::kObjectType);
    CHECK(compiled.has_value())
        << ToolSchema::FormatCompileError("inputSchema", compiled.error());
    return *compiled;
  }

  // Returns the formatted errors from validating `instance_json` against
  // `schema_json`: the empty string if it's valid.
  String Validate(const char* schema_json, const char* instance_json) {
    std::unique_ptr<JSONValue> instance = ParseSerializedJSON(instance_json);
    CHECK(instance) << instance_json;
    return ToolSchema::FormatValidationErrors(
        Compile(schema_json)->ValidateJSONForTesting(*instance));
  }

  // Returns the formatted error from compiling `schema_json` as an
  // `inputSchema`, which must fail.
  String CompileError(const char* schema_json) {
    V8TestingScope scope;
    std::unique_ptr<JSONValue> schema = ParseSerializedJSON(schema_json);
    CHECK(schema) << schema_json;
    auto compiled = ToolSchema::Compile(
        scope.GetIsolate(), *schema, ToolSchema::RootRequirement::kObjectType);
    CHECK(!compiled.has_value()) << schema_json;
    return ToolSchema::FormatCompileError("inputSchema", compiled.error());
  }

 private:
  test::TaskEnvironment task_environment_;
};

struct KeywordCase {
  const char* schema;
  const char* instance;
  // The expected `FormatValidationErrors()` output; empty if valid.
  const char* errors;
};

class ToolSchemaKeywordTest : public ToolSchemaTest,
                              public testing::WithParamInterface<KeywordCase> {
};

TEST_P(ToolSchemaKeywordTest, Validate) {
  const KeywordCase& c = GetParam();
  EXPECT_EQ(Validate(c.schema, c.instance), String(c.errors))
      << c.schema << " with " << c.instance;
}

// One valid and one invalid instance per keyword, with the error that the
// invalid one reports.
INSTANTIATE_TEST_SUITE_P(
    Keywords,
    ToolSchemaKeywordTest,
    testing::Values(
        KeywordCase{R"({"type":"object"})", R"({})", ""},
        KeywordCase{
            R"({"type":"object","properties":{"a":{"type":"integer"}}})",
            R"({"a":1.0})", ""},
        KeywordCase{
            R"({"type":"object","properties":{"a":{"type":"integer"}}})",
            R"({"a":1.5})", "/a must be integer"},
        KeywordCase{
            R"({"type":"object","properties":{"a":{"type":["string","null"]}}})",
            R"({"a":null})", ""},
        KeywordCase{
            R"({"type":"object","properties":{"a":{"type":["string","null"]}}})",
            R"({"a":1})", "/a must be null or string"},
        KeywordCase{R"({"type":"object","properties":{"a":{"enum":[0]}}})",
                    R"({"a":-0})", ""},
        KeywordCase{
            R"({"type":"object","properties":{"a":{"enum":[1,"b",null]}}})",
            R"({"a":"b"})", ""},
        KeywordCase{
            R"({"type":"object","properties":{"a":{"enum":[1,"b",null]}}})",
            R"({"a":2})", "/a must be equal to one of the allowed values"},
        KeywordCase{
            R"({"type":"object","properties":{"a":{"const":{"x":[1]}}}})",
            R"({"a":{"x":[1]}})", ""},
        KeywordCase{
            R"({"type":"object","properties":{"a":{"const":{"x":[1]}}}})",
            R"({"a":{"x":[2]}})", "/a must be equal to the constant"},
        KeywordCase{R"({"type":"object","required":["a"]})", R"({"a":0})", ""},
        KeywordCase{R"({"type":"object","required":["a"]})", R"({})",
                    "(root) must have required property 'a'"},
        KeywordCase{R"({"type":"object","additionalProperties":false})",
                    R"({"a":0})",
                    "(root) must NOT have additional property 'a'"},
        KeywordCase{
            R"({"type":"object","additionalProperties":{"type":"number"}})",
            R"({"a":1})", ""},
        KeywordCase{
            R"({"type":"object","additionalProperties":{"type":"number"}})",
            R"({"a":"x"})", "/a must be number"},
        KeywordCase{R"({"type":"object","properties":{"b":false}})",
                    R"({"b":1})", "/b is not allowed by a false schema"},
        KeywordCase{R"({"type":"object","properties":{"a":{"minLength":2}}})",
                    R"({"a":"\ud83d\ude00\ud83d\ude00"})", ""},
        KeywordCase{R"({"type":"object","properties":{"a":{"minLength":2}}})",
                    R"({"a":"\ud83d\ude00"})",
                    "/a must NOT have fewer than 2 characters"},
        KeywordCase{R"({"type":"object","properties":{"a":{"maxLength":1}}})",
                    R"({"a":"ab"})", "/a must NOT have more than 1 characters"},
        KeywordCase{
            R"({"type":"object","properties":{"a":{"pattern":"^a+$"}}})",
            R"({"a":"aaa"})", ""},
        KeywordCase{
            R"({"type":"object","properties":{"a":{"pattern":"^a+$"}}})",
            R"({"a":"ab"})", "/a must match pattern \"^a+$\""},
        KeywordCase{R"({"type":"object","properties":{"a":{"pattern":"^$"}}})",
                    R"({"a":""})", ""},
        KeywordCase{R"({"type":"object","properties":{"a":{"pattern":"."}}})",
                    R"({"a":""})", "/a must match pattern \".\""},
        KeywordCase{R"({"type":"object","properties":{"a":{"minimum":1}}})",
                    R"({"a":0.5})", "/a must be >= 1"},
        KeywordCase{R"({"type":"object","properties":{"a":{"maximum":1}}})",
                    R"({"a":1.5})", "/a must be <= 1"},
        KeywordCase{
            R"({"type":"object","properties":{"a":{"exclusiveMinimum":1}}})",
            R"({"a":1})", "/a must be > 1"},
        KeywordCase{
            R"({"type":"object","properties":{"a":{"exclusiveMaximum":1}}})",
            R"({"a":1})", "/a must be < 1"},
        KeywordCase{
            R"({"type":"object","properties":{"a":{"multipleOf":0.01}}})",
            R"({"a":19.99})", ""},
        KeywordCase{
            R"({"type":"object","properties":{"a":{"multipleOf":0.01}}})",
            R"({"a":19.991})", "/a must be a multiple of 0.01"},
        KeywordCase{R"({"type":"object","properties":{"a":{"minItems":1}}})",
                    R"({"a":[]})", "/a must NOT have fewer than 1 items"},
        KeywordCase{R"({"type":"object","properties":{"a":{"maxItems":1}}})",
                    R"({"a":[1,2]})", "/a must NOT have more than 1 items"},
        KeywordCase{
            R"({"type":"object","properties":{"a":{"items":{"type":"number"}}}})",
            R"({"a":[1,"b"]})", "/a/1 must be number"},
        KeywordCase{
            R"({"type":"object","properties":{"a":{"allOf":[{"minimum":1},{"maximum":3}]}}})",
            R"({"a":4})", "/a must be <= 3"},
        KeywordCase{
            R"({"type":"object","properties":{"a":{"anyOf":[{"type":"string"},{"type":"number"}]}}})",
            R"({"a":true})", "/a must match at least one schema in \"anyOf\""},
        KeywordCase{
            R"({"type":"object","properties":{"a":{"oneOf":[{"type":"integer"},{"minimum":2}]}}})",
            R"({"a":3})",
            "/a must match exactly one schema in \"oneOf\", but matches more "
            "than one"},
        KeywordCase{
            R"({"type":"object","properties":{"a":{"oneOf":[{"type":"integer"},{"minimum":2}]}}})",
            R"({"a":1.5})",
            "/a must match exactly one schema in \"oneOf\", but matches none"},
        KeywordCase{
            R"({"type":"object","properties":{"a":{"not":{"type":"string"}}}})",
            R"({"a":"s"})",
            "/a must NOT be valid against the schema in \"not\""},
        KeywordCase{
            R"({"type":"object","properties":{"a/b":{"type":"string"}}})",
            R"({"a/b":1})", "/a~1b must be string"}));

// `multipleOf` divides the decimals that `Number::toString()` gives the value
// and the divisor exactly, which the WPT covers for everyday values. These are
// the edge cases of that decimal arithmetic: no exponent form, 17 significant
// digits, denormals, large integers, and a near miss.
TEST_F(ToolSchemaTest, MultipleOfEdgeCases) {
  const char kSchema[] =
      R"({"type":"object","properties":{"a":{"multipleOf":%s}}})";
  auto validate = [&](const char* multiple_of, const char* value) {
    std::string schema = kSchema;
    schema.replace(schema.find("%s"), 2, multiple_of);
    std::string instance = std::string(R"({"a":)") + value + "}";
    return Validate(schema.c_str(), instance.c_str()).empty();
  };
  EXPECT_TRUE(validate("0.01", "100.01"));
  EXPECT_TRUE(validate("0.01", "1e20"));
  EXPECT_TRUE(validate("1e-17", "0.30000000000000004"));
  EXPECT_TRUE(validate("5e-324", "1e-323"));
  EXPECT_TRUE(validate("10", "123456789012345680000"));
  EXPECT_TRUE(validate("0.1", "0.3"));
  EXPECT_FALSE(validate("0.1", "0.30000000000000004"));
  EXPECT_FALSE(validate("3", "10"));
  EXPECT_FALSE(validate("0.01", "100.015"));
}

TEST_F(ToolSchemaTest, CompileErrors) {
  EXPECT_EQ(CompileError(R"({"type":"string"})"),
            "Invalid inputSchema: The root schema must have \"type\": "
            "\"object\", since tool arguments are always objects.");
  EXPECT_EQ(
      CompileError(R"({"type":"object","properties":{"a":{"someOf":[]}}})"),
      "Invalid inputSchema at /properties/a/someOf: \"someOf\" is not a "
      "supported keyword.");
  EXPECT_EQ(
      CompileError(R"({"type":"object","properties":{"a":{"minItems":-1}}})"),
      "Invalid inputSchema at /properties/a/minItems: \"minItems\" must "
      "be a non-negative integer.");
  EXPECT_TRUE(
      CompileError(R"({"type":"object","properties":{"a":{"pattern":"("}}})")
          .starts_with("Invalid inputSchema at /properties/a/pattern: "
                       "\"pattern\" must be a valid regular expression: "));
  // Patterns are compiled with the "u" flag, which rejects identity escapes
  // like "\-" that are valid without it.
  EXPECT_TRUE(
      CompileError(R"({"type":"object","properties":{"a":{"pattern":"\\-"}}})")
          .starts_with("Invalid inputSchema at /properties/a/pattern: "
                       "\"pattern\" must be a valid regular expression: "));
  EXPECT_EQ(
      CompileError(
          R"({"$schema":"http://json-schema.org/draft-07/schema#","type":"object"})"),
      "Invalid inputSchema at /$schema: \"$schema\" must be "
      "\"https://json-schema.org/draft/2020-12/schema\", since WebMCP only "
      "supports JSON Schema 2020-12.");
}

// The description of a value's errors is capped, and says how many errors it
// leaves out.
TEST_F(ToolSchemaTest, FormatValidationErrorsIsCapped) {
  using ValidationError = ToolSchema::ValidationError;
  const String long_message = String::FromUtf8(std::string(3000, 'm'));
  Vector<ValidationError> errors;
  errors.push_back(ValidationError{"/a", "must be string"});
  errors.push_back(ValidationError{"/b", long_message});
  errors.push_back(ValidationError{"/c", long_message});
  EXPECT_EQ(ToolSchema::FormatValidationErrors(errors),
            StrCat({"/a must be string; /b ", long_message, "; and 1 more"}));

  errors.insert(0, ValidationError{"/z", long_message});
  EXPECT_EQ(ToolSchema::FormatValidationErrors(errors),
            StrCat({"/z ", long_message, "; /a must be string; and 2 more"}));

  // A single description that is too long is truncated.
  errors.clear();
  errors.push_back(
      ValidationError{"/a", String::FromUtf8(std::string(5000, 'm'))});
  EXPECT_EQ(ToolSchema::FormatValidationErrors(errors),
            StrCat({"/a ", String::FromUtf8(std::string(4093, 'm')), "..."}));
}

// Exceeding the pattern evaluation budget makes validation indeterminate: it
// clears earlier errors and fails closed even under "not" or "oneOf".
TEST_F(ToolSchemaTest, PatternEvaluationBudgetClearsErrorsAndFailsClosed) {
  auto make_many_a = []() {
    auto array = std::make_unique<JSONArray>();
    for (int i = 0; i < 1001; ++i) {
      array->PushString("a");
    }
    return array;
  };

  // Earlier type error must be replaced by the single indeterminate error.
  {
    ToolSchema* schema = Compile(R"({
      "type": "object",
      "properties": {
        "bad": {"type": "number"},
        "many": {"type": "array", "items": {"pattern": "^a$"}}
      }
    })");
    auto instance = std::make_unique<JSONObject>();
    instance->SetString("bad", "not-a-number");
    instance->SetArray("many", make_many_a());
    EXPECT_EQ(ToolSchema::FormatValidationErrors(
                  schema->ValidateJSONForTesting(*instance)),
              "/many/1000 could not be checked against \"pattern\", because "
              "too many patterns were evaluated");
  }

  // Under "not", exhausting the budget still fails validation.
  {
    ToolSchema* schema = Compile(R"({
      "type": "object",
      "not": {
        "properties": {
          "many": {"type": "array", "items": {"pattern": "^a$"}}
        }
      }
    })");
    auto instance = std::make_unique<JSONObject>();
    instance->SetArray("many", make_many_a());
    EXPECT_EQ(ToolSchema::FormatValidationErrors(
                  schema->ValidateJSONForTesting(*instance)),
              "/many/1000 could not be checked against \"pattern\", because "
              "too many patterns were evaluated");
  }

  // Under "oneOf", exhausting the budget fails validation even if another
  // branch already matched.
  {
    ToolSchema* schema = Compile(R"({
      "type": "object",
      "oneOf": [
        {},
        {
          "properties": {
            "many": {"type": "array", "items": {"pattern": "^a$"}}
          }
        }
      ]
    })");
    auto instance = std::make_unique<JSONObject>();
    instance->SetArray("many", make_many_a());
    EXPECT_EQ(ToolSchema::FormatValidationErrors(
                  schema->ValidateJSONForTesting(*instance)),
              "/many/1000 could not be checked against \"pattern\", because "
              "too many patterns were evaluated");
  }
}

}  // namespace

}  // namespace blink
