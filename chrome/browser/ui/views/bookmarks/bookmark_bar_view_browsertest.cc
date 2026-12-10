// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/bookmarks/bookmark_bar_view.h"

#include "base/memory/raw_ptr.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/timer/elapsed_timer.h"
#include "build/build_config.h"
#include "chrome/browser/bookmarks/bookmark_merged_surface_service.h"
#include "chrome/browser/bookmarks/bookmark_merged_surface_service_factory.h"
#include "chrome/browser/bookmarks/bookmark_model_factory.h"
#include "chrome/browser/bookmarks/bookmark_test_helpers.h"
#include "chrome/browser/browser_features.h"
#include "chrome/browser/external_protocol/external_protocol_handler.h"
#include "chrome/browser/page_load_metrics/chrome_navigation_initiator.h"
#include "chrome/browser/preloading/bookmarkbar_preload/bookmarkbar_preload_pipeline_manager.h"
#include "chrome/browser/preloading/chrome_preloading.h"
#include "chrome/browser/preloading/scoped_prewarm_feature_list.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_tabstrip.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface_iterator.h"
#include "chrome/browser/ui/navigator/browser_navigator_params.h"
#include "chrome/browser/ui/tab_ui_helper.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/views/bookmarks/bookmark_bar_view_test_helper.h"
#include "chrome/browser/ui/views/bookmarks/bookmark_context_menu.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/undo/bookmark_undo_service_factory.h"
#include "chrome/common/chrome_paths.h"
#include "chrome/common/pref_names.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/bookmarks/browser/bookmark_model.h"
#include "components/bookmarks/browser/bookmark_node.h"
#include "components/bookmarks/common/bookmark_metrics.h"
#include "components/bookmarks/common/bookmark_pref_names.h"
#include "components/bookmarks/test/bookmark_test_helpers.h"
#include "components/prefs/pref_service.h"
#include "components/tabs/public/tab_interface.h"
#include "components/undo/bookmark_undo_service.h"
#include "components/undo/undo_manager.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/navigation_handle_observer.h"
#include "content/public/test/prerender_test_util.h"
#include "content/public/test/test_navigation_observer.h"
#include "net/dns/mock_host_resolver.h"
#include "net/http/http_status_code.h"
#include "net/test/embedded_test_server/controllable_http_response.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "services/metrics/public/cpp/ukm_builders.h"
#include "services/network/public/cpp/features.h"
#include "ui/accessibility/ax_action_data.h"
#include "ui/base/clipboard/test/test_clipboard.h"
#include "ui/base/data_transfer_policy/data_transfer_endpoint.h"
#include "ui/base/page_transition_types.h"
#include "ui/events/base_event_utils.h"
#include "ui/events/event.h"
#include "ui/events/event_constants.h"
#include "ui/events/test/test_event.h"
#include "ui/gfx/geometry/point.h"
#include "ui/views/animation/ink_drop.h"
#include "ui/views/controls/button/label_button.h"
#include "ui/views/controls/button/menu_button.h"
#include "ui/views/controls/menu/menu_controller.h"
#include "ui/views/test/button_test_api.h"

namespace {

class BookmarkBarTestBase : public InProcessBrowserTest {
 public:
  void SetUpOnMainThread() override {
    ui::TestClipboard::CreateForCurrentThread();
    browser()->GetProfile()->GetPrefs()->SetBoolean(
        bookmarks::prefs::kShowBookmarkBar, true);
    WaitForBookmarkMergedSurfaceServiceToLoad(
        BookmarkMergedSurfaceServiceFactory::GetForProfile(
            browser()->GetProfile()));
    RunScheduledLayouts();

    test_helper_ = std::make_unique<BookmarkBarViewTestHelper>(bookmark_bar());
  }

  void TearDownOnMainThread() override {
    test_helper_.reset();
    ui::Clipboard::DestroyClipboardForCurrentThread();
    InProcessBrowserTest::TearDownOnMainThread();
  }

 protected:
  views::LabelButton* GetBookmarkButton(size_t index) {
    return test_helper_->GetBookmarkButton(index);
  }

  views::LabelButton* GetAppsPageShortCut() {
    return test_helper_->apps_page_shortcut();
  }

  BrowserView* browser_view() {
    return BrowserView::GetBrowserViewForBrowser(browser());
  }

  BookmarkBarView* bookmark_bar() { return browser_view()->bookmark_bar(); }

  void CreateBookmarkButton(const GURL& url) {
    // Populate bookmark bar with a single bookmark.
    bookmarks::BookmarkModel* model =
        BookmarkModelFactory::GetForBrowserContext(browser()->GetProfile());
    bookmarks::test::WaitForBookmarkModelToLoad(model);
    model->DisableWritesToDiskForTest();
    model->AddURL(model->bookmark_bar_node(), 0, u"Example", url);
    RunScheduledLayouts();
  }

  void CreateBookmarkFolder() {
    // Populate bookmark bar with a single folder.
    bookmarks::BookmarkModel* model =
        BookmarkModelFactory::GetForBrowserContext(browser()->GetProfile());
    bookmarks::test::WaitForBookmarkModelToLoad(model);
    model->DisableWritesToDiskForTest();
    model->AddFolder(model->bookmark_bar_node(), 0, u"Example");
    RunScheduledLayouts();
  }

 private:
  std::unique_ptr<BookmarkBarViewTestHelper> test_helper_;
};

// Test suite covering the interaction between browser bookmarks and
// `Sec-Fetch-*` headers that can't be covered by Web Platform Tests (yet).
// See https://mikewest.github.io/sec-metadata/#directly-user-initiated and
// https://github.com/web-platform-tests/wpt/issues/16019.
class BookmarkBarNavigationTestBase : public BookmarkBarTestBase,
                                      public content::WebContentsObserver {
 public:
  BookmarkBarNavigationTestBase()
      : https_test_server_(net::EmbeddedTestServer::TYPE_HTTPS) {}

  void SetUpOnMainThread() override {
    BookmarkBarTestBase::SetUpOnMainThread();

    // Setup HTTPS server serving files from standard test directory.
    static constexpr base::FilePath::CharType kDocRoot[] =
        FILE_PATH_LITERAL("chrome/test/data");
    https_test_server_.AddDefaultHandlers(base::FilePath(kDocRoot));
    https_test_server_.SetSSLConfig(net::EmbeddedTestServer::CERT_OK);

    // Setup the mock host resolver
    host_resolver()->AddRule("*", "127.0.0.1");

    Observe(web_contents());
  }

  void StartServers() {
    ASSERT_TRUE(http_test_server_.Start());
    ASSERT_TRUE(https_test_server_.Start());
  }

  content::WebContents* web_contents() {
    return browser()->GetTabStripModel()->GetActiveWebContents();
  }

  std::string GetContent() {
    content::WebContents* web_contents =
        browser()->GetTabStripModel()->GetActiveWebContents();
    return content::EvalJs(web_contents, "document.body.textContent")
        .ExtractString();
  }

  void CreateBookmarkForHeader(const std::string& header) {
    // Populate bookmark bar with a single bookmark to
    // `/echoheader?` + |header|.
    WaitForBookmarkMergedSurfaceServiceToLoad(
        BookmarkMergedSurfaceServiceFactory::GetForProfile(
            browser()->GetProfile()));
    bookmarks::BookmarkModel* model =
        BookmarkModelFactory::GetForBrowserContext(browser()->GetProfile());
    model->DisableWritesToDiskForTest();
    std::string url = "/echoheader?";
    model->AddURL(model->bookmark_bar_node(), 0, u"Example",
                  https_test_server_.GetURL(url + header));
    RunScheduledLayouts();
  }

  void NavigateToBookmark() {
    // Click on the 0th bookmark after setting up a navigation observer that
    // waits for a single navigation to complete successfully.
    content::TestNavigationObserver observer(web_contents(), 1);
    views::LabelButton* button = GetBookmarkButton(0);
    views::test::ButtonTestApi clicker(button);
    ui::test::TestEvent click_event;
    clicker.NotifyClick(click_event);
    observer.Wait();

    // All bookmark navigations should have a null initiator, as there's no
    // web origin from which the navigation is triggered.
    ASSERT_EQ(std::nullopt, observer.last_initiator_origin());
  }

  void DidFinishNavigation(
      content::NavigationHandle* navigation_handle) override {
    // Note: The holder is consulted directly, not via
    // `GetNavigationInitiator()`, so that only the navigations that a trigger
    // attached an initiator to are collected.
    auto* holder =
        page_load_metrics::NavigationInitiatorHolder::GetForNavigationHandle(
            *navigation_handle);
    if (holder) {
      bookmark_navigation_list_.push_back(holder->initiator());
    }
  }

  const std::vector<page_load_metrics::NavigationInitiator>&
  bookmark_navigation_list() {
    return bookmark_navigation_list_;
  }

  net::EmbeddedTestServer* https_test_server() { return &https_test_server_; }
  net::EmbeddedTestServer* http_test_server() { return &http_test_server_; }

 private:
  // TODO(https://crbug.com/423465927): Explore a better approach to make the
  // existing tests run with the prewarm feature enabled.
  test::ScopedPrewarmFeatureList prewarm_feature_list_{
      test::ScopedPrewarmFeatureList::PrewarmState::kDisabled};
  net::EmbeddedTestServer https_test_server_;
  net::EmbeddedTestServer http_test_server_;
  base::test::ScopedFeatureList scoped_feature_list_;
  std::vector<page_load_metrics::NavigationInitiator> bookmark_navigation_list_;
};

class BookmarkBarNavigationTest : public BookmarkBarNavigationTestBase {
 public:
  void SetUpOnMainThread() override {
    BookmarkBarNavigationTestBase::SetUpOnMainThread();
    StartServers();
  }
};

}  // namespace

