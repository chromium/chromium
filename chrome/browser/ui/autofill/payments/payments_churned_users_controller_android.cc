// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/autofill/payments/payments_churned_users_controller_android.h"

#include <utility>

#include "base/check.h"
#include "base/check_deref.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "chrome/browser/android/preferences/autofill/settings_navigation_helper.h"
#include "chrome/browser/ui/android/autofill/autofill_payments_churned_users_bottom_sheet_bridge.h"
#include "chrome/browser/ui/android/autofill/autofill_snackbar_controller_impl.h"
#include "chrome/browser/ui/android/autofill/autofill_snackbar_type.h"
#include "components/autofill/content/browser/content_autofill_client.h"
#include "components/autofill/core/browser/payments/payments_churned_users_metrics.h"
#include "components/autofill/core/common/autofill_payments_features.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "content/public/browser/web_contents.h"

namespace autofill::payments {

PaymentsChurnedUsersControllerAndroid::PaymentsChurnedUsersControllerAndroid(
    ContentAutofillClient* client)
    : client_(CHECK_DEREF(client)) {}

PaymentsChurnedUsersControllerAndroid::
    ~PaymentsChurnedUsersControllerAndroid() = default;

void PaymentsChurnedUsersControllerAndroid::ShowPaymentsChurnedUsersUI(
    AccountInfo /*account_info*/,
    base::OnceCallback<void(PaymentsUiClosedReason)> closed_callback) {
  if (is_showing_opt_in_ui_) {
    if (closed_callback) {
      std::move(closed_callback).Run(PaymentsUiClosedReason::kUnknown);
    }
    return;
  }

  if (auto* bridge = GetOrCreatePaymentsChurnedUsersBottomSheetBridge()) {
    closed_callback_ = std::move(closed_callback);
    is_showing_opt_in_ui_ = true;
    bridge->RequestShowContent(
        GetTreatmentArm(),
        base::BindOnce(&PaymentsChurnedUsersControllerAndroid::OnOptInUiClosed,
                       weak_ptr_factory_.GetWeakPtr()),
        base::BindOnce(
            &PaymentsChurnedUsersControllerAndroid::ShowConfirmationSnackbar,
            weak_ptr_factory_.GetWeakPtr()));
    if (is_showing_opt_in_ui_) {
      autofill_metrics::LogPaymentsChurnedUsersUiShowResult(
          autofill_metrics::PaymentsChurnedUsersUiShowResult::kShown);
    }
  } else if (closed_callback) {
    std::move(closed_callback).Run(PaymentsUiClosedReason::kUnknown);
  }
}

void PaymentsChurnedUsersControllerAndroid::
    SetAutofillPaymentsChurnedUsersBottomSheetBridgeForTesting(
        std::unique_ptr<AutofillPaymentsChurnedUsersBottomSheetBridge> bridge) {
  autofill_payments_churned_users_bottom_sheet_bridge_ = std::move(bridge);
}

AutofillEnableResurrectingPaymentsUsersTreatmentArm
PaymentsChurnedUsersControllerAndroid::GetTreatmentArm() const {
  CHECK(base::FeatureList::IsEnabled(
      features::kAutofillEnableResurrectingPaymentsUsers));
  switch (features::kAutofillEnableResurrectingPaymentsUsersTreatment.Get()) {
    case 1:
      return AutofillEnableResurrectingPaymentsUsersTreatmentArm::kSecurity;
    case 2:
      return AutofillEnableResurrectingPaymentsUsersTreatmentArm::kConvenience;
    default:
      return AutofillEnableResurrectingPaymentsUsersTreatmentArm::kSecurity;
  }
}

AutofillPaymentsChurnedUsersBottomSheetBridge*
PaymentsChurnedUsersControllerAndroid::
    GetOrCreatePaymentsChurnedUsersBottomSheetBridge() {
  if (!autofill_payments_churned_users_bottom_sheet_bridge_) {
    if (auto* window_android =
            client_->GetWebContents().GetTopLevelNativeWindow()) {
      autofill_payments_churned_users_bottom_sheet_bridge_ =
          std::make_unique<AutofillPaymentsChurnedUsersBottomSheetBridge>(
              window_android);
    }
  }
  return autofill_payments_churned_users_bottom_sheet_bridge_.get();
}

void PaymentsChurnedUsersControllerAndroid::OnOptInUiClosed(
    PaymentsUiClosedReason closed_reason) {
  is_showing_opt_in_ui_ = false;
  if (!closed_callback_) {
    return;
  }
  if (closed_reason != PaymentsUiClosedReason::kUnknown) {
    autofill_metrics::LogPaymentsChurnedUsersUiResult(closed_reason);
  }
  std::move(closed_callback_).Run(closed_reason);
}

void PaymentsChurnedUsersControllerAndroid::ShowConfirmationSnackbar() {
  if (auto* snackbar_controller = client_->GetAutofillSnackbarController()) {
    snackbar_controller->Show(
        AutofillSnackbarType::kResurrectChurnedUsers,
        base::BindOnce(
            [](base::WeakPtr<content::WebContents> web_contents) {
              if (!web_contents) {
                return;
              }
              ShowAutofillCreditCardSettings(web_contents.get());
            },
            client_->GetWebContents().GetWeakPtr()));
  }
}

}  // namespace autofill::payments
