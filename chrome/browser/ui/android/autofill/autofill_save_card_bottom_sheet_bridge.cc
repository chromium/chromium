// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/android/autofill/autofill_save_card_bottom_sheet_bridge.h"

#include <memory>

#include "base/android/jni_string.h"
#include "chrome/browser/android/resource_mapper.h"
#include "chrome/browser/ui/android/autofill/autofill_save_card_delegate_android.h"
#include "chrome/browser/ui/android/tab_model/tab_model.h"
#include "chrome/browser/ui/android/tab_model/tab_model_jni_bridge.h"
#include "components/autofill/android/payments/legal_message_line_android.h"
#include "components/autofill/core/browser/metrics/payments/credit_card_save_metrics_android.h"
#include "components/autofill/core/browser/payments/autofill_save_card_delegate.h"
#include "components/autofill/core/browser/payments/autofill_save_card_ui_info.h"
#include "content/public/browser/web_contents.h"
#include "third_party/jni_zero/default_conversions.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/android/window_android.h"

// Must come after headers that provide symbols used by @JniType.
#include "chrome/android/chrome_jni_headers/AutofillSaveCardBottomSheetBridge_jni.h"
#include "components/autofill/android/payments_jni_headers/AutofillSaveCardUiInfo_jni.h"

namespace autofill {

namespace {

jni_zero::ScopedJavaLocalRef<jobject> ConvertUiInfoToJavaObject(
    JNIEnv* env,
    const AutofillSaveCardUiInfo& ui_info) {
  // LINT.IfChange
  return Java_AutofillSaveCardUiInfo_Constructor(
      env, ui_info.is_for_upload,
      ResourceMapper::MapToJavaDrawableId(ui_info.logo_icon_id),
      ui_info.logo_icon_description,
      ResourceMapper::MapToJavaDrawableId(ui_info.issuer_icon_id),
      ui_info.legal_message_lines, ui_info.card_label, ui_info.card_sub_label,
      ui_info.card_description, ui_info.title_text, ui_info.confirm_text,
      ui_info.cancel_text, ui_info.description_text,
      ui_info.loading_description, ui_info.is_chrome_branding_enabled,
      ResourceMapper::MapToJavaDrawableId(ui_info.google_pay_pill_logo_id));
  // LINT.ThenChange(//components/autofill/android/java/src/org/chromium/components/autofill/payments/AutofillSaveCardUiInfo.java)
}

}  // namespace

AutofillSaveCardBottomSheetBridge::AutofillSaveCardBottomSheetBridge(
    ui::WindowAndroid* window_android,
    TabModel* tab_model) {
  CHECK(window_android);
  CHECK(tab_model);
  java_autofill_save_card_bottom_sheet_bridge_ =
      Java_AutofillSaveCardBottomSheetBridge_Constructor(
          jni_zero::AttachCurrentThread(), jni_zero::MakeRaw(this),
          window_android, tab_model);
}

AutofillSaveCardBottomSheetBridge::~AutofillSaveCardBottomSheetBridge() {
  if (java_autofill_save_card_bottom_sheet_bridge_) {
    Java_AutofillSaveCardBottomSheetBridge_destroy(
        jni_zero::AttachCurrentThread(),
        java_autofill_save_card_bottom_sheet_bridge_);
  }
}

void AutofillSaveCardBottomSheetBridge::RequestShowContent(
    const AutofillSaveCardUiInfo& ui_info,
    std::unique_ptr<AutofillSaveCardDelegateAndroid> delegate) {
  // A previous prompt is still pending. Every bottom sheet created by this
  // bridge reports back through the same bridge object, so replacing the
  // delegate would let the sheet on screen run the callbacks of a request the
  // user never saw. Drop the new request without running its callback (the
  // user never saw a prompt, so this must not count as a strike), mirroring
  // the desktop SaveCardBubbleControllerImpl behavior.
  //
  // This only protects the delegate. CreditCardSaveManager still keeps the
  // card to save in mutable members, see crbug.com/503467128.
  if (save_card_delegate_) {
    return;
  }

  // Skip loading if additional fix flows are needed after save.
  bool skip_loading = delegate->requires_fix_flow();

  JNIEnv* env = jni_zero::AttachCurrentThread();
  // The delegate is set before the call because Java may synchronously report
  // the UI as shown, or as ignored when the bottom sheet controller refuses it.
  save_card_delegate_ = std::move(delegate);
  if (!Java_AutofillSaveCardBottomSheetBridge_requestShowContent(
          env, java_autofill_save_card_bottom_sheet_bridge_,
          ConvertUiInfoToJavaObject(env, ui_info), skip_loading)) {
    // No prompt could be created. Drop the delegate without running its
    // callback so that later prompts are not blocked.
    ResetSaveCardDelegate();
  }
}

void AutofillSaveCardBottomSheetBridge::Hide() {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  Java_AutofillSaveCardBottomSheetBridge_hide(
      env, java_autofill_save_card_bottom_sheet_bridge_);
  // Hiding dismisses whatever prompt is currently showing without a user
  // decision. Drop its delegate so that it cannot block later prompts.
  ResetSaveCardDelegate();
}

AutofillSaveCardBottomSheetBridge::AutofillSaveCardBottomSheetBridge(
    jni_zero::ScopedJavaGlobalRef<jobject>
        java_autofill_save_card_bottom_sheet_bridge)
    : java_autofill_save_card_bottom_sheet_bridge_(
          java_autofill_save_card_bottom_sheet_bridge) {}

void AutofillSaveCardBottomSheetBridge::OnUiShown() {
  if (save_card_delegate_) {
    autofill_metrics::LogSaveCreditCardPromptOfferMetricAndroid(
        autofill_metrics::SaveCardPromptOffer::kShown,
        save_card_delegate_->is_for_upload(),
        save_card_delegate_->GetSaveCreditCardOptions());
    save_card_delegate_->OnUiShown();
  }
}

void AutofillSaveCardBottomSheetBridge::OnUiAccepted() {
  if (save_card_delegate_) {
    save_card_delegate_->OnUiAccepted(base::BindOnce(
        &AutofillSaveCardBottomSheetBridge::ResetSaveCardDelegate,
        base::Unretained(this)));
  }
}

void AutofillSaveCardBottomSheetBridge::OnUiCanceled() {
  if (save_card_delegate_) {
    save_card_delegate_->OnUiCanceled();
  }
  ResetSaveCardDelegate();
}

void AutofillSaveCardBottomSheetBridge::OnUiIgnored() {
  if (save_card_delegate_) {
    save_card_delegate_->OnUiIgnored();
  }
  ResetSaveCardDelegate();
}

void AutofillSaveCardBottomSheetBridge::SetSaveCardDelegateForTesting(
    std::unique_ptr<AutofillSaveCardDelegateAndroid> delegate) {
  save_card_delegate_ = std::move(delegate);
}

void AutofillSaveCardBottomSheetBridge::ResetSaveCardDelegate() {
  save_card_delegate_.reset(nullptr);
}

}  // namespace autofill

DEFINE_JNI(AutofillSaveCardBottomSheetBridge)
DEFINE_JNI(AutofillSaveCardUiInfo)
