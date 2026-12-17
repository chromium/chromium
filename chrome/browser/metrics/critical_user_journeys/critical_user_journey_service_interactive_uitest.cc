// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/metrics/critical_user_journeys/critical_user_journey_service.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/weak_ptr.h"
#include "base/path_service.h"
#include "base/strings/strcat.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/test/test_timeouts.h"
#include "build/buildflag.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/browsing_data/browsing_data_important_sites_util.h"
#include "chrome/browser/history/history_service_factory.h"
#include "chrome/browser/metrics/critical_user_journeys/critical_user_journey.h"
#include "chrome/browser/metrics/critical_user_journeys/critical_user_journey_registry.h"
#include "chrome/browser/metrics/critical_user_journeys/critical_user_journey_service_factory.h"
#include "chrome/browser/metrics/critical_user_journeys/critical_user_journey_session.h"
#include "chrome/browser/metrics/critical_user_journeys/features.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/sync/send_tab_to_self_sync_service_factory.h"
#include "chrome/browser/ui/actions/chrome_action_id.h"
#include "chrome/browser/ui/browser_actions.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/chrome_pages.h"
#include "chrome/browser/ui/hats/hats_service_factory.h"
#include "chrome/browser/ui/hats/mock_hats_service.h"
#include "chrome/browser/ui/location_bar/location_bar.h"
#include "chrome/browser/ui/omnibox/omnibox_controller.h"
#include "chrome/browser/ui/omnibox/omnibox_popup_view.h"
#include "chrome/browser/ui/omnibox/omnibox_view.h"
#include "chrome/browser/ui/qrcode_generator/qrcode_generator_bubble_controller.h"
#include "chrome/browser/ui/send_tab_to_self/send_tab_to_self_sub_menu_model.h"
#include "chrome/browser/ui/tabs/features.h"
#include "chrome/browser/ui/tabs/pick_up_cuj_controller.h"
#include "chrome/browser/ui/tabs/split_tab_menu_model.h"
#include "chrome/browser/ui/tabs/split_tab_metrics.h"
#include "chrome/browser/ui/tabs/split_view_cuj_controller.h"
#include "chrome/browser/ui/tabs/tab_copy_links_helper.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/toolbar/app_menu_model.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/incognito_clear_browsing_data_dialog_coordinator.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_host.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_webui_base_content.h"
#include "chrome/browser/ui/views/qrcode_generator/qrcode_generator_bubble.h"
#include "chrome/browser/ui/views/send_tab_to_self/send_tab_to_self_bubble_controller.h"
#include "chrome/browser/ui/views/test/vertical_tabs_interactive_test_mixin.h"
#include "chrome/browser/ui/views/toolbar/toolbar_view.h"
#include "chrome/browser/ui/views/toolbar/webui_test_utils.h"
#include "chrome/browser/ui/webui/test_support/webui_interactive_test_mixin.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/chrome_paths.h"
#include "chrome/common/pref_names.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/interactive_test_utils.h"
#include "chrome/test/base/ui_test_utils.h"
#include "chrome/test/interaction/interactive_browser_test.h"
#include "components/history/core/test/history_service_test_util.h"
#include "components/keyed_service/content/browser_context_dependency_manager.h"
#include "components/keyed_service/core/service_access_type.h"
#include "components/prefs/pref_service.h"
#include "components/send_tab_to_self/fake_send_tab_to_self_model.h"
#include "components/send_tab_to_self/features.h"
#include "components/send_tab_to_self/metrics_util.h"
#include "components/send_tab_to_self/stub_send_tab_to_self_sync_service.h"
#include "components/sync_device_info/device_info.h"
#include "components/sync_device_info/remote_device_info.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/download_manager.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/download_test_observer.h"
#include "printing/buildflags/buildflags.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "ui/actions/actions.h"

#if BUILDFLAG(ENABLE_PRINT_PREVIEW)
#include "chrome/browser/browser_process.h"
#include "chrome/browser/printing/background_printing_manager.h"
#include "chrome/browser/printing/print_error_dialog.h"
#include "chrome/browser/printing/print_preview_dialog_controller.h"
#include "chrome/browser/ui/webui/print_preview/print_preview_ui.h"
#include "content/public/browser/web_ui.h"
#endif  // BUILDFLAG(ENABLE_PRINT_PREVIEW)
#include "ui/actions/actions.h"
#include "ui/base/accelerators/accelerator.h"
#include "ui/base/clipboard/clipboard.h"
#include "ui/base/clipboard/test/test_clipboard.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/interaction/interaction_sequence.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/events/event_constants.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/views/controls/menu/menu_item_view.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget.h"
#include "url/url_constants.h"

#if !BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/ui/download/download_display.h"
#include "chrome/browser/ui/views/download/bubble/download_toolbar_ui_controller.h"
#endif  // !BUILDFLAG(IS_CHROMEOS)

namespace metrics {

namespace {
BASE_FEATURE(kAppMenuJourney, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kBranchingJourney, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kAnyOfStartJourney, base::FEATURE_ENABLED_BY_DEFAULT);

DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kFirstTabElementId);
DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kClearBrowsingDataPage);

const std::string GetMetricJourneyPrefix(const base::Feature& feature) {
  return base::StrCat({"CriticalUserJourney.", feature.name});
}

std::u16string ReadClipboardText() {
  base::test::TestFuture<std::u16string> future;
  ui::Clipboard::GetForCurrentThread()->ReadText(
      ui::ClipboardBuffer::kCopyPaste, /*data_dst=*/std::nullopt,
      future.GetCallback());
  return future.Get();
}

constexpr char kFullPopupOmniboxInputJs[] =
    "document.querySelector('omnibox-full-app')"
    "?.shadowRoot?.querySelector('omnibox-popup-searchbox')"
    "?.shadowRoot?.querySelector('cr-searchbox-input')"
    "?.shadowRoot?.querySelector('#input')";

bool WaitForFullPopupOmniboxValue(content::WebContents* popup_contents,
                                  std::u16string_view expected_value) {
  const std::string script =
      base::StrCat({"(async () => {"
                    "  const deadline = performance.now() + $2;"
                    "  while (performance.now() < deadline) {"
                    "    const input = ",
                    kFullPopupOmniboxInputJs,
                    ";"
                    "    if (input && input.value === $1) {"
                    "      return true;"
                    "    }"
                    "    await new Promise(resolve => setTimeout(resolve, 10));"
                    "  }"
                    "  return false;"
                    "})()"});
  return content::EvalJs(
             popup_contents,
             content::JsReplace(
                 script, expected_value,
                 static_cast<int>(
                     TestTimeouts::action_timeout().InMilliseconds())))
      .ExtractBool();
}

bool DispatchFullPopupOmniboxCopy(content::WebContents* popup_contents) {
  const std::string script =
      base::StrCat({"const input = ", kFullPopupOmniboxInputJs,
                    ";"
                    "input.select();"
                    "input.dispatchEvent(new ClipboardEvent('copy', {"
                    "  bubbles: true,"
                    "  cancelable: true,"
                    "  composed: true,"
                    "}));"});
  return content::ExecJs(popup_contents, script);
}

}  // namespace

class TestCriticalUserJourneyService : public CriticalUserJourneyService {
 public:
  explicit TestCriticalUserJourneyService(Profile* profile)
      : CriticalUserJourneyService(profile) {}

 protected:
  void RegisterJourneys(CriticalUserJourneyRegistry* registry) override {
    // Simple Journey: Click App Menu button (triggers start), then click New
    // Tab button (triggers end).
    HatsParams params;
    params.trigger = "TestHatsTrigger";
    registry->AddJourney(
        CriticalUserJourney::Builder(&kAppMenuJourney)
            .AddStep(kToolbarAppMenuButtonElementId,
                     ui::InteractionSequence::StepType::kActivated, 1)
            .AddStep(kNewTabButtonElementId,
                     ui::InteractionSequence::StepType::kActivated, 2)
            .LaunchHatsSurveyOnCompletion(params)
            .Build());

    // Branching Journey: Click App Menu button (triggers start), then click
    // New Tab button (branch 1) or click the toolbar forward button.
    registry->AddJourney(
        CriticalUserJourney::Builder(&kBranchingJourney)
            .AddStep(kToolbarAppMenuButtonElementId,
                     ui::InteractionSequence::StepType::kActivated, 1)
            .AddAnyOf({
                Branch(kNewTabButtonElementId,
                       ui::InteractionSequence::StepType::kActivated, 2),
                Branch(kToolbarForwardButtonElementId,
                       ui::InteractionSequence::StepType::kActivated, 3),
            })
            .Build());

    // AnyOf Start Journey: Click New Tab button or Tab Search Button (triggers
    // start), then click the App Menu Button.
    registry->AddJourney(
        CriticalUserJourney::Builder(&kAnyOfStartJourney)
            .AddAnyOf({
                Branch(kNewTabButtonElementId,
                       ui::InteractionSequence::StepType::kActivated, 1),
                Branch(kTabSearchButtonElementId,
                       ui::InteractionSequence::StepType::kActivated, 2),
            })
            .AddStep(kToolbarAppMenuButtonElementId,
                     ui::InteractionSequence::StepType::kActivated, 3)
            .Build());
  }
};

