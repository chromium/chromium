// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/tools/registry/tool_schema_builder.h"

#include <ostream>
#include <string_view>
#include <utility>

#include "base/check.h"
#include "base/containers/span.h"

namespace actor {

namespace {

constexpr std::string_view kKeyType = "type";
constexpr std::string_view kKeyProperties = "properties";
constexpr std::string_view kKeyRequired = "required";
constexpr std::string_view kKeyDescription = "description";
constexpr std::string_view kKeyFormat = "format";
constexpr std::string_view kKeyEnum = "enum";
constexpr std::string_view kKeyItems = "items";
constexpr std::string_view kKeyAdditionalProperties = "additionalProperties";

constexpr std::string_view kTypeObject = "object";
constexpr std::string_view kTypeString = "string";
constexpr std::string_view kTypeInteger = "integer";
constexpr std::string_view kTypeNumber = "number";
constexpr std::string_view kTypeBoolean = "boolean";
constexpr std::string_view kTypeArray = "array";

base::DictValue CreateProperty(std::string_view type,
                               std::string_view description) {
  base::DictValue prop;
  prop.Set(kKeyType, type);
  prop.Set(kKeyDescription, description);
  return prop;
}

std::string_view ArrayItemTypeToString(
    ToolSchemaBuilder::ArrayItemType item_type) {
  switch (item_type) {
    case ToolSchemaBuilder::ArrayItemType::kString:
      return kTypeString;
    case ToolSchemaBuilder::ArrayItemType::kInteger:
      return kTypeInteger;
    case ToolSchemaBuilder::ArrayItemType::kNumber:
      return kTypeNumber;
    case ToolSchemaBuilder::ArrayItemType::kBoolean:
      return kTypeBoolean;
  }
}

}  // namespace

ToolSchemaBuilder::Result::Result() = default;
ToolSchemaBuilder::Result::~Result() = default;
ToolSchemaBuilder::Result::Result(Result&&) = default;
ToolSchemaBuilder::Result& ToolSchemaBuilder::Result::operator=(Result&&) =
    default;

ToolSchemaBuilder::ToolSchemaBuilder() = default;
ToolSchemaBuilder::~ToolSchemaBuilder() = default;

ToolSchemaBuilder& ToolSchemaBuilder::AddStringProperty(
    std::string_view name,
    std::string_view description,
    std::optional<std::string_view> format) {
  base::DictValue prop = CreateProperty(kTypeString, description);
  if (format.has_value()) {
    prop.Set(kKeyFormat, *format);
  }
  AddPropertyImpl(name, std::move(prop));
  return *this;
}

ToolSchemaBuilder& ToolSchemaBuilder::AddStringEnumProperty(
    std::string_view name,
    std::string_view description,
    base::span<const std::string_view> enum_values) {
  AddStringEnumPropertyImpl(name, description, enum_values, /*required=*/true);
  return *this;
}

ToolSchemaBuilder& ToolSchemaBuilder::AddOptionalStringEnumProperty(
    std::string_view name,
    std::string_view description,
    base::span<const std::string_view> enum_values) {
  AddStringEnumPropertyImpl(name, description, enum_values, /*required=*/false);
  return *this;
}

ToolSchemaBuilder& ToolSchemaBuilder::AddIntegerProperty(
    std::string_view name,
    std::string_view description) {
  AddPropertyImpl(name, CreateProperty(kTypeInteger, description));
  return *this;
}

ToolSchemaBuilder& ToolSchemaBuilder::AddDomNodeIdProperty(
    std::string_view name,
    std::string_view description) {
  AddPropertyImpl(name, CreateProperty(kTypeInteger, description),
                  ArgumentResolution::kDomNode);
  return *this;
}

ToolSchemaBuilder& ToolSchemaBuilder::AddNumberProperty(
    std::string_view name,
    std::string_view description) {
  AddPropertyImpl(name, CreateProperty(kTypeNumber, description));
  return *this;
}

ToolSchemaBuilder& ToolSchemaBuilder::AddBooleanProperty(
    std::string_view name,
    std::string_view description) {
  AddPropertyImpl(name, CreateProperty(kTypeBoolean, description));
  return *this;
}

ToolSchemaBuilder& ToolSchemaBuilder::AddArrayProperty(
    std::string_view name,
    std::string_view description,
    ArrayItemType item_type) {
  base::DictValue prop = CreateProperty(kTypeArray, description);
  prop.Set(kKeyItems,
           base::DictValue().Set(kKeyType, ArrayItemTypeToString(item_type)));
  AddPropertyImpl(name, std::move(prop));
  return *this;
}

ToolSchemaBuilder::Result ToolSchemaBuilder::Build() {
  Result result;
  result.parameters_json_schema.Set(kKeyType, kTypeObject);
  result.parameters_json_schema.Set(kKeyProperties, std::move(properties_));
  if (!required_.empty()) {
    result.parameters_json_schema.Set(kKeyRequired, std::move(required_));
  }
  result.parameters_json_schema.Set(kKeyAdditionalProperties, false);
  result.resolved_arguments = std::move(resolved_arguments_);
  return result;
}

void ToolSchemaBuilder::AddStringEnumPropertyImpl(
    std::string_view name,
    std::string_view description,
    base::span<const std::string_view> enum_values,
    bool required) {
  CHECK(!enum_values.empty()) << "Empty enum_values for parameter: " << name;
  base::ListValue enum_list;
  enum_list.reserve(enum_values.size());
  for (std::string_view value : enum_values) {
    enum_list.Append(value);
  }
  base::DictValue prop = CreateProperty(kTypeString, description);
  prop.Set(kKeyEnum, std::move(enum_list));
  AddPropertyImpl(name, std::move(prop), std::nullopt, required);
}

void ToolSchemaBuilder::AddPropertyImpl(
    std::string_view name,
    base::DictValue prop_schema,
    std::optional<ArgumentResolution> resolution,
    bool required) {
  CHECK(!properties_.contains(name)) << "Duplicate parameter: " << name;
  properties_.Set(name, std::move(prop_schema));
  if (required) {
    required_.Append(name);
  }
  if (resolution.has_value()) {
    resolved_arguments_.emplace(name, *resolution);
  }
}

}  // namespace actor
