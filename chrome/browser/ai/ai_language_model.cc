// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ai/ai_language_model.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <memory>
#include <optional>
#include <sstream>
#include <string_view>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/check_op.h"
#include "base/containers/fixed_flat_set.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/json/json_writer.h"
#include "base/logging.h"
#include "base/metrics/field_trial_params.h"
#include "base/metrics/histogram_functions.h"
#include "base/notimplemented.h"
#include "base/notreached.h"
#include "base/numerics/safe_conversions.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/stringprintf.h"
#include "base/types/expected.h"
#include "chrome/browser/ai/ai_context_bound_object.h"
#include "chrome/browser/ai/ai_manager.h"
#include "chrome/browser/ai/features.h"
#include "components/on_device_ai/ai_utils.h"
#include "components/optimization_guide/core/model_execution/model_broker_client.h"
#include "components/optimization_guide/core/model_execution/multimodal_message.h"
#include "components/optimization_guide/core/model_execution/on_device_capability.h"
#include "components/optimization_guide/core/model_execution/on_device_telemetry_logger.h"
#include "components/optimization_guide/core/model_execution/optimization_guide_model_execution_error.h"
#include "components/optimization_guide/core/model_execution/repetition_checker.h"
#include "components/optimization_guide/core/model_execution/session_impl.h"
#include "components/optimization_guide/core/model_execution/substitution.h"
#include "components/optimization_guide/core/optimization_guide_features.h"
#include "components/optimization_guide/core/optimization_guide_util.h"
#include "components/optimization_guide/proto/common_types.pb.h"
#include "components/optimization_guide/proto/features/prompt_api.pb.h"
#include "components/optimization_guide/proto/string_value.pb.h"
#include "mojo/public/cpp/bindings/callback_helpers.h"
#include "mojo/public/cpp/bindings/message.h"
#include "services/on_device_model/public/cpp/capabilities.h"
#include "services/on_device_model/public/cpp/features.h"
#include "services/on_device_model/public/cpp/tool_validation.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_map.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_set.h"
#include "third_party/blink/public/common/features_generated.h"
#include "third_party/blink/public/mojom/ai/ai_common.mojom-shared.h"
#include "third_party/blink/public/mojom/ai/ai_language_model.mojom-shared.h"
#include "third_party/blink/public/mojom/ai/ai_manager.mojom-shared.h"
#include "third_party/blink/public/mojom/ai/model_streaming_responder.mojom.h"

