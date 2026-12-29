// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/webcodecs/decoder_template.h"

#include <limits>
#include <optional>
#include <utility>
#include <vector>

#include "base/atomic_sequence_num.h"
#include "base/check.h"
#include "base/check_op.h"
#include "base/logging.h"
#include "base/memory/scoped_refptr.h"
#include "base/metrics/histogram_functions.h"
#include "base/no_destructor.h"
#include "base/task/bind_post_task.h"
#include "base/task/single_thread_task_runner.h"
#include "base/trace_event/trace_event.h"
#include "media/base/decoder_status.h"
#include "media/base/media_util.h"
#include "media/media_buildflags.h"
#include "media/video/gpu_video_accelerator_factories.h"
#include "third_party/blink/public/platform/platform.h"
#include "third_party/blink/public/platform/task_type.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise_resolver.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_audio_data_output_callback.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_audio_decoder_config.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_audio_decoder_init.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_encoded_audio_chunk.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_encoded_video_chunk.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_video_decoder_config.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_video_decoder_init.h"
#include "third_party/blink/renderer/core/dom/dom_exception.h"
#include "third_party/blink/renderer/core/dom/events/event.h"
#include "third_party/blink/renderer/core/execution_context/agent.h"
#include "third_party/blink/renderer/core/execution_context/execution_context.h"
#include "third_party/blink/renderer/core/probe/core_probes.h"
#include "third_party/blink/renderer/modules/webcodecs/audio_data.h"
#include "third_party/blink/renderer/modules/webcodecs/audio_decoder.h"
#include "third_party/blink/renderer/modules/webcodecs/codec_state_helper.h"
#include "third_party/blink/renderer/modules/webcodecs/gpu_factories_retriever.h"
#include "third_party/blink/renderer/modules/webcodecs/video_decoder.h"
#include "third_party/blink/renderer/modules/webcodecs/video_frame.h"
#include "third_party/blink/renderer/platform/bindings/exception_code.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/bindings/script_state.h"
#include "third_party/blink/renderer/platform/heap/cross_thread_handle.h"
#include "third_party/blink/renderer/platform/scheduler/public/thread_scheduler.h"
#include "third_party/blink/renderer/platform/wtf/cross_thread_functional.h"
#include "third_party/blink/renderer/platform/wtf/functional.h"
#include "third_party/perfetto/include/perfetto/tracing/track.h"