IN_PROC_BROWSER_TEST_F(BookmarkBarNavigationTest, SecFetchFromEmptyTab) {
  // Navigate to an empty tab
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), GURL("about:blank")));

  {
    // Sec-Fetch-Dest: document
    CreateBookmarkForHeader("Sec-Fetch-Dest");
    NavigateToBookmark();
    EXPECT_EQ("document", GetContent());
  }

  {
    // Sec-Fetch-Mode: navigate
    CreateBookmarkForHeader("Sec-Fetch-Mode");
    NavigateToBookmark();
    EXPECT_EQ("navigate", GetContent());
  }

  {
    // Sec-Fetch-Site: none
    CreateBookmarkForHeader("Sec-Fetch-Site");
    NavigateToBookmark();
    EXPECT_EQ("none", GetContent());
  }

  {
    // Sec-Fetch-User: ?1
    CreateBookmarkForHeader("Sec-Fetch-User");
    NavigateToBookmark();
    EXPECT_EQ("?1", GetContent());
  }
}

IN_PROC_BROWSER_TEST_F(BookmarkBarNavigationTest,
                       SecFetchSiteNoneFromNonEmptyTab) {
  // Navigate to an non-empty tab
  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(browser(), GURL("http://example.com/")));

  {
    // Sec-Fetch-Dest: document
    CreateBookmarkForHeader("Sec-Fetch-Dest");
    NavigateToBookmark();
    EXPECT_EQ("document", GetContent());
  }

  {
    // Sec-Fetch-Mode: navigate
    CreateBookmarkForHeader("Sec-Fetch-Mode");
    NavigateToBookmark();
    EXPECT_EQ("navigate", GetContent());
  }

  {
    // Sec-Fetch-Site: none
    CreateBookmarkForHeader("Sec-Fetch-Site");
    NavigateToBookmark();
    EXPECT_EQ("none", GetContent());
  }

  {
    // Sec-Fetch-User: ?1
    CreateBookmarkForHeader("Sec-Fetch-User");
    NavigateToBookmark();
    EXPECT_EQ("?1", GetContent());
  }
}

namespace {

// Class intercepts invocations of external protocol handlers.
class FakeProtocolHandlerDelegate : public ExternalProtocolHandler::Delegate {
 public:
  FakeProtocolHandlerDelegate() = default;

  // Wait until an external handler url is received by the class method
  // |RunExternalProtocolDialog|.
  const GURL& WaitForUrl() {
    run_loop_.Run();
    return url_invoked_;
  }

  FakeProtocolHandlerDelegate(const FakeProtocolHandlerDelegate& other) =
      delete;
  FakeProtocolHandlerDelegate& operator=(
      const FakeProtocolHandlerDelegate& other) = delete;
  class FakeDefaultSchemeClientWorker
      : public shell_integration::DefaultSchemeClientWorker {
   public:
    explicit FakeDefaultSchemeClientWorker(const GURL& url)
        : DefaultSchemeClientWorker(url) {}
    FakeDefaultSchemeClientWorker(const FakeDefaultSchemeClientWorker& other) =
        delete;
    FakeDefaultSchemeClientWorker& operator=(
        const FakeDefaultSchemeClientWorker& other) = delete;

   private:
    ~FakeDefaultSchemeClientWorker() override = default;
    shell_integration::DefaultWebClientState CheckIsDefaultImpl() override {
      return shell_integration::DefaultWebClientState::NOT_DEFAULT;
    }

    std::u16string GetDefaultClientNameImpl() override { return u"TestApp"; }

    void SetAsDefaultImpl(base::OnceClosure on_finished_callback) override {
      base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE, std::move(on_finished_callback));
    }
  };

 private:
  scoped_refptr<shell_integration::DefaultSchemeClientWorker> CreateShellWorker(
      const GURL& url) override {
    return base::MakeRefCounted<FakeDefaultSchemeClientWorker>(url);
  }

  void BlockRequest() override { FAIL(); }

  ExternalProtocolHandler::BlockState GetBlockState(const std::string& scheme,
                                                    Profile* profile) override {
    return ExternalProtocolHandler::GetBlockState(scheme, nullptr, profile);
  }

  void RunExternalProtocolDialog(
      const GURL& url,
      content::WebContents* web_contents,
      ui::PageTransition page_transition,
      bool has_user_gesture,
      const std::optional<url::Origin>& initiating_origin,
      const std::u16string& program_name) override {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

    EXPECT_TRUE(url_invoked_.is_empty());
    url_invoked_ = url;
    run_loop_.Quit();
  }

  void LaunchUrlWithoutSecurityCheck(
      const GURL& url,
      content::WebContents* web_contents) override {
    FAIL();
  }

  void FinishedProcessingCheck() override {}

  GURL url_invoked_;
  base::RunLoop run_loop_;
  SEQUENCE_CHECKER(sequence_checker_);
};

}  // namespace

