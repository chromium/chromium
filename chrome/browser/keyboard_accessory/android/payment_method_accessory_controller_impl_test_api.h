// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_KEYBOARD_ACCESSORY_ANDROID_PAYMENT_METHOD_ACCESSORY_CONTROLLER_IMPL_TEST_API_H_
#define CHROME_BROWSER_KEYBOARD_ACCESSORY_ANDROID_PAYMENT_METHOD_ACCESSORY_CONTROLLER_IMPL_TEST_API_H_

#include "base/check_deref.h"
#include "base/memory/raw_ref.h"
#include "chrome/browser/keyboard_accessory/android/payment_method_accessory_controller_impl.h"

namespace autofill {

// Exposes internal getters for testing `PaymentMethodAccessoryControllerImpl`.
class PaymentMethodAccessoryControllerImplTestApi {
 public:
  explicit PaymentMethodAccessoryControllerImplTestApi(
      PaymentMethodAccessoryControllerImpl* controller)
      : controller_(CHECK_DEREF(controller)) {}

  AutofillDriver* GetDriver() { return controller_->GetDriver(); }
  const BrowserAutofillManager* GetAutofillManager() const {
    return controller_->GetAutofillManager();
  }
  BrowserAutofillManager* GetAutofillManager() {
    return controller_->GetAutofillManager();
  }

 private:
  const raw_ref<PaymentMethodAccessoryControllerImpl> controller_;
};

inline PaymentMethodAccessoryControllerImplTestApi test_api(
    PaymentMethodAccessoryControllerImpl* controller) {
  return PaymentMethodAccessoryControllerImplTestApi(controller);
}

}  // namespace autofill

#endif  // CHROME_BROWSER_KEYBOARD_ACCESSORY_ANDROID_PAYMENT_METHOD_ACCESSORY_CONTROLLER_IMPL_TEST_API_H_
