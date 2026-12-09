// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/extensions/api/pdf_viewer_private/pdf_viewer_private_api.h"

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/callback_list.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/test/bind.h"
#include "base/test/values_test_util.h"
#include "chrome/browser/extensions/extension_service_test_base.h"
#include "chrome/browser/pdf/pdf_handler_stream_delegate.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/interaction/browser_elements.h"
#include "chrome/browser/ui/tabs/tab_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/test_tab_strip_model_delegate.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "components/pdf/common/constants.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/web_contents_tester.h"
#include "extensions/browser/api/constants.h"
#include "extensions/browser/api_test_utils.h"
#include "extensions/browser/mime_handler/mime_handler_stream_manager.h"
#include "extensions/browser/mime_handler/mime_handler_test_helpers.h"
#include "extensions/browser/mime_handler/stream_container.h"
#include "pdf/buildflags.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "ui/base/interaction/element_test_util.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/base/unowned_user_data/unowned_user_data_host.h"

#if BUILDFLAG(ENABLE_PDF_SAVE_TO_DRIVE)
#include "base/strings/string_number_conversions.h"
#include "chrome/browser/extensions/extension_tab_util.h"
#include "chrome/browser/save_to_drive/content_reader.h"
#include "chrome/browser/save_to_drive/save_to_drive_event_dispatcher.h"
#include "chrome/browser/save_to_drive/save_to_drive_flow.h"
#include "chrome/browser/save_to_drive/save_to_drive_utils.h"
#include "chrome/browser/ui/hats/hats_service_factory.h"
#include "chrome/browser/ui/hats/mock_hats_service.h"
#include "chrome/browser/ui/save_to_drive/get_account.h"
#include "chrome/common/extensions/api/pdf_viewer_private.h"
#include "extensions/browser/test_event_router.h"
#include "extensions/common/error_utils.h"
#endif  // BUILDFLAG(ENABLE_PDF_SAVE_TO_DRIVE)

namespace extensions {

namespace {

constexpr char kSampleSetPdfPluginAttributesArgs[] = R"([{
  "backgroundColor": 10.0,
  "allowJavascript": false,
}])";

#if BUILDFLAG(ENABLE_PDF_SAVE_TO_DRIVE)
using save_to_drive::SaveToDriveFlow;

class MockSaveToDriveFlow : public SaveToDriveFlow {
 public:
  MockSaveToDriveFlow(
      content::RenderFrameHost* render_frame_host,
      std::unique_ptr<save_to_drive::SaveToDriveEventDispatcher>
          event_dispatcher,
      std::unique_ptr<save_to_drive::ContentReader> content_reader,
      std::unique_ptr<save_to_drive::AccountChooser> account_chooser,
      HatsService* hats_service)
      : SaveToDriveFlow(render_frame_host,
                        std::move(event_dispatcher),
                        std::move(content_reader),
                        std::move(account_chooser),
                        hats_service) {}
  MOCK_METHOD(void, Run, (), (override));
  MOCK_METHOD(void, Stop, (), (override));
};
#endif  // BUILDFLAG(ENABLE_PDF_SAVE_TO_DRIVE)

}  // namespace

class PdfViewerPrivateApiUnitTest : public ChromeRenderViewHostTestHarness {
 public:
  PdfViewerPrivateApiUnitTest() = default;

  PdfViewerPrivateApiUnitTest(const PdfViewerPrivateApiUnitTest&) = delete;
  PdfViewerPrivateApiUnitTest& operator=(const PdfViewerPrivateApiUnitTest&) =
      delete;

  ~PdfViewerPrivateApiUnitTest() override = default;

 protected:
  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();

    mime_handler::MimeHandlerStreamManager::Create(web_contents());

