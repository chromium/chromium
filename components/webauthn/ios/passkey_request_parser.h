// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_WEBAUTHN_IOS_PASSKEY_REQUEST_PARSER_H_
#define COMPONENTS_WEBAUTHN_IOS_PASSKEY_REQUEST_PARSER_H_

#import "base/functional/function_ref.h"
#import "base/types/expected.h"
#import "base/values.h"
#import "components/webauthn/ios/passkey_request_params.h"
#import "components/webauthn/ios/passkey_types.h"
#import "url/origin.h"

namespace webauthn {

// Events received from the Passkey JavaScript shim.
enum class PasskeyScriptEvent {
  kCancelRequest,
  kCleanupRequest,
  kHandleGetRequest,
  kHandleCreateRequest,
  kLogGetRequest,
  kLogCreateRequest,
  kLogGetResolvedGpm,
  kLogGetResolvedNonGpm,
  kLogCreateResolvedGpm,
  kLogCreateResolvedNonGpm,
  kSignalUnknownCredential,
  kSignalCurrentUserDetails,
  kSignalAllAcceptedCredentials,
};

// Function to check if a credential exists in GPM.
using IsGpmPasskeyFunc =
    base::FunctionRef<bool(const std::string& rp_id,
                           const std::string& credential_id)>;

// List of errors which can be returned by the parsing methods below.
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(PasskeysParsingError)
enum class PasskeysParsingError {
  kMissingFrameId = 0,
  kEmptyFrameId = 1,
  kMissingRequestId = 2,
  kEmptyRequestId = 3,
  kMissingRequest = 4,
  kMissingChallenge = 5,
  kEmptyChallenge = 6,
  kMalformedChallenge = 7,
  kMissingRpEntity = 8,
  kMissingRpId = 9,
  kEmptyRpId = 10,
  kMissingConditional = 11,
  kMissingUserEntity = 12,
  kMissingUserId = 13,
  kEmptyUserId = 14,
  kMalformedUserId = 15,
  kMissingCredentialType = 16,
  kMissingCredentialId = 17,
  kEmptyCredentialId = 18,
  kMalformedCredentialId = 19,
  kMissingExtensions = 20,
  kEvalByCredentialOnCreate = 21,
  kMissingEvalByCredential = 22,
  kMalformedEvalByCredential = 23,
  kEvalByCredentialNotAllowed = 24,
  kMissingFirstPRFInput = 25,
  kMalformedFirstPRFInput = 26,
  kMalformedSecondPRFInput = 27,
  kPRFInputTooLarge = 28,
  kUserIdTooLarge = 29,
  kMissingAlgorithm = 30,
  kUnsupportedAlgorithm = 31,
  kMaxValue = kUnsupportedAlgorithm,
};
// LINT.ThenChange(//tools/metrics/histograms/enums.xml:PasskeysParsingError)

// Builds a IOSPasskeyClient::RequestInfo object from the parameters contained
// in the provided dictionary.
base::expected<IOSPasskeyClient::RequestInfo, PasskeysParsingError>
BuildRequestInfo(const base::DictValue& dict);

// Builds an ExtractAssertionRequestParams object from the parameters contained
// in the provided dictionary.
base::expected<AssertionRequestParams, PasskeysParsingError>
BuildAssertionRequestParams(IOSPasskeyClient::RequestInfo request_info,
                            const base::DictValue& dict);

// Build a RegistrationRequestParams object from the parameters contained in the
// provided dictionary.
base::expected<RegistrationRequestParams, PasskeysParsingError>
BuildRegistrationRequestParams(IOSPasskeyClient::RequestInfo request_info,
                               const base::DictValue& dict);

// Converts an ExtensionOutputData object to the
// AuthenticationExtensionsClientOutputsJSON structure defined in
// passkey_controller.ts.
base::DictValue ToAuthenticationExtensionsClientOutputsJSON(
    passkey_model_utils::ExtensionOutputData extension_output_data);

// Builds a SignalUnknownCredentialParams object from the parameters contained
// in the provided dictionary.
std::optional<SignalUnknownCredentialParams> BuildSignalUnknownCredentialParams(
    const base::DictValue& dict);

// Builds a SignalCurrentUserDetailsParams object from the parameters contained
// in the provided dictionary.
std::optional<SignalCurrentUserDetailsParams>
BuildSignalCurrentUserDetailsParams(const base::DictValue& dict);

// Builds a SignalAllAcceptedCredentialsParams object from the parameters
// contained in the provided dictionary.
std::optional<SignalAllAcceptedCredentialsParams>
BuildSignalAllAcceptedCredentialsParams(const base::DictValue& dict);

// Parses the event string into a strongly typed enum.
std::optional<PasskeyScriptEvent> ParsePasskeyScriptEvent(
    const base::DictValue& dict,
    const url::Origin& caller_origin,
    IsGpmPasskeyFunc is_gpm_passkey_func);

// Extracts the mediation mode (modal vs conditional) from the script message
// dictionary if present (at top-level "isConditional" or nested under
// "request.isConditional").
std::optional<PasskeyRequestMediation> ParsePasskeyRequestMediation(
    const base::DictValue& dict);

}  // namespace webauthn

#endif  // COMPONENTS_WEBAUTHN_IOS_PASSKEY_REQUEST_PARSER_H_
