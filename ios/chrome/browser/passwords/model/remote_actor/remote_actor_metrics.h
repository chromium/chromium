// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_PASSWORDS_MODEL_REMOTE_ACTOR_REMOTE_ACTOR_METRICS_H_
#define IOS_CHROME_BROWSER_PASSWORDS_MODEL_REMOTE_ACTOR_REMOTE_ACTOR_METRICS_H_

#import "base/types/expected.h"

enum class RemoteActorParsingError;
enum class RemoteActorPreconditionError;

namespace remote_actor::proto {
class RemoteActorPasswordUploadRequest;
}  // namespace remote_actor::proto

// UMA histogram names for iOS Remote Actor credential sharing.
inline constexpr char kRemoteActorRequestParsingResultHistogram[] =
    "IOS.PasswordManager.RemoteActor.RequestParsingResult";
inline constexpr char kRemoteActorPreconditionFailureHistogram[] =
    "IOS.PasswordManager.RemoteActor.PreconditionFailure";
inline constexpr char kRemoteActorCallbackURLOpenedHistogram[] =
    "IOS.PasswordManager.RemoteActor.CallbackURLOpened";
inline constexpr char kRemoteActorCredentialSharingResultHistogram[] =
    "PasswordManager.RemoteActorCredentialSharing.Result";
inline constexpr char kRemoteActorCredentialSharingGeminiResultHistogram[] =
    "PasswordManager.RemoteActorCredentialSharing.Gemini.Result";

// Outcome of extracting, decrypting, and parsing an incoming Remote Actor
// credential sharing URL request on iOS, recorded to
// `IOS.PasswordManager.RemoteActor.RequestParsingResult`.
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(IOSRemoteActorRequestParsingResult)
enum class IOSRemoteActorRequestParsingResult {
  kSuccess = 0,
  kMissingQueryParameters = 1,
  kPayloadTooLarge = 2,
  kNonceTooLarge = 3,
  kInvalidBase64Payload = 4,
  kInvalidBase64Nonce = 5,
  kMissingKeyInKeychain = 6,
  kInvalidKeyLength = 7,
  kDecryptionFailed = 8,
  kInvalidProtobuf = 9,
  kMissingRequiredField = 10,
  kMaxValue = kMissingRequiredField,
};
// LINT.ThenChange(/tools/metrics/histograms/metadata/ios/enums.xml:IOSRemoteActorRequestParsingResult)

// Specific iOS identity or First Run precondition failure recorded to
// `IOS.PasswordManager.RemoteActor.PreconditionFailure` when a decrypted
// Remote Actor request is rejected before presenting the bottom sheet
// (breaking down `kUserIdentityOrSyncStateInvalid` in
// `PasswordManager.RemoteActorCredentialSharing.Result`). Policy blocks map
// directly to `kBlockedByPolicy` in that shared histogram and are not
// recorded to `IOS.PasswordManager.RemoteActor.PreconditionFailure`.
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(IOSRemoteActorPreconditionFailure)
enum class IOSRemoteActorPreconditionFailure {
  kFirstRunIncomplete = 0,
  kNotSignedIn = 1,
  kProfileMismatch = 2,
  kMaxValue = kProfileMismatch,
};
// LINT.ThenChange(/tools/metrics/histograms/metadata/ios/enums.xml:IOSRemoteActorPreconditionFailure)

// Records that an incoming Remote Actor URL lacked valid `payload` or `nonce`
// query parameters.
void RecordRemoteActorMissingQueryParameters();

// Records the outcome of decrypting and parsing a Remote Actor payload.
void RecordRemoteActorPayloadParsingResult(
    const base::expected<remote_actor::proto::RemoteActorPasswordUploadRequest,
                         RemoteActorParsingError>& result);

// Records `error` to the shared
// `PasswordManager.RemoteActorCredentialSharing.{Gemini.}Result` histograms
// (`kBlockedByPolicy` or `kUserIdentityOrSyncStateInvalid`), and records
// non-policy breakdowns to
// `IOS.PasswordManager.RemoteActor.PreconditionFailure`.
void RecordRemoteActorPreconditionError(RemoteActorPreconditionError error);

// Records `kOtherError` with `RemoteActorType::kGemini` to the shared
// `PasswordManager.RemoteActorCredentialSharing.{Gemini.}Result` histograms
// when a decrypted, precondition-validated request cannot be presented.
void RecordRemoteActorPresentationFailed();

// Records whether `UIApplication` successfully opened the Gemini callback URL.
void RecordRemoteActorCallbackURLOpened(bool opened);

#endif  // IOS_CHROME_BROWSER_PASSWORDS_MODEL_REMOTE_ACTOR_REMOTE_ACTOR_METRICS_H_