namespace {

using ::on_device_model::mojom::InputPiece;
using ::on_device_model::mojom::InputPiecePtr;
using ::on_device_model::mojom::ToolCall;
using ::on_device_model::mojom::ToolCallPtr;
using ::on_device_model::mojom::ToolDeclaration;
using ::on_device_model::mojom::ToolResponse;
using ::on_device_model::mojom::ToolResponsePtr;
using ::optimization_guide::proto::PromptApiMetadata;

ToolCallPtr GetToolCallFromDict(const base::DictValue& dict) {
  const std::string* call_id = dict.FindString("callId");
  const std::string* name = dict.FindString("name");
  const base::DictValue* arguments = dict.FindDict("arguments");
  if (!call_id || !name || !arguments) {
    return nullptr;
  }

  return ToolCall::New(*call_id, *name, arguments->Clone());
}

ToolResponsePtr GetToolResponseFromDict(const base::DictValue& dict) {
  const std::string* call_id = dict.FindString("callId");
  const std::string* name = dict.FindString("name");
  const base::Value* result = dict.Find("result");
  const std::string* error_message = dict.FindString("errorMessage");

  // Validate: callId and name required; exactly one of result or errorMessage.
  if (!call_id || !name || (result && error_message) ||
      (!result && !error_message)) {
    return nullptr;
  }

  return ToolResponse::New(
      *call_id, *name,
      result ? std::make_optional(result->Clone()) : std::nullopt,
      error_message ? std::make_optional(*error_message) : std::nullopt);
}

ml::Token ConvertToToken(blink::mojom::AILanguageModelPromptRole role) {
  switch (role) {
    case blink::mojom::AILanguageModelPromptRole::kSystem:
      return ml::Token::kSystem;
    case blink::mojom::AILanguageModelPromptRole::kUser:
      return ml::Token::kUser;
    case blink::mojom::AILanguageModelPromptRole::kAssistant:
      return ml::Token::kModel;
  }
}

void AppendToolDeclarations(
    const std::vector<blink::mojom::AILanguageModelToolDeclarationPtr>& tools,
    std::vector<InputPiecePtr>& pieces) {
  for (const auto& tool : tools) {
    pieces.push_back(InputPiece::NewToolDeclaration(ToolDeclaration::New(
        tool->name, tool->description, tool->input_schema.Clone())));
  }
}

on_device_model::mojom::InputPtr ConvertToInput(
    const std::vector<blink::mojom::AILanguageModelPromptPtr>& prompts,
    const on_device_model::Capabilities& capabilities,
    const std::vector<blink::mojom::AILanguageModelToolDeclarationPtr>& tools) {
  auto input = on_device_model::mojom::Input::New();
  bool tools_embedded = false;
  for (const auto& prompt : prompts) {
    input->pieces.push_back(InputPiece::NewToken(ConvertToToken(prompt->role)));

    // Embed tool declarations in the first system prompt.
    if (!tools_embedded &&
        prompt->role == blink::mojom::AILanguageModelPromptRole::kSystem &&
        !tools.empty()) {
      tools_embedded = true;
      AppendToolDeclarations(tools, input->pieces);
    }

    bool added_content = false;
    for (const auto& content : prompt->content) {
      switch (content->which()) {
        case blink::mojom::AILanguageModelPromptContent::Tag::kText:
          input->pieces.push_back(InputPiece::NewText(content->get_text()));
          added_content = true;
          break;
        case blink::mojom::AILanguageModelPromptContent::Tag::kThought:
          if (prompt->role !=
                  blink::mojom::AILanguageModelPromptRole::kAssistant ||
              !base::FeatureList::IsEnabled(
                  blink::features::kAIPromptAPIThinkingMode)) {
            return nullptr;
          }
          // Silently strip incoming thought content blocks so multi-turn
          // assistant history can be re-passed without inflating the KV cache.
          break;
        case blink::mojom::AILanguageModelPromptContent::Tag::kBitmap:
          if (!capabilities.Has(
                  on_device_model::CapabilityFlags::kImageInput)) {
            return nullptr;
          }
          input->pieces.push_back(InputPiece::NewBitmap(content->get_bitmap()));
          added_content = true;
          break;
        case blink::mojom::AILanguageModelPromptContent::Tag::kAudio: {
          if (!capabilities.Has(
                  on_device_model::CapabilityFlags::kAudioInput)) {
            return nullptr;
          }
          input->pieces.push_back(
              InputPiece::NewAudio(content->get_audio().Clone()));
          added_content = true;
          break;
        }
        case blink::mojom::AILanguageModelPromptContent::Tag::kToolCall: {
          if (prompt->role !=
                  blink::mojom::AILanguageModelPromptRole::kAssistant ||
              !capabilities.Has(on_device_model::CapabilityFlags::kToolUse)) {
            return nullptr;
          }
          auto call = GetToolCallFromDict(content->get_tool_call());
          if (!call) {
            return nullptr;
          }
          input->pieces.push_back(InputPiece::NewToolCall(std::move(call)));
          added_content = true;
          break;
        }
        case blink::mojom::AILanguageModelPromptContent::Tag::kToolResponse: {
          if (prompt->role != blink::mojom::AILanguageModelPromptRole::kUser ||
              !capabilities.Has(on_device_model::CapabilityFlags::kToolUse)) {
            return nullptr;
          }
          // TODO(crbug.com/422803232): Support image/audio result types.
          auto response = GetToolResponseFromDict(content->get_tool_response());
          if (!response) {
            return nullptr;
          }
          input->pieces.push_back(
              InputPiece::NewToolResponse(std::move(response)));
          added_content = true;
          break;
        }
      }
    }
    // Keep a turn whose content was only thoughts, since the backend drops
    // turns without content.
    if (!added_content && !prompt->content.empty()) {
      input->pieces.push_back(InputPiece::NewText(""));
    }
    if (!prompt->is_prefix) {
      input->pieces.push_back(InputPiece::NewToken(ml::Token::kEnd));
    }
  }
  return input;
}

optimization_guide::proto::PromptApiThinkingEffort ToProtoThinkingEffort(
    blink::mojom::AILanguageModelThinkingEffort effort) {
  switch (effort) {
    case blink::mojom::AILanguageModelThinkingEffort::kNone:
      NOTREACHED();
    case blink::mojom::AILanguageModelThinkingEffort::kLow:
      return optimization_guide::proto::PROMPT_API_THINKING_EFFORT_LOW;
    case blink::mojom::AILanguageModelThinkingEffort::kMedium:
      return optimization_guide::proto::PROMPT_API_THINKING_EFFORT_MEDIUM;
    case blink::mojom::AILanguageModelThinkingEffort::kHigh:
      return optimization_guide::proto::PROMPT_API_THINKING_EFFORT_HIGH;
  }
  NOTREACHED();
}

// Returns the thinking token budget for `effort` from `model_client`'s manifest
// metadata (falling back to feature parameter defaults), clamped to leave
// answer tokens in `available_tokens`. Returns 0 if thinking is off.
//
// The defaults are tuned on Gemma 4 E2B, at 1, 2 and 4 times its 512 token
// sliding attention window.
uint32_t ResolveThinkingBudget(
    blink::mojom::AILanguageModelThinkingEffort effort,
    uint32_t available_tokens,
    const optimization_guide::ModelClient* model_client) {
  static constexpr uint32_t kReservedAnswerTokens = 256;
  // Keep `const` (not `constexpr`): `kAIPromptAPIThinkingMode` is `dllimport`
  // on Windows component builds, so its address is not a constant expression.
  const base::FeatureParam<int> kThinkingEffortLowTokens{
      &blink::features::kAIPromptAPIThinkingMode, "thinking_effort_low_tokens",
      512};
  const base::FeatureParam<int> kThinkingEffortMediumTokens{
      &blink::features::kAIPromptAPIThinkingMode,
      "thinking_effort_medium_tokens", 1024};
  const base::FeatureParam<int> kThinkingEffortHighTokens{
      &blink::features::kAIPromptAPIThinkingMode, "thinking_effort_high_tokens",
      2048};
  int budget = 0;
  switch (effort) {
    case blink::mojom::AILanguageModelThinkingEffort::kNone:
      return 0u;
    case blink::mojom::AILanguageModelThinkingEffort::kLow:
      budget = kThinkingEffortLowTokens.Get();
      break;
    case blink::mojom::AILanguageModelThinkingEffort::kMedium:
      budget = kThinkingEffortMediumTokens.Get();
      break;
    case blink::mojom::AILanguageModelThinkingEffort::kHigh:
      budget = kThinkingEffortHighTokens.Get();
      break;
  }

  if (model_client) {
    std::optional<const optimization_guide::proto::Any> metadata =
        model_client->GetFeatureMetadata();
    if (!metadata.has_value() || metadata->type_url().empty()) {
      VLOG(1) << "Manifest metadata missing when resolving thinking preset.";
    } else {
      PromptApiMetadata parsed_metadata =
          AILanguageModel::ParseMetadata(metadata.value());
      const optimization_guide::proto::PromptApiThinkingEffort proto_effort =
          ToProtoThinkingEffort(effort);
      bool preset_found = false;
      for (const auto& preset : parsed_metadata.thinking_presets()) {
        if (preset.effort() == proto_effort) {
          preset_found = true;
          if (preset.has_token_budget()) {
            budget = preset.token_budget();
          } else {
            VLOG(1) << "Thinking preset missing token_budget in manifest "
                       "metadata.";
          }
          break;
        }
      }
      if (!preset_found) {
        VLOG(1) << "Manifest metadata missing thinking preset for effort: "
                << effort;
      }
    }
  }

  // Keep room for the answer: `kReservedAnswerTokens`, or half of
  // `available_tokens` if that is smaller.
  uint32_t reserved_answer_tokens =
      std::min(kReservedAnswerTokens, available_tokens / 2);
  return std::min(base::saturated_cast<uint32_t>(budget),
                  available_tokens - reserved_answer_tokens);
}

on_device_model::mojom::InputPtr ConvertToInputForExecute(
    const std::vector<blink::mojom::AILanguageModelPromptPtr>& prompts,
    const on_device_model::Capabilities& capabilities) {
  auto input = ConvertToInput(prompts, capabilities, /*tools=*/{});
  if (!input) {
    return nullptr;
  }
  if (prompts.empty() || !prompts.back()->is_prefix) {
    input->pieces.push_back(InputPiece::NewToken(ml::Token::kModel));
  }
  return input;
}

on_device_model::mojom::AppendOptionsPtr MakeAppendOptions(
    on_device_model::mojom::InputPtr input,
    on_device_model::mojom::InputSource input_source) {
  auto append_options = on_device_model::mojom::AppendOptions::New();
  append_options->input = std::move(input);
  append_options->input_source = input_source;
  return append_options;
}

optimization_guide::OnDeviceRequestTelemetryLogger::Result
ConvertToOnDeviceExecutionResult(
    blink::mojom::ModelStreamingResponseStatus status) {
  switch (status) {
    case blink::mojom::ModelStreamingResponseStatus::kErrorInvalidRequest:
    case blink::mojom::ModelStreamingResponseStatus::kErrorInputTooLarge:
    case blink::mojom::ModelStreamingResponseStatus::
        kErrorResponseExceedsRemainingContext:
    case blink::mojom::ModelStreamingResponseStatus::
        kErrorAwaitingToolResponses:
    case blink::mojom::ModelStreamingResponseStatus::kErrorInvalidToolResponse:
      return optimization_guide::OnDeviceRequestTelemetryLogger::Result::
          kFailedConstructingMessage;
    case blink::mojom::ModelStreamingResponseStatus::kErrorCancelled:
      return optimization_guide::OnDeviceRequestTelemetryLogger::Result::
          kCancelled;
    case blink::mojom::ModelStreamingResponseStatus::
        kErrorResponseExceedsMaxTokens:
      // The model successfully executed and generated tokens up to the
      // output limit.
      return optimization_guide::OnDeviceRequestTelemetryLogger::Result::
          kUsedOnDevice;
    case blink::mojom::ModelStreamingResponseStatus::kErrorResponseLowQuality:
      return optimization_guide::OnDeviceRequestTelemetryLogger::Result::
          kResponseHadRepeats;
    case blink::mojom::ModelStreamingResponseStatus::
        kErrorResponseParsingFailed:
      return optimization_guide::OnDeviceRequestTelemetryLogger::Result::
          kFailedConstructingResponseMessage;
    case blink::mojom::ModelStreamingResponseStatus::kErrorSessionDestroyed:
    case blink::mojom::ModelStreamingResponseStatus::kErrorFailedToCountTokens:
    case blink::mojom::ModelStreamingResponseStatus::kErrorUnknown:
      return optimization_guide::OnDeviceRequestTelemetryLogger::Result::
          kDisconnectAndCancel;
    default:
      NOTREACHED();
  }
}

// Bounds the trailing UTF-8 byte window checked by `HasRepeatingSuffix()` so
// per-chunk repetition checks stay fast on long responses.
constexpr size_t kRepetitionGuardMaxWindowBytes = 2048;

struct RepetitionGuardConfig {
  int min_repeat_bytes = 0;
  int min_consecutive_repeats = 0;
  bool halt = false;
};

std::optional<RepetitionGuardConfig> GetRepetitionGuardConfig() {
  if (!base::FeatureList::IsEnabled(
          features::kAILanguageModelRepetitionGuard)) {
    return std::nullopt;
  }
  const int min_repeat_bytes =
      features::kAILanguageModelRepetitionGuardMinRepeatBytes.Get();
  const int min_consecutive_repeats =
      features::kAILanguageModelRepetitionGuardMinConsecutiveRepeats.Get();
  if (min_repeat_bytes <= 0 || min_consecutive_repeats <= 1 ||
      static_cast<size_t>(min_repeat_bytes) >
          kRepetitionGuardMaxWindowBytes /
              static_cast<size_t>(min_consecutive_repeats)) {
    return std::nullopt;
  }
  return RepetitionGuardConfig{
      .min_repeat_bytes = min_repeat_bytes,
      .min_consecutive_repeats = min_consecutive_repeats,
      .halt = features::kAILanguageModelRepetitionGuardHalt.Get(),
  };
}

bool HasRepeatingResponseSuffix(const RepetitionGuardConfig& config,
                                std::string_view text) {
  if (text.size() > kRepetitionGuardMaxWindowBytes) {
    text.remove_prefix(text.size() - kRepetitionGuardMaxWindowBytes);
  }
  return optimization_guide::HasRepeatingSuffix(
      config.min_repeat_bytes, config.min_consecutive_repeats, text);
}

void LogRepetitionGuardOutcome(
    AILanguageModel::RepetitionGuardOutcome outcome) {
  base::UmaHistogramEnumeration(
      "AI.Session.LanguageModel.RepetitionGuardOutcome", outcome);
}

// Reconstructs currently unanswered tool calls (`call_id` -> tool name) from
// committed history. Returned views borrow from `initial_input` and
// `context_items`.
absl::flat_hash_map<std::string_view, std::string_view> CollectPendingToolCalls(
    const on_device_model::mojom::Input* initial_input,
    const std::deque<AILanguageModel::Context::ContextItem>& context_items) {
  absl::flat_hash_map<std::string_view, std::string_view> pending;
  auto apply_committed = [&](const on_device_model::mojom::Input& input) {
    for (const auto& piece : input.pieces) {
      if (piece->is_tool_call()) {
        const auto& call = piece->get_tool_call();
        if (!call->call_id.empty() && !call->name.empty()) {
          pending.insert_or_assign(call->call_id, call->name);
        }
      } else if (piece->is_tool_response()) {
        // Older matching tool calls may have been evicted; ignore misses in
        // already-committed history.
        pending.erase(piece->get_tool_response()->call_id);
      }
    }
  };

  // Any committed generation turn required all prior tool calls to be answered,
  // so only scan from the latest generated turn forward (falling back to
  // `initial_input` if no generated turn remains in `context_items`).
  auto start = context_items.end();
  for (auto it = context_items.end(); it != context_items.begin();) {
    --it;
    if (it->is_generated) {
      start = it;
      break;
    }
  }
  if (start == context_items.end()) {
    if (initial_input) {
      apply_committed(*initial_input);
    }
    start = context_items.begin();
  }
  for (auto it = start; it != context_items.end(); ++it) {
    apply_committed(*it->input);
  }
  return pending;
}

// Validates tool-call and tool-response pieces in `input` against `pending`.
// When `require_all_answered` is true, every pending call (including any tool
// calls introduced in `input`) must be answered before returning.
std::optional<blink::mojom::ModelStreamingResponseStatus> ValidateToolResponses(
    const on_device_model::mojom::Input& input,
    absl::flat_hash_map<std::string_view, std::string_view> pending,
    bool require_all_answered) {
  for (const auto& piece : input.pieces) {
    if (piece->is_tool_call()) {
      const auto& call = piece->get_tool_call();
      if (call->call_id.empty() || call->name.empty() ||
          !pending.emplace(call->call_id, call->name).second) {
        return blink::mojom::ModelStreamingResponseStatus::
            kErrorInvalidToolResponse;
      }
    } else if (piece->is_tool_response()) {
      const auto& resp = piece->get_tool_response();
      auto it = pending.find(resp->call_id);
      if (it == pending.end() || it->second != resp->name) {
        return blink::mojom::ModelStreamingResponseStatus::
            kErrorInvalidToolResponse;
      }
      pending.erase(it);
    }
  }

  if (require_all_answered && !pending.empty()) {
    return blink::mojom::ModelStreamingResponseStatus::
        kErrorAwaitingToolResponses;
  }
  return std::nullopt;
}
}  // namespace

