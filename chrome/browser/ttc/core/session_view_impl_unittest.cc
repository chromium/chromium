// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ttc/core/session_view_impl.h"

#include "chrome/browser/ttc/core/warning_codes.h"
#include "chrome/browser/ui/toasts/api/toast_id.h"
#include "components/ttc/app/public/error_codes.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace ttc {

namespace {

TEST(SessionViewImplTest, ErrorsMapToToasts) {
  static constexpr struct {
    ErrorCode error;
    ToastId expected_toast;
  } kTestCases[] = {
      {ErrorCode::kUnknown, ToastId::kTtcGenericError},
      {ErrorCode::kRateLimited, ToastId::kTtcGenericError},
      {ErrorCode::kSafetyBlocked, ToastId::kTtcSafetyBlockedError},
      {ErrorCode::kInternalBackendError, ToastId::kTtcGenericError},
      {ErrorCode::kSessionExpired, ToastId::kTtcGenericError},
      {ErrorCode::kOptimizationGuideUnavailable, ToastId::kTtcGenericError},
      {ErrorCode::kExecutionSessionCreationFailed, ToastId::kTtcGenericError},
      {ErrorCode::kAudioNoMicrophoneDetected, ToastId::kTtcNoMicrophoneError},
      {ErrorCode::kAudioMicrophoneInUse, ToastId::kTtcNoMicrophoneError},
      {ErrorCode::kAudioUnknownError, ToastId::kTtcGenericError},
      {ErrorCode::kSetupTimeout, ToastId::kTtcGenericError},
      {ErrorCode::kInactivityTimeout, ToastId::kTtcInactivityTimeout},
      {ErrorCode::kPermissionDenied, ToastId::kTtcPermissionDenied},
  };

  for (const auto& test_case : kTestCases) {
    SCOPED_TRACE(test_case.error);
    EXPECT_EQ(GetToastIdForError(test_case.error), test_case.expected_toast);
  }
}

TEST(SessionViewImplTest, WarningsMapToToasts) {
  static constexpr struct {
    WarningCode warning;
    ToastId expected_toast;
  } kTestCases[] = {
      {WarningCode::kSpeakerMuted, ToastId::kTtcSpeakerMuted},
      {WarningCode::kSpeakerVolumeLow, ToastId::kTtcSpeakerVolumeLow},
      {WarningCode::kPageRestricted, ToastId::kTtcPageRestricted},
      {WarningCode::kSystemMicrophoneMuted, ToastId::kTtcMicrophoneMuted},
  };

  for (const auto& test_case : kTestCases) {
    SCOPED_TRACE(test_case.warning);
    EXPECT_EQ(GetToastIdForWarning(test_case.warning),
              test_case.expected_toast);
  }
}

}  // namespace

}  // namespace ttc
