// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/payments/content/payment_request.h"

#include <vector>

#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/resource_coordinator/lifecycle_unit_state.mojom.h"
#include "chrome/browser/resource_coordinator/tab_lifecycle_unit_external.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/test/test_browser_dialog.h"
#include "chrome/browser/ui/views/payments/payment_app_loading_view.h"
#include "chrome/browser/ui/views/payments/payment_request_browsertest_base.h"
#include "chrome/browser/ui/views/payments/payment_request_dialog_view_ids.h"
#include "chrome/browser/ui/views/payments/payment_request_dialog_view_test_api.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/payments/core/features.h"
#include "components/payments/core/payment_request_metrics.h"
#include "components/tabs/public/tab_interface.h"
#include "components/web_modal/web_contents_modal_dialog_manager.h"
#include "content/public/common/content_features.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/views/controls/styled_label.h"
#include "ui/views/test/widget_test.h"
#include "ui/views/widget/widget.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/ash/system_web_apps/system_web_app_manager.h"
#endif

namespace payments {
namespace {

using ::testing::UnorderedElementsAre;

class PaymentRequestTest : public PaymentRequestBrowserTestBase {};

// If the page creates multiple PaymentRequest objects, it should not crash.
IN_PROC_BROWSER_TEST_F(PaymentRequestTest, MultipleRequests) {
  NavigateTo("/payment_request_multiple_requests.html");
  const std::vector<PaymentRequest*> payment_requests = GetPaymentRequests();
  EXPECT_EQ(5U, payment_requests.size());
}

class PaymentRequestNoShippingTest : public PaymentRequestBrowserTestBase {
 public:
  PaymentRequestNoShippingTest(const PaymentRequestNoShippingTest&) = delete;
  PaymentRequestNoShippingTest& operator=(const PaymentRequestNoShippingTest&) =
      delete;

 protected:
  PaymentRequestNoShippingTest() = default;

  void OpenPaymentRequestDialog() {
    // Installs two apps so that the Payment Request UI will be shown.
    std::string a_method_name;
    InstallPaymentApp("a.com", "/payment_request_success_responder.js",
                      &a_method_name);
    std::string b_method_name;
    InstallPaymentApp("b.com", "/payment_request_success_responder.js",
                      &b_method_name);

    NavigateTo("/payment_request_no_shipping_test.html");
    InvokePaymentRequestUIWithJs(content::JsReplace(
        "buyWithMethods([{supportedMethods:$1}, {supportedMethods:$2}]);",
        a_method_name, b_method_name));
  }
};

IN_PROC_BROWSER_TEST_F(PaymentRequestNoShippingTest, OpenAndNavigateTo404) {
  base::HistogramTester histogram_tester;
  OpenPaymentRequestDialog();
  views::Widget* dialog_widget = dialog_view()->GetWidget();
  ASSERT_NE(nullptr, dialog_widget);
  views::test::WidgetDestroyedWaiter destroyed_waiter(dialog_widget);

  ResetEventWaiter(DialogEvent::DIALOG_CLOSED);
  NavigateTo("/non-existent.html");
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
      "PaymentRequest.Outcome", PaymentRequestOutcome::kAbortedUserNavigation,
      1);
}

IN_PROC_BROWSER_TEST_F(PaymentRequestNoShippingTest, OpenAndNavigateToSame) {
  base::HistogramTester histogram_tester;
  OpenPaymentRequestDialog();
  views::Widget* dialog_widget = dialog_view()->GetWidget();
  ASSERT_NE(nullptr, dialog_widget);
  views::test::WidgetDestroyedWaiter destroyed_waiter(dialog_widget);

  ResetEventWaiter(DialogEvent::DIALOG_CLOSED);
  NavigateTo("/payment_request_no_shipping_test.html");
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
      "PaymentRequest.Outcome", PaymentRequestOutcome::kAbortedUserNavigation,
      1);
}

IN_PROC_BROWSER_TEST_F(PaymentRequestNoShippingTest, OpenAndReload) {
  base::HistogramTester histogram_tester;
  OpenPaymentRequestDialog();
  views::Widget* dialog_widget = dialog_view()->GetWidget();
  ASSERT_NE(nullptr, dialog_widget);
  views::test::WidgetDestroyedWaiter destroyed_waiter(dialog_widget);

  ResetEventWaiter(DialogEvent::DIALOG_CLOSED);
  chrome::Reload(browser(), ui::mojom::WindowOpenDisposition::kCurrentTab);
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
      "PaymentRequest.Outcome", PaymentRequestOutcome::kAbortedUserNavigation,
      1);
}

