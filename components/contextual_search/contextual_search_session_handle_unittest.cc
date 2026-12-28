// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/contextual_search/contextual_search_session_handle.h"

#include <concepts>
#include <memory>
#include <optional>

#include "base/functional/callback_helpers.h"
#include "base/strings/string_number_conversions.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/mock_callback.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/unguessable_token.h"
#include "components/contextual_search/contextual_search_metrics_recorder.h"
#include "components/contextual_search/contextual_search_service.h"
#include "components/contextual_search/mock_contextual_search_context_controller.h"
#include "components/contextual_tasks/public/features.h"
#include "components/contextual_tasks/public/query_contextualizer.h"
#include "components/lens/contextual_input.h"
#include "components/lens/lens_features.h"
#include "components/omnibox/common/composebox_features.h"
#include "components/prefs/testing_pref_service.h"
#include "components/sessions/core/session_id.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "mojo/public/cpp/base/big_buffer.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

using ::testing::_;

namespace contextual_search {

class MockTabValidator : public ContextualSearchSessionHandle::TabValidator {
 public:
  MockTabValidator() {
    ON_CALL(*this, IsTabValidAndPointingToUrl)
        .WillByDefault(testing::Return(true));
    ON_CALL(*this, IsTabOpen).WillByDefault(testing::Return(false));
  }

  MOCK_METHOD(bool, IsTabValidAndPointingToUrl, (const FileInfo&), (override));
  MOCK_METHOD(bool, IsTabOpen, (SessionID), (const, override));
  MOCK_METHOD(
      bool,
      AreUrlsEquivalent,
      (const GURL&, const std::string&, const GURL&, const std::string&),
      (override));
};

class ContextualSearchSessionHandleTest : public testing::Test {
 protected:
  explicit ContextualSearchSessionHandleTest(
      base::test::TaskEnvironment::TimeSource time_source =
          base::test::TaskEnvironment::TimeSource::DEFAULT)
      : task_environment_(time_source) {}

  void SetUp() override {
    auto mock_controller =
        std::make_unique<MockContextualSearchContextController>();
    mock_controller_ptr_ = mock_controller.get();

    auto metrics_recorder = std::make_unique<ContextualSearchMetricsRecorder>(
        ContextualSearchSource::kUnknown);

    service_ = std::make_unique<ContextualSearchService>(
        identity_test_env_.identity_manager(), nullptr, nullptr, nullptr,
        version_info::Channel::UNKNOWN, "",
        /*tab_validator=*/nullptr, base::DoNothing());

    handle_ = service_->CreateSessionForTesting(std::move(mock_controller),
                                                std::move(metrics_recorder));

    ContextualSearchService::RegisterProfilePrefs(prefs_.registry());
    handle_->CheckSearchContentSharingSettings(&prefs_);
  }

  base::test::TaskEnvironment task_environment_;
  signin::IdentityTestEnvironment identity_test_env_;
  TestingPrefServiceSimple prefs_;
  std::unique_ptr<ContextualSearchService> service_;
  std::unique_ptr<ContextualSearchSessionHandle> handle_;
  raw_ptr<MockContextualSearchContextController> mock_controller_ptr_;
  base::test::ScopedFeatureList feature_list_;
};

TEST_F(ContextualSearchSessionHandleTest,
       StartFileContextUploadFlow_FallbackToUnknown) {
  // Ensure the feature is disabled.
  feature_list_.InitAndDisableFeature(
      lens::features::kLensSendRawFileMediaTypes);

  base::UnguessableToken token = handle_->CreateContextToken();

  // Expect StartFileUploadFlow to be called.
  EXPECT_CALL(*mock_controller_ptr_, StartFileUploadFlow(token, _, _))
      .WillOnce([](const base::UnguessableToken& file_token,
                   std::unique_ptr<lens::ContextualInputData> input_data,
                   std::optional<lens::ImageEncodingOptions> image_options) {
        EXPECT_EQ(input_data->primary_content_type, lens::MimeType::kUnknown);
        EXPECT_EQ(input_data->upload_type,
                  lens::LensOverlayContextualInputUploadType::
                      CONTEXTUAL_INPUT_UPLOAD_TYPE_EXPLICIT);
      });

  mojo_base::BigBuffer buffer;
  handle_->StartFileContextUploadFlow(token, "test.txt", "text/plain",
                                      std::move(buffer), std::nullopt);
}

TEST_F(ContextualSearchSessionHandleTest,
       StartFileContextUploadFlow_SvgFallbackToUnknownWhenRawFilesEnabled) {
  // Ensure the feature is enabled.
  feature_list_.InitAndEnableFeature(
      lens::features::kLensSendRawFileMediaTypes);

  base::UnguessableToken token = handle_->CreateContextToken();

  // Expect `StartFileUploadFlow` to be called with `kUnknown` for SVG.
  EXPECT_CALL(*mock_controller_ptr_, StartFileUploadFlow(token, _, _))
      .WillOnce([](const base::UnguessableToken& file_token,
                   std::unique_ptr<lens::ContextualInputData> input_data,
                   std::optional<lens::ImageEncodingOptions> image_options) {
        EXPECT_EQ(input_data->primary_content_type, lens::MimeType::kUnknown);
      });

  mojo_base::BigBuffer buffer;
  handle_->StartFileContextUploadFlow(token, "test.svg", "image/svg+xml",
                                      std::move(buffer), std::nullopt);
}

TEST_F(ContextualSearchSessionHandleTest,
       StartFileContextUploadFlow_InfersHeicMimeTypeFromExtension) {
  base::UnguessableToken token = handle_->CreateContextToken();

  EXPECT_CALL(*mock_controller_ptr_, StartFileUploadFlow(token, _, _))
      .WillOnce([](const base::UnguessableToken& file_token,
                   std::unique_ptr<lens::ContextualInputData> input_data,
                   std::optional<lens::ImageEncodingOptions> image_options) {
        EXPECT_EQ(input_data->primary_content_type, lens::MimeType::kImage);
        EXPECT_EQ(input_data->mime_type_string, "image/heic");
      });

  mojo_base::BigBuffer buffer;
  handle_->StartFileContextUploadFlow(token, "IMG_1234.HEIC", "",
                                      std::move(buffer), std::nullopt);
}

TEST_F(ContextualSearchSessionHandleTest,
       StartFileContextUploadFlow_InfersHeifMimeTypeFromExtension) {
  base::UnguessableToken token = handle_->CreateContextToken();

  EXPECT_CALL(*mock_controller_ptr_, StartFileUploadFlow(token, _, _))
      .WillOnce([](const base::UnguessableToken& file_token,
                   std::unique_ptr<lens::ContextualInputData> input_data,
                   std::optional<lens::ImageEncodingOptions> image_options) {
        EXPECT_EQ(input_data->primary_content_type, lens::MimeType::kImage);
        EXPECT_EQ(input_data->mime_type_string, "image/heif");
      });

  mojo_base::BigBuffer buffer;
  handle_->StartFileContextUploadFlow(token, "photo.heif", "",
                                      std::move(buffer), std::nullopt);
}

TEST_F(ContextualSearchSessionHandleTest,
       StartFileContextUploadFlow_EmptyMimeTypeUnknownExtension) {
  base::UnguessableToken token = handle_->CreateContextToken();

  EXPECT_CALL(*mock_controller_ptr_, StartFileUploadFlow(token, _, _))
      .WillOnce([](const base::UnguessableToken& file_token,
                   std::unique_ptr<lens::ContextualInputData> input_data,
                   std::optional<lens::ImageEncodingOptions> image_options) {
        EXPECT_EQ(input_data->primary_content_type, lens::MimeType::kUnknown);
        EXPECT_EQ(input_data->mime_type_string, "");
      });

  mojo_base::BigBuffer buffer;
  handle_->StartFileContextUploadFlow(token, "notes.xyz", "", std::move(buffer),
                                      std::nullopt);
}

TEST_F(ContextualSearchSessionHandleTest,
       StartDriveContextUploadFlow_ValidToken) {
  base::UnguessableToken token = handle_->CreateContextToken();
  std::string test_drive_id = "test_drive_id";
  std::string test_resource_key = "test_resource_key";
  std::string test_mime_type = "application/vnd.google-apps.document";

  EXPECT_CALL(*mock_controller_ptr_, StartFileUploadFlow(token, _, _))
      .WillOnce([&](const base::UnguessableToken& file_token,
                    std::unique_ptr<lens::ContextualInputData> input_data,
                    std::optional<lens::ImageEncodingOptions> image_options) {
        EXPECT_EQ(input_data->primary_content_type, lens::MimeType::kUnknown);
        EXPECT_EQ(input_data->drive_id, test_drive_id);
        EXPECT_EQ(input_data->resource_key, test_resource_key);
        EXPECT_EQ(input_data->mime_type_string, test_mime_type);
        EXPECT_EQ(input_data->upload_type,
                  lens::LensOverlayContextualInputUploadType::
                      CONTEXTUAL_INPUT_UPLOAD_TYPE_EXPLICIT);
      });

  ContextualSearchSessionHandle::DriveUploadParams params;
  params.drive_id = test_drive_id;
  params.resource_key = test_resource_key;
  params.mime_type = test_mime_type;
  params.file_name = "test.doc";
  handle_->StartDriveContextUploadFlow(token, params);
}

TEST_F(ContextualSearchSessionHandleTest,
       StartDriveContextUploadFlow_InvalidToken) {
  base::UnguessableToken token = base::UnguessableToken::Create();

  EXPECT_CALL(*mock_controller_ptr_, StartFileUploadFlow(_, _, _)).Times(0);

  ContextualSearchSessionHandle::DriveUploadParams params;
  params.drive_id = "id";
  params.resource_key = "key";
  params.mime_type = "type";
  params.file_name = "name";
  handle_->StartDriveContextUploadFlow(token, params);
}

TEST_F(ContextualSearchSessionHandleTest,
       StartUrlContextUploadFlow_DoesNotSetUploadType) {
  base::UnguessableToken token = handle_->CreateContextToken();
  std::string test_url = "https://www.google.com";

  EXPECT_CALL(*mock_controller_ptr_, StartFileUploadFlow(token, _, _))
      .WillOnce([&](const base::UnguessableToken& file_token,
                    std::unique_ptr<lens::ContextualInputData> input_data,
                    std::optional<lens::ImageEncodingOptions> image_options) {
        EXPECT_EQ(input_data->primary_content_type, lens::MimeType::kUnknown);
        EXPECT_EQ(input_data->parsed_url, test_url);
        EXPECT_FALSE(input_data->upload_type.has_value());
      });

  handle_->StartUrlContextUploadFlow(token, test_url);
}

TEST_F(ContextualSearchSessionHandleTest,
       StartTabContextUploadFlow_ValidToken) {
  base::UnguessableToken token = handle_->CreateContextToken();
  EXPECT_TRUE(
      std::ranges::contains(handle_->GetUploadedContextTokens(), token));

  EXPECT_CALL(*mock_controller_ptr_, StartFileUploadFlow(token, _, _))
      .WillOnce([&](const base::UnguessableToken& file_token,
                    std::unique_ptr<lens::ContextualInputData> input_data,
                    std::optional<lens::ImageEncodingOptions> image_options) {
        EXPECT_EQ(input_data->primary_content_type,
                  lens::MimeType::kAnnotatedPageContent);
        EXPECT_EQ(input_data->upload_type,
                  lens::LensOverlayContextualInputUploadType::
                      CONTEXTUAL_INPUT_UPLOAD_TYPE_EXPLICIT);
      });

  auto contextual_input_data = std::make_unique<lens::ContextualInputData>();
  contextual_input_data->primary_content_type =
      lens::MimeType::kAnnotatedPageContent;
  handle_->StartTabContextUploadFlow(token, std::move(contextual_input_data),
                                     std::nullopt);
  EXPECT_TRUE(
      std::ranges::contains(handle_->GetUploadedContextTokens(), token));
}

TEST_F(ContextualSearchSessionHandleTest,
       StartTabContextUploadFlow_NullContextualInputData_SafelyHandled) {
  base::UnguessableToken token1 = handle_->CreateContextToken();
  base::UnguessableToken token2 = handle_->CreateContextToken();
  EXPECT_TRUE(
      std::ranges::contains(handle_->GetUploadedContextTokens(), token1));
  EXPECT_TRUE(
      std::ranges::contains(handle_->GetUploadedContextTokens(), token2));

  EXPECT_CALL(*mock_controller_ptr_, StartFileUploadFlow(_, _, _)).Times(0);

  handle_->StartTabContextUploadFlow(token1, nullptr, std::nullopt);

  EXPECT_FALSE(
      std::ranges::contains(handle_->GetUploadedContextTokens(), token1));
  EXPECT_TRUE(
      std::ranges::contains(handle_->GetUploadedContextTokens(), token2));
}

TEST_F(ContextualSearchSessionHandleTest,
       StartTabContextUploadFlow_UnknownToken) {
  base::UnguessableToken existing_token = handle_->CreateContextToken();
  base::UnguessableToken unknown_token = base::UnguessableToken::Create();

  EXPECT_CALL(*mock_controller_ptr_, StartFileUploadFlow(_, _, _)).Times(0);

  // Calling with nullptr on an unknown token should safely no-op without
  // affecting existing tokens.
  handle_->StartTabContextUploadFlow(unknown_token, nullptr, std::nullopt);
  EXPECT_TRUE(std::ranges::contains(handle_->GetUploadedContextTokens(),
                                    existing_token));

  // Calling with non-null data on an unknown token should also safely no-op.
  auto contextual_input_data = std::make_unique<lens::ContextualInputData>();
  handle_->StartTabContextUploadFlow(
      unknown_token, std::move(contextual_input_data), std::nullopt);
  EXPECT_TRUE(std::ranges::contains(handle_->GetUploadedContextTokens(),
                                    existing_token));
}

TEST_F(ContextualSearchSessionHandleTest,
       StartTabContextUploadFlow_RecordsAccountMatchesHistogram_Match) {
  base::HistogramTester histogram_tester;

  AccountInfo primary = identity_test_env_.MakePrimaryAccountAvailable(
      "primary@example.com", signin::ConsentLevel::kSignin);
  identity_test_env_.SetCookieAccounts(
      {{std::string(primary.GetEmail()), primary.GetGaiaId()},
       {"secondary@example.com",
        signin::GetTestGaiaIdForEmail("secondary@example.com")}});

  handle_->set_current_url(GURL("https://www.google.com/search?authuser=0"));

  base::UnguessableToken token = handle_->CreateContextToken();
  EXPECT_CALL(*mock_controller_ptr_, StartFileUploadFlow(token, _, _)).Times(1);

  auto contextual_input_data = std::make_unique<lens::ContextualInputData>();
  contextual_input_data->primary_content_type =
      lens::MimeType::kAnnotatedPageContent;
  handle_->StartTabContextUploadFlow(token, std::move(contextual_input_data),
                                     std::nullopt);

  histogram_tester.ExpectUniqueSample(
      "ContextualSearch.TabContextAdded.AccountMatches", true, 1);
}

TEST_F(ContextualSearchSessionHandleTest,
       StartTabContextUploadFlow_RecordsAccountMatchesHistogram_Mismatch) {
  base::HistogramTester histogram_tester;

  AccountInfo primary = identity_test_env_.MakePrimaryAccountAvailable(
      "primary@example.com", signin::ConsentLevel::kSignin);
  identity_test_env_.SetCookieAccounts(
      {{std::string(primary.GetEmail()), primary.GetGaiaId()},
       {"secondary@example.com",
        signin::GetTestGaiaIdForEmail("secondary@example.com")}});

  handle_->set_current_url(GURL("https://www.google.com/search?authuser=1"));

  base::UnguessableToken token = handle_->CreateContextToken();
  EXPECT_CALL(*mock_controller_ptr_, StartFileUploadFlow(token, _, _)).Times(1);

  auto contextual_input_data = std::make_unique<lens::ContextualInputData>();
  contextual_input_data->primary_content_type =
      lens::MimeType::kAnnotatedPageContent;
  handle_->StartTabContextUploadFlow(token, std::move(contextual_input_data),
                                     std::nullopt);

  histogram_tester.ExpectUniqueSample(
      "ContextualSearch.TabContextAdded.AccountMatches", false, 1);
}

TEST_F(
    ContextualSearchSessionHandleTest,
    StartTabContextUploadFlow_RecordsAccountMatchesHistogram_NoUrlUsesAuthUserIndex) {
  AccountInfo primary = identity_test_env_.MakePrimaryAccountAvailable(
      "primary@example.com", signin::ConsentLevel::kSignin);
  identity_test_env_.SetCookieAccounts(
      {{std::string(primary.GetEmail()), primary.GetGaiaId()},
       {"secondary@example.com",
        signin::GetTestGaiaIdForEmail("secondary@example.com")}});

  // With a URL without a user index (e.g. `chrome://new-tab-page` on the NTP or
  // `https://www.google.com/search` without `authuser`) and default
  // `auth_user_index_ = 0`, checks the first account in the cookie jar (matches
  // primary).
  handle_->set_current_url(GURL("chrome://new-tab-page"));
  {
    base::HistogramTester histogram_tester;
    base::UnguessableToken token = handle_->CreateContextToken();
    EXPECT_CALL(*mock_controller_ptr_, StartFileUploadFlow(token, _, _))
        .Times(1);

    auto contextual_input_data = std::make_unique<lens::ContextualInputData>();
    contextual_input_data->primary_content_type =
        lens::MimeType::kAnnotatedPageContent;
    handle_->StartTabContextUploadFlow(token, std::move(contextual_input_data),
                                       std::nullopt);

    histogram_tester.ExpectUniqueSample(
        "ContextualSearch.TabContextAdded.AccountMatches", true, 1);
  }

  // When auth_user_index_ is set to 1 via handshake and URL has no user index,
  // checks the account at auth_user_index_ (mismatch).
  handle_->set_auth_user_index(1);
  {
    base::HistogramTester histogram_tester;
    base::UnguessableToken token = handle_->CreateContextToken();
    EXPECT_CALL(*mock_controller_ptr_, StartFileUploadFlow(token, _, _))
        .Times(1);

    auto contextual_input_data = std::make_unique<lens::ContextualInputData>();
    contextual_input_data->primary_content_type =
        lens::MimeType::kAnnotatedPageContent;
    handle_->StartTabContextUploadFlow(token, std::move(contextual_input_data),
                                       std::nullopt);

    histogram_tester.ExpectUniqueSample(
        "ContextualSearch.TabContextAdded.AccountMatches", false, 1);
  }
}

TEST_F(ContextualSearchSessionHandleTest,
       StartModalityChipUploadFlow_DoesNotSetUploadType) {
  base::UnguessableToken token = handle_->CreateContextToken();
  auto modality_chip_props = std::make_unique<lens::ModalityChipProps>();

  EXPECT_CALL(*mock_controller_ptr_, StartFileUploadFlow(token, _, _))
      .WillOnce([&](const base::UnguessableToken& file_token,
                    std::unique_ptr<lens::ContextualInputData> input_data,
                    std::optional<lens::ImageEncodingOptions> image_options) {
        EXPECT_FALSE(input_data->upload_type.has_value());
      });

  handle_->StartModalityChipUploadFlow(token, std::move(modality_chip_props));
}

TEST_F(ContextualSearchSessionHandleTest, PreviousTurnsAppended) {
  EXPECT_TRUE(handle_->previous_turns().empty());

  contextual_tasks::ThreadTurn turn1;
  turn1.query = "first query";
  handle_->AddThreadTurn(turn1);
  ASSERT_EQ(handle_->previous_turns().size(), 1u);
  EXPECT_EQ(handle_->previous_turns()[0].query, "first query");

  contextual_tasks::ThreadTurn turn2;
  turn2.query = "second query";
  handle_->AddThreadTurn(turn2);
  ASSERT_EQ(handle_->previous_turns().size(), 2u);
  EXPECT_EQ(handle_->previous_turns()[0].query, "first query");
  EXPECT_EQ(handle_->previous_turns()[1].query, "second query");
}

TEST_F(ContextualSearchSessionHandleTest, GetSubmittedContextTabTitles) {
  base::UnguessableToken token1 = handle_->CreateContextToken();
  base::UnguessableToken token2 = handle_->CreateContextToken();

  FileInfo file_info1;
  file_info1.file_token = token1;
  file_info1.tab_title = "title 1";

  FileInfo file_info2;
  file_info2.file_token = token2;

  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(token1))
      .WillRepeatedly(testing::Return(&file_info1));
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(token2))
      .WillRepeatedly(testing::Return(&file_info2));

  handle_->SetSubmittedContextTokens({token1, token2});

  std::vector<std::string> tab_titles = handle_->GetSubmittedContextTabTitles();
  ASSERT_EQ(tab_titles.size(), 1u);
  EXPECT_EQ(tab_titles[0], "title 1");
}

TEST_F(ContextualSearchSessionHandleTest,
       NotifyQuerySubmittedSessionState_TabAttachmentCount) {
  base::HistogramTester histogram_tester;

  FileInfo tab_info;
  tab_info.file_token = base::UnguessableToken::Create();
  tab_info.mime_type = lens::MimeType::kAnnotatedPageContent;
  tab_info.tab_url = GURL("https://www.google.com");

  std::vector<FileInfo> file_infos = {tab_info};

  handle_->NotifyQuerySubmittedSessionState(file_infos, /*query_text_length=*/5);

  histogram_tester.ExpectUniqueSample(
      "ContextualSearch.Query.AttachmentCount.Tab.Unknown", 1, 1);
}

TEST_F(ContextualSearchSessionHandleTest,
       CreateClientToAimRequest_PopulatesRemovedContexts_InvalidInBrowser) {
  // Enable the feature to keep tabs in `uploaded_context_tokens_` across turns.
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitWithFeatures(
      {omnibox::kContextManagementInComposebox,
       lens::features::kLensDeleteContextOnPageNavigation},
      {});

  auto mock_validator = std::make_unique<MockTabValidator>();
  MockTabValidator* mock_validator_ptr = mock_validator.get();

  auto mock_controller =
      std::make_unique<MockContextualSearchContextController>();
  MockContextualSearchContextController* local_mock_controller_ptr =
      mock_controller.get();

  auto local_service = std::make_unique<ContextualSearchService>(
      nullptr, nullptr, nullptr, nullptr, version_info::Channel::UNKNOWN, "",
      std::move(mock_validator), base::DoNothing());

  auto local_handle = local_service->CreateSessionForTesting(
      std::move(mock_controller), nullptr);
  local_handle->CheckSearchContentSharingSettings(&prefs_);

  // Create a tab context token.
  base::UnguessableToken tab_token = local_handle->CreateContextToken();

  FileInfo tab_file_info;
  tab_file_info.file_token = tab_token;
  tab_file_info.tab_session_id = SessionID::FromSerializedValue(1);
  lens::LensOverlayRequestId req_id;
  req_id.set_uuid(12345);
  tab_file_info.request_id = req_id;

  EXPECT_CALL(*local_mock_controller_ptr, GetFileInfo(tab_token))
      .WillRepeatedly(testing::Return(&tab_file_info));

  // --- First submission (Query 1) ---
  auto request_info1 = std::make_unique<
      ContextualSearchContextController::CreateClientToAimRequestInfo>();
  EXPECT_CALL(*local_mock_controller_ptr, CreateClientToAimRequest(_))
      .WillOnce(
          [](std::unique_ptr<
              ContextualSearchContextController::CreateClientToAimRequestInfo>
                 info) { return lens::ClientToAimMessage(); });
  local_handle->CreateClientToAimRequest(std::move(request_info1));

  // --- Second submission (Query 2) ---
  // Tab A is still in uploaded_context_tokens_, but now invalid in browser.
  EXPECT_CALL(*mock_validator_ptr,
              IsTabValidAndPointingToUrl(testing::Ref(tab_file_info)))
      .WillRepeatedly(testing::Return(false));

  auto request_info2 = std::make_unique<
      ContextualSearchContextController::CreateClientToAimRequestInfo>();

  std::unique_ptr<
      ContextualSearchContextController::CreateClientToAimRequestInfo>
      captured_info;
  EXPECT_CALL(*local_mock_controller_ptr, CreateClientToAimRequest(_))
      .WillOnce(
          [&](std::unique_ptr<
              ContextualSearchContextController::CreateClientToAimRequestInfo>
                  info) {
            captured_info = std::move(info);
            return lens::ClientToAimMessage();
          });

  local_handle->CreateClientToAimRequest(std::move(request_info2));

  // Verify removed_contexts includes the request ID for the deleted tab.
  // Note: `persisted_tabs_` must NOT be erased during `DeleteFile` so its
  // `request_id` remains available here for `removed_contexts`.
  ASSERT_TRUE(captured_info);
  ASSERT_EQ(captured_info->removed_contexts.size(), 1u);
  EXPECT_EQ(captured_info->removed_contexts[0].uuid(), 12345u);
}

TEST_F(
    ContextualSearchSessionHandleTest,
    CreateClientToAimRequest_SmartTabSharingToggledOff_AddsUploadedContextIdsToRemovedContexts) {
  auto mock_validator = std::make_unique<MockTabValidator>();
  auto mock_controller =
      std::make_unique<MockContextualSearchContextController>();
  MockContextualSearchContextController* local_mock_controller_ptr =
      mock_controller.get();

  auto local_service = std::make_unique<ContextualSearchService>(
      nullptr, nullptr, nullptr, nullptr, version_info::Channel::UNKNOWN, "",
      std::move(mock_validator), base::DoNothing());

  auto local_handle = local_service->CreateSessionForTesting(
      std::move(mock_controller), nullptr);
  local_handle->CheckSearchContentSharingSettings(&prefs_);

  local_handle->set_smart_tab_sharing_active(true);
  local_handle->set_smart_tab_sharing_toggled_since_last_turn(false);

  // Create a tab context token.
  base::UnguessableToken tab_token = local_handle->CreateContextToken();

  FileInfo tab_file_info;
  tab_file_info.file_token = tab_token;
  tab_file_info.tab_session_id = SessionID::FromSerializedValue(1);
  lens::LensOverlayRequestId req_id;
  req_id.set_uuid(99999);
  tab_file_info.request_id = req_id;

  EXPECT_CALL(*local_mock_controller_ptr, GetFileInfo(tab_token))
      .WillRepeatedly(testing::Return(&tab_file_info));

  // Submit Query 1.
  auto request_info1 = std::make_unique<
      ContextualSearchContextController::CreateClientToAimRequestInfo>();
  EXPECT_CALL(*local_mock_controller_ptr, CreateClientToAimRequest(_))
      .WillOnce(
          [](std::unique_ptr<
              ContextualSearchContextController::CreateClientToAimRequestInfo>
                 info) { return lens::ClientToAimMessage(); });
  local_handle->CreateClientToAimRequest(std::move(request_info1));

  // SmartTabSharing explicitly toggled off prior to Query 2.
  local_handle->OnSmartTabSharingToggled(false);

  // Verify that submitted context tokens and persisted tabs are cleared immediately on toggle.
  EXPECT_TRUE(local_handle->GetSubmittedContextTokens().empty());
  EXPECT_TRUE(local_handle->GetSubmittedContextFileInfos().empty());
  EXPECT_TRUE(local_handle->GetPersistedTabs().empty());
  EXPECT_EQ(local_handle->sts_toggled_removed_contexts().size(), 1u);

  auto request_info2 = std::make_unique<
      ContextualSearchContextController::CreateClientToAimRequestInfo>();

  std::unique_ptr<
      ContextualSearchContextController::CreateClientToAimRequestInfo>
      captured_info;
  EXPECT_CALL(*local_mock_controller_ptr, CreateClientToAimRequest(_))
      .WillOnce(
          [&](std::unique_ptr<
              ContextualSearchContextController::CreateClientToAimRequestInfo>
                  info) {
            captured_info = std::move(info);
            return lens::ClientToAimMessage();
          });

  local_handle->CreateClientToAimRequest(std::move(request_info2));

  // Assert: removed_contexts contains the uploaded context ID.
  ASSERT_TRUE(captured_info);
  ASSERT_EQ(captured_info->removed_contexts.size(), 1u);
  EXPECT_EQ(captured_info->removed_contexts[0].uuid(), 99999u);

  // Subsequent turn (Query 3): verify flag is reset and removed_contexts is not re-populated.
  auto request_info3 = std::make_unique<
      ContextualSearchContextController::CreateClientToAimRequestInfo>();

  std::unique_ptr<
      ContextualSearchContextController::CreateClientToAimRequestInfo>
      captured_info3;
  EXPECT_CALL(*local_mock_controller_ptr, CreateClientToAimRequest(_))
      .WillOnce(
          [&](std::unique_ptr<
              ContextualSearchContextController::CreateClientToAimRequestInfo>
                  info) {
            captured_info3 = std::move(info);
            return lens::ClientToAimMessage();
          });

  local_handle->CreateClientToAimRequest(std::move(request_info3));

  ASSERT_TRUE(captured_info3);
  EXPECT_TRUE(captured_info3->removed_contexts.empty());
}

TEST_F(
    ContextualSearchSessionHandleTest,
    CreateClientToAimRequest_SmartTabSharingToggledOn_AddsUploadedContextIdsToRemovedContexts) {
  auto mock_validator = std::make_unique<MockTabValidator>();
  auto mock_controller =
      std::make_unique<MockContextualSearchContextController>();
  MockContextualSearchContextController* local_mock_controller_ptr =
      mock_controller.get();

  auto local_service = std::make_unique<ContextualSearchService>(
      nullptr, nullptr, nullptr, nullptr, version_info::Channel::UNKNOWN, "",
      std::move(mock_validator), base::DoNothing());

  auto local_handle = local_service->CreateSessionForTesting(
      std::move(mock_controller), nullptr);
  local_handle->CheckSearchContentSharingSettings(&prefs_);
  local_handle->set_smart_tab_sharing_active(false);
  local_handle->set_smart_tab_sharing_toggled_since_last_turn(false);

  // Create a tab context token.
  base::UnguessableToken tab_token = local_handle->CreateContextToken();

  FileInfo tab_file_info;
  tab_file_info.file_token = tab_token;
  tab_file_info.tab_session_id = SessionID::FromSerializedValue(1);
  lens::LensOverlayRequestId req_id;
  req_id.set_uuid(99999);
  tab_file_info.request_id = req_id;

  EXPECT_CALL(*local_mock_controller_ptr, GetFileInfo(tab_token))
      .WillRepeatedly(testing::Return(&tab_file_info));

  // Submit Query 1 with SmartTabSharing inactive by default.
  auto request_info1 = std::make_unique<
      ContextualSearchContextController::CreateClientToAimRequestInfo>();
  EXPECT_CALL(*local_mock_controller_ptr, CreateClientToAimRequest(_))
      .WillOnce(
          [](std::unique_ptr<
              ContextualSearchContextController::CreateClientToAimRequestInfo>
                 info) { return lens::ClientToAimMessage(); });
  local_handle->CreateClientToAimRequest(std::move(request_info1));

  // SmartTabSharing explicitly toggled on prior to Query 2.
  local_handle->OnSmartTabSharingToggled(true);

  // Verify that submitted context tokens and persisted tabs are cleared immediately on toggle.
  EXPECT_TRUE(local_handle->GetSubmittedContextTokens().empty());
  EXPECT_TRUE(local_handle->GetSubmittedContextFileInfos().empty());
  EXPECT_TRUE(local_handle->GetPersistedTabs().empty());
  EXPECT_EQ(local_handle->sts_toggled_removed_contexts().size(), 1u);

  auto request_info2 = std::make_unique<
      ContextualSearchContextController::CreateClientToAimRequestInfo>();

  std::unique_ptr<
      ContextualSearchContextController::CreateClientToAimRequestInfo>
      captured_info;
  EXPECT_CALL(*local_mock_controller_ptr, CreateClientToAimRequest(_))
      .WillOnce(
          [&](std::unique_ptr<
              ContextualSearchContextController::CreateClientToAimRequestInfo>
                  info) {
            captured_info = std::move(info);
            return lens::ClientToAimMessage();
          });

  local_handle->CreateClientToAimRequest(std::move(request_info2));

  // Assert: removed_contexts contains the uploaded context ID.
  ASSERT_TRUE(captured_info);
  ASSERT_EQ(captured_info->removed_contexts.size(), 1u);
  EXPECT_EQ(captured_info->removed_contexts[0].uuid(), 99999u);

  // Subsequent turn (Query 3): verify flag is reset and removed_contexts is not
  // re-populated.
  auto request_info3 = std::make_unique<
      ContextualSearchContextController::CreateClientToAimRequestInfo>();

  std::unique_ptr<
      ContextualSearchContextController::CreateClientToAimRequestInfo>
      captured_info3;
  EXPECT_CALL(*local_mock_controller_ptr, CreateClientToAimRequest(_))
      .WillOnce(
          [&](std::unique_ptr<
              ContextualSearchContextController::CreateClientToAimRequestInfo>
                  info) {
            captured_info3 = std::move(info);
            return lens::ClientToAimMessage();
          });

  local_handle->CreateClientToAimRequest(std::move(request_info3));

  ASSERT_TRUE(captured_info3);
  EXPECT_TRUE(captured_info3->removed_contexts.empty());
}

TEST_F(ContextualSearchSessionHandleTest,
       SetSmartTabSharingActiveDoesNotClearContext) {
  auto mock_validator = std::make_unique<MockTabValidator>();
  auto mock_controller =
      std::make_unique<MockContextualSearchContextController>();
  MockContextualSearchContextController* local_mock_controller_ptr =
      mock_controller.get();
  auto local_service = std::make_unique<ContextualSearchService>(
      nullptr, nullptr, nullptr, nullptr, version_info::Channel::UNKNOWN, "",
      std::move(mock_validator), base::DoNothing());
  auto local_handle = local_service->CreateSessionForTesting(
      std::move(mock_controller), nullptr);
  local_handle->CheckSearchContentSharingSettings(&prefs_);
  local_handle->set_smart_tab_sharing_active(true);

  base::UnguessableToken tab_token = local_handle->CreateContextToken();
  FileInfo tab_file_info;
  tab_file_info.file_token = tab_token;
  tab_file_info.tab_session_id = SessionID::FromSerializedValue(1);
  lens::LensOverlayRequestId req_id;
  req_id.set_uuid(99999);
  tab_file_info.request_id = req_id;
  EXPECT_CALL(*local_mock_controller_ptr, GetFileInfo(tab_token))
      .WillRepeatedly(testing::Return(&tab_file_info));

  auto request_info1 = std::make_unique<
      ContextualSearchContextController::CreateClientToAimRequestInfo>();
  EXPECT_CALL(*local_mock_controller_ptr, CreateClientToAimRequest(_))
      .WillOnce(testing::Return(lens::ClientToAimMessage()));
  local_handle->CreateClientToAimRequest(std::move(request_info1));

  // Programmatic state update (e.g. post-submit auto-reset) must preserve
  // submitted tokens and persisted tabs for favicon restoration and underlines.
  local_handle->set_smart_tab_sharing_active(false);
  EXPECT_FALSE(local_handle->GetSubmittedContextTokens().empty());
  EXPECT_FALSE(local_handle->GetPersistedTabs().empty());
  EXPECT_TRUE(local_handle->sts_toggled_removed_contexts().empty());
}

TEST_F(ContextualSearchSessionHandleTest,
       OnSmartTabSharingToggled_True_PreservesSmartTabSelectionContexts) {
  auto mock_validator = std::make_unique<MockTabValidator>();
  auto mock_controller =
      std::make_unique<MockContextualSearchContextController>();
  MockContextualSearchContextController* local_mock_controller_ptr =
      mock_controller.get();
  auto local_service = std::make_unique<ContextualSearchService>(
      nullptr, nullptr, nullptr, nullptr, version_info::Channel::UNKNOWN, "",
      std::move(mock_validator), base::DoNothing());
  auto local_handle = local_service->CreateSessionForTesting(
      std::move(mock_controller), nullptr);
  local_handle->CheckSearchContentSharingSettings(&prefs_);
  local_handle->set_smart_tab_sharing_active(true);

  base::UnguessableToken tab_token = local_handle->CreateContextToken();
  FileInfo tab_file_info;
  tab_file_info.file_token = tab_token;
  tab_file_info.tab_session_id = SessionID::FromSerializedValue(1);
  tab_file_info.tab_url = GURL("https://example.com");
  tab_file_info.is_implicit_upload = true;
  tab_file_info.input_data = std::make_unique<lens::ContextualInputData>();
  tab_file_info.input_data->was_smart_tab_selection = true;
  lens::LensOverlayRequestId req_id;
  req_id.set_uuid(99999);
  tab_file_info.request_id = req_id;
  EXPECT_CALL(*local_mock_controller_ptr, GetFileInfo(tab_token))
      .WillRepeatedly(testing::Return(&tab_file_info));

  auto request_info1 = std::make_unique<
      ContextualSearchContextController::CreateClientToAimRequestInfo>();
  EXPECT_CALL(*local_mock_controller_ptr, CreateClientToAimRequest(_))
      .WillOnce(testing::Return(lens::ClientToAimMessage()));
  local_handle->CreateClientToAimRequest(std::move(request_info1));

  // Simulate post-submit auto-reset (ShouldToggleOffAfterSubmit() == true).
  local_handle->set_smart_tab_sharing_active(false);

  // User re-enables Smart Tab Sharing in a subsequent turn.
  local_handle->OnSmartTabSharingToggled(true);

  // Existing STS contexts from the initial turn must remain preserved and
  // active.
  EXPECT_FALSE(local_handle->GetSubmittedContextTokens().empty());
  EXPECT_FALSE(local_handle->GetPersistedTabs().empty());
  EXPECT_TRUE(local_handle->sts_toggled_removed_contexts().empty());
  EXPECT_FALSE(tab_file_info.is_superceded);
  EXPECT_FALSE(local_handle->IsTabDeselected(SessionID::FromSerializedValue(1),
                                             GURL("https://example.com"), ""));
}

