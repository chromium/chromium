// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "services/on_device_model/ml/on_device_model_executor.h"

#include <algorithm>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/check_op.h"
#include "base/compiler_specific.h"
#include "base/containers/span.h"
#include "base/containers/unique_ptr_adapters.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/json/json_reader.h"
#include "base/logging.h"
#include "base/memory/raw_ref.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/field_trial_params.h"
#include "base/metrics/histogram_functions.h"
#include "base/notreached.h"
#include "base/numerics/safe_conversions.h"
#include "base/task/bind_post_task.h"
#include "base/task/thread_pool.h"
#include "base/threading/hang_watcher.h"
#include "base/timer/elapsed_timer.h"
#include "base/trace_event/trace_event.h"
#include "build/build_config.h"
#include "components/optimization_guide/core/optimization_guide_features.h"
#include "services/on_device_model/ml/chrome_ml.h"
#include "services/on_device_model/ml/chrome_ml_api.h"
#include "services/on_device_model/ml/gpu_blocklist.h"
#include "services/on_device_model/ml/performance_class.h"
#include "services/on_device_model/ml/session_accessor.h"
#include "services/on_device_model/public/cpp/cpu.h"
#include "services/on_device_model/public/cpp/features.h"
#include "services/on_device_model/public/mojom/on_device_model.mojom.h"
#include "services/on_device_model/public/mojom/on_device_model_service.mojom.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_set.h"

#if BUILDFLAG(IS_MAC)
#include "base/apple/foundation_util.h"
#endif

#if defined(ENABLE_ON_DEVICE_CONSTRAINTS)
#include "third_party/rust/chromium_crates_io/vendor/llguidance-v1/llguidance.h"
#endif

namespace ml {
namespace {

namespace odmm = ::on_device_model::mojom;
using odmm::LoadModelResult;

constexpr uint32_t kReserveTokensForSafety = 2;

const base::FeatureParam<bool> kPreferTextureWeights{
    &optimization_guide::features::kOptimizationGuideModelExecution,
    "on_device_model_prefer_texture_weights", true};

const base::FeatureParam<bool> kEnableHostMappedPointer{
    &optimization_guide::features::kOptimizationGuideModelExecution,
    "on_device_model_enable_host_mapped_pointer", true};

const base::FeatureParam<bool> kUseLowPower{
    &optimization_guide::features::kOptimizationGuideModelExecution,
    "on_device_model_use_low_power", false};

const base::FeatureParam<bool> kAllowFp16{
    &optimization_guide::features::kOptimizationGuideModelExecution,
    "on_device_model_allow_fp16", true};

const base::FeatureParam<bool> kUseGpuIrModel{
    &optimization_guide::features::kOptimizationGuideModelExecution,
    "on_device_model_use_gpu_ir_model", false};

// Returns the audio encoder CPU thread count to pass to ChromeML, or 0 to keep
// the backend default.
uint32_t GetAudioCpuNumThreads() {
  static constexpr int kMaxAudioCpuNumThreads = 16;
  if (!base::FeatureList::IsEnabled(
          on_device_model::features::kOnDeviceModelAudioCpuThreads)) {
    return 0;
  }
  return base::checked_cast<uint32_t>(std::clamp(
      on_device_model::features::kOnDeviceModelAudioCpuNumThreads.Get(), 0,
      kMaxAudioCpuNumThreads));
}

// Helper to bind object methods as weak task-posting callback functions.
template <typename R, typename C, typename... Args>
std::function<R(Args...)> CreateWeakCallbackFn(R (C::*method)(Args...),
                                               C* that) {
  return [weak_ptr = that->AsWeakPtr(), method,
          task_runner =
              base::SequencedTaskRunner::GetCurrentDefault()](Args&&... args) {
    task_runner->PostTask(
        FROM_HERE,
        base::BindOnce(method, weak_ptr, std::forward<Args>(args)...));
  };
}

// Helper to convert a OnceCallback to std::function.
template <typename R, typename... Args>
std::function<R(Args...)> ConvertCallbackToFn(
    base::OnceCallback<R(Args...)> callback) {
  auto shared_callback =
      std::make_shared<base::OnceCallback<R(Args...)>>(std::move(callback));
  return [shared_callback = shared_callback,
          task_runner =
              base::SequencedTaskRunner::GetCurrentDefault()](Args&&... args) {
    if (!shared_callback->is_null()) {
      task_runner->PostTask(FROM_HERE,
                            base::BindOnce(std::move(*shared_callback),
                                           std::forward<Args>(args)...));
    }
  };
}

int CalculateTokensPerSecond(int num_tokens, base::TimeDelta duration) {
  if (duration.InMicroseconds() <= 0) {
    return 0;
  }
  return (num_tokens / static_cast<float>(duration.InMicroseconds())) *
         base::Time::kMicrosecondsPerSecond;
}

// If `pieces` ends with ml::Token::kModel and then a text piece, returns the
// final text piece.
std::optional<std::string> GetModelResponsePrefix(
    const std::vector<odmm::InputPiecePtr>& pieces) {
  if (pieces.size() < 2) {
    return std::nullopt;
  }
  const auto& token_piece = pieces[pieces.size() - 2];
  if (!token_piece->is_token() ||
      token_piece->get_token() != ml::Token::kModel) {
    return std::nullopt;
  }
  const auto& text_piece = pieces.back();
  if (text_piece->is_text()) {
    return text_piece->get_text();
  }
  return std::nullopt;
}

}  // namespace

// Handles sending and canceling responses. Created and destroyed on the
// owning sequence. The output callback returned by CreateOutputFn() is invoked
// on the model thread; it posts results back to the owning sequence.
class Responder final {
 public:
  Responder(
      SessionImpl* owning_session_impl,
      mojo::PendingRemote<on_device_model::mojom::StreamingResponder> responder,
      base::OnceClosure on_complete,
      SessionAccessor::Ptr session,
      bool add_output_tokens_to_context)
      : responder_(std::move(responder)),
        session_(std::move(session)),
        on_complete_(std::move(on_complete)),
        owning_session_impl_(owning_session_impl),
        add_output_tokens_to_context_(add_output_tokens_to_context) {
    responder_.set_disconnect_handler(
        base::BindOnce(&Responder::Cancel, base::Unretained(this)));
  }
  ~Responder() { Cancel(); }