    // For testing purposes, `main_rfh()` represents the extension's
    // embedder's frame host, while `extension_host` represents the
    // extension's frame host. The embedder's frame host is the parent of the
    // extension's frame host.
    auto* main_host_tester = content::RenderFrameHostTester::For(main_rfh());
    main_host_tester->InitializeRenderFrameIfNeeded();
    extension_host_ = main_host_tester->AppendChild("extension_host");
#if BUILDFLAG(ENABLE_PDF_SAVE_TO_DRIVE)
    event_router_ = extensions::CreateAndUseTestEventRouter(browser_context());
    create_save_to_drive_flow_callback_ =
        base::BindRepeating(&PdfViewerPrivateApiUnitTest::CreateSaveToDriveFlow,
                            base::Unretained(this));
    SaveToDriveFlow::SetCreateCallbackForTesting(
        &create_save_to_drive_flow_callback_);
    SaveToDriveFlow::SetSkipValidateTabForTesting(true);
#endif  // BUILDFLAG(ENABLE_PDF_SAVE_TO_DRIVE)
  }

  void TearDown() override {
    extension_host_ = nullptr;
#if BUILDFLAG(ENABLE_PDF_SAVE_TO_DRIVE)
    SaveToDriveFlow::SetCreateCallbackForTesting(nullptr);
    SaveToDriveFlow::SetSkipValidateTabForTesting(false);
    create_save_to_drive_flow_callback_.Reset();
    flow_ = nullptr;
    event_router_ = nullptr;
    hats_service_ = nullptr;
#endif  // BUILDFLAG(ENABLE_PDF_SAVE_TO_DRIVE)

    web_contents()->RemoveUserData(
        mime_handler::MimeHandlerStreamManager::UserDataKey());
    ChromeRenderViewHostTestHarness::TearDown();
  }

  mime_handler::MimeHandlerStreamManager* mime_handler_stream_manager() {
    return mime_handler::MimeHandlerStreamManager::FromWebContents(
        web_contents());
  }

  content::RenderFrameHost* extension_host() { return extension_host_; }

#if BUILDFLAG(ENABLE_PDF_SAVE_TO_DRIVE)
  HatsService* hats_service() {
    if (!hats_service_) {
      hats_service_ = static_cast<MockHatsService*>(
          HatsServiceFactory::GetInstance()->SetTestingFactoryAndUse(
              profile(), base::BindRepeating(&BuildMockHatsService)));
    }
    return hats_service_;
  }
#endif  // BUILDFLAG(ENABLE_PDF_SAVE_TO_DRIVE)

  // Create a claimed stream container in
  // `mime_handler::MimeHandlerStreamManager`. This updates `extension_host_`,
  // since the navigation deletes the embedder frame host's child frame hosts.
  void CreateAndClaimStreamContainer() {
    extension_host_ = nullptr;

    content::RenderFrameHost* embedder_host =
        content::NavigationSimulator::NavigateAndCommitFromDocument(
            GURL("https://original_url1"), main_rfh());
    mime_handler::MimeHandlerStreamManager::Create(web_contents());

    auto* manager = mime_handler_stream_manager();
    manager->AddStreamContainer(
        embedder_host->GetFrameTreeNodeId(), "internal_id",
        extensions::mime_handler::GenerateSampleStreamContainer(1),
        std::make_unique<pdf::PdfHandlerStreamDelegate>(),
        mime_handler::kFakeNavigationId);
    manager->ClaimStreamInfoForTesting(embedder_host);

    // After navigation, the extension host needs to be appended again.
    auto* embedder_host_tester =
        content::RenderFrameHostTester::For(embedder_host);
    embedder_host_tester->InitializeRenderFrameIfNeeded();
    extension_host_ = embedder_host_tester->AppendChild("extension_host");
  }

#if BUILDFLAG(ENABLE_PDF_SAVE_TO_DRIVE)
  SaveToDriveFlow* CreateSaveToDriveFlow(
      content::RenderFrameHost* render_frame_host,
      std::unique_ptr<save_to_drive::SaveToDriveEventDispatcher>
          event_dispatcher,
      std::unique_ptr<save_to_drive::ContentReader> content_reader,
      std::unique_ptr<save_to_drive::AccountChooser> account_chooser,
      HatsService* hats_service) {
    if (flow_) {
      ADD_FAILURE() << "SaveToDriveFlow already exists";
      return nullptr;
    }
    flow_ = std::make_unique<MockSaveToDriveFlow>(
        main_rfh(), std::move(event_dispatcher), std::move(content_reader),
        std::move(account_chooser), hats_service);
    return flow_.get();
  }
#endif  // BUILDFLAG(ENABLE_PDF_SAVE_TO_DRIVE)

 private:
#if BUILDFLAG(ENABLE_PDF_SAVE_TO_DRIVE)
  raw_ptr<extensions::TestEventRouter> event_router_ = nullptr;
  SaveToDriveFlow::CreateCallback create_save_to_drive_flow_callback_;
  std::unique_ptr<MockSaveToDriveFlow> flow_;
  raw_ptr<HatsService> hats_service_ = nullptr;
