// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/android/omnibox/composebox_query_controller_bridge.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/callback_list.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/test/bind.h"
#include "base/time/time.h"
#include "base/unguessable_token.h"
#include "chrome/test/base/testing_profile.h"
#include "components/contextual_search/contextual_search_context_controller.h"
#include "components/contextual_search/contextual_search_session_handle.h"
#include "components/contextual_search/contextual_search_types.h"
#include "components/contextual_search/input_state_model.h"
#include "components/contextual_search/input_state_model_routing.h"
#include "components/contextual_search/mock_contextual_search_context_controller.h"
#include "components/contextual_search/mock_contextual_search_session_handle.h"
#include "components/contextual_search/pref_names.h"
#include "components/lens/contextual_input.h"
#include "components/lens/lens_overlay_mime_type.h"
#include "components/optimization_guide/proto/features/common_quality_data.pb.h"
#include "components/prefs/pref_service.h"
#include "content/public/test/browser_task_environment.h"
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

  // Configures `session_handle_` to report one uploaded image without notifying
  // `model_`.
  void StubSingleImage() {
    std::vector<contextual_search::FileInfo> files(1);
    files[0].mime_type = lens::MimeType::kImage;
    ON_CALL(session_handle_, GetUploadedContextFileInfos())
        .WillByDefault(testing::Return(files));
  }

  // Attaches one image.
  void AttachImage() {
    StubSingleImage();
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

class TestUploadStatusBridge : public ComposeboxQueryControllerBridge {
 public:
  using NotifyCallback =
      base::RepeatingCallback<void(const base::UnguessableToken&,
                                   contextual_search::ContextUploadStatus,
                                   contextual_search::ContextUploadErrorType)>;

  explicit TestUploadStatusBridge(Profile* profile)
      : ComposeboxQueryControllerBridge(nullptr,
                                        profile,
                                        /*web_contents=*/nullptr) {}

  using ComposeboxQueryControllerBridge::set_input_state_model_for_testing;

  void set_notify_callback(NotifyCallback callback) {
    notify_callback_ = std::move(callback);
  }

 protected:
  void NotifyJavaContextUploadStatusChanged(
      const base::UnguessableToken& context_token,
      contextual_search::ContextUploadStatus context_upload_status,
      contextual_search::ContextUploadErrorType error_type) override {
    if (notify_callback_) {
      notify_callback_.Run(context_token, context_upload_status, error_type);
    }
  }

 private:
  NotifyCallback notify_callback_;
};

class ComposeboxQueryControllerBridgeUploadStatusTest
    : public ComposeboxQueryControllerBridgeTest {
 protected:
  void SetUp() override {
    ComposeboxQueryControllerBridgeTest::SetUp();
    // Disable content sharing so the constructor returns early before
    // `InitializeInputStateModel()` invokes JNI on the null Java peer.
    profile_.GetPrefs()->SetInteger(
        contextual_search::kSearchContentSharingSettings,
        static_cast<int>(
            contextual_search::SearchContentSharingSettingsValue::kDisabled));
    bridge_ = std::make_unique<TestUploadStatusBridge>(&profile_);
  }

  // Moves `model_` into `bridge_` and returns a non-owning pointer for test
  // assertions.
  contextual_search::InputStateModel* InstallModel() {
    contextual_search::InputStateModel* raw_model = model_.get();
    bridge_->set_input_state_model_for_testing(std::move(model_));
    return raw_model;
  }

  content::BrowserTaskEnvironment task_environment_;
  TestingProfile profile_;
  std::unique_ptr<TestUploadStatusBridge> bridge_;
};

TEST_F(ComposeboxQueryControllerBridgeUploadStatusTest,
       UpdatesInputStateBeforeNotifyingJava) {
  omnibox::AimEligibilityResponse response;
  response.set_srp_input_mode(
      omnibox::AimEligibilityResponse::SRP_INPUT_MODE_NONE);
  ComposeboxQueryControllerBridge::EnableDynamicAimFulfillment(*model_,
                                                               response);
  ASSERT_FALSE(model_->GetInputState().will_fulfill_in_aim);

  contextual_search::InputStateModel* model = InstallModel();
  std::vector<std::string> events;
  base::CallbackListSubscription sub = model->Subscribe(
      base::BindLambdaForTesting([&](const contextual_search::InputState& s) {
        EXPECT_TRUE(s.will_fulfill_in_aim);
        events.push_back("input_state");
      }));

  const base::UnguessableToken token = base::UnguessableToken::Create();
  bool observed_will_fulfill_in_aim = false;
  bridge_->set_notify_callback(base::BindLambdaForTesting(
      [&](const base::UnguessableToken& notified_token,
          contextual_search::ContextUploadStatus status,
          contextual_search::ContextUploadErrorType error_type) {
        EXPECT_EQ(notified_token, token);
        EXPECT_EQ(status,
                  contextual_search::ContextUploadStatus::kUploadSuccessful);
        EXPECT_EQ(error_type,
                  contextual_search::ContextUploadErrorType::kUnknown);
        observed_will_fulfill_in_aim =
            model->GetInputState().will_fulfill_in_aim;
        events.push_back("upload_status");
      }));

  StubSingleImage();
  ASSERT_FALSE(model->GetInputState().will_fulfill_in_aim);

  bridge_->OnContextUploadStatusChanged(
      token, lens::MimeType::kImage,
      contextual_search::ContextUploadStatus::kUploadSuccessful, std::nullopt);

  EXPECT_TRUE(observed_will_fulfill_in_aim);
  EXPECT_THAT(events, testing::ElementsAre("input_state", "upload_status"));
}

TEST_F(ComposeboxQueryControllerBridgeUploadStatusTest,
       CreateImagesUploadActiveUpdatedBeforeNotifyingJava) {
  model_->SetActiveTool(omnibox::ToolMode::TOOL_MODE_IMAGE_GEN);
  ASSERT_FALSE(model_->GetInputState().image_gen_upload_active);

  contextual_search::InputStateModel* model = InstallModel();
  bool observed_image_gen_upload_active = false;
  bridge_->set_notify_callback(base::BindLambdaForTesting(
      [&](const base::UnguessableToken&, contextual_search::ContextUploadStatus,
          contextual_search::ContextUploadErrorType) {
        observed_image_gen_upload_active =
            model->GetInputState().image_gen_upload_active;
      }));

  StubSingleImage();

  bridge_->OnContextUploadStatusChanged(
      base::UnguessableToken::Create(), lens::MimeType::kImage,
      contextual_search::ContextUploadStatus::kProcessingSuggestSignalsReady,
      std::nullopt);

  EXPECT_TRUE(observed_image_gen_upload_active);
}

TEST_F(ComposeboxQueryControllerBridgeUploadStatusTest,
       FailedPendingTabNotifiesJavaFirstWithoutLatchingAimMode) {
  ComposeboxQueryControllerBridge::EnableDynamicAimFulfillment(
      *model_, omnibox::AimEligibilityResponse());
  ASSERT_FALSE(model_->GetInputState().will_fulfill_in_aim);

  const base::UnguessableToken token = base::UnguessableToken::Create();
  session_handle_.GetUploadedContextTokensForTesting().push_back(token);

  contextual_search::InputStateModel* model = InstallModel();
  std::vector<std::string> events;
  base::CallbackListSubscription sub = model->Subscribe(
      base::BindLambdaForTesting([&](const contextual_search::InputState& s) {
        EXPECT_FALSE(s.will_fulfill_in_aim);
        events.push_back("input_state");
      }));

  bridge_->set_notify_callback(base::BindLambdaForTesting(
      [&](const base::UnguessableToken& notified_token,
          contextual_search::ContextUploadStatus status,
          contextual_search::ContextUploadErrorType error_type) {
        EXPECT_EQ(notified_token, token);
        EXPECT_EQ(status,
                  contextual_search::ContextUploadStatus::kValidationFailed);
        EXPECT_EQ(
            error_type,
            contextual_search::ContextUploadErrorType::kBrowserProcessingError);
        events.push_back("upload_status");
        // Simulate Java synchronously removing the failed attachment via
        // `RemoveAttachment()`, which removes the orphaned token before
        // recalculating `InputStateModel`.
        session_handle_.GetUploadedContextTokensForTesting().clear();
      }));

  bridge_->OnContextUploadStatusChanged(
      token, lens::MimeType::kUnknown,
      contextual_search::ContextUploadStatus::kValidationFailed,
      contextual_search::ContextUploadErrorType::kBrowserProcessingError);

  EXPECT_FALSE(model->GetInputState().will_fulfill_in_aim);
  EXPECT_THAT(events, testing::ElementsAre("upload_status", "input_state"));
}

TEST_F(ComposeboxQueryControllerBridgeUploadStatusTest,
       NotifiesJavaWhenInputStateModelIsNull) {
  bridge_->ResetInputStateModel();
  const base::UnguessableToken token = base::UnguessableToken::Create();
  bool notified_java = false;
  bridge_->set_notify_callback(base::BindLambdaForTesting(
      [&](const base::UnguessableToken& notified_token,
          contextual_search::ContextUploadStatus status,
          contextual_search::ContextUploadErrorType error_type) {
        notified_java = true;
        EXPECT_EQ(notified_token, token);
        EXPECT_EQ(status,
                  contextual_search::ContextUploadStatus::kUploadFailed);
        EXPECT_EQ(error_type,
                  contextual_search::ContextUploadErrorType::kNetworkError);
      }));

  bridge_->OnContextUploadStatusChanged(
      token, lens::MimeType::kImage,
      contextual_search::ContextUploadStatus::kUploadFailed,
      contextual_search::ContextUploadErrorType::kNetworkError);

  EXPECT_TRUE(notified_java);
}

}  // namespace

