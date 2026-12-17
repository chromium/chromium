// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/contextual_search/input_state_model_routing.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/test/scoped_feature_list.h"
#include "components/contextual_search/contextual_search_types.h"
#include "components/lens/contextual_input.h"
#include "components/lens/lens_overlay_mime_type.h"
#include "components/omnibox/common/composebox_features.h"
#include "components/omnibox/common/input_state.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/omnibox_proto/aim_eligibility_response.pb.h"
#include "third_party/omnibox_proto/model_config.pb.h"
#include "third_party/omnibox_proto/tool_config.pb.h"
#include "url/gurl.h"

namespace contextual_search {
namespace {

using ::omnibox::ModelMode;
using ::omnibox::ToolMode;

FileInfo Image() {
  FileInfo info;
  info.mime_type = lens::MimeType::kImage;
  return info;
}

FileInfo Pdf() {
  FileInfo info;
  info.mime_type = lens::MimeType::kPdf;
  return info;
}

FileInfo Tab() {
  FileInfo info;
  info.tab_url = GURL("https://example.com");
  return info;
}

FileInfo Drive() {
  FileInfo info;
  info.mime_type = lens::MimeType::kPdf;
  info.input_data = std::make_unique<lens::ContextualInputData>();
  info.input_data->drive_id = "drive-file-id";
  return info;
}

AttachmentCounts Counts(int images, int files, int tabs = 0, int drive = 0) {
  return {.images = images, .files = files, .tabs = tabs, .drive = drive};
}

TEST(InputStateModelRoutingTest, CountAttachments) {
  std::vector<FileInfo> files;
  files.push_back(Image());
  files.push_back(Image());
  files.push_back(Pdf());
  files.push_back(Tab());
  files.push_back(Drive());
  files.push_back(Image());
  files.back().is_superceded = true;
  EXPECT_EQ(CountAttachments(files, /*pending_tab_count=*/1),
            Counts(/*images=*/2, /*files=*/1, /*tabs=*/2, /*drive=*/1));
}

TEST(InputStateModelRoutingTest, ParseSrpInputMode) {
  EXPECT_EQ(ParseSrpInputMode("none"), SrpInputMode::kNone);
  EXPECT_EQ(ParseSrpInputMode("single_image"), SrpInputMode::kSingleImage);
  EXPECT_EQ(ParseSrpInputMode("multi_image"), SrpInputMode::kMultiImage);
  EXPECT_EQ(ParseSrpInputMode("any_combination_images_files"),
            SrpInputMode::kAnyCombinationImagesFiles);
  EXPECT_EQ(ParseSrpInputMode("any_combination_images_files_tabs"),
            SrpInputMode::kAnyCombinationImagesFilesTabs);
  EXPECT_EQ(ParseSrpInputMode("any_combination_images_files_drive"),
            SrpInputMode::kAnyCombinationImagesFilesDrive);
  EXPECT_EQ(ParseSrpInputMode("any_combination_all_types"),
            SrpInputMode::kAnyCombinationAllTypes);
  EXPECT_FALSE(ParseSrpInputMode("everything").has_value());
}

TEST(InputStateModelRoutingTest, SrpInputModeFromFeatureParams) {
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeatureWithParameters(
        omnibox::kDynamicAimFulfillment, {});
    EXPECT_EQ(SrpInputModeFromFeatureParams(), SrpInputMode::kSingleImage);
  }
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeatureWithParameters(
        omnibox::kDynamicAimFulfillment,
        {{"srp_input_mode", "any_combination_images_files"}});
    EXPECT_EQ(SrpInputModeFromFeatureParams(),
              SrpInputMode::kAnyCombinationImagesFiles);
  }
}

