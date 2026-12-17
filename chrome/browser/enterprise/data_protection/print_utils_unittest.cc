// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/enterprise/data_protection/print_utils.h"

#include <memory>

#include "base/containers/span.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/run_loop.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/bind.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "build/build_config.h"
#include "chrome/browser/enterprise/connectors/analysis/page_print_request_handler.h"
#include "chrome/browser/enterprise/connectors/common.h"
#include "chrome/browser/enterprise/connectors/reporting/realtime_reporting_client.h"
#include "chrome/browser/enterprise/connectors/reporting/realtime_reporting_client_factory.h"
#include "chrome/browser/enterprise/connectors/test/deep_scanning_test_utils.h"
#include "chrome/browser/policy/dm_token_utils.h"
#include "chrome/browser/printing/print_preview_test.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile_manager.h"
#include "components/enterprise/buildflags/buildflags.h"
#include "components/enterprise/connectors/core/cloud_content_scanning/common.h"
#include "components/enterprise/connectors/core/reporting_constants.h"
#include "components/policy/core/common/cloud/mock_cloud_policy_client.h"
#include "components/printing/browser/print_attribution.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_delegate.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "printing/printing_features.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_LINUX)
#include "components/dbus/thread_linux/dbus_thread_linux.h"
#endif

#if BUILDFLAG(ENTERPRISE_LOCAL_CONTENT_ANALYSIS)
#include "chrome/browser/enterprise/connectors/test/fake_content_analysis_sdk_manager.h"  // nogncheck
#endif

namespace enterprise_data_protection {

namespace {

using ContentAnalysisResponse = enterprise_connectors::ContentAnalysisResponse;
using ContentAnalysisDelegate = enterprise_connectors::ContentAnalysisDelegate;
using RealtimeReportingClientFactory =
    enterprise_connectors::RealtimeReportingClientFactory;

ContentAnalysisDelegate* test_delegate_ = nullptr;

constexpr char kDmToken[] = "dm_token";

constexpr char kLocalPolicy[] = R"(
{
  "service_provider": "local_user_agent",
  "block_until_verdict": 1,
  "enable": [
    {
      "url_list": ["*"],
      "tags": ["dlp"]
    }
  ]
})";

constexpr char kCloudPolicy[] = R"(
{
  "service_provider": "google",
  "block_until_verdict": 1,
  "enable": [
    {
      "url_list": ["*"],
      "tags": ["dlp"]
    }
  ]
})";

constexpr char kScanId[] = "scan_id";

constexpr char kTestData[] = "lalilulelo";

constexpr char kPrinterName[] = "my_printer";

constexpr char kUserName[] = "test-user@chromium.org";

constexpr char16_t kUserJustification[] = u"User justification";

scoped_refptr<base::RefCountedMemory> CreateData() {
  return base::MakeRefCounted<base::RefCountedStaticMemory>(
      base::byte_span_from_cstring(kTestData));
}

ContentAnalysisResponse::Result CreateResult(
    ContentAnalysisResponse::Result::TriggeredRule::Action action) {
  ContentAnalysisResponse::Result result;
  result.set_tag("dlp");
  result.set_status(ContentAnalysisResponse::Result::SUCCESS);

  if (action !=
      ContentAnalysisResponse::Result::TriggeredRule::ACTION_UNSPECIFIED) {
    auto* rule = result.add_triggered_rules();
    rule->set_rule_name("print_rule_name");
    rule->set_action(action);
  }
  return result;
}

ContentAnalysisResponse CreateResponse(
    ContentAnalysisResponse::Result::TriggeredRule::Action action) {
  ContentAnalysisResponse response;
  response.set_request_token(kScanId);

  auto* result = response.add_results();
  *result = CreateResult(action);
  return response;
}

class PrintTestContentAnalysisDelegate : public ContentAnalysisDelegate {
 public:
  using ContentAnalysisDelegate::ContentAnalysisDelegate;

  static std::unique_ptr<ContentAnalysisDelegate> Create(
      content::WebContents* contents,
      ContentAnalysisDelegate::Data data,
      ContentAnalysisDelegate::CompletionCallback callback,
      enterprise_connectors::DeepScanAccessPoint access_point) {
    auto delegate = base::WrapUnique(new PrintTestContentAnalysisDelegate(
        contents, std::move(data), std::move(callback), access_point));
    test_delegate_ = delegate.get();
    return delegate;
  }
};

