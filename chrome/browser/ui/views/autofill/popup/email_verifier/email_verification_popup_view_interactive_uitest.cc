// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <utility>

#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/run_loop.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/run_until.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/ui/autofill/email_verifier/email_verification_popup_controller.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/focus/browser_focus_controller.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/views/autofill/popup/email_verifier/email_verification_popup_view_impl.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/interaction/browser_elements_views.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/interactive_test_utils.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/autofill/core/browser/foundations/autofill_client.h"
#include "components/autofill/core/common/autofill_test_util.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/accelerators/accelerator.h"
#include "ui/base/test/ui_controls.h"
#include "ui/events/base_event_utils.h"
#include "ui/events/event.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/events/types/event_type.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/gfx/image/image.h"
#include "ui/views/controls/button/md_text_button.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/views/metrics.h"
#include "ui/views/test/button_test_api.h"
#include "ui/views/test/widget_activation_waiter.h"
#include "ui/views/test/widget_test.h"
#include "ui/views/widget/widget.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace autofill {
namespace {

class EmailVerificationPopupViewInteractiveUiTest
    : public InProcessBrowserTest {
 protected:
  content::WebContents* active_web_contents() {
    return browser()->GetTabStripModel()->GetActiveWebContents();
  }

  void FocusWebContents() {
    ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), GURL("about:blank")));
    ASSERT_TRUE(ui_test_utils::BringBrowserWindowToFront(browser()));
    active_web_contents()->Focus();
    ASSERT_TRUE(base::test::RunUntil([&]() {
      return content::EvalJs(active_web_contents(), "document.hasFocus()")
          .ExtractBool();
    }));
  }

  void SendCommandAcceleratorSync(int command_id) {
    ui::Accelerator accelerator;
    ASSERT_TRUE(
        BrowserView::GetBrowserViewForBrowser(browser())->GetAccelerator(
            command_id, &accelerator));
    ASSERT_TRUE(ui_test_utils::SendKeyPressSync(
        browser(), accelerator.key_code(), accelerator.IsCtrlDown(),
        accelerator.IsShiftDown(), accelerator.IsAltDown(),
        accelerator.IsCmdDown()));
  }

  EmailVerificationPopupViewImpl* ShowPopup(
      EmailVerificationPopupController& controller,
      base::OnceCallback<
          void(AutofillClient::EmailVerificationPermissionUiStatus)> callback =
          base::DoNothing()) {
    const gfx::RectF element_bounds =
        gfx::RectF(10, 10, 100, 20) +
        active_web_contents()->GetContainerBounds().OffsetFromOrigin();
    controller.Show(element_bounds,
                    url::Origin::Create(GURL("https://issuer.com")),
                    gfx::Image(), u"user@example.com", std::move(callback),
                    base::DoNothing(), base::DoNothing());
    return BrowserElementsViews::From(browser())
        ->GetViewAs<EmailVerificationPopupViewImpl>(
            EmailVerificationPopupViewImpl::kElementId);
  }

 private:
  test::AutofillBrowserTestEnvironment autofill_test_environment_;
};

// Regression test for crbug.com/574510798: showing the EVP permission prompt
// must not steal focus from the web page or dispatch a page-observable
// `window.blur` event before the user interacts with the prompt.
IN_PROC_BROWSER_TEST_F(EmailVerificationPopupViewInteractiveUiTest,
                       ShowInactiveDoesNotFireWindowBlurOrStealDocumentFocus) {
  ASSERT_NO_FATAL_FAILURE(FocusWebContents());
  ASSERT_TRUE(content::ExecJs(
      active_web_contents(),
      "window.__blurCount = 0;"
      "window.addEventListener('blur', () => { window.__blurCount++; });"));

  EmailVerificationPopupController controller(active_web_contents());
  EmailVerificationPopupViewImpl* view = ShowPopup(controller);
  ASSERT_TRUE(view);
  ASSERT_TRUE(view->GetWidget());
  EXPECT_TRUE(view->GetWidget()->IsVisible());
  EXPECT_TRUE(view->GetWidget()->CanActivate());
  EXPECT_FALSE(view->IsActive());

  // Round-trip through the renderer to verify Blink never received focus loss.
  EXPECT_EQ(true,
            content::EvalJs(active_web_contents(), "document.hasFocus()"));
  EXPECT_EQ(0, content::EvalJs(active_web_contents(), "window.__blurCount"));

  controller.Dismiss();
}