// Tests that the server's SRP input mode is read from the response, a mode
// unknown to this client allows everything, and a missing mode is unset.
TEST(InputStateModelRoutingTest, ServerSrpInputModeFromResponse) {
  omnibox::AimEligibilityResponse response;
  EXPECT_EQ(ServerSrpInputModeFromResponse(response), std::nullopt);

  response.set_srp_input_mode(
      omnibox::AimEligibilityResponse::SRP_INPUT_MODE_MULTI_IMAGE);
  EXPECT_EQ(ServerSrpInputModeFromResponse(response),
            SrpInputMode::kMultiImage);

  response.set_srp_input_mode(
      static_cast<omnibox::AimEligibilityResponse::SrpInputMode>(100));
  EXPECT_EQ(ServerSrpInputModeFromResponse(response),
            SrpInputMode::kAnyCombinationAllTypes);
}

// Which attachments can go to SRP in each mode. A mix goes to SRP only if the
// mode covers every kind in it.
TEST(InputStateModelRoutingTest, AttachmentsCanGoToSrpPerMode) {
  struct Row {
    AttachmentCounts counts;
    bool none, single, multi, images_files, images_files_tabs,
        images_files_drive, all_types;
  };
  const Row rows[] = {
      // No attachments.
      {Counts(0, 0), true, true, true, true, true, true, true},
      // 1 image.
      {Counts(1, 0), false, true, true, true, true, true, true},
      // 2+ images.
      {Counts(3, 0), false, false, true, true, true, true, true},
      // Files.
      {Counts(0, 2), false, false, false, true, true, true, true},
      // Images + files.
      {Counts(3, 2), false, false, false, true, true, true, true},
      // Tab.
      {Counts(0, 0, 1), false, false, false, false, true, false, true},
      // Drive.
      {Counts(0, 0, 0, 1), false, false, false, false, false, true, true},
      // Tab + image.
      {Counts(1, 0, 1), false, false, false, false, true, false, true},
      // Drive + file.
      {Counts(0, 1, 0, 1), false, false, false, false, false, true, true},
      // Tab + Drive.
      {Counts(0, 0, 1, 1), false, false, false, false, false, false, true},
  };
  for (const Row& row : rows) {
    SCOPED_TRACE(testing::Message()
                 << "images=" << row.counts.images
                 << " files=" << row.counts.files << " tabs=" << row.counts.tabs
                 << " drive=" << row.counts.drive);
    auto can_go = [&](SrpInputMode mode) {
      return AttachmentsCanGoToSrp(row.counts,
                                   EligibleAttachmentsForMode(mode));
    };
    EXPECT_EQ(can_go(SrpInputMode::kNone), row.none);
    EXPECT_EQ(can_go(SrpInputMode::kSingleImage), row.single);
    EXPECT_EQ(can_go(SrpInputMode::kMultiImage), row.multi);
    EXPECT_EQ(can_go(SrpInputMode::kAnyCombinationImagesFiles),
              row.images_files);
    EXPECT_EQ(can_go(SrpInputMode::kAnyCombinationImagesFilesTabs),
              row.images_files_tabs);
    EXPECT_EQ(can_go(SrpInputMode::kAnyCombinationImagesFilesDrive),
              row.images_files_drive);
    EXPECT_EQ(can_go(SrpInputMode::kAnyCombinationAllTypes), row.all_types);
  }
}

omnibox::ToolConfig MakeTool(
    ToolMode tool,
    std::vector<std::pair<std::string, std::string>> params,
    bool disable_active_model_selection = false) {
  omnibox::ToolConfig config;
  config.set_tool_key(tool);
  config.set_disable_active_model_selection(disable_active_model_selection);
  for (const auto& [key, value] : params) {
    auto* param = config.add_aim_url_params();
    param->set_param_key(key);
    param->set_param_value(value);
  }
  return config;
}

omnibox::ModelConfig MakeModel(
    ModelMode model,
    std::vector<std::pair<std::string, std::string>> params) {
  omnibox::ModelConfig config;
  config.set_model_key(model);
  for (const auto& [key, value] : params) {
    auto* param = config.add_aim_url_params();
    param->set_param_key(key);
    param->set_param_value(value);
  }
  return config;
}

