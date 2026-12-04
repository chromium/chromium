// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "services/on_device_model/public/cpp/tool_validation.h"

#include <algorithm>
#include <cstddef>
#include <string>
#include <string_view>
#include <utility>

#include "base/json/json_reader.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/values.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace on_device_model {
namespace {

base::DictValue MakeObjectSchemaWithProperties(size_t count) {
  base::DictValue props;
  for (size_t i = 0; i < count; ++i) {
    base::DictValue prop_schema;
    prop_schema.Set("type", "string");
    props.Set(base::StrCat({"p", base::NumberToString(i)}),
              std::move(prop_schema));
  }
  base::DictValue schema;
  schema.Set("type", "object");
  schema.Set("properties", std::move(props));
  return schema;
}

// Builds nested dicts whose innermost empty dict sits at raw JSON `depth`
// (root = 0).
base::DictValue MakeNestedDictSchema(size_t depth) {
  base::DictValue current;
  for (size_t i = 0; i < depth; ++i) {
    base::DictValue parent;
    parent.Set("nested", std::move(current));
    current = std::move(parent);
  }
  return current;
}

// Builds a root schema `{"examples": [[...]]}` whose innermost empty list sits
// at raw JSON `depth` (must be >= 1, since root = 0).
base::DictValue MakeNestedListSchema(size_t depth) {
  base::ListValue current;
  for (size_t i = 1; i < depth; ++i) {
    base::ListValue parent;
    parent.Append(std::move(current));
    current = std::move(parent);
  }
  base::DictValue root;
  root.Set("examples", std::move(current));
  return root;
}

TEST(ToolValidationTest, IsValidToolNameValid) {
  EXPECT_TRUE(IsValidToolName("lookup"));
  EXPECT_TRUE(IsValidToolName("testTool"));
  EXPECT_TRUE(IsValidToolName("get_weather"));
  EXPECT_TRUE(IsValidToolName("test-tool"));
  EXPECT_TRUE(IsValidToolName("ns.action"));
  EXPECT_TRUE(IsValidToolName("_priv"));
  EXPECT_TRUE(IsValidToolName(std::string(kMaxToolNameLength, 'a')));
}

TEST(ToolValidationTest, IsValidToolNameInvalid) {
  EXPECT_FALSE(IsValidToolName(""));
  EXPECT_FALSE(IsValidToolName(std::string(kMaxToolNameLength + 1, 'a')));
  EXPECT_FALSE(IsValidToolName("1tool"));
  EXPECT_FALSE(IsValidToolName("-tool"));
  EXPECT_FALSE(IsValidToolName(".tool"));
  EXPECT_FALSE(IsValidToolName("has space"));
  EXPECT_FALSE(IsValidToolName("ns:action"));
  EXPECT_FALSE(IsValidToolName("bad\"quote"));
  EXPECT_FALSE(IsValidToolName("bad\\slash"));
  EXPECT_FALSE(IsValidToolName("bad\nnewline"));
  EXPECT_FALSE(IsValidToolName(std::string_view("bad\0nul", 7)));
  EXPECT_FALSE(IsValidToolName("<|turn|>"));
  EXPECT_FALSE(IsValidToolName("caf\xC3\xA9"));
}

TEST(ToolValidationTest, EmptySchemaSucceeds) {
  ToolDeclarationValidator validator;
  auto result = validator.Add("get_weather", "Gets weather", base::DictValue());
  EXPECT_TRUE(result.has_value()) << result.error();
}

TEST(ToolValidationTest, MaxToolCountBoundary) {
  ToolDeclarationValidator validator;
  for (size_t i = 0; i < kMaxToolCount; ++i) {
    auto result =
        validator.Add(base::StrCat({"tool_", base::NumberToString(i)}), "desc",
                      base::DictValue());
    ASSERT_TRUE(result.has_value()) << "tool " << i << ": " << result.error();
  }

  auto extra = validator.Add("tool_overflow", "desc", base::DictValue());
  EXPECT_FALSE(extra.has_value());
}

TEST(ToolValidationTest, DuplicateToolNamesAndOwnedStorage) {
  ToolDeclarationValidator validator;
  {
    std::string temp_name = "get_weather";
    auto result = validator.Add(temp_name, "desc", base::DictValue());
    ASSERT_TRUE(result.has_value()) << result.error();
    // Mutate and destroy the caller's backing buffer before checking duplicates
    // to ensure the validator owns its copy of seen names.
    temp_name.assign("mutated_name");
  }

  auto dup = validator.Add("get_weather", "desc", base::DictValue());
  EXPECT_FALSE(dup.has_value());

  // Name uniqueness is case-sensitive exact match.
  auto diff_case = validator.Add("Get_Weather", "desc", base::DictValue());
  EXPECT_TRUE(diff_case.has_value()) << diff_case.error();

  // The mutated buffer string was never registered.
  auto mutated = validator.Add("mutated_name", "desc", base::DictValue());
  EXPECT_TRUE(mutated.has_value()) << mutated.error();
}

TEST(ToolValidationTest, DescriptionLimits) {
  ToolDeclarationValidator validator;

  auto empty_desc = validator.Add("empty_desc", "", base::DictValue());
  EXPECT_TRUE(empty_desc.has_value()) << empty_desc.error();

  auto max_desc =
      validator.Add("max_desc", std::string(kMaxToolDescriptionLength, 'x'),
                    base::DictValue());
  EXPECT_TRUE(max_desc.has_value()) << max_desc.error();

  auto too_long =
      validator.Add("too_long", std::string(kMaxToolDescriptionLength + 1, 'x'),
                    base::DictValue());
  EXPECT_FALSE(too_long.has_value());

  auto embedded_nul = validator.Add(
      "nul_desc", std::string_view("hello\0world", 11), base::DictValue());
  EXPECT_FALSE(embedded_nul.has_value());
}

TEST(ToolValidationTest, SchemaDepthBoundary) {
  ToolDeclarationValidator validator;

  auto ok_dict = validator.Add("dict_ok", "desc",
                               MakeNestedDictSchema(kMaxToolSchemaDepth));
  EXPECT_TRUE(ok_dict.has_value()) << ok_dict.error();

  auto bad_dict = validator.Add("dict_too_deep", "desc",
                                MakeNestedDictSchema(kMaxToolSchemaDepth + 1));
  EXPECT_FALSE(bad_dict.has_value());

  auto ok_list = validator.Add("list_ok", "desc",
                               MakeNestedListSchema(kMaxToolSchemaDepth));
  EXPECT_TRUE(ok_list.has_value()) << ok_list.error();

  auto bad_list = validator.Add("list_too_deep", "desc",
                                MakeNestedListSchema(kMaxToolSchemaDepth + 1));
  EXPECT_FALSE(bad_list.has_value());

  // Scalar child inside a depth-`kMaxToolSchemaDepth` object is at depth + 1.
  base::DictValue leaf_too_deep;
  leaf_too_deep.Set("leaf", 1);
  for (size_t i = 0; i < kMaxToolSchemaDepth; ++i) {
    base::DictValue parent;
    parent.Set("examples", std::move(leaf_too_deep));
    leaf_too_deep = std::move(parent);
  }
  auto bad_leaf = validator.Add("leaf_too_deep", "desc", leaf_too_deep);
  EXPECT_FALSE(bad_leaf.has_value());
}

TEST(ToolValidationTest, PropertiesPerObjectLimit) {
  ToolDeclarationValidator validator;

  auto ok = validator.Add(
      "props_ok", "desc",
      MakeObjectSchemaWithProperties(kMaxToolSchemaPropertiesPerObject));
  EXPECT_TRUE(ok.has_value()) << ok.error();

  auto too_many = validator.Add(
      "props_too_many", "desc",
      MakeObjectSchemaWithProperties(kMaxToolSchemaPropertiesPerObject + 1));
  EXPECT_FALSE(too_many.has_value());
}

TEST(ToolValidationTest, TotalPropertiesBudgetAcrossSession) {
  ToolDeclarationValidator validator;
  constexpr size_t kFullTools =
      kMaxToolSchemaTotalProperties / kMaxToolSchemaPropertiesPerObject;
  constexpr size_t kRemainder =
      kMaxToolSchemaTotalProperties % kMaxToolSchemaPropertiesPerObject;

  for (size_t i = 0; i < kFullTools; ++i) {
    auto result = validator.Add(
        base::StrCat({"tool_", base::NumberToString(i)}), "desc",
        MakeObjectSchemaWithProperties(kMaxToolSchemaPropertiesPerObject));
    ASSERT_TRUE(result.has_value()) << result.error();
  }
  if constexpr (kRemainder > 0) {
    auto result = validator.Add("tool_remainder", "desc",
                                MakeObjectSchemaWithProperties(kRemainder));
    ASSERT_TRUE(result.has_value()) << result.error();
  }

  // One property past `kMaxToolSchemaTotalProperties` across the session fails.
  auto overflow =
      validator.Add("tool_overflow", "desc", MakeObjectSchemaWithProperties(1));
  EXPECT_FALSE(overflow.has_value());

  // A tool with zero properties still succeeds within tool count budget.
  auto zero_props = validator.Add("tool_zero", "desc", base::DictValue());
  EXPECT_TRUE(zero_props.has_value()) << zero_props.error();
}

TEST(ToolValidationTest, KeywordNamedPropertiesAllowed) {
  // Modeled on `describe_schema` in `ai_language_model_unittest.cc`, plus a
  // property literally named "enum".
  auto schema = base::JSONReader::ReadDict(R"({
    "type": "object",
    "properties": {
      "type": {
        "type": "string",
        "description": "Record kind",
        "nullable": true
      },
      "description": {
        "type": "string",
        "description": "Summary text"
      },
      "properties": {
        "type": "object",
        "properties": {
          "required": {
            "type": "boolean"
          },
          "nullable": {
            "type": "boolean"
          }
        },
        "required": ["required"]
      },
      "required": {
        "type": "array",
        "items": {
          "type": "object",
          "properties": {
            "type": {
              "type": "string"
            },
            "description": {
              "type": "string"
            },
            "properties": {
              "type": "string",
              "nullable": true
            },
            "required": {
              "type": "boolean"
            },
            "nullable": {
              "type": "boolean"
            }
          },
          "required": ["type", "description"]
        }
      },
      "enum": {
        "type": "string",
        "enum": ["integer", "string"]
      },
      "nullable": {
        "type": "boolean"
      }
    },
    "required": [
      "type", "description", "properties", "required", "enum", "nullable"
    ]
  })",
                                           base::JSON_PARSE_RFC);
  ASSERT_TRUE(schema);

  ToolDeclarationValidator validator;
  auto result =
      validator.Add("describe_schema", "Inspect JSON schema fields", *schema);
  EXPECT_TRUE(result.has_value()) << result.error();
}

