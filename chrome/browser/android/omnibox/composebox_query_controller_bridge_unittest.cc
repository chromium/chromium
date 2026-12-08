// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/android/omnibox/composebox_query_controller_bridge.h"

#include <memory>
#include <optional>
#include <vector>

#include "base/memory/raw_ptr.h"
#include "base/unguessable_token.h"
#include "components/contextual_search/contextual_search_context_controller.h"
#include "components/contextual_search/contextual_search_types.h"
#include "components/contextual_search/input_state_model.h"
#include "components/contextual_search/input_state_model_routing.h"
#include "components/contextual_search/mock_contextual_search_context_controller.h"
#include "components/contextual_search/mock_contextual_search_session_handle.h"
#include "components/lens/contextual_input.h"
#include "components/lens/lens_overlay_mime_type.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/omnibox_proto/aim_eligibility_response.pb.h"
#include "third_party/omnibox_proto/input_type.pb.h"
#include "third_party/omnibox_proto/searchbox_config.pb.h"
#include "url/gurl.h"

namespace {

using contextual_search::ContextualSearchContextController;
using RequestInfo =
    ContextualSearchContextController::CreateSearchUrlRequestInfo;
using SearchUrlType = ContextualSearchContextController::SearchUrlType;
using UrlParams = contextual_search::UrlParams;

class ComposeboxQueryControllerBridgeTest : public testing::Test {
 protected:
  void SetUp() override {
    ON_CALL(session_handle_, GetController())
        .WillByDefault(testing::Return(&controller_));
    ON_CALL(controller_, GetFileInfoList())
        .WillByDefault(testing::Return(file_infos_));

    omnibox::SearchboxConfig config;
    config.mutable_rule_set();
    auto* model_config = config.add_model_configs();
    model_config->set_model(omnibox::ModelMode::MODEL_MODE_GEMINI_REGULAR);
    auto* model_param = model_config->add_aim_url_params();
    model_param->set_param_key("udm");
    model_param->set_param_value("50");
    auto* tool_config = config.add_tool_configs();
    tool_config->set_tool(omnibox::ToolMode::TOOL_MODE_IMAGE_GEN);
    auto* tool_param = tool_config->add_aim_url_params();
    tool_param->set_param_key("imgn");
    tool_param->set_param_value("1");

    model_ = std::make_unique<contextual_search::InputStateModel>(
        session_handle_, config, GURL(), /*is_off_the_record=*/false,
        /*is_signed_in=*/false,
        /*browser_identity_matches_aim_identity=*/false);
  }

  // Returns a request as submitted from `params`, routed by `model_`.
  std::unique_ptr<RequestInfo> Apply(UrlParams params = {{"oq", "q"}}) {
    auto request_info = std::make_unique<RequestInfo>();
    request_info->additional_params = std::move(params);
    ComposeboxQueryControllerBridge::ApplyInputStateToRequest(model_.get(),
                                                              *request_info);
    return request_info;
  }

  // Attaches one image.
  void AttachImage() {
    std::vector<contextual_search::FileInfo> files(1);
    files[0].mime_type = lens::MimeType::kImage;
    ON_CALL(session_handle_, GetUploadedContextFileInfos())
        .WillByDefault(testing::Return(files));
    model_->OnContextChanged();
  }

