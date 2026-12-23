// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_ANDROID_AUTOFILL_CARD_EXPIRATION_DATE_FIX_FLOW_VIEW_ANDROID_H_
#define CHROME_BROWSER_UI_ANDROID_AUTOFILL_CARD_EXPIRATION_DATE_FIX_FLOW_VIEW_ANDROID_H_

#include "base/android/jni_string.h"
#include "base/memory/raw_ptr.h"
#include "chrome/android/chrome_jni_headers/AutofillExpirationDateFixFlowBridge_shared_jni.h"
#include "components/autofill/core/browser/ui/payments/card_expiration_date_fix_flow_view.h"
#include "third_party/jni_zero/jni_zero.h"

namespace content {
class WebContents;
}

namespace autofill {

class CardExpirationDateFixFlowController;

class CardExpirationDateFixFlowViewAndroid
    : public CardExpirationDateFixFlowView {
 public:
  CardExpirationDateFixFlowViewAndroid(
      CardExpirationDateFixFlowController* controller,
      content::WebContents* web_contents);

  CardExpirationDateFixFlowViewAndroid(
      const CardExpirationDateFixFlowViewAndroid&) = delete;
  CardExpirationDateFixFlowViewAndroid& operator=(
      const CardExpirationDateFixFlowViewAndroid&) = delete;

  ~CardExpirationDateFixFlowViewAndroid() override;

  void OnUserAccept(const std::u16string& month, const std::u16string& year);
  void OnUserDismiss();

  // CardExpirationDateFixFlowView implementation.
  void Show() override;
  void ControllerGone() override;

 private:

  // The corresponding java object.
  jni_zero::ScopedJavaGlobalRef<JAutofillExpirationDateFixFlowBridge>
      java_object_;

  raw_ptr<CardExpirationDateFixFlowController> controller_;

  raw_ptr<content::WebContents> web_contents_;
};

}  // namespace autofill

#endif  // CHROME_BROWSER_UI_ANDROID_AUTOFILL_CARD_EXPIRATION_DATE_FIX_FLOW_VIEW_ANDROID_H_
