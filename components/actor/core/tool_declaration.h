// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_ACTOR_CORE_TOOL_DECLARATION_H_
#define COMPONENTS_ACTOR_CORE_TOOL_DECLARATION_H_

#include <string>

#include "base/containers/flat_map.h"
#include "base/values.h"

namespace optimization_guide::proto {
class ToolDeclaration;
}  // namespace optimization_guide::proto

namespace actor {

// How the server should resolve an argument before sending a tool call to
// the client.
enum class ArgumentResolution {
  // Converts a node ID into a `{document_id, dom_node_id}` object.
  kDomNode,
};

// In-memory metadata and parameter schema for a model-facing browser tool,
// corresponding to the shared `optimization_guide::proto::ToolDeclaration` wire
// format without exposing protobuf headers to callers.
struct ToolDeclaration {
  ToolDeclaration(
      std::string name,
      std::string description,
      base::DictValue parameters_json_schema,
      base::flat_map<std::string, ArgumentResolution> resolved_arguments);
  ~ToolDeclaration();

  ToolDeclaration(const ToolDeclaration&) = delete;
  ToolDeclaration& operator=(const ToolDeclaration&) = delete;
  ToolDeclaration(ToolDeclaration&&);
  ToolDeclaration& operator=(ToolDeclaration&&);

  // Needed to make a copy of `ToolDeclaration`, because `base::DictValue` is
  // move-only.
  ToolDeclaration Clone() const;

  // Converts this declaration to a `ToolDeclaration` wire proto. Serializes
  // `parameters_json_schema` as compact JSON when it declares at least one
  // parameter under `"properties"` (omitting it for parameterless tools) and
  // populates `resolved_arguments`.
  optimization_guide::proto::ToolDeclaration ToProto() const;

  // Model-facing name of this tool (e.g. "navigate").
  std::string name;

  // Client-side description of what this tool does and when to invoke it.
  std::string description;

  // JSON Schema object dictionary describing the tool's input parameters.
  base::DictValue parameters_json_schema;

  // Maps parameter names in `parameters_json_schema` to the resolution the
  // server must perform before sending a tool call to the client.
  base::flat_map<std::string, ArgumentResolution> resolved_arguments;
};

}  // namespace actor

#endif  // COMPONENTS_ACTOR_CORE_TOOL_DECLARATION_H_
