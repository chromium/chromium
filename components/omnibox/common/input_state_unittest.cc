// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/omnibox/common/input_state.h"

#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/omnibox_proto/model_config.pb.h"
#include "third_party/omnibox_proto/model_mode.pb.h"
#include "third_party/omnibox_proto/model_rule.pb.h"
#include "third_party/omnibox_proto/searchbox_config.pb.h"
#include "third_party/omnibox_proto/tool_config.pb.h"
#include "third_party/omnibox_proto/tool_mode.pb.h"

namespace omnibox {
namespace {

using ::testing::ElementsAre;

TEST(InputStateTest, FillMissingKeysCopiesDeprecatedEnums) {
  SearchboxConfig config;
  config.add_tool_configs()->set_tool(TOOL_MODE_DEEP_SEARCH);
  ModelConfig* pro_config = config.add_model_configs();
  pro_config->set_model(MODEL_MODE_GEMINI_PRO);
  pro_config->mutable_rule()->add_allowed_tools(TOOL_MODE_IMAGE_GEN);
  pro_config->mutable_rule()->add_allowed_tools(TOOL_MODE_CANVAS);
  config.add_model_configs()->set_model(MODEL_MODE_GEMINI_REGULAR);

  FillMissingKeys(config);

  EXPECT_EQ(config.tool_configs(0).tool_key(), TOOL_MODE_DEEP_SEARCH);
  EXPECT_EQ(config.model_configs(0).model_key(), MODEL_MODE_GEMINI_PRO);
  EXPECT_THAT(config.model_configs(0).rule().allowed_tool_keys(),
              ElementsAre(TOOL_MODE_IMAGE_GEN, TOOL_MODE_CANVAS));
  EXPECT_EQ(config.model_configs(1).model_key(), MODEL_MODE_GEMINI_REGULAR);
  EXPECT_FALSE(config.model_configs(1).has_rule());
}

TEST(InputStateTest, FillMissingKeysKeepsKeys) {
  SearchboxConfig config;
  config.add_tool_configs()->set_tool_key(999);
  ModelConfig* model_config = config.add_model_configs();
  model_config->set_model_key(998);
  model_config->mutable_rule()->add_allowed_tool_keys(999);

  FillMissingKeys(config);

  EXPECT_EQ(config.tool_configs(0).tool_key(), 999);
  EXPECT_EQ(config.model_configs(0).model_key(), 998);
  EXPECT_THAT(config.model_configs(0).rule().allowed_tool_keys(),
              ElementsAre(999));
}

}  // namespace
}  // namespace omnibox
