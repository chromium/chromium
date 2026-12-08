// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_AUTOFILL_PAYMENTS_PAYMENTS_CHURNED_USERS_CONTROLLER_ANDROID_H_
#define CHROME_BROWSER_UI_AUTOFILL_PAYMENTS_PAYMENTS_CHURNED_USERS_CONTROLLER_ANDROID_H_

#include <memory>

#include "base/functional/callback.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "components/autofill/core/browser/ui/payments/payments_churned_users_treatment_arm.h"
#include "components/autofill/core/browser/ui/payments/payments_ui_closed_reasons.h"
#include "components/messages/android/message_enums.h"
#include "components/signin/public/identity_manager/account_info.h"

namespace autofill {

class AutofillMessageController;
class AutofillPaymentsChurnedUsersBottomSheetBridge;
class ContentAutofillClient;

namespace payments {

// Android controller for the Payments Churned Users resurrection UI.
// This class handles the UI for resurrecting churned payments users on Android.
// Owned by ChromePaymentsAutofillClientAndroid and lazily created upon first
// show request. Its lifecycle matches the remaining lifetime of
// ChromePaymentsAutofillClientAndroid.
class PaymentsChurnedUsersControllerAndroid {
 public:
  explicit PaymentsChurnedUsersControllerAndroid(ContentAutofillClient* client);
  ~PaymentsChurnedUsersControllerAndroid();

  PaymentsChurnedUsersControllerAndroid(
      const PaymentsChurnedUsersControllerAndroid&) = delete;
  PaymentsChurnedUsersControllerAndroid& operator=(
      const PaymentsChurnedUsersControllerAndroid&) = delete;

  void ShowPaymentsChurnedUsersUI(
      AccountInfo account_info,
      base::OnceCallback<void(PaymentsUiClosedReason)> closed_callback);

  void SetAutofillPaymentsChurnedUsersBottomSheetBridgeForTesting(
      std::unique_ptr<AutofillPaymentsChurnedUsersBottomSheetBridge> bridge);
  void SetAutofillMessageControllerForTesting(
      std::unique_ptr<AutofillMessageController> controller);

 private:
  AutofillEnableResurrectingPaymentsUsersTreatmentArm GetTreatmentArm() const;
  AutofillPaymentsChurnedUsersBottomSheetBridge*
  GetOrCreatePaymentsChurnedUsersBottomSheetBridge();
  AutofillMessageController& GetOrCreateAutofillMessageController();

  void OnOptInUiClosed(PaymentsUiClosedReason closed_reason);
  void OnMessageAccepted();
  void OnMessageDismissed(messages::DismissReason dismiss_reason);
  void ShowConfirmationSnackbar();

  const raw_ref<ContentAutofillClient> client_;
  bool is_showing_opt_in_ui_ = false;
  base::OnceCallback<void(PaymentsUiClosedReason)> closed_callback_;
  std::unique_ptr<AutofillPaymentsChurnedUsersBottomSheetBridge>
      autofill_payments_churned_users_bottom_sheet_bridge_;
  std::unique_ptr<AutofillMessageController> autofill_message_controller_;

  // Safety Invariant: base::WeakPtrFactory must remain the final member so
  // weak pointers are invalidated before bridges and controllers are destroyed
  // during tab close.
  base::WeakPtrFactory<PaymentsChurnedUsersControllerAndroid> weak_ptr_factory_{
      this};
};

}  // namespace payments
}  // namespace autofill

#endif  // CHROME_BROWSER_UI_AUTOFILL_PAYMENTS_PAYMENTS_CHURNED_USERS_CONTROLLER_ANDROID_H_
