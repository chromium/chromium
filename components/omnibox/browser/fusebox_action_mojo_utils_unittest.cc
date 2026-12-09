// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/omnibox/browser/fusebox_action_mojo_utils.h"

#include <sstream>
#include <string>

#include "components/omnibox/browser/fusebox_action_mojo_test_utils.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/omnibox_proto/suggest_template_info.pb.h"

namespace fusebox_action {
namespace {

TEST(FuseboxActionMojoUtilsTest, ConvertsAllProtoFieldsToMojo) {
  omnibox::SuggestTemplateInfo::FuseboxAction proto;
  proto.set_preselected_tool(omnibox::TOOL_MODE_CANVAS);
  proto.set_preferred_inventory(
      omnibox::SuggestInventory::SUGGEST_INVENTORY_DEFAULT);
  proto.set_preselected_model(omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);
  proto.set_preselected_input_source(
      omnibox::InputSource::INPUT_SOURCE_GALLERY);
  proto.set_query_action_override(
      omnibox::SuggestTemplateInfo_FuseboxAction::QUERY_ACTION_PASTE);
  proto.set_searchbox_override(omnibox::SuggestTemplateInfo_FuseboxAction::
                                   SEARCHBOX_OVERRIDE_COMPOSEBOX);
  proto.set_searchbox_tutorial(
      omnibox::SearchboxTutorial::SEARCHBOX_TUTORIAL_GLOW_PLUS_BUTTON);

  mojom::FuseboxActionPtr mojo_action = SyncFuseboxActionProtoToMojo(proto);
  ASSERT_TRUE(mojo_action);

  EXPECT_EQ(mojo_action->preselected_tool, omnibox::TOOL_MODE_CANVAS);
  EXPECT_EQ(mojo_action->preferred_inventory,
            omnibox::SuggestInventory::SUGGEST_INVENTORY_DEFAULT);
  EXPECT_EQ(mojo_action->preselected_model,
            omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);
  EXPECT_EQ(mojo_action->preselected_input_source,
            mojom::InputSource::kInputSourceGallery);
  EXPECT_EQ(mojo_action->query_action_override,
            mojom::QueryActionOverride::kPaste);
  EXPECT_EQ(mojo_action->searchbox_override,
            mojom::SearchboxOverride::kComposebox);
  EXPECT_EQ(mojo_action->searchbox_tutorial,
            mojom::SearchboxTutorial::kGlowPlusButton);
}

TEST(FuseboxActionMojoUtilsTest, MissingProtoFieldsStayNull) {
  omnibox::SuggestTemplateInfo::FuseboxAction proto;

  mojom::FuseboxActionPtr mojo_action = SyncFuseboxActionProtoToMojo(proto);
  ASSERT_TRUE(mojo_action);
  EXPECT_FALSE(mojo_action->preselected_tool);
  EXPECT_FALSE(mojo_action->preferred_inventory);
  EXPECT_FALSE(mojo_action->preselected_model);
  EXPECT_FALSE(mojo_action->preselected_input_source);
  EXPECT_FALSE(mojo_action->searchbox_override);
  EXPECT_FALSE(mojo_action->searchbox_tutorial);
}

TEST(FuseboxActionMojoUtilsTest, MissingQueryActionOverrideIsPaste) {
  omnibox::SuggestTemplateInfo::FuseboxAction proto;

  mojom::FuseboxActionPtr mojo_action = SyncFuseboxActionProtoToMojo(proto);
  ASSERT_TRUE(mojo_action);
  EXPECT_EQ(mojo_action->query_action_override,
            mojom::QueryActionOverride::kPaste);
}

TEST(FuseboxActionMojoUtilsTest, UnknownQueryActionOverrideIsPaste) {
  // Field 5 (query_action_override) with an out-of-range varint value. proto2
  // keeps unknown enum values out of the typed field.
  omnibox::SuggestTemplateInfo::FuseboxAction proto;
  ASSERT_TRUE(proto.ParseFromString(std::string("\x28\x63", 2)));
  EXPECT_FALSE(proto.has_query_action_override());

  mojom::FuseboxActionPtr mojo_action = SyncFuseboxActionProtoToMojo(proto);
  ASSERT_TRUE(mojo_action);
  EXPECT_EQ(mojo_action->query_action_override,
            mojom::QueryActionOverride::kPaste);
}

TEST(FuseboxActionMojoUtilsTest, MapsInputSourceValuesToMojo) {
  struct {
    omnibox::InputSource proto_value;
    mojom::InputSource mojo_value;
  } kCases[] = {
      {omnibox::INPUT_SOURCE_UNSPECIFIED,
       mojom::InputSource::kInputSourceUnspecified},
      {omnibox::INPUT_SOURCE_GALLERY, mojom::InputSource::kInputSourceGallery},
      {omnibox::INPUT_SOURCE_CAMERA, mojom::InputSource::kInputSourceCamera},
      {omnibox::INPUT_SOURCE_FILE_PICKER,
       mojom::InputSource::kInputSourceFilePicker},
      {omnibox::INPUT_SOURCE_DRIVE, mojom::InputSource::kInputSourceDrive},
      {omnibox::INPUT_SOURCE_TAB_PICKER,
       mojom::InputSource::kInputSourceTabPicker},
      {omnibox::INPUT_SOURCE_VOICE, mojom::InputSource::kInputSourceVoice},
  };
  for (const auto& test_case : kCases) {
    omnibox::SuggestTemplateInfo::FuseboxAction proto;
    proto.set_preselected_input_source(test_case.proto_value);

    mojom::FuseboxActionPtr mojo_action = SyncFuseboxActionProtoToMojo(proto);
    ASSERT_TRUE(mojo_action);
    EXPECT_EQ(mojo_action->preselected_input_source, test_case.mojo_value);
  }
}

TEST(FuseboxActionMojoUtilsTest, MapsSuggestInventoryValuesToMojo) {
  struct {
    omnibox::SuggestInventory proto_value;
    omnibox::SuggestInventory mojo_value;
  } kCases[] = {
      {omnibox::SUGGEST_INVENTORY_DEFAULT, omnibox::SUGGEST_INVENTORY_DEFAULT},
      {omnibox::SUGGEST_INVENTORY_TRAVEL, omnibox::SUGGEST_INVENTORY_TRAVEL},
      {omnibox::SUGGEST_INVENTORY_AIM_IO_HP_TAKEOVER,
       omnibox::SUGGEST_INVENTORY_AIM_IO_HP_TAKEOVER},
      {omnibox::SUGGEST_INVENTORY_IMG_GEN_IO_HP_TAKEOVER,
       omnibox::SUGGEST_INVENTORY_IMG_GEN_IO_HP_TAKEOVER},
      {omnibox::SUGGEST_INVENTORY_AIM_CONVERSATION_STARTERS,
       omnibox::SUGGEST_INVENTORY_AIM_CONVERSATION_STARTERS},
      {omnibox::SUGGEST_INVENTORY_AI_HP_CREATE_CHIP,
       omnibox::SUGGEST_INVENTORY_AI_HP_CREATE_CHIP},
      {omnibox::SUGGEST_INVENTORY_AI_HP_GET_IT_DONE_CHIP,
       omnibox::SUGGEST_INVENTORY_AI_HP_GET_IT_DONE_CHIP},
      {omnibox::SUGGEST_INVENTORY_AI_HP_SIMPLIFY_CHIP,
       omnibox::SUGGEST_INVENTORY_AI_HP_SIMPLIFY_CHIP},
      {omnibox::SUGGEST_INVENTORY_AI_HP_IFL,
       omnibox::SUGGEST_INVENTORY_AI_HP_IFL},
      {omnibox::SUGGEST_INVENTORY_AI_HP_RESERVATIONS,
       omnibox::SUGGEST_INVENTORY_AI_HP_RESERVATIONS},
      {omnibox::SUGGEST_INVENTORY_BRAINSTORM,
       omnibox::SUGGEST_INVENTORY_BRAINSTORM},
      {omnibox::SUGGEST_INVENTORY_HELP_ME_LEARN,
       omnibox::SUGGEST_INVENTORY_HELP_ME_LEARN},
      {omnibox::SUGGEST_INVENTORY_WRITE_OR_EDIT,
       omnibox::SUGGEST_INVENTORY_WRITE_OR_EDIT},
      {omnibox::SUGGEST_INVENTORY_ADD_FILE,
       omnibox::SUGGEST_INVENTORY_ADD_FILE},
      {omnibox::SUGGEST_INVENTORY_ADD_TAB, omnibox::SUGGEST_INVENTORY_ADD_TAB},
      {omnibox::SUGGEST_INVENTORY_AIM_IMAGES,
       omnibox::SUGGEST_INVENTORY_AIM_IMAGES},
      {omnibox::SUGGEST_INVENTORY_IMAGE_GEN_SEASONAL_PROMO,
       omnibox::SUGGEST_INVENTORY_IMAGE_GEN_SEASONAL_PROMO},
  };
  for (const auto& test_case : kCases) {
    omnibox::SuggestTemplateInfo::FuseboxAction proto;
    proto.set_preferred_inventory(test_case.proto_value);

    mojom::FuseboxActionPtr mojo_action = SyncFuseboxActionProtoToMojo(proto);
    ASSERT_TRUE(mojo_action);
    EXPECT_EQ(mojo_action->preferred_inventory, test_case.mojo_value);
  }
}

TEST(FuseboxActionMojoUtilsTest, MapsQueryActionOverrideValuesToMojo) {
  struct {
    omnibox::SuggestTemplateInfo_FuseboxAction_QueryActionOverride proto_value;
    mojom::QueryActionOverride mojo_value;
  } kCases[] = {
      {omnibox::SuggestTemplateInfo_FuseboxAction::QUERY_ACTION_DEFAULT,
       mojom::QueryActionOverride::kDefault},
      {omnibox::SuggestTemplateInfo_FuseboxAction::QUERY_ACTION_PASTE,
       mojom::QueryActionOverride::kPaste},
      {omnibox::SuggestTemplateInfo_FuseboxAction::QUERY_ACTION_HINT,
       mojom::QueryActionOverride::kHint},
  };
  for (const auto& test_case : kCases) {
    omnibox::SuggestTemplateInfo::FuseboxAction proto;
    proto.set_query_action_override(test_case.proto_value);

    mojom::FuseboxActionPtr mojo_action = SyncFuseboxActionProtoToMojo(proto);
    ASSERT_TRUE(mojo_action);
    EXPECT_EQ(mojo_action->query_action_override, test_case.mojo_value);
  }
}

TEST(FuseboxActionMojoUtilsTest, MapsSearchboxOverrideValuesToMojo) {
  struct {
    omnibox::SuggestTemplateInfo_FuseboxAction_SearchboxOverride proto_value;
    mojom::SearchboxOverride mojo_value;
  } kCases[] = {
      {omnibox::SuggestTemplateInfo_FuseboxAction::
           SEARCHBOX_OVERRIDE_UNSPECIFIED,
       mojom::SearchboxOverride::kUnspecified},
      {omnibox::SuggestTemplateInfo_FuseboxAction::SEARCHBOX_OVERRIDE_REALBOX,
       mojom::SearchboxOverride::kRealbox},
      {omnibox::SuggestTemplateInfo_FuseboxAction::
           SEARCHBOX_OVERRIDE_COMPOSEBOX,
       mojom::SearchboxOverride::kComposebox},
  };
  for (const auto& test_case : kCases) {
    omnibox::SuggestTemplateInfo::FuseboxAction proto;
    proto.set_searchbox_override(test_case.proto_value);

    mojom::FuseboxActionPtr mojo_action = SyncFuseboxActionProtoToMojo(proto);
    ASSERT_TRUE(mojo_action);
    EXPECT_EQ(mojo_action->searchbox_override, test_case.mojo_value);
  }
}

TEST(FuseboxActionMojoUtilsTest, MapsSearchboxTutorialValuesToMojo) {
  struct {
    omnibox::SearchboxTutorial proto_value;
    mojom::SearchboxTutorial mojo_value;
  } kCases[] = {
      {omnibox::SearchboxTutorial::SEARCHBOX_TUTORIAL_UNSPECIFIED,
       mojom::SearchboxTutorial::kUnspecified},
      {omnibox::SearchboxTutorial::SEARCHBOX_TUTORIAL_GLOW_PLUS_BUTTON,
       mojom::SearchboxTutorial::kGlowPlusButton},
  };
  for (const auto& test_case : kCases) {
    omnibox::SuggestTemplateInfo::FuseboxAction proto;
    proto.set_searchbox_tutorial(test_case.proto_value);

    mojom::FuseboxActionPtr mojo_action = SyncFuseboxActionProtoToMojo(proto);
    ASSERT_TRUE(mojo_action);
    EXPECT_EQ(mojo_action->searchbox_tutorial, test_case.mojo_value);
  }
}

TEST(FuseboxActionMojoUtilsTest, DebugPrintFuseboxAction) {
  auto action = mojom::FuseboxAction::New();
  action->preselected_tool = omnibox::TOOL_MODE_CANVAS;
  action->preferred_inventory =
      omnibox::SuggestInventory::SUGGEST_INVENTORY_DEFAULT;
  action->searchbox_override = mojom::SearchboxOverride::kComposebox;

  std::ostringstream os;
  mojom::PrintTo(*action, &os);
  EXPECT_EQ(os.str(),
            "FuseboxAction{\n"
            "  preselected_tool: 2,\n"
            "  preferred_inventory: 0,\n"
            "  preselected_model: null,\n"
            "  query_action_override: 1,\n"
            "  preselected_input_source: null,\n"
            "  searchbox_override: 2,\n"
            "  searchbox_tutorial: null,\n"
            "}");
}

}  // namespace
}  // namespace fusebox_action
