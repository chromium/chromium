// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_ENTERPRISE_DEVICE_TRUST_CORE_COMMON_TYPES_H_
#define COMPONENTS_ENTERPRISE_DEVICE_TRUST_CORE_COMMON_TYPES_H_

#include <optional>
#include <string>

#include "base/containers/enum_set.h"

namespace enterprise_connectors {

// Represents the various policy levels for the Device Trust connector.
enum class DTCPolicyLevel {
  // For CBCM-managed browsers.
  kBrowser = 0,
  kMinValue = kBrowser,

  // For managed users logged-in to the profile.
  kUser = 1,
  kMaxValue = kUser,
};

using DTCPolicyLevelSet = base::EnumSet<DTCPolicyLevel>;

// Various possible outcomes to the attestation step in the overarching Device
// Trust connector attestation flow. These values are persisted to logs and
// should not be renumbered. Please update the DTAttestationResult enum in
// enums.xml when adding a new value here.
enum class DTAttestationResult {
  kMissingCoreSignals = 0,
  kMissingSigningKey = 1,
  kBadChallengeFormat = 2,
  kBadChallengeSource = 3,
  kFailedToSerializeKeyInfo = 4,
  kFailedToGenerateResponse = 5,
  kFailedToSignResponse = 6,
  kFailedToSerializeResponse = 7,
  kEmptySerializedResponse = 8,
  kSuccess = 9,
  kFailedToSerializeSignals = 10,
  kSuccessNoSignature = 11,
  kMaxValue = kSuccessNoSignature,
};

// Errors that may prevent a device identity attestation request from producing
// a challenge response.
enum class DeviceTrustError {
  kUnknown = 0,
  kTimeout,
  kFailedToParseChallenge,
  kFailedToCreateResponse,
  kTooManyRequests,
  kUrlNotAllowed,
  kServiceUnavailable,
  kInvalidOrigin,
};

// Used to convert an attestation `error` to a string. This function will return
// an empty string if `error` represents a success.
const std::string AttestationErrorToString(DTAttestationResult error);

// Returns true if `result` corresponds to one of the successful results.
bool IsSuccessAttestationResult(DTAttestationResult result);

// Used to convert `error` to a string representation.
const std::string DeviceTrustErrorToString(DeviceTrustError error);

// Response payload for the inline flow's attestation step, where the challenge
// response is created and signed.
struct AttestationResponse {
  std::string challenge_response{};
  DTAttestationResult result_code{};
};

// Top-level response payload to a request for a challenge response as part of
// a device identity attestation request.
struct DeviceTrustResponse {
  std::string challenge_response{};
  std::optional<DeviceTrustError> error;
  std::optional<DTAttestationResult> attestation_result;
};

}  // namespace enterprise_connectors

#endif  // COMPONENTS_ENTERPRISE_DEVICE_TRUST_CORE_COMMON_TYPES_H_