TEST(ToolValidationTest, PropertyNameAllowlistAndLength) {
  auto make_schema_with_prop_name = [](std::string_view prop_name) {
    base::DictValue props;
    base::DictValue field;
    field.Set("type", "string");
    props.Set(prop_name, std::move(field));
    base::DictValue schema;
    schema.Set("type", "object");
    schema.Set("properties", std::move(props));
    return schema;
  };

  ToolDeclarationValidator validator;
  auto max_ok = validator.Add(
      "prop_max", "desc",
      make_schema_with_prop_name(std::string(kMaxToolPropertyNameLength, 'p')));
  EXPECT_TRUE(max_ok.has_value()) << max_ok.error();

  auto punctuated_ok =
      validator.Add("prop_punct", "desc", make_schema_with_prop_name("_a.b-1"));
  EXPECT_TRUE(punctuated_ok.has_value()) << punctuated_ok.error();

  const std::string too_long(kMaxToolPropertyNameLength + 1, 'p');
  const std::string with_nul("bad\0name", 8);
  for (std::string_view bad_name : {
           std::string_view(""),
           std::string_view(too_long),
           std::string_view("1leading_digit"),
           std::string_view("has\"quote"),
           std::string_view("has\nnewline"),
           std::string_view("has\\backslash"),
           std::string_view("has space"),
           std::string_view(with_nul),
       }) {
    auto result =
        validator.Add("bad_prop", "desc", make_schema_with_prop_name(bad_name));
    EXPECT_FALSE(result.has_value()) << "Expected failure for prop name";
  }
}