TEST_F(
    ContextualSearchSessionHandleTest,
    OnSmartTabSharingToggled_FalseThenTrue_PreservesDeselectedTabsAndClearsOnCreateSearchUrl) {
  auto mock_validator = std::make_unique<MockTabValidator>();
  ON_CALL(*mock_validator, AreUrlsEquivalent)
      .WillByDefault(testing::Return(true));
  auto mock_controller =
      std::make_unique<MockContextualSearchContextController>();
  MockContextualSearchContextController* local_mock_controller_ptr =
      mock_controller.get();
  auto local_service = std::make_unique<ContextualSearchService>(
      nullptr, nullptr, nullptr, nullptr, version_info::Channel::UNKNOWN, "",
      std::move(mock_validator), base::DoNothing());
  auto local_handle = local_service->CreateSessionForTesting(
      std::move(mock_controller),
      std::make_unique<ContextualSearchMetricsRecorder>(
          ContextualSearchSource::kOmnibox));
  local_handle->CheckSearchContentSharingSettings(&prefs_);
  local_handle->set_smart_tab_sharing_active(true);

  base::UnguessableToken tab_token = local_handle->CreateContextToken();
  FileInfo tab_file_info;
  tab_file_info.file_token = tab_token;
  tab_file_info.tab_session_id = SessionID::FromSerializedValue(1);
  tab_file_info.tab_url = GURL("https://example.com");
  tab_file_info.is_implicit_upload = true;
  tab_file_info.input_data = std::make_unique<lens::ContextualInputData>();
  tab_file_info.input_data->was_smart_tab_selection = true;
  lens::LensOverlayRequestId req_id;
  req_id.set_uuid(99999);
  tab_file_info.request_id = req_id;
  EXPECT_CALL(*local_mock_controller_ptr, GetFileInfo(tab_token))
      .WillRepeatedly(testing::Return(&tab_file_info));

  auto request_info1 = std::make_unique<
      ContextualSearchContextController::CreateClientToAimRequestInfo>();
  EXPECT_CALL(*local_mock_controller_ptr, CreateClientToAimRequest(_))
      .WillOnce(testing::Return(lens::ClientToAimMessage()));
  local_handle->CreateClientToAimRequest(std::move(request_info1));

  // Manually toggle STS OFF: persisted_tabs_ is cleared and tab is deselected.
  local_handle->OnSmartTabSharingToggled(false);
  EXPECT_TRUE(local_handle->smart_tab_sharing_toggled_since_last_turn());
  EXPECT_TRUE(local_handle->GetPersistedTabs().empty());
  EXPECT_TRUE(local_handle->IsTabDeselected(SessionID::FromSerializedValue(1),
                                            GURL("https://example.com"), ""));

  // Manually toggle STS ON then OFF again: deselected_tabs_urls_ must remain
  // populated so previous-turn tabs do not become re-underlined.
  local_handle->OnSmartTabSharingToggled(true);
  EXPECT_TRUE(local_handle->IsTabDeselected(SessionID::FromSerializedValue(1),
                                            GURL("https://example.com"), ""));
  local_handle->OnSmartTabSharingToggled(false);
  EXPECT_TRUE(local_handle->IsTabDeselected(SessionID::FromSerializedValue(1),
                                            GURL("https://example.com"), ""));

  // Submitting via CreateSearchUrl must reset
  // smart_tab_sharing_toggled_since_last_turn_ and
  // sts_toggled_removed_contexts_.
  auto search_url_info = std::make_unique<
      ContextualSearchContextController::CreateSearchUrlRequestInfo>();
  EXPECT_CALL(*local_mock_controller_ptr, CreateSearchUrl(_, _)).Times(1);
  local_handle->CreateSearchUrl(std::move(search_url_info), base::DoNothing());
  EXPECT_FALSE(local_handle->smart_tab_sharing_toggled_since_last_turn());
  EXPECT_TRUE(local_handle->sts_toggled_removed_contexts().empty());
}

TEST_F(ContextualSearchSessionHandleTest,
       GetSubmittedContextFileInfos_IncludesPersistedTabsAcrossTurns) {
  auto mock_validator = std::make_unique<MockTabValidator>();
  auto mock_controller =
      std::make_unique<MockContextualSearchContextController>();
  MockContextualSearchContextController* local_mock_controller_ptr =
      mock_controller.get();
  auto local_service = std::make_unique<ContextualSearchService>(
      nullptr, nullptr, nullptr, nullptr, version_info::Channel::UNKNOWN, "",
      std::move(mock_validator), base::DoNothing());
  auto local_handle = local_service->CreateSessionForTesting(
      std::move(mock_controller), nullptr);
  local_handle->CheckSearchContentSharingSettings(&prefs_);

  base::UnguessableToken tab_token1 = local_handle->CreateContextToken();
  FileInfo tab_file_info1;
  tab_file_info1.file_token = tab_token1;
  tab_file_info1.tab_session_id = SessionID::FromSerializedValue(1);
  tab_file_info1.tab_url = GURL("https://example.com/1");
  lens::LensOverlayRequestId req_id1;
  req_id1.set_uuid(11111);
  tab_file_info1.request_id = req_id1;
  EXPECT_CALL(*local_mock_controller_ptr, GetFileInfo(tab_token1))
      .WillRepeatedly(testing::Return(&tab_file_info1));

  auto request_info1 = std::make_unique<
      ContextualSearchContextController::CreateClientToAimRequestInfo>();
  EXPECT_CALL(*local_mock_controller_ptr, CreateClientToAimRequest(_))
      .WillOnce(testing::Return(lens::ClientToAimMessage()));
  local_handle->CreateClientToAimRequest(std::move(request_info1));

  // Clear submitted context tokens as happens when the server responds to the
  // initial turn.
  local_handle->ClearSubmittedContextTokens();
  EXPECT_TRUE(local_handle->GetSubmittedContextTokens().empty());

  // persisted_tabs_ still holds tab_token1, so GetSubmittedContextFileInfos()
  // must continue returning it for subsequent turns.
  auto file_infos = local_handle->GetSubmittedContextFileInfos();
  ASSERT_EQ(file_infos.size(), 1u);
  EXPECT_EQ(file_infos[0].file_token, tab_token1);
}

TEST_F(ContextualSearchSessionHandleTest,
       CreateClientToAimRequest_FlagDisabled_TabOpen_DoesNotSignalDeletion) {
  // Disable the feature so tabs are cleared from uploaded_context_tokens_
  // (simulating flag disabled).
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitWithFeatures(
      {lens::features::kLensDeleteContextOnPageNavigation},
      {omnibox::kContextManagementInComposebox});

  auto mock_validator = std::make_unique<MockTabValidator>();
  MockTabValidator* mock_validator_ptr = mock_validator.get();

  auto mock_controller =
      std::make_unique<MockContextualSearchContextController>();
  MockContextualSearchContextController* local_mock_controller_ptr =
      mock_controller.get();

  auto local_service = std::make_unique<ContextualSearchService>(
      nullptr, nullptr, nullptr, nullptr, version_info::Channel::UNKNOWN, "",
      std::move(mock_validator), base::DoNothing());

  auto local_handle = local_service->CreateSessionForTesting(
      std::move(mock_controller), nullptr);
  local_handle->CheckSearchContentSharingSettings(&prefs_);

  // Create a tab context token.
  base::UnguessableToken tab_token = local_handle->CreateContextToken();

  FileInfo tab_file_info;
  tab_file_info.file_token = tab_token;
  tab_file_info.tab_session_id = SessionID::FromSerializedValue(1);
  lens::LensOverlayRequestId req_id;
  req_id.set_uuid(12345);
  tab_file_info.request_id = req_id;

  EXPECT_CALL(*local_mock_controller_ptr, GetFileInfo(tab_token))
      .WillRepeatedly(testing::Return(&tab_file_info));

  // --- First submission (Query 1) ---
  auto request_info1 = std::make_unique<
      ContextualSearchContextController::CreateClientToAimRequestInfo>();
  EXPECT_CALL(*local_mock_controller_ptr, CreateClientToAimRequest(_))
      .WillOnce(
          [](std::unique_ptr<
              ContextualSearchContextController::CreateClientToAimRequestInfo>
                 info) { return lens::ClientToAimMessage(); });
  local_handle->CreateClientToAimRequest(std::move(request_info1));

  // --- Second submission (Query 2) ---
  // Tab A is still open in browser.
  EXPECT_CALL(*mock_validator_ptr,
              IsTabValidAndPointingToUrl(testing::Ref(tab_file_info)))
      .WillOnce(testing::Return(true));

  auto request_info2 = std::make_unique<
      ContextualSearchContextController::CreateClientToAimRequestInfo>();

  std::unique_ptr<
      ContextualSearchContextController::CreateClientToAimRequestInfo>
      captured_info;
  EXPECT_CALL(*local_mock_controller_ptr, CreateClientToAimRequest(_))
      .WillOnce(
          [&](std::unique_ptr<
              ContextualSearchContextController::CreateClientToAimRequestInfo>
                  info) {
            captured_info = std::move(info);
            return lens::ClientToAimMessage();
          });

  local_handle->CreateClientToAimRequest(std::move(request_info2));

  ASSERT_TRUE(captured_info);
  EXPECT_TRUE(captured_info->removed_contexts.empty());
}

TEST_F(ContextualSearchSessionHandleTest,
       CreateClientToAimRequest_FlagDisabled_TabClosed_SignalsDeletion) {
  // Disable the feature so tabs are cleared from uploaded_context_tokens_
  // (simulating flag disabled).
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitWithFeatures(
      {lens::features::kLensDeleteContextOnPageNavigation},
      {omnibox::kContextManagementInComposebox});

  auto mock_validator = std::make_unique<MockTabValidator>();
  MockTabValidator* mock_validator_ptr = mock_validator.get();

  auto mock_controller =
      std::make_unique<MockContextualSearchContextController>();
  MockContextualSearchContextController* local_mock_controller_ptr =
      mock_controller.get();

  auto local_service = std::make_unique<ContextualSearchService>(
      nullptr, nullptr, nullptr, nullptr, version_info::Channel::UNKNOWN, "",
      std::move(mock_validator), base::DoNothing());

  auto local_handle = local_service->CreateSessionForTesting(
      std::move(mock_controller), nullptr);
  local_handle->CheckSearchContentSharingSettings(&prefs_);

  // Create a tab context token.
  base::UnguessableToken tab_token = local_handle->CreateContextToken();

  FileInfo tab_file_info;
  tab_file_info.file_token = tab_token;
  tab_file_info.tab_session_id = SessionID::FromSerializedValue(1);
  lens::LensOverlayRequestId req_id;
  req_id.set_uuid(12345);
  tab_file_info.request_id = req_id;

  EXPECT_CALL(*local_mock_controller_ptr, GetFileInfo(tab_token))
      .WillRepeatedly(testing::Return(&tab_file_info));

  // --- First submission (Query 1) ---
  auto request_info1 = std::make_unique<
      ContextualSearchContextController::CreateClientToAimRequestInfo>();
  EXPECT_CALL(*local_mock_controller_ptr, CreateClientToAimRequest(_))
      .WillOnce(
          [](std::unique_ptr<
              ContextualSearchContextController::CreateClientToAimRequestInfo>
                 info) { return lens::ClientToAimMessage(); });
  local_handle->CreateClientToAimRequest(std::move(request_info1));

  // --- Second submission (Query 2) ---
  // Tab A is closed in browser.
  EXPECT_CALL(*mock_validator_ptr,
              IsTabValidAndPointingToUrl(testing::Ref(tab_file_info)))
      .WillOnce(testing::Return(false));

  auto request_info2 = std::make_unique<
      ContextualSearchContextController::CreateClientToAimRequestInfo>();

  std::unique_ptr<
      ContextualSearchContextController::CreateClientToAimRequestInfo>
      captured_info;
  EXPECT_CALL(*local_mock_controller_ptr, CreateClientToAimRequest(_))
      .WillOnce(
          [&](std::unique_ptr<
              ContextualSearchContextController::CreateClientToAimRequestInfo>
                  info) {
            captured_info = std::move(info);
            return lens::ClientToAimMessage();
          });

  local_handle->CreateClientToAimRequest(std::move(request_info2));

  ASSERT_TRUE(captured_info);
  ASSERT_EQ(captured_info->removed_contexts.size(), 1u);
  EXPECT_EQ(captured_info->removed_contexts[0].uuid(), 12345u);
}

TEST_F(
    ContextualSearchSessionHandleTest,
    CreateClientToAimRequest_Recontextualization_DeletesOldTokensButDoesNotDeleteTabInServer) {
  // Enable the feature to keep tabs in uploaded_context_tokens_ across turns.
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitWithFeatures(
      {omnibox::kContextManagementInComposebox,
       lens::features::kLensDeleteContextOnPageNavigation},
      {});

  auto mock_validator = std::make_unique<MockTabValidator>();
  MockTabValidator* mock_validator_ptr = mock_validator.get();

  auto mock_controller =
      std::make_unique<MockContextualSearchContextController>();
  MockContextualSearchContextController* local_mock_controller_ptr =
      mock_controller.get();

  auto local_service = std::make_unique<ContextualSearchService>(
      nullptr, nullptr, nullptr, nullptr, version_info::Channel::UNKNOWN, "",
      std::move(mock_validator), base::DoNothing());

  auto local_handle = local_service->CreateSessionForTesting(
      std::move(mock_controller), nullptr);
  local_handle->CheckSearchContentSharingSettings(&prefs_);

  // 1. Upload Tab A (version 1).
  base::UnguessableToken tab_token1 = local_handle->CreateContextToken();
  FileInfo tab_file_info1;
  tab_file_info1.file_token = tab_token1;
  tab_file_info1.tab_session_id = SessionID::FromSerializedValue(1);
  lens::LensOverlayRequestId req_id1;
  req_id1.set_uuid(12345);
  req_id1.set_sequence_id(1);
  tab_file_info1.request_id = req_id1;
  tab_file_info1.is_superceded = false;

  EXPECT_CALL(*local_mock_controller_ptr, GetFileInfo(tab_token1))
      .WillRepeatedly(testing::Return(&tab_file_info1));

  // Submit Query 1.
  auto request_info1 = std::make_unique<
      ContextualSearchContextController::CreateClientToAimRequestInfo>();
  EXPECT_CALL(*local_mock_controller_ptr, CreateClientToAimRequest(_))
      .WillOnce(
          [](std::unique_ptr<
              ContextualSearchContextController::CreateClientToAimRequestInfo>
                 info) { return lens::ClientToAimMessage(); });
  local_handle->CreateClientToAimRequest(std::move(request_info1));

  // 2. Recontextualize: Upload Tab A (version 2).
  // This marks version 1 as superceded.
  tab_file_info1.is_superceded = true;

  base::UnguessableToken tab_token2 = local_handle->CreateContextToken();
  FileInfo tab_file_info2;
  tab_file_info2.file_token = tab_token2;
  tab_file_info2.tab_session_id = SessionID::FromSerializedValue(1);
  lens::LensOverlayRequestId req_id2;
  req_id2.set_uuid(12345);
  req_id2.set_sequence_id(2);
  tab_file_info2.request_id = req_id2;
  tab_file_info2.is_superceded = false;

  EXPECT_CALL(*local_mock_controller_ptr, GetFileInfo(tab_token2))
      .WillRepeatedly(testing::Return(&tab_file_info2));

  // Validator should be called for the ACTIVE token (`tab_token2`).
  // Tab A is still valid in browser.
  EXPECT_CALL(*mock_validator_ptr,
              IsTabValidAndPointingToUrl(testing::Ref(tab_file_info2)))
      .WillOnce(testing::Return(true));
  // Validator should NOT be called for `tab_token1` because it is superceded.
  EXPECT_CALL(*mock_validator_ptr,
              IsTabValidAndPointingToUrl(testing::Ref(tab_file_info1)))
      .Times(0);

  // Submit Query 2.
  auto request_info2 = std::make_unique<
      ContextualSearchContextController::CreateClientToAimRequestInfo>();

  std::unique_ptr<
      ContextualSearchContextController::CreateClientToAimRequestInfo>
      captured_info;
  EXPECT_CALL(*local_mock_controller_ptr, CreateClientToAimRequest(_))
      .WillOnce(
          [&](std::unique_ptr<
              ContextualSearchContextController::CreateClientToAimRequestInfo>
                  info) {
            captured_info = std::move(info);
            return lens::ClientToAimMessage();
          });

  local_handle->CreateClientToAimRequest(std::move(request_info2));

  // Verify that NO deleted contexts are reported.
  ASSERT_TRUE(captured_info);
  EXPECT_TRUE(captured_info->removed_contexts.empty());

  // Verify that the navigated `tab_token1` is removed, and only `tab_token2`
  // remains in `persisted_tabs_` and `uploaded_context_tokens_` and
  // `submitted_context_tokens`.
  const auto& persisted_tabs = local_handle->GetPersistedTabs();
  EXPECT_EQ(persisted_tabs.size(), 1u);
  auto it = persisted_tabs.find(SessionID::FromSerializedValue(1));
  ASSERT_NE(it, persisted_tabs.end());
  EXPECT_EQ(it->second.first, tab_token2);
  EXPECT_THAT(local_handle->GetSubmittedContextTokens(),
              testing::UnorderedElementsAre(tab_token2));
}

TEST_F(ContextualSearchSessionHandleTest,
       CreateClientToAimRequest_Recontextualization_Invalid_DeletesOld) {
  // Enable the feature to keep tabs in `uploaded_context_tokens_` across turns.
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitWithFeatures(
      {omnibox::kContextManagementInComposebox,
       lens::features::kLensDeleteContextOnPageNavigation},
      {});

  auto mock_validator = std::make_unique<MockTabValidator>();
  MockTabValidator* mock_validator_ptr = mock_validator.get();

  auto mock_controller =
      std::make_unique<MockContextualSearchContextController>();
  MockContextualSearchContextController* local_mock_controller_ptr =
      mock_controller.get();

  auto local_service = std::make_unique<ContextualSearchService>(
      nullptr, nullptr, nullptr, nullptr, version_info::Channel::UNKNOWN, "",
      std::move(mock_validator), base::DoNothing());

  auto local_handle = local_service->CreateSessionForTesting(
      std::move(mock_controller), nullptr);
  local_handle->CheckSearchContentSharingSettings(&prefs_);

  // 1. Upload Tab A (version 1).
  base::UnguessableToken tab_token1 = local_handle->CreateContextToken();
  FileInfo tab_file_info1;
  tab_file_info1.file_token = tab_token1;
  tab_file_info1.tab_session_id = SessionID::FromSerializedValue(1);
  lens::LensOverlayRequestId req_id1;
  req_id1.set_uuid(12345);
  req_id1.set_sequence_id(1);
  tab_file_info1.request_id = req_id1;
  tab_file_info1.is_superceded = false;

  EXPECT_CALL(*local_mock_controller_ptr, GetFileInfo(tab_token1))
      .WillRepeatedly(testing::Return(&tab_file_info1));

  // Submit Query 1.
  auto request_info1 = std::make_unique<
      ContextualSearchContextController::CreateClientToAimRequestInfo>();
  EXPECT_CALL(*local_mock_controller_ptr, CreateClientToAimRequest(_))
      .WillOnce(
          [](std::unique_ptr<
              ContextualSearchContextController::CreateClientToAimRequestInfo>
                 info) { return lens::ClientToAimMessage(); });
  local_handle->CreateClientToAimRequest(std::move(request_info1));

  // 2. Recontextualize: Upload Tab A (version 2).
  tab_file_info1.is_superceded = true;

  base::UnguessableToken tab_token2 = local_handle->CreateContextToken();
  FileInfo tab_file_info2;
  tab_file_info2.file_token = tab_token2;
  tab_file_info2.tab_session_id = SessionID::FromSerializedValue(1);
  lens::LensOverlayRequestId req_id2;
  req_id2.set_uuid(12345);
  req_id2.set_sequence_id(2);
  tab_file_info2.request_id = req_id2;
  tab_file_info2.is_superceded = false;

  EXPECT_CALL(*local_mock_controller_ptr, GetFileInfo(tab_token2))
      .WillRepeatedly(testing::Return(&tab_file_info2));

  // Validator should be called for active token (`tab_token2`), and returns
  // false (e.g. tab is still open, but navigated away from `tab_token2`'s URL).
  EXPECT_CALL(*mock_validator_ptr,
              IsTabValidAndPointingToUrl(testing::Ref(tab_file_info2)))
      .WillRepeatedly(testing::Return(false));
  EXPECT_CALL(*mock_validator_ptr, IsTabOpen(SessionID::FromSerializedValue(1)))
      .WillRepeatedly(testing::Return(true));

  // Submit Query 2.
  auto request_info2 = std::make_unique<
      ContextualSearchContextController::CreateClientToAimRequestInfo>();

  std::unique_ptr<
      ContextualSearchContextController::CreateClientToAimRequestInfo>
      captured_info;
  EXPECT_CALL(*local_mock_controller_ptr, CreateClientToAimRequest(_))
      .WillOnce(
          [&](std::unique_ptr<
              ContextualSearchContextController::CreateClientToAimRequestInfo>
                  info) {
            captured_info = std::move(info);
            return lens::ClientToAimMessage();
          });

  local_handle->CreateClientToAimRequest(std::move(request_info2));

  // Verify that version 1 request ID is reported as deleted and the invalid
  // replacement `tab_token2` is also removed rather than submitted.
  ASSERT_TRUE(captured_info);
  ASSERT_EQ(captured_info->removed_contexts.size(), 1u);
  EXPECT_EQ(captured_info->removed_contexts[0].sequence_id(), 1);
  EXPECT_TRUE(captured_info->file_tokens.empty());
}

TEST_F(ContextualSearchSessionHandleTest,
       CreateClientToAimRequest_TabClosed_RemovesFromSubmittedAndUploaded) {
  // Enable the feature to keep tabs in `uploaded_context_tokens_` across turns.
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitWithFeatures(
      {omnibox::kContextManagementInComposebox,
       lens::features::kLensDeleteContextOnPageNavigation},
      {});

  auto mock_validator = std::make_unique<MockTabValidator>();
  MockTabValidator* mock_validator_ptr = mock_validator.get();

  auto mock_controller =
      std::make_unique<MockContextualSearchContextController>();
  MockContextualSearchContextController* local_mock_controller_ptr =
      mock_controller.get();

  auto local_service = std::make_unique<ContextualSearchService>(
      nullptr, nullptr, nullptr, nullptr, version_info::Channel::UNKNOWN, "",
      std::move(mock_validator), base::DoNothing());

  auto local_handle = local_service->CreateSessionForTesting(
      std::move(mock_controller), nullptr);
  local_handle->CheckSearchContentSharingSettings(&prefs_);

  // 1. Upload Tab A.
  base::UnguessableToken tab_token = local_handle->CreateContextToken();
  FileInfo tab_file_info;
  tab_file_info.file_token = tab_token;
  tab_file_info.tab_session_id = SessionID::FromSerializedValue(1);
  lens::LensOverlayRequestId req_id;
  req_id.set_uuid(12345);
  req_id.set_sequence_id(1);
  tab_file_info.request_id = req_id;
  tab_file_info.is_superceded = false;

  EXPECT_CALL(*local_mock_controller_ptr, GetFileInfo(tab_token))
      .WillRepeatedly(testing::Return(&tab_file_info));

  // Submit Query 1.
  auto request_info1 = std::make_unique<
      ContextualSearchContextController::CreateClientToAimRequestInfo>();
  EXPECT_CALL(*local_mock_controller_ptr, CreateClientToAimRequest(_))
      .WillOnce(
          [](std::unique_ptr<
              ContextualSearchContextController::CreateClientToAimRequestInfo>
                 info) { return lens::ClientToAimMessage(); });
  local_handle->CreateClientToAimRequest(std::move(request_info1));

  // Verify it is in `persisted_tabs` and submitted context tokens list, but
  // cleared from uploaded list.
  const auto& persisted_tabs = local_handle->GetPersistedTabs();
  EXPECT_EQ(persisted_tabs.size(), 1u);
  auto it = persisted_tabs.find(SessionID::FromSerializedValue(1));
  ASSERT_NE(it, persisted_tabs.end());
  EXPECT_EQ(it->second.first, tab_token);
  EXPECT_THAT(local_handle->GetUploadedContextTokens(),
              testing::Not(testing::Contains(tab_token)));
  EXPECT_THAT(local_handle->GetSubmittedContextTokens(),
              testing::Contains(tab_token));

  // 2. Tab is closed in browser.
  EXPECT_CALL(*mock_validator_ptr,
              IsTabValidAndPointingToUrl(testing::Ref(tab_file_info)))
      .WillRepeatedly(testing::Return(false));

  // Submit Query 2.
  auto request_info2 = std::make_unique<
      ContextualSearchContextController::CreateClientToAimRequestInfo>();
  EXPECT_CALL(*local_mock_controller_ptr, CreateClientToAimRequest(_))
      .WillOnce(
          [](std::unique_ptr<
              ContextualSearchContextController::CreateClientToAimRequestInfo>
                 info) { return lens::ClientToAimMessage(); });
  local_handle->CreateClientToAimRequest(std::move(request_info2));

  // Verify it is removed from all lists.
  EXPECT_TRUE(local_handle->GetPersistedTabs().empty());
  EXPECT_THAT(local_handle->GetUploadedContextTokens(),
              testing::Not(testing::Contains(tab_token)));
  EXPECT_THAT(local_handle->GetSubmittedContextTokens(),
              testing::Not(testing::Contains(tab_token)));
}

TEST_F(ContextualSearchSessionHandleTest,
       CreateSearchUrl_PopulatesPersistedTabs) {
  auto local_mock_controller =
      std::make_unique<MockContextualSearchContextController>();
  auto* local_mock_controller_ptr = local_mock_controller.get();

  auto local_handle = service_->CreateSessionForTesting(
      std::move(local_mock_controller),
      std::make_unique<ContextualSearchMetricsRecorder>(
          ContextualSearchSource::kUnknown));
  local_handle->CheckSearchContentSharingSettings(&prefs_);

  base::UnguessableToken token1 = local_handle->CreateContextToken();
  FileInfo file_info1;
  SessionID session_id1 = SessionID::NewUnique();
  file_info1.tab_session_id = session_id1;
  file_info1.tab_url = GURL("https://example.com");
  lens::LensOverlayRequestId req_id1;
  req_id1.set_sequence_id(1);
  file_info1.request_id = req_id1;
  EXPECT_CALL(*local_mock_controller_ptr, GetFileInfo(token1))
      .WillRepeatedly(testing::Return(&file_info1));

  auto request_info = std::make_unique<
      ContextualSearchContextController::CreateSearchUrlRequestInfo>();
  request_info->file_tokens = {token1};

  EXPECT_CALL(*local_mock_controller_ptr, CreateSearchUrl(_, _));

  local_handle->CreateSearchUrl(std::move(request_info), base::DoNothing());

  // Verify `persisted_tabs_` has `token1`.
  const auto& persisted_tabs = local_handle->GetPersistedTabs();
  ASSERT_EQ(persisted_tabs.size(), 1u);
  auto it = persisted_tabs.find(session_id1);
  ASSERT_NE(it, persisted_tabs.end());
  EXPECT_EQ(it->second.first, token1);
  EXPECT_EQ(it->second.second.sequence_id(), 1);
}

TEST_F(ContextualSearchSessionHandleTest, IsTabToken_ValidatesTabSessionId) {
  auto local_mock_controller =
      std::make_unique<MockContextualSearchContextController>();
  auto* local_mock_controller_ptr = local_mock_controller.get();

  auto local_handle = service_->CreateSessionForTesting(
      std::move(local_mock_controller), nullptr);
  local_handle->CheckSearchContentSharingSettings(&prefs_);

  // Token for a real browser tab (has valid `tab_session_id`).
  base::UnguessableToken tab_token = local_handle->CreateContextToken();
  FileInfo tab_file_info;
  tab_file_info.file_token = tab_token;
  tab_file_info.tab_session_id = SessionID::FromSerializedValue(1);

  // Token for a manual file (`tab_title` = "document.pdf", but no
  // `tab_session_id`).
  base::UnguessableToken file_token = local_handle->CreateContextToken();
  FileInfo file_info;
  file_info.file_token = file_token;
  file_info.tab_title = "document.pdf";

  // Token with invalid `tab_session_id`.
  base::UnguessableToken invalid_tab_token = local_handle->CreateContextToken();
  FileInfo invalid_tab_info;
  invalid_tab_info.file_token = invalid_tab_token;
  invalid_tab_info.tab_session_id = SessionID::InvalidValue();

  // Unknown token (not in controller).
  base::UnguessableToken unknown_token = base::UnguessableToken::Create();

  EXPECT_CALL(*local_mock_controller_ptr, GetFileInfo(tab_token))
      .WillRepeatedly(testing::Return(&tab_file_info));
  EXPECT_CALL(*local_mock_controller_ptr, GetFileInfo(file_token))
      .WillRepeatedly(testing::Return(&file_info));
  EXPECT_CALL(*local_mock_controller_ptr, GetFileInfo(invalid_tab_token))
      .WillRepeatedly(testing::Return(&invalid_tab_info));
  EXPECT_CALL(*local_mock_controller_ptr, GetFileInfo(unknown_token))
      .WillRepeatedly(testing::Return(nullptr));

  // Verify `IsTabToken` results.
  EXPECT_TRUE(local_handle->IsTabTokenForTesting(tab_token));
  EXPECT_FALSE(local_handle->IsTabTokenForTesting(file_token));
  EXPECT_FALSE(local_handle->IsTabTokenForTesting(invalid_tab_token));
  EXPECT_FALSE(local_handle->IsTabTokenForTesting(unknown_token));
}

TEST_F(ContextualSearchSessionHandleTest,
       DeleteTabContext_RestoredTab_Succeeds) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitAndEnableFeatureWithParameters(
      omnibox::kContextManagementInComposebox,
      {{"enable_tab_deselection", "true"}});

  auto local_mock_controller =
      std::make_unique<MockContextualSearchContextController>();
  auto* local_mock_controller_ptr = local_mock_controller.get();

  auto local_handle = service_->CreateSessionForTesting(
      std::move(local_mock_controller),
      std::make_unique<ContextualSearchMetricsRecorder>(
          ContextualSearchSource::kUnknown));
  local_handle->CheckSearchContentSharingSettings(&prefs_);

  // Populate `persisted_tabs_` to mock a restored tab.
  base::UnguessableToken token1 = base::UnguessableToken::Create();
  SessionID session_id1 = SessionID::NewUnique();
  lens::LensOverlayRequestId req_id1;
  local_handle->SetPersistedTabs({{session_id1, {token1, req_id1}}});
  local_handle->SetSubmittedContextTokens({token1});

  // Verify GetTokenForTab can find it.
  EXPECT_EQ(local_handle->GetTokenForTab(session_id1), token1);

  FileInfo file_info1;
  file_info1.file_token = token1;
  file_info1.tab_session_id = session_id1;
  file_info1.tab_url = GURL("https://example.com");
  EXPECT_CALL(*local_mock_controller_ptr, GetFileInfo(token1))
      .WillRepeatedly(testing::Return(&file_info1));

  // Perform deletion of the restored tab.
  EXPECT_TRUE(local_handle->DeleteFile(token1));

  // Verify it is deselected.
  EXPECT_TRUE(local_handle->IsTabDeselected(session_id1,
                                            GURL("https://example.com"), ""));
}

TEST_F(ContextualSearchSessionHandleTest,
       DeleteFile_UploadedTabBeforeSubmissionPreventsPersistence) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitAndEnableFeature(
      omnibox::kContextManagementInComposebox);

  auto mock_controller =
      std::make_unique<MockContextualSearchContextController>();
  MockContextualSearchContextController* mock_controller_ptr =
      mock_controller.get();

  auto local_handle =
      service_->CreateSessionForTesting(std::move(mock_controller), nullptr);
  local_handle->CheckSearchContentSharingSettings(&prefs_);

  base::UnguessableToken tab_token = local_handle->CreateContextToken();
  FileInfo tab_info;
  tab_info.file_token = tab_token;
  tab_info.tab_session_id = SessionID::FromSerializedValue(1);

  EXPECT_CALL(*mock_controller_ptr, GetFileInfo(tab_token))
      .WillRepeatedly(testing::Return(&tab_info));
  EXPECT_CALL(*mock_controller_ptr, DeleteFile(tab_token))
      .WillOnce(testing::Return(true));

  // Deleting uploaded tab BEFORE submission REMOVES it from
  // uploaded tokens and controller.
  EXPECT_TRUE(local_handle->DeleteFile(tab_token));
  EXPECT_TRUE(local_handle->GetUploadedContextTokens().empty());

  // Subsequent CreateClientToAimRequest should not persist this tab.
  auto request_info = std::make_unique<
      ContextualSearchContextController::CreateClientToAimRequestInfo>();
  EXPECT_CALL(*mock_controller_ptr, CreateClientToAimRequest(_))
      .WillOnce(testing::Return(lens::ClientToAimMessage()));
  local_handle->CreateClientToAimRequest(std::move(request_info));

  EXPECT_TRUE(local_handle->GetPersistedTabs().empty());
}

TEST_F(ContextualSearchSessionHandleTest,
       DeleteFile_UploadedFileDeletionDoesNotAffectExistingPersistentTabs) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitAndEnableFeature(
      omnibox::kContextManagementInComposebox);

  auto mock_controller =
      std::make_unique<MockContextualSearchContextController>();
  MockContextualSearchContextController* mock_controller_ptr =
      mock_controller.get();

  auto local_handle =
      service_->CreateSessionForTesting(std::move(mock_controller), nullptr);
  local_handle->CheckSearchContentSharingSettings(&prefs_);

  // Turn 1: Submit Tab A.
  base::UnguessableToken tab_token = local_handle->CreateContextToken();
  FileInfo tab_info;
  tab_info.file_token = tab_token;
  tab_info.tab_session_id = SessionID::FromSerializedValue(1);
  lens::LensOverlayRequestId req_id;
  req_id.set_sequence_id(1);
  tab_info.request_id = req_id;

  EXPECT_CALL(*mock_controller_ptr, GetFileInfo(tab_token))
      .WillRepeatedly(testing::Return(&tab_info));

  auto request_info1 = std::make_unique<
      ContextualSearchContextController::CreateClientToAimRequestInfo>();
  EXPECT_CALL(*mock_controller_ptr, CreateClientToAimRequest(_))
      .WillOnce(testing::Return(lens::ClientToAimMessage()));
  local_handle->CreateClientToAimRequest(std::move(request_info1));

  // Tab A should persist.
  const auto& persisted_tabs = local_handle->GetPersistedTabs();
  ASSERT_EQ(persisted_tabs.size(), 1u);
  auto it = persisted_tabs.find(SessionID::FromSerializedValue(1));
  ASSERT_NE(it, persisted_tabs.end());
  EXPECT_EQ(it->second.first, tab_token);

  // Turn 2: Upload image file.
  base::UnguessableToken image_token = local_handle->CreateContextToken();
  FileInfo image_info;
  image_info.file_token = image_token;

  EXPECT_CALL(*mock_controller_ptr, GetFileInfo(image_token))
      .WillRepeatedly(testing::Return(&image_info));
  EXPECT_CALL(*mock_controller_ptr, DeleteFile(image_token))
      .WillOnce(testing::Return(true));

  // Delete image file.
  EXPECT_TRUE(local_handle->DeleteFile(image_token));
  EXPECT_TRUE(local_handle->GetUploadedContextTokens().empty());

  // Persistent tab A should remain.
  const auto& persisted_tabs2 = local_handle->GetPersistedTabs();
  ASSERT_EQ(persisted_tabs2.size(), 1u);
  auto it2 = persisted_tabs2.find(SessionID::FromSerializedValue(1));
  ASSERT_NE(it2, persisted_tabs2.end());
  EXPECT_EQ(it2->second.first, tab_token);

  // Clear files with query_submitted=false. Persistent tab should remain.
  local_handle->ClearFiles(/*query_submitted=*/false);
  const auto& persisted_tabs3 = local_handle->GetPersistedTabs();
  ASSERT_EQ(persisted_tabs3.size(), 1u);
}

TEST_F(ContextualSearchSessionHandleTest,
       DeleteFile_UnuploadedTokenNotInControllerReturnsFalse) {
  base::UnguessableToken random_token = base::UnguessableToken::Create();

  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(random_token))
      .WillRepeatedly(testing::Return(nullptr));

  EXPECT_CALL(*mock_controller_ptr_, DeleteFile(_)).Times(0);

  EXPECT_FALSE(handle_->DeleteFile(random_token));
}

TEST_F(ContextualSearchSessionHandleTest,
       GetSubmittedContextFileInfos_FiltersDeselectedTabs) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitAndEnableFeatureWithParameters(
      omnibox::kContextManagementInComposebox,
      {{"enable_tab_deselection", "true"}});

  auto local_mock_controller =
      std::make_unique<MockContextualSearchContextController>();
  auto* local_mock_controller_ptr = local_mock_controller.get();

  auto local_handle = service_->CreateSessionForTesting(
      std::move(local_mock_controller),
      std::make_unique<ContextualSearchMetricsRecorder>(
          ContextualSearchSource::kUnknown));
  local_handle->CheckSearchContentSharingSettings(&prefs_);

  base::UnguessableToken token1 = base::UnguessableToken::Create();
  SessionID session_id1 = SessionID::NewUnique();
  lens::LensOverlayRequestId req_id1;
  local_handle->SetPersistedTabs({{session_id1, {token1, req_id1}}});
  local_handle->SetSubmittedContextTokens({token1});

  FileInfo file_info1;
  file_info1.file_token = token1;
  file_info1.tab_session_id = session_id1;
  file_info1.tab_url = GURL("https://example.com");
  EXPECT_CALL(*local_mock_controller_ptr, GetFileInfo(token1))
      .WillRepeatedly(testing::Return(&file_info1));

  // Initially it should be returned.
  EXPECT_EQ(local_handle->GetSubmittedContextFileInfos().size(), 1u);

  // Deselect it.
  EXPECT_TRUE(local_handle->DeleteFile(token1));

  // Now it should be filtered out.
  EXPECT_EQ(local_handle->GetSubmittedContextFileInfos().size(), 0u);
}

TEST_F(ContextualSearchSessionHandleTest, IsTabDeselected_ClearsOnNavigation) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitAndEnableFeatureWithParameters(
      omnibox::kContextManagementInComposebox,
      {{"enable_tab_deselection", "true"}});

  auto local_mock_controller =
      std::make_unique<MockContextualSearchContextController>();
  auto* local_mock_controller_ptr = local_mock_controller.get();

  auto local_handle = service_->CreateSessionForTesting(
      std::move(local_mock_controller),
      std::make_unique<ContextualSearchMetricsRecorder>(
          ContextualSearchSource::kUnknown));
  local_handle->CheckSearchContentSharingSettings(&prefs_);

  base::UnguessableToken token1 = local_handle->CreateContextToken();
  SessionID session_id1 = SessionID::NewUnique();
  FileInfo file_info1;
  file_info1.file_token = token1;
  file_info1.tab_session_id = session_id1;
  file_info1.tab_url = GURL("https://google.com");
  EXPECT_CALL(*local_mock_controller_ptr, GetFileInfo(token1))
      .WillRepeatedly(testing::Return(&file_info1));
  EXPECT_CALL(*local_mock_controller_ptr, DeleteFile(token1))
      .WillOnce(testing::Return(true));

  // Deselect the tab context.
  EXPECT_TRUE(local_handle->DeleteFile(token1));

  // The deselected tab is tracked in the tab context state.
  const TabContextState& state = local_handle->GetTabContextState();
  ASSERT_TRUE(state.deselected.contains(session_id1));
  EXPECT_EQ(GURL("https://google.com"), state.deselected.at(session_id1).first);

  // Tab is deselected for the old URL.
  EXPECT_TRUE(local_handle->IsTabDeselected(session_id1,
                                            GURL("https://google.com"), ""));

  // Tab is NOT deselected if it navigated to a new URL (should lazily clear
  // deselection).
  EXPECT_FALSE(local_handle->IsTabDeselected(
      session_id1, GURL("https://wikipedia.org"), ""));
  EXPECT_TRUE(state.deselected.empty());

  // Verify that querying with the old URL again also returns false (since it
  // was cleared).
  EXPECT_FALSE(local_handle->IsTabDeselected(session_id1,
                                             GURL("https://google.com"), ""));
}

