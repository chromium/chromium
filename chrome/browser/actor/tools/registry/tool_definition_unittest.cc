// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/tools/registry/tool_definition.h"

#include "chrome/browser/actor/tools/registry/tool_definition_builder.h"
#include "components/actor/core/tool_declaration.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace actor {
namespace {

constexpr ToolId kUnrecognizedToolId = static_cast<ToolId>(999);

TEST(ToolDefinitionTest, StoresName) {
  ToolDefinition def = ToolDefinitionBuilder(kUnrecognizedToolId, "test_tool",
                                             "Sample tool description.")
                           .Build();
  EXPECT_EQ(def.declaration.name, "test_tool");
}

TEST(ToolDefinitionTest, ClonePreservesId) {
  ToolDefinition def = ToolDefinitionBuilder(kUnrecognizedToolId, "test_tool",
                                             "Sample tool description.")
                           .Build();
  EXPECT_EQ(def.Clone().id, kUnrecognizedToolId);
}

TEST(ToolDefinitionTest, ClonePreservesName) {
  ToolDefinition def = ToolDefinitionBuilder(kUnrecognizedToolId, "test_tool",
                                             "Sample tool description.")
                           .Build();
  EXPECT_EQ(def.Clone().declaration.name, "test_tool");
}

}  // namespace
}  // namespace actor
