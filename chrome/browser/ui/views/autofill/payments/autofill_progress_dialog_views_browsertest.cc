// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <utility>

#include "base/functional/callback_helpers.h"
#include "base/run_loop.h"
#include "base/strings/strcat.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/mock_callback.h"
#include "chrome/browser/ui/autofill/payments/chrome_payments_autofill_client.h"
#include "chrome/browser/ui/autofill/payments/payments_view_factory.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/public/tab_dialog_manager.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/test/test_browser_dialog.h"
#include "components/autofill/content/browser/content_autofill_client.h"
#include "components/autofill/core/browser/metrics/autofill_metrics.h"
#include "components/autofill/core/browser/ui/payments/autofill_progress_dialog_controller_impl.h"
#include "components/autofill/core/browser/ui/payments/autofill_progress_dialog_view.h"
#include "components/autofill/core/browser/ui/payments/autofill_progress_ui_type.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "ui/base/models/dialog_model.h"
#include "ui/base/mojom/ui_base_types.mojom-shared.h"
#include "ui/base/page_transition_types.h"
#include "ui/views/bubble/bubble_dialog_model_host.h"
#include "ui/views/test/widget_test.h"
#include "ui/views/widget/widget.h"
#include "url/gurl.h"
#include "url/url_constants.h"

