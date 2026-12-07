// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/enterprise/connectors/core/cloud_content_scanning/clipboard_request_handler.h"

#include "base/run_loop.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/enterprise/connectors/analysis/content_analysis_info.h"
#include "chrome/browser/enterprise/connectors/common.h"
#include "chrome/browser/enterprise/connectors/reporting/reporting_event_router_factory.h"
#include "chrome/browser/enterprise/connectors/test/deep_scanning_test_utils.h"
#include "chrome/browser/safe_browsing/cloud_content_scanning/cloud_binary_upload_service.h"
#include "chrome/browser/safe_browsing/cloud_content_scanning/cloud_binary_upload_service_factory.h"
#include "chrome/browser/safe_browsing/cloud_content_scanning/deep_scanning_utils.h"
#include "chrome/browser/safe_browsing/cloud_content_scanning/test_binary_upload_service.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/base/testing_profile_manager.h"
#include "components/enterprise/common/proto/synced/browser_events.pb.h"
#include "components/enterprise/connectors/core/analysis_settings.h"
#include "components/enterprise/connectors/core/common.h"
#include "components/policy/core/common/cloud/realtime_reporting_job_configuration.h"
#include "components/safe_browsing/core/common/features.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace enterprise_connectors {

namespace {

constexpr char kAnalysisUrl[] = "https://scan.com/";
constexpr char kUrl[] = "https://bar.com/";
constexpr char kSourceUrl[] = "https://baz.com/";
constexpr char kSourceEmail[] = "test-user@gmail.com";
constexpr char kTabTitle[] = "tab_title";
constexpr char kMessage[] = "message";
constexpr char16_t kJustification[] = u"justification";
constexpr size_t kMaxSize = 1000;

std::string CreateTestData(size_t size) {
  return std::string(size, 'a');
}

ContentAnalysisResponse::Result CreateResult(
    ContentAnalysisResponse::Result::TriggeredRule::Action action) {
  ContentAnalysisResponse::Result result;
  result.set_tag("dlp");
  result.set_status(ContentAnalysisResponse::Result::SUCCESS);

  if (action !=
      ContentAnalysisResponse::Result::TriggeredRule::ACTION_UNSPECIFIED) {
    auto* rule = result.add_triggered_rules();
    rule->set_rule_name("clipboard_rule_name");
    rule->set_action(action);

    auto* message = rule->mutable_custom_rule_message();
    message->add_message_segments()->set_text(kMessage);
  }
  return result;
}

ContentMetaData::CopiedTextSource GetSource() {
  ContentMetaData::CopiedTextSource source;
  source.set_url(kSourceUrl);
  return source;
}

class TestContentAnalysisInfo : public ContentAnalysisInfo {
 public:
  explicit TestContentAnalysisInfo(AnalysisSettings settings)
      : settings_(std::move(settings)) {}

  const AnalysisSettings& settings() const override { return settings_; }

  signin::IdentityManager* identity_manager() const override { return nullptr; }

  int user_action_requests_count() const override { return 1; }

  std::string tab_title() const override { return kTabTitle; }

  std::string user_action_id() const override { return "action_id"; }

  std::string email() const override { return "test@user.com"; }

  const GURL& url() const override { return tab_url_; }

  const GURL& tab_url() const override { return tab_url_; }

  ContentAnalysisRequest::Reason reason() const override {
    return ContentAnalysisRequest::PRINT_PREVIEW_PRINT;
  }

  google::protobuf::RepeatedPtrField<safe_browsing::ReferrerChainEntry>
  referrer_chain() const override {
    return google::protobuf::RepeatedPtrField<
        safe_browsing::ReferrerChainEntry>();
  }

  google::protobuf::RepeatedPtrField<std::string> frame_url_chain()
      const override {
    return {};
  }

  content::WebContents* web_contents() const override { return nullptr; }

