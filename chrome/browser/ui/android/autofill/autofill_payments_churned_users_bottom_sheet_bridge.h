// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_ANDROID_AUTOFILL_AUTOFILL_PAYMENTS_CHURNED_USERS_BOTTOM_SHEET_BRIDGE_H_
#define CHROME_BROWSER_UI_ANDROID_AUTOFILL_AUTOFILL_PAYMENTS_CHURNED_USERS_BOTTOM_SHEET_BRIDGE_H_

#include "base/functional/callback.h"
#include "chrome/browser/autofill/android/jni_headers/AutofillPaymentsChurnedUsersBottomSheetBridge_shared_jni.h"
#include "components/autofill/core/browser/ui/payments/payments_ui_closed_reasons.h"
#include "third_party/jni_zero/jni_zero.h"

namespace ui {
class WindowAndroid;
}

namespace autofill {

// Bridge class to trigger the Payments Churned Users bottom sheet on Android.
class AutofillPaymentsChurnedUsersBottomSheetBridge {
 public:
  explicit AutofillPaymentsChurnedUsersBottomSheetBridge(
      ui::WindowAndroid* window_android);

  AutofillPaymentsChurnedUsersBottomSheetBridge(
      const AutofillPaymentsChurnedUsersBottomSheetBridge&) = delete;
  AutofillPaymentsChurnedUsersBottomSheetBridge& operator=(
      const AutofillPaymentsChurnedUsersBottomSheetBridge&) = delete;

  virtual ~AutofillPaymentsChurnedUsersBottomSheetBridge();

  // Requests to show the bottom sheet.
  virtual void RequestShowContent(
      base::OnceCallback<void(PaymentsUiClosedReason)> closed_callback,
      base::OnceClosure show_confirmation_callback);

  // -- JNI calls bridged from Java --
  void OnUiAccepted();
  void OnShowConfirmation();
  void OnUiCanceled();
  void OnUiDismissed();
  void OnUiNotShown();

 private:
  friend class AutofillPaymentsChurnedUsersBottomSheetBridgeTestApi;

  jni_zero::ScopedJavaGlobalRef<JAutofillPaymentsChurnedUsersBottomSheetBridge>
      java_object_;
  base::OnceCallback<void(PaymentsUiClosedReason)> closed_callback_;
  base::OnceClosure show_confirmation_callback_;
};

}  // namespace autofill

#endif  // CHROME_BROWSER_UI_ANDROID_AUTOFILL_AUTOFILL_PAYMENTS_CHURNED_USERS_BOTTOM_SHEET_BRIDGE_H_