class CriticalUserJourneyServiceInteractiveTest
    : public InteractiveBrowserTest {
 public:
  CriticalUserJourneyServiceInteractiveTest() {
    feature_list_.InitAndEnableFeature(kCriticalUserJourneyService);
  }

  void SetUpInProcessBrowserTestFixture() override {
    create_services_subscription_ =
        BrowserContextDependencyManager::GetInstance()
            ->RegisterCreateServicesCallbackForTesting(
                base::BindRepeating(&CriticalUserJourneyServiceInteractiveTest::
                                        OnWillCreateBrowserContextServices,
                                    base::Unretained(this)));
  }

  void OnWillCreateBrowserContextServices(content::BrowserContext* context) {
    HatsServiceFactory::GetInstance()->SetTestingFactory(
        context, base::BindRepeating(&BuildMockHatsService));
    CriticalUserJourneyServiceFactory::GetInstance()->SetTestingFactory(
        context, base::BindRepeating([](content::BrowserContext* context)
                                         -> std::unique_ptr<KeyedService> {
          auto service = std::make_unique<TestCriticalUserJourneyService>(
              Profile::FromBrowserContext(context));
          service->Initialize();
          return service;
        }));
  }

 protected:
  base::test::ScopedFeatureList feature_list_;
  base::CallbackListSubscription create_services_subscription_;
};

IN_PROC_BROWSER_TEST_F(CriticalUserJourneyServiceInteractiveTest,
                       ClickAppMenuThenNewTabCompletesJourney) {
  base::HistogramTester histograms;

  const std::string step_reached =
      base::StrCat({GetMetricJourneyPrefix(kAppMenuJourney), ".StepReached"});
  const std::string result =
      base::StrCat({GetMetricJourneyPrefix(kAppMenuJourney), ".Result"});

  auto* mock_hats_service = static_cast<MockHatsService*>(
      HatsServiceFactory::GetForProfile(browser()->GetProfile(), true));
  EXPECT_CALL(*mock_hats_service,
              LaunchSurvey("TestHatsTrigger", testing::_, testing::_,
                           testing::_, testing::_, testing::_, testing::_))
      .WillOnce([](const std::string& trigger,
                   base::OnceClosure success_callback,
                   base::OnceClosure failure_callback,
                   const SurveyBitsData& product_specific_bits_data,
                   const SurveyStringData& product_specific_string_data,
                   const std::optional<std::string>& supplied_trigger_id,
                   const HatsService::SurveyOptions& survey_options) {
        std::move(success_callback).Run();
        return HatsService::LaunchError::kNone;
      });

  RunTestSequence(
      // Step 1: Click App Menu.
      PressButton(kToolbarAppMenuButtonElementId),

      // Step 2: Click New Tab button.
      PressButton(kNewTabButtonElementId));

  // Verification: The journey should complete asynchronously.
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return histograms.GetBucketCount(
               result, CriticalUserJourneySession::JourneyResult::kCompleted) >
           0;
  }));

  histograms.ExpectBucketCount(step_reached, 1, 1);
  histograms.ExpectBucketCount(step_reached, 2, 1);
  histograms.ExpectUniqueSample(
      result, CriticalUserJourneySession::JourneyResult::kCompleted, 1);

  // Verify timing metrics are recorded.
  histograms.ExpectTotalCount(
      base::StrCat(
          {GetMetricJourneyPrefix(kAppMenuJourney), ".Step1ToStep2Duration"}),
      1);
  histograms.ExpectTotalCount(
      base::StrCat(
          {GetMetricJourneyPrefix(kAppMenuJourney), ".OverallDuration"}),
      1);

  // Verify HaTS survey metrics are recorded.
  const std::string hats_event_histogram = base::StrCat(
      {GetMetricJourneyPrefix(kAppMenuJourney), ".HaTSSurveyEvent"});
  histograms.ExpectBucketCount(
      hats_event_histogram,
      static_cast<int>(
          CriticalUserJourneyService::CriticalUserJourneyHaTSEvent::kTriggered),
      1);
  histograms.ExpectBucketCount(
      hats_event_histogram,
      static_cast<int>(
          CriticalUserJourneyService::CriticalUserJourneyHaTSEvent::kShown),
      1);
  histograms.ExpectBucketCount(
      hats_event_histogram,
      static_cast<int>(
          CriticalUserJourneyService::CriticalUserJourneyHaTSEvent::kFailed),
      0);
}

IN_PROC_BROWSER_TEST_F(CriticalUserJourneyServiceInteractiveTest,
                       DuplicateJourneyPreemptsOldOne) {
  base::HistogramTester histograms;

  const std::string step_reached =
      base::StrCat({GetMetricJourneyPrefix(kAppMenuJourney), ".StepReached"});
  const std::string result =
      base::StrCat({GetMetricJourneyPrefix(kAppMenuJourney), ".Result"});

  RunTestSequence(
      // 1. Click App Menu (triggers first session).
      PressButton(kToolbarAppMenuButtonElementId),

      // 2. Click App Menu again (should preempt first session).
      PressButton(kToolbarAppMenuButtonElementId),

      // 3. Click New Tab button (completes the second session).
      PressButton(kNewTabButtonElementId));

  // Verification: The journey should complete asynchronously.
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return histograms.GetBucketCount(
               result, CriticalUserJourneySession::JourneyResult::kCompleted) >
           0;
  }));

  // Both sessions reached step 1.
  histograms.ExpectBucketCount(step_reached, 1, 2);
  // Only the second session reached step 2.
  histograms.ExpectBucketCount(step_reached, 2, 1);

  // Only one session (the second one) completed.
  histograms.ExpectUniqueSample(
      result, CriticalUserJourneySession::JourneyResult::kCompleted, 1);
}

IN_PROC_BROWSER_TEST_F(CriticalUserJourneyServiceInteractiveTest,
                       BranchingJourneyCompletion) {
  base::HistogramTester histograms;

  const std::string step_reached =
      base::StrCat({GetMetricJourneyPrefix(kBranchingJourney), ".StepReached"});
  const std::string result =
      base::StrCat({GetMetricJourneyPrefix(kBranchingJourney), ".Result"});

  RunTestSequence(
      // Step 1: Click App Menu (triggers start).
      PressButton(kToolbarAppMenuButtonElementId),

      // Step 2: Click the New Tab button (the first branch).
      PressButton(kNewTabButtonElementId));

  // Verification
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return histograms.GetBucketCount(
               result, CriticalUserJourneySession::JourneyResult::kCompleted) >
           0;
  }));

  histograms.ExpectBucketCount(step_reached, 1, 1);
  histograms.ExpectBucketCount(step_reached, 2, 1);
  histograms.ExpectUniqueSample(
      result, CriticalUserJourneySession::JourneyResult::kCompleted, 1);
}

IN_PROC_BROWSER_TEST_F(CriticalUserJourneyServiceInteractiveTest,
                       AnyOfStartJourneyFirstBranch) {
  base::HistogramTester histograms;

  const std::string step_reached = base::StrCat(
      {GetMetricJourneyPrefix(kAnyOfStartJourney), ".StepReached"});
  const std::string result =
      base::StrCat({GetMetricJourneyPrefix(kAnyOfStartJourney), ".Result"});

  RunTestSequence(
      // Step 1: Click New Tab Button (triggers start).
      PressButton(kNewTabButtonElementId),

      // Step 2: Click the App Menu Button.
      PressButton(kToolbarAppMenuButtonElementId));

  EXPECT_TRUE(base::test::RunUntil([&]() {
    return histograms.GetBucketCount(
               result, CriticalUserJourneySession::JourneyResult::kCompleted) >
           0;
  }));

  histograms.ExpectBucketCount(step_reached, 1, 1);
  histograms.ExpectBucketCount(step_reached, 3, 1);
  histograms.ExpectUniqueSample(
      result, CriticalUserJourneySession::JourneyResult::kCompleted, 1);
}

