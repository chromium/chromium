// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/ai/ai_session_metrics.h"

#include <string_view>

#include "base/metrics/histogram_functions.h"
#include "base/notreached.h"
#include "components/language_detection/content/common/language_detection.mojom-blink.h"
#include "third_party/blink/public/mojom/ai/ai_manager.mojom-blink.h"
#include "third_party/blink/public/mojom/on_device_translation/translation_manager.mojom-blink.h"

namespace blink {

namespace {

std::string_view StartStateToMetricSuffix(AISessionStartState start_state) {
  switch (start_state) {
    case AISessionStartState::kAvailable:
      return "Available";
    case AISessionStartState::kDownloadRequired:
      return "DownloadRequired";
    case AISessionStartState::kUnknownOrUnavailable:
      return "";
  }
  NOTREACHED();
}

void EmitOverallCreateResult(AIMetrics::AISessionType session_type,
                             AISessionCreateResult result) {
  base::UmaHistogramEnumeration(
      AIMetrics::GetAISessionCreateResultMetricName(session_type), result);
}

}  // namespace

// static
AISessionCreateResult AISessionCreateRecorder::ToSessionCreateResult(
    mojom::blink::AIManagerCreateClientError error) {
  switch (error) {
    case mojom::blink::AIManagerCreateClientError::kUnableToCreateSession:
      return AISessionCreateResult::kUnableToCreateSession;
    case mojom::blink::AIManagerCreateClientError::kUnableToCalculateTokenSize:
      return AISessionCreateResult::kUnableToCalculateTokenSize;
    case mojom::blink::AIManagerCreateClientError::kInitialInputTooLarge:
      return AISessionCreateResult::kInitialInputTooLarge;
  }
  NOTREACHED();
}

// static
AISessionCreateResult AISessionCreateRecorder::ToSessionCreateResult(
    mojom::blink::CreateTranslatorError error) {
  using mojom::blink::CreateTranslatorError;
  switch (error) {
    case CreateTranslatorError::kInvalidBinary:
    case CreateTranslatorError::kInvalidFunctionPointer:
    case CreateTranslatorError::kFailedToInitialize:
    case CreateTranslatorError::kFailedToCreateTranslator:
    case CreateTranslatorError::kInvalidVersion:
    case CreateTranslatorError::kExceedsLanguagePackCountLimitation:
      return AISessionCreateResult::kUnableToCreateSession;
    case CreateTranslatorError::kLibraryInstallFailed:
    case CreateTranslatorError::kLanguagePackDownloadFailed:
    case CreateTranslatorError::kOffline:
      return AISessionCreateResult::kDownloadFailed;
    case CreateTranslatorError::kUnsupportedDevice:
      return AISessionCreateResult::kUnavailableGpuBlockedOrModelNotEligible;
    case CreateTranslatorError::kNotEnoughDiskSpace:
      return AISessionCreateResult::kUnavailableInsufficientDiskSpace;
    case CreateTranslatorError::kServiceCrashed:
    case CreateTranslatorError::kExceedsServiceCountLimitation:
    case CreateTranslatorError::kExceedsPendingTaskCountLimitation:
      return AISessionCreateResult::kUnavailableServiceCrashedOrNotRunning;
    case CreateTranslatorError::kDisallowedByPolicy:
      return AISessionCreateResult::kUnavailableEnterprisePolicyDisabled;
    case CreateTranslatorError::kDataSaverEnabled:
    case CreateTranslatorError::kMeteredConnectionBlocked:
      return AISessionCreateResult::kDownloadBlocked;
    case CreateTranslatorError::kInvalidStoragePartition:
      return AISessionCreateResult::kUnknown;
    case CreateTranslatorError::kNotSupportedLanguage:
      return AISessionCreateResult::kUnavailableUnsupportedLanguage;
  }
  NOTREACHED();
}

AISessionCreateRecorder::AISessionCreateRecorder(
    AIMetrics::AISessionType session_type)
    : session_type_(session_type), start_time_(base::TimeTicks::Now()) {}

AISessionCreateRecorder::~AISessionCreateRecorder() {
  if (!did_record_) {
    Emit(AISessionCreateResult::kAbortedOrContextDestroyed);
  }
}

AISessionCreateResult AISessionCreateRecorder::ObserveModelAvailability(
    mojom::blink::ModelAvailabilityCheckResult result) {
  using mojom::blink::ModelAvailabilityCheckResult;
  switch (result) {
    case ModelAvailabilityCheckResult::kAvailable:
      start_state_ = AISessionStartState::kAvailable;
      return AISessionCreateResult::kSuccess;
    case ModelAvailabilityCheckResult::kDownloadable:
    case ModelAvailabilityCheckResult::kDownloading:
      start_state_ = AISessionStartState::kDownloadRequired;
      return AISessionCreateResult::kSuccess;
    case ModelAvailabilityCheckResult::kUnavailableFeatureNotEnabled:
    case ModelAvailabilityCheckResult::kUnavailableFeatureExecutionNotEnabled:
    case ModelAvailabilityCheckResult::kUnavailableConfigNotAvailableForFeature:
      start_state_ = AISessionStartState::kUnknownOrUnavailable;
      return AISessionCreateResult::kUnavailableFeatureNotEnabled;
    case ModelAvailabilityCheckResult::kUnavailableEnterprisePolicyDisabled:
      start_state_ = AISessionStartState::kUnknownOrUnavailable;
      return AISessionCreateResult::kUnavailableEnterprisePolicyDisabled;
    case ModelAvailabilityCheckResult::kUnavailableGpuBlocked:
    case ModelAvailabilityCheckResult::kUnavailableModelNotEligible:
    case ModelAvailabilityCheckResult::kUnavailableValidationPending:
    case ModelAvailabilityCheckResult::kUnavailableValidationFailed:
    case ModelAvailabilityCheckResult::kUnavailableTranslationNotEligible:
      start_state_ = AISessionStartState::kUnknownOrUnavailable;
      return AISessionCreateResult::kUnavailableGpuBlockedOrModelNotEligible;
    case ModelAvailabilityCheckResult::kUnavailableInsufficientDiskSpace:
    case ModelAvailabilityCheckResult::
        kUnavailableInsufficientDiskSpaceForCaches:
      start_state_ = AISessionStartState::kUnknownOrUnavailable;
      return AISessionCreateResult::kUnavailableInsufficientDiskSpace;
    case ModelAvailabilityCheckResult::kUnavailableServiceNotRunning:
    case ModelAvailabilityCheckResult::kUnavailableTooManyRecentCrashes:
      start_state_ = AISessionStartState::kUnknownOrUnavailable;
      return AISessionCreateResult::kUnavailableServiceCrashedOrNotRunning;
    case ModelAvailabilityCheckResult::kUnavailableUnsupportedLanguage:
      start_state_ = AISessionStartState::kUnknownOrUnavailable;
      return AISessionCreateResult::kUnavailableUnsupportedLanguage;
    case ModelAvailabilityCheckResult::
        kUnavailableIncompatiblePreferenceOptions:
    case ModelAvailabilityCheckResult::kUnavailableUnsupportedEmbeddingSpace:
      start_state_ = AISessionStartState::kUnknownOrUnavailable;
      return AISessionCreateResult::kInvalidOptions;
    case ModelAvailabilityCheckResult::kUnavailableUnknown:
      start_state_ = AISessionStartState::kUnknownOrUnavailable;
      return AISessionCreateResult::kUnknown;
    case ModelAvailabilityCheckResult::kUnavailableSafetyModelNotAvailable:
    case ModelAvailabilityCheckResult::
        kUnavailableSafetyConfigNotAvailableForFeature:
    case ModelAvailabilityCheckResult::
        kUnavailableLanguageDetectionModelNotAvailable:
    case ModelAvailabilityCheckResult::kUnavailableModelAdaptationNotAvailable:
      start_state_ = AISessionStartState::kUnknownOrUnavailable;
      return AISessionCreateResult::
          kUnavailableModelAdaptationOrDependencyNotAvailable;
    case ModelAvailabilityCheckResult::kUnavailableMeteredNetwork:
      start_state_ = AISessionStartState::kUnknownOrUnavailable;
      return AISessionCreateResult::kDownloadBlocked;
  }
  NOTREACHED();
}

AISessionCreateResult AISessionCreateRecorder::ObserveTranslatorAvailability(
    mojom::blink::CanCreateTranslatorResult result) {
  using mojom::blink::CanCreateTranslatorResult;
  switch (result) {
    case CanCreateTranslatorResult::kReadily:
    // `kAfterDownloadTranslatorCreationRequired` means resources are already on
    // disk, masked behind user activation until the origin creates a
    // translator.
    case CanCreateTranslatorResult::kAfterDownloadTranslatorCreationRequired:
      start_state_ = AISessionStartState::kAvailable;
      return AISessionCreateResult::kSuccess;
    case CanCreateTranslatorResult::kAfterDownloadLibraryNotReady:
    case CanCreateTranslatorResult::kAfterDownloadLanguagePackNotReady:
    case CanCreateTranslatorResult::
        kAfterDownloadLibraryAndLanguagePackNotReady:
      start_state_ = AISessionStartState::kDownloadRequired;
      return AISessionCreateResult::kSuccess;
    case CanCreateTranslatorResult::kNoNotSupportedLanguage:
      start_state_ = AISessionStartState::kUnknownOrUnavailable;
      return AISessionCreateResult::kUnavailableUnsupportedLanguage;
    case CanCreateTranslatorResult::kNoServiceCrashed:
    case CanCreateTranslatorResult::kNoExceedsServiceCountLimitation:
      start_state_ = AISessionStartState::kUnknownOrUnavailable;
      return AISessionCreateResult::kUnavailableServiceCrashedOrNotRunning;
    case CanCreateTranslatorResult::kNoDisallowedByPolicy:
      start_state_ = AISessionStartState::kUnknownOrUnavailable;
      return AISessionCreateResult::kUnavailableEnterprisePolicyDisabled;
    // Download-policy blockers apply to both missing and masked installed
    // pairs. If a blocker clears between `TranslationAvailable()` and
    // `CreateTranslator()`, Blink still cannot tell whether packs were on disk
    // or downloaded, so keep `kUnknownOrUnavailable` to avoid skewing
    // `Available` duration metrics.
    case CanCreateTranslatorResult::kNoDataSaverEnabled:
    case CanCreateTranslatorResult::kNoMeteredConnectionBlocked:
      start_state_ = AISessionStartState::kUnknownOrUnavailable;
      return AISessionCreateResult::kDownloadBlocked;
    case CanCreateTranslatorResult::kNoNotEnoughDiskSpace:
      start_state_ = AISessionStartState::kUnknownOrUnavailable;
      return AISessionCreateResult::kUnavailableInsufficientDiskSpace;
    case CanCreateTranslatorResult::kNoUnsupportedDevice:
      start_state_ = AISessionStartState::kUnknownOrUnavailable;
      return AISessionCreateResult::kUnavailableGpuBlockedOrModelNotEligible;
    case CanCreateTranslatorResult::kNoInvalidStoragePartition:
      start_state_ = AISessionStartState::kUnknownOrUnavailable;
      return AISessionCreateResult::kUnknown;
  }
  NOTREACHED();
}

AISessionCreateResult
AISessionCreateRecorder::ObserveLanguageDetectorAvailability(
    language_detection::mojom::blink::LanguageDetectionModelStatus status) {
  using language_detection::mojom::blink::LanguageDetectionModelStatus;
  switch (status) {
    case LanguageDetectionModelStatus::kReadily:
      start_state_ = AISessionStartState::kAvailable;
      return AISessionCreateResult::kSuccess;
    case LanguageDetectionModelStatus::kAfterDownload:
      start_state_ = AISessionStartState::kDownloadRequired;
      return AISessionCreateResult::kSuccess;
    case LanguageDetectionModelStatus::kNotAvailable:
      start_state_ = AISessionStartState::kUnknownOrUnavailable;
      return AISessionCreateResult::
          kUnavailableModelAdaptationOrDependencyNotAvailable;
  }
  NOTREACHED();
}

void AISessionCreateRecorder::RecordSuccess() {
  Emit(AISessionCreateResult::kSuccess);
}

void AISessionCreateRecorder::RecordFailure(AISessionCreateResult result) {
  Emit(result);
}

// static
void AISessionCreateRecorder::RecordImmediateFailure(
    AIMetrics::AISessionType session_type,
    AISessionCreateResult result) {
  EmitOverallCreateResult(session_type, result);
}

void AISessionCreateRecorder::Emit(AISessionCreateResult result) {
  if (did_record_) {
    return;
  }
  did_record_ = true;

  EmitOverallCreateResult(session_type_, result);

  const std::string_view state_suffix = StartStateToMetricSuffix(start_state_);
  if (!state_suffix.empty()) {
    base::UmaHistogramEnumeration(AIMetrics::GetAISessionCreateResultMetricName(
                                      session_type_, state_suffix),
                                  result);
    if (result == AISessionCreateResult::kSuccess) {
      base::UmaHistogramLongTimes(
          AIMetrics::GetAISessionCreateDurationMetricName(session_type_,
                                                          state_suffix),
          base::TimeTicks::Now() - start_time_);
    }
  }
}

}  // namespace blink
