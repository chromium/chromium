// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/command_line.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/path_service.h"
#include "base/strings/stringprintf.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_panel_controller.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_service_factory.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_web_contents_user_data.h"
#include "chrome/browser/extensions/component_loader.h"
#include "chrome/browser/extensions/extension_mocha_browser_test.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/tabs/page_context_eligibility_helper.h"
#include "chrome/common/chrome_paths.h"
#include "chrome/common/extensions/extension_constants.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/contextual_search/contextual_search_session_handle.h"
#include "components/contextual_tasks/public/contextual_task.h"
#include "components/contextual_tasks/public/contextual_tasks_service.h"
#include "components/contextual_tasks/public/features.h"
#include "components/optimization_guide/content/browser/page_context_eligibility_observer.h"
#include "components/sessions/content/session_tab_helper.h"
#include "components/sessions/core/session_id.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/common/extension.h"
#include "extensions/common/extension_features.h"
#include "net/http/http_status_code.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"
#include "services/network/public/cpp/network_switches.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/omnibox_proto/chrome_aim_entry_point.pb.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "url/gurl.h"

namespace extensions {

namespace {

// A 1x1 PNG used as a stand-in Lens region crop.
constexpr char kCropDataUri[] =
    "data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAQAAAC1HAwCAAAAC0"
    "lEQVR42mNkYAAAAAYAAjCB0C8AAAAASUVORK5CYII=";

// Serves stand-in pages for Search, sample browsed articles, and webfont
// stylesheets requested by tab_picker_font.js.
std::unique_ptr<net::test_server::HttpResponse> HandleTestRequest(
    const net::test_server::HttpRequest& request) {
  auto response = std::make_unique<net::test_server::BasicHttpResponse>();
  response->set_code(net::HTTP_OK);

  if (request.relative_url.starts_with("/search")) {
    // Disable pointer hit-testing on the iframe so a resting cursor cannot
    // hover the trigger and open the menu before suiteSetup runs.
    response->set_content(
        "<html><head><title>Search results</title></head>"
        "<body><iframe id=\"extension-page\" "
        "style=\"width: 300px; height: 60px; pointer-events: none;\">"
        "</iframe></body></html>");
    response->set_content_type("text/html");
    return response;
  }
  if (request.relative_url == "/article1") {
    response->set_content(
        "<html><head><title>First Article</title></head>"
        "<body>First Article</body></html>");
    response->set_content_type("text/html");
    return response;
  }
  if (request.relative_url == "/article2") {
    response->set_content(
        "<html><head><title>Second Article</title></head>"
        "<body>Second Article</body></html>");
    response->set_content_type("text/html");
    return response;
  }
  if (request.relative_url.starts_with("/css2")) {
    response->set_content("/* stub font stylesheet */");
    response->set_content_type("text/css");
    return response;
  }
  return nullptr;
}

}  // namespace

// Runs Mocha tests in the Contextual Tasks component extension's shipped pages,
// embedded in a Search results page the way Search embeds them. Unlike the
// WebUI-hosted tests in chrome/test/data/webui/contextual_tasks/, these test
// the shipped bundles, origin, strings and Mojo interfaces. The harness's
// test-only switch adds chrome://webui-test to the extension's CSP, so the
// tests use the same helpers as WebUI tests. The extension also crashes
// development builds on any JS error, so these tests fail if the shipped pages
// throw.
class ContextualTasksExtensionMochaTest : public ExtensionMochaBrowserTest {
 public:
  ContextualTasksExtensionMochaTest() {
    // kContextualTasksRearchitecture is what gives the extension's pages their
    // Mojo interfaces, as in production.
    feature_list_.InitWithFeatures(
        {extensions_features::kApiContextualTasksPrivate,
         contextual_tasks::kContextualTasks,
         contextual_tasks::kContextualTasksRearchitecture,
         contextual_tasks::kContextualTasksForceEntryPointEligibility},
        {});
    // The extension has a background service worker, so it isn't loaded in
    // tests by default.
    ComponentLoader::EnableBackgroundExtensionsForTesting();

    // The extension makes its pages web accessible to google.com, so serve the
    // Search page from there. The server has to start before the command line
    // is set up, so that every host can be mapped to it.
    UseHttpsTestServer();
    net::EmbeddedTestServer::ServerCertificateConfig cert_config;
    cert_config.dns_names = {"www.google.com", "example.com",
                             "fonts.googleapis.com", "fonts.gstatic.com"};
    embedded_test_server()->SetSSLConfig(cert_config);
    embedded_test_server()->RegisterRequestHandler(
        base::BindRepeating(&HandleTestRequest));
    EXPECT_TRUE(embedded_test_server()->Start());
  }

