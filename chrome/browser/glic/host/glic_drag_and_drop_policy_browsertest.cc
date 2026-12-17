// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <string>
#include <vector>

#include "base/containers/span.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/pickle.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/threading/thread_restrictions.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/enterprise/connectors/analysis/content_analysis_delegate.h"
#include "chrome/browser/enterprise/connectors/analysis/content_analysis_dialog_controller.h"
#include "chrome/browser/enterprise/connectors/reporting/realtime_reporting_client.h"
#include "chrome/browser/enterprise/connectors/reporting/realtime_reporting_client_factory.h"
#include "chrome/browser/enterprise/connectors/test/deep_scanning_test_utils.h"
#include "chrome/browser/enterprise/connectors/test/fake_content_analysis_delegate.h"
#include "chrome/browser/enterprise/connectors/test/mock_realtime_reporting_client.h"
#include "chrome/browser/glic/host/glic_drag_and_drop_util.h"
#include "chrome/browser/glic/host/host.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/service/glic_instance_impl.h"
#include "chrome/browser/glic/service/metrics/glic_invoke_metrics.h"
#include "chrome/browser/glic/service/metrics/metrics_types.h"
#include "chrome/browser/glic/test_support/glic_browser_test.h"
#include "chrome/browser/glic/test_support/glic_drag_and_drop_test_base.h"
#include "chrome/browser/glic/test_support/scoped_page_context_eligibility.h"
#include "chrome/browser/policy/dm_token_utils.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/test/base/drag_and_drop_test_utils.h"
#include "components/policy/core/common/cloud/dm_token.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/render_widget_host.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/common/drop_data.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "net/dns/mock_host_resolver.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "ui/base/clipboard/clipboard_format_type.h"
#include "ui/base/dragdrop/os_exchange_data.h"
#include "ui/gfx/geometry/point.h"
#include "url/gurl.h"

namespace glic {
namespace {

class GlicDragAndDropPolicyTest : public GlicDragAndDropTestBase {
 public:
  GlicDragAndDropPolicyTest()
      : GlicDragAndDropTestBase(
            GlicTestJsPath("./glic_drag_and_drop_policy_browsertest.js")) {}

  void SetUpOnMainThread() override {
    GlicDragAndDropTestBase::SetUpOnMainThread();

    enterprise_connectors::RealtimeReportingClientFactory::GetInstance()
        ->SetTestingFactory(
            GetProfile(),
            base::BindRepeating(
                &enterprise_connectors::test::MockRealtimeReportingClient::
                    CreateMockRealtimeReportingClient));

    enterprise_connectors::test::FakeContentAnalysisDelegate::
        ResetStaticDialogFlagsAndTotalRequestsCount();

    // Ensure the dialog appears immediately for any scan.
    enterprise_connectors::test::FakeContentAnalysisDelegate::SetResponseDelay(
        base::Milliseconds(0));

    // Ensure the dialog appears immediately for any pending scan.
    enterprise_connectors::ContentAnalysisDialogController::
        SetShowDialogDelayForTesting(base::Milliseconds(0));

    policy::SetDMTokenForTesting(
        policy::DMToken::CreateValidToken("fake-dm-token"));

    enterprise_connectors::test::SetAnalysisConnector(
        GetProfile()->GetPrefs(), enterprise_connectors::FILE_ATTACHED,
        R"(
        {
          "service_provider": "google",
          "enable": [
            {
              "url_list": ["*"],
              "tags": ["dlp"]
            }
          ],
          "block_until_verdict": 1,
          "minimum_data_size": 1
        })");
  }

  void TearDownOnMainThread() override {
    enterprise_connectors::ContentAnalysisDelegate::ResetFactoryForTesting();
    enterprise_connectors::test::FakeContentAnalysisDelegate::
        ResetStaticDialogFlagsAndTotalRequestsCount();
    enterprise_connectors::test::SetOnSecurityEventReporting(
        GetProfile()->GetPrefs(), false);
    enterprise_connectors::RealtimeReportingClientFactory::GetForProfile(
        GetProfile())
        ->SetBrowserCloudPolicyClientForTesting(nullptr);
    GlicDragAndDropTestBase::TearDownOnMainThread();
  }