  const perfetto::Track& perfetto_id() { return perfetto_id_; }

  ChromeMLCancelFn* GetCancelFn() { return &cancel_; }

  // Converts tool calls from the ChromeML C API output to Mojo. Returns
  // std::nullopt if any tool call has invalid arguments JSON. Called on the
  // model thread.
  static std::optional<std::vector<on_device_model::mojom::ToolCallPtr>>
  ParseToolCalls(const ChromeMLExecutionOutput* output) {
    CHECK(output->tool_calls);
    // SAFETY: `tool_calls_size` describes the size of `tool_calls`.
    auto tool_calls_span =
        UNSAFE_BUFFERS(base::span(output->tool_calls, output->tool_calls_size));
    std::vector<on_device_model::mojom::ToolCallPtr> mojo_tool_calls;
    mojo_tool_calls.reserve(output->tool_calls_size);
    for (const auto& call : tool_calls_span) {
      CHECK(call.call_id);
      CHECK(call.name);
      CHECK(call.name[0] != '\0');
      CHECK(call.arguments_json);
      auto parsed =
          base::JSONReader::Read(call.arguments_json, base::JSON_PARSE_RFC);
      if (!parsed.has_value() || !parsed->is_dict()) {
        LOG(ERROR) << "Invalid tool call arguments JSON.";
        return std::nullopt;
      }
      auto tc = on_device_model::mojom::ToolCall::New();
      tc->call_id = call.call_id;
      tc->name = call.name;
      tc->arguments = std::move(parsed->GetDict());
      mojo_tool_calls.push_back(std::move(tc));
    }
    return mojo_tool_calls;
  }

  ChromeMLExecutionOutputFn CreateOutputFn() {
    return [weak_ptr = weak_ptr_factory_.GetWeakPtr(),
            task_runner = base::SequencedTaskRunner::GetCurrentDefault()](
               const ChromeMLExecutionOutput* output) {
      switch (output->status) {
        case ChromeMLExecutionStatus::kInProgress: {
          std::optional<std::string> text;
          std::optional<std::string> thought;
          if (output->thought) {
            thought.emplace(output->thought);
          }
          if (output->text) {
            text.emplace(output->text);
          }
          std::vector<on_device_model::mojom::ToolCallPtr> tool_calls;
          if (output->tool_calls_size > 0) {
            auto parsed = ParseToolCalls(output);
            if (!parsed.has_value()) {
              task_runner->PostTask(
                  FROM_HERE,
                  base::BindOnce(
                      &Responder::OnError, weak_ptr,
                      on_device_model::mojom::GenerateError::kUnknown));
              return;
            }
            tool_calls = std::move(*parsed);
          }
          if (!text && !thought && tool_calls.empty()) {
            // Notification for non-text output (e.g. the 2nd token of a tool
            // call streamed via the tool call channel) to record TTFT.
            task_runner->PostTask(
                FROM_HERE,
                base::BindOnce(&Responder::RecordFirstToken, weak_ptr));
            return;
          }
          task_runner->PostTask(
              FROM_HERE,
              base::BindOnce(&Responder::OnChunk, weak_ptr, std::move(text),
                             std::move(thought), std::move(tool_calls)));
          return;
        }
        case ChromeMLExecutionStatus::kComplete:
          DCHECK(!output->text);
          task_runner->PostTask(FROM_HERE,
                                base::BindOnce(&Responder::OnComplete, weak_ptr,
                                               output->tokens_decoded));
          return;
        case ChromeMLExecutionStatus::kInvalidConstraint:
          DCHECK(!output->text);
          task_runner->PostTask(
              FROM_HERE,
              base::BindOnce(
                  &Responder::OnError, weak_ptr,
                  on_device_model::mojom::GenerateError::kInvalidConstraint));
          return;
        case ChromeMLExecutionStatus::kContextWindowExceeded:
          DCHECK(!output->text);
          task_runner->PostTask(
              FROM_HERE, base::BindOnce(&Responder::OnError, weak_ptr,
                                        on_device_model::mojom::GenerateError::
                                            kContextWindowExceeded));
          return;
      }
    };
  }

  base::WeakPtr<Responder> AsWeakPtr() {
    return weak_ptr_factory_.GetWeakPtr();
  }

  void OnError(on_device_model::mojom::GenerateError error) {
    CHECK(responder_);
    responder_.ResetWithReason(static_cast<uint32_t>(error), "Error");
    Cancel();
  }

 private:
  void RecordFirstToken() {
    if (first_token_time_ == base::TimeTicks()) {
      // Ends the `TTFT` trace.
      TRACE_EVENT_END("optimization_guide", perfetto_id());
      first_token_time_ = base::TimeTicks::Now();
    }
  }

  // Validates and forwards an in-progress output chunk containing any
  // combination of text, thought, and tool calls.
  void OnChunk(std::optional<std::string> text,
               std::optional<std::string> thought,
               std::vector<on_device_model::mojom::ToolCallPtr> tool_calls) {
    CHECK(responder_);
    CHECK(session_);
    // Validate tool calls before emitting accompanying text or thought so an
    // invalid mixed chunk fails without forwarding partial output.
    if (!tool_calls.empty()) {
      const absl::flat_hash_set<std::string>& declared_tool_names =
          owning_session_impl_->declared_tool_names_;
      absl::flat_hash_set<std::string_view> batch_call_ids;
      batch_call_ids.reserve(tool_calls.size());
      for (const auto& tc : tool_calls) {
        // Tool-use models use constrained decoding over declared tool names.
        CHECK(declared_tool_names.contains(tc->name));
        if (emitted_tool_calls_.contains(tc->call_id) ||
            !batch_call_ids.insert(tc->call_id).second) {
          LOG(ERROR) << "Invalid tool call: duplicate call_id '" << tc->call_id
                     << "'.";
          OnError(on_device_model::mojom::GenerateError::kUnknown);
          return;
        }
      }
      for (const auto& tc : tool_calls) {
        CHECK(emitted_tool_calls_.emplace(tc->call_id, tc->name).second);
      }
    }
    if (text || thought) {
      auto chunk = on_device_model::mojom::ResponseChunk::New();
      if (text) {
        RecordFirstToken();
        num_output_tokens_++;
        output_so_far_ += *text;
        chunk->text = *text;
      }
      if (thought) {
        chunk->thought = *thought;
      }
      chunk->execution_duration = TakeElapsedSinceLastReport();
      responder_->OnResponse(std::move(chunk));
    }
    if (!tool_calls.empty()) {
      RecordFirstToken();
      responder_->OnToolCalls(std::move(tool_calls));
    }
  }

