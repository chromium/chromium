// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_ANDROID_PASSWORDS_CREDENTIAL_LEAK_DIALOG_VIEW_ANDROID_H_
#define CHROME_BROWSER_UI_ANDROID_PASSWORDS_CREDENTIAL_LEAK_DIALOG_VIEW_ANDROID_H_

#include "base/memory/raw_ptr.h"
#include "chrome/android/chrome_jni_headers/CredentialLeakDialogBridge_shared_jni.h"
#include "third_party/jni_zero/jni_zero.h"

namespace ui {
class WindowAndroid;
}

class CredentialLeakControllerAndroid;

// Modal dialog displaying a warning for the user when an entered credential was
// detected to have been part of a leak. Communicated with its Java counterpart
// and passes responses back to the |CredentialLeakControllerAndroid|.
class CredentialLeakDialogViewAndroid {
 public:
  explicit CredentialLeakDialogViewAndroid(
      CredentialLeakControllerAndroid* controller);

  CredentialLeakDialogViewAndroid(const CredentialLeakDialogViewAndroid&) =
      delete;
  CredentialLeakDialogViewAndroid& operator=(
      const CredentialLeakDialogViewAndroid&) = delete;

  ~CredentialLeakDialogViewAndroid();

  // Called to create and show the dialog. `window_android` may be null (in
  // which case this returns false) and is not retained. Returns whether the
  // dialog was shown.
  [[nodiscard]] bool Show(ui::WindowAndroid* window_android);

  // Called from Java via JNI.
  void Accepted();

  // Called from Java via JNI.
  void Cancelled();

  // Called from Java via JNI.
  void Closed();

 private:
  // The controller which owns this dialog and handles the dialog events.
  raw_ptr<CredentialLeakControllerAndroid> controller_;

  // The corresponding java object.
  jni_zero::ScopedJavaGlobalRef<JCredentialLeakDialogBridge> java_object_;
};

#endif  // CHROME_BROWSER_UI_ANDROID_PASSWORDS_CREDENTIAL_LEAK_DIALOG_VIEW_ANDROID_H_