 private:
  ScopedPageContextEligibilityForTesting scoped_eligibility_;
};

IN_PROC_BROWSER_TEST_F(GlicDragAndDropPolicyTest, testDragAndDropDlp) {
  enterprise_connectors::ContentAnalysisDelegate::SetFactoryForTesting(
      base::BindRepeating(
          &enterprise_connectors::test::FakeContentAnalysisDelegate::Create,
          base::DoNothing(),
          base::BindRepeating(
              [](const std::string& contents, const base::FilePath& path) {
                return enterprise_connectors::test::
                    FakeContentAnalysisDelegate::SuccessfulResponse({"dlp"});
              }),
          "fake-dm-token"));

  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * glic_instance,
                       OpenGlicForActiveTab());
  Host* glic_host = &glic_instance->host();
  PrepareGuestForDrag(*glic_host);
  gfx::Point host_relative_point = GetGuestCenterInHost(*glic_host);

  base::ScopedAllowBlockingForTesting allow_blocking;
  base::ScopedTempDir temp_dir;
  base::FilePath test_file = CreateTestFile(
      temp_dir, "test.txt", "This is some test content for DLP scanning.");

  drag_and_drop_test_utils::DragAndDropSimulator simulator(
      glic_host->active_web_contents());
  ASSERT_TRUE(simulator.SimulateDragEnter(host_relative_point, test_file));

  ContinueJsTest();

  ASSERT_TRUE(base::test::RunUntil([&]() {
    return glic_host->GetGuestMainFrame()->GetRenderWidgetHost()->GetView() &&
           !glic_host->GetGuestMainFrame()
                ->GetRenderWidgetHost()
                ->GetView()
                ->GetViewBounds()
                .IsEmpty();
  }));
  host_relative_point = GetGuestCenterInHost(*glic_host);
  ASSERT_TRUE(simulator.SimulateDrop(host_relative_point));

  ContinueJsTest();
}

IN_PROC_BROWSER_TEST_F(GlicDragAndDropPolicyTest, testDragAndDropDlpBlocked) {
  enterprise_connectors::ContentAnalysisDelegate::SetFactoryForTesting(
      base::BindRepeating(
          &enterprise_connectors::test::FakeContentAnalysisDelegate::Create,
          base::DoNothing(),
          base::BindRepeating([](const std::string& contents,
                                 const base::FilePath& path) {
            return enterprise_connectors::test::FakeContentAnalysisDelegate::
                DlpResponse(enterprise_connectors::ContentAnalysisResponse::
                                Result::SUCCESS,
                            "block-rule",
                            enterprise_connectors::ContentAnalysisResponse::
                                Result::TriggeredRule::BLOCK);
          }),
          "fake-dm-token"));

  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * glic_instance,
                       OpenGlicForActiveTab());
  Host* glic_host = &glic_instance->host();
  PrepareGuestForDrag(*glic_host);
  gfx::Point host_relative_point = GetGuestCenterInHost(*glic_host);

  base::ScopedAllowBlockingForTesting allow_blocking;
  base::ScopedTempDir temp_dir;
  base::FilePath test_file =
      CreateTestFile(temp_dir, "test_blocked.txt",
                     "This content should be blocked by DLP policy.");

  drag_and_drop_test_utils::DragAndDropSimulator simulator(
      glic_host->active_web_contents());
  ASSERT_TRUE(simulator.SimulateDragEnter(host_relative_point, test_file));

  ContinueJsTest();

  ASSERT_TRUE(base::test::RunUntil([&]() {
    return glic_host->GetGuestMainFrame()->GetRenderWidgetHost()->GetView() &&
           !glic_host->GetGuestMainFrame()
                ->GetRenderWidgetHost()
                ->GetView()
                ->GetViewBounds()
                .IsEmpty();
  }));
  host_relative_point = GetGuestCenterInHost(*glic_host);
  ASSERT_TRUE(simulator.SimulateDrop(host_relative_point));

  ContinueJsTest();

