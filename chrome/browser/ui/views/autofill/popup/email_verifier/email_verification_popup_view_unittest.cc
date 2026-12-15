// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/autofill/email_verifier/email_verification_popup_view.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/memory/weak_ptr.h"
#include "base/run_loop.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/mock_callback.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/ui/autofill/email_verifier/email_verification_popup_controller.h"
#include "chrome/browser/ui/focus/browser_focus_controller.h"
#include "chrome/browser/ui/views/autofill/popup/email_verifier/email_verification_popup_view_impl.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/views/chrome_views_test_base.h"
#include "components/autofill/core/browser/foundations/autofill_client.h"
#include "components/strings/grit/components_strings.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/models/image_model.h"
#include "ui/color/color_id.h"
#include "ui/events/base_event_utils.h"
#include "ui/events/event.h"
#include "ui/events/event_constants.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/events/test/event_generator.h"
#include "ui/events/types/event_type.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/image/image.h"
#include "ui/gfx/image/image_skia.h"
#include "ui/gfx/image/image_skia_rep.h"
#include "ui/gfx/image/image_unittest_util.h"
#include "ui/views/accessibility/ax_update_notifier.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/controls/button/md_text_button.h"
#include "ui/views/controls/image_view.h"
#include "ui/views/controls/link.h"
#include "ui/views/controls/styled_label.h"
#include "ui/views/controls/throbber.h"
#include "ui/views/controls/webview/webview.h"
#include "ui/views/focus/native_view_focus_manager.h"
#include "ui/views/metrics.h"
#include "ui/views/test/ax_event_counter.h"
#include "ui/views/test/button_test_api.h"
#include "ui/views/test/widget_test.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_utils.h"
#include "url/gurl.h"
#include "url/origin.h"

#if defined(USE_AURA)
#include "ui/aura/window.h"
#endif

#if BUILDFLAG(IS_MAC)
#include "ui/views/test/mock_activation_controller.h"
#endif

namespace autofill {
namespace {

using EmailVerificationPermissionUiStatus =
    AutofillClient::EmailVerificationPermissionUiStatus;

// An `EmailVerificationPopupController::ViewFactoryForTesting` that shows a
// real popup view in `parent_widget` and stores it in `view_out`. If
// `decision_callback_out` is non-null, the controller's decision callback is
// stored there instead of being passed to the view, so that tests can confirm
// the popup directly.
base::WeakPtr<EmailVerificationPopupView> ShowPopupViewForTesting(
    views::Widget* parent_widget,
    base::WeakPtr<EmailVerificationPopupViewImpl>* view_out,
    base::OnceCallback<void(bool)>* decision_callback_out,
    base::WeakPtr<EmailVerificationPopupController> controller,
    views::Widget* /*web_contents_widget*/,
    const url::Origin& issuer_origin,
    const gfx::Image& issuer_logo,
    const std::u16string& email,
    base::OnceCallback<void(bool)> decision_callback,
    base::RepeatingClosure on_settings_link_clicked) {
  if (decision_callback_out) {
    *decision_callback_out = std::move(decision_callback);
    decision_callback = base::DoNothing();
  }
  *view_out = EmailVerificationPopupViewImpl::Show(
      controller, parent_widget, issuer_origin, issuer_logo, email,
      std::move(decision_callback), std::move(on_settings_link_clicked));
  return *view_out;
}

class EmailVerificationPopupViewTest : public ChromeViewsTestBase {
 public:
  EmailVerificationPopupViewTest() = default;
  ~EmailVerificationPopupViewTest() override = default;

  void SetUp() override {
    ChromeViewsTestBase::SetUp();
#if BUILDFLAG(IS_MAC)
    // Isolate widget activation in unit tests from real AppKit/WindowServer
    // notifications (such as async NSWindowDidBecomeKeyNotification for
    // kSecuritySurface popups on macOS 26 when pumping the run loop).
    mock_activation_controller_.emplace();
#endif
    test_web_contents_ =
        content::WebContentsTester::CreateTestWebContents(&profile_, nullptr);

    // Create a widget to host the parent widget.
    widget_ = CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
    auto* web_view =
        widget_->SetContentsView(std::make_unique<views::WebView>(&profile_));
    web_view->SetWebContents(test_web_contents_.get());
    widget_->Show();
  }

  void TearDown() override {
    widget_.reset();
#if BUILDFLAG(IS_MAC)
    mock_activation_controller_.reset();
#endif
    test_web_contents_.reset();
    ChromeViewsTestBase::TearDown();
  }