IN_PROC_BROWSER_TEST_F(CriticalUserJourneyServiceInteractiveTest,
                       AnyOfStartJourneySecondBranch) {
  base::HistogramTester histograms;

  const std::string step_reached = base::StrCat(
      {GetMetricJourneyPrefix(kAnyOfStartJourney), ".StepReached"});
  const std::string result =
      base::StrCat({GetMetricJourneyPrefix(kAnyOfStartJourney), ".Result"});

  RunTestSequence(
      // Step 1: Click the Tab Search Button (triggers start).
      PressButton(kTabSearchButtonElementId),

      // Step 2: Click the App Menu Button.
      PressButton(kToolbarAppMenuButtonElementId));

  EXPECT_TRUE(base::test::RunUntil([&]() {
    return histograms.GetBucketCount(
               result, CriticalUserJourneySession::JourneyResult::kCompleted) >
           0;
  }));

  histograms.ExpectBucketCount(step_reached, 2, 1);
  histograms.ExpectBucketCount(step_reached, 3, 1);
  histograms.ExpectUniqueSample(
      result, CriticalUserJourneySession::JourneyResult::kCompleted, 1);
}

class RealCriticalUserJourneyServiceInteractiveTest
    : public WebUiInteractiveTestMixin<InteractiveBrowserTest> {
 private:
  base::test::ScopedFeatureList feature_list_;

 public:
  RealCriticalUserJourneyServiceInteractiveTest() {
    feature_list_.InitWithFeatures(
        {kCriticalUserJourneyService, kViewDownloadedFileJourney,
         kViewDownloadedFileFromAppMenuJourney, kClearBrowsingHistoryJourney,
         kCustomizeChromeJourney, kPrintPreviewJourney, kShareUrlJourney,
         kSplitViewJourney},
        {});
  }
  ~RealCriticalUserJourneyServiceInteractiveTest() override = default;

  void SetUp() override { InteractiveBrowserTest::SetUp(); }

  void SetUpOnMainThread() override {
    InteractiveBrowserTest::SetUpOnMainThread();
    browser()->GetProfile()->GetPrefs()->SetBoolean(prefs::kPromptForDownload,
                                                    false);
    embedded_test_server()->ServeFilesFromDirectory(
        base::PathService::CheckedGet(chrome::DIR_TEST_DATA));
    ASSERT_TRUE(embedded_test_server()->Start());
  }

  // The Download Bubble UI is not used on ChromeOS.
#if !BUILDFLAG(IS_CHROMEOS)
  // A helper function to trigger a real download and wait for it to complete.
  auto DownloadTestFile() {
    return Steps(Do([this]() {
      GURL url = embedded_test_server()->GetURL("/downloads/a_zip_file.zip");
      content::DownloadManager* manager =
          browser()->GetProfile()->GetDownloadManager();
      std::unique_ptr<content::DownloadTestObserver> observer(
          new content::DownloadTestObserverTerminal(
              manager, 1,
              content::DownloadTestObserver::ON_DANGEROUS_DOWNLOAD_FAIL));
      ui_test_utils::NavigateToURLWithDisposition(
          browser(), url, ui::mojom::WindowOpenDisposition::kCurrentTab,
          ui_test_utils::BROWSER_TEST_NO_WAIT);
      observer->WaitForFinished();
    }));
  }
#endif  // !BUILDFLAG(IS_CHROMEOS)
};

#if !BUILDFLAG(IS_CHROMEOS)

IN_PROC_BROWSER_TEST_F(RealCriticalUserJourneyServiceInteractiveTest,
                       DownloadJourneyCompletion) {
  base::HistogramTester histograms;

  const std::string step_reached = base::StrCat(
      {GetMetricJourneyPrefix(kViewDownloadedFileJourney), ".StepReached"});
  const std::string result = base::StrCat(
      {GetMetricJourneyPrefix(kViewDownloadedFileJourney), ".Result"});

  RunTestSequence(
      // Trigger a real download and wait for it to complete.
      DownloadTestFile(),

      // The download is now complete. Forcibly open the download bubble to
      // satisfy Step 2 of the journey (the bubble must be shown).
      Do([this]() {
        if (auto* display = DownloadToolbarUIController::From(browser())) {
          display->ShowDetails();
        }
      }),

      // The Download Bubble UI is drawn in a separate widget and thus has a
      // different ElementContext. Use InAnyContext to find the row.
      InAnyContext(Steps(WaitForShow(kDownloadBubbleRowElementId),
                         PressButton(kDownloadBubbleOpenButtonId))),

      // Hide the bubble before teardown to allow the test to cleanup properly.
      Do([this]() {
        if (auto* display = DownloadToolbarUIController::From(browser())) {
          display->HideDetails();
        }
      }));

  // Verification
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return histograms.GetBucketCount(
               result, CriticalUserJourneySession::JourneyResult::kCompleted) >
           0;
  }));

  histograms.ExpectBucketCount(step_reached, 1, 1);  // Download Ended
  histograms.ExpectBucketCount(step_reached, 2, 1);  // Bubble Shown
  histograms.ExpectBucketCount(step_reached, 4, 1);  // Activated
  histograms.ExpectUniqueSample(
      result, CriticalUserJourneySession::JourneyResult::kCompleted, 1);
}

#endif  // !BUILDFLAG(IS_CHROMEOS)

IN_PROC_BROWSER_TEST_F(RealCriticalUserJourneyServiceInteractiveTest,
                       ViewDownloadedFileFromAppMenuCompletion) {
  base::HistogramTester histograms;

  const std::string step_reached = base::StrCat(
      {GetMetricJourneyPrefix(kViewDownloadedFileFromAppMenuJourney),
       ".StepReached"});
  const std::string result = base::StrCat(
      {GetMetricJourneyPrefix(kViewDownloadedFileFromAppMenuJourney),
       ".Result"});

  RunTestSequence(
      PressButton(kToolbarAppMenuButtonElementId),
      SelectMenuItem(AppMenuModel::kDownloadsMenuItem),
      // Close menu first to verify hiding the trigger item does not abort.
      WaitForHide(AppMenuModel::kDownloadsMenuItem), Do([this]() {
        auto* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
        auto* element =
            ui::ElementTracker::GetElementTracker()->GetUniqueElement(
                kBrowserViewElementId, browser_view->GetElementContext());
        ASSERT_TRUE(element);
        ui::ElementTracker::GetFrameworkDelegate()->NotifyCustomEvent(
            element, kDownloadedFileOpenedCustomEventId);
      }));

  EXPECT_TRUE(base::test::RunUntil([&]() {
    return histograms.GetBucketCount(
               result, CriticalUserJourneySession::JourneyResult::kCompleted) >
           0;
  }));

  EXPECT_THAT(histograms.GetAllSamples(step_reached),
              testing::ElementsAre(
                  base::Bucket(static_cast<int>(
                                   ViewDownloadedFileFromAppMenuJourneySteps::
                                       kDownloadsMenuItemClicked),
                               1),
                  base::Bucket(static_cast<int>(
                                   ViewDownloadedFileFromAppMenuJourneySteps::
                                       kDownloadedFileClicked),
                               1)));
  histograms.ExpectUniqueSample(
      result, CriticalUserJourneySession::JourneyResult::kCompleted, 1);
}

IN_PROC_BROWSER_TEST_F(RealCriticalUserJourneyServiceInteractiveTest,
                       ClearBrowsingHistoryViaAppMenu) {
  base::HistogramTester histograms;

  const std::string step_reached = base::StrCat(
      {GetMetricJourneyPrefix(kClearBrowsingHistoryJourney), ".StepReached"});
  const std::string result = base::StrCat(
      {GetMetricJourneyPrefix(kClearBrowsingHistoryJourney), ".Result"});

  const WebContentsInteractionTestUtil::DeepQuery kDeleteBrowsingHistoryButton =
      {"settings-ui",
       "settings-main",
       "settings-privacy-page-index",
       "settings-privacy-page",
       "settings-clear-browsing-data-dialog",
       "#deleteButton"};

  RunTestSequence(
      InstrumentTab(kFirstTabElementId),
      PressButton(kToolbarAppMenuButtonElementId),
      SelectMenuItem(AppMenuModel::kClearBrowsingDataMenuItem),
      WaitForHide(AppMenuModel::kClearBrowsingDataMenuItem),
      WaitForWebContentsNavigation(
          kFirstTabElementId,
          chrome::GetSettingsUrl(chrome::kClearBrowserDataSubPage)),
      InstrumentTab(kClearBrowsingDataPage),
      ClickElement(kClearBrowsingDataPage, kDeleteBrowsingHistoryButton),
      WaitForEvent(kBrowserViewElementId,
                   browsing_data_important_sites_util::
                       kClearBrowsingDataHistoryEventId));

  // Verification
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return histograms.GetBucketCount(
               result, CriticalUserJourneySession::JourneyResult::kCompleted) >
           0;
  }));

  histograms.ExpectBucketCount(step_reached, 2, 0);
  histograms.ExpectBucketCount(step_reached, 3,
                               1);  // Clear browsing dialog shown
  histograms.ExpectBucketCount(step_reached, 4,
                               1);  // Clear browsing data history event
  histograms.ExpectUniqueSample(
      result, CriticalUserJourneySession::JourneyResult::kCompleted, 1);
}

