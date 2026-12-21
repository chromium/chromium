// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/payments/secure_payment_confirmation_browsertest_base.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "base/functional/callback_helpers.h"
#include "base/run_loop.h"
#include "base/strings/strcat.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/bind.h"
#include "base/types/expected.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "components/keyed_service/core/service_access_type.h"
#include "components/payments/core/features.h"
#include "components/payments/core/secure_payment_confirmation_credential.h"
#include "components/payments/core/web_payments_web_data_service.h"
#include "components/strings/grit/components_strings.h"
#include "components/web_modal/web_contents_modal_dialog_manager.h"
#include "components/webdata/common/web_data_results.h"
#include "components/webdata/common/web_data_service_base.h"
#include "components/webdata_services/web_data_service_wrapper_factory.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/content_features.h"
#include "content/public/test/browser_test_utils.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/base_window.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/mojom/ui_base_types.mojom-shared.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_delegate.h"

namespace payments {

SecurePaymentConfirmationBrowserTestBase::
    SecurePaymentConfirmationBrowserTestBase() {
  // Enable debug mode so SPC can proceed without a real OS platform
  // authenticator, and force credential lookup to use WebPaymentsWebDataService
  // (where CreateSpcCredential() seeds a test credential) instead of OS
  // storage.
  feature_list_.InitWithFeaturesAndParameters(
      /*enabled_features=*/
      {{::features::kSecurePaymentConfirmation, {}},
       {::features::kSecurePaymentConfirmationDebug, {}},
       {features::kSecurePaymentConfirmationCredentialDiscoveryMode,
        {{"mode", features::CredentialDiscoveryModeToString(
                      features::CredentialDiscoveryMode::kUserDatabaseOnly)}}}},
      /*disabled_features=*/
      {features::kSecurePaymentConfirmationStoreCredentialsInOS});
}

SecurePaymentConfirmationBrowserTestBase::
    ~SecurePaymentConfirmationBrowserTestBase() = default;

testing::AssertionResult
SecurePaymentConfirmationBrowserTestBase::CreateSpcCredential() {
  testing::AssertionResult credential_added =
      testing::AssertionFailure() << "SPC credential DB callback did not run.";
  base::RunLoop db_run_loop;
  webdata_services::WebDataServiceWrapperFactory::
      GetWebPaymentsWebDataServiceForBrowserContext(
          GetActiveWebContents()->GetBrowserContext(),
          ServiceAccessType::EXPLICIT_ACCESS)
          ->AddSecurePaymentConfirmationCredential(
              std::make_unique<SecurePaymentConfirmationCredential>(
                  std::vector<uint8_t>{'c', 'r', 'e', 'd'}, "a.com",
                  std::vector<uint8_t>{'u', 's', 'e', 'r'}),
              base::BindLambdaForTesting([&db_run_loop, &credential_added](
                                             WebDataServiceBase::Handle,
                                             std::unique_ptr<WDTypedResult>
                                                 result) {
                base::ScopedClosureRunner quit(db_run_loop.QuitClosure());
                if (!result) {
                  credential_added =
                      testing::AssertionFailure()
                      << "AddSecurePaymentConfirmationCredential returned "
                         "null result.";
                  return;
                }
                if (result->GetType() != BOOL_RESULT) {
                  credential_added = testing::AssertionFailure()
                                     << "Unexpected WDTypedResult type: "
                                     << result->GetType();
                  return;
                }
                if (!static_cast<WDResult<bool>*>(result.get())->GetValue()) {
                  credential_added =
                      testing::AssertionFailure()
                      << "AddSecurePaymentConfirmationCredential returned "
                         "false.";
                  return;
                }
                credential_added = testing::AssertionSuccess();
              }));
  db_run_loop.Run();
  return credential_added;
}

testing::AssertionResult
SecurePaymentConfirmationBrowserTestBase::CreateSpcRequest() {
  return content::ExecJs(
      GetActiveWebContents(),
      "window.spcRequest = new PaymentRequest("
      "    getTestMethodData(),"
      "    {total: {label: 'Total', amount: {currency: 'USD', "
      "value: '0.01'}}});");
}

void SecurePaymentConfirmationBrowserTestBase::ShowSpcDialogAsync() {
  content::ExecuteScriptAsync(GetActiveWebContents(),
                              "window.spcRequest.show().catch(() => {});");
}

base::expected<views::Widget*, std::string>
SecurePaymentConfirmationBrowserTestBase::ShowSpcDialog() {
  ResetEventWaiter(DialogEvent::UI_DISPLAYED);
  ShowSpcDialogAsync();
  if (!WaitForObservedEvent()) {
    return base::unexpected("Timed out waiting for SPC dialog UI_DISPLAYED.");
  }

  views::Widget* browser_widget = views::Widget::GetWidgetForNativeWindow(
      browser()->GetWindow()->GetNativeWindow());
  if (!browser_widget) {
    return base::unexpected("Browser widget not found.");
  }

  // Locate the SPC widget via owned child-modal widgets rather than through
  // SecurePaymentConfirmationDialogView internals so this helper stays
  // decoupled from the dialog's ownership model.
  views::Widget* spc_widget = nullptr;
  for (views::Widget* widget :
       views::Widget::GetAllOwnedWidgets(browser_widget->GetNativeView())) {
    if (widget->widget_delegate() &&
        widget->widget_delegate()->GetModalType() ==
            ui::mojom::ModalType::kChild) {
      if (spc_widget) {
        return base::unexpected("Expected exactly one child modal widget.");
      }
      spc_widget = widget;
    }
  }
  if (!spc_widget) {
    return base::unexpected("Child modal SPC widget not found.");
  }

  const std::u16string title =
      spc_widget->widget_delegate()->GetAccessibleWindowTitle();
  if (title !=
          l10n_util::GetStringUTF16(IDS_SECURE_PAYMENT_CONFIRMATION_TITLE) &&
      title != l10n_util::GetStringUTF16(
                   IDS_SECURE_PAYMENT_CONFIRMATION_INFORM_ONLY_TITLE)) {
    return base::unexpected(base::StrCat(
        {"Unexpected SPC dialog title: ", base::UTF16ToUTF8(title)}));
  }

  EXPECT_EQ(1u, GetPaymentRequests().size());
  EXPECT_TRUE(web_modal::WebContentsModalDialogManager::FromWebContents(
                  GetActiveWebContents())
                  ->IsDialogActive());
  return spc_widget;
}

testing::AssertionResult
SecurePaymentConfirmationBrowserTestBase::AbortSpcRequest() {
  return content::ExecJs(GetActiveWebContents(), "window.spcRequest.abort()");
}

}  // namespace payments