  void OnComplete(int tokens_decoded) {
    CHECK(responder_);
    CHECK(session_);
    if (first_token_time_ == base::TimeTicks()) {
      // Ends the `TTFT` trace if no visible text or tool call token was ever
      // emitted.
      TRACE_EVENT_END("optimization_guide", perfetto_id());
    }
    // Ends the `Decode` trace.
    TRACE_EVENT_END("optimization_guide", perfetto_id());

    if (add_output_tokens_to_context_) {
      // The context of `session_` contains all the tokens of the original
      // session it was cloned from, plus the newly-generated output tokens.
      // "Add" the generated tokens to the `SessionImpl` by swapping out its
      // original session with ours.
      owning_session_impl_->ReplaceSession(std::move(session_),
                                           base::PassKey<Responder>());
    } else {
      // Delete the session immediately to free up any resources.
      session_ = nullptr;
    }

    if (!emitted_tool_calls_.empty()) {
      CHECK(owning_session_impl_->pending_tool_calls_.empty());
      owning_session_impl_->pending_tool_calls_ =
          std::move(emitted_tool_calls_);
    }

    auto summary = on_device_model::mojom::ResponseSummary::New();
    summary->output_token_count = num_output_tokens_ + 1;
    if (tokens_decoded >= 0) {
      summary->output_token_count = tokens_decoded;
    }

    base::UmaHistogramCounts10000("OnDeviceModel.TokenCount.Output",
                                  summary->output_token_count);
    if (summary->output_token_count > 1 &&
        first_token_time_ != base::TimeTicks()) {
      // Time starts at the first token to avoid counting input processing
      // time, so calculate using summary->output_token_count - 1.
      base::UmaHistogramCounts1000(
          "OnDeviceModel.TokensPerSecond.Output",
          CalculateTokensPerSecond(summary->output_token_count - 1,
                                   base::TimeTicks::Now() - first_token_time_));
    }

    summary->execution_duration = TakeElapsedSinceLastReport();
    responder_->OnComplete(std::move(summary));
    if (!on_complete_.is_null()) {
      std::move(on_complete_).Run();
    }
  }

  void Cancel() {
    // Drop any queued model-thread output tasks so they cannot run after
    // cancellation or error.
    weak_ptr_factory_.InvalidateWeakPtrs();
    // Must call `cancel_` before `session_` is destroyed or else `session_`'s
    // destructor will block cancel until the decode task is complete.
    if (cancel_) {
      std::exchange(cancel_, {})();
    }
    session_ = nullptr;
    if (!on_complete_.is_null()) {
      std::move(on_complete_).Run();
    }
  }

  base::TimeDelta TakeElapsedSinceLastReport() {
    base::TimeDelta elapsed = timer_.Elapsed();
    base::TimeDelta delta = elapsed - last_reported_elapsed_;
    last_reported_elapsed_ = elapsed;
    return delta;
  }

  perfetto::Track perfetto_id_{reinterpret_cast<uintptr_t>(this)};
  base::ElapsedTimer timer_;
  base::TimeDelta last_reported_elapsed_;
  base::TimeTicks first_token_time_;
  int num_output_tokens_ = 0;
  std::string output_so_far_;
  mojo::Remote<on_device_model::mojom::StreamingResponder> responder_;
  SessionAccessor::Ptr session_;
  ChromeMLCancelFn cancel_;
  base::OnceClosure on_complete_;
  // Tool calls (call_id -> tool name) emitted during this generation.
  absl::flat_hash_map<std::string, std::string> emitted_tool_calls_;
  // `raw_ptr` is safe here because `owning_session_impl_` owns `this`.
  raw_ptr<SessionImpl> owning_session_impl_;
  bool add_output_tokens_to_context_;
  base::WeakPtrFactory<Responder> weak_ptr_factory_{this};
};

// Handles sending and cancelling ASR streams.
class AsrStreamResponder final {
 public:
  explicit AsrStreamResponder(
      mojo::PendingRemote<odmm::AsrStreamResponder> responder,
      SessionAccessor::Ptr session)
      : responder_(std::move(responder)), session_(std::move(session)) {
    responder_.set_disconnect_handler(
        base::BindOnce(&AsrStreamResponder::Cancel, base::Unretained(this)));
  }
  ~AsrStreamResponder() { Cancel(); }
  void AddAudioChunk(odmm::AudioDataPtr data) {
    if (session_) {
      session_->AsrAddAudioChunk(std::move(data));
    }
  }

  void EndStream() {
    if (!session_ || !responder_ || !responder_.is_connected()) {
      Cancel();
      return;
    }
    SessionAccessor::Ptr session = std::move(session_);
    session->EndAsrStream(base::BindOnce(&AsrStreamResponder::OnStreamEnded,
                                         weak_ptr_factory_.GetWeakPtr()));
  }

  ChromeMLASRStreamOutputFn CreateOutputFn() {
    return [weak_ptr = weak_ptr_factory_.GetWeakPtr(),
            task_runner = base::SequencedTaskRunner::GetCurrentDefault()](
               const ChromeMLASRStreamOutput& output) {
      std::vector<odmm::SpeechRecognitionResultPtr> result;
      result.reserve(output.size());
      for (const auto& t : output) {
        auto r = odmm::SpeechRecognitionResult::New();
        r->transcript = t.transcript;
        r->is_final = t.is_final;
        r->audio_start_time = base::Microseconds(t.from_timestamp_micros);
        r->audio_end_time = base::Microseconds(t.to_timestamp_micros);
        result.push_back(std::move(r));
      }
      task_runner->PostTask(
          FROM_HERE, base::BindOnce(&AsrStreamResponder::OnOutput, weak_ptr,
                                    std::move(result)));
    };
  }

  base::WeakPtr<AsrStreamResponder> AsWeakPtr() {
    return weak_ptr_factory_.GetWeakPtr();
  }

  void OnCreateDone(std::optional<odmm::AsrError> error) {
    if (error) {
      Cancel();
      responder_.ResetWithReason(static_cast<uint32_t>(error.value()), "");
    }
  }