// Checks that opening a bookmark to a URL handled by an external handler is not
// blocked by anti-flood protection. Regression test for
// https://crbug.com/40160453
IN_PROC_BROWSER_TEST_F(BookmarkBarNavigationTest, ExternalHandlerAllowed) {
  const char external_protocol[] = "fake";
  const GURL external_url = GURL("fake://path");

  bookmarks::BookmarkModel* model =
      BookmarkModelFactory::GetForBrowserContext(browser()->GetProfile());
  bookmarks::test::WaitForBookmarkModelToLoad(model);
  model->DisableWritesToDiskForTest();
  model->AddURL(model->bookmark_bar_node(), 0, u"Example", external_url);
  RunScheduledLayouts();
  // First, get into a known (unblocked) state.
  ExternalProtocolHandler::PermitLaunchUrl();
  EXPECT_NE(ExternalProtocolHandler::BLOCK,
            ExternalProtocolHandler::GetBlockState(external_protocol, nullptr,
                                                   browser()->GetProfile()));

  // Next, try to launch a bookmark pointed at the url of an external handler.
  {
    FakeProtocolHandlerDelegate external_handler_delegate;
    ExternalProtocolHandler::SetDelegateForTesting(&external_handler_delegate);
    NavigateToBookmark();
    auto launched_url = external_handler_delegate.WaitForUrl();
    EXPECT_EQ(external_url, launched_url);
    // Verify that the state has returned to block.
    EXPECT_EQ(ExternalProtocolHandler::BLOCK,
              ExternalProtocolHandler::GetBlockState(external_protocol, nullptr,
                                                     browser()->GetProfile()));
  }
  // Finally, without first calling PermitLaunchUrl, try to launch the bookmark.
  {
    FakeProtocolHandlerDelegate external_handler_delegate;
    ExternalProtocolHandler::SetDelegateForTesting(&external_handler_delegate);
    NavigateToBookmark();
    auto launched_url = external_handler_delegate.WaitForUrl();
    EXPECT_EQ(external_url, launched_url);
    // Verify the launch state has changed back.
    EXPECT_EQ(ExternalProtocolHandler::BLOCK,
              ExternalProtocolHandler::GetBlockState(external_protocol, nullptr,
                                                     browser()->GetProfile()));
  }
}

namespace {

using UkmEntry = ukm::TestUkmRecorder::HumanReadableUkmEntry;
using ukm::builders::Preloading_Attempt;
using ukm::builders::Preloading_Prediction;
static const auto kMockElapsedTime =
    base::ScopedMockElapsedTimersForTest::kMockElapsedTime;

class PreloadBookmarkBarNavigationTestBase
    : public BookmarkBarNavigationTestBase {
 public:
  PreloadBookmarkBarNavigationTestBase()
      : prerender_helper_(base::BindRepeating(
            &PreloadBookmarkBarNavigationTestBase::GetActiveWebContents,
            base::Unretained(this))) {}

  content::WebContents* GetActiveWebContents() {
    return browser()->GetTabStripModel()->GetActiveWebContents();
  }

  void SetUpOnMainThread() override {
    BookmarkBarNavigationTestBase::SetUpOnMainThread();
    test_ukm_recorder_ = std::make_unique<ukm::TestAutoSetUkmRecorder>();
  }

  ukm::TestAutoSetUkmRecorder* test_ukm_recorder() {
    return test_ukm_recorder_.get();
  }

  // Currently OnMousePressed will trigger bookmark trigger prerendering,
  // this function simulates the mousePressed and mouseReleased to trigger
  // prerendering and its activation.
  void TriggerPrerenderAndNavigateToBookmarkByMousePressed(
      GURL& prerender_url,
      bool expect_activation) {
    // Click on the 0th bookmark after setting up a navigation observer that
    // waits for a single navigation to complete successfully.
    content::test::PrerenderHostObserver prerender_observer(
        *GetActiveWebContents(), prerender_url);
    views::LabelButton* button = GetBookmarkButton(0);

    gfx::Point center(10, 10);
    button->OnMousePressed(ui::MouseEvent(
        ui::EventType::kMousePressed, center, center, ui::EventTimeForNow(),
        ui::EF_LEFT_MOUSE_BUTTON, ui::EF_LEFT_MOUSE_BUTTON));
    if (expect_activation) {
      content::test::PrerenderTestHelper::WaitForPrerenderLoadCompletion(
          *GetActiveWebContents(), prerender_url);
    }
    button->OnMouseReleased(ui::MouseEvent(
        ui::EventType::kMouseReleased, center, center, ui::EventTimeForNow(),
        ui::EF_LEFT_MOUSE_BUTTON, ui::EF_LEFT_MOUSE_BUTTON));

    if (expect_activation) {
      prerender_observer.WaitForActivation();
    } else {
      base::RunLoop().RunUntilIdle();
    }
  }

  content::test::PrerenderTestHelper& prerender_helper() {
    return prerender_helper_;
  }

  BookmarkBarPreloadPipelineManager* GetBookmarkBarPreloadPipelineManager() {
    return BookmarkBarPreloadPipelineManager::From(
        browser()->GetTabStripModel()->GetActiveTab());
  }

  void WaitForPrefetchCompleteOrFailed() {
    base::RunLoop run_loop;
    GetBookmarkBarPreloadPipelineManager()
        ->SetOnPrefetchCompletedOrFailedCallbackForTesting(
            base::IgnoreArgs<const network::URLLoaderCompletionStatus&,
                             const std::optional<int>&>(
                run_loop.QuitClosure()));
    run_loop.Run();
  }

  void SimulatePrefetchFailureAndWaitForFailure(
      net::test_server::ControllableHttpResponse& prefetch_response) {
    base::RunLoop run_loop;
    GetBookmarkBarPreloadPipelineManager()
        ->SetOnPrefetchCompletedOrFailedCallbackForTesting(
            base::IgnoreArgs<const network::URLLoaderCompletionStatus&,
                             const std::optional<int>&>(
                run_loop.QuitClosure()));
    prefetch_response.WaitForRequest();
    prefetch_response.Send(net::HTTP_INTERNAL_SERVER_ERROR);
    prefetch_response.Done();
    if (!run_loop.AnyQuitCalled()) {
      run_loop.Run();
    }
  }

  void TriggerPrefetchByMouseHoverOnBookmark(const GURL& prefetch_url) {
    views::LabelButton* button = GetBookmarkButton(0);
    gfx::Point center(10, 10);
    button->OnMouseEntered(ui::MouseEvent(
        ui::EventType::kMouseEntered, center, center, ui::EventTimeForNow(),
        /*flags=*/ui::EF_NONE,
        /*changed_button_flags=*/ui::EF_NONE));
  }

  void TriggerPrefetchAndThenPrerenderAndNavigateToBookmarkByMousePressed(
      GURL& preload_url,
      bool expect_activation) {
    TriggerPrefetchByMouseHoverOnBookmark(preload_url);
    WaitForPrefetchCompleteOrFailed();
    TriggerPrerenderAndNavigateToBookmarkByMousePressed(preload_url,
                                                        expect_activation);
  }

 private:
  base::ScopedMockElapsedTimersForTest scoped_test_timer_;
  content::test::PrerenderTestHelper prerender_helper_;
  std::unique_ptr<ukm::TestAutoSetUkmRecorder> test_ukm_recorder_;
};

// Following definitions are equal to content::PrerenderFinalStatus.
constexpr int kFinalStatusActivated = 0;
constexpr int kTriggerDestroyed = 16;
constexpr int kPrerenderFailedDuringPrefetch = 86;

// Following definitions are equal to content::PrefetchStatus.
constexpr int kPrefetchFailedNon2XX = 12;
constexpr int kPrefetchResponseUsed = 42;
constexpr int kPrefetchFailedInvalidRedirect = 43;

constexpr int kPreloadingTriggeringOutcomeSuccess = 5;

class PrerenderBookmarkBarOnPressedNavigationTest
    : public PreloadBookmarkBarNavigationTestBase {
 public:
  PrerenderBookmarkBarOnPressedNavigationTest() {
    std::vector<base::test::FeatureRef> enabled_features;
    std::vector<base::test::FeatureRef> disabled_features;

    disabled_features.push_back(features::kBookmarkTriggerForPreconnect);
    disabled_features.push_back(features::kBookmarkTriggerForPrefetch);
    scoped_feature_list_.InitWithFeatures(enabled_features, disabled_features);
  }

  const content::test::PreloadingAttemptUkmEntryBuilder& ukm_entry_builder() {
    return *ukm_entry_builder_;
  }

  void SetUpOnMainThread() override {
    PreloadBookmarkBarNavigationTestBase::SetUpOnMainThread();
    StartServers();
    ukm_entry_builder_ =
        std::make_unique<content::test::PreloadingAttemptUkmEntryBuilder>(
            chrome_preloading_predictor::kMouseHoverOrMouseDownOnBookmarkBar);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
  std::unique_ptr<content::test::PreloadingAttemptUkmEntryBuilder>
      ukm_entry_builder_;
};

// TODO(crbug.com/40285326): This fails with the field trial testing config.
class PrerenderBookmarkBarOnPressedNavigationTestNoTestingConfig
    : public PrerenderBookmarkBarOnPressedNavigationTest {
 public:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    PrerenderBookmarkBarOnPressedNavigationTest::SetUpCommandLine(command_line);
    command_line->AppendSwitch("disable-field-trial-config");
  }
};

}  // namespace

