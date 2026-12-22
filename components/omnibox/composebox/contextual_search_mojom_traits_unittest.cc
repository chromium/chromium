// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/omnibox/composebox/contextual_search_mojom_traits.h"

#include "components/omnibox/common/input_state.h"
#include "components/omnibox/composebox/composebox_query.mojom.h"
#include "mojo/public/cpp/test_support/test_utils.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/omnibox_proto/icon_resource_ids.pb.h"
#include "third_party/omnibox_proto/input_type.pb.h"
#include "third_party/omnibox_proto/model_config.pb.h"
#include "third_party/omnibox_proto/model_mode.pb.h"
#include "third_party/omnibox_proto/tool_config.pb.h"
#include "third_party/omnibox_proto/tool_mode.pb.h"

namespace composebox_query {

TEST(ContextualSearchMojomTraitsTest, UnknownToolAndModelKeysRoundTrip) {
  ASSERT_FALSE(omnibox::ToolMode_IsValid(999));
  ASSERT_FALSE(omnibox::ModelMode_IsValid(999));

  omnibox::ToolConfig tool_input;
  tool_input.set_tool_key(999);
  tool_input.set_menu_label("Unknown Tool");

  omnibox::ToolConfig tool_output;
  ASSERT_TRUE(mojo::test::SerializeAndDeserialize<mojom::ToolConfig>(
      tool_input, tool_output));
  EXPECT_EQ(tool_output.tool_key(), 999);
  EXPECT_EQ(tool_output.tool(), omnibox::ToolMode::TOOL_MODE_UNSPECIFIED);
  EXPECT_EQ(tool_output.menu_label(), "Unknown Tool");

  omnibox::ModelConfig model_input;
  model_input.set_model_key(999);
  model_input.set_menu_label("Unknown Model");

  omnibox::ModelConfig model_output;
  ASSERT_TRUE(mojo::test::SerializeAndDeserialize<mojom::ModelConfig>(
      model_input, model_output));
  EXPECT_EQ(model_output.model_key(), 999);
  EXPECT_EQ(model_output.model(), omnibox::ModelMode::MODEL_MODE_UNSPECIFIED);
  EXPECT_EQ(model_output.menu_label(), "Unknown Model");

  omnibox::InputState input;
  input.allowed_tools = {omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH, 999};
  input.allowed_models = {omnibox::ModelMode::MODEL_MODE_GEMINI_PRO, 999};
  input.active_tool = 999;
  input.active_model = 999;
  input.disabled_tools = {999};
  input.disabled_models = {999};
  input.tool_configs = {tool_input};
  input.model_configs = {model_input};

  omnibox::InputState output;
  ASSERT_TRUE(
      mojo::test::SerializeAndDeserialize<mojom::InputState>(input, output));

  EXPECT_EQ(output.allowed_tools, input.allowed_tools);
  EXPECT_EQ(output.allowed_models, input.allowed_models);
  EXPECT_EQ(output.active_tool, 999);
  EXPECT_EQ(output.active_model, 999);
  EXPECT_EQ(output.disabled_tools, input.disabled_tools);
  EXPECT_EQ(output.disabled_models, input.disabled_models);
  ASSERT_EQ(output.tool_configs.size(), 1u);
  EXPECT_EQ(output.tool_configs[0].tool_key(), 999);
  ASSERT_EQ(output.model_configs.size(), 1u);
  EXPECT_EQ(output.model_configs[0].model_key(), 999);
}

TEST(ContextualSearchMojomTraitsTest, KeysOnlyToolAndModelConfigRoundTrip) {
  omnibox::ToolConfig tool_input;
  tool_input.set_tool_key(omnibox::ToolMode::TOOL_MODE_IMAGE_GEN);
  tool_input.set_menu_label("Create images");

  omnibox::ToolConfig tool_output;
  ASSERT_TRUE(mojo::test::SerializeAndDeserialize<mojom::ToolConfig>(
      tool_input, tool_output));
  EXPECT_EQ(tool_output.tool_key(), omnibox::ToolMode::TOOL_MODE_IMAGE_GEN);
  EXPECT_EQ(tool_output.tool(), omnibox::ToolMode::TOOL_MODE_UNSPECIFIED);
  EXPECT_EQ(tool_output.menu_label(), "Create images");

  omnibox::ModelConfig model_input;
  model_input.set_model_key(omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);
  model_input.set_menu_label("Thinking");

  omnibox::ModelConfig model_output;
  ASSERT_TRUE(mojo::test::SerializeAndDeserialize<mojom::ModelConfig>(
      model_input, model_output));
  EXPECT_EQ(model_output.model_key(),
            omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);
  EXPECT_EQ(model_output.model(), omnibox::ModelMode::MODEL_MODE_UNSPECIFIED);
  EXPECT_EQ(model_output.menu_label(), "Thinking");
}

TEST(ContextualSearchMojomTraitsTest,
     ToolAndModelConfigsRejectNonPositiveKeys) {
  for (int32_t key : {0, -1}) {
    omnibox::ToolConfig tool_input;
    tool_input.set_tool_key(key);
    omnibox::ToolConfig tool_output;
    EXPECT_FALSE(mojo::test::SerializeAndDeserialize<mojom::ToolConfig>(
        tool_input, tool_output))
        << key;

    omnibox::ModelConfig model_input;
    model_input.set_model_key(key);
    omnibox::ModelConfig model_output;
    EXPECT_FALSE(mojo::test::SerializeAndDeserialize<mojom::ModelConfig>(
        model_input, model_output))
        << key;
  }
}

TEST(ContextualSearchMojomTraitsTest, InputStateRejectsNegativeKeys) {
  auto round_trips = [](auto mutate) {
    omnibox::InputState input;
    mutate(input);
    omnibox::InputState output;
    return mojo::test::SerializeAndDeserialize<mojom::InputState>(input,
                                                                  output);
  };
  EXPECT_FALSE(
      round_trips([](omnibox::InputState& state) { state.active_tool = -1; }));
  EXPECT_FALSE(
      round_trips([](omnibox::InputState& state) { state.active_model = -1; }));
  EXPECT_FALSE(round_trips(
      [](omnibox::InputState& state) { state.allowed_tools = {-1}; }));
  EXPECT_FALSE(round_trips(
      [](omnibox::InputState& state) { state.allowed_models = {-1}; }));
  EXPECT_FALSE(round_trips(
      [](omnibox::InputState& state) { state.disabled_tools = {-1}; }));
  EXPECT_FALSE(round_trips(
      [](omnibox::InputState& state) { state.disabled_models = {-1}; }));
}

TEST(ContextualSearchMojomTraitsTest, InputTypeUnknownValue) {
  omnibox::InputType input = static_cast<omnibox::InputType>(999);
  ASSERT_FALSE(omnibox::InputType_IsValid(static_cast<int>(input)));

  omnibox::InputType output;
  ASSERT_TRUE(
      mojo::test::SerializeAndDeserialize<mojom::InputType>(input, output));

  EXPECT_EQ(output, omnibox::InputType::INPUT_TYPE_UNSPECIFIED);
}

TEST(ContextualSearchMojomTraitsTest, InputTypeInvalidMojomValue) {
  mojom::InputType input = static_cast<mojom::InputType>(999);
  omnibox::InputType result =
      mojo::EnumTraits<mojom::InputType, omnibox::InputType>::FromMojom(input);
  EXPECT_EQ(result, omnibox::InputType::INPUT_TYPE_UNSPECIFIED);
}

TEST(ContextualSearchMojomTraitsTest, ModelConfigWithIcon) {
  omnibox::ModelConfig input;
  input.set_model_key(omnibox::ModelMode::MODEL_MODE_GEMINI_REGULAR);
  input.set_menu_label("Test Model");
  input.mutable_icon()->set_icon_id(omnibox::IconResourceIds::ACUTE);

  omnibox::ModelConfig output;
  ASSERT_TRUE(
      mojo::test::SerializeAndDeserialize<mojom::ModelConfig>(input, output));

  EXPECT_EQ(output.model_key(), omnibox::ModelMode::MODEL_MODE_GEMINI_REGULAR);
  EXPECT_EQ(output.menu_label(), "Test Model");
  EXPECT_TRUE(output.has_icon());
  EXPECT_EQ(output.icon().icon_id(), omnibox::IconResourceIds::ACUTE);
}

TEST(ContextualSearchMojomTraitsTest, ModelConfigWithInvalidIcon) {
  omnibox::ModelConfig input;
  input.set_model_key(omnibox::ModelMode::MODEL_MODE_GEMINI_REGULAR);
  input.set_menu_label("Test Model");
  input.mutable_icon()->set_icon_id(static_cast<omnibox::IconResourceIds>(999));

  omnibox::ModelConfig output;
  ASSERT_TRUE(
      mojo::test::SerializeAndDeserialize<mojom::ModelConfig>(input, output));

  EXPECT_EQ(output.model_key(), omnibox::ModelMode::MODEL_MODE_GEMINI_REGULAR);
  EXPECT_EQ(output.menu_label(), "Test Model");
  EXPECT_FALSE(output.has_icon());
}

TEST(ContextualSearchMojomTraitsTest, ToolConfigWithIcon) {
  omnibox::ToolConfig input;
  input.set_tool_key(omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH);
  input.set_menu_label("Test Tool");
  input.mutable_icon()->set_icon_id(omnibox::IconResourceIds::TRAVEL_EXPLORE);

  omnibox::ToolConfig output;
  ASSERT_TRUE(
      mojo::test::SerializeAndDeserialize<mojom::ToolConfig>(input, output));

  EXPECT_EQ(output.tool_key(), omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH);
  EXPECT_EQ(output.menu_label(), "Test Tool");
  EXPECT_TRUE(output.has_icon());
  EXPECT_EQ(output.icon().icon_id(), omnibox::IconResourceIds::TRAVEL_EXPLORE);
}

TEST(ContextualSearchMojomTraitsTest, ToolConfigWithInvalidIcon) {
  omnibox::ToolConfig input;
  input.set_tool_key(omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH);
  input.set_menu_label("Test Tool");
  input.mutable_icon()->set_icon_id(static_cast<omnibox::IconResourceIds>(999));

  omnibox::ToolConfig output;
  ASSERT_TRUE(
      mojo::test::SerializeAndDeserialize<mojom::ToolConfig>(input, output));

  EXPECT_EQ(output.tool_key(), omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH);
  EXPECT_EQ(output.menu_label(), "Test Tool");
  EXPECT_FALSE(output.has_icon());
}

TEST(ContextualSearchMojomTraitsTest, ToolConfigWithChipA11yLabel) {
  omnibox::ToolConfig input;
  input.set_tool_key(omnibox::ToolMode::TOOL_MODE_CANVAS);
  input.set_chip_label("Canvas");
  input.set_chip_a11y_label("Canvas (active), click to remove");

  omnibox::ToolConfig output;
  ASSERT_TRUE(
      mojo::test::SerializeAndDeserialize<mojom::ToolConfig>(input, output));

  EXPECT_EQ(output.chip_label(), "Canvas");
  EXPECT_EQ(output.chip_a11y_label(), "Canvas (active), click to remove");
}

TEST(ContextualSearchMojomTraitsTest, ContextUploadStatusUnknownValue) {
  contextual_search::ContextUploadStatus input =
      static_cast<contextual_search::ContextUploadStatus>(999);
  contextual_search::ContextUploadStatus output;
  ASSERT_TRUE(mojo::test::SerializeAndDeserialize<mojom::ContextUploadStatus>(
      input, output));

  EXPECT_EQ(output, contextual_search::ContextUploadStatus::kNotUploaded);
}

TEST(ContextualSearchMojomTraitsTest, ContextUploadErrorTypeUnknownValue) {
  contextual_search::ContextUploadErrorType input =
      static_cast<contextual_search::ContextUploadErrorType>(999);
  contextual_search::ContextUploadErrorType output;
  ASSERT_TRUE(
      mojo::test::SerializeAndDeserialize<mojom::ContextUploadErrorType>(
          input, output));

  EXPECT_EQ(output, contextual_search::ContextUploadErrorType::kUnknown);
}

TEST(ContextualSearchMojomTraitsTest, InputStateWillFulfillInAim) {
  omnibox::InputState input;
  EXPECT_TRUE(input.will_fulfill_in_aim);
  input.will_fulfill_in_aim = false;

  omnibox::InputState output;
  ASSERT_TRUE(
      mojo::test::SerializeAndDeserialize<mojom::InputState>(input, output));

  EXPECT_FALSE(output.will_fulfill_in_aim);
}

}  // namespace composebox_query