// A config where AI Mode-only tools carry `udm=50` and Create Images doesn't.
omnibox::InputState MakeInputState() {
  omnibox::InputState state;
  state.tool_configs = {
      MakeTool(ToolMode::TOOL_MODE_IMAGE_GEN, {{"imgn", "1"}}),
      MakeTool(ToolMode::TOOL_MODE_CANVAS, {{"rc", "1"}, {"udm", "50"}}),
  };
  state.model_configs = {
      MakeModel(ModelMode::MODEL_MODE_GEMINI_REGULAR, {{"udm", "50"}}),
      MakeModel(ModelMode::MODEL_MODE_GEMINI_PRO, {{"nem", "143"}}),
  };
  state.allowed_models = {ModelMode::MODEL_MODE_GEMINI_REGULAR,
                          ModelMode::MODEL_MODE_GEMINI_PRO};
  return state;
}

FulfillmentDecision Compute(const omnibox::InputState& state,
                            AttachmentCounts counts = {},
                            bool aim_mode_active = false,
                            bool has_valid_config = true) {
  return ComputeFulfillment(
      state, aim_mode_active, counts,
      EligibleAttachmentsForMode(SrpInputMode::kSingleImage), has_valid_config);
}

TEST(InputStateModelRoutingTest, NothingSelectedRoutesToSrp) {
  FulfillmentDecision result = Compute(MakeInputState());
  EXPECT_FALSE(result.will_fulfill_in_aim);
  EXPECT_EQ(result.model, ModelMode::MODEL_MODE_UNSPECIFIED);
  EXPECT_TRUE(result.url_params.empty());
}

TEST(InputStateModelRoutingTest, ColdStartRoutesToAim) {
  FulfillmentDecision result =
      Compute(omnibox::InputState(), {}, /*aim_mode_active=*/false,
              /*has_valid_config=*/false);
  EXPECT_TRUE(result.will_fulfill_in_aim);
  EXPECT_EQ(result.url_params, UrlParams({{"udm", "50"}}));
}

TEST(InputStateModelRoutingTest, IneligibleAttachmentsRouteToAim) {
  // Going to AIM shows the default model and adds its params.
  FulfillmentDecision result =
      Compute(MakeInputState(), Counts(/*images=*/2, 0));
  EXPECT_TRUE(result.will_fulfill_in_aim);
  EXPECT_EQ(result.model, ModelMode::MODEL_MODE_GEMINI_REGULAR);
  EXPECT_EQ(result.url_params, UrlParams({{"udm", "50"}}));
}

TEST(InputStateModelRoutingTest, ToolsRouteByTheirParams) {
  omnibox::InputState state = MakeInputState();

  state.active_tool = ToolMode::TOOL_MODE_IMAGE_GEN;
  FulfillmentDecision image_gen = Compute(state);
  EXPECT_FALSE(image_gen.will_fulfill_in_aim);
  EXPECT_EQ(image_gen.url_params, UrlParams({{"imgn", "1"}}));

  state.active_tool = ToolMode::TOOL_MODE_CANVAS;
  FulfillmentDecision canvas = Compute(state);
  EXPECT_TRUE(canvas.will_fulfill_in_aim);
  EXPECT_EQ(canvas.url_params, UrlParams({{"rc", "1"}, {"udm", "50"}}));

  // A tool without a config goes to AIM.
  state.active_tool = ToolMode::TOOL_MODE_DEEP_SEARCH;
  EXPECT_TRUE(Compute(state).will_fulfill_in_aim);
}