#endif  // BUILDFLAG(ENABLE_PDF_SAVE_TO_DRIVE)
  raw_ptr<content::RenderFrameHost> extension_host_ = nullptr;
};

// Getting the stream info should fail if there isn't an embedder host.
TEST_F(PdfViewerPrivateApiUnitTest, GetStreamInfoNoEmbedderHost) {
  auto function = base::MakeRefCounted<PdfViewerPrivateGetStreamInfoFunction>();
  function->SetRenderFrameHost(main_rfh());

  EXPECT_EQ("Failed to get StreamContainer",
            api_test_utils::RunFunctionAndReturnError(function.get(), "[]",
                                                      profile()));
}

// Getting the stream info should fail if there isn't an existing stream
// container.
TEST_F(PdfViewerPrivateApiUnitTest, GetStreamInfoNoStreamContainer) {
  auto function = base::MakeRefCounted<PdfViewerPrivateGetStreamInfoFunction>();
  function->SetRenderFrameHost(extension_host());

  EXPECT_EQ("Failed to get StreamContainer",
            api_test_utils::RunFunctionAndReturnError(function.get(), "[]",
                                                      profile()));
}

// Succeed in getting the stream info if there's an existing stream container.
TEST_F(PdfViewerPrivateApiUnitTest, GetStreamInfoValid) {
  constexpr char kExpectedStreamInfo[] = R"({
    "embedded": true,
    "originalUrl": "https://original_url1/",
    "streamUrl": "stream://url1",
    "tabId": 1
  })";

  CreateAndClaimStreamContainer();

  auto function = base::MakeRefCounted<PdfViewerPrivateGetStreamInfoFunction>();
  function->SetRenderFrameHost(extension_host());

  std::optional<base::Value> result =
      api_test_utils::RunFunctionAndReturnSingleResult(function.get(), "[]",
                                                       profile());
  ASSERT_TRUE(result);
  base::DictValue* result_dict = result->GetIfDict();
  ASSERT_TRUE(result_dict);

  EXPECT_THAT(*result_dict, base::test::IsJson(kExpectedStreamInfo));
}

// Succeed in setting tab title for a full-page PDF.
TEST_F(PdfViewerPrivateApiUnitTest, SetPdfDocumentTitleFullPagePdf) {
  auto function =
      base::MakeRefCounted<PdfViewerPrivateSetPdfDocumentTitleFunction>();
  function->SetRenderFrameHost(extension_host());

  // Simulate full-page PDF by setting the MIME type of `web_contents()` to
  // "application/pdf".
  content::WebContentsTester::For(web_contents())
      ->SetMainFrameMimeType(pdf::kPDFMimeType);

  ASSERT_TRUE(api_test_utils::RunFunction(function.get(),
                                          "[\"PDF title test\"]", profile()));

  const std::u16string kExpectedTitle = u"PDF title test";
  EXPECT_EQ(kExpectedTitle, web_contents()
                                ->GetController()
                                .GetLastCommittedEntry()
                                ->GetTitleForDisplay());
  EXPECT_EQ(kExpectedTitle, web_contents()->GetTitle());
}

// The following test validates that the DCHECK fails if `setPdfDocumentTitle`
// is not called from a full-page PDF. Outside of debug builds, this will kill
// the renderer rather than crash, hence the test is only run in debug builds.
#ifndef NDEBUG
TEST_F(PdfViewerPrivateApiUnitTest, SetPdfDocumentTitleEmbeddedPdf) {
  auto function =
      base::MakeRefCounted<PdfViewerPrivateSetPdfDocumentTitleFunction>();
  function->SetRenderFrameHost(extension_host());

  // Simulate embedded PDF by setting the MIME type of `web_contents()` to
  // "text/html".
  content::WebContentsTester::For(web_contents())
      ->SetMainFrameMimeType("text/html");

  // Setting title should crash if it's not a full-page PDF.
  ASSERT_DEATH(api_test_utils::RunFunction(function.get(),
                                           "[\"PDF title test\"]", profile()),
               "");
}
#endif

