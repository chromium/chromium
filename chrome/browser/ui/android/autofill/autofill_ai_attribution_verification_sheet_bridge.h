// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_ANDROID_AUTOFILL_AUTOFILL_AI_ATTRIBUTION_VERIFICATION_SHEET_BRIDGE_H_
#define CHROME_BROWSER_UI_ANDROID_AUTOFILL_AUTOFILL_AI_ATTRIBUTION_VERIFICATION_SHEET_BRIDGE_H_

#include <string>
#include <vector>

#include "base/functional/callback.h"
#include "base/memory/raw_ref.h"
#include "chrome/browser/autofill/android/jni_headers/AutofillAiAttributionVerificationSheetBridge_shared_jni.h"
#include "components/autofill/core/browser/foundations/autofill_client.h"
#include "components/autofill/core/browser/ui/autofill_ai/entity_attribute_update_details.h"
#include "third_party/jni_zero/jni_zero.h"

namespace content {
class WebContents;
}  // namespace content

namespace autofill {

class EntityAttributeUpdateDetails;

// Bridge class providing a C++ entry point to trigger the Autofill AI
// attribution verification bottom sheet on Android.
class AutofillAiAttributionVerificationSheetBridge {
 public:
  explicit AutofillAiAttributionVerificationSheetBridge(
      content::WebContents* web_contents);

  AutofillAiAttributionVerificationSheetBridge(
      const AutofillAiAttributionVerificationSheetBridge&) = delete;
  AutofillAiAttributionVerificationSheetBridge& operator=(
      const AutofillAiAttributionVerificationSheetBridge&) = delete;

  virtual ~AutofillAiAttributionVerificationSheetBridge();

  // Requests showing the attribution verification bottom sheet with `title`,
  // `subtitle`, and `attributes` for the window hosting `web_contents_`.
  // Immediately resolves `decision_cb` with `kDismiss` if `web_contents_` is
  // hidden, being destroyed, or has no native window. If an earlier sheet
  // session is still active, its callback is resolved with `kDismiss` before
  // handling the new request.
  virtual void RequestShowContent(
      const std::u16string& title,
      const std::u16string& subtitle,
      const std::vector<EntityAttributeUpdateDetails>& attributes,
      AutofillClient::AutofillAiVerificationDecisionCallback decision_cb);

  // -- JNI calls bridged from Java --
  void OnDecision(AutofillClient::AutofillAiVerificationDecision decision);

 private:
  friend class AutofillAiAttributionVerificationSheetBridgeTestApi;

  void ResetJavaBridge();

  const raw_ref<content::WebContents> web_contents_;
  jni_zero::ScopedJavaGlobalRef<JAutofillAiAttributionVerificationSheetBridge>
      java_bridge_;
  AutofillClient::AutofillAiVerificationDecisionCallback decision_cb_;
};

}  // namespace autofill

#endif  // CHROME_BROWSER_UI_ANDROID_AUTOFILL_AUTOFILL_AI_ATTRIBUTION_VERIFICATION_SHEET_BRIDGE_H_
