// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/passwords/model/remote_actor/remote_actor_metrics.h"

#import <optional>

#import "base/metrics/histogram_functions.h"
#import "components/password_manager/core/browser/remote_actor/remote_actor_credential_sharing_result.h"
#import "components/password_manager/core/common/remote_actor/remote_actor_credential_sharing_policy.h"
#import "ios/chrome/browser/passwords/model/remote_actor/proto/remote_actor_password_upload_request.pb.h"
#import "ios/chrome/browser/passwords/model/remote_actor/remote_actor_payload_parser.h"
#import "ios/chrome/browser/passwords/model/remote_actor/remote_actor_precondition_checker.h"

namespace {

IOSRemoteActorRequestParsingResult ToParsingResultBucket(
    const base::expected<remote_actor::proto::RemoteActorPasswordUploadRequest,
                         RemoteActorParsingError>& result) {
  if (result.has_value()) {
    return IOSRemoteActorRequestParsingResult::kSuccess;
  }

  switch (result.error()) {
    case RemoteActorParsingError::kPayloadTooLarge:
      return IOSRemoteActorRequestParsingResult::kPayloadTooLarge;
    case RemoteActorParsingError::kNonceTooLarge:
      return IOSRemoteActorRequestParsingResult::kNonceTooLarge;
    case RemoteActorParsingError::kInvalidBase64Payload:
      return IOSRemoteActorRequestParsingResult::kInvalidBase64Payload;
    case RemoteActorParsingError::kInvalidBase64Nonce:
      return IOSRemoteActorRequestParsingResult::kInvalidBase64Nonce;
    case RemoteActorParsingError::kMissingKeyInKeychain:
      return IOSRemoteActorRequestParsingResult::kMissingKeyInKeychain;
    case RemoteActorParsingError::kInvalidKeyLength:
      return IOSRemoteActorRequestParsingResult::kInvalidKeyLength;
    case RemoteActorParsingError::kDecryptionFailed:
      return IOSRemoteActorRequestParsingResult::kDecryptionFailed;
    case RemoteActorParsingError::kInvalidProtobuf:
      return IOSRemoteActorRequestParsingResult::kInvalidProtobuf;
    case RemoteActorParsingError::kMissingRequiredField:
      return IOSRemoteActorRequestParsingResult::kMissingRequiredField;
  }
}

}  // namespace

void RecordRemoteActorMissingQueryParameters() {
  base::UmaHistogramEnumeration(
      kRemoteActorRequestParsingResultHistogram,
      IOSRemoteActorRequestParsingResult::kMissingQueryParameters);
}

void RecordRemoteActorPayloadParsingResult(
    const base::expected<remote_actor::proto::RemoteActorPasswordUploadRequest,
                         RemoteActorParsingError>& result) {
  base::UmaHistogramEnumeration(kRemoteActorRequestParsingResultHistogram,
                                ToParsingResultBucket(result));
}

void RecordRemoteActorPreconditionError(RemoteActorPreconditionError error) {
  std::optional<IOSRemoteActorPreconditionFailure> failure_bucket;
  password_manager::RemoteActorCredentialSharingResult shared_result;
  switch (error) {
    case RemoteActorPreconditionError::kFirstRunIncomplete:
      failure_bucket = IOSRemoteActorPreconditionFailure::kFirstRunIncomplete;
      shared_result = password_manager::RemoteActorCredentialSharingResult::
          kUserIdentityOrSyncStateInvalid;
      break;
    case RemoteActorPreconditionError::kNotSignedIn:
      failure_bucket = IOSRemoteActorPreconditionFailure::kNotSignedIn;
      shared_result = password_manager::RemoteActorCredentialSharingResult::
          kUserIdentityOrSyncStateInvalid;
      break;
    case RemoteActorPreconditionError::kProfileMismatch:
      failure_bucket = IOSRemoteActorPreconditionFailure::kProfileMismatch;
      shared_result = password_manager::RemoteActorCredentialSharingResult::
          kUserIdentityOrSyncStateInvalid;
      break;
    case RemoteActorPreconditionError::kBlockedByPolicy:
      shared_result = password_manager::RemoteActorCredentialSharingResult::
          kBlockedByPolicy;
      break;
  }
  password_manager::LogRemoteActorCredentialSharingResult(
      shared_result, password_manager::RemoteActorType::kGemini);
  if (failure_bucket.has_value()) {
    base::UmaHistogramEnumeration(kRemoteActorPreconditionFailureHistogram,
                                  *failure_bucket);
  }
}

void RecordRemoteActorPresentationFailed() {
  password_manager::LogRemoteActorCredentialSharingResult(
      password_manager::RemoteActorCredentialSharingResult::kOtherError,
      password_manager::RemoteActorType::kGemini);
}

void RecordRemoteActorCallbackURLOpened(bool opened) {
  base::UmaHistogramBoolean(kRemoteActorCallbackURLOpenedHistogram, opened);
}
