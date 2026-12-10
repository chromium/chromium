// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Cross-platform WebAuthn UMA metrics enums and recording helpers shared across
// desktop, Android, and iOS. Chrome-specific WebAuthn metrics remain in
// `//chrome/browser/webauthn/webauthn_metrics_util.h`.

#ifndef COMPONENTS_WEBAUTHN_CORE_BROWSER_WEBAUTHN_METRICS_UTIL_H_
#define COMPONENTS_WEBAUTHN_CORE_BROWSER_WEBAUTHN_METRICS_UTIL_H_

#include "components/webauthn/core/browser/webauthn_request_outcome_enums.h"

namespace webauthn::metrics {

// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
enum class GPMMakeCredentialEvents {
  // LINT.IfChange
  kStarted = 0,
  kSuccess = 1,
  kFailure = 2,
  kMaxValue = kFailure,
  // LINT.ThenChange(//tools/metrics/histograms/metadata/webauthn/enums.xml)
};

// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
enum class GPMGetAssertionEvents {
  // LINT.IfChange
  kStarted = 0,
  kSuccess = 1,
  kFailure = 2,
  kMaxValue = kFailure,
  // LINT.ThenChange(//tools/metrics/histograms/metadata/webauthn/enums.xml)
};

// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
//
// LINT.IfChange(PasskeyUpgradeResult)
enum class PasskeyUpgradeResult {
  kSuccess = 0,
  kGpmDisabled = 1,
  kOptOut = 2,
  kEnclaveNotInitialized = 3,
  kPasswordStoreError = 4,
  kNoMatchingPassword = 5,
  kNoRecentlyUsedPassword = 6,
  kEnclaveError = 7,
  kSecurityDomainStateStale = 8,
  kOffTheRecord = 9,
  kMaxValue = kOffTheRecord,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/webauthn/enums.xml:PasskeyUpgradeResultEnum)

// Records the number of passkeys available for a Conditional UI request.
void RecordConditionalUiPasskeyCount(int passkey_count);

// Records a lifecycle event for a GPM passkey creation (MakeCredential) flow.
void RecordGPMMakeCredentialEvent(GPMMakeCredentialEvents event);

// Records a lifecycle event for a GPM passkey assertion (GetAssertion) flow.
void RecordGPMGetAssertionEvent(GPMGetAssertionEvents event);

// Records the outcome of an automatic passkey upgrade request.
void RecordPasskeyUpgradeResultHistogram(PasskeyUpgradeResult result);

// Records the result of a WebAuthn GetAssertion request.
void RecordGetAssertionResult(CredentialRequestResult result);

// Records the result of a WebAuthn MakeCredential request.
void RecordMakeCredentialResult(CredentialRequestResult result);

}  // namespace webauthn::metrics

#endif  // COMPONENTS_WEBAUTHN_CORE_BROWSER_WEBAUTHN_METRICS_UTIL_H_