class TestComposeboxQueryControllerBridge
    : public ComposeboxQueryControllerBridge {
 public:
  using NotifyCallback =
      base::RepeatingCallback<void(const base::UnguessableToken&,
                                   contextual_search::ContextUploadStatus,
                                   contextual_search::ContextUploadErrorType)>;

  explicit TestComposeboxQueryControllerBridge(
      std::unique_ptr<contextual_search::ContextualSearchSessionHandle>
          session_handle)
      : ComposeboxQueryControllerBridge(std::move(session_handle)) {}

  void set_notify_callback(NotifyCallback callback) {
    notify_callback_ = std::move(callback);
  }

  using ComposeboxQueryControllerBridge::OnGetPageContentFromCache;
  using ComposeboxQueryControllerBridge::StartTabContextUploadFlow;

  void AddPendingTabContextToken(const base::UnguessableToken& token) {
    pending_tab_context_tokens_.insert(token);
  }

 protected:
  // ComposeboxQueryControllerBridge:
  void NotifyJavaContextUploadStatusChanged(
      const base::UnguessableToken& context_token,
      contextual_search::ContextUploadStatus context_upload_status,
      contextual_search::ContextUploadErrorType error_type) override {
    if (notify_callback_) {
      notify_callback_.Run(context_token, context_upload_status, error_type);
    }
  }

 private:
  NotifyCallback notify_callback_;
};

