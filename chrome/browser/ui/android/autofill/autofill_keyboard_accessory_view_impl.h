// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_ANDROID_AUTOFILL_AUTOFILL_KEYBOARD_ACCESSORY_VIEW_IMPL_H_
#define CHROME_BROWSER_UI_ANDROID_AUTOFILL_AUTOFILL_KEYBOARD_ACCESSORY_VIEW_IMPL_H_

#include <stddef.h>
#include <stdint.h>

#include <vector>

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "chrome/android/features/keyboard_accessory/internal/jni/AutofillKeyboardAccessoryViewBridge_shared_jni.h"
#include "chrome/browser/ui/android/autofill/autofill_keyboard_accessory_view.h"
#include "components/autofill/core/browser/data_model/autofill_ai/entity_instance.h"
#include "third_party/jni_zero/jni_zero.h"

namespace autofill {

class AutofillKeyboardAccessoryController;

// A suggestion view that acts as an alternative to the field-attached popup
// window. This view appears above the keyboard and spans the width of the
// screen, condensing rather than overlaying the content area.
class AutofillKeyboardAccessoryViewImpl : public AutofillKeyboardAccessoryView {
 public:
  explicit AutofillKeyboardAccessoryViewImpl(
      base::WeakPtr<AutofillKeyboardAccessoryController> controller);

  AutofillKeyboardAccessoryViewImpl(const AutofillKeyboardAccessoryViewImpl&) =
      delete;
  AutofillKeyboardAccessoryViewImpl& operator=(
      const AutofillKeyboardAccessoryViewImpl&) = delete;

  ~AutofillKeyboardAccessoryViewImpl() override;

  // AutofillKeyboardAccessoryView:
  bool Initialize() override;
  void Hide() override;
  void Show() override;
  void ConfirmDeletion(
      const std::u16string& confirmation_title,
      const std::u16string& confirmation_body,
      const std::u16string& confirmation_body_link,
      const std::u16string& confirm_button_text,
      base::OnceCallback<void(bool)> deletion_callback) override;
  void ShowAutofillAiSuggestionDetails(
      const std::u16string& title,
      const std::u16string& body,
      const std::u16string& confirm_button_text,
      const std::u16string& primary_button_text,
      std::vector<EntityInstance::PersonalContextRecordTypePayload::Source>
          sources,
      base::OnceCallback<void(bool)> suppression_callback) override;

  // --------------------------------------------------------------------------
  // Methods called from Java via JNI
  // --------------------------------------------------------------------------

  // Called when an autofill item was accepted.
  void SuggestionAccepted(int32_t list_index, bool was_obscured);

  // Called when an autofill item's selection state changes.
  void SuggestionSelectionStateChanged(int32_t list_index, bool is_selected);

  // Called when the deletion of an autofill item was requested.
  void DeletionRequested(int32_t list_index);

  // Called when the user closes the deletion dialog.
  void OnDeletionDialogClosed(bool confirmed);

  // Called when showing Autofill AI suggestion details was requested.
  void AutofillAiSuggestionDetailsRequested(int32_t list_index);

  // Called when the user closes the Autofill AI suppression dialog.
  void OnAutofillAiSuppressionDialogClosed(bool confirmed);

  // Called when this view was dismissed.
  void ViewDismissed();

  // Called when opening settings for an entity type was requested.
  void OpenSettingsForEntityType(int32_t entity_type);

 private:
  // Weak reference to the controller of this view. It can be null if the
  // controller has started hiding before this view is destroyed.
  base::WeakPtr<AutofillKeyboardAccessoryController> controller_;

  // Invoked when the user confirms or declines the deletion process.
  base::OnceCallback<void(bool)> deletion_callback_;

  // Invoked when the user confirms or declines the Autofill AI suppression.
  base::OnceCallback<void(bool)> autofill_ai_suppression_callback_;

  // The corresponding java object.
  jni_zero::ScopedJavaGlobalRef<JAutofillKeyboardAccessoryViewBridge>
      java_object_;
};

}  // namespace autofill

#endif  // CHROME_BROWSER_UI_ANDROID_AUTOFILL_AUTOFILL_KEYBOARD_ACCESSORY_VIEW_IMPL_H_