  // ExtensionMochaBrowserTest:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    ExtensionMochaBrowserTest::SetUpCommandLine(command_line);
    command_line->AppendSwitchASCII(
        network::switches::kHostResolverRules,
        base::StringPrintf("MAP * 127.0.0.1:%d",
                           embedded_test_server()->port()));
  }

  void SetUpOnMainThread() override {
    ExtensionMochaBrowserTest::SetUpOnMainThread();
    SetUpMochaTestProtocolHandler(
        base::PathService::CheckedGet(chrome::DIR_TEST_DATA)
            .AppendASCII("extensions")
            .AppendASCII("contextual_tasks"));
  }

 protected:
  const Extension* GetContextualTasksExtension() {
    return extension_registry()->enabled_extensions().GetByID(
        extension_misc::kContextualTasksExtensionId);
  }

  // Opens `url` in a new foreground tab and returns its WebContents. For
  // HTTP/HTTPS pages, waits until PageContextEligibilityHelper has resolved
  // the tab as eligible so GetRecentTabs() returns it deterministically.
  content::WebContents* OpenForegroundTab(const GURL& url) {
    if (!ui_test_utils::NavigateToURLWithDisposition(
            browser(), url, ui::mojom::WindowOpenDisposition::kNewForegroundTab,
            ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP)) {
      return nullptr;
    }
    content::WebContents* contents = GetActiveWebContents();
    if (!contents) {
      return nullptr;
    }
    if (url.SchemeIsHTTPOrHTTPS()) {
      tabs::TabInterface* tab = tabs::TabInterface::GetFromContents(contents);
      auto* helper =
          tab ? tabs::PageContextEligibilityHelper::From(tab) : nullptr;
      if (!helper || !base::test::RunUntil([&]() {
            return helper->GetLastKnownPageContextEligibility() ==
                   optimization_guide::PageContextEligibilityStatus::kEligible;
          })) {
        return nullptr;
      }
    }
    return contents;
  }

  // Opens the test's stand-in Search results page in the active tab.
  // `kHostResolverRules` routes www.google.com to the local
  // `embedded_test_server()`, where `HandleTestRequest()` serves `/search`.
  [[nodiscard]] bool OpenSearchPage() {
    return NavigateToURL(GetActiveWebContents(),
                         GURL("https://www.google.com/search?q=test"));
  }

  // Opens an eligible article tab and a Search results tab, then attaches the
  // article as a pending delayed tab on the Search tab's session.
  [[nodiscard]] bool OpenSearchPageWithPreselectedArticle() {
    const GURL article_url("https://example.com/article1");
    content::WebContents* article_contents = OpenForegroundTab(article_url);
    if (!article_contents) {
      return false;
    }
    tabs::TabInterface* article_tab =
        tabs::TabInterface::GetFromContents(article_contents);
    if (!article_tab) {
      return false;
    }
    const tabs::TabHandle tab_handle = article_tab->GetHandle();
    const SessionID session_tab_id =
        sessions::SessionTabHelper::IdForTab(article_contents);

    content::WebContents* search_contents =
        OpenForegroundTab(GURL("https://www.google.com/search?q=test"));
    if (!search_contents) {
      return false;
    }

    auto* user_data = contextual_tasks::ContextualTasksWebContentsUserData::
        GetOrCreateForWebContents(search_contents);
    user_data->RecordTabIdMapping(tab_handle, session_tab_id);
    contextual_search::ContextualSearchSessionHandle* session_handle =
        user_data->GetOrCreateContextualSessionHandle();
    if (!session_handle) {
      return false;
    }
    session_handle->AddPendingDelayedTab(session_tab_id, article_url,
                                         "First Article");
    return true;
  }

