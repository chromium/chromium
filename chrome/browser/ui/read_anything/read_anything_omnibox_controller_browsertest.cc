// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/read_anything/read_anything_omnibox_controller.h"

#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "base/auto_reset.h"
#include "base/check.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/memory/scoped_refptr.h"
#include "base/strings/stringprintf.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/scoped_mock_time_message_loop_task_runner.h"
#include "base/test/simple_test_tick_clock.h"
#include "base/threading/thread_restrictions.h"
#include "base/time/tick_clock.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "chrome/browser/optimization_guide/optimization_guide_keyed_service.h"
#include "chrome/browser/optimization_guide/optimization_guide_keyed_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/actions/chrome_action_id.h"
#include "chrome/browser/ui/animation/browser_animation_controller.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/page_action/page_action_controller.h"
#include "chrome/browser/ui/page_action/page_action_enums.h"
#include "chrome/browser/ui/page_action/page_action_triggers.h"
#include "chrome/browser/ui/read_anything/read_anything_controller.h"
#include "chrome/browser/ui/read_anything/read_anything_entry_point_controller.h"
#include "chrome/browser/ui/read_anything/read_anything_enums.h"
#include "chrome/browser/ui/read_anything/read_anything_prefs.h"
#include "chrome/browser/ui/side_panel/side_panel_action_callback.h"
#include "chrome/browser/ui/side_panel/side_panel_enums.h"
#include "chrome/browser/ui/side_panel/side_panel_registry.h"
#include "chrome/browser/ui/side_panel/side_panel_ui.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/toolbar/pinned_toolbar/pinned_toolbar_actions_model.h"
#include "chrome/browser/ui/user_education/browser_user_education_interface.h"
#include "chrome/browser/ui/views/animations/side_panel_animations.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/chrome_test_path_utils.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "chrome/test/user_education/interactive_feature_promo_test.h"
#include "components/feature_engagement/public/feature_constants.h"
#include "components/prefs/pref_service.h"
#include "components/tabs/public/tab_interface.h"
#include "components/ukm/test_ukm_recorder.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/test_navigation_observer.h"
#include "content/public/test/test_utils.h"
#include "net/test/embedded_test_server/controllable_http_response.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "services/metrics/public/cpp/ukm_builders.h"
#include "services/metrics/public/cpp/ukm_source.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/accessibility/accessibility_features.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/gfx/animation/animation.h"
#include "ui/gfx/animation/animation_container.h"
#include "ui/gfx/animation/animation_runner.h"
#include "ui/gfx/animation/animation_test_api.h"
#include "url/url_constants.h"

using read_anything::ReadAnythingEntryPointController;
using read_anything::mojom::ReadAnythingOpenTrigger;
using ui_test_utils::NavigateToURL;

namespace {

// Runs animations only when a test advances them with
// gfx::AnimationContainerTestApi::IncrementTime().
class ManualAnimationRunner : public gfx::AnimationRunner {
 public:
  void Stop() override {}

 protected:
  void OnStart(base::TimeDelta min_interval, base::TimeDelta elapsed) override {
  }
};

// Serves a distillable test PDF over HTTP and pauses the body mid-response so
// tests can exercise the async wait for PDF document load completion.
class HeldPdfServer {
 public:
  HeldPdfServer() {
    base::ScopedAllowBlockingForTesting allow_blocking;
    base::FilePath pdf_path = chrome_test_utils::GetTestFilePath(
        base::FilePath(FILE_PATH_LITERAL("pdf/accessibility")),
        base::FilePath(
            FILE_PATH_LITERAL("paragraphs-and-heading-untagged.pdf")));
    CHECK(base::ReadFileToString(pdf_path, &pdf_contents_));
    CHECK_GT(pdf_contents_.size(), kInitialChunkSize);

    response_ = std::make_unique<net::test_server::ControllableHttpResponse>(
        &server_, kPdfPath);
    server_handle_ = server_.StartAndReturnHandle();
    CHECK(server_handle_);
  }

  ~HeldPdfServer() {
    if (started_ && !done_) {
      response_->Done();
    }
  }

  void NavigateAndHold(BrowserWindowInterface* browser) {
    content::WebContents* web_contents =
        browser->GetActiveTabInterface()->GetContents();
    content::TestNavigationObserver nav_observer(web_contents);
    ui_test_utils::NavigateToURLWithDisposition(
        browser, server_.GetURL(kPdfPath),
        ui::mojom::WindowOpenDisposition::kCurrentTab,
        ui_test_utils::BROWSER_TEST_NO_WAIT);
    response_->WaitForRequest();
    started_ = true;
    response_->Send(
        base::StringPrintf("HTTP/1.1 200 OK\r\n"
                           "Content-Type: application/pdf\r\n"
                           "Content-Length: %zu\r\n"
                           "\r\n",
                           pdf_contents_.size()));
    response_->Send(pdf_contents_.substr(0, kInitialChunkSize));
    nav_observer.WaitForNavigationFinished();
    ASSERT_TRUE(nav_observer.last_navigation_succeeded());
  }

  void FinishResponse() {
    CHECK(started_);
    CHECK(!done_);
    done_ = true;
    response_->Send(pdf_contents_.substr(kInitialChunkSize));
    response_->Done();
  }

 private:
  static constexpr char kPdfPath[] = "/slow.pdf";
  static constexpr size_t kInitialChunkSize = 16;

  std::string pdf_contents_;
  net::test_server::EmbeddedTestServer server_;
  std::unique_ptr<net::test_server::ControllableHttpResponse> response_;
  net::test_server::EmbeddedTestServerHandle server_handle_;
  bool started_ = false;
  bool done_ = false;
};

}  // namespace

