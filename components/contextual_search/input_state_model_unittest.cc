// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/contextual_search/input_state_model.h"

#include <memory>
#include <string>
#include <vector>

#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/test/mock_callback.h"
#include "base/test/scoped_feature_list.h"
#include "components/contextual_search/contextual_search_session_handle.h"
#include "components/contextual_search/contextual_search_types.h"
#include "components/contextual_search/mock_contextual_search_context_controller.h"
#include "components/contextual_search/mock_contextual_search_session_handle.h"
#include "components/contextual_search/pref_names.h"
#include "components/lens/lens_overlay_mime_type.h"
#include "components/omnibox/common/composebox_features.h"
#include "components/omnibox/common/input_state.h"
#include "components/omnibox/common/omnibox_features.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/testing_pref_service.h"
#include "components/signin/public/base/signin_buildflags.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/omnibox_proto/rule_set.pb.h"
#include "third_party/omnibox_proto/searchbox_config.pb.h"
#include "url/gurl.h"

namespace contextual_search {

using ::testing::UnorderedElementsAre;

class InputStateModelTest : public testing::Test {
 public:
  InputStateModelTest() = default;
  ~InputStateModelTest() override = default;

  void SetUp() override {
    mock_controller_ =
        std::make_unique<MockContextualSearchContextController>();
    ON_CALL(session_handle_, GetController())
        .WillByDefault(testing::Return(mock_controller_.get()));
    ON_CALL(*mock_controller_, GetFileInfoList())
        .WillByDefault(testing::Return(empty_file_info_list_));
    pref_service_.registry()->RegisterIntegerPref(
        contextual_search::kSearchContentSharingSettings,
        static_cast<int>(
            contextual_search::SearchContentSharingSettingsValue::kEnabled));

    input_state_model_ = std::make_unique<InputStateModel>(
        session_handle_, config_, active_url_, /*is_off_the_record=*/false,
        /*is_signed_in=*/false,
        /*browser_identity_matches_aim_identity=*/false);
    input_state_model_->SetPrefService(&pref_service_);
  }

 protected:

  TestingPrefServiceSimple pref_service_;
  std::unique_ptr<InputStateModel> input_state_model_;
  MockContextualSearchSessionHandle session_handle_;
  std::unique_ptr<MockContextualSearchContextController> mock_controller_;
  omnibox::SearchboxConfig config_;
  GURL active_url_;
  InputState state_;
  const std::vector<raw_ptr<const contextual_search::FileInfo>>
      empty_file_info_list_;
};

TEST_F(InputStateModelTest, DoesNotRemoveDriveInputWhenSignedInAndFlagEnabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {omnibox::kComposeboxDriveContextMenuOption}, {});

  omnibox::SearchboxConfig config;
  config.add_input_type_configs()->set_input_type(
      omnibox::InputType::INPUT_TYPE_LENS_IMAGE);
  config.add_input_type_configs()->set_input_type(
      omnibox::InputType::INPUT_TYPE_LENS_FILE);
  config.add_input_type_configs()->set_input_type(
      omnibox::InputType::INPUT_TYPE_DRIVE);

  input_state_model_ = std::make_unique<InputStateModel>(
      session_handle_, config, active_url_, /*is_off_the_record=*/false,
      /*is_signed_in=*/true,
      /*browser_identity_matches_aim_identity=*/true);
  input_state_model_->SetPrefService(&pref_service_);
  const auto& state = input_state_model_->get_state_for_testing();

  EXPECT_THAT(state.allowed_input_types,
              testing::UnorderedElementsAre(
                  omnibox::INPUT_TYPE_LENS_IMAGE, omnibox::INPUT_TYPE_LENS_FILE,
                  omnibox::INPUT_TYPE_BROWSER_TAB, omnibox::INPUT_TYPE_DRIVE));
}

// Tests that Drive input is not added when not configured by the server in
// SearchboxConfig, even if signed in and flag is enabled.
TEST_F(InputStateModelTest,
       DoesNotAddDriveInputWhenNotConfiguredByServerAndSignedInAndFlagEnabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {omnibox::kComposeboxDriveContextMenuOption}, {});

  // Server config containing Lens and Browser Tab, but intentionally omitting
  // INPUT_TYPE_DRIVE (e.g. for enterprise or restricted accounts).
  omnibox::SearchboxConfig config;
  config.add_input_type_configs()->set_input_type(
      omnibox::InputType::INPUT_TYPE_LENS_IMAGE);
  config.add_input_type_configs()->set_input_type(
      omnibox::InputType::INPUT_TYPE_LENS_FILE);

  input_state_model_ = std::make_unique<InputStateModel>(
      session_handle_, config, active_url_, /*is_off_the_record=*/false,
      /*is_signed_in=*/true,
      /*browser_identity_matches_aim_identity=*/true);
  input_state_model_->SetPrefService(&pref_service_);
  const auto& state = input_state_model_->get_state_for_testing();

  EXPECT_THAT(state.allowed_input_types,
              testing::UnorderedElementsAre(omnibox::INPUT_TYPE_LENS_IMAGE,
                                            omnibox::INPUT_TYPE_LENS_FILE,
                                            omnibox::INPUT_TYPE_BROWSER_TAB));
}

TEST_F(InputStateModelTest, RemovesDriveInputWhenFlagDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {}, {omnibox::kComposeboxDriveContextMenuOption});

  omnibox::SearchboxConfig config;
  config.add_input_type_configs()->set_input_type(
      omnibox::InputType::INPUT_TYPE_LENS_IMAGE);
  config.add_input_type_configs()->set_input_type(
      omnibox::InputType::INPUT_TYPE_LENS_FILE);
  config.add_input_type_configs()->set_input_type(
      omnibox::InputType::INPUT_TYPE_DRIVE);

  input_state_model_ = std::make_unique<InputStateModel>(
      session_handle_, config, active_url_, /*is_off_the_record=*/false,
      /*is_signed_in=*/true,
      /*browser_identity_matches_aim_identity=*/true);
  const auto& state = input_state_model_->get_state_for_testing();

  EXPECT_THAT(state.allowed_input_types,
              testing::UnorderedElementsAre(omnibox::INPUT_TYPE_LENS_IMAGE,
                                            omnibox::INPUT_TYPE_LENS_FILE,
                                            omnibox::INPUT_TYPE_BROWSER_TAB));
}

TEST_F(InputStateModelTest, RemovesDriveInputWhenNotSignedIn) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {omnibox::kComposeboxDriveContextMenuOption}, {});

  omnibox::SearchboxConfig config;
  config.add_input_type_configs()->set_input_type(
      omnibox::InputType::INPUT_TYPE_LENS_IMAGE);
  config.add_input_type_configs()->set_input_type(
      omnibox::InputType::INPUT_TYPE_LENS_FILE);
  config.add_input_type_configs()->set_input_type(
      omnibox::InputType::INPUT_TYPE_DRIVE);

  input_state_model_ = std::make_unique<InputStateModel>(
      session_handle_, config, active_url_, /*is_off_the_record=*/false,
      /*is_signed_in=*/false,
      /*browser_identity_matches_aim_identity=*/false);
  const auto& state = input_state_model_->get_state_for_testing();

  EXPECT_THAT(state.allowed_input_types,
              testing::UnorderedElementsAre(omnibox::INPUT_TYPE_LENS_IMAGE,
                                            omnibox::INPUT_TYPE_LENS_FILE,
                                            omnibox::INPUT_TYPE_BROWSER_TAB));
}

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
TEST_F(InputStateModelTest,
       DoesNotRemoveDriveInputWhenNotSignedInAndPromoFlagEnabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {omnibox::kComposeboxDriveContextMenuOption,
       omnibox::kComposeboxDriveContextMenuOptionSigninPromo},
      {});

  omnibox::SearchboxConfig config;
  config.add_input_type_configs()->set_input_type(
      omnibox::InputType::INPUT_TYPE_LENS_IMAGE);
  config.add_input_type_configs()->set_input_type(
      omnibox::InputType::INPUT_TYPE_LENS_FILE);

  input_state_model_ = std::make_unique<InputStateModel>(
      session_handle_, config, active_url_, /*is_off_the_record=*/false,
      /*is_signed_in=*/false,
      /*browser_identity_matches_aim_identity=*/false);
  const auto& state = input_state_model_->get_state_for_testing();

  EXPECT_THAT(state.allowed_input_types,
              testing::UnorderedElementsAre(
                  omnibox::INPUT_TYPE_LENS_IMAGE, omnibox::INPUT_TYPE_LENS_FILE,
                  omnibox::INPUT_TYPE_BROWSER_TAB, omnibox::INPUT_TYPE_DRIVE));
}

TEST_F(InputStateModelTest,
       RemovesDriveInputWhenSignedInWithIdentityMismatchAndPromoFlagEnabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {omnibox::kComposeboxDriveContextMenuOption,
       omnibox::kComposeboxDriveContextMenuOptionSigninPromo},
      {});

  omnibox::SearchboxConfig config;
  config.add_input_type_configs()->set_input_type(
      omnibox::InputType::INPUT_TYPE_LENS_IMAGE);
  config.add_input_type_configs()->set_input_type(
      omnibox::InputType::INPUT_TYPE_LENS_FILE);
  config.add_input_type_configs()->set_input_type(
      omnibox::InputType::INPUT_TYPE_DRIVE);

  input_state_model_ = std::make_unique<InputStateModel>(
      session_handle_, config, active_url_, /*is_off_the_record=*/false,
      /*is_signed_in=*/true,
      /*browser_identity_matches_aim_identity=*/false);
  const auto& state = input_state_model_->get_state_for_testing();

  EXPECT_THAT(state.allowed_input_types,
              testing::UnorderedElementsAre(omnibox::INPUT_TYPE_LENS_IMAGE,
                                            omnibox::INPUT_TYPE_LENS_FILE,
                                            omnibox::INPUT_TYPE_BROWSER_TAB));
}

#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

TEST_F(InputStateModelTest, TestInitialization) {
  EXPECT_TRUE(input_state_model_);
  const auto& state = input_state_model_->get_state_for_testing();

  // All values should be default since we are using a default
  // `SearchboxConfig`.
  EXPECT_TRUE(state.allowed_tools.empty());
  EXPECT_TRUE(state.allowed_models.empty());
  EXPECT_TRUE(state.allowed_input_types.empty());
  EXPECT_EQ(state.active_tool, omnibox::ToolMode::TOOL_MODE_UNSPECIFIED);
  EXPECT_EQ(state.active_model, omnibox::ModelMode::MODEL_MODE_UNSPECIFIED);
  EXPECT_TRUE(state.disabled_tools.empty());
  EXPECT_TRUE(state.disabled_models.empty());
  EXPECT_TRUE(state.disabled_input_types.empty());
  EXPECT_EQ(state.max_total_inputs, 0);
}

TEST_F(InputStateModelTest,
       AddsBrowserTabWhenLensImageAndFileInputsAreAllowed) {
  omnibox::SearchboxConfig config;
  config.add_input_type_configs()->set_input_type(
      omnibox::InputType::INPUT_TYPE_LENS_IMAGE);
  config.add_input_type_configs()->set_input_type(
      omnibox::InputType::INPUT_TYPE_LENS_FILE);

  input_state_model_ = std::make_unique<InputStateModel>(
      session_handle_, config, active_url_, /*is_off_the_record=*/false,
      /*is_signed_in=*/false,
      /*browser_identity_matches_aim_identity=*/false);
  const auto& state = input_state_model_->get_state_for_testing();

  EXPECT_THAT(state.allowed_input_types,
              testing::UnorderedElementsAre(omnibox::INPUT_TYPE_LENS_IMAGE,
                                            omnibox::INPUT_TYPE_LENS_FILE,
                                            omnibox::INPUT_TYPE_BROWSER_TAB));
}

TEST_F(InputStateModelTest, TestSubscribeAndNotify) {
  base::MockCallback<InputStateModel::Subscriber> mock_subscriber;
  base::CallbackListSubscription subscription =
      input_state_model_->Subscribe(mock_subscriber.Get());

  EXPECT_CALL(mock_subscriber, Run(testing::_)).Times(1);
  // Setting a tool notifies subscribers.
  input_state_model_->SetActiveTool(omnibox::ToolMode::TOOL_MODE_UNSPECIFIED);
}

TEST_F(InputStateModelTest, DefaultToFirstAllowedModel) {
  omnibox::SearchboxConfig config;

  // Setup Allowed Models.
  // Add Gemini Regular first. It becomes allowed_models[0].
  auto* regular_config = config.add_model_configs();
  regular_config->set_model(omnibox::ModelMode::MODEL_MODE_GEMINI_REGULAR);
  regular_config->mutable_rule()->set_model(
      omnibox::ModelMode::MODEL_MODE_GEMINI_REGULAR);

  // Add Gemini Pro as the second option.
  auto* pro_config = config.add_model_configs();
  pro_config->set_model(omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);
  pro_config->mutable_rule()->set_model(
      omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);

  // Initialize Model.
  input_state_model_ = std::make_unique<InputStateModel>(
      session_handle_, config, active_url_, /*is_off_the_record=*/false,
      /*is_signed_in=*/false,
      /*browser_identity_matches_aim_identity=*/false);
  const auto& state = input_state_model_->get_state_for_testing();

  // Verify Initialization Logic.
  // Active model defaults to allowed_models[0].
  EXPECT_EQ(state.active_model, omnibox::ModelMode::MODEL_MODE_GEMINI_REGULAR);

  // Verify: Even though Regular is active, Pro should remain enabled.
  EXPECT_TRUE(state.disabled_models.empty());
}

TEST_F(InputStateModelTest, ParsesActiveModelFromUrl) {
  omnibox::SearchboxConfig config;

  auto* regular_config = config.add_model_configs();
  regular_config->set_model(omnibox::ModelMode::MODEL_MODE_GEMINI_REGULAR);
  regular_config->mutable_rule()->set_model(
      omnibox::ModelMode::MODEL_MODE_GEMINI_REGULAR);

  auto* reg_param = regular_config->add_aim_url_params();
  reg_param->set_param_key("abc");
  reg_param->set_param_value("1");

  auto* pro_config = config.add_model_configs();
  pro_config->set_model(omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);
  pro_config->mutable_rule()->set_model(
      omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);

  auto* pro_param = pro_config->add_aim_url_params();
  pro_param->set_param_key("xyz");
  pro_param->set_param_value("1");

  GURL regular_url("https://example.com/?abc=1");
  auto state_model_regular = std::make_unique<InputStateModel>(
      session_handle_, config, regular_url, /*is_off_the_record=*/false,
      /*is_signed_in=*/false,
      /*browser_identity_matches_aim_identity=*/false);

  EXPECT_EQ(state_model_regular->get_state_for_testing().active_model,
            omnibox::ModelMode::MODEL_MODE_GEMINI_REGULAR);

  GURL pro_url("https://example.com/?xyz=1");
  auto state_model_pro = std::make_unique<InputStateModel>(
      session_handle_, config, pro_url, /*is_off_the_record=*/false,
      /*is_signed_in=*/false,
      /*browser_identity_matches_aim_identity=*/false);

  EXPECT_EQ(state_model_pro->get_state_for_testing().active_model,
            omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);

  GURL unknown_url("https://example.com/?qwe=1");
  auto state_model_unknown = std::make_unique<InputStateModel>(
      session_handle_, config, unknown_url, /*is_off_the_record=*/false,
      /*is_signed_in=*/false,
      /*browser_identity_matches_aim_identity=*/false);

  // Fallback to the default model which is the first one in the list.
  EXPECT_EQ(state_model_unknown->get_state_for_testing().active_model,
            omnibox::ModelMode::MODEL_MODE_GEMINI_REGULAR);
}

TEST_F(InputStateModelTest, ParsesActiveToolFromUrl) {
  omnibox::SearchboxConfig config;

  auto* deep_search_config = config.add_tool_configs();
  deep_search_config->set_tool(omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH);
  auto* ds_param = deep_search_config->add_aim_url_params();
  ds_param->set_param_key("dr");
  ds_param->set_param_value("1");

  auto* canvas_config = config.add_tool_configs();
  canvas_config->set_tool(omnibox::ToolMode::TOOL_MODE_CANVAS);
  auto* canvas_param = canvas_config->add_aim_url_params();
  canvas_param->set_param_key("rc");
  canvas_param->set_param_value("1");

  GURL ds_url("https://example.com/?dr=1");
  auto state_model_ds = std::make_unique<InputStateModel>(
      session_handle_, config, ds_url, /*is_off_the_record=*/false,
      /*is_signed_in=*/false,
      /*browser_identity_matches_aim_identity=*/false);

  EXPECT_EQ(state_model_ds->get_state_for_testing().active_tool,
            omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH);

  GURL canvas_url("https://example.com/?rc=1");
  auto state_model_canvas = std::make_unique<InputStateModel>(
      session_handle_, config, canvas_url, /*is_off_the_record=*/false,
      /*is_signed_in=*/false,
      /*browser_identity_matches_aim_identity=*/false);

  EXPECT_EQ(state_model_canvas->get_state_for_testing().active_tool,
            omnibox::ToolMode::TOOL_MODE_CANVAS);

  GURL unknown_url("https://example.com/?qwe=1");
  auto state_model_unknown = std::make_unique<InputStateModel>(
      session_handle_, config, unknown_url, /*is_off_the_record=*/false,
      /*is_signed_in=*/false,
      /*browser_identity_matches_aim_identity=*/false);

  // Defaults to ToolMode::TOOL_MODE_UNSPECIFIED if not in the URL.
  EXPECT_EQ(state_model_unknown->get_state_for_testing().active_tool,
            omnibox::ToolMode::TOOL_MODE_UNSPECIFIED);
}

