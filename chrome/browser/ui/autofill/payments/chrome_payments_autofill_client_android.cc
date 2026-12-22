// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/autofill/payments/chrome_payments_autofill_client_android.h"

#include <algorithm>
#include <cstdint>
#include <iterator>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/i18n/language_tag.h"
#include "base/memory/weak_ptr.h"
#include "chrome/browser/feature_engagement/tracker_factory.h"
#include "chrome/browser/keyboard_accessory/android/accessory_sheet_enums.h"
#include "chrome/browser/keyboard_accessory/android/manual_filling_controller.h"
#include "chrome/browser/keyboard_accessory/android/payment_method_accessory_controller.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/touch_to_fill/autofill/android/touch_to_fill_payment_method_controller.h"
#include "chrome/browser/touch_to_fill/autofill/android/touch_to_fill_payment_method_controller_impl.h"
#include "chrome/browser/touch_to_fill/autofill/android/touch_to_fill_payment_method_view.h"
#include "chrome/browser/touch_to_fill/autofill/android/touch_to_fill_payment_method_view_impl.h"
#include "chrome/browser/ui/android/autofill/autofill_snackbar_controller_impl.h"
#include "chrome/browser/ui/android/autofill/autofill_snackbar_type.h"
#include "chrome/browser/ui/android/autofill/autofill_wallet_reminder_notice_bottom_sheet_bridge.h"
#include "chrome/browser/ui/autofill/payments/android_bnpl_ui_delegate.h"
#include "chrome/browser/ui/autofill/payments/payments_churned_users_controller_android.h"
#include "components/autofill/content/browser/content_autofill_client.h"
#include "components/autofill/core/browser/data_model/payments/bnpl_issuer.h"
#include "components/autofill/core/browser/data_model/payments/credit_card.h"
#include "components/autofill/core/browser/data_model/valuables/loyalty_card.h"
#include "components/autofill/core/browser/payments/android_bnpl_strategy.h"
#include "components/autofill/core/browser/payments/autofill_error_dialog_context.h"
#include "components/autofill/core/browser/payments/bnpl_util.h"
#include "components/autofill/core/browser/ui/payments/autofill_error_dialog_controller_impl.h"
#include "components/autofill/core/browser/ui/payments/bubble_show_options.h"
#include "components/feature_engagement/public/feature_constants.h"
#include "components/feature_engagement/public/tracker.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "content/public/browser/web_contents.h"
#include "ui/android/window_android.h"
#include "url/origin.h"