TEST(ToolValidationTest, EnumLimits) {
  auto make_enum_schema = [](base::ListValue values) {
    base::DictValue schema;
    schema.Set("type", "string");
    schema.Set("enum", std::move(values));
    return schema;
  };

  ToolDeclarationValidator validator;

  base::ListValue max_values;
  for (size_t i = 0; i < kMaxToolSchemaEnumValues; ++i) {
    max_values.Append(base::StrCat({"v", base::NumberToString(i)}));
  }
  auto ok_count =
      validator.Add("enum_ok", "desc", make_enum_schema(std::move(max_values)));
  EXPECT_TRUE(ok_count.has_value()) << ok_count.error();

  base::ListValue too_many_values;
  for (size_t i = 0; i < kMaxToolSchemaEnumValues + 1; ++i) {
    too_many_values.Append(base::StrCat({"v", base::NumberToString(i)}));
  }
  auto bad_count = validator.Add("enum_too_many", "desc",
                                 make_enum_schema(std::move(too_many_values)));
  EXPECT_FALSE(bad_count.has_value());

  base::ListValue max_len_values;
  max_len_values.Append(std::string(kMaxToolSchemaEnumStringLength, 'e'));
  auto ok_len = validator.Add("enum_len_ok", "desc",
                              make_enum_schema(std::move(max_len_values)));
  EXPECT_TRUE(ok_len.has_value()) << ok_len.error();

  base::ListValue too_long_values;
  too_long_values.Append(std::string(kMaxToolSchemaEnumStringLength + 1, 'e'));
  auto bad_len = validator.Add("enum_len_bad", "desc",
                               make_enum_schema(std::move(too_long_values)));
  EXPECT_FALSE(bad_len.has_value());

  // Spaces, ordinary punctuation, and valid UTF-8 succeed.
  base::ListValue punctuation_values;
  punctuation_values.Append("foo-bar baz");
  punctuation_values.Append("a/b:c,d'e");
  punctuation_values.Append("caf\xC3\xA9");
  auto ok_punct = validator.Add(
      "enum_punct", "desc", make_enum_schema(std::move(punctuation_values)));
  EXPECT_TRUE(ok_punct.has_value()) << ok_punct.error();

  // Non-string enum values (numbers, booleans, null) succeed.
  base::ListValue non_string_values;
  non_string_values.Append(1);
  non_string_values.Append(2.5);
  non_string_values.Append(true);
  non_string_values.Append(base::Value());
  auto ok_non_string =
      validator.Add("enum_non_string", "desc",
                    make_enum_schema(std::move(non_string_values)));
  EXPECT_TRUE(ok_non_string.has_value()) << ok_non_string.error();

  // Quotes, backslashes, and non-NUL ASCII control chars are allowed (escaping
  // is handled downstream in LiteRT-LM), while embedded NUL is still rejected.
  base::ListValue special_values;
  special_values.Append("a\"b");
  special_values.Append("a\\b");
  special_values.Append("a\nb");
  special_values.Append("a\rb");
  special_values.Append(
      "a\x7F"
      "b");
  auto ok_special = validator.Add("enum_special", "desc",
                                  make_enum_schema(std::move(special_values)));
  EXPECT_TRUE(ok_special.has_value()) << ok_special.error();

  base::ListValue nul_values;
  nul_values.Append(std::string_view("a\0b", 3));
  EXPECT_FALSE(
      validator.Add("enum_nul", "desc", make_enum_schema(std::move(nul_values)))
          .has_value());
}

