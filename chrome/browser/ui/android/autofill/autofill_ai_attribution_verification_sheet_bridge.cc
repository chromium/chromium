// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/android/autofill/autofill_ai_attribution_verification_sheet_bridge.h"

#include <string>
#include <utility>
#include <vector>

#include "base/android/jni_android.h"
#include "base/android/jni_string.h"
#include "base/check_deref.h"
#include "base/functional/callback.h"
#include "chrome/browser/autofill/android/entity_attribute_update_details_android.h"
#include "components/autofill/core/browser/foundations/autofill_client.h"
#include "components/autofill/core/browser/ui/autofill_ai/entity_attribute_update_details.h"
#include "content/public/browser/visibility.h"
#include "content/public/browser/web_contents.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/android/window_android.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/browser/autofill/android/jni_headers/AutofillAiAttributionVerificationSheetBridge_jni.h"

namespace autofill {

AutofillAiAttributionVerificationSheetBridge::
    AutofillAiAttributionVerificationSheetBridge(
        content::WebContents* web_contents)
    : web_contents_(CHECK_DEREF(web_contents)) {}

AutofillAiAttributionVerificationSheetBridge::
    ~AutofillAiAttributionVerificationSheetBridge() {
  ResolveDecision(AutofillClient::AutofillAiVerificationDecision::kDismiss);
}

void AutofillAiAttributionVerificationSheetBridge::RequestShowContent(
    const std::u16string& title,
    const std::u16string& subtitle,
    const std::vector<EntityAttributeUpdateDetails>& attributes,
    AutofillClient::AutofillAiVerificationDecisionCallback decision_cb) {
  ResolveDecision(AutofillClient::AutofillAiVerificationDecision::kDismiss);

  if (web_contents_->IsBeingDestroyed() ||
      web_contents_->GetVisibility() == content::Visibility::HIDDEN) {
    if (decision_cb) {
      std::move(decision_cb)
          .Run(AutofillClient::AutofillAiVerificationDecision::kDismiss);
    }
    return;
  }

  ui::WindowAndroid* window_android = web_contents_->GetTopLevelNativeWindow();
  if (!window_android) {
    if (decision_cb) {
      std::move(decision_cb)
          .Run(AutofillClient::AutofillAiVerificationDecision::kDismiss);
    }
    return;
  }

  decision_cb_ = std::move(decision_cb);
  JNIEnv* env = base::android::AttachCurrentThread();
  jni_zero::ScopedJavaLocalRef<jobject> bridge =
      Java_AutofillAiAttributionVerificationSheetBridge_Constructor(
          env, jni_zero::MakeRaw(this), window_android);
  java_bridge_.Reset(bridge);
  Java_AutofillAiAttributionVerificationSheetBridge_requestShowContent(
      env, bridge, title, subtitle, attributes);
}

void AutofillAiAttributionVerificationSheetBridge::OnConfirmed() {
  ResolveDecision(AutofillClient::AutofillAiVerificationDecision::kConfirm);
}

void AutofillAiAttributionVerificationSheetBridge::OnRemoved() {
  ResolveDecision(AutofillClient::AutofillAiVerificationDecision::kHide);
}

void AutofillAiAttributionVerificationSheetBridge::OnDismissed() {
  ResolveDecision(AutofillClient::AutofillAiVerificationDecision::kDismiss);
}

void AutofillAiAttributionVerificationSheetBridge::ResolveDecision(
    AutofillClient::AutofillAiVerificationDecision decision) {
  ResetJavaBridge();
  if (decision_cb_) {
    std::move(decision_cb_).Run(decision);
  }
}

void AutofillAiAttributionVerificationSheetBridge::ResetJavaBridge() {
  if (!java_bridge_) {
    return;
  }
  Java_AutofillAiAttributionVerificationSheetBridge_destroy(
      base::android::AttachCurrentThread(), java_bridge_);
  java_bridge_.Reset();
}

}  // namespace autofill

DEFINE_JNI(AutofillAiAttributionVerificationSheetBridge)