  // Creates a WebContents navigated to the stand-in Search results page,
  // transfers it into the Contextual Tasks side panel for a new task
  // associated with the active tab, and opens the panel. Returns the panel
  // WebContents, or null on failure.
  content::WebContents* OpenSearchPageInSidePanel() {
    content::WebContents* active_contents = GetActiveWebContents();
    auto* tasks_service =
        contextual_tasks::ContextualTasksServiceFactory::GetForProfile(
            profile());
    auto* panel_controller =
        contextual_tasks::ContextualTasksPanelController::From(
            browser_window_interface());
    if (!active_contents || !tasks_service || !panel_controller) {
      return nullptr;
    }
    contextual_tasks::ContextualTask task = tasks_service->CreateTask();
    tasks_service->AssociateTabWithTask(
        task.GetTaskId(),
        sessions::SessionTabHelper::IdForTab(active_contents));

    auto panel_contents = content::WebContents::Create(
        content::WebContents::CreateParams(profile()));
    // Navigate before transferring into the side panel, as a real tab transfer
    // does, so the side-panel navigation throttle does not cancel and rewrite
    // the initial stand-in Search navigation.
    if (!content::NavigateToURL(panel_contents.get(),
                                GURL("https://www.google.com/search?q=test"))) {
      return nullptr;
    }
    content::WebContents* raw_panel_contents = panel_contents.get();
    panel_controller->TransferWebContentsFromTab(task.GetTaskId(),
                                                 std::move(panel_contents));
    panel_controller->Show(
        /*transition_from_tab=*/false,
        omnibox::ChromeAimEntryPoint::UNKNOWN_AIM_ENTRY_POINT,
        /*use_no_animation=*/true);
    if (!contextual_tasks::ContextualTasksPanelController::IsWebContentsInPanel(
            raw_panel_contents) ||
        !panel_controller->IsPanelOpenForContextualTask() ||
        panel_controller->GetActiveWebContents() != raw_panel_contents) {
      return nullptr;
    }
    return raw_panel_contents;
  }

  // Loads `page_with_query` from the extension in `web_contents`'s Search page
  // iframe. Returns the iframe, or null on failure.
  content::RenderFrameHost* LoadInWebContentsWithQuery(
      content::WebContents* web_contents,
      const std::string& page_with_query) {
    const Extension* extension = GetContextualTasksExtension();
    if (!extension || !web_contents ||
        !content::NavigateIframeToURL(
            web_contents, "extension-page",
            extension->GetResourceURL(page_with_query))) {
      return nullptr;
    }
    return content::ChildFrameAt(web_contents->GetPrimaryMainFrame(), 0);
  }

  // Loads `page_with_query` from the extension in the Search page's iframe.
  // Returns the iframe, or null on failure.
  content::RenderFrameHost* LoadInSearchPageWithQuery(
      const std::string& page_with_query) {
    return LoadInWebContentsWithQuery(GetActiveWebContents(), page_with_query);
  }

  // Loads `page` from the extension in the Search page's iframe, with the cs=1
  // parameter that Search adds when it's in dark mode.
  content::RenderFrameHost* LoadInSearchPage(const std::string& page) {
    return LoadInSearchPageWithQuery(page + "?cs=1");
  }

  // Runs the tests in `test_file` that `trigger` selects, in the non-null
  // `frame`.
  [[nodiscard]] testing::AssertionResult RunTests(
      content::RenderFrameHost* frame,
      const std::string& test_file,
      const std::string& trigger = "mocha.run()") {
    return RunMochaTestsInFrame(frame, test_file, trigger);
  }