class TestPagePrintRequestHandler
    : public enterprise_connectors::PagePrintRequestHandler {
 public:
  static std::unique_ptr<PagePrintRequestHandler> Create(
      ContentAnalysisResponse::Result::TriggeredRule::Action action,
      enterprise_connectors::ContentAnalysisInfo* content_analysis_info,
      enterprise_connectors::BinaryUploadService* upload_service,
      Profile* profile,
      GURL url,
      const std::string& printer_name,
      const std::string& page_content_type,
      base::ReadOnlySharedMemoryRegion page_region,
      CompletionCallback callback) {
    auto handler = base::WrapUnique(new TestPagePrintRequestHandler(
        content_analysis_info, upload_service, profile, url, printer_name,
        page_content_type, std::move(page_region), std::move(callback)));
    handler->action_ = action;
    return handler;
  }

 protected:
  using PagePrintRequestHandler::PagePrintRequestHandler;

  void UploadForDeepScanning(
      std::unique_ptr<enterprise_connectors::PagePrintAnalysisRequest> request)
      override {
    ASSERT_EQ(request->printer_name(), kPrinterName);
    OnContentAnalysisResponse(
        enterprise_connectors::ScanRequestUploadResult::kSuccess,
        CreateResponse(action_));
  }

 private:
  ContentAnalysisResponse::Result::TriggeredRule::Action action_;
};

class PrintContentAnalysisUtilsTest
    : public PrintPreviewTest,
      public testing::WithParamInterface<const char*> {
 public:
  PrintContentAnalysisUtilsTest()
      : profile_manager_(TestingBrowserProcess::GetGlobal()) {
    ContentAnalysisDelegate::DisableUIForTesting();
  }

  const char* policy_value() const { return GetParam(); }

  void SetUp() override {
    ASSERT_TRUE(profile_manager_.SetUp());
    PrintPreviewTest::SetUp();
    content::WebContentsTester::For(web_contents())->SetTitle(u"New Tab");

    SetDMTokenForTesting(policy::DMToken::CreateValidToken(kDmToken));

    client_ = std::make_unique<policy::MockCloudPolicyClient>();

    RealtimeReportingClientFactory::GetInstance()->SetTestingFactory(
        profile(),
        base::BindRepeating(
            &enterprise_connectors::test::BuildRealtimeReportingClient));

    RealtimeReportingClientFactory::GetForProfile(profile())
        ->SetBrowserCloudPolicyClientForTesting(client_.get());
    identity_test_environment_.MakePrimaryAccountAvailable(
        kUserName, signin::ConsentLevel::kSignin);
    RealtimeReportingClientFactory::GetForProfile(profile())
        ->SetIdentityManagerForTesting(
            identity_test_environment_.identity_manager());

    enterprise_connectors::test::SetAnalysisConnector(
        profile()->GetPrefs(), enterprise_connectors::PRINT, policy_value());
    enterprise_connectors::test::SetOnSecurityEventReporting(
        profile()->GetPrefs(), true);
  }

  void TearDown() override {
    RealtimeReportingClientFactory::GetForProfile(profile())
        ->SetBrowserCloudPolicyClientForTesting(nullptr);
    SetDMTokenForTesting(policy::DMToken::CreateEmptyToken());
    enterprise_connectors::PagePrintRequestHandler::ResetFactoryForTesting();
#if BUILDFLAG(IS_LINUX)
    dbus_thread_linux::Shutdown();
#endif
    PrintPreviewTest::TearDown();
    profile_manager_.DeleteAllTestingProfiles();
  }

  content::WebContents* contents() { return web_contents(); }

 protected:
  TestingProfileManager profile_manager_;
  base::test::ScopedFeatureList scoped_feature_list_;
  std::unique_ptr<policy::MockCloudPolicyClient> client_;
  signin::IdentityTestEnvironment identity_test_environment_;

#if BUILDFLAG(ENTERPRISE_LOCAL_CONTENT_ANALYSIS)
  // This installs a fake SDK manager that creates fake SDK clients when
  // its GetClient() method is called. This is needed so that calls to
  // ContentAnalysisSdkManager::Get()->GetClient() do not fail.
  enterprise_connectors::FakeContentAnalysisSdkManager sdk_manager_;
#endif
};

// Like a browser tab, a WebContents with this delegate is its own responsible
// WebContents.
class TabDelegate : public content::WebContentsDelegate {
 public:
  content::WebContents* GetResponsibleWebContents(
      content::WebContents* web_contents) override {
    return web_contents;
  }
};