namespace blink {

namespace {
constexpr const char kCategory[] = "media";

base::AtomicSequenceNumber g_sequence_num_for_counters;
}  // namespace

// static
template <typename Traits>
const CodecTraceNames* DecoderTemplate<Traits>::GetTraceNames() {
  static const base::NoDestructor<CodecTraceNames> trace_names(
      Traits::GetName());
  return trace_names.get();
}

template <typename Traits>
DecoderTemplate<Traits>::DecoderTemplate(ScriptState* script_state,
                                         const InitType* init,
                                         ExceptionState& exception_state)
    : ActiveScriptWrappable<DecoderTemplate<Traits>>({}),
      ReclaimableCodec(ReclaimableCodec::CodecType::kDecoder,
                       ExecutionContext::From(script_state)),
      script_state_(script_state),
      state_(V8CodecState::Enum::kUnconfigured),
      trace_counter_id_(g_sequence_num_for_counters.GetNext()) {
  DVLOG(1) << __func__;
  DCHECK(init->hasOutput());
  DCHECK(init->hasError());

  ExecutionContext* context = GetExecutionContext();
  CHECK(context);
  CHECK(!context->IsContextDestroyed());

  main_thread_task_runner_ =
      context->GetTaskRunner(TaskType::kInternalMediaRealTime);

  logger_ = std::make_unique<CodecLogger<media::DecoderStatus>>(
      context, main_thread_task_runner_);

  logger_->SendPlayerNameInformation(*context, Traits::GetName());

  logger_->log()->SetProperty<media::MediaLogProperty::kFrameUrl>(
      context->Url().GetString().Ascii());

  output_cb_ = init->output();
  error_cb_ = init->error();
}

template <typename Traits>
DecoderTemplate<Traits>::~DecoderTemplate() {
  DVLOG(1) << __func__;
  base::UmaHistogramSparse(
      StrCat({"Blink.WebCodecs.", Traits::GetName(), ".FinalStatus"}).Ascii(),
      static_cast<int>(logger_->status_code()));
}

template <typename Traits>
uint32_t DecoderTemplate<Traits>::decodeQueueSize() {
  return num_pending_decodes_;
}

template <typename Traits>
bool DecoderTemplate<Traits>::IsClosed() {
  return state_ == V8CodecState::Enum::kClosed;
}

template <typename Traits>
HardwarePreference DecoderTemplate<Traits>::GetHardwarePreference(
    const ConfigType&) {
  return HardwarePreference::kNoPreference;
}

template <typename Traits>
bool DecoderTemplate<Traits>::GetLowDelayPreference(const ConfigType&) {
  return false;
}

template <typename Traits>
void DecoderTemplate<Traits>::SetHardwarePreference(HardwarePreference) {}

template <typename Traits>
void DecoderTemplate<Traits>::OnActiveConfigChanged(const MediaConfigType&) {}

template <typename Traits>
void DecoderTemplate<Traits>::OnReset() {}

template <typename Traits>
void DecoderTemplate<Traits>::configure(const ConfigType* config,
                                        ExceptionState& exception_state) {
  DVLOG(1) << __func__;
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (ThrowIfCodecStateClosed(state_, "decode", exception_state))
    return;

  String js_error_message;
  if (!IsValidConfig(*config, &js_error_message)) {
    exception_state.ThrowTypeError(js_error_message);
    return;
  }

  std::optional<MediaConfigType> media_config =
      MakeMediaConfig(*config, &js_error_message);

  // Audio/VideoDecoder don't yet support encryption.
  if (media_config && media_config->is_encrypted()) {
    js_error_message = "Encrypted content is not supported";
    media_config = std::nullopt;
  }

  MarkCodecActive();

  state_ = V8CodecState(V8CodecState::Enum::kConfigured);
  require_key_frame_ = true;

  Request* request = MakeGarbageCollected<Request>();
  request->type = Request::Type::kConfigure;
  if (media_config.has_value()) {
    request->media_config = std::make_unique<MediaConfigType>(*media_config);
  } else {
    request->js_error_message = js_error_message;
  }
  request->reset_generation = reset_generation_;
  request->hw_pref = GetHardwarePreference(*config);
  request->low_delay = GetLowDelayPreference(*config);
  requests_.push_back(request);
  ProcessRequests();
}

template <typename Traits>
void DecoderTemplate<Traits>::decode(const InputType* chunk,
                                     ExceptionState& exception_state) {
  DVLOG(3) << __func__;
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (ThrowIfCodecStateClosed(state_, "decode", exception_state))
    return;

  if (ThrowIfCodecStateUnconfigured(state_, "decode", exception_state))
    return;

  Request* request = MakeGarbageCollected<Request>();
  request->type = Request::Type::kDecode;
  request->reset_generation = reset_generation_;

  auto status_or_buffer = MakeInput(*chunk, require_key_frame_);
  if (status_or_buffer.has_value()) {
    request->decoder_buffer = std::move(status_or_buffer).value();
    require_key_frame_ = false;
  } else {
    request->status = std::move(status_or_buffer).error();
    if (request->status == media::DecoderStatus::Codes::kKeyFrameRequired) {
      exception_state.ThrowDOMException(DOMExceptionCode::kDataError,
                                        String(request->status.message()));
      return;
    }
  }
  MarkCodecActive();

  requests_.push_back(request);
  ++num_pending_decodes_;
  ProcessRequests();
}

template <typename Traits>
ScriptPromise<IDLUndefined> DecoderTemplate<Traits>::flush(
    ScriptState* script_state,
    ExceptionState& exception_state) {
  DVLOG(3) << __func__;
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (ThrowIfCodecStateClosed(state_, "flush", exception_state))
    return EmptyPromise();

  if (ThrowIfCodecStateUnconfigured(state_, "flush", exception_state))
    return EmptyPromise();

  MarkCodecActive();

  require_key_frame_ = true;

  Request* request = MakeGarbageCollected<Request>();
  request->type = Request::Type::kFlush;
  auto* resolver =
      MakeGarbageCollected<ScriptPromiseResolver<IDLUndefined>>(script_state);
  request->resolver = resolver;
  request->reset_generation = reset_generation_;
  requests_.push_back(request);
  ProcessRequests();
  return resolver->Promise();
}

template <typename Traits>
void DecoderTemplate<Traits>::reset(ExceptionState& exception_state) {
  DVLOG(3) << __func__;
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (ThrowIfCodecStateClosed(state_, "reset", exception_state))
    return;

  MarkCodecActive();

  if (state_ == V8CodecState::Enum::kUnconfigured) {
    return;
  }

  ResetAlgorithm(MakeGarbageCollected<DOMException>(
      DOMExceptionCode::kAbortError, "Aborted due to reset()"));

  Request* request = MakeGarbageCollected<Request>();
  request->type = Request::Type::kReset;
  request->reset_generation = reset_generation_;
  requests_.push_back(request);
  ProcessRequests();
}

template <typename Traits>
void DecoderTemplate<Traits>::close(ExceptionState& exception_state) {
  DVLOG(3) << __func__;
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (ThrowIfCodecStateClosed(state_, "close", exception_state))
    return;

  Shutdown();
}

template <typename Traits>
void DecoderTemplate<Traits>::ProcessRequests() {
  DVLOG(3) << __func__;
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  DCHECK(!IsClosed());
  while (!pending_request_ && !has_pending_error_ && !requests_.empty()) {
    Request* request = requests_.front();

    TraceQueueSizes();

    CHECK_EQ(request->reset_generation, reset_generation_);
    requests_.pop_front();
    bool was_processed;
    switch (request->type) {
      case Request::Type::kConfigure:
        was_processed = ProcessConfigureRequest(request);
        break;
      case Request::Type::kDecode:
        was_processed = ProcessDecodeRequest(request);
        break;
      case Request::Type::kFlush:
        was_processed = ProcessFlushRequest(request);
        break;
      case Request::Type::kReset:
        was_processed = ProcessResetRequest(request);
        break;
    }
    if (!was_processed) {
      requests_.push_front(request);
      return;
    }
  }

  TraceQueueSizes();
}

template <typename Traits>
bool DecoderTemplate<Traits>::ProcessConfigureRequest(Request* request) {
  DVLOG(3) << __func__;
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  DCHECK(!IsClosed());
  DCHECK(!pending_request_);
  DCHECK_EQ(request->type, Request::Type::kConfigure);

  if (decoder_ &&
      pending_decodes_.size() + 1 >
          static_cast<size_t>(Traits::GetMaxDecodeRequests(*decoder_))) {
    // Try again after OnDecodeDone().
    return false;
  }

  if (!request->media_config) {
    if (decoder_ && active_config_) {
      // Flush any in-flight or buffered outputs from the previous
      // configuration before reporting NotSupportedError in OnFlushDone().
      // Omit next_config so the EOS cannot be elided.
      pending_request_ = request;
      pending_request_->StartTracing();
      decoder_->Decode(
          media::DecoderBuffer::CreateEOSBuffer(),
          BindOnce(&DecoderTemplate::OnFlushDone, WrapWeakPersistent(this)));
      return true;
    }

    QueueShutdown(MakeGarbageCollected<DOMException>(
        DOMExceptionCode::kNotSupportedError, request->js_error_message));
    return true;
  }

  // TODO(sandersd): Record this configuration as pending but don't apply it
  // until there is a decode request.
  pending_request_ = request;
  pending_request_->StartTracing();

  if (gpu_factories_.has_value()) {
    ContinueConfigureWithGpuFactories(request, gpu_factories_.value());
  } else if (Traits::kNeedsGpuFactories) {
    // `RetrieveGpuFactoriesWithKnownDecoderSupport()` may reply via
    // `SequencedTaskRunner::GetCurrentDefault()` or on the media thread, which
    // are not paused or frozen with the ExecutionContext. Bind explicitly to
    // `main_thread_task_runner_`.
    RetrieveGpuFactoriesWithKnownDecoderSupport(
        blink::OutputCB(base::BindPostTask(
            main_thread_task_runner_,
            ConvertToBaseOnceCallback(CrossThreadBindOnce(
                &DecoderTemplate<Traits>::ContinueConfigureWithGpuFactories,
                MakeUnwrappingCrossThreadHandle(this),
                MakeUnwrappingCrossThreadHandle(request))))));
  } else {
    ContinueConfigureWithGpuFactories(request, nullptr);
  }
  return true;
}

template <typename Traits>
void DecoderTemplate<Traits>::ContinueConfigureWithGpuFactories(
    Request* request,
    media::GpuVideoAcceleratorFactories* gpu_factories) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  DCHECK(request);
  DCHECK_EQ(request->type, Request::Type::kConfigure);

