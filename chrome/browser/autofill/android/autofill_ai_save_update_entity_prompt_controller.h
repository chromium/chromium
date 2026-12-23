// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_AUTOFILL_ANDROID_AUTOFILL_AI_SAVE_UPDATE_ENTITY_PROMPT_CONTROLLER_H_
#define CHROME_BROWSER_AUTOFILL_ANDROID_AUTOFILL_AI_SAVE_UPDATE_ENTITY_PROMPT_CONTROLLER_H_

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/compiler_specific.h"
#include "base/functional/callback.h"
#include "base/i18n/language_tag.h"
#include "chrome/browser/autofill/android/jni_headers/AutofillAiSaveUpdateEntityPromptController_shared_jni.h"
#include "components/autofill/core/browser/data_model/autofill_ai/entity_instance.h"
#include "components/autofill/core/browser/foundations/autofill_client.h"
#include "components/autofill/core/browser/payments/legal_message_line.h"
#include "components/autofill/core/browser/ui/autofill_ai/entity_attribute_update_details.h"
#include "third_party/jni_zero/jni_zero.h"

namespace content {
class WebContents;
}  // namespace content

namespace autofill {

class AutofillAiSaveUpdateEntityPromptView;

// Android implementation of the modal prompt for saving new/updating existing
// address profile. The class is responsible for showing the view and handling
// user interactions. The controller owns its java counterpart and the
// corresponding view.
class AutofillAiSaveUpdateEntityPromptController {
 public:
  AutofillAiSaveUpdateEntityPromptController(
      content::WebContents* web_contents,
      std::unique_ptr<AutofillAiSaveUpdateEntityPromptView> prompt_view,
      EntityInstance entity_instance,
      std::optional<EntityInstance> old_entity_instance,
      LegalMessageLines public_passes_notice,
      const base::i18n::LanguageTag& app_locale,
      AutofillClient::EntityImportPromptResultCallback prompt_result_callback);
  AutofillAiSaveUpdateEntityPromptController(
      const AutofillAiSaveUpdateEntityPromptController&) = delete;
  AutofillAiSaveUpdateEntityPromptController& operator=(
      const AutofillAiSaveUpdateEntityPromptController&) = delete;
  ~AutofillAiSaveUpdateEntityPromptController();

  void DisplayPrompt();

  std::u16string GetTitle() const;
  std::u16string GetPositiveButtonText() const;
  std::u16string GetNegativeButtonText() const;

  std::vector<EntityAttributeUpdateDetails> GetEntityUpdateDetails() const;

  const std::u16string& GetSourceNotice() const LIFETIME_BOUND;
  // Returns true if the entity to be saved or updated will be stored in the
  // wallet server.
  bool IsWalletableEntity() const;
  bool IsUpdatePrompt() const;
  // Returns `true` if the save/update dialog must show equally weighted
  // buttons.
  bool MustShowEquallyWeightedButtons() const;

  const LegalMessageLines& GetPublicPassesNotice() const;
  bool IsEligibleForWalletPassDisclosure() const;

  jni_zero::ScopedJavaLocalRef<JAutofillAiSaveUpdateEntityPromptController>
  GetJavaObject() const;
  // Called by AutofillAiSaveUpdateEntityPromptController.java
  void OnWalletLinkClicked();
  void OnPrivacyPolicyLinkClicked();
  void OnUserAccepted();
  void OnUserDeclined();
  // Called whenever the prompt is dismissed (e.g. because the user already
  // accepted/declined the entity (after OnUserAccepted/Declined is called) or
  // it was closed without interaction).
  void OnPromptDismissed();

 private:
  // Initializes `source_notice_` and `ui_context_` based on `entity_instance_`
  // and the user's primary account.
  void InitSourceNoticeAndUiContext();
  void RunPromptClosedCallback(AutofillClient::AutofillAiBubbleResult result);

  raw_ptr<content::WebContents> web_contents_;
  std::unique_ptr<AutofillAiSaveUpdateEntityPromptView> prompt_view_;
  const EntityInstance entity_instance_;
  const std::optional<EntityInstance> old_entity_instance_;
  const LegalMessageLines public_passes_notice_;
  const base::i18n::LanguageTag app_locale_;
  std::u16string source_notice_;
  AutofillClient::EntityImportUIContext ui_context_;
  // If the user explicitly accepted/dismissed the entity.
  bool had_user_interaction_ = false;
  // The callback to run when the user takes action on the prompt.
  AutofillClient::EntityImportPromptResultCallback prompt_result_callback_;

  // The corresponding Java SaveUpdateAddressProfilePromptController.
  jni_zero::ScopedJavaGlobalRef<JAutofillAiSaveUpdateEntityPromptController>
      java_object_;
};

}  // namespace autofill

#endif  // CHROME_BROWSER_AUTOFILL_ANDROID_AUTOFILL_AI_SAVE_UPDATE_ENTITY_PROMPT_CONTROLLER_H_
