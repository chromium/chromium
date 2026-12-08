// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "services/on_device_model/public/cpp/tool_validation.h"

#include <cstddef>
#include <string>
#include <string_view>

#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/types/expected.h"
#include "base/types/expected_macros.h"
#include "base/values.h"

namespace on_device_model {
namespace {

bool ContainsNul(std::string_view value) {
  return value.find('\0') != std::string_view::npos;
}

// Returns true if `value` has length in [1, `max_length`] and matches the ASCII
// regex `^[a-zA-Z_][a-zA-Z0-9_.-]*$`.
bool IsValidIdentifier(std::string_view value, size_t max_length) {
  if (value.empty() || value.size() > max_length) {
    return false;
  }
  const char first = value[0];
  if (!base::IsAsciiAlpha(first) && first != '_') {
    return false;
  }
  for (char c : value.substr(1)) {
    if (!base::IsAsciiAlpha(c) && !base::IsAsciiDigit(c) && c != '_' &&
        c != '.' && c != '-') {
      return false;
    }
  }
  return true;
}

std::string DescribeInvalidIdentifier(std::string_view label,
                                      std::string_view value,
                                      size_t max_length) {
  if (value.empty()) {
    return base::StrCat({label, " must not be empty."});
  }
  if (value.size() > max_length) {
    return base::StrCat({label, " exceeds maximum length of ",
                         base::NumberToString(max_length), " bytes."});
  }
  return base::StrCat({label, " must match ^[a-zA-Z_][a-zA-Z0-9_.-]*$."});
}

bool IsUnionKeyword(std::string_view key) {
  return key == "oneOf" || key == "one_of" || key == "anyOf" || key == "any_of";
}

// Validates a single tool's `input_schema` recursively:
// - On every JSON value: enforces max depth, total node count, per-string and
//   non-`properties` key byte length, cumulative session-wide schema string
//   byte budget, and rejects embedded NUL bytes in keys and string values.
// - On schema objects: requires `properties` to be a JSON object whose entry
//   count fits within both the per-object and cumulative session-wide limits,
//   requires `required` to be an array of valid property-name identifiers
//   capped at the per-object property limit, and caps `enum` count/string
//   length, union (`oneOf`/`one_of`/`anyOf`/`any_of`) branch count, and `type`
//   array length.
// - On `properties` maps: checks each key matches the identifier allowlist and
//   length limit.
class SchemaValidator {
 public:
  SchemaValidator(size_t existing_total_properties,
                  size_t existing_total_string_bytes)
      : existing_total_properties_(existing_total_properties),
        existing_total_string_bytes_(existing_total_string_bytes) {}

  base::expected<void, std::string> ValidateSchemaObject(
      const base::DictValue& dict,
      size_t depth) {
    RETURN_IF_ERROR(VisitNode(depth));

    for (const auto [key, value] : dict) {
      RETURN_IF_ERROR(ValidateGenericKey(key));

      if (key == "properties") {
        RETURN_IF_ERROR(ValidatePropertiesMap(value, depth + 1));
      } else if (key == "required") {
        RETURN_IF_ERROR(ValidateRequiredList(value, depth + 1));
      } else if (key == "enum") {
        if (const base::ListValue* enum_list = value.GetIfList()) {
          RETURN_IF_ERROR(ValidateEnumList(*enum_list, depth + 1));
        } else {
          RETURN_IF_ERROR(ValidateGenericValue(value, depth + 1));
        }
      } else if (IsUnionKeyword(key)) {
        if (const base::ListValue* union_list = value.GetIfList()) {
          RETURN_IF_ERROR(ValidateUnionList(key, *union_list, depth + 1));
        } else {
          RETURN_IF_ERROR(ValidateGenericValue(value, depth + 1));
        }
      } else if (key == "type") {
        if (const base::ListValue* type_list = value.GetIfList()) {
          if (type_list->size() > kMaxToolSchemaTypeArrayLength) {
            return base::unexpected(base::StrCat(
                {"Tool input schema 'type' array exceeds maximum length of ",
                 base::NumberToString(kMaxToolSchemaTypeArrayLength), "."}));
          }
          RETURN_IF_ERROR(ValidateGenericList(*type_list, depth + 1));
        } else {
          RETURN_IF_ERROR(ValidateGenericValue(value, depth + 1));
        }
      } else if (key == "items" || key == "additionalProperties") {
        if (const base::DictValue* sub_schema = value.GetIfDict()) {
          RETURN_IF_ERROR(ValidateSchemaObject(*sub_schema, depth + 1));
        } else {
          RETURN_IF_ERROR(ValidateGenericValue(value, depth + 1));
        }
      } else {
        RETURN_IF_ERROR(ValidateGenericValue(value, depth + 1));
      }
    }

    return base::ok();
  }