  if (IsClosed()) {
    return;
  }

  gpu_factories_ = gpu_factories;

  if (IsRequestAborted(request)) {
    DCHECK_EQ(request, pending_request_);
    pending_request_.Release()->EndTracing();
    ProcessRequests();
    return;
  }

  if (!decoder_) {
    decoder_ = Traits::CreateDecoder(*ExecutionContext::From(script_state_),
                                     gpu_factories_.value(), logger_->log());
    if (!decoder_) {
      pending_request_.Release()->EndTracing();
      QueueShutdown(MakeOperationError(
          "Internal error: Could not create decoder.",
          media::DecoderStatus::Codes::kFailedToCreateDecoder));
      return;
    }

    SetHardwarePreference(request->hw_pref.value());
    // Processing continues in OnInitializeDone().
    Traits::InitializeDecoder(
        *decoder_, request->low_delay.value(), *request->media_config,
        BindOnce(&DecoderTemplate::OnInitializeDone, WrapWeakPersistent(this)),
        blink::BindRepeating(&DecoderTemplate::OnOutput,
                             WrapWeakPersistent(this), reset_generation_));
    return;
  }

  // configure() generates an implicit config change per the WebCodecs spec. On
  // some platforms, providing the next config may allow the decoder to elide
  // costly reinitialization work.
  auto eos_buffer =
      media::DecoderBuffer::CreateEOSBuffer(*request->media_config);

