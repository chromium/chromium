// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_PAYMENTS_SECURE_PAYMENT_CONFIRMATION_BROWSERTEST_BASE_H_
#define CHROME_BROWSER_UI_VIEWS_PAYMENTS_SECURE_PAYMENT_CONFIRMATION_BROWSERTEST_BASE_H_

#include <string>

#include "base/test/scoped_feature_list.h"
#include "base/types/expected.h"
#include "chrome/browser/ui/views/payments/payment_request_browsertest_base.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace views {
class Widget;
}  // namespace views

namespace payments {

// Shared desktop browsertest fixture for full-stack Secure Payment Confirmation
// dialog tests that exercise the real SecurePaymentConfirmationController and
// views::Widget lifecycle.
class SecurePaymentConfirmationBrowserTestBase
    : public PaymentRequestBrowserTestBase {
 protected:
  SecurePaymentConfirmationBrowserTestBase();
  ~SecurePaymentConfirmationBrowserTestBase() override;

  // Seeds a test SPC credential ("cred", "a.com", "user") into the profile's
  // WebPaymentsWebDataService and waits for the write to complete.
  [[nodiscard]] testing::AssertionResult CreateSpcCredential();

  // Constructs `window.spcRequest` on the active page (expected to be
  // `/secure_payment_confirmation.html`) with default test SPC method data.
  [[nodiscard]] testing::AssertionResult CreateSpcRequest();

  // Calls show() on `window.spcRequest` without waiting for the dialog to
  // display.
  void ShowSpcDialogAsync();

  // Calls show() on `window.spcRequest`, waits for the SPC dialog to display,
  // and returns its child-modal Widget (or an error message on failure). Use
  // with `ASSERT_OK_AND_ASSIGN`.
  [[nodiscard]] base::expected<views::Widget*, std::string> ShowSpcDialog();

  // Calls abort() on `window.spcRequest` created by CreateSpcRequest().
  [[nodiscard]] testing::AssertionResult AbortSpcRequest();

  // PaymentRequestBrowserTestBase::dialog_view() downcasts `shown_dialog_` to
  // PaymentRequestDialogView*, which is invalid for SPC
  // (SecurePaymentConfirmationController). Use the widget returned by
  // ShowSpcDialog() instead.
  PaymentRequestDialogView* dialog_view() const = delete;

 private:
  base::test::ScopedFeatureList feature_list_;
};

}  // namespace payments

#endif  // CHROME_BROWSER_UI_VIEWS_PAYMENTS_SECURE_PAYMENT_CONFIRMATION_BROWSERTEST_BASE_H_
