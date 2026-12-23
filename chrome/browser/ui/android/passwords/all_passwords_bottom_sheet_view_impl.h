// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_ANDROID_PASSWORDS_ALL_PASSWORDS_BOTTOM_SHEET_VIEW_IMPL_H_
#define CHROME_BROWSER_UI_ANDROID_PASSWORDS_ALL_PASSWORDS_BOTTOM_SHEET_VIEW_IMPL_H_

#include <memory>

#include "base/memory/raw_ptr.h"
#include "chrome/browser/keyboard_accessory/android/internal/jni/AllPasswordsBottomSheetBridge_shared_jni.h"
#include "chrome/browser/ui/android/passwords/all_passwords_bottom_sheet_view.h"
#include "components/autofill/core/common/mojom/autofill_types.mojom-forward.h"
#include "third_party/jni_zero/jni_zero.h"

class AllPasswordsBottomSheetController;

namespace password_manager {
struct PasswordForm;
}  // namespace password_manager

// This class communicates via JNI with its AllPasswordsBottomSheetBridge
// Java counterpart.
class AllPasswordsBottomSheetViewImpl : public AllPasswordsBottomSheetView {
 public:
  explicit AllPasswordsBottomSheetViewImpl(
      AllPasswordsBottomSheetController* controller);
  AllPasswordsBottomSheetViewImpl(const AllPasswordsBottomSheetViewImpl&) =
      delete;
  AllPasswordsBottomSheetViewImpl& operator=(
      const AllPasswordsBottomSheetViewImpl&) = delete;
  ~AllPasswordsBottomSheetViewImpl() override;

  // AllPasswordsBottomSheetView:
  void Show(const std::vector<password_manager::PasswordForm>& credentials,
            autofill::mojom::FocusedFieldType focused_field_type) override;

  // Invoked in case the user chooses an entry from the credential list
  // presented to them.
  void OnCredentialSelected(const std::u16string& username,
                            const std::u16string& password,
                            bool requests_to_fill_password);

  // Called from Java bridge when user dismisses the BottomSheet.
  // Redirects the call to the controller.
  void OnDismiss();

 private:
  // Returns either the fully initialized java counterpart of this bridge or
  // an `is_null()` reference if creation failed (e.g., because there was no
  // native window available).
  jni_zero::ScopedJavaGlobalRef<JAllPasswordsBottomSheetBridge>
  GetOrCreateJavaObject();

  jni_zero::ScopedJavaGlobalRef<JAllPasswordsBottomSheetBridge>
      java_object_internal_;
  raw_ptr<AllPasswordsBottomSheetController> controller_;
};

#endif  // CHROME_BROWSER_UI_ANDROID_PASSWORDS_ALL_PASSWORDS_BOTTOM_SHEET_VIEW_IMPL_H_