TEST_F(ContextualSearchSessionHandleTest,
       CreateClientToAimRequest_RemovesPersistentTabOnNavigationOrClose) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitWithFeatures(
      {omnibox::kContextManagementInComposebox,
       lens::features::kLensDeleteContextOnPageNavigation},
      {});

  auto mock_validator = std::make_unique<MockTabValidator>();
  MockTabValidator* mock_validator_ptr = mock_validator.get();

  auto mock_controller =
      std::make_unique<MockContextualSearchContextController>();
  MockContextualSearchContextController* local_mock_controller_ptr =
      mock_controller.get();

  auto local_service = std::make_unique<ContextualSearchService>(
      nullptr, nullptr, nullptr, nullptr, version_info::Channel::UNKNOWN, "",
      std::move(mock_validator), base::DoNothing());

  auto local_handle = local_service->CreateSessionForTesting(
      std::move(mock_controller), nullptr);
  local_handle->CheckSearchContentSharingSettings(&prefs_);

  // Upload Tab A and Tab B.
  base::UnguessableToken tab_token_a = local_handle->CreateContextToken();
  FileInfo tab_file_info_a;
  tab_file_info_a.file_token = tab_token_a;
  tab_file_info_a.tab_session_id = SessionID::FromSerializedValue(1);
  lens::LensOverlayRequestId req_id_a;
  req_id_a.set_sequence_id(1);
  tab_file_info_a.request_id = req_id_a;

  base::UnguessableToken tab_token_b = local_handle->CreateContextToken();
  FileInfo tab_file_info_b;
  tab_file_info_b.file_token = tab_token_b;
  tab_file_info_b.tab_session_id = SessionID::FromSerializedValue(2);
  lens::LensOverlayRequestId req_id_b;
  req_id_b.set_sequence_id(2);
  tab_file_info_b.request_id = req_id_b;

  EXPECT_CALL(*local_mock_controller_ptr, GetFileInfo(tab_token_a))
      .WillRepeatedly(testing::Return(&tab_file_info_a));
  EXPECT_CALL(*local_mock_controller_ptr, GetFileInfo(tab_token_b))
      .WillRepeatedly(testing::Return(&tab_file_info_b));

  // Submit Query 1.
  auto request_info1 = std::make_unique<
      ContextualSearchContextController::CreateClientToAimRequestInfo>();
  EXPECT_CALL(*local_mock_controller_ptr, CreateClientToAimRequest(_))
      .WillOnce(
          [](std::unique_ptr<
              ContextualSearchContextController::CreateClientToAimRequestInfo>
                 info) { return lens::ClientToAimMessage(); });
  local_handle->CreateClientToAimRequest(std::move(request_info1));

  const auto& persisted_tabs = local_handle->GetPersistedTabs();
  EXPECT_EQ(persisted_tabs.size(), 2u);

  // Tab A navigated away or closed, Tab B remains open.
  EXPECT_CALL(*mock_validator_ptr,
              IsTabValidAndPointingToUrl(testing::Ref(tab_file_info_a)))
      .WillRepeatedly(testing::Return(false));
  EXPECT_CALL(*mock_validator_ptr,
              IsTabValidAndPointingToUrl(testing::Ref(tab_file_info_b)))
      .WillRepeatedly(testing::Return(true));

  // Submit Query 2.
  auto request_info2 = std::make_unique<
      ContextualSearchContextController::CreateClientToAimRequestInfo>();
  EXPECT_CALL(*local_mock_controller_ptr, CreateClientToAimRequest(_))
      .WillOnce(
          [](std::unique_ptr<
              ContextualSearchContextController::CreateClientToAimRequestInfo>
                 info) { return lens::ClientToAimMessage(); });
  local_handle->CreateClientToAimRequest(std::move(request_info2));

  // Tab A should be removed from `persisted_tabs_`, Tab B should remain.
  const auto& persisted_tabs2 = local_handle->GetPersistedTabs();
  EXPECT_EQ(persisted_tabs2.size(), 1u);
  auto it = persisted_tabs2.find(SessionID::FromSerializedValue(2));
  ASSERT_NE(it, persisted_tabs2.end());
  EXPECT_EQ(it->second.first, tab_token_b);
}

TEST_F(ContextualSearchSessionHandleTest,
       CreateClientToAimRequest_UserRemovedTab_SignalsDeletion) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitAndEnableFeatureWithParameters(
      omnibox::kContextManagementInComposebox,
      {{"enable_tab_deselection", "true"}});

  auto mock_controller =
      std::make_unique<MockContextualSearchContextController>();
  MockContextualSearchContextController* local_mock_controller_ptr =
      mock_controller.get();

  auto mock_validator = std::make_unique<MockTabValidator>();
  MockTabValidator* mock_validator_ptr = mock_validator.get();
  auto local_service = std::make_unique<ContextualSearchService>(
      nullptr, nullptr, nullptr, nullptr, version_info::Channel::UNKNOWN, "",
      std::move(mock_validator), base::DoNothing());

  auto local_handle = local_service->CreateSessionForTesting(
      std::move(mock_controller), nullptr);
  local_handle->CheckSearchContentSharingSettings(&prefs_);
  EXPECT_CALL(*mock_validator_ptr, AreUrlsEquivalent(_, _, _, _))
      .WillRepeatedly(testing::Return(true));

  // 1. Create a tab context token.
  base::UnguessableToken tab_token = local_handle->CreateContextToken();

  FileInfo tab_file_info;
  tab_file_info.file_token = tab_token;
  tab_file_info.tab_session_id = SessionID::FromSerializedValue(1);
  tab_file_info.tab_url = GURL("https://google.com");
  lens::LensOverlayRequestId req_id;
  req_id.set_uuid(12345);
  tab_file_info.request_id = req_id;

  EXPECT_CALL(*local_mock_controller_ptr, GetFileInfo(tab_token))
      .WillRepeatedly(testing::Return(&tab_file_info));

  // 2. Submit Turn 1.
  auto request_info1 = std::make_unique<
      ContextualSearchContextController::CreateClientToAimRequestInfo>();
  EXPECT_CALL(*local_mock_controller_ptr, CreateClientToAimRequest(_))
      .WillOnce(
          [](std::unique_ptr<
              ContextualSearchContextController::CreateClientToAimRequestInfo>
                 info) { return lens::ClientToAimMessage(); });
  local_handle->CreateClientToAimRequest(std::move(request_info1));

  // 3. User explicitly deletes tab context.
  EXPECT_TRUE(local_handle->DeleteFile(tab_token));
  EXPECT_TRUE(local_handle->IsTabDeselected(SessionID::FromSerializedValue(1),
                                            GURL("https://google.com"), ""));

  // 4. Submit Turn 2.
  auto request_info2 = std::make_unique<
      ContextualSearchContextController::CreateClientToAimRequestInfo>();
  std::unique_ptr<
      ContextualSearchContextController::CreateClientToAimRequestInfo>
      captured_info;
  EXPECT_CALL(*local_mock_controller_ptr, CreateClientToAimRequest(_))
      .WillOnce(
          [&](std::unique_ptr<
              ContextualSearchContextController::CreateClientToAimRequestInfo>
                  info) {
            captured_info = std::move(info);
            return lens::ClientToAimMessage();
          });

  local_handle->CreateClientToAimRequest(std::move(request_info2));

  ASSERT_TRUE(captured_info);
  ASSERT_EQ(captured_info->removed_contexts.size(), 1u);
  EXPECT_EQ(captured_info->removed_contexts[0].uuid(), 12345u);
}

TEST_F(ContextualSearchSessionHandleTest,
       DeleteFile_RecontextualizedTab_RemovesAllTokens) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitAndEnableFeatureWithParameters(
      omnibox::kContextManagementInComposebox,
      {{"enable_tab_deselection", "true"}});

  auto mock_controller =
      std::make_unique<MockContextualSearchContextController>();
  MockContextualSearchContextController* mock_controller_ptr =
      mock_controller.get();

  auto local_handle =
      service_->CreateSessionForTesting(std::move(mock_controller), nullptr);
  local_handle->CheckSearchContentSharingSettings(&prefs_);

  // Submit Turn 1: Tab A (creating token 1).
  base::UnguessableToken tab_token1 = local_handle->CreateContextToken();
  FileInfo tab_info1;
  tab_info1.file_token = tab_token1;
  tab_info1.tab_session_id = SessionID::FromSerializedValue(1);
  tab_info1.request_id = lens::LensOverlayRequestId();

  EXPECT_CALL(*mock_controller_ptr, GetFileInfo(tab_token1))
      .WillRepeatedly(testing::Return(&tab_info1));

  auto request_info1 = std::make_unique<
      ContextualSearchContextController::CreateClientToAimRequestInfo>();
  EXPECT_CALL(*mock_controller_ptr, CreateClientToAimRequest(_))
      .WillOnce(testing::Return(lens::ClientToAimMessage()));
  local_handle->CreateClientToAimRequest(std::move(request_info1));

  // Turn 2: Re-contextualize Tab A (thus adding token 2 (new navigated page)
  // for tab A).
  base::UnguessableToken tab_token2 = local_handle->CreateContextToken();
  FileInfo tab_info2;
  tab_info2.file_token = tab_token2;
  tab_info2.tab_session_id = SessionID::FromSerializedValue(1);
  tab_info2.request_id = lens::LensOverlayRequestId();

  EXPECT_CALL(*mock_controller_ptr, GetFileInfo(tab_token2))
      .WillRepeatedly(testing::Return(&tab_info2));

  // User explicitly deletes Tab A (deleting active token 2).
  // When deleting tab, Token 2 (unsubmitted) is deleted from
  // controller since that token was never submitted. Token 1
  // (which was submitted) is removed from `submitted_context_tokens_`
  // and `tab_context_.attached`, and marked pending removal in
  // `submitted_tabs_` (retained in controller for metadata) until
  // CreateClientToAimRequest extracts request_id for removed_contexts.
  EXPECT_CALL(*mock_controller_ptr, DeleteFile(tab_token2))
      .WillOnce(testing::Return(true));

  EXPECT_TRUE(local_handle->DeleteFile(tab_token2));

  // Verify associated tokens are cleared due to deleted tab.
  EXPECT_TRUE(local_handle->GetPersistedTabs().empty());
  EXPECT_TRUE(local_handle->GetUploadedContextTokens().empty());
  EXPECT_TRUE(local_handle->GetSubmittedContextTokens().empty());
  EXPECT_FALSE(
      local_handle->IsTabInContext(SessionID::FromSerializedValue(1)));

  // Turn 2: Create request to send deletion signal to server.
  auto request_info2 = std::make_unique<
      ContextualSearchContextController::CreateClientToAimRequestInfo>();
  std::unique_ptr<
      ContextualSearchContextController::CreateClientToAimRequestInfo>
      captured_info;
  EXPECT_CALL(*mock_controller_ptr, CreateClientToAimRequest(_))
      .WillOnce(
          [&](std::unique_ptr<
              ContextualSearchContextController::CreateClientToAimRequestInfo>
                  info) {
            captured_info = std::move(info);
            return lens::ClientToAimMessage();
          });

  local_handle->CreateClientToAimRequest(std::move(request_info2));

  // Verify persisted_tabs is now cleared and request_id was sent in
  // removed_contexts.
  ASSERT_TRUE(captured_info);
  ASSERT_EQ(captured_info->removed_contexts.size(), 1u);
  EXPECT_TRUE(local_handle->GetPersistedTabs().empty());
}

TEST_F(ContextualSearchSessionHandleTest,
       ClearFiles_PersistsTabsOnlyOnSubmission) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitAndEnableFeature(
      omnibox::kContextManagementInComposebox);

  auto mock_controller =
      std::make_unique<MockContextualSearchContextController>();
  MockContextualSearchContextController* mock_controller_ptr =
      mock_controller.get();

  auto local_handle =
      service_->CreateSessionForTesting(std::move(mock_controller), nullptr);
  local_handle->CheckSearchContentSharingSettings(&prefs_);

  // Create tab token and file token.
  base::UnguessableToken tab_token = local_handle->CreateContextToken();
  base::UnguessableToken file_token = local_handle->CreateContextToken();

  FileInfo tab_info;
  tab_info.file_token = tab_token;
  tab_info.tab_session_id = SessionID::FromSerializedValue(1);
  tab_info.request_id = lens::LensOverlayRequestId();

  FileInfo file_info;
  file_info.file_token = file_token;

  EXPECT_CALL(*mock_controller_ptr, GetFileInfo(tab_token))
      .WillRepeatedly(testing::Return(&tab_info));
  EXPECT_CALL(*mock_controller_ptr, GetFileInfo(file_token))
      .WillRepeatedly(testing::Return(&file_info));

  EXPECT_THAT(local_handle->GetUploadedContextTokens(),
              testing::UnorderedElementsAre(tab_token, file_token));
  EXPECT_TRUE(local_handle->GetPersistedTabs().empty());

  auto request_info = std::make_unique<
      ContextualSearchContextController::CreateClientToAimRequestInfo>();
  EXPECT_CALL(*mock_controller_ptr, CreateClientToAimRequest(_))
      .WillOnce(testing::Return(lens::ClientToAimMessage()));
  local_handle->CreateClientToAimRequest(std::move(request_info));

  // Uploaded tokens should be completely cleared.
  EXPECT_TRUE(local_handle->GetUploadedContextTokens().empty());
  // Tab token should be moved to `persisted_tabs_`, file token should NOT be.
  const auto& persisted_tabs = local_handle->GetPersistedTabs();
  EXPECT_EQ(persisted_tabs.size(), 1u);
  auto it = persisted_tabs.find(SessionID::FromSerializedValue(1));
  ASSERT_NE(it, persisted_tabs.end());
  EXPECT_EQ(it->second.first, tab_token);

  local_handle->ClearFiles(/*query_submitted=*/false);
  EXPECT_TRUE(local_handle->GetUploadedContextTokens().empty());
  // Verify that submitted tabs are NOT cleared when "query_submitted=false"
  // (intended behavior).
  const auto& persisted_tabs2 = local_handle->GetPersistedTabs();
  EXPECT_EQ(persisted_tabs2.size(), 1u);
  auto it2 = persisted_tabs2.find(SessionID::FromSerializedValue(1));
  ASSERT_NE(it2, persisted_tabs2.end());
  EXPECT_EQ(it2->second.first, tab_token);
}

TEST_F(ContextualSearchSessionHandleTest,
       CreateClientToAimRequest_DoesNotReattachPersistedTabsOnFollowUpTurn) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitAndEnableFeature(
      omnibox::kContextManagementInComposebox);

  auto mock_controller =
      std::make_unique<MockContextualSearchContextController>();
  MockContextualSearchContextController* mock_controller_ptr =
      mock_controller.get();

  auto local_handle =
      service_->CreateSessionForTesting(std::move(mock_controller), nullptr);
  local_handle->CheckSearchContentSharingSettings(&prefs_);

  // Turn 1: Submit Tab A (token 1). Token 1 is moved to `persisted_tabs_`.
  base::UnguessableToken tab_token1 = local_handle->CreateContextToken();
  FileInfo tab_info1;
  tab_info1.file_token = tab_token1;
  tab_info1.tab_session_id = SessionID::FromSerializedValue(1);
  tab_info1.request_id = lens::LensOverlayRequestId();

  EXPECT_CALL(*mock_controller_ptr, GetFileInfo(tab_token1))
      .WillRepeatedly(testing::Return(&tab_info1));

  auto request_info1 = std::make_unique<
      ContextualSearchContextController::CreateClientToAimRequestInfo>();
  std::vector<base::UnguessableToken> turn1_file_tokens;
  EXPECT_CALL(*mock_controller_ptr, CreateClientToAimRequest(_))
      .WillOnce([&turn1_file_tokens](
                    std::unique_ptr<ContextualSearchContextController::
                                        CreateClientToAimRequestInfo> info) {
        turn1_file_tokens = info->file_tokens;
        return lens::ClientToAimMessage();
      });

  local_handle->CreateClientToAimRequest(std::move(request_info1));
  EXPECT_THAT(turn1_file_tokens, testing::ElementsAre(tab_token1));
  const auto& persisted_tabs = local_handle->GetPersistedTabs();
  EXPECT_EQ(persisted_tabs.size(), 1u);
  auto it = persisted_tabs.find(SessionID::FromSerializedValue(1));
  ASSERT_NE(it, persisted_tabs.end());
  EXPECT_EQ(it->second.first, tab_token1);

  // Turn 2: Follow-up query without uploading any new tabs or files.
  auto request_info2 = std::make_unique<
      ContextualSearchContextController::CreateClientToAimRequestInfo>();
  std::vector<base::UnguessableToken> turn2_file_tokens;
  EXPECT_CALL(*mock_controller_ptr, CreateClientToAimRequest(_))
      .WillOnce([&turn2_file_tokens](
                    std::unique_ptr<ContextualSearchContextController::
                                        CreateClientToAimRequestInfo> info) {
        turn2_file_tokens = info->file_tokens;
        return lens::ClientToAimMessage();
      });

  local_handle->CreateClientToAimRequest(std::move(request_info2));

  // Verify turn 2 `file_tokens` is empty (persisted tab is not re-attached).
  EXPECT_TRUE(turn2_file_tokens.empty());
  // Verify persisted tabs still retains Tab A for UI tracking.
  const auto& persisted_tabs2 = local_handle->GetPersistedTabs();
  EXPECT_EQ(persisted_tabs2.size(), 1u);
  auto it2 = persisted_tabs2.find(SessionID::FromSerializedValue(1));
  ASSERT_NE(it2, persisted_tabs2.end());
  EXPECT_EQ(it2->second.first, tab_token1);
}

TEST_F(
    ContextualSearchSessionHandleTest,
    CreateClientToAimRequest_AddsAndDeduplicatesPersistentTabsInSubmittedTokens) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitAndEnableFeature(
      omnibox::kContextManagementInComposebox);

  auto mock_controller =
      std::make_unique<MockContextualSearchContextController>();
  MockContextualSearchContextController* mock_controller_ptr =
      mock_controller.get();

  auto local_handle =
      service_->CreateSessionForTesting(std::move(mock_controller), nullptr);
  local_handle->CheckSearchContentSharingSettings(&prefs_);

  // Turn 1: Submit Tab A (token 1). Token 1 is moved to `persisted_tabs_`.
  base::UnguessableToken tab_token1 = local_handle->CreateContextToken();
  FileInfo tab_info1;
  tab_info1.file_token = tab_token1;
  tab_info1.tab_session_id = SessionID::FromSerializedValue(1);
  tab_info1.request_id = lens::LensOverlayRequestId();

  EXPECT_CALL(*mock_controller_ptr, GetFileInfo(tab_token1))
      .WillRepeatedly(testing::Return(&tab_info1));

  auto request_info1 = std::make_unique<
      ContextualSearchContextController::CreateClientToAimRequestInfo>();
  EXPECT_CALL(*mock_controller_ptr, CreateClientToAimRequest(_))
      .WillOnce(
          [](std::unique_ptr<
              ContextualSearchContextController::CreateClientToAimRequestInfo>
                 info) { return lens::ClientToAimMessage(); });
  local_handle->CreateClientToAimRequest(std::move(request_info1));

  const auto& persisted_tabs = local_handle->GetPersistedTabs();
  EXPECT_EQ(persisted_tabs.size(), 1u);
  auto it = persisted_tabs.find(SessionID::FromSerializedValue(1));
  ASSERT_NE(it, persisted_tabs.end());
  EXPECT_EQ(it->second.first, tab_token1);

  // Turn 2: Re-contextualize Tab A (token 2) + attach new image file.
  // Token 2 should replace token 1 in `persisted_tabs_`.
  base::UnguessableToken tab_token2 = local_handle->CreateContextToken();
  FileInfo tab_info2;
  tab_info2.file_token = tab_token2;
  tab_info2.tab_session_id = SessionID::FromSerializedValue(1);
  tab_info2.request_id = lens::LensOverlayRequestId();

  base::UnguessableToken image_token = local_handle->CreateContextToken();
  FileInfo image_info;
  image_info.file_token = image_token;

  EXPECT_CALL(*mock_controller_ptr, GetFileInfo(tab_token2))
      .WillRepeatedly(testing::Return(&tab_info2));
  EXPECT_CALL(*mock_controller_ptr, GetFileInfo(image_token))
      .WillRepeatedly(testing::Return(&image_info));

  auto request_info2 = std::make_unique<
      ContextualSearchContextController::CreateClientToAimRequestInfo>();
  std::vector<base::UnguessableToken> submitted_file_tokens;
  EXPECT_CALL(*mock_controller_ptr, CreateClientToAimRequest(_))
      .WillOnce([&submitted_file_tokens](
                    std::unique_ptr<ContextualSearchContextController::
                                        CreateClientToAimRequestInfo> info) {
        submitted_file_tokens = info->file_tokens;
        return lens::ClientToAimMessage();
      });

  local_handle->CreateClientToAimRequest(std::move(request_info2));

  // File tokens set must contain `tab_token2` and `image_token`, and NOT
  // `tab_token1`, as that is superceded.
  EXPECT_THAT(submitted_file_tokens,
              testing::UnorderedElementsAre(tab_token2, image_token));

  // Persisted tab tokens should now contain `tab_token2` (no `image_token`, no
  // `tab_token1`).
  const auto& persisted_tabs2 = local_handle->GetPersistedTabs();
  EXPECT_EQ(persisted_tabs2.size(), 1u);
  auto it2 = persisted_tabs2.find(SessionID::FromSerializedValue(1));
  ASSERT_NE(it2, persisted_tabs2.end());
  EXPECT_EQ(it2->second.first, tab_token2);
}

TEST_F(ContextualSearchSessionHandleTest,
       GetSuggestInputs_DeduplicatesSubmittedTabTokensUponRecontextualization) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitAndEnableFeature(
      omnibox::kContextManagementInComposebox);

  auto mock_controller =
      std::make_unique<MockContextualSearchContextController>();
  MockContextualSearchContextController* mock_controller_ptr =
      mock_controller.get();

  auto local_handle =
      service_->CreateSessionForTesting(std::move(mock_controller), nullptr);
  local_handle->CheckSearchContentSharingSettings(&prefs_);

  // Turn 1: Submit Tab A (token 1). Token 1 is moved to `persisted_tabs_`.
  base::UnguessableToken tab_token1 = local_handle->CreateContextToken();
  FileInfo tab_info1;
  tab_info1.file_token = tab_token1;
  tab_info1.tab_session_id = SessionID::FromSerializedValue(1);
  tab_info1.request_id = lens::LensOverlayRequestId();

  EXPECT_CALL(*mock_controller_ptr, GetFileInfo(tab_token1))
      .WillRepeatedly(testing::Return(&tab_info1));

  auto request_info1 = std::make_unique<
      ContextualSearchContextController::CreateClientToAimRequestInfo>();
  EXPECT_CALL(*mock_controller_ptr, CreateClientToAimRequest(_))
      .WillOnce(testing::Return(lens::ClientToAimMessage()));
  local_handle->CreateClientToAimRequest(std::move(request_info1));
  const auto& persisted_tabs = local_handle->GetPersistedTabs();
  EXPECT_EQ(persisted_tabs.size(), 1u);
  auto it = persisted_tabs.find(SessionID::FromSerializedValue(1));
  ASSERT_NE(it, persisted_tabs.end());
  EXPECT_EQ(it->second.first, tab_token1);

  // Turn 2: Re-contextualize Tab A (token 2) for same `tab_session_id`. Token
  // 1 is removed in favor of token 2 due to token 1 being superceded.
  base::UnguessableToken tab_token2 = local_handle->CreateContextToken();
  FileInfo tab_info2;
  tab_info2.file_token = tab_token2;
  tab_info2.tab_session_id = SessionID::FromSerializedValue(1);

  EXPECT_CALL(*mock_controller_ptr, GetFileInfo(tab_token2))
      .WillRepeatedly(testing::Return(&tab_info2));

  // `CreateSuggestInputs` should only receive `tab_token2`, not `tab_token1`.
  EXPECT_CALL(*mock_controller_ptr,
              CreateSuggestInputs(testing::ElementsAre(tab_token2)))
      .WillOnce(testing::Return(
          std::make_unique<lens::proto::LensOverlaySuggestInputs>()));

  local_handle->GetSuggestInputs();
}

TEST_F(ContextualSearchSessionHandleTest,
       GetActiveTokenForTab_IgnoresSupercededTokens) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitAndEnableFeature(
      omnibox::kContextManagementInComposebox);

  auto mock_controller =
      std::make_unique<MockContextualSearchContextController>();
  MockContextualSearchContextController* mock_controller_ptr =
      mock_controller.get();

  auto local_handle =
      service_->CreateSessionForTesting(std::move(mock_controller), nullptr);
  local_handle->CheckSearchContentSharingSettings(&prefs_);

  SessionID tab_session_id = SessionID::FromSerializedValue(1);

  // Scenario 1: A superceded token in `uploaded_context_tokens_`.
  base::UnguessableToken uploaded_token1 = local_handle->CreateContextToken();
  FileInfo uploaded_info1;
  uploaded_info1.file_token = uploaded_token1;
  uploaded_info1.tab_session_id = tab_session_id;
  uploaded_info1.is_superceded = true;

  EXPECT_CALL(*mock_controller_ptr, GetFileInfo(uploaded_token1))
      .WillRepeatedly(testing::Return(&uploaded_info1));

  // `GetActiveTokenForTab` should ignore the superceded token and return empty.
  EXPECT_TRUE(
      local_handle->GetActiveTokenForTabForTesting(tab_session_id).is_empty());

  // Scenario 2: An active (non-superceded) token in `uploaded_context_tokens_`.
  base::UnguessableToken uploaded_token2 = local_handle->CreateContextToken();
  FileInfo uploaded_info2;
  uploaded_info2.file_token = uploaded_token2;
  uploaded_info2.tab_session_id = tab_session_id;
  uploaded_info2.is_superceded = false;

  EXPECT_CALL(*mock_controller_ptr, GetFileInfo(uploaded_token2))
      .WillRepeatedly(testing::Return(&uploaded_info2));

  // Should return `uploaded_token2` since it is not superceded.
  EXPECT_EQ(local_handle->GetActiveTokenForTabForTesting(tab_session_id),
            uploaded_token2);
}

TEST_F(ContextualSearchSessionHandleTest,
       GetActiveTokenForTab_FlagDisabled_IgnoresPersistedTabs) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitAndDisableFeature(
      omnibox::kContextManagementInComposebox);

  auto mock_controller =
      std::make_unique<MockContextualSearchContextController>();
  auto local_handle =
      service_->CreateSessionForTesting(std::move(mock_controller), nullptr);
  local_handle->CheckSearchContentSharingSettings(&prefs_);

  SessionID tab_session_id = SessionID::FromSerializedValue(1);

  // Manually add a token to `persisted_tabs_`.
  ContextualSearchSessionHandle::PersistedTabsMap persisted_map;
  base::UnguessableToken persisted_token = base::UnguessableToken::Create();
  persisted_map[tab_session_id] =
      std::make_pair(persisted_token, lens::LensOverlayRequestId());
  local_handle->SetPersistedTabs(persisted_map);

  // Because the flag is disabled, `GetActiveTokenForTab` should ignore
  // `persisted_tabs_` and return an empty token.
  EXPECT_TRUE(
      local_handle->GetActiveTokenForTabForTesting(tab_session_id).is_empty());
}

TEST_F(ContextualSearchSessionHandleTest,
       MarkTabAckByServer_IgnoresSupercededTokens) {
  auto mock_controller =
      std::make_unique<MockContextualSearchContextController>();
  MockContextualSearchContextController* mock_controller_ptr =
      mock_controller.get();

  auto local_handle =
      service_->CreateSessionForTesting(std::move(mock_controller), nullptr);
  local_handle->CheckSearchContentSharingSettings(&prefs_);

  base::UnguessableToken tab_token = local_handle->CreateContextToken();
  FileInfo tab_info;
  tab_info.file_token = tab_token;
  tab_info.tab_session_id = SessionID::FromSerializedValue(1);
  tab_info.request_id = lens::LensOverlayRequestId();
  tab_info.is_superceded = true;

  EXPECT_CALL(*mock_controller_ptr, GetFileInfo(tab_token))
      .WillRepeatedly(testing::Return(&tab_info));

  // Submit Query 1. Because token is superceded, `MarkTabAckByServer`
  // should skip it.
  auto request_info = std::make_unique<
      ContextualSearchContextController::CreateClientToAimRequestInfo>();
  EXPECT_CALL(*mock_controller_ptr, CreateClientToAimRequest(_))
      .WillOnce(testing::Return(lens::ClientToAimMessage()));
  local_handle->CreateClientToAimRequest(std::move(request_info));

  // Verify persisted tabs is empty.
  EXPECT_TRUE(local_handle->GetPersistedTabs().empty());
}

TEST_F(ContextualSearchSessionHandleTest,
       MarkTabAckByServer_CopiesUrlAndTitleFromFileInfo) {
  base::UnguessableToken tab_token = handle_->CreateContextToken();
  FileInfo tab_info;
  tab_info.file_token = tab_token;
  tab_info.tab_session_id = SessionID::FromSerializedValue(1);
  tab_info.tab_url = GURL("https://example.com/tab");
  tab_info.tab_title = "Tab Title";
  tab_info.request_id = lens::LensOverlayRequestId();
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(tab_token))
      .WillRepeatedly(testing::Return(&tab_info));

  // Submitting marks the tab as acked by the server, which attaches it with
  // the URL and title from its FileInfo.
  handle_->ClearFiles(/*query_submitted=*/true);

  const std::vector<TabInfo>& attached = handle_->GetTabContextState().attached;
  ASSERT_EQ(attached.size(), 1u);
  EXPECT_EQ(attached[0].tab_id, SessionID::FromSerializedValue(1));
  EXPECT_EQ(attached[0].url, GURL("https://example.com/tab"));
  EXPECT_EQ(attached[0].title, "Tab Title");
  EXPECT_TRUE(attached[0].submitted);
}

TEST_F(ContextualSearchSessionHandleTest,
       SetPersistedTabs_CopiesUrlAndTitleFromFileInfo) {
  SessionID session_id = SessionID::FromSerializedValue(1);
  base::UnguessableToken token = base::UnguessableToken::Create();
  FileInfo file_info;
  file_info.file_token = token;
  file_info.tab_session_id = session_id;
  file_info.tab_url = GURL("https://example.com/tab");
  file_info.tab_title = "Tab Title";
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(token))
      .WillRepeatedly(testing::Return(&file_info));

  handle_->SetPersistedTabs(
      {{session_id, {token, lens::LensOverlayRequestId()}}});

  const std::vector<TabInfo>& attached = handle_->GetTabContextState().attached;
  ASSERT_EQ(attached.size(), 1u);
  EXPECT_EQ(attached[0].tab_id, session_id);
  EXPECT_EQ(attached[0].url, GURL("https://example.com/tab"));
  EXPECT_EQ(attached[0].title, "Tab Title");
}

TEST_F(ContextualSearchSessionHandleTest,
       SetPersistedTabs_KeepsUrlAndTitleOfReplacedTab) {
  SessionID session_id = SessionID::FromSerializedValue(1);
  base::UnguessableToken old_token = base::UnguessableToken::Create();
  FileInfo old_file_info;
  old_file_info.file_token = old_token;
  old_file_info.tab_session_id = session_id;
  old_file_info.tab_url = GURL("https://example.com/tab");
  old_file_info.tab_title = "Tab Title";
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(old_token))
      .WillRepeatedly(testing::Return(&old_file_info));
  handle_->SetPersistedTabs(
      {{session_id, {old_token, lens::LensOverlayRequestId()}}});

  // The new token's FileInfo has no URL or title, so the tab keeps the ones
  // of the persisted tab it replaces.
  base::UnguessableToken new_token = base::UnguessableToken::Create();
  FileInfo new_file_info;
  new_file_info.file_token = new_token;
  new_file_info.tab_session_id = session_id;
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(new_token))
      .WillRepeatedly(testing::Return(&new_file_info));
  handle_->SetPersistedTabs(
      {{session_id, {new_token, lens::LensOverlayRequestId()}}});

  const std::vector<TabInfo>& attached = handle_->GetTabContextState().attached;
  ASSERT_EQ(attached.size(), 1u);
  EXPECT_EQ(attached[0].context_token, new_token);
  EXPECT_EQ(attached[0].url, GURL("https://example.com/tab"));
  EXPECT_EQ(attached[0].title, "Tab Title");
}

TEST_F(ContextualSearchSessionHandleTest, HasSubmittedContext) {
  auto mock_controller =
      std::make_unique<MockContextualSearchContextController>();
  MockContextualSearchContextController* mock_controller_ptr =
      mock_controller.get();

  auto local_handle =
      service_->CreateSessionForTesting(std::move(mock_controller), nullptr);
  local_handle->CheckSearchContentSharingSettings(&prefs_);

  // Initially false.
  EXPECT_FALSE(local_handle->has_submitted_context());

  // Uploading context without submitting query does not set
  // has_submitted_context.
  base::UnguessableToken file_token = local_handle->CreateContextToken();
  EXPECT_FALSE(local_handle->has_submitted_context());

  // Submitting a query with file tokens sets has_submitted_context to true.
  auto request_info = std::make_unique<
      ContextualSearchContextController::CreateClientToAimRequestInfo>();
  request_info->file_tokens.push_back(file_token);

  EXPECT_CALL(*mock_controller_ptr, CreateClientToAimRequest(_))
      .WillOnce(testing::Return(lens::ClientToAimMessage()));
  local_handle->CreateClientToAimRequest(std::move(request_info));

  EXPECT_TRUE(local_handle->has_submitted_context());

  // Clearing submitted context tokens does not reset has_submitted_context.
  local_handle->ClearSubmittedContextTokens();
  EXPECT_TRUE(local_handle->has_submitted_context());
}

TEST_F(ContextualSearchSessionHandleTest,
       CreateClientToAimRequest_PreservesTokenOrder) {
  auto mock_controller =
      std::make_unique<MockContextualSearchContextController>();
  MockContextualSearchContextController* mock_controller_ptr =
      mock_controller.get();

  auto local_handle =
      service_->CreateSessionForTesting(std::move(mock_controller), nullptr);
  local_handle->CheckSearchContentSharingSettings(&prefs_);

  // Create multiple tokens in a specific sequence.
  base::UnguessableToken token1 = local_handle->CreateContextToken();
  base::UnguessableToken token2 = local_handle->CreateContextToken();
  base::UnguessableToken token3 = local_handle->CreateContextToken();

  auto request_info = std::make_unique<
      ContextualSearchContextController::CreateClientToAimRequestInfo>();

  EXPECT_CALL(*mock_controller_ptr, CreateClientToAimRequest(_))
      .WillOnce(
          [&](std::unique_ptr<
              ContextualSearchContextController::CreateClientToAimRequestInfo>
                  info) {
            EXPECT_EQ(info->file_tokens.size(), 3u);
            EXPECT_EQ(info->file_tokens[0], token1);
            EXPECT_EQ(info->file_tokens[1], token2);
            EXPECT_EQ(info->file_tokens[2], token3);
            return lens::ClientToAimMessage();
          });

  local_handle->CreateClientToAimRequest(std::move(request_info));
}

TEST_F(ContextualSearchSessionHandleTest,
       TakeRemovedContexts_ReturnsStsToggledContextsOnce) {
  auto mock_controller =
      std::make_unique<MockContextualSearchContextController>();
  auto local_handle =
      service_->CreateSessionForTesting(std::move(mock_controller), nullptr);
  local_handle->CheckSearchContentSharingSettings(&prefs_);

  lens::LensOverlayRequestId req_id_a;
  req_id_a.set_uuid(111);
  lens::LensOverlayRequestId req_id_b;
  req_id_b.set_uuid(222);
  local_handle->set_sts_toggled_removed_contexts(
      {req_id_a, req_id_b, req_id_a});
  local_handle->set_smart_tab_sharing_toggled_since_last_turn(true);

  // The first call drains the toggled contexts (deduplicated) and resets the
  // toggle flag.
  std::vector<lens::LensOverlayRequestId> removed =
      local_handle->TakeRemovedContexts();
  ASSERT_EQ(removed.size(), 2u);
  EXPECT_EQ(removed[0].uuid(), 111u);
  EXPECT_EQ(removed[1].uuid(), 222u);
  EXPECT_TRUE(local_handle->sts_toggled_removed_contexts().empty());
  EXPECT_FALSE(local_handle->smart_tab_sharing_toggled_since_last_turn());

  // The second call reports nothing, so removals are only sent once.
  EXPECT_TRUE(local_handle->TakeRemovedContexts().empty());
}

TEST_F(ContextualSearchSessionHandleTest,
       TakeRemovedContexts_ReportsDeselectedPersistedTab) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitAndEnableFeatureWithParameters(
      omnibox::kContextManagementInComposebox,
      {{"enable_tab_deselection", "true"}});

  auto mock_controller =
      std::make_unique<MockContextualSearchContextController>();
  MockContextualSearchContextController* local_mock_controller_ptr =
      mock_controller.get();

  auto mock_validator = std::make_unique<MockTabValidator>();
  MockTabValidator* mock_validator_ptr = mock_validator.get();
  auto local_service = std::make_unique<ContextualSearchService>(
      nullptr, nullptr, nullptr, nullptr, version_info::Channel::UNKNOWN, "",
      std::move(mock_validator), base::DoNothing());

  auto local_handle = local_service->CreateSessionForTesting(
      std::move(mock_controller), nullptr);
  local_handle->CheckSearchContentSharingSettings(&prefs_);
  EXPECT_CALL(*mock_validator_ptr, AreUrlsEquivalent(_, _, _, _))
      .WillRepeatedly(testing::Return(true));

  base::UnguessableToken tab_token = local_handle->CreateContextToken();
  FileInfo tab_file_info;
  tab_file_info.file_token = tab_token;
  tab_file_info.tab_session_id = SessionID::FromSerializedValue(1);
  tab_file_info.tab_url = GURL("https://google.com");
  lens::LensOverlayRequestId req_id;
  req_id.set_uuid(12345);
  tab_file_info.request_id = req_id;
  EXPECT_CALL(*local_mock_controller_ptr, GetFileInfo(tab_token))
      .WillRepeatedly(testing::Return(&tab_file_info));

  // Submit the tab so it becomes a persisted tab, then deselect it.
  std::vector<base::UnguessableToken> submitted =
      local_handle->MarkQuerySubmitted({}, std::nullopt);
  ASSERT_EQ(submitted.size(), 1u);
  EXPECT_EQ(submitted[0], tab_token);
  ASSERT_EQ(local_handle->GetPersistedTabs().size(), 1u);
  EXPECT_TRUE(local_handle->DeleteFile(tab_token));

  // The deselected persisted tab is reported as removed and dropped from the
  // handle's bookkeeping.
  std::vector<lens::LensOverlayRequestId> removed =
      local_handle->TakeRemovedContexts();
  ASSERT_EQ(removed.size(), 1u);
  EXPECT_EQ(removed[0].uuid(), 12345u);
  EXPECT_TRUE(local_handle->GetPersistedTabs().empty());
  EXPECT_TRUE(local_handle->GetSubmittedContextTokens().empty());

  // The removal is not reported again on the next turn.
  EXPECT_TRUE(local_handle->TakeRemovedContexts().empty());
}