IN_PROC_BROWSER_TEST_F(RealCriticalUserJourneyServiceInteractiveTest,
                       ClearBrowsingHistoryViaKeyboardShortcut) {
  base::HistogramTester histograms;

  const std::string step_reached = base::StrCat(
      {GetMetricJourneyPrefix(kClearBrowsingHistoryJourney), ".StepReached"});
  const std::string result = base::StrCat(
      {GetMetricJourneyPrefix(kClearBrowsingHistoryJourney), ".Result"});

  const WebContentsInteractionTestUtil::DeepQuery kDeleteBrowsingHistoryButton =
      {"settings-ui",
       "settings-main",
       "settings-privacy-page-index",
       "settings-privacy-page",
       "settings-clear-browsing-data-dialog",
       "#deleteButton"};

  ui::Accelerator clear_browsing_data_accelerator;
  BrowserView* const browser_view =
      BrowserView::GetBrowserViewForBrowser(browser());
  ASSERT_TRUE(browser_view->GetAccelerator(IDC_CLEAR_BROWSING_DATA,
                                           &clear_browsing_data_accelerator));

  RunTestSequence(
      InstrumentTab(kFirstTabElementId),
      SendAccelerator(kBrowserViewElementId, clear_browsing_data_accelerator),
      WaitForWebContentsNavigation(
          kFirstTabElementId,
          chrome::GetSettingsUrl(chrome::kClearBrowserDataSubPage)),
      InstrumentTab(kClearBrowsingDataPage),
      ClickElement(kClearBrowsingDataPage, kDeleteBrowsingHistoryButton),
      WaitForEvent(kBrowserViewElementId,
                   browsing_data_important_sites_util::
                       kClearBrowsingDataHistoryEventId));

  // Verification
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return histograms.GetBucketCount(
               result, CriticalUserJourneySession::JourneyResult::kCompleted) >
           0;
  }));

  histograms.ExpectBucketCount(step_reached, 1, 0);
  histograms.ExpectBucketCount(step_reached, 3,
                               1);  // Clear browsing dialog shown
  histograms.ExpectBucketCount(step_reached, 4,
                               1);  // Clear browsing data history event
  histograms.ExpectUniqueSample(
      result, CriticalUserJourneySession::JourneyResult::kCompleted, 1);
}

IN_PROC_BROWSER_TEST_F(RealCriticalUserJourneyServiceInteractiveTest,
                       SplitViewJourneyCompletionAndNtpExit) {
  auto fast_delay =
      SplitViewCujController::SetSustainedComparisonDelayForTesting(
          base::Milliseconds(50));
  base::HistogramTester histograms;

  const std::string step_reached =
      base::StrCat({GetMetricJourneyPrefix(kSplitViewJourney), ".StepReached"});
  const std::string result =
      base::StrCat({GetMetricJourneyPrefix(kSplitViewJourney), ".Result"});

  browser()->GetProfile()->GetPrefs()->SetBoolean(prefs::kPinSplitTabButton,
                                                  true);

  // Toolbar Split View opens an NTP 2nd pane; exiting without populating it
  // routes to the exit branch (`JourneyResult::kAbandoned`).
  RunTestSequence(
      WaitForShow(kToolbarSplitTabsToolbarButtonElementId),
      PressButton(kToolbarSplitTabsToolbarButtonElementId),
      PollUntil(
          [this]() {
            tabs::TabInterface* const tab =
                browser()->GetTabStripModel()->GetActiveTab();
            return tab && tab->IsSplit();
          },
          "Wait for the active tab to be split."),
      // The WebUI split tabs button opens its menu only once it has received
      // the split state; pressing it earlier requests another split instead.
      Check(
          [this]() {
            return !GetWebUIToolbarWebView(browser()) ||
                   FlushWebUIToolbarPipes(browser());
          },
          "Flush the WebUI toolbar state."),
      PressButton(kToolbarSplitTabsToolbarButtonElementId),
      WaitForShow(SplitTabMenuModel::kExitSplitMenuItem),
      SelectMenuItem(SplitTabMenuModel::kExitSplitMenuItem),
      WaitForHide(SplitTabMenuModel::kExitSplitMenuItem));

  EXPECT_TRUE(base::test::RunUntil([&]() {
    return histograms.GetBucketCount(
               result, CriticalUserJourneySession::JourneyResult::kAbandoned) ==
           1;
  }));
  histograms.ExpectBucketCount(
      step_reached, static_cast<int>(SplitViewJourneySteps::kEnteredViaToolbar),
      1);
  histograms.ExpectBucketCount(
      step_reached, static_cast<int>(SplitViewJourneySteps::kExitedOnNtp), 1);

  // Splitting two non-NTP tabs sustains past the dwell floor to complete
  // (`JourneyResult::kCompleted`).
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(),
                                           GURL(chrome::kChromeUIVersionURL)));
  browser()->tab_strip_model()->AddToNewSplit(
      {0}, {}, split_tabs::SplitTabCreatedSource::kTabContextMenu);

  EXPECT_TRUE(base::test::RunUntil([&]() {
    return histograms.GetBucketCount(
               result, CriticalUserJourneySession::JourneyResult::kCompleted) ==
           1;
  }));
  histograms.ExpectBucketCount(
      step_reached,
      static_cast<int>(SplitViewJourneySteps::kEnteredViaTabContextMenu), 1);
  histograms.ExpectBucketCount(
      step_reached,
      static_cast<int>(SplitViewJourneySteps::kSustainedComparison), 1);
}

class ChroMenuSearchJourneyInteractiveTest : public InteractiveBrowserTest {
 public:
  ChroMenuSearchJourneyInteractiveTest() {
    feature_list_.InitWithFeatures(
        {features::kAppMenuGlowUp, features::kChroMenuSearch,
         kCriticalUserJourneyService, kChroMenuSearchJourney},
        {});
  }
  ~ChroMenuSearchJourneyInteractiveTest() override = default;