  // Opens the Search page, loads `page` in it, and runs the tests in
  // `test_file` that `trigger` selects.
  [[nodiscard]] testing::AssertionResult RunTestsInSearchPage(
      const std::string& page,
      const std::string& test_file,
      const std::string& trigger = "mocha.run()") {
    if (!OpenSearchPage()) {
      return testing::AssertionFailure() << "Couldn't open the Search page.";
    }
    content::RenderFrameHost* frame = LoadInSearchPage(page);
    if (!frame) {
      return testing::AssertionFailure()
             << "Couldn't load " << page << " in the Search page.";
    }
    return RunTests(frame, test_file, trigger);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(ContextualTasksExtensionMochaTest, TabPicker) {
  ASSERT_TRUE(OpenForegroundTab(GURL("https://example.com/article1")));
  ASSERT_TRUE(OpenForegroundTab(GURL("https://example.com/article2")));
  // Ineligible internal pages must not appear in the tab picker.
  ASSERT_TRUE(OpenForegroundTab(GURL("chrome://version")));
  ASSERT_TRUE(OpenForegroundTab(GURL("https://www.google.com/search?q=test")));

  content::RenderFrameHost* tab_picker = LoadInSearchPage("tab_picker.html");
  ASSERT_TRUE(tab_picker);

  EXPECT_TRUE(
      RunTests(tab_picker, "tab_picker_test.js", "runMochaSuite('TabPicker')"));
}

IN_PROC_BROWSER_TEST_F(ContextualTasksExtensionMochaTest,
                       TabPickerUpdatesBrowserSessionState) {
  const GURL article1_url("https://example.com/article1");
  const GURL article2_url("https://example.com/article2");
  ASSERT_TRUE(OpenForegroundTab(article1_url));
  ASSERT_TRUE(OpenForegroundTab(article2_url));
  content::WebContents* search_contents =
      OpenForegroundTab(GURL("https://www.google.com/search?q=test"));
  ASSERT_TRUE(search_contents);

  content::RenderFrameHost* tab_picker = LoadInSearchPage("tab_picker.html");
  ASSERT_TRUE(tab_picker);

  ASSERT_TRUE(RunTests(tab_picker, "tab_picker_test.js",
                       "runMochaSuite('TabPickerSelectFirstArticle')"));

  auto* user_data =
      contextual_tasks::ContextualTasksWebContentsUserData::FromWebContents(
          search_contents);
  ASSERT_TRUE(user_data);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    const std::vector<contextual_search::TabInfo> selected =
        user_data->GetSelectedTabs();
    return selected.size() == 1 && selected[0].url == article1_url;
  }));

  // Reload the iframe between transitions so Mocha starts fresh and each newly
  // mounted page picks up the session's attached tabs over OnTabContextUpdated.
  tab_picker = LoadInSearchPage("tab_picker.html");
  ASSERT_TRUE(tab_picker);
  ASSERT_TRUE(RunTests(tab_picker, "tab_picker_test.js",
                       "runMochaSuite('TabPickerSelectSecondArticle')"));

  ASSERT_TRUE(base::test::RunUntil([&]() {
    const std::vector<contextual_search::TabInfo> selected =
        user_data->GetSelectedTabs();
    return selected.size() == 2 && selected[0].url == article1_url &&
           selected[1].url == article2_url;
  }));

  tab_picker = LoadInSearchPage("tab_picker.html");
  ASSERT_TRUE(tab_picker);
  ASSERT_TRUE(RunTests(tab_picker, "tab_picker_test.js",
                       "runMochaSuite('TabPickerDeselectFirstArticle')"));

  ASSERT_TRUE(base::test::RunUntil([&]() {
    const std::vector<contextual_search::TabInfo> selected =
        user_data->GetSelectedTabs();
    return selected.size() == 1 && selected[0].url == article2_url;
  }));

  tab_picker = LoadInSearchPage("tab_picker.html");
  ASSERT_TRUE(tab_picker);
  ASSERT_TRUE(RunTests(tab_picker, "tab_picker_test.js",
                       "runMochaSuite('TabPickerDeselectSecondArticle')"));

  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return user_data->GetSelectedTabs().empty(); }));
}

IN_PROC_BROWSER_TEST_F(ContextualTasksExtensionMochaTest,
                       TabPickerReflectsPreselectedTabFromBrowser) {
  ASSERT_TRUE(OpenSearchPageWithPreselectedArticle());

  content::RenderFrameHost* tab_picker = LoadInSearchPage("tab_picker.html");
  ASSERT_TRUE(tab_picker);

  EXPECT_TRUE(RunTests(tab_picker, "tab_picker_test.js",
                       "runMochaSuite('TabPickerPreselectedTab')"));
}

IN_PROC_BROWSER_TEST_F(ContextualTasksExtensionMochaTest,
                       TabPickerLightModeAndFont) {
  ASSERT_TRUE(OpenSearchPage());

  content::RenderFrameHost* tab_picker =
      LoadInSearchPageWithQuery("tab_picker.html?cs=0&font=google_sans");
  ASSERT_TRUE(tab_picker);
  EXPECT_TRUE(RunTests(tab_picker, "tab_picker_test.js",
                       "runMochaSuite('TabPickerLightModeAndAllowedFont')"));

  tab_picker = LoadInSearchPageWithQuery("tab_picker.html?cs=0&font=evil");
  ASSERT_TRUE(tab_picker);
  EXPECT_TRUE(RunTests(tab_picker, "tab_picker_test.js",
                       "runMochaSuite('TabPickerRejectsUnknownFont')"));
}

