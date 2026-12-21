// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/test/gmock_expected_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "chrome/browser/ui/views/payments/secure_payment_confirmation_browsertest_base.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/payments/content/secure_payment_confirmation_controller.h"
#include "components/payments/core/features.h"
#include "components/payments/core/payment_request_metrics.h"
#include "components/tabs/public/tab_interface.h"
#include "components/web_modal/web_contents_modal_dialog_manager.h"
#include "content/public/test/browser_test.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/views/test/widget_test.h"
#include "ui/views/widget/widget.h"

#if BUILDFLAG(IS_OZONE)
#include "ui/ozone/public/ozone_platform.h"
#endif

namespace payments {
namespace {

class SecurePaymentConfirmationWindowSizeTest
    : public SecurePaymentConfirmationBrowserTestBase {
 protected:
  SecurePaymentConfirmationWindowSizeTest() {
    window_size_feature_list_.InitAndEnableFeature(
        features::kPaymentRequestRejectTooSmallWindows);
    SetBrowserWindowSizeCheckEnabled();
  }

#if BUILDFLAG(IS_OZONE)
  void SetUpOnMainThread() override {
    SecurePaymentConfirmationBrowserTestBase::SetUpOnMainThread();
    if (ui::OzonePlatform::RunningOnWaylandForTest()) {
      GTEST_SKIP() << "Wayland does not support programmatic window resizing.";
    }
  }
#endif

 private:
  base::test::ScopedFeatureList window_size_feature_list_;
};

// Unlike PaymentRequestDialogView, SecurePaymentConfirmationDialogView does not
// enforce the browser window size check; verify the dialog opens and tears down
// cleanly in a small browser window without crashing or recording the metric.
IN_PROC_BROWSER_TEST_F(SecurePaymentConfirmationWindowSizeTest,
                       OpensAndClosesInSmallWindow) {
  base::HistogramTester histogram_tester;

  ui_test_utils::SetAndWaitForBounds(*browser(), gfx::Rect(0, 0, 100, 100));

  NavigateTo("/secure_payment_confirmation.html");
  ASSERT_TRUE(CreateSpcCredential());
  ASSERT_TRUE(CreateSpcRequest());
  ASSERT_OK_AND_ASSIGN(views::Widget * spc_widget, ShowSpcDialog());
  EXPECT_FALSE(spc_widget->IsClosed());
  EXPECT_TRUE(spc_widget->IsVisible());
  views::test::WidgetDestroyedWaiter destroyed_waiter(spc_widget);

  spc_widget->Close();
  destroyed_waiter.Wait();
  WaitForAllPaymentRequestsDestroyed();

  content::WebContents* payment_tab = GetActiveWebContents();
  EXPECT_FALSE(
      web_modal::WebContentsModalDialogManager::FromWebContents(payment_tab)
          ->IsDialogActive());
  EXPECT_TRUE(
      tabs::TabInterface::GetFromContents(payment_tab)->CanShowModalUI());
  histogram_tester.ExpectTotalCount(
      "PaymentRequest.WindowSizeCheckRejectionReason2", 0);
  histogram_tester.ExpectUniqueSample("PaymentRequest.Outcome",
                                      PaymentRequestOutcome::kAbortedByUser, 1);
  histogram_tester.ExpectUniqueSample(
      "PaymentRequest.SecurePaymentConfirmation.Transaction.Outcome",
      SecurePaymentRequestOutcome::kCancel, 1);
}

IN_PROC_BROWSER_TEST_F(SecurePaymentConfirmationWindowSizeTest,
                       StaysOpenWhenResizedToSmallWindow) {
  base::HistogramTester histogram_tester;

  ui_test_utils::SetAndWaitForBounds(*browser(), gfx::Rect(0, 0, 800, 600));

  NavigateTo("/secure_payment_confirmation.html");
  ASSERT_TRUE(CreateSpcCredential());
  ASSERT_TRUE(CreateSpcRequest());
  ASSERT_OK_AND_ASSIGN(views::Widget * spc_widget, ShowSpcDialog());
  views::test::WidgetDestroyedWaiter destroyed_waiter(spc_widget);

  ui_test_utils::SetAndWaitForBounds(*browser(), gfx::Rect(0, 0, 100, 100));
  EXPECT_FALSE(spc_widget->IsClosed());
  EXPECT_TRUE(spc_widget->IsVisible());

  spc_widget->Close();
  destroyed_waiter.Wait();
  WaitForAllPaymentRequestsDestroyed();

  content::WebContents* payment_tab = GetActiveWebContents();
  EXPECT_FALSE(
      web_modal::WebContentsModalDialogManager::FromWebContents(payment_tab)
          ->IsDialogActive());
  EXPECT_TRUE(
      tabs::TabInterface::GetFromContents(payment_tab)->CanShowModalUI());
  histogram_tester.ExpectTotalCount(
      "PaymentRequest.WindowSizeCheckRejectionReason2", 0);
  histogram_tester.ExpectUniqueSample("PaymentRequest.Outcome",
                                      PaymentRequestOutcome::kAbortedByUser, 1);
  histogram_tester.ExpectUniqueSample(
      "PaymentRequest.SecurePaymentConfirmation.Transaction.Outcome",
      SecurePaymentRequestOutcome::kCancel, 1);
}

}  // namespace
}  // namespace payments