// Getting the stream info should fail if there isn't an embedder host.
TEST_F(PdfViewerPrivateApiUnitTest, SetPdfPluginAttributesNoEmbedderHost) {
  auto function =
      base::MakeRefCounted<PdfViewerPrivateSetPdfPluginAttributesFunction>();
  function->SetRenderFrameHost(main_rfh());

  EXPECT_EQ("Failed to get StreamContainer",
            api_test_utils::RunFunctionAndReturnError(
                function.get(), kSampleSetPdfPluginAttributesArgs, profile()));
}

// Setting PDF plugin attributes should fail if there isn't an existing stream
// container.
TEST_F(PdfViewerPrivateApiUnitTest, SetPdfPluginAttributesNoStreamContainer) {
  auto function =
      base::MakeRefCounted<PdfViewerPrivateSetPdfPluginAttributesFunction>();
  function->SetRenderFrameHost(extension_host());

  EXPECT_EQ("Failed to get StreamContainer",
            api_test_utils::RunFunctionAndReturnError(
                function.get(), kSampleSetPdfPluginAttributesArgs, profile()));
}

// Succeed in setting PDF plugin attributes if there's an existing stream
// container.
TEST_F(PdfViewerPrivateApiUnitTest, SetPdfPluginAttributesValid) {
  CreateAndClaimStreamContainer();

  auto function =
      base::MakeRefCounted<PdfViewerPrivateSetPdfPluginAttributesFunction>();
  function->SetRenderFrameHost(extension_host());

  ASSERT_TRUE(api_test_utils::RunFunction(
      function.get(), kSampleSetPdfPluginAttributesArgs, profile()));

  base::WeakPtr<StreamContainer> stream =
      mime_handler_stream_manager()->GetStreamContainer(main_rfh());
  ASSERT_TRUE(stream);
  auto& attributes = stream->pdf_plugin_attributes();
  EXPECT_EQ(attributes->background_color, 10);
  EXPECT_FALSE(attributes->allow_javascript);
}

// Succeed in setting PDF plugin attributes with JavaScript allowed.
TEST_F(PdfViewerPrivateApiUnitTest,
       SetPdfPluginAttributesValidAllowJavaScript) {
  constexpr char kSetPdfPluginAttributesArgs[] = R"([{
    "backgroundColor": 500.0,
    "allowJavascript": true,
  }])";

  CreateAndClaimStreamContainer();

  auto function =
      base::MakeRefCounted<PdfViewerPrivateSetPdfPluginAttributesFunction>();
  function->SetRenderFrameHost(extension_host());

  ASSERT_TRUE(api_test_utils::RunFunction(
      function.get(), kSetPdfPluginAttributesArgs, profile()));

  base::WeakPtr<StreamContainer> stream =
      mime_handler_stream_manager()->GetStreamContainer(main_rfh());
  ASSERT_TRUE(stream);
  auto& attributes = stream->pdf_plugin_attributes();
  ASSERT_TRUE(attributes);
  EXPECT_EQ(attributes->background_color, 500);
  EXPECT_TRUE(attributes->allow_javascript);
}

// Fail to set the PDF plugin attributes if the background color is not an
// integer.
TEST_F(PdfViewerPrivateApiUnitTest,
       SetPdfPluginAttributesBackgroundColorInvalidInteger) {
  constexpr char kSetPdfPluginAttributesArgs[] = R"([{
    "backgroundColor": 10.1,
    "allowJavascript": false,
  }])";

  CreateAndClaimStreamContainer();

  auto function =
      base::MakeRefCounted<PdfViewerPrivateSetPdfPluginAttributesFunction>();
  function->SetRenderFrameHost(extension_host());

  EXPECT_EQ("Background color is not an integer",
            api_test_utils::RunFunctionAndReturnError(
                function.get(), kSetPdfPluginAttributesArgs, profile()));
}

// Fail to set the PDF plugin attributes if the background color is negative.
TEST_F(PdfViewerPrivateApiUnitTest,
       SetPdfPluginAttributesBackgroundColorNegative) {
  constexpr char kSetPdfPluginAttributesArgs[] = R"([{
    "backgroundColor": -10.0,
    "allowJavascript": false,
  }])";

  CreateAndClaimStreamContainer();

  auto function =
      base::MakeRefCounted<PdfViewerPrivateSetPdfPluginAttributesFunction>();
  function->SetRenderFrameHost(extension_host());

  EXPECT_EQ("Background color out of bounds",
            api_test_utils::RunFunctionAndReturnError(
                function.get(), kSetPdfPluginAttributesArgs, profile()));
}