IN_PROC_BROWSER_TEST_F(
    PrerenderBookmarkBarOnPressedNavigationTestNoTestingConfig,
    PrerenderActivation) {
  base::HistogramTester histogram_tester;
  // Navigate to an non-empty tab
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), https_test_server()->GetURL("/empty.html")));
  GURL prerender_url = https_test_server()->GetURL("/empty.html?prerender");

  content::NavigationHandleObserver activation_observer(GetActiveWebContents(),
                                                        prerender_url);

  CreateBookmarkButton(prerender_url);
  TriggerPrerenderAndNavigateToBookmarkByMousePressed(prerender_url, true);

  EXPECT_EQ(GetActiveWebContents()->GetLastCommittedURL(), prerender_url);

  {
    ukm::SourceId ukm_source_id = activation_observer.next_page_ukm_source_id();
    // Navigate away to flush the metrics and check.
    ASSERT_TRUE(
        ui_test_utils::NavigateToURL(browser(), GURL(url::kAboutBlankURL)));
    auto ukm_entries = test_ukm_recorder()->GetEntries(
        Preloading_Attempt::kEntryName,
        content::test::GetPreloadingAttemptUkmMetrics());
    EXPECT_EQ(ukm_entries.size(), 1u);

    std::vector<UkmEntry> expected_entries = {
        ukm_entry_builder().BuildEntry(
            ukm_source_id, content::PreloadingType::kPrerender,
            content::PreloadingEligibility::kEligible,
            content::PreloadingHoldbackStatus::kAllowed,
            content::PreloadingTriggeringOutcome::kSuccess,
            content::PreloadingFailureReason::kUnspecified,
            /*accurate=*/true,
            /*ready_time=*/kMockElapsedTime),
    };
    EXPECT_THAT(ukm_entries,
                testing::UnorderedElementsAreArray(expected_entries))
        << content::test::ActualVsExpectedUkmEntriesToString(ukm_entries,
                                                             expected_entries);

    auto entries =
        test_ukm_recorder()->GetMergedEntriesByName("PrerenderPageLoad");
    bool witness_bookmarkbar_ukm = false;
    for (auto& kv : entries) {
      const ukm::mojom::UkmEntry* entry = kv.second.get();
      const ukm::UkmSource* source =
          test_ukm_recorder()->GetSourceForSourceId(entry->source_id);
      if (!source) {
        continue;
      }
      EXPECT_TRUE(source->url().is_valid());
      if (source->url() == prerender_url) {
        test_ukm_recorder()->ExpectEntryMetric(
            entry,
            ukm::builders::PrerenderPageLoad::kNavigation_InitiatorLocationName,
            chrome_navigation_initiator::kBookmarkBar.id());
        witness_bookmarkbar_ukm = true;
      }
    }
    EXPECT_TRUE(witness_bookmarkbar_ukm);
  }

  histogram_tester.ExpectUniqueSample(
      "Prerender.Experimental.PrerenderHostFinalStatus.Embedder_BookmarkBar",
      kFinalStatusActivated, 1);
  histogram_tester.ExpectUniqueSample(
      "Preloading.Prerender.Attempt.MouseHoverOrMouseDownOnBookmarkBar."
      "TriggeringOutcome",
      kPreloadingTriggeringOutcomeSuccess, 1);
  // Navigate away to flush the metrics and check.
  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(browser(), GURL(url::kAboutBlankURL)));
  ASSERT_EQ(bookmark_navigation_list().size(), 2u);
  for (int i = 0; i < 2; ++i) {
    EXPECT_EQ(bookmark_navigation_list()[i],
              chrome_navigation_initiator::kBookmarkBar);
  }
  histogram_tester.ExpectTotalCount(
      "Bookmarks.BookmarkBar.PrerenderNavigationToActivation", 1);
  histogram_tester.ExpectUniqueSample(
      "Prerender.IsPrerenderingSRPUrl.Embedder_BookmarkBar", false, 1);
}

IN_PROC_BROWSER_TEST_F(PrerenderBookmarkBarOnPressedNavigationTest,
                       PrerenderNonHttps) {
  base::HistogramTester histogram_tester;
  // Navigate to an non-empty tab
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), http_test_server()->GetURL("/empty.html")));
  GURL prerender_url = http_test_server()->GetURL("/empty.html?prerender");
  content::NavigationHandleObserver activation_observer(GetActiveWebContents(),
                                                        prerender_url);

  CreateBookmarkButton(prerender_url);
  TriggerPrerenderAndNavigateToBookmarkByMousePressed(prerender_url, false);

  {
    ukm::SourceId ukm_source_id = activation_observer.next_page_ukm_source_id();
    // Navigate to a different URL other than the prerender_url to flush the
    // metrics.
    ASSERT_TRUE(ui_test_utils::NavigateToURL(
        browser(), http_test_server()->GetURL("/empty.html")));
    auto attempt_ukm_entries = test_ukm_recorder()->GetEntries(
        Preloading_Attempt::kEntryName,
        content::test::GetPreloadingAttemptUkmMetrics());
    EXPECT_EQ(attempt_ukm_entries.size(), 1u);

    UkmEntry expected_entry = ukm_entry_builder().BuildEntry(
        ukm_source_id, content::PreloadingType::kPrerender,
        content::PreloadingEligibility::kHttpsOnly,
        content::PreloadingHoldbackStatus::kUnspecified,
        content::PreloadingTriggeringOutcome::kUnspecified,
        content::PreloadingFailureReason::kUnspecified,
        /*accurate=*/true);
    EXPECT_EQ(attempt_ukm_entries[0], expected_entry)
        << content::test::ActualVsExpectedUkmEntryToString(
               attempt_ukm_entries[0], expected_entry);
  }
}