class ReadAnythingOmniboxControllerTestBase
    : public InProcessBrowserTest,
      public page_actions::PageActionObserver {
 public:
  ReadAnythingOmniboxControllerTestBase()
      : PageActionObserver(kActionSidePanelShowReadAnything),
        debounce_delay_(
            ReadAnythingOmniboxController::SetDebounceDelayForTesting(
                base::Days(1))),
        tick_clock_override_(
            ReadAnythingOmniboxController::SetTickClockForTesting(
                &tick_clock_)) {
    // Advance past null TimeTicks() so recorded timestamps satisfy !is_null().
    tick_clock_.Advance(base::Seconds(100));
  }

  void TearDown() override {
    ReadAnythingEntryPointController::ResetCheckCountForTesting();
  }

  void VerifyUIState() {
    auto* controller =
        ReadAnythingController::From(browser()->GetActiveTabInterface());
    ASSERT_EQ(controller->GetPresentationState(),
              ReadAnythingController::PresentationState::kInImmersiveOverlay);
  }

  void OpenRMWithOmnibox() {
    actions::ActionInvocationContext context;
    context.SetProperty(page_actions::kPageActionTriggerKey, 1);
    ReadAnythingEntryPointController::InvokePageAction(browser(), context);
  }

  void RegisterPageActionObserver() {
    auto* page_action_controller = page_actions::PageActionController::From(
        browser()->GetActiveTabInterface());
    CHECK(page_action_controller);
    RegisterAsPageActionObserver(*page_action_controller);
  }

  void ExpectPageActionStateImmediate(bool expected_state) {
    EXPECT_EQ(GetCurrentPageActionState().showing, expected_state);
  }

  void WaitForPageActionShowing(bool expected_state) {
    ASSERT_TRUE(base::test::RunUntil([&]() {
      return GetCurrentPageActionState().showing == expected_state;
    }));
  }

  void WaitForChipShowing(bool expected_state) {
    ASSERT_TRUE(base::test::RunUntil([&]() {
      return GetCurrentPageActionState().chip_showing == expected_state;
    }));
  }

  // Waits until the IPH promo has shown and its response timer has started.
  // `MaybeShowFeaturePromo()` is asynchronous and may wait on promo
  // preconditions (e.g., window activation) even after the page action itself
  // is showing.
  void WaitForIphResponseTimerRunning() {
    ReadAnythingOmniboxController* omnibox_controller = GetOmniboxController();
    ASSERT_TRUE(base::test::RunUntil([&]() {
      return omnibox_controller->GetIphResponseTimerForTesting().IsRunning();
    }));
  }

  void ShowPageAction() {
    tabs::TabInterface* tab = browser()->GetTabStripModel()->GetActiveTab();
    page_actions::PageActionController::From(tab)->Show(
        kActionSidePanelShowReadAnything);
  }

  void MockLongDwellTime() { MockDwellTime(base::Seconds(5)); }

  void MockShortDwellTime() { MockDwellTime(base::Milliseconds(100)); }

  void MockDwellTime(base::TimeDelta time_delta) {
    base::TimeTicks time = tick_clock_.NowTicks() - time_delta;
    auto* controller =
        ReadAnythingController::From(browser()->GetActiveTabInterface());
    controller->SetDwellTimeForTesting(time);
  }

  void AdvanceClock(base::TimeDelta duration) { tick_clock_.Advance(duration); }

  ReadAnythingOmniboxController* GetOmniboxController(
      tabs::TabInterface* tab = nullptr) {
    if (!tab) {
      tab = browser()->GetActiveTabInterface();
    }
    auto* controller = ReadAnythingController::From(tab);
    CHECK(controller);
    auto* omnibox_controller = controller->omnibox_controller_for_testing();
    CHECK(omnibox_controller);
    return omnibox_controller;
  }

  void FireDebounceTimer() {
    base::OneShotTimer& timer =
        GetOmniboxController()->GetDebounceTimerForTesting();
    CHECK(timer.IsRunning());
    timer.FireNow();
  }

  // Shows the entry point on the first of two tabs with `dwell` already
  // counted.
  void ShowEntryPointOnFirstTab(base::TimeDelta dwell) {
    chrome::NewTab(browser(), NewTabTypes::kNoUserAction);
    browser()->GetTabStripModel()->ActivateTabAt(0);
    RegisterPageActionObserver();
    NavigateToDistillablePage();
    FireDebounceTimer();
    WaitForPageActionShowing(true);
    MockDwellTime(dwell);
  }

  void WaitForShowArticleDecision(
      const base::HistogramTester& histogram_tester) {
    ASSERT_TRUE(base::test::RunUntil([&]() {
      return histogram_tester.GetBucketCount(
                 "Accessibility.ReadAnything.OmniboxChipDecision",
                 ReadAnythingOmniboxChipDecision::kShowArticle) == 1;
    }));
  }

  void NavigateToDistillablePage(
      std::string_view path = "/long_text_page.html") {
    if (!embedded_test_server()->Started()) {
      ASSERT_TRUE(embedded_test_server()->Start());
    }
    GURL url = embedded_test_server()->GetURL(path);
    OptimizationGuideKeyedServiceFactory::GetForProfile(browser()->GetProfile())
        ->AddHintForTesting(
            url, optimization_guide::proto::READER_MODE_ELIGIBLE,
            std::optional<optimization_guide::OptimizationMetadata>());
    EXPECT_TRUE(NavigateToURL(browser(), url));
  }

  int GetOmniboxIgnoredCount() {
    PrefService* prefs = browser()->GetProfile()->GetPrefs();
    return prefs->GetInteger(
        prefs::kAccessibilityReadAnythingOmniboxChipIgnoredCount);
  }

  SidePanelEntry* read_anything_entry() {
    return SidePanelRegistry::From(browser()->GetActiveTabInterface())
        ->GetEntryForKey(
            SidePanelEntry::Key(SidePanelEntry::Id::kReadAnything));
  }

  void Activate(std::optional<SidePanelOpenTrigger> trigger) {
    SidePanelEntry* entry = read_anything_entry();
    entry->set_last_open_trigger(trigger);
    OnEntryShown(entry);
  }

  void OnEntryShown(SidePanelEntry* entry) {
    ReadAnythingOpenTrigger read_anything_trigger =
        entry->last_open_trigger().has_value()
            ? read_anything::SidePanelToReadAnythingOpenTrigger(
                  entry->last_open_trigger().value())
            : ReadAnythingOpenTrigger::kUnknown;
    ReadAnythingController::From(browser()->GetActiveTabInterface())
        ->OnEntryShown(read_anything_trigger);
  }

  // Animates the side panel only when the test advances the returned test API.
  gfx::AnimationContainerTestApi UseManualSidePanelAnimations() {
    // Keep the AutoReset alive for the test so rich animations stay enabled.
    rich_animations_ = gfx::AnimationTestApi::SetRichAnimationRenderMode(
        gfx::Animation::RichAnimationRenderMode::FORCE_ENABLED);
    auto animation_container = base::MakeRefCounted<gfx::AnimationContainer>();
    animation_container->SetAnimationRunner(
        std::make_unique<ManualAnimationRunner>());
    BrowserAnimationController::From(browser())
        ->SetAnimationContainerForTesting(SidePanelAnimations::kSidePanel,
                                          animation_container.get());
    return gfx::AnimationContainerTestApi(animation_container.get());
  }

 private:
  base::SimpleTestTickClock tick_clock_;
  base::AutoReset<base::TimeDelta> debounce_delay_;
  base::AutoReset<const base::TickClock*> tick_clock_override_;
  gfx::AnimationTestApi::RenderModeResetter rich_animations_;
};