// Verifies the bubble-focus shortcut (e.g., Alt+Shift+A) on an inactive popup:
// - Pressing it while the page has focus activates the popup and focuses
//   "Not now" instead of dismissing it.
// - Pressing it again while the popup is already active preserves focus on the
//   currently focused button ("Verify").
// - After the user clicks "Verify", the popup shows a loading spinner with no
//   enabled/focusable buttons; focusing back to the browser and invoking the
//   shortcut skips the popup instead of activating an unusable spinner.
IN_PROC_BROWSER_TEST_F(EmailVerificationPopupViewInteractiveUiTest,
                       FocusInactivePopupForAccessibilityActivatesPopup) {
  ASSERT_NO_FATAL_FAILURE(FocusWebContents());

  EmailVerificationPopupController controller(active_web_contents());
  base::test::TestFuture<AutofillClient::EmailVerificationPermissionUiStatus>
      decision_future;
  EmailVerificationPopupViewImpl* view =
      ShowPopup(controller, decision_future.GetCallback());
  ASSERT_TRUE(view);
  ASSERT_TRUE(view->GetWidget());
  EXPECT_TRUE(view->GetWidget()->IsVisible());
  EXPECT_FALSE(view->IsActive());
#if BUILDFLAG(IS_MAC)
  // Simulate Full Keyboard Access enabled on macOS so buttons are focusable.
  view->GetWidget()->GetFocusManager()->SetKeyboardAccessible(true);
#endif

  ASSERT_NO_FATAL_FAILURE(
      SendCommandAcceleratorSync(IDC_FOCUS_INACTIVE_POPUP_FOR_ACCESSIBILITY));
  ASSERT_FALSE(decision_future.IsReady());
  view = BrowserElementsViews::From(browser())
             ->GetViewAs<EmailVerificationPopupViewImpl>(
                 EmailVerificationPopupViewImpl::kElementId);
  ASSERT_TRUE(view);
  ASSERT_TRUE(view->GetWidget());
  views::test::WaitForWidgetActive(view->GetWidget(), /*active=*/true);
  EXPECT_TRUE(view->IsActive());
  EXPECT_TRUE(view->cancel_button_for_testing()->HasFocus());
  EXPECT_FALSE(decision_future.IsReady());

  BrowserFocusController* focus_controller =
      BrowserFocusController::From(browser());
  ASSERT_TRUE(focus_controller);

  // Pressing the shortcut again while already active keeps current focus.
  view->confirm_button_for_testing()->RequestFocus();
  EXPECT_TRUE(view->confirm_button_for_testing()->HasFocus());
  EXPECT_TRUE(focus_controller->ActivateFirstInactiveBubbleForAccessibility());
  EXPECT_TRUE(view->confirm_button_for_testing()->HasFocus());

  // After clicking "Verify", the popup switches to a loading spinner where both
  // buttons are non-interactive and unfocusable. Focusing back to the browser
  // and invoking the shortcut should skip the popup (return false) rather than
  // activating a spinner with nothing to focus.
  ui::MouseEvent click_event(
      ui::EventType::kMousePressed, gfx::Point(), gfx::Point(),
      ui::EventTimeForNow() + views::GetDoubleClickInterval(),
      ui::EF_LEFT_MOUSE_BUTTON, ui::EF_LEFT_MOUSE_BUTTON);
  views::test::ButtonTestApi(view->confirm_button_for_testing())
      .NotifyClick(click_event);
  ASSERT_TRUE(decision_future.IsReady());
  EXPECT_EQ(decision_future.Get(),
            AutofillClient::EmailVerificationPermissionUiStatus::kAllowed);
  ASSERT_TRUE(controller.is_loading());

  BrowserView::GetBrowserViewForBrowser(browser())->GetWidget()->Activate();
  views::test::WaitForWidgetActive(view->GetWidget(), /*active=*/false);
  EXPECT_FALSE(focus_controller->ActivateFirstInactiveBubbleForAccessibility());

  controller.Dismiss();
}

// Tests that dispatching the platform `IDC_FOCUS_NEXT_PANE` accelerator (e.g.
// `F6`) while `WebContents` is focused does not dismiss the inactive EVP popup,
// activates it, and focuses its cancel button.
IN_PROC_BROWSER_TEST_F(EmailVerificationPopupViewInteractiveUiTest,
                       RotatePaneFocusActivatesPopup) {
  ASSERT_NO_FATAL_FAILURE(FocusWebContents());

  EmailVerificationPopupController controller(active_web_contents());
  base::test::TestFuture<AutofillClient::EmailVerificationPermissionUiStatus>
      decision_future;
  EmailVerificationPopupViewImpl* view =
      ShowPopup(controller, decision_future.GetCallback());
  ASSERT_TRUE(view);
  ASSERT_TRUE(view->GetWidget());
  EXPECT_TRUE(view->GetWidget()->IsVisible());
  EXPECT_FALSE(view->IsActive());
#if BUILDFLAG(IS_MAC)
  // Simulate Full Keyboard Access enabled on macOS so buttons are focusable.
  view->GetWidget()->GetFocusManager()->SetKeyboardAccessible(true);
#endif

  ASSERT_NO_FATAL_FAILURE(SendCommandAcceleratorSync(IDC_FOCUS_NEXT_PANE));
  ASSERT_FALSE(decision_future.IsReady());
  view = BrowserElementsViews::From(browser())
             ->GetViewAs<EmailVerificationPopupViewImpl>(
                 EmailVerificationPopupViewImpl::kElementId);
  ASSERT_TRUE(view);
  ASSERT_TRUE(view->GetWidget());
  views::test::WaitForWidgetActive(view->GetWidget(), /*active=*/true);
  EXPECT_TRUE(view->IsActive());
  EXPECT_TRUE(view->cancel_button_for_testing()->HasFocus());
  EXPECT_FALSE(decision_future.IsReady());

  controller.Dismiss();
}