IN_PROC_BROWSER_TEST_F(PaymentRequestNoShippingTest, CloseTab) {
  // Keep a second tab open so closing the payment tab does not shut down the
  // browser.
  chrome::NewTab(browser(), NewTabTypes::kNoUserAction);
  base::HistogramTester histogram_tester;

  OpenPaymentRequestDialog();
  views::Widget* dialog_widget = dialog_view()->GetWidget();
  ASSERT_NE(nullptr, dialog_widget);
  views::test::WidgetDestroyedWaiter destroyed_waiter(dialog_widget);

  ResetEventWaiter(DialogEvent::DIALOG_CLOSED);
  chrome::CloseTab(browser());
  ASSERT_TRUE(WaitForObservedEvent());
  destroyed_waiter.Wait();
  WaitForAllPaymentRequestsDestroyed();

  histogram_tester.ExpectUniqueSample("PaymentRequest.Outcome",
                                      PaymentRequestOutcome::kAbortedByUser, 1);
}

IN_PROC_BROWSER_TEST_F(PaymentRequestNoShippingTest, OpenAndNavigateCrossSite) {
  base::HistogramTester histogram_tester;

  OpenPaymentRequestDialog();
  views::Widget* dialog_widget = dialog_view()->GetWidget();
  ASSERT_NE(nullptr, dialog_widget);
  views::test::WidgetDestroyedWaiter destroyed_waiter(dialog_widget);

  ResetEventWaiter(DialogEvent::DIALOG_CLOSED);
  NavigateTo("b.com", "/payment_request_email_test.html");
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
      "PaymentRequest.Outcome", PaymentRequestOutcome::kAbortedUserNavigation,
      1);
}

IN_PROC_BROWSER_TEST_F(PaymentRequestNoShippingTest, OpenAndClickCancel) {
  base::HistogramTester histogram_tester;

  OpenPaymentRequestDialog();
  views::Widget* dialog_widget = dialog_view()->GetWidget();
  ASSERT_NE(nullptr, dialog_widget);
  views::test::WidgetDestroyedWaiter destroyed_waiter(dialog_widget);

  ResetEventWaiter(DialogEvent::DIALOG_CLOSED);
  ClickOnDialogViewAndWait(DialogViewID::CANCEL_BUTTON,
                           /*wait_for_animation=*/false);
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
}

IN_PROC_BROWSER_TEST_F(PaymentRequestNoShippingTest,
                       OrderSummaryAndClickCancel) {
  base::HistogramTester histogram_tester;
  OpenPaymentRequestDialog();
  views::Widget* dialog_widget = dialog_view()->GetWidget();
  ASSERT_NE(nullptr, dialog_widget);
  views::test::WidgetDestroyedWaiter destroyed_waiter(dialog_widget);

  OpenOrderSummaryScreen();
  ResetEventWaiter(DialogEvent::DIALOG_CLOSED);
  ClickOnDialogViewAndWait(DialogViewID::CANCEL_BUTTON,
                           /*wait_for_animation=*/false);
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
}

// TODO(crbug.com/40924925): Fix and re-enable.
IN_PROC_BROWSER_TEST_F(PaymentRequestNoShippingTest,
                       DISABLED_InactiveBrowserWindow) {
  std::string a_method_name;
  InstallPaymentApp("a.com", "/payment_request_success_responder.js",
                    &a_method_name);
  std::string b_method_name;
  InstallPaymentApp("b.com", "/payment_request_success_responder.js",
                    &b_method_name);

  NavigateTo("/payment_request_no_shipping_test.html");
  SetBrowserWindowInactive();

  EXPECT_EQ(
      "Cannot show PaymentRequest UI in a preview page or a background tab.",
      content::EvalJs(
          GetActiveWebContents(),
          content::JsReplace(
              "buyWithMethods([{supportedMethods:$1}, {supportedMethods:$2}]);",
              a_method_name, b_method_name)));
}

IN_PROC_BROWSER_TEST_F(PaymentRequestNoShippingTest, InvalidSSL) {
  std::string a_method_name;
  InstallPaymentApp("a.com", "/payment_request_success_responder.js",
                    &a_method_name);
  std::string b_method_name;
  InstallPaymentApp("b.com", "/payment_request_success_responder.js",
                    &b_method_name);

  NavigateTo("/payment_request_no_shipping_test.html");
  SetInvalidSsl();

  EXPECT_EQ(
      "Invalid SSL certificate",
      content::EvalJs(
          GetActiveWebContents(),
          content::JsReplace(
              "buyWithMethods([{supportedMethods:$1}, {supportedMethods:$2}]);",
              a_method_name, b_method_name)));
}