// A tool's `udm` dropped for `nem` doesn't stop it being recognized.
TEST_F(InputStateModelTest, ParsesActiveToolFromUrl_NemStandsInForUdm) {
  omnibox::SearchboxConfig config;

  auto* canvas_config = config.add_tool_configs();
  canvas_config->set_tool(omnibox::ToolMode::TOOL_MODE_CANVAS);
  auto* canvas_rc_param = canvas_config->add_aim_url_params();
  canvas_rc_param->set_param_key("rc");
  canvas_rc_param->set_param_value("1");
  auto* canvas_udm_param = canvas_config->add_aim_url_params();
  canvas_udm_param->set_param_key("udm");
  canvas_udm_param->set_param_value("50");

  // A tool identified by `udm` alone.
  auto* aim_config = config.add_tool_configs();
  aim_config->set_tool(omnibox::ToolMode::TOOL_MODE_AIM);
  auto* aim_param = aim_config->add_aim_url_params();
  aim_param->set_param_key("udm");
  aim_param->set_param_value("50");

  auto tool_for_url = [&](const char* url) {
    return InputStateModel(session_handle_, config, GURL(url),
                           /*is_off_the_record=*/false,
                           /*is_signed_in=*/false,
                           /*browser_identity_matches_aim_identity=*/false)
        .get_state_for_testing()
        .active_tool;
  };

  // Canvas's `udm` was dropped for `nem`.
  EXPECT_EQ(tool_for_url("https://example.com/?rc=1&nem=143"),
            omnibox::ToolMode::TOOL_MODE_CANVAS);
  // Without `nem`, Canvas still needs its `udm`.
  EXPECT_EQ(tool_for_url("https://example.com/?rc=1"),
            omnibox::ToolMode::TOOL_MODE_UNSPECIFIED);
  // A `udm`-only tool doesn't match a `nem` URL.
  EXPECT_EQ(tool_for_url("https://example.com/?nem=143"),
            omnibox::ToolMode::TOOL_MODE_UNSPECIFIED);
}

TEST_F(InputStateModelTest, HidesToolsFromMenu) {
  omnibox::SearchboxConfig config;
  auto* tool_config = config.add_tool_configs();
  tool_config->set_tool(omnibox::ToolMode::TOOL_MODE_CANVAS);
  tool_config->set_hide_from_menu(true);

  auto* tool_config2 = config.add_tool_configs();
  tool_config2->set_tool(omnibox::ToolMode::TOOL_MODE_IMAGE_GEN);
  tool_config2->set_hide_from_menu(false);

  input_state_model_ = std::make_unique<InputStateModel>(
      session_handle_, config, active_url_, /*is_off_the_record=*/false,
      /*is_signed_in=*/true,
      /*browser_identity_matches_aim_identity=*/true);

  const auto& state = input_state_model_->get_state_for_testing();

  // `TOOL_MODE_CANVAS` should be hidden, only `TOOL_MODE_IMAGE_GEN` should be
  // allowed.
  EXPECT_THAT(state.allowed_tools, testing::UnorderedElementsAre(
                                       omnibox::ToolMode::TOOL_MODE_IMAGE_GEN));
}

TEST_F(InputStateModelTest, GetAllowedTools) {
  omnibox::SearchboxConfig config;
  config.add_tool_configs()->set_tool_key(
      omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH);
  config.add_tool_configs()->set_tool_key(
      omnibox::ToolMode::TOOL_MODE_IMAGE_GEN);
  config.add_tool_configs()->set_tool_key(
      omnibox::ToolMode::TOOL_MODE_GEMINI_PRO);
  config.add_tool_configs()->set_tool_key(
      omnibox::ToolMode::TOOL_MODE_IMAGE_GEN_UPLOAD);
  auto* hidden_config = config.add_tool_configs();
  hidden_config->set_tool_key(omnibox::ToolMode::TOOL_MODE_CANVAS);
  hidden_config->set_hide_from_menu(true);

  // Hidden tools and `TOOL_MODE_IMAGE_GEN_UPLOAD` are never allowed.
  EXPECT_THAT(
      InputStateModel::GetAllowedTools(config, /*is_off_the_record=*/false),
      testing::ElementsAre(omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH,
                           omnibox::ToolMode::TOOL_MODE_IMAGE_GEN,
                           omnibox::ToolMode::TOOL_MODE_GEMINI_PRO));
  // `TOOL_MODE_IMAGE_GEN` and `TOOL_MODE_GEMINI_PRO` are not allowed off the
  // record.
  EXPECT_THAT(
      InputStateModel::GetAllowedTools(config, /*is_off_the_record=*/true),
      testing::ElementsAre(omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH));

  // Matches the allowed tools of models built from the same config.
  input_state_model_ = std::make_unique<InputStateModel>(
      session_handle_, config, active_url_, /*is_off_the_record=*/false,
      /*is_signed_in=*/true,
      /*browser_identity_matches_aim_identity=*/true);
  EXPECT_EQ(
      input_state_model_->get_state_for_testing().allowed_tools,
      InputStateModel::GetAllowedTools(config, /*is_off_the_record=*/false));

  input_state_model_ = std::make_unique<InputStateModel>(
      session_handle_, config, active_url_, /*is_off_the_record=*/true,
      /*is_signed_in=*/false,
      /*browser_identity_matches_aim_identity=*/false);
  EXPECT_EQ(
      input_state_model_->get_state_for_testing().allowed_tools,
      InputStateModel::GetAllowedTools(config, /*is_off_the_record=*/true));
}

// Tests that the model reads the numeric keys, which are all the server sends
// once it clears the deprecated enum fields, including keys this build doesn't
// know.
TEST_F(InputStateModelTest, ReadsUnknownKeysWithoutDeprecatedEnums) {
  constexpr omnibox::ToolKey kNewTool = 999;
  constexpr omnibox::ModelKey kNewModel = 998;
  constexpr omnibox::ModelKey kRegularModel =
      omnibox::ModelMode::MODEL_MODE_GEMINI_REGULAR;
  omnibox::SearchboxConfig config;
  auto* tool_config = config.add_tool_configs();
  tool_config->set_tool_key(kNewTool);
  tool_config->mutable_rule()->set_allow_all_input_types(true);
  auto* tool_param = tool_config->add_aim_url_params();
  tool_param->set_param_key("ntl");
  tool_param->set_param_value("1");

  // The new model allows the new tool, and the regular model allows no tools.
  auto* new_model_config = config.add_model_configs();
  new_model_config->set_model_key(kNewModel);
  new_model_config->mutable_rule()->set_allow_all_input_types(true);
  new_model_config->mutable_rule()->add_allowed_tool_keys(kNewTool);
  auto* model_param = new_model_config->add_aim_url_params();
  model_param->set_param_key("nem");
  model_param->set_param_value("200");
  auto* regular_model_config = config.add_model_configs();
  regular_model_config->set_model_key(kRegularModel);
  regular_model_config->mutable_rule()->set_allow_all_input_types(true);

  input_state_model_ = std::make_unique<InputStateModel>(
      session_handle_, config,
      GURL("https://www.google.com/search?ntl=1&nem=200"),
      /*is_off_the_record=*/false, /*is_signed_in=*/false,
      /*browser_identity_matches_aim_identity=*/false);
  const auto& state = input_state_model_->get_state_for_testing();

  EXPECT_THAT(state.allowed_tools, testing::ElementsAre(kNewTool));
  EXPECT_THAT(state.allowed_models,
              testing::ElementsAre(kNewModel, kRegularModel));
  // The URL params select the new tool and model.
  EXPECT_EQ(state.active_tool, kNewTool);
  EXPECT_EQ(state.active_model, kNewModel);
  EXPECT_THAT(state.disabled_models, testing::ElementsAre(kRegularModel));
  EXPECT_THAT(input_state_model_->GetAdditionalQueryParams(),
              testing::UnorderedElementsAre(testing::Pair("ntl", "1"),
                                            testing::Pair("nem", "200")));

  input_state_model_->SetActiveTool(omnibox::kUnspecifiedToolKey);
  EXPECT_THAT(state.disabled_tools, testing::IsEmpty());
  input_state_model_->SetActiveModel(kRegularModel);
  EXPECT_THAT(state.disabled_tools, testing::ElementsAre(kNewTool));
}

TEST_F(InputStateModelTest, UpdateToolFromUrl) {
  omnibox::SearchboxConfig config;

  auto* canvas_config = config.add_tool_configs();
  canvas_config->set_tool(omnibox::ToolMode::TOOL_MODE_CANVAS);
  auto* canvas_param = canvas_config->add_aim_url_params();
  canvas_param->set_param_key("rc");
  canvas_param->set_param_value("1");

  auto state_model = std::make_unique<InputStateModel>(
      session_handle_, config, GURL(), /*is_off_the_record=*/false,
      /*is_signed_in=*/false,
      /*browser_identity_matches_aim_identity=*/false);

  EXPECT_EQ(state_model->get_state_for_testing().active_tool,
            omnibox::ToolMode::TOOL_MODE_UNSPECIFIED);

  GURL canvas_url("https://example.com/?rc=1");
  state_model->UpdateStateFromUrl(canvas_url);

  EXPECT_EQ(state_model->get_state_for_testing().active_tool,
            omnibox::ToolMode::TOOL_MODE_CANVAS);

  // Verify: If we update with an unrelated URL, it preserves the current tool
  // (does not reset it).
  GURL other_url("https://example.com/?other=1");
  state_model->UpdateStateFromUrl(other_url);

  EXPECT_EQ(state_model->get_state_for_testing().active_tool,
            omnibox::ToolMode::TOOL_MODE_CANVAS);
}

TEST_F(InputStateModelTest, UpdateToolFromUrl_ThreadChangedResetsTool) {
  omnibox::SearchboxConfig config;

  auto* canvas_config = config.add_tool_configs();
  canvas_config->set_tool(omnibox::ToolMode::TOOL_MODE_CANVAS);
  auto* canvas_param = canvas_config->add_aim_url_params();
  canvas_param->set_param_key("rc");
  canvas_param->set_param_value("1");

  // Start with Canvas thread (thread ID 123).
  GURL canvas_url("https://example.com/?rc=1&mtid=123");
  auto state_model = std::make_unique<InputStateModel>(
      session_handle_, config, canvas_url, /*is_off_the_record=*/false,
      /*is_signed_in=*/false,
      /*browser_identity_matches_aim_identity=*/false);

  EXPECT_EQ(state_model->get_state_for_testing().active_tool,
            omnibox::ToolMode::TOOL_MODE_CANVAS);

  // Soft navigate within the SAME thread (thread ID 123) to unrelated URL.
  GURL other_url_same_thread("https://example.com/?other=1&mtid=123");
  state_model->UpdateStateFromUrl(other_url_same_thread);

  // Assert: Tool is preserved because thread is the same.
  EXPECT_EQ(state_model->get_state_for_testing().active_tool,
            omnibox::ToolMode::TOOL_MODE_CANVAS);

  // Switch to a DIFFERENT thread (thread ID 456) with no tool parameters.
  GURL normal_url_new_thread("https://example.com/?mtid=456");
  state_model->UpdateStateFromUrl(normal_url_new_thread);

  // Assert: Tool is reset because thread changed.
  EXPECT_EQ(state_model->get_state_for_testing().active_tool,
            omnibox::ToolMode::TOOL_MODE_UNSPECIFIED);
}

TEST_F(InputStateModelTest, UserRemovedTool_PreventsStaleUrlReactivatingTool) {
  omnibox::SearchboxConfig config;
  auto* canvas_config = config.add_tool_configs();
  canvas_config->set_tool(omnibox::ToolMode::TOOL_MODE_CANVAS);
  auto* canvas_param = canvas_config->add_aim_url_params();
  canvas_param->set_param_key("rc");
  canvas_param->set_param_value("1");

  GURL canvas_url("https://example.com/?rc=1&mtid=123");
  auto state_model = std::make_unique<InputStateModel>(
      session_handle_, config, canvas_url, /*is_off_the_record=*/false,
      /*is_signed_in=*/true,
      /*browser_identity_matches_aim_identity=*/true);

  EXPECT_EQ(state_model->get_state_for_testing().active_tool,
            omnibox::ToolMode::TOOL_MODE_CANVAS);

  // User explicitly removes/exits Canvas.
  state_model->SetActiveTool(omnibox::ToolMode::TOOL_MODE_UNSPECIFIED);
  EXPECT_EQ(state_model->get_state_for_testing().active_tool,
            omnibox::ToolMode::TOOL_MODE_UNSPECIFIED);

  // `UpdateStateFromUrl` with the stale canvas URL on the same thread
  // (e.g. after submitting a query).
  state_model->UpdateStateFromUrl(canvas_url);

  // Assert: Tool remains `UNSPECIFIED` because the user has removed the tool
  // (as recorded by `user_removed_tools_`).
  EXPECT_EQ(state_model->get_state_for_testing().active_tool,
            omnibox::ToolMode::TOOL_MODE_UNSPECIFIED);

  // Navigating to a new thread resets the removed tools set.
  GURL new_thread_canvas_url("https://example.com/?rc=1&mtid=456");
  state_model->UpdateStateFromUrl(new_thread_canvas_url);
  EXPECT_EQ(state_model->get_state_for_testing().active_tool,
            omnibox::ToolMode::TOOL_MODE_CANVAS);
}

TEST_F(
    InputStateModelTest,
    SetActiveTool_UnspecifiedWhenAlreadyUnspecified_DoesNotRecordRemovedTool) {
  omnibox::SearchboxConfig config;
  auto* canvas_config = config.add_tool_configs();
  canvas_config->set_tool(omnibox::ToolMode::TOOL_MODE_CANVAS);
  auto* canvas_param = canvas_config->add_aim_url_params();
  canvas_param->set_param_key("rc");
  canvas_param->set_param_value("1");

  // Initial state has `active_tool` == `TOOL_MODE_UNSPECIFIED`.
  GURL normal_url("https://example.com/?mtid=123");
  auto state_model = std::make_unique<InputStateModel>(
      session_handle_, config, normal_url, /*is_off_the_record=*/false,
      /*is_signed_in=*/true,
      /*browser_identity_matches_aim_identity=*/true);

  EXPECT_EQ(state_model->get_state_for_testing().active_tool,
            omnibox::ToolMode::TOOL_MODE_UNSPECIFIED);

  // Calling `SetActiveTool(TOOL_MODE_UNSPECIFIED)` when tool is already
  // `UNSPECIFIED` should not record Canvas as removed.
  state_model->SetActiveTool(omnibox::ToolMode::TOOL_MODE_UNSPECIFIED);

  // `UpdateStateFromUrl` with a Canvas URL on the same thread should properly
  // match Canvas.
  GURL canvas_url("https://example.com/?rc=1&mtid=123");
  state_model->UpdateStateFromUrl(canvas_url);

  // Assert: Canvas is parsed and active because Canvas was not in
  // `user_removed_tools_`.
  EXPECT_EQ(state_model->get_state_for_testing().active_tool,
            omnibox::ToolMode::TOOL_MODE_CANVAS);
}

TEST_F(InputStateModelTest, DelayedRc1ParameterAddedOnSameThread) {
  omnibox::SearchboxConfig config;
  auto* canvas_config = config.add_tool_configs();
  canvas_config->set_tool(omnibox::ToolMode::TOOL_MODE_CANVAS);
  auto* canvas_param = canvas_config->add_aim_url_params();
  canvas_param->set_param_key("rc");
  canvas_param->set_param_value("1");

  // Initial navigation to thread 123 (no "rc=1" yet).
  GURL initial_url("https://www.google.com/search?mtid=123");
  auto state_model = std::make_unique<InputStateModel>(
      session_handle_, config, initial_url, /*is_off_the_record=*/false,
      /*is_signed_in=*/true,
      /*browser_identity_matches_aim_identity=*/true);

  EXPECT_EQ(state_model->get_state_for_testing().active_tool,
            omnibox::ToolMode::TOOL_MODE_UNSPECIFIED);

  // Delayed redirect appends "rc=1" on the same thread 123 (not just first
  // redirect upon thread change triggers tool change).
  GURL delayed_url("https://www.google.com/search?mtid=123&rc=1");
  state_model->UpdateStateFromUrl(delayed_url);

  // Assert: Tool becomes CANVAS because user did not manually modify the tool.
  EXPECT_EQ(state_model->get_state_for_testing().active_tool,
            omnibox::ToolMode::TOOL_MODE_CANVAS);
}