class ReadAnythingOmniboxControllerBrowserTest
    : public InteractiveFeaturePromoTestMixin<
          ReadAnythingOmniboxControllerTestBase> {
 public:
  ReadAnythingOmniboxControllerBrowserTest()
      : InteractiveFeaturePromoTestMixin(UseDefaultTrackerAllowingPromos(
            {feature_engagement::kIPHReadingModePageActionLabelFeature})) {
    std::vector<base::test::FeatureRef> enabled_features = {
        features::kReadAnythingOmniboxChip,
        feature_engagement::kIPHReadingModePageActionLabelFeature,
    };
    scoped_feature_list_.InitWithFeatures(enabled_features, {});
  }

 protected:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(ReadAnythingOmniboxControllerBrowserTest,
                       PrimaryPageChanged_ShowsChipOnDistillablePage) {
  RegisterPageActionObserver();
  NavigateToDistillablePage();
  FireDebounceTimer();
  WaitForPageActionShowing(true);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingOmniboxControllerBrowserTest,
                       PrimaryPageChanged_ShowsChipOnLocalFilePdf) {
  base::AutoReset<size_t> min_pdf_text_length =
      ReadAnythingEntryPointController::SetMinPdfTextLengthForTesting(500);
  RegisterPageActionObserver();
  GURL url = chrome_test_utils::GetTestUrl(
      base::FilePath(FILE_PATH_LITERAL("pdf/accessibility")),
      base::FilePath(FILE_PATH_LITERAL("paragraphs-and-heading-untagged.pdf")));
  ASSERT_TRUE(url.SchemeIsFile());

  ASSERT_TRUE(NavigateToURL(browser(), url));
  FireDebounceTimer();

  WaitForPageActionShowing(true);
  WaitForChipShowing(true);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingOmniboxControllerBrowserTest,
                       SlowPdf_WaitsForLoadCompleteBeforeShowingChip) {
  base::AutoReset<size_t> min_pdf_text_length =
      ReadAnythingEntryPointController::SetMinPdfTextLengthForTesting(500);
  HeldPdfServer pdf_server;
  RegisterPageActionObserver();
  ReadAnythingEntryPointController::ResetCheckCountForTesting();
  base::HistogramTester histogram_tester;

  pdf_server.NavigateAndHold(browser());
  FireDebounceTimer();
  ASSERT_TRUE(base::test::RunUntil([]() {
    return ReadAnythingEntryPointController::CheckCountForTesting() == 1;
  }));

  ExpectPageActionStateImmediate(false);
  histogram_tester.ExpectBucketCount(
      "Accessibility.ReadAnything.OmniboxChipDecision",
      ReadAnythingOmniboxChipDecision::kShowPdf, 0);

  pdf_server.FinishResponse();

  WaitForPageActionShowing(true);
  WaitForChipShowing(true);
  histogram_tester.ExpectBucketCount(
      "Accessibility.ReadAnything.OmniboxChipDecision",
      ReadAnythingOmniboxChipDecision::kShowPdf, 1);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingOmniboxControllerBrowserTest,
                       SlowPdf_TabSwitchWhileLoadingDoesNotDuplicateCheck) {
  base::AutoReset<size_t> min_pdf_text_length =
      ReadAnythingEntryPointController::SetMinPdfTextLengthForTesting(500);
  HeldPdfServer pdf_server;
  RegisterPageActionObserver();
  ReadAnythingEntryPointController::ResetCheckCountForTesting();
  base::HistogramTester histogram_tester;

  pdf_server.NavigateAndHold(browser());
  FireDebounceTimer();
  ASSERT_TRUE(base::test::RunUntil([]() {
    return ReadAnythingEntryPointController::CheckCountForTesting() == 1;
  }));

  // Switch away and back while the PDF check is still in flight.
  chrome::NewTab(browser(), NewTabTypes::kNoUserAction);
  browser()->GetTabStripModel()->ActivateTabAt(1);
  browser()->GetTabStripModel()->ActivateTabAt(0);
  EXPECT_FALSE(
      GetOmniboxController()->GetDebounceTimerForTesting().IsRunning());
  EXPECT_EQ(ReadAnythingEntryPointController::CheckCountForTesting(), 1);

  pdf_server.FinishResponse();

  WaitForPageActionShowing(true);
  EXPECT_EQ(ReadAnythingEntryPointController::CheckCountForTesting(), 1);
  histogram_tester.ExpectBucketCount(
      "Accessibility.ReadAnything.OmniboxChipDecision",
      ReadAnythingOmniboxChipDecision::kShowPdf, 1);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingOmniboxControllerBrowserTest,
                       SlowPdf_FinishedInBackgroundShowsChipWhenForegrounded) {
  base::AutoReset<size_t> min_pdf_text_length =
      ReadAnythingEntryPointController::SetMinPdfTextLengthForTesting(500);
  HeldPdfServer pdf_server;
  RegisterPageActionObserver();
  ReadAnythingEntryPointController::ResetCheckCountForTesting();
  base::HistogramTester histogram_tester;

  pdf_server.NavigateAndHold(browser());
  FireDebounceTimer();
  ASSERT_TRUE(base::test::RunUntil([]() {
    return ReadAnythingEntryPointController::CheckCountForTesting() == 1;
  }));

  // Background the PDF tab before the response finishes.
  chrome::NewTab(browser(), NewTabTypes::kNoUserAction);
  browser()->GetTabStripModel()->ActivateTabAt(1);
  pdf_server.FinishResponse();

  // Wait for the PDF heuristic to finish while the tab is backgrounded.
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return histogram_tester.GetBucketCount(
               "Accessibility.ReadAnything.OmniboxChipDecision",
               ReadAnythingOmniboxChipDecision::kShowPdf) == 1;
  }));
  ExpectPageActionStateImmediate(false);

  // Foregrounding the tab should now show the entry point without re-running
  // the check.
  browser()->GetTabStripModel()->ActivateTabAt(0);
  WaitForPageActionShowing(true);
  WaitForChipShowing(true);
  EXPECT_EQ(ReadAnythingEntryPointController::CheckCountForTesting(), 1);
  histogram_tester.ExpectBucketCount(
      "Accessibility.ReadAnything.OmniboxChipDecision",
      ReadAnythingOmniboxChipDecision::kShowPdf, 1);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingOmniboxControllerBrowserTest,
                       SlowPdf_TabClosedWhileLoadingDoesNotCrashOrRecord) {
  base::AutoReset<size_t> min_pdf_text_length =
      ReadAnythingEntryPointController::SetMinPdfTextLengthForTesting(500);
  // Keep a second tab open so closing the PDF tab does not close the browser.
  chrome::NewTab(browser(), NewTabTypes::kNoUserAction);
  browser()->GetTabStripModel()->ActivateTabAt(0);
  RegisterPageActionObserver();
  ReadAnythingEntryPointController::ResetCheckCountForTesting();
  base::HistogramTester histogram_tester;

  {
    HeldPdfServer pdf_server;
    pdf_server.NavigateAndHold(browser());
    FireDebounceTimer();
    ASSERT_TRUE(base::test::RunUntil([]() {
      return ReadAnythingEntryPointController::CheckCountForTesting() == 1;
    }));

    browser()->GetTabStripModel()->GetActiveTab()->Close();
    pdf_server.FinishResponse();
    // Exiting the scope shuts down `pdf_server`, waiting for the IO thread to
    // finish processing `FinishResponse()`.
  }
  content::RunAllTasksUntilIdle();

  EXPECT_EQ(GetOmniboxIgnoredCount(), 0);
  histogram_tester.ExpectBucketCount(
      "Accessibility.ReadAnything.OmniboxChipDecision",
      ReadAnythingOmniboxChipDecision::kShowPdf, 0);
}

// TODO(crbug.com/591920947): Re-enable under WebUILocationBar once
// `WebUIPageActionControl` resets `PageActionModel::is_chip_showing_` on hide
// and merge back into `ReadAnythingOmniboxControllerBrowserTest`.
// `kWebUIToolbar` is also disabled because it enables
// `IsWebUILocationBarEnabled()`.
class ReadAnythingOmniboxControllerChipResetBrowserTest
    : public ReadAnythingOmniboxControllerBrowserTest {
 public:
  ReadAnythingOmniboxControllerChipResetBrowserTest() {
    disabled_features_.InitWithFeatures(
        {}, {features::kWebUILocationBar, features::kWebUIToolbar});
  }

 private:
  base::test::ScopedFeatureList disabled_features_;
};

IN_PROC_BROWSER_TEST_F(
    ReadAnythingOmniboxControllerChipResetBrowserTest,
    PrimaryPageChanged_ShowsIconOnDistillablePageAfterIgnoredManyTimes) {
  RegisterPageActionObserver();
  NavigateToDistillablePage();
  FireDebounceTimer();
  WaitForChipShowing(true);
  browser()->GetProfile()->GetPrefs()->SetInteger(
      prefs::kAccessibilityReadAnythingOmniboxChipIgnoredCount, 5);

  MockLongDwellTime();
  NavigateToDistillablePage();
  FireDebounceTimer();

  WaitForPageActionShowing(true);
  EXPECT_FALSE(GetCurrentPageActionState().chip_showing);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingOmniboxControllerChipResetBrowserTest,
                       PrimaryPageChanged_CollapsesOnFourthPage) {
  RegisterPageActionObserver();
  // 1st page: chip is expanded.
  NavigateToDistillablePage();
  FireDebounceTimer();
  WaitForChipShowing(true);
  EXPECT_EQ(GetOmniboxIgnoredCount(), 0);

  // 2nd page: chip is expanded.
  MockLongDwellTime();
  NavigateToDistillablePage();
  FireDebounceTimer();
  WaitForChipShowing(true);
  EXPECT_EQ(GetOmniboxIgnoredCount(), 1);

  // 3rd page: chip is expanded.
  MockLongDwellTime();
  NavigateToDistillablePage();
  FireDebounceTimer();
  WaitForChipShowing(true);
  EXPECT_EQ(GetOmniboxIgnoredCount(), 2);

  // 4th page: chip should collapse (icon only, chip not showing).
  MockLongDwellTime();
  NavigateToDistillablePage();
  FireDebounceTimer();
  WaitForPageActionShowing(true);
  EXPECT_FALSE(GetCurrentPageActionState().chip_showing);
  EXPECT_EQ(GetOmniboxIgnoredCount(), 3);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingOmniboxControllerBrowserTest,
                       PrimaryPageChanged_HidesBeforeCheckCompletes) {
  RegisterPageActionObserver();
  NavigateToDistillablePage();
  FireDebounceTimer();
  WaitForPageActionShowing(true);
  auto* const user_ed = BrowserUserEducationInterface::From(browser());
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return user_ed->IsFeaturePromoActive(
        feature_engagement::kIPHReadingModePageActionLabelFeature);
  }));

  // The previous page's entry point and IPH don't linger while the new page is
  // checked.
  ASSERT_TRUE(NavigateToURL(browser(), GURL("https://www.example.com")));
  ExpectPageActionStateImmediate(false);
  EXPECT_FALSE(user_ed->IsFeaturePromoActive(
      feature_engagement::kIPHReadingModePageActionLabelFeature));
}

