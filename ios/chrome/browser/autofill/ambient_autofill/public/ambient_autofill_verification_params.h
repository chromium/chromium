// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_AUTOFILL_AMBIENT_AUTOFILL_PUBLIC_AMBIENT_AUTOFILL_VERIFICATION_PARAMS_H_
#define IOS_CHROME_BROWSER_AUTOFILL_AMBIENT_AUTOFILL_PUBLIC_AMBIENT_AUTOFILL_VERIFICATION_PARAMS_H_

#import "components/autofill/core/browser/data_model/autofill_ai/entity_instance.h"
#import "components/autofill/core/browser/foundations/autofill_client.h"
#import "url/gurl.h"

// Parameters required to present the Ambient Autofill post-fill verification
// bottom sheet.
struct AmbientAutofillVerificationParams {
  AmbientAutofillVerificationParams(
      autofill::EntityInstance entity,
      GURL source_url,
      autofill::AutofillClient::AutofillAiVerificationDecisionCallback
          decision_callback);

  AmbientAutofillVerificationParams(const AmbientAutofillVerificationParams&) =
      delete;
  AmbientAutofillVerificationParams& operator=(
      const AmbientAutofillVerificationParams&) = delete;

  AmbientAutofillVerificationParams(
      AmbientAutofillVerificationParams&&) noexcept;
  AmbientAutofillVerificationParams& operator=(
      AmbientAutofillVerificationParams&&) noexcept;
  ~AmbientAutofillVerificationParams();

  // The personal context entity that was filled.
  autofill::EntityInstance entity;

  // The HTTPS URL of the entity's source for in-context verification.
  GURL source_url;

  // Callback invoked at most once with the user's verification decision.
  autofill::AutofillClient::AutofillAiVerificationDecisionCallback
      decision_callback;
};

#endif  // IOS_CHROME_BROWSER_AUTOFILL_AMBIENT_AUTOFILL_PUBLIC_AMBIENT_AUTOFILL_VERIFICATION_PARAMS_H_