 private:
  GURL tab_url_{kUrl};
  AnalysisSettings settings_;
};

class ClipboardRequestHandlerTest : public testing::Test {
 public:
  ClipboardRequestHandlerTest()
      : profile_manager_(TestingBrowserProcess::GetGlobal()) {
    EXPECT_TRUE(profile_manager_.SetUp());
    profile_ = profile_manager_.CreateTestingProfile("test-user-1");
  }

  void SetUp() override {
    scoped_feature_list_.InitAndEnableFeature(
        safe_browsing::kEnhancedFieldsForSecOps);
    helper_ = std::make_unique<test::EventReportValidatorHelper>(profile_);

    ContentAnalysisResponse response;
    *response.add_results() =
        CreateResult(ContentAnalysisResponse::Result::TriggeredRule::BLOCK);
    binary_upload_service_.SetResponse(
        enterprise_connectors::ScanRequestUploadResult::kSuccess,
        std::move(response));
  }

  AnalysisSettings cloud_settings() {
    CloudAnalysisSettings cloud_analysis_settings;
    cloud_analysis_settings.analysis_url = GURL(kAnalysisUrl);
    cloud_analysis_settings.dm_token = "dm_token";
    cloud_analysis_settings.max_file_size = kMaxSize;

    TagSettings tag_settings;
    tag_settings.requires_justification = true;

    AnalysisSettings settings;
    settings.cloud_or_local_settings =
        CloudOrLocalAnalysisSettings(std::move(cloud_analysis_settings));
    settings.tags = {{"dlp", tag_settings}};
    settings.block_until_verdict = BlockUntilVerdict::kBlock;

    return settings;
  }

 protected:
  content::BrowserTaskEnvironment task_environment_;
  TestingProfileManager profile_manager_;
  raw_ptr<TestingProfile> profile_;
  std::unique_ptr<test::EventReportValidatorHelper> helper_;
  safe_browsing::TestBinaryUploadService binary_upload_service_;
  base::test::ScopedFeatureList scoped_feature_list_;
};

}  // namespace

