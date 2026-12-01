// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/passwords/model/remote_actor/remote_actor_metrics.h"

#import "base/test/metrics/histogram_tester.h"
#import "base/types/expected.h"
#import "components/password_manager/core/browser/remote_actor/remote_actor_credential_sharing_result.h"
#import "ios/chrome/browser/passwords/model/remote_actor/proto/remote_actor_password_upload_request.pb.h"
#import "ios/chrome/browser/passwords/model/remote_actor/remote_actor_payload_parser.h"
#import "ios/chrome/browser/passwords/model/remote_actor/remote_actor_precondition_checker.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"

namespace {

using password_manager::RemoteActorCredentialSharingResult;
using RemoteActorMetricsTest = PlatformTest;

// Tests that missing query parameters and all payload parsing outcomes are
// recorded to `IOS.PasswordManager.RemoteActor.RequestParsingResult`.
TEST_F(RemoteActorMetricsTest, RecordRequestParsingResults) {
  {
    base::HistogramTester histogram_tester;
    RecordRemoteActorMissingQueryParameters();
    histogram_tester.ExpectUniqueSample(
        kRemoteActorRequestParsingResultHistogram,
        IOSRemoteActorRequestParsingResult::kMissingQueryParameters, 1);
  }

  {
    base::HistogramTester histogram_tester;
    remote_actor::proto::RemoteActorPasswordUploadRequest request;
    RecordRemoteActorPayloadParsingResult(base::ok(request));
    histogram_tester.ExpectUniqueSample(
        kRemoteActorRequestParsingResultHistogram,
        IOSRemoteActorRequestParsingResult::kSuccess, 1);
  }

  const struct {
    RemoteActorParsingError error;
    IOSRemoteActorRequestParsingResult expected_bucket;
  } kErrorCases[] = {
      {RemoteActorParsingError::kPayloadTooLarge,
       IOSRemoteActorRequestParsingResult::kPayloadTooLarge},
      {RemoteActorParsingError::kNonceTooLarge,
       IOSRemoteActorRequestParsingResult::kNonceTooLarge},
      {RemoteActorParsingError::kInvalidBase64Payload,
       IOSRemoteActorRequestParsingResult::kInvalidBase64Payload},
      {RemoteActorParsingError::kInvalidBase64Nonce,
       IOSRemoteActorRequestParsingResult::kInvalidBase64Nonce},
      {RemoteActorParsingError::kMissingKeyInKeychain,
       IOSRemoteActorRequestParsingResult::kMissingKeyInKeychain},
      {RemoteActorParsingError::kInvalidKeyLength,
       IOSRemoteActorRequestParsingResult::kInvalidKeyLength},
      {RemoteActorParsingError::kDecryptionFailed,
       IOSRemoteActorRequestParsingResult::kDecryptionFailed},
      {RemoteActorParsingError::kInvalidProtobuf,
       IOSRemoteActorRequestParsingResult::kInvalidProtobuf},
      {RemoteActorParsingError::kMissingRequiredField,
       IOSRemoteActorRequestParsingResult::kMissingRequiredField},
  };

  for (const auto& test_case : kErrorCases) {
    SCOPED_TRACE(static_cast<int>(test_case.expected_bucket));
    base::HistogramTester histogram_tester;
    RecordRemoteActorPayloadParsingResult(base::unexpected(test_case.error));
    histogram_tester.ExpectUniqueSample(
        kRemoteActorRequestParsingResultHistogram, test_case.expected_bucket,
        1);
  }
}

// Tests that precondition check errors are recorded to
// `IOS.PasswordManager.RemoteActor.PreconditionFailure` (for identity/FRE
// errors) and `PasswordManager.RemoteActorCredentialSharing.{Gemini.}Result`.
TEST_F(RemoteActorMetricsTest, RecordPreconditionErrors) {
  const struct {
    RemoteActorPreconditionError error;
    IOSRemoteActorPreconditionFailure expected_failure_bucket;
  } kIdentityErrorCases[] = {
      {RemoteActorPreconditionError::kFirstRunIncomplete,
       IOSRemoteActorPreconditionFailure::kFirstRunIncomplete},
      {RemoteActorPreconditionError::kNotSignedIn,
       IOSRemoteActorPreconditionFailure::kNotSignedIn},
      {RemoteActorPreconditionError::kProfileMismatch,
       IOSRemoteActorPreconditionFailure::kProfileMismatch},
  };

  for (const auto& test_case : kIdentityErrorCases) {
    SCOPED_TRACE(static_cast<int>(test_case.expected_failure_bucket));
    base::HistogramTester histogram_tester;
    RecordRemoteActorPreconditionError(test_case.error);
    histogram_tester.ExpectUniqueSample(
        kRemoteActorPreconditionFailureHistogram,
        test_case.expected_failure_bucket, 1);
    histogram_tester.ExpectUniqueSample(
        kRemoteActorCredentialSharingResultHistogram,
        RemoteActorCredentialSharingResult::kUserIdentityOrSyncStateInvalid, 1);
    histogram_tester.ExpectUniqueSample(
        kRemoteActorCredentialSharingGeminiResultHistogram,
        RemoteActorCredentialSharingResult::kUserIdentityOrSyncStateInvalid, 1);
  }

  {
    base::HistogramTester histogram_tester;
    RecordRemoteActorPreconditionError(
        RemoteActorPreconditionError::kBlockedByPolicy);
    histogram_tester.ExpectTotalCount(kRemoteActorPreconditionFailureHistogram,
                                      0);
    histogram_tester.ExpectUniqueSample(
        kRemoteActorCredentialSharingResultHistogram,
        RemoteActorCredentialSharingResult::kBlockedByPolicy, 1);
    histogram_tester.ExpectUniqueSample(
        kRemoteActorCredentialSharingGeminiResultHistogram,
        RemoteActorCredentialSharingResult::kBlockedByPolicy, 1);
  }
}

// Tests that presentation failures record `kOtherError` in
// `PasswordManager.RemoteActorCredentialSharing.{Gemini.}Result`.
TEST_F(RemoteActorMetricsTest, RecordPresentationFailed) {
  base::HistogramTester histogram_tester;
  RecordRemoteActorPresentationFailed();
  histogram_tester.ExpectTotalCount(kRemoteActorPreconditionFailureHistogram,
                                    0);
  histogram_tester.ExpectUniqueSample(
      kRemoteActorCredentialSharingResultHistogram,
      RemoteActorCredentialSharingResult::kOtherError, 1);
  histogram_tester.ExpectUniqueSample(
      kRemoteActorCredentialSharingGeminiResultHistogram,
      RemoteActorCredentialSharingResult::kOtherError, 1);
}

// Tests that callback URL open outcomes are recorded to
// `IOS.PasswordManager.RemoteActor.CallbackURLOpened`.
TEST_F(RemoteActorMetricsTest, RecordCallbackURLOpened) {
  base::HistogramTester histogram_tester;
  RecordRemoteActorCallbackURLOpened(true);
  RecordRemoteActorCallbackURLOpened(false);
  histogram_tester.ExpectBucketCount(kRemoteActorCallbackURLOpenedHistogram,
                                     true, 1);
  histogram_tester.ExpectBucketCount(kRemoteActorCallbackURLOpenedHistogram,
                                     false, 1);
}

}  // namespace
