// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <optional>
#include <utility>

#include "base/test/bind.h"
#include "base/test/gmock_expected_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "build/build_config.h"
#include "chrome/browser/picture_in_picture/picture_in_picture_occlusion_tracker.h"
#include "chrome/browser/picture_in_picture/picture_in_picture_window_manager.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/views/payments/secure_payment_confirmation_browsertest_base.h"
#include "components/payments/content/secure_payment_confirmation_controller.h"
#include "components/payments/core/payment_request_metrics.h"
#include "components/strings/grit/components_strings.h"
#include "components/tabs/public/tab_interface.h"
#include "components/web_modal/web_contents_modal_dialog_manager.h"
#include "content/public/test/browser_test.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/base_window.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/mojom/ui_base_types.mojom-shared.h"
#include "ui/base/ui_base_types.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/views/test/widget_test.h"
#include "ui/views/view.h"
#include "ui/views/widget/any_widget_observer.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_delegate.h"

#if BUILDFLAG(IS_OZONE)
#include "ui/ozone/public/ozone_platform.h"
#endif

namespace payments {
namespace {

using SecurePaymentConfirmationPictureInPictureOcclusionTest =
    SecurePaymentConfirmationBrowserTestBase;

IN_PROC_BROWSER_TEST_F(SecurePaymentConfirmationPictureInPictureOcclusionTest,
                       OcclusionClosesDialog) {
  base::HistogramTester histogram_tester;

  NavigateTo("/secure_payment_confirmation.html");
  ASSERT_TRUE(CreateSpcCredential());
  ASSERT_TRUE(CreateSpcRequest());
  ASSERT_OK_AND_ASSIGN(views::Widget * spc_widget, ShowSpcDialog());
  views::test::WidgetDestroyedWaiter destroyed_waiter(spc_widget);

  PictureInPictureWindowManager::GetInstance()
      ->GetOcclusionTracker()
      ->SetWidgetOcclusionStateForTesting(spc_widget, /*occluded=*/true);
  EXPECT_FALSE(spc_widget->widget_delegate()->GetContentsView()->GetEnabled());
  destroyed_waiter.Wait();
  WaitForAllPaymentRequestsDestroyed();

  content::WebContents* payment_tab = GetActiveWebContents();
  EXPECT_FALSE(
      web_modal::WebContentsModalDialogManager::FromWebContents(payment_tab)
          ->IsDialogActive());
  EXPECT_TRUE(
      tabs::TabInterface::GetFromContents(payment_tab)->CanShowModalUI());
  histogram_tester.ExpectUniqueSample("PaymentRequest.Outcome",
                                      PaymentRequestOutcome::kAbortedByUser, 1);
  histogram_tester.ExpectUniqueSample(
      "PaymentRequest.SecurePaymentConfirmation.Transaction.Outcome",
      SecurePaymentRequestOutcome::kCancel, 1);
}

IN_PROC_BROWSER_TEST_F(SecurePaymentConfirmationPictureInPictureOcclusionTest,
                       OpensWhileOccludedClosesDialog) {
#if BUILDFLAG(IS_OZONE)
  if (!ui::OzonePlatform::GetInstance()
           ->GetPlatformProperties()
           .supports_global_screen_coordinates) {
    GTEST_SKIP() << "Occlusion between top-level windows requires global "
                    "screen coordinates.";
  }
#endif
  base::HistogramTester histogram_tester;

  views::Widget* browser_widget = views::Widget::GetWidgetForNativeWindow(
      browser()->GetWindow()->GetNativeWindow());
  ASSERT_NE(nullptr, browser_widget);
  const gfx::Rect browser_bounds = browser_widget->GetWindowBoundsInScreen();

  // Open a floating window registered as a PiP widget covering the browser
  // window before triggering SPC so occlusion fires during ShowDialog().
  views::Widget::InitParams params(
      views::Widget::InitParams::CLIENT_OWNS_WIDGET,
      views::Widget::InitParams::TYPE_WINDOW);
  params.bounds = browser_bounds;
  params.z_order = ui::ZOrderLevel::kFloatingWindow;
  auto pip_widget = std::make_unique<views::Widget>(std::move(params));
  pip_widget->Show();
  ASSERT_TRUE(pip_widget->GetWindowBoundsInScreen().Intersects(browser_bounds));
  PictureInPictureWindowManager::GetInstance()
      ->GetOcclusionTracker()
      ->OnPictureInPictureWidgetOpened(pip_widget.get());

  NavigateTo("/secure_payment_confirmation.html");
  ASSERT_TRUE(CreateSpcCredential());
  ASSERT_TRUE(CreateSpcRequest());

  // Capture the SPC dialog widget on initialization and attach a
  // WidgetDestroyedWaiter immediately: occlusion closes the dialog during
  // show() before the test can look up the widget, so attaching the waiter
  // afterward would risk observing an already-destroyed widget.
  std::optional<views::test::WidgetDestroyedWaiter> dialog_destroyed_waiter;
  views::AnyWidgetObserver widget_observer(views::test::AnyWidgetTestPasskey{});
  widget_observer.set_initialized_callback(base::BindLambdaForTesting(
      [&dialog_destroyed_waiter, browser_widget](views::Widget* widget) {
        if (widget->parent() == browser_widget && widget->widget_delegate() &&
            widget->widget_delegate()->GetModalType() ==
                ui::mojom::ModalType::kChild &&
            widget->widget_delegate()->GetAccessibleWindowTitle() ==
                l10n_util::GetStringUTF16(
                    IDS_SECURE_PAYMENT_CONFIRMATION_TITLE)) {
          ASSERT_FALSE(dialog_destroyed_waiter.has_value());
          dialog_destroyed_waiter.emplace(widget);
        }
      }));

  ResetEventWaiter(DialogEvent::UI_DISPLAYED);
  ShowSpcDialogAsync();
  ASSERT_TRUE(WaitForObservedEvent());
  ASSERT_TRUE(dialog_destroyed_waiter.has_value());
  dialog_destroyed_waiter->Wait();
  WaitForAllPaymentRequestsDestroyed();

  pip_widget->CloseNow();

  content::WebContents* payment_tab = GetActiveWebContents();
  EXPECT_FALSE(
      web_modal::WebContentsModalDialogManager::FromWebContents(payment_tab)
          ->IsDialogActive());
  EXPECT_TRUE(
      tabs::TabInterface::GetFromContents(payment_tab)->CanShowModalUI());
  histogram_tester.ExpectUniqueSample("PaymentRequest.Outcome",
                                      PaymentRequestOutcome::kAbortedByUser, 1);
  histogram_tester.ExpectUniqueSample(
      "PaymentRequest.SecurePaymentConfirmation.Transaction.Outcome",
      SecurePaymentRequestOutcome::kCancel, 1);
}

}  // namespace
}  // namespace payments
