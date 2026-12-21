// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_AUTOFILL_PAYMENTS_CHROME_PAYMENTS_AUTOFILL_CLIENT_DESKTOP_H_
#define CHROME_BROWSER_UI_AUTOFILL_PAYMENTS_CHROME_PAYMENTS_AUTOFILL_CLIENT_DESKTOP_H_

#include <memory>

#include "base/functional/callback_forward.h"
#include "chrome/browser/ui/autofill/payments/chrome_payments_autofill_client.h"
#include "components/autofill/core/browser/payments/legal_message_line.h"
#include "components/autofill/core/browser/ui/payments/payments_ui_closed_reasons.h"

class AccountInfo;

namespace url {
class Origin;
}  // namespace url

namespace autofill {

class ContentAutofillClient;
struct FilledCardInformationBubbleOptions;

namespace payments {

class BnplStrategy;
class BnplUiDelegate;

// Desktop implementation of PaymentsAutofillClient for Chrome. Owned by
// ChromeAutofillClient.
class ChromePaymentsAutofillClientDesktop
    : public ChromePaymentsAutofillClient {
 public:
  explicit ChromePaymentsAutofillClientDesktop(ContentAutofillClient* client);
  ChromePaymentsAutofillClientDesktop(
      const ChromePaymentsAutofillClientDesktop&) = delete;
  ChromePaymentsAutofillClientDesktop& operator=(
      const ChromePaymentsAutofillClientDesktop&) = delete;
  ~ChromePaymentsAutofillClientDesktop() override;

  // PaymentsAutofillClient:
  void OnCardDataAvailable(const FilledCardInformationBubbleOptions& options,
                           const url::Origin& origin) final;
  BnplStrategy* GetBnplStrategy() final;
  BnplUiDelegate* GetBnplUiDelegate() final;
  void ShowPaymentsChurnedUsersUI(
      AccountInfo account_info,
      base::OnceCallback<void(PaymentsUiClosedReason)> closed_callback) final;
  void ShowWalletReminderNotice(LegalMessageLines legal_message_lines) final;

 private:
  // The `BnplStrategy` used to determine the next step in a BNPL flow.
  // Lazily initialized: access only through `GetBnplStrategy()`.
  std::unique_ptr<BnplStrategy> bnpl_strategy_;

  // The `BnplUiDelegate` used to handle the UI in the BNPL flow.
  // Lazily initialized: access only through `GetBnplUiDelegate()`.
  std::unique_ptr<BnplUiDelegate> bnpl_ui_delegate_;
};

}  // namespace payments
}  // namespace autofill

#endif  // CHROME_BROWSER_UI_AUTOFILL_PAYMENTS_CHROME_PAYMENTS_AUTOFILL_CLIENT_DESKTOP_H_