// Contains state for a currently active prompt call. Makes sure everything is
// properly cancelled if needed.
class AILanguageModel::PromptState
    : public on_device_model::mojom::StreamingResponder,
      public on_device_model::mojom::ContextClient {
 public:
  enum class Mode {
    // Only input will be added, no output will be generated. The completion
    // callback will be called when ContextClient has signaled completion.
    kAppendOnly,
    // Input will be appended and then output will be generated. The completion
    // callback will be called when StreamingResponder has signaled completion.
    kAppendAndGenerate,
  };
  PromptState(
      mojo::PendingRemote<blink::mojom::ModelStreamingResponder> responder,
      on_device_model::mojom::InputPtr input,
      on_device_model::mojom::ResponseConstraintPtr constraint,
      blink::mojom::AILanguageModelThinkingEffort thinking_effort,
      bool include_thoughts,
      const base::flat_set<std::string>& declared_tool_names,
      base::WeakPtr<OptimizationGuideLogger> logger,
      Mode mode,
      std::unique_ptr<optimization_guide::OnDeviceRequestTelemetryLogger>
          telemetry_logger)
      : responder_(std::move(responder)),
        input_(std::move(input)),
        constraint_(std::move(constraint)),
        thinking_effort_(thinking_effort),
        include_thoughts_(include_thoughts),
        declared_tool_names_(declared_tool_names),
        logger_(std::move(logger)),
        mode_(mode),
        telemetry_logger_(std::move(telemetry_logger)) {
    CHECK(telemetry_logger_);
    if (mode_ == Mode::kAppendAndGenerate) {
      // TODO(crbug.com/593082605): Follow up with detection-only metrics for
      // constrained responses (bucketed separately), since constrained decoding
      // can loop too.
      if (!constraint_) {
        repetition_guard_config_ = GetRepetitionGuardConfig();
      }
      // `kUsedOnDevice` represents a completed generation and will be
      // overwritten in `OnError()` if execution fails or is cancelled.
      telemetry_logger_->set_result(
          optimization_guide::OnDeviceRequestTelemetryLogger::Result::
              kUsedOnDevice);
    }
    responder_.set_disconnect_handler(base::BindOnce(
        &PromptState::OnError, base::Unretained(this),
        blink::mojom::ModelStreamingResponseStatus::kErrorCancelled, nullptr));
  }

  ~PromptState() override {
    if (!completed_ && telemetry_logger_) {
      telemetry_logger_->RecordDestroyedWhileWaiting();
      telemetry_logger_.reset();
    }
    OnError(blink::mojom::ModelStreamingResponseStatus::kErrorCancelled);
  }

  // Appends input and optionally generates a response on `session`. `callback`
  // will be called on completion or error, with the full response and number of
  // input+output tokens. `callback` may delete this object.
  void AppendAndMaybeGenerate(
      mojo::PendingRemote<on_device_model::mojom::Session> session,
      uint32_t available_context_tokens,
      const optimization_guide::ModelClient* model_client,
      base::OnceClosure callback) {
    telemetry_logger_->StartTelemetryTimer();
    callback_ = std::move(callback);
    // Subtract 1 to make sure the model's max tokens is never actually reached.
    max_output_tokens_ =
        available_context_tokens - 1 +
        features::kAILanguageModelOverrideConfigurationOutputBuffer.Get();
    // Clamp max_output_tokens_ to the remaining available context and any
    // config-specific maximum per-response limit.
    if (model_client) {
      uint32_t configured_max_output_tokens =
          model_client->token_limits().max_output_tokens;
      CHECK_GT(configured_max_output_tokens, 0u, base::NotFatalUntil::M161);
      max_output_tokens_ =
          std::min(max_output_tokens_, configured_max_output_tokens);
    }
    // Observe disconnects via `context_receiver_` and `response_receiver_`
    // rather than `session_`, to avoid racing with `StreamingResponder`'s
    // `GenerateError` reason and misinterpreting `ModelDisconnectReason` (used
    // on `Session`) as a `GenerateError`.
    session_.Bind(std::move(session));

    if (!constraint_.is_null()) {
      auto hint_options = on_device_model::mojom::HintOptions::New();
      hint_options->constrained_decoding_hint = true;
      session_->Hint(std::move(hint_options));
    }

    // Append() will call the on_device_model::mojom::ContextClient::OnComplete
    // override when finished.
    session_->Append(
        MakeAppendOptions(input_.Clone(),
                          on_device_model::mojom::InputSource::kUserInput),
        context_receiver_.BindNewPipeAndPassRemote());
    context_receiver_.set_disconnect_with_reason_handler(
        base::BindOnce(&PromptState::OnDisconnect, base::Unretained(this)));

    if (mode_ == Mode::kAppendAndGenerate) {
      base::UmaHistogramEnumeration("AI.Session.LanguageModel.ThinkingEffort",
                                    thinking_effort_);
      // `Context::ReserveSpace()` only evicts enough oldest turns to fit the
      // incoming prompt, not the thinking budget. Once a long session hovers
      // near its context limit, `available_context_tokens` can stay small and
      // clamp thinking down (potentially to 0) on subsequent turns.
      // TODO(crbug.com/546151578): Consider clamping against
      // `max_output_tokens_` alone (which includes the output buffer) if
      // steady-state clamping near overflow proves too aggressive.
      const uint32_t thinking_token_budget = ResolveThinkingBudget(
          thinking_effort_,
          std::min(available_context_tokens, max_output_tokens_), model_client);
      auto generate_options = on_device_model::mojom::GenerateOptions::New();
      generate_options->constraint = std::move(constraint_);
      generate_options->max_output_tokens = max_output_tokens_;
      generate_options->add_output_tokens_to_context = true;
      generate_options->enable_thinking = thinking_token_budget > 0;
      generate_options->thinking_token_budget = thinking_token_budget;
      session_->Generate(std::move(generate_options),
                         response_receiver_.BindNewPipeAndPassRemote());
      response_receiver_.set_disconnect_with_reason_handler(
          base::BindOnce(&PromptState::OnDisconnect, base::Unretained(this)));
    } else {
      base::UmaHistogramEnumeration(
          "OptimizationGuide.ModelExecution.OnDeviceAddContextResult.PromptApi",
          optimization_guide::SessionImpl::AddContextResult::kUsingOnDevice);
    }
  }

  void OnError(blink::mojom::ModelStreamingResponseStatus error,
               blink::mojom::QuotaErrorInfoPtr quota_error_info = nullptr) {
    if (telemetry_logger_) {
      if (mode_ == Mode::kAppendAndGenerate) {
        telemetry_logger_->set_result(ConvertToOnDeviceExecutionResult(error));
      }
      telemetry_logger_.reset();
    }
    if (mode_ == Mode::kAppendOnly &&
        error ==
            blink::mojom::ModelStreamingResponseStatus::kErrorInputTooLarge) {
      base::UmaHistogramEnumeration(
          "OptimizationGuide.ModelExecution.OnDeviceAddContextResult.PromptApi",
          optimization_guide::SessionImpl::AddContextResult::
              kFailedConstructingInput);
    }
    completed_ = true;
    if (responder_) {
      on_device_ai::SendStreamingStatus(responder_, error,
                                        std::move(quota_error_info));
    }
    session_.reset();
    responder_.reset();
    context_receiver_.reset();
    response_receiver_.reset();
    RunCallback();
  }

  void OnContextOverflow() {
    if (responder_) {
      responder_->OnContextOverflow();
    }
  }

  void SetPriority(on_device_model::mojom::Priority priority) {
    if (session_) {
      session_->SetPriority(priority);
    }
  }

  bool IsValid() const { return !!responder_; }

  mojo::Remote<on_device_model::mojom::Session> TakeSession() {
    return std::move(session_);
  }

  mojo::Remote<blink::mojom::ModelStreamingResponder> TakeResponder() {
    // Clear disconnect handler to avoid referencing `this`.
    responder_.set_disconnect_handler(base::DoNothing());
    return std::move(responder_);
  }

  on_device_model::mojom::InputPtr TakeInput() { return std::move(input_); }
  std::vector<on_device_model::mojom::ToolCallPtr> TakeToolCalls() {
    return std::move(tool_calls_);
  }
  const std::string& response() const { return full_response_; }
  // The total token count for this request including input and output tokens.
  uint32_t token_count() const { return token_count_; }
  uint32_t response_token_count() const { return response_token_count_; }
  Mode mode() const { return mode_; }

 private:
  bool ReportExecutionDuration(std::optional<base::TimeDelta> duration) {
    if (!duration) {
      return true;
    }
    if (duration->is_negative() || duration->is_inf()) {
      mojo::ReportBadMessage("Invalid execution duration.");
      OnError(blink::mojom::ModelStreamingResponseStatus::kErrorUnknown);
      return false;
    }
    if (duration->is_positive()) {
      responder_->OnExecutionDuration(*duration);
    }
    return true;
  }

  void OnDisconnect(uint32_t custom_reason, const std::string& description) {
    VLOG(1) << "LanguageModel ModelStreamingResponder disconnect; reason: "
            << custom_reason << ", description: " << description;
    auto error = blink::mojom::ModelStreamingResponseStatus::kErrorUnknown;
    switch (static_cast<on_device_model::mojom::GenerateError>(custom_reason)) {
      case on_device_model::mojom::GenerateError::kUnknown:
        break;
      case on_device_model::mojom::GenerateError::kInvalidConstraint:
        error =
            blink::mojom::ModelStreamingResponseStatus::kErrorInvalidRequest;
        break;
      case on_device_model::mojom::GenerateError::kContextWindowExceeded:
        error = blink::mojom::ModelStreamingResponseStatus::
            kErrorResponseExceedsRemainingContext;
        break;
    }
    OnError(error);
  }

  // on_device_model::mojom::ContextClient:
  void OnComplete(uint32_t tokens_processed,
                  std::optional<base::TimeDelta> execution_duration) override {
    if (!ReportExecutionDuration(execution_duration)) {
      return;
    }
    CHECK(telemetry_logger_);
    telemetry_logger_->RecordContextTime();
    base::UmaHistogramMediumTimes(
        "AI.Session.LanguageModel.ContextTime",
        telemetry_logger_->GetTimeToContextProcessing());
    if (logger_ && logger_->ShouldEnableDebugLogs()) {
      OPTIMIZATION_GUIDE_LOGGER(
          optimization_guide_common::mojom::LogSource::MODEL_EXECUTION,
          logger_.get())
          << "Executing model with input context of "
          << base::NumberToString(tokens_processed) << " tokens:\n"
          << optimization_guide::OnDeviceInputToString(*input_);
    }
    context_receiver_.reset();
    token_count_ = tokens_processed;
    if (mode_ == Mode::kAppendOnly) {
      completed_ = true;
      telemetry_logger_.reset();
      RunCallback();
    }
  }

  // on_device_model::mojom::StreamingResponder:
  void OnResponse(on_device_model::mojom::ResponseChunkPtr chunk) override {
    if (!ReportExecutionDuration(chunk->execution_duration)) {
      return;
    }
    if (chunk->thought.has_value()) {
      thought_chunks_++;
      // Thoughts are dropped here unless the session expects them.
      if (include_thoughts_ && !chunk->thought->empty()) {
        responder_->OnStreamingThought(*chunk->thought);
      }
      if (chunk->text.empty()) {
        return;
      }
    }
    // Exclude thought-only chunks from TTFT so it matches `on_device_model`'s
    // `first_token_time_` and stays consistent with
    // `summary->output_token_count` (which excludes thoughts) in
    // `RecordCompletion()`.
    if (output_tokens_ == 0) {
      CHECK(telemetry_logger_);
      telemetry_logger_->RecordFirstResponse();
    }
    output_tokens_++;
    full_response_ += chunk->text;
    if (repetition_guard_config_ && !has_repeats_detected_ &&
        !chunk->text.empty() &&
        HasRepeatingResponseSuffix(*repetition_guard_config_, full_response_)) {
      has_repeats_detected_ = true;
      if (logger_ && logger_->ShouldEnableDebugLogs()) {
        OPTIMIZATION_GUIDE_LOGGER(
            optimization_guide_common::mojom::LogSource::MODEL_EXECUTION,
            logger_.get())
            << (repetition_guard_config_->halt
                    ? "Halting PromptApi response due to repeating suffix:\n"
                    : "Detected repeating suffix in PromptApi response:\n")
            << full_response_;
      }
      if (repetition_guard_config_->halt) {
        LogRepetitionGuardOutcome(
            AILanguageModel::RepetitionGuardOutcome::kHalted);
        OnError(blink::mojom::ModelStreamingResponseStatus::
                    kErrorResponseLowQuality);
        return;
      }
    }
    responder_->OnStreaming(chunk->text);
  }

  void OnComplete(on_device_model::mojom::ResponseSummaryPtr summary) override {
    if (!ReportExecutionDuration(summary->execution_duration)) {
      return;
    }
    completed_ = true;
    response_token_count_ = summary->output_token_count;
    token_count_ += summary->output_token_count;

    CHECK(telemetry_logger_);
    telemetry_logger_->RecordCompletion(summary->output_token_count);

    // The `OnComplete()` method on `responder_` will be called in
    // `AILanguageModel::OnPromptOutputComplete()` after adding the response to
    // the session and handling overflow.
    response_receiver_.reset();
    // If output hit the token limit, it was truncated, so send an error.
    // The backend counts thought tokens and unstreamed channel delimiters
    // toward `max_output_tokens_`, while `summary->output_token_count` excludes
    // thought tokens. Estimate generated thought tokens from the received
    // thought chunk count (`thought_chunks_`) plus `kTruncationTokenSlack` for
    // delimiters. This heuristic may be inaccurate (for example, MTP
    // speculative decoding can emit multiple tokens in a single chunk and
    // undercount).
    // TODO(crbug.com/546151578): Report an accurate thought token count in
    // `ResponseSummary` instead of estimating from thought chunks.
    static constexpr uint32_t kTruncationTokenSlack = 16;
    uint64_t total_generated_tokens =
        uint64_t{summary->output_token_count} + thought_chunks_ +
        (thought_chunks_ > 0 ? kTruncationTokenSlack : 0u);
    const bool truncated = total_generated_tokens >= max_output_tokens_;
    if (repetition_guard_config_) {
      LogRepetitionGuardOutcome(
          !has_repeats_detected_
              ? AILanguageModel::RepetitionGuardOutcome::kNoRepeats
              : (truncated ? AILanguageModel::RepetitionGuardOutcome::
                                 kRepeatsTruncated
                           : AILanguageModel::RepetitionGuardOutcome::
                                 kRepeatsCompleted));
    }
    if (truncated) {
      OnError(blink::mojom::ModelStreamingResponseStatus::
                  kErrorResponseExceedsMaxTokens);
      return;
    }

    if (logger_ && logger_->ShouldEnableDebugLogs()) {
      OPTIMIZATION_GUIDE_LOGGER(
          optimization_guide_common::mojom::LogSource::MODEL_EXECUTION,
          logger_.get())
          << "Model generates text response with PromptApi:\n"
          << full_response_;
    }
    telemetry_logger_.reset();
    RunCallback();
  }

  void OnToolCalls(
      std::vector<on_device_model::mojom::ToolCallPtr> tool_calls) override {
    // Forward tool calls from the model.
    if (!responder_) {
      return;
    }

    auto reject_bad_message = [&](std::string_view reason) {
      response_receiver_.ReportBadMessage(reason);
      OnError(blink::mojom::ModelStreamingResponseStatus::
                  kErrorResponseParsingFailed);
    };

    // Validate the entire batch before logging, recording state, or forwarding
    // to Blink so invalid batches are rejected atomically.
    if (tool_calls.empty()) {
      reject_bad_message("Received empty tool calls batch.");
      return;
    }
    absl::flat_hash_set<std::string_view> batch_call_ids;
    batch_call_ids.reserve(tool_calls.size());
    for (const auto& tc : tool_calls) {
      if (tc->name.empty() || !declared_tool_names_->contains(tc->name)) {
        reject_bad_message("Received undeclared tool call name.");
        return;
      }
      if (tc->call_id.empty()) {
        reject_bad_message("Received empty tool call id.");
        return;
      }
      if (turn_call_ids_.contains(tc->call_id) ||
          !batch_call_ids.insert(tc->call_id).second) {
        reject_bad_message("Received duplicate tool call id.");
        return;
      }
    }
    for (const auto& tc : tool_calls) {
      turn_call_ids_.emplace(tc->call_id);
    }

    if (logger_ && logger_->ShouldEnableDebugLogs()) {
      for (const auto& tc : tool_calls) {
        std::string arguments_json;
        base::JSONWriter::Write(tc->arguments, &arguments_json);
        OPTIMIZATION_GUIDE_LOGGER(
            optimization_guide_common::mojom::LogSource::MODEL_EXECUTION,
            logger_.get())
            << "Model generates tool call with PromptApi:\n"
            << "  call_id: " << tc->call_id << "\n"
            << "  name: " << tc->name << "\n"
            << "  arguments: " << arguments_json;
      }
    }

    // Convert on_device_model::mojom::ToolCall to blink::mojom::ToolCall.
    std::vector<blink::mojom::ToolCallPtr> blink_tool_calls;
    blink_tool_calls.reserve(tool_calls.size());
    for (auto& tc : tool_calls) {
      tool_calls_.push_back(tc->Clone());
      auto blink_tc = blink::mojom::ToolCall::New();
      blink_tc->call_id = std::move(tc->call_id);
      blink_tc->name = std::move(tc->name);
      blink_tc->arguments = std::move(tc->arguments);
      blink_tool_calls.push_back(std::move(blink_tc));
    }
    responder_->OnToolCalls(std::move(blink_tool_calls));
  }

  void RunCallback() {
    if (!callback_) {
      return;
    }
    // `this` may be deleted by the callback, so delay running it to ensure
    // any synchronous uses of `this` complete.
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, std::move(callback_));
  }

  mojo::Remote<blink::mojom::ModelStreamingResponder> responder_;

  mojo::Remote<on_device_model::mojom::Session> session_;
  mojo::Receiver<on_device_model::mojom::ContextClient> context_receiver_{this};
  mojo::Receiver<on_device_model::mojom::StreamingResponder> response_receiver_{
      this};
  on_device_model::mojom::InputPtr input_;
  on_device_model::mojom::ResponseConstraintPtr constraint_;
  blink::mojom::AILanguageModelThinkingEffort thinking_effort_;
  // Whether thought chunks are streamed to `responder_`.
  bool include_thoughts_;

  // Called when the full operation has completed or an error has occurred.
  base::OnceClosure callback_;

  // Total number of tokens in input and output.
  uint32_t token_count_ = 0;
  // Number of output response tokens in the latest turn.
  uint32_t response_token_count_ = 0;
  // The full response so far.
  std::string full_response_;
  // Number of tokens in the response.
  uint32_t output_tokens_ = 0;
  // Number of thought chunks received, used as a heuristic estimate of thought
  // tokens for truncation detection. May undercount when a single chunk carries
  // multiple tokens (for example, under MTP speculative decoding).
  uint32_t thought_chunks_ = 0;
  // Generated tool calls retained for context replay.
  std::vector<on_device_model::mojom::ToolCallPtr> tool_calls_;
  // Tool call IDs accepted so far in this turn.
  absl::flat_hash_set<std::string> turn_call_ids_;
  // Owned by `AILanguageModel`, which outlives `PromptState`.
  const base::raw_ref<const base::flat_set<std::string>> declared_tool_names_;

  base::WeakPtr<OptimizationGuideLogger> logger_;
  std::optional<RepetitionGuardConfig> repetition_guard_config_;
  bool has_repeats_detected_ = false;
  // The maximum number of tokens allowed for output.
  uint32_t max_output_tokens_ = 0;
  Mode mode_;

  std::unique_ptr<optimization_guide::OnDeviceRequestTelemetryLogger>
      telemetry_logger_;
  bool completed_ = false;

  base::WeakPtrFactory<PromptState> weak_factory_{this};
};