TEST_F(InputStateModelTest,
       UserModifiedTool_PreventsDelayedRc1ReactivatingTool) {
  omnibox::SearchboxConfig config;
  auto* canvas_config = config.add_tool_configs();
  canvas_config->set_tool(omnibox::ToolMode::TOOL_MODE_CANVAS);
  auto* canvas_param = canvas_config->add_aim_url_params();
  canvas_param->set_param_key("rc");
  canvas_param->set_param_value("1");

  GURL canvas_url("https://www.google.com/search?rc=1&mtid=123");
  auto state_model = std::make_unique<InputStateModel>(
      session_handle_, config, canvas_url, /*is_off_the_record=*/false,
      /*is_signed_in=*/true,
      /*browser_identity_matches_aim_identity=*/true);

  EXPECT_EQ(state_model->get_state_for_testing().active_tool,
            omnibox::ToolMode::TOOL_MODE_CANVAS);

  // User explicitly modifies tool (e.g. removes Canvas).
  state_model->SetActiveTool(omnibox::ToolMode::TOOL_MODE_UNSPECIFIED);
  EXPECT_EQ(state_model->get_state_for_testing().active_tool,
            omnibox::ToolMode::TOOL_MODE_UNSPECIFIED);

  // URL update with "rc=1" on the same thread must not re-activate Canvas.
  state_model->UpdateStateFromUrl(canvas_url);

  EXPECT_EQ(state_model->get_state_for_testing().active_tool,
            omnibox::ToolMode::TOOL_MODE_UNSPECIFIED);

  // Switching to a new thread ("mtid=456") resets
  // `user_modified_tool_in_thread_`.
  GURL new_thread_canvas_url("https://www.google.com/search?rc=1&mtid=456");
  state_model->UpdateStateFromUrl(new_thread_canvas_url);
  EXPECT_EQ(state_model->get_state_for_testing().active_tool,
            omnibox::ToolMode::TOOL_MODE_CANVAS);
}

TEST_F(InputStateModelTest, RegularModelAllowsAllToolsAndInputsWithEmptyLists) {
  omnibox::SearchboxConfig config;

  // 1. Prepare data: Add some Tools and Inputs to the global allowed list.
  auto* model_config = config.add_model_configs();
  model_config->set_model(omnibox::ModelMode::MODEL_MODE_GEMINI_REGULAR);
  // 2.Configure rules for the Regular model.
  // We set `allow_all_*` to true, but intentionally keep the `allowed_tools`
  // and `allowed_input_types` lists empty.
  auto* model_rule = model_config->mutable_rule();
  model_rule->set_model(omnibox::ModelMode::MODEL_MODE_GEMINI_REGULAR);
  model_rule->set_allow_all_tools(true);
  model_rule->set_allow_all_input_types(true);

  auto* deep_search_config = config.add_tool_configs();
  deep_search_config->set_tool(omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH);
  auto* deep_search_rule = deep_search_config->mutable_rule();
  deep_search_rule->set_tool(omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH);
  deep_search_rule->set_allow_all_input_types(true);

  auto* image_gen_config = config.add_tool_configs();
  image_gen_config->set_tool(omnibox::ToolMode::TOOL_MODE_IMAGE_GEN);
  auto* image_gen_rule = image_gen_config->mutable_rule();
  image_gen_rule->set_tool(omnibox::ToolMode::TOOL_MODE_IMAGE_GEN);
  image_gen_rule->set_allow_all_input_types(true);

  config.add_input_type_configs()->set_input_type(
      omnibox::InputType::INPUT_TYPE_LENS_IMAGE);
  config.add_input_type_configs()->set_input_type(
      omnibox::InputType::INPUT_TYPE_LENS_FILE);

  // 3. Initialize the model.
  input_state_model_ = std::make_unique<InputStateModel>(
      session_handle_, config, active_url_, /*is_off_the_record=*/false,
      /*is_signed_in=*/false,
      /*browser_identity_matches_aim_identity=*/false);
  input_state_model_->SetPrefService(&pref_service_);

  const auto& state = input_state_model_->get_state_for_testing();

  // 4. Verify the Active Model is Regular.
  EXPECT_EQ(state.active_model, omnibox::ModelMode::MODEL_MODE_GEMINI_REGULAR);

  // 5. Verify core logic: Even though the specific allowed list for Regular is
  // empty, no Tools or Inputs should be disabled due to the presence of the
  // `allow_all_*` flags.
  EXPECT_TRUE(state.disabled_tools.empty());
  EXPECT_TRUE(state.disabled_input_types.empty());
}

TEST_F(InputStateModelTest, ModelWithAllowAllToolsIsNotDisabled) {
  omnibox::SearchboxConfig config;

  // Regular model allows everything.
  auto* regular_model_config = config.add_model_configs();
  regular_model_config->set_model(
      omnibox::ModelMode::MODEL_MODE_GEMINI_REGULAR);
  auto* model_gemini_rule = regular_model_config->mutable_rule();
  model_gemini_rule->set_model(omnibox::ModelMode::MODEL_MODE_GEMINI_REGULAR);
  model_gemini_rule->set_allow_all_tools(true);
  model_gemini_rule->set_allow_all_input_types(true);

  // Pro model only allows Image Gen tool.
  auto* pro_model_config = config.add_model_configs();
  pro_model_config->set_model(omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);
  auto* model_pro_rule = pro_model_config->mutable_rule();
  model_pro_rule->set_model(omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);
  model_pro_rule->add_allowed_tools(omnibox::ToolMode::TOOL_MODE_IMAGE_GEN);

  // Add allowed tools.
  config.add_tool_configs()->set_tool(omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH);
  config.add_tool_configs()->set_tool(omnibox::ToolMode::TOOL_MODE_IMAGE_GEN);

  input_state_model_ = std::make_unique<InputStateModel>(
      session_handle_, config, active_url_, /*is_off_the_record=*/false,
      /*is_signed_in=*/false,
      /*browser_identity_matches_aim_identity=*/false);
  input_state_model_->SetPrefService(&pref_service_);

  // Select Deep Search tool.
  input_state_model_->SetActiveTool(omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH);
  const auto& state = input_state_model_->get_state_for_testing();

  // Pro model should be disabled as it doesn't support Deep Search.
  // Regular model should not be disabled as it allows all tools.
  EXPECT_THAT(state.disabled_models,
              UnorderedElementsAre(omnibox::ModelMode::MODEL_MODE_GEMINI_PRO));
}

TEST_F(InputStateModelTest, ModelWithAllowAllInputsIsNotDisabled) {
  omnibox::SearchboxConfig config;

  // Regular model allows everything.
  auto* regular_model_config = config.add_model_configs();
  regular_model_config->set_model(
      omnibox::ModelMode::MODEL_MODE_GEMINI_REGULAR);
  auto* model_gemini_rule = regular_model_config->mutable_rule();
  model_gemini_rule->set_model(omnibox::ModelMode::MODEL_MODE_GEMINI_REGULAR);
  model_gemini_rule->set_allow_all_tools(true);
  model_gemini_rule->set_allow_all_input_types(true);

  // Pro model only allows image input.
  auto* pro_model_config = config.add_model_configs();
  pro_model_config->set_model(omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);
  auto* model_pro_rule = pro_model_config->mutable_rule();
  model_pro_rule->set_model(omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);
  model_pro_rule->add_allowed_input_types(
      omnibox::InputType::INPUT_TYPE_LENS_IMAGE);

  // Globally allowed inputs.
  config.add_input_type_configs()->set_input_type(
      omnibox::InputType::INPUT_TYPE_LENS_IMAGE);
  config.add_input_type_configs()->set_input_type(
      omnibox::InputType::INPUT_TYPE_LENS_FILE);

  input_state_model_ = std::make_unique<InputStateModel>(
      session_handle_, config, active_url_, /*is_off_the_record=*/false,
      /*is_signed_in=*/false,
      /*browser_identity_matches_aim_identity=*/false);
  input_state_model_->SetPrefService(&pref_service_);

  // Simulate adding a file.
  std::vector<FileInfo> file_infos;
  file_infos.emplace_back();
  file_infos.back().mime_type = lens::MimeType::kPdf;
  ON_CALL(session_handle_, GetUploadedContextFileInfos())
      .WillByDefault(testing::Return(file_infos));

  // Trigger an update.
  input_state_model_->OnContextChanged();
  const auto& state = input_state_model_->get_state_for_testing();

  // Pro model should be disabled as it doesn't support file input.
  // Regular model should not be disabled as it allows all input types.
  EXPECT_THAT(state.disabled_models,
              UnorderedElementsAre(omnibox::ModelMode::MODEL_MODE_GEMINI_PRO));
}

TEST_F(InputStateModelTest, GetCurrentInputTypesTreatsNonImageFilesAsLensFile) {
  std::vector<FileInfo> file_infos(2);
  file_infos[0].mime_type_string = "application/pdf";
  file_infos[1].mime_type_string = "text/plain";
  ON_CALL(session_handle_, GetUploadedContextFileInfos())
      .WillByDefault(testing::Return(file_infos));

  EXPECT_THAT(InputStateModel::GetCurrentInputTypes(&session_handle_),
              testing::ElementsAre(omnibox::InputType::INPUT_TYPE_LENS_FILE,
                                   omnibox::InputType::INPUT_TYPE_LENS_FILE));
}

class InputStateModelCompatibilityTest : public InputStateModelTest {
 public:
  void SetUp() override {
    // Gemini only allows image input.
    auto* regular_model_config = config_.add_model_configs();
    regular_model_config->set_model(
        omnibox::ModelMode::MODEL_MODE_GEMINI_REGULAR);
    auto* model_gemini_rule = regular_model_config->mutable_rule();
    model_gemini_rule->set_model(omnibox::ModelMode::MODEL_MODE_GEMINI_REGULAR);
    model_gemini_rule->add_allowed_input_types(
        omnibox::InputType::INPUT_TYPE_LENS_IMAGE);

    // Pro allows Create Images and image and file input.
    auto* pro_model_config = config_.add_model_configs();
    pro_model_config->set_model(omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);
    auto* model_pro_rule = pro_model_config->mutable_rule();
    model_pro_rule->set_model(omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);
    model_pro_rule->add_allowed_tools(omnibox::ToolMode::TOOL_MODE_IMAGE_GEN);
    model_pro_rule->add_allowed_input_types(
        omnibox::InputType::INPUT_TYPE_LENS_IMAGE);
    model_pro_rule->add_allowed_input_types(
        omnibox::InputType::INPUT_TYPE_LENS_FILE);
    model_pro_rule->add_allowed_input_types(
        omnibox::InputType::INPUT_TYPE_BROWSER_TAB);

    auto* ds_tool_config = config_.add_tool_configs();
    ds_tool_config->set_tool(omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH);
    ds_tool_config->mutable_rule()->set_tool(
        omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH);

    config_.add_tool_configs()->set_tool(omnibox::ToolMode::TOOL_MODE_CANVAS);
    config_.add_tool_configs()->set_tool(
        omnibox::ToolMode::TOOL_MODE_IMAGE_GEN);

    config_.add_input_type_configs()->set_input_type(
        omnibox::InputType::INPUT_TYPE_LENS_IMAGE);
    config_.add_input_type_configs()->set_input_type(
        omnibox::InputType::INPUT_TYPE_LENS_FILE);
    config_.add_input_type_configs()->set_input_type(
        omnibox::InputType::INPUT_TYPE_BROWSER_TAB);

    // Image input is only compatible with other image inputs.
    auto* input_image_rule = config_.mutable_rule_set()->add_input_type_rules();
    input_image_rule->set_input_type(omnibox::InputType::INPUT_TYPE_LENS_IMAGE);
    input_image_rule->add_allowed_input_types(
        omnibox::InputType::INPUT_TYPE_LENS_IMAGE);
    input_image_rule->set_max_instance(1);

    config_.mutable_rule_set()->set_max_total_inputs(2);

    // Create the model *after* the config is set up.
    InputStateModelTest::SetUp();
    input_state_model_->SetActiveModel(
        omnibox::ModelMode::MODEL_MODE_UNSPECIFIED);
  }
};

TEST_F(InputStateModelCompatibilityTest, SelectTool) {
  // Select Deep Search.
  input_state_model_->SetActiveTool(omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH);
  const auto& new_state = input_state_model_->get_state_for_testing();

  // Both models should be disabled because neither supports Deep Search.
  EXPECT_THAT(
      new_state.disabled_models,
      UnorderedElementsAre(omnibox::ModelMode::MODEL_MODE_GEMINI_REGULAR,
                           omnibox::ModelMode::MODEL_MODE_GEMINI_PRO));

  // All other tools should be disabled (including Deep Search itself).
  EXPECT_THAT(new_state.disabled_tools,
              UnorderedElementsAre(omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH,
                                   omnibox::ToolMode::TOOL_MODE_IMAGE_GEN,
                                   omnibox::ToolMode::TOOL_MODE_CANVAS));

  // All inputs disabled.
  EXPECT_THAT(new_state.disabled_input_types,
              UnorderedElementsAre(omnibox::InputType::INPUT_TYPE_LENS_IMAGE,
                                   omnibox::InputType::INPUT_TYPE_LENS_FILE,
                                   omnibox::InputType::INPUT_TYPE_BROWSER_TAB));
}

TEST_F(InputStateModelCompatibilityTest, SelectModel) {
  // Select Gemini.
  input_state_model_->SetActiveModel(
      omnibox::ModelMode::MODEL_MODE_GEMINI_REGULAR);
  const auto& new_state = input_state_model_->get_state_for_testing();

  // No models should be disabled.
  EXPECT_TRUE(new_state.disabled_models.empty());

  // All tools disabled when a model is selected.
  EXPECT_THAT(new_state.disabled_tools,
              UnorderedElementsAre(omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH,
                                   omnibox::ToolMode::TOOL_MODE_IMAGE_GEN,
                                   omnibox::ToolMode::TOOL_MODE_CANVAS));

  // Only images can be uploaded with Gemini so file and tab are disabled.
  EXPECT_THAT(new_state.disabled_input_types,
              UnorderedElementsAre(omnibox::InputType::INPUT_TYPE_LENS_FILE,
                                   omnibox::InputType::INPUT_TYPE_BROWSER_TAB));
}

TEST_F(InputStateModelCompatibilityTest, SelectImageInput) {
  // Simulate adding an image.
  std::vector<FileInfo> file_infos;
  file_infos.emplace_back();
  file_infos.back().mime_type = lens::MimeType::kImage;
  ON_CALL(session_handle_, GetUploadedContextFileInfos())
      .WillByDefault(testing::Return(file_infos));

  // Trigger an update.
  input_state_model_->SetActiveTool(omnibox::ToolMode::TOOL_MODE_UNSPECIFIED);
  const auto& new_state = input_state_model_->get_state_for_testing();

  // With an image, tools that don't support images are disabled.
  EXPECT_THAT(new_state.disabled_tools,
              UnorderedElementsAre(omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH,
                                   omnibox::ToolMode::TOOL_MODE_CANVAS,
                                   omnibox::ToolMode::TOOL_MODE_IMAGE_GEN));

  // Models are not disabled, since they both support images.
  EXPECT_TRUE(new_state.disabled_models.empty());

  // Only image input should be disabled since max_instance is 1.
  EXPECT_THAT(new_state.disabled_input_types,
              UnorderedElementsAre(omnibox::InputType::INPUT_TYPE_LENS_IMAGE));
}

TEST_F(InputStateModelCompatibilityTest, SelectTabInput) {
  // Simulate adding a tab.
  std::vector<FileInfo> file_infos;
  file_infos.emplace_back();
  file_infos.back().tab_url = GURL("https://www.google.com");
  ON_CALL(session_handle_, GetUploadedContextFileInfos())
      .WillByDefault(testing::Return(file_infos));

  // Pro supports tabs, but regular Gemini does not.
  input_state_model_->SetActiveModel(omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);
  const auto& new_state = input_state_model_->get_state_for_testing();

  // Gemini regular should be disabled.
  EXPECT_THAT(
      new_state.disabled_models,
      UnorderedElementsAre(omnibox::ModelMode::MODEL_MODE_GEMINI_REGULAR));
}

TEST_F(InputStateModelCompatibilityTest,
       SelectPendingTabTokenDisablesIncompatibleItems) {
  // Simulate adding a tab token whose asynchronous `GetPageContext` has not yet
  // completed (so `GetUploadedContextFileInfos()` is still empty while
  // `GetUploadedContextTokens()` contains the pending token).
  session_handle_.GetUploadedContextTokensForTesting().push_back(
      base::UnguessableToken::Create());
  ON_CALL(session_handle_, GetUploadedContextFileInfos())
      .WillByDefault(testing::Return(std::vector<FileInfo>{}));

  input_state_model_->OnContextChanged();
  const auto& new_state = input_state_model_->get_state_for_testing();

  // Incompatible models and tools should be disabled immediately.
  EXPECT_THAT(
      new_state.disabled_models,
      UnorderedElementsAre(omnibox::ModelMode::MODEL_MODE_GEMINI_REGULAR));
  EXPECT_THAT(new_state.disabled_tools,
              UnorderedElementsAre(omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH,
                                   omnibox::ToolMode::TOOL_MODE_CANVAS,
                                   omnibox::ToolMode::TOOL_MODE_IMAGE_GEN));
}