TEST_F(ClipboardRequestHandlerTest, Text) {
  TestContentAnalysisInfo info(cloud_settings());

  auto handler = ClipboardRequestHandler::Create(
      &info, &binary_upload_service_,
      ReportingEventRouterFactory::GetForBrowserContext(profile_.get()),
      GURL(kUrl), ui::ClipboardFormatType::PlainTextType(),
      DeepScanAccessPoint::PASTE, GetSource(), kSourceEmail,
      kContentTransferMethodFilePaste, CreateTestData(kMaxSize),
      base::BindOnce([](RequestHandlerResult result) {
        EXPECT_EQ(result.final_result, FinalContentAnalysisResult::FAILURE);
        EXPECT_EQ(result.complies, false);
        EXPECT_EQ(result.custom_rule_message.message_segments_size(), 1);
        EXPECT_EQ(result.custom_rule_message.message_segments(0).text(),
                  kMessage);
        EXPECT_EQ(result.tag, "dlp");
      }),
      base::BindRepeating(&GetBrowserPolicyConnector));

  base::RunLoop run_loop;
  auto validator = helper_->CreateValidator();
  validator.SetDoneClosure(run_loop.QuitClosure());

  chrome::cros::reporting::proto::DlpSensitiveDataEvent expected_event;

  expected_event.set_url(kUrl);
  expected_event.set_tab_url(kUrl);
  expected_event.set_source(kSourceUrl);
  expected_event.set_destination(kUrl);
  expected_event.set_file_name("Text data");
  expected_event.set_content_type("text/plain");
  expected_event.set_content_size(kMaxSize);
  expected_event.set_scan_id("");
  expected_event.set_event_result(
      chrome::cros::reporting::proto::EventResult::EVENT_RESULT_BLOCKED);
  expected_event.set_clicked_through(false);
  expected_event.set_content_transfer_method(
      chrome::cros::reporting::proto::CONTENT_TRANSFER_METHOD_FILE_PASTE);
  expected_event.set_source_web_app_signed_in_account(kSourceEmail);
  expected_event.set_trigger(chrome::cros::reporting::proto::
                                 DataTransferEventTrigger::WEB_CONTENT_UPLOAD);

  chrome::cros::reporting::proto::TriggeredRuleInfo triggered_rule;
  triggered_rule.set_action(
      chrome::cros::reporting::proto::TriggeredRuleInfo::BLOCK);
  triggered_rule.set_rule_name("clipboard_rule_name");

  *expected_event.add_triggered_rule_info() = triggered_rule;

  expected_event.set_profile_identifier(profile_->GetPath().AsUTF8Unsafe());
  expected_event.set_profile_user_name("test-user@chromium.org");

  validator.ExpectSensitiveDataEvent(std::move(expected_event));

  EXPECT_TRUE(handler->UploadData());
  run_loop.Run();

  base::RunLoop run_loop_bypass;
  auto validator_bypass = helper_->CreateValidator();
  validator_bypass.SetDoneClosure(run_loop_bypass.QuitClosure());

  chrome::cros::reporting::proto::DlpSensitiveDataEvent expected_bypass_event;

  expected_bypass_event.set_url(kUrl);
  expected_bypass_event.set_tab_url(kUrl);
  expected_bypass_event.set_source(kSourceUrl);
  expected_bypass_event.set_destination(kUrl);
  expected_bypass_event.set_file_name("Text data");
  expected_bypass_event.set_content_type("text/plain");
  expected_bypass_event.set_content_size(kMaxSize);
  expected_bypass_event.set_scan_id("");
  expected_bypass_event.set_event_result(
      chrome::cros::reporting::proto::EventResult::EVENT_RESULT_BYPASSED);
  expected_bypass_event.set_clicked_through(true);
  expected_bypass_event.set_trigger(
      chrome::cros::reporting::proto::DataTransferEventTrigger::
          WEB_CONTENT_UPLOAD);
  expected_bypass_event.set_user_justification("justification");

  chrome::cros::reporting::proto::TriggeredRuleInfo triggered_bypass_rule;
  triggered_bypass_rule.set_action(
      chrome::cros::reporting::proto::TriggeredRuleInfo::BLOCK);
  triggered_bypass_rule.set_rule_name("clipboard_rule_name");
  *expected_bypass_event.add_triggered_rule_info() = triggered_bypass_rule;
  expected_bypass_event.set_content_transfer_method(
      chrome::cros::reporting::proto::CONTENT_TRANSFER_METHOD_FILE_PASTE);

  expected_bypass_event.set_profile_identifier(
      profile_->GetPath().AsUTF8Unsafe());
  expected_bypass_event.set_profile_user_name("test-user@chromium.org");

  validator_bypass.ExpectSensitiveDataEvent(std::move(expected_bypass_event));
  handler->ReportWarningBypass(kJustification);
  run_loop_bypass.Run();
}