// Tests that pressing Escape while `WebContents` is focused dismisses the
// inactive EVP popup with `kUserAborted` even though `VKEY_ESCAPE` is a
// non-reserved browser shortcut (`IDC_CLOSE_FIND_OR_STOP`).
IN_PROC_BROWSER_TEST_F(EmailVerificationPopupViewInteractiveUiTest,
                       EscapeDismissesInactivePopup) {
  ASSERT_NO_FATAL_FAILURE(FocusWebContents());

  EmailVerificationPopupController controller(active_web_contents());
  base::test::TestFuture<AutofillClient::EmailVerificationPermissionUiStatus>
      decision_future;
  EmailVerificationPopupViewImpl* view =
      ShowPopup(controller, decision_future.GetCallback());
  ASSERT_TRUE(view);
  ASSERT_TRUE(view->GetWidget());
  EXPECT_TRUE(view->GetWidget()->IsVisible());
  EXPECT_FALSE(view->IsActive());

  ASSERT_TRUE(ui_test_utils::SendKeyPressSync(
      browser(), ui::VKEY_ESCAPE, /*control=*/false, /*shift=*/false,
      /*alt=*/false, /*command=*/false));

  ASSERT_TRUE(decision_future.Wait());
  EXPECT_EQ(decision_future.Get(),
            AutofillClient::EmailVerificationPermissionUiStatus::kUserAborted);
}

// Tests that performing a real OS-level mouse click on the "Not now" button of
// an inactive EVP popup declines the prompt rather than dismissing it as a
// focus-change abort before the click is delivered.
IN_PROC_BROWSER_TEST_F(EmailVerificationPopupViewInteractiveUiTest,
                       ClickOnInactivePopupDeclines) {
  ASSERT_NO_FATAL_FAILURE(FocusWebContents());

  EmailVerificationPopupController controller(active_web_contents());
  base::test::TestFuture<AutofillClient::EmailVerificationPermissionUiStatus>
      decision_future;
  EmailVerificationPopupViewImpl* view =
      ShowPopup(controller, decision_future.GetCallback());
  ASSERT_TRUE(view);
  ASSERT_TRUE(view->GetWidget());
  views::test::WidgetVisibleWaiter(view->GetWidget()).Wait();
  base::RunLoop flush_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, flush_loop.QuitClosure());
  flush_loop.Run();
  view = BrowserElementsViews::From(browser())
             ->GetViewAs<EmailVerificationPopupViewImpl>(
                 EmailVerificationPopupViewImpl::kElementId);
  ASSERT_TRUE(view);
  ASSERT_TRUE(view->GetWidget());
  EXPECT_TRUE(view->GetWidget()->IsVisible());
  EXPECT_FALSE(view->IsActive());

#if BUILDFLAG(IS_MAC)
  // Synthesizing an OS-level mouse click on an inactive window is flaky on Mac
  // trybots because AppKit does not reliably activate or deliver first-mouse
  // events for posted synthetic NSEvents (see
  // browser_action_interactive_uitest.cc). Activate the popup explicitly first
  // (still exercising parent resign-key and WebContents blur deferral), then
  // click "Not now" on the active window.
  view->GetWidget()->Activate();
  views::test::WaitForWidgetActive(view->GetWidget(), /*active=*/true);
  ASSERT_FALSE(decision_future.IsReady());
  view = BrowserElementsViews::From(browser())
             ->GetViewAs<EmailVerificationPopupViewImpl>(
                 EmailVerificationPopupViewImpl::kElementId);
  ASSERT_TRUE(view);
  ASSERT_TRUE(view->GetWidget());
  EXPECT_TRUE(view->IsActive());