  content::WebContents* web_contents() { return test_web_contents_.get(); }

  void FlushPostedTasks() {
    base::RunLoop run_loop;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }

  // Shows a real popup view through `controller` with element bounds inside the
  // test `WebContents` so bounds validation succeeds on every platform.
  base::WeakPtr<EmailVerificationPopupViewImpl> ShowPopup(
      EmailVerificationPopupController& controller,
      base::OnceCallback<
          void(AutofillClient::EmailVerificationPermissionUiStatus)> callback =
          base::DoNothing(),
      base::RepeatingClosure on_settings_link_clicked = base::DoNothing(),
      const url::Origin& issuer_origin =
          url::Origin::Create(GURL("https://issuer.com"))) {
    base::WeakPtr<EmailVerificationPopupViewImpl> view;
    controller.set_view_factory_for_testing(
        base::BindRepeating(&ShowPopupViewForTesting, widget_.get(), &view,
                            /*decision_callback_out=*/nullptr));
    controller.Show(gfx::RectF(10, 10, 100, 20) +
                        web_contents()->GetContainerBounds().OffsetFromOrigin(),
                    issuer_origin, gfx::Image(), u"user@example.com",
                    std::move(callback), base::DoNothing(),
                    std::move(on_settings_link_clicked));
    controller.set_view_factory_for_testing(base::NullCallback());
    return view;
  }

