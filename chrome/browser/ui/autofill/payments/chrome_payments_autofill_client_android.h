// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_AUTOFILL_PAYMENTS_CHROME_PAYMENTS_AUTOFILL_CLIENT_ANDROID_H_
#define CHROME_BROWSER_UI_AUTOFILL_PAYMENTS_CHROME_PAYMENTS_AUTOFILL_CLIENT_ANDROID_H_

#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

#include "base/containers/span.h"
#include "base/functional/callback_forward.h"
#include "base/i18n/language_tag.h"
#include "base/memory/weak_ptr.h"
#include "chrome/browser/ui/autofill/payments/chrome_payments_autofill_client.h"
#include "components/autofill/core/browser/payments/legal_message_line.h"
#include "components/autofill/core/browser/ui/payments/payments_ui_closed_reasons.h"

class AccountInfo;

namespace url {
class Origin;
}  // namespace url

namespace autofill {

struct AutofillErrorDialogContext;
class AutofillWalletReminderNoticeBottomSheetBridge;
class BnplIssuer;
class ContentAutofillClient;
struct FilledCardInformationBubbleOptions;
class Iban;
class LoyaltyCard;
struct Suggestion;
class TouchToFillPaymentMethodController;
class TouchToFillPaymentMethodDelegate;

namespace payments {

struct BnplIssuerContext;
class BnplStrategy;
struct BnplTosModel;
class BnplUiDelegate;
class PaymentsChurnedUsersControllerAndroid;

// Android implementation of PaymentsAutofillClient for Chrome (Clank). Owned
// by ChromeAutofillClient.
class ChromePaymentsAutofillClientAndroid
    : public ChromePaymentsAutofillClient {
 public:
  explicit ChromePaymentsAutofillClientAndroid(ContentAutofillClient* client);
  ChromePaymentsAutofillClientAndroid(
      const ChromePaymentsAutofillClientAndroid&) = delete;
  ChromePaymentsAutofillClientAndroid& operator=(
      const ChromePaymentsAutofillClientAndroid&) = delete;
  ~ChromePaymentsAutofillClientAndroid() override;

  // PaymentsAutofillClient:
  void OnCardDataAvailable(const FilledCardInformationBubbleOptions& options,
                           const url::Origin& origin) final;
  bool ShowTouchToFillCreditCard(
      base::WeakPtr<TouchToFillPaymentMethodDelegate> delegate,
      base::span<const Suggestion> suggestions) final;
  bool ShowTouchToFillIban(
      base::WeakPtr<TouchToFillPaymentMethodDelegate> delegate,
      base::span<const Iban> ibans_to_suggest) final;
  bool ShowTouchToFillAffiliatedLoyaltyCard(
      base::WeakPtr<TouchToFillPaymentMethodDelegate> delegate,
      std::vector<LoyaltyCard> loyalty_cards_to_suggest) final;
  bool ShowTouchToFillForAllLoyaltyCards(
      base::WeakPtr<TouchToFillPaymentMethodDelegate> delegate,
      std::vector<LoyaltyCard> loyalty_cards_to_suggest) final;
  bool OnPurchaseAmountExtracted(
      base::span<const BnplIssuerContext> bnpl_issuer_contexts,
      std::optional<int64_t> extracted_amount,
      bool is_amount_supported_by_any_issuer,
      const std::optional<base::i18n::LanguageTag>& app_locale,
      base::OnceCallback<void(BnplIssuer)> selected_issuer_callback,
      base::OnceClosure cancel_callback) final;
  bool ShowTouchToFillProgress(base::OnceClosure cancel_callback) final;
  void CloseTouchToFillProgress() final;
  bool ShowTouchToFillBnplIssuers(
      base::span<const BnplIssuerContext> bnpl_issuer_contexts,
      const base::i18n::LanguageTag& app_locale,
      base::OnceCallback<void(BnplIssuer)> selected_issuer_callback,
      base::OnceClosure cancel_callback) final;
  bool ShowTouchToFillBnplTos(BnplTosModel bnpl_tos_model,
                              base::OnceClosure accept_callback,
                              base::OnceClosure cancel_callback) final;
  bool ShowTouchToFillError(const AutofillErrorDialogContext& context) final;
  void HideTouchToFillPaymentMethod() final;
  void SetTouchToFillVisible(bool visible) final;
  BnplStrategy* GetBnplStrategy() final;
  BnplUiDelegate* GetBnplUiDelegate() final;
  void ShowPaymentsChurnedUsersUI(
      AccountInfo account_info,
      base::OnceCallback<void(PaymentsUiClosedReason)> closed_callback) final;
  void ShowWalletReminderNotice(LegalMessageLines legal_message_lines) final;

  // ChromePaymentsAutofillClientAndroid-specific:
  TouchToFillPaymentMethodController* GetTouchToFillPaymentMethodController();

 private:
  friend class ChromePaymentsAutofillClientAndroidTestApi;
  AutofillWalletReminderNoticeBottomSheetBridge*
  GetOrCreateWalletReminderNoticeBridge();

  // The PaymentsChurnedUsersControllerAndroid used to handle the resurrection
  // UI in the Payments Churned Users flow.
  std::unique_ptr<PaymentsChurnedUsersControllerAndroid>
      payments_churned_users_controller_;

  std::unique_ptr<AutofillWalletReminderNoticeBottomSheetBridge>
      autofill_wallet_reminder_notice_bottom_sheet_bridge_;

  std::unique_ptr<TouchToFillPaymentMethodController>
      touch_to_fill_payment_method_controller_;

  // The `BnplStrategy` used to determine the next step in a BNPL flow.
  // Lazily initialized: access only through `GetBnplStrategy()`.
  std::unique_ptr<BnplStrategy> bnpl_strategy_;

  // The `BnplUiDelegate` used to handle the UI in the BNPL flow.
  // Lazily initialized: access only through `GetBnplUiDelegate()`.
  std::unique_ptr<BnplUiDelegate> bnpl_ui_delegate_;
};

}  // namespace payments
}  // namespace autofill

#endif  // CHROME_BROWSER_UI_AUTOFILL_PAYMENTS_CHROME_PAYMENTS_AUTOFILL_CLIENT_ANDROID_H_