  size_t tool_properties() const { return tool_properties_; }
  size_t tool_string_bytes() const { return tool_string_bytes_; }

 private:
  base::expected<void, std::string> ConsumeStringBytes(size_t bytes) {
    const size_t remaining = kMaxToolSchemaTotalStringBytes -
                             existing_total_string_bytes_ - tool_string_bytes_;
    if (bytes > remaining) {
      return base::unexpected(base::StrCat(
          {"Total tool input schema string bytes across session exceed maximum "
           "of ",
           base::NumberToString(kMaxToolSchemaTotalStringBytes), " bytes."}));
    }
    tool_string_bytes_ += bytes;
    return base::ok();
  }

  base::expected<void, std::string> ValidateGenericKey(std::string_view key) {
    if (key.size() > kMaxToolSchemaStringLength) {
      return base::unexpected(base::StrCat(
          {"Tool input schema key exceeds maximum length of ",
           base::NumberToString(kMaxToolSchemaStringLength), " bytes."}));
    }
    if (ContainsNul(key)) {
      return base::unexpected(
          "Tool input schema key must not contain NUL bytes.");
    }
    return ConsumeStringBytes(key.size());
  }

  base::expected<void, std::string> VisitNode(size_t depth) {
    if (depth > kMaxToolSchemaDepth) {
      return base::unexpected(
          base::StrCat({"Tool input schema exceeds maximum nesting depth of ",
                        base::NumberToString(kMaxToolSchemaDepth), "."}));
    }
    if (total_nodes_ >= kMaxToolSchemaTotalNodes) {
      return base::unexpected(
          base::StrCat({"Tool input schema exceeds maximum node count of ",
                        base::NumberToString(kMaxToolSchemaTotalNodes), "."}));
    }
    ++total_nodes_;
    return base::ok();
  }

  base::expected<void, std::string> ValidatePropertiesMap(
      const base::Value& value,
      size_t depth) {
    RETURN_IF_ERROR(VisitNode(depth));

    const base::DictValue* props = value.GetIfDict();
    if (!props) {
      return base::unexpected(
          "Tool input schema 'properties' must be an object.");
    }
    if (props->size() > kMaxToolSchemaPropertiesPerObject) {
      return base::unexpected(
          base::StrCat({"Tool input schema object exceeds maximum of ",
                        base::NumberToString(kMaxToolSchemaPropertiesPerObject),
                        " properties."}));
    }
    const size_t remaining_budget = kMaxToolSchemaTotalProperties -
                                    existing_total_properties_ -
                                    tool_properties_;
    if (props->size() > remaining_budget) {
      return base::unexpected(base::StrCat(
          {"Total tool input schema properties across session exceed maximum "
           "of ",
           base::NumberToString(kMaxToolSchemaTotalProperties), "."}));
    }
    tool_properties_ += props->size();

    for (const auto [prop_name, prop_schema] : *props) {
      if (!IsValidIdentifier(prop_name, kMaxToolPropertyNameLength)) {
        return base::unexpected(DescribeInvalidIdentifier(
            "Tool property name", prop_name, kMaxToolPropertyNameLength));
      }
      RETURN_IF_ERROR(ConsumeStringBytes(prop_name.size()));
      if (const base::DictValue* prop_dict = prop_schema.GetIfDict()) {
        RETURN_IF_ERROR(ValidateSchemaObject(*prop_dict, depth + 1));
      } else {
        RETURN_IF_ERROR(ValidateGenericValue(prop_schema, depth + 1));
      }
    }
    return base::ok();
  }