TEST(ToolValidationTest, UnionBranchLimits) {
  auto make_union_schema = [](std::string_view keyword, size_t count) {
    base::ListValue branches;
    for (size_t i = 0; i < count; ++i) {
      base::DictValue branch;
      branch.Set("type", "string");
      branches.Append(std::move(branch));
    }
    base::DictValue schema;
    schema.Set(keyword, std::move(branches));
    return schema;
  };

  ToolDeclarationValidator validator;
  for (std::string_view keyword : {"oneOf", "one_of", "anyOf", "any_of"}) {
    auto ok =
        validator.Add(base::StrCat({"ok_", keyword}), "desc",
                      make_union_schema(keyword, kMaxToolSchemaUnionBranches));
    EXPECT_TRUE(ok.has_value()) << keyword << ": " << ok.error();

    auto bad = validator.Add(
        base::StrCat({"bad_", keyword}), "desc",
        make_union_schema(keyword, kMaxToolSchemaUnionBranches + 1));
    EXPECT_FALSE(bad.has_value()) << keyword;
  }

  // Nested schema rules (e.g., enum string length) still apply inside union
  // branches.
  base::DictValue bad_branch;
  base::ListValue bad_enum;
  bad_enum.Append(std::string(kMaxToolSchemaEnumStringLength + 1, 'e'));
  bad_branch.Set("enum", std::move(bad_enum));
  base::ListValue branches;
  branches.Append(std::move(bad_branch));
  base::DictValue schema;
  schema.Set("anyOf", std::move(branches));
  EXPECT_FALSE(validator.Add("nested_union_bad", "desc", schema).has_value());
}

