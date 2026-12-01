// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ACTOR_TOOLS_REGISTRY_TOOL_SCHEMA_BUILDER_H_
#define CHROME_BROWSER_ACTOR_TOOLS_REGISTRY_TOOL_SCHEMA_BUILDER_H_

#include <optional>
#include <string>
#include <string_view>

#include "base/containers/flat_map.h"
#include "base/containers/span.h"
#include "base/values.h"
#include "chrome/browser/actor/tools/registry/tool_definition.h"

namespace actor {

// Helper for building a tool's JSON Schema parameter object dictionary and
// per-parameter `ArgumentResolution` map.
//
// ToolSchemaBuilder intentionally does not support optional parameters: every
// added property is marked "required". Actor tool definitions require
// unconditional parameters, so an action with multiple modes should be split
// into separate 1:1 ToolRequest subclasses rather than exposing optional
// parameters.
class ToolSchemaBuilder {
 public:
  // Output of `Build()`: the top-level JSON Schema object dictionary and any
  // server-side argument resolutions declared alongside properties.
  struct Result {
    Result();
    ~Result();
    Result(const Result&) = delete;
    Result& operator=(const Result&) = delete;
    Result(Result&&);
    Result& operator=(Result&&);

    friend bool operator==(const Result&, const Result&) = default;

    base::DictValue parameters_json_schema;
    base::flat_map<std::string, ArgumentResolution> resolved_arguments;
  };

  // JSON Schema string format annotation for URI values.
  static constexpr std::string_view kFormatUri = "uri";

  // JSON Schema type of the items in an array property.
  enum class ArrayItemType {
    kString,
    kInteger,
    kNumber,
    kBoolean,
  };

  ToolSchemaBuilder();
  ~ToolSchemaBuilder();
  ToolSchemaBuilder(const ToolSchemaBuilder&) = delete;
  ToolSchemaBuilder& operator=(const ToolSchemaBuilder&) = delete;

  // Adds a required string property to the schema, optionally annotated with
  // `format` (e.g. `kFormatUri`).
  ToolSchemaBuilder& AddStringProperty(
      std::string_view name,
      std::string_view description,
      std::optional<std::string_view> format = std::nullopt);

  // Adds a required string property constrained to `enum_values` to the schema.
  // `enum_values` must be non-empty.
  ToolSchemaBuilder& AddStringEnumProperty(
      std::string_view name,
      std::string_view description,
      base::span<const std::string_view> enum_values);

  // Adds a required integer property to the schema.
  ToolSchemaBuilder& AddIntegerProperty(std::string_view name,
                                        std::string_view description);

  // Adds a required integer node ID property to the schema and marks it with
  // `ArgumentResolution::kDomNode` for server-side resolution.
  ToolSchemaBuilder& AddDomNodeIdProperty(std::string_view name,
                                          std::string_view description);

  // Adds a required number property to the schema.
  ToolSchemaBuilder& AddNumberProperty(std::string_view name,
                                       std::string_view description);

  // Adds a required boolean property to the schema.
  ToolSchemaBuilder& AddBooleanProperty(std::string_view name,
                                        std::string_view description);

  // Adds a required array property whose items are of type `item_type` to the
  // schema.
  ToolSchemaBuilder& AddArrayProperty(std::string_view name,
                                      std::string_view description,
                                      ArrayItemType item_type);

  // Consumes the accumulated properties and argument resolutions and returns
  // them in a `Result`. Call at most once: `Build()` moves out the builder's
  // state, so the builder must not be reused afterwards.
  [[nodiscard]] Result Build();

 private:
  // Inserts `prop_schema` under `name` in `properties_`, records `name` in
  // `required_`, and records `resolution` in `resolved_arguments_` if set.
  void AddPropertyImpl(
      std::string_view name,
      base::DictValue prop_schema,
      std::optional<ArgumentResolution> resolution = std::nullopt);

  // Map from parameter name to its individual JSON Schema property definition.
  base::DictValue properties_;

  // Ordered list of required parameter names for the top-level object schema.
  base::ListValue required_;

  // Map from parameter name to the server-side resolution declared for it.
  base::flat_map<std::string, ArgumentResolution> resolved_arguments_;
};

}  // namespace actor

#endif  // CHROME_BROWSER_ACTOR_TOOLS_REGISTRY_TOOL_SCHEMA_BUILDER_H_
