// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/ai/model_execution_responder.h"

#include <optional>
#include <utility>

#include "base/functional/callback_helpers.h"
#include "base/metrics/histogram_functions.h"
#include "base/numerics/safe_conversions.h"
#include "base/task/single_thread_task_runner.h"
#include "base/time/time.h"
#include "third_party/blink/public/mojom/ai/ai_common.mojom-blink.h"
#include "third_party/blink/public/mojom/ai/model_streaming_responder.mojom-blink.h"
#include "third_party/blink/renderer/bindings/core/v8/script_value.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_microtasks_scope.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_language_model_message_content.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_language_model_tool_call.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_union_language_model_message_value.h"
#include "third_party/blink/renderer/core/dom/abort_signal.h"
#include "third_party/blink/renderer/core/execution_context/execution_context.h"
#include "third_party/blink/renderer/core/streams/miscellaneous_operations.h"
#include "third_party/blink/renderer/core/streams/readable_stream.h"
#include "third_party/blink/renderer/core/streams/readable_stream_default_controller.h"
#include "third_party/blink/renderer/core/streams/readable_stream_default_controller_with_script_scope.h"
#include "third_party/blink/renderer/core/streams/underlying_source_base.h"
#include "third_party/blink/renderer/modules/ai/ai_utils.h"
#include "third_party/blink/renderer/modules/ai/exception_helpers.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/bindings/script_state.h"
#include "third_party/blink/renderer/platform/context_lifecycle_observer.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/heap/persistent.h"
#include "third_party/blink/renderer/platform/heap/self_keep_alive.h"
#include "third_party/blink/renderer/platform/mojo/heap_mojo_receiver.h"
#include "third_party/blink/renderer/platform/wtf/functional.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"