namespace autofill::payments {

// static
std::unique_ptr<ChromePaymentsAutofillClient>
ChromePaymentsAutofillClient::Create(ContentAutofillClient* client) {
  return std::make_unique<ChromePaymentsAutofillClientAndroid>(client);
}

ChromePaymentsAutofillClientAndroid::ChromePaymentsAutofillClientAndroid(
    ContentAutofillClient* client)
    : ChromePaymentsAutofillClient(client),
      touch_to_fill_payment_method_controller_(
          std::make_unique<TouchToFillPaymentMethodControllerImpl>(client)) {}

ChromePaymentsAutofillClientAndroid::~ChromePaymentsAutofillClientAndroid() =
    default;

void ChromePaymentsAutofillClientAndroid::OnCardDataAvailable(
    const FilledCardInformationBubbleOptions& options,
    const url::Origin& origin) {
  // Note that currently the snackbar is displayed only for virtual cards or
  // cards enrolled in card info retrieval. In the case for BNPL, it is a
  // one-time use virtual card.
  const AutofillSnackbarType type = [&] {
    if (options.filled_card.is_bnpl_card()) {
      return AutofillSnackbarType::kBnpl;
    }
    return options.filled_card.record_type() ==
                   CreditCard::RecordType::kVirtualCard
               ? AutofillSnackbarType::kVirtualCard
               : AutofillSnackbarType::kCardInfoRetrieval;
  }();

  // Credit card manual filling sheet should always be created on the Java side.
  // This happens after the first time `PaymentMethodAccessoryControllerImpl`
  // pushes data to the Java keyboard accessory. Before that, credit card manual
  // filling sheet doesn't exist on the java side. The data is pushed
  // asynchronously in `ManualFillingViewAndroid::OnItemsAvailable`. Manually
  // refresh credit card suggestions before the snackbar is shown so that the
  // credit card manual filling sheet can be opened from the snackbar.
  // TODO(crbug.com/430575808): Consider adding a synchronous version of the
  // `RefreshSuggestions` so that the race condition is removed completely.
  PaymentMethodAccessoryController::GetOrCreate(web_contents())
      ->RefreshSuggestions();

  client()->GetAutofillSnackbarController()->ShowPaymentsSnackbar(
      type, options.filled_card,
      base::BindOnce(
          [](base::WeakPtr<content::WebContents> contents) {
            if (!contents) {
              return;
            }
            ManualFillingController::GetOrCreate(contents.get())
                ->ShowAccessorySheetTab(AccessoryTabType::CREDIT_CARDS);
          },
          web_contents()->GetWeakPtr()));
}

bool ChromePaymentsAutofillClientAndroid::ShowTouchToFillCreditCard(
    base::WeakPtr<TouchToFillPaymentMethodDelegate> delegate,
    base::span<const Suggestion> suggestions) {
  // Create the manual filling controller which will be used to show the
  // unmasked virtual card details in the manual fallback.
  ManualFillingController::GetOrCreate(web_contents())
      ->UpdateSourceAvailability(
          ManualFillingController::FillingSource::CREDIT_CARD_FALLBACKS,
          !suggestions.empty());

  return GetTouchToFillPaymentMethodController()->ShowPaymentMethods(
      std::make_unique<TouchToFillPaymentMethodViewImpl>(web_contents()),
      delegate, suggestions);
}

bool ChromePaymentsAutofillClientAndroid::ShowTouchToFillIban(
    base::WeakPtr<TouchToFillPaymentMethodDelegate> delegate,
    base::span<const Iban> ibans_to_suggest) {
  return GetTouchToFillPaymentMethodController()->ShowIbans(
      std::make_unique<TouchToFillPaymentMethodViewImpl>(web_contents()),
      delegate, ibans_to_suggest);
}

bool ChromePaymentsAutofillClientAndroid::ShowTouchToFillAffiliatedLoyaltyCard(
    base::WeakPtr<TouchToFillPaymentMethodDelegate> delegate,
    std::vector<LoyaltyCard> loyalty_cards_to_suggest) {
  const url::Origin current_origin =
      client()->GetLastCommittedPrimaryMainFrameOrigin();

  std::vector<LoyaltyCard> affiliated_loyalty_cards;
  std::ranges::copy_if(loyalty_cards_to_suggest,
                       std::back_inserter(affiliated_loyalty_cards),
                       [&current_origin](const LoyaltyCard& card) {
                         return card.GetAffiliationCategory(current_origin) ==
                                LoyaltyCard::AffiliationCategory::kAffiliated;
                       });

  feature_engagement::Tracker* tracker =
      feature_engagement::TrackerFactory::GetForBrowserContext(
          Profile::FromBrowserContext(web_contents()->GetBrowserContext()));
  const bool first_time_usage =
      tracker && tracker->IsInitialized() &&
      tracker->WouldTriggerHelpUI(
          feature_engagement::kIPHAutofillEnableLoyaltyCardsFeature);

  const bool loyalty_cards_shown =
      GetTouchToFillPaymentMethodController()->ShowAffiliatedLoyaltyCards(
          std::make_unique<TouchToFillPaymentMethodViewImpl>(web_contents()),
          delegate, affiliated_loyalty_cards, loyalty_cards_to_suggest,
          first_time_usage);
  if (first_time_usage && loyalty_cards_shown) {
    tracker->NotifyEvent("keyboard_accessory_loyalty_cards_autofilled");
  }
  return loyalty_cards_shown;
}

bool ChromePaymentsAutofillClientAndroid::ShowTouchToFillForAllLoyaltyCards(
    base::WeakPtr<TouchToFillPaymentMethodDelegate> delegate,
    std::vector<LoyaltyCard> loyalty_cards_to_suggest) {
  return GetTouchToFillPaymentMethodController()->ShowAllLoyaltyCards(
      std::make_unique<TouchToFillPaymentMethodViewImpl>(web_contents()),
      delegate, loyalty_cards_to_suggest);
}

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

void ChromePaymentsAutofillClientAndroid::HideTouchToFillPaymentMethod() {
  GetTouchToFillPaymentMethodController()->Hide();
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

TouchToFillPaymentMethodController*
ChromePaymentsAutofillClientAndroid::GetTouchToFillPaymentMethodController() {
  return touch_to_fill_payment_method_controller_.get();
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
