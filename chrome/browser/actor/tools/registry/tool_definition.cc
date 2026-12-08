// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/tools/registry/tool_definition.h"

#include <utility>

namespace actor {

ToolDefinition::ToolDefinition(ToolId id, ToolDeclaration declaration)
    : id(id), declaration(std::move(declaration)) {}

ToolDefinition::~ToolDefinition() = default;

ToolDefinition::ToolDefinition(ToolDefinition&&) = default;

ToolDefinition& ToolDefinition::operator=(ToolDefinition&&) = default;

ToolDefinition ToolDefinition::Clone() const {
  return ToolDefinition(id, declaration.Clone());
}

}  // namespace actor