// Creates a WebContents at `url` and embeds it in `outer`.
content::WebContents* Embed(const GURL& url, content::WebContents* outer) {
  auto inner = content::WebContentsTester::CreateTestWebContents(
      outer->GetBrowserContext(), nullptr);
  content::WebContents* inner_ptr = inner.get();
  content::WebContentsTester::For(inner_ptr)->NavigateAndCommit(url);
  outer->AttachInnerWebContents(
      std::move(inner),
      content::RenderFrameHostTester::For(outer->GetPrimaryMainFrame())
          ->AppendChild("child"),
      /*is_full_page=*/false);
  return inner_ptr;
}

}  // namespace

// Tests that `GetPrintAnalysisData` returns populated analysis data for
// `PrintScanningContext::kBeforeSystemDialog`.
TEST_P(PrintContentAnalysisUtilsTest, GetPrintAnalysisData_BeforeSystemDialog) {
  auto data = GetPrintAnalysisData(contents(),
                                   PrintScanningContext::kBeforeSystemDialog);

  ASSERT_TRUE(data);
  ASSERT_EQ(data->settings.block_until_verdict,
            enterprise_connectors::BlockUntilVerdict::kBlock);
  ASSERT_EQ(data->reason,
            enterprise_connectors::ContentAnalysisRequest::SYSTEM_DIALOG_PRINT);

  ASSERT_EQ(policy_value() == kLocalPolicy,
            data->settings.cloud_or_local_settings.is_local_analysis());
  ASSERT_EQ(policy_value() == kCloudPolicy,
            data->settings.cloud_or_local_settings.is_cloud_analysis());
}

// Tests that `GetPrintAnalysisData` returns `std::nullopt` for
// `PrintScanningContext::kSystemPrintAfterPreview`.
TEST_P(PrintContentAnalysisUtilsTest,
       GetPrintAnalysisData_SystemPrintAfterPreview) {
  auto data = GetPrintAnalysisData(
      contents(), PrintScanningContext::kSystemPrintAfterPreview);

  // This enum value should never return a populated `data` since scanning
  // should either take place before the system dialog with the
  // `kBeforeSystemDialog` context, or right after it with the
  // `kSystemPrintBeforePrintDocument` context.
  ASSERT_FALSE(data);
}

// Tests that `GetPrintAnalysisData` returns populated analysis data for
// `PrintScanningContext::kNormalPrintAfterPreview`.
TEST_P(PrintContentAnalysisUtilsTest,
       GetPrintAnalysisData_NormalPrintAfterPreview) {
  auto data = GetPrintAnalysisData(
      contents(), PrintScanningContext::kNormalPrintAfterPreview);

  ASSERT_TRUE(data);
  ASSERT_EQ(data->settings.block_until_verdict,
            enterprise_connectors::BlockUntilVerdict::kBlock);
  ASSERT_EQ(data->reason,
            enterprise_connectors::ContentAnalysisRequest::PRINT_PREVIEW_PRINT);

  ASSERT_EQ(policy_value() == kLocalPolicy,
            data->settings.cloud_or_local_settings.is_local_analysis());
  ASSERT_EQ(policy_value() == kCloudPolicy,
            data->settings.cloud_or_local_settings.is_cloud_analysis());
}

// Tests that `GetPrintAnalysisData` returns `std::nullopt` for
// `PrintScanningContext::kNormalPrintBeforePrintDocument`.
TEST_P(PrintContentAnalysisUtilsTest,
       GetPrintAnalysisData_NormalPrintBeforePrintDocument) {
  auto data = GetPrintAnalysisData(
      contents(), PrintScanningContext::kNormalPrintBeforePrintDocument);

  // This enum value should never return a populated `data` since scanning
  // should either take place before the preview dialog with the
  // `kBeforePreview` context, or right after it with the
  // `kNormalPrintAfterPreview` context.
  ASSERT_FALSE(data);
}

// Tests that `GetPrintAnalysisData` returns populated analysis data for
// `PrintScanningContext::kSystemPrintBeforePrintDocument`.
TEST_P(PrintContentAnalysisUtilsTest,
       GetPrintAnalysisData_SystemPrintBeforePrintDocument) {
  auto data = GetPrintAnalysisData(
      contents(), PrintScanningContext::kSystemPrintBeforePrintDocument);

  ASSERT_TRUE(data);
  ASSERT_EQ(data->settings.block_until_verdict,
            enterprise_connectors::BlockUntilVerdict::kBlock);
  ASSERT_EQ(data->reason,
            enterprise_connectors::ContentAnalysisRequest::SYSTEM_DIALOG_PRINT);

  ASSERT_EQ(policy_value() == kLocalPolicy,
            data->settings.cloud_or_local_settings.is_local_analysis());
  ASSERT_EQ(policy_value() == kCloudPolicy,
            data->settings.cloud_or_local_settings.is_cloud_analysis());
}