TEST_F(ContextualSearchSessionHandleTest,
       MarkQuerySubmitted_MovesUploadedTokensToSubmitted) {
  auto mock_controller =
      std::make_unique<MockContextualSearchContextController>();
  auto local_handle =
      service_->CreateSessionForTesting(std::move(mock_controller), nullptr);
  local_handle->CheckSearchContentSharingSettings(&prefs_);

  base::UnguessableToken token1 = local_handle->CreateContextToken();
  base::UnguessableToken token2 = local_handle->CreateContextToken();
  base::UnguessableToken token3 = local_handle->CreateContextToken();
  ASSERT_EQ(local_handle->GetUploadedContextTokens().size(), 3u);
  EXPECT_FALSE(local_handle->has_submitted_context());

  // Tokens already provided by the caller are not duplicated, and uploaded
  // tokens are appended in upload order.
  std::vector<base::UnguessableToken> submitted =
      local_handle->MarkQuerySubmitted({token2}, std::nullopt);
  ASSERT_EQ(submitted.size(), 3u);
  EXPECT_EQ(submitted[0], token2);
  EXPECT_EQ(submitted[1], token1);
  EXPECT_EQ(submitted[2], token3);

  EXPECT_TRUE(local_handle->GetUploadedContextTokens().empty());
  EXPECT_EQ(local_handle->GetSubmittedContextTokens(), submitted);
  EXPECT_TRUE(local_handle->has_submitted_context());
}

TEST_F(ContextualSearchSessionHandleTest,
       MarkQuerySubmitted_NoTokensDoesNotMarkSubmittedContext) {
  auto mock_controller =
      std::make_unique<MockContextualSearchContextController>();
  auto local_handle =
      service_->CreateSessionForTesting(std::move(mock_controller), nullptr);
  local_handle->CheckSearchContentSharingSettings(&prefs_);

  EXPECT_TRUE(local_handle->MarkQuerySubmitted({}, std::nullopt).empty());
  EXPECT_FALSE(local_handle->has_submitted_context());
  EXPECT_TRUE(local_handle->GetSubmittedContextTokens().empty());
}

namespace {

TabInfo MakeRestoredTab(const std::string& url,
                        const std::string& title,
                        std::optional<SessionID> tab_id = std::nullopt) {
  TabInfo info;
  info.tab_id = tab_id;
  info.url = GURL(url);
  info.title = title;
  info.restored_from_aim = true;
  info.uploaded = false;
  return info;
}

// `TabInfo::tab_id` is a `SessionID`, which does not convert from or compare
// with a raw integer such as the raw value of a `tabs::TabHandle`, which
// identifies tabs in a different ID space.
static_assert(
    std::same_as<decltype(TabInfo::tab_id), std::optional<SessionID>>);

}  // namespace

TEST_F(ContextualSearchSessionHandleTest,
       TabInfoAndTabContextStateCopyAndEquality) {
  TabInfo tab1;
  tab1.context_token = base::UnguessableToken::Create();
  tab1.tab_id = SessionID::FromSerializedValue(10);
  lens::LensOverlayRequestId req_id;
  req_id.set_uuid(777);
  tab1.request_id = req_id;
  tab1.url = GURL("https://example.com/a");
  tab1.title = "Tab A";
  tab1.uploaded = true;
  tab1.restored_from_aim = false;

  TabContextState state1;
  state1.attached.push_back(std::move(tab1));

  // Copy via copy constructor should compare equal.
  TabContextState state2 = state1;
  EXPECT_EQ(state1, state2);
  ASSERT_EQ(1u, state2.attached.size());
  ASSERT_TRUE(state2.attached[0].request_id.has_value());
  EXPECT_EQ(777u, state2.attached[0].request_id->uuid());

  // Changing request_id makes states unequal.
  lens::LensOverlayRequestId diff_req_id;
  diff_req_id.set_uuid(888);
  state2.attached[0].request_id = diff_req_id;
  EXPECT_NE(state1, state2);
}

TEST_F(ContextualSearchSessionHandleTest,
       SetRestoredTabsKeepsServerOrderAndNotifiesSubscriber) {
  auto mock_controller =
      std::make_unique<MockContextualSearchContextController>();
  auto local_handle =
      service_->CreateSessionForTesting(std::move(mock_controller), nullptr);
  local_handle->CheckSearchContentSharingSettings(&prefs_);

  base::MockCallback<ContextualSearchSessionHandle::TabContextSubscriber>
      callback;
  auto subscription = local_handle->SubscribeTabContext(callback.Get());

  TabContextState observed;
  EXPECT_CALL(callback, Run(testing::_))
      .WillOnce(
          [&observed](const TabContextState& state) { observed = state; });

  TabInfo tab20 = MakeRestoredTab("https://example.com/20", "Tab 20",
                                  SessionID::FromSerializedValue(20));
  tab20.uploaded = true;  // Should be forced to false by SetRestoredTabs.
  TabInfo tab10 = MakeRestoredTab("https://example.com/10", "Tab 10",
                                  SessionID::FromSerializedValue(10));

  // The duplicate of tab 20 is dropped.
  local_handle->SetRestoredTabs({tab20, tab10, tab20});

  ASSERT_EQ(2u, observed.restored.size());
  EXPECT_EQ(SessionID::FromSerializedValue(20), observed.restored[0].tab_id);
  EXPECT_EQ("Tab 20", observed.restored[0].title);
  EXPECT_TRUE(observed.restored[0].restored_from_aim);
  EXPECT_FALSE(observed.restored[0].uploaded);
  EXPECT_EQ(SessionID::FromSerializedValue(10), observed.restored[1].tab_id);
  EXPECT_EQ("Tab 10", observed.restored[1].title);
  EXPECT_TRUE(observed.restored[1].restored_from_aim);
  EXPECT_FALSE(observed.restored[1].uploaded);

  // Setting the same restored tabs is a no-op and does not notify.
  EXPECT_CALL(callback, Run(testing::_)).Times(0);
  local_handle->SetRestoredTabs({tab20, tab10});
}

TEST_F(ContextualSearchSessionHandleTest,
       HasTabInContextMatchesRestoredAndAttachedTabs) {
  auto local_handle = service_->CreateSessionForTesting(
      std::make_unique<MockContextualSearchContextController>(), nullptr);
  local_handle->CheckSearchContentSharingSettings(&prefs_);
  const GURL restored_url("https://example.com/restored");
  const GURL attached_url("https://example.com/attached");
  const GURL other_url("https://example.com/other");
  const SessionID other_tab_id = SessionID::FromSerializedValue(99);

  local_handle->SetRestoredTabs({MakeRestoredTab(
      restored_url.spec(), "Restored", SessionID::FromSerializedValue(10))});
  const base::UnguessableToken attached_token =
      local_handle->AddPendingDelayedTab(SessionID::FromSerializedValue(20),
                                         attached_url, "Attached");

  // A restored tab matches by equivalent URL (ignoring the fragment).
  EXPECT_TRUE(local_handle->HasTabInContext(
      other_tab_id, GURL("https://example.com/restored#ref"), "",
      std::nullopt));
  // An attached tab matches by tab ID or equivalent URL.
  EXPECT_TRUE(local_handle->HasTabInContext(SessionID::FromSerializedValue(20),
                                            other_url, "", std::nullopt));
  EXPECT_TRUE(local_handle->HasTabInContext(other_tab_id, attached_url, "",
                                            std::nullopt));
  // The attached tab with `ignored_token` is skipped.
  EXPECT_FALSE(local_handle->HasTabInContext(SessionID::FromSerializedValue(20),
                                             attached_url, "", attached_token));
  EXPECT_FALSE(
      local_handle->HasTabInContext(other_tab_id, other_url, "", std::nullopt));
}

TEST_F(ContextualSearchSessionHandleTest,
       DeselectedTabsUrlsAreStoredInTabContextState) {
  auto local_handle = service_->CreateSessionForTesting(
      std::make_unique<MockContextualSearchContextController>(), nullptr);

  ContextualSearchSessionHandle::DeselectedTabsMap deselected;
  deselected[SessionID::FromSerializedValue(7)] = {
      GURL("https://example.com/a"), "Tab A"};
  local_handle->set_deselected_tabs_urls(deselected);

  const TabContextState& state = local_handle->GetTabContextState();
  EXPECT_EQ(deselected, state.deselected);
  EXPECT_EQ(deselected, local_handle->deselected_tabs_urls());

  // Copies of the state include `deselected`.
  TabContextState copy = state;
  EXPECT_EQ(state, copy);
  copy.deselected.clear();
  EXPECT_NE(state, copy);
}

namespace {

TabInfo MakeAttachedTab(SessionID tab_id, const std::string& title) {
  TabInfo info;
  info.context_token = base::UnguessableToken::Create();
  info.tab_id = tab_id;
  info.url = GURL("https://example.com/" + base::NumberToString(tab_id.id()));
  info.title = title;
  info.uploaded = true;
  return info;
}

}  // namespace

TEST_F(ContextualSearchSessionHandleTest,
       AddAttachedTabAppendsInOrderAndUpdatesInPlace) {
  auto local_handle = service_->CreateSessionForTesting(
      std::make_unique<MockContextualSearchContextController>(), nullptr);
  local_handle->CheckSearchContentSharingSettings(&prefs_);

  base::MockCallback<ContextualSearchSessionHandle::TabContextSubscriber>
      callback;
  auto subscription = local_handle->SubscribeTabContext(callback.Get());

  // Each new tab notifies once, and tabs stay in attachment order.
  EXPECT_CALL(callback, Run(testing::_)).Times(2);
  TabInfo tab20 = MakeAttachedTab(SessionID::FromSerializedValue(20), "Tab 20");
  tab20.restored_from_aim = true;  // Should be forced to false.
  local_handle->AddAttachedTab(tab20);
  local_handle->AddAttachedTab(
      MakeAttachedTab(SessionID::FromSerializedValue(10), "Tab 10"));
  testing::Mock::VerifyAndClearExpectations(&callback);

  const auto& attached = local_handle->GetTabContextState().attached;
  ASSERT_EQ(2u, attached.size());
  EXPECT_EQ(SessionID::FromSerializedValue(20), attached[0].tab_id);
  EXPECT_FALSE(attached[0].restored_from_aim);
  EXPECT_EQ(SessionID::FromSerializedValue(10), attached[1].tab_id);

  // Re-adding an identical tab is a no-op and does not notify.
  EXPECT_CALL(callback, Run(testing::_)).Times(0);
  local_handle->AddAttachedTab(attached[0]);
  testing::Mock::VerifyAndClearExpectations(&callback);

  // Re-adding a changed tab updates it in place without reordering.
  EXPECT_CALL(callback, Run(testing::_)).Times(1);
  local_handle->AddAttachedTab(
      MakeAttachedTab(SessionID::FromSerializedValue(20), "Tab 20 renamed"));
  testing::Mock::VerifyAndClearExpectations(&callback);

  ASSERT_EQ(2u, attached.size());
  EXPECT_EQ(SessionID::FromSerializedValue(20), attached[0].tab_id);
  EXPECT_EQ("Tab 20 renamed", attached[0].title);
  EXPECT_EQ(SessionID::FromSerializedValue(10), attached[1].tab_id);
}

namespace {

std::unique_ptr<lens::ContextualInputData> MakeTabInputData(
    int32_t tab_id,
    bool is_implicit_upload = false) {
  auto data = std::make_unique<lens::ContextualInputData>();
  data->primary_content_type = lens::MimeType::kAnnotatedPageContent;
  data->tab_session_id = SessionID::FromSerializedValue(tab_id);
  data->page_url = GURL("https://example.com/" + base::NumberToString(tab_id));
  data->page_title = "Tab " + base::NumberToString(tab_id);
  data->is_implicit_upload = is_implicit_upload;
  return data;
}

FileInfo MakeTabFileInfo(const base::UnguessableToken& token,
                         int32_t tab_id,
                         uint64_t request_uuid,
                         std::optional<GURL> url = std::nullopt,
                         std::optional<std::string> title = std::nullopt,
                         bool is_implicit_upload = false) {
  FileInfo info;
  info.file_token = token;
  info.tab_session_id = SessionID::FromSerializedValue(tab_id);
  info.tab_url =
      url.value_or(GURL("https://example.com/" + base::NumberToString(tab_id)));
  info.tab_title = title.value_or("Tab " + base::NumberToString(tab_id));
  info.is_implicit_upload = is_implicit_upload;
  lens::LensOverlayRequestId req_id;
  req_id.set_uuid(request_uuid);
  info.request_id = req_id;
  return info;
}

}  // namespace

TEST_F(ContextualSearchSessionHandleTest,
       StartTabContextUploadFlow_AddsAttachedTab) {
  EXPECT_CALL(*mock_controller_ptr_, StartFileUploadFlow(_, _, _))
      .Times(testing::AnyNumber());
  base::MockCallback<ContextualSearchSessionHandle::TabContextSubscriber>
      callback;
  auto subscription = handle_->SubscribeTabContext(callback.Get());
  EXPECT_CALL(callback, Run(_)).Times(2);

  base::UnguessableToken explicit_token = handle_->CreateContextToken();
  handle_->StartTabContextUploadFlow(explicit_token, MakeTabInputData(10),
                                     std::nullopt);
  base::UnguessableToken implicit_token = handle_->CreateContextToken();
  handle_->StartTabContextUploadFlow(
      implicit_token, MakeTabInputData(20, /*is_implicit_upload=*/true),
      std::nullopt);

  // Non-tab uploads are not tracked as attached tabs.
  base::UnguessableToken non_tab_token = handle_->CreateContextToken();
  auto non_tab_data = std::make_unique<lens::ContextualInputData>();
  handle_->StartTabContextUploadFlow(non_tab_token, std::move(non_tab_data),
                                     std::nullopt);

  const auto& attached = handle_->GetTabContextState().attached;
  ASSERT_EQ(2u, attached.size());
  EXPECT_EQ(explicit_token, attached[0].context_token);
  EXPECT_EQ(SessionID::FromSerializedValue(10), attached[0].tab_id);
  EXPECT_EQ(GURL("https://example.com/10"), attached[0].url);
  EXPECT_EQ("Tab 10", attached[0].title);
  EXPECT_TRUE(attached[0].uploaded);
  EXPECT_EQ(implicit_token, attached[1].context_token);
  EXPECT_EQ(SessionID::FromSerializedValue(20), attached[1].tab_id);
  EXPECT_FALSE(attached[1].uploaded);
}

TEST_F(ContextualSearchSessionHandleTest,
       StartTabContextUploadFlow_StartsFileUploadBeforeNotifyingSubscribers) {
  base::MockCallback<ContextualSearchSessionHandle::TabContextSubscriber>
      callback;
  auto subscription = handle_->SubscribeTabContext(callback.Get());

  base::UnguessableToken implicit_token = handle_->CreateContextToken();
  {
    testing::InSequence seq;
    EXPECT_CALL(*mock_controller_ptr_,
                StartFileUploadFlow(implicit_token, _, _));
    EXPECT_CALL(callback, Run(_));
  }

  handle_->StartTabContextUploadFlow(
      implicit_token, MakeTabInputData(20, /*is_implicit_upload=*/true),
      std::nullopt);
}

TEST_F(ContextualSearchSessionHandleTest,
       StartTabContextUploadFlow_HandleDestroyedDuringStartFileUploadFlow) {
  base::MockCallback<ContextualSearchSessionHandle::TabContextSubscriber>
      callback;
  auto subscription = handle_->SubscribeTabContext(callback.Get());
  EXPECT_CALL(callback, Run(_)).Times(0);

  base::UnguessableToken token = handle_->CreateContextToken();
  EXPECT_CALL(*mock_controller_ptr_, StartFileUploadFlow(token, _, _))
      .WillOnce([&](const base::UnguessableToken&,
                    std::unique_ptr<lens::ContextualInputData>,
                    std::optional<lens::ImageEncodingOptions>) {
        mock_controller_ptr_ = nullptr;
        handle_.reset();
      });

  handle_->StartTabContextUploadFlow(token, MakeTabInputData(20), std::nullopt);
}

// Tests that `DeleteFile` removes all tokens and the attached tab entry for a
// tab when `kContextManagementInComposebox` and
// `kContextManagementInComposeboxEnableTabDeselection` are enabled.
TEST_F(ContextualSearchSessionHandleTest,
       DeleteFile_RemovesAllTokensAndAttachedTab) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitAndEnableFeatureWithParameters(
      omnibox::kContextManagementInComposebox,
      {{omnibox::kContextManagementInComposeboxEnableTabDeselection.name,
        "true"}});

  EXPECT_CALL(*mock_controller_ptr_, StartFileUploadFlow(_, _, _))
      .Times(testing::AnyNumber());

  base::UnguessableToken old_token = handle_->CreateContextToken();
  handle_->StartTabContextUploadFlow(old_token, MakeTabInputData(10),
                                     std::nullopt);
  handle_->StartTabContextUploadFlow(handle_->CreateContextToken(),
                                     MakeTabInputData(30), std::nullopt);

  // Re-uploading tab 10 with a new token updates it in place.
  base::UnguessableToken new_token = handle_->CreateContextToken();
  handle_->StartTabContextUploadFlow(new_token, MakeTabInputData(10),
                                     std::nullopt);
  const auto& attached = handle_->GetTabContextState().attached;
  ASSERT_EQ(2u, attached.size());
  EXPECT_EQ(SessionID::FromSerializedValue(10), attached[0].tab_id);
  EXPECT_EQ(new_token, attached[0].context_token);

  FileInfo old_info;
  old_info.file_token = old_token;
  old_info.tab_session_id = SessionID::FromSerializedValue(10);
  FileInfo new_info;
  new_info.file_token = new_token;
  new_info.tab_session_id = SessionID::FromSerializedValue(10);
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(_))
      .WillRepeatedly(testing::Return(nullptr));
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(old_token))
      .WillRepeatedly(testing::Return(&old_info));
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(new_token))
      .WillRepeatedly(testing::Return(&new_info));
  EXPECT_CALL(*mock_controller_ptr_, DeleteFile(_))
      .WillRepeatedly(testing::Return(true));

  // When `kContextManagementInComposebox` and
  // `kContextManagementInComposeboxEnableTabDeselection` are enabled, deleting
  // a token for tab 10 cleans up all tokens associated with that tab and
  // removes it from `attached`, keeping the other tabs in order.
  EXPECT_TRUE(handle_->DeleteFile(old_token));
  ASSERT_EQ(1u, attached.size());
  EXPECT_EQ(SessionID::FromSerializedValue(30), attached[0].tab_id);
}

// Tests that `DeleteFile` only removes the attached tab when its current token
// is deleted when `kContextManagementInComposebox` is disabled.
TEST_F(ContextualSearchSessionHandleTest,
       DeleteFile_RemovesAttachedTabOnlyForCurrentToken) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitAndDisableFeature(
      omnibox::kContextManagementInComposebox);

  EXPECT_CALL(*mock_controller_ptr_, StartFileUploadFlow(_, _, _))
      .Times(testing::AnyNumber());

  base::UnguessableToken old_token = handle_->CreateContextToken();
  handle_->StartTabContextUploadFlow(old_token, MakeTabInputData(10),
                                     std::nullopt);
  handle_->StartTabContextUploadFlow(handle_->CreateContextToken(),
                                     MakeTabInputData(30), std::nullopt);

  // Re-uploading tab 10 with a new token updates it in place.
  base::UnguessableToken new_token = handle_->CreateContextToken();
  handle_->StartTabContextUploadFlow(new_token, MakeTabInputData(10),
                                     std::nullopt);
  const auto& attached = handle_->GetTabContextState().attached;
  ASSERT_EQ(2u, attached.size());
  EXPECT_EQ(SessionID::FromSerializedValue(10), attached[0].tab_id);
  EXPECT_EQ(new_token, attached[0].context_token);

  FileInfo old_info;
  old_info.file_token = old_token;
  old_info.tab_session_id = SessionID::FromSerializedValue(10);
  FileInfo new_info;
  new_info.file_token = new_token;
  new_info.tab_session_id = SessionID::FromSerializedValue(10);
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(old_token))
      .WillRepeatedly(testing::Return(&old_info));
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(new_token))
      .WillRepeatedly(testing::Return(&new_info));
  EXPECT_CALL(*mock_controller_ptr_, DeleteFile(_))
      .WillRepeatedly(testing::Return(true));

  // Deleting the superseded token keeps the tab attached.
  EXPECT_TRUE(handle_->DeleteFile(old_token));
  ASSERT_EQ(2u, attached.size());
  EXPECT_EQ(SessionID::FromSerializedValue(10), attached[0].tab_id);

  // Deleting the current token removes it, keeping the others in order.
  EXPECT_TRUE(handle_->DeleteFile(new_token));
  ASSERT_EQ(1u, attached.size());
  EXPECT_EQ(SessionID::FromSerializedValue(30), attached[0].tab_id);
}

TEST_F(ContextualSearchSessionHandleTest,
       ClearFiles_KeepsSubmittedAttachedTabsAndDropsNotSubmittedOnCancel) {
  EXPECT_CALL(*mock_controller_ptr_, StartFileUploadFlow(_, _, _))
      .Times(testing::AnyNumber());
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(_))
      .WillRepeatedly(testing::Return(nullptr));

  // Submit tab: submitting promotes and keeps the added tab attached.
  const base::UnguessableToken submitted_token = handle_->CreateContextToken();
  handle_->StartTabContextUploadFlow(submitted_token, MakeTabInputData(10),
                                     std::nullopt);
  FileInfo submitted_info;
  submitted_info.file_token = submitted_token;
  submitted_info.tab_session_id = SessionID::FromSerializedValue(10);
  lens::LensOverlayRequestId req_id;
  req_id.set_uuid(1001);
  submitted_info.request_id = req_id;
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(submitted_token))
      .WillRepeatedly(testing::Return(&submitted_info));
  handle_->ClearFiles(/*query_submitted=*/true);
  ASSERT_EQ(1u, handle_->GetTabContextState().attached.size());

  // Add another tab. Cancelling drops only the not yet submitted tab.
  handle_->StartTabContextUploadFlow(handle_->CreateContextToken(),
                                     MakeTabInputData(20), std::nullopt);
  ASSERT_EQ(2u, handle_->GetTabContextState().attached.size());
  handle_->ClearFiles(/*query_submitted=*/false);
  const auto& attached = handle_->GetTabContextState().attached;
  ASSERT_EQ(1u, attached.size());
  EXPECT_EQ(SessionID::FromSerializedValue(10), attached[0].tab_id);
}

TEST_F(ContextualSearchSessionHandleTest,
       AttachTabPendingUpload_AttachesThenUpdatesOnUpload) {
  EXPECT_CALL(*mock_controller_ptr_, StartFileUploadFlow(_, _, _))
      .Times(testing::AnyNumber());

  base::UnguessableToken delayed_token = handle_->CreateContextToken();
  handle_->AttachTabPendingUpload(delayed_token,
                                  SessionID::FromSerializedValue(10),
                                  GURL("https://example.com/10"), "Tab 10");
  handle_->StartTabContextUploadFlow(handle_->CreateContextToken(),
                                     MakeTabInputData(20), std::nullopt);

  const auto& attached = handle_->GetTabContextState().attached;
  ASSERT_EQ(2u, attached.size());
  EXPECT_EQ(delayed_token, attached[0].context_token);
  EXPECT_EQ(SessionID::FromSerializedValue(10), attached[0].tab_id);
  EXPECT_EQ(GURL("https://example.com/10"), attached[0].url);
  EXPECT_EQ("Tab 10", attached[0].title);
  EXPECT_FALSE(attached[0].uploaded);

  // The delayed upload updates the entry in place.
  handle_->StartTabContextUploadFlow(delayed_token, MakeTabInputData(10),
                                     std::nullopt);
  ASSERT_EQ(2u, attached.size());
  EXPECT_EQ(SessionID::FromSerializedValue(10), attached[0].tab_id);
  EXPECT_EQ(delayed_token, attached[0].context_token);
  EXPECT_TRUE(attached[0].uploaded);
  EXPECT_EQ(SessionID::FromSerializedValue(20), attached[1].tab_id);
}

TEST_F(ContextualSearchSessionHandleTest,
       AttachTabPendingUpload_IgnoresUnknownToken) {
  handle_->AttachTabPendingUpload(base::UnguessableToken::Create(),
                                  SessionID::FromSerializedValue(10),
                                  GURL("https://example.com/10"), "Tab 10");
  EXPECT_TRUE(handle_->GetTabContextState().attached.empty());
}

// Remove file by token, not `FileInfo`.
TEST_F(ContextualSearchSessionHandleTest,
       DeleteFile_RemovesDelayedTabWithoutFileInfo) {
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(_))
      .WillRepeatedly(testing::Return(nullptr));

  base::UnguessableToken delayed_token = handle_->CreateContextToken();
  handle_->AttachTabPendingUpload(delayed_token,
                                  SessionID::FromSerializedValue(10),
                                  GURL("https://example.com/10"), "Tab 10");
  ASSERT_EQ(1u, handle_->GetTabContextState().attached.size());

  base::MockCallback<ContextualSearchSessionHandle::TabContextSubscriber>
      callback;
  auto subscription = handle_->SubscribeTabContext(callback.Get());
  EXPECT_CALL(callback, Run(_)).Times(1);
  handle_->DeleteFile(delayed_token);
  EXPECT_TRUE(handle_->GetTabContextState().attached.empty());
}

TEST_F(ContextualSearchSessionHandleTest,
       RemoveUploadedContextToken_AddsThenRemovesDelayedTab) {
  base::UnguessableToken delayed_token = handle_->CreateContextToken();
  handle_->AttachTabPendingUpload(delayed_token,
                                  SessionID::FromSerializedValue(10),
                                  GURL("https://example.com/10"), "Tab 10");
  ASSERT_EQ(1u, handle_->GetTabContextState().attached.size());

  EXPECT_TRUE(handle_->RemoveUploadedContextToken(delayed_token));
  EXPECT_TRUE(handle_->GetTabContextState().attached.empty());
}

TEST_F(ContextualSearchSessionHandleTest,
       SubmittedTabIsTrackedInAttachedAndNotifies) {
  auto mock_controller =
      std::make_unique<MockContextualSearchContextController>();
  MockContextualSearchContextController* mock_controller_ptr =
      mock_controller.get();

  auto local_handle =
      service_->CreateSessionForTesting(std::move(mock_controller), nullptr);
  local_handle->CheckSearchContentSharingSettings(&prefs_);

  base::UnguessableToken tab_token = local_handle->CreateContextToken();
  FileInfo tab_info;
  tab_info.file_token = tab_token;
  tab_info.tab_session_id = SessionID::FromSerializedValue(5);
  lens::LensOverlayRequestId req_id;
  req_id.set_uuid(42);
  tab_info.request_id = req_id;
  tab_info.tab_url = GURL("https://example.com/5");
  tab_info.tab_title = "Tab 5";
  EXPECT_CALL(*mock_controller_ptr, GetFileInfo(tab_token))
      .WillRepeatedly(testing::Return(&tab_info));
  EXPECT_CALL(*mock_controller_ptr, CreateClientToAimRequest(_))
      .WillOnce(testing::Return(lens::ClientToAimMessage()));

  base::MockCallback<ContextualSearchSessionHandle::TabContextSubscriber>
      callback;
  auto subscription = local_handle->SubscribeTabContext(callback.Get());
  EXPECT_CALL(callback, Run(testing::_)).Times(1);

  local_handle->CreateClientToAimRequest(
      std::make_unique<
          ContextualSearchContextController::CreateClientToAimRequestInfo>());

  const TabContextState& state = local_handle->GetTabContextState();
  EXPECT_TRUE(state.restored.empty());
  ASSERT_EQ(1u, state.attached.size());
  const TabInfo& tab = state.attached[0];
  EXPECT_EQ(tab_token, tab.context_token);
  EXPECT_EQ(SessionID::FromSerializedValue(5), tab.tab_id);
  ASSERT_TRUE(tab.request_id.has_value());
  EXPECT_EQ(42u, tab.request_id->uuid());
  EXPECT_TRUE(tab.uploaded);
  EXPECT_TRUE(tab.submitted);
  EXPECT_FALSE(tab.restored_from_aim);

  auto persisted = local_handle->GetPersistedTabs();
  ASSERT_EQ(1u, persisted.size());
  EXPECT_EQ(tab_token, persisted.at(SessionID::FromSerializedValue(5)).first);
}

TEST_F(ContextualSearchSessionHandleTest,
       SetRestoredTabsDoesNotTouchSubmittedTabs) {
  auto local_handle = service_->CreateSessionForTesting(
      std::make_unique<MockContextualSearchContextController>(), nullptr);

  base::UnguessableToken token = base::UnguessableToken::Create();
  SessionID session_id = SessionID::FromSerializedValue(5);
  local_handle->SetPersistedTabs(
      {{session_id, {token, lens::LensOverlayRequestId()}}});

  local_handle->SetRestoredTabs(
      {MakeRestoredTab("https://example.com/10", "Tab 10",
                       SessionID::FromSerializedValue(10)),
       MakeRestoredTab("https://example.com/5", "AIM Tab 5", session_id)});

  const TabContextState& state = local_handle->GetTabContextState();
  ASSERT_EQ(2u, state.restored.size());
  EXPECT_EQ(SessionID::FromSerializedValue(10), state.restored[0].tab_id);
  EXPECT_TRUE(state.restored[0].restored_from_aim);
  EXPECT_EQ(session_id, state.restored[1].tab_id);
  EXPECT_TRUE(state.restored[1].restored_from_aim);
  ASSERT_EQ(1u, state.attached.size());
  EXPECT_EQ(token, state.attached[0].context_token);
  EXPECT_EQ(1u, local_handle->GetPersistedTabs().size());
  EXPECT_EQ(token, local_handle->GetTokenForTab(session_id));

  // Clearing restored tabs keeps the submitted tab.
  local_handle->SetRestoredTabs({});
  EXPECT_TRUE(state.restored.empty());
  EXPECT_EQ(1u, state.attached.size());
}

TEST_F(ContextualSearchSessionHandleTest,
       AimRestoredTabsAreNotTreatedAsPersisted) {
  auto local_handle = service_->CreateSessionForTesting(
      std::make_unique<MockContextualSearchContextController>(), nullptr);

  local_handle->SetRestoredTabs({MakeRestoredTab(
      "https://example.com/3", "Tab 3", SessionID::FromSerializedValue(3))});

  EXPECT_TRUE(local_handle->GetPersistedTabs().empty());
  EXPECT_TRUE(local_handle->GetTokenForTab(SessionID::FromSerializedValue(3))
                  .is_empty());

  // Replacing persisted tabs does not touch AIM restored tabs.
  local_handle->SetPersistedTabs({});
  EXPECT_EQ(1u, local_handle->GetTabContextState().restored.size());
}

TEST_F(
    ContextualSearchSessionHandleTest,
    DeleteFile_PersistedTabAfterClearSubmittedContextTokens_RetainedForRemoval) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitAndEnableFeatureWithParameters(
      omnibox::kContextManagementInComposebox,
      {{"enable_tab_deselection", "true"}});

  auto mock_controller =
      std::make_unique<MockContextualSearchContextController>();
  MockContextualSearchContextController* mock_controller_ptr =
      mock_controller.get();

  auto mock_validator = std::make_unique<MockTabValidator>();
  MockTabValidator* mock_validator_ptr = mock_validator.get();
  auto local_service = std::make_unique<ContextualSearchService>(
      nullptr, nullptr, nullptr, nullptr, version_info::Channel::UNKNOWN, "",
      std::move(mock_validator), base::DoNothing());

  auto local_handle = local_service->CreateSessionForTesting(
      std::move(mock_controller), nullptr);
  local_handle->CheckSearchContentSharingSettings(&prefs_);
  EXPECT_CALL(*mock_validator_ptr, AreUrlsEquivalent(_, _, _, _))
      .WillRepeatedly(testing::Return(true));

  base::UnguessableToken tab_token = local_handle->CreateContextToken();
  FileInfo tab_file_info;
  tab_file_info.file_token = tab_token;
  tab_file_info.tab_session_id = SessionID::FromSerializedValue(1);
  tab_file_info.tab_url = GURL("https://google.com");
  lens::LensOverlayRequestId req_id;
  req_id.set_uuid(12345);
  tab_file_info.request_id = req_id;

  EXPECT_CALL(*mock_controller_ptr, GetFileInfo(tab_token))
      .WillRepeatedly(testing::Return(&tab_file_info));
  EXPECT_CALL(*mock_controller_ptr, CreateClientToAimRequest(_))
      .WillOnce(testing::Return(lens::ClientToAimMessage()));
  local_handle->CreateClientToAimRequest(
      std::make_unique<
          ContextualSearchContextController::CreateClientToAimRequestInfo>());

  // Simulate server response clearing `submitted_context_tokens_` while
  // keeping persisted tabs in `tab_context_.attached`.
  local_handle->ClearSubmittedContextTokens();

  // Deleting a persisted tab after `ClearSubmittedContextTokens()` must mark
  // its entry pending removal in `submitted_tabs_` (removing it from
  // `tab_context_.attached`) without deleting its `FileInfo` from the
  // controller before `TakeRemovedContexts()` runs.
  EXPECT_CALL(*mock_controller_ptr, DeleteFile(tab_token)).Times(0);
  EXPECT_TRUE(local_handle->DeleteFile(tab_token));
  EXPECT_TRUE(local_handle->GetTabContextState().attached.empty());
  EXPECT_TRUE(local_handle->GetTabContextState().deselected.contains(
      SessionID::FromSerializedValue(1)));
  // Deleting an already-pending-removal submitted token a second time must not
  // delete its `FileInfo` from the controller.
  EXPECT_TRUE(local_handle->DeleteFile(tab_token));

  std::vector<lens::LensOverlayRequestId> removed =
      local_handle->TakeRemovedContexts();
  ASSERT_EQ(removed.size(), 1u);
  EXPECT_EQ(removed[0].uuid(), 12345u);
}

TEST_F(
    ContextualSearchSessionHandleTest,
    DeleteFile_NavigatedPersistedTab_NotMarkedDeselectedButRetainedForRemoval) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitWithFeaturesAndParameters(
      {{omnibox::kContextManagementInComposebox,
        {{"enable_tab_deselection", "true"}}},
       {lens::features::kLensDeleteContextOnPageNavigation, {}}},
      {});

  auto mock_controller =
      std::make_unique<MockContextualSearchContextController>();
  MockContextualSearchContextController* mock_controller_ptr =
      mock_controller.get();

  auto mock_validator = std::make_unique<MockTabValidator>();
  MockTabValidator* mock_validator_ptr = mock_validator.get();
  auto local_service = std::make_unique<ContextualSearchService>(
      nullptr, nullptr, nullptr, nullptr, version_info::Channel::UNKNOWN, "",
      std::move(mock_validator), base::DoNothing());

  auto local_handle = local_service->CreateSessionForTesting(
      std::move(mock_controller), nullptr);
  local_handle->CheckSearchContentSharingSettings(&prefs_);

  base::UnguessableToken tab_token = local_handle->CreateContextToken();
  FileInfo tab_file_info;
  tab_file_info.file_token = tab_token;
  tab_file_info.tab_session_id = SessionID::FromSerializedValue(1);
  tab_file_info.tab_url = GURL("https://google.com");
  lens::LensOverlayRequestId req_id;
  req_id.set_uuid(12345);
  tab_file_info.request_id = req_id;

  EXPECT_CALL(*mock_controller_ptr, GetFileInfo(tab_token))
      .WillRepeatedly(testing::Return(&tab_file_info));
  EXPECT_CALL(*mock_controller_ptr, CreateClientToAimRequest(_))
      .WillOnce(testing::Return(lens::ClientToAimMessage()));
  local_handle->CreateClientToAimRequest(
      std::make_unique<
          ContextualSearchContextController::CreateClientToAimRequestInfo>());

  local_handle->ClearSubmittedContextTokens();

  // Browser tab navigates away, and WebUI calls `DeleteFile(tab_token)`.
  EXPECT_CALL(*mock_validator_ptr,
              IsTabValidAndPointingToUrl(testing::Ref(tab_file_info)))
      .WillRepeatedly(testing::Return(false));
  EXPECT_CALL(*mock_controller_ptr, DeleteFile(tab_token)).Times(0);

  EXPECT_TRUE(local_handle->DeleteFile(tab_token));
  EXPECT_TRUE(local_handle->GetTabContextState().attached.empty());
  EXPECT_FALSE(local_handle->GetTabContextState().deselected.contains(
      SessionID::FromSerializedValue(1)));
  EXPECT_TRUE(local_handle->GetSubmittedContextFileInfos().empty());
  EXPECT_FALSE(local_handle->IsTabInContext(SessionID::FromSerializedValue(1)));

  std::vector<lens::LensOverlayRequestId> removed =
      local_handle->TakeRemovedContexts();
  ASSERT_EQ(removed.size(), 1u);
  EXPECT_EQ(removed[0].uuid(), 12345u);
}