IN_PROC_BROWSER_TEST_F(PrerenderBookmarkBarOnPressedNavigationTest,
                       SetIsNavigationInDomainCallback) {
  base::HistogramTester histogram_tester;
  // Navigate to an non-empty tab
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), https_test_server()->GetURL("/empty.html")));
  GURL prerender_url = https_test_server()->GetURL("/empty.html?prerender");

  CreateBookmarkButton(prerender_url);
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), https_test_server()->GetURL("/empty.html?foo")));
  views::LabelButton* button = GetBookmarkButton(0);

  // Mouse enters and exits the button immediately.
  gfx::Point center(10, 10);
  button->OnMouseEntered(ui::MouseEvent(ui::EventType::kMouseEntered, center,
                                        center, ui::EventTimeForNow(),
                                        /*flags=*/ui::EF_NONE,
                                        /*changed_button_flags=*/ui::EF_NONE));
  button->OnMouseExited(ui::MouseEvent(ui::EventType::kMouseExited, center,
                                       center, ui::EventTimeForNow(),
                                       /*flags=*/ui::EF_NONE,
                                       /*changed_button_flags=*/ui::EF_NONE));

  // Normal navigation is not in `kMouseHoverOrMouseDownOnBookmarkBar`
  // predictor's domain.
  histogram_tester.ExpectBucketCount(
      "Preloading.Predictor.MouseHoverOrMouseDownOnBookmarkBar.Recall",
      /*content::PredictorConfusionMatrix::kTruePositive*/ 0, 0);
  histogram_tester.ExpectBucketCount(
      "Preloading.Predictor.MouseHoverOrMouseDownOnBookmarkBar.Recall",
      /*content::PredictorConfusionMatrix::kFalseNegative*/ 3, 0);

  // A `PAGE_TRANSITION_AUTO_BOOKMARK` navigation should be in the predictor's
  // domain.
  CreateBookmarkButton(prerender_url);
  NavigateParams params(browser(),
                        https_test_server()->GetURL("/empty.html?bar"),
                        ui::PAGE_TRANSITION_AUTO_BOOKMARK);
  ui_test_utils::NavigateToURL(&params);
  histogram_tester.ExpectBucketCount(
      "Preloading.Predictor.MouseHoverOrMouseDownOnBookmarkBar.Recall",
      /*content::PredictorConfusionMatrix::kFalseNegative*/ 3, 1);
}

namespace {

class PrerenderBookmarkBarDisabledNavigationTest
    : public PreloadBookmarkBarNavigationTestBase {
 public:
  PrerenderBookmarkBarDisabledNavigationTest() {
    scoped_feature_list_.InitAndEnableFeature(
        features::kBookmarkTriggerForPrerender2KillSwitch);
  }

  const content::test::PreloadingAttemptUkmEntryBuilder& ukm_entry_builder() {
    return *ukm_entry_builder_;
  }

  void SetUpOnMainThread() override {
    PreloadBookmarkBarNavigationTestBase::SetUpOnMainThread();
    StartServers();
    ukm_entry_builder_ =
        std::make_unique<content::test::PreloadingAttemptUkmEntryBuilder>(
            chrome_preloading_predictor::kMouseHoverOrMouseDownOnBookmarkBar);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
  std::unique_ptr<content::test::PreloadingAttemptUkmEntryBuilder>
      ukm_entry_builder_;
};

}  // namespace

IN_PROC_BROWSER_TEST_F(PrerenderBookmarkBarDisabledNavigationTest,
                       NonPrerenderingBookmarkBarNavigation) {
  base::HistogramTester histogram_tester;
  // Navigate to an non-empty tab
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), https_test_server()->GetURL("/empty.html")));
  GURL bookmarkbar_url =
      http_test_server()->GetURL("/empty.html?bookmarkbar_url");

  CreateBookmarkButton(bookmarkbar_url);
  NavigateToBookmark();

  // Navigate away to flush the metrics and check.
  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(browser(), GURL(url::kAboutBlankURL)));
  ASSERT_EQ(bookmark_navigation_list().size(), 1u);
  for (int i = 0; i < 1; ++i) {
    EXPECT_EQ(bookmark_navigation_list()[i],
              chrome_navigation_initiator::kBookmarkBar);
  }
  histogram_tester.ExpectTotalCount(
      "Bookmarks.BookmarkBar.PrerenderNavigationToActivation", 0);
}

namespace {

// TODO(crbug.com/413259638): The parameters for the feature flag will be
// removed once the prefetch for BookmarkBar is completely launched, and the
// name of the tests will be renamed accordingly.
class PreloadBookmarkBarPrefetchEnabledPrerenderEnabledNavigationTest
    : public PreloadBookmarkBarNavigationTestBase {
 public:
  PreloadBookmarkBarPrefetchEnabledPrerenderEnabledNavigationTest() {
    scoped_feature_list_.InitWithFeaturesAndParameters(
        {{
             features::kBookmarkTriggerForPreconnect,
             {{"preconnect_start_delay_on_mouse_hover_ms", "0"}},
         },
         {features::kBookmarkTriggerForPrefetch,
          {
              {"prefetch_start_delay_on_mouse_hover_ms", "0"},
          }}},
        /*disabled_features=*/{});
  }

  void SetUpOnMainThread() override {
    prerender_helper().RegisterServerRequestMonitor(https_test_server());
    PreloadBookmarkBarNavigationTestBase::SetUpOnMainThread();
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

}  // namespace

// Test a scenario which prefetch on-hover trigger follows by prerender
// on-press trigger.
IN_PROC_BROWSER_TEST_F(
    PreloadBookmarkBarPrefetchEnabledPrerenderEnabledNavigationTest,
    PrefetchAndPrerender) {
  StartServers();
  base::HistogramTester histogram_tester;
  // Navigate to an non-empty tab
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), https_test_server()->GetURL("/empty.html")));
  GURL preload_url = https_test_server()->GetURL("/empty.html?preload");

  CreateBookmarkButton(preload_url);
  TriggerPrefetchAndThenPrerenderAndNavigateToBookmarkByMousePressed(
      preload_url, true);

  EXPECT_EQ(1, prerender_helper().GetRequestCount(preload_url));
  histogram_tester.ExpectUniqueSample("Preloading.Prefetch.PrefetchStatus",
                                      kPrefetchResponseUsed, 1);
  histogram_tester.ExpectUniqueSample(
      "Prerender.Experimental.PrerenderHostFinalStatus.Embedder_BookmarkBar",
      kFinalStatusActivated, 1);
}

// Both Prefetch and Prerender don't support non https, and they should not
// be processed.
IN_PROC_BROWSER_TEST_F(
    PreloadBookmarkBarPrefetchEnabledPrerenderEnabledNavigationTest,
    PrefetchAndPrerenderNonHttps) {
  StartServers();
  base::HistogramTester histogram_tester;
  // Navigate to an non-empty tab
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), http_test_server()->GetURL("/empty.html")));
  GURL preload_url = http_test_server()->GetURL("/empty.html?prerender");
  content::NavigationHandleObserver activation_observer(GetActiveWebContents(),
                                                        preload_url);

  CreateBookmarkButton(preload_url);
  TriggerPrefetchAndThenPrerenderAndNavigateToBookmarkByMousePressed(
      preload_url, false);

  EXPECT_EQ(0, prerender_helper().GetRequestCount(preload_url));
  histogram_tester.ExpectTotalCount(
      "Prerender.Experimental.PrefetchAheadOfPrerenderFailed.PrefetchStatus."
      "Embedder_BookmarkBar",
      0);
  histogram_tester.ExpectTotalCount(
      "Prerender.Experimental.PrerenderHostFinalStatus.Embedder_BookmarkBar",
      0);
}

// Receiving a failed HTTP response will cause prerender to fail with
// kPrerenderFailedDuringPrefetch.
IN_PROC_BROWSER_TEST_F(
    PreloadBookmarkBarPrefetchEnabledPrerenderEnabledNavigationTest,
    PrefetchFailureAndPrerenderFailure) {
  net::test_server::ControllableHttpResponse prefetch_response(
      https_test_server(), "/empty.html?prefetch");

  StartServers();
  base::HistogramTester histogram_tester;
  // Navigate to an non-empty tab
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), https_test_server()->GetURL("/empty.html")));
  GURL preload_url = https_test_server()->GetURL("/empty.html?prefetch");

  content::NavigationHandleObserver activation_observer(GetActiveWebContents(),
                                                        preload_url);
  CreateBookmarkButton(preload_url);
  TriggerPrefetchByMouseHoverOnBookmark(preload_url);
  SimulatePrefetchFailureAndWaitForFailure(prefetch_response);
  TriggerPrerenderAndNavigateToBookmarkByMousePressed(preload_url, false);

  histogram_tester.ExpectUniqueSample(
      "Prerender.Experimental.PrefetchAheadOfPrerenderFailed.PrefetchStatus."
      "Embedder_BookmarkBar",
      kPrefetchFailedNon2XX, 1);
  histogram_tester.ExpectUniqueSample(
      "Prerender.Experimental.PrerenderHostFinalStatus.Embedder_BookmarkBar",
      kPrerenderFailedDuringPrefetch, 1);
}

