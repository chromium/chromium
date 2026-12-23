// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/android/autofill/authenticator_selection_dialog_view_android.h"

#include <jni.h>
#include <stddef.h>

#include <string>

#include "base/android/jni_string.h"
#include "base/compiler_specific.h"
#include "chrome/browser/ui/autofill/payments/payments_view_factory.h"
#include "components/autofill/core/browser/payments/card_unmask_challenge_option.h"
#include "components/autofill/core/browser/ui/payments/card_unmask_authentication_selection_dialog_controller.h"
#include "components/grit/components_scaled_resources.h"
#include "content/public/browser/web_contents.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/android/view_android.h"
#include "ui/android/window_android.h"
#include "ui/base/resource/resource_bundle.h"

// Must come after headers that provide symbols used by @JniType.
#include "chrome/browser/ui/android/autofill/internal/jni_headers/AuthenticatorSelectionDialogBridge_jni.h"

using jni_zero::ScopedJavaLocalRef;

namespace autofill {

AuthenticatorSelectionDialogViewAndroid::
    AuthenticatorSelectionDialogViewAndroid(
        CardUnmaskAuthenticationSelectionDialogController* controller)
    : controller_(controller) {
  CHECK(controller, base::NotFatalUntil::M162);
}

AuthenticatorSelectionDialogViewAndroid::
    ~AuthenticatorSelectionDialogViewAndroid() {
  if (java_object_) {
    java_object_->clearNativePtr(jni_zero::AttachCurrentThread());
  }
}

void AuthenticatorSelectionDialogViewAndroid::Dismiss(bool user_closed_dialog,
                                                      bool server_success) {
  if (controller_) {
    controller_->OnDialogClosed(user_closed_dialog, server_success);
    controller_ = nullptr;
  }
  JNIEnv* env = jni_zero::AttachCurrentThread();
  if (java_object_) {
    java_object_->dismiss(env);
  } else {
    delete this;
  }
}

void AuthenticatorSelectionDialogViewAndroid::UpdateContent() {}

void AuthenticatorSelectionDialogViewAndroid::OnOptionSelected(
    const std::string& authenticator_option_identifier) {
  controller_->SetSelectedChallengeOptionId(
      CardUnmaskChallengeOption::ChallengeOptionId(
          authenticator_option_identifier));
  controller_->OnOkButtonClicked();
}

void AuthenticatorSelectionDialogViewAndroid::OnDismissed() {
  // If |controller_| is not nullptr, it means the dismissal was triggered by
  // user cancellation.
  if (controller_) {
    controller_->OnDialogClosed(/*user_closed_dialog=*/true,
                                /*server_success=*/false);
    controller_ = nullptr;
  }
  delete this;
}

bool AuthenticatorSelectionDialogViewAndroid::ShowDialog(
    ui::WindowAndroid* window_android) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  CHECK(window_android, base::NotFatalUntil::M162);

  std::vector<CardUnmaskChallengeOption> options =
      controller_->GetChallengeOptions();
  ScopedJavaLocalRef<JList<JAuthenticatorOption>> authOptions =
      CreateJavaAuthenticatorOptions(env, options);

  java_object_.Reset(AuthenticatorSelectionDialogBridgeJni::create(
      env, jni_zero::MakeRaw(this), window_android));

  if (java_object_.is_null()) {
    return false;
  }

  java_object_->show(env, authOptions);
  return true;
}

ScopedJavaLocalRef<JList<JAuthenticatorOption>>
AuthenticatorSelectionDialogViewAndroid::CreateJavaAuthenticatorOptions(
    JNIEnv* env,
    const std::vector<CardUnmaskChallengeOption>& options) {
  ScopedJavaLocalRef<JList<JAuthenticatorOption>> jlist =
      AuthenticatorSelectionDialogBridgeJni::createAuthenticatorOptionList(env);

  for (const auto& option : options) {
    CreateJavaAuthenticatorOptionAndAddToList(env, jlist, option);
  }

  return jlist;
}

void AuthenticatorSelectionDialogViewAndroid::
    CreateJavaAuthenticatorOptionAndAddToList(
        JNIEnv* env,
        jni_zero::JavaRef<JList<JAuthenticatorOption>> jlist,
        const CardUnmaskChallengeOption& option) {
  std::u16string title = controller_->GetAuthenticationModeLabel(option);
  AuthenticatorSelectionDialogBridgeJni::createAuthenticatorOptionAndAddToList(
      env, jlist, title, option.id.value(), option.challenge_info,
      static_cast<int>(option.type));
}

CardUnmaskAuthenticationSelectionDialog*
CreateAndShowCardUnmaskAuthenticationSelectionDialog(
    content::WebContents* web_contents,
    CardUnmaskAuthenticationSelectionDialogController* controller) {
  ui::ViewAndroid* view_android = web_contents->GetNativeView();
  ui::WindowAndroid* window_android = view_android->GetWindowAndroid();
  if (!window_android) {
    return nullptr;
  }
  AuthenticatorSelectionDialogViewAndroid* dialog_view =
      new AuthenticatorSelectionDialogViewAndroid(controller);
  if (!dialog_view->ShowDialog(window_android)) {
    delete dialog_view;
    return nullptr;
  }
  return dialog_view;
}

}  // namespace autofill

DEFINE_JNI(AuthenticatorSelectionDialogBridge)
