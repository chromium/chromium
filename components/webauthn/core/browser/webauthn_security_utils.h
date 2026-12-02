// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_WEBAUTHN_CORE_BROWSER_WEBAUTHN_SECURITY_UTILS_H_
#define COMPONENTS_WEBAUTHN_CORE_BROWSER_WEBAUTHN_SECURITY_UTILS_H_

#include <optional>
#include <string>
#include <string_view>

#include "url/gurl.h"
#include "url/origin.h"

namespace webauthn {

enum class ValidationStatus {
  kSuccess,
  kOpaqueDomain,
  kInvalidProtocol,
  kInvalidDomain,
  kBadRelyingPartyId,
  kJsonParseError,
  kNoJsonMatchHitLimits,
  kNoJsonMatch,
  kAttemptedFetch,
  kWrongContentType,
};

// How an RP ID compares to its canonical form, i.e. the result of parsing it
// as a URL host.
//
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
//
// LINT.IfChange(RpIdCanonicalForm)
enum class RpIdCanonicalForm {
  // The RP ID is already canonical, e.g. "example.com" or
  // "xn--cigea-rta9e.com".
  kCanonical = 0,
  // The RP ID becomes canonical after ASCII-lowercasing it, e.g.
  // "Example.COM".
  kCanonicalAfterLowercasing = 1,
  // The RP ID can be canonicalized, but differs from its canonical form in
  // other ways, e.g. "cigüeña.com" (Unicode) or "exa%6Dple.com"
  // (percent-encoded).
  kNonCanonical = 2,
  // The RP ID cannot be parsed as a URL host at all.
  kInvalid = 3,
  kMaxValue = kInvalid,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/webauthn/enums.xml:WebAuthenticationRpIdCanonicalForm)

// Returns ValidationStatus::kSuccess if the caller origin is in principle
// authorized to make WebAuthn requests (i.e., it is an https origin or
// localhost), and an error otherwise.
ValidationStatus OriginAllowedToMakeWebAuthnRequests(url::Origin caller_origin);

// Returns whether a caller origin is allowed to claim a given Relying Party ID.
//
// This method returns false if the caller origin that isn't authorized to make
// WebAuthn requests (i.e., not an https origin or localhost).
bool OriginIsAllowedToClaimRelyingPartyId(
    const std::string& claimed_relying_party_id,
    const url::Origin& caller_origin);

// Returns the URL used for remote validation.
//
// Returns std::nullopt if `relying_party_id` does not look like a compliant
// hostname (e.g. an IP address), or if it is not in canonical host form and
// `features::kWebAuthnRejectNonCanonicalRpIds` is enabled.
std::optional<GURL> GetRemoteValidationUrl(const std::string& relying_party_id);

// Returns how `relying_party_id` compares to its canonical form.
RpIdCanonicalForm GetRpIdCanonicalForm(std::string_view relying_party_id);

}  // namespace webauthn

#endif  // COMPONENTS_WEBAUTHN_CORE_BROWSER_WEBAUTHN_SECURITY_UTILS_H_