// Fail to set the PDF plugin attributes if the background color isn't within
// range of a uint32_t.
TEST_F(PdfViewerPrivateApiUnitTest,
       SetPdfPluginAttributesBackgroundColorUpperBound) {
  constexpr char kSetPdfPluginAttributesArgs[] = R"([{
    "backgroundColor": 4294967296.0,
    "allowJavascript": false,
  }])";

  CreateAndClaimStreamContainer();

  auto function =
      base::MakeRefCounted<PdfViewerPrivateSetPdfPluginAttributesFunction>();
  function->SetRenderFrameHost(extension_host());

  EXPECT_EQ("Background color out of bounds",
            api_test_utils::RunFunctionAndReturnError(
                function.get(), kSetPdfPluginAttributesArgs, profile()));
}

#if BUILDFLAG(ENABLE_PDF_SAVE_TO_DRIVE)
// Succeed in sending a request to save a PDF to Drive.
TEST_F(PdfViewerPrivateApiUnitTest, SaveToDrive) {
  CreateAndClaimStreamContainer();
  auto function = base::MakeRefCounted<PdfViewerPrivateSaveToDriveFunction>();
  function->SetRenderFrameHost(extension_host());

  EXPECT_TRUE(
      api_test_utils::RunFunction(function, R"(["ORIGINAL"])", profile()));
}

// Failed in sending a request to save a PDF to Drive when there is no valid
// browser tab.
// There is no active browser in unit test, so by default, this error message
// should be returned. `SaveToDriveFlow::SetSkipValidateTabForTesting(true)` is
// called in test setup to bypass this check, so set false is called for this
// test.
TEST_F(PdfViewerPrivateApiUnitTest, SaveToDriveNoActiveBrowser) {
  SaveToDriveFlow::SetSkipValidateTabForTesting(false);

  CreateAndClaimStreamContainer();
  auto function = base::MakeRefCounted<PdfViewerPrivateSaveToDriveFunction>();
  function->SetRenderFrameHost(extension_host());

  EXPECT_EQ(
      ErrorUtils::FormatErrorMessage(
          kTabNotFoundError,
          base::NumberToString(save_to_drive::GetTabId(extension_host()))),
      api_test_utils::RunFunctionAndReturnError(function, R"(["ORIGINAL"])",
                                                profile()));
}

// Failed in sending a request to save a PDF to Drive if there is already a
// request in progress.
TEST_F(PdfViewerPrivateApiUnitTest, SaveToDriveFailedIfAlreadyInProgress) {
  CreateAndClaimStreamContainer();
  {
    // Create a new flow to simulate the previous request is in progress.
    SaveToDriveFlow::CreateForCurrentDocument(extension_host(), nullptr,
                                              nullptr, nullptr, hats_service());
    auto* flow = SaveToDriveFlow::GetForCurrentDocument(extension_host());
    ASSERT_TRUE(flow);
  }
  {
    auto function = base::MakeRefCounted<PdfViewerPrivateSaveToDriveFunction>();
    function->SetRenderFrameHost(extension_host());

    EXPECT_EQ("An upload is already in progress",
              api_test_utils::RunFunctionAndReturnError(
                  function.get(), R"(["ORIGINAL"])", profile()));
  }
}

// Succeed in sending a request to save a PDF to Drive after the previous
// request is canceled.
TEST_F(PdfViewerPrivateApiUnitTest, SaveToDriveCanceledAndStartNew) {
  CreateAndClaimStreamContainer();
  {
    // Create a new flow to simulate the previous request is canceled.
    SaveToDriveFlow::CreateForCurrentDocument(extension_host(), nullptr,
                                              nullptr, nullptr, hats_service());
    auto* flow = SaveToDriveFlow::GetForCurrentDocument(extension_host());
    ASSERT_TRUE(flow);
    flow->Stop();
  }
  {
    auto function = base::MakeRefCounted<PdfViewerPrivateSaveToDriveFunction>();
    function->SetRenderFrameHost(extension_host());

    EXPECT_TRUE(api_test_utils::RunFunction(function.get(), R"(["ORIGINAL"])",
                                            profile()));
  }
}

// The request to save a PDF to Drive should fail if the event dispatcher
// fails to be created.
TEST_F(PdfViewerPrivateApiUnitTest, SaveToDriveFailedIfEventDispatcherNull) {
  // Don't create stream container so that event dispatcher fails to be created.
  auto function = base::MakeRefCounted<PdfViewerPrivateSaveToDriveFunction>();
  function->SetRenderFrameHost(extension_host());

  EXPECT_EQ("Failed to create event dispatcher",
            api_test_utils::RunFunctionAndReturnError(
                function.get(), R"(["ORIGINAL"])", profile()));
}