 protected:
  static std::string HistogramName(std::string_view suffix) {
    return base::StrCat(
        {GetMetricJourneyPrefix(kChroMenuSearchJourney), ".", suffix});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(ChroMenuSearchJourneyInteractiveTest,
                       SearchResultClickCompletesJourney) {
  static constexpr char kDownloadsResult[] = "downloads_result";
  base::HistogramTester histograms;

  RunTestSequence(
      MoveMouseTo(kToolbarBackButtonElementId),
      PressButton(kToolbarAppMenuButtonElementId),
      WaitForShow(kAppMenuSearchFieldElementId),
      WaitForShow(AppMenuModel::kMoreToolsMenuItem),
      SendKeyPress(kBrowserViewElementId, ui::VKEY_DOWN, ui::EF_NONE),
      SendKeyPress(kBrowserViewElementId, ui::VKEY_D, ui::EF_NONE),
      SendKeyPress(kBrowserViewElementId, ui::VKEY_O, ui::EF_NONE),
      SendKeyPress(kBrowserViewElementId, ui::VKEY_W, ui::EF_NONE),
      SendKeyPress(kBrowserViewElementId, ui::VKEY_N, ui::EF_NONE),
      WaitForHide(AppMenuModel::kMoreToolsMenuItem),
      NameViewRelative(
          kAppMenuSearchFieldElementId, kDownloadsResult,
          [](views::View* search_field) -> views::View* {
            for (views::View* view = search_field; view;
                 view = view->parent()) {
              if (auto* const item =
                      views::AsViewClass<views::MenuItemView>(view)) {
                return item->GetRootMenuItem()->GetMenuItemByID(
                    kActionShowDownloadsPage);
              }
            }
            return nullptr;
          }),
      SelectMenuItem(kDownloadsResult),
      WaitForHide(kAppMenuSearchFieldElementId));

  EXPECT_TRUE(base::test::RunUntil([&]() {
    return histograms.GetBucketCount(
               HistogramName("Result"),
               CriticalUserJourneySession::JourneyResult::kCompleted) > 0;
  }));

  for (const auto step : {ChroMenuSearchJourneySteps::kAppMenuOpened,
                          ChroMenuSearchJourneySteps::kSearchQueryEntered,
                          ChroMenuSearchJourneySteps::kSearchResultClicked}) {
    histograms.ExpectBucketCount(HistogramName("StepReached"),
                                 static_cast<int>(step), 1);
  }
  histograms.ExpectUniqueSample(
      HistogramName("Result"),
      CriticalUserJourneySession::JourneyResult::kCompleted, 1);
  histograms.ExpectTotalCount(HistogramName("Step1ToStep2Duration"), 1);
  histograms.ExpectTotalCount(HistogramName("Step2ToStep3Duration"), 1);
  histograms.ExpectTotalCount(HistogramName("OverallDuration"), 1);
}

IN_PROC_BROWSER_TEST_F(RealCriticalUserJourneyServiceInteractiveTest,
                       ShareUrlViaCopyLinkControls) {
  const GURL url = embedded_test_server()->GetURL("/title1.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  base::HistogramTester histograms;
  const std::string step_reached =
      base::StrCat({GetMetricJourneyPrefix(kShareUrlJourney), ".StepReached"});
  const std::string result =
      base::StrCat({GetMetricJourneyPrefix(kShareUrlJourney), ".Result"});

  // Dedicated Copy Link command (`IDC_COPY_URL` -> `chrome::CopyURL`).
  ASSERT_TRUE(chrome::ExecuteCommand(browser(), IDC_COPY_URL));

  // Tab context menu Copy Links helper (`tabs::CopyLinks`).
  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  std::vector<content::WebContents*> tabs_to_copy = {web_contents};
  EXPECT_EQ(tabs::CopyLinks(browser(), tabs_to_copy), 1u);

  histograms.ExpectBucketCount(
      step_reached, static_cast<int>(ShareUrlJourneySteps::kUrlCopied), 2);
  histograms.ExpectUniqueSample(
      result, CriticalUserJourneySession::JourneyResult::kCompleted, 2);
}

IN_PROC_BROWSER_TEST_F(RealCriticalUserJourneyServiceInteractiveTest,
                       ShareUrlViaOmniboxCopyExcludesSearchQueries) {
  ui::TestClipboard::CreateForCurrentThread();
  base::ScopedClosureRunner destroy_clipboard(
      base::BindOnce(&ui::Clipboard::DestroyClipboardForCurrentThread));

  const GURL url = embedded_test_server()->GetURL("/title1.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));
  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser()));
  WaitForInitialWebUIToolbar(browser());

  base::HistogramTester histograms;
  const std::string step_reached =
      base::StrCat({GetMetricJourneyPrefix(kShareUrlJourney), ".StepReached"});
  const std::string result =
      base::StrCat({GetMetricJourneyPrefix(kShareUrlJourney), ".Result"});

  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  LocationBar* location_bar = browser_view->GetLocationBar();
  ASSERT_TRUE(location_bar);
  OmniboxView* omnibox_view = location_bar->GetOmniboxView();
  ASSERT_TRUE(omnibox_view);

  content::WebContents* full_popup_contents = nullptr;
  if (omnibox_view->IsFullWebUIOmnibox()) {
    location_bar->FocusLocation(/*is_user_initiated=*/true,
                                /*clear_focus_if_failed=*/false);
    ASSERT_TRUE(base::test::RunUntil([&]() {
      OmniboxPopupView* popup_view = location_bar->GetOmniboxPopupView();
      OmniboxPopupHost* host = popup_view ? popup_view->popup_host() : nullptr;
      OmniboxPopupWebUIBaseContent* webui_content =
          host ? host->GetWebUIContent() : nullptr;
      full_popup_contents =
          webui_content ? webui_content->GetWrappedWebContents() : nullptr;
      return full_popup_contents != nullptr &&
             popup_view->IsPopupHandlerReady() &&
             location_bar->GetOmniboxController()->IsPopupOpen();
    }));
    ASSERT_TRUE(content::WaitForLoadStop(full_popup_contents));
  }

  // Copying the full current-tab URL completes the journey.
  if (full_popup_contents) {
    ASSERT_TRUE(WaitForFullPopupOmniboxValue(full_popup_contents,
                                             omnibox_view->GetText()));
    ASSERT_TRUE(DispatchFullPopupOmniboxCopy(full_popup_contents));
  } else {
    ASSERT_TRUE(FocusOmniboxAndSelectAll(browser()));
    browser_view->Copy();
  }
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return histograms.GetBucketCount(
               step_reached,
               static_cast<int>(ShareUrlJourneySteps::kOmniboxUrlCopied)) == 1;
  }));
  histograms.ExpectBucketCount(
      step_reached, static_cast<int>(ShareUrlJourneySteps::kOmniboxUrlCopied),
      1);
  histograms.ExpectUniqueSample(
      result, CriticalUserJourneySession::JourneyResult::kCompleted, 1);

  // Copying a typed search query does not complete the journey.
  if (full_popup_contents) {
    ASSERT_TRUE(content::ExecJs(
        full_popup_contents,
        base::StrCat({"const input = ", kFullPopupOmniboxInputJs,
                      ";"
                      "const data = new DataTransfer();"
                      "data.setData('text/plain', 'how to bake bread');"
                      "input.select();"
                      "input.dispatchEvent(new ClipboardEvent('paste', {"
                      "  clipboardData: data,"
                      "  bubbles: true,"
                      "  cancelable: true,"
                      "  composed: true,"
                      "}));"})));
    ASSERT_TRUE(WaitForFullPopupOmniboxValue(full_popup_contents,
                                             u"how to bake bread"));
    ASSERT_TRUE(DispatchFullPopupOmniboxCopy(full_popup_contents));
  } else {
    ASSERT_TRUE(FocusOmniboxAndSelectText(browser(), u"how to bake bread"));
    browser_view->Copy();
  }
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return ReadClipboardText() == u"how to bake bread"; }));
  if (full_popup_contents) {
    // Pasting into the full WebUI omnibox starts autocomplete, including an
    // asynchronous `HistoryURLProvider` query on the history backend. Flush
    // pending history requests before teardown (crbug.com/586636894).
    history::BlockUntilHistoryProcessesPendingRequests(
        HistoryServiceFactory::GetForProfile(
            browser()->GetProfile(), ServiceAccessType::EXPLICIT_ACCESS));
  } else if (features::IsWebUILocationBarEnabled()) {
    ASSERT_TRUE(FlushWebUIToolbarPipes(browser()));
  }

  histograms.ExpectBucketCount(
      step_reached, static_cast<int>(ShareUrlJourneySteps::kOmniboxUrlCopied),
      1);
  histograms.ExpectUniqueSample(
      result, CriticalUserJourneySession::JourneyResult::kCompleted, 1);
}

class ShareUrlSendTabToSelfInteractiveTest
    : public RealCriticalUserJourneyServiceInteractiveTest {
 public:
  ShareUrlSendTabToSelfInteractiveTest() {
    stts_feature_list_.InitAndEnableFeature(
        send_tab_to_self::kSendTabToSelfEnhancedDesktopUIv2);
  }

  void SetUpInProcessBrowserTestFixture() override {
    RealCriticalUserJourneyServiceInteractiveTest::
        SetUpInProcessBrowserTestFixture();
    create_services_subscription_ =
        BrowserContextDependencyManager::GetInstance()
            ->RegisterCreateServicesCallbackForTesting(
                base::BindRepeating([](content::BrowserContext* context) {
                  SendTabToSelfSyncServiceFactory::GetInstance()
                      ->SetTestingFactory(
                          context,
                          base::BindRepeating(
                              [](content::BrowserContext*)
                                  -> std::unique_ptr<KeyedService> {
                                return std::make_unique<
                                    send_tab_to_self::
                                        StubSendTabToSelfSyncService>();
                              }));
                }));
  }

 private:
  base::test::ScopedFeatureList stts_feature_list_;
  base::CallbackListSubscription create_services_subscription_;
};