TEST_F(
    ContextualSearchSessionHandleTest,
    NavigatedPersistedTab_ReattachedWithNewUrl_RemovesOldContextAndSubmitsNew) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitWithFeaturesAndParameters(
      {{omnibox::kContextManagementInComposebox,
        {{"enable_tab_deselection", "true"}}},
       {lens::features::kLensDeleteContextOnPageNavigation, {}}},
      {});

  auto mock_controller =
      std::make_unique<MockContextualSearchContextController>();
  MockContextualSearchContextController* mock_controller_ptr =
      mock_controller.get();

  auto mock_validator = std::make_unique<MockTabValidator>();
  MockTabValidator* mock_validator_ptr = mock_validator.get();
  auto local_service = std::make_unique<ContextualSearchService>(
      nullptr, nullptr, nullptr, nullptr, version_info::Channel::UNKNOWN, "",
      std::move(mock_validator), base::DoNothing());

  auto local_handle = local_service->CreateSessionForTesting(
      std::move(mock_controller), nullptr);
  local_handle->CheckSearchContentSharingSettings(&prefs_);
  EXPECT_CALL(*mock_controller_ptr, StartFileUploadFlow(_, _, _))
      .Times(testing::AnyNumber());

  // 1. Attach and submit Tab 1 pointing to URL 1.
  base::UnguessableToken tab_token1 = local_handle->CreateContextToken();
  auto input_data1 = MakeTabInputData(1);
  input_data1->page_url = GURL("https://example.com/1");
  local_handle->StartTabContextUploadFlow(tab_token1, std::move(input_data1),
                                          std::nullopt);

  FileInfo tab_file_info1;
  tab_file_info1.file_token = tab_token1;
  tab_file_info1.tab_session_id = SessionID::FromSerializedValue(1);
  tab_file_info1.tab_url = GURL("https://example.com/1");
  lens::LensOverlayRequestId req_id1;
  req_id1.set_uuid(11111);
  tab_file_info1.request_id = req_id1;

  EXPECT_CALL(*mock_controller_ptr, GetFileInfo(tab_token1))
      .WillRepeatedly(testing::Return(&tab_file_info1));
  EXPECT_CALL(*mock_controller_ptr, CreateClientToAimRequest(_))
      .WillOnce(testing::Return(lens::ClientToAimMessage()));
  local_handle->CreateClientToAimRequest(
      std::make_unique<
          ContextualSearchContextController::CreateClientToAimRequestInfo>());
  local_handle->ClearSubmittedContextTokens();

  // 2. Tab 1 navigates to URL 2, and a new token is uploaded for URL 2 (e.g.,
  // via the active tab auto-chip or re-selecting the tab), while WebUI cleans
  // up the stale `tab_token1`.
  base::UnguessableToken tab_token2 = local_handle->CreateContextToken();
  auto input_data2 = MakeTabInputData(1);
  input_data2->page_url = GURL("https://example.com/2");
  local_handle->StartTabContextUploadFlow(tab_token2, std::move(input_data2),
                                          std::nullopt);

  FileInfo tab_file_info2;
  tab_file_info2.file_token = tab_token2;
  tab_file_info2.tab_session_id = SessionID::FromSerializedValue(1);
  tab_file_info2.tab_url = GURL("https://example.com/2");
  lens::LensOverlayRequestId req_id2;
  req_id2.set_uuid(22222);
  tab_file_info2.request_id = req_id2;

  EXPECT_CALL(*mock_controller_ptr, GetFileInfo(tab_token2))
      .WillRepeatedly(testing::Return(&tab_file_info2));
  EXPECT_CALL(*mock_validator_ptr,
              IsTabValidAndPointingToUrl(testing::Ref(tab_file_info1)))
      .WillRepeatedly(testing::Return(false));
  EXPECT_CALL(*mock_validator_ptr,
              IsTabValidAndPointingToUrl(testing::Ref(tab_file_info2)))
      .WillRepeatedly(testing::Return(true));
  EXPECT_CALL(*mock_validator_ptr, IsTabOpen(SessionID::FromSerializedValue(1)))
      .WillRepeatedly(testing::Return(true));

  // Deleting the stale navigated `tab_token1` must not delete the valid
  // `tab_token2` or mark the tab as deselected.
  EXPECT_CALL(*mock_controller_ptr, DeleteFile(_)).Times(0);
  EXPECT_TRUE(local_handle->DeleteFile(tab_token1));
  EXPECT_FALSE(local_handle->GetTabContextState().deselected.contains(
      SessionID::FromSerializedValue(1)));
  EXPECT_THAT(local_handle->GetUploadedContextTokens(),
              testing::ElementsAre(tab_token2));

  // 3. Submitting the next query must report `req_id1` in `removed_contexts`
  // and submit `tab_token2` as the new context for Tab 1.
  base::HistogramTester histogram_tester;
  std::unique_ptr<
      ContextualSearchContextController::CreateClientToAimRequestInfo>
      captured_info;
  EXPECT_CALL(*mock_controller_ptr, CreateClientToAimRequest(_))
      .WillOnce([&captured_info](
                    std::unique_ptr<ContextualSearchContextController::
                                        CreateClientToAimRequestInfo> info) {
        captured_info = std::move(info);
        return lens::ClientToAimMessage();
      });
  local_handle->CreateClientToAimRequest(
      std::make_unique<
          ContextualSearchContextController::CreateClientToAimRequestInfo>());

  ASSERT_TRUE(captured_info);
  ASSERT_EQ(captured_info->removed_contexts.size(), 1u);
  EXPECT_EQ(captured_info->removed_contexts[0].uuid(), 11111u);
  EXPECT_THAT(captured_info->file_tokens, testing::ElementsAre(tab_token2));

  const auto& attached = local_handle->GetTabContextState().attached;
  ASSERT_EQ(attached.size(), 1u);
  EXPECT_TRUE(attached[0].submitted);
  EXPECT_EQ(attached[0].context_token, tab_token2);
  EXPECT_EQ(attached[0].url, GURL("https://example.com/2"));

  histogram_tester.ExpectBucketCount(
      "ContextualTasks.RemovedContext.Reason",
      ContextualTasksRemovedContextReason::kBrowserTabNavigated, 1);
  histogram_tester.ExpectBucketCount(
      "ContextualTasks.RemovedContext.CountPerQuery", 1, 1);
  histogram_tester.ExpectBucketCount(
      "ContextualTasks.RemovedContext.RemainingTabsCount", 1, 1);
}

TEST_F(
    ContextualSearchSessionHandleTest,
    CreateClientToAimRequest_RecordsRemovedContextHistograms_BrowserTabClosed) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitWithFeatures(
      {omnibox::kContextManagementInComposebox,
       lens::features::kLensDeleteContextOnPageNavigation},
      {});

  auto tab_validator = std::make_unique<MockTabValidator>();
  MockTabValidator* tab_validator_ptr = tab_validator.get();
  auto mock_service = std::make_unique<ContextualSearchService>(
      nullptr, nullptr, nullptr, nullptr, version_info::Channel::UNKNOWN, "",
      std::move(tab_validator), base::DoNothing());

  auto mock_controller =
      std::make_unique<MockContextualSearchContextController>();
  MockContextualSearchContextController* mock_controller_ptr =
      mock_controller.get();

  auto local_handle = mock_service->CreateSessionForTesting(
      std::move(mock_controller), nullptr);
  local_handle->CheckSearchContentSharingSettings(&prefs_);

  base::HistogramTester histogram_tester;

  // Turn 1: Submit Tab A (token 1).
  base::UnguessableToken tab_token1 = local_handle->CreateContextToken();
  FileInfo tab_info1;
  tab_info1.file_token = tab_token1;
  tab_info1.tab_session_id = SessionID::FromSerializedValue(1);
  tab_info1.request_id = lens::LensOverlayRequestId();

  EXPECT_CALL(*mock_controller_ptr, GetFileInfo(tab_token1))
      .WillRepeatedly(testing::Return(&tab_info1));

  auto request_info1 = std::make_unique<
      ContextualSearchContextController::CreateClientToAimRequestInfo>();
  EXPECT_CALL(*mock_controller_ptr, CreateClientToAimRequest(_))
      .WillOnce(testing::Return(lens::ClientToAimMessage()));
  local_handle->CreateClientToAimRequest(std::move(request_info1));

  // Turn 2: Tab A is closed in browser.
  EXPECT_CALL(*tab_validator_ptr, IsTabValidAndPointingToUrl(testing::_))
      .WillRepeatedly(testing::Return(false));

  auto request_info2 = std::make_unique<
      ContextualSearchContextController::CreateClientToAimRequestInfo>();
  EXPECT_CALL(*mock_controller_ptr, CreateClientToAimRequest(_))
      .WillOnce(testing::Return(lens::ClientToAimMessage()));
  local_handle->CreateClientToAimRequest(std::move(request_info2));

  histogram_tester.ExpectBucketCount(
      "ContextualTasks.RemovedContext.Reason",
      ContextualTasksRemovedContextReason::kBrowserTabClosed, 1);
  histogram_tester.ExpectBucketCount(
      "ContextualTasks.RemovedContext.CountPerQuery", 1, 1);
  histogram_tester.ExpectBucketCount(
      "ContextualTasks.RemovedContext.RemainingTabsCount", 0, 1);
}

TEST_F(
    ContextualSearchSessionHandleTest,
    CreateClientToAimRequest_RecordsRemovedContextHistograms_BrowserTabNavigated) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitWithFeatures(
      {lens::features::kLensDeleteContextOnPageNavigation}, {});

  auto tab_validator = std::make_unique<MockTabValidator>();
  MockTabValidator* tab_validator_ptr = tab_validator.get();
  auto mock_service = std::make_unique<ContextualSearchService>(
      nullptr, nullptr, nullptr, nullptr, version_info::Channel::UNKNOWN, "",
      std::move(tab_validator), base::DoNothing());

  auto mock_controller =
      std::make_unique<MockContextualSearchContextController>();
  MockContextualSearchContextController* mock_controller_ptr =
      mock_controller.get();

  auto local_handle = mock_service->CreateSessionForTesting(
      std::move(mock_controller), nullptr);
  local_handle->CheckSearchContentSharingSettings(&prefs_);

  base::HistogramTester histogram_tester;

  // Turn 1: Submit Tab A (token 1).
  base::UnguessableToken tab_token1 = local_handle->CreateContextToken();
  FileInfo tab_info1;
  tab_info1.file_token = tab_token1;
  tab_info1.tab_session_id = SessionID::FromSerializedValue(1);
  tab_info1.request_id = lens::LensOverlayRequestId();

  EXPECT_CALL(*mock_controller_ptr, GetFileInfo(tab_token1))
      .WillRepeatedly(testing::Return(&tab_info1));

  auto request_info1 = std::make_unique<
      ContextualSearchContextController::CreateClientToAimRequestInfo>();
  EXPECT_CALL(*mock_controller_ptr, CreateClientToAimRequest(_))
      .WillOnce(testing::Return(lens::ClientToAimMessage()));
  local_handle->CreateClientToAimRequest(std::move(request_info1));

  // Turn 2: Tab A navigated in browser (still open, but no longer pointing to
  // the uploaded URL).
  EXPECT_CALL(*tab_validator_ptr,
              IsTabValidAndPointingToUrl(testing::Ref(tab_info1)))
      .WillRepeatedly(testing::Return(false));
  EXPECT_CALL(*tab_validator_ptr, IsTabOpen(SessionID::FromSerializedValue(1)))
      .WillRepeatedly(testing::Return(true));

  auto request_info2 = std::make_unique<
      ContextualSearchContextController::CreateClientToAimRequestInfo>();
  EXPECT_CALL(*mock_controller_ptr, CreateClientToAimRequest(_))
      .WillOnce(testing::Return(lens::ClientToAimMessage()));
  local_handle->CreateClientToAimRequest(std::move(request_info2));

  histogram_tester.ExpectBucketCount(
      "ContextualTasks.RemovedContext.Reason",
      ContextualTasksRemovedContextReason::kBrowserTabNavigated, 1);
}

TEST_F(
    ContextualSearchSessionHandleTest,
    CreateClientToAimRequest_RecordsRemovedContextHistograms_SmartTabSharingDisabled) {
  auto mock_controller =
      std::make_unique<MockContextualSearchContextController>();
  MockContextualSearchContextController* mock_controller_ptr =
      mock_controller.get();

  auto local_handle =
      service_->CreateSessionForTesting(std::move(mock_controller), nullptr);
  local_handle->CheckSearchContentSharingSettings(&prefs_);

  // Set smart tab sharing active and submit Tab A.
  local_handle->set_smart_tab_sharing_active(true);
  base::UnguessableToken tab_token = local_handle->CreateContextToken();
  FileInfo tab_info;
  tab_info.file_token = tab_token;
  tab_info.tab_session_id = SessionID::FromSerializedValue(1);
  lens::LensOverlayRequestId req_id;
  req_id.set_uuid(12345);
  tab_info.request_id = req_id;

  EXPECT_CALL(*mock_controller_ptr, GetFileInfo(tab_token))
      .WillRepeatedly(testing::Return(&tab_info));

  auto request_info1 = std::make_unique<
      ContextualSearchContextController::CreateClientToAimRequestInfo>();
  EXPECT_CALL(*mock_controller_ptr, CreateClientToAimRequest(_))
      .WillOnce(testing::Return(lens::ClientToAimMessage()));
  local_handle->CreateClientToAimRequest(std::move(request_info1));

  // Toggle STS off (resets context).
  local_handle->OnSmartTabSharingToggled(false);
  EXPECT_TRUE(local_handle->GetPersistedTabs().empty());

  base::HistogramTester histogram_tester;

  auto request_info2 = std::make_unique<
      ContextualSearchContextController::CreateClientToAimRequestInfo>();
  EXPECT_CALL(*mock_controller_ptr, CreateClientToAimRequest(_))
      .WillOnce(testing::Return(lens::ClientToAimMessage()));
  local_handle->CreateClientToAimRequest(std::move(request_info2));

  EXPECT_TRUE(local_handle->GetPersistedTabs().empty());

  histogram_tester.ExpectBucketCount(
      "ContextualTasks.RemovedContext.Reason",
      ContextualTasksRemovedContextReason::kSmartTabSharingDisabled, 1);
  histogram_tester.ExpectBucketCount(
      "ContextualTasks.RemovedContext.CountPerQuery", 1, 1);
  histogram_tester.ExpectBucketCount(
      "ContextualTasks.RemovedContext.RemainingTabsCount", 0, 1);
}

TEST_F(ContextualSearchSessionHandleTest,
       CreateClientToAimRequest_RecordsRemainingTabsCountWithMultipleTabs) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitWithFeatures(
      {omnibox::kContextManagementInComposebox,
       lens::features::kLensDeleteContextOnPageNavigation},
      {});

  auto tab_validator = std::make_unique<MockTabValidator>();
  MockTabValidator* tab_validator_ptr = tab_validator.get();
  auto mock_service = std::make_unique<ContextualSearchService>(
      nullptr, nullptr, nullptr, nullptr, version_info::Channel::UNKNOWN, "",
      std::move(tab_validator), base::DoNothing());

  auto mock_controller =
      std::make_unique<MockContextualSearchContextController>();
  MockContextualSearchContextController* mock_controller_ptr =
      mock_controller.get();

  auto local_handle = mock_service->CreateSessionForTesting(
      std::move(mock_controller), nullptr);
  local_handle->CheckSearchContentSharingSettings(&prefs_);

  base::HistogramTester histogram_tester;

  // Turn 1: Submit Tab A (session 1) and Tab B (session 2).
  base::UnguessableToken tab_token1 = local_handle->CreateContextToken();
  FileInfo tab_info1;
  tab_info1.file_token = tab_token1;
  tab_info1.tab_session_id = SessionID::FromSerializedValue(1);
  tab_info1.request_id = lens::LensOverlayRequestId();

  base::UnguessableToken tab_token2 = local_handle->CreateContextToken();
  FileInfo tab_info2;
  tab_info2.file_token = tab_token2;
  tab_info2.tab_session_id = SessionID::FromSerializedValue(2);
  tab_info2.request_id = lens::LensOverlayRequestId();

  EXPECT_CALL(*mock_controller_ptr, GetFileInfo(tab_token1))
      .WillRepeatedly(testing::Return(&tab_info1));
  EXPECT_CALL(*mock_controller_ptr, GetFileInfo(tab_token2))
      .WillRepeatedly(testing::Return(&tab_info2));

  auto request_info1 = std::make_unique<
      ContextualSearchContextController::CreateClientToAimRequestInfo>();
  EXPECT_CALL(*mock_controller_ptr, CreateClientToAimRequest(_))
      .WillOnce(testing::Return(lens::ClientToAimMessage()));
  local_handle->CreateClientToAimRequest(std::move(request_info1));

  // Turn 2: Tab A is closed (invalid), Tab B remains open (valid).
  EXPECT_CALL(*tab_validator_ptr, IsTabValidAndPointingToUrl(testing::_))
      .WillRepeatedly([](const FileInfo& file_info) {
        return file_info.tab_session_id == SessionID::FromSerializedValue(2);
      });

  auto request_info2 = std::make_unique<
      ContextualSearchContextController::CreateClientToAimRequestInfo>();
  EXPECT_CALL(*mock_controller_ptr, CreateClientToAimRequest(_))
      .WillOnce(testing::Return(lens::ClientToAimMessage()));
  local_handle->CreateClientToAimRequest(std::move(request_info2));

  histogram_tester.ExpectBucketCount(
      "ContextualTasks.RemovedContext.Reason",
      ContextualTasksRemovedContextReason::kBrowserTabClosed, 1);
  histogram_tester.ExpectBucketCount(
      "ContextualTasks.RemovedContext.CountPerQuery", 1, 1);
  histogram_tester.ExpectBucketCount(
      "ContextualTasks.RemovedContext.RemainingTabsCount", 1, 1);
}

TEST_F(
    ContextualSearchSessionHandleTest,
    CreateClientToAimRequest_UserDeselectedTab_RecordsCountAndRemainingTabs) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitAndEnableFeatureWithParameters(
      omnibox::kContextManagementInComposebox,
      {{"enable_tab_deselection", "true"}});

  auto mock_controller =
      std::make_unique<MockContextualSearchContextController>();
  MockContextualSearchContextController* mock_controller_ptr =
      mock_controller.get();

  auto mock_validator = std::make_unique<MockTabValidator>();
  MockTabValidator* mock_validator_ptr = mock_validator.get();
  auto local_service = std::make_unique<ContextualSearchService>(
      nullptr, nullptr, nullptr, nullptr, version_info::Channel::UNKNOWN, "",
      std::move(mock_validator), base::DoNothing());

  auto local_handle = local_service->CreateSessionForTesting(
      std::move(mock_controller), nullptr);
  local_handle->CheckSearchContentSharingSettings(&prefs_);
  EXPECT_CALL(*mock_validator_ptr, AreUrlsEquivalent(_, _, _, _))
      .WillRepeatedly(testing::Return(true));

  base::HistogramTester histogram_tester;

  // Turn 1: Create and submit tab context token.
  base::UnguessableToken tab_token = local_handle->CreateContextToken();
  FileInfo tab_file_info;
  tab_file_info.file_token = tab_token;
  tab_file_info.tab_session_id = SessionID::FromSerializedValue(1);
  tab_file_info.tab_url = GURL("https://google.com");
  lens::LensOverlayRequestId req_id;
  req_id.set_uuid(12345);
  tab_file_info.request_id = req_id;

  EXPECT_CALL(*mock_controller_ptr, GetFileInfo(tab_token))
      .WillRepeatedly(testing::Return(&tab_file_info));

  auto request_info1 = std::make_unique<
      ContextualSearchContextController::CreateClientToAimRequestInfo>();
  EXPECT_CALL(*mock_controller_ptr, CreateClientToAimRequest(_))
      .WillOnce(testing::Return(lens::ClientToAimMessage()));
  local_handle->CreateClientToAimRequest(std::move(request_info1));

  // Simulate server response clearing `submitted_context_tokens_` while
  // keeping persisted tabs in `tab_context_.attached`.
  local_handle->ClearSubmittedContextTokens();

  // User explicitly deletes tab context. Reason should not be logged until the
  // next query is submitted with `removed_contexts`.
  EXPECT_TRUE(local_handle->DeleteFile(tab_token));
  histogram_tester.ExpectTotalCount("ContextualTasks.RemovedContext.Reason", 0);

  // Turn 2: Submit query.
  auto request_info2 = std::make_unique<
      ContextualSearchContextController::CreateClientToAimRequestInfo>();
  EXPECT_CALL(*mock_controller_ptr, CreateClientToAimRequest(_))
      .WillOnce(testing::Return(lens::ClientToAimMessage()));
  local_handle->CreateClientToAimRequest(std::move(request_info2));

  // `CountPerQuery` should record 1 removed context sent.
  histogram_tester.ExpectBucketCount(
      "ContextualTasks.RemovedContext.CountPerQuery", 1, 1);
  // `RemainingTabsCount` should record 0.
  histogram_tester.ExpectBucketCount(
      "ContextualTasks.RemovedContext.RemainingTabsCount", 0, 1);
  // Reason should record `kUserDeselected` during `CreateClientToAimRequest()`,
  // and NOT `kBrowserTabClosed` or `kBrowserTabNavigated`.
  histogram_tester.ExpectBucketCount(
      "ContextualTasks.RemovedContext.Reason",
      ContextualTasksRemovedContextReason::kUserDeselected, 1);
  histogram_tester.ExpectBucketCount(
      "ContextualTasks.RemovedContext.Reason",
      ContextualTasksRemovedContextReason::kBrowserTabClosed, 0);
  histogram_tester.ExpectBucketCount(
      "ContextualTasks.RemovedContext.Reason",
      ContextualTasksRemovedContextReason::kBrowserTabNavigated, 0);
}

TEST_F(
    ContextualSearchSessionHandleTest,
    CreateClientToAimRequest_NavigatedTabDeletedByWebUI_RecordsBrowserTabNavigated) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitWithFeaturesAndParameters(
      {{omnibox::kContextManagementInComposebox,
        {{"enable_tab_deselection", "true"}}},
       {lens::features::kLensDeleteContextOnPageNavigation, {}}},
      {});

  auto mock_controller =
      std::make_unique<MockContextualSearchContextController>();
  MockContextualSearchContextController* mock_controller_ptr =
      mock_controller.get();

  auto mock_validator = std::make_unique<MockTabValidator>();
  MockTabValidator* mock_validator_ptr = mock_validator.get();
  auto local_service = std::make_unique<ContextualSearchService>(
      nullptr, nullptr, nullptr, nullptr, version_info::Channel::UNKNOWN, "",
      std::move(mock_validator), base::DoNothing());

  auto local_handle = local_service->CreateSessionForTesting(
      std::move(mock_controller), nullptr);
  local_handle->CheckSearchContentSharingSettings(&prefs_);

  base::HistogramTester histogram_tester;

  // Turn 1: Create and submit tab context token.
  base::UnguessableToken tab_token = local_handle->CreateContextToken();
  FileInfo tab_file_info;
  tab_file_info.file_token = tab_token;
  tab_file_info.tab_session_id = SessionID::FromSerializedValue(1);
  tab_file_info.tab_url = GURL("https://google.com");
  lens::LensOverlayRequestId req_id;
  req_id.set_uuid(12345);
  tab_file_info.request_id = req_id;

  EXPECT_CALL(*mock_controller_ptr, GetFileInfo(tab_token))
      .WillRepeatedly(testing::Return(&tab_file_info));

  auto request_info1 = std::make_unique<
      ContextualSearchContextController::CreateClientToAimRequestInfo>();
  EXPECT_CALL(*mock_controller_ptr, CreateClientToAimRequest(_))
      .WillOnce(testing::Return(lens::ClientToAimMessage()));
  local_handle->CreateClientToAimRequest(std::move(request_info1));

  // Simulate server response clearing `submitted_context_tokens_` while
  // keeping persisted tabs in `tab_context_.attached`.
  local_handle->ClearSubmittedContextTokens();

  // Browser tab navigates away (still open, but no longer pointing to original
  // URL), and WebUI (`refreshTabSuggestions`) calls `DeleteFile(tab_token)`.
  EXPECT_CALL(*mock_validator_ptr,
              IsTabValidAndPointingToUrl(testing::Ref(tab_file_info)))
      .WillRepeatedly(testing::Return(false));
  EXPECT_CALL(*mock_validator_ptr, IsTabOpen(SessionID::FromSerializedValue(1)))
      .WillRepeatedly(testing::Return(true));
  EXPECT_CALL(*mock_controller_ptr, DeleteFile(tab_token)).Times(0);

  EXPECT_TRUE(local_handle->DeleteFile(tab_token));
  EXPECT_FALSE(local_handle->GetTabContextState().deselected.contains(
      SessionID::FromSerializedValue(1)));

  // Turn 2: Submit query.
  auto request_info2 = std::make_unique<
      ContextualSearchContextController::CreateClientToAimRequestInfo>();
  std::unique_ptr<
      ContextualSearchContextController::CreateClientToAimRequestInfo>
      captured_info;
  EXPECT_CALL(*mock_controller_ptr, CreateClientToAimRequest(_))
      .WillOnce([&captured_info](
                    std::unique_ptr<ContextualSearchContextController::
                                        CreateClientToAimRequestInfo> info) {
        captured_info = std::move(info);
        return lens::ClientToAimMessage();
      });
  local_handle->CreateClientToAimRequest(std::move(request_info2));

  ASSERT_TRUE(captured_info);
  ASSERT_EQ(captured_info->removed_contexts.size(), 1u);
  EXPECT_EQ(captured_info->removed_contexts[0].uuid(), 12345u);

  histogram_tester.ExpectBucketCount(
      "ContextualTasks.RemovedContext.CountPerQuery", 1, 1);
  histogram_tester.ExpectBucketCount(
      "ContextualTasks.RemovedContext.RemainingTabsCount", 0, 1);
  histogram_tester.ExpectBucketCount(
      "ContextualTasks.RemovedContext.Reason",
      ContextualTasksRemovedContextReason::kBrowserTabNavigated, 1);
  histogram_tester.ExpectBucketCount(
      "ContextualTasks.RemovedContext.Reason",
      ContextualTasksRemovedContextReason::kUserDeselected, 0);
  histogram_tester.ExpectBucketCount(
      "ContextualTasks.RemovedContext.Reason",
      ContextualTasksRemovedContextReason::kBrowserTabClosed, 0);
}

TEST_F(ContextualSearchSessionHandleTest,
       AddPendingDelayedTab_AttachesThenUpdatesOnUpload) {
  EXPECT_CALL(*mock_controller_ptr_, StartFileUploadFlow(_, _, _))
      .Times(testing::AnyNumber());

  const base::UnguessableToken pending_token =
      handle_->AddPendingDelayedTab(SessionID::FromSerializedValue(10),
                                    GURL("https://example.com/10"), "Tab 10");
  handle_->StartTabContextUploadFlow(handle_->CreateContextToken(),
                                     MakeTabInputData(20), std::nullopt);

  const auto& attached = handle_->GetTabContextState().attached;
  ASSERT_EQ(2u, attached.size());
  EXPECT_FALSE(pending_token.is_empty());
  EXPECT_EQ(pending_token, attached[0].context_token);
  EXPECT_EQ(SessionID::FromSerializedValue(10), attached[0].tab_id);
  EXPECT_EQ(GURL("https://example.com/10"), attached[0].url);
  EXPECT_EQ("Tab 10", attached[0].title);
  EXPECT_FALSE(attached[0].uploaded);
  EXPECT_TRUE(attached[0].pending_delayed_upload);
  EXPECT_FALSE(attached[1].pending_delayed_upload);
  // The pending tab's token is not referenced in the query.
  EXPECT_FALSE(std::ranges::contains(handle_->GetUploadedContextTokens(),
                                     pending_token));
  EXPECT_EQ(std::vector<SessionID>{SessionID::FromSerializedValue(10)},
            handle_->GetPendingDelayedTabIds());

  // Uploading the tab at submit time (e.g. by QueryContextualizer, which
  // creates its own token) updates the same entry in place.
  const base::UnguessableToken upload_token = handle_->CreateContextToken();
  handle_->StartTabContextUploadFlow(upload_token, MakeTabInputData(10),
                                     std::nullopt);
  ASSERT_EQ(2u, attached.size());
  EXPECT_EQ(SessionID::FromSerializedValue(10), attached[0].tab_id);
  EXPECT_EQ(upload_token, attached[0].context_token);
  EXPECT_TRUE(attached[0].uploaded);
  EXPECT_FALSE(attached[0].pending_delayed_upload);
  EXPECT_EQ(SessionID::FromSerializedValue(20), attached[1].tab_id);
  EXPECT_TRUE(handle_->GetPendingDelayedTabIds().empty());
}

TEST_F(ContextualSearchSessionHandleTest,
       DeleteFile_RemovesPendingDelayedTabByItsToken) {
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(_))
      .WillRepeatedly(testing::Return(nullptr));

  const base::UnguessableToken pending_token =
      handle_->AddPendingDelayedTab(SessionID::FromSerializedValue(10),
                                    GURL("https://example.com/10"), "Tab 10");
  handle_->DeleteFile(base::UnguessableToken::Create());
  EXPECT_EQ(1u, handle_->GetTabContextState().attached.size());

  handle_->DeleteFile(pending_token);
  EXPECT_TRUE(handle_->GetTabContextState().attached.empty());
  EXPECT_TRUE(handle_->GetPendingDelayedTabIds().empty());
}

TEST_F(ContextualSearchSessionHandleTest,
       AddPendingDelayedTab_ClearsDeselection) {
  const SessionID session_id = SessionID::FromSerializedValue(10);
  handle_->set_deselected_tabs_urls(
      {{session_id, {GURL("https://example.com/10"), "Tab 10"}}});

  handle_->AddPendingDelayedTab(session_id, GURL("https://example.com/10"),
                                "Tab 10");

  EXPECT_FALSE(handle_->GetTabContextState().deselected.contains(session_id));
}

TEST_F(ContextualSearchSessionHandleTest,
       DeleteTabContext_DelayedTabTokenDeletesTabAfterUpload) {
  EXPECT_CALL(*mock_controller_ptr_, StartFileUploadFlow(_, _, _))
      .Times(testing::AnyNumber());
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(_))
      .WillRepeatedly(testing::Return(nullptr));

  const base::UnguessableToken pending_token =
      handle_->AddPendingDelayedTab(SessionID::FromSerializedValue(10),
                                    GURL("https://example.com/10"), "Tab 10");
  // The upload replaces the token in the attached tab.
  const base::UnguessableToken upload_token = handle_->CreateContextToken();
  handle_->StartTabContextUploadFlow(upload_token, MakeTabInputData(10),
                                     std::nullopt);
  const auto& attached = handle_->GetTabContextState().attached;
  ASSERT_EQ(1u, attached.size());
  EXPECT_EQ(upload_token, attached[0].context_token);

  EXPECT_EQ(std::nullopt,
            handle_->DeleteTabContext(base::UnguessableToken::Create()));
  EXPECT_EQ(1u, attached.size());

  EXPECT_EQ(SessionID::FromSerializedValue(10),
            handle_->DeleteTabContext(pending_token));
  EXPECT_TRUE(attached.empty());
  EXPECT_FALSE(
      std::ranges::contains(handle_->GetUploadedContextTokens(), upload_token));
  // The delayed tab token no longer resolves to the tab.
  EXPECT_EQ(std::nullopt, handle_->DeleteTabContext(pending_token));
}

TEST_F(ContextualSearchSessionHandleTest,
       DeleteTabContext_SupersededTokenDeletesTabsCurrentToken) {
  // Without tab deselection, `DeleteTabContext()` deletes the current token.
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(omnibox::kContextManagementInComposebox);
  EXPECT_CALL(*mock_controller_ptr_, StartFileUploadFlow(_, _, _))
      .Times(testing::AnyNumber());

  const base::UnguessableToken old_token = handle_->CreateContextToken();
  handle_->StartTabContextUploadFlow(old_token, MakeTabInputData(10),
                                     std::nullopt);
  handle_->StartTabContextUploadFlow(handle_->CreateContextToken(),
                                     MakeTabInputData(30), std::nullopt);
  const base::UnguessableToken new_token = handle_->CreateContextToken();
  handle_->StartTabContextUploadFlow(new_token, MakeTabInputData(10),
                                     std::nullopt);
  const auto& attached = handle_->GetTabContextState().attached;
  ASSERT_EQ(2u, attached.size());
  EXPECT_EQ(new_token, attached[0].context_token);

  FileInfo old_info;
  old_info.file_token = old_token;
  old_info.tab_session_id = SessionID::FromSerializedValue(10);
  FileInfo new_info;
  new_info.file_token = new_token;
  new_info.tab_session_id = SessionID::FromSerializedValue(10);
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(old_token))
      .WillRepeatedly(testing::Return(&old_info));
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(new_token))
      .WillRepeatedly(testing::Return(&new_info));
  EXPECT_CALL(*mock_controller_ptr_, DeleteFile(_))
      .WillRepeatedly(testing::Return(true));

  // Deleting the superseded token also deletes the tab's current token.
  EXPECT_EQ(SessionID::FromSerializedValue(10),
            handle_->DeleteTabContext(old_token));
  ASSERT_EQ(1u, attached.size());
  EXPECT_EQ(SessionID::FromSerializedValue(30), attached[0].tab_id);
}

TEST_F(ContextualSearchSessionHandleTest,
       DeleteTabContext_SupersededSubmittedTokenWithDeselection) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      omnibox::kContextManagementInComposebox,
      {{"enable_tab_deselection", "true"}});
  EXPECT_CALL(*mock_controller_ptr_, StartFileUploadFlow(_, _, _))
      .Times(testing::AnyNumber());
  const SessionID session_id = SessionID::FromSerializedValue(10);
  lens::LensOverlayRequestId request_id;
  request_id.set_uuid(1);

  // Submit tab 10, then re-upload it (e.g. recontextualization) and submit.
  const base::UnguessableToken old_token = handle_->CreateContextToken();
  FileInfo old_info;
  old_info.file_token = old_token;
  old_info.tab_session_id = session_id;
  old_info.tab_url = GURL("https://example.com/old");
  old_info.request_id = request_id;
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(old_token))
      .WillRepeatedly(testing::Return(&old_info));
  handle_->StartTabContextUploadFlow(old_token, MakeTabInputData(10),
                                     std::nullopt);
  handle_->MarkQuerySubmitted({}, std::nullopt);

  const base::UnguessableToken new_token = handle_->CreateContextToken();
  FileInfo new_info = old_info;
  new_info.file_token = new_token;
  new_info.tab_url = GURL("https://example.com/new");
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(new_token))
      .WillRepeatedly(testing::Return(&new_info));
  handle_->StartTabContextUploadFlow(new_token, MakeTabInputData(10),
                                     std::nullopt);
  old_info.is_superceded = true;
  handle_->MarkQuerySubmitted({}, std::nullopt);
  const auto& state = handle_->GetTabContextState();
  ASSERT_EQ(1u, state.attached.size());
  EXPECT_EQ(new_token, state.attached[0].context_token);

  // Submitted tokens stay in the controller for previous turns.
  EXPECT_CALL(*mock_controller_ptr_, DeleteFile(_)).Times(0);
  EXPECT_EQ(session_id, handle_->DeleteTabContext(old_token));

  EXPECT_TRUE(handle_->GetSubmittedContextTokens().empty());
  // The tab is deselected at its current URL, so it is not recontextualized.
  ASSERT_TRUE(state.deselected.contains(session_id));
  EXPECT_EQ(GURL("https://example.com/new"),
            state.deselected.at(session_id).first);
  // The tab is detached; it is tracked as displaced to report its removal.
  EXPECT_TRUE(state.attached.empty());
  // The next turn reports it as removed.
  const std::vector<lens::LensOverlayRequestId> removed =
      handle_->TakeRemovedContexts();
  ASSERT_EQ(1u, removed.size());
  EXPECT_EQ(1u, removed[0].uuid());
}

TEST_F(ContextualSearchSessionHandleTest,
       DeleteTabContext_DelayedTabTokenAfterSubmitWithDeselection) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      omnibox::kContextManagementInComposebox,
      {{"enable_tab_deselection", "true"}});
  EXPECT_CALL(*mock_controller_ptr_, StartFileUploadFlow(_, _, _))
      .Times(testing::AnyNumber());
  const SessionID session_id = SessionID::FromSerializedValue(10);

  // Attach a delayed tab, upload it at submit, and submit.
  const base::UnguessableToken pending_token = handle_->AddPendingDelayedTab(
      session_id, GURL("https://example.com/10"), "Tab 10");
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(pending_token))
      .WillRepeatedly(testing::Return(nullptr));
  const base::UnguessableToken upload_token = handle_->CreateContextToken();
  FileInfo upload_info;
  upload_info.file_token = upload_token;
  upload_info.tab_session_id = session_id;
  upload_info.tab_url = GURL("https://example.com/10");
  lens::LensOverlayRequestId request_id;
  request_id.set_uuid(2);
  upload_info.request_id = request_id;
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(upload_token))
      .WillRepeatedly(testing::Return(&upload_info));
  handle_->StartTabContextUploadFlow(upload_token, MakeTabInputData(10),
                                     std::nullopt);
  handle_->MarkQuerySubmitted({}, std::nullopt);
  const auto& state = handle_->GetTabContextState();
  ASSERT_EQ(1u, state.attached.size());
  EXPECT_TRUE(state.attached[0].submitted);

  // Deleting the chip by its delayed tab token deselects the submitted tab.
  EXPECT_CALL(*mock_controller_ptr_, DeleteFile(_)).Times(0);
  EXPECT_EQ(session_id, handle_->DeleteTabContext(pending_token));
  EXPECT_TRUE(handle_->GetSubmittedContextTokens().empty());
  ASSERT_TRUE(state.deselected.contains(session_id));
  const std::vector<lens::LensOverlayRequestId> removed =
      handle_->TakeRemovedContexts();
  ASSERT_EQ(1u, removed.size());
  EXPECT_EQ(2u, removed[0].uuid());
}

TEST_F(ContextualSearchSessionHandleTest,
       ClearFiles_DropsPendingDelayedTabsOnCancelOnly) {
  handle_->AddPendingDelayedTab(SessionID::FromSerializedValue(10),
                                GURL("https://example.com/10"), "Tab 10");
  handle_->ClearFiles(/*query_submitted=*/true);
  EXPECT_EQ(1u, handle_->GetTabContextState().attached.size());

  handle_->ClearFiles(/*query_submitted=*/false);
  EXPECT_TRUE(handle_->GetTabContextState().attached.empty());
}

TEST_F(ContextualSearchSessionHandleTest,
       DeleteTabContext_RemovesSubmittedAndRestoredTabWithoutDeselection) {
  EXPECT_CALL(*mock_controller_ptr_, StartFileUploadFlow(_, _, _))
      .Times(testing::AnyNumber());
  const SessionID session_id = SessionID::FromSerializedValue(10);
  const base::UnguessableToken token = handle_->CreateContextToken();
  FileInfo info;
  info.file_token = token;
  info.tab_session_id = session_id;
  info.tab_url = GURL("https://example.com/10");
  lens::LensOverlayRequestId request_id;
  request_id.set_uuid(123);
  info.request_id = request_id;
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(token))
      .WillRepeatedly(testing::Return(&info));

  handle_->StartTabContextUploadFlow(token, MakeTabInputData(10), std::nullopt);
  handle_->MarkQuerySubmitted({}, std::nullopt);

  TabInfo restored_tab;
  restored_tab.tab_id = session_id;
  restored_tab.url = GURL("https://example.com/10");
  restored_tab.title = "Tab 10";
  handle_->SetRestoredTabs({restored_tab});

  EXPECT_EQ(token, handle_->GetTokenForTab(session_id));
  EXPECT_EQ(session_id, handle_->DeleteTabContext(token));

  EXPECT_TRUE(handle_->GetSubmittedContextTokens().empty());
  EXPECT_TRUE(handle_->GetTabContextState().attached.empty());
  EXPECT_TRUE(handle_->GetTabContextState().restored.empty());
  EXPECT_TRUE(handle_->GetTokenForTab(session_id).is_empty());
}

TEST_F(ContextualSearchSessionHandleTest,
       GetNonDeselectedTabSessionIds_CombinesAttachedAndRestoredAndFilters) {
  const SessionID attached_id = SessionID::FromSerializedValue(11);
  const SessionID restored_id = SessionID::FromSerializedValue(22);

  base::UnguessableToken token = handle_->CreateContextToken();
  handle_->AttachTabPendingUpload(token, attached_id,
                                  GURL("https://example.com/11"), "Tab 11");
  handle_->SetRestoredTabs(
      {MakeRestoredTab("https://example.com/22", "Tab 22", restored_id)});

  EXPECT_THAT(handle_->GetNonDeselectedTabSessionIds(),
              testing::UnorderedElementsAre(attached_id, restored_id));

  handle_->AddDeselectedTab(attached_id, GURL("https://example.com/11"),
                            "Tab 11");
  EXPECT_THAT(handle_->GetNonDeselectedTabSessionIds(),
              testing::ElementsAre(restored_id));

  handle_->RemoveDeselectedTab(attached_id);
  EXPECT_THAT(handle_->GetNonDeselectedTabSessionIds(),
              testing::UnorderedElementsAre(attached_id, restored_id));
}