#if BUILDFLAG(IS_MAC)
// Tests that `GetPrintAnalysisData` returns populated analysis data for
// `PrintScanningContext::kOpenPdfInPreview` on macOS.
TEST_P(PrintContentAnalysisUtilsTest,
       GetPrintAnalysisData_MacOpenPdfInPreview) {
  auto data =
      GetPrintAnalysisData(contents(), PrintScanningContext::kOpenPdfInPreview);

  ASSERT_TRUE(data);
  ASSERT_EQ(data->settings.block_until_verdict,
            enterprise_connectors::BlockUntilVerdict::kBlock);
  ASSERT_EQ(data->reason,
            enterprise_connectors::ContentAnalysisRequest::PRINT_PREVIEW_PRINT);

  ASSERT_EQ(policy_value() == kLocalPolicy,
            data->settings.cloud_or_local_settings.is_local_analysis());
  ASSERT_EQ(policy_value() == kCloudPolicy,
            data->settings.cloud_or_local_settings.is_cloud_analysis());
}
#endif  // BUILDFLAG(IS_MAC)

// Tests that a print from a tab hosted by browser UI, or from content embedded
// in that tab, is analyzed with the URL of the tab.
TEST_P(PrintContentAnalysisUtilsTest, TabHostedByBrowserUI) {
  ContentAnalysisDelegate::SetFactoryForTesting(
      base::BindRepeating(&PrintTestContentAnalysisDelegate::Create));
  enterprise_connectors::PagePrintRequestHandler::SetFactoryForTesting(
      base::BindRepeating(
          &TestPagePrintRequestHandler::Create,
          ContentAnalysisResponse::Result::TriggeredRule::BLOCK));
  // Blocked prints are reported asynchronously. Other tests cover that.
  enterprise_connectors::test::SetOnSecurityEventReporting(
      profile()->GetPrefs(), false);

  NavigateAndCommit(GURL("chrome://browser-ui/"));
  const GURL tab_url("https://tab.test/");
  TabDelegate tab_delegate;
  content::WebContents* tab = Embed(tab_url, contents());
  tab->SetDelegate(&tab_delegate);
  content::WebContents* embedded = Embed(GURL("https://embedded.test/"), tab);

  for (content::WebContents* printed : {tab, embedded}) {
    SCOPED_TRACE(printed->GetLastCommittedURL());
    auto data = GetPrintAnalysisData(
        printed, PrintScanningContext::kNormalPrintAfterPreview);
    ASSERT_TRUE(data);
    EXPECT_EQ(data->url, tab_url);

    // The analysis blocks every print, so an allowed print was not analyzed.
    base::test::TestFuture<bool> allowed;
    PrintIfAllowedByPolicy(CreateData(), printed, kPrinterName,
                           PrintScanningContext::kNormalPrintAfterPreview,
                           allowed.GetCallback(),
                           /*hide_preview=*/base::DoNothing());
    EXPECT_FALSE(allowed.Get());
  }
}

// Tests that `PrintIfAllowedByPolicy` allows printing without reporting an
// event when the scan verdict is allowed.
TEST_P(PrintContentAnalysisUtilsTest, PrintIfAllowedByPolicyAllowed) {
  ContentAnalysisDelegate::SetFactoryForTesting(
      base::BindRepeating(&PrintTestContentAnalysisDelegate::Create));
  enterprise_connectors::PagePrintRequestHandler::SetFactoryForTesting(
      base::BindRepeating(
          &TestPagePrintRequestHandler::Create,
          ContentAnalysisResponse::Result::TriggeredRule::ACTION_UNSPECIFIED));

  enterprise_connectors::test::EventReportValidator validator(client_.get());
  validator.ExpectNoReport();

  auto data = CreateData();
  base::RunLoop run_loop;
  auto on_verdict = base::BindLambdaForTesting([&run_loop](bool allowed) {
    ASSERT_TRUE(allowed);
    run_loop.Quit();
  });

  PrintIfAllowedByPolicy(data, contents(), kPrinterName,
                         PrintScanningContext::kNormalPrintAfterPreview,
                         std::move(on_verdict),
                         /*hide_preview=*/base::DoNothing());
  run_loop.Run();
}