IN_PROC_BROWSER_TEST_F(ShareUrlSendTabToSelfInteractiveTest,
                       ShareUrlViaSendTabToSelf) {
  const GURL url = embedded_test_server()->GetURL("/title1.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  auto* stub_service =
      static_cast<send_tab_to_self::StubSendTabToSelfSyncService*>(
          SendTabToSelfSyncServiceFactory::GetForProfile(
              browser()->GetProfile()));
  ASSERT_TRUE(stub_service);
  stub_service->GetFakeSendTabToSelfModel()->SetTargetDeviceInfoSortedList(
      {syncer::RemoteDeviceInfo(
          "My Phone", "device-guid-1", syncer::DeviceInfo::FormFactor::kPhone,
          syncer::DeviceInfo::OsType::kAndroid, base::Time::Now(),
          /*has_high_precision_timestamp=*/false)});

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();

  base::HistogramTester histograms;
  const std::string step_reached =
      base::StrCat({GetMetricJourneyPrefix(kShareUrlJourney), ".StepReached"});
  const std::string result =
      base::StrCat({GetMetricJourneyPrefix(kShareUrlJourney), ".Result"});

  // Submenu send for the current tab completes the journey.
  auto tab_submenu =
      send_tab_to_self::SendTabToSelfSubMenuModel::MaybeCreateForTab(
          web_contents, send_tab_to_self::ShareEntryPoint::kContentMenu);
  ASSERT_TRUE(tab_submenu);
  tab_submenu->ExecuteCommand(IDC_CONTENT_CONTEXT_SEND_TAB_TO_SELF_DEVICE1, 0);

  histograms.ExpectBucketCount(
      step_reached, static_cast<int>(ShareUrlJourneySteps::kSendTabToSelfSent),
      1);
  histograms.ExpectUniqueSample(
      result, CriticalUserJourneySession::JourneyResult::kCompleted, 1);

  // Hyperlink context-menu sends must not count as current-tab URL sharing.
  auto link_submenu =
      send_tab_to_self::SendTabToSelfSubMenuModel::MaybeCreateForTab(
          web_contents, send_tab_to_self::ShareEntryPoint::kLinkMenu,
          GURL("https://example.com/other"), "Other Link");
  ASSERT_TRUE(link_submenu);
  link_submenu->ExecuteCommand(IDC_CONTENT_CONTEXT_SEND_TAB_TO_SELF_DEVICE1, 0);

  histograms.ExpectBucketCount(
      step_reached, static_cast<int>(ShareUrlJourneySteps::kSendTabToSelfSent),
      1);
  histograms.ExpectUniqueSample(
      result, CriticalUserJourneySession::JourneyResult::kCompleted, 1);

  // Bubble send also completes the journey.
  send_tab_to_self::SendTabToSelfBubbleController::CreateForWebContents(
      web_contents);
  auto* bubble_controller =
      send_tab_to_self::SendTabToSelfBubbleController::FromWebContents(
          web_contents);
  ASSERT_TRUE(bubble_controller);
  bubble_controller->OnDeviceSelected("device-guid-1", "My Phone",
                                      syncer::DeviceInfo::FormFactor::kPhone);

  histograms.ExpectBucketCount(
      step_reached, static_cast<int>(ShareUrlJourneySteps::kSendTabToSelfSent),
      2);
  histograms.ExpectUniqueSample(
      result, CriticalUserJourneySession::JourneyResult::kCompleted, 2);
}

IN_PROC_BROWSER_TEST_F(RealCriticalUserJourneyServiceInteractiveTest,
                       ShareUrlViaQrCodeDialogScanAndClose) {
  const GURL url = embedded_test_server()->GetURL("/title1.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  base::HistogramTester histograms;
  const std::string step_reached =
      base::StrCat({GetMetricJourneyPrefix(kShareUrlJourney), ".StepReached"});
  const std::string result =
      base::StrCat({GetMetricJourneyPrefix(kShareUrlJourney), ".Result"});

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  auto* controller =
      qrcode_generator::QRCodeGeneratorBubbleController::Get(web_contents);
  ASSERT_TRUE(controller);
  controller->ShowBubble(url);

  auto* bubble_view = controller->qrcode_generator_bubble_view();
  ASSERT_TRUE(bubble_view);
  ASSERT_TRUE(bubble_view->GetWidget());
  bubble_view->GetWidget()->CloseNow();

  histograms.ExpectBucketCount(
      step_reached, static_cast<int>(ShareUrlJourneySteps::kQrCodeShared), 1);
  histograms.ExpectUniqueSample(
      result, CriticalUserJourneySession::JourneyResult::kCompleted, 1);
}

#if BUILDFLAG(ENABLE_PRINT_PREVIEW)
IN_PROC_BROWSER_TEST_F(RealCriticalUserJourneyServiceInteractiveTest,
                       PrintPreviewJourneyCompletionAndCancelDwell) {
  SetShowPrintErrorDialogForTest(base::DoNothing());
  base::ScopedClosureRunner reset_print_error_dialog(
      base::BindOnce(&SetShowPrintErrorDialogForTest, base::NullCallback()));

  base::HistogramTester histograms;

  const std::string step_reached = base::StrCat(
      {GetMetricJourneyPrefix(kPrintPreviewJourney), ".StepReached"});
  const std::string step_aborted = base::StrCat(
      {GetMetricJourneyPrefix(kPrintPreviewJourney), ".StepAborted"});
  const std::string result =
      base::StrCat({GetMetricJourneyPrefix(kPrintPreviewJourney), ".Result"});

  // Add a second tab so we can test tab-switch resilience.
  ASSERT_TRUE(
      AddTabAtIndex(1, GURL(url::kAboutBlankURL), ui::PAGE_TRANSITION_TYPED));
  browser()->tab_strip_model()->ActivateTabAt(0);
  content::WebContents* initiator =
      browser()->tab_strip_model()->GetActiveWebContents();
  ASSERT_TRUE(initiator);

  auto* dialog_controller =
      printing::PrintPreviewDialogController::GetInstance();
  ASSERT_TRUE(dialog_controller);

  int expected_opened_count = 0;
  auto open_preview = [&]() -> content::WebContents* {
    chrome::ExecuteCommand(browser(), IDC_PRINT);
    content::WebContents* dialog = nullptr;
    EXPECT_TRUE(base::test::RunUntil([&]() {
      dialog = dialog_controller->GetPrintPreviewForContents(initiator);
      return dialog && dialog->GetWebUI() &&
             dialog->GetWebUI()
                 ->GetController()
                 ->GetAs<printing::PrintPreviewUI>();
    }));
    ++expected_opened_count;
    EXPECT_TRUE(base::test::RunUntil([&]() {
      return histograms.GetBucketCount(
                 step_reached,
                 static_cast<int>(PrintPreviewJourneySteps::kOpened)) ==
             expected_opened_count;
    }));
    return dialog;
  };

  // Closing the preview dialog below the 2s dwell routes through
  // `~PrintPreviewUI()` as `kCancelled` -> `kAbandonedBelowDwell`.
  content::WebContents* cancel_dialog = open_preview();
  ASSERT_TRUE(cancel_dialog);
  auto* cancel_preview_ui = cancel_dialog->GetWebUI()
                                ->GetController()
                                ->GetAs<printing::PrintPreviewUI>();
  ASSERT_TRUE(cancel_preview_ui);
  cancel_preview_ui->OnClosePrintPreviewDialog();

  EXPECT_TRUE(base::test::RunUntil([&]() {
    return histograms.GetBucketCount(result,
                                     CriticalUserJourneySession::JourneyResult::
                                         kAbandonedBelowDwell) == 1 &&
           !dialog_controller->GetPrintPreviewForContents(initiator);
  }));
  histograms.ExpectBucketCount(
      step_aborted, static_cast<int>(PrintPreviewJourneySteps::kCancelled), 1);

  // Re-open Print Preview and verify tab-switch and background-print
  // resilience before completion.
  content::WebContents* preview_dialog = open_preview();
  ASSERT_TRUE(preview_dialog);

  // Switching away and back must NOT abandon or re-open the CUJ session.
  browser()->tab_strip_model()->ActivateTabAt(1);
  browser()->tab_strip_model()->ActivateTabAt(0);
  EXPECT_EQ(
      histograms.GetBucketCount(
          step_reached, static_cast<int>(PrintPreviewJourneySteps::kOpened)),
      2);
  histograms.ExpectTotalCount(result, 1);

  // Hiding the preview dialog for background printing (`PRINT_PENDING`) moves
  // `preview_dialog` to BackgroundPrintingManager and closes the widget, but
  // must NOT abandon the session.
  auto* print_preview_ui = preview_dialog->GetWebUI()
                               ->GetController()
                               ->GetAs<printing::PrintPreviewUI>();
  ASSERT_TRUE(print_preview_ui);
  print_preview_ui->OnHidePreviewDialog();
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return g_browser_process->background_printing_manager()
        ->HasPrintPreviewDialog(preview_dialog);
  }));
  histograms.ExpectTotalCount(result, 1);

  // Emitting print completion after backgrounding still completes the journey.
  print_preview_ui->RecordCujOutcome(
      printing::PrintPreviewUI::CujOutcome::kPrintInitiated);

  EXPECT_TRUE(base::test::RunUntil([&]() {
    return histograms.GetBucketCount(
               result, CriticalUserJourneySession::JourneyResult::kCompleted) ==
           1;
  }));
  histograms.ExpectBucketCount(
      step_reached, static_cast<int>(PrintPreviewJourneySteps::kOpened), 2);
  histograms.ExpectBucketCount(
      step_reached, static_cast<int>(PrintPreviewJourneySteps::kPrintInitiated),
      1);
  histograms.ExpectBucketCount(
      result, CriticalUserJourneySession::JourneyResult::kAbandonedBelowDwell,
      1);
  histograms.ExpectBucketCount(
      result, CriticalUserJourneySession::JourneyResult::kCompleted, 1);
  histograms.ExpectTotalCount(result, 2);

  // Clean up the backgrounded preview dialog so browser teardown does not
  // treat it as an interrupted pending print job.
  base::WeakPtr<content::WebContents> weak_preview =
      preview_dialog->GetWeakPtr();
  dialog_controller->EraseInitiatorInfo(preview_dialog);
  g_browser_process->background_printing_manager()->OnPrintRequestCancelled(
      preview_dialog);
  EXPECT_TRUE(base::test::RunUntil([&]() { return !weak_preview; }));
}
#endif  // BUILDFLAG(ENABLE_PRINT_PREVIEW)