  // Processing continues in OnFlushDone().
  decoder_->Decode(
      std::move(eos_buffer),
      BindOnce(&DecoderTemplate::OnFlushDone, WrapWeakPersistent(this)));
}

template <typename Traits>
bool DecoderTemplate<Traits>::ProcessDecodeRequest(Request* request) {
  DVLOG(3) << __func__;
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  DCHECK_EQ(state_, V8CodecState::Enum::kConfigured);
  DCHECK(!pending_request_);
  DCHECK_EQ(request->type, Request::Type::kDecode);
  DCHECK_GT(num_pending_decodes_, 0u);

  if (!decoder_) {
    QueueShutdown(
        MakeEncodingError("Decoding error: no decoder found.",
                          media::DecoderStatus::Codes::kNotInitialized));
    return false;
  }

  if (pending_decodes_.size() + 1 >
      static_cast<size_t>(Traits::GetMaxDecodeRequests(*decoder_))) {
    // Try again after OnDecodeDone().
    return false;
  }

  // The request may be invalid, if so report that now.
  if (!request->decoder_buffer || request->decoder_buffer->empty()) {
    if (request->status.is_ok()) {
      QueueShutdown(MakeEncodingError("Null or empty decoder buffer.",
                                      media::DecoderStatus::Codes::kFailed));
    } else {
      QueueShutdown(MakeEncodingError("Decoder error.", request->status));
    }

    return false;
  }

  // Submit for decoding.
  //
  // |pending_decode_id_| must not be 0 nor max because it HashMap reserves
  // these values for "emtpy" and "deleted".
  while (++pending_decode_id_ == 0 ||
         pending_decode_id_ == std::numeric_limits<uint32_t>::max() ||
         pending_decodes_.Contains(pending_decode_id_))
    ;
  pending_decodes_.Set(pending_decode_id_, request);
  --num_pending_decodes_;
  ScheduleDequeueEvent();

  if (media::MediaTraceIsEnabled()) {
    request->decode_trace = std::make_unique<media::ScopedDecodeTrace>(
        GetTraceNames()->decode.c_str(), *request->decoder_buffer);
  }

  decoder_->Decode(std::move(request->decoder_buffer),
                   BindOnce(&DecoderTemplate::OnDecodeDone,
                            WrapWeakPersistent(this), pending_decode_id_));
  return true;
}

template <typename Traits>
bool DecoderTemplate<Traits>::ProcessFlushRequest(Request* request) {
  DVLOG(3) << __func__;
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  DCHECK(!IsClosed());
  DCHECK(!pending_request_);
  DCHECK_EQ(request->type, Request::Type::kFlush);
  DCHECK_EQ(state_, V8CodecState::Enum::kConfigured);

  // flush() can only be called when state = "configured", in which case we
  // should always have a decoder.
  DCHECK(decoder_);

  if (pending_decodes_.size() + 1 >
      static_cast<size_t>(Traits::GetMaxDecodeRequests(*decoder_))) {
    // Try again after OnDecodeDone().
    return false;
  }

  // Processing continues in OnFlushDone().
  pending_request_ = request;
  pending_request_->StartTracing();

  decoder_->Decode(
      media::DecoderBuffer::CreateEOSBuffer(),
      BindOnce(&DecoderTemplate::OnFlushDone, WrapWeakPersistent(this)));
  return true;
}

