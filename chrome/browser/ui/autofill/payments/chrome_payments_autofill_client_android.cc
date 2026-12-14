// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/autofill/payments/chrome_payments_autofill_client_android.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <utility>

#include "base/containers/span.h"
#include "base/functional/callback.h"
#include "base/i18n/language_tag.h"
#include "chrome/browser/touch_to_fill/autofill/android/touch_to_fill_payment_method_controller.h"
#include "chrome/browser/touch_to_fill/autofill/android/touch_to_fill_payment_method_view.h"
#include "chrome/browser/ui/android/autofill/autofill_wallet_reminder_notice_bottom_sheet_bridge.h"
#include "chrome/browser/ui/autofill/payments/android_bnpl_ui_delegate.h"
#include "chrome/browser/ui/autofill/payments/payments_churned_users_controller_android.h"
#include "components/autofill/content/browser/content_autofill_client.h"
#include "components/autofill/core/browser/data_model/payments/bnpl_issuer.h"
#include "components/autofill/core/browser/payments/android_bnpl_strategy.h"
#include "components/autofill/core/browser/payments/autofill_error_dialog_context.h"
#include "components/autofill/core/browser/payments/bnpl_util.h"
#include "components/autofill/core/browser/ui/payments/autofill_error_dialog_controller_impl.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "content/public/browser/web_contents.h"
#include "ui/android/window_android.h"

namespace autofill::payments {

// static
std::unique_ptr<ChromePaymentsAutofillClient>
ChromePaymentsAutofillClient::Create(ContentAutofillClient* client) {
  return std::make_unique<ChromePaymentsAutofillClientAndroid>(client);
}

ChromePaymentsAutofillClientAndroid::ChromePaymentsAutofillClientAndroid(
    ContentAutofillClient* client)
    : ChromePaymentsAutofillClient(client) {}

ChromePaymentsAutofillClientAndroid::~ChromePaymentsAutofillClientAndroid() =
    default;

bool ChromePaymentsAutofillClientAndroid::OnPurchaseAmountExtracted(
    base::span<const BnplIssuerContext> bnpl_issuer_contexts,
    std::optional<int64_t> extracted_amount,
    bool is_amount_supported_by_any_issuer,
    const std::optional<base::i18n::LanguageTag>& app_locale,
    base::OnceCallback<void(BnplIssuer)> selected_issuer_callback,
    base::OnceClosure cancel_callback) {
  return GetTouchToFillPaymentMethodController()->OnPurchaseAmountExtracted(
      bnpl_issuer_contexts, extracted_amount, is_amount_supported_by_any_issuer,
      app_locale, std::move(selected_issuer_callback),
      std::move(cancel_callback));
}

bool ChromePaymentsAutofillClientAndroid::ShowTouchToFillProgress(
    base::OnceClosure cancel_callback) {
  // TTF should already be shown, so pass nullptr for `view`.
  return GetTouchToFillPaymentMethodController()->ShowProgressScreen(
      /*view=*/nullptr, std::move(cancel_callback));
}

void ChromePaymentsAutofillClientAndroid::CloseTouchToFillProgress() {
  GetTouchToFillPaymentMethodController()->CloseProgressScreen();
}

bool ChromePaymentsAutofillClientAndroid::ShowTouchToFillBnplIssuers(
    base::span<const BnplIssuerContext> bnpl_issuer_contexts,
    const base::i18n::LanguageTag& app_locale,
    base::OnceCallback<void(BnplIssuer)> selected_issuer_callback,
    base::OnceClosure cancel_callback) {
  return GetTouchToFillPaymentMethodController()->ShowBnplIssuers(
      bnpl_issuer_contexts, app_locale, std::move(selected_issuer_callback),
      std::move(cancel_callback));
}

bool ChromePaymentsAutofillClientAndroid::ShowTouchToFillBnplTos(
    BnplTosModel bnpl_tos_model,
    base::OnceClosure accept_callback,
    base::OnceClosure cancel_callback) {
  return GetTouchToFillPaymentMethodController()->ShowBnplIssuerTos(
      std::move(bnpl_tos_model), std::move(accept_callback),
      std::move(cancel_callback));
}

bool ChromePaymentsAutofillClientAndroid::ShowTouchToFillError(
    const AutofillErrorDialogContext& context) {
  // Use temporary `AutofillErrorDialogControllerImpl` to get error title and
  // description strings.
  AutofillErrorDialogControllerImpl autofill_error_dialog_controller(context);

  // TTF should already be shown, so pass nullptr for `view`.
  return GetTouchToFillPaymentMethodController()->ShowErrorScreen(
      /*view=*/nullptr, autofill_error_dialog_controller.GetTitle(),
      autofill_error_dialog_controller.GetDescription());
}

void ChromePaymentsAutofillClientAndroid::SetTouchToFillVisible(bool visible) {
  GetTouchToFillPaymentMethodController()->SetVisible(visible);
}

BnplStrategy* ChromePaymentsAutofillClientAndroid::GetBnplStrategy() {
  if (!bnpl_strategy_) {
    bnpl_strategy_ = std::make_unique<AndroidBnplStrategy>();
  }
  return bnpl_strategy_.get();
}

BnplUiDelegate* ChromePaymentsAutofillClientAndroid::GetBnplUiDelegate() {
  if (!bnpl_ui_delegate_) {
    bnpl_ui_delegate_ = std::make_unique<AndroidBnplUiDelegate>(this);
  }
  return bnpl_ui_delegate_.get();
}

void ChromePaymentsAutofillClientAndroid::ShowPaymentsChurnedUsersUI(
    AccountInfo account_info,
    base::OnceCallback<void(PaymentsUiClosedReason)> closed_callback) {
  if (!payments_churned_users_controller_) {
    payments_churned_users_controller_ =
        std::make_unique<PaymentsChurnedUsersControllerAndroid>(client());
  }
  payments_churned_users_controller_->ShowPaymentsChurnedUsersUI(
      std::move(account_info), std::move(closed_callback));
}

void ChromePaymentsAutofillClientAndroid::ShowWalletReminderNotice(
    LegalMessageLines legal_message_lines) {
  if (auto* bridge = GetOrCreateWalletReminderNoticeBridge()) {
    bridge->RequestShowContent(std::move(legal_message_lines));
  }
}

AutofillWalletReminderNoticeBottomSheetBridge*
ChromePaymentsAutofillClientAndroid::GetOrCreateWalletReminderNoticeBridge() {
  if (!autofill_wallet_reminder_notice_bottom_sheet_bridge_) {
    if (!web_contents()) {
      return nullptr;
    }
    if (auto* window_android = web_contents()->GetTopLevelNativeWindow()) {
      autofill_wallet_reminder_notice_bottom_sheet_bridge_ =
          std::make_unique<AutofillWalletReminderNoticeBottomSheetBridge>(
              window_android);
    }
  }
  return autofill_wallet_reminder_notice_bottom_sheet_bridge_.get();
}

}  // namespace autofill::payments