IN_PROC_BROWSER_TEST_F(RealCriticalUserJourneyServiceInteractiveTest,
                       CustomizeChromeJourneyCompletesOnNonThemeCustomization) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kCustomizeChromeWebContentsId);
  const DeepQuery kShowShortcutsToggle = {
      "customize-chrome-app", "customize-chrome-shortcuts", "#showToggle"};

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(),
                                           GURL(chrome::kChromeUINewTabURL)));

  base::HistogramTester histograms;
  const std::string step_reached = base::StrCat(
      {GetMetricJourneyPrefix(kCustomizeChromeJourney), ".StepReached"});
  const std::string result = base::StrCat(
      {GetMetricJourneyPrefix(kCustomizeChromeJourney), ".Result"});

  RunTestSequence(
      Do([this]() {
        chrome::ExecuteCommand(browser(), IDC_SHOW_CUSTOMIZE_CHROME_SIDE_PANEL);
      }),
      WaitForShow(kCustomizeChromeSidePanelWebViewElementId),
      InstrumentNonTabWebView(kCustomizeChromeWebContentsId,
                              kCustomizeChromeSidePanelWebViewElementId),
      WaitForElementToRender(kCustomizeChromeWebContentsId,
                             kShowShortcutsToggle),
      ExecuteJsAt(kCustomizeChromeWebContentsId, kShowShortcutsToggle,
                  "el => el.click()"),
      WaitForEvent(kBrowserViewElementId,
                   kCustomizeChromeCustomizationAppliedEventId),
      PressButton(kSidePanelCloseButtonElementId),
      WaitForHide(kCustomizeChromeSidePanelWebViewElementId));

  EXPECT_TRUE(base::test::RunUntil([&]() {
    return histograms.GetBucketCount(
               result, CriticalUserJourneySession::JourneyResult::kCompleted) ==
           1;
  }));

  histograms.ExpectBucketCount(
      step_reached,
      static_cast<int>(CustomizeChromeJourneySteps::kSidePanelShown), 1);
  histograms.ExpectBucketCount(
      step_reached,
      static_cast<int>(CustomizeChromeJourneySteps::kCustomizationApplied), 1);
  histograms.ExpectUniqueSample(
      result, CriticalUserJourneySession::JourneyResult::kCompleted, 1);
  histograms.ExpectTotalCount(
      base::StrCat({GetMetricJourneyPrefix(kCustomizeChromeJourney),
                    ".Step1ToStep4Duration"}),
      1);
  histograms.ExpectTotalCount(
      base::StrCat({GetMetricJourneyPrefix(kCustomizeChromeJourney),
                    ".OverallDuration"}),
      1);
}

class FocusModeCriticalUserJourneyInteractiveTest
    : public VerticalTabsInteractiveTestMixin<InteractiveBrowserTest> {
 public:
  const std::vector<base::test::FeatureRefAndParams> GetEnabledFeatures()
      override {
    auto enabled = VerticalTabsInteractiveTestMixin<
        InteractiveBrowserTest>::GetEnabledFeatures();
    enabled.push_back({tabs::kTabStripUnification, {}});
    enabled.push_back({features::kTabGroupsFocusing, {}});
    enabled.push_back({features::kNonGroupFocus, {}});
    enabled.push_back({kCriticalUserJourneyService, {}});
    // Use a 0s completion dwell threshold so clicking the unfocus button
    // deterministically completes the journey regardless of bot speed.
    enabled.push_back(
        {kFocusModeJourney, {{kFocusModeMinCompletionDwell.name, "0s"}}});
    return enabled;
  }

  void VerifyCompletedViaUnfocusButton(
      const base::HistogramTester& histograms,
      FocusModeJourneySteps expected_entry_step) {
    constexpr char kResult[] = "CriticalUserJourney.FocusModeJourney.Result";
    constexpr char kStepReached[] =
        "CriticalUserJourney.FocusModeJourney.StepReached";
    ASSERT_TRUE(base::test::RunUntil([&]() {
      return histograms.GetBucketCount(
                 kResult,
                 CriticalUserJourneySession::JourneyResult::kCompleted) == 1;
    }));
    histograms.ExpectUniqueSample(
        kResult, CriticalUserJourneySession::JourneyResult::kCompleted, 1);
    histograms.ExpectBucketCount(kStepReached,
                                 static_cast<int>(expected_entry_step), 1);
    histograms.ExpectBucketCount(
        kStepReached, static_cast<int>(FocusModeJourneySteps::kCompleted), 1);
  }
};

IN_PROC_BROWSER_TEST_F(FocusModeCriticalUserJourneyInteractiveTest,
                       GroupFocusViaEditorBubbleAndUnfocusButton) {
  base::HistogramTester histograms;
  RunTestSequence(
      ActivateSurface(kBrowserViewElementId),
      WaitForShow(kNewTabButtonElementId), PressButton(kNewTabButtonElementId),
      Do([this]() { browser()->GetTabStripModel()->AddToNewGroup({0, 1}); }),
      WaitForShow(kTabGroupHeaderElementId),
      FocusElement(kTabGroupHeaderElementId),
      WaitForShow(kTabGroupEditorBubbleButtonElementId),
      PressButton(kTabGroupEditorBubbleButtonElementId),
      InAnyContext(Steps(WaitForShow(kTabGroupEditorBubbleFocusGroupButtonId),
                         PressButton(kTabGroupEditorBubbleFocusGroupButtonId),
                         WaitForHide(kTabGroupEditorBubbleFocusGroupButtonId))),
      WaitForShow(kUnfocusTabGroupButtonElementId),
      PressButton(kUnfocusTabGroupButtonElementId),
      WaitForHide(kUnfocusTabGroupButtonElementId));
  VerifyCompletedViaUnfocusButton(
      histograms, FocusModeJourneySteps::kEnteredGroupViaEditorBubble);
}

IN_PROC_BROWSER_TEST_F(FocusModeCriticalUserJourneyInteractiveTest,
                       NonGroupFocusViaTabContextMenuAndUnfocusButton) {
  base::HistogramTester histograms;
  RunTestSequence(ActivateSurface(kBrowserViewElementId),
                  WaitForShow(kNewTabButtonElementId),
                  PressButton(kNewTabButtonElementId), Do([this]() {
                    browser()->GetTabStripModel()->ExecuteContextMenuCommand(
                        browser()->GetTabStripModel()->GetTabAtIndex(0),
                        TabStripModel::CommandToggleFocusGroup);
                  }),
                  WaitForShow(kUnfocusTabGroupButtonElementId),
                  PressButton(kUnfocusTabGroupButtonElementId),
                  WaitForHide(kUnfocusTabGroupButtonElementId));
  VerifyCompletedViaUnfocusButton(histograms,
                                  FocusModeJourneySteps::kEnteredSingleTab);
}