template <typename Traits>
bool DecoderTemplate<Traits>::ProcessResetRequest(Request* request) {
  DVLOG(3) << __func__;
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  DCHECK(!IsClosed());
  DCHECK(!pending_request_);
  DCHECK_EQ(request->type, Request::Type::kReset);
  DCHECK_GT(reset_generation_, 0u);

  if (DiscardDecoderIfNeeded()) {
    return true;
  }

  // Signal [[codec implementation]] to cease producing output for the previous
  // configuration.
  if (decoder_) {
    pending_request_ = request;
    pending_request_->StartTracing();

    // Processing continues in OnResetDone().
    decoder_->Reset(
        BindOnce(&DecoderTemplate::OnResetDone, WrapWeakPersistent(this)));
  }

  return true;
}

template <typename Traits>
bool DecoderTemplate<Traits>::DiscardDecoderIfNeeded() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!should_discard_decoder_ || !pending_decodes_.empty()) {
    return false;
  }

  should_discard_decoder_ = false;
  if (!decoder_) {
    return false;
  }

  ReleaseCodecPressure();
  ThreadScheduler::Current()->CleanupTaskRunner()->DeleteSoon(
      FROM_HERE, std::move(decoder_));
  return true;
}

template <typename Traits>
void DecoderTemplate<Traits>::QueueShutdown(DOMException* exception) {
  DVLOG(3) << __func__;
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (has_pending_error_) {
    return;
  }
  has_pending_error_ = true;
  main_thread_task_runner_->PostTask(
      FROM_HERE,
      BindOnce(&DecoderTemplate<Traits>::Shutdown, WrapWeakPersistent(this),
               WrapPersistent(exception), reset_generation_));
}

template <typename Traits>
void DecoderTemplate<Traits>::Shutdown(
    DOMException* exception,
    std::optional<uint32_t> reset_generation) {
  DVLOG(3) << __func__;
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (IsClosed() || (reset_generation.has_value() &&
                     *reset_generation != reset_generation_)) {
    return;
  }

  TRACE_EVENT1(kCategory, GetTraceNames()->shutdown.c_str(), "has_exception",
               !!exception);

  DOMException* abort_reason =
      exception ? exception
                : MakeGarbageCollected<DOMException>(
                      DOMExceptionCode::kAbortError, "Aborted due to close()");
  ResetAlgorithm(abort_reason);
  if (pending_request_) {
    pending_request_.Release()->EndTracing(/*shutting_down=*/true);
  }
  ReleaseCodecPressure();

  // Store the error callback so that we can use it after clearing state.
  V8WebCodecsErrorCallback* error_cb = error_cb_.Get();

  // Prevent any new public API calls during teardown.
  // This should make it safe to call into JS synchronously.
  state_ = V8CodecState(V8CodecState::Enum::kClosed);

  // Prevent any late callbacks running.
  output_cb_.Release();
  error_cb_.Release();

  // Prevent any further logging from being reported.
  logger_->log()->OnWebMediaPlayerDestroyed();
  logger_->Neuter();

  // Clear decoding and JS-visible queue state. Use DeleteSoon() to avoid
  // deleting decoder_ when its callback (e.g. OnDecodeDone()) may be below us
  // in the stack.
  should_discard_decoder_ = false;
  if (decoder_) {
    ThreadScheduler::Current()->CleanupTaskRunner()->DeleteSoon(
        FROM_HERE, std::move(decoder_));
  }

  DCHECK(!pending_request_);

  if (TRACE_EVENT_CATEGORY_ENABLED(kCategory)) {
    for (auto& pending_decode : pending_decodes_)
      pending_decode.value->decode_trace.reset();
  }

  pending_decodes_.clear();
  DCHECK_EQ(num_pending_decodes_, 0u);

  if (exception) {
    error_cb->InvokeAndReportException(nullptr, exception);
  }
}

