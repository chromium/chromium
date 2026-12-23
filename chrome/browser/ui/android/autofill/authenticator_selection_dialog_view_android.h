// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_ANDROID_AUTOFILL_AUTHENTICATOR_SELECTION_DIALOG_VIEW_ANDROID_H_
#define CHROME_BROWSER_UI_ANDROID_AUTOFILL_AUTHENTICATOR_SELECTION_DIALOG_VIEW_ANDROID_H_

#include <jni.h>
#include <stddef.h>

#include <string>
#include <vector>

#include "base/memory/raw_ptr.h"
#include "chrome/browser/ui/android/autofill/internal/jni_headers/AuthenticatorSelectionDialogBridge_shared_jni.h"
#include "components/autofill/core/browser/ui/payments/card_unmask_authentication_selection_dialog.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/android/window_android.h"

namespace autofill {
class CardUnmaskAuthenticationSelectionDialogController;
struct CardUnmaskChallengeOption;

// Android implementation of the CardUnmaskAuthenticationSelectionDialog.
// `CardUnmaskAuthenticationSelectionDialogControllerImpl` holds a pointer to
// this View. The View is expected to call "delete this" on itself upon
// dismissal.
class AuthenticatorSelectionDialogViewAndroid
    : public CardUnmaskAuthenticationSelectionDialog {
 public:
  explicit AuthenticatorSelectionDialogViewAndroid(
      CardUnmaskAuthenticationSelectionDialogController* controller);
  ~AuthenticatorSelectionDialogViewAndroid() override;

  AuthenticatorSelectionDialogViewAndroid(
      const AuthenticatorSelectionDialogViewAndroid&) = delete;
  AuthenticatorSelectionDialogViewAndroid& operator=(
      const AuthenticatorSelectionDialogViewAndroid&) = delete;

  // CardUnmaskAuthenticationSelectionDialog.
  void Dismiss(bool user_closed_dialog, bool server_success) override;
  void UpdateContent() override;

  // Called by the Java code when an Authenticator selection is made.
  void OnOptionSelected(const std::string& authenticator_option_identifier);

  // Called by the Java code when the authenticatior selection dialog is
  // dismissed.
  void OnDismissed();

  // Show the dialog view.
  bool ShowDialog(ui::WindowAndroid* window_android);

 private:
  raw_ptr<CardUnmaskAuthenticationSelectionDialogController> controller_;
  // The corresponding java object.
  jni_zero::ScopedJavaGlobalRef<JAuthenticatorSelectionDialogBridge>
      java_object_;

  // Uses JNI to create and return Java AuthenticatorOptions given a vector of
  // CardUnmaskChallengeOptions.
  jni_zero::ScopedJavaLocalRef<JList<JAuthenticatorOption>>
  CreateJavaAuthenticatorOptions(
      JNIEnv* env,
      const std::vector<CardUnmaskChallengeOption>& options);

  // Uses JNI to create and add AuthenticatorOptions to a Java List.
  void CreateJavaAuthenticatorOptionAndAddToList(
      JNIEnv* env,
      jni_zero::JavaRef<JList<JAuthenticatorOption>> jlist,
      const CardUnmaskChallengeOption& option);
};

}  // namespace autofill

#endif  // CHROME_BROWSER_UI_ANDROID_AUTOFILL_AUTHENTICATOR_SELECTION_DIALOG_VIEW_ANDROID_H_