// Tests that `PrintIfAllowedByPolicy` allows printing and reports an
// `EVENT_RESULT_ALLOWED` event when a `REPORT_ONLY` rule is triggered.
TEST_P(PrintContentAnalysisUtilsTest, PrintIfAllowedByPolicyReportOnly) {
  ContentAnalysisDelegate::SetFactoryForTesting(
      base::BindRepeating(&PrintTestContentAnalysisDelegate::Create));
  enterprise_connectors::PagePrintRequestHandler::SetFactoryForTesting(
      base::BindRepeating(
          &TestPagePrintRequestHandler::Create,
          ContentAnalysisResponse::Result::TriggeredRule::REPORT_ONLY));

  enterprise_connectors::test::EventReportValidator validator(client_.get());
  base::RunLoop validator_run_loop;
  validator.SetDoneClosure(validator_run_loop.QuitClosure());

  chrome::cros::reporting::proto::DlpSensitiveDataEvent expected_event;
  expected_event.set_url("");
  expected_event.set_tab_url("");
  expected_event.set_source("");
  expected_event.set_destination(kPrinterName);
  expected_event.set_content_type("");
  expected_event.set_file_name("New Tab");
  expected_event.set_scan_id(kScanId);

  expected_event.set_trigger(
      chrome::cros::reporting::proto::DataTransferEventTrigger::PAGE_PRINT);
  expected_event.set_event_result(
      chrome::cros::reporting::proto::EventResult::EVENT_RESULT_ALLOWED);

  chrome::cros::reporting::proto::TriggeredRuleInfo triggered_rule;
  triggered_rule.set_rule_name("print_rule_name");
  triggered_rule.set_action(
      chrome::cros::reporting::proto::TriggeredRuleInfo::REPORT_ONLY);

  *expected_event.add_triggered_rule_info() = triggered_rule;
  expected_event.set_profile_identifier(profile()->GetPath().AsUTF8Unsafe());
  expected_event.set_profile_user_name(kUserName);

  validator.ExpectSensitiveDataEvent(std::move(expected_event));

  auto data = CreateData();
  base::RunLoop run_loop;
  auto on_verdict = base::BindLambdaForTesting([&run_loop](bool allowed) {
    ASSERT_TRUE(allowed);
    run_loop.Quit();
  });

  PrintIfAllowedByPolicy(data, contents(), kPrinterName,
                         PrintScanningContext::kNormalPrintAfterPreview,
                         std::move(on_verdict),
                         /*hide_preview=*/base::DoNothing());
  run_loop.Run();
  validator_run_loop.Run();
}

// Tests that `PrintIfAllowedByPolicy` blocks printing and reports an
// `EVENT_RESULT_WARNED` event when the user cancels a warning verdict.
TEST_P(PrintContentAnalysisUtilsTest, PrintIfAllowedByPolicyWarnThenCancel) {
  ContentAnalysisDelegate::SetFactoryForTesting(
      base::BindRepeating(&PrintTestContentAnalysisDelegate::Create));
  enterprise_connectors::PagePrintRequestHandler::SetFactoryForTesting(
      base::BindRepeating(
          &TestPagePrintRequestHandler::Create,
          ContentAnalysisResponse::Result::TriggeredRule::WARN));

  // The cancel callback is called after the verdict is received.
  enterprise_connectors::ContentAnalysisDelegate::
      SetOnAckAllRequestsCallbackForTesting(base::BindOnce(
          [](const std::map<std::string,
                            enterprise_connectors::
                                ContentAnalysisAcknowledgement::FinalAction>&
                 map) {
            ASSERT_TRUE(test_delegate_);
            test_delegate_->Cancel(/* warning= */ true);
          }));

  enterprise_connectors::test::EventReportValidator validator(client_.get());
  base::RunLoop validator_run_loop;
  validator.SetDoneClosure(validator_run_loop.QuitClosure());

  chrome::cros::reporting::proto::DlpSensitiveDataEvent expected_event;
  expected_event.set_url("");
  expected_event.set_tab_url("");
  expected_event.set_source("");
  expected_event.set_destination(kPrinterName);
  expected_event.set_content_type("");
  expected_event.set_file_name("New Tab");
  expected_event.set_scan_id(kScanId);

  expected_event.set_trigger(
      chrome::cros::reporting::proto::DataTransferEventTrigger::PAGE_PRINT);
  expected_event.set_event_result(
      chrome::cros::reporting::proto::EventResult::EVENT_RESULT_WARNED);

  chrome::cros::reporting::proto::TriggeredRuleInfo triggered_rule;
  triggered_rule.set_rule_name("print_rule_name");
  triggered_rule.set_action(
      chrome::cros::reporting::proto::TriggeredRuleInfo::WARN);

  *expected_event.add_triggered_rule_info() = triggered_rule;
  expected_event.set_profile_identifier(profile()->GetPath().AsUTF8Unsafe());
  expected_event.set_profile_user_name(kUserName);

  validator.ExpectSensitiveDataEvent(std::move(expected_event));

  auto data = CreateData();
  base::RunLoop run_loop;
  auto on_verdict = base::BindLambdaForTesting([&run_loop](bool allowed) {
    ASSERT_FALSE(allowed);
    run_loop.Quit();
  });
  PrintIfAllowedByPolicy(data, contents(), kPrinterName,
                         PrintScanningContext::kNormalPrintAfterPreview,
                         std::move(on_verdict),
                         /*hide_preview=*/base::DoNothing());
  run_loop.Run();
  validator_run_loop.Run();
}