TEST(InputStateModelRoutingTest, ToolWithAttachmentsFollowsSrpInputMode) {
  omnibox::InputState state = MakeInputState();
  state.active_tool = ToolMode::TOOL_MODE_IMAGE_GEN;
  const auto compute_for_mode = [&](AttachmentCounts counts,
                                    SrpInputMode mode) {
    return ComputeFulfillment(state, /*aim_mode_active=*/false, counts,
                              EligibleAttachmentsForMode(mode),
                              /*has_valid_config=*/true);
  };

  // Create Images with one image goes to SRP with only its own params.
  FulfillmentDecision result = Compute(state, Counts(/*images=*/1, 0));
  EXPECT_FALSE(result.will_fulfill_in_aim);
  EXPECT_EQ(result.model, ModelMode::MODEL_MODE_UNSPECIFIED);
  EXPECT_EQ(result.url_params, UrlParams({{"imgn", "1"}}));

  // Two images go to SRP only if the mode allows them.
  EXPECT_TRUE(Compute(state, Counts(/*images=*/2, 0)).will_fulfill_in_aim);
  result = compute_for_mode(Counts(/*images=*/2, 0), SrpInputMode::kMultiImage);
  EXPECT_FALSE(result.will_fulfill_in_aim);
  EXPECT_EQ(result.url_params, UrlParams({{"imgn", "1"}}));

  // Files and tabs not allowed by the mode go to AIM.
  EXPECT_TRUE(Compute(state, Counts(0, /*files=*/1)).will_fulfill_in_aim);
  EXPECT_TRUE(Compute(state, Counts(0, 0, /*tabs=*/1)).will_fulfill_in_aim);

  // A tool that needs AIM still goes there with attachments.
  state.active_tool = ToolMode::TOOL_MODE_CANVAS;
  result = Compute(state, Counts(/*images=*/1, 0));
  EXPECT_TRUE(result.will_fulfill_in_aim);
  EXPECT_EQ(result.url_params, UrlParams({{"rc", "1"}, {"udm", "50"}}));
}

TEST(InputStateModelRoutingTest, AimModeRoutesToAim) {
  omnibox::InputState state = MakeInputState();
  FulfillmentDecision result = Compute(state, {}, /*aim_mode_active=*/true);
  EXPECT_TRUE(result.will_fulfill_in_aim);
  EXPECT_EQ(result.url_params, UrlParams({{"udm", "50"}}));

  // The chosen model's params apply in AI Mode; `nem` replaces the tool's
  // `udm`.
  state.active_tool = ToolMode::TOOL_MODE_CANVAS;
  state.active_model = ModelMode::MODEL_MODE_GEMINI_PRO;
  result = Compute(state, {}, /*aim_mode_active=*/true);
  EXPECT_EQ(result.url_params, UrlParams({{"rc", "1"}, {"nem", "143"}}));
  state.active_tool = ToolMode::TOOL_MODE_UNSPECIFIED;

  // Outside AI Mode, a model (e.g. shown before an update) doesn't count.
  EXPECT_FALSE(Compute(state).will_fulfill_in_aim);
}

TEST(InputStateModelRoutingTest, DisableActiveModelSelectionOmitsModelParams) {
  omnibox::InputState state;
  state.tool_configs = {
      MakeTool(ToolMode::TOOL_MODE_CANVAS, {{"rc", "1"}, {"udm", "50"}},
               /*disable_active_model_selection=*/true),
      MakeTool(ToolMode::TOOL_MODE_DEEP_SEARCH, {{"tool_param", "1"}},
               /*disable_active_model_selection=*/true),
  };
  state.model_configs = {
      MakeModel(ModelMode::MODEL_MODE_GEMINI_REGULAR,
                {{"udm", "50"}, {"arv", "1"}}),
      MakeModel(ModelMode::MODEL_MODE_GEMINI_PRO, {{"nem", "143"}}),
  };
  state.allowed_models = {ModelMode::MODEL_MODE_GEMINI_REGULAR,
                          ModelMode::MODEL_MODE_GEMINI_PRO};

  // Active model with `nem`: tool keeps `udm=50` and omits `nem`, while
  // preserving `decision.model`.
  state.active_tool = ToolMode::TOOL_MODE_CANVAS;
  state.active_model = ModelMode::MODEL_MODE_GEMINI_PRO;
  FulfillmentDecision canvas_result = Compute(state);
  EXPECT_TRUE(canvas_result.will_fulfill_in_aim);
  EXPECT_EQ(canvas_result.model, ModelMode::MODEL_MODE_GEMINI_PRO);
  EXPECT_EQ(canvas_result.url_params, UrlParams({{"rc", "1"}, {"udm", "50"}}));

  // Tool without `udm` in AI Mode emits `udm=50` + tool param and omits `nem`.
  state.active_tool = ToolMode::TOOL_MODE_DEEP_SEARCH;
  FulfillmentDecision deep_search_result =
      Compute(state, {}, /*aim_mode_active=*/true);
  EXPECT_TRUE(deep_search_result.will_fulfill_in_aim);
  EXPECT_EQ(deep_search_result.model, ModelMode::MODEL_MODE_GEMINI_PRO);
  EXPECT_EQ(deep_search_result.url_params,
            UrlParams({{"tool_param", "1"}, {"udm", "50"}}));

  // Clearing the tool restores the active model's params.
  state.active_tool = ToolMode::TOOL_MODE_UNSPECIFIED;
  FulfillmentDecision cleared_result =
      Compute(state, {}, /*aim_mode_active=*/true);
  EXPECT_TRUE(cleared_result.will_fulfill_in_aim);
  EXPECT_EQ(cleared_result.model, ModelMode::MODEL_MODE_GEMINI_PRO);
  EXPECT_EQ(cleared_result.url_params, UrlParams({{"nem", "143"}}));

  // Default model fallback (`arv=1`) is also omitted when the active tool
  // disables active model selection.
  state.active_tool = ToolMode::TOOL_MODE_CANVAS;
  state.active_model = ModelMode::MODEL_MODE_UNSPECIFIED;
  FulfillmentDecision default_model_result = Compute(state);
  EXPECT_TRUE(default_model_result.will_fulfill_in_aim);
  EXPECT_EQ(default_model_result.model, ModelMode::MODEL_MODE_GEMINI_REGULAR);
  EXPECT_EQ(default_model_result.url_params,
            UrlParams({{"rc", "1"}, {"udm", "50"}}));
}