TEST(ToolValidationTest, TypeArrayLimit) {
  auto make_type_array_schema = [](size_t count) {
    base::ListValue types;
    for (size_t i = 0; i < count; ++i) {
      types.Append("string");
    }
    base::DictValue schema;
    schema.Set("type", std::move(types));
    return schema;
  };

  ToolDeclarationValidator validator;
  auto ok = validator.Add(
      "type_ok", "desc", make_type_array_schema(kMaxToolSchemaTypeArrayLength));
  EXPECT_TRUE(ok.has_value()) << ok.error();

  auto bad =
      validator.Add("type_bad", "desc",
                    make_type_array_schema(kMaxToolSchemaTypeArrayLength + 1));
  EXPECT_FALSE(bad.has_value());
}

TEST(ToolValidationTest, TotalNodesPerToolLimit) {
  // Root dict (1) + `examples` list (1) + N scalar elements = N + 2 nodes.
  auto make_schema_with_nodes = [](size_t total_nodes) {
    base::ListValue items;
    for (size_t i = 0; i < total_nodes - 2; ++i) {
      items.Append(static_cast<int>(i));
    }
    base::DictValue schema;
    schema.Set("examples", std::move(items));
    return schema;
  };

  ToolDeclarationValidator validator;
  auto ok = validator.Add("nodes_ok", "desc",
                          make_schema_with_nodes(kMaxToolSchemaTotalNodes));
  EXPECT_TRUE(ok.has_value()) << ok.error();

  auto bad =
      validator.Add("nodes_bad", "desc",
                    make_schema_with_nodes(kMaxToolSchemaTotalNodes + 1));
  EXPECT_FALSE(bad.has_value());

  // Node budget is per-tool, so another tool with `kMaxToolSchemaTotalNodes`
  // succeeds.
  auto second_ok = validator.Add(
      "nodes_ok_2", "desc", make_schema_with_nodes(kMaxToolSchemaTotalNodes));
  EXPECT_TRUE(second_ok.has_value()) << second_ok.error();
}