// Tests that `PrintIfAllowedByPolicy` allows printing and reports both
// `EVENT_RESULT_WARNED` and `EVENT_RESULT_BYPASSED` events when the user
// bypasses a warning verdict.
TEST_P(PrintContentAnalysisUtilsTest, PrintIfAllowedByPolicyWarnedThenBypass) {
  ContentAnalysisDelegate::SetFactoryForTesting(
      base::BindRepeating(&PrintTestContentAnalysisDelegate::Create));
  enterprise_connectors::PagePrintRequestHandler::SetFactoryForTesting(
      base::BindRepeating(
          &TestPagePrintRequestHandler::Create,
          ContentAnalysisResponse::Result::TriggeredRule::WARN));

  // The bypass callback is called after the verdict is received.
  enterprise_connectors::ContentAnalysisDelegate::
      SetOnAckAllRequestsCallbackForTesting(base::BindOnce(
          [](const std::map<std::string,
                            enterprise_connectors::
                                ContentAnalysisAcknowledgement::FinalAction>&
                 map) {
            ASSERT_TRUE(test_delegate_);
            test_delegate_->SetPageWarningForTesting();
            test_delegate_->BypassWarnings(kUserJustification);
          }));

  base::RunLoop validator_warn_run_loop;
  enterprise_connectors::test::EventReportValidator validator(client_.get());
  validator.SetDoneClosure(validator_warn_run_loop.QuitClosure());
  chrome::cros::reporting::proto::TriggeredRuleInfo triggered_rule;
  triggered_rule.set_rule_name("print_rule_name");
  triggered_rule.set_action(
      chrome::cros::reporting::proto::TriggeredRuleInfo::WARN);

  chrome::cros::reporting::proto::DlpSensitiveDataEvent event_bypass;
  event_bypass.set_destination(kPrinterName);
  event_bypass.set_file_name("New Tab");
  event_bypass.set_trigger(chrome::cros::reporting::proto::PAGE_PRINT);
  event_bypass.set_event_result(
      chrome::cros::reporting::proto::EventResult::EVENT_RESULT_BYPASSED);
  event_bypass.set_clicked_through(true);
  *event_bypass.add_triggered_rule_info() = triggered_rule;
  event_bypass.set_profile_user_name(kUserName);
  event_bypass.set_profile_identifier(profile()->GetPath().AsUTF8Unsafe());
  event_bypass.set_scan_id(kScanId);
  event_bypass.set_user_justification(base::UTF16ToUTF8(kUserJustification));

  chrome::cros::reporting::proto::DlpSensitiveDataEvent event_warn;
  event_warn.set_destination(kPrinterName);
  event_warn.set_file_name("New Tab");
  event_warn.set_trigger(chrome::cros::reporting::proto::PAGE_PRINT);
  event_warn.set_event_result(
      chrome::cros::reporting::proto::EventResult::EVENT_RESULT_WARNED);
  *event_warn.add_triggered_rule_info() = triggered_rule;
  event_warn.set_profile_user_name(kUserName);
  event_warn.set_profile_identifier(profile()->GetPath().AsUTF8Unsafe());
  event_warn.set_scan_id(kScanId);

  validator.ExpectSensitiveDataEventWarnThenBypass(std::move(event_warn),
                                                   std::move(event_bypass));

  auto data = CreateData();
  base::test::TestFuture<bool> future;
  PrintIfAllowedByPolicy(data, contents(), kPrinterName,
                         PrintScanningContext::kNormalPrintAfterPreview,
                         future.GetCallback(),
                         /*hide_preview=*/base::DoNothing());
  ASSERT_TRUE(future.Get());
  validator_warn_run_loop.Run();
}