TEST_F(ClipboardRequestHandlerTest, CopyText) {
  TestContentAnalysisInfo info(cloud_settings());

  auto handler = ClipboardRequestHandler::Create(
      &info, &binary_upload_service_,
      ReportingEventRouterFactory::GetForBrowserContext(profile_.get()),
      GURL(kUrl), ui::ClipboardFormatType::PlainTextType(),
      DeepScanAccessPoint::COPY, GetSource(), kSourceEmail,
      kContentTransferMethodClipboardCopy, CreateTestData(kMaxSize),
      base::BindOnce([](RequestHandlerResult result) {
        EXPECT_EQ(result.final_result, FinalContentAnalysisResult::FAILURE);
        EXPECT_EQ(result.complies, false);
        EXPECT_EQ(result.custom_rule_message.message_segments_size(), 1);
        EXPECT_EQ(result.custom_rule_message.message_segments(0).text(),
                  kMessage);
        EXPECT_EQ(result.tag, "dlp");
      }),
      base::BindRepeating(&GetBrowserPolicyConnector));

  base::RunLoop run_loop;
  auto validator = helper_->CreateValidator();
  validator.SetDoneClosure(run_loop.QuitClosure());

  chrome::cros::reporting::proto::DlpSensitiveDataEvent expected_event;

  expected_event.set_url(kUrl);
  expected_event.set_tab_url(kUrl);
  expected_event.set_source(kSourceUrl);
  expected_event.set_destination(kUrl);
  expected_event.set_file_name("Text data");
  expected_event.set_content_type("text/plain");
  expected_event.set_content_size(kMaxSize);
  expected_event.set_scan_id("");
  expected_event.set_event_result(
      chrome::cros::reporting::proto::EventResult::EVENT_RESULT_BLOCKED);
  expected_event.set_clicked_through(false);
  expected_event.set_content_transfer_method(
      chrome::cros::reporting::proto::CONTENT_TRANSFER_METHOD_CLIPBOARD_COPY);
  expected_event.set_source_web_app_signed_in_account(kSourceEmail);
  expected_event.set_trigger(
      chrome::cros::reporting::proto::DataTransferEventTrigger::CLIPBOARD_COPY);

  chrome::cros::reporting::proto::TriggeredRuleInfo triggered_rule;
  triggered_rule.set_action(
      chrome::cros::reporting::proto::TriggeredRuleInfo::BLOCK);
  triggered_rule.set_rule_name("clipboard_rule_name");

  *expected_event.add_triggered_rule_info() = triggered_rule;

  expected_event.set_profile_identifier(profile_->GetPath().AsUTF8Unsafe());
  expected_event.set_profile_user_name("test-user@chromium.org");

  validator.ExpectSensitiveDataEvent(std::move(expected_event));

  EXPECT_TRUE(handler->UploadData());
  run_loop.Run();

  base::RunLoop run_loop_bypass;
  auto validator_bypass = helper_->CreateValidator();
  validator_bypass.SetDoneClosure(run_loop_bypass.QuitClosure());

  chrome::cros::reporting::proto::DlpSensitiveDataEvent expected_bypass_event;

  expected_bypass_event.set_url(kUrl);
  expected_bypass_event.set_tab_url(kUrl);
  expected_bypass_event.set_source(kSourceUrl);
  expected_bypass_event.set_destination(kUrl);
  expected_bypass_event.set_file_name("Text data");
  expected_bypass_event.set_content_type("text/plain");
  expected_bypass_event.set_content_size(kMaxSize);
  expected_bypass_event.set_scan_id("");
  expected_bypass_event.set_event_result(
      chrome::cros::reporting::proto::EventResult::EVENT_RESULT_BYPASSED);
  expected_bypass_event.set_clicked_through(true);
  expected_bypass_event.set_trigger(
      chrome::cros::reporting::proto::DataTransferEventTrigger::CLIPBOARD_COPY);
  expected_bypass_event.set_user_justification("justification");

  chrome::cros::reporting::proto::TriggeredRuleInfo triggered_bypass_rule;
  triggered_bypass_rule.set_action(
      chrome::cros::reporting::proto::TriggeredRuleInfo::BLOCK);
  triggered_bypass_rule.set_rule_name("clipboard_rule_name");
  *expected_bypass_event.add_triggered_rule_info() = triggered_bypass_rule;
  expected_bypass_event.set_content_transfer_method(
      chrome::cros::reporting::proto::CONTENT_TRANSFER_METHOD_CLIPBOARD_COPY);

  expected_bypass_event.set_profile_identifier(
      profile_->GetPath().AsUTF8Unsafe());
  expected_bypass_event.set_profile_user_name("test-user@chromium.org");

  validator_bypass.ExpectSensitiveDataEvent(std::move(expected_bypass_event));
  handler->ReportWarningBypass(kJustification);
  run_loop_bypass.Run();
}

