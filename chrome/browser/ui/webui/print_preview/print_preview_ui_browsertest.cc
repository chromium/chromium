// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/print_preview/print_preview_ui.h"

#include <vector>

#include "base/callback_list.h"
#include "base/functional/bind.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "build/build_config.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/printing/print_preview_dialog_controller.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/task_manager/task_manager_browsertest_util.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/dialogs/browser_dialogs.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/webui/print_preview/print_preview_metrics.h"
#include "chrome/common/url_constants.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/prefs/pref_service.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/browser/web_ui.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_navigation_observer.h"
#include "content/public/test/test_utils.h"
#include "printing/buildflags/buildflags.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/base/page_transition_types.h"
#include "url/url_constants.h"

#if BUILDFLAG(IS_WIN)
#include "ui/aura/window.h"
#include "ui/aura/window_tree_host.h"
#endif

using task_manager::browsertest_util::MatchAboutBlankTab;
using task_manager::browsertest_util::MatchAnyPrint;
using task_manager::browsertest_util::MatchAnyTab;
using task_manager::browsertest_util::MatchPrint;
using task_manager::browsertest_util::WaitForTaskManagerRows;

namespace {

class PrintPreviewBrowserTest : public InProcessBrowserTest {
 public:
  PrintPreviewBrowserTest() = default;
  ~PrintPreviewBrowserTest() override = default;

