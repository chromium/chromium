// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef SERVICES_ON_DEVICE_MODEL_FAKE_FAKE_CHROME_ML_API_H_
#define SERVICES_ON_DEVICE_MODEL_FAKE_FAKE_CHROME_ML_API_H_

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "base/auto_reset.h"
#include "base/component_export.h"
#include "services/on_device_model/ml/chrome_ml_api.h"

namespace fake_ml {

// Fake tool call values returned by the fake ChromeML API.
inline constexpr char kFakeToolCallId[] = "fake_call_1";
inline constexpr char kFakeToolName[] = "fake_tool";

// The fake ChromeML API fails to append a declaration of a tool with this
// name, like a real session does for tools it can't be constrained to call.
inline constexpr char kFakeInvalidToolName[] = "fake_invalid_tool";

// Format prefixes used by PieceToString for tool-related input pieces.
inline constexpr char kToolDeclPrefix[] = "[ToolDecl:";
inline constexpr char kToolCallPrefix[] = "[ToolCall:";
inline constexpr char kToolRespPrefix[] = "[ToolResp:";

// Fake ASR stream output values returned by the fake ChromeML API.
inline constexpr char kFakeAsrTranscript[] = "test";
// Final transcript emitted when a fake ASR stream that received audio is
// ended, mimicking the final results for the remaining audio. Unlike the
// regular transcript, its timestamps are zero.
inline constexpr char kFakeAsrEndOfStreamTranscript[] = "end of stream";
// Test audio start and end timestamps in microseconds (1.0s and 2.5s).
inline constexpr int64_t kFakeAsrStartTimeMicros = 1000000;
inline constexpr int64_t kFakeAsrEndTimeMicros = 2500000;

// Snapshot of the scalar fields passed to the most recent `ASRCreateStream`
// call, for test verification.
struct CapturedAsrStreamOptions {
  uint32_t sample_rate_hz = 0;
  int32_t decoder_prefill_backoff = 0;
  bool enable_token_stability = false;
  int32_t interim_token_holdback = 0;
  int32_t interim_release_silence_ms = 0;
  int32_t interim_stability_steps = 0;
  bool enable_draft_verification = false;
  int32_t final_decoder_prefill_backoff = 0;
};

// Snapshot of the thinking fields passed to the most recent `SessionGenerate`
// call, for test verification.
struct CapturedGenerateOptions {
  bool session_enable_thinking = false;
  bool enable_thinking = false;
  uint32_t thinking_token_budget = 0;

  bool operator==(const CapturedGenerateOptions&) const = default;
};

COMPONENT_EXPORT(ON_DEVICE_MODEL_FAKE)
const ChromeMLAPI* GetFakeMlApi();

COMPONENT_EXPORT(ON_DEVICE_MODEL_FAKE)
std::optional<CapturedAsrStreamOptions> GetLastAsrStreamOptionsForTesting();

COMPONENT_EXPORT(ON_DEVICE_MODEL_FAKE)
void ResetLastAsrStreamOptionsForTesting();

COMPONENT_EXPORT(ON_DEVICE_MODEL_FAKE)
std::optional<CapturedGenerateOptions> GetLastGenerateOptionsForTesting();

COMPONENT_EXPORT(ON_DEVICE_MODEL_FAKE)
void ResetLastGenerateOptionsForTesting();

// TODO(crbug.com/540118700): Remove once the legacy engine has been removed and
// all of these unittests use context_usage by default.
//
// Enables calculating and setting tokens_decoded in the fake ChromeML API
// during a test, resetting to its previous value when the returned AutoReset is
// destroyed.
COMPONENT_EXPORT(ON_DEVICE_MODEL_FAKE)
base::AutoReset<bool> EnableCalculateTokensDecodedForTesting();

// Describes a tool call to emit from `SessionGenerate()` in tests.
struct COMPONENT_EXPORT(ON_DEVICE_MODEL_FAKE) FakeToolCall {
  FakeToolCall();
  FakeToolCall(std::string call_id,
               std::string name,
               std::string arguments_json = R"({"arg":"value"})");
  FakeToolCall(const FakeToolCall&);
  FakeToolCall(FakeToolCall&&);
  FakeToolCall& operator=(const FakeToolCall&);
  FakeToolCall& operator=(FakeToolCall&&);
  ~FakeToolCall();

  std::string call_id;
  std::string name;
  std::string arguments_json;
};

// Describes a single `ChromeMLExecutionOutput` callback carrying tool calls and
// optional accompanying `text` / `thought` emitted from `SessionGenerate()`.
struct COMPONENT_EXPORT(ON_DEVICE_MODEL_FAKE) FakeToolCallBatch {
  FakeToolCallBatch();
  explicit FakeToolCallBatch(std::vector<FakeToolCall> tool_calls,
                             std::optional<std::string> text = std::nullopt,
                             std::optional<std::string> thought = std::nullopt);
  FakeToolCallBatch(const FakeToolCallBatch&);
  FakeToolCallBatch(FakeToolCallBatch&&);
  FakeToolCallBatch& operator=(const FakeToolCallBatch&);
  FakeToolCallBatch& operator=(FakeToolCallBatch&&);
  ~FakeToolCallBatch();

  std::vector<FakeToolCall> tool_calls;
  std::optional<std::string> text;
  std::optional<std::string> thought;
};

// Overrides the tool calls emitted by `SessionGenerate()` while alive. Each
// batch is emitted via a separate `ChromeMLExecutionOutput` callback when tool
// declarations have been appended to the session.
class COMPONENT_EXPORT(ON_DEVICE_MODEL_FAKE) ScopedFakeToolCalls {
 public:
  explicit ScopedFakeToolCalls(std::vector<std::vector<FakeToolCall>> batches);
  explicit ScopedFakeToolCalls(std::vector<FakeToolCallBatch> batches);
  ScopedFakeToolCalls(const ScopedFakeToolCalls&) = delete;
  ScopedFakeToolCalls& operator=(const ScopedFakeToolCalls&) = delete;
  ~ScopedFakeToolCalls();
};

}  // namespace fake_ml

#endif  // SERVICES_ON_DEVICE_MODEL_FAKE_FAKE_CHROME_ML_API_H_