TEST_F(InputStateModelTest, GetAdditionalQueryParams) {
  // Add tool and model configs.
  auto* deep_search_config = config_.add_tool_configs();
  deep_search_config->set_tool(omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH);
  auto* ds_param = deep_search_config->add_aim_url_params();
  ds_param->set_param_key("dr");
  ds_param->set_param_value("1");

  auto* canvas_config = config_.add_tool_configs();
  canvas_config->set_tool(omnibox::ToolMode::TOOL_MODE_CANVAS);
  auto* canvas_param = canvas_config->add_aim_url_params();
  canvas_param->set_param_key("rc");
  canvas_param->set_param_value("1");

  auto* image_gen_config = config_.add_tool_configs();
  image_gen_config->set_tool(omnibox::ToolMode::TOOL_MODE_IMAGE_GEN);
  auto* imgn_param = image_gen_config->add_aim_url_params();
  imgn_param->set_param_key("imgn");
  imgn_param->set_param_value("1");

  auto* gemini_pro_config = config_.add_model_configs();
  gemini_pro_config->set_model(omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);
  auto* gp_param = gemini_pro_config->add_aim_url_params();
  gp_param->set_param_key("nem");
  gp_param->set_param_value("143");

  // Recreate the model with the new config.
  input_state_model_ = std::make_unique<InputStateModel>(
      session_handle_, config_, active_url_, /*is_off_the_record=*/false,
      /*is_signed_in=*/false,
      /*browser_identity_matches_aim_identity=*/false);
  input_state_model_->SetPrefService(&pref_service_);

  // No tool or model added.
  input_state_model_->SetActiveTool(omnibox::ToolMode::TOOL_MODE_UNSPECIFIED);
  input_state_model_->SetActiveModel(
      omnibox::ModelMode::MODEL_MODE_UNSPECIFIED);
  EXPECT_THAT(input_state_model_->GetAdditionalQueryParams(),
              testing::UnorderedElementsAre(testing::Pair("udm", "50")));

  // Deep Search added.
  input_state_model_->SetActiveTool(omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH);
  EXPECT_THAT(input_state_model_->GetAdditionalQueryParams(),
              testing::UnorderedElementsAre(testing::Pair("dr", "1"),
                                            testing::Pair("udm", "50")));

  // Canvas added.
  input_state_model_->SetActiveTool(omnibox::ToolMode::TOOL_MODE_CANVAS);
  EXPECT_THAT(input_state_model_->GetAdditionalQueryParams(),
              testing::UnorderedElementsAre(testing::Pair("rc", "1"),
                                            testing::Pair("udm", "50")));

  // Image Gen added.
  input_state_model_->SetActiveTool(omnibox::ToolMode::TOOL_MODE_IMAGE_GEN);
  EXPECT_THAT(input_state_model_->GetAdditionalQueryParams(),
              testing::UnorderedElementsAre(testing::Pair("imgn", "1"),
                                            testing::Pair("udm", "50")));

  // Reset all tools.
  input_state_model_->SetActiveTool(omnibox::ToolMode::TOOL_MODE_UNSPECIFIED);

  // Set a model, should have query params.
  input_state_model_->SetActiveModel(omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);
  EXPECT_THAT(input_state_model_->GetAdditionalQueryParams(),
              testing::UnorderedElementsAre(testing::Pair("nem", "143")));

  // Deep Search and Gemini Pro added. Both tool and model should be in params.
  input_state_model_->SetActiveTool(omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH);
  input_state_model_->SetActiveModel(omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);
  EXPECT_THAT(input_state_model_->GetAdditionalQueryParams(),
              testing::UnorderedElementsAre(testing::Pair("dr", "1"),
                                            testing::Pair("nem", "143")));
}

// `udm` (e.g. from a tool) is dropped when a model adds `nem`.
TEST_F(InputStateModelTest, GetAdditionalQueryParams_NemDropsUdm) {
  auto* canvas_config = config_.add_tool_configs();
  canvas_config->set_tool(omnibox::ToolMode::TOOL_MODE_CANVAS);
  auto* canvas_rc_param = canvas_config->add_aim_url_params();
  canvas_rc_param->set_param_key("rc");
  canvas_rc_param->set_param_value("1");
  auto* canvas_udm_param = canvas_config->add_aim_url_params();
  canvas_udm_param->set_param_key("udm");
  canvas_udm_param->set_param_value("50");

  auto* gemini_pro_config = config_.add_model_configs();
  gemini_pro_config->set_model(omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);
  auto* gp_param = gemini_pro_config->add_aim_url_params();
  gp_param->set_param_key("nem");
  gp_param->set_param_value("143");

  // Recreate the model with the new config.
  input_state_model_ = std::make_unique<InputStateModel>(
      session_handle_, config_, active_url_, /*is_off_the_record=*/false,
      /*is_signed_in=*/false,
      /*browser_identity_matches_aim_identity=*/false);
  input_state_model_->SetPrefService(&pref_service_);

  // Canvas, no model: `udm` is kept.
  input_state_model_->SetActiveTool(omnibox::ToolMode::TOOL_MODE_CANVAS);
  input_state_model_->SetActiveModel(
      omnibox::ModelMode::MODEL_MODE_UNSPECIFIED);
  EXPECT_THAT(input_state_model_->GetAdditionalQueryParams(),
              testing::UnorderedElementsAre(testing::Pair("rc", "1"),
                                            testing::Pair("udm", "50")));

  // Canvas + a `nem` model: `udm` is dropped.
  input_state_model_->SetActiveModel(omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);
  EXPECT_THAT(input_state_model_->GetAdditionalQueryParams(),
              testing::UnorderedElementsAre(testing::Pair("rc", "1"),
                                            testing::Pair("nem", "143")));
}

// A tool and the model (or the no-model default) can both set `udm=50`; the
// params keep a single `udm`.
TEST_F(InputStateModelTest, GetAdditionalQueryParams_DuplicateUdmMerges) {
  auto* canvas_config = config_.add_tool_configs();
  canvas_config->set_tool(omnibox::ToolMode::TOOL_MODE_CANVAS);
  auto* canvas_rc_param = canvas_config->add_aim_url_params();
  canvas_rc_param->set_param_key("rc");
  canvas_rc_param->set_param_value("1");
  auto* canvas_udm_param = canvas_config->add_aim_url_params();
  canvas_udm_param->set_param_key("udm");
  canvas_udm_param->set_param_value("50");

  auto* regular_config = config_.add_model_configs();
  regular_config->set_model(omnibox::ModelMode::MODEL_MODE_GEMINI_REGULAR);
  auto* regular_param = regular_config->add_aim_url_params();
  regular_param->set_param_key("udm");
  regular_param->set_param_value("50");

  // Recreate the model with the new config.
  input_state_model_ = std::make_unique<InputStateModel>(
      session_handle_, config_, active_url_, /*is_off_the_record=*/false,
      /*is_signed_in=*/false,
      /*browser_identity_matches_aim_identity=*/false);
  input_state_model_->SetPrefService(&pref_service_);

  // Canvas's `udm=50` and the no-model default `udm=50`.
  input_state_model_->SetActiveTool(omnibox::ToolMode::TOOL_MODE_CANVAS);
  input_state_model_->SetActiveModel(
      omnibox::ModelMode::MODEL_MODE_UNSPECIFIED);
  EXPECT_THAT(input_state_model_->GetAdditionalQueryParams(),
              testing::UnorderedElementsAre(testing::Pair("rc", "1"),
                                            testing::Pair("udm", "50")));

  // Canvas's `udm=50` and the model's `udm=50`.
  input_state_model_->SetActiveModel(
      omnibox::ModelMode::MODEL_MODE_GEMINI_REGULAR);
  EXPECT_THAT(input_state_model_->GetAdditionalQueryParams(),
              testing::UnorderedElementsAre(testing::Pair("rc", "1"),
                                            testing::Pair("udm", "50")));
}

// Tools with `disable_active_model_selection` omit the active model's
// `aim_url_params` (like `arv`) and emit `udm=50`, while keeping `active_model`
// intact when the tool is cleared.
TEST_F(InputStateModelTest,
       GetAdditionalQueryParams_DisableActiveModelSelectionOmitsArv) {
  auto* deep_search_config = config_.add_tool_configs();
  deep_search_config->set_tool(omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH);
  deep_search_config->set_disable_active_model_selection(true);
  auto* deep_search_param = deep_search_config->add_aim_url_params();
  deep_search_param->set_param_key("tool_param");
  deep_search_param->set_param_value("1");

  auto* gemini_pro_config = config_.add_model_configs();
  gemini_pro_config->set_model(omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);
  auto* gemini_pro_udm = gemini_pro_config->add_aim_url_params();
  gemini_pro_udm->set_param_key("udm");
  gemini_pro_udm->set_param_value("50");
  auto* gemini_pro_arv = gemini_pro_config->add_aim_url_params();
  gemini_pro_arv->set_param_key("arv");
  gemini_pro_arv->set_param_value("3");

  input_state_model_ = std::make_unique<InputStateModel>(
      session_handle_, config_, active_url_, /*is_off_the_record=*/false,
      /*is_signed_in=*/false,
      /*browser_identity_matches_aim_identity=*/false);
  input_state_model_->SetPrefService(&pref_service_);
  input_state_model_->SetActiveModel(omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);
  EXPECT_THAT(input_state_model_->GetAdditionalQueryParams(),
              testing::UnorderedElementsAre(testing::Pair("udm", "50"),
                                            testing::Pair("arv", "3")));

  // Selecting a tool with `disable_active_model_selection` omits `arv=3` and
  // emits `udm=50` + the tool's param while preserving `active_model`.
  input_state_model_->SetActiveTool(omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH);
  EXPECT_EQ(input_state_model_->GetInputState().active_model,
            omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);
  EXPECT_THAT(input_state_model_->GetAdditionalQueryParams(),
              testing::UnorderedElementsAre(testing::Pair("tool_param", "1"),
                                            testing::Pair("udm", "50")));

  // Clearing the tool restores the preserved model's URL params.
  input_state_model_->SetActiveTool(omnibox::ToolMode::TOOL_MODE_UNSPECIFIED);
  EXPECT_EQ(input_state_model_->GetInputState().active_model,
            omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);
  EXPECT_THAT(input_state_model_->GetAdditionalQueryParams(),
              testing::UnorderedElementsAre(testing::Pair("udm", "50"),
                                            testing::Pair("arv", "3")));
}

// Tools with `disable_active_model_selection` omit a model's `nem` param and
// keep `udm=50`, restoring `nem` when the tool is cleared.
TEST_F(InputStateModelTest,
       GetAdditionalQueryParams_DisableActiveModelSelectionOmitsNem) {
  auto* deep_search_config = config_.add_tool_configs();
  deep_search_config->set_tool(omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH);
  deep_search_config->set_disable_active_model_selection(true);
  auto* deep_search_param = deep_search_config->add_aim_url_params();
  deep_search_param->set_param_key("tool_param");
  deep_search_param->set_param_value("1");

  auto* canvas_config = config_.add_tool_configs();
  canvas_config->set_tool(omnibox::ToolMode::TOOL_MODE_CANVAS);
  canvas_config->set_disable_active_model_selection(true);
  auto* canvas_param = canvas_config->add_aim_url_params();
  canvas_param->set_param_key("tool_param");
  canvas_param->set_param_value("2");
  auto* canvas_udm = canvas_config->add_aim_url_params();
  canvas_udm->set_param_key("udm");
  canvas_udm->set_param_value("50");

  auto* gemini_pro_config = config_.add_model_configs();
  gemini_pro_config->set_model(omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);
  auto* gemini_pro_param = gemini_pro_config->add_aim_url_params();
  gemini_pro_param->set_param_key("nem");
  gemini_pro_param->set_param_value("143");

  input_state_model_ = std::make_unique<InputStateModel>(
      session_handle_, config_, active_url_, /*is_off_the_record=*/false,
      /*is_signed_in=*/false,
      /*browser_identity_matches_aim_identity=*/false);
  input_state_model_->SetPrefService(&pref_service_);
  input_state_model_->SetActiveModel(omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);
  EXPECT_THAT(input_state_model_->GetAdditionalQueryParams(),
              testing::UnorderedElementsAre(testing::Pair("nem", "143")));

  // Tool without `udm` emits `udm=50` + tool param and omits `nem=143`.
  input_state_model_->SetActiveTool(omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH);
  EXPECT_EQ(input_state_model_->GetInputState().active_model,
            omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);
  EXPECT_THAT(input_state_model_->GetAdditionalQueryParams(),
              testing::UnorderedElementsAre(testing::Pair("tool_param", "1"),
                                            testing::Pair("udm", "50")));

  // Tool already carrying `udm=50` keeps `udm=50` because `nem=143` is omitted.
  input_state_model_->SetActiveTool(omnibox::ToolMode::TOOL_MODE_CANVAS);
  EXPECT_EQ(input_state_model_->GetInputState().active_model,
            omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);
  EXPECT_THAT(input_state_model_->GetAdditionalQueryParams(),
              testing::UnorderedElementsAre(testing::Pair("tool_param", "2"),
                                            testing::Pair("udm", "50")));

  // Clearing the tool restores `nem=143`.
  input_state_model_->SetActiveTool(omnibox::ToolMode::TOOL_MODE_UNSPECIFIED);
  EXPECT_EQ(input_state_model_->GetInputState().active_model,
            omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);
  EXPECT_THAT(input_state_model_->GetAdditionalQueryParams(),
              testing::UnorderedElementsAre(testing::Pair("nem", "143")));
}

TEST_F(InputStateModelCompatibilityTest, PolicyDisablesInputs) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({omnibox::kComposeboxDriveContextMenuOption},
                                {});

  // 1. Initial Setup: Create custom config containing Drive and enable content
  // sharing & Drive consent.
  omnibox::SearchboxConfig custom_config = config_;
  custom_config.add_input_type_configs()->set_input_type(
      omnibox::InputType::INPUT_TYPE_DRIVE);

  auto local_model = std::make_unique<InputStateModel>(
      session_handle_, custom_config, active_url_, /*is_off_the_record=*/false,
      /*is_signed_in=*/true,
      /*browser_identity_matches_aim_identity=*/true);
  local_model->SetPrefService(&pref_service_);

  pref_service_.SetInteger(
      contextual_search::kSearchContentSharingSettings,
      static_cast<int>(
          contextual_search::SearchContentSharingSettingsValue::kEnabled));

  InputState local_state = state_;
  local_state.allowed_input_types = {
      omnibox::InputType::INPUT_TYPE_LENS_IMAGE,
      omnibox::InputType::INPUT_TYPE_LENS_FILE,
      omnibox::InputType::INPUT_TYPE_BROWSER_TAB,
      omnibox::InputType::INPUT_TYPE_DRIVE,
  };
  local_model->set_state_for_testing(local_state);
  local_model->SetActiveModel(omnibox::ModelMode::MODEL_MODE_UNSPECIFIED);
  auto new_state = local_model->get_state_for_testing();

  // Verify: Inputs remain allowed and are not disabled.
  EXPECT_FALSE(new_state.allowed_input_types.empty());
  EXPECT_TRUE(new_state.disabled_input_types.empty());

  // 2. Disable content sharing policy.
  pref_service_.SetInteger(
      contextual_search::kSearchContentSharingSettings,
      static_cast<int>(
          contextual_search::SearchContentSharingSettingsValue::kDisabled));

  // Trigger update.
  local_model->SetActiveModel(omnibox::ModelMode::MODEL_MODE_UNSPECIFIED);
  new_state = local_model->get_state_for_testing();

  // Verify: Restricted inputs are removed from the allowed list entirely.
  EXPECT_TRUE(new_state.allowed_input_types.empty());
  EXPECT_TRUE(new_state.disabled_input_types.empty());

  // 3. Re-enable content sharing policy.
  pref_service_.SetInteger(
      contextual_search::kSearchContentSharingSettings,
      static_cast<int>(
          contextual_search::SearchContentSharingSettingsValue::kEnabled));

  // Reset the state with the original inputs, as they were erased in step 2.
  local_state.allowed_input_types = {
      omnibox::InputType::INPUT_TYPE_LENS_IMAGE,
      omnibox::InputType::INPUT_TYPE_LENS_FILE,
      omnibox::InputType::INPUT_TYPE_BROWSER_TAB,
      omnibox::InputType::INPUT_TYPE_DRIVE,
  };
  local_model->set_state_for_testing(local_state);

  // Trigger update.
  local_model->SetActiveModel(omnibox::ModelMode::MODEL_MODE_UNSPECIFIED);
  new_state = local_model->get_state_for_testing();

  // Verify: Inputs are restored and enabled.
  EXPECT_THAT(new_state.allowed_input_types,
              UnorderedElementsAre(omnibox::InputType::INPUT_TYPE_LENS_IMAGE,
                                   omnibox::InputType::INPUT_TYPE_LENS_FILE,
                                   omnibox::InputType::INPUT_TYPE_BROWSER_TAB,
                                   omnibox::InputType::INPUT_TYPE_DRIVE));
  EXPECT_TRUE(new_state.disabled_input_types.empty());
}