template <typename Traits>
void DecoderTemplate<Traits>::ResetAlgorithm(DOMException* abort_reason) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  state_ = V8CodecState(V8CodecState::Enum::kUnconfigured);

  // Increment reset counter so older in-flight requests and any queued
  // `Shutdown()` task are ignored.
  reset_generation_++;
  has_pending_error_ = false;

  // Any previous pending decode is discarded below. Reset the count
  // immediately to report the correct value in `decodeQueueSize()`.
  if (num_pending_decodes_ > 0) {
    num_pending_decodes_ = 0;
    ScheduleDequeueEvent();
  }

  // Reject any pending flush promises and discard queued requests immediately.
  if (pending_request_ && pending_request_->resolver) {
    pending_request_->resolver.Release()->Reject(abort_reason);
  }
  while (!requests_.empty()) {
    Request* req = requests_.TakeFirst();
    if (req->resolver) {
      req->resolver.Release()->Reject(abort_reason);
    }
  }

  // Since configure is always required after reset we can drop any cached
  // configuration.
  active_config_.reset();
  active_preference_.reset();
  OnReset();
  TraceQueueSizes();
}

template <typename Traits>
void DecoderTemplate<Traits>::OnFlushDone(media::DecoderStatus status) {
  DVLOG(3) << __func__;
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (IsClosed())
    return;

  DCHECK(pending_request_);
  DCHECK(pending_request_->type == Request::Type::kConfigure ||
         pending_request_->type == Request::Type::kFlush);

  const bool did_elide_eos =
      status.code() ==
      media::DecoderStatus::Codes::kElidedEndOfStreamForConfigChange;
  const bool is_flush_error = !status.is_ok() && !did_elide_eos;

  // If `reset()` has been called during the `configure()` or `flush()`, ignore
  // the result (suppressing errors and skipping reinitialization) and mark the
  // decoder for discard if the flush failed.
  if (IsRequestAborted(pending_request_)) {
    if (is_flush_error &&
        status.code() != media::DecoderStatus::Codes::kAborted) {
      should_discard_decoder_ = true;
    }
    pending_request_.Release()->EndTracing();
    ProcessRequests();
    return;
  }

  if (is_flush_error) {
    Shutdown(MakeEncodingError("Error during flush.", status));
    return;
  }

  const bool is_flush = pending_request_->type == Request::Type::kFlush;
  if (is_flush) {
    DCHECK(!did_elide_eos);
  } else if (!pending_request_->media_config) {
    DCHECK(!did_elide_eos);
    String js_error_message = pending_request_->js_error_message;
    pending_request_.Release()->EndTracing(/*shutting_down=*/true);
    QueueShutdown(MakeGarbageCollected<DOMException>(
        DOMExceptionCode::kNotSupportedError, js_error_message));
    return;
  } else {
    SetHardwarePreference(pending_request_->hw_pref.value());

    // Skip reinitialization if the codec supports it and the new config has the
    // same hardware preference.
    if (did_elide_eos && active_preference_ == pending_request_->hw_pref) {
      OnInitializeDone(media::OkStatus());
      return;
    }
  }

  // Processing continues in OnInitializeDone().
  Traits::InitializeDecoder(
      *decoder_, is_flush ? low_delay_ : pending_request_->low_delay.value(),
      is_flush ? *active_config_ : *pending_request_->media_config,
      BindOnce(&DecoderTemplate::OnInitializeDone, WrapWeakPersistent(this)),
      blink::BindRepeating(&DecoderTemplate::OnOutput, WrapWeakPersistent(this),
                           reset_generation_));
}

template <typename Traits>
void DecoderTemplate<Traits>::OnInitializeDone(media::DecoderStatus status) {
  DVLOG(3) << __func__;
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (IsClosed())
    return;

  DCHECK(pending_request_);
  DCHECK(pending_request_->type == Request::Type::kConfigure ||
         pending_request_->type == Request::Type::kFlush);

  if (IsRequestAborted(pending_request_)) {
    should_discard_decoder_ = true;
    pending_request_.Release()->EndTracing();
    ProcessRequests();
    return;
  }

  const bool is_flush = pending_request_->type == Request::Type::kFlush;
  if (!status.is_ok()) {
    if (status.code() == media::DecoderStatus::Codes::kTooManyDecoders) {
      Shutdown(MakeGarbageCollected<DOMException>(
          DOMExceptionCode::kQuotaExceededError,
          is_flush
              ? "Unexpectedly ran out of decoders during initialize after "
                "flush. Close all pending frames and try again."
              : "Decoder initialization failed, too many decoders in use."));
      return;
    }

    std::string error_message;
    if (is_flush) {
      error_message = "Error during initialize after flush.";
    } else if (status.code() ==
               media::DecoderStatus::Codes::kUnsupportedConfig) {
      error_message =
          "Unsupported configuration. Check isConfigSupported() and "
          "separately verify the description (if required) prior to calling "
          "configure().";
    } else {
      error_message = "Decoder initialization error.";
    }
    Shutdown(MakeOperationError(error_message, status));
    return;
  }

  if (is_flush) {
    pending_request_->resolver.Release()->Resolve();
  } else {
    Traits::UpdateDecoderLog(*decoder_, *pending_request_->media_config,
                             logger_->log());

    if (decoder_->IsPlatformDecoder()) {
      ApplyCodecPressure();
    } else {
      ReleaseCodecPressure();
    }

    low_delay_ = pending_request_->low_delay.value();
    active_config_ = std::move(pending_request_->media_config);
    active_preference_ = pending_request_->hw_pref.value();
    OnActiveConfigChanged(*active_config_);
  }

  pending_request_.Release()->EndTracing();
  ProcessRequests();
}