namespace autofill {

class AutofillProgressDialogViewsBrowserTest
    : public DialogBrowserTest,
      public testing::WithParamInterface<std::string> {
 public:
  AutofillProgressDialogViewsBrowserTest() = default;
  ~AutofillProgressDialogViewsBrowserTest() override = default;
  AutofillProgressDialogViewsBrowserTest(
      const AutofillProgressDialogViewsBrowserTest&) = delete;
  AutofillProgressDialogViewsBrowserTest& operator=(
      const AutofillProgressDialogViewsBrowserTest&) = delete;

  AutofillProgressUiType GetDialogType() const {
    if (GetParam() == "VirtualCardUnmask") {
      return AutofillProgressUiType::kVirtualCardUnmaskProgressUi;
    } else if (GetParam() == "ServerCardUnmask") {
      return AutofillProgressUiType::kServerCardUnmaskProgressUi;
    } else if (GetParam() == "3dsFetchVirtualCard") {
      return AutofillProgressUiType::k3dsFetchVcnProgressUi;
    } else if (GetParam() == "CardInfoRetrievalEnrolledUnmask") {
      return AutofillProgressUiType::kCardInfoRetrievalEnrolledUnmaskProgressUi;
    } else if (GetParam() == "BnplFetchVirtualCard") {
      return AutofillProgressUiType::kBnplFetchVcnProgressUi;
    }
    NOTREACHED();
  }

  std::string GetDialogTypeStringForLogging() const {
    return std::string(
        AutofillMetrics::GetDialogTypeStringForLogging(GetDialogType()));
  }

  void ShowUi(const std::string& name) override {
    client()->ShowAutofillProgressDialog(GetDialogType(), base::DoNothing());
  }

  AutofillProgressDialogViewDesktop* GetDialogView() {
    DCHECK(controller());

    AutofillProgressDialogView* dialog_view =
        controller()->autofill_progress_dialog_view();
    if (!dialog_view) {
      return nullptr;
    }

    return static_cast<AutofillProgressDialogViewDesktop*>(dialog_view);
  }

  AutofillProgressDialogControllerImpl* controller() const {
    return client()->AutofillProgressDialogControllerForTesting();
  }

  payments::ChromePaymentsAutofillClient* client() const {
    auto* client = ContentAutofillClient::FromWebContents(web_contents());
    // On Desktop and Clank, the PaymentsAutofillClient can only be a
    // ChromePaymentsAutofillClient.
    return static_cast<payments::ChromePaymentsAutofillClient*>(
        client->GetPaymentsAutofillClient());
  }

  content::WebContents* web_contents() const {
    return browser()->GetTabStripModel()->GetActiveWebContents();
  }
};

IN_PROC_BROWSER_TEST_P(AutofillProgressDialogViewsBrowserTest,
                       InvokeUi_VirtualCardUnmask) {
  base::HistogramTester histogram_tester;
  ShowAndVerifyUi();
  histogram_tester.ExpectUniqueSample(
      base::StrCat({"Autofill.ProgressDialog.", GetDialogTypeStringForLogging(),
                    ".Shown"}),
      true, 1);
}

// Ensures closing current tab while dialog being visible is correctly handle
// and the browser won't crash.
IN_PROC_BROWSER_TEST_P(AutofillProgressDialogViewsBrowserTest,
                       CloseTabWhileDialogShowing) {
  base::HistogramTester histogram_tester;
  ShowUi(GetDialogTypeStringForLogging());
  ASSERT_TRUE(VerifyUi());
  web_contents()->Close();
  base::RunLoop().RunUntilIdle();
  histogram_tester.ExpectUniqueSample(
      base::StrCat({"Autofill.ProgressDialog.", GetDialogTypeStringForLogging(),
                    ".Shown"}),
      true, 1);
  histogram_tester.ExpectUniqueSample(
      base::StrCat({"Autofill.ProgressDialog.", GetDialogTypeStringForLogging(),
                    ".Result"}),
      true, 1);
}

// Ensures closing browser while dialog being visible is correctly handled and
// the browser won't crash.
IN_PROC_BROWSER_TEST_P(AutofillProgressDialogViewsBrowserTest,
                       CloseBrowserWhileDialogShowing) {
  base::HistogramTester histogram_tester;
  ShowUi(GetDialogTypeStringForLogging());
  ASSERT_TRUE(VerifyUi());
  browser()->GetWindow()->Close();
  base::RunLoop().RunUntilIdle();
  histogram_tester.ExpectUniqueSample(
      base::StrCat({"Autofill.ProgressDialog.", GetDialogTypeStringForLogging(),
                    ".Shown"}),
      true, 1);
  histogram_tester.ExpectUniqueSample(
      base::StrCat({"Autofill.ProgressDialog.", GetDialogTypeStringForLogging(),
                    ".Result"}),
      true, 1);
}

// Ensures clicking on the cancel button is correctly handled.
IN_PROC_BROWSER_TEST_P(AutofillProgressDialogViewsBrowserTest,
                       ClickCancelButton) {
  base::HistogramTester histogram_tester;
  ShowUi(GetDialogTypeStringForLogging());
  ASSERT_TRUE(VerifyUi());
  auto* dialog_view = GetDialogView();
  ASSERT_TRUE(dialog_view);
  views::test::WidgetDestroyedWaiter destroyed_waiter(
      dialog_view->GetWidgetForTesting());
  GetDialogView()->CancelDialogForTesting();
  destroyed_waiter.Wait();
  EXPECT_FALSE(GetDialogView());
  histogram_tester.ExpectUniqueSample(
      base::StrCat({"Autofill.ProgressDialog.", GetDialogTypeStringForLogging(),
                    ".Shown"}),
      true, 1);
  histogram_tester.ExpectUniqueSample(
      base::StrCat({"Autofill.ProgressDialog.", GetDialogTypeStringForLogging(),
                    ".Result"}),
      true, 1);
}

// Ensures the dialog closing with confirmation works properly.
IN_PROC_BROWSER_TEST_P(AutofillProgressDialogViewsBrowserTest,
                       CloseDialogWithConfirmation) {
  base::HistogramTester histogram_tester;
  ShowUi(GetDialogTypeStringForLogging());
  ASSERT_TRUE(VerifyUi());
  auto* dialog_view = GetDialogView();
  ASSERT_TRUE(dialog_view);
  views::test::WidgetDestroyedWaiter destroyed_waiter(
      dialog_view->GetWidgetForTesting());
  base::MockOnceClosure no_interactive_authentication_callback;
  EXPECT_CALL(no_interactive_authentication_callback, Run).Times(1);
  controller()->DismissDialog(
      /*show_confirmation_before_closing=*/true,
      /*no_interactive_authentication_callback=*/
      no_interactive_authentication_callback.Get());
  destroyed_waiter.Wait();
  EXPECT_FALSE(GetDialogView());
  testing::Mock::VerifyAndClearExpectations(
      &no_interactive_authentication_callback);
  histogram_tester.ExpectUniqueSample(
      base::StrCat({"Autofill.ProgressDialog.", GetDialogTypeStringForLogging(),
                    ".Shown"}),
      true, 1);
  histogram_tester.ExpectUniqueSample(
      base::StrCat({"Autofill.ProgressDialog.", GetDialogTypeStringForLogging(),
                    ".Result"}),
      false, 1);
}

// Ensures that if replacing an existing progress dialog synchronously closes
// the tab via its cancel callback, the browser does not crash or
// use-after-free.
IN_PROC_BROWSER_TEST_P(AutofillProgressDialogViewsBrowserTest,
                       CloseTabDuringDialogReplace) {
  ASSERT_TRUE(
      AddTabAtIndex(1, GURL(url::kAboutBlankURL), ui::PAGE_TRANSITION_TYPED));
  ASSERT_EQ(2, browser()->GetTabStripModel()->count());

  client()->ShowAutofillProgressDialog(
      GetDialogType(), base::BindLambdaForTesting([&]() {
        browser()->GetTabStripModel()->CloseWebContentsAt(
            browser()->GetTabStripModel()->active_index(),
            TabCloseTypes::CLOSE_NONE);
      }));
  ASSERT_TRUE(VerifyUi());

  // Replacing the dialog destroys the old controller and invokes its cancel
  // callback, closing the tab synchronously.
  client()->ShowAutofillProgressDialog(GetDialogType(), base::DoNothing());
  EXPECT_EQ(1, browser()->GetTabStripModel()->count());
}

// Ensures that if replacing an existing tab-modal dialog synchronously closes
// the tab during `ShowDialog()`, the browser does not crash or use-after-free.
IN_PROC_BROWSER_TEST_P(AutofillProgressDialogViewsBrowserTest,
                       CloseTabWhenReplacingExistingTabModal) {
  ASSERT_TRUE(
      AddTabAtIndex(1, GURL(url::kAboutBlankURL), ui::PAGE_TRANSITION_TYPED));
  ASSERT_EQ(2, browser()->GetTabStripModel()->count());

  auto existing_delegate = views::BubbleDialogModelHost::CreateModal(
      ui::DialogModel::Builder().Build(), ui::mojom::ModalType::kChild);
  existing_delegate->SetOwnershipOfNewWidget(
      views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  auto params = std::make_unique<tabs::TabDialogManager::Params>();
  params->block_new_modal = false;
  auto* tab_interface = tabs::TabInterface::GetFromContents(web_contents());
  std::unique_ptr<views::Widget> existing_widget =
      tabs::TabDialogManager::From(tab_interface)
          ->CreateAndShowDialog(existing_delegate.release(), std::move(params));
  existing_widget->MakeCloseSynchronous(
      base::BindLambdaForTesting([&](views::Widget::ClosedReason) {
        existing_widget.reset();
        browser()->GetTabStripModel()->CloseWebContentsAt(
            browser()->GetTabStripModel()->active_index(),
            TabCloseTypes::CLOSE_NONE);
      }));

  // Showing the progress dialog replaces `existing_widget`, closing the tab
  // synchronously during `CreateAndShowDialog()`.
  client()->ShowAutofillProgressDialog(GetDialogType(), base::DoNothing());
  EXPECT_EQ(1, browser()->GetTabStripModel()->count());
}

INSTANTIATE_TEST_SUITE_P(,
                         AutofillProgressDialogViewsBrowserTest,
                         testing::Values("VirtualCardUnmask",
                                         "ServerCardUnmask",
                                         "3dsFetchVirtualCard",
                                         "CardInfoRetrievalEnrolledUnmask",
                                         "BnplFetchVirtualCard"));

}  // namespace autofill