// Tests that `PrintIfAllowedByPolicy` blocks printing and reports an
// `EVENT_RESULT_BLOCKED` event when a `BLOCK` rule is triggered.
TEST_P(PrintContentAnalysisUtilsTest, PrintIfAllowedByPolicyBlocked) {
  ContentAnalysisDelegate::SetFactoryForTesting(
      base::BindRepeating(&PrintTestContentAnalysisDelegate::Create));
  enterprise_connectors::PagePrintRequestHandler::SetFactoryForTesting(
      base::BindRepeating(
          &TestPagePrintRequestHandler::Create,
          ContentAnalysisResponse::Result::TriggeredRule::BLOCK));

  enterprise_connectors::test::EventReportValidator validator(client_.get());
  base::RunLoop validator_run_loop;
  validator.SetDoneClosure(validator_run_loop.QuitClosure());
  chrome::cros::reporting::proto::DlpSensitiveDataEvent expected_event;
  expected_event.set_url("");
  expected_event.set_tab_url("");
  expected_event.set_source("");
  expected_event.set_destination(kPrinterName);
  expected_event.set_content_type("");
  expected_event.set_file_name("New Tab");
  expected_event.set_scan_id(kScanId);

  expected_event.set_trigger(
      chrome::cros::reporting::proto::DataTransferEventTrigger::PAGE_PRINT);
  expected_event.set_event_result(
      chrome::cros::reporting::proto::EventResult::EVENT_RESULT_BLOCKED);

  chrome::cros::reporting::proto::TriggeredRuleInfo triggered_rule;
  triggered_rule.set_rule_name("print_rule_name");
  triggered_rule.set_action(
      chrome::cros::reporting::proto::TriggeredRuleInfo::BLOCK);

  *expected_event.add_triggered_rule_info() = triggered_rule;
  expected_event.set_profile_identifier(profile()->GetPath().AsUTF8Unsafe());
  expected_event.set_profile_user_name(kUserName);

  validator.ExpectSensitiveDataEvent(std::move(expected_event));

  auto data = CreateData();
  base::RunLoop run_loop;
  auto on_verdict = base::BindLambdaForTesting([&run_loop](bool allowed) {
    ASSERT_FALSE(allowed);
    run_loop.Quit();
  });

  PrintIfAllowedByPolicy(data, contents(), kPrinterName,
                         PrintScanningContext::kNormalPrintAfterPreview,
                         std::move(on_verdict),
                         /*hide_preview=*/base::DoNothing());
  validator_run_loop.Run();
  run_loop.Run();
}

// Tests that `PrintIfAllowedByPolicy` disallows printing without reporting an
// event when the `initiator` `WebContents` is null.
TEST_P(PrintContentAnalysisUtilsTest, PrintIfAllowedByPolicyNullInitiator) {
  enterprise_connectors::test::EventReportValidator validator(client_.get());
  validator.ExpectNoReport();

  auto data = CreateData();
  base::test::TestFuture<bool> future;
  PrintIfAllowedByPolicy(data, /*initiator=*/nullptr, kPrinterName,
                         PrintScanningContext::kNormalPrintAfterPreview,
                         future.GetCallback(),
                         /*hide_preview=*/base::DoNothing());
  EXPECT_FALSE(future.Get());
}