TEST(ToolValidationTest, InvalidPropertiesAndRequiredTypes) {
  ToolDeclarationValidator validator;

  base::DictValue props_list;
  props_list.Set("properties", base::ListValue());
  EXPECT_FALSE(validator.Add("props_list", "desc", props_list).has_value());

  base::DictValue props_string;
  props_string.Set("properties", "not an object");
  EXPECT_FALSE(validator.Add("props_string", "desc", props_string).has_value());

  base::DictValue required_string;
  required_string.Set("required", "not an array");
  EXPECT_FALSE(
      validator.Add("required_string", "desc", required_string).has_value());

  base::DictValue required_non_string_entry;
  base::ListValue req_list;
  req_list.Append("ok");
  req_list.Append(42);
  required_non_string_entry.Set("required", std::move(req_list));
  EXPECT_FALSE(
      validator.Add("required_bad_entry", "desc", required_non_string_entry)
          .has_value());
}

TEST(ToolValidationTest, EmbeddedNulInSchemaKeysAndValuesRejected) {
  ToolDeclarationValidator validator;

  base::DictValue nul_key;
  nul_key.Set(std::string_view("a\0b", 3), "value");
  EXPECT_FALSE(validator.Add("nul_key", "desc", nul_key).has_value());

  base::DictValue nul_value;
  nul_value.Set("description", std::string_view("a\0b", 3));
  EXPECT_FALSE(validator.Add("nul_value", "desc", nul_value).has_value());

  base::DictValue nul_required;
  base::ListValue req;
  req.Append(std::string_view("a\0b", 3));
  nul_required.Set("required", std::move(req));
  EXPECT_FALSE(validator.Add("nul_required", "desc", nul_required).has_value());
}

TEST(ToolValidationTest, FailedAddIsAtomic) {
  ToolDeclarationValidator validator;

  constexpr size_t kRemainder =
      kMaxToolSchemaTotalProperties % kMaxToolSchemaPropertiesPerObject;
  constexpr size_t kLastToolProps =
      kRemainder != 0 ? kRemainder : kMaxToolSchemaPropertiesPerObject;
  constexpr size_t kFullTools =
      (kMaxToolSchemaTotalProperties - kLastToolProps) /
      kMaxToolSchemaPropertiesPerObject;

  // Fill `kMaxToolCount - 1` tool slots, leaving exactly `kLastToolProps`
  // property slots remaining in the session budget.
  for (size_t i = 0; i < kFullTools; ++i) {
    auto res = validator.Add(
        base::StrCat({"heavy_", base::NumberToString(i)}), "desc",
        MakeObjectSchemaWithProperties(kMaxToolSchemaPropertiesPerObject));
    ASSERT_TRUE(res.has_value()) << res.error();
  }
  for (size_t i = kFullTools; i < kMaxToolCount - 1; ++i) {
    auto res = validator.Add(base::StrCat({"light_", base::NumberToString(i)}),
                             "desc", base::DictValue());
    ASSERT_TRUE(res.has_value()) << res.error();
  }

  // Attempt to add a tool that consumes all remaining property slots and then
  // fails on an invalid `required` entry.
  base::DictValue failing_schema =
      MakeObjectSchemaWithProperties(kLastToolProps);
  failing_schema.Set("required", "not an array");
  auto failed = validator.Add("reusable_name", "desc", failing_schema);
  ASSERT_FALSE(failed.has_value());

  // Because `Add()` is atomic, the name, final tool slot, and all remaining
  // property slots must still be available.
  auto succeeded = validator.Add(
      "reusable_name", "desc", MakeObjectSchemaWithProperties(kLastToolProps));
  EXPECT_TRUE(succeeded.has_value()) << succeeded.error();
}

