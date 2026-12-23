// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_ANDROID_AUTOFILL_CARD_UNMASK_PROMPT_VIEW_ANDROID_H_
#define CHROME_BROWSER_UI_ANDROID_AUTOFILL_CARD_UNMASK_PROMPT_VIEW_ANDROID_H_

#include <string>

#include "base/memory/raw_ptr.h"
#include "chrome/android/chrome_jni_headers/CardUnmaskBridge_shared_jni.h"
#include "components/autofill/core/browser/ui/payments/card_unmask_prompt_view.h"
#include "third_party/jni_zero/jni_zero.h"

namespace content {
class WebContents;
}

namespace autofill {

class CardUnmaskPromptController;

class CardUnmaskPromptViewAndroid : public CardUnmaskPromptView {
 public:
  explicit CardUnmaskPromptViewAndroid(CardUnmaskPromptController* controller,
                                       content::WebContents* web_contents);

  CardUnmaskPromptViewAndroid(const CardUnmaskPromptViewAndroid&) = delete;
  CardUnmaskPromptViewAndroid& operator=(const CardUnmaskPromptViewAndroid&) =
      delete;
  ~CardUnmaskPromptViewAndroid() override;

  bool CheckUserInputValidity(const std::u16string& response);
  void OnUserInput(const std::u16string& cvc,
                   const std::u16string& month,
                   const std::u16string& year,
                   bool enable_fido_auth,
                   bool was_checkbox_visible);
  void OnNewCardLinkClicked();
  int GetExpectedCvcLength();

  // CardUnmaskPromptView implementation.
  void Show() override;
  void Dismiss() override;
  void ControllerGone() override;
  void DisableAndWaitForVerification() override;
  void GotVerificationResult(const std::u16string& error_message,
                             bool allow_retry) override;

 private:

  // Returns either the fully initialized java counterpart of this bridge or
  // a is_null() reference if the creation failed. By using this method, the
  // bridge will try to recreate the java object if it failed previously (e.g.
  // because there was no native window available).
  jni_zero::ScopedJavaGlobalRef<JCardUnmaskBridge> GetOrCreateJavaObject();

  // The corresponding java object.
  jni_zero::ScopedJavaGlobalRef<JCardUnmaskBridge> java_object_internal_;

  raw_ptr<CardUnmaskPromptController> controller_;
  raw_ptr<content::WebContents> web_contents_;
};

}  // namespace autofill

#endif  // CHROME_BROWSER_UI_ANDROID_AUTOFILL_CARD_UNMASK_PROMPT_VIEW_ANDROID_H_