// Test a scenario which prefetch fails when a search related url in the
// redirect chain.
IN_PROC_BROWSER_TEST_F(
    PreloadBookmarkBarPrefetchEnabledPrerenderEnabledNavigationTest,
    PrefetchingRedirectToSearchSite) {
  StartServers();
  base::HistogramTester histogram_tester;
  // Navigate to a non-empty tab
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), https_test_server()->GetURL("/empty.html")));

  GURL preload_url = https_test_server()->GetURL(
      "/server-redirect?https://www.google.co.jp/search?q=123");
  content::test::PrerenderHostObserver prerender_observer(
      *GetActiveWebContents(), preload_url);
  CreateBookmarkButton(preload_url);
  TriggerPrefetchByMouseHoverOnBookmark(preload_url);
  TriggerPrerenderAndNavigateToBookmarkByMousePressed(preload_url, false);
  prerender_observer.WaitForDestroyed();

  histogram_tester.ExpectUniqueSample("Preloading.Prefetch.PrefetchStatus",
                                      kPrefetchFailedInvalidRedirect, 1);
  histogram_tester.ExpectUniqueSample(
      "Prerender.Experimental.PrerenderHostFinalStatus.Embedder_BookmarkBar",
      kPrerenderFailedDuringPrefetch, 1);
}

// Prefetch and prerender triggered, prerender cancelled, and then prerender
// triggered.
//
// Scenario:
//
// - mouseenter to a bookmark button.
// - mousedown
//   - Prefetch A and prerender A' are triggered.
//   - A' matched to A.
// - mouseleave
//   - Prerender is cancelled.
// - mouseup outside the button.
// - mouseenter
// - mousedown
//   - Prerender B' is triggered.
//   - B' matched to A.
// - mouseup
//   - Navigate with B' activation.
IN_PROC_BROWSER_TEST_F(
    PreloadBookmarkBarPrefetchEnabledPrerenderEnabledNavigationTest,
    PreloadsTriggered_PrerenderCancelled_PrerenderTriggered) {
  StartServers();
  base::HistogramTester histogram_tester;

  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), https_test_server()->GetURL("/empty.html")));

  GURL preload_url = https_test_server()->GetURL("/empty.html?preload");

  CreateBookmarkButton(preload_url);
  views::LabelButton* button = GetBookmarkButton(0);

  gfx::Point center(10, 10);

  // Trigger prefetch and prerender.
  button->OnMouseEntered(ui::MouseEvent(ui::EventType::kMouseEntered, center,
                                        center, ui::EventTimeForNow(),
                                        /*flags=*/ui::EF_NONE,
                                        /*changed_button_flags=*/ui::EF_NONE));
  button->OnMousePressed(ui::MouseEvent(
      ui::EventType::kMousePressed, center, center, ui::EventTimeForNow(),
      ui::EF_LEFT_MOUSE_BUTTON, ui::EF_LEFT_MOUSE_BUTTON));
  content::test::PrerenderTestHelper::WaitForPrerenderLoadCompletion(
      *GetActiveWebContents(), preload_url);
  // Cancel prerender.
  button->OnMouseExited(ui::MouseEvent(ui::EventType::kMouseExited, center,
                                       center, ui::EventTimeForNow(),
                                       /*flags=*/ui::EF_NONE,
                                       /*changed_button_flags=*/ui::EF_NONE));
  histogram_tester.ExpectUniqueSample(
      "Prerender.Experimental.PrerenderHostFinalStatus.Embedder_BookmarkBar",
      kTriggerDestroyed, 1);
  // mouseup outside button

  // Trigger prerender again.
  button->OnMouseEntered(ui::MouseEvent(ui::EventType::kMouseEntered, center,
                                        center, ui::EventTimeForNow(),
                                        /*flags=*/ui::EF_NONE,
                                        /*changed_button_flags=*/ui::EF_NONE));
  content::test::PrerenderHostObserver prerender_observer(
      *GetActiveWebContents(), preload_url);
  button->OnMousePressed(ui::MouseEvent(
      ui::EventType::kMousePressed, center, center, ui::EventTimeForNow(),
      ui::EF_LEFT_MOUSE_BUTTON, ui::EF_LEFT_MOUSE_BUTTON));
  // Navigate.
  button->OnMouseReleased(ui::MouseEvent(
      ui::EventType::kMouseReleased, center, center, ui::EventTimeForNow(),
      ui::EF_LEFT_MOUSE_BUTTON, ui::EF_LEFT_MOUSE_BUTTON));
  prerender_observer.WaitForActivation();

  EXPECT_EQ(1, prerender_helper().GetRequestCount(preload_url));
  histogram_tester.ExpectUniqueSample("Preloading.Prefetch.PrefetchStatus",
                                      kPrefetchResponseUsed, 1);
  histogram_tester.ExpectTotalCount(
      "Prerender.Experimental.PrerenderHostFinalStatus.Embedder_BookmarkBar",
      2);
  histogram_tester.ExpectBucketCount(
      "Prerender.Experimental.PrerenderHostFinalStatus.Embedder_BookmarkBar",
      kTriggerDestroyed, 1);
  histogram_tester.ExpectBucketCount(
      "Prerender.Experimental.PrerenderHostFinalStatus.Embedder_BookmarkBar",
      kFinalStatusActivated, 1);
}

// Verifies that metrics are recorded when interacting with bookmark buttons.
IN_PROC_BROWSER_TEST_F(
    PreloadBookmarkBarPrefetchEnabledPrerenderEnabledNavigationTest,
    MetricsRecording) {
  StartServers();
  base::HistogramTester histogram_tester;

  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), https_test_server()->GetURL("/empty.html")));

  GURL preload_url = https_test_server()->GetURL("/empty.html?preload");

  CreateBookmarkButton(preload_url);
  views::LabelButton* button = GetBookmarkButton(0);

  gfx::Point center(10, 10);

  EXPECT_EQ(0, browser()->GetProfile()->GetPrefs()->GetInt64(
                   prefs::kBookmarkBarHoverCount));
  EXPECT_EQ(0, browser()->GetProfile()->GetPrefs()->GetInt64(
                   prefs::kBookmarkBarNavigationCount));

  // Trigger on-hover recording.
  button->OnMouseEntered(ui::MouseEvent(ui::EventType::kMouseEntered, center,
                                        center, ui::EventTimeForNow(),
                                        /*flags=*/ui::EF_NONE,
                                        /*changed_button_flags=*/ui::EF_NONE));

  EXPECT_EQ(1, browser()->GetProfile()->GetPrefs()->GetInt64(
                   prefs::kBookmarkBarHoverCount));
  EXPECT_EQ(0, browser()->GetProfile()->GetPrefs()->GetInt64(
                   prefs::kBookmarkBarNavigationCount));

  content::TestNavigationObserver observer(
      browser()->GetTabStripModel()->GetActiveWebContents(), 1);
  ;
  // Trigger navigation recording.
  button->OnMousePressed(ui::MouseEvent(
      ui::EventType::kMousePressed, center, center, ui::EventTimeForNow(),
      ui::EF_LEFT_MOUSE_BUTTON, ui::EF_LEFT_MOUSE_BUTTON));
  button->OnMouseReleased(ui::MouseEvent(
      ui::EventType::kMouseReleased, center, center, ui::EventTimeForNow(),
      ui::EF_LEFT_MOUSE_BUTTON, ui::EF_LEFT_MOUSE_BUTTON));
  observer.Wait();

  EXPECT_EQ(1, browser()->GetProfile()->GetPrefs()->GetInt64(
                   prefs::kBookmarkBarNavigationCount));
}