TEST(ToolValidationTest, RequiredArrayLimitsAndAllowlist) {
  auto make_required_schema = [](base::ListValue required) {
    base::DictValue schema;
    schema.Set("type", "object");
    schema.Set("required", std::move(required));
    return schema;
  };

  ToolDeclarationValidator validator;

  base::ListValue max_req;
  for (size_t i = 0; i < kMaxToolSchemaPropertiesPerObject; ++i) {
    max_req.Append(base::StrCat({"p", base::NumberToString(i)}));
  }
  auto ok_count =
      validator.Add("req_ok", "desc", make_required_schema(std::move(max_req)));
  EXPECT_TRUE(ok_count.has_value()) << ok_count.error();

  base::ListValue too_many_req;
  for (size_t i = 0; i < kMaxToolSchemaPropertiesPerObject + 1; ++i) {
    too_many_req.Append(base::StrCat({"p", base::NumberToString(i)}));
  }
  EXPECT_FALSE(validator
                   .Add("req_too_many", "desc",
                        make_required_schema(std::move(too_many_req)))
                   .has_value());

  base::ListValue max_len_req;
  max_len_req.Append(std::string(kMaxToolPropertyNameLength, 'r'));
  max_len_req.Append("_a.b-1");
  auto ok_entry = validator.Add("req_entry_ok", "desc",
                                make_required_schema(std::move(max_len_req)));
  EXPECT_TRUE(ok_entry.has_value()) << ok_entry.error();

  const std::string too_long(kMaxToolPropertyNameLength + 1, 'r');
  const std::string with_nul("bad\0nul", 7);
  for (std::string_view bad_entry : {
           std::string_view(""),
           std::string_view(too_long),
           std::string_view("1leading_digit"),
           std::string_view("has space"),
           std::string_view("has\"quote"),
           std::string_view("<|turn|>"),
           std::string_view("caf\xC3\xA9"),
           std::string_view(with_nul),
       }) {
    base::ListValue req;
    req.Append(bad_entry);
    EXPECT_FALSE(
        validator.Add("req_bad", "desc", make_required_schema(std::move(req)))
            .has_value())
        << "Expected failure for required entry";
  }
}

TEST(ToolValidationTest, GenericSchemaStringAndKeyLimits) {
  ToolDeclarationValidator validator;
  const std::string max_str(kMaxToolSchemaStringLength, 's');
  const std::string too_long_str(kMaxToolSchemaStringLength + 1, 's');

  // Nested property `description`.
  auto make_nested_desc = [](std::string_view desc) {
    base::DictValue field;
    field.Set("type", "string");
    field.Set("description", desc);
    base::DictValue props;
    props.Set("field", std::move(field));
    base::DictValue schema;
    schema.Set("type", "object");
    schema.Set("properties", std::move(props));
    return schema;
  };
  auto ok_nested_desc =
      validator.Add("nested_desc_ok", "desc", make_nested_desc(max_str));
  EXPECT_TRUE(ok_nested_desc.has_value()) << ok_nested_desc.error();
  EXPECT_FALSE(
      validator.Add("nested_desc_bad", "desc", make_nested_desc(too_long_str))
          .has_value());

  // Generic metadata string values (`examples`, `pattern`).
  base::DictValue ok_examples;
  base::ListValue ok_ex_list;
  ok_ex_list.Append(max_str);
  ok_examples.Set("examples", std::move(ok_ex_list));
  EXPECT_TRUE(validator.Add("examples_ok", "desc", ok_examples).has_value());

  base::DictValue bad_examples;
  base::ListValue bad_ex_list;
  bad_ex_list.Append(too_long_str);
  bad_examples.Set("examples", std::move(bad_ex_list));
  EXPECT_FALSE(validator.Add("examples_bad", "desc", bad_examples).has_value());

  // Non-`properties` dict keys (in schema object and inside generic dicts).
  base::DictValue ok_root_key;
  ok_root_key.Set(max_str, 1);
  EXPECT_TRUE(validator.Add("root_key_ok", "desc", ok_root_key).has_value());

  base::DictValue bad_root_key;
  bad_root_key.Set(too_long_str, 1);
  EXPECT_FALSE(validator.Add("root_key_bad", "desc", bad_root_key).has_value());

  base::DictValue ok_default_dict;
  ok_default_dict.Set(max_str, 1);
  base::DictValue ok_default;
  ok_default.Set("default", std::move(ok_default_dict));
  EXPECT_TRUE(validator.Add("default_key_ok", "desc", ok_default).has_value());

  base::DictValue bad_default_dict;
  bad_default_dict.Set(too_long_str, 1);
  base::DictValue bad_default;
  bad_default.Set("default", std::move(bad_default_dict));
  EXPECT_FALSE(
      validator.Add("default_key_bad", "desc", bad_default).has_value());

  // `type` array string entries.
  base::DictValue ok_type_arr;
  base::ListValue ok_types;
  ok_types.Append(max_str);
  ok_type_arr.Set("type", std::move(ok_types));
  EXPECT_TRUE(validator.Add("type_str_ok", "desc", ok_type_arr).has_value());

  base::DictValue bad_type_arr;
  base::ListValue bad_types;
  bad_types.Append(too_long_str);
  bad_type_arr.Set("type", std::move(bad_types));
  EXPECT_FALSE(validator.Add("type_str_bad", "desc", bad_type_arr).has_value());
}