namespace {

class ComposeboxQueryControllerBridgeTabContextTest : public testing::Test {
 protected:
  // testing::Test:
  void SetUp() override {
    auto session_handle = std::make_unique<testing::NiceMock<
        contextual_search::MockContextualSearchSessionHandle>>();
    session_handle_ = session_handle.get();
    ON_CALL(*session_handle_, GetController())
        .WillByDefault(testing::Return(&controller_));
    ON_CALL(*session_handle_, GetUploadedContextFileInfos())
        .WillByDefault([this] {
          return session_handle_
              ->ContextualSearchSessionHandle::GetUploadedContextFileInfos();
        });
    ON_CALL(controller_, GetFileInfo(testing::_))
        .WillByDefault(testing::Return(nullptr));
    EXPECT_CALL(controller_, AddObserver(testing::_)).Times(1);

    bridge_ = std::make_unique<TestComposeboxQueryControllerBridge>(
        std::move(session_handle));
  }

  void TearDown() override {
    session_handle_ = nullptr;
    bridge_.reset();
  }

  base::UnguessableToken AddPendingToken() {
    base::UnguessableToken token = base::UnguessableToken::Create();
    session_handle_->GetUploadedContextTokensForTesting().push_back(token);
    return token;
  }

  base::UnguessableToken AddPendingCaptureToken() {
    base::UnguessableToken token = AddPendingToken();
    bridge_->AddPendingTabContextToken(token);
    return token;
  }