TEST_F(
    ContextualSearchSessionHandleTest,
    DeleteTabContext_BySessionId_DisplacesRestoredTabWhenDeselectionEnabled) {
  auto mock_controller =
      std::make_unique<MockContextualSearchContextController>();
  MockContextualSearchContextController* mock_controller_ptr =
      mock_controller.get();
  auto local_handle =
      service_->CreateSessionForTesting(std::move(mock_controller), nullptr);
  local_handle->CheckSearchContentSharingSettings(&prefs_);

  const SessionID session_id = SessionID::FromSerializedValue(33);
  const base::UnguessableToken submitted_token =
      base::UnguessableToken::Create();
  local_handle->SetSubmittedContextTokens({submitted_token});

  // Cancelling a non-attached token via `RemoveUploadedContextToken()` must not
  // query `GetFileInfo()` for submitted tokens (e.g. during handler teardown).
  EXPECT_CALL(*mock_controller_ptr, GetFileInfo(_)).Times(0);
  EXPECT_FALSE(local_handle->RemoveUploadedContextToken(submitted_token));
  testing::Mock::VerifyAndClearExpectations(mock_controller_ptr);

  FileInfo submitted_info;
  submitted_info.file_token = submitted_token;
  submitted_info.tab_session_id = session_id;
  submitted_info.tab_url = GURL("https://example.com/33");
  lens::LensOverlayRequestId req_id;
  req_id.set_uuid(3333);
  submitted_info.request_id = req_id;
  EXPECT_CALL(*mock_controller_ptr, GetFileInfo(submitted_token))
      .WillRepeatedly(testing::Return(&submitted_info));

  const base::UnguessableToken second_submitted_token =
      base::UnguessableToken::Create();
  FileInfo second_submitted_info;
  second_submitted_info.file_token = second_submitted_token;
  second_submitted_info.tab_session_id = session_id;
  second_submitted_info.tab_url = GURL("https://example.com/33");
  lens::LensOverlayRequestId second_req_id;
  second_req_id.set_uuid(4444);
  second_submitted_info.request_id = second_req_id;
  EXPECT_CALL(*mock_controller_ptr, GetFileInfo(second_submitted_token))
      .WillRepeatedly(testing::Return(&second_submitted_info));
  EXPECT_CALL(*mock_controller_ptr, DeleteFile(_)).Times(0);

  // With all deselection/rearchitecture flags disabled, `DeleteTabContext`
  // removes the restored entry locally without recording server deselection.
  {
    base::test::ScopedFeatureList disabled_flags;
    disabled_flags.InitWithFeatures(
        {}, {omnibox::kContextManagementInComposebox,
             contextual_tasks::kContextualTasksRearchitecture,
             contextual_tasks::kContextualTasksSidePanelRearchitecture});
    local_handle->SetRestoredTabs(
        {MakeRestoredTab("https://example.com/33", "Tab 33", session_id)});
    std::optional<std::vector<base::UnguessableToken>> removed_tokens =
        local_handle->DeleteTabContext(
            session_id, GURL("https://example.com/33"), "Tab 33");
    ASSERT_TRUE(removed_tokens.has_value());
    EXPECT_TRUE(local_handle->GetTabContextState().restored.empty());
    EXPECT_FALSE(local_handle->IsTabDeselected(
        session_id, GURL("https://example.com/33"), "Tab 33"));
    EXPECT_TRUE(local_handle->TakeRemovedContexts().empty());
  }

  // With Contextual Tasks Rearchitecture enabled (even without
  // `kContextManagementInComposebox`), `DeleteTabContext` marks the tab
  // deselected, clears all `submitted_context_tokens_` without double-deleting
  // sibling tokens from the controller, and reports `3333u` in
  // `TakeRemovedContexts()`.
  {
    base::test::ScopedFeatureList enabled_flags;
    enabled_flags.InitWithFeatures(
        {contextual_tasks::kContextualTasksRearchitecture},
        {omnibox::kContextManagementInComposebox});
    local_handle->SetSubmittedContextTokens(
        {submitted_token, second_submitted_token});
    local_handle->SetRestoredTabs(
        {MakeRestoredTab("https://example.com/33", "Tab 33", session_id)});
    std::optional<std::vector<base::UnguessableToken>> removed_tokens =
        local_handle->DeleteTabContext(
            session_id, GURL("https://example.com/33"), "Tab 33");
    ASSERT_TRUE(removed_tokens.has_value());
    EXPECT_THAT(*removed_tokens,
                testing::ElementsAre(submitted_token, second_submitted_token));
    EXPECT_TRUE(local_handle->GetTabContextState().restored.empty());
    EXPECT_TRUE(local_handle->GetSubmittedContextTokens().empty());
    EXPECT_TRUE(local_handle->IsTabDeselected(
        session_id, GURL("https://example.com/33"), "Tab 33"));

    const std::vector<lens::LensOverlayRequestId> removed =
        local_handle->TakeRemovedContexts();
    ASSERT_EQ(removed.size(), 1u);
    EXPECT_EQ(removed[0].uuid(), 3333u);
  }
}

TEST_F(
    ContextualSearchSessionHandleTest,
    OnTabClosedOrNavigated_NavigationRemovesSubmittedAndRestoredTabsAndRetainsForRemovedContexts) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitAndEnableFeature(
      lens::features::kLensDeleteContextOnPageNavigation);
  EXPECT_CALL(*mock_controller_ptr_, StartFileUploadFlow(_, _, _))
      .Times(testing::AnyNumber());

  const SessionID session_id = SessionID::FromSerializedValue(10);
  const base::UnguessableToken tab_token = handle_->CreateContextToken();
  auto input_data = MakeTabInputData(10);
  input_data->page_url = GURL("https://example.com/10");
  handle_->StartTabContextUploadFlow(tab_token, std::move(input_data),
                                     std::nullopt);

  FileInfo tab_info;
  tab_info.file_token = tab_token;
  tab_info.tab_session_id = session_id;
  tab_info.tab_url = GURL("https://example.com/10");
  lens::LensOverlayRequestId req_id;
  req_id.set_uuid(98765);
  tab_info.request_id = req_id;
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(tab_token))
      .WillRepeatedly(testing::Return(&tab_info));

  handle_->MarkQuerySubmitted({}, std::nullopt);
  handle_->ClearSubmittedContextTokens();

  TabInfo restored_tab;
  restored_tab.tab_id = session_id;
  restored_tab.url = GURL("https://example.com/10");
  restored_tab.title = "Tab 10";
  restored_tab.submitted = true;
  handle_->SetRestoredTabs({restored_tab});

  int subscriber_notifications = 0;
  base::CallbackListSubscription sub =
      handle_->SubscribeTabContext(base::BindLambdaForTesting(
          [&](const TabContextState&) { ++subscriber_notifications; }));

  // Same-URL navigation (or ref-only change) keeps the tab context intact.
  EXPECT_TRUE(
      handle_
          ->OnTabClosedOrNavigated(
              session_id, GURL("https://example.com/10#section"), "Tab 10")
          .empty());
  EXPECT_EQ(0, subscriber_notifications);
  EXPECT_EQ(1u, handle_->GetTabContextState().attached.size());
  EXPECT_EQ(1u, handle_->GetTabContextState().restored.size());

  // Cross-URL navigation removes the tab from `attached` and `restored`
  // immediately, notifies subscribers, and retains its request ID for
  // `TakeRemovedContexts()`.
  EXPECT_CALL(*mock_controller_ptr_, DeleteFile(tab_token)).Times(0);
  std::vector<base::UnguessableToken> removed_tokens =
      handle_->OnTabClosedOrNavigated(session_id,
                                      GURL("https://other.com/page"), "Other");
  EXPECT_THAT(removed_tokens, testing::ElementsAre(tab_token));
  EXPECT_EQ(1, subscriber_notifications);
  EXPECT_TRUE(handle_->GetTabContextState().attached.empty());
  EXPECT_TRUE(handle_->GetTabContextState().restored.empty());

  std::vector<lens::LensOverlayRequestId> removed_contexts =
      handle_->TakeRemovedContexts();
  ASSERT_EQ(1u, removed_contexts.size());
  EXPECT_EQ(98765u, removed_contexts[0].uuid());
  EXPECT_TRUE(tab_info.is_superceded);
}

TEST_F(ContextualSearchSessionHandleTest,
       IsTabDisplaced_PendingDelayedReattachAtNewUrl) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitAndEnableFeature(
      lens::features::kLensDeleteContextOnPageNavigation);
  EXPECT_CALL(*mock_controller_ptr_, StartFileUploadFlow(_, _, _))
      .Times(testing::AnyNumber());

  const SessionID session_id = SessionID::FromSerializedValue(14);
  const GURL old_url("https://example.com/14");
  const GURL new_url("https://other.com/14");
  const base::UnguessableToken tab_token = handle_->CreateContextToken();
  auto input_data = MakeTabInputData(14);
  input_data->page_url = old_url;
  handle_->StartTabContextUploadFlow(tab_token, std::move(input_data),
                                     std::nullopt);
  FileInfo tab_info;
  tab_info.file_token = tab_token;
  tab_info.tab_session_id = session_id;
  tab_info.tab_url = old_url;
  lens::LensOverlayRequestId req_id;
  req_id.set_uuid(14001);
  tab_info.request_id = req_id;
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(tab_token))
      .WillRepeatedly(testing::Return(&tab_info));
  handle_->MarkQuerySubmitted({}, std::nullopt);
  handle_->ClearSubmittedContextTokens();

  // Navigating displaces the submitted URL, and the tab is re-attached at its
  // new URL as a pending delayed tab, which has no `FileInfo` until it uploads.
  handle_->OnTabClosedOrNavigated(session_id, new_url, "New");
  const base::UnguessableToken pending_token =
      handle_->AddPendingDelayedTab(session_id, new_url, "New");
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(pending_token))
      .WillRepeatedly(testing::Return(nullptr));

  EXPECT_TRUE(handle_->IsTabDisplaced(session_id, old_url, ""));
  EXPECT_FALSE(handle_->IsTabDisplaced(session_id, new_url, "New"));
}

TEST_F(ContextualSearchSessionHandleTest,
       IsTabDisplaced_OnlyMatchesTheDisplacedUrl) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitAndEnableFeature(
      lens::features::kLensDeleteContextOnPageNavigation);
  EXPECT_CALL(*mock_controller_ptr_, StartFileUploadFlow(_, _, _))
      .Times(testing::AnyNumber());

  const SessionID session_id = SessionID::FromSerializedValue(16);
  const GURL displaced_url("https://example.com/16");
  const base::UnguessableToken tab_token = handle_->CreateContextToken();
  auto input_data = MakeTabInputData(16);
  input_data->page_url = displaced_url;
  handle_->StartTabContextUploadFlow(tab_token, std::move(input_data),
                                     std::nullopt);
  FileInfo tab_info;
  tab_info.file_token = tab_token;
  tab_info.tab_session_id = session_id;
  tab_info.tab_url = displaced_url;
  lens::LensOverlayRequestId req_id;
  req_id.set_uuid(16001);
  tab_info.request_id = req_id;
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(tab_token))
      .WillRepeatedly(testing::Return(&tab_info));
  handle_->MarkQuerySubmitted({}, std::nullopt);
  handle_->ClearSubmittedContextTokens();
  handle_->OnTabClosedOrNavigated(session_id, GURL("https://other.com/16"),
                                  "Other");

  EXPECT_TRUE(handle_->IsTabDisplaced(session_id, displaced_url, ""));
  // A URL this tab submitted in an earlier turn was not displaced.
  EXPECT_FALSE(handle_->IsTabDisplaced(
      session_id, GURL("https://example.com/earlier-turn"), ""));
}

TEST_F(ContextualSearchSessionHandleTest,
       IsContextDisplaced_ReattachedAtSameUrl) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitAndEnableFeature(
      lens::features::kLensDeleteContextOnPageNavigation);
  EXPECT_CALL(*mock_controller_ptr_, StartFileUploadFlow(_, _, _))
      .Times(testing::AnyNumber());

  const SessionID session_id = SessionID::FromSerializedValue(18);
  const GURL submitted_url("https://example.com/18");
  const base::UnguessableToken tab_token = handle_->CreateContextToken();
  auto input_data = MakeTabInputData(18);
  input_data->page_url = submitted_url;
  handle_->StartTabContextUploadFlow(tab_token, std::move(input_data),
                                     std::nullopt);
  FileInfo tab_info;
  tab_info.file_token = tab_token;
  tab_info.tab_session_id = session_id;
  tab_info.tab_url = submitted_url;
  lens::LensOverlayRequestId req_id;
  req_id.set_uuid(18001);
  req_id.set_context_id(77);
  tab_info.request_id = req_id;
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(tab_token))
      .WillRepeatedly(testing::Return(&tab_info));
  handle_->MarkQuerySubmitted({}, std::nullopt);
  handle_->ClearSubmittedContextTokens();

  // Navigating away displaces the submitted context.
  handle_->OnTabClosedOrNavigated(session_id, GURL("https://other.com/18"),
                                  "Other");
  EXPECT_TRUE(handle_->IsContextDisplaced(77));

  // Navigating back and re-attaching the same page means the tab owns the
  // context again.
  const base::UnguessableToken pending_token =
      handle_->AddPendingDelayedTab(session_id, submitted_url, "");
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(pending_token))
      .WillRepeatedly(testing::Return(nullptr));
  EXPECT_FALSE(handle_->IsContextDisplaced(77));
}

TEST_F(
    ContextualSearchSessionHandleTest,
    OnTabClosedOrNavigated_NavigatedAndReattachedWithoutValidator_KeepsNewToken) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitAndEnableFeature(
      lens::features::kLensDeleteContextOnPageNavigation);
  EXPECT_CALL(*mock_controller_ptr_, StartFileUploadFlow(_, _, _))
      .Times(testing::AnyNumber());

  const SessionID session_id = SessionID::FromSerializedValue(12);
  const base::UnguessableToken tab_token1 = handle_->CreateContextToken();
  auto input_data1 = MakeTabInputData(12);
  input_data1->page_url = GURL("https://example.com/12");
  handle_->StartTabContextUploadFlow(tab_token1, std::move(input_data1),
                                     std::nullopt);

  FileInfo tab_info1;
  tab_info1.file_token = tab_token1;
  tab_info1.tab_session_id = session_id;
  tab_info1.tab_url = GURL("https://example.com/12");
  lens::LensOverlayRequestId req_id1;
  req_id1.set_uuid(12001);
  tab_info1.request_id = req_id1;
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(tab_token1))
      .WillRepeatedly(testing::Return(&tab_info1));

  handle_->MarkQuerySubmitted({}, std::nullopt);
  handle_->ClearSubmittedContextTokens();

  // Navigate to a new URL, then re-attach the tab at the new URL before
  // submitting the next turn (with no `TabValidator` wired up on `handle_`).
  EXPECT_THAT(handle_->OnTabClosedOrNavigated(
                  session_id, GURL("https://other.com/new"), "New"),
              testing::ElementsAre(tab_token1));

  const base::UnguessableToken tab_token2 = handle_->CreateContextToken();
  auto input_data2 = MakeTabInputData(12);
  input_data2->page_url = GURL("https://other.com/new");
  handle_->StartTabContextUploadFlow(tab_token2, std::move(input_data2),
                                     std::nullopt);

  FileInfo tab_info2;
  tab_info2.file_token = tab_token2;
  tab_info2.tab_session_id = session_id;
  tab_info2.tab_url = GURL("https://other.com/new");
  lens::LensOverlayRequestId req_id2;
  req_id2.set_uuid(12002);
  tab_info2.request_id = req_id2;
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(tab_token2))
      .WillRepeatedly(testing::Return(&tab_info2));

  // `TakeRemovedContexts()` must report `req_id1`, mark `tab_info1` superseded,
  // and preserve `tab_token2` in `uploaded_context_tokens_` for submission.
  std::vector<lens::LensOverlayRequestId> removed_contexts =
      handle_->TakeRemovedContexts();
  ASSERT_EQ(1u, removed_contexts.size());
  EXPECT_EQ(12001u, removed_contexts[0].uuid());
  EXPECT_TRUE(tab_info1.is_superceded);
  EXPECT_FALSE(tab_info2.is_superceded);
  EXPECT_THAT(handle_->GetUploadedContextTokens(),
              testing::ElementsAre(tab_token2));

  std::vector<base::UnguessableToken> submitted =
      handle_->MarkQuerySubmitted({}, std::nullopt);
  EXPECT_THAT(submitted, testing::ElementsAre(tab_token2));
}

TEST_F(
    ContextualSearchSessionHandleTest,
    OnTabClosedOrNavigated_TabCloseRemovesSubmittedAndRestoredTabsAndRetainsForRemovedContexts) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitAndEnableFeature(
      lens::features::kLensDeleteContextOnPageNavigation);
  EXPECT_CALL(*mock_controller_ptr_, StartFileUploadFlow(_, _, _))
      .Times(testing::AnyNumber());

  const SessionID session_id = SessionID::FromSerializedValue(15);
  const base::UnguessableToken tab_token = handle_->CreateContextToken();
  auto input_data = MakeTabInputData(15);
  input_data->page_url = GURL("https://example.com/15");
  handle_->StartTabContextUploadFlow(tab_token, std::move(input_data),
                                     std::nullopt);

  FileInfo tab_info;
  tab_info.file_token = tab_token;
  tab_info.tab_session_id = session_id;
  tab_info.tab_url = GURL("https://example.com/15");
  lens::LensOverlayRequestId req_id;
  req_id.set_uuid(54321);
  tab_info.request_id = req_id;
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(tab_token))
      .WillRepeatedly(testing::Return(&tab_info));

  handle_->MarkQuerySubmitted({}, std::nullopt);
  handle_->ClearSubmittedContextTokens();

  TabInfo restored_tab;
  restored_tab.tab_id = session_id;
  restored_tab.url = GURL("https://example.com/15");
  restored_tab.title = "Tab 15";
  restored_tab.submitted = true;
  handle_->SetRestoredTabs({restored_tab});

  int subscriber_notifications = 0;
  base::CallbackListSubscription sub =
      handle_->SubscribeTabContext(base::BindLambdaForTesting(
          [&](const TabContextState&) { ++subscriber_notifications; }));

  // Tab closure (`current_url` is `std::nullopt`) removes the tab from
  // `attached` and `restored` immediately, notifies subscribers, and retains
  // its request ID for `TakeRemovedContexts()`.
  EXPECT_CALL(*mock_controller_ptr_, DeleteFile(tab_token)).Times(0);
  std::vector<base::UnguessableToken> removed_tokens =
      handle_->OnTabClosedOrNavigated(session_id, std::nullopt, std::nullopt);
  EXPECT_THAT(removed_tokens, testing::ElementsAre(tab_token));
  EXPECT_EQ(1, subscriber_notifications);
  EXPECT_TRUE(handle_->GetTabContextState().attached.empty());
  EXPECT_TRUE(handle_->GetTabContextState().restored.empty());

  std::vector<lens::LensOverlayRequestId> removed_contexts =
      handle_->TakeRemovedContexts();
  ASSERT_EQ(1u, removed_contexts.size());
  EXPECT_EQ(54321u, removed_contexts[0].uuid());
  EXPECT_TRUE(tab_info.is_superceded);
}

TEST_F(ContextualSearchSessionHandleTest,
       OnTabClosedOrNavigated_TabCloseRemovesUnsubmittedStagedTab) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitAndEnableFeature(
      lens::features::kLensDeleteContextOnPageNavigation);
  EXPECT_CALL(*mock_controller_ptr_, StartFileUploadFlow(_, _, _))
      .Times(testing::AnyNumber());

  const SessionID session_id = SessionID::FromSerializedValue(20);
  const base::UnguessableToken tab_token = handle_->CreateContextToken();
  auto input_data = MakeTabInputData(20);
  input_data->page_url = GURL("https://example.com/20");
  handle_->StartTabContextUploadFlow(tab_token, std::move(input_data),
                                     std::nullopt);

  FileInfo tab_info;
  tab_info.file_token = tab_token;
  tab_info.tab_session_id = session_id;
  tab_info.tab_url = GURL("https://example.com/20");
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(tab_token))
      .WillRepeatedly(testing::Return(&tab_info));
  EXPECT_CALL(*mock_controller_ptr_, DeleteFile(tab_token))
      .WillOnce(testing::Return(true));

  std::vector<base::UnguessableToken> removed_tokens =
      handle_->OnTabClosedOrNavigated(session_id, std::nullopt, std::nullopt);
  EXPECT_THAT(removed_tokens, testing::ElementsAre(tab_token));
  EXPECT_TRUE(handle_->GetTabContextState().attached.empty());
  EXPECT_TRUE(handle_->GetUploadedContextTokens().empty());
}

TEST_F(
    ContextualSearchSessionHandleTest,
    OnTabClosedOrNavigated_NavigatedAwayThenBackAndReattached_MarksOldFileInfoSuperceded) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitAndEnableFeature(
      lens::features::kLensDeleteContextOnPageNavigation);
  EXPECT_CALL(*mock_controller_ptr_, StartFileUploadFlow(_, _, _))
      .Times(testing::AnyNumber());

  const SessionID session_id = SessionID::FromSerializedValue(21);
  const base::UnguessableToken tab_token1 = handle_->CreateContextToken();
  auto input_data1 = MakeTabInputData(21);
  input_data1->page_url = GURL("https://example.com/21");
  handle_->StartTabContextUploadFlow(tab_token1, std::move(input_data1),
                                     std::nullopt);

  FileInfo tab_info1;
  tab_info1.file_token = tab_token1;
  tab_info1.tab_session_id = session_id;
  tab_info1.tab_url = GURL("https://example.com/21");
  lens::LensOverlayRequestId req_id1;
  req_id1.set_uuid(21001);
  tab_info1.request_id = req_id1;
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(tab_token1))
      .WillRepeatedly(testing::Return(&tab_info1));

  handle_->MarkQuerySubmitted({}, std::nullopt);
  handle_->ClearSubmittedContextTokens();

  // Navigate to a different URL (`tab_token1` becomes pending removal in
  // `submitted_tabs_`), then navigate back to the original URL and re-attach
  // with `tab_token2`.
  EXPECT_THAT(handle_->OnTabClosedOrNavigated(
                  session_id, GURL("https://other.com/away"), "Away"),
              testing::ElementsAre(tab_token1));

  const base::UnguessableToken tab_token2 = handle_->CreateContextToken();
  auto input_data2 = MakeTabInputData(21);
  input_data2->page_url = GURL("https://example.com/21");
  handle_->StartTabContextUploadFlow(tab_token2, std::move(input_data2),
                                     std::nullopt);

  FileInfo tab_info2;
  tab_info2.file_token = tab_token2;
  tab_info2.tab_session_id = session_id;
  tab_info2.tab_url = GURL("https://example.com/21");
  lens::LensOverlayRequestId req_id2;
  req_id2.set_uuid(21002);
  tab_info2.request_id = req_id2;
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(tab_token2))
      .WillRepeatedly(testing::Return(&tab_info2));

  // `TakeRemovedContexts()` should not remove the context from the server
  // (since the tab is back on an equivalent URL), but must still mark
  // `tab_info1` as superseded.
  EXPECT_TRUE(handle_->TakeRemovedContexts().empty());
  EXPECT_TRUE(tab_info1.is_superceded);
  EXPECT_FALSE(tab_info2.is_superceded);
}

TEST_F(
    ContextualSearchSessionHandleTest,
    OnTabClosedOrNavigated_DelayedTabTokenRetainedOnEquivalentUrlAndReturnedOnRemoval) {
  EXPECT_CALL(*mock_controller_ptr_, StartFileUploadFlow(_, _, _))
      .Times(testing::AnyNumber());

  const SessionID session_id = SessionID::FromSerializedValue(22);
  const base::UnguessableToken delayed_token = handle_->AddPendingDelayedTab(
      session_id, GURL("https://example.com/22"), "Tab 22");
  const base::UnguessableToken upload_token = handle_->CreateContextToken();
  auto input_data = MakeTabInputData(22);
  input_data->page_url = GURL("https://example.com/22");
  handle_->StartTabContextUploadFlow(upload_token, std::move(input_data),
                                     std::nullopt);

  FileInfo tab_info;
  tab_info.file_token = upload_token;
  tab_info.tab_session_id = session_id;
  tab_info.tab_url = GURL("https://example.com/22");
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(upload_token))
      .WillRepeatedly(testing::Return(&tab_info));
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(delayed_token))
      .WillRepeatedly(testing::Return(nullptr));

  // Equivalent-URL navigation (#ref) keeps the tab attached and retains the
  // delayed token mapping.
  EXPECT_TRUE(
      handle_
          ->OnTabClosedOrNavigated(
              session_id, GURL("https://example.com/22#section"), "Tab 22")
          .empty());

  // Cross-URL navigation removes both `upload_token` and `delayed_token`.
  EXPECT_CALL(*mock_controller_ptr_, DeleteFile(upload_token))
      .WillOnce(testing::Return(true));
  std::vector<base::UnguessableToken> removed_tokens =
      handle_->OnTabClosedOrNavigated(session_id,
                                      GURL("https://other.com/page"), "Other");
  EXPECT_THAT(removed_tokens,
              testing::ElementsAre(upload_token, delayed_token));
  EXPECT_FALSE(handle_->DeleteTabContext(delayed_token).has_value());
}

TEST_F(ContextualSearchSessionHandleTest, HasPdfContext) {
  auto mock_controller =
      std::make_unique<MockContextualSearchContextController>();
  MockContextualSearchContextController* mock_controller_ptr =
      mock_controller.get();
  auto local_handle =
      service_->CreateSessionForTesting(std::move(mock_controller), nullptr);
  local_handle->CheckSearchContentSharingSettings(&prefs_);

  EXPECT_FALSE(local_handle->HasPdfContext());

  // 1. Implicit initial Lens overlay PDF uploads are excluded from
  // `HasPdfContext()`.
  const base::UnguessableToken implicit_pdf_token =
      local_handle->CreateContextToken();
  FileInfo implicit_pdf_info;
  implicit_pdf_info.file_token = implicit_pdf_token;
  implicit_pdf_info.mime_type = lens::MimeType::kPdf;
  implicit_pdf_info.is_implicit_upload = true;
  implicit_pdf_info.input_data = std::make_unique<lens::ContextualInputData>();
  implicit_pdf_info.input_data->is_implicit_upload = true;
  implicit_pdf_info.input_data->upload_type =
      lens::LensOverlayContextualInputUploadType::
          CONTEXTUAL_INPUT_UPLOAD_TYPE_CONTEXTUAL_SEARCHBOX_INITIAL_QUERY;

  EXPECT_CALL(*mock_controller_ptr, GetFileInfo(implicit_pdf_token))
      .WillRepeatedly(testing::Return(&implicit_pdf_info));

  EXPECT_FALSE(local_handle->HasPdfContext());

  // 2. Non-PDF context does not satisfy `HasPdfContext()`.
  const base::UnguessableToken explicit_tab_token =
      local_handle->CreateContextToken();
  FileInfo explicit_tab_info;
  explicit_tab_info.file_token = explicit_tab_token;
  explicit_tab_info.tab_url = GURL("https://example.com");
  explicit_tab_info.mime_type = lens::MimeType::kAnnotatedPageContent;
  EXPECT_CALL(*mock_controller_ptr, GetFileInfo(explicit_tab_token))
      .WillRepeatedly(testing::Return(&explicit_tab_info));

  EXPECT_FALSE(local_handle->HasPdfContext());

  // 3. Explicit raw-file PDF upload (`mime_type == kUnknown` with
  // `mime_type_string == "application/pdf"`, used when
  // `kLensSendRawFileMediaTypes` is enabled) satisfies `HasPdfContext()`.
  const base::UnguessableToken raw_pdf_token =
      local_handle->CreateContextToken();
  FileInfo raw_pdf_info;
  raw_pdf_info.file_token = raw_pdf_token;
  raw_pdf_info.mime_type = lens::MimeType::kUnknown;
  raw_pdf_info.mime_type_string = "application/pdf";
  EXPECT_CALL(*mock_controller_ptr, GetFileInfo(raw_pdf_token))
      .WillRepeatedly(testing::Return(&raw_pdf_info));

  EXPECT_TRUE(local_handle->HasPdfContext());
  EXPECT_TRUE(local_handle->RemoveUploadedContextToken(raw_pdf_token));
  EXPECT_FALSE(local_handle->HasPdfContext());

  // 4. Explicit PDF context satisfies `HasPdfContext()` even after
  // `ClearSubmittedContextTokens()` is called when AIM updates the context
  // library.
  const base::UnguessableToken explicit_pdf_token =
      base::UnguessableToken::Create();
  FileInfo explicit_pdf_info;
  explicit_pdf_info.file_token = explicit_pdf_token;
  explicit_pdf_info.mime_type = lens::MimeType::kPdf;
  EXPECT_CALL(*mock_controller_ptr, GetFileInfo(explicit_pdf_token))
      .WillRepeatedly(testing::Return(&explicit_pdf_info));
  local_handle->SetSubmittedContextTokens({explicit_pdf_token});

  EXPECT_TRUE(local_handle->HasPdfContext());
  local_handle->ClearSubmittedContextTokens();
  EXPECT_TRUE(local_handle->HasPdfContext());
}

TEST_F(ContextualSearchSessionHandleTest,
       GetContextFileInfos_PreservesViewportRequestId) {
  auto mock_controller =
      std::make_unique<MockContextualSearchContextController>();
  MockContextualSearchContextController* mock_controller_ptr =
      mock_controller.get();

  auto local_handle =
      service_->CreateSessionForTesting(std::move(mock_controller), nullptr);
  local_handle->CheckSearchContentSharingSettings(&prefs_);

  const base::UnguessableToken token = local_handle->CreateContextToken();
  FileInfo info;
  info.file_token = token;
  lens::LensOverlayRequestId page_req_id;
  page_req_id.set_uuid(111);
  page_req_id.set_context_id(888);
  page_req_id.set_media_type(
      lens::LensOverlayRequestId::MEDIA_TYPE_WEBPAGE_AND_IMAGE);
  info.request_id = page_req_id;

  lens::LensOverlayRequestId viewport_req_id;
  viewport_req_id.set_uuid(222);
  viewport_req_id.set_context_id(888);
  viewport_req_id.set_media_type(
      lens::LensOverlayRequestId::MEDIA_TYPE_DEFAULT_IMAGE);
  info.viewport_request_id = viewport_req_id;

  EXPECT_CALL(*mock_controller_ptr, GetFileInfo(token))
      .WillRepeatedly(testing::Return(&info));

  std::vector<FileInfo> uploaded = local_handle->GetUploadedContextFileInfos();
  ASSERT_EQ(uploaded.size(), 1u);
  ASSERT_TRUE(uploaded[0].request_id.has_value());
  EXPECT_EQ(uploaded[0].request_id->uuid(), 111u);
  ASSERT_TRUE(uploaded[0].viewport_request_id.has_value());
  EXPECT_EQ(uploaded[0].viewport_request_id->uuid(), 222u);
  EXPECT_EQ(uploaded[0].viewport_request_id->media_type(),
            lens::LensOverlayRequestId::MEDIA_TYPE_DEFAULT_IMAGE);

  local_handle->MarkQuerySubmitted(/*file_tokens=*/{},
                                   /*query_text_length=*/std::nullopt);
  std::vector<FileInfo> submitted =
      local_handle->GetSubmittedContextFileInfos();
  ASSERT_EQ(submitted.size(), 1u);
  ASSERT_TRUE(submitted[0].viewport_request_id.has_value());
  EXPECT_EQ(submitted[0].viewport_request_id->uuid(), 222u);
}

TEST_F(ContextualSearchSessionHandleTest,
       AreUrlsEquivalent_RejectsInvalidAndEmptyUrls) {
  auto mock_validator = std::make_unique<MockTabValidator>();
  ON_CALL(*mock_validator, AreUrlsEquivalent(_, _, _, _))
      .WillByDefault(testing::Return(true));
  auto local_service = std::make_unique<ContextualSearchService>(
      nullptr, nullptr, nullptr, nullptr, version_info::Channel::UNKNOWN, "",
      std::move(mock_validator), base::DoNothing());
  auto local_handle = local_service->CreateSessionForTesting(
      std::make_unique<MockContextualSearchContextController>(), nullptr);

  EXPECT_FALSE(local_handle->AreUrlsEquivalent(GURL(), "T", GURL(), "T"));
  EXPECT_FALSE(handle_->AreUrlsEquivalent(GURL(), "", GURL(), ""));
}

TEST_F(ContextualSearchSessionHandleTest,
       OnTabClosedOrNavigated_SameUrlWithDifferentTitleKeepsRestoredContext) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitAndEnableFeature(
      lens::features::kLensDeleteContextOnPageNavigation);

  auto mock_validator = std::make_unique<MockTabValidator>();
  ON_CALL(*mock_validator, AreUrlsEquivalent(_, _, _, _))
      .WillByDefault([](const GURL& url1, const std::string& title1,
                        const GURL& url2, const std::string& title2) {
        return url1.GetWithoutRef() == url2.GetWithoutRef() && title1 == title2;
      });
  auto local_service = std::make_unique<ContextualSearchService>(
      nullptr, nullptr, nullptr, nullptr, version_info::Channel::UNKNOWN, "",
      std::move(mock_validator), base::DoNothing());
  auto local_handle = local_service->CreateSessionForTesting(
      std::make_unique<MockContextualSearchContextController>(), nullptr);
  local_handle->CheckSearchContentSharingSettings(&prefs_);

  const SessionID wiki_id = SessionID::FromSerializedValue(31);
  const GURL wiki_url("https://en.wikipedia.org/wiki/Red_panda");
  local_handle->SetRestoredTabs(
      {MakeRestoredTab(wiki_url.spec(), "Red panda", wiki_id)});

  EXPECT_TRUE(
      local_handle
          ->OnTabClosedOrNavigated(wiki_id, wiki_url, "Red panda - Wikipedia")
          .empty());
  EXPECT_EQ(1u, local_handle->GetTabContextState().restored.size());
}

TEST_F(ContextualSearchSessionHandleTest,
       OnTabClosedOrNavigated_SameUrlWithDifferentTitleKeepsDeselectedTab) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitAndEnableFeature(
      lens::features::kLensDeleteContextOnPageNavigation);

  auto mock_validator = std::make_unique<MockTabValidator>();
  ON_CALL(*mock_validator, AreUrlsEquivalent(_, _, _, _))
      .WillByDefault([](const GURL& url1, const std::string& title1,
                        const GURL& url2, const std::string& title2) {
        return url1.GetWithoutRef() == url2.GetWithoutRef() && title1 == title2;
      });
  auto local_service = std::make_unique<ContextualSearchService>(
      nullptr, nullptr, nullptr, nullptr, version_info::Channel::UNKNOWN, "",
      std::move(mock_validator), base::DoNothing());
  auto local_handle = local_service->CreateSessionForTesting(
      std::make_unique<MockContextualSearchContextController>(), nullptr);
  local_handle->CheckSearchContentSharingSettings(&prefs_);

  const SessionID deselected_id = SessionID::FromSerializedValue(32);
  const GURL wiki_url("https://en.wikipedia.org/wiki/Red_panda");
  local_handle->AddDeselectedTab(deselected_id, wiki_url, "Red panda");

  EXPECT_TRUE(local_handle
                  ->OnTabClosedOrNavigated(deselected_id, wiki_url,
                                           "Red panda - Wikipedia")
                  .empty());
  EXPECT_TRUE(local_handle->IsTabDeselected(deselected_id, wiki_url,
                                            "Red panda - Wikipedia"));
}

TEST_F(ContextualSearchSessionHandleTest,
       OnTabClosedOrNavigated_PreCommitEmptyUrlKeptUntilNavigatedOrClosed) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitAndEnableFeature(
      lens::features::kLensDeleteContextOnPageNavigation);

  // Pre-commit open tab (`current_url = GURL()`) with empty stored URL is kept
  // until it commits a real URL or closes (`std::nullopt`).
  const SessionID loading_id = SessionID::FromSerializedValue(33);
  handle_->AddPendingDelayedTab(loading_id, GURL(), "");
  EXPECT_TRUE(handle_->OnTabClosedOrNavigated(loading_id, GURL(), "").empty());
  EXPECT_EQ(1u, handle_->GetTabContextState().attached.size());
  EXPECT_EQ(1u, handle_
                    ->OnTabClosedOrNavigated(
                        loading_id, GURL("https://example.com"), "Example")
                    .size());
  EXPECT_TRUE(handle_->GetTabContextState().attached.empty());

  const SessionID closing_id = SessionID::FromSerializedValue(34);
  handle_->AddPendingDelayedTab(closing_id, GURL(), "");
  EXPECT_EQ(
      1u,
      handle_->OnTabClosedOrNavigated(closing_id, std::nullopt, std::nullopt)
          .size());
  EXPECT_TRUE(handle_->GetTabContextState().attached.empty());
}

TEST_F(ContextualSearchSessionHandleTest,
       RemovePendingDelayedTab_PreservesRestoredAndPromotedTabs) {
  EXPECT_CALL(*mock_controller_ptr_, StartFileUploadFlow(_, _, _))
      .Times(testing::AnyNumber());
  handle_->SetRestoredTabs({MakeRestoredTab(
      "https://example.com/1", "T", SessionID::FromSerializedValue(1))});
  const base::UnguessableToken delayed1 = handle_->AddPendingDelayedTab(
      SessionID::FromSerializedValue(1), GURL("https://example.com/1"), "T");
  EXPECT_EQ(SessionID::FromSerializedValue(1),
            handle_->RemovePendingDelayedTab(delayed1));
  EXPECT_TRUE(handle_->GetTabContextState().attached.empty());
  EXPECT_EQ(1u, handle_->GetTabContextState().restored.size());

  // Once promoted in place by `StartTabContextUploadFlow()`, the stale delayed
  // token returns `std::nullopt`, leaves the promoted tab attached, and retains
  // its mapping so `DeleteTabContext()` can still remove the promoted tab.
  const base::UnguessableToken delayed2 = handle_->AddPendingDelayedTab(
      SessionID::FromSerializedValue(2), GURL("https://example.com/2"), "T2");
  const base::UnguessableToken upload2 = handle_->CreateContextToken();
  handle_->StartTabContextUploadFlow(upload2, MakeTabInputData(2),
                                     std::nullopt);
  EXPECT_EQ(std::nullopt, handle_->RemovePendingDelayedTab(delayed2));
  EXPECT_EQ(1u, handle_->GetTabContextState().attached.size());
  EXPECT_EQ(SessionID::FromSerializedValue(2),
            handle_->DeleteTabContext(delayed2));
  EXPECT_TRUE(handle_->GetTabContextState().attached.empty());
}

class ContextualSearchSessionHandleMockTimeTest
    : public ContextualSearchSessionHandleTest {
 protected:
  ContextualSearchSessionHandleMockTimeTest()
      : ContextualSearchSessionHandleTest(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}
};

TEST_F(ContextualSearchSessionHandleMockTimeTest,
       PendingTabContextCapture_TimeoutCancelsAndRemovesToken) {
  const base::UnguessableToken token = handle_->CreateContextToken();
  handle_->AttachTabPendingUpload(token, SessionID::FromSerializedValue(42),
                                  GURL("https://example.com/hung"), "Hung");

  bool cancelled = false;
  bool timed_out = false;
  handle_->RegisterPendingTabContextCapture(
      token, base::BindLambdaForTesting([&]() { cancelled = true; }),
      base::BindLambdaForTesting([&]() { timed_out = true; }));

  task_environment_.FastForwardBy(
      ContextualSearchSessionHandle::kDefaultTabContextCaptureTimeout -
      base::Seconds(1));
  EXPECT_FALSE(cancelled);
  EXPECT_FALSE(timed_out);
  EXPECT_TRUE(handle_->GetTabContextState().ContainsTab(
      SessionID::FromSerializedValue(42)));

  task_environment_.FastForwardBy(base::Seconds(1));
  EXPECT_TRUE(cancelled);
  EXPECT_TRUE(timed_out);
  EXPECT_TRUE(handle_->GetUploadedContextTokens().empty());
  EXPECT_FALSE(handle_->GetTabContextState().ContainsTab(
      SessionID::FromSerializedValue(42)));
}