TEST(InputStateModelRoutingTest, ResolveSubmitFulfillment) {
  FulfillmentDecision srp;
  srp.will_fulfill_in_aim = false;
  srp.url_params = {{"imgn", "1"}};
  FulfillmentDecision aim;
  aim.url_params = {{"nem", "143"}};

  // The typed query's match (no `udm`) follows the decision, keeping its
  // params under the decision's.
  FulfillmentDecision result =
      ResolveSubmitFulfillment(srp, {{"oq", "q"}, {"imgn", "0"}});
  EXPECT_FALSE(result.will_fulfill_in_aim);
  EXPECT_EQ(result.url_params, UrlParams({{"oq", "q"}, {"imgn", "1"}}));
  result = ResolveSubmitFulfillment(aim, {{"oq", "q"}});
  EXPECT_TRUE(result.will_fulfill_in_aim);
  EXPECT_EQ(result.url_params, UrlParams({{"oq", "q"}, {"nem", "143"}}));

  // A suggestion marked for AIM goes to AIM even if the decision is SRP.
  result = ResolveSubmitFulfillment(srp, {{"udm", "50"}});
  EXPECT_TRUE(result.will_fulfill_in_aim);
  EXPECT_EQ(result.url_params, UrlParams({{"imgn", "1"}, {"udm", "50"}}));
  result = ResolveSubmitFulfillment(srp, {{"nem", "143"}});
  EXPECT_TRUE(result.will_fulfill_in_aim);
  EXPECT_EQ(result.url_params, UrlParams({{"imgn", "1"}, {"nem", "143"}}));
  // AIM gets `udm=50`, or `nem` without `udm`.
  result = ResolveSubmitFulfillment(aim, {{"udm", "50"}});
  EXPECT_EQ(result.url_params, UrlParams({{"nem", "143"}}));
}

TEST(InputStateModelRoutingTest, UrlRoutesToAim) {
  EXPECT_TRUE(UrlRoutesToAim(GURL("https://www.google.com/search?q=a&udm=50")));
  EXPECT_TRUE(
      UrlRoutesToAim(GURL("https://www.google.com/search?q=a&nem=143")));
  EXPECT_FALSE(UrlRoutesToAim(GURL("https://www.google.com/search?q=a")));
  EXPECT_FALSE(
      UrlRoutesToAim(GURL("https://www.google.com/search?q=a&udm=24")));
}

}  // namespace
}  // namespace contextual_search