  contextual_search::MockContextualSearchSessionHandle session_handle_;
  contextual_search::MockContextualSearchContextController controller_;
  const std::vector<raw_ptr<const contextual_search::FileInfo>> file_infos_;
  std::unique_ptr<contextual_search::InputStateModel> model_;
};

TEST_F(ComposeboxQueryControllerBridgeTest, NotOptedInGoesToAimWithToolParams) {
  model_->SetActiveTool(omnibox::ToolMode::TOOL_MODE_IMAGE_GEN);

  std::unique_ptr<RequestInfo> request_info = Apply();

  EXPECT_EQ(request_info->search_url_type, SearchUrlType::kAim);
  EXPECT_EQ(request_info->additional_params["oq"], "q");
  EXPECT_EQ(request_info->additional_params["imgn"], "1");
}

TEST_F(ComposeboxQueryControllerBridgeTest, OptedInTextGoesToSrp) {
  model_->EnableDynamicAimFulfillment();

  std::unique_ptr<RequestInfo> request_info = Apply();

  EXPECT_EQ(request_info->search_url_type, SearchUrlType::kSrp);
  EXPECT_EQ(request_info->additional_params, (UrlParams{{"oq", "q"}}));
}

TEST_F(ComposeboxQueryControllerBridgeTest, OptedInModelGoesToAim) {
  model_->EnableDynamicAimFulfillment();
  model_->SetActiveModel(omnibox::ModelMode::MODEL_MODE_GEMINI_REGULAR);

  std::unique_ptr<RequestInfo> request_info = Apply();

  EXPECT_EQ(request_info->search_url_type, SearchUrlType::kAim);
  EXPECT_EQ(request_info->additional_params["udm"], "50");
}

TEST_F(ComposeboxQueryControllerBridgeTest, OptedInAimParamsGoToAim) {
  model_->EnableDynamicAimFulfillment();

  std::unique_ptr<RequestInfo> request_info =
      Apply({{"oq", "q"}, {"udm", "50"}});

  EXPECT_EQ(request_info->search_url_type, SearchUrlType::kAim);
}

TEST_F(ComposeboxQueryControllerBridgeTest, NoModelLeavesRequestUnchanged) {
  RequestInfo request_info;
  request_info.additional_params = {{"oq", "q"}};

  ComposeboxQueryControllerBridge::ApplyInputStateToRequest(nullptr,
                                                            request_info);

  EXPECT_EQ(request_info.search_url_type, SearchUrlType::kAim);
  EXPECT_EQ(request_info.additional_params, (UrlParams{{"oq", "q"}}));
}

// A server SRP input mode of NONE sends every attachment to AIM, including a
// single image.
TEST_F(ComposeboxQueryControllerBridgeTest, EnableUsesServerSrpInputMode) {
  omnibox::AimEligibilityResponse response;
  response.set_srp_input_mode(
      omnibox::AimEligibilityResponse::SRP_INPUT_MODE_NONE);

  ComposeboxQueryControllerBridge::EnableDynamicAimFulfillment(*model_,
                                                               response);
  AttachImage();

  EXPECT_TRUE(model_->dynamic_aim_fulfillment_enabled());
  EXPECT_EQ(model_->server_srp_input_mode(),
            contextual_search::SrpInputMode::kNone);
  EXPECT_TRUE(model_->GetInputState().will_fulfill_in_aim);
}

// Without a server SRP input mode, the model uses the `srp_input_mode` param,
// which sends a single image to SRP by default.
TEST_F(ComposeboxQueryControllerBridgeTest,
       EnableWithoutServerSrpInputModeUsesParam) {
  ComposeboxQueryControllerBridge::EnableDynamicAimFulfillment(
      *model_, omnibox::AimEligibilityResponse());
  AttachImage();

  EXPECT_TRUE(model_->dynamic_aim_fulfillment_enabled());
  EXPECT_EQ(model_->server_srp_input_mode(), std::nullopt);
  EXPECT_FALSE(model_->GetInputState().will_fulfill_in_aim);
}

TEST_F(ComposeboxQueryControllerBridgeTest,
       UpdateServerSrpInputModeRefreshesAndClearsOnNull) {
  ComposeboxQueryControllerBridge::EnableDynamicAimFulfillment(
      *model_, omnibox::AimEligibilityResponse());
  AttachImage();
  EXPECT_FALSE(model_->GetInputState().will_fulfill_in_aim);

  omnibox::AimEligibilityResponse response;
  response.set_srp_input_mode(
      omnibox::AimEligibilityResponse::SRP_INPUT_MODE_NONE);
  ComposeboxQueryControllerBridge::UpdateServerSrpInputMode(*model_, &response);

  EXPECT_EQ(model_->server_srp_input_mode(),
            contextual_search::SrpInputMode::kNone);
  EXPECT_TRUE(model_->GetInputState().will_fulfill_in_aim);

  ComposeboxQueryControllerBridge::UpdateServerSrpInputMode(*model_, nullptr);

  EXPECT_EQ(model_->server_srp_input_mode(), std::nullopt);
}

TEST_F(ComposeboxQueryControllerBridgeTest,
       UpdateServerSrpInputModeIgnoredWhenNotOptedIn) {
  omnibox::AimEligibilityResponse response;
  response.set_srp_input_mode(
      omnibox::AimEligibilityResponse::SRP_INPUT_MODE_NONE);
  ComposeboxQueryControllerBridge::UpdateServerSrpInputMode(*model_, &response);

  EXPECT_FALSE(model_->dynamic_aim_fulfillment_enabled());
  EXPECT_EQ(model_->server_srp_input_mode(), std::nullopt);
}

// Exercises the real `ContextualSearchSessionHandle::DeleteFile()`,
// `RemoveUploadedContextToken()`, `GetUploadedContextFileInfos()`, and
// `StartTabContextUploadFlow()` implementations inherited by
// `MockContextualSearchSessionHandle`.
TEST(ComposeboxQueryControllerBridgeRemoveTest,
     DeleteFalseAndNoFileInfoRemovesOrphanedToken) {
  testing::NiceMock<contextual_search::MockContextualSearchSessionHandle>
      session_handle;
  testing::NiceMock<contextual_search::MockContextualSearchContextController>
      controller;
  base::UnguessableToken token = base::UnguessableToken::Create();

  ON_CALL(session_handle, GetController())
      .WillByDefault(testing::Return(&controller));
  ON_CALL(session_handle, GetUploadedContextFileInfos())
      .WillByDefault([&session_handle] {
        return session_handle
            .ContextualSearchSessionHandle::GetUploadedContextFileInfos();
      });
  ON_CALL(controller, GetFileInfo(token))
      .WillByDefault(testing::Return(nullptr));

  session_handle.GetUploadedContextTokensForTesting().push_back(token);
  ASSERT_EQ(session_handle.GetUploadedContextTokens().size(), 1u);
  ASSERT_THAT(
      contextual_search::InputStateModel::GetCurrentInputTypes(&session_handle),
      testing::ElementsAre(omnibox::InputType::INPUT_TYPE_BROWSER_TAB));

  ComposeboxQueryControllerBridge::RemoveAttachmentFromSession(session_handle,
                                                               token);

  EXPECT_TRUE(session_handle.GetUploadedContextTokens().empty());
  EXPECT_TRUE(
      contextual_search::InputStateModel::GetCurrentInputTypes(&session_handle)
          .empty());

  // A canceled in-flight tab capture that finishes later must abort instead of
  // uploading the removed tab.
  EXPECT_CALL(controller, StartFileUploadFlow(token, testing::_, testing::_))
      .Times(0);
  session_handle.ContextualSearchSessionHandle::StartTabContextUploadFlow(
      token, std::make_unique<lens::ContextualInputData>(), std::nullopt);
}

TEST(ComposeboxQueryControllerBridgeRemoveTest,
     DeleteFalseAndNullControllerRemovesOrphanedToken) {
  testing::NiceMock<contextual_search::MockContextualSearchSessionHandle>
      session_handle;
  base::UnguessableToken token = base::UnguessableToken::Create();

  ON_CALL(session_handle, GetController())
      .WillByDefault(testing::Return(nullptr));
  session_handle.GetUploadedContextTokensForTesting().push_back(token);
  ASSERT_EQ(session_handle.GetUploadedContextTokens().size(), 1u);

  ComposeboxQueryControllerBridge::RemoveAttachmentFromSession(session_handle,
                                                               token);

  EXPECT_TRUE(session_handle.GetUploadedContextTokens().empty());
}

TEST(ComposeboxQueryControllerBridgeRemoveTest,
     DeleteFalseAndFileInfoPresentPreservesSubmittedToken) {
  testing::NiceMock<contextual_search::MockContextualSearchSessionHandle>
      session_handle;
  testing::NiceMock<contextual_search::MockContextualSearchContextController>
      controller;
  base::UnguessableToken token = base::UnguessableToken::Create();
  contextual_search::FileInfo file_info;
  file_info.file_token = token;
  file_info.mime_type = lens::MimeType::kImage;

  ON_CALL(session_handle, GetController())
      .WillByDefault(testing::Return(&controller));
  ON_CALL(controller, GetFileInfo(token))
      .WillByDefault(testing::Return(&file_info));
  EXPECT_CALL(controller, DeleteFile(token)).Times(0);

  session_handle.GetUploadedContextTokensForTesting().push_back(token);
  session_handle.SetSubmittedContextTokens({token});

  ComposeboxQueryControllerBridge::RemoveAttachmentFromSession(session_handle,
                                                               token);

  EXPECT_THAT(session_handle.GetUploadedContextTokens(),
              testing::ElementsAre(token));
  EXPECT_THAT(session_handle.GetSubmittedContextTokens(),
              testing::ElementsAre(token));
}

TEST(ComposeboxQueryControllerBridgeRemoveTest,
     DeleteTrueDeletesActiveFileWithoutFallback) {
  testing::NiceMock<contextual_search::MockContextualSearchSessionHandle>
      session_handle;
  testing::NiceMock<contextual_search::MockContextualSearchContextController>
      controller;
  base::UnguessableToken token = base::UnguessableToken::Create();
  contextual_search::FileInfo file_info;
  file_info.file_token = token;
  file_info.mime_type = lens::MimeType::kImage;

  ON_CALL(session_handle, GetController())
      .WillByDefault(testing::Return(&controller));
  ON_CALL(controller, GetFileInfo(token))
      .WillByDefault(testing::Return(&file_info));
  EXPECT_CALL(controller, DeleteFile(token)).WillOnce(testing::Return(true));

  session_handle.GetUploadedContextTokensForTesting().push_back(token);
  ASSERT_EQ(session_handle.GetUploadedContextTokens().size(), 1u);

  ComposeboxQueryControllerBridge::RemoveAttachmentFromSession(session_handle,
                                                               token);

  EXPECT_TRUE(session_handle.GetUploadedContextTokens().empty());
}

}  // namespace
