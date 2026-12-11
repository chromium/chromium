// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/tools/registry/tool_schema_builder.h"

#include <string_view>

#include "base/values.h"
#include "components/actor/core/tool_declaration.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace actor {
namespace {

TEST(ToolSchemaBuilderTest, EmptyBuilderProducesEmptyObjectSchema) {
  base::DictValue expected = base::DictValue()
                                 .Set("type", "object")
                                 .Set("properties", base::DictValue())
                                 .Set("additionalProperties", false);
  EXPECT_EQ(ToolSchemaBuilder().Build().parameters_json_schema, expected);
}

TEST(ToolSchemaBuilderTest, AddsStringProperty) {
  base::DictValue schema = ToolSchemaBuilder()
                               .AddStringProperty("query", "Search query.")
                               .Build()
                               .parameters_json_schema;
  base::DictValue expected =
      base::DictValue()
          .Set("type", "object")
          .Set("properties",
               base::DictValue().Set("query",
                                     base::DictValue()
                                         .Set("type", "string")
                                         .Set("description", "Search query.")))
          .Set("required", base::ListValue().Append("query"))
          .Set("additionalProperties", false);
  EXPECT_EQ(schema, expected);
}

TEST(ToolSchemaBuilderTest, AddsFormattedStringProperty) {
  base::DictValue schema = ToolSchemaBuilder()
                               .AddStringProperty("url", "Destination URL.",
                                                  ToolSchemaBuilder::kFormatUri)
                               .Build()
                               .parameters_json_schema;
  base::DictValue expected =
      base::DictValue()
          .Set("type", "object")
          .Set("properties",
               base::DictValue().Set("url",
                                     base::DictValue()
                                         .Set("type", "string")
                                         .Set("description", "Destination URL.")
                                         .Set("format", "uri")))
          .Set("required", base::ListValue().Append("url"))
          .Set("additionalProperties", false);
  EXPECT_EQ(schema, expected);
}

TEST(ToolSchemaBuilderTest, AddsStringEnumProperty) {
  constexpr std::string_view kDirections[] = {"up", "down", "left", "right"};
  base::DictValue schema =
      ToolSchemaBuilder()
          .AddStringEnumProperty("direction", "Scroll direction.", kDirections)
          .Build()
          .parameters_json_schema;
  base::DictValue expected =
      base::DictValue()
          .Set("type", "object")
          .Set("properties",
               base::DictValue().Set(
                   "direction", base::DictValue()
                                    .Set("type", "string")
                                    .Set("description", "Scroll direction.")
                                    .Set("enum", base::ListValue()
                                                     .Append("up")
                                                     .Append("down")
                                                     .Append("left")
                                                     .Append("right"))))
          .Set("required", base::ListValue().Append("direction"))
          .Set("additionalProperties", false);
  EXPECT_EQ(schema, expected);
}

TEST(ToolSchemaBuilderTest, AddsOptionalStringEnumProperty) {
  constexpr std::string_view kTargets[] = {"current_tab", "new_tab"};
  base::DictValue schema =
      ToolSchemaBuilder()
          .AddOptionalStringEnumProperty("target_tab", "Optional target tab.",
                                         kTargets)
          .Build()
          .parameters_json_schema;
  base::DictValue expected =
      base::DictValue()
          .Set("type", "object")
          .Set("properties",
               base::DictValue().Set(
                   "target_tab", base::DictValue()
                                     .Set("type", "string")
                                     .Set("description", "Optional target tab.")
                                     .Set("enum", base::ListValue()
                                                      .Append("current_tab")
                                                      .Append("new_tab"))))
          .Set("additionalProperties", false);
  EXPECT_EQ(schema, expected);
}

TEST(ToolSchemaBuilderTest, AddsRequiredAndOptionalPropertiesTogether) {
  constexpr std::string_view kTargets[] = {"current_tab", "new_tab"};
  base::DictValue schema =
      ToolSchemaBuilder()
          .AddStringProperty("query", "Search query.")
          .AddOptionalStringEnumProperty("target_tab", "Optional target tab.",
                                         kTargets)
          .Build()
          .parameters_json_schema;
  base::DictValue expected =
      base::DictValue()
          .Set("type", "object")
          .Set("properties",
               base::DictValue()
                   .Set("query", base::DictValue()
                                     .Set("type", "string")
                                     .Set("description", "Search query."))
                   .Set("target_tab",
                        base::DictValue()
                            .Set("type", "string")
                            .Set("description", "Optional target tab.")
                            .Set("enum", base::ListValue()
                                             .Append("current_tab")
                                             .Append("new_tab"))))
          .Set("required", base::ListValue().Append("query"))
          .Set("additionalProperties", false);
  EXPECT_EQ(schema, expected);
}

TEST(ToolSchemaBuilderTest, AddsIntegerProperty) {
  ToolSchemaBuilder::Result result =
      ToolSchemaBuilder().AddIntegerProperty("seek_ms", "Seek offset.").Build();
  base::DictValue expected =
      base::DictValue()
          .Set("type", "object")
          .Set("properties",
               base::DictValue().Set("seek_ms",
                                     base::DictValue()
                                         .Set("type", "integer")
                                         .Set("description", "Seek offset.")))
          .Set("required", base::ListValue().Append("seek_ms"))
          .Set("additionalProperties", false);
  EXPECT_EQ(result.parameters_json_schema, expected);
  EXPECT_TRUE(result.resolved_arguments.empty());
}

TEST(ToolSchemaBuilderTest, AddsDomNodeIdProperty) {
  ToolSchemaBuilder::Result result =
      ToolSchemaBuilder()
          .AddDomNodeIdProperty("dom_node_id", "Target node.")
          .Build();
  base::DictValue expected =
      base::DictValue()
          .Set("type", "object")
          .Set("properties",
               base::DictValue().Set("dom_node_id",
                                     base::DictValue()
                                         .Set("type", "integer")
                                         .Set("description", "Target node.")))
          .Set("required", base::ListValue().Append("dom_node_id"))
          .Set("additionalProperties", false);
  EXPECT_EQ(result.parameters_json_schema, expected);
  EXPECT_THAT(result.resolved_arguments,
              testing::UnorderedElementsAre(
                  testing::Pair("dom_node_id", ArgumentResolution::kDomNode)));
}

TEST(ToolSchemaBuilderTest, AddsNumberProperty) {
  base::DictValue schema = ToolSchemaBuilder()
                               .AddNumberProperty("distance", "Scroll pixels.")
                               .Build()
                               .parameters_json_schema;
  base::DictValue expected =
      base::DictValue()
          .Set("type", "object")
          .Set("properties",
               base::DictValue().Set("distance",
                                     base::DictValue()
                                         .Set("type", "number")
                                         .Set("description", "Scroll pixels.")))
          .Set("required", base::ListValue().Append("distance"))
          .Set("additionalProperties", false);
  EXPECT_EQ(schema, expected);
}

TEST(ToolSchemaBuilderTest, AddsBooleanProperty) {
  base::DictValue schema =
      ToolSchemaBuilder()
          .AddBooleanProperty("submit", "Whether to submit.")
          .Build()
          .parameters_json_schema;
  base::DictValue expected =
      base::DictValue()
          .Set("type", "object")
          .Set("properties",
               base::DictValue().Set(
                   "submit", base::DictValue()
                                 .Set("type", "boolean")
                                 .Set("description", "Whether to submit.")))
          .Set("required", base::ListValue().Append("submit"))
          .Set("additionalProperties", false);
  EXPECT_EQ(schema, expected);
}

TEST(ToolSchemaBuilderTest, AddsIntegerArrayProperty) {
  base::DictValue schema =
      ToolSchemaBuilder()
          .AddArrayProperty("ids", "The IDs.",
                            ToolSchemaBuilder::ArrayItemType::kInteger)
          .Build()
          .parameters_json_schema;
  base::DictValue expected =
      base::DictValue()
          .Set("type", "object")
          .Set("properties",
               base::DictValue().Set(
                   "ids",
                   base::DictValue()
                       .Set("type", "array")
                       .Set("description", "The IDs.")
                       .Set("items", base::DictValue().Set("type", "integer"))))
          .Set("required", base::ListValue().Append("ids"))
          .Set("additionalProperties", false);
  EXPECT_EQ(schema, expected);
}

TEST(ToolSchemaBuilderTest, AddsStringArrayProperty) {
  base::DictValue schema =
      ToolSchemaBuilder()
          .AddArrayProperty("urls", "The URLs.",
                            ToolSchemaBuilder::ArrayItemType::kString)
          .Build()
          .parameters_json_schema;
  base::DictValue expected =
      base::DictValue()
          .Set("type", "object")
          .Set("properties",
               base::DictValue().Set(
                   "urls",
                   base::DictValue()
                       .Set("type", "array")
                       .Set("description", "The URLs.")
                       .Set("items", base::DictValue().Set("type", "string"))))
          .Set("required", base::ListValue().Append("urls"))
          .Set("additionalProperties", false);
  EXPECT_EQ(schema, expected);
}

}  // namespace
}  // namespace actor