 private:
  void Cancel() { session_ = nullptr; }
  void OnStreamEnded() {
    if (responder_) {
      responder_->OnComplete();
      responder_.reset();
    }
  }
  void OnOutput(std::vector<odmm::SpeechRecognitionResultPtr> output) {
    if (responder_) {
      responder_->OnResponse(std::move(output));
    }
  }
  mojo::Remote<odmm::AsrStreamResponder> responder_;
  SessionAccessor::Ptr session_;
  base::WeakPtrFactory<AsrStreamResponder> weak_ptr_factory_{this};
};

// Handles calling the ContextClient on completion and canceling the context
// request.
class ContextHolder final {
 public:
  ContextHolder(
      mojo::PendingRemote<on_device_model::mojom::ContextClient> client,
      base::OnceCallback<void(ContextHolder*)> on_disconnect,
      base::OnceClosure on_context_saved,
      base::OnceClosure on_complete)
      : client_(std::move(client)),
        on_disconnect_(std::move(on_disconnect)),
        on_context_saved_(std::move(on_context_saved)),
        on_complete_(std::move(on_complete)) {
    if (client_) {
      client_.set_disconnect_handler(
          base::BindOnce(&ContextHolder::OnDisconnect, base::Unretained(this)));
    }
  }
  ~ContextHolder() {
    if (cancel_) {
      cancel_();
    }
    if (!on_complete_.is_null()) {
      std::move(on_complete_).Run();
    }
  }

  const perfetto::Track& perfetto_id() { return perfetto_id_; }

  ChromeMLCancelFn* GetCancelFn() { return &cancel_; }

  ChromeMLContextSavedFn CreateContextSavedFn() {
    return CreateWeakCallbackFn(&ContextHolder::OnComplete, this);
  }

  // Returns a callback to run, on any sequence, if the session fails to append
  // the input. It has no effect if the session reported that the context was
  // saved first, since `this` is deleted then.
  base::OnceClosure CreateAppendFailedCallback() {
    return base::BindPostTaskToCurrentDefault(base::BindOnce(
        &ContextHolder::OnAppendFailed, weak_ptr_factory_.GetWeakPtr()));
  }

  base::WeakPtr<ContextHolder> AsWeakPtr() {
    return weak_ptr_factory_.GetWeakPtr();
  }

 private:
  void OnComplete(int tokens_processed) {
    // Ends the `Prefill` trace.
    TRACE_EVENT_END("optimization_guide", perfetto_id());
    TRACE_EVENT("optimization_guide", "ContextHolder::OnComplete");
    if (tokens_processed > 0) {
      base::UmaHistogramCounts10000("OnDeviceModel.TokenCount.Context",
                                    tokens_processed);
      base::UmaHistogramCounts10000(
          "OnDeviceModel.TokensPerSecond.Context",
          CalculateTokensPerSecond(tokens_processed, timer_.Elapsed()));
    }
    if (on_context_saved_) {
      std::move(on_context_saved_).Run();
    }
    if (client_) {
      client_->OnComplete(tokens_processed, timer_.Elapsed());
    }
    if (!on_complete_.is_null()) {
      std::move(on_complete_).Run();
    }
    OnDisconnect();
  }

  void OnAppendFailed() {
    // Ends the `Prefill` trace.
    TRACE_EVENT_END("optimization_guide", perfetto_id());
    TRACE_EVENT("optimization_guide", "ContextHolder::OnAppendFailed");
    // Close the pipe without calling OnComplete(), so that the client doesn't
    // treat the input as appended.
    client_.reset();
    if (!on_complete_.is_null()) {
      std::move(on_complete_).Run();
    }
    OnDisconnect();
  }

  void OnDisconnect() {
    TRACE_EVENT("optimization_guide", "ContextHolder::OnDisconnect");
    if (on_disconnect_) {
      std::move(on_disconnect_).Run(this);
    }
    // this may be deleted.
  }

  perfetto::Track perfetto_id_{reinterpret_cast<uintptr_t>(this)};
  base::ElapsedTimer timer_;
  mojo::Remote<on_device_model::mojom::ContextClient> client_;
  base::OnceCallback<void(ContextHolder*)> on_disconnect_;
  base::OnceClosure on_context_saved_;
  ChromeMLCancelFn cancel_;
  base::OnceClosure on_complete_;
  base::WeakPtrFactory<ContextHolder> weak_ptr_factory_{this};
};

// Scores a batch of candidate strings sequentially on temporary clones of a
// `SessionImpl`'s underlying `SessionAccessor` without mutating the caller's
// session context.
class BatchScorer final {
 public:
  BatchScorer(SessionImpl& session_impl,
              std::vector<std::string> texts,
              base::OnceCallback<void(BatchScorer*)> on_done,
              base::OnceCallback<void(const std::optional<std::vector<float>>&)>
                  callback)
      : session_impl_(session_impl),
        texts_(std::move(texts)),
        on_done_(std::move(on_done)),
        callback_(std::move(callback)) {
    scores_.reserve(texts_.size());
  }

  BatchScorer(const BatchScorer&) = delete;
  BatchScorer& operator=(const BatchScorer&) = delete;
  ~BatchScorer() = default;

  void Start() { ScoreNextToken(); }

 private:
  void ScoreNextToken() {
    const size_t index = scores_.size();
    if (index == texts_.size()) {
      auto callback = std::move(callback_);
      auto scores = std::move(scores_);
      std::move(on_done_).Run(this);
      std::move(callback).Run(std::move(scores));
      return;
    }
    active_clone_ = session_impl_->CloneAccessor(base::PassKey<BatchScorer>());
    // Use `ScopedClosureRunner` so dropping the `Score()` callback without
    // invoking it resolves the batch with `nullopt` instead of stalling the
    // model queue.
    base::ScopedClosureRunner on_dropped(base::BindPostTaskToCurrentDefault(
        base::BindOnce(&BatchScorer::OnScoreCallbackDropped,
                       weak_ptr_factory_.GetWeakPtr())));
    auto on_scored = base::BindOnce(&BatchScorer::OnTokenScored,
                                    weak_ptr_factory_.GetWeakPtr());
    active_clone_->Score(
        texts_[index],
        ConvertCallbackToFn(base::BindOnce(
            [](base::ScopedClosureRunner on_dropped,
               base::OnceCallback<void(float)> on_scored, float score) {
              std::ignore = on_dropped.Release();
              std::move(on_scored).Run(score);
            },
            std::move(on_dropped), std::move(on_scored))));
  }