TEST_F(ClipboardRequestHandlerTest, Image) {
  TestContentAnalysisInfo info(cloud_settings());

  auto handler = ClipboardRequestHandler::Create(
      &info, &binary_upload_service_,
      ReportingEventRouterFactory::GetForBrowserContext(profile_.get()),
      GURL(kUrl), ui::ClipboardFormatType::PngType(),
      DeepScanAccessPoint::DRAG_AND_DROP, GetSource(), kSourceEmail,
      kContentTransferMethodFilePaste, CreateTestData(kMaxSize),
      base::BindOnce([](RequestHandlerResult result) {
        EXPECT_EQ(result.final_result, FinalContentAnalysisResult::FAILURE);
        EXPECT_EQ(result.complies, false);
        EXPECT_EQ(result.custom_rule_message.message_segments_size(), 1);
        EXPECT_EQ(result.custom_rule_message.message_segments(0).text(),
                  kMessage);
        EXPECT_EQ(result.tag, "dlp");
      }),
      base::BindRepeating(&GetBrowserPolicyConnector));

  base::RunLoop run_loop;
  auto validator = helper_->CreateValidator();
  validator.SetDoneClosure(run_loop.QuitClosure());

  chrome::cros::reporting::proto::DlpSensitiveDataEvent expected_event;

  expected_event.set_url(kUrl);
  expected_event.set_tab_url(kUrl);
  expected_event.set_source(kSourceUrl);
  expected_event.set_destination(kUrl);
  expected_event.set_file_name("Image data");
  expected_event.set_content_type("image/png");
  expected_event.set_content_size(kMaxSize);
  expected_event.set_scan_id("");
  expected_event.set_event_result(
      chrome::cros::reporting::proto::EventResult::EVENT_RESULT_BLOCKED);
  expected_event.set_clicked_through(false);
  expected_event.set_content_transfer_method(
      chrome::cros::reporting::proto::CONTENT_TRANSFER_METHOD_FILE_PASTE);
  expected_event.set_source_web_app_signed_in_account(kSourceEmail);
  expected_event.set_trigger(chrome::cros::reporting::proto::
                                 DataTransferEventTrigger::WEB_CONTENT_UPLOAD);

  chrome::cros::reporting::proto::TriggeredRuleInfo triggered_rule;
  triggered_rule.set_action(
      chrome::cros::reporting::proto::TriggeredRuleInfo::BLOCK);
  triggered_rule.set_rule_name("clipboard_rule_name");

  *expected_event.add_triggered_rule_info() = triggered_rule;

  expected_event.set_profile_identifier(profile_->GetPath().AsUTF8Unsafe());
  expected_event.set_profile_user_name("test-user@chromium.org");

  validator.ExpectSensitiveDataEvent(std::move(expected_event));

  EXPECT_TRUE(handler->UploadData());
  run_loop.Run();

  base::RunLoop run_loop_bypass;
  auto validator_bypass = helper_->CreateValidator();
  validator_bypass.SetDoneClosure(run_loop_bypass.QuitClosure());

  chrome::cros::reporting::proto::DlpSensitiveDataEvent expected_bypass_event;

  expected_bypass_event.set_url(kUrl);
  expected_bypass_event.set_tab_url(kUrl);
  expected_bypass_event.set_source(kSourceUrl);
  expected_bypass_event.set_destination(kUrl);
  expected_bypass_event.set_file_name("Image data");
  expected_bypass_event.set_content_type("image/png");
  expected_bypass_event.set_content_size(kMaxSize);
  expected_bypass_event.set_scan_id("");
  expected_bypass_event.set_event_result(
      chrome::cros::reporting::proto::EventResult::EVENT_RESULT_BYPASSED);
  expected_bypass_event.set_clicked_through(true);
  expected_bypass_event.set_trigger(
      chrome::cros::reporting::proto::DataTransferEventTrigger::
          WEB_CONTENT_UPLOAD);
  expected_bypass_event.set_user_justification("justification");

  chrome::cros::reporting::proto::TriggeredRuleInfo triggered_bypass_rule;
  triggered_bypass_rule.set_action(
      chrome::cros::reporting::proto::TriggeredRuleInfo::BLOCK);
  triggered_bypass_rule.set_rule_name("clipboard_rule_name");
  *expected_bypass_event.add_triggered_rule_info() = triggered_bypass_rule;
  expected_bypass_event.set_content_transfer_method(
      chrome::cros::reporting::proto::CONTENT_TRANSFER_METHOD_FILE_PASTE);

  expected_bypass_event.set_profile_identifier(
      profile_->GetPath().AsUTF8Unsafe());
  expected_bypass_event.set_profile_user_name("test-user@chromium.org");

  validator_bypass.ExpectSensitiveDataEvent(std::move(expected_bypass_event));
  handler->ReportWarningBypass(kJustification);
  run_loop_bypass.Run();
}