  base::expected<void, std::string> ValidateRequiredList(
      const base::Value& value,
      size_t depth) {
    RETURN_IF_ERROR(VisitNode(depth));

    const base::ListValue* required = value.GetIfList();
    if (!required) {
      return base::unexpected("Tool input schema 'required' must be an array.");
    }
    if (required->size() > kMaxToolSchemaPropertiesPerObject) {
      return base::unexpected(base::StrCat(
          {"Tool input schema 'required' array exceeds maximum length of ",
           base::NumberToString(kMaxToolSchemaPropertiesPerObject), "."}));
    }
    for (const base::Value& entry : *required) {
      RETURN_IF_ERROR(VisitNode(depth + 1));
      const std::string* name = entry.GetIfString();
      if (!name) {
        return base::unexpected(
            "Tool input schema 'required' entries must be strings.");
      }
      if (!IsValidIdentifier(*name, kMaxToolPropertyNameLength)) {
        return base::unexpected(DescribeInvalidIdentifier(
            "Tool 'required' entry", *name, kMaxToolPropertyNameLength));
      }
      RETURN_IF_ERROR(ConsumeStringBytes(name->size()));
    }
    return base::ok();
  }

  base::expected<void, std::string> ValidateEnumList(
      const base::ListValue& enum_list,
      size_t depth) {
    RETURN_IF_ERROR(VisitNode(depth));

    if (enum_list.size() > kMaxToolSchemaEnumValues) {
      return base::unexpected(base::StrCat(
          {"Tool input schema 'enum' array exceeds maximum length of ",
           base::NumberToString(kMaxToolSchemaEnumValues), "."}));
    }
    for (const base::Value& entry : enum_list) {
      if (const std::string* str = entry.GetIfString()) {
        RETURN_IF_ERROR(VisitNode(depth + 1));
        if (str->size() > kMaxToolSchemaEnumStringLength) {
          return base::unexpected(base::StrCat(
              {"Tool input schema 'enum' string exceeds maximum length of ",
               base::NumberToString(kMaxToolSchemaEnumStringLength),
               " bytes."}));
        }
        if (ContainsNul(*str)) {
          return base::unexpected(
              "Tool input schema 'enum' string must not contain NUL bytes.");
        }
        RETURN_IF_ERROR(ConsumeStringBytes(str->size()));
      } else {
        RETURN_IF_ERROR(ValidateGenericValue(entry, depth + 1));
      }
    }
    return base::ok();
  }

  base::expected<void, std::string> ValidateUnionList(
      std::string_view keyword,
      const base::ListValue& union_list,
      size_t depth) {
    RETURN_IF_ERROR(VisitNode(depth));

    if (union_list.size() > kMaxToolSchemaUnionBranches) {
      return base::unexpected(base::StrCat(
          {"Tool input schema '", keyword, "' exceeds maximum of ",
           base::NumberToString(kMaxToolSchemaUnionBranches), " branches."}));
    }
    for (const base::Value& branch : union_list) {
      if (const base::DictValue* branch_dict = branch.GetIfDict()) {
        RETURN_IF_ERROR(ValidateSchemaObject(*branch_dict, depth + 1));
      } else {
        RETURN_IF_ERROR(ValidateGenericValue(branch, depth + 1));
      }
    }
    return base::ok();
  }

