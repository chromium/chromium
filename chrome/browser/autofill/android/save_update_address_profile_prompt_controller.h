// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_AUTOFILL_ANDROID_SAVE_UPDATE_ADDRESS_PROFILE_PROMPT_CONTROLLER_H_
#define CHROME_BROWSER_AUTOFILL_ANDROID_SAVE_UPDATE_ADDRESS_PROFILE_PROMPT_CONTROLLER_H_

#include <memory>
#include <optional>

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "chrome/browser/autofill/android/jni_headers/SaveUpdateAddressProfilePromptController_shared_jni.h"
#include "chrome/browser/autofill/android/save_update_address_profile_prompt_mode.h"
#include "chrome/browser/autofill/android/save_update_address_profile_prompt_view.h"
#include "components/autofill/android/main_autofill_jni_headers/AutofillProfile_shared_jni.h"
#include "components/autofill/core/browser/data_model/addresses/autofill_profile.h"
#include "components/autofill/core/browser/data_model/addresses/autofill_profile_comparator.h"
#include "components/autofill/core/browser/foundations/autofill_client.h"
#include "content/public/browser/web_contents.h"
#include "third_party/jni_zero/jni_zero.h"

namespace signin {
class IdentityManager;
}

namespace autofill {

class PersonalDataManager;

// Android implementation of the modal prompt for saving new/updating existing
// address profile. The class is responsible for showing the view and handling
// user interactions. The controller owns its java counterpart and the
// corresponding view.
class SaveUpdateAddressProfilePromptController {
 public:
  SaveUpdateAddressProfilePromptController(
      std::unique_ptr<SaveUpdateAddressProfilePromptView> prompt_view,
      PersonalDataManager* personal_data,
      const AutofillProfile& profile,
      const AutofillProfile* original_profile,
      SaveUpdateAddressProfilePromptMode prompt_mode,
      AutofillClient::AddressProfileSavePromptCallback decision_callback,
      base::OnceCallback<void()> dismissal_callback);
  SaveUpdateAddressProfilePromptController(
      const SaveUpdateAddressProfilePromptController&) = delete;
  SaveUpdateAddressProfilePromptController& operator=(
      const SaveUpdateAddressProfilePromptController&) = delete;
  ~SaveUpdateAddressProfilePromptController();

  void DisplayPrompt();

  std::u16string GetTitle() const;
  std::u16string GetRecordTypeNotice(signin::IdentityManager* profile) const;
  std::u16string GetPositiveButtonText() const;
  std::u16string GetNegativeButtonText() const;
  // For save prompt:
  std::u16string GetAddress() const;
  std::u16string GetEmail() const;
  std::u16string GetPhoneNumber() const;
  // For update prompt:
  std::u16string GetSubtitle() const;
  std::u16string GetOldDiff() const;
  std::u16string GetNewDiff() const;

  jni_zero::ScopedJavaLocalRef<JSaveUpdateAddressProfilePromptController>
  GetJavaObject();
  void OnUserAccepted();
  void OnUserDeclined();
  void OnUserEdited(jni_zero::JavaRef<JAutofillProfile> jprofile);
  // Called whenever the prompt is dismissed (e.g. because the user already
  // accepted/declined/edited the profile (after OnUserAccepted/Declined/Edited
  // is called) or it was closed without interaction).
  void OnPromptDismissed();

 private:
  void RunSaveAddressProfileCallback(
      AutofillClient::AddressPromptUserDecision decision);

  bool IsMigrationToAccount() const;

  // Returns two strings listing formatted profile data that will change when
  // the `original_profile_` is updated to `profile_`. The old values, which
  // will be replaced, are the first value, and the new values, which will be
  // saved, are the second value.
  std::pair<std::u16string, std::u16string> GetDiffFromOldToNewProfile() const;

  // If the user explicitly accepted/dismissed/edited the profile.
  bool had_user_interaction_ = false;
  // View that displays the prompt.
  std::unique_ptr<SaveUpdateAddressProfilePromptView> prompt_view_;
  // The personal data manager associated with the current web contents of the
  // tab the prompt will be displayed in. The lifetime of this object is
  // constrained with the lifetime of the tab's web content, which owns the
  // corresponding personal data manager.
  raw_ptr<PersonalDataManager> personal_data_;
  // The profile which is being confirmed by the user.
  AutofillProfile profile_;
  // The profile (if exists) which will be updated if the user confirms.
  std::optional<AutofillProfile> original_profile_;
  // The mode the prompt is displayed in.
  SaveUpdateAddressProfilePromptMode prompt_mode_;
  // The callback to run once the user makes a decision.
  AutofillClient::AddressProfileSavePromptCallback decision_callback_;
  // The callback guaranteed to be run once the prompt is dismissed.
  base::OnceCallback<void()> dismissal_callback_;
  // The corresponding Java SaveUpdateAddressProfilePromptController.
  jni_zero::ScopedJavaGlobalRef<JSaveUpdateAddressProfilePromptController>
      java_object_;
  // This vector contains differences visible for the UI if the prompt is
  // triggered for an existing profile update.
  std::vector<ProfileValueDifference> differences_for_ui_;
  // Contains the cached result of `GetDiffFromOldToNewProfile()`. It assigned
  // only for the update prompts.
  std::u16string old_diff_;
  std::u16string new_diff_;
};

}  // namespace autofill

#endif  // CHROME_BROWSER_AUTOFILL_ANDROID_SAVE_UPDATE_ADDRESS_PROFILE_PROMPT_CONTROLLER_H_
