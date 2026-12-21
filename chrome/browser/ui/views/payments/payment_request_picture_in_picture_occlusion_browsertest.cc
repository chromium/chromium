// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "build/build_config.h"
#include "chrome/browser/picture_in_picture/picture_in_picture_occlusion_tracker.h"
#include "chrome/browser/picture_in_picture/picture_in_picture_window_manager.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/views/payments/payment_request_browsertest_base.h"
#include "chrome/browser/ui/views/payments/payment_request_dialog_view.h"
#include "components/payments/content/payment_request.h"
#include "components/payments/core/error_strings.h"
#include "components/payments/core/native_error_strings.h"
#include "components/payments/core/payment_request_metrics.h"
#include "components/tabs/public/tab_interface.h"
#include "components/web_modal/web_contents_modal_dialog_manager.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/payments/payment_app_events.mojom-shared.h"
#include "ui/base/base_window.h"
#include "ui/base/mojom/ui_base_types.mojom-shared.h"
#include "ui/base/ui_base_types.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/views/test/widget_test.h"
#include "ui/views/widget/any_widget_observer.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_delegate.h"

#if BUILDFLAG(IS_OZONE)
#include "ui/ozone/public/ozone_platform.h"
#endif

namespace payments {
namespace {

using PaymentRequestPictureInPictureOcclusionTest =
    PaymentRequestBrowserTestBase;

IN_PROC_BROWSER_TEST_F(PaymentRequestPictureInPictureOcclusionTest,
                       OcclusionClosesDialog) {
  base::HistogramTester histogram_tester;

  std::string a_method_name;
  InstallPaymentApp("a.com", "/payment_request_success_responder.js",
                    &a_method_name);
  std::string b_method_name;
  InstallPaymentApp("b.com", "/payment_request_success_responder.js",
                    &b_method_name);
  NavigateTo("/payment_request_no_shipping_test.html");
  InvokePaymentRequestUIWithJs(content::JsReplace(
      "triggerPaymentRequest([{supportedMethods:$1}, {supportedMethods:$2}]);",
      a_method_name, b_method_name));

  views::Widget* dialog_widget = dialog_view()->GetWidget();
  ASSERT_NE(nullptr, dialog_widget);
  views::test::WidgetDestroyedWaiter destroyed_waiter(dialog_widget);

  PictureInPictureWindowManager::GetInstance()
      ->GetOcclusionTracker()
      ->SetWidgetOcclusionStateForTesting(dialog_widget, /*occluded=*/true);
  EXPECT_FALSE(dialog_view()->GetEnabled());
  destroyed_waiter.Wait();
  WaitForAllPaymentRequestsDestroyed();

  content::WebContents* payment_tab = GetActiveWebContents();
  EXPECT_FALSE(
      web_modal::WebContentsModalDialogManager::FromWebContents(payment_tab)
          ->IsDialogActive());
  EXPECT_TRUE(
      tabs::TabInterface::GetFromContents(payment_tab)->CanShowModalUI());
  EXPECT_EQ(errors::kUserCancelled,
            content::EvalJs(payment_tab, "getResult()"));
  histogram_tester.ExpectUniqueSample("PaymentRequest.Outcome",
                                      PaymentRequestOutcome::kAbortedByUser, 1);
}

// Verifies that if a payment-event error pushes the error sheet while a
// PiP-occluded Payment Handler dialog has a pending close, the dialog still
// closes cleanly and reports the payment-event error.
IN_PROC_BROWSER_TEST_F(PaymentRequestPictureInPictureOcclusionTest,
                       ShowErrorMessageWhileOccluded) {
  base::HistogramTester histogram_tester;

  NavigateTo("/payment_handler.html");
  std::string method_name;
  InstallPaymentApp("a.com", "/payment_handler_sw.js", &method_name);

  ResetEventWaiterForSequence({DialogEvent::PROCESSING_SPINNER_SHOWN,
                               DialogEvent::PROCESSING_SPINNER_HIDDEN,
                               DialogEvent::DIALOG_OPENED,
                               DialogEvent::LOADING_VIEW_SHOWN,
                               DialogEvent::PAYMENT_HANDLER_WINDOW_OPENED,
                               DialogEvent::LOADING_VIEW_HIDDEN,
                               DialogEvent::PAYMENT_HANDLER_TITLE_SET});
  ASSERT_EQ(
      "success",
      content::EvalJs(GetActiveWebContents(),
                      content::JsReplace("launchWithoutWaitForResponse($1, $2)",
                                         method_name, "payment_handler.html")));
  ASSERT_TRUE(WaitForObservedEvent());

  PaymentRequestDialogView* current_dialog_view = dialog_view();
  ASSERT_NE(nullptr, current_dialog_view);
  views::Widget* dialog_widget = current_dialog_view->GetWidget();
  ASSERT_NE(nullptr, dialog_widget);
  std::vector<PaymentRequest*> requests = GetPaymentRequests();
  ASSERT_EQ(1u, requests.size());
  views::test::WidgetDestroyedWaiter destroyed_waiter(dialog_widget);
  ResetEventWaiterForSequence({DialogEvent::PROCESSING_SPINNER_HIDDEN,
                               DialogEvent::ERROR_MESSAGE_SHOWN});

  // Trigger PiP occlusion, which disables the dialog and posts CloseDialog(),
  // then deliver a payment-event error through PaymentRequest before the posted
  // close runs so ShowErrorMessage() pushes the error sheet while occluded.
  PictureInPictureWindowManager::GetInstance()
      ->GetOcclusionTracker()
      ->SetWidgetOcclusionStateForTesting(dialog_widget, /*occluded=*/true);
  EXPECT_FALSE(current_dialog_view->GetEnabled());
  requests[0]->OnPaymentResponseError(
      mojom::PaymentEventResponseType::PAYMENT_EVENT_REJECT,
      errors::kPaymentEventRejected);
  ASSERT_TRUE(WaitForObservedEvent());
  destroyed_waiter.Wait();
  WaitForAllPaymentRequestsDestroyed();

  content::WebContents* payment_tab = GetActiveWebContents();
  EXPECT_FALSE(
      web_modal::WebContentsModalDialogManager::FromWebContents(payment_tab)
          ->IsDialogActive());
  EXPECT_TRUE(
      tabs::TabInterface::GetFromContents(payment_tab)->CanShowModalUI());
  EXPECT_THAT(content::EvalJs(payment_tab, "responsePromise").ExtractError(),
              testing::HasSubstr(errors::kPaymentEventRejected));
  histogram_tester.ExpectUniqueSample(
      "PaymentRequest.Outcome",
      PaymentRequestOutcome::kAbortedInstrumentDetailsError, 1);
}

IN_PROC_BROWSER_TEST_F(PaymentRequestPictureInPictureOcclusionTest,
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
  // window before triggering PaymentRequest so occlusion fires during
  // ShowDialog().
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

  // Install two payment apps so PaymentRequest shows the payment sheet instead
  // of skipping directly to a single auto-responding app.
  std::string a_method_name;
  InstallPaymentApp("a.com", "/payment_request_success_responder.js",
                    &a_method_name);
  std::string b_method_name;
  InstallPaymentApp("b.com", "/payment_request_success_responder.js",
                    &b_method_name);
  NavigateTo("/payment_request_no_shipping_test.html");

  // Capture the PaymentRequest dialog widget on initialization and attach a
  // WidgetDestroyedWaiter immediately: occlusion closes the dialog during
  // show() before the test can query dialog_view(), so attaching the waiter
  // afterward would risk observing an already-destroyed widget.
  std::optional<views::test::WidgetDestroyedWaiter> dialog_destroyed_waiter;
  views::AnyWidgetObserver widget_observer(views::test::AnyWidgetTestPasskey{});
  widget_observer.set_initialized_callback(base::BindLambdaForTesting(
      [&dialog_destroyed_waiter, browser_widget](views::Widget* widget) {
        if (widget->parent() == browser_widget && widget->widget_delegate() &&
            widget->widget_delegate()->GetModalType() ==
                ui::mojom::ModalType::kChild) {
          ASSERT_FALSE(dialog_destroyed_waiter.has_value());
          dialog_destroyed_waiter.emplace(widget);
        }
      }));

  content::WebContents* payment_tab = GetActiveWebContents();
  EXPECT_EQ(errors::kUserCancelled,
            content::EvalJs(payment_tab,
                            content::JsReplace(
                                "triggerPaymentRequest([{supportedMethods:$1}, "
                                "{supportedMethods:$2}]); getResult();",
                                a_method_name, b_method_name)));
  ASSERT_TRUE(dialog_destroyed_waiter.has_value());
  dialog_destroyed_waiter->Wait();
  WaitForAllPaymentRequestsDestroyed();

  pip_widget->CloseNow();

  EXPECT_FALSE(
      web_modal::WebContentsModalDialogManager::FromWebContents(payment_tab)
          ->IsDialogActive());
  EXPECT_TRUE(
      tabs::TabInterface::GetFromContents(payment_tab)->CanShowModalUI());
  histogram_tester.ExpectUniqueSample("PaymentRequest.Outcome",
                                      PaymentRequestOutcome::kAbortedByUser, 1);
}

}  // namespace
}  // namespace payments