template <typename Traits>
void DecoderTemplate<Traits>::OnDecodeDone(uint32_t id,
                                           media::DecoderStatus status) {
  DVLOG(3) << __func__;
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (IsClosed())
    return;

  bool was_aborted = false;
  auto it = pending_decodes_.find(id);
  if (it != pending_decodes_.end()) {
    was_aborted = IsRequestAborted(it->value);
    if (it->value->decode_trace) {
      it->value->decode_trace->EndTrace(status);
    }
    pending_decodes_.erase(it);
  }

  const bool is_decode_error =
      !status.is_ok() && status.code() != media::DecoderStatus::Codes::kAborted;
  if (is_decode_error && !was_aborted) {
    Shutdown(MakeEncodingError("Decoding error.", std::move(status)));
    return;
  }

  // An aborted decode that failed may leave the underlying decoder in a broken
  // state, so discard it on reset instead of closing the WebCodecs decoder.
  if (is_decode_error) {
    should_discard_decoder_ = true;
  }

  ProcessRequests();
}

template <typename Traits>
void DecoderTemplate<Traits>::OnResetDone() {
  DVLOG(3) << __func__;
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (IsClosed())
    return;

  DCHECK(pending_request_);
  DCHECK_EQ(pending_request_->type, Request::Type::kReset);

  pending_request_.Release()->EndTracing();

  DiscardDecoderIfNeeded();

  ProcessRequests();
}

template <typename Traits>
void DecoderTemplate<Traits>::OnOutput(uint32_t reset_generation,
                                       scoped_refptr<MediaOutputType> output) {
  DVLOG(3) << __func__;
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  // Suppress outputs belonging to an earlier reset_generation.
  if (reset_generation != reset_generation_)
    return;

  if (state_.AsEnum() != V8CodecState::Enum::kConfigured)
    return;

  auto* context = GetExecutionContext();
  if (!context)
    return;

  auto output_or_error = MakeOutput(std::move(output), context);

  if (!output_or_error.has_value()) {
    Shutdown(MakeEncodingError("Error creating output from decoded data",
                               std::move(output_or_error).error()));
    return;
  }

  OutputType* blink_output = std::move(output_or_error).value();

  {
    TRACE_EVENT(kCategory,
                perfetto::StaticString(GetTraceNames()->output.c_str()),
                "timestamp", blink_output->timestamp());
    output_cb_->InvokeAndReportException(nullptr, blink_output);
  }

  MarkCodecActive();
}

template <typename Traits>
void DecoderTemplate<Traits>::TraceQueueSizes() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  TRACE_COUNTER_ID2(kCategory, GetTraceNames()->requests_counter.c_str(),
                    trace_counter_id_, "decodes", num_pending_decodes_, "other",
                    requests_.size() - num_pending_decodes_);
}

template <typename Traits>
void DecoderTemplate<Traits>::DispatchDequeueEvent(Event* event) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  probe::AsyncTask async_task(GetExecutionContext(),
                              event->async_task_context());
  dequeue_event_pending_ = false;
  DispatchEvent(*event);
}

template <typename Traits>
void DecoderTemplate<Traits>::ScheduleDequeueEvent() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (dequeue_event_pending_)
    return;
  dequeue_event_pending_ = true;

  Event* event = Event::Create(event_type_names::kDequeue);
  event->SetTarget(this);
  event->async_task_context()->Schedule(GetExecutionContext(), event->type());

  main_thread_task_runner_->PostTask(
      FROM_HERE, BindOnce(&DecoderTemplate<Traits>::DispatchDequeueEvent,
                          WrapWeakPersistent(this), WrapPersistent(event)));
}

