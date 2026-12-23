// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/android/autofill/autofill_payments_churned_users_bottom_sheet_bridge.h"

#include <jni.h>

#include <utility>

#include "third_party/jni_zero/jni_zero.h"
#include "ui/android/window_android.h"

// Must come after all headers that declare env/types.
#include "chrome/browser/autofill/android/jni_headers/AutofillPaymentsChurnedUsersBottomSheetBridge_jni.h"

namespace autofill {

AutofillPaymentsChurnedUsersBottomSheetBridge::
    AutofillPaymentsChurnedUsersBottomSheetBridge(
        ui::WindowAndroid* window_android) {
  if (window_android && window_android->GetJavaObject()) {
    JNIEnv* env = jni_zero::AttachCurrentThread();
    java_object_ = AutofillPaymentsChurnedUsersBottomSheetBridgeJni::New(
        env, jni_zero::MakeRaw(this), window_android->GetJavaObject());
  }
}

AutofillPaymentsChurnedUsersBottomSheetBridge::
    ~AutofillPaymentsChurnedUsersBottomSheetBridge() {
  if (java_object_) {
    JNIEnv* env = jni_zero::AttachCurrentThread();
    java_object_->destroy(env);
  }
  if (closed_callback_) {
    std::move(closed_callback_).Run(PaymentsUiClosedReason::kUnknown);
  }
}

void AutofillPaymentsChurnedUsersBottomSheetBridge::RequestShowContent(
    base::OnceCallback<void(PaymentsUiClosedReason)> closed_callback,
    base::OnceClosure show_confirmation_callback) {
  closed_callback_ = std::move(closed_callback);
  show_confirmation_callback_ = std::move(show_confirmation_callback);
  if (!java_object_) {
    OnUiNotShown();
    return;
  }
  JNIEnv* env = jni_zero::AttachCurrentThread();
  java_object_->requestShowContent(env);
}

void AutofillPaymentsChurnedUsersBottomSheetBridge::OnUiAccepted() {
  if (closed_callback_) {
    std::move(closed_callback_).Run(PaymentsUiClosedReason::kAccepted);
  }
}

void AutofillPaymentsChurnedUsersBottomSheetBridge::OnShowConfirmation() {
  if (show_confirmation_callback_) {
    std::move(show_confirmation_callback_).Run();
  }
}

void AutofillPaymentsChurnedUsersBottomSheetBridge::OnUiCanceled() {
  show_confirmation_callback_.Reset();
  if (closed_callback_) {
    std::move(closed_callback_).Run(PaymentsUiClosedReason::kCancelled);
  }
}

void AutofillPaymentsChurnedUsersBottomSheetBridge::OnUiDismissed() {
  show_confirmation_callback_.Reset();
  if (closed_callback_) {
    std::move(closed_callback_).Run(PaymentsUiClosedReason::kNotInteracted);
  }
}

void AutofillPaymentsChurnedUsersBottomSheetBridge::OnUiNotShown() {
  show_confirmation_callback_.Reset();
  if (closed_callback_) {
    std::move(closed_callback_).Run(PaymentsUiClosedReason::kUnknown);
  }
}

}  // namespace autofill

DEFINE_JNI(AutofillPaymentsChurnedUsersBottomSheetBridge)
