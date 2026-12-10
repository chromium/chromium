// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/webauthn/core/browser/webauthn_metrics_util.h"

#include "base/metrics/histogram_functions.h"
#include "components/webauthn/core/browser/webauthn_request_outcome_enums.h"

namespace webauthn::metrics {

void RecordConditionalUiPasskeyCount(int passkey_count) {
  // Maximum bucket for reporting number of passkeys present for a given
  // Conditional UI request.
  constexpr int kPasskeyCountMax = 10;
  base::UmaHistogramExactLinear("WebAuthentication.ConditionalUiPasskeyCount",
                                passkey_count, kPasskeyCountMax);
}

void RecordGPMMakeCredentialEvent(GPMMakeCredentialEvents event) {
  base::UmaHistogramEnumeration("WebAuthentication.GPM.MakeCredential", event);
}

void RecordGPMGetAssertionEvent(GPMGetAssertionEvents event) {
  base::UmaHistogramEnumeration("WebAuthentication.GPM.GetAssertion", event);
}

void RecordPasskeyUpgradeResultHistogram(PasskeyUpgradeResult result) {
  base::UmaHistogramEnumeration(
      "WebAuthentication.AutomaticPasskeyUpgrade.Result", result);
}

void RecordGetAssertionResult(CredentialRequestResult result) {
  base::UmaHistogramEnumeration("WebAuthentication.GetAssertion.Result",
                                result);
}

void RecordMakeCredentialResult(CredentialRequestResult result) {
  base::UmaHistogramEnumeration("WebAuthentication.MakeCredential.Result",
                                result);
}

}  // namespace webauthn::metrics