  std::unique_ptr<lens::ContextualInputData> MakeValidTabContextData() {
    auto data = std::make_unique<lens::ContextualInputData>();
    data->context_input = std::vector<lens::ContextualInput>();
    data->context_input->emplace_back(std::vector<uint8_t>{1, 2, 3},
                                      lens::MimeType::kAnnotatedPageContent);
    return data;
  }

  content::BrowserTaskEnvironment task_environment_;
  testing::NiceMock<contextual_search::MockContextualSearchContextController>
      controller_;
  std::unique_ptr<TestComposeboxQueryControllerBridge> bridge_;
  raw_ptr<
      testing::NiceMock<contextual_search::MockContextualSearchSessionHandle>>
      session_handle_ = nullptr;
};

TEST_F(ComposeboxQueryControllerBridgeTabContextTest,
       CacheMissRemovesTokenBeforeNotifyingStatus) {
  base::UnguessableToken token = AddPendingToken();
  ASSERT_EQ(bridge_->GetAttachmentCount(), 1u);
  ASSERT_THAT(
      contextual_search::InputStateModel::GetCurrentInputTypes(session_handle_),
      testing::ElementsAre(omnibox::InputType::INPUT_TYPE_BROWSER_TAB));

  bool status_notified = false;
  bridge_->set_notify_callback(base::BindLambdaForTesting(
      [&](const base::UnguessableToken& context_token,
          contextual_search::ContextUploadStatus status,
          contextual_search::ContextUploadErrorType error_type) {
        status_notified = true;
        EXPECT_EQ(context_token, token);
        EXPECT_EQ(status,
                  contextual_search::ContextUploadStatus::kValidationFailed);
        EXPECT_EQ(
            error_type,
            contextual_search::ContextUploadErrorType::kBrowserProcessingError);
        // The token must already be removed before notifying Java and
        // refreshing `InputStateModel`.
        EXPECT_TRUE(session_handle_->GetUploadedContextTokens().empty());
        EXPECT_EQ(bridge_->GetAttachmentCount(), 0u);
        EXPECT_TRUE(contextual_search::InputStateModel::GetCurrentInputTypes(
                        session_handle_)
                        .empty());
      }));
  EXPECT_CALL(*session_handle_,
              StartTabContextUploadFlow(testing::_, testing::_, testing::_))
      .Times(0);

  bridge_->OnGetPageContentFromCache(token, base::TimeTicks::Now(),
                                     std::nullopt);

  EXPECT_TRUE(status_notified);
  EXPECT_TRUE(session_handle_->GetUploadedContextTokens().empty());
  EXPECT_EQ(bridge_->GetAttachmentCount(), 0u);
  EXPECT_TRUE(
      contextual_search::InputStateModel::GetCurrentInputTypes(session_handle_)
          .empty());
}

TEST_F(ComposeboxQueryControllerBridgeTabContextTest,
       CacheMissLiveTabRetryDoesNotLeakOldToken) {
  base::UnguessableToken cached_token = AddPendingToken();
  base::UnguessableToken retry_token = base::UnguessableToken::Create();

  // Simulates Java `FuseboxAttachmentModelList.onContextUploadStatusChanged`
  // calling `retryUpload` -> `addTabContext`, which mints a replacement token
  // and overwrites `mToken` without calling `removeAttachment(cached_token)`.
  bridge_->set_notify_callback(base::BindLambdaForTesting(
      [&](const base::UnguessableToken& context_token,
          contextual_search::ContextUploadStatus status,
          contextual_search::ContextUploadErrorType) {
        EXPECT_EQ(context_token, cached_token);
        EXPECT_EQ(status,
                  contextual_search::ContextUploadStatus::kValidationFailed);
        session_handle_->GetUploadedContextTokensForTesting().push_back(
            retry_token);
      }));

  bridge_->OnGetPageContentFromCache(cached_token, base::TimeTicks::Now(),
                                     std::nullopt);

  EXPECT_THAT(session_handle_->GetUploadedContextTokens(),
              testing::ElementsAre(retry_token));
  EXPECT_EQ(bridge_->GetAttachmentCount(), 1u);
  EXPECT_THAT(
      contextual_search::InputStateModel::GetCurrentInputTypes(session_handle_),
      testing::ElementsAre(omnibox::InputType::INPUT_TYPE_BROWSER_TAB));
}

TEST_F(ComposeboxQueryControllerBridgeTabContextTest,
       CachedPageContextWithoutAnnotatedContentRemovesOnlyFailedToken) {
  base::UnguessableToken existing_token = AddPendingToken();
  base::UnguessableToken empty_cached_token = AddPendingToken();
  ASSERT_EQ(bridge_->GetAttachmentCount(), 2u);

  bool status_notified = false;
  bridge_->set_notify_callback(base::BindLambdaForTesting(
      [&](const base::UnguessableToken& context_token,
          contextual_search::ContextUploadStatus status,
          contextual_search::ContextUploadErrorType error_type) {
        status_notified = true;
        EXPECT_EQ(context_token, empty_cached_token);
        EXPECT_EQ(status,
                  contextual_search::ContextUploadStatus::kValidationFailed);
        EXPECT_EQ(
            error_type,
            contextual_search::ContextUploadErrorType::kBrowserProcessingError);
        EXPECT_THAT(session_handle_->GetUploadedContextTokens(),
                    testing::ElementsAre(existing_token));
      }));
  EXPECT_CALL(*session_handle_,
              StartTabContextUploadFlow(testing::_, testing::_, testing::_))
      .Times(0);

  optimization_guide::proto::PageContext empty_page_context;
  empty_page_context.set_url("https://example.com/");
  empty_page_context.set_title("Example");
  bridge_->OnGetPageContentFromCache(empty_cached_token, base::TimeTicks::Now(),
                                     std::move(empty_page_context));

  EXPECT_TRUE(status_notified);
  EXPECT_THAT(session_handle_->GetUploadedContextTokens(),
              testing::ElementsAre(existing_token));
  EXPECT_EQ(bridge_->GetAttachmentCount(), 1u);
}

TEST_F(ComposeboxQueryControllerBridgeTabContextTest,
       EmptyTabCaptureRemovesTokenBeforeNotifyingStatus) {
  base::UnguessableToken null_data_token = AddPendingToken();
  base::UnguessableToken missing_input_token = AddPendingToken();

  int status_notifications = 0;
  bridge_->set_notify_callback(base::BindLambdaForTesting(
      [&](const base::UnguessableToken& context_token,
          contextual_search::ContextUploadStatus status,
          contextual_search::ContextUploadErrorType error_type) {
        ++status_notifications;
        EXPECT_EQ(status,
                  contextual_search::ContextUploadStatus::kValidationFailed);
        EXPECT_EQ(
            error_type,
            contextual_search::ContextUploadErrorType::kBrowserProcessingError);
        EXPECT_THAT(session_handle_->GetUploadedContextTokens(),
                    testing::Not(testing::Contains(context_token)));
      }));
  EXPECT_CALL(*session_handle_,
              StartTabContextUploadFlow(testing::_, testing::_, testing::_))
      .Times(0);

  bridge_->StartTabContextUploadFlow(null_data_token, std::nullopt,
                                     /*was_cached=*/false,
                                     base::TimeTicks::Now(), nullptr);
  bridge_->StartTabContextUploadFlow(
      missing_input_token, std::nullopt, /*was_cached=*/false,
      base::TimeTicks::Now(), std::make_unique<lens::ContextualInputData>());

  EXPECT_EQ(status_notifications, 2);
  EXPECT_TRUE(session_handle_->GetUploadedContextTokens().empty());
  EXPECT_EQ(bridge_->GetAttachmentCount(), 0u);
  EXPECT_TRUE(
      contextual_search::InputStateModel::GetCurrentInputTypes(session_handle_)
          .empty());
  // Follow-up cleanup from Java (`removeAttachment`) on non-live tabs remains
  // idempotent after the bridge has already removed the token.
  EXPECT_CALL(controller_, DeleteFile(testing::_)).Times(0);
  bridge_->RemoveAttachment(null_data_token.ToString());
  EXPECT_TRUE(session_handle_->GetUploadedContextTokens().empty());
}

TEST_F(ComposeboxQueryControllerBridgeTabContextTest,
       ValidCachedPageContextStartsUploadAndPreservesToken) {
  base::UnguessableToken token = AddPendingToken();

  bool status_notified = false;
  bridge_->set_notify_callback(base::BindLambdaForTesting(
      [&](const base::UnguessableToken&, contextual_search::ContextUploadStatus,
          contextual_search::ContextUploadErrorType) {
        status_notified = true;
      }));
  EXPECT_CALL(*session_handle_,
              StartTabContextUploadFlow(token, testing::NotNull(), testing::_))
      .Times(1);

  optimization_guide::proto::PageContext page_context;
  page_context.set_url("https://example.com/");
  page_context.set_title("Example");
  page_context.mutable_annotated_page_content();
  bridge_->OnGetPageContentFromCache(token, base::TimeTicks::Now(),
                                     std::move(page_context));

  EXPECT_FALSE(status_notified);
  EXPECT_THAT(session_handle_->GetUploadedContextTokens(),
              testing::ElementsAre(token));
  EXPECT_EQ(bridge_->GetAttachmentCount(), 1u);
}

TEST_F(ComposeboxQueryControllerBridgeTabContextTest,
       ControllerDestroyedResetsObservationBeforeBridgeDestruction) {
  EXPECT_CALL(controller_, RemoveObserver(bridge_.get())).Times(1);

  bridge_->OnControllerDestroyed();
  testing::Mock::VerifyAndClearExpectations(&controller_);

  EXPECT_CALL(controller_, RemoveObserver(testing::_)).Times(0);
  session_handle_ = nullptr;
  bridge_.reset();
}

TEST_F(ComposeboxQueryControllerBridgeTabContextTest,
       GetAimUrlDefersUntilTabContextUploadStarts) {
  base::UnguessableToken token = AddPendingCaptureToken();
  const GURL kInputUrl("https://www.google.com/search?q=test");
  const GURL kAimUrl("https://www.google.com/search?q=test&udm=50");

  GURL result_url;
  EXPECT_CALL(*session_handle_, CreateSearchUrl(testing::_, testing::_))
      .Times(0);
  bridge_->GetAimUrlFromInputState(
      kInputUrl,
      base::BindLambdaForTesting([&](GURL url) { result_url = url; }));
  testing::Mock::VerifyAndClearExpectations(session_handle_);
  EXPECT_TRUE(result_url.is_empty());

  testing::InSequence seq;
  EXPECT_CALL(*session_handle_,
              StartTabContextUploadFlow(token, testing::NotNull(), testing::_));
  EXPECT_CALL(*session_handle_, CreateSearchUrl(testing::_, testing::_))
      .WillOnce([&](std::unique_ptr<RequestInfo> info,
                    base::OnceCallback<void(GURL)> callback) {
        EXPECT_EQ(info->query_text, "test");
        std::move(callback).Run(kAimUrl);
      });

  bridge_->StartTabContextUploadFlow(
      token, std::nullopt,
      /*was_cached=*/false, base::TimeTicks::Now(), MakeValidTabContextData());
  task_environment_.RunUntilIdle();

  EXPECT_EQ(result_url, kAimUrl);
}

TEST_F(ComposeboxQueryControllerBridgeTabContextTest,
       GetAimUrlResumesAfterValidationFailedTabCapture) {
  base::UnguessableToken token = AddPendingCaptureToken();
  const GURL kInputUrl("https://www.google.com/search?q=test");
  const GURL kAimUrl("https://www.google.com/search?q=test&udm=50");

  GURL result_url;
  EXPECT_CALL(*session_handle_, CreateSearchUrl(testing::_, testing::_))
      .Times(0);
  bridge_->GetAimUrlFromInputState(
      kInputUrl,
      base::BindLambdaForTesting([&](GURL url) { result_url = url; }));
  testing::Mock::VerifyAndClearExpectations(session_handle_);

  EXPECT_CALL(*session_handle_,
              StartTabContextUploadFlow(testing::_, testing::_, testing::_))
      .Times(0);
  EXPECT_CALL(*session_handle_, CreateSearchUrl(testing::_, testing::_))
      .WillOnce([&](std::unique_ptr<RequestInfo>,
                    base::OnceCallback<void(GURL)> callback) {
        std::move(callback).Run(kAimUrl);
      });

  bridge_->OnGetPageContentFromCache(token, base::TimeTicks::Now(),
                                     std::nullopt);
  task_environment_.RunUntilIdle();

  EXPECT_EQ(result_url, kAimUrl);
}

TEST_F(ComposeboxQueryControllerBridgeTabContextTest,
       GetAimUrlWaitsForMultiplePendingTabCaptures) {
  base::UnguessableToken token1 = AddPendingCaptureToken();
  base::UnguessableToken token2 = AddPendingCaptureToken();
  const GURL kInputUrl("https://www.google.com/search?q=test");
  const GURL kAimUrl("https://www.google.com/search?q=test&udm=50");

  GURL result_url;
  EXPECT_CALL(*session_handle_, CreateSearchUrl(testing::_, testing::_))
      .Times(0);
  bridge_->GetAimUrlFromInputState(
      kInputUrl,
      base::BindLambdaForTesting([&](GURL url) { result_url = url; }));

  EXPECT_CALL(*session_handle_, StartTabContextUploadFlow(
                                    token1, testing::NotNull(), testing::_));
  bridge_->StartTabContextUploadFlow(
      token1, std::nullopt,
      /*was_cached=*/false, base::TimeTicks::Now(), MakeValidTabContextData());
  task_environment_.RunUntilIdle();
  testing::Mock::VerifyAndClearExpectations(session_handle_);
  EXPECT_TRUE(result_url.is_empty());

  EXPECT_CALL(*session_handle_, StartTabContextUploadFlow(
                                    token2, testing::NotNull(), testing::_));
  EXPECT_CALL(*session_handle_, CreateSearchUrl(testing::_, testing::_))
      .WillOnce([&](std::unique_ptr<RequestInfo>,
                    base::OnceCallback<void(GURL)> callback) {
        std::move(callback).Run(kAimUrl);
      });
  bridge_->StartTabContextUploadFlow(
      token2, std::nullopt,
      /*was_cached=*/false, base::TimeTicks::Now(), MakeValidTabContextData());
  task_environment_.RunUntilIdle();

  EXPECT_EQ(result_url, kAimUrl);
}

TEST_F(ComposeboxQueryControllerBridgeTabContextTest,
       RemoveAttachmentDrainsPendingTabCaptureAndResumesGetAimUrl) {
  base::UnguessableToken token = AddPendingCaptureToken();
  const GURL kInputUrl("https://www.google.com/search?q=test");
  const GURL kAimUrl("https://www.google.com/search?q=test&udm=50");

  GURL result_url;
  EXPECT_CALL(*session_handle_, CreateSearchUrl(testing::_, testing::_))
      .Times(0);
  bridge_->GetAimUrlFromInputState(
      kInputUrl,
      base::BindLambdaForTesting([&](GURL url) { result_url = url; }));
  testing::Mock::VerifyAndClearExpectations(session_handle_);

  EXPECT_CALL(*session_handle_, CreateSearchUrl(testing::_, testing::_))
      .WillOnce([&](std::unique_ptr<RequestInfo>,
                    base::OnceCallback<void(GURL)> callback) {
        std::move(callback).Run(kAimUrl);
      });

  bridge_->RemoveAttachment(token.ToString());
  task_environment_.RunUntilIdle();

  EXPECT_EQ(result_url, kAimUrl);
}

TEST_F(
    ComposeboxQueryControllerBridgeTabContextTest,
    RemoveAttachmentFollowedByNotifySessionAbandonedCancelsDeferredGetAimUrl) {
  base::UnguessableToken token = AddPendingCaptureToken();
  const GURL kInputUrl("https://www.google.com/search?q=test");

  int callback_count = 0;
  GURL result_url("https://placeholder.invalid/");
  EXPECT_CALL(*session_handle_, CreateSearchUrl(testing::_, testing::_))
      .Times(0);
  bridge_->GetAimUrlFromInputState(kInputUrl,
                                   base::BindLambdaForTesting([&](GURL url) {
                                     ++callback_count;
                                     result_url = std::move(url);
                                   }));

  // Mirrors FuseboxAttachmentModelList.remove() / clear() removing the last
  // attachment and immediately calling NotifySessionAbandoned().
  bridge_->RemoveAttachment(token.ToString());
  bridge_->NotifySessionAbandoned();
  EXPECT_EQ(callback_count, 0);
  task_environment_.RunUntilIdle();

  EXPECT_EQ(callback_count, 1);
  EXPECT_TRUE(result_url.is_empty());
}

TEST_F(ComposeboxQueryControllerBridgeTabContextTest,
       NotifySessionAbandonedCancelsDeferredGetAimUrl) {
  base::UnguessableToken token = AddPendingCaptureToken();
  const GURL kInputUrl("https://www.google.com/search?q=test");

  int callback_count = 0;
  GURL result_url("https://placeholder.invalid/");
  EXPECT_CALL(*session_handle_, CreateSearchUrl(testing::_, testing::_))
      .Times(0);
  bridge_->GetAimUrlFromInputState(kInputUrl,
                                   base::BindLambdaForTesting([&](GURL url) {
                                     ++callback_count;
                                     result_url = std::move(url);
                                   }));

  bridge_->NotifySessionAbandoned();
  EXPECT_EQ(callback_count, 0);
  bridge_->StartTabContextUploadFlow(
      token, std::nullopt,
      /*was_cached=*/false, base::TimeTicks::Now(), MakeValidTabContextData());
  task_environment_.RunUntilIdle();

  EXPECT_EQ(callback_count, 1);
  EXPECT_TRUE(result_url.is_empty());
}

TEST_F(ComposeboxQueryControllerBridgeTabContextTest,
       InterveningGetAimUrlSupersedesQueuedResumption) {
  base::UnguessableToken token = AddPendingCaptureToken();
  const GURL kFirstUrl("https://www.google.com/search?q=first");
  const GURL kSecondUrl("https://www.google.com/search?q=second");
  const GURL kSecondAimUrl("https://www.google.com/search?q=second&udm=50");

  int first_callback_count = 0;
  GURL first_result("https://placeholder.invalid/");
  bridge_->GetAimUrlFromInputState(kFirstUrl,
                                   base::BindLambdaForTesting([&](GURL url) {
                                     ++first_callback_count;
                                     first_result = std::move(url);
                                   }));

  // Finishes capture and posts `RunPendingSearchUrlRequest()` without running
  // it yet.
  EXPECT_CALL(*session_handle_,
              StartTabContextUploadFlow(token, testing::NotNull(), testing::_));
  bridge_->StartTabContextUploadFlow(
      token, std::nullopt,
      /*was_cached=*/false, base::TimeTicks::Now(), MakeValidTabContextData());

  // An intervening request arrives before the posted resumption task runs.
  // Only the second request should invoke `CreateSearchUrl()`, and the first
  // callback should resolve with an empty GURL.
  int second_callback_count = 0;
  GURL second_result;
  EXPECT_CALL(*session_handle_, CreateSearchUrl(testing::_, testing::_))
      .WillOnce([&](std::unique_ptr<RequestInfo> info,
                    base::OnceCallback<void(GURL)> callback) {
        EXPECT_EQ(info->query_text, "second");
        std::move(callback).Run(kSecondAimUrl);
      });
  bridge_->GetAimUrlFromInputState(kSecondUrl,
                                   base::BindLambdaForTesting([&](GURL url) {
                                     ++second_callback_count;
                                     second_result = std::move(url);
                                   }));

  task_environment_.RunUntilIdle();

  EXPECT_EQ(first_callback_count, 1);
  EXPECT_TRUE(first_result.is_empty());
  EXPECT_EQ(second_callback_count, 1);
  EXPECT_EQ(second_result, kSecondAimUrl);
}

}  // namespace