IN_PROC_BROWSER_TEST_F(
    ReadAnythingOmniboxControllerBrowserTest,
    PrimaryPageChanged_RecordsShownMetricsOnConsecutiveDistillablePages) {
  base::HistogramTester histogram_tester;
  ukm::TestAutoSetUkmRecorder ukm_recorder;
  RegisterPageActionObserver();
  NavigateToDistillablePage();
  FireDebounceTimer();
  WaitForChipShowing(true);

  // Use a different URL so the page action metrics see a new page.
  NavigateToDistillablePage("/long_text_page.html?page=2");
  ExpectPageActionStateImmediate(false);
  FireDebounceTimer();
  WaitForChipShowing(true);

  // Navigate away so the second page logs its UKM.
  ASSERT_TRUE(NavigateToURL(browser(), GURL(url::kAboutBlankURL)));

  histogram_tester.ExpectBucketCount(
      "PageActionController.ReadingMode.Icon.CTR2",
      page_actions::PageActionCTREvent::kShown, 2);
  histogram_tester.ExpectBucketCount(
      "PageActionController.ReadingMode.Chip.CTR2",
      page_actions::PageActionCTREvent::kShown, 2);

  using UkmEntry = ukm::builders::Accessibility_ReadAnything_OmniboxEntryPoint;
  auto entries = ukm_recorder.GetEntriesByName(UkmEntry::kEntryName);
  // The initial about:blank page also logs an entry if its check finishes
  // before the first navigation, so only check the distillable pages.
  std::erase_if(entries, [&](const ukm::mojom::UkmEntry* entry) {
    const ukm::UkmSource* source =
        ukm_recorder.GetSourceForSourceId(entry->source_id);
    return !source || !source->url().SchemeIsHTTPOrHTTPS();
  });
  ASSERT_EQ(entries.size(), 2u);
  for (const ukm::mojom::UkmEntry* entry : entries) {
    ukm_recorder.ExpectEntryMetric(entry, UkmEntry::kShownName, 1);
  }
}

IN_PROC_BROWSER_TEST_F(
    ReadAnythingOmniboxControllerBrowserTest,
    PrimaryPageChanged_CollapsingChipDoesNotRecordShownOnNewPage) {
  RegisterPageActionObserver();
  NavigateToDistillablePage();
  FireDebounceTimer();
  WaitForChipShowing(true);
  // The next ignore collapses the chip.
  browser()->GetProfile()->GetPrefs()->SetInteger(
      prefs::kAccessibilityReadAnythingOmniboxChipIgnoredCount, 2);

  base::HistogramTester histogram_tester;
  MockLongDwellTime();
  ASSERT_TRUE(NavigateToURL(browser(), GURL("https://www.example.com")));
  EXPECT_EQ(GetOmniboxIgnoredCount(), 3);

  histogram_tester.ExpectBucketCount(
      "PageActionController.ReadingMode.Icon.CTR2",
      page_actions::PageActionCTREvent::kShown, 0);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingOmniboxControllerBrowserTest,
                       PrimaryPageChanged_HidesOnNonHttp) {
  RegisterPageActionObserver();
  NavigateToDistillablePage();
  FireDebounceTimer();
  WaitForPageActionShowing(true);

  EXPECT_TRUE(NavigateToURL(browser(), GURL(url::kAboutBlankURL)));

  WaitForPageActionShowing(false);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingOmniboxControllerBrowserTest,
                       PrimaryPageChanged_HidesOnKnownPoorlyDistilledSites) {
  RegisterPageActionObserver();
  NavigateToDistillablePage();
  FireDebounceTimer();
  WaitForPageActionShowing(true);

  EXPECT_TRUE(NavigateToURL(browser(), GURL("https://www.youtube.com")));

  WaitForPageActionShowing(false);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingOmniboxControllerBrowserTest,
                       PrimaryPageChanged_UpdatesIgnoredCount) {
  RegisterPageActionObserver();
  // When the page changes with no previous page, ignored count stays at 0.
  EXPECT_TRUE(NavigateToURL(browser(), GURL("https://www.example.com")));
  EXPECT_EQ(GetOmniboxIgnoredCount(), 0);

  // Show the omnibox chip on this page and dwell on it for long enough. The
  // ignored count is still 0.
  NavigateToDistillablePage();
  FireDebounceTimer();
  WaitForPageActionShowing(true);
  MockLongDwellTime();
  EXPECT_EQ(GetOmniboxIgnoredCount(), 0);

  // After changing pages again, the ignored count should increment because the
  // omnibox entrypoint was showing on the previous page and was dwelled on for
  // a non-trivial amount of time.
  EXPECT_TRUE(NavigateToURL(browser(), GURL("https://www.youtube.com")));
  EXPECT_EQ(GetOmniboxIgnoredCount(), 1);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingOmniboxControllerBrowserTest,
                       PrimaryPageChanged_DoesNotUpdateIgnoredCountIfRMOpened) {
  RegisterPageActionObserver();
  // When the page changes with no previous page, ignored count stays at 0.
  EXPECT_TRUE(NavigateToURL(browser(), GURL("https://www.example.com")));
  EXPECT_EQ(GetOmniboxIgnoredCount(), 0);

  // Show the omnibox chip on this page and dwell on it for long enough. The
  // ignored count is still 0.
  ShowPageAction();
  MockLongDwellTime();
  EXPECT_EQ(GetOmniboxIgnoredCount(), 0);

  // Now when the page changes after RM is opened, the chip is not considered
  // ignored.
  OpenRMWithOmnibox();
  VerifyUIState();
  WaitForPageActionShowing(false);
  EXPECT_TRUE(NavigateToURL(browser(), GURL("https://www.youtube.com")));
  EXPECT_EQ(GetOmniboxIgnoredCount(), 0);
}

IN_PROC_BROWSER_TEST_F(
    ReadAnythingOmniboxControllerBrowserTest,
    PrimaryPageChanged_DoesNotUpdateIgnoredCountIfPageNotDwelledOn) {
  // When the page changes with no previous page, ignored count stays at 0.
  EXPECT_TRUE(NavigateToURL(browser(), GURL("https://www.example.com")));
  EXPECT_EQ(GetOmniboxIgnoredCount(), 0);

  // Show the omnibox chip on this page and dwell only briefly.
  ShowPageAction();
  MockShortDwellTime();
  EXPECT_EQ(GetOmniboxIgnoredCount(), 0);

  // After changing pages again, the ignored count should still be 0 since the
  // user was not on the previous page long enough to read anything.
  EXPECT_TRUE(NavigateToURL(browser(), GURL("https://www.youtube.com")));
  EXPECT_EQ(GetOmniboxIgnoredCount(), 0);
}

IN_PROC_BROWSER_TEST_F(
    ReadAnythingOmniboxControllerBrowserTest,
    PrimaryPageChanged_DoesNotCountTimeBeforeEntryPointShownAsDwellTime) {
  RegisterPageActionObserver();
  NavigateToDistillablePage();
  ExpectPageActionStateImmediate(false);

  // Mimic a long delay before the entry point is shown, e.g. a slow page load.
  MockLongDwellTime();
  FireDebounceTimer();
  WaitForPageActionShowing(true);

  // The entry point was only briefly shown, so it wasn't ignored.
  EXPECT_TRUE(NavigateToURL(browser(), GURL("https://www.youtube.com")));
  EXPECT_EQ(GetOmniboxIgnoredCount(), 0);
}