#endif  // BUILDFLAG(IS_MAC)

  views::View* cancel_button = view->cancel_button_for_testing();
  ASSERT_TRUE(cancel_button);
  const gfx::Point center =
      ui_test_utils::GetCenterInScreenCoordinates(cancel_button);
  const gfx::NativeWindow popup_window = view->GetWidget()->GetNativeWindow();
  base::RunLoop move_loop;
  ASSERT_TRUE(ui_controls::SendMouseMoveNotifyWhenDone(
      center.x(), center.y(), move_loop.QuitClosure(), popup_window));
  move_loop.Run();
#if BUILDFLAG(IS_MAC)
  base::RunLoop click_loop;
  ASSERT_TRUE(ui_controls::SendMouseEventsNotifyWhenDone(
      ui_controls::LEFT, ui_controls::DOWN | ui_controls::UP,
      click_loop.QuitClosure(), ui_controls::kNoAccelerator, popup_window));
  click_loop.Run();
#else
  // Send press and release separately so OS activation from pressing the
  // inactive popup settles before the button-up event arrives (avoids losing
  // WM_LBUTTONUP on Windows when DOWN|UP are sent in one SendInput batch).
  base::RunLoop down_loop;
  ASSERT_TRUE(ui_controls::SendMouseEventsNotifyWhenDone(
      ui_controls::LEFT, ui_controls::DOWN, down_loop.QuitClosure(),
      ui_controls::kNoAccelerator, popup_window));
  down_loop.Run();
  base::RunLoop up_loop;
  ASSERT_TRUE(ui_controls::SendMouseEventsNotifyWhenDone(
      ui_controls::LEFT, ui_controls::UP, up_loop.QuitClosure(),
      ui_controls::kNoAccelerator, popup_window));
  up_loop.Run();
#endif  // BUILDFLAG(IS_MAC)

  ASSERT_TRUE(decision_future.Wait());
  EXPECT_EQ(decision_future.Get(),
            AutofillClient::EmailVerificationPermissionUiStatus::kDeclined);
}

// Tests that focusing browser chrome (the location bar) while `WebContents` has
// focus dismisses the inactive EVP popup with `kUserAborted`.
IN_PROC_BROWSER_TEST_F(EmailVerificationPopupViewInteractiveUiTest,
                       FocusingOmniboxDismissesInactivePopup) {
  ASSERT_NO_FATAL_FAILURE(FocusWebContents());

  EmailVerificationPopupController controller(active_web_contents());
  base::test::TestFuture<AutofillClient::EmailVerificationPermissionUiStatus>
      decision_future;
  EmailVerificationPopupViewImpl* view =
      ShowPopup(controller, decision_future.GetCallback());
  ASSERT_TRUE(view);
  ASSERT_TRUE(view->GetWidget());
  EXPECT_TRUE(view->GetWidget()->IsVisible());
  EXPECT_FALSE(view->IsActive());

  ASSERT_NO_FATAL_FAILURE(SendCommandAcceleratorSync(IDC_FOCUS_LOCATION));

  ASSERT_TRUE(decision_future.Wait());
  EXPECT_EQ(decision_future.Get(),
            AutofillClient::EmailVerificationPermissionUiStatus::kUserAborted);
}

// Tests that deactivating the browser window (e.g., switching to another
// top-level window) while `WebContents` has focus dismisses the inactive EVP
// popup with `kUserAborted`.
IN_PROC_BROWSER_TEST_F(EmailVerificationPopupViewInteractiveUiTest,
                       DeactivatingBrowserWindowDismissesInactivePopup) {
  ASSERT_NO_FATAL_FAILURE(FocusWebContents());

  EmailVerificationPopupController controller(active_web_contents());
  base::test::TestFuture<AutofillClient::EmailVerificationPermissionUiStatus>
      decision_future;
  EmailVerificationPopupViewImpl* view =
      ShowPopup(controller, decision_future.GetCallback());
  ASSERT_TRUE(view);
  ASSERT_TRUE(view->GetWidget());
  EXPECT_TRUE(view->GetWidget()->IsVisible());
  EXPECT_FALSE(view->IsActive());

  views::Widget::InitParams params(
      views::Widget::InitParams::CLIENT_OWNS_WIDGET,
      views::Widget::InitParams::TYPE_WINDOW);
  params.bounds = gfx::Rect(0, 0, 200, 200);
  views::Widget other_widget;
  other_widget.Init(std::move(params));
  other_widget.Show();
  other_widget.Activate();
  views::test::WaitForWidgetActive(
      BrowserView::GetBrowserViewForBrowser(browser())->GetWidget(),
      /*active=*/false);

  ASSERT_TRUE(decision_future.Wait());
  EXPECT_EQ(decision_future.Get(),
            AutofillClient::EmailVerificationPermissionUiStatus::kUserAborted);
}

}  // namespace
}  // namespace autofill