TEST_F(InputStateModelCompatibilityTest, MaxTotalInputsDisablesInputs) {
  // Set max_total_inputs to 2.
  config_.mutable_rule_set()->set_max_total_inputs(2);
  // Recreate the model with the new config.
  input_state_model_ = std::make_unique<InputStateModel>(
      session_handle_, config_, active_url_, /*is_off_the_record=*/false,
      /*is_signed_in=*/false,
      /*browser_identity_matches_aim_identity=*/false);
  input_state_model_->SetPrefService(&pref_service_);
  input_state_model_->SetActiveModel(
      omnibox::ModelMode::MODEL_MODE_UNSPECIFIED);

  // Simulate adding two images.
  std::vector<FileInfo> file_infos;
  file_infos.emplace_back();
  file_infos.back().mime_type = lens::MimeType::kImage;
  file_infos.emplace_back();
  file_infos.back().mime_type = lens::MimeType::kImage;
  ON_CALL(session_handle_, GetUploadedContextFileInfos())
      .WillByDefault(testing::Return(file_infos));

  // Trigger an update.
  input_state_model_->OnContextChanged();
  const auto& new_state = input_state_model_->get_state_for_testing();

  // All input types should be disabled.
  EXPECT_THAT(new_state.disabled_input_types,
              UnorderedElementsAre(omnibox::InputType::INPUT_TYPE_LENS_IMAGE,
                                   omnibox::InputType::INPUT_TYPE_LENS_FILE,
                                   omnibox::InputType::INPUT_TYPE_BROWSER_TAB));

  // Simulate removing one image.
  file_infos.pop_back();
  ON_CALL(session_handle_, GetUploadedContextFileInfos())
      .WillByDefault(testing::Return(file_infos));

  // Trigger an update.
  input_state_model_->OnContextChanged();
  const auto& final_state = input_state_model_->get_state_for_testing();

  // Image input should still be disabled due to max_instance.
  EXPECT_THAT(final_state.disabled_input_types,
              UnorderedElementsAre(omnibox::InputType::INPUT_TYPE_LENS_IMAGE));
}

TEST_F(InputStateModelCompatibilityTest,
       DefaultMaxTotalInputsWhenUnsetInRuleSet) {
  config_.mutable_rule_set()->clear_max_total_inputs();
  input_state_model_ = std::make_unique<InputStateModel>(
      session_handle_, config_, active_url_, /*is_off_the_record=*/false,
      /*is_signed_in=*/false,
      /*browser_identity_matches_aim_identity=*/false);
  input_state_model_->SetPrefService(&pref_service_);
  input_state_model_->SetActiveModel(
      omnibox::ModelMode::MODEL_MODE_UNSPECIFIED);

  const auto& initial_state = input_state_model_->get_state_for_testing();
  EXPECT_EQ(initial_state.max_total_inputs, omnibox::kDefaultMaxTotalInputs);
  EXPECT_TRUE(initial_state.disabled_input_types.empty());

  // Simulate adding `kDefaultMaxTotalInputs - 1` files.
  std::vector<FileInfo> file_infos(omnibox::kDefaultMaxTotalInputs - 1);
  for (auto& file_info : file_infos) {
    file_info.mime_type = lens::MimeType::kPdf;
  }
  ON_CALL(session_handle_, GetUploadedContextFileInfos())
      .WillByDefault(testing::Return(file_infos));

  input_state_model_->OnContextChanged();
  EXPECT_TRUE(
      input_state_model_->get_state_for_testing().disabled_input_types.empty());

  // Adding one more file reaches `kDefaultMaxTotalInputs` and disables all
  // allowed input types.
  file_infos.emplace_back();
  file_infos.back().mime_type = lens::MimeType::kPdf;
  ON_CALL(session_handle_, GetUploadedContextFileInfos())
      .WillByDefault(testing::Return(file_infos));

  input_state_model_->OnContextChanged();
  EXPECT_THAT(input_state_model_->get_state_for_testing().disabled_input_types,
              UnorderedElementsAre(omnibox::InputType::INPUT_TYPE_LENS_IMAGE,
                                   omnibox::InputType::INPUT_TYPE_LENS_FILE,
                                   omnibox::InputType::INPUT_TYPE_BROWSER_TAB));

  // If no inputs are allowed, `max_total_inputs` should be 0.
  config_.clear_input_type_configs();
  auto model_without_inputs = std::make_unique<InputStateModel>(
      session_handle_, config_, active_url_, /*is_off_the_record=*/false,
      /*is_signed_in=*/false,
      /*browser_identity_matches_aim_identity=*/false);
  EXPECT_TRUE(model_without_inputs->get_state_for_testing()
                  .allowed_input_types.empty());
  EXPECT_EQ(model_without_inputs->get_state_for_testing().max_total_inputs, 0);
}

TEST_F(InputStateModelCompatibilityTest,
       MaxInstancesAndMaxTotalInputsDisablesInputs) {
  // Simulate adding one image.
  std::vector<FileInfo> file_infos;
  file_infos.emplace_back();
  file_infos.back().mime_type = lens::MimeType::kImage;
  ON_CALL(session_handle_, GetUploadedContextFileInfos())
      .WillByDefault(testing::Return(file_infos));

  // Trigger an update.
  input_state_model_->OnContextChanged();
  const auto& new_state = input_state_model_->get_state_for_testing();

  // Only image input should be disabled.
  EXPECT_THAT(new_state.disabled_input_types,
              UnorderedElementsAre(omnibox::InputType::INPUT_TYPE_LENS_IMAGE));

  // Simulate adding a file.
  file_infos.emplace_back();
  file_infos.back().mime_type = lens::MimeType::kPdf;
  ON_CALL(session_handle_, GetUploadedContextFileInfos())
      .WillByDefault(testing::Return(file_infos));

  // Trigger an update.
  input_state_model_->OnContextChanged();
  const auto& final_state = input_state_model_->get_state_for_testing();

  // All input types should be disabled.
  EXPECT_THAT(final_state.disabled_input_types,
              UnorderedElementsAre(omnibox::InputType::INPUT_TYPE_LENS_IMAGE,
                                   omnibox::InputType::INPUT_TYPE_LENS_FILE,
                                   omnibox::InputType::INPUT_TYPE_BROWSER_TAB));
}

TEST_F(InputStateModelCompatibilityTest, ToolWithAllowAllInputs) {
  // Set Canvas tool rule `allow_all_input_types` to true.
  auto& tool_configs = *config_.mutable_tool_configs();
  auto it = std::ranges::find_if(tool_configs, [](const auto& tool_config) {
    return tool_config.tool() == omnibox::ToolMode::TOOL_MODE_CANVAS;
  });

  if (it != tool_configs.end()) {
    auto& tool_config = *it;
    auto* rule = tool_config.mutable_rule();
    rule->set_tool(omnibox::ToolMode::TOOL_MODE_CANVAS);
    rule->set_allow_all_input_types(true);
  }

  // Re-create the model with the modified config.
  input_state_model_ = std::make_unique<InputStateModel>(
      session_handle_, config_, active_url_, /*is_off_the_record=*/false,
      /*is_signed_in=*/false,
      /*browser_identity_matches_aim_identity=*/false);
  input_state_model_->SetPrefService(&pref_service_);
  input_state_model_->SetActiveModel(
      omnibox::ModelMode::MODEL_MODE_UNSPECIFIED);

  // Simulate adding a file.
  std::vector<FileInfo> file_infos;
  file_infos.emplace_back();
  file_infos.back().mime_type = lens::MimeType::kPdf;
  ON_CALL(session_handle_, GetUploadedContextFileInfos())
      .WillByDefault(testing::Return(file_infos));

  // Trigger an update.
  input_state_model_->OnContextChanged();
  const auto& new_state = input_state_model_->get_state_for_testing();

  // With allow_all_input_types, Canvas should not be disabled.
  // Deep search is disabled as it does not support any inputs.
  // Image Gen is disabled as it has no rule.
  EXPECT_THAT(new_state.disabled_tools,
              UnorderedElementsAre(omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH,
                                   omnibox::ToolMode::TOOL_MODE_IMAGE_GEN));
}

TEST_F(InputStateModelCompatibilityTest, ToolWithSpecificInputs) {
  // Set up a rule for Canvas tool to only allow images.
  for (auto& tool_config : *config_.mutable_tool_configs()) {
    if (tool_config.tool() == omnibox::ToolMode::TOOL_MODE_CANVAS) {
      auto* rule = tool_config.mutable_rule();
      rule->set_tool(omnibox::ToolMode::TOOL_MODE_CANVAS);
      rule->set_allow_all_input_types(false);
      rule->add_allowed_input_types(omnibox::InputType::INPUT_TYPE_LENS_IMAGE);
      break;
    }
  }

  // Re-create the model with the modified config.
  input_state_model_ = std::make_unique<InputStateModel>(
      session_handle_, config_, active_url_, /*is_off_the_record=*/false,
      /*is_signed_in=*/false,
      /*browser_identity_matches_aim_identity=*/false);
  input_state_model_->SetPrefService(&pref_service_);
  input_state_model_->SetActiveModel(
      omnibox::ModelMode::MODEL_MODE_UNSPECIFIED);

  // Simulate adding a file, which is not allowed by Canvas.
  std::vector<FileInfo> file_infos;
  file_infos.emplace_back();
  file_infos.back().mime_type = lens::MimeType::kPdf;
  ON_CALL(session_handle_, GetUploadedContextFileInfos())
      .WillByDefault(testing::Return(file_infos));

  // Trigger an update.
  input_state_model_->OnContextChanged();
  auto new_state = input_state_model_->get_state_for_testing();

  // Canvas tool should be disabled because it doesn't support file inputs.
  // Deep search is disabled as it does not support any inputs.
  // Image Gen is disabled as it has no rule.
  EXPECT_THAT(new_state.disabled_tools,
              UnorderedElementsAre(omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH,
                                   omnibox::ToolMode::TOOL_MODE_CANVAS,
                                   omnibox::ToolMode::TOOL_MODE_IMAGE_GEN));

  // Now simulate adding an image, which is allowed.
  file_infos.clear();
  file_infos.emplace_back();
  file_infos.back().mime_type = lens::MimeType::kImage;
  ON_CALL(session_handle_, GetUploadedContextFileInfos())
      .WillByDefault(testing::Return(file_infos));

  // Trigger an update.
  input_state_model_->OnContextChanged();
  new_state = input_state_model_->get_state_for_testing();

  // Canvas tool should now be enabled.
  // Deep search is still disabled because it has no allowed inputs.
  // Image Gen is still disabled as it has no rule.
  EXPECT_THAT(new_state.disabled_tools,
              UnorderedElementsAre(omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH,
                                   omnibox::ToolMode::TOOL_MODE_IMAGE_GEN));
}

TEST_F(InputStateModelTest, ImageGenUploadActive) {
  // 1. Set active tool to IMAGE_GEN without any image input.
  input_state_model_->SetActiveTool(omnibox::ToolMode::TOOL_MODE_IMAGE_GEN);
  auto state = input_state_model_->get_state_for_testing();
  EXPECT_EQ(state.active_tool, omnibox::ToolMode::TOOL_MODE_IMAGE_GEN);
  EXPECT_FALSE(state.image_gen_upload_active);

  // 2. Simulate adding an image.
  std::vector<FileInfo> file_infos;
  file_infos.emplace_back();
  file_infos.back().mime_type = lens::MimeType::kImage;
  ON_CALL(session_handle_, GetUploadedContextFileInfos())
      .WillByDefault(testing::Return(file_infos));

  // 3. Set active tool to IMAGE_GEN again, now with an image input.
  input_state_model_->SetActiveTool(omnibox::ToolMode::TOOL_MODE_IMAGE_GEN);
  state = input_state_model_->get_state_for_testing();
  EXPECT_EQ(state.active_tool, omnibox::ToolMode::TOOL_MODE_IMAGE_GEN);
  EXPECT_TRUE(state.image_gen_upload_active);

  // 4. Set a different tool and verify image_gen_upload_active is reset.
  input_state_model_->SetActiveTool(omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH);
  state = input_state_model_->get_state_for_testing();
  EXPECT_EQ(state.active_tool, omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH);
  EXPECT_FALSE(state.image_gen_upload_active);
}

TEST_F(InputStateModelTest, FiltersImageGenInIncognito) {
  omnibox::SearchboxConfig config;
  config.add_tool_configs()->set_tool(omnibox::ToolMode::TOOL_MODE_IMAGE_GEN);
  config.add_tool_configs()->set_tool(omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH);

  // Initialize with is_off_the_record = true.
  input_state_model_ = std::make_unique<InputStateModel>(
      session_handle_, config, active_url_, /*is_off_the_record=*/true,
      /*is_signed_in=*/false,
      /*browser_identity_matches_aim_identity=*/false);
  const auto& state = input_state_model_->get_state_for_testing();

  // Verify that IMAGE_GEN is filtered out but DEEP_SEARCH remains.
  EXPECT_THAT(
      state.allowed_tools,
      testing::UnorderedElementsAre(omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH));
}

// Regression test for crbug.com/487677445. Ensures that the model doesn't crash
// if it's updated after the session handle has been destroyed.
TEST_F(InputStateModelTest,
       Regression_Bug487677445_CrashOnDanglingSessionHandle) {
  auto local_session = std::make_unique<MockContextualSearchSessionHandle>();
  omnibox::SearchboxConfig config;

  auto local_model = std::make_unique<InputStateModel>(
      *local_session, config, GURL(), /*is_off_the_record=*/false,
      /*is_signed_in=*/false,
      /*browser_identity_matches_aim_identity=*/false);

  local_session.reset();  // Destroy session.

  // This should not crash.
  local_model->OnContextChanged();
}

// Regression test for crbug.com/487756923.
TEST_F(InputStateModelTest,
       Regression_Bug487756923_CopyConstructorCopiesPrefService) {
  TestingPrefServiceSimple prefs;
  prefs.registry()->RegisterIntegerPref(
      contextual_search::kSearchContentSharingSettings,
      static_cast<int>(
          contextual_search::SearchContentSharingSettingsValue::kDisabled));

  omnibox::SearchboxConfig config;
  config.add_input_type_configs()->set_input_type(
      omnibox::InputType::INPUT_TYPE_LENS_IMAGE);

  auto model_with_image = std::make_unique<InputStateModel>(
      session_handle_, config, active_url_, /*is_off_the_record=*/false,
      /*is_signed_in=*/false,
      /*browser_identity_matches_aim_identity=*/false);
  model_with_image->SetPrefService(&prefs);

  const auto& state = model_with_image->get_state_for_testing();
  EXPECT_EQ(std::find(state.allowed_input_types.begin(),
                      state.allowed_input_types.end(),
                      omnibox::InputType::INPUT_TYPE_LENS_IMAGE),
            state.allowed_input_types.end());

  MockContextualSearchSessionHandle new_session;
  InputStateModel cloned_model(*model_with_image, new_session);
  const auto& cloned_state = cloned_model.get_state_for_testing();
  EXPECT_EQ(std::find(cloned_state.allowed_input_types.begin(),
                      cloned_state.allowed_input_types.end(),
                      omnibox::InputType::INPUT_TYPE_LENS_IMAGE),
            cloned_state.allowed_input_types.end());
}

// crbug.com/488112121: This test covers the temporary behavior of forcing
// items to be disabled based on external triggers (like URL parameters).
// Remove this test when the temporary workaround in
// ContextualTasksComposeboxHandler is removed.
TEST_F(InputStateModelCompatibilityTest, ForcedDisabledToolsAndInputTypes) {
  // Enable content sharing to prevent the policy from erasing allowlisted
  // inputs.
  pref_service_.SetInteger(
      contextual_search::kSearchContentSharingSettings,
      static_cast<int>(
          contextual_search::SearchContentSharingSettingsValue::kEnabled));

  input_state_model_->SetPermanentlyDisabledTools(
      {omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH});
  auto state = input_state_model_->get_state_for_testing();

  EXPECT_THAT(state.disabled_tools,
              testing::Contains(omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH));

  input_state_model_->SetPermanentlyDisabledInputTypes(
      {omnibox::InputType::INPUT_TYPE_LENS_FILE,
       omnibox::InputType::INPUT_TYPE_BROWSER_TAB});
  state = input_state_model_->get_state_for_testing();

  EXPECT_THAT(state.disabled_input_types,
              testing::Contains(omnibox::InputType::INPUT_TYPE_LENS_FILE));
  EXPECT_THAT(state.disabled_input_types,
              testing::Contains(omnibox::InputType::INPUT_TYPE_BROWSER_TAB));

  input_state_model_->SetPermanentlyDisabledTools({});
  input_state_model_->SetPermanentlyDisabledInputTypes({});
  state = input_state_model_->get_state_for_testing();

  EXPECT_THAT(state.disabled_tools,
              testing::Not(
                  testing::Contains(omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH)));
  EXPECT_THAT(state.disabled_input_types,
              testing::Not(
                  testing::Contains(omnibox::InputType::INPUT_TYPE_LENS_FILE)));
  EXPECT_THAT(state.disabled_input_types,
              testing::Not(testing::Contains(
                  omnibox::InputType::INPUT_TYPE_BROWSER_TAB)));
}