IN_PROC_BROWSER_TEST_F(
    ReadAnythingOmniboxControllerBrowserTest,
    PrimaryPageChanged_DoesNotCountBackgroundTimeAsDwellTime) {
  ShowEntryPointOnFirstTab(base::Milliseconds(1500));

  // Backgrounding Tab 0 should pause the dwell timer.
  browser()->GetTabStripModel()->ActivateTabAt(1);
  AdvanceClock(base::Seconds(2));

  // Switching back and navigating away immediately stays under the 3s
  // threshold.
  browser()->GetTabStripModel()->ActivateTabAt(0);
  EXPECT_TRUE(NavigateToURL(browser(), GURL("https://www.youtube.com")));
  EXPECT_EQ(GetOmniboxIgnoredCount(), 0);
}

IN_PROC_BROWSER_TEST_F(
    ReadAnythingOmniboxControllerBrowserTest,
    PrimaryPageChanged_CountsCumulativeForegroundDwellTimeAcrossTabSwitches) {
  ShowEntryPointOnFirstTab(base::Milliseconds(2500));

  // Switching away pauses the timer; switching back resumes it.
  browser()->GetTabStripModel()->ActivateTabAt(1);
  browser()->GetTabStripModel()->ActivateTabAt(0);
  AdvanceClock(base::Seconds(1));

  EXPECT_TRUE(NavigateToURL(browser(), GURL("https://www.youtube.com")));
  EXPECT_EQ(GetOmniboxIgnoredCount(), 1);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingOmniboxControllerBrowserTest,
                       PrimaryPageChangedWithIphShowing_LogsNotOpenedAfterIph) {
  base::HistogramTester histogram_tester;
  RegisterPageActionObserver();
  NavigateToDistillablePage();
  FireDebounceTimer();
  WaitForPageActionShowing(true);
  WaitForIphResponseTimerRunning();

  EXPECT_TRUE(NavigateToURL(browser(), GURL("https://www.youtube.com")));
  WaitForPageActionShowing(false);

  histogram_tester.ExpectUniqueSample(
      "Accessibility.ReadAnything.OpenedAfterOmniboxIPH", false, 1);
}

IN_PROC_BROWSER_TEST_F(
    ReadAnythingOmniboxControllerBrowserTest,
    PrimaryPageChangedWithNoIphShowing_DoesNotLogOpenedAfterIph) {
  base::HistogramTester histogram_tester;
  EXPECT_TRUE(NavigateToURL(browser(), GURL("https://www.youtube.com")));
  histogram_tester.ExpectTotalCount(
      "Accessibility.ReadAnything.OpenedAfterOmniboxIPH", 0);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingOmniboxControllerBrowserTest,
                       PrimaryPageChanged_DoesNotCheckIfRMOpened) {
  RegisterPageActionObserver();
  // It's easier to test this in SP mode so that page changes don't close RM.
  ReadAnythingEntryPointController::ShowUI(
      browser(), ReadAnythingOpenTrigger::kOmniboxChip,
      ReadAnythingEntryPointController::Presentation::kSidePanel);
  ReadAnythingEntryPointController::ResetCheckCountForTesting();

  NavigateToDistillablePage();
  if (base::OneShotTimer& timer =
          GetOmniboxController()->GetDebounceTimerForTesting();
      timer.IsRunning()) {
    timer.FireNow();
  }
  ExpectPageActionStateImmediate(false);
  EXPECT_EQ(ReadAnythingEntryPointController::CheckCountForTesting(), 0);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingOmniboxControllerBrowserTest,
                       PageChangeWithLoadingIsDebounced) {
  const base::AutoReset<base::TimeDelta> debounce_delay =
      ReadAnythingOmniboxController::SetDebounceDelayForTesting(
          ReadAnythingOmniboxController::kDebounceDelay);
  base::ScopedMockTimeMessageLoopTaskRunner mocked_task_runner;

  // Navigate to a new page.
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), GURL("https://www.example.com"),
      ui::mojom::WindowOpenDisposition::kCurrentTab,
      ui_test_utils::BROWSER_TEST_NO_WAIT);
  mocked_task_runner->RunUntilIdle();

  // Advance time by 500ms. The 1s timer should not have fired.
  mocked_task_runner->FastForwardBy(base::Milliseconds(500));
  EXPECT_EQ(ReadAnythingEntryPointController::CheckCountForTesting(), 0);

  // Navigate again. This should restart the timer.
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), GURL("https://www.support.google.com"),
      ui::mojom::WindowOpenDisposition::kCurrentTab,
      ui_test_utils::BROWSER_TEST_NO_WAIT);
  mocked_task_runner->RunUntilIdle();

  // Advance time by another 700ms. Total 1.2s since first nav, but only 700ms
  // since second nav. Timer should still not have fired if it restarted.
  mocked_task_runner->FastForwardBy(base::Milliseconds(700));
  EXPECT_EQ(ReadAnythingEntryPointController::CheckCountForTesting(), 0);

  // Advance remaining 300ms for the second navigation.
  mocked_task_runner->FastForwardBy(base::Milliseconds(300));
  EXPECT_EQ(ReadAnythingEntryPointController::CheckCountForTesting(), 1);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingOmniboxControllerBrowserTest,
                       TabForegroundedIsDebounced) {
  RegisterPageActionObserver();
  NavigateToDistillablePage();
  ReadAnythingEntryPointController::ResetCheckCountForTesting();

  // Switch tabs in quick succession.
  chrome::NewTab(browser(), NewTabTypes::kNoUserAction);
  browser()->GetTabStripModel()->ActivateTabAt(1);
  browser()->GetTabStripModel()->ActivateTabAt(0);
  browser()->GetTabStripModel()->ActivateTabAt(1);
  browser()->GetTabStripModel()->ActivateTabAt(0);

  // After the last switch, wait until the page action shows. It should have
  // only shown once despite foregrounding the distillable page several times.
  FireDebounceTimer();
  WaitForPageActionShowing(true);
  EXPECT_EQ(ReadAnythingEntryPointController::CheckCountForTesting(), 1);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingOmniboxControllerBrowserTest,
                       TabForegroundedDoesNotCheckIfAlreadyChecked) {
  RegisterPageActionObserver();
  NavigateToDistillablePage();
  FireDebounceTimer();
  WaitForPageActionShowing(true);
  EXPECT_GT(ReadAnythingEntryPointController::CheckCountForTesting(), 0);
  ReadAnythingEntryPointController::ResetCheckCountForTesting();

  // Switch tabs in quick succession.
  chrome::NewTab(browser(), NewTabTypes::kNoUserAction);
  browser()->GetTabStripModel()->ActivateTabAt(1);
  browser()->GetTabStripModel()->ActivateTabAt(0);
  browser()->GetTabStripModel()->ActivateTabAt(1);
  browser()->GetTabStripModel()->ActivateTabAt(0);

  EXPECT_FALSE(
      GetOmniboxController()->GetDebounceTimerForTesting().IsRunning());
  EXPECT_EQ(ReadAnythingEntryPointController::CheckCountForTesting(), 0);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingOmniboxControllerBrowserTest,
                       TabForegroundedDoesNotCheckIfRMOpened) {
  RegisterPageActionObserver();
  NavigateToDistillablePage();
  OpenRMWithOmnibox();
  VerifyUIState();

  // Switch to tab 1.
  chrome::NewTab(browser(), NewTabTypes::kNoUserAction);
  browser()->GetTabStripModel()->ActivateTabAt(1);
  ReadAnythingEntryPointController::ResetCheckCountForTesting();

  // Switch back to tab 0 where RM should still be open. After it loads and
  // debounces, no checks should run.
  browser()->GetTabStripModel()->ActivateTabAt(0);
  VerifyUIState();
  EXPECT_FALSE(
      GetOmniboxController()->GetDebounceTimerForTesting().IsRunning());
  EXPECT_EQ(ReadAnythingEntryPointController::CheckCountForTesting(), 0);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingOmniboxControllerBrowserTest,
                       TabBackgrounded_DoesNotCheck) {
  NavigateToDistillablePage();
  EXPECT_TRUE(GetOmniboxController()->GetDebounceTimerForTesting().IsRunning());
  ReadAnythingEntryPointController::ResetCheckCountForTesting();

  tabs::TabInterface* backgrounded_tab =
      browser()->GetTabStripModel()->GetActiveTab();
  chrome::NewTab(browser(), NewTabTypes::kNoUserAction);
  browser()->GetTabStripModel()->ActivateTabAt(1);

  EXPECT_FALSE(GetOmniboxController(backgrounded_tab)
                   ->GetDebounceTimerForTesting()
                   .IsRunning());
  EXPECT_EQ(ReadAnythingEntryPointController::CheckCountForTesting(), 0);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingOmniboxControllerBrowserTest,
                       TabBackgrounded_LogsNotOpenedAfterIPH) {
  base::HistogramTester histogram_tester;
  RegisterPageActionObserver();
  NavigateToDistillablePage();
  FireDebounceTimer();
  WaitForPageActionShowing(true);
  WaitForIphResponseTimerRunning();

  chrome::NewTab(browser(), NewTabTypes::kNoUserAction);
  browser()->GetTabStripModel()->ActivateTabAt(1);

  histogram_tester.ExpectUniqueSample(
      "Accessibility.ReadAnything.OpenedAfterOmniboxIPH", false, 1);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingOmniboxControllerBrowserTest,
                       TabDetached_UpdatesIgnoredCountIfPageWasDistillable) {
  chrome::NewTab(browser(), NewTabTypes::kNoUserAction);
  RegisterPageActionObserver();
  NavigateToDistillablePage();
  FireDebounceTimer();
  WaitForPageActionShowing(true);
  MockLongDwellTime();

  browser()->GetTabStripModel()->GetActiveTab()->Close();

  EXPECT_EQ(GetOmniboxIgnoredCount(), 1);
}