  base::expected<void, std::string> ValidateGenericValue(
      const base::Value& value,
      size_t depth) {
    if (const base::DictValue* dict = value.GetIfDict()) {
      return ValidateGenericDict(*dict, depth);
    }
    if (const base::ListValue* list = value.GetIfList()) {
      return ValidateGenericList(*list, depth);
    }
    RETURN_IF_ERROR(VisitNode(depth));
    if (const std::string* str = value.GetIfString()) {
      if (str->size() > kMaxToolSchemaStringLength) {
        return base::unexpected(base::StrCat(
            {"Tool input schema string exceeds maximum length of ",
             base::NumberToString(kMaxToolSchemaStringLength), " bytes."}));
      }
      if (ContainsNul(*str)) {
        return base::unexpected(
            "Tool input schema string must not contain NUL bytes.");
      }
      RETURN_IF_ERROR(ConsumeStringBytes(str->size()));
    }
    return base::ok();
  }

  base::expected<void, std::string> ValidateGenericDict(
      const base::DictValue& dict,
      size_t depth) {
    RETURN_IF_ERROR(VisitNode(depth));
    for (const auto [key, value] : dict) {
      RETURN_IF_ERROR(ValidateGenericKey(key));
      RETURN_IF_ERROR(ValidateGenericValue(value, depth + 1));
    }
    return base::ok();
  }

  base::expected<void, std::string> ValidateGenericList(
      const base::ListValue& list,
      size_t depth) {
    RETURN_IF_ERROR(VisitNode(depth));
    for (const base::Value& entry : list) {
      RETURN_IF_ERROR(ValidateGenericValue(entry, depth + 1));
    }
    return base::ok();
  }

  const size_t existing_total_properties_;
  const size_t existing_total_string_bytes_;
  size_t tool_properties_ = 0;
  size_t tool_string_bytes_ = 0;
  size_t total_nodes_ = 0;
};

}  // namespace

bool IsValidToolName(std::string_view name) {
  return IsValidIdentifier(name, kMaxToolNameLength);
}

ToolDeclarationValidator::ToolDeclarationValidator() = default;
ToolDeclarationValidator::ToolDeclarationValidator(
    const ToolDeclarationValidator&) = default;
ToolDeclarationValidator& ToolDeclarationValidator::operator=(
    const ToolDeclarationValidator&) = default;
ToolDeclarationValidator::ToolDeclarationValidator(ToolDeclarationValidator&&) =
    default;
ToolDeclarationValidator& ToolDeclarationValidator::operator=(
    ToolDeclarationValidator&&) = default;
ToolDeclarationValidator::~ToolDeclarationValidator() = default;

base::expected<void, std::string> ToolDeclarationValidator::Add(
    std::string_view name,
    std::string_view description,
    const base::DictValue& input_schema) {
  if (tool_count_ >= kMaxToolCount) {
    return base::unexpected(
        base::StrCat({"Tool count exceeds maximum of ",
                      base::NumberToString(kMaxToolCount), "."}));
  }
  if (!IsValidToolName(name)) {
    return base::unexpected(
        DescribeInvalidIdentifier("Tool name", name, kMaxToolNameLength));
  }
  if (seen_names_.contains(name)) {
    return base::unexpected(
        base::StrCat({"Duplicate tool name: '", name, "'."}));
  }
  if (description.size() > kMaxToolDescriptionLength) {
    return base::unexpected(base::StrCat(
        {"Tool description exceeds maximum length of ",
         base::NumberToString(kMaxToolDescriptionLength), " bytes."}));
  }
  if (ContainsNul(description)) {
    return base::unexpected("Tool description must not contain NUL bytes.");
  }

  SchemaValidator schema_validator(total_properties_,
                                   total_schema_string_bytes_);
  RETURN_IF_ERROR(
      schema_validator.ValidateSchemaObject(input_schema, /*depth=*/0));

  ++tool_count_;
  total_properties_ += schema_validator.tool_properties();
  total_schema_string_bytes_ += schema_validator.tool_string_bytes();
  seen_names_.emplace(name);
  return base::ok();
}

}  // namespace on_device_model