// Succeed in sending a request to cancel the previous request to save a PDF
// to Drive.
TEST_F(PdfViewerPrivateApiUnitTest, SaveToDriveCancelUpload) {
  CreateAndClaimStreamContainer();
  {
    // Create a new flow to simulate the previous request is in progress.
    SaveToDriveFlow::CreateForCurrentDocument(extension_host(), nullptr,
                                              nullptr, nullptr, hats_service());
    auto* flow = SaveToDriveFlow::GetForCurrentDocument(extension_host());
    ASSERT_TRUE(flow);
  }
  {
    auto function = base::MakeRefCounted<PdfViewerPrivateSaveToDriveFunction>();
    function->SetRenderFrameHost(extension_host());
    EXPECT_TRUE(
        api_test_utils::RunFunction(function.get(), R"([])", profile()));
  }
}

// Succeed in sending a request to cancel the previous request to save a PDF
// to Drive.
TEST_F(PdfViewerPrivateApiUnitTest, SaveToDriveCancelUploadFailedIfNoUpload) {
  CreateAndClaimStreamContainer();
  auto function = base::MakeRefCounted<PdfViewerPrivateSaveToDriveFunction>();
  function->SetRenderFrameHost(extension_host());
  EXPECT_EQ("Failed to get SaveToDriveFlow",
            api_test_utils::RunFunctionAndReturnError(function.get(), R"([])",
                                                      profile()));
}

#endif  // BUILDFLAG(ENABLE_PDF_SAVE_TO_DRIVE)

namespace {

class TestBrowserElements : public BrowserElements {
 public:
  DECLARE_SAFE_CAST_TARGET()
  TestBrowserElements(BrowserWindowInterface& browser,
                      ui::ElementContext element_context)
      : BrowserElements(browser), element_context_(element_context) {}
  ui::ElementContext GetContext() override { return element_context_; }

 private:
  const ui::ElementContext element_context_;
};
DEFINE_SAFE_CAST_TARGET(TestBrowserElements)

}  // namespace