  void Print() {
    content::TestNavigationObserver nav_observer(nullptr);
    nav_observer.StartWatchingNewWebContents();
    chrome::ExecuteCommand(browser(), IDC_PRINT);
    nav_observer.Wait();
    nav_observer.StopWatchingNewWebContents();
    EXPECT_EQ(GURL("chrome://print/"), nav_observer.last_navigation_url());
  }
};

IN_PROC_BROWSER_TEST_F(PrintPreviewBrowserTest, PrintCommands) {
  // We start off at about:blank page.
  // Make sure there is 1 tab and print is enabled.
  ASSERT_EQ(1, browser()->GetTabStripModel()->count());

  ASSERT_TRUE(chrome::IsCommandEnabled(browser(), IDC_PRINT));

  ASSERT_EQ(BUILDFLAG(ENABLE_BASIC_PRINT_DIALOG),
            chrome::IsCommandEnabled(browser(), IDC_BASIC_PRINT));

  // Create the print preview dialog.
  Print();

  ASSERT_FALSE(chrome::IsCommandEnabled(browser(), IDC_PRINT));

  ASSERT_EQ(BUILDFLAG(ENABLE_BASIC_PRINT_DIALOG),
            chrome::IsCommandEnabled(browser(), IDC_BASIC_PRINT));

  content::TestNavigationObserver reload_observer(
      browser()->GetTabStripModel()->GetActiveWebContents());
  chrome::Reload(browser(), ui::mojom::WindowOpenDisposition::kCurrentTab);
  reload_observer.Wait();

  ASSERT_TRUE(chrome::IsCommandEnabled(browser(), IDC_PRINT));

  ASSERT_EQ(BUILDFLAG(ENABLE_BASIC_PRINT_DIALOG),
            chrome::IsCommandEnabled(browser(), IDC_BASIC_PRINT));
}

// Disable the test for mac, see http://crbug.com/40362877.
#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
#define MAYBE_TaskManagerNewPrintPreview DISABLED_TaskManagerNewPrintPreview
#else
#define MAYBE_TaskManagerNewPrintPreview TaskManagerNewPrintPreview
#endif
IN_PROC_BROWSER_TEST_F(PrintPreviewBrowserTest,
                       MAYBE_TaskManagerNewPrintPreview) {
  chrome::ShowTaskManager(browser());  // Show task manager BEFORE print dialog.

  ASSERT_NO_FATAL_FAILURE(WaitForTaskManagerRows(1, MatchAboutBlankTab()));
  ASSERT_NO_FATAL_FAILURE(WaitForTaskManagerRows(1, MatchAnyTab()));
  ASSERT_NO_FATAL_FAILURE(WaitForTaskManagerRows(0, MatchAnyPrint()));

  // Create the print preview dialog.
  Print();

  ASSERT_NO_FATAL_FAILURE(WaitForTaskManagerRows(1, MatchAboutBlankTab()));
  ASSERT_NO_FATAL_FAILURE(WaitForTaskManagerRows(1, MatchAnyTab()));
  ASSERT_NO_FATAL_FAILURE(WaitForTaskManagerRows(1, MatchAnyPrint()));
  ASSERT_NO_FATAL_FAILURE(
      WaitForTaskManagerRows(1, MatchPrint(url::kAboutBlankURL)));
}

// http://crbug.com/40362877.
IN_PROC_BROWSER_TEST_F(PrintPreviewBrowserTest,
                       DISABLED_TaskManagerExistingPrintPreview) {
  // Create the print preview dialog.
  Print();

  chrome::ShowTaskManager(browser());  // Show task manager AFTER print dialog.

  ASSERT_NO_FATAL_FAILURE(WaitForTaskManagerRows(1, MatchAboutBlankTab()));
  ASSERT_NO_FATAL_FAILURE(WaitForTaskManagerRows(1, MatchAnyTab()));
  ASSERT_NO_FATAL_FAILURE(WaitForTaskManagerRows(1, MatchAnyPrint()));
  ASSERT_NO_FATAL_FAILURE(
      WaitForTaskManagerRows(1, MatchPrint(url::kAboutBlankURL)));
}

#if BUILDFLAG(IS_WIN)
// http://crbug.com/40375875
IN_PROC_BROWSER_TEST_F(PrintPreviewBrowserTest,
                       DISABLED_NoCrashOnCloseWithOtherTabs) {
  // Now print preview.
  Print();

  ui_test_utils::NavigateToURLWithDisposition(
      browser(), GURL("about:blank"),
      ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);

  browser()->GetTabStripModel()->ActivateTabAt(
      0, TabStripUserGestureDetails(
             TabStripUserGestureDetails::GestureType::kOther));

  // Navigate main tab to hide print preview.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), GURL("about:blank")));

  browser()->GetTabStripModel()->ActivateTabAt(
      1, TabStripUserGestureDetails(
             TabStripUserGestureDetails::GestureType::kOther));
}
#endif  // BUILDFLAG(IS_WIN)

IN_PROC_BROWSER_TEST_F(PrintPreviewBrowserTest, PreviewStartedMetric) {
  base::HistogramTester histogram_tester;
  histogram_tester.ExpectBucketCount(
      "PrintPreview.UserAction", printing::UserActionBuckets::kPreviewStarted,
      /*expected_count=*/0);

  Print();
  histogram_tester.ExpectBucketCount(
      "PrintPreview.UserAction", printing::UserActionBuckets::kPreviewStarted,
      /*expected_count=*/1);

  // Watch for the next navigation in the print preview dialog. The metric
  // shouldn't change. See crbug.com/40128379 and crbug.com/40269592.
  content::TestNavigationObserver nav_observer(nullptr);
  nav_observer.WatchExistingWebContents();
  nav_observer.Wait();

  // Get the print preview UI ID to construct the expected URL.
  content::WebContents* initiator =
      browser()->GetTabStripModel()->GetActiveWebContents();
  ASSERT_TRUE(initiator);
  content::WebContents* preview_dialog =
      printing::PrintPreviewDialogController::GetInstance()
          ->GetPrintPreviewForContents(initiator);
  ASSERT_TRUE(preview_dialog);
  content::WebUI* web_ui = preview_dialog->GetWebUI();
  ASSERT_TRUE(web_ui);
  auto* print_preview_ui =
      web_ui->GetController()->GetAs<printing::PrintPreviewUI>();
  ASSERT_TRUE(print_preview_ui);
  std::string ui_id = print_preview_ui->GetIDForPrintPreviewUI().ToString();

  EXPECT_EQ(GURL("chrome-untrusted://print/" + ui_id + "/0/print.pdf"),
            nav_observer.last_navigation_url());
  histogram_tester.ExpectBucketCount(
      "PrintPreview.UserAction", printing::UserActionBuckets::kPreviewStarted,
      /*expected_count=*/1);
}

IN_PROC_BROWSER_TEST_F(PrintPreviewBrowserTest, CujEventsPrintInitiatedDedup) {
  std::vector<ui::CustomElementEventType> events;
  auto subscribe = [&](ui::CustomElementEventType event_type) {
    return ui::ElementTracker::GetElementTracker()
        ->AddCustomEventInAnyContextCallback(
            event_type,
            base::BindRepeating(
                [](std::vector<ui::CustomElementEventType>* out,
                   ui::CustomElementEventType type, ui::TrackedElement* el) {
                  if (el->identifier() == kBrowserViewElementId) {
                    out->push_back(type);
                  }
                },
                &events, event_type));
  };
  base::CallbackListSubscription opened_sub =
      subscribe(kPrintPreviewOpenedEventId);
  base::CallbackListSubscription initiated_sub =
      subscribe(kPrintPreviewPrintInitiatedEventId);
  base::CallbackListSubscription cancelled_sub =
      subscribe(kPrintPreviewCancelledEventId);

  Print();
  ASSERT_TRUE(base::test::RunUntil([&]() { return events.size() == 1u; }));
  EXPECT_THAT(events, testing::ElementsAre(kPrintPreviewOpenedEventId));

  content::WebContents* initiator =
      browser()->GetTabStripModel()->GetActiveWebContents();
  ASSERT_TRUE(initiator);
  auto* dialog_controller =
      printing::PrintPreviewDialogController::GetInstance();
  content::WebContents* preview_dialog =
      dialog_controller->GetPrintPreviewForContents(initiator);
  ASSERT_TRUE(preview_dialog);
  auto* print_preview_ui = preview_dialog->GetWebUI()
                               ->GetController()
                               ->GetAs<printing::PrintPreviewUI>();
  ASSERT_TRUE(print_preview_ui);

  // Recording `kPrintInitiated` emits once and suppresses trailing Cancel on
  // dialog teardown.
  print_preview_ui->RecordCujOutcome(
      printing::PrintPreviewUI::CujOutcome::kPrintInitiated);
  EXPECT_THAT(events, testing::ElementsAre(kPrintPreviewOpenedEventId,
                                           kPrintPreviewPrintInitiatedEventId));

  print_preview_ui->OnClosePrintPreviewDialog();
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return dialog_controller->GetPrintPreviewForContents(initiator) == nullptr;
  }));
  EXPECT_THAT(events, testing::ElementsAre(kPrintPreviewOpenedEventId,
                                           kPrintPreviewPrintInitiatedEventId));
}