IN_PROC_BROWSER_TEST_F(
    ReadAnythingOmniboxControllerBrowserTest,
    TabDetached_ShowsIconOnDistillablePageAfterIgnoredManyTimes) {
  chrome::NewTab(browser(), NewTabTypes::kNoUserAction);
  RegisterPageActionObserver();
  NavigateToDistillablePage();
  FireDebounceTimer();
  WaitForChipShowing(true);
  browser()->GetProfile()->GetPrefs()->SetInteger(
      prefs::kAccessibilityReadAnythingOmniboxChipIgnoredCount, 5);

  // This is the 6th time the chip was ignored.
  MockLongDwellTime();
  browser()->GetTabStripModel()->GetActiveTab()->Close();
  WaitForChipShowing(false);

  // Open a new tab and navigate to a distillable page. Only the icon should
  // show.
  chrome::NewTab(browser(), NewTabTypes::kNoUserAction);
  RegisterPageActionObserver();
  NavigateToDistillablePage();
  FireDebounceTimer();
  WaitForPageActionShowing(true);
  EXPECT_FALSE(GetCurrentPageActionState().chip_showing);
}

IN_PROC_BROWSER_TEST_F(
    ReadAnythingOmniboxControllerBrowserTest,
    TabDetached_DoesNotUpdateIgnoredCountIfPageWasNotDistillable) {
  chrome::NewTab(browser(), NewTabTypes::kNoUserAction);
  MockLongDwellTime();

  browser()->GetTabStripModel()->GetActiveTab()->Close();

  EXPECT_EQ(GetOmniboxIgnoredCount(), 0);
}

IN_PROC_BROWSER_TEST_F(
    ReadAnythingOmniboxControllerBrowserTest,
    TabDetached_DoesNotUpdateIgnoredCountIfPageWasNotChecked) {
  chrome::NewTab(browser(), NewTabTypes::kNoUserAction);
  RegisterPageActionObserver();
  NavigateToDistillablePage();
  FireDebounceTimer();
  WaitForPageActionShowing(true);
  MockLongDwellTime();

  // Move to the next page without waiting for the load to finish. The ignored
  // count should increment since the previous page was distillable.
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), GURL("https://www.example.com"),
      ui::mojom::WindowOpenDisposition::kCurrentTab,
      ui_test_utils::BROWSER_TEST_NO_WAIT);
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return GetOmniboxIgnoredCount() == 1; }));

  // Close the tab before the new page is checked. The ignored count should not
  // increase because it wasn't checked.
  browser()->GetTabStripModel()->GetActiveTab()->Close();
  EXPECT_EQ(GetOmniboxIgnoredCount(), 1);
}

IN_PROC_BROWSER_TEST_F(
    ReadAnythingOmniboxControllerBrowserTest,
    TabDetached_DoesNotUpdateIgnoredCountIfPageWasNotDwelledOn) {
  chrome::NewTab(browser(), NewTabTypes::kNoUserAction);
  RegisterPageActionObserver();
  NavigateToDistillablePage();
  FireDebounceTimer();
  WaitForPageActionShowing(true);
  MockShortDwellTime();

  browser()->GetTabStripModel()->GetActiveTab()->Close();

  EXPECT_EQ(GetOmniboxIgnoredCount(), 0);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingOmniboxControllerBrowserTest,
                       TabDetached_DoesNotUpdateIgnoredCountIfOmniboxUsed) {
  chrome::NewTab(browser(), NewTabTypes::kNoUserAction);
  RegisterPageActionObserver();
  NavigateToDistillablePage();
  FireDebounceTimer();
  WaitForPageActionShowing(true);
  MockLongDwellTime();
  OpenRMWithOmnibox();
  WaitForPageActionShowing(false);

  browser()->GetTabStripModel()->GetActiveTab()->Close();

  EXPECT_EQ(GetOmniboxIgnoredCount(), 0);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingOmniboxControllerBrowserTest,
                       TabDetached_DoesNotCountBackgroundTimeAsDwellTime) {
  ShowEntryPointOnFirstTab(base::Milliseconds(1500));

  // Backgrounding Tab 0 should pause the dwell timer.
  browser()->GetTabStripModel()->ActivateTabAt(1);
  AdvanceClock(base::Seconds(2));

  browser()->GetTabStripModel()->CloseWebContentsAt(0,
                                                    TabCloseTypes::CLOSE_NONE);
  EXPECT_EQ(GetOmniboxIgnoredCount(), 0);
}

IN_PROC_BROWSER_TEST_F(
    ReadAnythingOmniboxControllerBrowserTest,
    TabDetached_CountsCumulativeForegroundDwellTimeAcrossTabSwitches) {
  ShowEntryPointOnFirstTab(base::Milliseconds(2500));

  // Switching away pauses the timer; switching back resumes it.
  browser()->GetTabStripModel()->ActivateTabAt(1);
  browser()->GetTabStripModel()->ActivateTabAt(0);
  AdvanceClock(base::Seconds(1));

  browser()->GetTabStripModel()->GetActiveTab()->Close();
  EXPECT_EQ(GetOmniboxIgnoredCount(), 1);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingOmniboxControllerBrowserTest,
                       TabDetached_DoesNotUpdateIgnoredCountIfActionPinned) {
  base::HistogramTester histogram_tester;
  chrome::NewTab(browser(), NewTabTypes::kNoUserAction);
  RegisterPageActionObserver();
  PinnedToolbarActionsModel::Get(browser()->GetProfile())
      ->UpdatePinnedState(kActionSidePanelShowReadAnything, true);

  NavigateToDistillablePage();
  FireDebounceTimer();
  WaitForShowArticleDecision(histogram_tester);
  ExpectPageActionStateImmediate(false);

  MockLongDwellTime();
  browser()->GetTabStripModel()->GetActiveTab()->Close();
  EXPECT_EQ(GetOmniboxIgnoredCount(), 0);
}

IN_PROC_BROWSER_TEST_F(
    ReadAnythingOmniboxControllerBrowserTest,
    TabDetached_DoesNotUpdateIgnoredCountIfActionSuppressed) {
  base::HistogramTester histogram_tester;
  chrome::NewTab(browser(), NewTabTypes::kNoUserAction);
  RegisterPageActionObserver();
  NavigateToDistillablePage();
  // Suppress page actions after navigation before the 1s debounce fires.
  page_actions::PageActionController::From(browser()->GetActiveTabInterface())
      ->SetShouldHidePageActions(true);
  FireDebounceTimer();
  WaitForShowArticleDecision(histogram_tester);
  ExpectPageActionStateImmediate(false);

  MockLongDwellTime();
  browser()->GetTabStripModel()->GetActiveTab()->Close();
  EXPECT_EQ(GetOmniboxIgnoredCount(), 0);
}

