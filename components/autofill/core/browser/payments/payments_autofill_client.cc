// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/core/browser/payments/payments_autofill_client.h"

#include "base/notreached.h"
#include "components/autofill/core/browser/data_model/payments/bnpl_issuer.h"
#include "components/autofill/core/browser/data_model/valuables/loyalty_card.h"
#include "components/autofill/core/browser/payments/bnpl_util.h"
#include "components/autofill/core/browser/payments/virtual_card_enrollment_manager.h"
#include "components/autofill/core/browser/ui/payments/payments_ui_closed_reasons.h"
#include "components/signin/public/identity_manager/account_info.h"

namespace autofill::payments {

PaymentsAutofillClient::~PaymentsAutofillClient() = default;

PaymentsAutofillClient::UserProvidedCardDetails::UserProvidedCardDetails() =
    default;

PaymentsAutofillClient::UserProvidedCardDetails::UserProvidedCardDetails(
    const UserProvidedCardDetails&) = default;

PaymentsAutofillClient::UserProvidedCardDetails&
PaymentsAutofillClient::UserProvidedCardDetails::operator=(
    const UserProvidedCardDetails&) = default;

PaymentsAutofillClient::UserProvidedCardDetails::UserProvidedCardDetails(
    UserProvidedCardDetails&&) = default;

PaymentsAutofillClient::UserProvidedCardDetails&
PaymentsAutofillClient::UserProvidedCardDetails::operator=(
    UserProvidedCardDetails&&) = default;

PaymentsAutofillClient::UserProvidedCardDetails::~UserProvidedCardDetails() =
    default;

PaymentsAutofillClient::UserProvidedCardSaveAndFillDetails::
    UserProvidedCardSaveAndFillDetails() = default;

PaymentsAutofillClient::UserProvidedCardSaveAndFillDetails::
    UserProvidedCardSaveAndFillDetails(
        const UserProvidedCardSaveAndFillDetails&) = default;

PaymentsAutofillClient::UserProvidedCardSaveAndFillDetails&
PaymentsAutofillClient::UserProvidedCardSaveAndFillDetails::operator=(
    const UserProvidedCardSaveAndFillDetails&) = default;

PaymentsAutofillClient::UserProvidedCardSaveAndFillDetails::
    ~UserProvidedCardSaveAndFillDetails() = default;

const AutofillOfferManager* PaymentsAutofillClient::GetAutofillOfferManager()
    const {
  return const_cast<PaymentsAutofillClient*>(this)->GetAutofillOfferManager();
}

bool PaymentsAutofillClient::ShowTouchToFillCreditCard(
    base::WeakPtr<TouchToFillPaymentMethodDelegate> delegate,
    base::span<const Suggestion> suggestions) {
  NOTREACHED();
}

bool PaymentsAutofillClient::ShowTouchToFillIban(
    base::WeakPtr<TouchToFillPaymentMethodDelegate> delegate,
    base::span<const Iban> ibans_to_suggest) {
  NOTREACHED();
}

bool PaymentsAutofillClient::ShowTouchToFillAffiliatedLoyaltyCard(
    base::WeakPtr<TouchToFillPaymentMethodDelegate> delegate,
    std::vector<LoyaltyCard> loyalty_cards_to_suggest) {
  NOTREACHED();
}

bool PaymentsAutofillClient::ShowTouchToFillForAllLoyaltyCards(
    base::WeakPtr<TouchToFillPaymentMethodDelegate> delegate,
    std::vector<LoyaltyCard> loyalty_cards_to_suggest) {
  NOTREACHED();
}

bool PaymentsAutofillClient::OnPurchaseAmountExtracted(
    base::span<const BnplIssuerContext> bnpl_issuer_contexts,
    std::optional<int64_t> extracted_amount,
    bool is_amount_supported_by_any_issuer,
    const std::optional<base::i18n::LanguageTag>& app_locale,
    base::OnceCallback<void(BnplIssuer)> selected_issuer_callback,
    base::OnceClosure cancel_callback) {
  NOTREACHED();
}

bool PaymentsAutofillClient::ShowTouchToFillProgress(
    base::OnceClosure cancel_callback) {
  NOTREACHED();
}

bool PaymentsAutofillClient::ShowTouchToFillBnplIssuers(
    base::span<const BnplIssuerContext> bnpl_issuer_contexts,
    const base::i18n::LanguageTag& app_locale,
    base::OnceCallback<void(BnplIssuer)> selected_issuer_callback,
    base::OnceClosure cancel_callback) {
  NOTREACHED();
}

bool PaymentsAutofillClient::ShowTouchToFillBnplTos(
    BnplTosModel bnpl_tos_model,
    base::OnceClosure accept_callback,
    base::OnceClosure cancel_callback) {
  NOTREACHED();
}

bool PaymentsAutofillClient::ShowTouchToFillError(
    const AutofillErrorDialogContext& context) {
  NOTREACHED();
}

void PaymentsAutofillClient::HideTouchToFillPaymentMethod() {
  NOTREACHED();
}

void PaymentsAutofillClient::SetTouchToFillVisible(bool visible) {
  NOTREACHED();
}

const PaymentsDataManager& PaymentsAutofillClient::GetPaymentsDataManager()
    const {
  return const_cast<PaymentsAutofillClient*>(this)->GetPaymentsDataManager();
}

const SaveAndFillManager* PaymentsAutofillClient::GetSaveAndFillManager()
    const {
  return const_cast<PaymentsAutofillClient*>(this)->GetSaveAndFillManager();
}

void PaymentsAutofillClient::ShowWalletReminderNotice(
    LegalMessageLines legal_message_lines) {}

void PaymentsAutofillClient::CloseTouchToFillProgress() {}

WalletReminderNoticeManager*
PaymentsAutofillClient::GetWalletReminderNoticeManager() {
  return nullptr;
}

void PaymentsAutofillClient::ShowPaymentsChurnedUsersUI(
    AccountInfo account_info,
    base::OnceCallback<void(PaymentsUiClosedReason)> closed_callback) {}

}  // namespace autofill::payments
