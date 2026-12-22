// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/timer/timer.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/printing/print_preview_dialog_controller.h"
#include "chrome/browser/printing/test_print_preview_observer.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/exclusive_access/exclusive_access_manager.h"
#include "chrome/browser/ui/read_anything/read_anything_entry_point_controller.h"
#include "chrome/browser/ui/read_anything/read_anything_prefs.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/view_ids.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/contents_container_view.h"
#include "chrome/common/read_anything/read_anything.mojom.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/interactive_test_utils.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/prefs/pref_service.h"
#include "components/web_modal/web_contents_modal_dialog_manager.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#include "ui/accessibility/accessibility_features.h"
#include "ui/base/test/ui_controls.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/views/controls/webview/webview.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/views/interaction/element_tracker_views.h"
#include "ui/views/view.h"

class ReadAnythingPrintingInteractiveTest : public InProcessBrowserTest {
 public:
  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    browser()->GetProfile()->GetPrefs()->ClearPref(
        prefs::kAccessibilityReadAnythingLastOpenedPresentationState);
    embedded_test_server()->ServeFilesFromSourceDirectory("chrome/test/data");
    ASSERT_TRUE(embedded_test_server()->Start());
  }

  void TearDownOnMainThread() override {
    if (views::View* overlay = GetImmersiveOverlay();
        overlay && overlay->GetVisible() && !overlay->children().empty()) {
      auto* web_view = static_cast<views::WebView*>(overlay->children()[0]);
      if (auto* manager =
              web_modal::WebContentsModalDialogManager::FromWebContents(
                  web_view->GetWebContents())) {
        manager->CloseAllDialogs();
      }
    }
    InProcessBrowserTest::TearDownOnMainThread();
  }

  views::View* GetImmersiveOverlay() {
    return BrowserView::GetBrowserViewForBrowser(browser())
        ->GetContentsContainerViewFor(
            browser()->GetTabStripModel()->GetActiveWebContents())
        ->GetViewByID(VIEW_ID_READ_ANYTHING_OVERLAY);
  }

 private:
  base::test::ScopedFeatureList feature_list_{
      features::kImmersiveReadAnythingPrint};
};

// Pressing Esc in a Print Preview opened from IRM closes Print Preview and
// returns keyboard focus to IRM without closing IRM. A subsequent Esc with no
// dialog open leaves IRM open and focused.
IN_PROC_BROWSER_TEST_F(ReadAnythingPrintingInteractiveTest,
                       EscapeClosesPrintPreviewAndRestoresFocusToIrm) {
  ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser()));
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(),
      embedded_test_server()->GetURL("/reading_mode/multi_page_article.html")));
  read_anything::ReadAnythingEntryPointController::ShowUI(
      browser(), read_anything::mojom::ReadAnythingOpenTrigger::kOmniboxChip);

  views::View* overlay_view = GetImmersiveOverlay();
  ASSERT_TRUE(overlay_view);
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return overlay_view->GetVisible(); }));

  ASSERT_FALSE(overlay_view->children().empty());
  auto* immersive_web_view =
      static_cast<views::WebView*>(overlay_view->children()[0]);
  content::WebContents* irm_contents = immersive_web_view->GetWebContents();
  ASSERT_TRUE(irm_contents);
  ASSERT_TRUE(content::WaitForLoadStop(irm_contents));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::EvalJs(irm_contents,
                           "document.querySelector('read-anything-app')"
                           "?.shadowRoot?.querySelector('#container')"
                           "?.innerText.includes('BOTTOM_SENTINEL_OMEGA_67890')"
                           " ?? false")
        .ExtractBool();
  }));
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return irm_contents->GetPrimaryMainFrame()->IsFocused(); }));

  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  views::FocusManager* focus_manager = browser_view->GetFocusManager();
  content::WebContents* tab_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();

  printing::TestPrintPreviewObserver observer(/*wait_for_loaded=*/false);
  chrome::ExecuteCommand(browser(), IDC_PRINT);
  content::WebContents* preview_dialog =
      observer.WaitUntilPreviewIsReadyAndReturnPreviewDialog();
  ASSERT_TRUE(preview_dialog);
  auto* dialog_controller =
      printing::PrintPreviewDialogController::GetInstance();
  ASSERT_TRUE(dialog_controller);
  ASSERT_EQ(dialog_controller->GetPrintPreviewForContents(irm_contents),
            preview_dialog);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return preview_dialog->GetPrimaryMainFrame()->IsFocused(); }));

  ASSERT_TRUE(ui_test_utils::SendKeyPressToWindowSync(
      preview_dialog->GetTopLevelNativeWindow(), ui::VKEY_ESCAPE,
      /*control=*/false, /*shift=*/false, /*alt=*/false, /*command=*/false,
      ui_controls::kKeyPress));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !dialog_controller->GetPrintPreviewForContents(irm_contents) &&
           !views::ElementTrackerViews::GetInstance()->GetFirstMatchingView(
               kConstrainedDialogWebViewElementId,
               browser_view->GetElementContext());
  }));

  EXPECT_FALSE(ExclusiveAccessManager::From(browser())
                   ->esc_key_hold_timer_for_test()
                   .IsRunning());
  EXPECT_TRUE(overlay_view->GetVisible());
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return irm_contents->GetPrimaryMainFrame()->IsFocused(); }));
  EXPECT_EQ(focus_manager->GetFocusedView(), immersive_web_view);
  EXPECT_FALSE(tab_contents->GetPrimaryMainFrame()->IsFocused());

  // With no dialog open, Esc leaves IRM open and focused.
  content::InputEventAckWaiter esc_ack_waiter(
      irm_contents->GetPrimaryMainFrame()->GetRenderWidgetHost(),
      blink::WebInputEvent::Type::kRawKeyDown);
  ASSERT_TRUE(ui_test_utils::SendKeyPressSync(
      browser(), ui::VKEY_ESCAPE, /*control=*/false, /*shift=*/false,
      /*alt=*/false, /*command=*/false));
  esc_ack_waiter.Wait();
  EXPECT_TRUE(overlay_view->GetVisible());
  EXPECT_TRUE(irm_contents->GetPrimaryMainFrame()->IsFocused());
  EXPECT_EQ(focus_manager->GetFocusedView(), immersive_web_view);
}
