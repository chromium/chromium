// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_MODULES_AI_AI_SESSION_METRICS_H_
#define THIRD_PARTY_BLINK_RENDERER_MODULES_AI_AI_SESSION_METRICS_H_

#include <memory>

#include "base/memory/weak_ptr.h"
#include "base/time/time.h"
#include "components/language_detection/content/common/language_detection.mojom-blink-forward.h"
#include "third_party/blink/public/mojom/ai/ai_manager.mojom-blink-forward.h"
#include "third_party/blink/public/mojom/ai/model_streaming_responder.mojom-blink-forward.h"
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

// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
//
// LINT.IfChange(AISessionFirstChunkResult)
enum class AISessionFirstChunkResult {
  kSuccess = 0,
  // Covers explicit AbortSignal / ReadableStream.cancel(), ExecutionContext
  // destruction, and the ~AIFirstChunkRecorder() destructor fallback when a
  // request or stream is dropped before producing output.
  kAbortedOrContextDestroyed = 1,
  kSessionDestroyedOrServiceCrashed = 2,
  kErrorInputTooLarge = 3,
  kErrorResponseExceedsMaxTokensOrRemainingContext = 4,
  kErrorInvalidRequest = 5,
  kErrorUnsupportedLanguage = 6,
  kErrorFilteredOrLowQuality = 7,
  kErrorDisabledOrPermissionDenied = 8,
  kErrorOther = 9,
  kMaxValue = kErrorOther,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/ai/enums.xml:AISessionFirstChunkResult)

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

// RAII recorder (transferred via `std::unique_ptr`) for the first output-
// producing request on a created session. Records
// `AI.Session.{SessionType}.FirstChunkResult.{Available,DownloadRequired}`
// (and `FirstChunkTime` on `kSuccess`) at most once; if destroyed before a
// chunk or explicit error arrives (e.g. a dropped stream collected by GC),
// emits `kAbortedOrContextDestroyed`.
class MODULES_EXPORT AIFirstChunkRecorder final {
  USING_FAST_MALLOC(AIFirstChunkRecorder);

 public:
  AIFirstChunkRecorder(AIMetrics::AISessionType session_type,
                       AISessionStartState start_state);
  ~AIFirstChunkRecorder();

  AIFirstChunkRecorder(const AIFirstChunkRecorder&) = delete;
  AIFirstChunkRecorder& operator=(const AIFirstChunkRecorder&) = delete;

  void RecordFirstChunkSuccess();
  void RecordFailure(AISessionFirstChunkResult result);
  void RecordStreamingError(mojom::blink::ModelStreamingResponseStatus status);

  base::WeakPtr<AIFirstChunkRecorder> GetWeakPtr() {
    return weak_ptr_factory_.GetWeakPtr();
  }

 private:
  void Emit(AISessionFirstChunkResult result);

  const AIMetrics::AISessionType session_type_;
  const AISessionStartState start_state_;
  const base::TimeTicks start_time_;
  bool did_record_ = false;
  base::WeakPtrFactory<AIFirstChunkRecorder> weak_ptr_factory_{this};
};

// Per-session state storing whether the session originated from an `Available`
// or `DownloadRequired` `create()` call and issuing a single
// `AIFirstChunkRecorder` on the session's first output-producing request.
class MODULES_EXPORT AIFirstChunkTracker final {
  DISALLOW_NEW();

 public:
  AIFirstChunkTracker(AIMetrics::AISessionType session_type,
                      AISessionStartState start_state);

  // Returns a non-null recorder on the first output-producing request for an
  // `Available` or `DownloadRequired` session, and `nullptr` thereafter (or
  // when `start_state` was `kUnknownOrUnavailable`, such as cloned sessions).
  std::unique_ptr<AIFirstChunkRecorder> ClaimFirstRequestRecorder();

 private:
  enum class State {
    kNotTracked,
    kPendingAvailable,
    kPendingDownloadRequired,
    kConsumed,
  };

  const AIMetrics::AISessionType session_type_;
  State state_;
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_MODULES_AI_AI_SESSION_METRICS_H_