// Tests that a print of a `WebContents` attributed to a tab is analyzed and
// scanned as the tab.
class PrintAttributedToTabTest : public PrintContentAnalysisUtilsTest {
 public:
  void SetUp() override {
    PrintContentAnalysisUtilsTest::SetUp();
    // Warned and blocked prints are reported asynchronously. Other tests cover
    // that.
    enterprise_connectors::test::SetOnSecurityEventReporting(
        profile()->GetPrefs(), false);

    ContentAnalysisDelegate::SetFactoryForTesting(base::BindLambdaForTesting(
        [this](content::WebContents* web_contents,
               ContentAnalysisDelegate::Data data,
               ContentAnalysisDelegate::CompletionCallback callback,
               enterprise_connectors::DeepScanAccessPoint access_point) {
          scanned_contents_ = web_contents;
          return PrintTestContentAnalysisDelegate::Create(
              web_contents, std::move(data), std::move(callback), access_point);
        }));

    NavigateAndCommit(tab_url_);
    printed_ = CreateTestWebContents();
    content::WebContentsTester::For(printed_.get())
        ->NavigateAndCommit(GURL("https://printed.test/"));
    ON_CALL(tab_, GetWeakPtr()).WillByDefault([this] {
      return tab_weak_factory_.GetWeakPtr();
    });
    ON_CALL(tab_, GetContents()).WillByDefault(testing::Return(contents()));
    printing::SetPrintAttributionTab(*printed_, tab_);
  }

  void TearDown() override {
    scanned_contents_ = nullptr;
    printed_.reset();
    ContentAnalysisDelegate::ResetFactoryForTesting();
    PrintContentAnalysisUtilsTest::TearDown();
  }

  // Prints `printed_` as `PrintViewManagerBase` does for system dialog prints,
  // with a scan that returns `action`. Expects the print to be analyzed and
  // scanned as the tab, and its verdict to be `allowed`.
  void PrintAndExpect(
      ContentAnalysisResponse::Result::TriggeredRule::Action action,
      bool allowed) {
    enterprise_connectors::PagePrintRequestHandler::SetFactoryForTesting(
        base::BindRepeating(&TestPagePrintRequestHandler::Create, action));

    auto data = GetPrintAnalysisData(printed_.get(),
                                     PrintScanningContext::kBeforeSystemDialog);
    ASSERT_TRUE(data);
    EXPECT_EQ(data->url, tab_url_);
    data->printer_name = kPrinterName;
    base::test::TestFuture<bool> verdict;
    PrintIfAllowedByPolicy(CreateData(), printed_.get(), std::move(*data),
                           verdict.GetCallback());
    EXPECT_EQ(verdict.Get(), allowed);
    EXPECT_EQ(scanned_contents_, contents());
  }

  // Cancels or bypasses the warning once the scan's verdict is received.
  void RespondToWarning(bool bypass) {
    ContentAnalysisDelegate::SetOnAckAllRequestsCallbackForTesting(
        base::BindOnce(
            [](bool bypass,
               const std::map<std::string,
                              enterprise_connectors::
                                  ContentAnalysisAcknowledgement::FinalAction>&
                   map) {
              ASSERT_TRUE(test_delegate_);
              if (bypass) {
                test_delegate_->SetPageWarningForTesting();
                test_delegate_->BypassWarnings(kUserJustification);
              } else {
                test_delegate_->Cancel(/*warning=*/true);
              }
            },
            bypass));
  }

 private:
  const GURL tab_url_{"https://tab.test/"};
  tabs::MockTabInterface tab_;
  base::WeakPtrFactory<tabs::TabInterface> tab_weak_factory_{&tab_};
  std::unique_ptr<content::WebContents> printed_;
  raw_ptr<content::WebContents> scanned_contents_ = nullptr;
};

TEST_P(PrintAttributedToTabTest, Allowed) {
  PrintAndExpect(
      ContentAnalysisResponse::Result::TriggeredRule::ACTION_UNSPECIFIED,
      /*allowed=*/true);
}

TEST_P(PrintAttributedToTabTest, WarnThenCancel) {
  RespondToWarning(/*bypass=*/false);
  PrintAndExpect(ContentAnalysisResponse::Result::TriggeredRule::WARN,
                 /*allowed=*/false);
}

TEST_P(PrintAttributedToTabTest, WarnedThenBypass) {
  RespondToWarning(/*bypass=*/true);
  PrintAndExpect(ContentAnalysisResponse::Result::TriggeredRule::WARN,
                 /*allowed=*/true);
}

TEST_P(PrintAttributedToTabTest, Blocked) {
  PrintAndExpect(ContentAnalysisResponse::Result::TriggeredRule::BLOCK,
                 /*allowed=*/false);
}

INSTANTIATE_TEST_SUITE_P(
    All,
    PrintContentAnalysisUtilsTest,
    /*policy_value=*/testing::Values(kLocalPolicy, kCloudPolicy));

INSTANTIATE_TEST_SUITE_P(
    All,
    PrintAttributedToTabTest,
    /*policy_value=*/testing::Values(kLocalPolicy, kCloudPolicy));

}  // namespace enterprise_data_protection