TEST_F(PdfViewerPrivateApiUnitTest, ReportEditPdfCujEvent) {
  const tabs::TabModel::PreventFeatureInitializationForTesting prevent;
  ui::UnownedUserDataHost user_data_host;
  testing::NiceMock<MockBrowserWindowInterface> browser;
  TestTabStripModelDelegate delegate;
  TabStripModel model(&delegate, profile());
  delegate.SetBrowserWindowInterface(&browser);
  ON_CALL(browser, GetTabStripModel()).WillByDefault(testing::Return(&model));
  ON_CALL(browser, GetUnownedUserDataHost())
      .WillByDefault(testing::ReturnRef(user_data_host));
  ON_CALL(browser, GetProfile()).WillByDefault(testing::Return(profile()));
  ON_CALL(browser, GetType())
      .WillByDefault(
          testing::Return(BrowserWindowInterface::Type::TYPE_NORMAL));
  ON_CALL(browser, IsDeleteScheduled()).WillByDefault(testing::Return(false));

  const auto element_context =
      ui::ElementContext::CreateFakeContextForTesting(&browser);
  TestBrowserElements elements(browser, element_context);
  ui::test::TestElement browser_view(kBrowserViewElementId, element_context);
  browser_view.Show();

  // Declared before `subs` so subscriptions unregister before `events` is
  // destroyed.
  std::vector<ui::CustomElementEventType> events;
  std::vector<base::CallbackListSubscription> subs;
  auto* tracker = ui::ElementTracker::GetElementTracker();
  for (ui::CustomElementEventType event : {
           kEditPdfEnteredDrawModeEventId,
           kEditPdfEnteredTextModeEventId,
           kEditPdfSavedEventId,
           kEditPdfPrintedEventId,
           kEditPdfExitedDirtyEventId,
           kEditPdfExitedCleanEventId,
       }) {
    subs.push_back(tracker->AddCustomEventCallback(
        event, kBrowserViewElementId, element_context,
        base::BindLambdaForTesting(
            [&events, event](ui::TrackedElement* /*element*/) {
              events.push_back(event);
            })));
  }

  model.AppendWebContents(CreateTestWebContents(), /*foreground=*/true);
  content::WebContents* wc = model.GetWebContentsAt(0);
  auto run_event = [&](content::RenderFrameHost* rfh, std::string_view event) {
    auto fn =
        base::MakeRefCounted<PdfViewerPrivateReportEditPdfCujEventFunction>();
    if (rfh) {
      fn->SetRenderFrameHost(rfh);
    }
    EXPECT_TRUE(api_test_utils::RunFunction(
        fn.get(), std::string("[\"") + std::string(event) + "\"]", profile()));
  };

  auto claim_stream = [&](bool embedded) -> content::RenderFrameHost* {
    wc->RemoveUserData(mime_handler::MimeHandlerStreamManager::UserDataKey());
    content::RenderFrameHost* embedder =
        content::NavigationSimulator::NavigateAndCommitFromDocument(
            GURL("https://original_url1"), wc->GetPrimaryMainFrame());
    mime_handler::MimeHandlerStreamManager::Create(wc);
    auto* manager = mime_handler::MimeHandlerStreamManager::FromWebContents(wc);
    manager->AddStreamContainer(
        embedder->GetFrameTreeNodeId(), "internal_id",
        mime_handler::GenerateSampleStreamContainer(1, embedded),
        std::make_unique<pdf::PdfHandlerStreamDelegate>(),
        mime_handler::kFakeNavigationId);
    manager->ClaimStreamInfoForTesting(embedder);
    auto* tester = content::RenderFrameHostTester::For(embedder);
    tester->InitializeRenderFrameIfNeeded();
    return tester->AppendChild("extension_host");
  };

  // Null RFH, missing embedder host, and missing `StreamContainer` are no-ops.
  auto* main_tester =
      content::RenderFrameHostTester::For(wc->GetPrimaryMainFrame());
  main_tester->InitializeRenderFrameIfNeeded();
  content::RenderFrameHost* unbacked_ext_host =
      main_tester->AppendChild("extension_host");
  run_event(nullptr, "ENTERED_DRAW_MODE");
  run_event(wc->GetPrimaryMainFrame(), "ENTERED_DRAW_MODE");
  run_event(unbacked_ext_host, "ENTERED_DRAW_MODE");
  EXPECT_THAT(events, testing::IsEmpty());

  // Embedded PDFs are ignored.
  content::RenderFrameHost* embedded_ext_host = claim_stream(/*embedded=*/true);
  run_event(embedded_ext_host, "ENTERED_DRAW_MODE");
  EXPECT_THAT(events, testing::IsEmpty());

  // Full-page PDFs forward all `EditPdfCujEvent` enum values.
  content::RenderFrameHost* full_page_ext_host =
      claim_stream(/*embedded=*/false);
  run_event(full_page_ext_host, "ENTERED_DRAW_MODE");
  run_event(full_page_ext_host, "MARKED_DIRTY");
  run_event(full_page_ext_host, "EDITED_SAVE_SUCCEEDED");
  run_event(full_page_ext_host, "ENTERED_TEXT_MODE");
  run_event(full_page_ext_host, "MARKED_DIRTY");
  run_event(full_page_ext_host, "MARKED_CLEAN");
  run_event(full_page_ext_host, "EXITED_ANNOTATION_MODE");
  run_event(full_page_ext_host, "ENTERED_TEXT_MODE");
  run_event(full_page_ext_host, "EXITED_ANNOTATION_MODE");
  run_event(full_page_ext_host, "ENTERED_DRAW_MODE");
  run_event(full_page_ext_host, "MARKED_DIRTY");
  run_event(full_page_ext_host, "SAVE_ORIGINAL_CLICKED");
  EXPECT_THAT(events,
              testing::ElementsAre(
                  kEditPdfEnteredDrawModeEventId, kEditPdfSavedEventId,
                  kEditPdfEnteredTextModeEventId, kEditPdfExitedDirtyEventId,
                  kEditPdfEnteredTextModeEventId, kEditPdfExitedCleanEventId,
                  kEditPdfEnteredDrawModeEventId, kEditPdfExitedDirtyEventId));

  wc->RemoveUserData(mime_handler::MimeHandlerStreamManager::UserDataKey());
  model.CloseAllTabs();
  delegate.SetBrowserWindowInterface(nullptr);
}

}  // namespace extensions
