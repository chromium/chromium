// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_MODULES_AI_AI_SESSION_METRICS_H_
#define THIRD_PARTY_BLINK_RENDERER_MODULES_AI_AI_SESSION_METRICS_H_

#include "base/time/time.h"
#include "components/language_detection/content/common/language_detection.mojom-blink-forward.h"
#include "third_party/blink/public/mojom/ai/ai_manager.mojom-blink-forward.h"
#include "third_party/blink/public/mojom/on_device_translation/translation_manager.mojom-blink-forward.h"
#include "third_party/blink/renderer/modules/ai/ai_metrics.h"
#include "third_party/blink/renderer/modules/modules_export.h"
#include "third_party/blink/renderer/platform/wtf/allocator/allocator.h"

namespace blink {

// Starting on-disk model readiness state observed when `create()` begins.
enum class AISessionStartState {
  // Model availability has not been determined yet or reported `kUnavailable`.
  kUnknownOrUnavailable = 0,
  // Model and dependencies were already available on disk (`kAvailable`).
  kAvailable = 1,
  // Model or runtime required download (`kDownloadable` / `kDownloading`).
  kDownloadRequired = 2,
};

// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
//
// LINT.IfChange(AISessionCreateResult)
enum class AISessionCreateResult {
  kSuccess = 0,
  kUnavailableFeatureNotEnabled = 1,
  kUnavailableEnterprisePolicyDisabled = 2,
  kUnavailableGpuBlockedOrModelNotEligible = 3,
  kUnavailableInsufficientDiskSpace = 4,
  kUnavailableServiceCrashedOrNotRunning = 5,
  kUnavailableUnsupportedLanguage = 6,
  kUnavailableModelAdaptationOrDependencyNotAvailable = 7,
  kMissingUserActivation = 8,
  kInvalidOptions = 9,
  kAbortedOrContextDestroyed = 10,
  kUnableToCreateSession = 11,
  kUnableToCalculateTokenSize = 12,
  kInitialInputTooLarge = 13,
  kPermissionsPolicyBlocked = 14,
  kDownloadFailed = 15,
  kUnknown = 16,
  kDownloadBlocked = 17,
  kMaxValue = kDownloadBlocked,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/ai/enums.xml:AISessionCreateResult)

// Records `create()` outcome and duration once per `create()` invocation.
// If destroyed before an explicit outcome is recorded (e.g. `AbortSignal` or
// `ContextDestroyed()` mid-download), emits `kAbortedOrContextDestroyed`.
class MODULES_EXPORT AISessionCreateRecorder final {
  DISALLOW_NEW();

 public:
  explicit AISessionCreateRecorder(AIMetrics::AISessionType session_type);
  ~AISessionCreateRecorder();

  AISessionCreateRecorder(const AISessionCreateRecorder&) = delete;
  AISessionCreateRecorder& operator=(const AISessionCreateRecorder&) = delete;

  static AISessionCreateResult ToSessionCreateResult(
      mojom::blink::AIManagerCreateClientError error);
  static AISessionCreateResult ToSessionCreateResult(
      mojom::blink::CreateTranslatorError error);

  // Updates `start_state_` from the initial availability check. When the model
  // is unavailable, returns the mapped `AISessionCreateResult` so the caller
  // can immediately call `RecordFailure()`.
  AISessionCreateResult ObserveModelAvailability(
      mojom::blink::ModelAvailabilityCheckResult result);
  AISessionCreateResult ObserveTranslatorAvailability(
      mojom::blink::CanCreateTranslatorResult result);
  AISessionCreateResult ObserveLanguageDetectorAvailability(
      language_detection::mojom::blink::LanguageDetectionModelStatus status);

  AISessionStartState GetStartState() const { return start_state_; }

  void RecordSuccess();
  void RecordFailure(AISessionCreateResult result);

  // Records synchronous rejections in `create()` before an `AIContextObserver`
  // is constructed (e.g. Permissions-Policy blocked or invalid options).
  static void RecordImmediateFailure(AIMetrics::AISessionType session_type,
                                     AISessionCreateResult result);

 private:
  void Emit(AISessionCreateResult result);

  const AIMetrics::AISessionType session_type_;
  const base::TimeTicks start_time_;
  AISessionStartState start_state_ = AISessionStartState::kUnknownOrUnavailable;
  bool did_record_ = false;
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_MODULES_AI_AI_SESSION_METRICS_H_