  ASSERT_TRUE(base::test::RunUntil([]() -> bool {
    return enterprise_connectors::test::FakeContentAnalysisDelegate::
               WasDialogShown() &&
           enterprise_connectors::test::FakeContentAnalysisDelegate::
                   GetTotalAnalysisRequestsCount() >= 1;
  }));

  ContinueJsTest();
}

// Linux does not natively support direct in-memory FileContents retrieval
// inside OSExchangeData.
#if BUILDFLAG(IS_LINUX)
#define MAYBE_testWebToGlicDragDlpBlocked DISABLED_testWebToGlicDragDlpBlocked
#else
#define MAYBE_testWebToGlicDragDlpBlocked testWebToGlicDragDlpBlocked
#endif
IN_PROC_BROWSER_TEST_F(GlicDragAndDropPolicyTest,
                       MAYBE_testWebToGlicDragDlpBlocked) {
  enterprise_connectors::test::SetAnalysisConnector(
      GetProfile()->GetPrefs(), enterprise_connectors::BULK_DATA_ENTRY,
      R"(
      {
        "service_provider": "google",
        "enable": [
          {
            "url_list": ["*"],
            "tags": ["dlp"]
          }
        ],
        "block_until_verdict": 1,
        "minimum_data_size": 1
      })");

  base::HistogramTester histogram_tester;
  enterprise_connectors::ContentAnalysisDelegate::SetFactoryForTesting(
      base::BindRepeating(
          &enterprise_connectors::test::FakeContentAnalysisDelegate::Create,
          base::DoNothing(),
          base::BindRepeating([](const std::string&, const base::FilePath&) {
            return enterprise_connectors::test::FakeContentAnalysisDelegate::
                DlpResponse(enterprise_connectors::ContentAnalysisResponse::
                                Result::SUCCESS,
                            "block-rule",
                            enterprise_connectors::ContentAnalysisResponse::
                                Result::TriggeredRule::BLOCK);
          }),
          "fake-dm-token"));
  // 1. Open GLIC and prepare the guest.
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * glic_instance,
                       OpenGlicForActiveTab());
  Host* glic_host = &glic_instance->host();
  PrepareGuestForDrag(*glic_host);

  // 2. Setup Source Tab with an image.
  content::WebContents* source_wc = SetupSourceTabWithDraggableImage();
  ASSERT_TRUE(source_wc);

  // 3. Setup Glic host Drop simulator.
  drag_and_drop_test_utils::DragAndDropSimulator simulator(
      glic_host->active_web_contents());
  gfx::Point host_relative_point = GetGuestCenterInHost(*glic_host);

  // 4. Start waiting for Gtest's real drag to initiate.
  drag_and_drop_test_utils::DragStartWaiter waiter(
      source_wc, base::BindLambdaForTesting([&]() {
        base::ScopedClosureRunner release_runner(base::BindOnce(
            &drag_and_drop_test_utils::DragStartWaiter::ReleaseDrag,
            base::Unretained(&waiter)));

        // Programmatically simulate Glic host DragEnter with Blink's real
        // captured drag data. Glic successfully resolves the drag ID.
        ASSERT_TRUE(simulator.SimulateDragEnter(host_relative_point,
                                                waiter.TakeCapturedData()));

        // Programmatically simulate Glic host Drop. DLP scanning intercepts it.
        ASSERT_TRUE(simulator.SimulateDrop(host_relative_point));
      }));
  waiter.SuppressPassingStartDragFurther();

  // 5. Simulate a real drag starting in the source tab.
  SimulateMouseDragFromImage(source_wc);

  // 6. Wait for the entire drag-and-drop sequence to finish.
  waiter.WaitUntilDragStart();

  ContinueJsTest();

  // 7. Verify that the ContentAnalysisDelegate DLP scan triggered and blocked
  // it.
  ASSERT_TRUE(base::test::RunUntil([]() -> bool {
    return enterprise_connectors::test::FakeContentAnalysisDelegate::
               WasDialogShown() &&
           enterprise_connectors::test::FakeContentAnalysisDelegate::
                   GetTotalAnalysisRequestsCount() >= 1;
  }));

  EXPECT_OK(RunUntilEqual(
      [&]() {
        return histogram_tester.GetBucketCount(
            "Glic.InvokeResult2.WebDragDrop",
            static_cast<int>(
                GlicInvokeError::kAdditionalContextFailedPastePolicy));
      },
      1));
  histogram_tester.ExpectUniqueSample("Glic.DragAndDrop.ValidationResult2",
                                      GlicDragAndDropValidationResult::kSuccess,
                                      1);
}

