// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_ANDROID_AUTOFILL_AUTOFILL_SAVE_IBAN_BOTTOM_SHEET_BRIDGE_H_
#define CHROME_BROWSER_UI_ANDROID_AUTOFILL_AUTOFILL_SAVE_IBAN_BOTTOM_SHEET_BRIDGE_H_

#include <memory>
#include <string_view>

#include "chrome/android/chrome_jni_headers/AutofillSaveIbanBottomSheetBridge_shared_jni.h"
#include "third_party/jni_zero/jni_zero.h"

class TabModel;

namespace ui {
class WindowAndroid;
}

namespace autofill {

class AutofillSaveIbanDelegate;
struct AutofillSaveIbanUiInfo;

// Bridge class owned by ChromeAutofillClient providing an entry point
// to trigger the save IBAN bottom sheet on Android.
class AutofillSaveIbanBottomSheetBridge {
 public:
  // The window and tab model must not be null.
  AutofillSaveIbanBottomSheetBridge(ui::WindowAndroid* window_android,
                                    TabModel* tab_model);

  AutofillSaveIbanBottomSheetBridge(const AutofillSaveIbanBottomSheetBridge&) =
      delete;
  AutofillSaveIbanBottomSheetBridge& operator=(
      const AutofillSaveIbanBottomSheetBridge&) = delete;

  virtual ~AutofillSaveIbanBottomSheetBridge();

  // Requests to show the save IBAN bottom sheet. If a previous prompt is still
  // pending or the sheet is not shown, the new request is dropped and
  // `delegate` is destroyed without running its callback.
  void RequestShowContent(const AutofillSaveIbanUiInfo& ui_info,
                          std::unique_ptr<AutofillSaveIbanDelegate> delegate);

  // Hides the save IBAN bottom sheet.
  virtual void Hide();

  void OnUiAccepted(const std::u16string& user_provided_nickname);
  void OnUiCanceled();
  void OnUiIgnored();

  void SetSaveIbanDelegateForTesting(
      std::unique_ptr<AutofillSaveIbanDelegate> delegate);

 protected:
  // Used in tests to inject dependencies.
  explicit AutofillSaveIbanBottomSheetBridge(
      jni_zero::ScopedJavaGlobalRef<JAutofillSaveIbanBottomSheetBridge>
          java_autofill_save_iban_bottom_sheet_bridge);

 private:
  void ResetSaveIbanDelegate();

  jni_zero::ScopedJavaGlobalRef<JAutofillSaveIbanBottomSheetBridge>
      java_autofill_save_iban_bottom_sheet_bridge_;
  std::unique_ptr<AutofillSaveIbanDelegate> save_iban_delegate_;
};

}  // namespace autofill

#endif  // CHROME_BROWSER_UI_ANDROID_AUTOFILL_AUTOFILL_SAVE_IBAN_BOTTOM_SHEET_BRIDGE_H_
