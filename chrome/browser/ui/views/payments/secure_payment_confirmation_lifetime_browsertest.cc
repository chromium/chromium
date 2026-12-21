// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <utility>

#include "base/test/gmock_expected_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/resource_coordinator/lifecycle_unit_state.mojom.h"
#include "chrome/browser/resource_coordinator/tab_lifecycle_unit_external.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/views/payments/secure_payment_confirmation_browsertest_base.h"
#include "components/payments/content/secure_payment_confirmation_controller.h"
#include "components/payments/core/payment_request_metrics.h"
#include "components/strings/grit/components_strings.h"
#include "components/tabs/public/tab_interface.h"
#include "components/web_modal/web_contents_modal_dialog_manager.h"
#include "content/public/common/content_features.h"
#include "content/public/test/browser_test.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/accelerators/accelerator.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/events/event_constants.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/views/test/widget_test.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_delegate.h"
#include "ui/views/window/client_view.h"
#include "ui/views/window/dialog_delegate.h"

namespace payments {
namespace {

using SecurePaymentConfirmationLifetimeBrowserTest =
    SecurePaymentConfirmationBrowserTestBase;

IN_PROC_BROWSER_TEST_F(SecurePaymentConfirmationLifetimeBrowserTest, CloseTab) {
  // Keep a second tab open so closing the payment tab does not shut down the
  // browser.
  chrome::NewTab(browser(), NewTabTypes::kNoUserAction);
  base::HistogramTester histogram_tester;

  NavigateTo("/secure_payment_confirmation.html");
  ASSERT_TRUE(CreateSpcCredential());
  ASSERT_TRUE(CreateSpcRequest());
  ASSERT_OK_AND_ASSIGN(views::Widget * spc_widget, ShowSpcDialog());
  views::test::WidgetDestroyedWaiter destroyed_waiter(spc_widget);

  chrome::CloseTab(browser());
  destroyed_waiter.Wait();
  WaitForAllPaymentRequestsDestroyed();

  histogram_tester.ExpectUniqueSample("PaymentRequest.Outcome",
                                      PaymentRequestOutcome::kAbortedByUser, 1);
  histogram_tester.ExpectUniqueSample(
      "PaymentRequest.SecurePaymentConfirmation.Transaction.Outcome",
      SecurePaymentRequestOutcome::kCancel, 1);
}

IN_PROC_BROWSER_TEST_F(SecurePaymentConfirmationLifetimeBrowserTest,
                       NavigateTabSameSite) {
  base::HistogramTester histogram_tester;

  NavigateTo("/secure_payment_confirmation.html");
  ASSERT_TRUE(CreateSpcCredential());
  ASSERT_TRUE(CreateSpcRequest());
  ASSERT_OK_AND_ASSIGN(views::Widget * spc_widget, ShowSpcDialog());
  views::test::WidgetDestroyedWaiter destroyed_waiter(spc_widget);

  NavigateTo("/payment_request_email_test.html");
  destroyed_waiter.Wait();
  WaitForAllPaymentRequestsDestroyed();

  content::WebContents* payment_tab = GetActiveWebContents();
  EXPECT_FALSE(
      web_modal::WebContentsModalDialogManager::FromWebContents(payment_tab)
          ->IsDialogActive());
  EXPECT_TRUE(
      tabs::TabInterface::GetFromContents(payment_tab)->CanShowModalUI());

  histogram_tester.ExpectUniqueSample(
      "PaymentRequest.Outcome", PaymentRequestOutcome::kAbortedUserNavigation,
      1);
  histogram_tester.ExpectUniqueSample(
      "PaymentRequest.SecurePaymentConfirmation.Transaction.Outcome",
      SecurePaymentRequestOutcome::kCancel, 1);
}

IN_PROC_BROWSER_TEST_F(SecurePaymentConfirmationLifetimeBrowserTest,
                       NavigateTabCrossSite) {
  base::HistogramTester histogram_tester;

  NavigateTo("/secure_payment_confirmation.html");
  ASSERT_TRUE(CreateSpcCredential());
  ASSERT_TRUE(CreateSpcRequest());
  ASSERT_OK_AND_ASSIGN(views::Widget * spc_widget, ShowSpcDialog());
  views::test::WidgetDestroyedWaiter destroyed_waiter(spc_widget);

  NavigateTo("b.com", "/payment_request_email_test.html");
  destroyed_waiter.Wait();
  WaitForAllPaymentRequestsDestroyed();

  content::WebContents* payment_tab = GetActiveWebContents();
  EXPECT_FALSE(
      web_modal::WebContentsModalDialogManager::FromWebContents(payment_tab)
          ->IsDialogActive());
  EXPECT_TRUE(
      tabs::TabInterface::GetFromContents(payment_tab)->CanShowModalUI());

  histogram_tester.ExpectUniqueSample(
      "PaymentRequest.Outcome", PaymentRequestOutcome::kAbortedUserNavigation,
      1);
  histogram_tester.ExpectUniqueSample(
      "PaymentRequest.SecurePaymentConfirmation.Transaction.Outcome",
      SecurePaymentRequestOutcome::kCancel, 1);
}

IN_PROC_BROWSER_TEST_F(SecurePaymentConfirmationLifetimeBrowserTest,
                       AbortFromPage) {
  base::HistogramTester histogram_tester;

  NavigateTo("/secure_payment_confirmation.html");
  ASSERT_TRUE(CreateSpcCredential());
  ASSERT_TRUE(CreateSpcRequest());
  ASSERT_OK_AND_ASSIGN(views::Widget * spc_widget, ShowSpcDialog());
  views::test::WidgetDestroyedWaiter destroyed_waiter(spc_widget);

  ResetEventWaiter(DialogEvent::ABORT_CALLED);
  ASSERT_TRUE(AbortSpcRequest());
  ASSERT_TRUE(WaitForObservedEvent());
  destroyed_waiter.Wait();
  WaitForAllPaymentRequestsDestroyed();

  content::WebContents* payment_tab = GetActiveWebContents();
  EXPECT_FALSE(
      web_modal::WebContentsModalDialogManager::FromWebContents(payment_tab)
          ->IsDialogActive());
  EXPECT_TRUE(
      tabs::TabInterface::GetFromContents(payment_tab)->CanShowModalUI());

  histogram_tester.ExpectUniqueSample(
      "PaymentRequest.Outcome", PaymentRequestOutcome::kAbortedByMerchant, 1);
  histogram_tester.ExpectUniqueSample(
      "PaymentRequest.SecurePaymentConfirmation.Transaction.Outcome",
      SecurePaymentRequestOutcome::kCancel, 1);
}

IN_PROC_BROWSER_TEST_F(SecurePaymentConfirmationLifetimeBrowserTest,
                       CancelDialog) {
  base::HistogramTester histogram_tester;

  NavigateTo("/secure_payment_confirmation.html");
  ASSERT_TRUE(CreateSpcCredential());
  ASSERT_TRUE(CreateSpcRequest());
  ASSERT_OK_AND_ASSIGN(views::Widget * spc_widget, ShowSpcDialog());
  views::test::WidgetDestroyedWaiter destroyed_waiter(spc_widget);

  views::DialogDelegate* dialog_delegate =
      spc_widget->widget_delegate()->AsDialogDelegate();
  ASSERT_NE(nullptr, dialog_delegate);
  dialog_delegate->CancelDialog();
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

IN_PROC_BROWSER_TEST_F(SecurePaymentConfirmationLifetimeBrowserTest,
                       CloseDialogWithEscapeKeyPress) {
  base::HistogramTester histogram_tester;

  NavigateTo("/secure_payment_confirmation.html");
  ASSERT_TRUE(CreateSpcCredential());
  ASSERT_TRUE(CreateSpcRequest());
  ASSERT_OK_AND_ASSIGN(views::Widget * spc_widget, ShowSpcDialog());
  views::test::WidgetDestroyedWaiter destroyed_waiter(spc_widget);

  // Dispatch Escape directly to the client view rather than through
  // Widget::OnKeyEvent() / FocusManager::ProcessAccelerator(), because
  // View::CanHandleAccelerators() requires active window focus on Desktop Aura,
  // which is not guaranteed under parallel browser_tests.
  ASSERT_NE(nullptr, spc_widget->client_view());
  EXPECT_TRUE(spc_widget->client_view()->AcceleratorPressed(
      ui::Accelerator(ui::VKEY_ESCAPE, ui::EF_NONE)));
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

IN_PROC_BROWSER_TEST_F(SecurePaymentConfirmationLifetimeBrowserTest,
                       CancelFallbackDialog) {
  base::HistogramTester histogram_tester;

  NavigateTo("/secure_payment_confirmation.html");
  // Intentionally omit CreateSpcCredential() so SPC shows the fallback UX.
  ASSERT_TRUE(CreateSpcRequest());
  ASSERT_OK_AND_ASSIGN(views::Widget * spc_widget, ShowSpcDialog());
  EXPECT_EQ(l10n_util::GetStringUTF16(
                IDS_SECURE_PAYMENT_CONFIRMATION_INFORM_ONLY_TITLE),
            spc_widget->widget_delegate()->GetAccessibleWindowTitle());
  views::test::WidgetDestroyedWaiter destroyed_waiter(spc_widget);

  views::DialogDelegate* dialog_delegate =
      spc_widget->widget_delegate()->AsDialogDelegate();
  ASSERT_NE(nullptr, dialog_delegate);
  dialog_delegate->CancelDialog();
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
      "PaymentRequest.SecurePaymentConfirmation.Fallback.Outcome",
      SecurePaymentRequestOutcome::kCancel, 1);
  histogram_tester.ExpectTotalCount(
      "PaymentRequest.SecurePaymentConfirmation.Transaction.Outcome", 0);
}

IN_PROC_BROWSER_TEST_F(SecurePaymentConfirmationLifetimeBrowserTest,
                       AcceptFallbackDialog) {
  base::HistogramTester histogram_tester;

  NavigateTo("/secure_payment_confirmation.html");
  // Intentionally omit CreateSpcCredential() so SPC shows the fallback UX.
  ASSERT_TRUE(CreateSpcRequest());
  ASSERT_OK_AND_ASSIGN(views::Widget * spc_widget, ShowSpcDialog());
  EXPECT_EQ(l10n_util::GetStringUTF16(
                IDS_SECURE_PAYMENT_CONFIRMATION_INFORM_ONLY_TITLE),
            spc_widget->widget_delegate()->GetAccessibleWindowTitle());
  views::test::WidgetDestroyedWaiter destroyed_waiter(spc_widget);

  views::DialogDelegate* dialog_delegate =
      spc_widget->widget_delegate()->AsDialogDelegate();
  ASSERT_NE(nullptr, dialog_delegate);
  dialog_delegate->AcceptDialog();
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
      "PaymentRequest.SecurePaymentConfirmation.Fallback.Outcome",
      SecurePaymentRequestOutcome::kAnotherWay, 1);
  histogram_tester.ExpectTotalCount(
      "PaymentRequest.SecurePaymentConfirmation.Transaction.Outcome", 0);
}

IN_PROC_BROWSER_TEST_F(SecurePaymentConfirmationLifetimeBrowserTest,
                       MoveTabToExistingWindowAndClose) {
  base::HistogramTester histogram_tester;

  NavigateTo("/secure_payment_confirmation.html");
  ASSERT_TRUE(CreateSpcCredential());
  ASSERT_TRUE(CreateSpcRequest());
  ASSERT_OK_AND_ASSIGN(views::Widget * spc_widget, ShowSpcDialog());
  // Detaching and re-attaching a tab hides and re-shows its child modal
  // dialog; disable animations so an in-flight transition does not race with
  // IsVisible() right after AppendTab().
  spc_widget->SetVisibilityChangedAnimationsEnabled(/*value=*/false);
  views::test::WidgetDestroyedWaiter destroyed_waiter(spc_widget);

  content::WebContents* payment_tab = GetActiveWebContents();
  // Keep a second tab in the original window so it stays open when the payment
  // tab is detached.
  chrome::NewTab(browser(), NewTabTypes::kNoUserAction);
  BrowserWindowInterface* browser2 = CreateBrowser(browser()->GetProfile());
  TabStripModel* original_tab_strip = browser()->GetTabStripModel();
  std::unique_ptr<tabs::TabModel> detached_tab =
      original_tab_strip->DetachTabAtForInsertion(
          original_tab_strip->GetIndexOfWebContents(payment_tab));
  browser2->GetTabStripModel()->AppendTab(std::move(detached_tab),
                                          /*foreground=*/true);

  EXPECT_FALSE(spc_widget->IsClosed());
  EXPECT_TRUE(spc_widget->IsVisible());
  EXPECT_EQ(1u, GetPaymentRequests().size());
  EXPECT_TRUE(
      web_modal::WebContentsModalDialogManager::FromWebContents(payment_tab)
          ->IsDialogActive());

  views::DialogDelegate* dialog_delegate =
      spc_widget->widget_delegate()->AsDialogDelegate();
  ASSERT_NE(nullptr, dialog_delegate);
  dialog_delegate->CancelDialog();
  destroyed_waiter.Wait();
  WaitForAllPaymentRequestsDestroyed();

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

IN_PROC_BROWSER_TEST_F(SecurePaymentConfirmationLifetimeBrowserTest,
                       MoveTabToNewWindowAndClose) {
  base::HistogramTester histogram_tester;

  NavigateTo("/secure_payment_confirmation.html");
  ASSERT_TRUE(CreateSpcCredential());
  ASSERT_TRUE(CreateSpcRequest());
  ASSERT_OK_AND_ASSIGN(views::Widget * spc_widget, ShowSpcDialog());
  // Detaching and re-attaching a tab hides and re-shows its child modal
  // dialog; disable animations so an in-flight transition does not race with
  // IsVisible() right after MoveTabsToNewWindow().
  spc_widget->SetVisibilityChangedAnimationsEnabled(/*value=*/false);
  views::test::WidgetDestroyedWaiter destroyed_waiter(spc_widget);

  content::WebContents* payment_tab = GetActiveWebContents();
  // Keep a second tab in the original window so MoveTabsToNewWindow() detaches
  // the payment tab into a newly created browser window.
  chrome::NewTab(browser(), NewTabTypes::kNoUserAction);
  const int payment_tab_index =
      browser()->GetTabStripModel()->GetIndexOfWebContents(payment_tab);
  chrome::MoveTabsToNewWindow(browser(), {payment_tab_index});

  EXPECT_FALSE(spc_widget->IsClosed());
  EXPECT_TRUE(spc_widget->IsVisible());
  EXPECT_EQ(1u, GetPaymentRequests().size());
  EXPECT_TRUE(
      web_modal::WebContentsModalDialogManager::FromWebContents(payment_tab)
          ->IsDialogActive());

  views::DialogDelegate* dialog_delegate =
      spc_widget->widget_delegate()->AsDialogDelegate();
  ASSERT_NE(nullptr, dialog_delegate);
  dialog_delegate->CancelDialog();
  destroyed_waiter.Wait();
  WaitForAllPaymentRequestsDestroyed();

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

// TODO(crbug.com/347770670): Remove the disabled-feature variant once
// kWebContentsDiscard finishes rolling out on desktop.
class SecurePaymentConfirmationDiscardLifetimeBrowserTest
    : public SecurePaymentConfirmationBrowserTestBase,
      public testing::WithParamInterface<bool> {
 protected:
  SecurePaymentConfirmationDiscardLifetimeBrowserTest() {
    if (IsWebContentsDiscardEnabled()) {
      discard_feature_list_.InitAndEnableFeature(
          ::features::kWebContentsDiscard);
    } else {
      discard_feature_list_.InitAndDisableFeature(
          ::features::kWebContentsDiscard);
    }
  }

  bool IsWebContentsDiscardEnabled() const { return GetParam(); }

 private:
  base::test::ScopedFeatureList discard_feature_list_;
};

IN_PROC_BROWSER_TEST_P(SecurePaymentConfirmationDiscardLifetimeBrowserTest,
                       DiscardTab) {
  base::HistogramTester histogram_tester;

  NavigateTo("/secure_payment_confirmation.html");
  ASSERT_TRUE(CreateSpcCredential());
  ASSERT_TRUE(CreateSpcRequest());
  ASSERT_OK_AND_ASSIGN(views::Widget * spc_widget, ShowSpcDialog());
  views::test::WidgetDestroyedWaiter destroyed_waiter(spc_widget);

  content::WebContents* payment_tab = GetActiveWebContents();
  tabs::TabInterface* payment_tab_interface =
      tabs::TabInterface::GetFromContents(payment_tab);
  chrome::NewTab(browser(), NewTabTypes::kNoUserAction);
  ASSERT_TRUE(resource_coordinator::TabLifecycleUnitExternal::FromWebContents(
                  payment_tab)
                  ->DiscardTab(::mojom::LifecycleUnitDiscardReason::EXTERNAL));
  destroyed_waiter.Wait();
  WaitForAllPaymentRequestsDestroyed();

  EXPECT_FALSE(web_modal::WebContentsModalDialogManager::FromWebContents(
                   payment_tab_interface->GetContents())
                   ->IsDialogActive());
  EXPECT_TRUE(payment_tab_interface->CanShowModalUI());

  // With kWebContentsDiscard enabled, PaymentRequest observes WasDiscarded()
  // and records kAbortedOther; with it disabled, legacy WebContents replacement
  // tears down the dialog as kAbortedByUser.
  if (IsWebContentsDiscardEnabled()) {
    histogram_tester.ExpectUniqueSample(
        "PaymentRequest.Outcome", PaymentRequestOutcome::kAbortedOther, 1);
  } else {
    histogram_tester.ExpectUniqueSample(
        "PaymentRequest.Outcome", PaymentRequestOutcome::kAbortedByUser, 1);
  }
  histogram_tester.ExpectUniqueSample(
      "PaymentRequest.SecurePaymentConfirmation.Transaction.Outcome",
      SecurePaymentRequestOutcome::kCancel, 1);
}

INSTANTIATE_TEST_SUITE_P(All,
                         SecurePaymentConfirmationDiscardLifetimeBrowserTest,
                         testing::Bool(),
                         [](const testing::TestParamInfo<bool>& info) {
                           return info.param ? "WebContentsDiscardEnabled"
                                             : "WebContentsDiscardDisabled";
                         });

}  // namespace
}  // namespace payments
