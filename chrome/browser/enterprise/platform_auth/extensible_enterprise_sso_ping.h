// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ENTERPRISE_PLATFORM_AUTH_EXTENSIBLE_ENTERPRISE_SSO_PING_H_
#define CHROME_BROWSER_ENTERPRISE_PLATFORM_AUTH_EXTENSIBLE_ENTERPRISE_SSO_PING_H_

#import "chrome/browser/enterprise/platform_auth/extensible_enterprise_sso_auth_controller_delegate.h"

namespace enterprise_auth {

inline constexpr char kPingFailureReasonHistogram[] =
    "Enterprise.ExtensibleEnterpriseSSO.Ping.Failure.Reason";

// Failure reasons when handling a Ping Identity SSO authorization request or
// response. Recorded to
// `Enterprise.ExtensibleEnterpriseSSO.Ping.Failure.Reason`.
//
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
//
// LINT.IfChange(PingSsoFailureReason)
enum class PingSsoFailureReason {
  kOsError = 0,
  kNoResponse = 1,
  kExtensionError = 2,
  kMissingProtocolVersion = 3,
  kUnexpectedProtocolVersion = 4,
  kMissingAuthHeaders = 5,
  kMalformedAuthHeaders = 6,
  kAllHeadersRejected = 7,
  kMaxValue = kAllHeadersRejected,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/enterprise/enums.xml:PingSsoFailureReason)

}  // namespace enterprise_auth

// `SSOServiceAuthControllerDelegate` implementation for Ping Identity. It
// speaks the Chrome Extensible Enterprise SSO redirect extension protocol:
// the request asks the SSO extension for the "chrome_sso_get_headers"
// operation, and the response carries the authentication headers as a JSON
// object in its "chrome_sso_auth_headers" header field.
@interface SSOServicePingAuthControllerDelegate
    : SSOServiceAuthControllerDelegate
@end

#endif  // CHROME_BROWSER_ENTERPRISE_PLATFORM_AUTH_EXTENSIBLE_ENTERPRISE_SSO_PING_H_