IN_PROC_BROWSER_TEST_F(ContextualTasksExtensionMochaTest, LensButton) {
  EXPECT_TRUE(RunTestsInSearchPage("lens_button.html", "lens_button_test.js",
                                   "runMochaSuite('LensButtonInSearchPage')"));
}

// ContextualTasksExtensionHandler::HandleLensButtonClick() returns early
// outside the side panel, so host the Search page in a side-panel WebContents
// to verify the click reaches the browser handler over the live Mojo pipe.
IN_PROC_BROWSER_TEST_F(ContextualTasksExtensionMochaTest,
                       LensButtonClickTriggersMojoHandler) {
  content::WebContents* panel_contents = OpenSearchPageInSidePanel();
  ASSERT_TRUE(panel_contents);
  content::RenderFrameHost* lens_button =
      LoadInWebContentsWithQuery(panel_contents, "lens_button.html?cs=1");
  ASSERT_TRUE(lens_button);

  static constexpr char kLensButtonClickedHistogram[] =
      "ContextualTasks.Composebox.UserAction.LensButtonClicked";
  base::HistogramTester histogram_tester;
  ASSERT_TRUE(RunTests(lens_button, "lens_button_test.js",
                       "runMochaSuite('LensButtonClick')"));

  ASSERT_TRUE(base::test::RunUntil([&]() {
    return histogram_tester.GetBucketCount(kLensButtonClickedHistogram, true) >=
           1;
  }));
  histogram_tester.ExpectUniqueSample(kLensButtonClickedHistogram, true, 1);
}

IN_PROC_BROWSER_TEST_F(ContextualTasksExtensionMochaTest, LensChip) {
  EXPECT_TRUE(RunTestsInSearchPage("lens_chip.html", "lens_chip_test.js",
                                   "runMochaSuite('LensChipWithoutCrop')"));
}

// When the user selects a region of the page with Lens, the browser keeps the
// crop for the chip to show.
IN_PROC_BROWSER_TEST_F(ContextualTasksExtensionMochaTest, LensChipWithCrop) {
  ASSERT_TRUE(OpenSearchPage());
  contextual_tasks::ContextualTasksWebContentsUserData::
      GetOrCreateForWebContents(GetActiveWebContents())
          ->OnLensThumbnailCreated(kCropDataUri);
  content::RenderFrameHost* lens_chip = LoadInSearchPage("lens_chip.html");
  ASSERT_TRUE(lens_chip);

  EXPECT_TRUE(RunTests(lens_chip, "lens_chip_test.js",
                       "runMochaSuite('LensChipWithCrop')"));
}

IN_PROC_BROWSER_TEST_F(ContextualTasksExtensionMochaTest,
                       LensChipDismissesCrop) {
  ASSERT_TRUE(OpenSearchPage());
  contextual_tasks::ContextualTasksWebContentsUserData::
      GetOrCreateForWebContents(GetActiveWebContents())
          ->OnLensThumbnailCreated(kCropDataUri);
  content::RenderFrameHost* lens_chip = LoadInSearchPage("lens_chip.html");
  ASSERT_TRUE(lens_chip);

  base::HistogramTester histogram_tester;
  ASSERT_TRUE(RunTests(lens_chip, "lens_chip_test.js",
                       "runMochaSuite('LensChipDismissesCrop')"));
  histogram_tester.ExpectUniqueSample(
      "ContextualTasks.LensRegionChip.Dismissed", true, 1);
}

IN_PROC_BROWSER_TEST_F(ContextualTasksExtensionMochaTest, ContextLibrary) {
  EXPECT_TRUE(
      RunTestsInSearchPage("context_library.html", "context_library_test.js",
                           "runMochaSuite('ContextLibraryInSearchPage')"));
}

IN_PROC_BROWSER_TEST_F(ContextualTasksExtensionMochaTest,
                       ContextLibraryReflectsPreselectedTabFromBrowser) {
  ASSERT_TRUE(OpenSearchPageWithPreselectedArticle());
  content::RenderFrameHost* context_library =
      LoadInSearchPage("context_library.html");
  ASSERT_TRUE(context_library);

  EXPECT_TRUE(RunTests(context_library, "context_library_test.js",
                       "runMochaSuite('ContextLibraryPreselectedTab')"));
}

}  // namespace extensions