TEST_F(InputStateModelCompatibilityTest,
       SmartTabSharingActiveDisablesIncompatibleToolsAndModels) {
  // Set up rules for Canvas and Image Gen to allow some inputs, so they are
  // enabled initially.
  for (auto& tool_config : *config_.mutable_tool_configs()) {
    if (tool_config.tool() == omnibox::ToolMode::TOOL_MODE_CANVAS ||
        tool_config.tool() == omnibox::ToolMode::TOOL_MODE_IMAGE_GEN) {
      auto* rule = tool_config.mutable_rule();
      rule->set_tool(tool_config.tool());
      rule->add_allowed_input_types(omnibox::InputType::INPUT_TYPE_LENS_IMAGE);
    }
  }

  // Set up rule for Gemini Pro to NOT allow Tab.
  for (auto& model_config : *config_.mutable_model_configs()) {
    if (model_config.model() == omnibox::ModelMode::MODEL_MODE_GEMINI_PRO) {
      auto* rule = model_config.mutable_rule();
      rule->clear_allowed_input_types();
      rule->add_allowed_input_types(omnibox::InputType::INPUT_TYPE_LENS_IMAGE);
      rule->add_allowed_input_types(omnibox::InputType::INPUT_TYPE_LENS_FILE);
      break;
    }
  }

  // Re-create the model with the modified config.
  input_state_model_ = std::make_unique<InputStateModel>(
      session_handle_, config_, active_url_, /*is_off_the_record=*/false,
      /*is_signed_in=*/false,
      /*browser_identity_matches_aim_identity=*/false);
  input_state_model_->SetPrefService(&pref_service_);
  input_state_model_->SetActiveModel(
      omnibox::ModelMode::MODEL_MODE_UNSPECIFIED);

  // Now they should be enabled initially.
  auto state = input_state_model_->get_state_for_testing();
  EXPECT_THAT(
      state.disabled_tools,
      testing::Not(testing::Contains(omnibox::ToolMode::TOOL_MODE_CANVAS)));
  EXPECT_THAT(
      state.disabled_tools,
      testing::Not(testing::Contains(omnibox::ToolMode::TOOL_MODE_IMAGE_GEN)));
  EXPECT_THAT(state.disabled_models,
              testing::Not(testing::Contains(
                  omnibox::ModelMode::MODEL_MODE_GEMINI_PRO)));

  // Enable Smart Tab Sharing.
  input_state_model_->SetSmartTabSharingActive(true);
  state = input_state_model_->get_state_for_testing();

  // Canvas, Image Gen, and Gemini Pro should now be disabled because they are
  // incompatible with browser tab input.
  EXPECT_THAT(state.disabled_tools,
              testing::Contains(omnibox::ToolMode::TOOL_MODE_CANVAS));
  EXPECT_THAT(state.disabled_tools,
              testing::Contains(omnibox::ToolMode::TOOL_MODE_IMAGE_GEN));
  EXPECT_THAT(state.disabled_models,
              testing::Contains(omnibox::ModelMode::MODEL_MODE_GEMINI_PRO));

  // Disable Smart Tab Sharing.
  input_state_model_->SetSmartTabSharingActive(false);
  state = input_state_model_->get_state_for_testing();

  // They should be enabled again.
  EXPECT_THAT(
      state.disabled_tools,
      testing::Not(testing::Contains(omnibox::ToolMode::TOOL_MODE_CANVAS)));
  EXPECT_THAT(
      state.disabled_tools,
      testing::Not(testing::Contains(omnibox::ToolMode::TOOL_MODE_IMAGE_GEN)));
  EXPECT_THAT(state.disabled_models,
              testing::Not(testing::Contains(
                  omnibox::ModelMode::MODEL_MODE_GEMINI_PRO)));
}

TEST_F(InputStateModelCompatibilityTest,
       IncompatibleToolOrModelDisablesBrowserTabInput) {
  // Set up rule for Canvas to allow Image (not Tab).
  for (auto& tool_config : *config_.mutable_tool_configs()) {
    if (tool_config.tool() == omnibox::ToolMode::TOOL_MODE_CANVAS) {
      auto* rule = tool_config.mutable_rule();
      rule->set_tool(tool_config.tool());
      rule->add_allowed_input_types(omnibox::InputType::INPUT_TYPE_LENS_IMAGE);
      break;
    }
  }

  // Set up rule for Gemini Pro to NOT allow Tab.
  for (auto& model_config : *config_.mutable_model_configs()) {
    if (model_config.model() == omnibox::ModelMode::MODEL_MODE_GEMINI_PRO) {
      auto* rule = model_config.mutable_rule();
      rule->clear_allowed_input_types();
      rule->add_allowed_input_types(omnibox::InputType::INPUT_TYPE_LENS_IMAGE);
      rule->add_allowed_input_types(omnibox::InputType::INPUT_TYPE_LENS_FILE);
      break;
    }
  }

  // Re-create the model with the modified config.
  input_state_model_ = std::make_unique<InputStateModel>(
      session_handle_, config_, active_url_, /*is_off_the_record=*/false,
      /*is_signed_in=*/false,
      /*browser_identity_matches_aim_identity=*/false);
  input_state_model_->SetPrefService(&pref_service_);
  input_state_model_->SetActiveModel(
      omnibox::ModelMode::MODEL_MODE_UNSPECIFIED);

  // Initially, browser tab input should not be disabled.
  auto state = input_state_model_->get_state_for_testing();
  EXPECT_THAT(state.disabled_input_types,
              testing::Not(testing::Contains(
                  omnibox::InputType::INPUT_TYPE_BROWSER_TAB)));

  // Select Canvas.
  input_state_model_->SetActiveTool(omnibox::ToolMode::TOOL_MODE_CANVAS);
  state = input_state_model_->get_state_for_testing();

  // Browser tab input should be disabled.
  EXPECT_THAT(state.disabled_input_types,
              testing::Contains(omnibox::InputType::INPUT_TYPE_BROWSER_TAB));

  // Reset tool.
  input_state_model_->SetActiveTool(omnibox::ToolMode::TOOL_MODE_UNSPECIFIED);
  state = input_state_model_->get_state_for_testing();
  EXPECT_THAT(state.disabled_input_types,
              testing::Not(testing::Contains(
                  omnibox::InputType::INPUT_TYPE_BROWSER_TAB)));

  // Select Gemini Pro.
  input_state_model_->SetActiveModel(omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);
  state = input_state_model_->get_state_for_testing();

  // Browser tab input should be disabled.
  EXPECT_THAT(state.disabled_input_types,
              testing::Contains(omnibox::InputType::INPUT_TYPE_BROWSER_TAB));
}

TEST_F(InputStateModelTest, UpdateModelFromUrl) {
  omnibox::SearchboxConfig config;

  auto* regular_config = config.add_model_configs();
  regular_config->set_model(omnibox::ModelMode::MODEL_MODE_GEMINI_REGULAR);
  regular_config->mutable_rule()->set_model(
      omnibox::ModelMode::MODEL_MODE_GEMINI_REGULAR);

  auto* reg_param = regular_config->add_aim_url_params();
  reg_param->set_param_key("udm");
  reg_param->set_param_value("50");

  auto* pro_config = config.add_model_configs();
  pro_config->set_model(omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);
  pro_config->mutable_rule()->set_model(
      omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);

  auto* pro_param1 = pro_config->add_aim_url_params();
  pro_param1->set_param_key("udm");
  pro_param1->set_param_value("50");
  auto* pro_param2 = pro_config->add_aim_url_params();
  pro_param2->set_param_key("arv");
  pro_param2->set_param_value("1");

  auto* sibling_config = config.add_model_configs();
  sibling_config->set_model(
      omnibox::ModelMode::MODEL_MODE_GEMINI_PRO_AUTOROUTE);
  sibling_config->mutable_rule()->set_model(
      omnibox::ModelMode::MODEL_MODE_GEMINI_PRO_AUTOROUTE);

  auto* sib_param1 = sibling_config->add_aim_url_params();
  sib_param1->set_param_key("udm");
  sib_param1->set_param_value("50");
  auto* sib_param2 = sibling_config->add_aim_url_params();
  sib_param2->set_param_key("xyz");
  sib_param2->set_param_value("1");

  // Initialize with Pro URL.
  GURL pro_url("https://example.com/?udm=50&arv=1");
  input_state_model_ = std::make_unique<InputStateModel>(
      session_handle_, config, pro_url, /*is_off_the_record=*/false,
      /*is_signed_in=*/false,
      /*browser_identity_matches_aim_identity=*/false);

  EXPECT_EQ(input_state_model_->get_state_for_testing().active_model,
            omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);

  // Update with Regular URL.
  GURL regular_url("https://example.com/?udm=50");
  input_state_model_->UpdateStateFromUrl(regular_url);

  EXPECT_EQ(input_state_model_->get_state_for_testing().active_model,
            omnibox::ModelMode::MODEL_MODE_GEMINI_REGULAR);

  // Permutation Reversal: Order of params shouldn't affect match.
  GURL reversed_pro_url("https://example.com/?arv=1&udm=50");
  input_state_model_->UpdateStateFromUrl(reversed_pro_url);
  EXPECT_EQ(input_state_model_->get_state_for_testing().active_model,
            omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);

  // Noise subset: Extra parameters don't break match if required are present.
  GURL noisy_regular_url("https://example.com/?udm=50&noise=x");
  input_state_model_->UpdateStateFromUrl(noisy_regular_url);
  EXPECT_EQ(input_state_model_->get_state_for_testing().active_model,
            omnibox::ModelMode::MODEL_MODE_GEMINI_REGULAR);

  // Sibling ambiguity rank: Both match with count 2. Deterministic precedence
  // (first achieves higher max wins or stable keep).
  GURL ambiguous_url("https://example.com/?udm=50&arv=1&xyz=1");
  input_state_model_->UpdateStateFromUrl(ambiguous_url);
  EXPECT_EQ(input_state_model_->get_state_for_testing().active_model,
            omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);

  // Differentiating sibling specificity: Match sibling rule keys.
  GURL sibling_url("https://example.com/?udm=50&xyz=1");
  input_state_model_->UpdateStateFromUrl(sibling_url);
  EXPECT_EQ(input_state_model_->get_state_for_testing().active_model,
            omnibox::ModelMode::MODEL_MODE_GEMINI_PRO_AUTOROUTE);

  // Default fallback: Missing required keys.
  GURL missing_keys_url("https://example.com/?arv=1");
  input_state_model_->UpdateStateFromUrl(missing_keys_url);
  // Default fallback: No match retains previous active model.
  EXPECT_EQ(input_state_model_->get_state_for_testing().active_model,
            omnibox::ModelMode::MODEL_MODE_GEMINI_PRO_AUTOROUTE);
}
TEST_F(InputStateModelTest, CopyConstructorCopiesAllRelevantFields) {
  omnibox::SearchboxConfig config;
  config.add_input_type_configs()->set_input_type(
      omnibox::InputType::INPUT_TYPE_LENS_IMAGE);
  config.add_input_type_configs()->set_input_type(
      omnibox::InputType::INPUT_TYPE_BROWSER_TAB);

  auto* tool_config = config.add_tool_configs();
  tool_config->set_tool(omnibox::ToolMode::TOOL_MODE_IMAGE_GEN);
  tool_config->mutable_rule()->set_allow_all_input_types(true);

  auto original_model = std::make_unique<InputStateModel>(
      session_handle_, config, active_url_, /*is_off_the_record=*/false,
      /*is_signed_in=*/true,
      /*browser_identity_matches_aim_identity=*/true);
  original_model->Initialize();

  original_model->SetSmartTabSharingActive(true);
  original_model->SetPermanentlyDisabledTools(
      {omnibox::ToolMode::TOOL_MODE_IMAGE_GEN});
  original_model->SetPermanentlyDisabledInputTypes(
      {omnibox::InputType::INPUT_TYPE_LENS_IMAGE});

  EXPECT_TRUE(original_model->IsSmartTabSharingActive());
  EXPECT_THAT(original_model->GetInputState().disabled_tools,
              testing::Contains(omnibox::ToolMode::TOOL_MODE_IMAGE_GEN));
  EXPECT_THAT(original_model->GetInputState().disabled_input_types,
              testing::Contains(omnibox::InputType::INPUT_TYPE_LENS_IMAGE));

  InputStateModel copied_model(*original_model, session_handle_);

  EXPECT_TRUE(copied_model.IsSmartTabSharingActive());
  EXPECT_THAT(copied_model.GetInputState().disabled_tools,
              testing::Contains(omnibox::ToolMode::TOOL_MODE_IMAGE_GEN));
  EXPECT_THAT(copied_model.GetInputState().disabled_input_types,
              testing::Contains(omnibox::InputType::INPUT_TYPE_LENS_IMAGE));

  copied_model.OnContextChanged();

  EXPECT_TRUE(copied_model.IsSmartTabSharingActive());
  EXPECT_THAT(copied_model.GetInputState().disabled_tools,
              testing::Contains(omnibox::ToolMode::TOOL_MODE_IMAGE_GEN));
  EXPECT_THAT(copied_model.GetInputState().disabled_input_types,
              testing::Contains(omnibox::InputType::INPUT_TYPE_LENS_IMAGE));
}

TEST_F(InputStateModelTest, IsConfigPopulated) {
  EXPECT_FALSE(InputStateModel::IsConfigPopulated(nullptr));

  omnibox::SearchboxConfig empty_config;
  EXPECT_FALSE(InputStateModel::IsConfigPopulated(&empty_config));

  omnibox::SearchboxConfig config_with_rules;
  config_with_rules.mutable_rule_set();
  EXPECT_TRUE(InputStateModel::IsConfigPopulated(&config_with_rules));

  omnibox::SearchboxConfig config_with_tools;
  config_with_tools.add_tool_configs();
  EXPECT_TRUE(InputStateModel::IsConfigPopulated(&config_with_tools));

  omnibox::SearchboxConfig config_with_models;
  config_with_models.add_model_configs();
  EXPECT_TRUE(InputStateModel::IsConfigPopulated(&config_with_models));

  omnibox::SearchboxConfig config_with_input_types;
  config_with_input_types.add_input_type_configs();
  EXPECT_TRUE(InputStateModel::IsConfigPopulated(&config_with_input_types));
}

TEST_F(InputStateModelTest, HasValidConfig) {
  // Empty config -> has_valid_config() should be false.
  omnibox::SearchboxConfig empty_config;
  auto model_without_config = std::make_unique<InputStateModel>(
      session_handle_, empty_config, active_url_, /*is_off_the_record=*/false,
      /*is_signed_in=*/false,
      /*browser_identity_matches_aim_identity=*/false);
  EXPECT_FALSE(model_without_config->has_valid_config());

  // Config with rule_set -> has_valid_config() should be true.
  omnibox::SearchboxConfig valid_config;
  valid_config.mutable_rule_set();
  auto model_with_config = std::make_unique<InputStateModel>(
      session_handle_, valid_config, active_url_, /*is_off_the_record=*/false,
      /*is_signed_in=*/false,
      /*browser_identity_matches_aim_identity=*/false);
  EXPECT_TRUE(model_with_config->has_valid_config());

  // Copy constructor preserves has_valid_config().
  InputStateModel copied_empty(*model_without_config, session_handle_);
  EXPECT_FALSE(copied_empty.has_valid_config());

  InputStateModel copied_valid(*model_with_config, session_handle_);
  EXPECT_TRUE(copied_valid.has_valid_config());
}

TEST_F(InputStateModelTest, UpdateConfig) {
  omnibox::SearchboxConfig empty_config;
  auto model = std::make_unique<InputStateModel>(
      session_handle_, empty_config, active_url_, /*is_off_the_record=*/false,
      /*is_signed_in=*/false,
      /*browser_identity_matches_aim_identity=*/false);
  EXPECT_FALSE(model->has_valid_config());
  EXPECT_TRUE(model->GetInputState().allowed_models.empty());

  int notify_count = 0;
  base::CallbackListSubscription subscription =
      model->Subscribe(base::BindRepeating(
          [](int* count, const InputState&) { (*count)++; }, &notify_count));

  // Updating with another empty config should return false and not notify.
  EXPECT_FALSE(model->UpdateConfig(empty_config));
  EXPECT_EQ(0, notify_count);
  EXPECT_FALSE(model->has_valid_config());

  // Updating with a populated config should populate models and notify.
  omnibox::SearchboxConfig populated_config;
  populated_config.mutable_rule_set();
  auto* model_config = populated_config.add_model_configs();
  model_config->set_model(omnibox::ModelMode::MODEL_MODE_GEMINI_REGULAR);
  auto* tool_config = populated_config.add_tool_configs();
  tool_config->set_tool(omnibox::ToolMode::TOOL_MODE_CANVAS);

  EXPECT_TRUE(model->UpdateConfig(populated_config));
  EXPECT_EQ(1, notify_count);
  EXPECT_TRUE(model->has_valid_config());
  EXPECT_THAT(
      model->GetInputState().allowed_models,
      testing::ElementsAre(omnibox::ModelMode::MODEL_MODE_GEMINI_REGULAR));
  EXPECT_THAT(model->GetInputState().allowed_tools,
              testing::ElementsAre(omnibox::ToolMode::TOOL_MODE_CANVAS));

  // Updating with an identical config should be a no-op and not notify again.
  EXPECT_FALSE(model->UpdateConfig(populated_config));
  EXPECT_EQ(1, notify_count);

  // Updating with a modified config should succeed and notify again.
  auto* model_config_2 = populated_config.add_model_configs();
  model_config_2->set_model(omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);

  EXPECT_TRUE(model->UpdateConfig(populated_config));
  EXPECT_EQ(2, notify_count);
  EXPECT_THAT(
      model->GetInputState().allowed_models,
      testing::ElementsAre(omnibox::ModelMode::MODEL_MODE_GEMINI_REGULAR,
                           omnibox::ModelMode::MODEL_MODE_GEMINI_PRO));
}