namespace {

class BookmarkBarTest : public BookmarkBarTestBase {
 protected:
  void TestContextMenuHighlight(views::View* view) {
    ASSERT_TRUE(!!view);
    ASSERT_EQ(views::InkDropState::HIDDEN,
              views::InkDrop::Get(view)->GetInkDrop()->GetTargetInkDropState());

    gfx::Point point;
    views::View::ConvertPointToScreen(view, &point);

    base::test::TestFuture<void> menu_will_run;
    BookmarkContextMenu::InstallPreRunCallback(menu_will_run.GetCallback());

    bookmark_bar()->ShowContextMenuForViewImpl(
        view, point, ui::mojom::MenuSourceType::kMouse);
    ASSERT_TRUE(menu_will_run.Wait());
    EXPECT_EQ(views::InkDropState::ACTIVATED,
              views::InkDrop::Get(view)->GetInkDrop()->GetTargetInkDropState());

    bookmark_bar()->OnContextMenuClosed();
    if (auto* menu_controller = views::MenuController::GetActiveInstance()) {
      menu_controller->Cancel(views::MenuController::ExitType::kAll);
    }

    // When the context menu closes, the button highlight transitions to
    // DEACTIVATED. Because ShouldAnimateToHidden(DEACTIVATED) is true, the ink
    // drop automatically transitions from DEACTIVATED to HIDDEN as soon as the
    // fade-out animation completes (which is immediate on Mac, on Windows VMs /
    // reduced-motion sessions where ShouldRenderRichAnimation() is false, or
    // when the fade-out completes before this check).
    EXPECT_THAT(
        views::InkDrop::Get(view)->GetInkDrop()->GetTargetInkDropState(),
        testing::AnyOf(views::InkDropState::DEACTIVATED,
                       views::InkDropState::HIDDEN));
  }
};

}  // namespace

IN_PROC_BROWSER_TEST_F(BookmarkBarTest, AllBookmarksButtonHighlight) {
  TestContextMenuHighlight(bookmark_bar()->all_bookmarks_button());
}

IN_PROC_BROWSER_TEST_F(BookmarkBarTest, BookmarkButtonHighlight) {
  CreateBookmarkButton(GURL("https://www.chromium.org/"));

  TestContextMenuHighlight(GetBookmarkButton(0));
}

IN_PROC_BROWSER_TEST_F(BookmarkBarTest, BookmarkFolderButtonHighlight) {
  CreateBookmarkFolder();

  TestContextMenuHighlight(GetBookmarkButton(0));
}

IN_PROC_BROWSER_TEST_F(BookmarkBarTest, AppsPageShortcutHighlight) {
  TestContextMenuHighlight(GetAppsPageShortCut());
}

namespace {

// A TestClipboard that holds on to ReadText() requests until the test
// explicitly completes them, so tests can make changes while an async
// clipboard read is pending.
class DeferredReadTextClipboard : public ui::TestClipboard {
 public:
  bool HasPendingReadText() const { return !pending_callback_.is_null(); }

  void CompletePendingReadText() {
    CHECK(HasPendingReadText());
    ui::TestClipboard::ReadText(pending_buffer_, pending_data_dst_,
                                std::move(pending_callback_));
  }

  // ui::TestClipboard:
  void ReadText(ui::ClipboardBuffer buffer,
                const std::optional<ui::DataTransferEndpoint>& data_dst,
                ReadTextCallback callback) const override {
    pending_buffer_ = buffer;
    pending_data_dst_ = data_dst;
    pending_callback_ = std::move(callback);
  }

 private:
  mutable ui::ClipboardBuffer pending_buffer_ = ui::ClipboardBuffer::kCopyPaste;
  mutable std::optional<ui::DataTransferEndpoint> pending_data_dst_;
  mutable ReadTextCallback pending_callback_;
};

class BookmarkBarContextMenuPasteCheckTest : public BookmarkBarTest {
 public:
  void SetUpOnMainThread() override {
    BookmarkBarTest::SetUpOnMainThread();
    // Replace the default TestClipboard with one that defers reads.
    ui::Clipboard::DestroyClipboardForCurrentThread();
    auto clipboard = std::make_unique<DeferredReadTextClipboard>();
    clipboard_ = clipboard.get();
    ui::Clipboard::SetClipboardForCurrentThread(std::move(clipboard));
  }

  void TearDownOnMainThread() override {
    clipboard_ = nullptr;
    BookmarkBarTest::TearDownOnMainThread();
  }

 protected:
  raw_ptr<DeferredReadTextClipboard> clipboard_ = nullptr;
};

}  // namespace

// Verifies that removing a bookmark folder while the context menu's async
// paste check is pending does not show a menu for the removed folder.
IN_PROC_BROWSER_TEST_F(BookmarkBarContextMenuPasteCheckTest,
                       FolderRemovedDuringPasteCheck) {
  CreateBookmarkFolder();
  views::View* button = GetBookmarkButton(0);
  ASSERT_TRUE(button);

  gfx::Point point;
  views::View::ConvertPointToScreen(button, &point);
  bookmark_bar()->ShowContextMenuForViewImpl(button, point,
                                             ui::mojom::MenuSourceType::kMouse);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return clipboard_->HasPendingReadText();
  })) << "The context menu paste check did not reach the clipboard read.";

  bookmarks::BookmarkModel* model =
      BookmarkModelFactory::GetForBrowserContext(browser()->GetProfile());
  const bookmarks::BookmarkNode* folder =
      model->bookmark_bar_node()->children()[0];
  ASSERT_TRUE(folder->is_folder());

  // Suspend undo tracking so the removed node is deleted immediately rather
  // than kept alive by the undo stack.
  UndoManager* undo_manager =
      BookmarkUndoServiceFactory::GetForProfile(browser()->GetProfile())
          ->undo_manager();
  undo_manager->SuspendUndoTracking();
  model->Remove(folder, bookmarks::metrics::BookmarkEditSource::kOther,
                FROM_HERE);
  undo_manager->ResumeUndoTracking();
  RunScheduledLayouts();

  clipboard_->CompletePendingReadText();

  EXPECT_FALSE(views::MenuController::GetActiveInstance());
}

namespace {

ui::AXActionData CreateAXActionDataWithAction(ax::mojom::Action action) {
  ui::AXActionData data;
  data.action = action;
  return data;
}

}  // namespace

IN_PROC_BROWSER_TEST_F(BookmarkBarTest, BookmarkFolderAXExpand) {
  CreateBookmarkFolder();
  EXPECT_TRUE(GetBookmarkButton(0)->HandleAccessibleAction(
      CreateAXActionDataWithAction(ax::mojom::Action::kExpand)));
}

IN_PROC_BROWSER_TEST_F(BookmarkBarTest, BookmarkFolderAXCollapse) {
  CreateBookmarkFolder();
  EXPECT_TRUE(GetBookmarkButton(0)->HandleAccessibleAction(
      CreateAXActionDataWithAction(ax::mojom::Action::kCollapse)));
}