IN_PROC_BROWSER_TEST_F(RealCriticalUserJourneyServiceInteractiveTest,
                       AppMenuAloneDoesNotStartClearBrowsingHistoryJourney) {
  base::HistogramTester histograms;

  const std::string step_reached = base::StrCat(
      {GetMetricJourneyPrefix(kClearBrowsingHistoryJourney), ".StepReached"});
  const std::string result = base::StrCat(
      {GetMetricJourneyPrefix(kClearBrowsingHistoryJourney), ".Result"});

  RunTestSequence(PressButton(kToolbarAppMenuButtonElementId),
                  WaitForShow(AppMenuModel::kClearBrowsingDataMenuItem),
                  SendKeyPress(kBrowserViewElementId, ui::VKEY_ESCAPE),
                  WaitForHide(AppMenuModel::kClearBrowsingDataMenuItem));

  histograms.ExpectTotalCount(step_reached, 0);
  histograms.ExpectTotalCount(result, 0);
}

IN_PROC_BROWSER_TEST_F(RealCriticalUserJourneyServiceInteractiveTest,
                       ClearBrowsingHistoryViaSettingsPrivacyPage) {
  base::HistogramTester histograms;

  const std::string step_reached = base::StrCat(
      {GetMetricJourneyPrefix(kClearBrowsingHistoryJourney), ".StepReached"});
  const std::string result = base::StrCat(
      {GetMetricJourneyPrefix(kClearBrowsingHistoryJourney), ".Result"});

  const WebContentsInteractionTestUtil::DeepQuery kClearBrowsingDataRow = {
      "settings-ui", "settings-main", "settings-privacy-page-index",
      "settings-privacy-page", "#clearBrowsingData"};
  const WebContentsInteractionTestUtil::DeepQuery kDeleteBrowsingHistoryButton =
      {"settings-ui",
       "settings-main",
       "settings-privacy-page-index",
       "settings-privacy-page",
       "settings-clear-browsing-data-dialog",
       "#deleteButton"};

  RunTestSequence(
      InstrumentTab(kFirstTabElementId),
      NavigateWebContents(kFirstTabElementId,
                          chrome::GetSettingsUrl(chrome::kPrivacySubPage)),
      ClickElement(kFirstTabElementId, kClearBrowsingDataRow),
      ClickElement(kFirstTabElementId, kDeleteBrowsingHistoryButton),
      WaitForEvent(kBrowserViewElementId,
                   browsing_data_important_sites_util::
                       kClearBrowsingDataHistoryEventId));

  EXPECT_TRUE(base::test::RunUntil([&]() {
    return histograms.GetBucketCount(
               result, CriticalUserJourneySession::JourneyResult::kCompleted) >
           0;
  }));

  histograms.ExpectBucketCount(step_reached, 3, 1);
  histograms.ExpectBucketCount(step_reached, 4, 1);
  histograms.ExpectUniqueSample(
      result, CriticalUserJourneySession::JourneyResult::kCompleted, 1);
}

IN_PROC_BROWSER_TEST_F(RealCriticalUserJourneyServiceInteractiveTest,
                       ClearBrowsingHistoryCancelDismissesJourney) {
  base::HistogramTester histograms;

  const std::string step_reached = base::StrCat(
      {GetMetricJourneyPrefix(kClearBrowsingHistoryJourney), ".StepReached"});
  const std::string result = base::StrCat(
      {GetMetricJourneyPrefix(kClearBrowsingHistoryJourney), ".Result"});

  const WebContentsInteractionTestUtil::DeepQuery kCancelButton = {
      "settings-ui",
      "settings-main",
      "settings-privacy-page-index",
      "settings-privacy-page",
      "settings-clear-browsing-data-dialog",
      "#cancelButton"};

  RunTestSequence(InstrumentTab(kFirstTabElementId),
                  NavigateWebContents(
                      kFirstTabElementId,
                      chrome::GetSettingsUrl(chrome::kClearBrowserDataSubPage)),
                  ClickElement(kFirstTabElementId, kCancelButton));

  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return !histograms.GetAllSamples(result).empty(); }));

  histograms.ExpectBucketCount(step_reached, 3, 1);
  histograms.ExpectBucketCount(step_reached, 4, 0);
  const int abandoned = histograms.GetBucketCount(
      result, CriticalUserJourneySession::JourneyResult::kAbandoned);
  const int abandoned_below_dwell = histograms.GetBucketCount(
      result, CriticalUserJourneySession::JourneyResult::kAbandonedBelowDwell);
  EXPECT_EQ(abandoned + abandoned_below_dwell, 1);
  histograms.ExpectTotalCount(result, 1);
}

IN_PROC_BROWSER_TEST_F(RealCriticalUserJourneyServiceInteractiveTest,
                       ClearBrowsingHistoryInIncognitoDoesNotStartJourney) {
  base::HistogramTester histograms;

  const std::string step_reached = base::StrCat(
      {GetMetricJourneyPrefix(kClearBrowsingHistoryJourney), ".StepReached"});
  const std::string result = base::StrCat(
      {GetMetricJourneyPrefix(kClearBrowsingHistoryJourney), ".Result"});

  BrowserWindowInterface* const incognito_browser = CreateIncognitoBrowser();
  auto* const coordinator =
      IncognitoClearBrowsingDataDialogCoordinator::From(incognito_browser);
  ASSERT_TRUE(coordinator);

  int show_event_count = 0;
  auto show_event_subscription =
      ui::ElementTracker::GetElementTracker()
          ->AddCustomEventInAnyContextCallback(
              browsing_data_important_sites_util::
                  kShowClearBrowsingDataDialogEventId,
              base::BindLambdaForTesting(
                  [&](ui::TrackedElement*) { ++show_event_count; }));

  // Invoking Clear Browsing Data in Incognito shows the native Incognito
  // bubble rather than the Settings WebUI dialog and must not emit the
  // dialog-shown event or start the regular profile's journey.
  auto* const browser_actions = BrowserActions::From(incognito_browser);
  ASSERT_TRUE(browser_actions);
  auto* const action_item = actions::ActionManager::Get().FindAction(
      kActionClearBrowsingData, browser_actions->root_action_item());
  ASSERT_TRUE(action_item);
  action_item->InvokeAction();

  ASSERT_TRUE(base::test::RunUntil([&]() { return coordinator->IsShowing(); }));

  EXPECT_EQ(show_event_count, 0);
  histograms.ExpectTotalCount(step_reached, 0);
  histograms.ExpectTotalCount(result, 0);

  CloseBrowserSynchronously(incognito_browser);
  histograms.ExpectTotalCount(step_reached, 0);
  histograms.ExpectTotalCount(result, 0);
}

class PickUpCriticalUserJourneyInteractiveTest : public InteractiveBrowserTest {
 public:
  PickUpCriticalUserJourneyInteractiveTest() {
    feature_list_.InitWithFeaturesAndParameters(
        {{kCriticalUserJourneyService, {}},
         {kPickUpJourney, {{kPickUpDwellThreshold.name, "100ms"}}}},
        {});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(PickUpCriticalUserJourneyInteractiveTest,
                       ControllerWiredToServiceCompletesJourney) {
  base::HistogramTester histograms;
  PickUpCujController::NotifyRevisit(
      PickUpCujController::EntryPoint::kBookmark,
      browser()->GetTabStripModel()->GetActiveWebContents());

  constexpr char kResult[] = "CriticalUserJourney.PickUpJourney.Result";
  constexpr char kStepReached[] =
      "CriticalUserJourney.PickUpJourney.StepReached";
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return histograms.GetBucketCount(
               kResult,
               CriticalUserJourneySession::JourneyResult::kCompleted) == 1;
  }));
  histograms.ExpectUniqueSample(
      kResult, CriticalUserJourneySession::JourneyResult::kCompleted, 1);
  histograms.ExpectBucketCount(
      kStepReached, static_cast<int>(PickUpJourneySteps::kEnteredViaBookmark),
      1);
  histograms.ExpectBucketCount(
      kStepReached, static_cast<int>(PickUpJourneySteps::kCompleted), 1);
}

}  // namespace metrics
