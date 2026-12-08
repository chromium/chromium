// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/actor/core/tool_declaration.h"

#include <string>
#include <type_traits>

#include "base/values.h"
#include "components/optimization_guide/proto/features/wire/tool_declaration.pb.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace actor {
namespace {

static_assert(
    !std::is_constructible_v<ToolDeclaration, std::string, std::string>);

TEST(ToolDeclarationTest, ClonePreservesFields) {
  base::DictValue schema =
      base::DictValue()
          .Set("type", "object")
          .Set("properties",
               base::DictValue().Set("dom_node_id",
                                     base::DictValue().Set("type", "integer")));
  ToolDeclaration decl("click", "Clicks an element.", schema.Clone(),
                       {{"dom_node_id", ArgumentResolution::kDomNode}});

  ToolDeclaration clone = decl.Clone();
  EXPECT_EQ(clone.name, "click");
  EXPECT_EQ(clone.description, "Clicks an element.");
  EXPECT_EQ(clone.parameters_json_schema, schema);
  EXPECT_EQ(clone.resolved_arguments, decl.resolved_arguments);
}

TEST(ToolDeclarationTest, ToProtoSerializesParametersJsonSchema) {
  ToolDeclaration decl(
      "open_url", "Opens a URL.",
      base::DictValue()
          .Set("type", "object")
          .Set("properties",
               base::DictValue().Set(
                   "url", base::DictValue()
                              .Set("type", "string")
                              .Set("description", "Destination URL.")))
          .Set("required", base::ListValue().Append("url"))
          .Set("additionalProperties", false),
      {});

  optimization_guide::proto::ToolDeclaration proto = decl.ToProto();
  EXPECT_EQ(proto.name(), "open_url");
  EXPECT_EQ(proto.description(), "Opens a URL.");
  EXPECT_EQ(proto.parameters_json_schema(),
            R"({"additionalProperties":false,)"
            R"("properties":{"url":{"description":"Destination URL.",)"
            R"("type":"string"}},"required":["url"],"type":"object"})");
  EXPECT_TRUE(proto.resolved_arguments().empty());
}

TEST(ToolDeclarationTest, ToProtoPopulatesResolvedArguments) {
  ToolDeclaration decl(
      "drag_and_release", "Drags one element onto another.",
      base::DictValue()
          .Set("type", "object")
          .Set("properties",
               base::DictValue()
                   .Set("from_dom_node_id",
                        base::DictValue().Set("type", "integer"))
                   .Set("to_dom_node_id",
                        base::DictValue().Set("type", "integer"))),
      {{"from_dom_node_id", ArgumentResolution::kDomNode},
       {"to_dom_node_id", ArgumentResolution::kDomNode}});

  EXPECT_THAT(decl.ToProto().resolved_arguments(),
              testing::UnorderedElementsAre(
                  testing::Pair("from_dom_node_id",
                                optimization_guide::proto::ToolDeclaration::
                                    ARGUMENT_RESOLUTION_DOM_NODE),
                  testing::Pair("to_dom_node_id",
                                optimization_guide::proto::ToolDeclaration::
                                    ARGUMENT_RESOLUTION_DOM_NODE)));
}

TEST(ToolDeclarationTest,
     ToProtoOmitsParametersJsonSchemaWithoutPropertiesDict) {
  ToolDeclaration decl("go_back", "Navigates back.",
                       base::DictValue().Set("type", "object"), {});

  optimization_guide::proto::ToolDeclaration proto = decl.ToProto();
  EXPECT_EQ(proto.name(), "go_back");
  EXPECT_EQ(proto.description(), "Navigates back.");
  EXPECT_FALSE(proto.has_parameters_json_schema());
}

TEST(ToolDeclarationTest,
     ToProtoOmitsParametersJsonSchemaForEmptyObjectSchema) {
  ToolDeclaration decl("go_back", "Navigates back.",
                       base::DictValue()
                           .Set("type", "object")
                           .Set("properties", base::DictValue())
                           .Set("additionalProperties", false),
                       {});

  EXPECT_FALSE(decl.ToProto().has_parameters_json_schema());
}

}  // namespace
}  // namespace actor
