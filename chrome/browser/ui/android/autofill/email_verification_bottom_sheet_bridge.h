// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_ANDROID_AUTOFILL_EMAIL_VERIFICATION_BOTTOM_SHEET_BRIDGE_H_
#define CHROME_BROWSER_UI_ANDROID_AUTOFILL_EMAIL_VERIFICATION_BOTTOM_SHEET_BRIDGE_H_

#include <string>

#include "base/functional/callback.h"
#include "base/memory/raw_ref.h"
#include "chrome/android/chrome_jni_headers/EmailVerificationBottomSheetBridge_shared_jni.h"
#include "components/autofill/core/browser/foundations/autofill_client.h"
#include "third_party/jni_zero/jni_zero.h"

namespace content {
class WebContents;
}  // namespace content

namespace autofill {

// Bridge class owned by ChromeAutofillClient providing an entry point
// to trigger the email verification bottom sheet on Android.
class EmailVerificationBottomSheetBridge {
 public:
  explicit EmailVerificationBottomSheetBridge(
      content::WebContents* web_contents);

  EmailVerificationBottomSheetBridge(
      const EmailVerificationBottomSheetBridge&) = delete;
  EmailVerificationBottomSheetBridge& operator=(
      const EmailVerificationBottomSheetBridge&) = delete;

  virtual ~EmailVerificationBottomSheetBridge();

  // Requests to show the email verification bottom sheet.
  // `on_accepted_callback` is executed if the user clicks the "Verify" button.
  // `on_dismissed_callback` is executed when the bottom sheet is dismissed or
  // closed, with the dismissal reason.
  // `on_settings_link_clicked_callback` is executed if the user taps the
  // settings link in the sheet body.
  void RequestShowContent(
      const std::u16string& issuer,
      const std::u16string& email,
      base::OnceClosure on_accepted_callback,
      base::OnceCallback<
          void(AutofillClient::EmailVerificationPermissionUiStatus)>
          on_dismissed_callback,
      base::RepeatingClosure on_settings_link_clicked_callback);

  // Hides the email verification bottom sheet.
  void Hide();

  // -- JNI calls bridged from Java --
  // Called when the UI is shown.
  void OnUiShown();
  // Called when the user clicks the accept/verify button.
  void OnUiAccepted();
  // Called when the UI is dismissed/hidden.
  void OnUiDismissed(int reason);
  // Called when the user clicks the settings link.
  void OnSettingsLinkClicked();

 protected:
  // TODO(crbug.com/555673134): Avoid overriding protected methods in tests.
  // Requests the Java bridge to show the bottom sheet. Overridden in unit
  // tests to bypass JNI calls that require an attached BottomSheetController.
  virtual void ShowJavaBottomSheet(const std::u16string& title,
                                   const std::u16string& description,
                                   int link_start,
                                   int link_end);
  // Requests the Java bridge to hide the bottom sheet. Overridden in unit
  // tests to bypass JNI calls that require an attached BottomSheetController.
  virtual void HideJavaBottomSheet();

 private:
  const raw_ref<content::WebContents> web_contents_;
  jni_zero::ScopedJavaGlobalRef<JEmailVerificationBottomSheetBridge>
      java_email_verification_bottom_sheet_bridge_;

  base::OnceClosure on_accepted_callback_;
  base::OnceCallback<void(AutofillClient::EmailVerificationPermissionUiStatus)>
      on_dismissed_callback_;
  base::RepeatingClosure on_settings_link_clicked_callback_;
};

}  // namespace autofill

#endif  // CHROME_BROWSER_UI_ANDROID_AUTOFILL_EMAIL_VERIFICATION_BOTTOM_SHEET_BRIDGE_H_