TEST_F(ClipboardRequestHandlerTest, SvgImage) {
  TestContentAnalysisInfo info(cloud_settings());

  auto handler = ClipboardRequestHandler::Create(
      &info, &binary_upload_service_,
      ReportingEventRouterFactory::GetForBrowserContext(profile_.get()),
      GURL(kUrl), ui::ClipboardFormatType::SvgType(),
      DeepScanAccessPoint::PASTE, GetSource(), kSourceEmail,
      kContentTransferMethodFilePaste, CreateTestData(kMaxSize),
      base::BindOnce([](RequestHandlerResult result) {
        EXPECT_EQ(result.final_result, FinalContentAnalysisResult::FAILURE);
        EXPECT_EQ(result.complies, false);
        EXPECT_EQ(result.custom_rule_message.message_segments_size(), 1);
        EXPECT_EQ(result.custom_rule_message.message_segments(0).text(),
                  kMessage);
        EXPECT_EQ(result.tag, "dlp");
      }),
      base::BindRepeating(&GetBrowserPolicyConnector));

  base::RunLoop run_loop;
  auto validator = helper_->CreateValidator();
  validator.SetDoneClosure(run_loop.QuitClosure());

  chrome::cros::reporting::proto::DlpSensitiveDataEvent expected_event;

  expected_event.set_url(kUrl);
  expected_event.set_tab_url(kUrl);
  expected_event.set_source(kSourceUrl);
  expected_event.set_destination(kUrl);
  expected_event.set_file_name("Image data");
  expected_event.set_content_type("image/svg+xml");
  expected_event.set_content_size(kMaxSize);
  expected_event.set_scan_id("");
  expected_event.set_event_result(
      chrome::cros::reporting::proto::EventResult::EVENT_RESULT_BLOCKED);
  expected_event.set_clicked_through(false);
  expected_event.set_content_transfer_method(
      chrome::cros::reporting::proto::CONTENT_TRANSFER_METHOD_FILE_PASTE);
  expected_event.set_source_web_app_signed_in_account(kSourceEmail);
  expected_event.set_trigger(chrome::cros::reporting::proto::
                                 DataTransferEventTrigger::WEB_CONTENT_UPLOAD);

  chrome::cros::reporting::proto::TriggeredRuleInfo triggered_rule;
  triggered_rule.set_action(
      chrome::cros::reporting::proto::TriggeredRuleInfo::BLOCK);
  triggered_rule.set_rule_name("clipboard_rule_name");

  *expected_event.add_triggered_rule_info() = triggered_rule;

  expected_event.set_profile_identifier(profile_->GetPath().AsUTF8Unsafe());
  expected_event.set_profile_user_name("test-user@chromium.org");

  validator.ExpectSensitiveDataEvent(std::move(expected_event));

  EXPECT_TRUE(handler->UploadData());
  run_loop.Run();

  base::RunLoop run_loop_bypass;
  auto validator_bypass = helper_->CreateValidator();
  validator_bypass.SetDoneClosure(run_loop_bypass.QuitClosure());

  chrome::cros::reporting::proto::DlpSensitiveDataEvent expected_bypass_event;

  expected_bypass_event.set_url(kUrl);
  expected_bypass_event.set_tab_url(kUrl);
  expected_bypass_event.set_source(kSourceUrl);
  expected_bypass_event.set_destination(kUrl);
  expected_bypass_event.set_file_name("Image data");
  expected_bypass_event.set_content_type("image/svg+xml");
  expected_bypass_event.set_content_size(kMaxSize);
  expected_bypass_event.set_scan_id("");
  expected_bypass_event.set_event_result(
      chrome::cros::reporting::proto::EventResult::EVENT_RESULT_BYPASSED);
  expected_bypass_event.set_clicked_through(true);
  expected_bypass_event.set_trigger(
      chrome::cros::reporting::proto::DataTransferEventTrigger::
          WEB_CONTENT_UPLOAD);
  expected_bypass_event.set_user_justification("justification");

  chrome::cros::reporting::proto::TriggeredRuleInfo triggered_bypass_rule;
  triggered_bypass_rule.set_action(
      chrome::cros::reporting::proto::TriggeredRuleInfo::BLOCK);
  triggered_bypass_rule.set_rule_name("clipboard_rule_name");
  *expected_bypass_event.add_triggered_rule_info() = triggered_bypass_rule;
  expected_bypass_event.set_content_transfer_method(
      chrome::cros::reporting::proto::CONTENT_TRANSFER_METHOD_FILE_PASTE);

  expected_bypass_event.set_profile_identifier(
      profile_->GetPath().AsUTF8Unsafe());
  expected_bypass_event.set_profile_user_name("test-user@chromium.org");

  validator_bypass.ExpectSensitiveDataEvent(std::move(expected_bypass_event));
  handler->ReportWarningBypass(kJustification);
  run_loop_bypass.Run();
}

