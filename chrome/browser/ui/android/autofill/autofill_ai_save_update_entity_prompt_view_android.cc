// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/android/autofill/autofill_ai_save_update_entity_prompt_view_android.h"

#include <jni.h>

#include <memory>
#include <utility>

#include "base/android/jni_string.h"
#include "base/check.h"
#include "base/check_deref.h"
#include "chrome/browser/autofill/android/autofill_ai_save_update_entity_prompt_controller.h"
#include "chrome/browser/autofill/android/entity_attribute_update_details_android.h"
#include "components/autofill/android/payments/legal_message_line_android.h"
#include "components/autofill/core/browser/integrators/autofill_ai/metrics/autofill_ai_metrics.h"
#include "content/public/browser/web_contents.h"
#include "ui/android/view_android.h"
#include "ui/android/window_android.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/browser/autofill/android/jni_headers/AutofillAiSaveUpdateEntityPrompt_jni.h"

using jni_zero::ScopedJavaLocalRef;

namespace autofill {

AutofillAiSaveUpdateEntityPromptViewAndroid::
    AutofillAiSaveUpdateEntityPromptViewAndroid(
        content::WebContents* web_contents)
    : web_contents_(CHECK_DEREF(web_contents)) {}

AutofillAiSaveUpdateEntityPromptViewAndroid::
    ~AutofillAiSaveUpdateEntityPromptViewAndroid() {
  if (java_object_) {
    java_object_->dismiss(jni_zero::AttachCurrentThread());
    java_object_.Reset();
  }
}

bool AutofillAiSaveUpdateEntityPromptViewAndroid::Show(
    const AutofillAiSaveUpdateEntityPromptController* controller) {
  CHECK(controller);
  if (!web_contents_->GetTopLevelNativeWindow()) {
    return false;  // No window attached (yet or anymore).
  }

  ScopedJavaLocalRef<JAutofillAiSaveUpdateEntityPromptController>
      java_controller = controller->GetJavaObject();
  if (!java_controller) {
    return false;
  }

  JNIEnv* env = jni_zero::AttachCurrentThread();
  java_object_.Reset(AutofillAiSaveUpdateEntityPromptJni::create(
      env, web_contents_->GetTopLevelNativeWindow()->GetJavaObject(),
      java_controller, controller->MustShowEquallyWeightedButtons()));
  if (!java_object_) {
    return false;
  }

  SetContent(controller);
  java_object_->show(env);
  return true;
}

void AutofillAiSaveUpdateEntityPromptViewAndroid::SetContent(
    const AutofillAiSaveUpdateEntityPromptController* controller) {
  CHECK(controller);
  CHECK(java_object_);

  JNIEnv* env = jni_zero::AttachCurrentThread();

  java_object_->setDialogDetails(
      env, controller->GetTitle(), controller->GetPositiveButtonText(),
      controller->GetNegativeButtonText(), controller->IsWalletableEntity());

  java_object_->setEntityUpdateDetails(
      env, controller->GetEntityUpdateDetails(), controller->IsUpdatePrompt());

  java_object_->setSourceNotice(env, controller->GetSourceNotice(),
                                controller->IsWalletableEntity());

  if (controller->IsEligibleForWalletPassDisclosure() &&
      !controller->GetPublicPassesNotice().empty()) {
    LogWalletNoticeFunnelEvent(
        AutofillAiWalletNoticeFunnelEvents::kLegalMessageShown);
    java_object_->setPublicPassesNotice(env,
                                        controller->GetPublicPassesNotice());
  }
}

}  // namespace autofill

DEFINE_JNI(AutofillAiSaveUpdateEntityPrompt)
