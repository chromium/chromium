// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/android/autofill/autofill_save_iban_bottom_sheet_bridge.h"

#include <memory>

#include "base/android/jni_string.h"
#include "chrome/browser/android/resource_mapper.h"
#include "chrome/browser/ui/android/autofill/autofill_save_iban_delegate.h"
#include "chrome/browser/ui/android/tab_model/tab_model.h"
#include "components/autofill/android/payments/legal_message_line_android.h"
#include "components/autofill/core/browser/payments/autofill_save_iban_ui_info.h"
#include "content/public/browser/web_contents.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/android/window_android.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/android/chrome_jni_headers/AutofillSaveIbanBottomSheetBridge_jni.h"
#include "components/autofill/android/payments_jni_headers/AutofillSaveIbanUiInfo_jni.h"

namespace autofill {

namespace {

static base::android::ScopedJavaLocalRef<jobject> ConvertUiInfoToJavaObject(
    JNIEnv* env,
    const AutofillSaveIbanUiInfo& ui_info) {
  return Java_AutofillSaveIbanUiInfo_Constructor(
      env, ui_info.accept_text, ui_info.cancel_text, ui_info.description_text,
      ui_info.iban_value, ui_info.is_server_save, ui_info.legal_message_lines,
      ResourceMapper::MapToJavaDrawableId(ui_info.logo_icon_id),
      ui_info.title_text);
}

}  // namespace

AutofillSaveIbanBottomSheetBridge::AutofillSaveIbanBottomSheetBridge(
    ui::WindowAndroid* window_android,
    TabModel* tab_model) {
  CHECK(window_android);
  CHECK(tab_model);
  java_autofill_save_iban_bottom_sheet_bridge_ =
      Java_AutofillSaveIbanBottomSheetBridge_Constructor(
          base::android::AttachCurrentThread(), jni_zero::MakeRaw(this),
          window_android->GetJavaObject(), tab_model->GetJavaObject());
}

AutofillSaveIbanBottomSheetBridge::~AutofillSaveIbanBottomSheetBridge() {
  if (java_autofill_save_iban_bottom_sheet_bridge_) {
    Java_AutofillSaveIbanBottomSheetBridge_destroy(
        base::android::AttachCurrentThread(),
        java_autofill_save_iban_bottom_sheet_bridge_);
  }
}

void AutofillSaveIbanBottomSheetBridge::RequestShowContent(
    const AutofillSaveIbanUiInfo& ui_info,
    std::unique_ptr<AutofillSaveIbanDelegate> delegate) {
  // A previous prompt is still pending (shown, queued in the bottom sheet
  // controller, or waiting for the device lock flow after "Save"). Its
  // delegate must not be replaced: every Java bottom sheet created by this
  // bridge reports back through the same bridge object, so overwriting the
  // delegate would make the sheet on screen act on a different IBAN than the
  // one it displays. Drop the new request without running its callback (the
  // user never saw a prompt, so this must not count as a strike), mirroring
  // the desktop IbanBubbleControllerImpl behavior.
  if (save_iban_delegate_) {
    return;
  }
  JNIEnv* env = base::android::AttachCurrentThread();
  save_iban_delegate_ = std::move(delegate);
  // The delegate is set before the call because Java may synchronously
  // report the UI as ignored when the bottom sheet controller refuses it.
  if (!Java_AutofillSaveIbanBottomSheetBridge_requestShowContent(
          env, java_autofill_save_iban_bottom_sheet_bridge_,
          ConvertUiInfoToJavaObject(env, ui_info))) {
    // No prompt could be created. Drop the delegate without running its
    // callback so that later prompts are not blocked.
    ResetSaveIbanDelegate();
  }
}

void AutofillSaveIbanBottomSheetBridge::Hide() {
  JNIEnv* env = base::android::AttachCurrentThread();
  Java_AutofillSaveIbanBottomSheetBridge_hide(
      env, java_autofill_save_iban_bottom_sheet_bridge_);
  // Hiding dismisses whatever prompt is currently showing without a user
  // decision. Drop its delegate so that it cannot block later prompts.
  ResetSaveIbanDelegate();
}

AutofillSaveIbanBottomSheetBridge::AutofillSaveIbanBottomSheetBridge(
    base::android::ScopedJavaGlobalRef<jobject>
        java_autofill_save_iban_bottom_sheet_bridge)
    : java_autofill_save_iban_bottom_sheet_bridge_(
          java_autofill_save_iban_bottom_sheet_bridge) {}

void AutofillSaveIbanBottomSheetBridge::OnUiAccepted(
    JNIEnv* env,
    const std::u16string& user_provided_nickname) {
  if (save_iban_delegate_) {
    save_iban_delegate_->OnUiAccepted(
        base::BindOnce(
            &AutofillSaveIbanBottomSheetBridge::ResetSaveIbanDelegate,
            base::Unretained(this)),
        user_provided_nickname);
  }
}

void AutofillSaveIbanBottomSheetBridge::OnUiCanceled(JNIEnv* env) {
  if (save_iban_delegate_) {
    save_iban_delegate_->OnUiCanceled();
  }
  ResetSaveIbanDelegate();
}

void AutofillSaveIbanBottomSheetBridge::OnUiIgnored(JNIEnv* env) {
  if (save_iban_delegate_) {
    save_iban_delegate_->OnUiIgnored();
  }
  ResetSaveIbanDelegate();
}

void AutofillSaveIbanBottomSheetBridge::SetSaveIbanDelegateForTesting(
    std::unique_ptr<AutofillSaveIbanDelegate> delegate) {
  save_iban_delegate_ = std::move(delegate);
}

void AutofillSaveIbanBottomSheetBridge::ResetSaveIbanDelegate() {
  save_iban_delegate_.reset(nullptr);
}

}  // namespace autofill

DEFINE_JNI(AutofillSaveIbanUiInfo)
DEFINE_JNI(AutofillSaveIbanBottomSheetBridge)