class GlicDragAndDropDlpMarkupBrowserTest : public GlicBrowserTest {
 public:
  GlicDragAndDropDlpMarkupBrowserTest() {
    SetGlicPagePath("/glic/test_client/index.html");
    feature_list_.InitWithFeatures({features::kGlicDragAndDropFileUpload,
                                    features::kGlicWebDragAndDropFileUpload},
                                   {});
  }

  void SetUpOnMainThread() override {
    host_resolver()->AddRule("*", "127.0.0.1");
    embedded_test_server()->ServeFilesFromSourceDirectory("chrome/test/data");
    GlicBrowserTest::SetUpOnMainThread();

    enterprise_connectors::RealtimeReportingClientFactory::GetInstance()
        ->SetTestingFactory(
            GetProfile(),
            base::BindRepeating(
                &enterprise_connectors::test::MockRealtimeReportingClient::
                    CreateMockRealtimeReportingClient));
    enterprise_connectors::test::FakeContentAnalysisDelegate::
        ResetStaticDialogFlagsAndTotalRequestsCount();
    enterprise_connectors::test::FakeContentAnalysisDelegate::SetResponseDelay(
        base::Milliseconds(0));
    enterprise_connectors::ContentAnalysisDialogController::
        SetShowDialogDelayForTesting(base::Milliseconds(0));
    policy::SetDMTokenForTesting(
        policy::DMToken::CreateValidToken("fake-dm-token"));

    enterprise_connectors::test::SetAnalysisConnector(
        GetProfile()->GetPrefs(), enterprise_connectors::BULK_DATA_ENTRY,
        R"({
          "service_provider": "google",
          "enable": [{"url_list": ["*"], "tags": ["dlp"]}],
          "block_until_verdict": 1,
          "minimum_data_size": 1
        })");
  }

  void TearDownOnMainThread() override {
    enterprise_connectors::ContentAnalysisDelegate::ResetFactoryForTesting();
    enterprise_connectors::test::FakeContentAnalysisDelegate::
        ResetStaticDialogFlagsAndTotalRequestsCount();
    enterprise_connectors::RealtimeReportingClientFactory::GetForProfile(
        GetProfile())
        ->SetBrowserCloudPolicyClientForTesting(nullptr);
    GlicBrowserTest::TearDownOnMainThread();
  }

 protected:
  // Triggers a simulated web image drag-and-drop with the given drag-start
  // `image_src_url` and `link_url` (with `file_contents_source_url` cleared
  // before drop to mirror lossy OS pasteboards), and populates `out_html` with
  // any `HtmlType` strings submitted to `ContentAnalysisDelegate`.
  void RunWebDragAndCaptureDlpHtml(const GURL& image_src_url,
                                   const GURL& link_url,
                                   std::vector<std::string>* out_html) {
    out_html->clear();
    bool scan_called = false;
    enterprise_connectors::ContentAnalysisDelegate::SetFactoryForTesting(
        base::BindLambdaForTesting(
            [&](content::WebContents* web_contents,
                enterprise_connectors::ContentAnalysisDelegate::Data data,
                enterprise_connectors::ContentAnalysisDelegate::
                    CompletionCallback callback,
                enterprise_connectors::DeepScanAccessPoint access_point) {
              scan_called = true;
              for (const auto& entry : data.text) {
                if (entry.format_type == ui::ClipboardFormatType::HtmlType()) {
                  out_html->push_back(entry.data);
                }
              }
              return enterprise_connectors::test::FakeContentAnalysisDelegate::
                  Create(base::DoNothing(),
                         base::BindRepeating([](const std::string&,
                                                const base::FilePath&) {
                           return enterprise_connectors::test::
                               FakeContentAnalysisDelegate::SuccessfulResponse(
                                   {"dlp"});
                         }),
                         "fake-dm-token", web_contents, std::move(data),
                         std::move(callback), access_point);
            }));
    base::ScopedClosureRunner reset_factory(
        base::BindOnce(&enterprise_connectors::ContentAnalysisDelegate::
                           ResetFactoryForTesting));

    const GURL page_url = embedded_test_server()->GetURL(
        "a.com", "/drag_and_drop/image_source.html");
    tabs::TabInterface* active_tab = GetTabListInterface()->GetActiveTab();
    ASSERT_TRUE(content::NavigateToURL(active_tab->GetContents(), page_url));

    ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * glic_instance,
                         OpenGlicForActiveTab());
    ASSERT_OK(WaitForGlicClient());

    content::DropData drop_data;
    drop_data.file_contents = {0x89, 0x50, 0x4E, 0x47};
    drop_data.file_contents_source_url = image_src_url;
    drop_data.url_infos.emplace_back(link_url, u"linked-page");

    content::SimulateDragStartForTesting(
        active_tab->GetContents()->GetPrimaryMainFrame(), &drop_data);

    // Simulate OS pasteboards stripping `file_contents_source_url` before drop.
    drop_data.file_contents_source_url = GURL();

    content::WebContents* glic_contents =
        glic_instance->host().active_web_contents();
    ASSERT_TRUE(glic_contents);
    glic::StartDragAndDropInvoke(glic_contents, drop_data);

    ASSERT_TRUE(base::test::RunUntil([&]() { return scan_called; }));
  }

 private:
  ScopedPageContextEligibilityForTesting scoped_eligibility_;
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(GlicDragAndDropDlpMarkupBrowserTest,
                       LinkedImageUsesImageSrcUrlInDlpMarkup) {
  const GURL image_url = embedded_test_server()->GetURL(
      "a.com", "/drag_and_drop/cors-allowed.jpg");
  const GURL link_url = embedded_test_server()->GetURL("b.com", "/linked-page");

  std::vector<std::string> html;
  ASSERT_NO_FATAL_FAILURE(
      RunWebDragAndCaptureDlpHtml(image_url, link_url, &html));
  ASSERT_EQ(html.size(), 1u);
  EXPECT_THAT(html[0], testing::HasSubstr(image_url.spec()));
  EXPECT_THAT(html[0], testing::Not(testing::HasSubstr(link_url.spec())));
}