IN_PROC_BROWSER_TEST_F(
    ReadAnythingOmniboxControllerBrowserTest,
    PrimaryPageChanged_DoesNotUpdateIgnoredCountIfOmniboxUsed) {
  RegisterPageActionObserver();
  NavigateToDistillablePage();
  FireDebounceTimer();
  WaitForPageActionShowing(true);
  MockLongDwellTime();
  OpenRMWithOmnibox();
  VerifyUIState();
  WaitForPageActionShowing(false);

  // Closing RM re-shows the omnibox entry point.
  ReadAnythingEntryPointController::ToggleUI(
      browser(), ReadAnythingOpenTrigger::kOmniboxChip);
  ExpectPageActionStateImmediate(true);

  ASSERT_TRUE(NavigateToURL(browser(), GURL(url::kAboutBlankURL)));

  EXPECT_EQ(GetOmniboxIgnoredCount(), 0);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingOmniboxControllerBrowserTest,
                       TabDetached_LogsNotOpenedAfterIPH) {
  base::HistogramTester histogram_tester;
  chrome::NewTab(browser(), NewTabTypes::kNoUserAction);
  RegisterPageActionObserver();
  NavigateToDistillablePage();
  FireDebounceTimer();
  WaitForPageActionShowing(true);
  WaitForIphResponseTimerRunning();

  browser()->GetTabStripModel()->GetActiveTab()->Close();

  histogram_tester.ExpectUniqueSample(
      "Accessibility.ReadAnything.OpenedAfterOmniboxIPH", false, 1);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingOmniboxControllerBrowserTest,
                       LogsNotOpenedAfterIphTimeout) {
  base::HistogramTester histogram_tester;
  RegisterPageActionObserver();
  NavigateToDistillablePage();
  FireDebounceTimer();

  // The IPH should show once the page action shows.
  WaitForPageActionShowing(true);
  ASSERT_NO_FATAL_FAILURE(WaitForIphResponseTimerRunning());
  ReadAnythingOmniboxController* omnibox_controller = GetOmniboxController();
  EXPECT_EQ(
      omnibox_controller->GetIphResponseTimerForTesting().GetCurrentDelay(),
      ReadAnythingOmniboxController::kIphResponseTimeout);

  // It shouldn't be logged right away.
  histogram_tester.ExpectTotalCount(
      "Accessibility.ReadAnything.OpenedAfterOmniboxIPH", 0);
  // After a timeout, the IPH will disappear and this will be logged.
  omnibox_controller->GetIphResponseTimerForTesting().FireNow();
  histogram_tester.ExpectUniqueSample(
      "Accessibility.ReadAnything.OpenedAfterOmniboxIPH", false, 1);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingOmniboxControllerBrowserTest,
                       ActivateWithIphShowing_LogsOpenedAfterIph) {
  base::HistogramTester histogram_tester;
  RegisterPageActionObserver();
  NavigateToDistillablePage();
  FireDebounceTimer();
  WaitForPageActionShowing(true);
  WaitForIphResponseTimerRunning();

  OpenRMWithOmnibox();
  VerifyUIState();
  WaitForPageActionShowing(false);

  histogram_tester.ExpectUniqueSample(
      "Accessibility.ReadAnything.OpenedAfterOmniboxIPH", true, 1);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingOmniboxControllerBrowserTest,
                       ActivateWithNoIphShowing_DoesNotLogOpenedAfterIph) {
  base::HistogramTester histogram_tester;
  OpenRMWithOmnibox();
  VerifyUIState();
  histogram_tester.ExpectTotalCount(
      "Accessibility.ReadAnything.OpenedAfterOmniboxIPH", 0);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingOmniboxControllerBrowserTest,
                       Activate_LogsOmniboxEntrypointAfterOmniboxClicked) {
  base::HistogramTester histogram_tester;
  RegisterPageActionObserver();
  NavigateToDistillablePage();
  FireDebounceTimer();
  WaitForPageActionShowing(true);

  Activate(SidePanelOpenTrigger::kReadAnythingOmniboxChip);

  histogram_tester.ExpectUniqueSample(
      "Accessibility.ReadAnything.EntryPointAfterOmnibox",
      ReadAnythingOpenTrigger::kOmniboxChip, 1);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingOmniboxControllerBrowserTest,
                       Activate_LogsNotOmniboxEntrypointAfterOmniboxShown) {
  base::HistogramTester histogram_tester;
  RegisterPageActionObserver();
  NavigateToDistillablePage();
  FireDebounceTimer();
  WaitForPageActionShowing(true);

  Activate(SidePanelOpenTrigger::kReadAnythingContextMenu);

  histogram_tester.ExpectUniqueSample(
      "Accessibility.ReadAnything.EntryPointAfterOmnibox",
      ReadAnythingOpenTrigger::kReadAnythingContextMenu, 1);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingOmniboxControllerBrowserTest,
                       Activate_DoesNotLogTogglePresentationAfterOmniboxShown) {
  base::HistogramTester histogram_tester;
  RegisterPageActionObserver();
  NavigateToDistillablePage();
  FireDebounceTimer();
  WaitForPageActionShowing(true);

  Activate(SidePanelOpenTrigger::kReadAnythingTogglePresentationButton);

  histogram_tester.ExpectTotalCount(
      "Accessibility.ReadAnything.EntryPointAfterOmnibox", 0);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingOmniboxControllerBrowserTest,
                       Activate_HidesOmniboxImmediately) {
  RegisterPageActionObserver();
  NavigateToDistillablePage();
  FireDebounceTimer();
  WaitForPageActionShowing(true);

  Activate(SidePanelOpenTrigger::kReadAnythingTogglePresentationButton);

  ExpectPageActionStateImmediate(false);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingOmniboxControllerBrowserTest,
                       DeactivateByUser_ShowsOmnibox) {
  RegisterPageActionObserver();
  OpenRMWithOmnibox();
  VerifyUIState();
  ExpectPageActionStateImmediate(false);

  ReadAnythingEntryPointController::ToggleUI(
      browser(), ReadAnythingOpenTrigger::kOmniboxChip);

  ExpectPageActionStateImmediate(true);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingOmniboxControllerBrowserTest,
                       DeactivateByUser_DoesNotShowIph) {
  RegisterPageActionObserver();
  NavigateToDistillablePage();
  FireDebounceTimer();
  WaitForPageActionShowing(true);
  auto* const user_ed = BrowserUserEducationInterface::From(browser());
  ReadAnythingEntryPointController::ShowUI(
      browser(), ReadAnythingOpenTrigger::kReadAnythingContextMenu,
      ReadAnythingEntryPointController::Presentation::kPreferred);
  VerifyUIState();
  WaitForPageActionShowing(false);
  EXPECT_FALSE(user_ed->IsFeaturePromoActive(
      feature_engagement::kIPHReadingModePageActionLabelFeature));

  ReadAnythingEntryPointController::ToggleUI(
      browser(), ReadAnythingOpenTrigger::kReadAnythingContextMenu);

  ExpectPageActionStateImmediate(true);
  EXPECT_FALSE(user_ed->IsFeaturePromoQueued(
      feature_engagement::kIPHReadingModePageActionLabelFeature));
  EXPECT_FALSE(user_ed->IsFeaturePromoActive(
      feature_engagement::kIPHReadingModePageActionLabelFeature));
}