TEST_F(InputStateModelTest, SetLensCrop_AddsCropAndNotifies) {
  int notify_count = 0;
  auto subscription = input_state_model_->Subscribe(base::BindRepeating(
      [](int* count, const omnibox::InputState&) { (*count)++; },
      &notify_count));

  input_state_model_->SetLensCrop("data:image/png;base64,abc");
  EXPECT_EQ(1, notify_count);
  EXPECT_EQ("data:image/png;base64,abc", input_state_model_->GetLensCrop());
  ASSERT_TRUE(input_state_model_->lens_crop().has_value());
  EXPECT_EQ("data:image/png;base64,abc",
            input_state_model_->lens_crop()->data_uri);
}

TEST_F(InputStateModelTest, SetLensCrop_ReplaceSemantics) {
  int notify_count = 0;
  auto subscription = input_state_model_->Subscribe(base::BindRepeating(
      [](int* count, const omnibox::InputState&) { (*count)++; },
      &notify_count));

  input_state_model_->SetLensCrop("data:image/png;base64,first");
  EXPECT_EQ(1, notify_count);
  EXPECT_EQ("data:image/png;base64,first", input_state_model_->GetLensCrop());

  // Setting a second crop replaces the first (only ever one region crop).
  input_state_model_->SetLensCrop("data:image/png;base64,second");
  EXPECT_EQ(2, notify_count);
  EXPECT_EQ("data:image/png;base64,second", input_state_model_->GetLensCrop());
  ASSERT_TRUE(input_state_model_->lens_crop().has_value());
  EXPECT_EQ("data:image/png;base64,second",
            input_state_model_->lens_crop()->data_uri);
}

TEST_F(InputStateModelTest, RemoveLensCrop_RemovesAndNotifies) {
  input_state_model_->SetLensCrop("data:image/png;base64,abc");
  EXPECT_TRUE(input_state_model_->GetLensCrop().has_value());

  int notify_count = 0;
  auto subscription = input_state_model_->Subscribe(base::BindRepeating(
      [](int* count, const omnibox::InputState&) { (*count)++; },
      &notify_count));

  input_state_model_->RemoveLensCrop();
  EXPECT_EQ(1, notify_count);
  EXPECT_EQ(std::nullopt, input_state_model_->GetLensCrop());
  EXPECT_FALSE(input_state_model_->lens_crop().has_value());

  // Removing when already empty does not notify.
  input_state_model_->RemoveLensCrop();
  EXPECT_EQ(1, notify_count);
}


TEST_F(InputStateModelTest, CopyConstructorPreservesLensCrops) {
  input_state_model_->SetLensCrop("data:image/png;base64,preserved");

  MockContextualSearchSessionHandle new_session_handle;
  auto new_controller =
      std::make_unique<MockContextualSearchContextController>();
  ON_CALL(new_session_handle, GetController())
      .WillByDefault(testing::Return(new_controller.get()));
  ON_CALL(*new_controller, GetFileInfoList())
      .WillByDefault(testing::Return(empty_file_info_list_));

  InputStateModel copy(*input_state_model_, new_session_handle);
  EXPECT_EQ("data:image/png;base64,preserved", copy.GetLensCrop());
  ASSERT_TRUE(copy.lens_crop().has_value());
  EXPECT_EQ("data:image/png;base64,preserved", copy.lens_crop()->data_uri);
}

TEST_F(InputStateModelTest, SetIdentityStateUpdatesAllowedInputTypes) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({omnibox::kComposeboxDriveContextMenuOption},
                                {});

  omnibox::SearchboxConfig config;
  config.add_input_type_configs()->set_input_type(
      omnibox::InputType::INPUT_TYPE_DRIVE);

  auto model = std::make_unique<InputStateModel>(
      session_handle_, config, GURL("https://www.google.com"),
      /*is_off_the_record=*/false, /*is_signed_in=*/false,
      /*browser_identity_matches_aim_identity=*/false);

  EXPECT_THAT(
      model->GetInputState().allowed_input_types,
      testing::Not(testing::Contains(omnibox::InputType::INPUT_TYPE_DRIVE)));

  model->SetIdentityState(/*is_signed_in=*/true,
                          /*browser_identity_matches_aim_identity=*/true);
  EXPECT_THAT(model->GetInputState().allowed_input_types,
              testing::Contains(omnibox::InputType::INPUT_TYPE_DRIVE));

  model->SetIdentityState(/*is_signed_in=*/false,
                          /*browser_identity_matches_aim_identity=*/false);
  EXPECT_THAT(
      model->GetInputState().allowed_input_types,
      testing::Not(testing::Contains(omnibox::InputType::INPUT_TYPE_DRIVE)));
}

TEST_F(InputStateModelTest, SetDrivePickerAvailableUpdatesAllowedInputTypes) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({omnibox::kComposeboxDriveContextMenuOption},
                                {});

  omnibox::SearchboxConfig config;
  config.add_input_type_configs()->set_input_type(
      omnibox::InputType::INPUT_TYPE_DRIVE);

  auto model = std::make_unique<InputStateModel>(
      session_handle_, config, GURL("https://www.google.com"),
      /*is_off_the_record=*/false, /*is_signed_in=*/true,
      /*browser_identity_matches_aim_identity=*/true);

  EXPECT_THAT(model->GetInputState().allowed_input_types,
              testing::Contains(omnibox::InputType::INPUT_TYPE_DRIVE));

  model->SetDrivePickerAvailable(false);
  EXPECT_THAT(
      model->GetInputState().allowed_input_types,
      testing::Not(testing::Contains(omnibox::InputType::INPUT_TYPE_DRIVE)));

  model->SetDrivePickerAvailable(true);
  EXPECT_THAT(model->GetInputState().allowed_input_types,
              testing::Contains(omnibox::InputType::INPUT_TYPE_DRIVE));
}

TEST_F(InputStateModelTest, UpdatesSessionHandleCurrentUrl) {
  omnibox::SearchboxConfig config;
  GURL initial_url("https://www.google.com/search?q=initial&authuser=1");
  auto model = std::make_unique<InputStateModel>(
      session_handle_, config, initial_url, /*is_off_the_record=*/false,
      /*is_signed_in=*/true,
      /*browser_identity_matches_aim_identity=*/true);
  EXPECT_EQ(session_handle_.current_url(), initial_url);

  GURL updated_url("https://www.google.com/search?q=updated&authuser=1");
  model->UpdateStateFromUrl(updated_url);
  EXPECT_EQ(session_handle_.current_url(), updated_url);

  MockContextualSearchSessionHandle new_session_handle;
  auto new_controller =
      std::make_unique<MockContextualSearchContextController>();
  ON_CALL(new_session_handle, GetController())
      .WillByDefault(testing::Return(new_controller.get()));
  ON_CALL(*new_controller, GetFileInfoList())
      .WillByDefault(testing::Return(empty_file_info_list_));

  InputStateModel copy(*model, new_session_handle);
  EXPECT_EQ(new_session_handle.current_url(), updated_url);
}

TEST_F(InputStateModelTest, WillFulfillInAimDefaultsToTrue) {
  EXPECT_TRUE(input_state_model_->GetInputState().will_fulfill_in_aim);
}

class InputStateModelDynamicAimTest : public InputStateModelTest {
 protected:
  void SetUp() override {
    InputStateModelTest::SetUp();
    config_.mutable_rule_set();
    AddModel(omnibox::ModelMode::MODEL_MODE_GEMINI_REGULAR, "udm", "50");
    AddTool(omnibox::ToolMode::TOOL_MODE_IMAGE_GEN, "imgn", "1");
    AddTool(omnibox::ToolMode::TOOL_MODE_CANVAS, "udm", "50");
    input_state_model_ = std::make_unique<InputStateModel>(
        session_handle_, config_, active_url_, /*is_off_the_record=*/false,
        /*is_signed_in=*/false,
        /*browser_identity_matches_aim_identity=*/false);
  }

  void AddModel(omnibox::ModelMode model, const char* key, const char* value) {
    auto* config = config_.add_model_configs();
    config->set_model(model);
    auto* param = config->add_aim_url_params();
    param->set_param_key(key);
    param->set_param_value(value);
  }

  void AddTool(omnibox::ToolMode tool, const char* key, const char* value) {
    auto* config = config_.add_tool_configs();
    config->set_tool(tool);
    auto* param = config->add_aim_url_params();
    param->set_param_key(key);
    param->set_param_value(value);
  }

  // Attaches `images` images and `tabs` tabs.
  void SetInputs(int images, int tabs = 0) {
    std::vector<FileInfo> files;
    for (int i = 0; i < images; ++i) {
      FileInfo info;
      info.mime_type = lens::MimeType::kImage;
      info.mime_type_string = "image/png";
      files.push_back(std::move(info));
    }
    for (int i = 0; i < tabs; ++i) {
      FileInfo info;
      info.tab_url = GURL("https://example.com");
      files.push_back(std::move(info));
    }
    ON_CALL(session_handle_, GetUploadedContextFileInfos())
        .WillByDefault(testing::Return(files));
    input_state_model_->OnContextChanged();
  }

  bool WillFulfillInAim() {
    return input_state_model_->GetInputState().will_fulfill_in_aim;
  }
  omnibox::ModelKey ActiveModel() {
    return input_state_model_->GetInputState().active_model;
  }
};

TEST_F(InputStateModelDynamicAimTest, DisabledKeepsAimBehavior) {
  EXPECT_TRUE(WillFulfillInAim());
  input_state_model_->SetActiveTool(omnibox::ToolMode::TOOL_MODE_IMAGE_GEN);
  SetInputs(/*images=*/1);
  EXPECT_TRUE(WillFulfillInAim());
}

TEST_F(InputStateModelDynamicAimTest, EnableRoutesToSrpWithoutModel) {
  // A model set before opting in doesn't count as entering AI Mode.
  input_state_model_->SetActiveModel(
      omnibox::ModelMode::MODEL_MODE_GEMINI_REGULAR);

  base::MockCallback<InputStateModel::Subscriber> subscriber;
  auto subscription = input_state_model_->Subscribe(subscriber.Get());
  EXPECT_CALL(subscriber,
              Run(testing::Field(&InputState::will_fulfill_in_aim, false)));
  input_state_model_->EnableDynamicAimFulfillment();
  EXPECT_FALSE(WillFulfillInAim());
  EXPECT_EQ(ActiveModel(), omnibox::ModelMode::MODEL_MODE_UNSPECIFIED);

  // A config refresh keeps "no model".
  AddModel(omnibox::ModelMode::MODEL_MODE_GEMINI_PRO, "nem", "143");
  EXPECT_CALL(subscriber, Run).Times(testing::AnyNumber());
  input_state_model_->UpdateConfig(config_);
  EXPECT_EQ(ActiveModel(), omnibox::ModelMode::MODEL_MODE_UNSPECIFIED);
}

TEST_F(InputStateModelDynamicAimTest, AimModeStaysOnUntilModelCleared) {
  input_state_model_->EnableDynamicAimFulfillment();

  input_state_model_->SetActiveTool(omnibox::ToolMode::TOOL_MODE_IMAGE_GEN);
  EXPECT_FALSE(WillFulfillInAim());

  // Canvas goes to AIM and shows the default model...
  input_state_model_->SetActiveTool(omnibox::ToolMode::TOOL_MODE_CANVAS);
  EXPECT_TRUE(WillFulfillInAim());
  EXPECT_EQ(ActiveModel(), omnibox::ModelMode::MODEL_MODE_GEMINI_REGULAR);
  // ...and stays in AIM after Canvas is removed and through a config refresh.
  input_state_model_->SetActiveTool(omnibox::ToolMode::TOOL_MODE_UNSPECIFIED);
  EXPECT_TRUE(WillFulfillInAim());
  AddModel(omnibox::ModelMode::MODEL_MODE_GEMINI_PRO, "nem", "143");
  input_state_model_->UpdateConfig(config_);
  EXPECT_TRUE(WillFulfillInAim());
  EXPECT_EQ(ActiveModel(), omnibox::ModelMode::MODEL_MODE_GEMINI_REGULAR);

  // Clearing the model (e.g. on close) leaves AI Mode.
  input_state_model_->SetActiveModel(
      omnibox::ModelMode::MODEL_MODE_UNSPECIFIED);
  EXPECT_FALSE(WillFulfillInAim());
  EXPECT_EQ(ActiveModel(), omnibox::ModelMode::MODEL_MODE_UNSPECIFIED);

  // Picking a model enters AI Mode too.
  input_state_model_->SetActiveModel(
      omnibox::ModelMode::MODEL_MODE_GEMINI_REGULAR);
  EXPECT_TRUE(WillFulfillInAim());
}

TEST_F(InputStateModelDynamicAimTest, AttachmentsRouteByMode) {
  input_state_model_->EnableDynamicAimFulfillment();

  // Default mode (single image).
  SetInputs(/*images=*/1);
  EXPECT_FALSE(WillFulfillInAim());
  EXPECT_EQ(ActiveModel(), omnibox::ModelMode::MODEL_MODE_UNSPECIFIED);

  // Two images go to AIM and show the default model; removing one stays in
  // AIM.
  SetInputs(/*images=*/2);
  EXPECT_TRUE(WillFulfillInAim());
  EXPECT_EQ(ActiveModel(), omnibox::ModelMode::MODEL_MODE_GEMINI_REGULAR);
  SetInputs(/*images=*/1);
  EXPECT_TRUE(WillFulfillInAim());

  // Tabs always go to AIM, even right after the model is cleared.
  SetInputs(/*images=*/0, /*tabs=*/1);
  input_state_model_->SetActiveModel(
      omnibox::ModelMode::MODEL_MODE_UNSPECIFIED);
  EXPECT_TRUE(WillFulfillInAim());
}

// Create Images with an image follows the SRP input mode and doesn't enter AI
// Mode.
TEST_F(InputStateModelDynamicAimTest, ImageGenWithImageStaysOnSrp) {
  input_state_model_->EnableDynamicAimFulfillment();
  input_state_model_->SetActiveTool(omnibox::ToolMode::TOOL_MODE_IMAGE_GEN);

  // Default mode (single image).
  SetInputs(/*images=*/1);
  EXPECT_FALSE(WillFulfillInAim());
  EXPECT_EQ(ActiveModel(), omnibox::ModelMode::MODEL_MODE_UNSPECIFIED);
  EXPECT_EQ(input_state_model_->GetFulfillmentDecision().url_params,
            (UrlParams{{"imgn", "1"}}));

  // Removing the image stays on SRP.
  SetInputs(/*images=*/0);
  EXPECT_FALSE(WillFulfillInAim());
  EXPECT_EQ(ActiveModel(), omnibox::ModelMode::MODEL_MODE_UNSPECIFIED);

  // Two images aren't allowed on SRP, so they go to AIM.
  SetInputs(/*images=*/2);
  EXPECT_TRUE(WillFulfillInAim());
  EXPECT_EQ(ActiveModel(), omnibox::ModelMode::MODEL_MODE_GEMINI_REGULAR);
}

// Tests that attachments the SRP input mode allows can go to SRP even while
// the composition is in AI Mode.
TEST_F(InputStateModelDynamicAimTest, CanAttachmentsGoToSrpIgnoresAiMode) {
  input_state_model_->EnableDynamicAimFulfillment();
  SetInputs(/*images=*/1);

  input_state_model_->SetActiveModel(
      omnibox::ModelMode::MODEL_MODE_GEMINI_REGULAR);

  EXPECT_TRUE(WillFulfillInAim());
  EXPECT_TRUE(input_state_model_->CanAttachmentsGoToSrp());
}

// Tests that attachments the SRP input mode doesn't allow can't go to SRP.
TEST_F(InputStateModelDynamicAimTest, CanAttachmentsGoToSrpFollowsInputMode) {
  input_state_model_->EnableDynamicAimFulfillment();

  SetInputs(/*images=*/2);
  EXPECT_FALSE(input_state_model_->CanAttachmentsGoToSrp());

  SetInputs(/*images=*/0, /*tabs=*/1);
  EXPECT_FALSE(input_state_model_->CanAttachmentsGoToSrp());
}

// Tests that attachments can't go to SRP without dynamic AIM fulfillment, even
// those the SRP input mode allows.
TEST_F(InputStateModelDynamicAimTest,
       CanAttachmentsGoToSrpFalseWithoutDynamicAimFulfillment) {
  SetInputs(/*images=*/1);

  EXPECT_FALSE(input_state_model_->CanAttachmentsGoToSrp());
}