namespace blink {

namespace {

void RecordCompletionMetrics(
    AIMetrics::AISessionType session_type,
    base::TimeTicks start_time,
    int response_callback_count,
    const mojom::blink::ModelExecutionContextInfoPtr& context_info) {
  base::UmaHistogramBoolean(
      AIMetrics::GetAISessionCrashedMetricName(session_type), false);

  base::TimeDelta duration = base::TimeTicks::Now() - start_time;
  base::UmaHistogramMediumTimes(
      AIMetrics::GetAISessionResponseCompleteTimeMetricName(session_type),
      duration);
  if (response_callback_count == 1) {
    base::UmaHistogramMediumTimes(
        AIMetrics::GetAISessionFirstResponseTimeMetricName(session_type),
        duration);
  }
  if (context_info) {
    base::UmaHistogramCounts1M(
        AIMetrics::GetAISessionContextTokensMetricName(session_type),
        base::saturated_cast<int>(context_info->current_tokens));
    if (context_info->response_tokens > 0) {
      base::UmaHistogramCounts1M(
          AIMetrics::GetAISessionResponseTokensMetricName(session_type),
          base::saturated_cast<int>(context_info->response_tokens));
    }
  }
}

}  // namespace

// Implementation of blink::mojom::blink::ModelStreamingResponder that
// handles the streaming output of the model execution, and returns the full
// result through a promise.
class Responder final : public GarbageCollected<Responder>,
                        public mojom::blink::ModelStreamingResponder,
                        public ContextLifecycleObserver {
 public:
  Responder(
      ScriptState* script_state,
      AbortSignal* signal,
      AIMetrics::AISessionType session_type,
      base::OnceCallback<void(const String&,
                              mojom::blink::ModelExecutionContextInfoPtr)>
          complete_callback,
      base::RepeatingCallback<void(Vector<mojom::blink::ToolCallPtr>)>
          tool_call_callback,
      base::RepeatingClosure overflow_callback,
      base::OnceCallback<void(DOMException* exception)> error_callback,
      base::OnceCallback<void()> abort_callback,
      bool is_ad_script_in_stack,
      std::unique_ptr<AIFirstChunkRecorder> first_chunk_recorder = nullptr)
      : script_state_(script_state),
        receiver_(this, ExecutionContext::From(script_state)),
        abort_signal_(signal),
        session_type_(session_type),
        complete_callback_(std::move(complete_callback)),
        tool_call_callback_(std::move(tool_call_callback)),
        overflow_callback_(overflow_callback),
        error_callback_(std::move(error_callback)),
        abort_callback_(std::move(abort_callback)),
        first_chunk_recorder_(std::move(first_chunk_recorder)),
        start_time_(base::TimeTicks::Now()),
        is_ad_script_in_stack_(is_ad_script_in_stack) {
    SetContextLifecycleNotifier(ExecutionContext::From(script_state));
    if (abort_signal_) {
      CHECK(!abort_signal_->aborted());
      abort_handle_ = abort_signal_->AddAlgorithm(
          BindOnce(&Responder::OnAborted, WrapWeakPersistent(this)));
    }
  }
  ~Responder() override = default;
  Responder(const Responder&) = delete;
  Responder& operator=(const Responder&) = delete;

  void Trace(Visitor* visitor) const override {
    ContextLifecycleObserver::Trace(visitor);
    visitor->Trace(script_state_);
    visitor->Trace(receiver_);
    visitor->Trace(abort_signal_);
    visitor->Trace(abort_handle_);
  }

  mojo::PendingRemote<blink::mojom::blink::ModelStreamingResponder>
  BindNewPipeAndPassRemote(
      scoped_refptr<base::SequencedTaskRunner> task_runner) {
    auto pending_remote = receiver_.BindNewPipeAndPassRemote(task_runner);
    receiver_.set_disconnect_handler(
        BindOnce(&Responder::OnConnectionError, WrapWeakPersistent(this)));
    return pending_remote;
  }

  // `mojom::blink::ModelStreamingResponder` implementation.
  void OnStreaming(const String& text) override {
    RecordResponseStatusMetrics(
        mojom::blink::ModelStreamingResponseStatus::kOngoing);
    response_callback_count_++;
    if (response_callback_count_ == 1) {
      base::UmaHistogramMediumTimes(
          AIMetrics::GetAISessionFirstResponseTimeMetricName(session_type_),
          base::TimeTicks::Now() - start_time_);
      if (first_chunk_recorder_) {
        first_chunk_recorder_->RecordFirstChunkSuccess();
      }
    }
    // Update the response with the latest value.
    response_ = StrCat({response_, text});
  }

  void OnStreamingThought(const String& text) override {
    // TODO(crbug.com/546151578): Return thoughts to script when requested.
  }

  void OnCompletion(
      mojom::blink::ModelExecutionContextInfoPtr context_info) override {
    RecordResponseStatusMetrics(
        mojom::blink::ModelStreamingResponseStatus::kComplete);
    response_callback_count_++;
    if (response_callback_count_ == 1 && first_chunk_recorder_) {
      first_chunk_recorder_->RecordFirstChunkSuccess();
    }

    RecordCompletionMetrics(session_type_, start_time_,
                            response_callback_count_, context_info);

    if (complete_callback_) {
      std::move(complete_callback_).Run(response_, std::move(context_info));
    }
    RecordResponseMetrics();
    Cleanup();
  }

  void OnError(mojom::blink::ModelStreamingResponseStatus status,
               mojom::blink::QuotaErrorInfoPtr quota_error_info) override {
    if (first_chunk_recorder_) {
      first_chunk_recorder_->RecordStreamingError(status);
    }
    RecordResponseStatusMetrics(status);
    response_callback_count_++;
    std::move(error_callback_)
        .Run(ConvertModelStreamingResponseErrorToDOMException(
            status, std::move(quota_error_info)));
    RecordResponseMetrics();
    Cleanup();
  }

  void OnContextOverflow() override {
    if (overflow_callback_) {
      overflow_callback_.Run();
    }
  }

  void OnToolCalls(Vector<mojom::blink::ToolCallPtr> tool_calls) override {
    RecordResponseStatusMetrics(
        mojom::blink::ModelStreamingResponseStatus::kOngoing);
    ++response_callback_count_;
    if (response_callback_count_ == 1) {
      base::UmaHistogramMediumTimes(
          AIMetrics::GetAISessionFirstResponseTimeMetricName(session_type_),
          base::TimeTicks::Now() - start_time_);
      if (first_chunk_recorder_) {
        first_chunk_recorder_->RecordFirstChunkSuccess();
      }
    }
    if (tool_call_callback_) {
      tool_call_callback_.Run(std::move(tool_calls));
    }
  }

  // ContextLifecycleObserver implementation.
  void ContextDestroyed() override { Cleanup(); }

  void OnExecutionDuration(base::TimeDelta execution_duration) override {
    ReportAiCpuTiming(ExecutionContext::From(script_state_),
                      is_ad_script_in_stack_, execution_duration);
  }

 private:
  void OnAborted() {
    if (!abort_callback_) {
      return;
    }
    if (first_chunk_recorder_) {
      first_chunk_recorder_->RecordFailure(
          AISessionFirstChunkResult::kAbortedOrContextDestroyed);
    }
    std::move(abort_callback_).Run();
    Cleanup();
  }

  void OnConnectionError() {
    base::UmaHistogramBoolean(
        AIMetrics::GetAISessionCrashedMetricName(session_type_), true);
    OnError(ModelStreamingResponseStatus::kErrorSessionDestroyed,
            /*quota_error_info=*/nullptr);
  }

  void RecordResponseStatusMetrics(
      mojom::blink::ModelStreamingResponseStatus status) {
    base::UmaHistogramEnumeration(
        AIMetrics::GetAISessionResponseStatusMetricName(session_type_), status);
  }

  void RecordResponseMetrics() {
    base::UmaHistogramCounts1M(
        AIMetrics::GetAISessionResponseSizeMetricName(session_type_),
        static_cast<int>(response_.length()));
    base::UmaHistogramCounts1M(
        AIMetrics::GetAISessionResponseCallbackCountMetricName(session_type_),
        response_callback_count_);
  }

  void Cleanup() {
    first_chunk_recorder_.reset();
    complete_callback_.Reset();
    error_callback_.Reset();
    abort_callback_.Reset();
    receiver_.reset();
    keep_alive_.Clear();
    if (abort_handle_) {
      abort_signal_->RemoveAlgorithm(abort_handle_);
      abort_handle_ = nullptr;
    }
  }

  Member<ScriptState> script_state_;
  String response_;
  int response_callback_count_ = 0;
  HeapMojoReceiver<blink::mojom::blink::ModelStreamingResponder, Responder>
      receiver_;
  SelfKeepAlive<Responder> keep_alive_{{}, this};
  Member<AbortSignal> abort_signal_;
  Member<AbortSignal::AlgorithmHandle> abort_handle_;
  const AIMetrics::AISessionType session_type_;
  // The callback invoked after the complete model response was received.
  base::OnceCallback<void(const String&,
                          mojom::blink::ModelExecutionContextInfoPtr)>
      complete_callback_;
  // The callback invoked when tool calls are received from the model.
  base::RepeatingCallback<void(Vector<mojom::blink::ToolCallPtr>)>
      tool_call_callback_;
  // A callback invoked anytime the model's token context window is exceeded.
  base::RepeatingClosure overflow_callback_;
  // Callback invoked on model error.
  base::OnceCallback<void(DOMException*)> error_callback_;
  // Callback invoked on AbortSignal abort.
  base::OnceCallback<void()> abort_callback_;
  std::unique_ptr<AIFirstChunkRecorder> first_chunk_recorder_;
  base::TimeTicks start_time_;
  const bool is_ad_script_in_stack_;
};

// Implementation of blink::mojom::blink::ModelStreamingResponder that
// handles the streaming output of the model execution, and returns the full
// result through a ReadableStream.
class StreamingResponder final
    : public UnderlyingSourceBase,
      public blink::mojom::blink::ModelStreamingResponder {
 public:
  StreamingResponder(
      ScriptState* script_state,
      AbortSignal* signal,
      AIMetrics::AISessionType session_type,
      base::OnceCallback<void(mojom::blink::ModelExecutionContextInfoPtr)>
          complete_callback,
      base::RepeatingClosure overflow_callback,
      bool is_ad_script_in_stack,
      std::unique_ptr<AIFirstChunkRecorder> first_chunk_recorder = nullptr)
      : UnderlyingSourceBase(script_state),
        script_state_(script_state),
        receiver_(this, ExecutionContext::From(script_state)),
        abort_signal_(signal),
        session_type_(session_type),
        complete_callback_(std::move(complete_callback)),
        overflow_callback_(overflow_callback),
        first_chunk_recorder_(std::move(first_chunk_recorder)),
        start_time_(base::TimeTicks::Now()),
        is_ad_script_in_stack_(is_ad_script_in_stack) {
    if (abort_signal_) {
      CHECK(!abort_signal_->aborted());
      abort_handle_ = abort_signal_->AddAlgorithm(
          BindOnce(&StreamingResponder::OnAborted, WrapWeakPersistent(this)));
    }
  }
  ~StreamingResponder() override = default;

  StreamingResponder(const StreamingResponder&) = delete;
  StreamingResponder& operator=(const StreamingResponder&) = delete;

  void Trace(Visitor* visitor) const override {
    UnderlyingSourceBase::Trace(visitor);
    visitor->Trace(script_state_);
    visitor->Trace(receiver_);
    visitor->Trace(abort_signal_);
    visitor->Trace(abort_handle_);
  }

  mojo::PendingRemote<blink::mojom::blink::ModelStreamingResponder>
  BindNewPipeAndPassRemote(
      scoped_refptr<base::SequencedTaskRunner> task_runner) {
    auto pending_remote = receiver_.BindNewPipeAndPassRemote(task_runner);
    receiver_.set_disconnect_handler(BindOnce(
        &StreamingResponder::OnConnectionError, WrapWeakPersistent(this)));
    return pending_remote;
  }

  ReadableStream* CreateReadableStream() {
    // Set the high water mark to 1 so the backpressure will be applied on every
    // enqueue.
    return ReadableStream::CreateWithCountQueueingStrategy(script_state_, this,
                                                           1);
  }

  // `UnderlyingSourceBase` implementation.
  ScriptPromise<IDLUndefined> Pull(ScriptState* script_state,
                                   ExceptionState& exception_state) override {
    return ToResolvedUndefinedPromise(script_state);
  }

  ScriptPromise<IDLUndefined> Cancel(ScriptState* script_state,
                                     ScriptValue reason,
                                     ExceptionState& exception_state) override {
    if (first_chunk_recorder_) {
      first_chunk_recorder_->RecordFailure(
          AISessionFirstChunkResult::kAbortedOrContextDestroyed);
      first_chunk_recorder_.reset();
    }
    return ToResolvedUndefinedPromise(script_state);
  }

  // `blink::mojom::blink::ModelStreamingResponder` implementation.
  void OnStreaming(const String& text) override {
    RecordResponseStatusMetrics(
        mojom::blink::ModelStreamingResponseStatus::kOngoing);
    // Update the response info and enqueue the latest response.
    response_callback_count_++;
    if (response_callback_count_ == 1) {
      base::UmaHistogramMediumTimes(
          AIMetrics::GetAISessionFirstResponseTimeMetricName(session_type_),
          base::TimeTicks::Now() - start_time_);
      if (first_chunk_recorder_) {
        first_chunk_recorder_->RecordFirstChunkSuccess();
      }
    }
    response_size_ += static_cast<int>(text.length());
    v8::HandleScope handle_scope(script_state_->GetIsolate());
    Controller()->Enqueue(V8String(script_state_->GetIsolate(), text));
  }

  void OnStreamingThought(const String& text) override {
    // TODO(crbug.com/546151578): Return thoughts to script when requested.
  }

  void OnCompletion(
      mojom::blink::ModelExecutionContextInfoPtr context_info) override {
    RecordResponseStatusMetrics(
        mojom::blink::ModelStreamingResponseStatus::kComplete);
    response_callback_count_++;
    if (response_callback_count_ == 1 && first_chunk_recorder_) {
      first_chunk_recorder_->RecordFirstChunkSuccess();
    }

    RecordCompletionMetrics(session_type_, start_time_,
                            response_callback_count_, context_info);

    Controller()->Close();
    if (context_info && complete_callback_) {
      std::move(complete_callback_).Run(std::move(context_info));
    }
    RecordResponseMetrics();
    Cleanup();
  }

  void OnError(ModelStreamingResponseStatus status,
               mojom::blink::QuotaErrorInfoPtr quota_error_info) override {
    if (first_chunk_recorder_) {
      first_chunk_recorder_->RecordStreamingError(status);
    }
    RecordResponseStatusMetrics(status);
    response_callback_count_++;
    Controller()->Error(ConvertModelStreamingResponseErrorToDOMException(
        status, std::move(quota_error_info)));
    RecordResponseMetrics();
    Cleanup();
  }

  void OnContextOverflow() override {
    if (overflow_callback_) {
      overflow_callback_.Run();
    }
  }

  void OnToolCalls(Vector<mojom::blink::ToolCallPtr> tool_calls) override {
    RecordResponseStatusMetrics(
        mojom::blink::ModelStreamingResponseStatus::kOngoing);
    ++response_callback_count_;
    if (response_callback_count_ == 1) {
      base::UmaHistogramMediumTimes(
          AIMetrics::GetAISessionFirstResponseTimeMetricName(session_type_),
          base::TimeTicks::Now() - start_time_);
    }

    // For `Tool Use` Open-loop: Stream tool call messages as structured data.
    // Each tool call becomes a separate chunk in the stream.
    ExceptionState exception_state(script_state_->GetIsolate());
    HeapVector<Member<LanguageModelMessageContent>> messages =
        ConvertMojoToolCallsToMessages(script_state_, tool_calls,
                                       exception_state);

    if (exception_state.HadException()) {
      if (first_chunk_recorder_) {
        first_chunk_recorder_->RecordFailure(
            AISessionFirstChunkResult::kErrorOther);
      }
      Controller()->Error(DOMException::Create(
          "Failed to convert tool call arguments",
          DOMException::GetErrorName(DOMExceptionCode::kDataError)));
      return;
    }

    if (response_callback_count_ == 1 && first_chunk_recorder_) {
      first_chunk_recorder_->RecordFirstChunkSuccess();
    }

    ScriptState::Scope scope(script_state_);
    for (const auto& message : messages) {
      v8::Local<v8::Value> message_v8 =
          ToV8Traits<LanguageModelMessageContent>::ToV8(script_state_, message);
      Controller()->Enqueue(message_v8);
    }
  }

  void ContextDestroyed() override {
    UnderlyingSourceBase::ContextDestroyed();
    Cleanup();
  }

  void OnExecutionDuration(base::TimeDelta execution_duration) override {
    ReportAiCpuTiming(ExecutionContext::From(script_state_),
                      is_ad_script_in_stack_, execution_duration);
  }

 private:
  void OnAborted() {
    if (!script_state_) {
      return;
    }
    if (first_chunk_recorder_) {
      first_chunk_recorder_->RecordFailure(
          AISessionFirstChunkResult::kAbortedOrContextDestroyed);
    }
    auto reason = abort_signal_->reason(script_state_);
    if (reason.IsEmpty()) {
      Controller()->Error(DOMException::Create(
          kExceptionMessageRequestAborted,
          DOMException::GetErrorName(DOMExceptionCode::kAbortError)));
    } else {
      Controller()->Error(reason.V8Value());
    }
    Cleanup();
  }

  void OnConnectionError() {
    base::UmaHistogramBoolean(
        AIMetrics::GetAISessionCrashedMetricName(session_type_), true);
    OnError(ModelStreamingResponseStatus::kErrorSessionDestroyed,
            /*quota_error_info=*/nullptr);
  }

  void RecordResponseStatusMetrics(
      mojom::blink::ModelStreamingResponseStatus status) {
    base::UmaHistogramEnumeration(
        AIMetrics::GetAISessionResponseStatusMetricName(session_type_), status);
  }

  void RecordResponseMetrics() {
    base::UmaHistogramCounts1M(
        AIMetrics::GetAISessionResponseSizeMetricName(session_type_),
        response_size_);
    base::UmaHistogramCounts1M(
        AIMetrics::GetAISessionResponseCallbackCountMetricName(session_type_),
        response_callback_count_);
  }

  void Cleanup() {
    first_chunk_recorder_.reset();
    script_state_ = nullptr;
    receiver_.reset();
    if (abort_handle_) {
      abort_signal_->RemoveAlgorithm(abort_handle_);
      abort_handle_ = nullptr;
    }
  }

  int response_size_ = 0;
  int response_callback_count_ = 0;
  Member<ScriptState> script_state_;
  HeapMojoReceiver<blink::mojom::blink::ModelStreamingResponder,
                   StreamingResponder>
      receiver_;
  Member<AbortSignal> abort_signal_;
  Member<AbortSignal::AlgorithmHandle> abort_handle_;
  const AIMetrics::AISessionType session_type_;
  // The callback will be invoked once when the responder receive the first
  // `kComplete`.
  base::OnceCallback<void(mojom::blink::ModelExecutionContextInfoPtr)>
      complete_callback_;
  base::RepeatingClosure overflow_callback_;
  std::unique_ptr<AIFirstChunkRecorder> first_chunk_recorder_;
  base::TimeTicks start_time_;
  const bool is_ad_script_in_stack_;
};

mojo::PendingRemote<blink::mojom::blink::ModelStreamingResponder>
CreateModelExecutionResponder(
    ScriptState* script_state,
    AbortSignal* signal,
    scoped_refptr<base::SequencedTaskRunner> task_runner,
    AIMetrics::AISessionType session_type,
    base::OnceCallback<void(const String&,
                            mojom::blink::ModelExecutionContextInfoPtr)>
        complete_callback,
    base::RepeatingCallback<void(Vector<mojom::blink::ToolCallPtr>)>
        tool_call_callback,
    base::RepeatingClosure overflow_callback,
    base::OnceCallback<void(DOMException*)> error_callback,
    base::OnceCallback<void()> abort_callback,
    bool is_ad_script_in_stack,
    std::unique_ptr<AIFirstChunkRecorder> first_chunk_recorder) {
  Responder* responder = MakeGarbageCollected<Responder>(
      script_state, signal, session_type, std::move(complete_callback),
      std::move(tool_call_callback), overflow_callback,
      std::move(error_callback), std::move(abort_callback),
      is_ad_script_in_stack, std::move(first_chunk_recorder));
  return responder->BindNewPipeAndPassRemote(task_runner);
}

std::tuple<ReadableStream*,
           mojo::PendingRemote<blink::mojom::blink::ModelStreamingResponder>>
CreateModelExecutionStreamingResponder(
    ScriptState* script_state,
    AbortSignal* signal,
    scoped_refptr<base::SequencedTaskRunner> task_runner,
    AIMetrics::AISessionType session_type,
    base::OnceCallback<void(mojom::blink::ModelExecutionContextInfoPtr)>
        complete_callback,
    base::RepeatingClosure overflow_callback,
    bool is_ad_script_in_stack,
    std::unique_ptr<AIFirstChunkRecorder> first_chunk_recorder) {
  StreamingResponder* streaming_responder =
      MakeGarbageCollected<StreamingResponder>(
          script_state, signal, session_type, std::move(complete_callback),
          overflow_callback, is_ad_script_in_stack,
          std::move(first_chunk_recorder));
  return std::make_tuple(
      streaming_responder->CreateReadableStream(),
      streaming_responder->BindNewPipeAndPassRemote(task_runner));
}

ReadableStream* CreateEmptyReadableStream(
    ScriptState* script_state,
    AIMetrics::AISessionType session_type) {
  StreamingResponder* streaming_responder =
      MakeGarbageCollected<StreamingResponder>(
          script_state, /*AbortSignal=*/nullptr, session_type,
          /*complete_callback=*/base::DoNothing(),
          /*overflow_callback=*/base::DoNothing(),
          /*is_ad_script_in_stack=*/false);
  ReadableStream* readable_stream = streaming_responder->CreateReadableStream();
  streaming_responder->OnCompletion(/*context_info=*/nullptr);
  return readable_stream;
}

ReadableStream* CreateErrorReadableStream(
    ScriptState* script_state,
    AIMetrics::AISessionType session_type,
    mojom::blink::ModelStreamingResponseStatus status,
    mojom::blink::QuotaErrorInfoPtr quota_error_info) {
  StreamingResponder* streaming_responder =
      MakeGarbageCollected<StreamingResponder>(
          script_state, /*signal=*/nullptr, session_type,
          /*complete_callback=*/base::DoNothing(),
          /*overflow_callback=*/base::DoNothing(),
          /*is_ad_script_in_stack=*/false);
  ReadableStream* readable_stream = streaming_responder->CreateReadableStream();
  streaming_responder->OnError(status, std::move(quota_error_info));
  return readable_stream;
}

ReadableStream* CreateErrorReadableStream(ScriptState* script_state,
                                          v8::Local<v8::Value> error) {
  V8DoNotRunMicrotasksScope microtasks_scope(script_state);
  ReadableStream* stream = ReadableStream::Create(
      script_state, CreateTrivialStartAlgorithm(),
      CreateTrivialStreamAlgorithm(), CreateTrivialStreamAlgorithm(),
      /*high_water_mark=*/0, CreateDefaultSizeAlgorithm(), ASSERT_NO_EXCEPTION);
  MakeGarbageCollected<ReadableStreamDefaultControllerWithScriptScope>(
      script_state,
      To<ReadableStreamDefaultController>(stream->GetController()))
      ->Error(error);
  return stream;
}

}  // namespace blink