AILanguageModel::Context::ContextItem::ContextItem() = default;
AILanguageModel::Context::ContextItem::ContextItem(const ContextItem& other) {
  tokens = other.tokens;
  input = other.input.Clone();
  is_generated = other.is_generated;
}
AILanguageModel::Context::ContextItem::ContextItem(ContextItem&&) = default;
AILanguageModel::Context::ContextItem::~ContextItem() = default;

using ModelExecutionError = optimization_guide::
    OptimizationGuideModelExecutionError::ModelExecutionError;

AILanguageModel::Context::Context(uint32_t total_model_tokens)
    : total_model_tokens_(total_model_tokens) {}

AILanguageModel::Context::Context(const Context& context) = default;

AILanguageModel::Context::~Context() = default;

AILanguageModel::Context::SpaceReservationResult
AILanguageModel::Context::ReserveSpace(uint32_t num_tokens) {
  const uint32_t capacity = GetEvictableTokensCapacity();
  // If there is not enough space to hold the newly requested `num_tokens`,
  // return `kInsufficientSpace`.
  if (num_tokens > capacity) {
    return AILanguageModel::Context::SpaceReservationResult::kInsufficientSpace;
  }

  if (evictable_tokens_ + num_tokens <= capacity) {
    return AILanguageModel::Context::SpaceReservationResult::kSufficientSpace;
  }

  CHECK(!context_items_.empty());
  do {
    evictable_tokens_ -= context_items_.begin()->tokens;
    context_items_.pop_front();
  } while (evictable_tokens_ + num_tokens > capacity);

  return AILanguageModel::Context::SpaceReservationResult::kSpaceMadeAvailable;
}

