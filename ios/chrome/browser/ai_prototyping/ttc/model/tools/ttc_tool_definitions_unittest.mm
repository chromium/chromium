// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/ai_prototyping/ttc/model/tools/ttc_tool_definitions.h"

#import <set>
#import <string>
#import <vector>

#import "base/containers/flat_map.h"
#import "base/values.h"
#import "components/actor/core/tool_declaration.h"
#import "components/ttc/app/public/tool_types.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"

namespace {

using TtcToolDefinitionsTest = PlatformTest;

// Tests that GetDefaultToolDefinitions returns the expected set of navigation
// tools with valid JSON schemas and resolved arguments.
TEST_F(TtcToolDefinitionsTest, TestGetDefaultToolDefinitions) {
  std::vector<ttc::ToolDefinition> definitions =
      ttc::GetDefaultToolDefinitions();
  ASSERT_EQ(definitions.size(), 10u);

  const std::set<std::string> dom_node_tools = {
      ttc::kToolClickElement,
      ttc::kToolScrollPage,
      ttc::kToolSelectOption,
      ttc::kToolSetText,
  };
  const base::flat_map<std::string, actor::ArgumentResolution>
      expected_dom_node_resolution = {
          {"node_id", actor::ArgumentResolution::kDomNode},
      };

  std::set<std::string> tool_names;
  for (const ttc::ToolDefinition& def : definitions) {
    SCOPED_TRACE(testing::Message()
                 << "def.declaration.name=" << def.declaration.name);
    ASSERT_FALSE(def.declaration.name.empty());
    tool_names.insert(def.declaration.name);
    EXPECT_FALSE(def.declaration.description.empty());

    if (!def.declaration.parameters_json_schema.empty()) {
      const std::string* schema_type =
          def.declaration.parameters_json_schema.FindString("type");
      ASSERT_NE(schema_type, nullptr);
      EXPECT_EQ(*schema_type, "object");
      ASSERT_NE(def.declaration.parameters_json_schema.FindDict("properties"),
                nullptr);
    }

    if (dom_node_tools.contains(def.declaration.name)) {
      EXPECT_EQ(def.declaration.resolved_arguments,
                expected_dom_node_resolution);
    } else {
      EXPECT_TRUE(def.declaration.resolved_arguments.empty());
    }
  }

  std::set<std::string> expected_tool_names = {
      ttc::kToolClickElement, ttc::kToolCloseCurrentTab, ttc::kToolCloseSession,
      ttc::kToolCreateTab,    ttc::kToolGoBack,          ttc::kToolGoForward,
      ttc::kToolOpenUrl,      ttc::kToolScrollPage,      ttc::kToolSelectOption,
      ttc::kToolSetText,
  };
  EXPECT_EQ(tool_names, expected_tool_names);
}

}  // namespace