IN_PROC_BROWSER_TEST_F(ReadAnythingOmniboxControllerBrowserTest,
                       DeactivateSidePanelByUser_ShowsOmnibox) {
  RegisterPageActionObserver();
  // The suggestion check that runs after a page loads hides the entry point on
  // a page that isn't distillable. Let it finish on a distillable page first,
  // so that it can't race the side panel's close below.
  NavigateToDistillablePage();
  FireDebounceTimer();
  WaitForPageActionShowing(true);
  ReadAnythingEntryPointController::ShowUI(
      browser(), ReadAnythingOpenTrigger::kOmniboxChip,
      ReadAnythingEntryPointController::Presentation::kSidePanel);
  auto* side_panel_ui = SidePanelUI::From(browser());
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return side_panel_ui->IsSidePanelEntryShowing(
        SidePanelEntryKey(SidePanelEntryId::kReadAnything));
  }));
  ExpectPageActionStateImmediate(false);

  ReadAnythingEntryPointController::ToggleUI(
      browser(), ReadAnythingOpenTrigger::kOmniboxChip);

  // The entry point shows once the side panel's close animation ends.
  WaitForPageActionShowing(true);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingOmniboxControllerBrowserTest,
                       DeactivateSidePanelByUser_RestartsDwellTime) {
  RegisterPageActionObserver();
  NavigateToDistillablePage();
  FireDebounceTimer();
  WaitForPageActionShowing(true);
  MockLongDwellTime();

  // Open Reading Mode from another entry point, so the omnibox entry point
  // isn't marked as used.
  ReadAnythingEntryPointController::ShowUI(
      browser(), ReadAnythingOpenTrigger::kAppMenu,
      ReadAnythingEntryPointController::Presentation::kSidePanel);
  auto* side_panel_ui = SidePanelUI::From(browser());
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return side_panel_ui->IsSidePanelEntryShowing(
        SidePanelEntryKey(SidePanelEntryId::kReadAnything));
  }));
  ExpectPageActionStateImmediate(false);

  ReadAnythingEntryPointController::ToggleUI(browser(),
                                             ReadAnythingOpenTrigger::kAppMenu);
  WaitForPageActionShowing(true);

  // Time shown before Reading Mode was opened doesn't count after it closes.
  EXPECT_TRUE(NavigateToURL(browser(), GURL("https://www.youtube.com")));
  EXPECT_EQ(GetOmniboxIgnoredCount(), 0);
}

IN_PROC_BROWSER_TEST_F(
    ReadAnythingOmniboxControllerBrowserTest,
    DeactivateSidePanelByUser_TabSwitchDuringClose_DoesNotShowOmnibox) {
  // A side panel closed by the user ends the session when its close animation
  // ends. Pause the animation so that the tab changes while it closes.
  gfx::AnimationContainerTestApi side_panel_animations =
      UseManualSidePanelAnimations();
  auto* side_panel_ui = SidePanelUI::From(browser());
  RegisterPageActionObserver();
  NavigateToDistillablePage();
  FireDebounceTimer();
  WaitForPageActionShowing(true);

  // Switching tabs during the close animation doesn't show the entry point on
  // the now inactive tab.
  ReadAnythingEntryPointController::ShowUI(
      browser(), ReadAnythingOpenTrigger::kOmniboxChip,
      ReadAnythingEntryPointController::Presentation::kSidePanel);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return side_panel_ui->IsSidePanelEntryShowing(
        SidePanelEntryKey(SidePanelEntryId::kReadAnything));
  }));
  side_panel_animations.IncrementTime(base::Seconds(5));
  ExpectPageActionStateImmediate(false);
  ReadAnythingEntryPointController::ToggleUI(
      browser(), ReadAnythingOpenTrigger::kOmniboxChip);
  chrome::NewTab(browser(), NewTabTypes::kNoUserAction);
  browser()->GetTabStripModel()->ActivateTabAt(1);
  ASSERT_TRUE(side_panel_ui->IsSidePanelShowing());
  side_panel_animations.IncrementTime(base::Seconds(5));
  EXPECT_FALSE(side_panel_ui->IsSidePanelShowing());
  ExpectPageActionStateImmediate(false);

  // Closing finished while Tab 0 was inactive, leaving its side panel entry
  // active; returning to Tab 0 reopens Reading Mode and keeps the entry point
  // hidden.
  browser()->GetTabStripModel()->ActivateTabAt(0);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return side_panel_ui->IsSidePanelEntryShowing(
        SidePanelEntryKey(SidePanelEntryId::kReadAnything));
  }));
  ExpectPageActionStateImmediate(false);
}

IN_PROC_BROWSER_TEST_F(
    ReadAnythingOmniboxControllerBrowserTest,
    DeactivateSidePanelByUser_NavigateDuringClose_DoesNotShowOmnibox) {
  // A side panel closed by the user ends the session when its close animation
  // ends. Pause the animation so that the page changes while it closes.
  gfx::AnimationContainerTestApi side_panel_animations =
      UseManualSidePanelAnimations();
  auto* side_panel_ui = SidePanelUI::From(browser());
  RegisterPageActionObserver();
  NavigateToDistillablePage();
  FireDebounceTimer();
  WaitForPageActionShowing(true);

  // Navigating during the close animation doesn't show the entry point on the
  // new page.
  ReadAnythingEntryPointController::ShowUI(
      browser(), ReadAnythingOpenTrigger::kOmniboxChip,
      ReadAnythingEntryPointController::Presentation::kSidePanel);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return side_panel_ui->IsSidePanelEntryShowing(
        SidePanelEntryKey(SidePanelEntryId::kReadAnything));
  }));
  side_panel_animations.IncrementTime(base::Seconds(5));
  ReadAnythingEntryPointController::ToggleUI(
      browser(), ReadAnythingOpenTrigger::kOmniboxChip);
  ASSERT_TRUE(NavigateToURL(browser(), GURL(url::kAboutBlankURL)));
  ASSERT_TRUE(side_panel_ui->IsSidePanelShowing());
  side_panel_animations.IncrementTime(base::Seconds(5));
  EXPECT_FALSE(side_panel_ui->IsSidePanelShowing());
  ExpectPageActionStateImmediate(false);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingOmniboxControllerBrowserTest,
                       DeactivateOnTabChange_DoesNotShowOmnibox) {
  RegisterPageActionObserver();
  OpenRMWithOmnibox();
  VerifyUIState();
  ExpectPageActionStateImmediate(false);

  chrome::NewTab(browser(), NewTabTypes::kNoUserAction);
  browser()->GetTabStripModel()->ActivateTabAt(1);

  ExpectPageActionStateImmediate(false);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingOmniboxControllerBrowserTest,
                       DeactivateOnPageChange_DoesNotShowOmnibox) {
  RegisterPageActionObserver();
  OpenRMWithOmnibox();
  VerifyUIState();
  ExpectPageActionStateImmediate(false);

  ASSERT_TRUE(NavigateToURL(browser(), GURL(url::kAboutBlankURL)));

  ExpectPageActionStateImmediate(false);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingOmniboxControllerBrowserTest,
                       OnDiscardContents_ResetsState) {
  RegisterPageActionObserver();
  NavigateToDistillablePage();
  FireDebounceTimer();
  WaitForPageActionShowing(true);

  // Switch to a new tab to background the first tab, so it can be discarded.
  chrome::NewTab(browser(), NewTabTypes::kNoUserAction);
  browser()->GetTabStripModel()->ActivateTabAt(1);

  // Discard the first tab.
  std::unique_ptr<content::WebContents> new_contents =
      content::WebContents::Create(
          content::WebContents::CreateParams(browser()->GetProfile()));

  browser()->GetTabStripModel()->DiscardWebContents(
      browser()->GetTabStripModel()->GetWebContentsAt(0),
      std::move(new_contents));

  // Switch back to the discarded tab.
  browser()->GetTabStripModel()->ActivateTabAt(0);

  // The chip should be hidden now because was_page_checked_ was reset.
  // It will eventually show again once the new contents finishes loading and
  // the debounce timer fires.
  ExpectPageActionStateImmediate(false);

  // Verify that it eventually shows again on the new contents.
  // We need to navigate to a distillable page again because the discarded tab
  // starts at about:blank or similar.
  NavigateToDistillablePage();
  FireDebounceTimer();
  WaitForPageActionShowing(true);
}