TEST_F(ClipboardRequestHandlerTest, CancelledByUser) {
  TestContentAnalysisInfo info(cloud_settings());

  binary_upload_service_.SetResponse(ScanRequestUploadResult::kUserCancelled,
                                     ContentAnalysisResponse());

  auto handler = ClipboardRequestHandler::Create(
      &info, &binary_upload_service_,
      ReportingEventRouterFactory::GetForBrowserContext(profile_.get()),
      GURL(kUrl), ui::ClipboardFormatType::PlainTextType(),
      DeepScanAccessPoint::PASTE, GetSource(), kSourceEmail,
      kContentTransferMethodFilePaste, CreateTestData(kMaxSize),
      base::BindOnce([](RequestHandlerResult result) {
        EXPECT_EQ(result.final_result, FinalContentAnalysisResult::CANCELLED);
        EXPECT_EQ(result.complies, false);
      }),
      base::BindRepeating(&GetBrowserPolicyConnector));

  base::RunLoop run_loop;
  auto validator = helper_->CreateValidator();
  validator.SetDoneClosure(run_loop.QuitClosure());

  chrome::cros::reporting::proto::UnscannedFileEvent expected_event;
  expected_event.set_url(kUrl);
  expected_event.set_tab_url(kUrl);
  expected_event.set_source(kSourceUrl);
  expected_event.set_destination(kUrl);
  expected_event.set_file_name("Text data");
  expected_event.set_content_type("text/plain");
  expected_event.set_content_size(kMaxSize);
  expected_event.set_scan_id("");
  expected_event.set_event_result(chrome::cros::reporting::proto::EventResult::
                                      EVENT_RESULT_CANCELLED_BY_USER);
  expected_event.set_unscanned_reason(
      chrome::cros::reporting::proto::UnscannedFileEvent::USER_CANCELLED);
  expected_event.set_content_transfer_method(
      chrome::cros::reporting::proto::CONTENT_TRANSFER_METHOD_FILE_PASTE);
  expected_event.set_trigger(chrome::cros::reporting::proto::
                                 DataTransferEventTrigger::WEB_CONTENT_UPLOAD);

  expected_event.set_profile_identifier(profile_->GetPath().AsUTF8Unsafe());
  expected_event.set_profile_user_name("test-user@chromium.org");

  validator.ExpectUnscannedFileEvent(std::move(expected_event));

  EXPECT_TRUE(handler->UploadData());
  run_loop.Run();
}

}  // namespace enterprise_connectors