TEST(ToolValidationTest, TotalSchemaStringBytesBudgetAcrossSession) {
  auto make_schema_with_exact_string_bytes = [](size_t total_bytes) {
    base::DictValue schema;
    if (total_bytes == 1) {
      // Single 1-byte key "e" with integer value (0 string bytes).
      schema.Set("e", 1);
      return schema;
    }
    base::ListValue chunks;
    size_t remaining = total_bytes - 1;  // Reserve 1 byte for key "e".
    while (remaining > 0) {
      const size_t chunk = std::min(remaining, kMaxToolSchemaStringLength);
      chunks.Append(std::string(chunk, 'x'));
      remaining -= chunk;
    }
    schema.Set("e", std::move(chunks));
    return schema;
  };

  ToolDeclarationValidator validator;
  constexpr size_t kHalfBudget = kMaxToolSchemaTotalStringBytes / 2;
  constexpr size_t kRemainingBudget =
      kMaxToolSchemaTotalStringBytes - kHalfBudget;

  auto first = validator.Add("first", "desc",
                             make_schema_with_exact_string_bytes(kHalfBudget));
  ASSERT_TRUE(first.has_value()) << first.error();

  // Attempt a tool that fills the remaining string byte budget ("e" + 8-byte
  // key "required") before failing on invalid `required` type.
  constexpr size_t kRequiredKeyLen = std::string_view("required").size();
  base::DictValue failing =
      make_schema_with_exact_string_bytes(kRemainingBudget - kRequiredKeyLen);
  failing.Set("required", "not an array");
  ASSERT_FALSE(validator.Add("atomic_bytes", "desc", failing).has_value());

  // Because `Add()` is atomic, the entire remaining byte budget is still
  // available.
  auto second =
      validator.Add("atomic_bytes", "desc",
                    make_schema_with_exact_string_bytes(kRemainingBudget));
  EXPECT_TRUE(second.has_value()) << second.error();

  // One additional byte in any subsequent tool schema fails.
  EXPECT_FALSE(
      validator
          .Add("overflow_1", "desc", make_schema_with_exact_string_bytes(1))
          .has_value());

  // An empty schema (0 bytes) still succeeds within the tool count budget.
  auto empty_ok = validator.Add("empty_ok", "desc", base::DictValue());
  EXPECT_TRUE(empty_ok.has_value()) << empty_ok.error();
}

}  // namespace
}  // namespace on_device_model
