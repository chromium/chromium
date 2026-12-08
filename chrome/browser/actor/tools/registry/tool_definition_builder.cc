// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/tools/registry/tool_definition_builder.h"

#include <string_view>
#include <utility>

#include "base/check.h"
#include "components/actor/core/tool_declaration.h"

namespace actor {

ToolDefinitionBuilder::ToolDefinitionBuilder(ToolId id,
                                             std::string_view name,
                                             std::string_view description)
    : id_(id), name_(name), description_(description) {
  CHECK(!name_.empty());
  CHECK(!description_.empty());
}

ToolDefinitionBuilder::~ToolDefinitionBuilder() = default;

ToolDefinitionBuilder& ToolDefinitionBuilder::SetToolParameterSchema(
    ToolSchemaBuilder& schema_builder) {
  schema_result_ = schema_builder.Build();
  return *this;
}

ToolDefinitionBuilder& ToolDefinitionBuilder::SetToolParameterSchema(
    base::DictValue schema) {
  schema_result_.emplace();
  schema_result_->parameters_json_schema = std::move(schema);
  return *this;
}

ToolDefinition ToolDefinitionBuilder::Build() {
  ToolSchemaBuilder::Result result = schema_result_.has_value()
                                         ? std::move(*schema_result_)
                                         : ToolSchemaBuilder().Build();
  return ToolDefinition(
      id_, ToolDeclaration(std::move(name_), std::move(description_),
                           std::move(result.parameters_json_schema),
                           std::move(result.resolved_arguments)));
}

}  // namespace actor