IN_PROC_BROWSER_TEST_F(PrintPreviewBrowserTest,
                       CujEventsCancelInitiatorClosedAndFiltering) {
  std::vector<ui::CustomElementEventType> events;
  auto subscribe = [&](ui::CustomElementEventType event_type) {
    return ui::ElementTracker::GetElementTracker()
        ->AddCustomEventInAnyContextCallback(
            event_type,
            base::BindRepeating(
                [](std::vector<ui::CustomElementEventType>* out,
                   ui::CustomElementEventType type, ui::TrackedElement* el) {
                  if (el->identifier() == kBrowserViewElementId) {
                    out->push_back(type);
                  }
                },
                &events, event_type));
  };
  base::CallbackListSubscription opened_sub =
      subscribe(kPrintPreviewOpenedEventId);
  base::CallbackListSubscription cancelled_sub =
      subscribe(kPrintPreviewCancelledEventId);
  base::CallbackListSubscription initiator_closed_sub =
      subscribe(kPrintPreviewInitiatorClosedEventId);

  auto* dialog_controller =
      printing::PrintPreviewDialogController::GetInstance();
  auto open_preview_in = [&](BrowserWindowInterface* target_browser) {
    content::TestNavigationObserver nav_observer(nullptr);
    nav_observer.StartWatchingNewWebContents();
    chrome::ExecuteCommand(target_browser, IDC_PRINT);
    nav_observer.Wait();
    nav_observer.StopWatchingNewWebContents();
    content::WebContents* initiator =
        target_browser->GetTabStripModel()->GetActiveWebContents();
    content::WebContents* dialog =
        dialog_controller->GetPrintPreviewForContents(initiator);
    EXPECT_TRUE(dialog);
    return dialog;
  };

  // Incognito profiles emit zero CUJ events.
  BrowserWindowInterface* incognito_browser = CreateIncognitoBrowser();
  ASSERT_TRUE(open_preview_in(incognito_browser));
  CloseBrowserSynchronously(incognito_browser);
  EXPECT_THAT(events, testing::IsEmpty());

  // Closing the dialog without a prior outcome emits `kCancelled` from
  // `~PrintPreviewUI()`.
  content::WebContents* cancel_dialog = open_preview_in(browser());
  ASSERT_TRUE(cancel_dialog);
  ASSERT_TRUE(base::test::RunUntil([&]() { return events.size() == 1u; }));
  cancel_dialog->GetWebUI()
      ->GetController()
      ->GetAs<printing::PrintPreviewUI>()
      ->OnClosePrintPreviewDialog();
  ASSERT_TRUE(base::test::RunUntil([&]() { return events.size() == 2u; }));
  EXPECT_THAT(events, testing::ElementsAre(kPrintPreviewOpenedEventId,
                                           kPrintPreviewCancelledEventId));

  // Closing the initiator tab while the browser stays open emits
  // `kInitiatorClosed`.
  events.clear();
  ASSERT_TRUE(
      AddTabAtIndex(1, GURL(url::kAboutBlankURL), ui::PAGE_TRANSITION_TYPED));
  browser()->GetTabStripModel()->ActivateTabAt(1);
  ASSERT_TRUE(open_preview_in(browser()));
  ASSERT_TRUE(base::test::RunUntil([&]() { return events.size() == 1u; }));
  browser()->GetTabStripModel()->CloseWebContentsAt(
      1, TabCloseTypes::CLOSE_USER_GESTURE);
  ASSERT_TRUE(base::test::RunUntil([&]() { return events.size() == 2u; }));
  EXPECT_THAT(events,
              testing::ElementsAre(kPrintPreviewOpenedEventId,
                                   kPrintPreviewInitiatorClosedEventId));

  // Closing the entire browser window suppresses `kInitiatorClosed` /
  // `kCancelled`.
  events.clear();
  BrowserWindowInterface* second_browser =
      CreateBrowser(browser()->GetProfile());
  ASSERT_TRUE(open_preview_in(second_browser));
  ASSERT_TRUE(base::test::RunUntil([&]() { return events.size() == 1u; }));
  CloseBrowserSynchronously(second_browser);
  EXPECT_THAT(events, testing::ElementsAre(kPrintPreviewOpenedEventId));
}

}  // namespace