  void OnScoreCallbackDropped() {
    active_clone_.reset();
    auto callback = std::move(callback_);
    std::move(on_done_).Run(this);
    std::move(callback).Run(std::nullopt);
  }

  void OnTokenScored(float score) {
    // Destroy `active_clone_` before cloning the next candidate so at most one
    // temporary candidate clone is live at a time.
    active_clone_.reset();
    scores_.push_back(score);
    ScoreNextToken();
  }

  const raw_ref<SessionImpl> session_impl_;
  SessionAccessor::Ptr active_clone_{nullptr,
                                     base::OnTaskRunnerDeleter(nullptr)};
  std::vector<std::string> texts_;
  std::vector<float> scores_;
  base::OnceCallback<void(BatchScorer*)> on_done_;
  base::OnceCallback<void(const std::optional<std::vector<float>>&)> callback_;
  base::WeakPtrFactory<BatchScorer> weak_ptr_factory_{this};
};

BackendImpl::BackendImpl(const ml::ChromeML* chrome_ml)
    : BackendImpl(chrome_ml, base::BindRepeating(&ml::QueryDeviceInfo)) {}

BackendImpl::BackendImpl(const ml::ChromeML* chrome_ml,
                         QueryDeviceInfoFn query_device_info_fn)
    : chrome_ml_(chrome_ml),
      query_device_info_fn_(std::move(query_device_info_fn)) {}

base::expected<void, on_device_model::ServiceDisconnectReason>
BackendImpl::CanCreate() {
  if (!chrome_ml_) {
    return base::unexpected(
        on_device_model::ServiceDisconnectReason::kFailedToLoadLibrary);
  }
  ml::DeviceInfo device_info =
      query_device_info_fn_.Run(*chrome_ml_, /*log_histogram=*/false);
  if (!on_device_model::IsCpuCapable() &&
      device_info.gpu_blocked_reason != GpuBlockedReason::kNotBlocked) {
    ml::LogGpuBlocked(device_info.gpu_blocked_reason);
    switch (device_info.gpu_blocked_reason) {
      case GpuBlockedReason::kBlocklisted:
        return base::unexpected(
            on_device_model::ServiceDisconnectReason::kGpuBlocked);
      case GpuBlockedReason::kBlocklistedForCpuAdapter:
        return base::unexpected(
            on_device_model::ServiceDisconnectReason::kGpuBlockedCpuAdapter);
      case GpuBlockedReason::kGpuConfigError:
        return base::unexpected(
            on_device_model::ServiceDisconnectReason::kGpuConfigError);
      case GpuBlockedReason::kNotBlocked:
        NOTREACHED();
    }
  }
  return base::ok();
}

on_device_model::Capabilities BackendImpl::GetCapabilities(
    on_device_model::ModelFile model_file) {
  TRACE_EVENT("optimization_guide", "BackendImpl::GetCapabilities");
  on_device_model::Capabilities result;
  PlatformFile platform_file;
  if (model_file.IsFile()) {
    platform_file = model_file.file().TakePlatformFile();
  } else {
    base::File file(model_file.path(),
                    base::File::FLAG_OPEN | base::File::FLAG_READ);
    platform_file = file.TakePlatformFile();
  }
  ChromeMLCapabilities capabilities;
  if (!chrome_ml_->GetCapabilities(platform_file, capabilities)) {
    return result;
  }

  if (capabilities.image_input) {
    result.Put(on_device_model::CapabilityFlags::kImageInput);
  }
  if (capabilities.audio_input) {
    result.Put(on_device_model::CapabilityFlags::kAudioInput);
  }
  return result;
}

base::expected<std::unique_ptr<on_device_model::BackendModel>,
               on_device_model::mojom::LoadModelResult>
BackendImpl::CreateWithResult(on_device_model::mojom::LoadModelParamsPtr params,
                              base::OnceClosure on_complete) {
  return OnDeviceModelExecutor::CreateWithResult(*chrome_ml_, std::move(params),
                                                 std::move(on_complete));
}

std::pair<on_device_model::mojom::DevicePerformanceInfoPtr,
          on_device_model::mojom::DeviceInfoPtr>
BackendImpl::GetDeviceAndPerformanceInfo() {
  return ml::GetDeviceAndPerformanceInfo(
      *chrome_ml_,
      query_device_info_fn_.Run(*chrome_ml_, /*log_histogram=*/true));
}

BackendImpl::~BackendImpl() = default;

SessionImpl::SessionImpl(OnDeviceModelExecutor& executor,
                         SessionAccessor::Ptr session,
                         uint32_t max_tokens,
                         std::optional<uint32_t> adaptation_id)
    : executor_(executor),
      session_(std::move(session)),
      max_tokens_(max_tokens),
      adaptation_id_(adaptation_id) {}
SessionImpl::~SessionImpl() = default;

void SessionImpl::Append(
    on_device_model::mojom::AppendOptionsPtr options,
    mojo::PendingRemote<on_device_model::mojom::ContextClient> client,
    mojo::ReportBadMessageCallback bad_message_callback,
    base::OnceClosure on_complete) {
  TRACE_EVENT("optimization_guide", "SessionImpl::Append");
  std::optional<std::string> model_response_prefix =
      GetModelResponsePrefix(options->input->pieces);
  // Scan input pieces for tool declarations and responses. While tool responses
  // are pending, every appended ToolResponse must uniquely match a pending
  // (call_id, name) entry; when none are pending, ToolResponse pieces remain
  // allowed for caller-supplied history and overflow replay. Commit updates
  // only once the append completes so failed or cancelled appends don't leave
  // session state out of sync with the model.
  std::vector<std::string> declared_tool_names;
  absl::flat_hash_set<std::string> matched_tool_call_ids;
  for (const auto& piece : options->input->pieces) {
    if (piece->is_tool_declaration()) {
      const std::string& name = piece->get_tool_declaration()->name;
      if (!name.empty()) {
        declared_tool_names.push_back(name);
      }
    } else if (piece->is_tool_response() && !pending_tool_calls_.empty()) {
      const auto& response = piece->get_tool_response();
      auto it = pending_tool_calls_.find(response->call_id);
      if (it == pending_tool_calls_.end() || it->second != response->name ||
          !matched_tool_call_ids.insert(response->call_id).second) {
        TRACE_EVENT("optimization_guide",
                    "SessionImpl::Append rejected: unexpected tool response");
        // Close `client` without calling OnComplete() rather than reporting a
        // bad message, since the browser forwards caller-supplied metadata.
        client.reset();
        std::move(on_complete).Run();
        return;
      }
    }
  }
  auto on_context_saved = base::BindOnce(
      [](SessionImpl* self, std::optional<std::string> prefix,
         std::vector<std::string> declared_tool_names,
         absl::flat_hash_set<std::string> matched_tool_call_ids) {
        self->model_response_prefix_ = std::move(prefix);
        for (auto& name : declared_tool_names) {
          self->declared_tool_names_.insert(std::move(name));
        }
        for (const auto& call_id : matched_tool_call_ids) {
          CHECK_EQ(self->pending_tool_calls_.erase(call_id), size_t{1});
        }
      },
      base::Unretained(this), std::move(model_response_prefix),
      std::move(declared_tool_names), std::move(matched_tool_call_ids));
  auto context_holder = std::make_unique<ContextHolder>(
      std::move(client),
      base::BindOnce(&SessionImpl::RemoveContext, base::Unretained(this)),
      std::move(on_context_saved), std::move(on_complete));
  if (options->max_tokens == 0 || options->max_tokens > max_tokens_) {
    options->max_tokens = max_tokens_;
  }

  ChromeMLContextSavedFn context_saved_fn =
      context_holder->CreateContextSavedFn();

  TRACE_EVENT_BEGIN("optimization_guide", "Prefill",
                    context_holder->perfetto_id());
  *context_holder->GetCancelFn() =
      session_->Append(context_holder->perfetto_id(), std::move(options),
                       std::move(bad_message_callback), context_saved_fn,
                       context_holder->CreateAppendFailedCallback());

  context_holders_.insert(std::move(context_holder));
}

void SessionImpl::Generate(
    on_device_model::mojom::GenerateOptionsPtr options,
    mojo::PendingRemote<on_device_model::mojom::StreamingResponder> response,
    base::OnceClosure on_complete) {
  TRACE_EVENT("optimization_guide", "SessionImpl::Generate");
  // Reject generation if tool responses are still expected.
  // The responder pipe is dropped, signaling the error to the client.
  if (!pending_tool_calls_.empty()) {
    TRACE_EVENT("optimization_guide",
                "SessionImpl::Generate rejected: awaiting tool responses");
    std::move(on_complete).Run();
    return;
  }
  auto cloned = session_->Clone();
  auto cloned_raw = cloned.get();  // For Generate after std::move

  responder_ = std::make_unique<Responder>(
      this, std::move(response), std::move(on_complete), std::move(cloned),
      options->add_output_tokens_to_context);

  TRACE_EVENT_BEGIN("optimization_guide", "Decode", responder_->perfetto_id());
  TRACE_EVENT_BEGIN("optimization_guide", "TTFT", responder_->perfetto_id());
  ChromeMLExecutionOutputFn output_fn = responder_->CreateOutputFn();

  *responder_->GetCancelFn() = cloned_raw->Generate(
      responder_->perfetto_id(), std::move(options),
      executor_->GetConstraintFactory(), model_response_prefix_, output_fn);
}

void SessionImpl::SizeInTokens(
    on_device_model::mojom::InputPtr input,
    mojo::ReportBadMessageCallback bad_message_callback,
    base::OnceCallback<void(uint32_t)> callback) {
  TRACE_EVENT("optimization_guide", "SessionImpl::SizeInTokens");
  session_->SizeInTokens(std::move(input), std::move(bad_message_callback),
                         ConvertCallbackToFn(std::move(callback)));
}

void SessionImpl::Score(const std::string& text,
                        base::OnceCallback<void(float)> callback) {
  TRACE_EVENT("optimization_guide", "SessionImpl::Score");
  session_->Score(text, ConvertCallbackToFn(std::move(callback)));
}

void SessionImpl::ScoreTokens(
    std::vector<std::string> texts,
    base::OnceCallback<void(const std::optional<std::vector<float>>&)>
        callback) {
  TRACE_EVENT("optimization_guide", "SessionImpl::ScoreTokens");
  CHECK(!texts.empty());
  auto scorer = std::make_unique<BatchScorer>(
      *this, std::move(texts),
      base::BindOnce(&SessionImpl::RemoveBatchScorer, base::Unretained(this)),
      std::move(callback));
  BatchScorer* scorer_ptr = scorer.get();
  batch_scorers_.insert(std::move(scorer));
  scorer_ptr->Start();
}

void SessionImpl::GetProbabilitiesBlocking(
    const std::string& input,
    base::OnceCallback<void(const std::vector<float>&)> callback) {
  TRACE_EVENT("optimization_guide", "SessionImpl::GetProbabilitiesBlocking");
  session_->GetProbabilitiesBlocking(input,
                                     ConvertCallbackToFn(std::move(callback)));
}

void SessionImpl::AsrStream(
    odmm::AsrStreamOptionsPtr options,
    mojo::PendingRemote<odmm::AsrStreamResponder> responder) {
  TRACE_EVENT("optimization_guide", "SessionImpl::AsrStream");
  asr_responder_.reset();
  auto cloned = session_->Clone();
  auto cloned_raw = cloned.get();  // For CreateAsrStream after std::move
  asr_responder_ = std::make_unique<AsrStreamResponder>(std::move(responder),
                                                        std::move(cloned));
  ChromeMLASRStreamOutputFn output_fn = asr_responder_->CreateOutputFn();
  cloned_raw->CreateAsrStream(std::move(options), output_fn,
                              base::BindOnce(&AsrStreamResponder::OnCreateDone,
                                             asr_responder_->AsWeakPtr()));
}

void SessionImpl::AsrAddAudioChunk(odmm::AudioDataPtr data) {
  TRACE_EVENT("optimization_guide.debug", "SessionImpl::AsrAddAudioChunk");
  if (!asr_responder_) {
    return;
  }
  asr_responder_->AddAudioChunk(std::move(data));
}

void SessionImpl::AsrEndStream() {
  TRACE_EVENT("optimization_guide", "SessionImpl::AsrEndStream");
  if (asr_responder_) {
    asr_responder_->EndStream();
  }
}

void SessionImpl::Hint(on_device_model::mojom::HintOptionsPtr options) {
  TRACE_EVENT("optimization_guide", "SessionImpl::Hint");
  session_->Hint(std::move(options), executor_->GetConstraintFactory());
}

std::unique_ptr<on_device_model::BackendSession> SessionImpl::Clone() {
  TRACE_EVENT("optimization_guide", "SessionImpl::Clone");
  auto clone = std::make_unique<SessionImpl>(*executor_, session_->Clone(),
                                             max_tokens_, adaptation_id_);
  clone->declared_tool_names_ = declared_tool_names_;
  clone->pending_tool_calls_ = pending_tool_calls_;
  return clone;
}

void SessionImpl::ReplaceSession(SessionAccessor::Ptr new_session,
                                 base::PassKey<Responder> /*pass_key*/) {
  session_ = std::move(new_session);
}

SessionAccessor::Ptr SessionImpl::CloneAccessor(
    base::PassKey<BatchScorer> /*pass_key*/) {
  return session_->Clone();
}

void SessionImpl::RemoveContext(ContextHolder* context) {
  TRACE_EVENT("optimization_guide", "SessionImpl::RemoveContext");
  std::erase_if(context_holders_, base::MatchesUniquePtr(context));
}

void SessionImpl::RemoveBatchScorer(BatchScorer* scorer) {
  TRACE_EVENT("optimization_guide", "SessionImpl::RemoveBatchScorer");
  std::erase_if(batch_scorers_, base::MatchesUniquePtr(scorer));
}

void DestroyModel(const ChromeML* chrome_ml, ChromeMLModel model) {
  TRACE_EVENT("optimization_guide", "DestroyModel");
  chrome_ml->DestroyModel(model);
}

OnDeviceModelExecutor::OnDeviceModelExecutor(
    base::PassKey<OnDeviceModelExecutor>,
    const ChromeML& chrome_ml)
    : chrome_ml_(chrome_ml),
      model_task_runner_(base::ThreadPool::CreateSequencedTaskRunner(
          {base::MayBlock(), base::WithBaseSyncPrimitives()})),
      constraint_factory_(
          ConstraintFactory::Create(*chrome_ml_, model_task_runner_)) {}

OnDeviceModelExecutor::~OnDeviceModelExecutor() {
  TRACE_EVENT("optimization_guide",
              "OnDeviceModelExecutor::~OnDeviceModelExecutor");
  // Destroy the postprocessor model alongside the base model rather than when
  // its `OnDeviceModel` receiver disconnects, ensuring all active sessions and
  // ASR streams are destroyed before the postprocessor model.
  if (postprocessor_model_ != 0) {
    model_task_runner_->PostTask(
        FROM_HERE,
        base::BindOnce(&DestroyModel, &chrome_ml_.get(), postprocessor_model_));
  }
  if (model_ != 0) {
    model_task_runner_->PostTask(
        FROM_HERE, base::BindOnce(&DestroyModel, &chrome_ml_.get(), model_));
  }
}

// static
base::expected<std::unique_ptr<OnDeviceModelExecutor>, LoadModelResult>
OnDeviceModelExecutor::CreateWithResult(
    const ChromeML& chrome_ml,
    on_device_model::mojom::LoadModelParamsPtr params,
    base::OnceClosure on_complete) {
  TRACE_EVENT("optimization_guide", "OnDeviceModelExecutor::CreateWithResult");
  auto executor = std::make_unique<OnDeviceModelExecutor>(
      base::PassKey<OnDeviceModelExecutor>(), chrome_ml);
  auto load_model_result =
      executor->Init(std::move(params), std::move(on_complete));
  if (load_model_result == LoadModelResult::kSuccess) {
    return base::ok<std::unique_ptr<OnDeviceModelExecutor>>(
        std::move(executor));
  }
  return base::unexpected(load_model_result);
}

std::unique_ptr<on_device_model::BackendSession>
OnDeviceModelExecutor::CreateSession(
    const ScopedAdaptation* adaptation,
    bool has_post_processor,
    on_device_model::mojom::SessionParamsPtr params) {
  TRACE_EVENT("optimization_guide", "OnDeviceModelExecutor::CreateSession");
  std::optional<uint32_t> adaptation_id;
  on_device_model::mojom::LoadAdaptationParamsPtr adaptation_params;
  if (adaptation) {
    adaptation_id = adaptation->adaptation_id();
    auto it = adaptation_params_.find(*adaptation_id);
    CHECK(it != adaptation_params_.end());
    adaptation_params = it->second->Clone();
  }
  ChromeMLModel postprocessor_model =
      has_post_processor ? postprocessor_model_ : 0;
  auto session = SessionAccessor::Create(
      *chrome_ml_, model_task_runner_, model_, std::move(params),
      std::move(adaptation_params), adaptation_id, postprocessor_model);
  return std::make_unique<SessionImpl>(*this, std::move(session),
                                       max_tokens_ - kReserveTokensForSafety,
                                       adaptation_id);
}

std::unique_ptr<OnDeviceModelExecutor::ScopedAdaptation>
OnDeviceModelExecutor::LoadAdaptation(
    on_device_model::mojom::LoadAdaptationParamsPtr params) {
  TRACE_EVENT("optimization_guide", "OnDeviceModelExecutor::LoadAdaptation");
  adaptation_params_.insert({next_adaptation_id_, std::move(params)});
  return std::make_unique<ScopedAdaptation>(weak_ptr_factory_.GetWeakPtr(),
                                            next_adaptation_id_++);
}

void OnDeviceModelExecutor::UnloadAdaptation(uint32_t adaptation_id) {
  TRACE_EVENT("optimization_guide", "OnDeviceModelExecutor::UnloadAdaptation");
  adaptation_params_.erase(adaptation_id);
}

LoadModelResult OnDeviceModelExecutor::LoadPostProcessor(
    on_device_model::mojom::LoadPostProcessorParamsPtr params) {
  TRACE_EVENT("optimization_guide", "OnDeviceModelExecutor::LoadPostProcessor");
  if (!params || !params->weights.IsValid()) {
    LOG(ERROR) << "Invalid LoadPostProcessorParams.";
    return LoadModelResult::kFailedToLoadLibrary;
  }
  if (postprocessor_model_ != 0) {
    return LoadModelResult::kSuccess;
  }
  ChromeMLModelData data;
  data.weights_file = params->weights.TakePlatformFile();
  data.cache_file = params->cache.IsValid() ? params->cache.TakePlatformFile()
                                            : base::kInvalidPlatformFile;
  ChromeMLModelDescriptor descriptor = {
      .backend_type = ml::ModelBackendType::kCpuBackend,
      .model_data = &data,
      .max_tokens = params->max_tokens,
  };
  base::HangWatcher::InvalidateActiveExpectations();
  postprocessor_model_ = chrome_ml_->SessionCreateModel(
      &descriptor, reinterpret_cast<uintptr_t>(this),
      OnDeviceModelExecutor::Schedule);
  if (postprocessor_model_ == 0) {
    LOG(ERROR) << "SessionCreateModel for postprocessor failed.";
    return LoadModelResult::kFailedToLoadLibrary;
  }
  return LoadModelResult::kSuccess;
}

LoadModelResult OnDeviceModelExecutor::Init(
    on_device_model::mojom::LoadModelParamsPtr params,
    base::OnceClosure on_complete) {
  TRACE_EVENT("optimization_guide", "OnDeviceModelExecutor::Init");
  ml::DeviceInfo device_info =
      ml::QueryDeviceInfo(*chrome_ml_, /*log_histogram=*/false);
  if (params->backend_type == ml::ModelBackendType::kGpuBackend &&
      device_info.gpu_blocked_reason != GpuBlockedReason::kNotBlocked) {
    LOG(ERROR) << "GPU blocked for on-device model. Reason: "
               << static_cast<int>(device_info.gpu_blocked_reason);
    return LoadModelResult::kGpuBlocked;
  }
  on_device_model::ModelAssets assets = std::move(params->assets);

  max_tokens_ = std::max(params->max_tokens, kReserveTokensForSafety);

  ChromeMLModelData data;
  std::string weights_path_str;
  std::string sp_model_path_str = assets.sp_model_path.AsUTF8Unsafe();
  // Prefer to load the model from a file descriptor if possible.
  if (assets.weights.IsFile()) {
    data.weights_file = assets.weights.file().TakePlatformFile();
  } else {
    weights_path_str = assets.weights.path().AsUTF8Unsafe();
    data.model_path = weights_path_str.data();
    data.sentencepiece_model_path = sp_model_path_str.data();
  }
  // TODO(crbug.com/461547475): Determine whether weight caches should be used
  // for GPU or just CPU only (right now GPU weight cache is behind a flag).
  const bool enable_speculative_decoding = base::FeatureList::IsEnabled(
      on_device_model::features::kOnDeviceModelSpeculativeDecoding);
  bool enable_cache_file =
      params->backend_type == ml::ModelBackendType::kCpuBackend ||
      base::FeatureList::IsEnabled(
          on_device_model::features::kOnDeviceModelGpuWeightCache);
  data.cache_file = enable_cache_file && assets.cache.IsValid()
                        ? assets.cache.TakePlatformFile()
                        : base::kInvalidPlatformFile;
  if (enable_speculative_decoding && enable_cache_file &&
      assets.mtp_drafter_cache.IsValid()) {
    data.mtp_drafter_cache_file = assets.mtp_drafter_cache.TakePlatformFile();
  }
  if (assets.encoder_cache.IsValid()) {
    data.encoder_cache_file = assets.encoder_cache.TakePlatformFile();
  }
  if (assets.adapter_cache.IsValid()) {
    data.adapter_cache_file = assets.adapter_cache.TakePlatformFile();
  }
  // TODO(crbug.com/461547475): GPU cache is experimental for now, remove
  // once feature flag is no longer needed.
  const bool enable_program_cache =
      base::FeatureList::IsEnabled(
          on_device_model::features::kOnDeviceModelGpuProgramCache) &&
      params->backend_type == ml::ModelBackendType::kGpuBackend;
  if (enable_program_cache && assets.program_cache.IsValid()) {
    data.program_cache_file = assets.program_cache.TakePlatformFile();
  }
  if (enable_speculative_decoding && enable_program_cache &&
      assets.mtp_drafter_program_cache.IsValid()) {
    data.mtp_drafter_program_cache_file =
        assets.mtp_drafter_program_cache.TakePlatformFile();
  }
  ChromeMLModelDescriptor descriptor = {
      .backend_type = params->backend_type,
      .model_data = &data,
      .max_tokens = max_tokens_,
      .temperature = 0.0f,
      .top_k = on_device_model::features::GetOnDeviceModelMaxTopK(),
      .adaptation_ranks = params->adaptation_ranks.data(),
      .adaptation_ranks_size = params->adaptation_ranks.size(),
      .prefer_texture_weights = kPreferTextureWeights.Get(),
      .enable_host_mapped_pointer = kEnableHostMappedPointer.Get(),
      .use_low_power = kUseLowPower.Get(),
      .allow_fp16 = kAllowFp16.Get(),
      .use_gpu_ir_model = kUseGpuIrModel.Get(),
      .performance_hint = params->performance_hint,
      .vram_mb = params->vram_mb,
      .audio_cpu_num_threads = GetAudioCpuNumThreads(),
  };

  // `SessionCreateModel` may take a long time to load the model. Deactivate
  // hang watcher so it doesn't report it as a hang.
  base::HangWatcher::InvalidateActiveExpectations();
  model_ = chrome_ml_->SessionCreateModel(&descriptor,
                                          reinterpret_cast<uintptr_t>(this),
                                          OnDeviceModelExecutor::Schedule);
  model_task_runner_->PostTask(FROM_HERE, std::move(on_complete));
  if (model_ == 0) {
    LOG(ERROR) << "SessionCreateModel failed.";
    return LoadModelResult::kFailedToLoadLibrary;
  }
  return LoadModelResult::kSuccess;
}

// static
void OnDeviceModelExecutor::Schedule(uintptr_t context,
                                     std::function<void()>* fn) {
  TRACE_EVENT("optimization_guide", "OnDeviceModelExecutor::Schedule");
  base::ThreadPool::PostTask(
      FROM_HERE, {base::TaskPriority::USER_BLOCKING, base::MayBlock()},
      base::BindOnce([](std::function<void()> fn) { fn(); }, std::move(*fn)));
}

}  // namespace ml