TEST_F(InputStateModelDynamicAimTest, ServerSrpInputModeUsedByDefault) {
  input_state_model_->EnableDynamicAimFulfillment();

  // When server mode is unset, falls back to the hardcoded default
  // (single_image), so 2 images go to AIM.
  SetInputs(/*images=*/2);
  EXPECT_TRUE(WillFulfillInAim());

  // With use_server_input_rules enabled by default, server mode kMultiImage
  // is used and keeps 2 images on SRP once AI Mode is cleared.
  input_state_model_->SetServerSrpInputMode(SrpInputMode::kMultiImage);
  EXPECT_EQ(input_state_model_->server_srp_input_mode(),
            SrpInputMode::kMultiImage);
  input_state_model_->SetActiveModel(
      omnibox::ModelMode::MODEL_MODE_UNSPECIFIED);
  EXPECT_FALSE(WillFulfillInAim());
  EXPECT_EQ(ActiveModel(), omnibox::ModelMode::MODEL_MODE_UNSPECIFIED);

  // Changing server mode to kSingleImage flips 2 images to AIM.
  input_state_model_->SetServerSrpInputMode(SrpInputMode::kSingleImage);
  EXPECT_TRUE(WillFulfillInAim());

  // If server mode is cleared (std::nullopt), falls back to Finch/hardcoded
  // mode (single_image).
  input_state_model_->SetServerSrpInputMode(std::nullopt);
  input_state_model_->SetActiveModel(
      omnibox::ModelMode::MODEL_MODE_UNSPECIFIED);
  EXPECT_TRUE(WillFulfillInAim());

  // If server mode is unset while Finch srp_input_mode is set, falls back to
  // the Finch srp_input_mode param.
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeatureWithParameters(
        omnibox::kDynamicAimFulfillment, {{"srp_input_mode", "multi_image"}});
    input_state_model_->SetActiveModel(
        omnibox::ModelMode::MODEL_MODE_UNSPECIFIED);
    EXPECT_FALSE(WillFulfillInAim());
  }

  // When use_server_input_rules is explicitly disabled, server mode is ignored.
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      omnibox::kDynamicAimFulfillment, {{"use_server_input_rules", "false"}});
  input_state_model_->SetServerSrpInputMode(SrpInputMode::kMultiImage);
  input_state_model_->SetActiveModel(
      omnibox::ModelMode::MODEL_MODE_UNSPECIFIED);
  EXPECT_TRUE(WillFulfillInAim());
}

// Before the first server config, queries go to AI Mode without entering it.
TEST_F(InputStateModelDynamicAimTest, ColdStartDoesNotEnterAimMode) {
  input_state_model_ = std::make_unique<InputStateModel>(
      session_handle_, omnibox::SearchboxConfig(), active_url_,
      /*is_off_the_record=*/false, /*is_signed_in=*/false,
      /*browser_identity_matches_aim_identity=*/false);
  input_state_model_->EnableDynamicAimFulfillment();
  EXPECT_TRUE(WillFulfillInAim());

  input_state_model_->UpdateConfig(config_);
  EXPECT_FALSE(WillFulfillInAim());
  EXPECT_EQ(ActiveModel(), omnibox::ModelMode::MODEL_MODE_UNSPECIFIED);
}

// Entering AI Mode before the model opts in or has its models shows the default
// model once it does.
TEST_F(InputStateModelDynamicAimTest, EnterAimModeShowsDefaultModel) {
  input_state_model_ = std::make_unique<InputStateModel>(
      session_handle_, omnibox::SearchboxConfig(), active_url_,
      /*is_off_the_record=*/false, /*is_signed_in=*/false,
      /*browser_identity_matches_aim_identity=*/false);
  input_state_model_->EnterAimMode();
  input_state_model_->EnableDynamicAimFulfillment();
  input_state_model_->UpdateConfig(config_);
  EXPECT_TRUE(WillFulfillInAim());
  EXPECT_EQ(ActiveModel(), omnibox::ModelMode::MODEL_MODE_GEMINI_REGULAR);

  // Clearing the model (e.g. on close) leaves AI Mode.
  input_state_model_->SetActiveModel(
      omnibox::ModelMode::MODEL_MODE_UNSPECIFIED);
  EXPECT_FALSE(WillFulfillInAim());
}

// With no model shown, the default model's rule limits tools, since routing
// picks that model if a tool switches the query to AI Mode.
TEST_F(InputStateModelDynamicAimTest, DefaultModelRuleLimitsToolsWithoutModel) {
  auto* model_rule = config_.mutable_model_configs(0)->mutable_rule();
  model_rule->set_model(omnibox::ModelMode::MODEL_MODE_GEMINI_REGULAR);
  model_rule->add_allowed_tools(omnibox::ToolMode::TOOL_MODE_IMAGE_GEN);
  model_rule->set_allow_all_input_types(true);
  for (auto& tool_config : *config_.mutable_tool_configs()) {
    tool_config.mutable_rule()->set_tool(tool_config.tool());
    tool_config.mutable_rule()->set_allow_all_input_types(true);
  }
  input_state_model_->UpdateConfig(config_);
  input_state_model_->EnableDynamicAimFulfillment();

  ASSERT_EQ(ActiveModel(), omnibox::ModelMode::MODEL_MODE_UNSPECIFIED);
  EXPECT_THAT(input_state_model_->GetInputState().disabled_tools,
              testing::ElementsAre(omnibox::ToolMode::TOOL_MODE_CANVAS));
}

// The copy made for the next surface doesn't keep the opt-in.
TEST_F(InputStateModelDynamicAimTest, CopyDoesNotKeepOptIn) {
  input_state_model_->EnableDynamicAimFulfillment();
  ASSERT_FALSE(WillFulfillInAim());

  InputStateModel copy(*input_state_model_, session_handle_);
  EXPECT_FALSE(copy.dynamic_aim_fulfillment_enabled());
  EXPECT_TRUE(copy.GetInputState().will_fulfill_in_aim);
}

class InputStateModelHintTextTest : public InputStateModelTest {
 protected:
  static constexpr char kHintText[] = "What's on your mind?";
  static constexpr char kPersonalizedHintText[] =
      "Hi Camille, what's on your mind?";

  void SetUp() override {
    InputStateModelTest::SetUp();
    config_.mutable_rule_set();
    config_.set_hint_text(kHintText);
    config_.set_personalized_hint_text(kPersonalizedHintText);
  }

  std::unique_ptr<InputStateModel> CreateModel(
      bool is_off_the_record,
      bool is_signed_in,
      bool browser_identity_matches_aim_identity) {
    return std::make_unique<InputStateModel>(
        session_handle_, config_, active_url_, is_off_the_record, is_signed_in,
        browser_identity_matches_aim_identity);
  }
};

TEST_F(InputStateModelHintTextTest,
       UsesPersonalizedHintTextWhenIdentityMatches) {
  base::test::ScopedFeatureList feature_list(
      omnibox::kComposeboxPersonalizedHintText);

  std::unique_ptr<InputStateModel> model = CreateModel(
      /*is_off_the_record=*/false, /*is_signed_in=*/true,
      /*browser_identity_matches_aim_identity=*/true);
  EXPECT_EQ(kPersonalizedHintText, model->GetInputState().hint_text);

  InputStateModel copied_model(*model, session_handle_);
  EXPECT_EQ(kPersonalizedHintText, copied_model.GetInputState().hint_text);
}

TEST_F(InputStateModelHintTextTest,
       UsesDefaultHintTextWhenIdentityMismatchOrSignedOutOrOffTheRecord) {
  base::test::ScopedFeatureList feature_list(
      omnibox::kComposeboxPersonalizedHintText);

  EXPECT_EQ(kHintText,
            CreateModel(/*is_off_the_record=*/false, /*is_signed_in=*/true,
                        /*browser_identity_matches_aim_identity=*/false)
                ->GetInputState()
                .hint_text);
  EXPECT_EQ(kHintText,
            CreateModel(/*is_off_the_record=*/false, /*is_signed_in=*/false,
                        /*browser_identity_matches_aim_identity=*/false)
                ->GetInputState()
                .hint_text);
  EXPECT_EQ(kHintText,
            CreateModel(/*is_off_the_record=*/true, /*is_signed_in=*/true,
                        /*browser_identity_matches_aim_identity=*/true)
                ->GetInputState()
                .hint_text);
}

TEST_F(InputStateModelHintTextTest,
       UsesDefaultHintTextWhenPersonalizedHintTextIsEmpty) {
  base::test::ScopedFeatureList feature_list(
      omnibox::kComposeboxPersonalizedHintText);
  config_.clear_personalized_hint_text();

  std::unique_ptr<InputStateModel> model = CreateModel(
      /*is_off_the_record=*/false, /*is_signed_in=*/true,
      /*browser_identity_matches_aim_identity=*/true);
  EXPECT_EQ(kHintText, model->GetInputState().hint_text);
}

TEST_F(InputStateModelHintTextTest, UsesDefaultHintTextWhenFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(omnibox::kComposeboxPersonalizedHintText);

  std::unique_ptr<InputStateModel> model = CreateModel(
      /*is_off_the_record=*/false, /*is_signed_in=*/true,
      /*browser_identity_matches_aim_identity=*/true);
  EXPECT_EQ(kHintText, model->GetInputState().hint_text);
}

TEST_F(InputStateModelHintTextTest,
       SetIdentityStateUpdatesHintTextAndNotifiesSubscribers) {
  base::test::ScopedFeatureList feature_list(
      omnibox::kComposeboxPersonalizedHintText);

  std::unique_ptr<InputStateModel> model = CreateModel(
      /*is_off_the_record=*/false, /*is_signed_in=*/false,
      /*browser_identity_matches_aim_identity=*/false);
  EXPECT_EQ(kHintText, model->GetInputState().hint_text);

  int notify_count = 0;
  std::string last_notified_hint_text;
  auto subscription = model->Subscribe(base::BindRepeating(
      [](int* count, std::string* last_hint, const InputState& state) {
        (*count)++;
        *last_hint = state.hint_text;
      },
      &notify_count, &last_notified_hint_text));

  model->SetIdentityState(/*is_signed_in=*/true,
                          /*browser_identity_matches_aim_identity=*/true);
  EXPECT_EQ(1, notify_count);
  EXPECT_EQ(kPersonalizedHintText, last_notified_hint_text);

  model->SetIdentityState(/*is_signed_in=*/true,
                          /*browser_identity_matches_aim_identity=*/false);
  EXPECT_EQ(2, notify_count);
  EXPECT_EQ(kHintText, last_notified_hint_text);
}

TEST_F(InputStateModelHintTextTest, UpdateConfigUpdatesPersonalizedHintText) {
  base::test::ScopedFeatureList feature_list(
      omnibox::kComposeboxPersonalizedHintText);

  std::unique_ptr<InputStateModel> model = CreateModel(
      /*is_off_the_record=*/false, /*is_signed_in=*/true,
      /*browser_identity_matches_aim_identity=*/true);
  ASSERT_EQ(kPersonalizedHintText, model->GetInputState().hint_text);

  config_.set_personalized_hint_text("Hi Alex, what's on your mind?");
  EXPECT_TRUE(model->UpdateConfig(config_));
  EXPECT_EQ("Hi Alex, what's on your mind?", model->GetInputState().hint_text);
}

TEST_F(InputStateModelDynamicAimTest,
       DisableActiveModelSelectionPreservesModel) {
  AddModel(omnibox::ModelMode::MODEL_MODE_GEMINI_PRO, "nem", "143");
  auto* deep_search_config = config_.add_tool_configs();
  deep_search_config->set_tool(omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH);
  deep_search_config->set_disable_active_model_selection(true);
  auto* deep_search_param = deep_search_config->add_aim_url_params();
  deep_search_param->set_param_key("tool_param");
  deep_search_param->set_param_value("1");
  auto* deep_search_udm = deep_search_config->add_aim_url_params();
  deep_search_udm->set_param_key("udm");
  deep_search_udm->set_param_value("50");
  input_state_model_->UpdateConfig(config_);
  input_state_model_->EnableDynamicAimFulfillment();

  input_state_model_->SetActiveModel(omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);
  ASSERT_TRUE(WillFulfillInAim());
  ASSERT_EQ(ActiveModel(), omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);

  // Selecting the tool omits `nem=143` while preserving `active_model`.
  input_state_model_->SetActiveTool(omnibox::ToolMode::TOOL_MODE_DEEP_SEARCH);
  EXPECT_TRUE(WillFulfillInAim());
  EXPECT_EQ(ActiveModel(), omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);
  EXPECT_THAT(input_state_model_->GetAdditionalQueryParams(),
              testing::UnorderedElementsAre(testing::Pair("tool_param", "1"),
                                            testing::Pair("udm", "50")));

  // Clearing the tool keeps `active_model` and restores `nem=143`.
  input_state_model_->SetActiveTool(omnibox::ToolMode::TOOL_MODE_UNSPECIFIED);
  EXPECT_TRUE(WillFulfillInAim());
  EXPECT_EQ(ActiveModel(), omnibox::ModelMode::MODEL_MODE_GEMINI_PRO);
  EXPECT_THAT(input_state_model_->GetAdditionalQueryParams(),
              testing::UnorderedElementsAre(testing::Pair("nem", "143")));
}

// The submit decision matches the routing, with the tool and model params.
TEST_F(InputStateModelDynamicAimTest, GetFulfillmentDecision) {
  input_state_model_->SetActiveTool(omnibox::ToolMode::TOOL_MODE_IMAGE_GEN);

  // Not opted in: AIM with today's params.
  FulfillmentDecision decision = input_state_model_->GetFulfillmentDecision();
  EXPECT_TRUE(decision.will_fulfill_in_aim);
  EXPECT_EQ(decision.url_params,
            input_state_model_->GetAdditionalQueryParams());

  // Opted in: Create Images goes to SRP with only its own params.
  input_state_model_->EnableDynamicAimFulfillment();
  decision = input_state_model_->GetFulfillmentDecision();
  EXPECT_FALSE(decision.will_fulfill_in_aim);
  EXPECT_EQ(decision.url_params, (UrlParams{{"imgn", "1"}}));

  // Canvas goes to AIM.
  input_state_model_->SetActiveTool(omnibox::ToolMode::TOOL_MODE_CANVAS);
  decision = input_state_model_->GetFulfillmentDecision();
  EXPECT_TRUE(decision.will_fulfill_in_aim);
  EXPECT_EQ(decision.url_params, (UrlParams{{"udm", "50"}}));
}

TEST_F(InputStateModelTest, UpdateConfig_PopulatedToEmptyClearsState) {
  omnibox::SearchboxConfig populated_config;
  populated_config.mutable_rule_set();
  populated_config.add_model_configs()->set_model(
      omnibox::ModelMode::MODEL_MODE_GEMINI_REGULAR);
  populated_config.add_tool_configs()->set_tool(
      omnibox::ToolMode::TOOL_MODE_CANVAS);

  auto model = std::make_unique<InputStateModel>(
      session_handle_, populated_config, active_url_,
      /*is_off_the_record=*/false, /*is_signed_in=*/false,
      /*browser_identity_matches_aim_identity=*/false);
  model->SetActiveTool(omnibox::ToolMode::TOOL_MODE_CANVAS);
  ASSERT_TRUE(model->has_valid_config());
  ASSERT_EQ(model->GetInputState().active_tool,
            omnibox::ToolMode::TOOL_MODE_CANVAS);

  int notify_count = 0;
  base::CallbackListSubscription subscription =
      model->Subscribe(base::BindRepeating(
          [](int* count, const InputState&) { (*count)++; }, &notify_count));

  // Transitioning from populated to empty clears tools and models.
  omnibox::SearchboxConfig empty_config;
  EXPECT_TRUE(model->UpdateConfig(empty_config));
  EXPECT_EQ(1, notify_count);
  EXPECT_FALSE(model->has_valid_config());
  EXPECT_TRUE(model->GetInputState().allowed_tools.empty());
  EXPECT_TRUE(model->GetInputState().allowed_models.empty());
  EXPECT_EQ(model->GetInputState().active_tool,
            omnibox::ToolMode::TOOL_MODE_UNSPECIFIED);
  EXPECT_EQ(model->GetInputState().active_model,
            omnibox::ModelMode::MODEL_MODE_UNSPECIFIED);

  // A subsequent empty to empty update remains a no-op.
  EXPECT_FALSE(model->UpdateConfig(empty_config));
  EXPECT_EQ(1, notify_count);
}

// Regression test for crbug.com/487733624: verifies `image_gen_upload_active`
// stays synchronized with uploaded image context changes via
// `OnContextChanged()` when `TOOL_MODE_IMAGE_GEN` is active.
TEST_F(InputStateModelTest, Regression_Bug487733624_ImageGenUploadActiveSync) {
  omnibox::SearchboxConfig config;
  auto* rule_set = config.mutable_rule_set();
  rule_set->add_allowed_tools(omnibox::ToolMode::TOOL_MODE_IMAGE_GEN);

  input_state_model_ = std::make_unique<InputStateModel>(
      session_handle_, config, active_url_, /*is_off_the_record=*/false,
      /*is_signed_in=*/false,
      /*browser_identity_matches_aim_identity=*/false);
  input_state_model_->SetActiveTool(omnibox::ToolMode::TOOL_MODE_IMAGE_GEN);

  // Initially no images, so image_gen_upload_active should be false.
  EXPECT_FALSE(
      input_state_model_->get_state_for_testing().image_gen_upload_active);

  // Simulate adding an image and trigger OnContextChanged.
  std::vector<FileInfo> file_infos;
  file_infos.emplace_back();
  file_infos.back().mime_type = lens::MimeType::kImage;
  ON_CALL(session_handle_, GetUploadedContextFileInfos())
      .WillByDefault(testing::Return(file_infos));
  input_state_model_->OnContextChanged();

  // image_gen_upload_active should now be true.
  EXPECT_TRUE(
      input_state_model_->get_state_for_testing().image_gen_upload_active);

  // Remove image and trigger OnContextChanged again.
  ON_CALL(session_handle_, GetUploadedContextFileInfos())
      .WillByDefault(testing::Return(std::vector<FileInfo>()));
  input_state_model_->OnContextChanged();

  // image_gen_upload_active should now be false.
  EXPECT_FALSE(
      input_state_model_->get_state_for_testing().image_gen_upload_active);
}

}  // namespace contextual_search