AILanguageModel::Context::SpaceReservationResult
AILanguageModel::Context::AddContextItem(ContextItem context_item) {
  auto result = ReserveSpace(context_item.tokens);
  if (result != SpaceReservationResult::kInsufficientSpace) {
    context_items_.emplace_back(context_item);
    evictable_tokens_ += context_item.tokens;
  }

  return result;
}

on_device_model::mojom::InputPtr
AILanguageModel::Context::GetNonInitialPrompts() {
  auto input = on_device_model::mojom::Input::New();
  for (const auto& item : context_items_) {
    for (const auto& piece : item.input->pieces) {
      input->pieces.push_back(piece->Clone());
    }
  }
  return input;
}

// Gets the max tokens that should be used for session input/context, reserving
// some capacity for output/response.
uint32_t GetMaxTokens(optimization_guide::ModelClient* model_client) {
  if (!model_client) {
    return 0;
  }
  // Max should allow for the output buffer.
  uint32_t result = std::min(
      model_client->token_limits().max_context_tokens,
      model_client->token_limits().max_tokens -
          std::min(
              model_client->token_limits().max_tokens,
              static_cast<uint32_t>(
                  features::kAILanguageModelOverrideConfigurationOutputBuffer
                      .Get())));
  if (result == 0) {
    LOG(ERROR) << "Prompt API max tokens is 0.";
  }
  return result;
}

uint32_t AILanguageModel::GetTotalModelTokens() const {
  return ::GetMaxTokens(model_client_.get());
}

// static
std::optional<base::flat_set<std::string>>
AILanguageModel::GetEnabledLanguageBaseCodes() {
  // Comma-separated language codes to enable; or "*" enables all supported.
  const base::FeatureParam<std::string> kAIPromptAPILanguagesEnabled{
      &blink::features::kAIPromptAPI, "langs",
      /*default_value=*/"en,es,ja,de,fr"};
  return on_device_ai::GetEnabledLanguagesForFeature(
      GetDefaultSupportedLanguageBaseCodes(), kAIPromptAPILanguagesEnabled);
}

// static
base::flat_set<std::string>
AILanguageModel::GetDefaultSupportedLanguageBaseCodes() {
  // TODO(crbug.com/394841624): Get supported languages from the model config.
  auto kSupportedBaseLanguages =
      base::MakeFixedFlatSet<std::string_view>({"en", "ja", "es", "de", "fr"});
  return base::flat_set<std::string>(kSupportedBaseLanguages.begin(),
                                     kSupportedBaseLanguages.end());
}

// static
std::optional<std::string_view> AILanguageModel::GetInvalidToolRoleError(
    const std::vector<blink::mojom::AILanguageModelPromptPtr>& prompts) {
  for (const auto& prompt : prompts) {
    for (const auto& content : prompt->content) {
      switch (content->which()) {
        case blink::mojom::AILanguageModelPromptContent::Tag::kToolCall:
          if (prompt->role !=
              blink::mojom::AILanguageModelPromptRole::kAssistant) {
            return "Tool calls must use the assistant role.";
          }
          break;
        case blink::mojom::AILanguageModelPromptContent::Tag::kToolResponse:
          if (prompt->role != blink::mojom::AILanguageModelPromptRole::kUser) {
            return "Tool responses must use the user role.";
          }
          break;
        case blink::mojom::AILanguageModelPromptContent::Tag::kText:
        case blink::mojom::AILanguageModelPromptContent::Tag::kThought:
        case blink::mojom::AILanguageModelPromptContent::Tag::kBitmap:
        case blink::mojom::AILanguageModelPromptContent::Tag::kAudio:
          break;
      }
    }
  }
  return std::nullopt;
}

// static
std::optional<std::string> AILanguageModel::GetInvalidToolsError(
    base::span<const blink::mojom::AILanguageModelToolDeclarationPtr> tools) {
  if (tools.empty()) {
    return std::nullopt;
  }
  if (tools.size() > on_device_model::kMaxToolCount) {
    return base::StrCat({"Tool count exceeds maximum of ",
                         base::NumberToString(on_device_model::kMaxToolCount),
                         "."});
  }
  on_device_model::ToolDeclarationValidator validator;
  for (const auto& tool : tools) {
    if (!tool) {
      return "Tool declaration must not be null.";
    }
    if (tool->description.empty()) {
      return "Tool description cannot be empty.";
    }
    const std::string* type = tool->input_schema.FindString("type");
    if (!type || *type != "object") {
      return "Tool inputSchema 'type' must be 'object'.";
    }
    auto result =
        validator.Add(tool->name, tool->description, tool->input_schema);
    if (!result.has_value()) {
      return std::move(result).error();
    }
  }
  return std::nullopt;
}

