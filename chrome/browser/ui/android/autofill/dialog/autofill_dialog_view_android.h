// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_ANDROID_AUTOFILL_DIALOG_AUTOFILL_DIALOG_VIEW_ANDROID_H_
#define CHROME_BROWSER_UI_ANDROID_AUTOFILL_DIALOG_AUTOFILL_DIALOG_VIEW_ANDROID_H_

#include <stddef.h>

#include "base/memory/raw_ref.h"
#include "chrome/android/chrome_jni_headers/AutofillDialogController_shared_jni.h"
#include "chrome/browser/ui/android/autofill/autofill_dialog_controller.h"
#include "chrome/browser/ui/android/autofill/autofill_dialog_view.h"
#include "third_party/jni_zero/jni_zero.h"

namespace autofill {

// Android implementation of the AutofillDialogView.
class AutofillDialogViewAndroid : public AutofillDialogView {
 public:
  explicit AutofillDialogViewAndroid(AutofillDialogController* controller);
  ~AutofillDialogViewAndroid() override;

  void Show() override;
  void ShowLoadingDialog() override;
  void Dismiss() override;

  // --------------------------------------------------------------------------
  // Methods called from Java via JNI
  // --------------------------------------------------------------------------
  void OnPositiveButtonClicked();
  void OnNegativeButtonClicked();
  void OnDismissed();

 private:
  void InitJavaObject();

  raw_ref<AutofillDialogController> controller_;
  // The corresponding java object.
  jni_zero::ScopedJavaGlobalRef<JAutofillDialogController> java_object_;
};
}  // namespace autofill

#endif  // CHROME_BROWSER_UI_ANDROID_AUTOFILL_DIALOG_AUTOFILL_DIALOG_VIEW_ANDROID_H_
