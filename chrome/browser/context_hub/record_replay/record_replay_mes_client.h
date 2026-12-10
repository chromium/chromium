// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_CONTEXT_HUB_RECORD_REPLAY_RECORD_REPLAY_MES_CLIENT_H_
#define CHROME_BROWSER_CONTEXT_HUB_RECORD_REPLAY_RECORD_REPLAY_MES_CLIENT_H_

#include <cstddef>
#include <memory>
#include <optional>
#include <string>

#include "base/functional/callback.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/sequence_checker.h"
#include "base/thread_annotations.h"
#include "chrome/browser/context_hub/record_replay/recording_artifacts.h"

namespace optimization_guide {
class ModelQualityLogEntry;
class RemoteModelExecutor;
struct OptimizationGuideModelExecutionResult;
namespace proto {
class ContextHubRequest;
}  // namespace proto
}  // namespace optimization_guide

namespace context_hub {

// Client for executing Model Execution Service (MES) for Record and Replay.
// Instances are not thread-safe and must be created, called, and destroyed on
// the same sequence.
class RecordReplayMesClient {
 public:
  // Maximum number of action screenshots attached to a single MES request.
  // Actions beyond this limit still have their text metadata included in the
  // request without attaching image bytes.
  static constexpr size_t kMaxAttachedScreenshots = 100;

  // Maximum aggregate byte size of screenshots attached to a single MES
  // request.
  static constexpr size_t kMaxTotalAttachedScreenshotBytes = 10 * 1024 * 1024;

  // Maximum UTF-8 byte length of a sanitized action description included in an
  // MES request. Allows `kMaxRecordedUrlBytes` plus action-type prefixes (e.g.,
  // `"Switched to tab: "`).
  static constexpr size_t kMaxActionDescriptionBytes =
      kMaxRecordedUrlBytes + 40;

  // Maximum UTF-8 byte length of a sanitized voice transcript segment included
  // in an MES request.
  static constexpr size_t kMaxTranscriptTextBytes = 1000;

  // Maximum number of parsed parameters retained from a `RecordReplayResponse`.
  static constexpr size_t kMaxCompiledParameters = 20;

  // Maximum number of follow-up questions retained from a
  // `RecordReplayResponse`.
  static constexpr size_t kMaxFollowupQuestions = 5;

  // Maximum number of selectable options retained per follow-up question.
  static constexpr size_t kMaxFollowupQuestionOptions = 10;

  // Per-field UTF-8 byte limits for sanitized `RecordReplayResponse` metadata.
  static constexpr size_t kMaxParameterNameBytes = 100;
  static constexpr size_t kMaxParameterDescriptionBytes = 300;
  static constexpr size_t kMaxParameterDefaultValueBytes = 200;
  static constexpr size_t kMaxFollowupQuestionBytes = 300;
  static constexpr size_t kMaxFollowupOptionBytes = 150;

  // Builds a text preview of the prompt sent to MES for `artifacts` using the
  // same event ordering, text/URL sanitization, and spotlighting as
  // `GenerateSkillFromRecording()`, without transcoding screenshot bytes.
  // Note: because screenshots are not decoded/transcoded here, this preview
  // caps attachments at `kMaxAttachedScreenshots` and does not reflect the
  // 10 MiB total PNG byte budget or decode/encode failures enforced during
  // actual MES request construction.
  // Returns an empty string if `artifacts` has no recordable actions or
  // non-empty sanitized transcripts.
  static std::string BuildPromptPreview(const RecordingArtifacts& artifacts);

  // `model_executor` must be non-null and must outlive `this`.
  explicit RecordReplayMesClient(
      optimization_guide::RemoteModelExecutor* model_executor);
  RecordReplayMesClient(const RecordReplayMesClient&) = delete;
  RecordReplayMesClient& operator=(const RecordReplayMesClient&) = delete;
  ~RecordReplayMesClient();

  using GenerateSkillCallback =
      base::OnceCallback<void(std::optional<GeneratedSkill> generated_skill)>;

  // Generates skill instructions from the recorded session `artifacts` via MES.
  // Asynchronously resolves `callback` with `std::nullopt` if `artifacts` has
  // no recordable actions or transcripts, if another skill generation request
  // is already in flight, or if model execution fails. Note that `callback` is
  // resolved synchronously with `std::nullopt` if an in-flight request is
  // cancelled via `CancelPendingRequest()` or `~RecordReplayMesClient()`.
  void GenerateSkillFromRecording(const RecordingArtifacts& artifacts,
                                  GenerateSkillCallback callback);

  // Cancels any in-flight MES request and synchronously resolves its pending
  // callback with `std::nullopt`. Also invoked by `~RecordReplayMesClient()`.
  void CancelPendingRequest();

 private:
  void OnContextHubRequestBuilt(
      std::optional<optimization_guide::proto::ContextHubRequest> request);

  void OnModelExecutionComplete(
      bool use_dedicated_mes,
      optimization_guide::OptimizationGuideModelExecutionResult result,
      std::unique_ptr<optimization_guide::ModelQualityLogEntry> log_entry);

  const raw_ref<optimization_guide::RemoteModelExecutor> model_executor_;
  GenerateSkillCallback pending_callback_ GUARDED_BY_CONTEXT(sequence_checker_);

  SEQUENCE_CHECKER(sequence_checker_);

  base::WeakPtrFactory<RecordReplayMesClient> weak_ptr_factory_{this};
};

}  // namespace context_hub

#endif  // CHROME_BROWSER_CONTEXT_HUB_RECORD_REPLAY_RECORD_REPLAY_MES_CLIENT_H_