AILanguageModel::AILanguageModel(
    AIContextBoundObjectSet& context_bound_object_set,
    on_device_model::mojom::SessionParamsPtr session_params,
    base::WeakPtr<optimization_guide::ModelClient> model_client,
    mojo::PendingRemote<on_device_model::mojom::Session> session,
    base::WeakPtr<OptimizationGuideLogger> logger)
    : AIContextBoundObject(context_bound_object_set),
      initial_session_(std::move(session)),
      session_params_(std::move(session_params)),
      context_bound_object_set_(context_bound_object_set),
      model_client_(std::move(model_client)),
      logger_(std::move(logger)) {
  context_ = std::make_unique<Context>(GetTotalModelTokens());
  // TODO(crbug.com/415808003): Should we handle crashes?
  initial_session_.reset_on_disconnect();

  if (logger_ && logger_->ShouldEnableDebugLogs()) {
    OPTIMIZATION_GUIDE_LOGGER(
        optimization_guide_common::mojom::LogSource::MODEL_EXECUTION,
        logger_.get())
        << "Starting on-device session for LanguageModel with params: "
        << base::StringPrintf(
               "{max_tokens=%u, top_k=%u, temperature=%.2f, image_input=%d, "
               "audio_input=%d, thinking=%d}",
               session_params_->max_tokens, session_params_->top_k,
               session_params_->temperature,
               session_params_->capabilities.Has(
                   on_device_model::CapabilityFlags::kImageInput),
               session_params_->capabilities.Has(
                   on_device_model::CapabilityFlags::kAudioInput),
               session_params_->capabilities.Has(
                   on_device_model::CapabilityFlags::kThinking));
  }
}

AILanguageModel::~AILanguageModel() {
  const bool crashed = !initial_session_;
  if (logger_ && logger_->ShouldEnableDebugLogs()) {
    OPTIMIZATION_GUIDE_LOGGER(
        optimization_guide_common::mojom::LogSource::MODEL_EXECUTION,
        logger_.get())
        << "Terminated on-device session for LanguageModel. Reason: "
        << (crashed ? "Session crashed" : "Session destroyed");
  }
}

// static
PromptApiMetadata AILanguageModel::ParseMetadata(
    const optimization_guide::proto::Any& any) {
  PromptApiMetadata metadata;
  if (any.type_url() ==
      base::StrCat({"type.googleapis.com/", metadata.GetTypeName()})) {
    metadata.ParseFromString(any.value());
  }
  return metadata;
}

void AILanguageModel::Initialize(
    std::vector<blink::mojom::AILanguageModelPromptPtr> initial_prompts,
    std::vector<blink::mojom::AILanguageModelToolDeclarationPtr> tools,
    blink::mojom::AILanguageModelThinkingEffort thinking_effort,
    bool include_thoughts,
    mojo::PendingRemote<blink::mojom::AIManagerCreateLanguageModelClient>
        create_client) {
  if (GetInvalidToolsError(tools).has_value()) {
    mojo::Remote<blink::mojom::AIManagerCreateLanguageModelClient>
        client_remote(std::move(create_client));
    on_device_ai::SendClientRemoteError(
        client_remote,
        blink::mojom::AIManagerCreateClientError::kUnableToCreateSession);
    return;
  }

  declared_tool_names_.clear();
  for (const auto& tool : tools) {
    CHECK(!tool->name.empty());
    CHECK(declared_tool_names_.insert(tool->name).second);
  }
  thinking_effort_ = thinking_effort;
  include_thoughts_ = include_thoughts;

  // If tools are provided but no system prompt exists, prepend a synthetic
  // system prompt so tool declarations have a place to be embedded.
  if (!tools.empty() &&
      !std::ranges::any_of(initial_prompts, [](const auto& prompt) {
        return prompt->role == blink::mojom::AILanguageModelPromptRole::kSystem;
      })) {
    auto prompt = blink::mojom::AILanguageModelPrompt::New();
    prompt->role = blink::mojom::AILanguageModelPromptRole::kSystem;
    initial_prompts.insert(initial_prompts.begin(), std::move(prompt));
  }

  if (initial_prompts.empty()) {
    InitializeGetInputSizeComplete(nullptr, std::move(create_client), 0);
  } else {
    auto input =
        ConvertToInput(initial_prompts, session_params_->capabilities, tools);
    if (!input || ValidateToolResponses(*input, /*pending=*/{},
                                        /*require_all_answered=*/false)
                      .has_value()) {
      mojo::Remote<blink::mojom::AIManagerCreateLanguageModelClient>
          client_remote(std::move(create_client));
      on_device_ai::SendClientRemoteError(
          client_remote,
          blink::mojom::AIManagerCreateClientError::kUnableToCreateSession);
      return;
    }
    // This does not need to be queued because the AILanguageModel receiver has
    // not been bound yet, so mojo calls cannot be received.
    // TODO(crbug.com/415808003): May be able to avoid GetSizeInTokens() and
    // directly use the token result from ContextClient if the backend can
    // gracefully handle sending >max_tokens and giving an error.
    auto cloned_input = input.Clone();
    GetSizeInTokens(
        std::move(cloned_input),
        base::BindOnce(&AILanguageModel::InitializeGetInputSizeComplete,
                       weak_ptr_factory_.GetWeakPtr(), std::move(input),
                       std::move(create_client)));
  }
}

void AILanguageModel::Prompt(
    std::vector<blink::mojom::AILanguageModelPromptPtr> prompts,
    on_device_model::mojom::ResponseConstraintPtr constraint,
    std::optional<blink::mojom::AILanguageModelThinkingEffort> thinking_effort,
    mojo::PendingRemote<blink::mojom::ModelStreamingResponder>
        pending_responder) {
  if (auto error = GetInvalidToolRoleError(prompts)) {
    receiver_.ReportBadMessage(*error);
    return;
  }
  AddToQueue(base::BindOnce(&AILanguageModel::PromptInternal,
                            weak_ptr_factory_.GetWeakPtr(), std::move(prompts),
                            std::move(constraint), thinking_effort,
                            std::move(pending_responder)));
}

void AILanguageModel::Append(
    std::vector<blink::mojom::AILanguageModelPromptPtr> prompts,
    mojo::PendingRemote<blink::mojom::ModelStreamingResponder>
        pending_responder) {
  if (auto error = GetInvalidToolRoleError(prompts)) {
    receiver_.ReportBadMessage(*error);
    return;
  }
  AddToQueue(base::BindOnce(&AILanguageModel::AppendInternal,
                            weak_ptr_factory_.GetWeakPtr(), std::move(prompts),
                            std::move(pending_responder)));
}

void AILanguageModel::Fork(
    mojo::PendingRemote<blink::mojom::AIManagerCreateLanguageModelClient>
        client) {
  AddToQueue(base::BindOnce(&AILanguageModel::ForkInternal,
                            weak_ptr_factory_.GetWeakPtr(), std::move(client)));
}

void AILanguageModel::Destroy() {
  RemoveFromSet();
}

void AILanguageModel::MeasureInputUsage(
    std::vector<blink::mojom::AILanguageModelPromptPtr> prompts,
    MeasureInputUsageCallback callback) {
  if (auto error = GetInvalidToolRoleError(prompts)) {
    receiver_.ReportBadMessage(*error);
    return;
  }
  EnsureSessionConnected();
  auto input = ConvertToInput(std::move(prompts), session_params_->capabilities,
                              /*tools=*/{});
  if (!input) {
    std::move(callback).Run(std::nullopt);
    return;
  }
  GetSizeInTokens(std::move(input), std::move(callback));
}

void AILanguageModel::SetPriority(on_device_model::mojom::Priority priority) {
  if (initial_session_) {
    initial_session_->SetPriority(priority);
  }
  if (current_session_) {
    current_session_->SetPriority(priority);
  }
  if (prompt_state_) {
    prompt_state_->SetPriority(priority);
  }
}

blink::mojom::AILanguageModelInstanceInfoPtr
AILanguageModel::GetLanguageModelInstanceInfo() {
  base::flat_set<blink::mojom::AILanguageModelPromptType> input_types = {
      blink::mojom::AILanguageModelPromptType::kText  // Text always supported.
  };
  base::flat_set<blink::mojom::AILanguageModelPromptType> output_types = {
      blink::mojom::AILanguageModelPromptType::kText  // Text always supported.
  };
  if (base::FeatureList::IsEnabled(blink::features::kAIPromptAPIThinkingMode)) {
    // Thought input content is accepted and stripped from the context.
    input_types.insert(blink::mojom::AILanguageModelPromptType::kThought);
  }
  if (include_thoughts_) {
    output_types.insert(blink::mojom::AILanguageModelPromptType::kThought);
  }
  for (const auto capability : session_params_->capabilities) {
    switch (capability) {
      case on_device_model::CapabilityFlags::kImageInput:
        input_types.insert(blink::mojom::AILanguageModelPromptType::kImage);
        break;
      case on_device_model::CapabilityFlags::kAudioInput:
        input_types.insert(blink::mojom::AILanguageModelPromptType::kAudio);
        break;
      case on_device_model::CapabilityFlags::kToolUse:
        // TODO(crbug.com/422803232): Expose tool support as a dedicated
        // bool field on AILanguageModelInstanceInfo instead of an input type.
        input_types.insert(blink::mojom::AILanguageModelPromptType::kToolCall);
        input_types.insert(
            blink::mojom::AILanguageModelPromptType::kToolResponse);
        output_types.insert(blink::mojom::AILanguageModelPromptType::kToolCall);
        break;
      case on_device_model::CapabilityFlags::kThinking:
        break;
    }
  }

  // TODO(crbug.com/462283904): Obtain canonical model input format parameters.
  std::optional<int> audio_sample_rate_hz = 16000;
  std::optional<int> audio_channel_count = 1;
  uint32_t max_tokens = GetMaxTokens(model_client_.get());
  uint32_t total_tokens =
      context_->non_evictable_tokens() + context_->evictable_tokens();
  return blink::mojom::AILanguageModelInstanceInfo::New(
      max_tokens, total_tokens,
      blink::mojom::AILanguageModelSamplingParams::New(
          session_params_->top_k, session_params_->temperature),
      std::move(input_types).extract(), std::move(output_types).extract(),
      audio_sample_rate_hz, audio_channel_count,
      /*sampling_mode=*/std::nullopt, thinking_effort_);
}