TEST_F(ContextualSearchSessionHandleMockTimeTest,
       PendingTabContextCapture_CompleteAndLifecycleCancellation) {
  // 1. Completing a capture stops its timer without invoking cancel/timeout.
  const base::UnguessableToken completed_token = handle_->CreateContextToken();
  bool completed_cancelled = false;
  bool completed_timed_out = false;
  handle_->RegisterPendingTabContextCapture(
      completed_token,
      base::BindLambdaForTesting([&]() { completed_cancelled = true; }),
      base::BindLambdaForTesting([&]() { completed_timed_out = true; }));
  EXPECT_TRUE(handle_->CompletePendingTabContextCapture(completed_token));
  task_environment_.FastForwardBy(
      ContextualSearchSessionHandle::kDefaultTabContextCaptureTimeout);
  EXPECT_FALSE(completed_cancelled);
  EXPECT_FALSE(completed_timed_out);

  // 2. `ClearFiles()` cancels in-flight captures without invoking timeout.
  const base::UnguessableToken cleared_token = handle_->CreateContextToken();
  bool cleared_cancelled = false;
  bool cleared_timed_out = false;
  handle_->RegisterPendingTabContextCapture(
      cleared_token,
      base::BindLambdaForTesting([&]() { cleared_cancelled = true; }),
      base::BindLambdaForTesting([&]() { cleared_timed_out = true; }));
  handle_->ClearFiles();
  EXPECT_TRUE(cleared_cancelled);
  EXPECT_FALSE(cleared_timed_out);

  // 3. Destroying the session handle cancels remaining in-flight captures.
  const base::UnguessableToken teardown_token = handle_->CreateContextToken();
  bool teardown_cancelled = false;
  handle_->RegisterPendingTabContextCapture(
      teardown_token,
      base::BindLambdaForTesting([&]() { teardown_cancelled = true; }),
      base::DoNothing());
  handle_.reset();
  EXPECT_TRUE(teardown_cancelled);
}

TEST_F(ContextualSearchSessionHandleTest,
       DeferTabContextNotifications_CoalescesAndSkipsUnchanged) {
  const base::UnguessableToken first_token =
      handle_->AddPendingDelayedTab(SessionID::FromSerializedValue(1),
                                    GURL("https://example.com/1"), "Tab 1");

  std::vector<size_t> notified_counts;
  std::vector<GURL> notified_first_urls;
  base::CallbackListSubscription sub = handle_->SubscribeTabContext(
      base::BindLambdaForTesting([&](const TabContextState& state) {
        notified_counts.push_back(state.attached.size());
        notified_first_urls.push_back(
            state.attached.empty() ? GURL() : state.attached[0].url);
      }));

  // Unchanged deferred scope emits no notification.
  {
    auto defer = handle_->DeferTabContextNotifications();
  }
  EXPECT_TRUE(notified_counts.empty());

  // Nested deferral scopes coalesce removal and replacement into one final
  // notification with the replacement tab.
  {
    auto outer_defer = handle_->DeferTabContextNotifications();
    {
      auto inner_defer = handle_->DeferTabContextNotifications();
      EXPECT_EQ(handle_->RemovePendingDelayedTab(first_token),
                SessionID::FromSerializedValue(1));
    }
    EXPECT_TRUE(notified_counts.empty());
    handle_->AddPendingDelayedTab(SessionID::FromSerializedValue(2),
                                  GURL("https://example.com/2"), "Tab 2");
    EXPECT_TRUE(notified_counts.empty());
  }
  EXPECT_THAT(notified_counts, testing::ElementsAre(1u));
  EXPECT_THAT(notified_first_urls,
              testing::ElementsAre(GURL("https://example.com/2")));
}

TEST_F(ContextualSearchSessionHandleTest,
       ReattachSubmittedTabAndCancel_RestoresPriorSubmittedTabInOrder) {
  EXPECT_CALL(*mock_controller_ptr_, StartFileUploadFlow(_, _, _))
      .Times(testing::AnyNumber());

  const SessionID tab1_id = SessionID::FromSerializedValue(1);
  const base::UnguessableToken token1 = handle_->CreateContextToken();
  handle_->StartTabContextUploadFlow(token1, MakeTabInputData(1), std::nullopt);
  const base::UnguessableToken token2 = handle_->CreateContextToken();
  handle_->StartTabContextUploadFlow(token2, MakeTabInputData(2), std::nullopt);

  FileInfo info1 = MakeTabFileInfo(token1, 1, 101);
  FileInfo info2 = MakeTabFileInfo(token2, 2, 202);
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(_))
      .WillRepeatedly(testing::Return(nullptr));
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(token1))
      .WillRepeatedly(testing::Return(&info1));
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(token2))
      .WillRepeatedly(testing::Return(&info2));

  handle_->MarkQuerySubmitted({}, std::nullopt);
  handle_->ClearSubmittedContextTokens();

  // Same-URL implicit re-attachment preserves `uploaded == true`.
  const base::UnguessableToken same_url_token = handle_->CreateContextToken();
  handle_->StartTabContextUploadFlow(
      same_url_token, MakeTabInputData(1, /*is_implicit_upload=*/true),
      std::nullopt);
  const auto& attached = handle_->GetTabContextState().attached;
  ASSERT_EQ(2u, attached.size());
  EXPECT_TRUE(attached[0].uploaded);
  EXPECT_FALSE(handle_->IsTabDisplaced(tab1_id, GURL("https://example.com/1")));

  // Cross-URL implicit re-attachment resets `uploaded == false` and marks the
  // old URL displaced while keeping slot 0.
  const base::UnguessableToken reattach_token = handle_->CreateContextToken();
  auto reattach_input = MakeTabInputData(1, /*is_implicit_upload=*/true);
  reattach_input->page_url = GURL("https://example.com/1-new");
  reattach_input->page_title = "Tab 1 Updated";
  handle_->StartTabContextUploadFlow(reattach_token, std::move(reattach_input),
                                     std::nullopt);

  const base::UnguessableToken token3 = handle_->CreateContextToken();
  handle_->StartTabContextUploadFlow(token3, MakeTabInputData(3), std::nullopt);

  ASSERT_EQ(3u, attached.size());
  EXPECT_EQ(tab1_id, attached[0].tab_id);
  EXPECT_EQ(reattach_token, attached[0].context_token);
  EXPECT_FALSE(attached[0].submitted);
  EXPECT_FALSE(attached[0].uploaded);
  EXPECT_EQ(SessionID::FromSerializedValue(2), attached[1].tab_id);
  EXPECT_TRUE(attached[1].submitted);
  EXPECT_EQ(SessionID::FromSerializedValue(3), attached[2].tab_id);
  EXPECT_FALSE(attached[2].submitted);
  EXPECT_TRUE(handle_->IsTabDisplaced(tab1_id, GURL("https://example.com/1")));
  EXPECT_FALSE(
      handle_->IsTabDisplaced(tab1_id, GURL("https://example.com/1-new")));
  EXPECT_EQ(2u, handle_->GetPersistedTabs().size());
  EXPECT_THAT(handle_->GetActiveSubmittedContextTokens(),
              testing::UnorderedElementsAre(token2));

  // Cancelling current-turn inputs drops tab 3 and restores tab 1's prior
  // submitted entry in its original slot.
  base::MockCallback<ContextualSearchSessionHandle::TabContextSubscriber>
      callback;
  auto subscription = handle_->SubscribeTabContext(callback.Get());
  EXPECT_CALL(callback, Run(_)).Times(1);
  handle_->ClearFiles(/*query_submitted=*/false);

  ASSERT_EQ(2u, attached.size());
  EXPECT_EQ(tab1_id, attached[0].tab_id);
  EXPECT_EQ(token1, attached[0].context_token);
  EXPECT_TRUE(attached[0].submitted);
  EXPECT_TRUE(attached[0].uploaded);
  EXPECT_EQ(GURL("https://example.com/1"), attached[0].url);
  EXPECT_EQ("Tab 1", attached[0].title);
  ASSERT_TRUE(attached[0].request_id.has_value());
  EXPECT_EQ(101u, attached[0].request_id->uuid());
  EXPECT_EQ(SessionID::FromSerializedValue(2), attached[1].tab_id);
  EXPECT_EQ(token2, attached[1].context_token);
  EXPECT_FALSE(handle_->IsTabDisplaced(tab1_id, GURL("https://example.com/1")));
  EXPECT_EQ(token1, handle_->GetTokenForTab(tab1_id));
  EXPECT_THAT(handle_->GetActiveSubmittedContextTokens(),
              testing::UnorderedElementsAre(token1, token2));
}

TEST_F(ContextualSearchSessionHandleTest,
       RemovePendingDelayedTab_RestoresShadowedSubmittedTab) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitAndEnableFeature(
      omnibox::kContextManagementInComposebox);
  EXPECT_CALL(*mock_controller_ptr_, StartFileUploadFlow(_, _, _))
      .Times(testing::AnyNumber());

  const SessionID tab_id = SessionID::FromSerializedValue(5);
  const base::UnguessableToken submitted_token = handle_->CreateContextToken();
  handle_->StartTabContextUploadFlow(submitted_token, MakeTabInputData(5),
                                     std::nullopt);
  FileInfo info = MakeTabFileInfo(submitted_token, 5, 505);
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(submitted_token))
      .WillRepeatedly(testing::Return(&info));

  handle_->MarkQuerySubmitted({}, std::nullopt);
  handle_->ClearSubmittedContextTokens();

  const base::UnguessableToken delayed_token = handle_->AddPendingDelayedTab(
      tab_id, GURL("https://example.com/5"), "Tab 5 Delayed");
  ASSERT_EQ(1u, handle_->GetTabContextState().attached.size());
  EXPECT_EQ(delayed_token,
            handle_->GetTabContextState().attached[0].context_token);
  EXPECT_TRUE(handle_->GetTabContextState().attached[0].pending_delayed_upload);
  EXPECT_TRUE(handle_->GetTokenForTab(tab_id).is_empty());
  EXPECT_TRUE(handle_->GetActiveTokenForTabForTesting(tab_id).is_empty());

  EXPECT_EQ(tab_id, handle_->RemovePendingDelayedTab(delayed_token));
  ASSERT_EQ(1u, handle_->GetTabContextState().attached.size());
  EXPECT_EQ(submitted_token,
            handle_->GetTabContextState().attached[0].context_token);
  EXPECT_TRUE(handle_->GetTabContextState().attached[0].submitted);
  EXPECT_EQ(submitted_token, handle_->GetTokenForTab(tab_id));
  EXPECT_EQ(submitted_token, handle_->GetActiveTokenForTabForTesting(tab_id));
}

TEST_F(ContextualSearchSessionHandleTest,
       RemoveUploadedContextToken_RestoresShadowedSubmittedAndRestoredTab) {
  EXPECT_CALL(*mock_controller_ptr_, StartFileUploadFlow(_, _, _))
      .Times(testing::AnyNumber());

  const base::UnguessableToken submitted_token = handle_->CreateContextToken();
  handle_->StartTabContextUploadFlow(submitted_token, MakeTabInputData(7),
                                     std::nullopt);
  FileInfo info = MakeTabFileInfo(submitted_token, 7, 707);
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(submitted_token))
      .WillRepeatedly(testing::Return(&info));

  handle_->MarkQuerySubmitted({}, std::nullopt);
  handle_->ClearSubmittedContextTokens();
  handle_->SetRestoredTabs({MakeRestoredTab(
      "https://example.com/7", "Tab 7", SessionID::FromSerializedValue(7))});

  const base::UnguessableToken pending_token = handle_->CreateContextToken();
  handle_->AttachTabPendingUpload(pending_token,
                                  SessionID::FromSerializedValue(7),
                                  GURL("https://example.com/7"), "Tab 7");
  ASSERT_EQ(pending_token,
            handle_->GetTabContextState().attached[0].context_token);

  EXPECT_TRUE(handle_->RemoveUploadedContextToken(pending_token));
  ASSERT_EQ(1u, handle_->GetTabContextState().attached.size());
  EXPECT_EQ(submitted_token,
            handle_->GetTabContextState().attached[0].context_token);
  EXPECT_TRUE(handle_->GetTabContextState().attached[0].submitted);
  EXPECT_EQ(1u, handle_->GetTabContextState().restored.size());
}

TEST_F(ContextualSearchSessionHandleTest,
       OnTabClosedOrNavigated_ShadowedSubmittedTab) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitAndEnableFeature(
      lens::features::kLensDeleteContextOnPageNavigation);
  EXPECT_CALL(*mock_controller_ptr_, StartFileUploadFlow(_, _, _))
      .Times(testing::AnyNumber());

  const SessionID tab_id = SessionID::FromSerializedValue(34);
  const GURL url1("https://example.com/34");
  const GURL url2("https://example.com/34-other");

  const base::UnguessableToken token1 = handle_->CreateContextToken();
  handle_->StartTabContextUploadFlow(token1, MakeTabInputData(34),
                                     std::nullopt);
  FileInfo info1 = MakeTabFileInfo(token1, 34, 3401);
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(token1))
      .WillRepeatedly(testing::Return(&info1));
  handle_->MarkQuerySubmitted({}, std::nullopt);
  handle_->ClearSubmittedContextTokens();

  // Pending upload at `url2` shadows `token1` at `url1`; navigating back to
  // `url1` deletes only `token2` and restores `token1`.
  const base::UnguessableToken token2 = handle_->CreateContextToken();
  auto input2 = MakeTabInputData(34);
  input2->page_url = url2;
  handle_->StartTabContextUploadFlow(token2, std::move(input2), std::nullopt);
  FileInfo info2 = MakeTabFileInfo(token2, 34, 3402, url2, "Other");
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(token2))
      .WillRepeatedly(testing::Return(&info2));
  EXPECT_CALL(*mock_controller_ptr_, DeleteFile(token2))
      .WillOnce(testing::Return(true));
  EXPECT_CALL(*mock_controller_ptr_, DeleteFile(token1)).Times(0);

  EXPECT_THAT(handle_->OnTabClosedOrNavigated(tab_id, url1, "Tab 34"),
              testing::ElementsAre(token2));
  ASSERT_EQ(1u, handle_->GetTabContextState().attached.size());
  EXPECT_EQ(token1, handle_->GetTabContextState().attached[0].context_token);

  // Closing while shadowed returns both tokens, deletes only pending `token3`,
  // and retains `token1` for server removal.
  const base::UnguessableToken token3 = handle_->CreateContextToken();
  handle_->StartTabContextUploadFlow(token3, MakeTabInputData(34),
                                     std::nullopt);
  FileInfo info3 = MakeTabFileInfo(token3, 34, 3403);
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(token3))
      .WillRepeatedly(testing::Return(&info3));
  EXPECT_CALL(*mock_controller_ptr_, DeleteFile(token3))
      .WillOnce(testing::Return(true));

  EXPECT_THAT(
      handle_->OnTabClosedOrNavigated(tab_id, std::nullopt, std::nullopt),
      testing::UnorderedElementsAre(token3, token1));
  EXPECT_TRUE(handle_->GetTabContextState().attached.empty());
  const std::vector<lens::LensOverlayRequestId> removed =
      handle_->TakeRemovedContexts();
  ASSERT_EQ(1u, removed.size());
  EXPECT_EQ(3401u, removed[0].uuid());
}

TEST_F(ContextualSearchSessionHandleTest,
       TakeRemovedContexts_DoesNotSupersedeForPendingDelayedTab) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitAndEnableFeature(
      lens::features::kLensDeleteContextOnPageNavigation);
  EXPECT_CALL(*mock_controller_ptr_, StartFileUploadFlow(_, _, _))
      .Times(testing::AnyNumber());

  const SessionID tab_id = SessionID::FromSerializedValue(37);
  const GURL tab_url("https://example.com/37");
  const base::UnguessableToken token1 = handle_->CreateContextToken();
  handle_->StartTabContextUploadFlow(token1, MakeTabInputData(37),
                                     std::nullopt);
  FileInfo info1 = MakeTabFileInfo(token1, 37, 3701);
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(_))
      .WillRepeatedly(testing::Return(nullptr));
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(token1))
      .WillRepeatedly(testing::Return(&info1));
  handle_->MarkQuerySubmitted({}, std::nullopt);
  handle_->ClearSubmittedContextTokens();

  const base::UnguessableToken delayed =
      handle_->AddPendingDelayedTab(tab_id, tab_url, "Tab 37");
  EXPECT_TRUE(handle_->TakeRemovedContexts().empty());
  EXPECT_FALSE(info1.is_superceded);

  EXPECT_EQ(tab_id, handle_->RemovePendingDelayedTab(delayed));
  handle_->OnTabClosedOrNavigated(tab_id, std::nullopt, std::nullopt);
  const std::vector<lens::LensOverlayRequestId> removed =
      handle_->TakeRemovedContexts();
  ASSERT_EQ(1u, removed.size());
  EXPECT_EQ(3701u, removed[0].uuid());
}

TEST_F(ContextualSearchSessionHandleTest,
       CreateSearchUrl_ErasesPendingRemovalTabsAndKeepsActiveTabs) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitAndEnableFeature(
      lens::features::kLensDeleteContextOnPageNavigation);
  EXPECT_CALL(*mock_controller_ptr_, StartFileUploadFlow(_, _, _))
      .Times(testing::AnyNumber());

  const SessionID tab1 = SessionID::FromSerializedValue(38);
  const SessionID tab2 = SessionID::FromSerializedValue(39);
  const SessionID tab3 = SessionID::FromSerializedValue(40);
  const base::UnguessableToken t1 = handle_->CreateContextToken();
  const base::UnguessableToken t2 = handle_->CreateContextToken();
  handle_->StartTabContextUploadFlow(t1, MakeTabInputData(38), std::nullopt);
  handle_->StartTabContextUploadFlow(t2, MakeTabInputData(39), std::nullopt);
  FileInfo info1 = MakeTabFileInfo(t1, 38, 3801);
  FileInfo info2 = MakeTabFileInfo(t2, 39, 3901);
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(t1))
      .WillRepeatedly(testing::Return(&info1));
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(t2))
      .WillRepeatedly(testing::Return(&info2));
  handle_->MarkQuerySubmitted({}, std::nullopt);
  handle_->ClearSubmittedContextTokens();

  handle_->OnTabClosedOrNavigated(tab1, std::nullopt, std::nullopt);
  EXPECT_TRUE(handle_->IsTabDisplaced(tab1, GURL("https://example.com/38")));

  const base::UnguessableToken t3 = handle_->CreateContextToken();
  handle_->StartTabContextUploadFlow(t3, MakeTabInputData(40), std::nullopt);
  FileInfo info3 = MakeTabFileInfo(t3, 40, 4001);
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(t3))
      .WillRepeatedly(testing::Return(&info3));
  EXPECT_CALL(*mock_controller_ptr_, CreateSearchUrl(_, _)).Times(1);

  auto req = std::make_unique<
      ContextualSearchContextController::CreateSearchUrlRequestInfo>();
  handle_->CreateSearchUrl(std::move(req), base::DoNothing());

  EXPECT_FALSE(handle_->IsTabDisplaced(tab1, GURL("https://example.com/38")));
  EXPECT_TRUE(handle_->TakeRemovedContexts().empty());
  const auto persisted = handle_->GetPersistedTabs();
  EXPECT_EQ(2u, persisted.size());
  EXPECT_TRUE(persisted.contains(tab2));
  EXPECT_TRUE(persisted.contains(tab3));
}

TEST_F(ContextualSearchSessionHandleTest,
       SetPersistedTabs_PreservesPendingShadowAndMetadata) {
  const SessionID tab_id = SessionID::FromSerializedValue(41);
  const GURL pending_url("https://example.com/pending");
  const base::UnguessableToken pending_token =
      handle_->AddPendingDelayedTab(tab_id, pending_url, "Pending Title");

  const base::UnguessableToken persisted_token =
      base::UnguessableToken::Create();
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(persisted_token))
      .WillRepeatedly(testing::Return(nullptr));
  lens::LensOverlayRequestId req;
  req.set_uuid(4101);
  handle_->SetPersistedTabs({{tab_id, {persisted_token, req}}});

  const auto& attached = handle_->GetTabContextState().attached;
  ASSERT_EQ(1u, attached.size());
  EXPECT_EQ(pending_token, attached[0].context_token);

  handle_->ClearFiles(/*query_submitted=*/false);
  ASSERT_EQ(1u, attached.size());
  EXPECT_EQ(persisted_token, attached[0].context_token);
  EXPECT_TRUE(attached[0].submitted);
  EXPECT_EQ(pending_url, attached[0].url);
  EXPECT_EQ("Pending Title", attached[0].title);
}

TEST_F(ContextualSearchSessionHandleTest,
       OnSmartTabSharingToggled_CollectsActiveAndPendingRemovalSubmittedTabs) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitAndEnableFeature(
      lens::features::kLensDeleteContextOnPageNavigation);
  EXPECT_CALL(*mock_controller_ptr_, StartFileUploadFlow(_, _, _))
      .Times(testing::AnyNumber());

  handle_->set_smart_tab_sharing_active(true);

  const base::UnguessableToken token1 = handle_->CreateContextToken();
  handle_->StartTabContextUploadFlow(token1, MakeTabInputData(35),
                                     std::nullopt);
  FileInfo info1 = MakeTabFileInfo(token1, 35, 3501);

  const base::UnguessableToken token2 = handle_->CreateContextToken();
  handle_->StartTabContextUploadFlow(token2, MakeTabInputData(36),
                                     std::nullopt);
  FileInfo info2 = MakeTabFileInfo(token2, 36, 3601);

  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(_))
      .WillRepeatedly(testing::Return(nullptr));
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(token1))
      .WillRepeatedly(testing::Return(&info1));
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(token2))
      .WillRepeatedly(testing::Return(&info2));

  handle_->MarkQuerySubmitted({}, std::nullopt);
  handle_->ClearSubmittedContextTokens();

  handle_->OnTabClosedOrNavigated(SessionID::FromSerializedValue(35),
                                  std::nullopt, std::nullopt);

  handle_->OnSmartTabSharingToggled(false);
  EXPECT_FALSE(info1.is_superceded);
  EXPECT_FALSE(handle_->GetTabContextState().deselected.contains(
      SessionID::FromSerializedValue(35)));
  EXPECT_TRUE(info2.is_superceded);
  EXPECT_TRUE(handle_->GetTabContextState().deselected.contains(
      SessionID::FromSerializedValue(36)));
  EXPECT_TRUE(handle_->GetPersistedTabs().empty());
  EXPECT_TRUE(handle_->GetTabContextState().attached.empty());
  const std::vector<lens::LensOverlayRequestId> removed =
      handle_->TakeRemovedContexts();
  ASSERT_EQ(2u, removed.size());
  EXPECT_THAT(std::vector<uint64_t>({removed[0].uuid(), removed[1].uuid()}),
              testing::UnorderedElementsAre(3501u, 3601u));
}

TEST_F(ContextualSearchSessionHandleTest,
       OnSmartTabSharingToggled_True_PreservesPendingRemovalSubmittedTabs) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitAndEnableFeature(
      lens::features::kLensDeleteContextOnPageNavigation);
  EXPECT_CALL(*mock_controller_ptr_, StartFileUploadFlow(_, _, _))
      .Times(testing::AnyNumber());

  handle_->set_smart_tab_sharing_active(false);
  const SessionID tab_id = SessionID::FromSerializedValue(43);
  const base::UnguessableToken token = handle_->CreateContextToken();
  handle_->StartTabContextUploadFlow(token, MakeTabInputData(43), std::nullopt);
  FileInfo info = MakeTabFileInfo(token, 43, 4301);
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(token))
      .WillRepeatedly(testing::Return(&info));

  handle_->MarkQuerySubmitted({}, std::nullopt);
  handle_->ClearSubmittedContextTokens();
  handle_->OnTabClosedOrNavigated(tab_id, std::nullopt, std::nullopt);

  handle_->OnSmartTabSharingToggled(true);
  EXPECT_FALSE(handle_->GetTabContextState().deselected.contains(tab_id));
  const std::vector<lens::LensOverlayRequestId> removed =
      handle_->TakeRemovedContexts();
  ASSERT_EQ(1u, removed.size());
  EXPECT_EQ(4301u, removed[0].uuid());
}

TEST_F(ContextualSearchSessionHandleTest,
       DeleteFile_CascadeFromPendingToSubmittedNotifiesOnceWithEmptyState) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitAndEnableFeatureWithParameters(
      omnibox::kContextManagementInComposebox,
      {{"enable_tab_deselection", "true"}});
  EXPECT_CALL(*mock_controller_ptr_, StartFileUploadFlow(_, _, _))
      .Times(testing::AnyNumber());

  const SessionID tab_id = SessionID::FromSerializedValue(25);
  const base::UnguessableToken token1 = handle_->CreateContextToken();
  handle_->StartTabContextUploadFlow(token1, MakeTabInputData(25),
                                     std::nullopt);
  FileInfo info1 = MakeTabFileInfo(token1, 25, 2501);
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(token1))
      .WillRepeatedly(testing::Return(&info1));

  handle_->MarkQuerySubmitted({}, std::nullopt);
  handle_->ClearSubmittedContextTokens();
  handle_->SetRestoredTabs(
      {MakeRestoredTab("https://example.com/25", "Tab 25", tab_id)});

  // Add two uncommitted sibling tokens for tab 25 (3 total tokens).
  const base::UnguessableToken token2 = handle_->CreateContextToken();
  handle_->StartTabContextUploadFlow(token2, MakeTabInputData(25),
                                     std::nullopt);
  FileInfo info2 = MakeTabFileInfo(token2, 25, 2502);
  const base::UnguessableToken token3 = handle_->CreateContextToken();
  handle_->StartTabContextUploadFlow(token3, MakeTabInputData(25),
                                     std::nullopt);
  FileInfo info3 = MakeTabFileInfo(token3, 25, 2503);
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(token2))
      .WillRepeatedly(testing::Return(&info2));
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(token3))
      .WillRepeatedly(testing::Return(&info3));
  EXPECT_CALL(*mock_controller_ptr_, DeleteFile(token2))
      .WillOnce(testing::Return(true));
  EXPECT_CALL(*mock_controller_ptr_, DeleteFile(token3))
      .WillOnce(testing::Return(true));
  EXPECT_CALL(*mock_controller_ptr_, DeleteFile(token1)).Times(0);

  std::vector<std::pair<size_t, size_t>> observed_counts;
  auto subscription = handle_->SubscribeTabContext(
      base::BindLambdaForTesting([&](const TabContextState& state) {
        observed_counts.emplace_back(state.attached.size(),
                                     state.restored.size());
      }));

  EXPECT_TRUE(handle_->DeleteFile(token3));
  EXPECT_THAT(observed_counts, testing::ElementsAre(std::make_pair(0u, 0u)));
  EXPECT_TRUE(handle_->GetTabContextState().deselected.contains(tab_id));
  EXPECT_TRUE(handle_->GetPersistedTabs().empty());
  const std::vector<lens::LensOverlayRequestId> removed =
      handle_->TakeRemovedContexts();
  ASSERT_EQ(1u, removed.size());
  EXPECT_EQ(2501u, removed[0].uuid());
}

TEST_F(ContextualSearchSessionHandleTest,
       DeleteFile_CascadeHandlesNullFileInfoPersistedTab) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitAndEnableFeatureWithParameters(
      omnibox::kContextManagementInComposebox,
      {{"enable_tab_deselection", "true"}});
  EXPECT_CALL(*mock_controller_ptr_, StartFileUploadFlow(_, _, _))
      .Times(testing::AnyNumber());

  const SessionID tab_id = SessionID::FromSerializedValue(27);
  const base::UnguessableToken persisted_token =
      base::UnguessableToken::Create();
  lens::LensOverlayRequestId req1;
  req1.set_uuid(2701);
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(persisted_token))
      .WillRepeatedly(testing::Return(nullptr));
  handle_->SetPersistedTabs({{tab_id, {persisted_token, req1}}});

  const base::UnguessableToken pending_token = handle_->CreateContextToken();
  handle_->StartTabContextUploadFlow(pending_token, MakeTabInputData(27),
                                     std::nullopt);
  FileInfo pending_info = MakeTabFileInfo(pending_token, 27, 2702);
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(pending_token))
      .WillRepeatedly(testing::Return(&pending_info));
  EXPECT_CALL(*mock_controller_ptr_, DeleteFile(pending_token))
      .WillOnce(testing::Return(true));

  EXPECT_TRUE(handle_->DeleteFile(pending_token));
  EXPECT_TRUE(handle_->GetTabContextState().attached.empty());
  EXPECT_TRUE(handle_->GetPersistedTabs().empty());
  const std::vector<lens::LensOverlayRequestId> removed =
      handle_->TakeRemovedContexts();
  ASSERT_EQ(1u, removed.size());
  EXPECT_EQ(2701u, removed[0].uuid());
}

TEST_F(ContextualSearchSessionHandleTest,
       DeleteTabContext_DelayedTokenAfterClearSubmittedContextTokens) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitAndEnableFeatureWithParameters(
      omnibox::kContextManagementInComposebox,
      {{"enable_tab_deselection", "true"}});
  EXPECT_CALL(*mock_controller_ptr_, StartFileUploadFlow(_, _, _))
      .Times(testing::AnyNumber());

  const base::UnguessableToken delayed_token =
      handle_->AddPendingDelayedTab(SessionID::FromSerializedValue(26),
                                    GURL("https://example.com/26"), "Tab 26");
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(delayed_token))
      .WillRepeatedly(testing::Return(nullptr));

  const base::UnguessableToken upload_token = handle_->CreateContextToken();
  FileInfo upload_info = MakeTabFileInfo(upload_token, 26, 2601);
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(upload_token))
      .WillRepeatedly(testing::Return(&upload_info));
  handle_->StartTabContextUploadFlow(upload_token, MakeTabInputData(26),
                                     std::nullopt);
  handle_->MarkQuerySubmitted({}, std::nullopt);
  handle_->ClearSubmittedContextTokens();

  EXPECT_CALL(*mock_controller_ptr_, DeleteFile(_)).Times(0);
  EXPECT_EQ(SessionID::FromSerializedValue(26),
            handle_->DeleteTabContext(delayed_token));
  EXPECT_TRUE(handle_->GetTabContextState().attached.empty());
  const std::vector<lens::LensOverlayRequestId> removed =
      handle_->TakeRemovedContexts();
  ASSERT_EQ(1u, removed.size());
  EXPECT_EQ(2601u, removed[0].uuid());
}

TEST_F(ContextualSearchSessionHandleTest,
       DeleteTabContext_UnuploadedDelayedTokenDeletesShadowedSubmittedTab) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitAndEnableFeatureWithParameters(
      omnibox::kContextManagementInComposebox,
      {{"enable_tab_deselection", "true"}});
  EXPECT_CALL(*mock_controller_ptr_, StartFileUploadFlow(_, _, _))
      .Times(testing::AnyNumber());

  const SessionID tab_id = SessionID::FromSerializedValue(28);
  const base::UnguessableToken submitted_token = handle_->CreateContextToken();
  handle_->StartTabContextUploadFlow(submitted_token, MakeTabInputData(28),
                                     std::nullopt);
  FileInfo info = MakeTabFileInfo(submitted_token, 28, 2801);
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(_))
      .WillRepeatedly(testing::Return(nullptr));
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(submitted_token))
      .WillRepeatedly(testing::Return(&info));

  handle_->MarkQuerySubmitted({}, std::nullopt);
  handle_->ClearSubmittedContextTokens();
  handle_->SetRestoredTabs(
      {MakeRestoredTab("https://example.com/28", "Tab 28", tab_id)});

  const base::UnguessableToken delayed_token = handle_->AddPendingDelayedTab(
      tab_id, GURL("https://example.com/28"), "Tab 28");

  std::vector<size_t> observed_sizes;
  auto subscription = handle_->SubscribeTabContext(
      base::BindLambdaForTesting([&](const TabContextState& state) {
        observed_sizes.push_back(state.attached.size());
      }));

  EXPECT_CALL(*mock_controller_ptr_, DeleteFile(_)).Times(0);
  EXPECT_EQ(tab_id, handle_->DeleteTabContext(delayed_token));
  EXPECT_THAT(observed_sizes, testing::ElementsAre(0u));
  EXPECT_TRUE(handle_->GetTabContextState().restored.empty());
  EXPECT_TRUE(handle_->GetTabContextState().deselected.contains(tab_id));
  const std::vector<lens::LensOverlayRequestId> removed =
      handle_->TakeRemovedContexts();
  ASSERT_EQ(1u, removed.size());
  EXPECT_EQ(2801u, removed[0].uuid());

  // Also verify the null-`FileInfo` fallback (e.g. from `SetPersistedTabs()`)
  // still records deselection when deleted via a shadowing delayed token.
  const SessionID tab_id2 = SessionID::FromSerializedValue(280);
  const GURL url2("https://example.com/280");
  const base::UnguessableToken persisted_token =
      base::UnguessableToken::Create();
  lens::LensOverlayRequestId req2;
  req2.set_uuid(2802);
  handle_->AddPendingDelayedTab(tab_id2, url2, "Tab 280");
  handle_->SetPersistedTabs({{tab_id2, {persisted_token, req2}}});
  const base::UnguessableToken delayed2 =
      handle_->AddPendingDelayedTab(tab_id2, url2, "Tab 280");
  EXPECT_EQ(tab_id2, handle_->DeleteTabContext(delayed2));
  EXPECT_TRUE(handle_->IsTabDeselected(tab_id2, url2, "Tab 280"));
  const std::vector<lens::LensOverlayRequestId> removed2 =
      handle_->TakeRemovedContexts();
  ASSERT_EQ(1u, removed2.size());
  EXPECT_EQ(2802u, removed2[0].uuid());
}

TEST_F(ContextualSearchSessionHandleTest,
       DeleteTabContext_BySessionId_WithoutDeselectionKeepsShadowedSubmitted) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitWithFeatures(
      {}, {omnibox::kContextManagementInComposebox,
           contextual_tasks::kContextualTasksRearchitecture,
           contextual_tasks::kContextualTasksSidePanelRearchitecture});
  EXPECT_CALL(*mock_controller_ptr_, StartFileUploadFlow(_, _, _))
      .Times(testing::AnyNumber());

  const SessionID tab_id = SessionID::FromSerializedValue(48);
  const GURL url("https://example.com/48");
  const base::UnguessableToken submitted_token = handle_->CreateContextToken();
  handle_->StartTabContextUploadFlow(submitted_token, MakeTabInputData(48),
                                     std::nullopt);
  FileInfo info = MakeTabFileInfo(submitted_token, 48, 4801);
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(_))
      .WillRepeatedly(testing::Return(nullptr));
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(submitted_token))
      .WillRepeatedly(testing::Return(&info));
  handle_->MarkQuerySubmitted({}, std::nullopt);
  handle_->ClearSubmittedContextTokens();

  const base::UnguessableToken delayed_token =
      handle_->AddPendingDelayedTab(tab_id, url, "Tab 48");
  std::optional<std::vector<base::UnguessableToken>> removed =
      handle_->DeleteTabContext(tab_id, url, "Tab 48");
  ASSERT_TRUE(removed.has_value());
  EXPECT_THAT(*removed, testing::ElementsAre(delayed_token));

  // Deleting via `SessionID` when deselection is disabled drops only the
  // pending attachment and restores the shadowed submitted tab.
  const auto& attached = handle_->GetTabContextState().attached;
  ASSERT_EQ(1u, attached.size());
  EXPECT_EQ(submitted_token, attached[0].context_token);
  EXPECT_TRUE(attached[0].submitted);
  EXPECT_FALSE(handle_->IsTabDeselected(tab_id, url, "Tab 48"));
}

// Deleting via a stale delayed token when the current entry is a persisted
// submitted tab with no `FileInfo` still records deselection and removes it.
TEST_F(ContextualSearchSessionHandleTest,
       DeleteTabContext_StaleDelayedTokenDeselectsNullFileInfoSubmittedTab) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitAndEnableFeatureWithParameters(
      omnibox::kContextManagementInComposebox,
      {{"enable_tab_deselection", "true"}});
  EXPECT_CALL(*mock_controller_ptr_, StartFileUploadFlow(_, _, _))
      .Times(testing::AnyNumber());
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(_))
      .WillRepeatedly(testing::Return(nullptr));

  const SessionID tab_id = SessionID::FromSerializedValue(49);
  const GURL url("https://example.com/49");
  const base::UnguessableToken delayed_token =
      handle_->AddPendingDelayedTab(tab_id, url, "Tab 49");
  const base::UnguessableToken upload_token = handle_->CreateContextToken();
  handle_->StartTabContextUploadFlow(upload_token, MakeTabInputData(49),
                                     std::nullopt);
  FileInfo upload_info = MakeTabFileInfo(upload_token, 49, 4900, url, "Tab 49");
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(upload_token))
      .WillRepeatedly(testing::Return(&upload_info));
  handle_->MarkQuerySubmitted({}, std::nullopt);
  handle_->ClearSubmittedContextTokens();

  // Replace the submitted entry with a persisted token that lacks a `FileInfo`,
  // while `delayed_token` still maps to `tab_id` in `delayed_tab_token_ids_`.
  const base::UnguessableToken persisted_token =
      base::UnguessableToken::Create();
  lens::LensOverlayRequestId req;
  req.set_uuid(4901);
  handle_->SetPersistedTabs({{tab_id, {persisted_token, req}}});

  EXPECT_EQ(tab_id, handle_->DeleteTabContext(delayed_token));
  EXPECT_TRUE(handle_->GetTabContextState().attached.empty());
  EXPECT_TRUE(handle_->IsTabDeselected(tab_id, url, "Tab 49"));
  const std::vector<lens::LensOverlayRequestId> removed =
      handle_->TakeRemovedContexts();
  ASSERT_EQ(1u, removed.size());
  EXPECT_EQ(4901u, removed[0].uuid());
}