 protected:
  content::RenderViewHostTestEnabler test_render_host_factories_;
  TestingProfile profile_;
#if BUILDFLAG(IS_MAC)
  std::optional<views::test::MockActivationController>
      mock_activation_controller_;
#endif
  std::unique_ptr<content::WebContents> test_web_contents_;
  std::unique_ptr<views::Widget> widget_;
};

// Verifies that showing the popup inactive leaves no button focused on show
// (preventing unexpected focus shifts and UI keyjacking), while
// `GetInitiallyFocusedView()` targets the safe cancel button when enabled and
// returns nullptr in the loading state.
TEST_F(EmailVerificationPopupViewTest, NoInitialButtonFocus) {
  EmailVerificationPopupController controller(web_contents());
  base::WeakPtr<EmailVerificationPopupViewImpl> view = ShowPopup(controller);
  ASSERT_TRUE(view);
  ASSERT_TRUE(view->GetWidget());
  EXPECT_TRUE(view->GetWidget()->IsVisible());
  EXPECT_FALSE(view->IsActive());

  views::MdTextButton* cancel_button = views::AsViewClass<views::MdTextButton>(
      view->GetViewByID(static_cast<int>(
          EmailVerificationPopupViewImpl::PopupViewId::kCancelButton)));
  ASSERT_THAT(cancel_button, testing::NotNull());

  views::MdTextButton* confirm_button = views::AsViewClass<views::MdTextButton>(
      view->GetViewByID(static_cast<int>(
          EmailVerificationPopupViewImpl::PopupViewId::kConfirmButton)));
  ASSERT_THAT(confirm_button, testing::NotNull());

  EXPECT_FALSE(cancel_button->HasFocus());
  EXPECT_FALSE(confirm_button->HasFocus());
  EXPECT_EQ(view->GetInitiallyFocusedView(), cancel_button);

  view->ShowLoadingState();
  EXPECT_EQ(view->GetInitiallyFocusedView(), nullptr);

  view->GetWidget()->CloseNow();
}

// Tests that ShowLoadingState() transitions the confirm button into its loading
// state with an active spinner, disables the cancel button, and keeps the
// confirm button's size and color while hiding its text.
TEST_F(EmailVerificationPopupViewTest, ShowLoadingStateRealView) {
  EmailVerificationPopupController controller(web_contents());
  base::WeakPtr<EmailVerificationPopupViewImpl> view = ShowPopup(controller);

  ASSERT_TRUE(view);
  ASSERT_TRUE(view->confirm_button_for_testing());
  ASSERT_TRUE(view->cancel_button_for_testing());
  EXPECT_TRUE(view->confirm_button_for_testing()->GetEnabled());
  EXPECT_TRUE(view->cancel_button_for_testing()->GetEnabled());
  EXPECT_EQ(view->throbber_for_testing(), nullptr);

  const gfx::Size confirm_button_size =
      view->confirm_button_for_testing()->GetPreferredSize();

  view->ShowLoadingState();

  // The confirm button keeps its size and prominent color; only its label is
  // swapped out for the spinner.
  EXPECT_TRUE(view->confirm_button_for_testing()->GetEnabled());
  EXPECT_EQ(view->confirm_button_for_testing()->GetPreferredSize(),
            confirm_button_size);
  EXPECT_TRUE(view->confirm_button_for_testing()->GetText().empty());
  EXPECT_EQ(
      view->confirm_button_for_testing()
          ->GetViewAccessibility()
          .GetCachedName(),
      l10n_util::GetStringUTF16(IDS_AUTOFILL_EMAIL_VERIFIER_PROMPT_VERIFY));
  EXPECT_FALSE(view->cancel_button_for_testing()->GetEnabled());
  ASSERT_TRUE(view->throbber_for_testing());
  EXPECT_TRUE(view->throbber_for_testing()->GetVisible());
  EXPECT_EQ(view->throbber_for_testing()->GetColorId(),
            ui::kColorButtonForegroundProminent);

  view->GetWidget()->CloseNow();
}

// Regression test for crbug.com/574510798: right after showing the popup
// (`view`), the popup must be visible and activatable (so explicit clicks or
// keyboard shortcuts can activate it) but inactive, while the parent browser
// window (`widget_`) remains active.
TEST_F(EmailVerificationPopupViewTest,
       ShowDoesNotActivatePopupOrStealParentFocus) {
  ASSERT_TRUE(widget_->IsActive());

  EmailVerificationPopupController controller(web_contents());
  base::WeakPtr<EmailVerificationPopupViewImpl> view = ShowPopup(controller);

  ASSERT_TRUE(view);
  ASSERT_TRUE(view->GetWidget());
  EXPECT_TRUE(view->GetWidget()->IsVisible());
  EXPECT_TRUE(view->GetWidget()->CanActivate());
  EXPECT_FALSE(view->IsActive());
  EXPECT_TRUE(widget_->IsActive());

  view->GetWidget()->CloseNow();
}

// If the user switched to another window before the async EVP check finished,
// showing the popup inactive should immediately abort instead of floating over
// other apps.
TEST_F(EmailVerificationPopupViewTest,
       ShowInactiveAbortsWhenParentWindowIsInactive) {
  std::unique_ptr<views::Widget> other_widget =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  other_widget->Show();
  other_widget->Activate();
  ASSERT_FALSE(widget_->IsActive());

  EmailVerificationPopupController controller(web_contents());
  base::test::TestFuture<AutofillClient::EmailVerificationPermissionUiStatus>
      decision_future;
  base::WeakPtr<EmailVerificationPopupViewImpl> view =
      ShowPopup(controller, decision_future.GetCallback());

  EXPECT_FALSE(view);
  ASSERT_TRUE(decision_future.IsReady());
  EXPECT_EQ(decision_future.Get(),
            AutofillClient::EmailVerificationPermissionUiStatus::kUserAborted);
  FlushPostedTasks();
}

// Simulates clicking the inactive popup via the native-focus-lost signal (e.g.,
// Windows/macOS): native focus clears right before the popup activates. The
// popup should stay open so the click succeeds.
TEST_F(EmailVerificationPopupViewTest,
       ParentBlurBeforePopupActivationDoesNotDismiss) {
  EmailVerificationPopupController controller(web_contents());
  base::test::TestFuture<AutofillClient::EmailVerificationPermissionUiStatus>
      decision_future;
  base::WeakPtr<EmailVerificationPopupViewImpl> view =
      ShowPopup(controller, decision_future.GetCallback());

  ASSERT_TRUE(view);
  ASSERT_TRUE(view->GetWidget());
  EXPECT_TRUE(view->GetWidget()->IsVisible());
  ASSERT_FALSE(view->IsActive());

  // Simulate the parent window blurring right before OS activation reaches the
  // popup widget.
  views::NativeViewFocusManager::GetInstance()->OnNativeFocusChanged(
      gfx::NativeView());
  ASSERT_TRUE(view);
  ASSERT_TRUE(view->GetWidget());
  EXPECT_TRUE(view->GetWidget()->IsVisible());
  EXPECT_FALSE(decision_future.IsReady());

  view->GetWidget()->Activate();
  FlushPostedTasks();

  ASSERT_TRUE(view);
  ASSERT_TRUE(view->GetWidget());
  EXPECT_TRUE(view->GetWidget()->IsVisible());
  EXPECT_TRUE(view->IsActive());
  EXPECT_FALSE(decision_future.IsReady());

  view->GetWidget()->CloseNow();
}

// Simulates switching to another app via the native-focus-lost signal (e.g.,
// Windows/macOS): native focus clears and the popup never activates. The popup
// should close as aborted instead of staying open over other apps.
TEST_F(EmailVerificationPopupViewTest,
       ParentBlurWithoutPopupActivationDismisses) {
  EmailVerificationPopupController controller(web_contents());
  base::test::TestFuture<AutofillClient::EmailVerificationPermissionUiStatus>
      decision_future;
  base::WeakPtr<EmailVerificationPopupViewImpl> view =
      ShowPopup(controller, decision_future.GetCallback());

  ASSERT_TRUE(view);
  ASSERT_TRUE(view->GetWidget());
  EXPECT_TRUE(view->GetWidget()->IsVisible());
  ASSERT_FALSE(view->IsActive());

  views::test::WidgetDestroyedWaiter destroyed_waiter(view->GetWidget());
  views::NativeViewFocusManager::GetInstance()->OnNativeFocusChanged(
      gfx::NativeView());
  FlushPostedTasks();

  ASSERT_TRUE(decision_future.IsReady());
  EXPECT_EQ(decision_future.Get(),
            AutofillClient::EmailVerificationPermissionUiStatus::kUserAborted);
  destroyed_waiter.Wait();
  EXPECT_FALSE(view);
}

// Simulates switching to another app via the parent window deactivation signal
// (on Aura, Alt+Tabbing away while the web page has focus deactivates the
// browser window without firing native-focus-lost). Because the popup never
// activates, it should close as aborted.
TEST_F(EmailVerificationPopupViewTest,
       ParentWidgetDeactivationWithoutPopupActivationDismisses) {
  ASSERT_TRUE(widget_->IsActive());

  EmailVerificationPopupController controller(web_contents());
  base::test::TestFuture<AutofillClient::EmailVerificationPermissionUiStatus>
      decision_future;
  base::WeakPtr<EmailVerificationPopupViewImpl> view =
      ShowPopup(controller, decision_future.GetCallback());

  ASSERT_TRUE(view);
  ASSERT_TRUE(view->GetWidget());
  EXPECT_TRUE(view->GetWidget()->IsVisible());
  ASSERT_FALSE(view->IsActive());

  views::test::WidgetDestroyedWaiter destroyed_waiter(view->GetWidget());
  std::unique_ptr<views::Widget> other_widget =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  other_widget->Show();
  other_widget->Activate();

  ASSERT_TRUE(decision_future.Wait());
  EXPECT_EQ(decision_future.Get(),
            AutofillClient::EmailVerificationPermissionUiStatus::kUserAborted);
  destroyed_waiter.Wait();
  EXPECT_FALSE(view);
}

// Simulates clicking the inactive popup via the parent window deactivation
// signal: the browser window deactivates right before the popup activates. The
// popup should stay open and become active.
TEST_F(EmailVerificationPopupViewTest,
       ParentWidgetDeactivationBeforePopupActivationDoesNotDismiss) {
  ASSERT_TRUE(widget_->IsActive());

  EmailVerificationPopupController controller(web_contents());
  base::test::TestFuture<AutofillClient::EmailVerificationPermissionUiStatus>
      decision_future;
  base::WeakPtr<EmailVerificationPopupViewImpl> view =
      ShowPopup(controller, decision_future.GetCallback());

  ASSERT_TRUE(view);
  ASSERT_TRUE(view->GetWidget());
  EXPECT_TRUE(view->GetWidget()->IsVisible());
  ASSERT_FALSE(view->IsActive());

  static_cast<views::WidgetObserver*>(view.get())
      ->OnWidgetActivationChanged(widget_.get(), /*active=*/false);
  ASSERT_TRUE(view);
  ASSERT_TRUE(view->GetWidget());
  EXPECT_FALSE(decision_future.IsReady());

  view->GetWidget()->Activate();
  FlushPostedTasks();

  ASSERT_TRUE(view);
  ASSERT_TRUE(view->GetWidget());
  EXPECT_TRUE(view->GetWidget()->IsVisible());
  EXPECT_TRUE(view->IsActive());
  EXPECT_FALSE(decision_future.IsReady());

  view->GetWidget()->CloseNow();
}

// Tests that `IsActive()` reports whether the popup's widget is active. The
// popup opens inactive, becomes active when activated explicitly, and loses
// activation when another widget is activated.
TEST_F(EmailVerificationPopupViewTest, IsActiveReflectsWidgetActivation) {
  EmailVerificationPopupController controller(web_contents());
  base::WeakPtr<EmailVerificationPopupViewImpl> view;
  base::OnceCallback<void(bool)> decision_callback;
  controller.set_view_factory_for_testing(base::BindRepeating(
      &ShowPopupViewForTesting, widget_.get(), &view, &decision_callback));
  // The popup closes right away if the element it's anchored to is outside of
  // the web contents, which isn't at the screen origin on every platform.
  controller.Show(gfx::RectF(10, 10, 100, 20) +
                      web_contents()->GetContainerBounds().OffsetFromOrigin(),
                  url::Origin::Create(GURL("https://issuer.com")), gfx::Image(),
                  u"user@example.com", base::DoNothing(), base::DoNothing(),
                  base::DoNothing());
  ASSERT_TRUE(view);
  EXPECT_FALSE(view->IsActive());

  view->GetWidget()->Activate();
  EXPECT_TRUE(view->IsActive());

  // Confirm the popup so that it enters the loading state, in which it stays
  // open when it loses focus.
  std::move(decision_callback).Run(/*confirmed=*/true);
  ASSERT_TRUE(controller.is_loading());

  widget_->Activate();
  ASSERT_TRUE(view);
  EXPECT_FALSE(view->IsActive());

  view->GetWidget()->CloseNow();
}

// Tests that Esc dismisses an activated popup without declining it. Once the
// popup takes focus (e.g. via click or keyboard focus shortcut), it handles Esc
// itself rather than relying on the platform to forward the key to the browser
// window, which Mac doesn't do.
TEST_F(EmailVerificationPopupViewTest, EscapeDismissesPopup) {
  EmailVerificationPopupController controller(web_contents());
  base::WeakPtr<EmailVerificationPopupViewImpl> view;
  controller.set_view_factory_for_testing(
      base::BindRepeating(&ShowPopupViewForTesting, widget_.get(), &view,
                          /*decision_callback_out=*/nullptr));
  base::test::TestFuture<EmailVerificationPermissionUiStatus> status;
  controller.Show(gfx::RectF(10, 10, 100, 20) +
                      web_contents()->GetContainerBounds().OffsetFromOrigin(),
                  url::Origin::Create(GURL("https://issuer.com")), gfx::Image(),
                  u"user@example.com", status.GetCallback(), base::DoNothing(),
                  base::DoNothing());
  ASSERT_TRUE(view);
  view->GetWidget()->Activate();
#if defined(USE_AURA)
  // On Aura unit tests with TestActivationClient, Activate() alone does not
  // focus the native window, so EventGenerator would send key events to the
  // parent window instead of the popup.
  view->GetWidget()->GetNativeView()->Focus();
#endif
  ASSERT_TRUE(view->IsActive());
  views::test::WidgetDestroyedWaiter popup_destroyed(view->GetWidget());

  ui::test::EventGenerator generator(GetRootWindow(view->GetWidget()));
  generator.PressKey(ui::VKEY_ESCAPE, ui::EF_NONE);

  EXPECT_EQ(status.Get(), EmailVerificationPermissionUiStatus::kUserAborted);
  // The popup's widget closes asynchronously. Wait for it, so that it doesn't
  // outlive its parent widget.
  popup_destroyed.Wait();
}

// Tests that Esc doesn't dismiss the popup while it's loading, like the other
// dismissals, so that the verification in progress keeps its spinner.
TEST_F(EmailVerificationPopupViewTest, EscapeIgnoredWhileLoading) {
  EmailVerificationPopupController controller(web_contents());
  base::WeakPtr<EmailVerificationPopupViewImpl> view;
  base::OnceCallback<void(bool)> decision_callback;
  controller.set_view_factory_for_testing(base::BindRepeating(
      &ShowPopupViewForTesting, widget_.get(), &view, &decision_callback));
  controller.Show(gfx::RectF(10, 10, 100, 20) +
                      web_contents()->GetContainerBounds().OffsetFromOrigin(),
                  url::Origin::Create(GURL("https://issuer.com")), gfx::Image(),
                  u"user@example.com", base::DoNothing(), base::DoNothing(),
                  base::DoNothing());
  ASSERT_TRUE(view);
  view->GetWidget()->Activate();
#if defined(USE_AURA)
  view->GetWidget()->GetNativeView()->Focus();
#endif
  std::move(decision_callback).Run(/*confirmed=*/true);
  ASSERT_TRUE(controller.is_loading());
  ASSERT_TRUE(view->IsActive());

  ui::test::EventGenerator generator(GetRootWindow(view->GetWidget()));
  generator.PressKey(ui::VKEY_ESCAPE, ui::EF_NONE);

  ASSERT_TRUE(view);
  EXPECT_TRUE(controller.is_loading());

  view->GetWidget()->CloseNow();
}

// Because the popup opens inactive, assistive technologies and keyboard-focus
// shortcuts will not discover it automatically. Verifies the plumbing that
// makes the inactive popup discoverable:
// - `kFocusInactivePopupForAccessibilityKey` opt-in for Alt+Shift+A / F6,
// - alert role, title, and shortcut-hint description, and
// - firing an alert accessibility event on show.
TEST_F(EmailVerificationPopupViewTest, AccessibleMetadataAndAlertEventOnShow) {
  views::test::AXEventCounter counter(views::AXUpdateNotifier::Get());
  EmailVerificationPopupController controller(web_contents());
  base::WeakPtr<EmailVerificationPopupViewImpl> view = ShowPopup(controller);

  ASSERT_TRUE(view);
  ASSERT_TRUE(view->GetWidget());
  EXPECT_TRUE(view->GetWidget()->IsVisible());
  EXPECT_TRUE(
      view->GetWidget()->GetProperty(kFocusInactivePopupForAccessibilityKey));
  EXPECT_EQ(view->GetProperty(views::kElementIdentifierKey),
            EmailVerificationPopupViewImpl::kElementId);

  views::View* root_view = view->GetWidget()->GetRootView();
  ASSERT_TRUE(root_view);
  ax::mojom::Role expected_role = ax::mojom::Role::kAlertDialog;
  if constexpr (BUILDFLAG(IS_WIN)) {
    expected_role = ax::mojom::Role::kAlert;
  }
  EXPECT_EQ(root_view->GetViewAccessibility().GetCachedRole(), expected_role);
  EXPECT_EQ(
      root_view->GetViewAccessibility().GetCachedName(),
      l10n_util::GetStringUTF16(IDS_AUTOFILL_EMAIL_VERIFIER_PROMPT_TITLE));
  EXPECT_EQ(root_view->GetViewAccessibility().GetCachedDescription(),
            l10n_util::GetStringUTF16(IDS_SHOW_BUBBLE_INACTIVE_DESCRIPTION));
  EXPECT_EQ(counter.GetCount(ax::mojom::Event::kAlert, root_view), 1);

  view->GetWidget()->CloseNow();
}

// Tests that clicking "Not now" on an inactive popup declines via the
// controller.
TEST_F(EmailVerificationPopupViewTest, ClickCancelOnInactivePopupDeclines) {
  EmailVerificationPopupController controller(web_contents());
  base::test::TestFuture<AutofillClient::EmailVerificationPermissionUiStatus>
      decision_future;
  base::WeakPtr<EmailVerificationPopupViewImpl> view =
      ShowPopup(controller, decision_future.GetCallback());

  ASSERT_TRUE(view);
  ASSERT_TRUE(view->GetWidget());
  EXPECT_TRUE(view->GetWidget()->IsVisible());
  ASSERT_FALSE(view->IsActive());
  ASSERT_TRUE(view->cancel_button_for_testing());

  views::test::WidgetDestroyedWaiter destroyed_waiter(view->GetWidget());
  ui::MouseEvent click_event(ui::EventType::kMousePressed, gfx::Point(),
                             gfx::Point(), ui::EventTimeForNow(),
                             ui::EF_LEFT_MOUSE_BUTTON,
                             ui::EF_LEFT_MOUSE_BUTTON);
  views::test::ButtonTestApi(view->cancel_button_for_testing())
      .NotifyClick(click_event);

  ASSERT_TRUE(decision_future.IsReady());
  EXPECT_EQ(decision_future.Get(),
            AutofillClient::EmailVerificationPermissionUiStatus::kDeclined);
  destroyed_waiter.Wait();
  EXPECT_FALSE(view);
}

// Tests that clicking "Verify" on an inactive popup after the input protection
// interval confirms via the controller and enters the loading state.
TEST_F(EmailVerificationPopupViewTest, ClickConfirmOnInactivePopupConfirms) {
  EmailVerificationPopupController controller(web_contents());
  base::test::TestFuture<AutofillClient::EmailVerificationPermissionUiStatus>
      decision_future;
  base::WeakPtr<EmailVerificationPopupViewImpl> view =
      ShowPopup(controller, decision_future.GetCallback());

  ASSERT_TRUE(view);
  ASSERT_TRUE(view->GetWidget());
  EXPECT_TRUE(view->GetWidget()->IsVisible());
  ASSERT_FALSE(view->IsActive());
  ASSERT_TRUE(view->confirm_button_for_testing());

  // Use a timestamp past the input-event activation protector cooldown.
  ui::MouseEvent click_event(
      ui::EventType::kMousePressed, gfx::Point(), gfx::Point(),
      ui::EventTimeForNow() + views::GetDoubleClickInterval(),
      ui::EF_LEFT_MOUSE_BUTTON, ui::EF_LEFT_MOUSE_BUTTON);
  views::test::ButtonTestApi(view->confirm_button_for_testing())
      .NotifyClick(click_event);

  ASSERT_TRUE(decision_future.IsReady());
  EXPECT_EQ(decision_future.Get(),
            AutofillClient::EmailVerificationPermissionUiStatus::kAllowed);
  EXPECT_TRUE(controller.is_loading());

  view->GetWidget()->CloseNow();
}

// Tests that the issuer logo is shown in the 20 DIP headline icon, and that a
// 40px logo provides a full-resolution 2x representation instead of being
// upscaled from 1x.
TEST_F(EmailVerificationPopupViewTest, ShowsIssuerLogo) {
  auto controller =
      std::make_unique<EmailVerificationPopupController>(web_contents());
  auto view = std::make_unique<EmailVerificationPopupViewImpl>(
      controller->GetWeakPtr(), widget_.get(),
      url::Origin::Create(GURL("https://accounts.issuer.com")),
      gfx::test::CreateImage(40, 40), u"user@example.com", base::DoNothing(),
      base::DoNothing());

  ASSERT_TRUE(view->icon_view_for_testing());
  const ui::ImageModel& image_model =
      view->icon_view_for_testing()->GetImageModel();
  ASSERT_TRUE(image_model.IsImage());
  EXPECT_EQ(image_model.Size(), gfx::Size(20, 20));
  const gfx::ImageSkia image = image_model.GetImage().AsImageSkia();
  EXPECT_EQ(image.GetRepresentation(1.0f).pixel_size(), gfx::Size(20, 20));
  EXPECT_EQ(image.GetRepresentation(2.0f).pixel_size(), gfx::Size(40, 40));
}

// Tests that the generic email icon is shown if the issuer has no logo.
TEST_F(EmailVerificationPopupViewTest, ShowsGenericIconWithoutLogo) {
  auto controller =
      std::make_unique<EmailVerificationPopupController>(web_contents());
  auto view = std::make_unique<EmailVerificationPopupViewImpl>(
      controller->GetWeakPtr(), widget_.get(),
      url::Origin::Create(GURL("https://accounts.issuer.com")), gfx::Image(),
      u"user@example.com", base::DoNothing(), base::DoNothing());

  ASSERT_TRUE(view->icon_view_for_testing());
  EXPECT_TRUE(view->icon_view_for_testing()->GetImageModel().IsVectorIcon());
}

// Tests that a non-square logo is not shown, since it would be distorted.
TEST_F(EmailVerificationPopupViewTest, ShowsGenericIconForNonSquareLogo) {
  auto controller =
      std::make_unique<EmailVerificationPopupController>(web_contents());
  auto view = std::make_unique<EmailVerificationPopupViewImpl>(
      controller->GetWeakPtr(), widget_.get(),
      url::Origin::Create(GURL("https://accounts.issuer.com")),
      gfx::test::CreateImage(40, 20), u"user@example.com", base::DoNothing(),
      base::DoNothing());

  ASSERT_TRUE(view->icon_view_for_testing());
  EXPECT_TRUE(view->icon_view_for_testing()->GetImageModel().IsVectorIcon());
}

// Tests that a square logo smaller than the 20 DIP headline icon is not shown,
// since it would be upscaled.
TEST_F(EmailVerificationPopupViewTest, ShowsGenericIconForUndersizedLogo) {
  auto controller =
      std::make_unique<EmailVerificationPopupController>(web_contents());
  auto view = std::make_unique<EmailVerificationPopupViewImpl>(
      controller->GetWeakPtr(), widget_.get(),
      url::Origin::Create(GURL("https://accounts.issuer.com")),
      gfx::test::CreateImage(16, 16), u"user@example.com", base::DoNothing(),
      base::DoNothing());

  ASSERT_TRUE(view->icon_view_for_testing());
  EXPECT_TRUE(view->icon_view_for_testing()->GetImageModel().IsVectorIcon());
}

// Tests that a logo larger than the 1024 px limit is not shown, since it would
// be resized on the UI thread and kept in memory.
TEST_F(EmailVerificationPopupViewTest, ShowsGenericIconForOversizedLogo) {
  auto controller =
      std::make_unique<EmailVerificationPopupController>(web_contents());
  auto view = std::make_unique<EmailVerificationPopupViewImpl>(
      controller->GetWeakPtr(), widget_.get(),
      url::Origin::Create(GURL("https://accounts.issuer.com")),
      gfx::test::CreateImage(1025, 1025), u"user@example.com",
      base::DoNothing(), base::DoNothing());

  ASSERT_TRUE(view->icon_view_for_testing());
  EXPECT_TRUE(view->icon_view_for_testing()->GetImageModel().IsVectorIcon());
}

// Tests that a logo of exactly the 20 DIP headline icon size is tagged as a 1x
// representation instead of an unscaled one, so that a HiDPI display resamples
// it instead of painting the 1x bitmap as is.
TEST_F(EmailVerificationPopupViewTest, IconSizedIssuerLogoIsNotUnscaled) {
  auto controller =
      std::make_unique<EmailVerificationPopupController>(web_contents());
  auto view = std::make_unique<EmailVerificationPopupViewImpl>(
      controller->GetWeakPtr(), widget_.get(),
      url::Origin::Create(GURL("https://accounts.issuer.com")),
      gfx::test::CreateImage(20, 20), u"user@example.com", base::DoNothing(),
      base::DoNothing());

  ASSERT_TRUE(view->icon_view_for_testing());
  const ui::ImageModel& image_model =
      view->icon_view_for_testing()->GetImageModel();
  ASSERT_TRUE(image_model.IsImage());
  EXPECT_FALSE(
      image_model.GetImage().AsImageSkia().GetRepresentation(2.0f).unscaled());
}

// Tests that the description renders the formatted prompt body with a clickable
// settings link that invokes the callback.
TEST_F(EmailVerificationPopupViewTest,
       FormatsDescriptionWithSettingsLinkAndInvokesCallback) {
  EmailVerificationPopupController controller(web_contents());
  base::MockCallback<base::RepeatingClosure> on_settings_link_clicked;
  base::WeakPtr<EmailVerificationPopupViewImpl> view =
      ShowPopup(controller, base::DoNothing(), on_settings_link_clicked.Get(),
                url::Origin::Create(GURL("https://accounts.issuer.com")));
  ASSERT_TRUE(view);

  views::StyledLabel* description_label = view->description_label_for_testing();
  ASSERT_NE(description_label, nullptr);
  const std::u16string link_text = l10n_util::GetStringUTF16(
      IDS_AUTOFILL_EMAIL_VERIFIER_PROMPT_SETTINGS_LINK);
  EXPECT_EQ(description_label->GetText(),
            l10n_util::GetStringFUTF16(IDS_AUTOFILL_EMAIL_VERIFIER_PROMPT_BODY,
                                       u"issuer.com", u"user@example.com",
                                       link_text));
  EXPECT_TRUE(description_label->GetViewAccessibility().GetIsIgnored());

  views::Link* link_view = description_label->GetFirstLinkForTesting();
  ASSERT_NE(link_view, nullptr);
  EXPECT_FALSE(link_view->GetViewAccessibility().GetIsIgnored());
  EXPECT_EQ(link_view->GetViewAccessibility().GetCachedName(), link_text);

  // Events arriving within the input activation protection cooldown immediately
  // after Show() are ignored.
  EXPECT_CALL(on_settings_link_clicked, Run).Times(0);
  link_view->OnKeyPressed(ui::KeyEvent(ui::EventType::kKeyPressed,
                                       ui::VKEY_SPACE, ui::EF_NONE,
                                       base::TimeTicks::Now()));
  testing::Mock::VerifyAndClearExpectations(&on_settings_link_clicked);

  // Events after the cooldown invoke the callback.
  EXPECT_CALL(on_settings_link_clicked, Run);
  link_view->OnKeyPressed(
      ui::KeyEvent(ui::EventType::kKeyPressed, ui::VKEY_SPACE, ui::EF_NONE,
                   base::TimeTicks::Now() + views::GetDoubleClickInterval()));

  view->GetWidget()->CloseNow();
}

}  // namespace
}  // namespace autofill