IN_PROC_BROWSER_TEST_F(GlicDragAndDropDlpMarkupBrowserTest,
                       MissingImageSrcUrlOmitsDlpImageMarkup) {
  const GURL link_url = embedded_test_server()->GetURL("b.com", "/linked-page");

  std::vector<std::string> html;
  ASSERT_NO_FATAL_FAILURE(RunWebDragAndCaptureDlpHtml(GURL(), link_url, &html));
  EXPECT_TRUE(html.empty());
}

IN_PROC_BROWSER_TEST_F(GlicDragAndDropDlpMarkupBrowserTest,
                       DataImageSrcUrlOmitsDlpImageMarkup) {
  const GURL link_url = embedded_test_server()->GetURL("b.com", "/linked-page");

  std::vector<std::string> html;
  ASSERT_NO_FATAL_FAILURE(RunWebDragAndCaptureDlpHtml(
      GURL("data:image/png;base64,iVBORw0KGgo="), link_url, &html));
  EXPECT_TRUE(html.empty());
}

IN_PROC_BROWSER_TEST_F(GlicDragAndDropDlpMarkupBrowserTest,
                       FileImageSrcUrlOmitsDlpImageMarkup) {
  const GURL link_url = embedded_test_server()->GetURL("b.com", "/linked-page");

  std::vector<std::string> html;
  ASSERT_NO_FATAL_FAILURE(
      RunWebDragAndCaptureDlpHtml(GURL("file:///etc/passwd"), link_url, &html));
  EXPECT_TRUE(html.empty());
}

}  // namespace
}  // namespace glic