TEST_F(ContextualSearchSessionHandleTest,
       DeselectedSubmittedTab_ReattachAndCancelRestoresDeselectionAndReports) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitWithFeaturesAndParameters(
      {{omnibox::kContextManagementInComposebox,
        {{"enable_tab_deselection", "true"}}}},
      {lens::features::kLensDeleteContextOnPageNavigation});
  EXPECT_CALL(*mock_controller_ptr_, StartFileUploadFlow(_, _, _))
      .Times(testing::AnyNumber());

  const SessionID tab_id = SessionID::FromSerializedValue(9);
  const GURL tab_url("https://example.com/9");
  const base::UnguessableToken submitted_token = handle_->CreateContextToken();
  handle_->StartTabContextUploadFlow(submitted_token, MakeTabInputData(9),
                                     std::nullopt);
  FileInfo info = MakeTabFileInfo(submitted_token, 9, 909);
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(submitted_token))
      .WillRepeatedly(testing::Return(&info));

  handle_->MarkQuerySubmitted({}, std::nullopt);
  handle_->ClearSubmittedContextTokens();

  EXPECT_CALL(*mock_controller_ptr_, DeleteFile(submitted_token)).Times(0);
  EXPECT_TRUE(handle_->DeleteFile(submitted_token));
  EXPECT_TRUE(handle_->GetTabContextState().attached.empty());
  EXPECT_TRUE(handle_->GetActiveSubmittedContextTokens().empty());
  EXPECT_TRUE(handle_->IsTabDeselected(tab_id, tab_url, "Tab 9"));

  // Manual re-selection path calling `RemoveDeselectedTab()` before staging an
  // uncommitted pending tab must still restore deselection on cancel.
  handle_->RemoveDeselectedTab(tab_id);
  const base::UnguessableToken delayed1 =
      handle_->AddPendingDelayedTab(tab_id, tab_url, "Tab 9");
  EXPECT_FALSE(handle_->GetTabContextState().deselected.contains(tab_id));
  handle_->ClearFiles(/*query_submitted=*/false);
  EXPECT_TRUE(handle_->GetTabContextState().attached.empty());
  EXPECT_TRUE(handle_->IsTabDeselected(tab_id, tab_url, "Tab 9"));
  EXPECT_EQ(std::nullopt, handle_->RemovePendingDelayedTab(delayed1));

  // Cancel via `RemovePendingDelayedTab()`.
  const base::UnguessableToken delayed2 =
      handle_->AddPendingDelayedTab(tab_id, tab_url, "Tab 9");
  EXPECT_EQ(tab_id, handle_->RemovePendingDelayedTab(delayed2));
  EXPECT_TRUE(handle_->IsTabDeselected(tab_id, tab_url, "Tab 9"));

  // Delete the delayed chip via `DeleteFile()` (no `FileInfo`).
  const base::UnguessableToken delayed3 =
      handle_->AddPendingDelayedTab(tab_id, tab_url, "Tab 9");
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(delayed3))
      .WillRepeatedly(testing::Return(nullptr));
  EXPECT_FALSE(handle_->DeleteFile(delayed3));
  EXPECT_TRUE(handle_->IsTabDeselected(tab_id, tab_url, "Tab 9"));

  // Cancel via `RemoveUploadedContextToken()` (e.g. capture timeout).
  handle_->RemoveDeselectedTab(tab_id);
  const base::UnguessableToken timed_out = handle_->CreateContextToken();
  handle_->AttachTabPendingUpload(timed_out, tab_id, tab_url, "Tab 9");
  EXPECT_TRUE(handle_->RemoveUploadedContextToken(timed_out));
  EXPECT_TRUE(handle_->IsTabDeselected(tab_id, tab_url, "Tab 9"));

  base::HistogramTester histogram_tester;
  const std::vector<lens::LensOverlayRequestId> removed =
      handle_->TakeRemovedContexts();
  ASSERT_EQ(1u, removed.size());
  EXPECT_EQ(909u, removed[0].uuid());
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.RemovedContext.Reason",
      ContextualTasksRemovedContextReason::kUserDeselected, 1);
}

TEST_F(ContextualSearchSessionHandleTest,
       DeselectedSubmittedTab_ReattachAtDifferentUrlAndCancelStillReports) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitWithFeaturesAndParameters(
      {{omnibox::kContextManagementInComposebox,
        {{"enable_tab_deselection", "true"}}}},
      {lens::features::kLensDeleteContextOnPageNavigation});
  EXPECT_CALL(*mock_controller_ptr_, StartFileUploadFlow(_, _, _))
      .Times(testing::AnyNumber());

  const SessionID tab_id = SessionID::FromSerializedValue(12);
  const GURL old_url("https://example.com/old");
  const GURL new_url("https://example.com/new");
  const base::UnguessableToken submitted_token = handle_->CreateContextToken();
  auto input = MakeTabInputData(12);
  input->page_url = old_url;
  input->page_title = "Old";
  handle_->StartTabContextUploadFlow(submitted_token, std::move(input),
                                     std::nullopt);
  FileInfo info = MakeTabFileInfo(submitted_token, 12, 1212, old_url, "Old");
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(submitted_token))
      .WillRepeatedly(testing::Return(&info));

  handle_->MarkQuerySubmitted({}, std::nullopt);
  handle_->ClearSubmittedContextTokens();
  EXPECT_TRUE(handle_->DeleteFile(submitted_token));

  // Re-attach at a different URL and cancel: stale deselection for `old_url`
  // is not restored, but `old_url`'s `request_id` is still reported as removed.
  handle_->AddPendingDelayedTab(tab_id, new_url, "New");
  handle_->ClearFiles(/*query_submitted=*/false);
  EXPECT_FALSE(handle_->GetTabContextState().deselected.contains(tab_id));

  base::HistogramTester histogram_tester;
  const std::vector<lens::LensOverlayRequestId> removed =
      handle_->TakeRemovedContexts();
  ASSERT_EQ(1u, removed.size());
  EXPECT_EQ(1212u, removed[0].uuid());
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.RemovedContext.Reason",
      ContextualTasksRemovedContextReason::kUserDeselected, 1);
}

TEST_F(ContextualSearchSessionHandleTest,
       DeselectedSubmittedTab_ReattachAtDifferentUrlAndSubmitRemovesOld) {
  for (const bool nav_deletion_enabled : {true, false}) {
    base::test::ScopedFeatureList local_feature_list;
    if (nav_deletion_enabled) {
      local_feature_list.InitWithFeaturesAndParameters(
          {{omnibox::kContextManagementInComposebox,
            {{"enable_tab_deselection", "true"}}},
           {lens::features::kLensDeleteContextOnPageNavigation, {}}},
          {});
    } else {
      local_feature_list.InitWithFeaturesAndParameters(
          {{omnibox::kContextManagementInComposebox,
            {{"enable_tab_deselection", "true"}}}},
          {lens::features::kLensDeleteContextOnPageNavigation});
    }

    auto mock_controller =
        std::make_unique<MockContextualSearchContextController>();
    auto* controller_ptr = mock_controller.get();
    auto local_handle =
        service_->CreateSessionForTesting(std::move(mock_controller), nullptr);
    local_handle->CheckSearchContentSharingSettings(&prefs_);
    EXPECT_CALL(*controller_ptr, StartFileUploadFlow(_, _, _))
        .Times(testing::AnyNumber());

    const GURL old_url("https://example.com/old");
    const GURL new_url("https://example.com/new");
    const base::UnguessableToken token1 = local_handle->CreateContextToken();
    auto input1 = MakeTabInputData(13);
    input1->page_url = old_url;
    local_handle->StartTabContextUploadFlow(token1, std::move(input1),
                                            std::nullopt);
    FileInfo info1 = MakeTabFileInfo(token1, 13, 1301, old_url, "Old");
    EXPECT_CALL(*controller_ptr, GetFileInfo(token1))
        .WillRepeatedly(testing::Return(&info1));

    local_handle->MarkQuerySubmitted({}, std::nullopt);
    local_handle->ClearSubmittedContextTokens();
    EXPECT_TRUE(local_handle->DeleteFile(token1));

    const base::UnguessableToken token2 = local_handle->CreateContextToken();
    auto input2 = MakeTabInputData(13);
    input2->page_url = new_url;
    local_handle->StartTabContextUploadFlow(token2, std::move(input2),
                                            std::nullopt);
    FileInfo info2 = MakeTabFileInfo(token2, 13, 1302, new_url, "New");
    EXPECT_CALL(*controller_ptr, GetFileInfo(token2))
        .WillRepeatedly(testing::Return(&info2));

    const std::vector<lens::LensOverlayRequestId> removed =
        local_handle->TakeRemovedContexts();
    ASSERT_EQ(1u, removed.size());
    EXPECT_EQ(1301u, removed[0].uuid());
    EXPECT_TRUE(info1.is_superceded);
    EXPECT_THAT(local_handle->GetUploadedContextTokens(),
                testing::ElementsAre(token2));
  }
}

TEST_F(ContextualSearchSessionHandleTest,
       DeselectedSubmittedTab_ReattachAtSameUrlAndSubmitDoesNotRemove) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitWithFeaturesAndParameters(
      {{omnibox::kContextManagementInComposebox,
        {{"enable_tab_deselection", "true"}}},
       {lens::features::kLensDeleteContextOnPageNavigation, {}}},
      {});
  EXPECT_CALL(*mock_controller_ptr_, StartFileUploadFlow(_, _, _))
      .Times(testing::AnyNumber());

  const base::UnguessableToken token1 = handle_->CreateContextToken();
  handle_->StartTabContextUploadFlow(token1, MakeTabInputData(15),
                                     std::nullopt);
  FileInfo info1 = MakeTabFileInfo(token1, 15, 1501);
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(token1))
      .WillRepeatedly(testing::Return(&info1));

  handle_->MarkQuerySubmitted({}, std::nullopt);
  handle_->ClearSubmittedContextTokens();

  EXPECT_TRUE(handle_->DeleteFile(token1));
  const base::UnguessableToken token2 = handle_->CreateContextToken();
  handle_->StartTabContextUploadFlow(token2, MakeTabInputData(15),
                                     std::nullopt);
  FileInfo info2 = MakeTabFileInfo(token2, 15, 1502);
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(token2))
      .WillRepeatedly(testing::Return(&info2));

  EXPECT_TRUE(handle_->TakeRemovedContexts().empty());
  EXPECT_TRUE(info1.is_superceded);
  handle_->MarkQuerySubmitted({}, std::nullopt);

  const auto& attached = handle_->GetTabContextState().attached;
  ASSERT_EQ(1u, attached.size());
  EXPECT_EQ(token2, attached[0].context_token);
  EXPECT_TRUE(attached[0].submitted);
}

TEST_F(ContextualSearchSessionHandleTest,
       SetDeselectedTabsUrls_DowngradesOnlyOmittedPendingDeselections) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitWithFeaturesAndParameters(
      {{omnibox::kContextManagementInComposebox,
        {{"enable_tab_deselection", "true"}}}},
      {lens::features::kLensDeleteContextOnPageNavigation});
  EXPECT_CALL(*mock_controller_ptr_, StartFileUploadFlow(_, _, _))
      .Times(testing::AnyNumber());

  const SessionID tab1 = SessionID::FromSerializedValue(18);
  const SessionID tab2 = SessionID::FromSerializedValue(19);
  const GURL url1("https://example.com/18");
  const GURL url2("https://example.com/19");

  const base::UnguessableToken token1 = handle_->CreateContextToken();
  handle_->StartTabContextUploadFlow(token1, MakeTabInputData(18),
                                     std::nullopt);
  const base::UnguessableToken token2 = handle_->CreateContextToken();
  handle_->StartTabContextUploadFlow(token2, MakeTabInputData(19),
                                     std::nullopt);
  FileInfo info1 = MakeTabFileInfo(token1, 18, 1801);
  FileInfo info2 = MakeTabFileInfo(token2, 19, 1901);
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(token1))
      .WillRepeatedly(testing::Return(&info1));
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(token2))
      .WillRepeatedly(testing::Return(&info2));

  handle_->MarkQuerySubmitted({}, std::nullopt);
  handle_->ClearSubmittedContextTokens();
  EXPECT_TRUE(handle_->DeleteFile(token1));
  EXPECT_TRUE(handle_->DeleteFile(token2));

  // Keep only `tab1` in the deselected map; `tab2` downgrades to non-deselected
  // pending removal.
  handle_->set_deselected_tabs_urls({{tab1, {url1, "Tab 18"}}});
  handle_->AddPendingDelayedTab(tab1, url1, "Tab 18");
  handle_->AddPendingDelayedTab(tab2, url2, "Tab 19");
  handle_->ClearFiles(/*query_submitted=*/false);

  EXPECT_TRUE(handle_->IsTabDeselected(tab1, url1, "Tab 18"));
  EXPECT_FALSE(handle_->GetTabContextState().deselected.contains(tab2));
  EXPECT_TRUE(handle_->IsTabDisplaced(tab2, url2));

  base::HistogramTester histogram_tester;
  const std::vector<lens::LensOverlayRequestId> removed =
      handle_->TakeRemovedContexts();
  ASSERT_EQ(1u, removed.size());
  EXPECT_EQ(1801u, removed[0].uuid());
  EXPECT_FALSE(handle_->IsTabDisplaced(tab2, url2));
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.RemovedContext.Reason",
      ContextualTasksRemovedContextReason::kUserDeselected, 1);
}

TEST_F(ContextualSearchSessionHandleTest,
       DeleteTabContext_BySessionId_RestoresDeselectionAndDefersNotify) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitWithFeatures(
      {contextual_tasks::kContextualTasksRearchitecture},
      {lens::features::kLensDeleteContextOnPageNavigation});

  // Submitted tab populated without URL/title backfills from
  // `DeleteTabContext(session_id, url, title)`.
  const SessionID tab1 = SessionID::FromSerializedValue(29);
  const GURL url1("https://example.com/29");
  const base::UnguessableToken token1 = base::UnguessableToken::Create();
  lens::LensOverlayRequestId req1;
  req1.set_uuid(2901);
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(_))
      .WillRepeatedly(testing::Return(nullptr));
  handle_->SetPersistedTabs({{tab1, {token1, req1}}});
  handle_->AddPendingDelayedTab(tab1, url1, "Title 29");
  handle_->SetRestoredTabs({MakeRestoredTab(url1.spec(), "Title 29", tab1)});

  std::vector<std::pair<size_t, size_t>> observed_counts;
  auto subscription = handle_->SubscribeTabContext(
      base::BindLambdaForTesting([&](const TabContextState& state) {
        observed_counts.emplace_back(state.attached.size(),
                                     state.restored.size());
      }));

  ASSERT_TRUE(handle_->DeleteTabContext(tab1, url1, "Title 29").has_value());
  EXPECT_THAT(observed_counts, testing::ElementsAre(std::make_pair(0u, 0u)));

  handle_->AddPendingDelayedTab(tab1, url1, "Title 29");
  handle_->ClearFiles(/*query_submitted=*/false);
  EXPECT_TRUE(handle_->IsTabDeselected(tab1, url1, "Title 29"));
  EXPECT_FALSE(
      handle_->IsTabDeselected(tab1, GURL("https://other.com/"), "Other"));

  // Restored-only tab backed by `submitted_context_tokens_` with null `tab_url`
  // restores deselection and reports `kUserDeselected` after cancel.
  const SessionID tab2 = SessionID::FromSerializedValue(30);
  const GURL url2("https://example.com/30");
  const base::UnguessableToken token2 = base::UnguessableToken::Create();
  FileInfo info2;
  info2.file_token = token2;
  info2.tab_session_id = tab2;
  lens::LensOverlayRequestId req2;
  req2.set_uuid(3001);
  info2.request_id = req2;
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(token2))
      .WillRepeatedly(testing::Return(&info2));
  handle_->SetSubmittedContextTokens({token2});
  handle_->SetRestoredTabs({MakeRestoredTab(url2.spec(), "Title 30", tab2)});
  ASSERT_TRUE(handle_->DeleteTabContext(tab2, url2, "Title 30").has_value());

  handle_->AddPendingDelayedTab(tab2, url2, "Title 30");
  handle_->ClearFiles(/*query_submitted=*/false);
  EXPECT_TRUE(handle_->IsTabDeselected(tab2, url2, "Title 30"));

  base::HistogramTester histogram_tester;
  const std::vector<lens::LensOverlayRequestId> removed =
      handle_->TakeRemovedContexts();
  ASSERT_EQ(2u, removed.size());
  EXPECT_THAT(std::vector<uint64_t>({removed[0].uuid(), removed[1].uuid()}),
              testing::UnorderedElementsAre(2901u, 3001u));
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.RemovedContext.Reason",
      ContextualTasksRemovedContextReason::kUserDeselected, 2);
}

TEST_F(ContextualSearchSessionHandleTest,
       OnTabClosedOrNavigated_DowngradesPendingDeselectionOnCloseOrNavigation) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitWithFeaturesAndParameters(
      {{omnibox::kContextManagementInComposebox,
        {{"enable_tab_deselection", "true"}}},
       {lens::features::kLensDeleteContextOnPageNavigation, {}}},
      {});
  EXPECT_CALL(*mock_controller_ptr_, StartFileUploadFlow(_, _, _))
      .Times(testing::AnyNumber());

  const SessionID tab1 = SessionID::FromSerializedValue(31);
  const SessionID tab2 = SessionID::FromSerializedValue(32);
  const SessionID tab3 = SessionID::FromSerializedValue(33);
  const GURL url1("https://example.com/31");
  const GURL url2("https://example.com/32");
  const GURL url3("https://example.com/33");
  const GURL other("https://other.com/away");

  const base::UnguessableToken t1 = handle_->CreateContextToken();
  const base::UnguessableToken t2 = handle_->CreateContextToken();
  const base::UnguessableToken t3 = handle_->CreateContextToken();
  handle_->StartTabContextUploadFlow(t1, MakeTabInputData(31), std::nullopt);
  handle_->StartTabContextUploadFlow(t2, MakeTabInputData(32), std::nullopt);
  handle_->StartTabContextUploadFlow(t3, MakeTabInputData(33), std::nullopt);
  FileInfo info1 = MakeTabFileInfo(t1, 31, 3101);
  FileInfo info2 = MakeTabFileInfo(t2, 32, 3201);
  FileInfo info3 = MakeTabFileInfo(t3, 33, 3301);
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(_))
      .WillRepeatedly(testing::Return(nullptr));
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(t1))
      .WillRepeatedly(testing::Return(&info1));
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(t2))
      .WillRepeatedly(testing::Return(&info2));
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(t3))
      .WillRepeatedly(testing::Return(&info3));

  handle_->MarkQuerySubmitted({}, std::nullopt);
  handle_->ClearSubmittedContextTokens();
  EXPECT_TRUE(handle_->DeleteFile(t1));
  EXPECT_TRUE(handle_->DeleteFile(t2));
  EXPECT_TRUE(handle_->DeleteFile(t3));

  // Deselected tab in `deselected` map navigated away -> downgraded.
  handle_->OnTabClosedOrNavigated(tab1, other, "Away");
  handle_->AddPendingDelayedTab(tab1, url1, "Tab 31");
  handle_->ClearFiles(/*query_submitted=*/false);
  EXPECT_FALSE(handle_->GetTabContextState().deselected.contains(tab1));

  // Re-attached tab navigated to equivalent #ref keeps deselection on cancel,
  // then closing while re-attached downgrades it.
  handle_->AddPendingDelayedTab(tab2, url2, "Tab 32");
  handle_->OnTabClosedOrNavigated(tab2, GURL("https://example.com/32#ref"), "");
  handle_->ClearFiles(/*query_submitted=*/false);
  EXPECT_TRUE(handle_->IsTabDeselected(tab2, url2, "Tab 32"));
  handle_->AddPendingDelayedTab(tab2, url2, "Tab 32");
  handle_->OnTabClosedOrNavigated(tab2, std::nullopt, std::nullopt);

  // Re-attached tab navigated to non-equivalent URL -> downgraded.
  handle_->AddPendingDelayedTab(tab3, url3, "Tab 33");
  handle_->OnTabClosedOrNavigated(tab3, other, "Away");
  handle_->AddPendingDelayedTab(tab3, url3, "Tab 33");
  handle_->ClearFiles(/*query_submitted=*/false);
  EXPECT_FALSE(handle_->GetTabContextState().deselected.contains(tab3));

  base::HistogramTester histogram_tester;
  const std::vector<lens::LensOverlayRequestId> removed =
      handle_->TakeRemovedContexts();
  EXPECT_EQ(3u, removed.size());
  histogram_tester.ExpectBucketCount(
      "ContextualTasks.RemovedContext.Reason",
      ContextualTasksRemovedContextReason::kUserDeselected, 0);
}

TEST_F(ContextualSearchSessionHandleTest,
       TakeRemovedContexts_DoesNotSuppressDeselectionForPendingCaptureOrDelay) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitWithFeaturesAndParameters(
      {{omnibox::kContextManagementInComposebox,
        {{"enable_tab_deselection", "true"}}}},
      {});
  EXPECT_CALL(*mock_controller_ptr_, StartFileUploadFlow(_, _, _))
      .Times(testing::AnyNumber());

  const GURL url1("https://example.com/46");
  const base::UnguessableToken submitted1 = handle_->CreateContextToken();
  handle_->StartTabContextUploadFlow(submitted1, MakeTabInputData(46),
                                     std::nullopt);
  FileInfo info1 = MakeTabFileInfo(submitted1, 46, 4601);
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(_))
      .WillRepeatedly(testing::Return(nullptr));
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(submitted1))
      .WillRepeatedly(testing::Return(&info1));
  handle_->MarkQuerySubmitted({}, std::nullopt);
  handle_->ClearSubmittedContextTokens();

  // Deselect submitted tab, re-attach with an in-flight capture, then call
  // `TakeRemovedContexts()` before capture completes: must still report old
  // `request_id` as removed because the capture is not uploaded.
  EXPECT_TRUE(handle_->DeleteFile(submitted1));
  const base::UnguessableToken capture_token = handle_->CreateContextToken();
  handle_->AttachTabPendingUpload(
      capture_token, SessionID::FromSerializedValue(46), url1, "Tab 46");
  handle_->RegisterPendingTabContextCapture(capture_token, base::DoNothing(),
                                            base::DoNothing());
  const std::vector<lens::LensOverlayRequestId> removed_during_capture =
      handle_->TakeRemovedContexts();
  ASSERT_EQ(1u, removed_during_capture.size());
  EXPECT_EQ(4601u, removed_during_capture[0].uuid());
  handle_->ClearFiles(/*query_submitted=*/true);
  EXPECT_TRUE(handle_->GetTabContextState().attached.empty());

  // Un-uploaded delayed tab on the same page also must not suppress removal
  // reporting for a prior deselected submitted tab.
  const base::UnguessableToken submitted2 = handle_->CreateContextToken();
  handle_->StartTabContextUploadFlow(submitted2, MakeTabInputData(47),
                                     std::nullopt);
  FileInfo info2 = MakeTabFileInfo(submitted2, 47, 4701);
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(submitted2))
      .WillRepeatedly(testing::Return(&info2));
  handle_->MarkQuerySubmitted({}, std::nullopt);
  handle_->ClearSubmittedContextTokens();

  EXPECT_TRUE(handle_->DeleteFile(submitted2));
  handle_->AddPendingDelayedTab(SessionID::FromSerializedValue(47),
                                GURL("https://example.com/47"), "Tab 47");
  const std::vector<lens::LensOverlayRequestId> removed_with_delayed =
      handle_->TakeRemovedContexts();
  ASSERT_EQ(1u, removed_with_delayed.size());
  EXPECT_EQ(4701u, removed_with_delayed[0].uuid());
}

// Deleting a re-attached pending tab after the tab closed or navigated away
// must not restore a stale prior deselection for the old URL.
TEST_F(ContextualSearchSessionHandleTest,
       DeleteFile_InvalidTabDoesNotRestoreStalePendingDeselection) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitWithFeaturesAndParameters(
      {{omnibox::kContextManagementInComposebox,
        {{"enable_tab_deselection", "true"}}}},
      {lens::features::kLensDeleteContextOnPageNavigation});

  auto mock_validator = std::make_unique<testing::NiceMock<MockTabValidator>>();
  MockTabValidator* validator_ptr = mock_validator.get();
  auto mock_controller = std::make_unique<
      testing::NiceMock<MockContextualSearchContextController>>();
  MockContextualSearchContextController* controller_ptr = mock_controller.get();
  auto local_service = std::make_unique<ContextualSearchService>(
      nullptr, nullptr, nullptr, nullptr, version_info::Channel::UNKNOWN, "",
      std::move(mock_validator), base::DoNothing());
  auto local_handle = local_service->CreateSessionForTesting(
      std::move(mock_controller), nullptr);
  local_handle->CheckSearchContentSharingSettings(&prefs_);

  const SessionID tab_id = SessionID::FromSerializedValue(50);
  const GURL url("https://example.com/50");
  const base::UnguessableToken token1 = local_handle->CreateContextToken();
  local_handle->StartTabContextUploadFlow(token1, MakeTabInputData(50),
                                          std::nullopt);
  FileInfo info1 = MakeTabFileInfo(token1, 50, 5001, url, "Tab 50");
  ON_CALL(*controller_ptr, GetFileInfo(token1))
      .WillByDefault(testing::Return(&info1));
  local_handle->MarkQuerySubmitted({}, std::nullopt);
  local_handle->ClearSubmittedContextTokens();
  EXPECT_TRUE(local_handle->DeleteFile(token1));
  EXPECT_TRUE(local_handle->GetTabContextState().deselected.contains(tab_id));

  const base::UnguessableToken token2 = local_handle->CreateContextToken();
  local_handle->StartTabContextUploadFlow(token2, MakeTabInputData(50),
                                          std::nullopt);
  FileInfo info2 = MakeTabFileInfo(token2, 50, 5002, url, "Tab 50");
  ON_CALL(*controller_ptr, GetFileInfo(token2))
      .WillByDefault(testing::Return(&info2));
  ON_CALL(*controller_ptr, DeleteFile(token2))
      .WillByDefault(testing::Return(true));
  EXPECT_CALL(*validator_ptr, IsTabValidAndPointingToUrl(testing::Ref(info2)))
      .WillRepeatedly(testing::Return(false));

  EXPECT_TRUE(local_handle->DeleteFile(token2));
  EXPECT_FALSE(local_handle->GetTabContextState().deselected.contains(tab_id));
}

// Restoring a pending-removal deselection whose submitted entry lacked a valid
// URL falls back to the cancelled pending tab's URL and title.
TEST_F(ContextualSearchSessionHandleTest,
       RestoreDeselection_FallsBackToCancelledUrlWhenSubmittedUrlInvalid) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitAndEnableFeatureWithParameters(
      omnibox::kContextManagementInComposebox,
      {{"enable_tab_deselection", "true"}});
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(_))
      .WillRepeatedly(testing::Return(nullptr));

  const SessionID tab_id = SessionID::FromSerializedValue(51);
  const GURL url("https://example.com/51");
  const base::UnguessableToken persisted_token =
      base::UnguessableToken::Create();
  lens::LensOverlayRequestId req;
  req.set_uuid(5101);
  handle_->SetPersistedTabs({{tab_id, {persisted_token, req}}});
  ASSERT_TRUE(handle_->DeleteTabContext(tab_id, GURL(), "").has_value());

  handle_->AddPendingDelayedTab(tab_id, url, "Tab 51");
  handle_->ClearFiles(/*query_submitted=*/false);
  EXPECT_TRUE(handle_->IsTabDeselected(tab_id, url, "Tab 51"));
}

TEST_F(ContextualSearchSessionHandleTest,
       MarkQuerySubmitted_PreservesAttachOrderWhenDelayedTabsUploadOutOfOrder) {
  EXPECT_CALL(*mock_controller_ptr_, StartFileUploadFlow(_, _, _))
      .Times(testing::AnyNumber());

  handle_->AddPendingDelayedTab(SessionID::FromSerializedValue(20),
                                GURL("https://example.com/20"), "Tab 20");
  const base::UnguessableToken token10 = handle_->CreateContextToken();
  handle_->StartTabContextUploadFlow(token10, MakeTabInputData(10),
                                     std::nullopt);
  const base::UnguessableToken token20 = handle_->CreateContextToken();
  handle_->StartTabContextUploadFlow(token20, MakeTabInputData(20),
                                     std::nullopt);

  FileInfo info10 = MakeTabFileInfo(token10, 10, 1001);
  FileInfo info20 = MakeTabFileInfo(token20, 20, 2001);
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(token10))
      .WillRepeatedly(testing::Return(&info10));
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(token20))
      .WillRepeatedly(testing::Return(&info20));

  handle_->MarkQuerySubmitted({}, std::nullopt);

  const auto& attached = handle_->GetTabContextState().attached;
  ASSERT_EQ(2u, attached.size());
  EXPECT_EQ(SessionID::FromSerializedValue(20), attached[0].tab_id);
  EXPECT_TRUE(attached[0].submitted);
  EXPECT_EQ(SessionID::FromSerializedValue(10), attached[1].tab_id);
  EXPECT_TRUE(attached[1].submitted);
}

TEST_F(ContextualSearchSessionHandleTest,
       MarkQuerySubmitted_SameTurnDuplicateUploadKeepsNewerToken) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitAndEnableFeature(
      lens::features::kLensDeleteContextOnPageNavigation);
  EXPECT_CALL(*mock_controller_ptr_, StartFileUploadFlow(_, _, _))
      .Times(testing::AnyNumber());

  const GURL url_old("https://example.com/old");
  const GURL url_new("https://example.com/new");
  const base::UnguessableToken token_old = handle_->CreateContextToken();
  auto input_old = MakeTabInputData(21);
  input_old->page_url = url_old;
  handle_->StartTabContextUploadFlow(token_old, std::move(input_old),
                                     std::nullopt);

  const base::UnguessableToken token_new = handle_->CreateContextToken();
  auto input_new = MakeTabInputData(21);
  input_new->page_url = url_new;
  handle_->StartTabContextUploadFlow(token_new, std::move(input_new),
                                     std::nullopt);

  FileInfo info_old = MakeTabFileInfo(token_old, 21, 2101, url_old, "Old");
  FileInfo info_new = MakeTabFileInfo(token_new, 21, 2102, url_new, "New");
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(token_old))
      .WillRepeatedly(testing::Return(&info_old));
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(token_new))
      .WillRepeatedly(testing::Return(&info_new));

  handle_->MarkQuerySubmitted({}, std::nullopt);

  const auto& attached = handle_->GetTabContextState().attached;
  ASSERT_EQ(1u, attached.size());
  EXPECT_EQ(token_new, attached[0].context_token);
  EXPECT_EQ(url_new, attached[0].url);
  EXPECT_TRUE(handle_->TakeRemovedContexts().empty());
}

TEST_F(ContextualSearchSessionHandleTest,
       MarkQuerySubmitted_CrossUrlReplacementRetainsPriorForTwoPassRemoval) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitAndEnableFeature(
      lens::features::kLensDeleteContextOnPageNavigation);
  EXPECT_CALL(*mock_controller_ptr_, StartFileUploadFlow(_, _, _))
      .Times(testing::AnyNumber());

  const SessionID tab_id = SessionID::FromSerializedValue(22);
  const GURL url1("https://example.com/22-a");
  const GURL url2("https://example.com/22-b");

  const base::UnguessableToken token1 = handle_->CreateContextToken();
  auto input1 = MakeTabInputData(22);
  input1->page_url = url1;
  input1->page_title = "Old Page";
  handle_->StartTabContextUploadFlow(token1, std::move(input1), std::nullopt);
  FileInfo info1 = MakeTabFileInfo(token1, 22, 2201, url1, "Old Page");
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(token1))
      .WillRepeatedly(testing::Return(&info1));

  handle_->MarkQuerySubmitted({}, std::nullopt);
  handle_->ClearSubmittedContextTokens();

  // Same-URL implicit re-upload inherits `uploaded == true` and does not
  // retain `token1` as displaced.
  const base::UnguessableToken token_same = handle_->CreateContextToken();
  auto input_same = MakeTabInputData(22, /*is_implicit_upload=*/true);
  input_same->page_url = GURL("https://example.com/22-a#frag");
  input_same->page_title = "";
  handle_->StartTabContextUploadFlow(token_same, std::move(input_same),
                                     std::nullopt);
  FileInfo info_same = MakeTabFileInfo(
      token_same, 22, 2202, GURL("https://example.com/22-a#frag"), "",
      /*is_implicit_upload=*/true);
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(token_same))
      .WillRepeatedly(testing::Return(&info_same));
  handle_->MarkQuerySubmitted({}, std::nullopt);
  handle_->ClearSubmittedContextTokens();

  ASSERT_EQ(1u, handle_->GetTabContextState().attached.size());
  EXPECT_TRUE(handle_->GetTabContextState().attached[0].uploaded);
  EXPECT_EQ("Old Page", handle_->GetTabContextState().attached[0].title);
  EXPECT_FALSE(handle_->IsTabDisplaced(tab_id, url1));

  // Cross-URL implicit re-upload promoted without calling
  // `TakeRemovedContexts()` first must not inherit old title or `uploaded`,
  // and must retain `token_same` for two-pass removal.
  const base::UnguessableToken token2 = handle_->CreateContextToken();
  auto input2 = MakeTabInputData(22, /*is_implicit_upload=*/true);
  input2->page_url = url2;
  input2->page_title = "";
  handle_->StartTabContextUploadFlow(token2, std::move(input2), std::nullopt);
  FileInfo info2 = MakeTabFileInfo(token2, 22, 2203, url2, "",
                                   /*is_implicit_upload=*/true);
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(token2))
      .WillRepeatedly(testing::Return(&info2));
  handle_->MarkQuerySubmitted({}, std::nullopt);

  const auto& attached = handle_->GetTabContextState().attached;
  ASSERT_EQ(1u, attached.size());
  EXPECT_EQ(token2, attached[0].context_token);
  EXPECT_TRUE(attached[0].submitted);
  EXPECT_FALSE(attached[0].uploaded);
  EXPECT_TRUE(attached[0].title.empty());
  EXPECT_TRUE(handle_->IsTabDisplaced(tab_id, url1));

  base::HistogramTester histogram_tester;
  const std::vector<lens::LensOverlayRequestId> removed =
      handle_->TakeRemovedContexts();
  ASSERT_EQ(1u, removed.size());
  EXPECT_EQ(2202u, removed[0].uuid());
  EXPECT_TRUE(info_same.is_superceded);
  EXPECT_FALSE(info2.is_superceded);
  ASSERT_EQ(1u, handle_->GetPersistedTabs().size());
  EXPECT_EQ(token2, handle_->GetPersistedTabs().at(tab_id).first);
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.RemovedContext.Reason",
      ContextualTasksRemovedContextReason::kBrowserTabNavigated, 1);
}

TEST_F(ContextualSearchSessionHandleTest,
       MarkQuerySubmitted_CrossUrlDoesNotRetainPreviousWhenFlagDisabled) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitWithFeaturesAndParameters(
      {{omnibox::kContextManagementInComposebox,
        {{"enable_tab_deselection", "true"}}}},
      {lens::features::kLensDeleteContextOnPageNavigation});
  EXPECT_CALL(*mock_controller_ptr_, StartFileUploadFlow(_, _, _))
      .Times(testing::AnyNumber());

  const SessionID tab_id = SessionID::FromSerializedValue(23);
  const GURL url1("https://example.com/23-a");
  const GURL url2("https://example.com/23-b");

  const base::UnguessableToken token1 = handle_->CreateContextToken();
  auto input1 = MakeTabInputData(23);
  input1->page_url = url1;
  handle_->StartTabContextUploadFlow(token1, std::move(input1), std::nullopt);
  FileInfo info1 = MakeTabFileInfo(token1, 23, 2301, url1, "A");
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(token1))
      .WillRepeatedly(testing::Return(&info1));
  handle_->MarkQuerySubmitted({}, std::nullopt);
  handle_->ClearSubmittedContextTokens();

  const base::UnguessableToken token2 = handle_->CreateContextToken();
  auto input2 = MakeTabInputData(23);
  input2->page_url = url2;
  handle_->StartTabContextUploadFlow(token2, std::move(input2), std::nullopt);
  FileInfo info2 = MakeTabFileInfo(token2, 23, 2302, url2, "B");
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(token2))
      .WillRepeatedly(testing::Return(&info2));
  handle_->MarkQuerySubmitted({}, std::nullopt);
  handle_->ClearSubmittedContextTokens();

  EXPECT_FALSE(handle_->IsTabDisplaced(tab_id, url1));
  EXPECT_TRUE(handle_->DeleteFile(token2));
  const std::vector<lens::LensOverlayRequestId> removed =
      handle_->TakeRemovedContexts();
  ASSERT_EQ(1u, removed.size());
  EXPECT_EQ(2302u, removed[0].uuid());
}

TEST_F(ContextualSearchSessionHandleTest,
       ClearFilesSubmitted_DropsUnpromotedPendingTabShadowingSubmittedTab) {
  EXPECT_CALL(*mock_controller_ptr_, StartFileUploadFlow(_, _, _))
      .Times(testing::AnyNumber());

  const base::UnguessableToken token1 = handle_->CreateContextToken();
  handle_->StartTabContextUploadFlow(token1, MakeTabInputData(24),
                                     std::nullopt);
  FileInfo info1 = MakeTabFileInfo(token1, 24, 2401);
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(_))
      .WillRepeatedly(testing::Return(nullptr));
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(token1))
      .WillRepeatedly(testing::Return(&info1));
  handle_->MarkQuerySubmitted({}, std::nullopt);
  handle_->ClearSubmittedContextTokens();

  // Stage an un-uploaded `AttachTabPendingUpload()` whose capture has no
  // `FileInfo` at submit time: submitting must drop it and restore `token1`.
  const base::UnguessableToken token2 = handle_->CreateContextToken();
  handle_->AttachTabPendingUpload(token2, SessionID::FromSerializedValue(24),
                                  GURL("https://example.com/24-b"), "Pending");
  handle_->MarkQuerySubmitted({}, std::nullopt);

  const auto& attached = handle_->GetTabContextState().attached;
  ASSERT_EQ(1u, attached.size());
  EXPECT_EQ(token1, attached[0].context_token);
  EXPECT_TRUE(attached[0].submitted);
}

TEST_F(ContextualSearchSessionHandleTest,
       ClearFilesSubmitted_DropsCancelledCaptureAndSupersededPendingTabs) {
  base::test::ScopedFeatureList local_feature_list;
  local_feature_list.InitWithFeaturesAndParameters(
      {{omnibox::kContextManagementInComposebox,
        {{"enable_tab_deselection", "true"}}}},
      {});
  EXPECT_CALL(*mock_controller_ptr_, StartFileUploadFlow(_, _, _))
      .Times(testing::AnyNumber());

  // Submitting with an in-flight pending capture drops it from `attached`,
  // cancels the capture, and restores prior deselection.
  const SessionID tab1 = SessionID::FromSerializedValue(44);
  const GURL url1("https://example.com/44");
  const base::UnguessableToken submitted1 = handle_->CreateContextToken();
  handle_->StartTabContextUploadFlow(submitted1, MakeTabInputData(44),
                                     std::nullopt);
  FileInfo info1 = MakeTabFileInfo(submitted1, 44, 4401);
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(_))
      .WillRepeatedly(testing::Return(nullptr));
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(submitted1))
      .WillRepeatedly(testing::Return(&info1));
  handle_->MarkQuerySubmitted({}, std::nullopt);
  handle_->ClearSubmittedContextTokens();

  EXPECT_TRUE(handle_->DeleteFile(submitted1));
  const base::UnguessableToken capture_token = handle_->CreateContextToken();
  handle_->AttachTabPendingUpload(capture_token, tab1, url1, "Tab 44");
  bool capture_cancelled = false;
  handle_->RegisterPendingTabContextCapture(
      capture_token,
      base::BindLambdaForTesting([&]() { capture_cancelled = true; }),
      base::DoNothing());
  handle_->MarkQuerySubmitted({}, std::nullopt);

  EXPECT_TRUE(capture_cancelled);
  EXPECT_TRUE(handle_->GetTabContextState().attached.empty());
  EXPECT_TRUE(handle_->IsTabDeselected(tab1, url1, "Tab 44"));

  // Submitting with a standalone superseded pending tab drops it from
  // `attached`.
  const base::UnguessableToken superseded_token = handle_->CreateContextToken();
  handle_->StartTabContextUploadFlow(superseded_token, MakeTabInputData(45),
                                     std::nullopt);
  FileInfo superseded_info = MakeTabFileInfo(superseded_token, 45, 4501);
  superseded_info.is_superceded = true;
  EXPECT_CALL(*mock_controller_ptr_, GetFileInfo(superseded_token))
      .WillRepeatedly(testing::Return(&superseded_info));
  handle_->MarkQuerySubmitted({}, std::nullopt);

  EXPECT_TRUE(handle_->GetTabContextState().attached.empty());
}

}  // namespace contextual_search