mojo::PendingRemote<blink::mojom::AILanguageModel>
AILanguageModel::BindRemote() {
  auto remote = receiver_.BindNewPipeAndPassRemote();
  receiver_.set_disconnect_handler(base::BindOnce(
      &AIContextBoundObject::RemoveFromSet, base::Unretained(this)));
  return remote;
}

void AILanguageModel::InitializeGetInputSizeComplete(
    on_device_model::mojom::InputPtr input,
    mojo::PendingRemote<blink::mojom::AIManagerCreateLanguageModelClient>
        create_client,
    std::optional<uint32_t> token_count) {
  if (!initial_session_ || !token_count) {
    mojo::Remote<blink::mojom::AIManagerCreateLanguageModelClient>
        client_remote(std::move(create_client));
    on_device_ai::SendClientRemoteError(
        client_remote,
        blink::mojom::AIManagerCreateClientError::kUnableToCreateSession);
    return;
  }

  uint32_t total_model_tokens = GetTotalModelTokens();
  if (*token_count > total_model_tokens) {
    mojo::Remote<blink::mojom::AIManagerCreateLanguageModelClient>
        client_remote(std::move(create_client));
    on_device_ai::SendClientRemoteError(
        client_remote,
        blink::mojom::AIManagerCreateClientError::kInitialInputTooLarge,
        blink::mojom::QuotaErrorInfo::New(token_count.value(),
                                          total_model_tokens));
    return;
  }

  // `context_` will track how many tokens are remaining after the initial
  // prompts. The initial prompts cannot be evicted.
  auto non_evictable_tokens = *token_count;
  context_ = std::make_unique<Context>(total_model_tokens);
  context_->set_non_evictable_tokens(non_evictable_tokens);

  if (input && logger_ && logger_->ShouldEnableDebugLogs()) {
    OPTIMIZATION_GUIDE_LOGGER(
        optimization_guide_common::mojom::LogSource::MODEL_EXECUTION,
        logger_.get())
        << "Adding initial context to the model of "
        << base::NumberToString(non_evictable_tokens) << " tokens:\n"
        << optimization_guide::OnDeviceInputToString(*input);
  }

  create_client_.Bind(std::move(create_client));
  create_client_.set_disconnect_handler(
      base::BindOnce(&AILanguageModel::OnCreateClientDisconnected,
                     weak_ptr_factory_.GetWeakPtr()));
  if (!input) {
    // The empty Append serves purely as an initialization barrier signal to
    // ensure the ML backend session engine and weights are ready before
    // resolving the create promise, with zero overhead on token count or
    // inference compute.
    input = on_device_model::mojom::Input::New();
  } else {
    initial_input_ = input.Clone();
  }

  initial_session_->Append(
      MakeAppendOptions(std::move(input),
                        on_device_model::mojom::InputSource::kUserInput),
      initial_append_receiver_.BindNewPipeAndPassRemote());
  initial_append_receiver_.set_disconnect_handler(
      base::BindOnce(&AILanguageModel::OnInitialAppendDisconnected,
                     weak_ptr_factory_.GetWeakPtr()));
}

void AILanguageModel::OnComplete(
    uint32_t tokens_processed,
    std::optional<base::TimeDelta> execution_duration) {
  initial_session_->Clone(current_session_.BindNewPipeAndPassReceiver());
  if (create_client_) {
    create_client_->OnResult(BindRemote(), GetLanguageModelInstanceInfo());
    create_client_.reset();
  }
  initial_append_receiver_.reset();
}

void AILanguageModel::OnCreateClientDisconnected() {
  RemoveFromSet();
}

void AILanguageModel::OnInitialAppendDisconnected() {
  if (create_client_) {
    on_device_ai::SendClientRemoteError(
        create_client_,
        blink::mojom::AIManagerCreateClientError::kUnableToCreateSession);
    create_client_.reset();
  }
  RemoveFromSet();
}

void AILanguageModel::ForkInternal(
    mojo::PendingRemote<blink::mojom::AIManagerCreateLanguageModelClient>
        client,
    base::OnceClosure on_complete) {
  mojo::Remote<blink::mojom::AIManagerCreateLanguageModelClient> remote(
      std::move(client));
  if (!initial_session_ || !model_client_) {
    on_device_ai::SendClientRemoteError(
        remote,
        blink::mojom::AIManagerCreateClientError::kUnableToCreateSession);
    return;
  }

  mojo::PendingRemote<on_device_model::mojom::Session> session;
  initial_session_->Clone(session.InitWithNewPipeAndPassReceiver());
  auto clone = std::make_unique<AILanguageModel>(
      *context_bound_object_set_, session_params_.Clone(), model_client_,
      std::move(session), logger_);
  clone->context_ = std::make_unique<Context>(*context_);
  clone->initial_input_ = initial_input_.Clone();

  clone->declared_tool_names_ = declared_tool_names_;
  clone->thinking_effort_ = thinking_effort_;
  clone->include_thoughts_ = include_thoughts_;

  current_session_->Clone(clone->current_session_.BindNewPipeAndPassReceiver());

  remote->OnResult(clone->BindRemote(), clone->GetLanguageModelInstanceInfo());

  context_bound_object_set_->AddContextBoundObject(std::move(clone));
}

void AILanguageModel::PromptInternal(
    std::vector<blink::mojom::AILanguageModelPromptPtr> prompts,
    on_device_model::mojom::ResponseConstraintPtr constraint,
    std::optional<blink::mojom::AILanguageModelThinkingEffort> thinking_effort,
    mojo::PendingRemote<blink::mojom::ModelStreamingResponder>
        pending_responder,
    base::OnceClosure on_complete) {
  if (!initial_session_ || !model_client_) {
    mojo::Remote<blink::mojom::ModelStreamingResponder> responder(
        std::move(pending_responder));
    on_device_ai::SendStreamingStatus(
        responder,
        blink::mojom::ModelStreamingResponseStatus::kErrorSessionDestroyed);
    return;
  }

  auto logger =
      std::make_unique<optimization_guide::OnDeviceRequestTelemetryLogger>(
          optimization_guide::mojom::OnDeviceFeature::kPromptApi,
          model_client_->base_model());
  auto input = ConvertToInputForExecute(prompts, session_params_->capabilities);
  // A thinking effort other than none requires Thinking Mode.
  bool thinking_allowed =
      thinking_effort.value_or(
          blink::mojom::AILanguageModelThinkingEffort::kNone) ==
          blink::mojom::AILanguageModelThinkingEffort::kNone ||
      base::FeatureList::IsEnabled(blink::features::kAIPromptAPIThinkingMode);
  if (!input || !thinking_allowed) {
    logger->set_result(optimization_guide::OnDeviceRequestTelemetryLogger::
                           Result::kFailedConstructingMessage);
    mojo::Remote<blink::mojom::ModelStreamingResponder> responder(
        std::move(pending_responder));
    on_device_ai::SendStreamingStatus(
        responder,
        blink::mojom::ModelStreamingResponseStatus::kErrorInvalidRequest);
    return;
  }
  if (auto error = ValidateToolResponses(
          *input,
          CollectPendingToolCalls(initial_input_.get(),
                                  context_->context_items()),
          /*require_all_answered=*/true)) {
    logger->set_result(optimization_guide::OnDeviceRequestTelemetryLogger::
                           Result::kFailedConstructingMessage);
    mojo::Remote<blink::mojom::ModelStreamingResponder> responder(
        std::move(pending_responder));
    on_device_ai::SendStreamingStatus(responder, *error);
    return;
  }
  prompt_state_ = std::make_unique<PromptState>(
      std::move(pending_responder), input.Clone(), std::move(constraint),
      thinking_effort.value_or(thinking_effort_), include_thoughts_,
      declared_tool_names_, logger_, PromptState::Mode::kAppendAndGenerate,
      std::move(logger));
  GetSizeInTokens(
      std::move(input),
      base::BindOnce(&AILanguageModel::PromptGetInputSizeComplete,
                     weak_ptr_factory_.GetWeakPtr(),
                     base::BindOnce(&AILanguageModel::OnPromptOutputComplete,
                                    weak_ptr_factory_.GetWeakPtr())
                         .Then(std::move(on_complete))));
}

