// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/autofill/payments/chrome_payments_autofill_client_desktop.h"

#include <memory>
#include <utility>

#include "base/functional/callback.h"
#include "chrome/browser/ui/autofill/payments/desktop_bnpl_ui_delegate.h"
#include "chrome/browser/ui/autofill/payments/filled_card_information_bubble_controller_impl.h"
#include "chrome/browser/ui/autofill/payments/payments_churned_users_bubble_controller.h"
#include "chrome/browser/ui/autofill/payments/wallet_reminder_notice_bubble_controller.h"
#include "chrome/browser/ui/autofill/payments/wallet_reminder_notice_page_action_controller.h"
#include "components/autofill/core/browser/payments/desktop_bnpl_strategy.h"
#include "components/autofill/core/browser/ui/payments/bubble_show_options.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"

namespace autofill::payments {

// static
std::unique_ptr<ChromePaymentsAutofillClient>
ChromePaymentsAutofillClient::Create(ContentAutofillClient* client) {
  return std::make_unique<ChromePaymentsAutofillClientDesktop>(client);
}

ChromePaymentsAutofillClientDesktop::ChromePaymentsAutofillClientDesktop(
    ContentAutofillClient* client)
    : ChromePaymentsAutofillClient(client) {}

ChromePaymentsAutofillClientDesktop::~ChromePaymentsAutofillClientDesktop() =
    default;

void ChromePaymentsAutofillClientDesktop::OnCardDataAvailable(
    const FilledCardInformationBubbleOptions& options,
    const url::Origin& origin) {
  FilledCardInformationBubbleControllerImpl::CreateForWebContents(
      web_contents());
  FilledCardInformationBubbleControllerImpl* controller =
      FilledCardInformationBubbleControllerImpl::FromWebContents(
          web_contents());
  controller->SetupAndShowBubble(options);
}

BnplStrategy* ChromePaymentsAutofillClientDesktop::GetBnplStrategy() {
  if (!bnpl_strategy_) {
    bnpl_strategy_ = std::make_unique<DesktopBnplStrategy>();
  }
  return bnpl_strategy_.get();
}

BnplUiDelegate* ChromePaymentsAutofillClientDesktop::GetBnplUiDelegate() {
  if (!bnpl_ui_delegate_) {
    bnpl_ui_delegate_ = std::make_unique<DesktopBnplUiDelegate>(client());
  }
  return bnpl_ui_delegate_.get();
}

void ChromePaymentsAutofillClientDesktop::ShowPaymentsChurnedUsersUI(
    AccountInfo account_info,
    base::OnceCallback<void(PaymentsUiClosedReason)> closed_callback) {
  if (!web_contents()) {
    return;
  }
  tabs::TabInterface* tab_interface =
      tabs::TabInterface::MaybeGetFromContents(web_contents());
  if (!tab_interface) {
    return;
  }

  if (PaymentsChurnedUsersBubbleController* controller =
          PaymentsChurnedUsersBubbleController::From(*tab_interface)) {
    controller->Show(std::move(closed_callback), std::move(account_info));
  }
}

void ChromePaymentsAutofillClientDesktop::ShowWalletReminderNotice(
    LegalMessageLines legal_message_lines) {
  if (!web_contents()) {
    return;
  }
  tabs::TabInterface* tab_interface =
      tabs::TabInterface::MaybeGetFromContents(web_contents());
  if (!tab_interface) {
    return;
  }

  if (WalletReminderNoticePageActionController* page_action_controller =
          WalletReminderNoticePageActionController::From(*tab_interface)) {
    page_action_controller->Show();
  }

  if (WalletReminderNoticeBubbleController* bubble_controller =
          WalletReminderNoticeBubbleController::From(*tab_interface)) {
    bubble_controller->Show(std::move(legal_message_lines));
  }
}

}  // namespace autofill::payments