template <typename Traits>
ExecutionContext* DecoderTemplate<Traits>::GetExecutionContext() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return ExecutionContextLifecycleObserver::GetExecutionContext();
}

template <typename Traits>
void DecoderTemplate<Traits>::ContextDestroyed() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // Deallocate resources and suppress late callbacks from media thread.
  Shutdown();
}

template <typename Traits>
void DecoderTemplate<Traits>::Trace(Visitor* visitor) const {
  visitor->Trace(script_state_);
  visitor->Trace(output_cb_);
  visitor->Trace(error_cb_);
  visitor->Trace(requests_);
  visitor->Trace(pending_request_);
  visitor->Trace(pending_decodes_);
  EventTarget::Trace(visitor);
  ExecutionContextLifecycleObserver::Trace(visitor);
  ReclaimableCodec::Trace(visitor);
}

template <typename Traits>
void DecoderTemplate<Traits>::OnCodecReclaimed(DOMException* exception) {
  TRACE_EVENT0(kCategory, GetTraceNames()->reclaimed.c_str());
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  DCHECK(is_applying_codec_pressure());

  if (state_.AsEnum() == V8CodecState::Enum::kUnconfigured) {
    decoder_.reset();

    // This codec isn't holding on to any resources, and doesn't need to be
    // reclaimed.
    ReleaseCodecPressure();
    return;
  }

  DCHECK_EQ(state_.AsEnum(), V8CodecState::Enum::kConfigured);
  Shutdown(exception);
}

template <typename Traits>
bool DecoderTemplate<Traits>::HasPendingActivity() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return pending_request_ || !requests_.empty() || has_pending_error_;
}

template <typename Traits>
bool DecoderTemplate<Traits>::IsRequestAborted(const Request* request) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return request->reset_generation != reset_generation_;
}

template <typename Traits>
void DecoderTemplate<Traits>::Request::Trace(Visitor* visitor) const {
  visitor->Trace(resolver);
}

template <typename Traits>
const char* DecoderTemplate<Traits>::Request::TraceNameFromType() {
  using RequestType = typename DecoderTemplate<Traits>::Request::Type;

  const CodecTraceNames* trace_names = DecoderTemplate<Traits>::GetTraceNames();

  switch (type) {
    case RequestType::kConfigure:
      return trace_names->configure.c_str();
    case RequestType::kDecode:
      return trace_names->decode.c_str();
    case RequestType::kFlush:
      return trace_names->flush.c_str();
    case RequestType::kReset:
      return trace_names->reset.c_str();
  }
  return "InvalidCodecTraceName";
}

template <typename Traits>
void DecoderTemplate<Traits>::Request::StartTracing() {
#if DCHECK_IS_ON()
  DCHECK(!is_tracing);
  is_tracing = true;
#endif
  TRACE_EVENT_BEGIN(kCategory, perfetto::StaticString(TraceNameFromType()),
                    perfetto::NamedTrack::FromPointer(
                        perfetto::StaticString(Traits::GetName()), this));
}

template <typename Traits>
void DecoderTemplate<Traits>::Request::EndTracing(bool shutting_down) {
#if DCHECK_IS_ON()
  DCHECK(is_tracing);
  is_tracing = false;
#endif
  TRACE_EVENT_END(kCategory,
                  perfetto::NamedTrack::FromPointer(
                      perfetto::StaticString(Traits::GetName()), this),
                  "completed", !shutting_down);
}

template <typename Traits>
DOMException* DecoderTemplate<Traits>::MakeOperationError(
    std::string error_msg,
    media::DecoderStatus status) {
  if (!decoder_ || decoder_->IsPlatformDecoder()) {
    return logger_->MakeOperationError(std::move(error_msg), std::move(status));
  }
  return logger_->MakeSoftwareCodecOperationError(std::move(error_msg),
                                                  std::move(status));
}

template <typename Traits>
DOMException* DecoderTemplate<Traits>::MakeEncodingError(
    std::string error_msg,
    media::DecoderStatus status) {
  if (!decoder_ || decoder_->IsPlatformDecoder()) {
    return logger_->MakeEncodingError(std::move(error_msg), std::move(status));
  }
  return logger_->MakeSoftwareCodecEncodingError(std::move(error_msg),
                                                 std::move(status));
}

template class DecoderTemplate<AudioDecoderTraits>;
template class DecoderTemplate<VideoDecoderTraits>;

}  // namespace blink