void AILanguageModel::PromptGetInputSizeComplete(
    base::OnceClosure on_complete,
    std::optional<uint32_t> token_count) {
  if (!prompt_state_ || !prompt_state_->IsValid()) {
    return;
  }
  if (!initial_session_ || !current_session_) {
    prompt_state_->OnError(
        blink::mojom::ModelStreamingResponseStatus::kErrorSessionDestroyed);
    return;
  }
  if (!token_count) {
    prompt_state_->OnError(
        blink::mojom::ModelStreamingResponseStatus::kErrorFailedToCountTokens);
    return;
  }

  auto space_reserved = context_->ReserveSpace(*token_count);
  if (space_reserved == Context::SpaceReservationResult::kInsufficientSpace) {
    auto available_tokens = context_->GetAvailableTokens();
    prompt_state_->OnError(
        blink::mojom::ModelStreamingResponseStatus::kErrorInputTooLarge,
        blink::mojom::QuotaErrorInfo::New(token_count.value(),
                                          available_tokens));
    return;
  }

  if (space_reserved == Context::SpaceReservationResult::kSpaceMadeAvailable) {
    HandleOverflow();
    prompt_state_->OnContextOverflow();
  }

  // Use a cloned version of the current session so it is easy to restore to
  // the previous state if a prompt is cancelled.
  mojo::PendingRemote<on_device_model::mojom::Session> session;
  current_session_->Clone(session.InitWithNewPipeAndPassReceiver());
  prompt_state_->AppendAndMaybeGenerate(
      std::move(session), context_->GetAvailableTokens() - *token_count,
      model_client_.get(), std::move(on_complete));
}

void AILanguageModel::OnPromptOutputComplete() {
  if (!prompt_state_ || !prompt_state_->IsValid()) {
    return;
  }

  if (!initial_session_) {
    prompt_state_->OnError(
        blink::mojom::ModelStreamingResponseStatus::kErrorSessionDestroyed);
    return;
  }

  Context::ContextItem item;
  item.tokens = prompt_state_->token_count();
  item.input = prompt_state_->TakeInput();
  item.is_generated =
      prompt_state_->mode() == PromptState::Mode::kAppendAndGenerate;

  if (item.is_generated) {
    item.input->pieces.push_back(
        InputPiece::NewText(prompt_state_->response()));
    for (auto& tool_call : prompt_state_->TakeToolCalls()) {
      item.input->pieces.push_back(
          InputPiece::NewToolCall(std::move(tool_call)));
    }
    item.input->pieces.push_back(InputPiece::NewToken(ml::Token::kEnd));
  }

  auto responder = prompt_state_->TakeResponder();
  auto result = context_->AddContextItem(std::move(item));
  if (result == Context::SpaceReservationResult::kInsufficientSpace) {
    on_device_ai::SendStreamingStatus(
        responder, blink::mojom::ModelStreamingResponseStatus::
                       kErrorResponseExceedsRemainingContext);
    return;
  }

  // The prompt has completed successfully, replace the current session.
  current_session_ = prompt_state_->TakeSession();

  // The context's session history may be modified when adding a new item. In
  // this case, the session history is replayed on the session and the output is
  // still sent to the responder.
  if (result == Context::SpaceReservationResult::kSpaceMadeAvailable) {
    // Since `model_output` was already added to the context, HandleOverflow()
    // will process the context including `model_output`, so it can be ignored
    // here.
    HandleOverflow();
    responder->OnContextOverflow();
  }
  uint32_t total_tokens =
      context_->non_evictable_tokens() + context_->evictable_tokens();
  responder->OnCompletion(blink::mojom::ModelExecutionContextInfo::New(
      total_tokens, prompt_state_->response_token_count()));
  if (model_client_) {
    model_client_->solution().ReportHealthyCompletion();
  }
}

void AILanguageModel::AppendInternal(
    std::vector<blink::mojom::AILanguageModelPromptPtr> prompts,
    mojo::PendingRemote<blink::mojom::ModelStreamingResponder>
        pending_responder,
    base::OnceClosure on_complete) {
  if (!initial_session_ || !model_client_) {
    mojo::Remote<blink::mojom::ModelStreamingResponder> responder(
        std::move(pending_responder));
    on_device_ai::SendStreamingStatus(
        responder,
        blink::mojom::ModelStreamingResponseStatus::kErrorSessionDestroyed);
    return;
  }

  auto input =
      ConvertToInput(prompts, session_params_->capabilities, /*tools=*/{});
  if (!input) {
    base::UmaHistogramEnumeration(
        "OptimizationGuide.ModelExecution.OnDeviceAddContextResult.PromptApi",
        optimization_guide::SessionImpl::AddContextResult::
            kFailedConstructingInput);
    mojo::Remote<blink::mojom::ModelStreamingResponder> responder(
        std::move(pending_responder));
    on_device_ai::SendStreamingStatus(
        responder,
        blink::mojom::ModelStreamingResponseStatus::kErrorInvalidRequest);
    return;
  }
  if (auto error = ValidateToolResponses(
          *input,
          CollectPendingToolCalls(initial_input_.get(),
                                  context_->context_items()),
          /*require_all_answered=*/false)) {
    base::UmaHistogramEnumeration(
        "OptimizationGuide.ModelExecution.OnDeviceAddContextResult.PromptApi",
        optimization_guide::SessionImpl::AddContextResult::
            kFailedConstructingInput);
    mojo::Remote<blink::mojom::ModelStreamingResponder> responder(
        std::move(pending_responder));
    on_device_ai::SendStreamingStatus(responder, *error);
    return;
  }
  auto logger =
      std::make_unique<optimization_guide::OnDeviceRequestTelemetryLogger>(
          optimization_guide::mojom::OnDeviceFeature::kPromptApi);
  prompt_state_ = std::make_unique<PromptState>(
      std::move(pending_responder), input.Clone(), /*constraint=*/nullptr,
      blink::mojom::AILanguageModelThinkingEffort::kNone,
      /*include_thoughts=*/false, declared_tool_names_, logger_,
      PromptState::Mode::kAppendOnly, std::move(logger));
  // The rest of the logic can be shared with Prompt() since PromptState() will
  // handle correctly calling this for append mode.
  GetSizeInTokens(
      std::move(input),
      base::BindOnce(&AILanguageModel::PromptGetInputSizeComplete,
                     weak_ptr_factory_.GetWeakPtr(),
                     base::BindOnce(&AILanguageModel::OnPromptOutputComplete,
                                    weak_ptr_factory_.GetWeakPtr())
                         .Then(std::move(on_complete))));
}

void AILanguageModel::HandleOverflow() {
  // On overflow the prompt history has been modified. This happens if
  // Context::AddContextItem() returns kSpaceMadeAvailable. Create a clone of
  // the initial session, then replay the modified history on top of that.
  current_session_.reset();
  initial_session_->Clone(current_session_.BindNewPipeAndPassReceiver());

  auto input = context_->GetNonInitialPrompts();
  if (!input->pieces.empty()) {
    // No ContextClient is passed here since this operation should never be
    // cancelled unless the session is destroyed.
    current_session_->Append(
        MakeAppendOptions(std::move(input),
                          on_device_model::mojom::InputSource::kUserInput),
        {});
  }
}

void AILanguageModel::GetSizeInTokens(
    on_device_model::mojom::InputPtr input,
    base::OnceCallback<void(std::optional<uint32_t>)> callback) {
  if (!initial_session_) {
    std::move(callback).Run(std::nullopt);
    return;
  }
  initial_session_->GetSizeInTokens(
      std::move(input),
      base::BindOnce(
          [](base::OnceCallback<void(std::optional<uint32_t>)> callback,
             uint32_t num_tokens) { std::move(callback).Run(num_tokens); },
          mojo::WrapCallbackWithDefaultInvokeIfNotRun(std::move(callback),
                                                      std::nullopt)));
}

void AILanguageModel::EnsureSessionConnected() {
  if (!model_client_ || initial_session_) {
    return;
  }
  model_client_->solution().CreateSession(
      initial_session_.BindNewPipeAndPassReceiver(), session_params_.Clone());
  initial_session_.reset_on_disconnect();
  initial_session_->SetPriority(context_bound_object_set_->priority());
  if (initial_input_) {
    initial_session_->Append(
        MakeAppendOptions(initial_input_.Clone(),
                          on_device_model::mojom::InputSource::kUserInput),
        {});
  }
  HandleOverflow();
}

void AILanguageModel::AddToQueue(QueueCallback task) {
  queue_.push(std::move(task));
  RunNext();
}

void AILanguageModel::TaskComplete() {
  task_running_ = false;
  RunNext();
}

void AILanguageModel::RunNext() {
  if (task_running_) {
    return;
  }
  prompt_state_ = nullptr;
  if (queue_.empty()) {
    return;
  }
  task_running_ = true;
  auto task = std::move(queue_.front());
  queue_.pop();
  // Make sure the session is active before running the next task.
  EnsureSessionConnected();
  // Wrap the completion callback in a default invoke to allow tasks to avoid
  // having to explicitly call in every error code path.
  std::move(task).Run(
      mojo::WrapCallbackWithDefaultInvokeIfNotRun(base::BindOnce(
          &AILanguageModel::TaskComplete, weak_ptr_factory_.GetWeakPtr())));
}