// TODO(crbug.com/347770670): Remove the disabled-feature variant once
// kWebContentsDiscard finishes rolling out on desktop.
class PaymentRequestDiscardTest : public PaymentRequestNoShippingTest,
                                  public testing::WithParamInterface<bool> {
 protected:
  PaymentRequestDiscardTest() {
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

IN_PROC_BROWSER_TEST_P(PaymentRequestDiscardTest, DiscardTab) {
  base::HistogramTester histogram_tester;

  OpenPaymentRequestDialog();
  views::Widget* dialog_widget = dialog_view()->GetWidget();
  ASSERT_NE(nullptr, dialog_widget);
  views::test::WidgetDestroyedWaiter destroyed_waiter(dialog_widget);

  content::WebContents* payment_tab = GetActiveWebContents();
  tabs::TabInterface* payment_tab_interface =
      tabs::TabInterface::GetFromContents(payment_tab);
  chrome::NewTab(browser(), NewTabTypes::kNoUserAction);
  ResetEventWaiter(DialogEvent::DIALOG_CLOSED);
  ASSERT_TRUE(resource_coordinator::TabLifecycleUnitExternal::FromWebContents(
                  payment_tab)
                  ->DiscardTab(::mojom::LifecycleUnitDiscardReason::EXTERNAL));
  ASSERT_TRUE(WaitForObservedEvent());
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
}

INSTANTIATE_TEST_SUITE_P(All,
                         PaymentRequestDiscardTest,
                         testing::Bool(),
                         [](const testing::TestParamInfo<bool>& info) {
                           return info.param ? "WebContentsDiscardEnabled"
                                             : "WebContentsDiscardDisabled";
                         });

using PaymentRequestAbortTest = PaymentRequestBrowserTestBase;

// Testing the use of the abort() JS API.
IN_PROC_BROWSER_TEST_F(PaymentRequestAbortTest, OpenThenAbort) {
  base::HistogramTester histogram_tester;
  // Installs two apps so that the Payment Request UI will be shown.
  std::string a_method_name;
  InstallPaymentApp("a.com", "/payment_request_success_responder.js",
                    &a_method_name);
  std::string b_method_name;
  InstallPaymentApp("b.com", "/payment_request_success_responder.js",
                    &b_method_name);

  NavigateTo("/payment_request_abort_test.html");
  InvokePaymentRequestUIWithJs(content::JsReplace(
      "buyWithMethods([{supportedMethods:$1}, {supportedMethods:$2}]);",
      a_method_name, b_method_name));
  views::Widget* dialog_widget = dialog_view()->GetWidget();
  ASSERT_NE(nullptr, dialog_widget);
  views::test::WidgetDestroyedWaiter destroyed_waiter(dialog_widget);

  ResetEventWaiterForSequence(
      {DialogEvent::ABORT_CALLED, DialogEvent::DIALOG_CLOSED});

  content::WebContents* web_contents = GetActiveWebContents();
  const std::string click_buy_button_js =
      "(function() { document.getElementById('abort').click(); })();";
  ASSERT_TRUE(content::ExecJs(web_contents, click_buy_button_js));

  ASSERT_TRUE(WaitForObservedEvent());
  destroyed_waiter.Wait();
  WaitForAllPaymentRequestsDestroyed();

  ExpectBodyContains({"Aborted"});

  // The web-modal dialog should now be closed.
  web_modal::WebContentsModalDialogManager* web_contents_modal_dialog_manager =
      web_modal::WebContentsModalDialogManager::FromWebContents(web_contents);
  EXPECT_FALSE(web_contents_modal_dialog_manager->IsDialogActive());
  EXPECT_TRUE(
      tabs::TabInterface::GetFromContents(web_contents)->CanShowModalUI());

  histogram_tester.ExpectUniqueSample(
      "PaymentRequest.Outcome", PaymentRequestOutcome::kAbortedByMerchant, 1);
}

using PaymentRequestPaymentMethodIdentifierTest = PaymentRequestBrowserTestBase;

// A url-based payment method identifier is only supported if it has an https
// scheme.
IN_PROC_BROWSER_TEST_F(PaymentRequestPaymentMethodIdentifierTest, Url_Valid) {
  // Installs two apps so that the Payment Request UI will be shown.
  std::string a_method_name;
  InstallPaymentApp("a.com", "/payment_request_success_responder.js",
                    &a_method_name);
  std::string b_method_name;
  InstallPaymentApp("b.com", "/payment_request_success_responder.js",
                    &b_method_name);

  NavigateTo("/payment_request_payment_method_identifier_test.html");
  InvokePaymentRequestUIWithJs(content::JsReplace(
      "buyHelper([{supportedMethods:$1}, {supportedMethods:$2}]);",
      a_method_name, b_method_name));

  std::vector<PaymentRequest*> requests = GetPaymentRequests();
  EXPECT_EQ(1u, requests.size());
  std::vector<GURL> url_payment_method_identifiers =
      requests[0]->spec()->url_payment_method_identifiers();
  EXPECT_EQ(2u, url_payment_method_identifiers.size());
  EXPECT_EQ("https://", url_payment_method_identifiers[0].spec().substr(0, 8));
}

// Test harness integrating with DialogBrowserTest to present the dialog in an
// interactive manner for visual testing.
class PaymentsRequestVisualTest
    : public SupportsTestDialog<PaymentRequestNoShippingTest> {
 public:
  PaymentsRequestVisualTest(const PaymentsRequestVisualTest&) = delete;
  PaymentsRequestVisualTest& operator=(const PaymentsRequestVisualTest&) =
      delete;

 protected:
  PaymentsRequestVisualTest() = default;

  // TestBrowserDialog:
  void ShowUi(const std::string& name) override {
    InvokePaymentRequestUIWithJs(content::JsReplace(
        "buyWithMethods([{supportedMethods:$1}, {supportedMethods:$2}]);",
        a_method_name_, b_method_name_));
  }

  bool AlwaysCloseAsynchronously() override {
    // Bypassing Widget::CanClose() causes payments::JourneyLogger to see the
    // show, but not the close, resulting in a DCHECK in its destructor.
    return true;
  }

  std::string a_method_name_;
  std::string b_method_name_;
};

IN_PROC_BROWSER_TEST_F(PaymentsRequestVisualTest, InvokeUi_NoShipping) {
  // Installs two apps so that the Payment Request UI will be shown.
  InstallPaymentApp("a.com", "/payment_request_success_responder.js",
                    &a_method_name_);
  InstallPaymentApp("b.com", "/payment_request_success_responder.js",
                    &b_method_name_);

  NavigateTo("/payment_request_no_shipping_test.html");
  ShowAndVerifyUi();
}

using PaymentRequestSettingsLinkTest = PaymentRequestBrowserTestBase;

// Tests that clicking the settings link brings the user to settings.
IN_PROC_BROWSER_TEST_F(PaymentRequestSettingsLinkTest, ClickSettingsLink) {
#if BUILDFLAG(IS_CHROMEOS)
  // Install the Settings App.
  ash::SystemWebAppManager::GetForTest(browser()->GetProfile())
      ->InstallSystemAppsForTesting();
#endif

  // Installs two apps so that the Payment Request UI will be shown.
  std::string a_method_name;
  InstallPaymentApp("a.com", "/payment_request_success_responder.js",
                    &a_method_name);
  std::string b_method_name;
  InstallPaymentApp("b.com", "/payment_request_success_responder.js",
                    &b_method_name);

  NavigateTo("/payment_request_no_shipping_test.html");

  // Click on the settings link in the payment request dialog window.
  InvokePaymentRequestUIWithJs(content::JsReplace(
      "buyWithMethods([{supportedMethods:$1}, {supportedMethods:$2}]);",
      a_method_name, b_method_name));
  views::StyledLabel* styled_label =
      static_cast<views::StyledLabel*>(dialog_view()->GetViewByID(
          static_cast<int>(DialogViewID::DATA_SOURCE_LABEL)));
  EXPECT_TRUE(styled_label);
  content::WebContentsAddedObserver web_contents_added_observer;
  styled_label->ClickFirstLinkForTesting();
  content::WebContents* new_tab_contents =
      web_contents_added_observer.GetWebContents();

  EXPECT_EQ(
      std::string(chrome::kChromeUISettingsURL) + chrome::kPaymentsSubPage,
      new_tab_contents->GetVisibleURL().spec());
}

class PaymentRequestMandatoryUiEnabledTest
    : public PaymentRequestBrowserTestBase {
 public:
  PaymentRequestMandatoryUiEnabledTest() {
    feature_list_.InitAndEnableFeature(
        payments::features::kPaymentRequestMandatoryPaymentAppUi);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(PaymentRequestMandatoryUiEnabledTest, AsyncCloseDialog) {
  base::HistogramTester histogram_tester;
  // Installs two apps so that the Payment Request UI will be shown.
  std::string a_method_name;
  InstallPaymentApp("a.com", "/payment_request_success_responder.js",
                    &a_method_name);
  std::string b_method_name;
  InstallPaymentApp("b.com", "/payment_request_success_responder.js",
                    &b_method_name);

  NavigateTo("/payment_request_no_shipping_test.html");
  InvokePaymentRequestUIWithJs(content::JsReplace(
      "buyWithMethods([{supportedMethods:$1}, {supportedMethods:$2}]);",
      a_method_name, b_method_name));
  views::Widget* dialog_widget = dialog_view()->GetWidget();
  ASSERT_NE(nullptr, dialog_widget);
  views::test::WidgetDestroyedWaiter destroyed_waiter(dialog_widget);

  // The dialog is open, so we should have 1 payment request.
  EXPECT_EQ(1U, GetPaymentRequests().size());

  ResetEventWaiter(DialogEvent::DIALOG_CLOSED);
  // Call CloseDialog, it should asynchronously close widget.
  dialog_view()->CloseDialog();
  // Since close dialog is async, the PaymentRequest should still be alive
  // immediately after the call.
  EXPECT_EQ(1U, GetPaymentRequests().size());
  ASSERT_TRUE(WaitForObservedEvent());
  destroyed_waiter.Wait();
  WaitForAllPaymentRequestsDestroyed();

  histogram_tester.ExpectUniqueSample("PaymentRequest.Outcome",
                                      PaymentRequestOutcome::kAbortedByUser, 1);
}

IN_PROC_BROWSER_TEST_F(PaymentRequestMandatoryUiEnabledTest,
                       ShowAndHideLoadingView) {
  base::HistogramTester histogram_tester;
  std::string a_method_name;
  InstallPaymentApp("a.com", "/payment_request_success_responder.js",
                    &a_method_name);
  std::string b_method_name;
  InstallPaymentApp("b.com", "/payment_request_success_responder.js",
                    &b_method_name);

  NavigateTo("/payment_request_no_shipping_test.html");
  InvokePaymentRequestUIWithJs(content::JsReplace(
      "buyWithMethods([{supportedMethods:$1}, {supportedMethods:$2}]);",
      a_method_name, b_method_name));

  EXPECT_EQ(1U, GetPaymentRequests().size());
  EXPECT_TRUE(test_api(dialog_view()).view_stack()->GetVisible());
  EXPECT_EQ(nullptr, test_api(dialog_view()).loading_view_overlay());

  ResetEventWaiter(DialogEvent::LOADING_VIEW_SHOWN);
  dialog_view()->ShowLoadingView();
  ASSERT_TRUE(WaitForObservedEvent());

  PaymentAppLoadingView* loading_view =
      test_api(dialog_view()).loading_view_overlay();
  ASSERT_NE(nullptr, loading_view);
  EXPECT_TRUE(loading_view->GetVisible());
  EXPECT_FALSE(test_api(dialog_view()).view_stack()->GetVisible());

  ResetEventWaiter(DialogEvent::LOADING_VIEW_HIDDEN);
  dialog_view()->HideLoadingView();
  ASSERT_TRUE(WaitForObservedEvent());

  EXPECT_EQ(nullptr, test_api(dialog_view()).loading_view_overlay());
  EXPECT_TRUE(test_api(dialog_view()).view_stack()->GetVisible());

  histogram_tester.ExpectTotalCount(
      "PaymentRequest.MandatoryPaymentAppUi.LoadingViewShownDuration.Completed",
      1);
  histogram_tester.ExpectTotalCount(
      "PaymentRequest.MandatoryPaymentAppUi.LoadingViewShownDuration.Aborted",
      0);
}

IN_PROC_BROWSER_TEST_F(PaymentRequestMandatoryUiEnabledTest,
                       ShowAndAbortLoadingView) {
  base::HistogramTester histogram_tester;
  std::string a_method_name;
  InstallPaymentApp("a.com", "/payment_request_success_responder.js",
                    &a_method_name);
  std::string b_method_name;
  InstallPaymentApp("b.com", "/payment_request_success_responder.js",
                    &b_method_name);

  NavigateTo("/payment_request_no_shipping_test.html");
  InvokePaymentRequestUIWithJs(content::JsReplace(
      "buyWithMethods([{supportedMethods:$1}, {supportedMethods:$2}]);",
      a_method_name, b_method_name));

  EXPECT_EQ(1U, GetPaymentRequests().size());
  EXPECT_TRUE(test_api(dialog_view()).view_stack()->GetVisible());
  EXPECT_EQ(nullptr, test_api(dialog_view()).loading_view_overlay());

  ResetEventWaiter(DialogEvent::LOADING_VIEW_SHOWN);
  dialog_view()->ShowLoadingView();
  ASSERT_TRUE(WaitForObservedEvent());

  PaymentAppLoadingView* loading_view =
      test_api(dialog_view()).loading_view_overlay();
  ASSERT_NE(nullptr, loading_view);
  EXPECT_TRUE(loading_view->GetVisible());

  views::Widget* dialog_widget = dialog_view()->GetWidget();
  ASSERT_NE(nullptr, dialog_widget);
  views::test::WidgetDestroyedWaiter destroyed_waiter(dialog_widget);

  ResetEventWaiter(DialogEvent::DIALOG_CLOSED);
  dialog_view()->CloseDialog();
  ASSERT_TRUE(WaitForObservedEvent());
  destroyed_waiter.Wait();
  WaitForAllPaymentRequestsDestroyed();

  histogram_tester.ExpectTotalCount(
      "PaymentRequest.MandatoryPaymentAppUi.LoadingViewShownDuration.Completed",
      0);
  histogram_tester.ExpectTotalCount(
      "PaymentRequest.MandatoryPaymentAppUi.LoadingViewShownDuration.Aborted",
      1);
  histogram_tester.ExpectUniqueSample("PaymentRequest.Outcome",
                                      PaymentRequestOutcome::kAbortedByUser, 1);
}

// Hiding the loading view is delayed by a timer. If the dialog closes while
// the timer is still waiting, OnDialogClosed() destroys view_stack_ first.
// When RemoveLoadingView() runs, it normally touches view_stack_ to restore its
// visibility and request focus. This test ensures that RemoveLoadingView()
// safely handles a null/destroyed view_stack_ without crashing.
IN_PROC_BROWSER_TEST_F(PaymentRequestMandatoryUiEnabledTest,
                       RemoveLoadingViewAfterOnDialogClosedDoesNotCrash) {
  base::HistogramTester histogram_tester;
  std::string a_method_name;
  InstallPaymentApp("a.com", "/payment_request_success_responder.js",
                    &a_method_name);
  std::string b_method_name;
  InstallPaymentApp("b.com", "/payment_request_success_responder.js",
                    &b_method_name);

  NavigateTo("/payment_request_no_shipping_test.html");
  InvokePaymentRequestUIWithJs(content::JsReplace(
      "buyWithMethods([{supportedMethods:$1}, {supportedMethods:$2}]);",
      a_method_name, b_method_name));

  EXPECT_EQ(1U, GetPaymentRequests().size());
  EXPECT_TRUE(test_api(dialog_view()).view_stack()->GetVisible());
  EXPECT_EQ(nullptr, test_api(dialog_view()).loading_view_overlay());

  ResetEventWaiter(DialogEvent::LOADING_VIEW_SHOWN);
  dialog_view()->ShowLoadingView();
  ASSERT_TRUE(WaitForObservedEvent());

  PaymentAppLoadingView* loading_view =
      test_api(dialog_view()).loading_view_overlay();
  ASSERT_NE(nullptr, loading_view);
  EXPECT_TRUE(loading_view->GetVisible());

  PaymentRequestDialogView* dialog = dialog_view();
  views::Widget* dialog_widget = dialog->GetWidget();
  ASSERT_NE(nullptr, dialog_widget);
  views::test::WidgetDestroyedWaiter destroyed_waiter(dialog_widget);

  ResetEventWaiter(DialogEvent::DIALOG_CLOSED);
  dialog->CloseDialog();
  ASSERT_TRUE(WaitForObservedEvent());

  EXPECT_EQ(nullptr, test_api(dialog).view_stack());

  test_api(dialog).RemoveLoadingView();
  EXPECT_EQ(nullptr, test_api(dialog).loading_view_overlay());

  destroyed_waiter.Wait();
  WaitForAllPaymentRequestsDestroyed();
  histogram_tester.ExpectUniqueSample("PaymentRequest.Outcome",
                                      PaymentRequestOutcome::kAbortedByUser, 1);
}

}  // namespace
}  // namespace payments