namespace {

// The key that opens a click in a new tab: Cmd on Mac, Ctrl elsewhere.
#if BUILDFLAG(IS_MAC)
constexpr int kNewTabModifier = ui::EF_COMMAND_DOWN;
#else
constexpr int kNewTabModifier = ui::EF_CONTROL_DOWN;
#endif

// What the user sees after clicking a URL button on the bookmark bar.
enum class ClickResult {
  kCurrentTab,
  kNewBackgroundTab,
  kNewForegroundTab,
  kNewSplitTab,
  kNewWindow,
  kNothing,
};

struct ClickTestCase {
  const char* name;
  // The mouse button and the modifier keys held during the click.
  int flags;
  ClickResult result;
};

// Clicks a URL button on the bookmark bar with each mouse button and modifier
// combination, through the real navigation code, and checks where the bookmark
// opens. This pins down the user-visible result of each combination, whichever
// layer decides it.
class BookmarkBarClickTest : public BookmarkBarTestBase,
                             public testing::WithParamInterface<ClickTestCase> {
 protected:
  // Sends the press and release of a click to `button`, so the button decides
  // whether the click triggers it.
  void Click(views::Button* button, int flags) {
    const int mouse_button =
        flags & (ui::EF_LEFT_MOUSE_BUTTON | ui::EF_MIDDLE_MOUSE_BUTTON);
    const gfx::Point center = button->GetLocalBounds().CenterPoint();
    button->OnMousePressed(ui::MouseEvent(ui::EventType::kMousePressed, center,
                                          center, ui::EventTimeForNow(), flags,
                                          mouse_button));
    button->OnMouseReleased(
        ui::MouseEvent(ui::EventType::kMouseReleased, center, center,
                       ui::EventTimeForNow(), flags, mouse_button));
  }
};

}  // namespace

IN_PROC_BROWSER_TEST_P(BookmarkBarClickTest, UrlButton) {
  ASSERT_TRUE(embedded_test_server()->Start());
  const GURL url = embedded_test_server()->GetURL("/title1.html");
  CreateBookmarkButton(url);

  TabStripModel* const tab_strip = browser()->GetTabStripModel();
  ASSERT_EQ(1, tab_strip->count());
  content::WebContents* const original_contents =
      tab_strip->GetActiveWebContents();
  tabs::TabInterface* const original_tab = tab_strip->GetActiveTab();
  const GURL original_url = original_contents->GetLastCommittedURL();
  ASSERT_NE(url, original_url);

  Click(GetBookmarkButton(0), GetParam().flags);

  // The tab or window is created before the click returns; only the page load
  // is asynchronous.
  const std::vector<BrowserWindowInterface*> browsers =
      GetAllBrowserWindowInterfaces();
  // The tab the bookmark opened in, if any.
  tabs::TabInterface* opened_tab = nullptr;
  switch (GetParam().result) {
    case ClickResult::kCurrentTab:
      ASSERT_EQ(1u, browsers.size());
      ASSERT_EQ(1, tab_strip->count());
      opened_tab = original_tab;
      break;
    case ClickResult::kNewBackgroundTab:
      ASSERT_EQ(1u, browsers.size());
      ASSERT_EQ(2, tab_strip->count());
      EXPECT_EQ(original_tab, tab_strip->GetActiveTab());
      opened_tab = tab_strip->GetTabAtIndex(1);
      EXPECT_FALSE(opened_tab->IsSplit());
      break;
    case ClickResult::kNewForegroundTab:
      ASSERT_EQ(1u, browsers.size());
      ASSERT_EQ(2, tab_strip->count());
      opened_tab = tab_strip->GetActiveTab();
      EXPECT_NE(original_tab, opened_tab);
      EXPECT_FALSE(opened_tab->IsSplit());
      break;
    case ClickResult::kNewSplitTab:
      ASSERT_EQ(1u, browsers.size());
      ASSERT_EQ(2, tab_strip->count());
      opened_tab =
          tab_strip->GetTabAtIndex(1 - tab_strip->GetIndexOfTab(original_tab));
      ASSERT_TRUE(opened_tab->IsSplit());
      EXPECT_EQ(original_tab->GetSplit(), opened_tab->GetSplit());
      break;
    case ClickResult::kNewWindow: {
      ASSERT_EQ(2u, browsers.size());
      EXPECT_EQ(1, tab_strip->count());
      BrowserWindowInterface* const new_browser =
          browsers[0] == browser() ? browsers[1] : browsers[0];
      ASSERT_EQ(1, new_browser->GetTabStripModel()->count());
      opened_tab = new_browser->GetTabStripModel()->GetActiveTab();
      break;
    }
    case ClickResult::kNothing:
      EXPECT_EQ(1u, browsers.size());
      EXPECT_EQ(1, tab_strip->count());
      break;
  }

  if (opened_tab) {
    EXPECT_TRUE(content::WaitForLoadStop(opened_tab->GetContents()));
    EXPECT_EQ(url, opened_tab->GetContents()->GetLastCommittedURL());
  }
  if (opened_tab != original_tab) {
    EXPECT_FALSE(original_contents->GetController().GetPendingEntry());
    EXPECT_EQ(original_url, original_contents->GetLastCommittedURL());
  }
}

INSTANTIATE_TEST_SUITE_P(
    ,
    BookmarkBarClickTest,
    testing::ValuesIn<ClickTestCase>({
        // Every combination of modifier keys with the left button.
        {"Left", ui::EF_LEFT_MOUSE_BUTTON, ClickResult::kCurrentTab},
        {"LeftNewTabModifier", ui::EF_LEFT_MOUSE_BUTTON | kNewTabModifier,
         ClickResult::kNewBackgroundTab},
        {"LeftShift", ui::EF_LEFT_MOUSE_BUTTON | ui::EF_SHIFT_DOWN,
         ClickResult::kNewWindow},
        // Alt asks to save the link, which a bookmark can't do.
        {"LeftAlt", ui::EF_LEFT_MOUSE_BUTTON | ui::EF_ALT_DOWN,
         ClickResult::kNothing},
        {"LeftNewTabModifierShift",
         ui::EF_LEFT_MOUSE_BUTTON | kNewTabModifier | ui::EF_SHIFT_DOWN,
         ClickResult::kNewForegroundTab},
        {"LeftNewTabModifierAlt",
         ui::EF_LEFT_MOUSE_BUTTON | kNewTabModifier | ui::EF_ALT_DOWN,
         ClickResult::kNewSplitTab},
        {"LeftShiftAlt",
         ui::EF_LEFT_MOUSE_BUTTON | ui::EF_SHIFT_DOWN | ui::EF_ALT_DOWN,
         ClickResult::kNewWindow},
        {"LeftNewTabModifierShiftAlt",
         ui::EF_LEFT_MOUSE_BUTTON | kNewTabModifier | ui::EF_SHIFT_DOWN |
             ui::EF_ALT_DOWN,
         ClickResult::kNewForegroundTab},
        // The middle button with Ctrl (Cmd on Mac) isn't listed: it opens the
        // bookmark the same way as the left button with the same keys.
        {"Middle", ui::EF_MIDDLE_MOUSE_BUTTON, ClickResult::kNewBackgroundTab},
        {"MiddleShift", ui::EF_MIDDLE_MOUSE_BUTTON | ui::EF_SHIFT_DOWN,
         ClickResult::kNewForegroundTab},
        {"MiddleAlt", ui::EF_MIDDLE_MOUSE_BUTTON | ui::EF_ALT_DOWN,
         ClickResult::kNewBackgroundTab},
        {"MiddleShiftAlt",
         ui::EF_MIDDLE_MOUSE_BUTTON | ui::EF_SHIFT_DOWN | ui::EF_ALT_DOWN,
         ClickResult::kNewForegroundTab},
    }),
    [](const testing::TestParamInfo<ClickTestCase>& info) {
      return info.param.name;
    });
