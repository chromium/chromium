// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/webaudio/audio_context.h"

#include <algorithm>
#include <atomic>
#include <tuple>

#include "base/check.h"
#include "base/check_op.h"
#include "base/functional/callback_helpers.h"
#include "base/metrics/histogram_functions.h"
#include "base/metrics/histogram_macros.h"
#include "base/strings/strcat.h"
#include "base/strings/to_string.h"
#include "base/trace_event/trace_event.h"
#include "build/build_config.h"
#include "media/audio/audio_device_description.h"
#include "media/base/output_device_info.h"
#include "services/metrics/public/cpp/ukm_builders.h"
#include "services/metrics/public/cpp/ukm_recorder.h"
#include "services/network/public/mojom/permissions_policy/permissions_policy_feature.mojom-blink.h"
#include "third_party/blink/public/common/associated_interfaces/associated_interface_provider.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/mediastream/media_devices.h"
#include "third_party/blink/public/mojom/frame/lifecycle.mojom-blink.h"
#include "third_party/blink/public/mojom/permissions/permission_status.mojom-blink.h"
#include "third_party/blink/public/platform/browser_interface_broker_proxy.h"
#include "third_party/blink/public/platform/modules/webrtc/webrtc_logging.h"
#include "third_party/blink/public/platform/web_audio_latency_hint.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise_resolver.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_audio_context_options.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_audio_timestamp.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_union_audiocontextlatencycategory_double.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_union_audiocontextrendersizecategory_unsignedlong.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_union_audiosinkinfo_string.h"
#include "third_party/blink/renderer/core/dom/events/event.h"
#include "third_party/blink/renderer/core/execution_context/execution_context.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/html/media/html_media_element.h"
#include "third_party/blink/renderer/core/inspector/console_message.h"
#include "third_party/blink/renderer/core/page/page.h"
#include "third_party/blink/renderer/core/probe/core_probes.h"
#include "third_party/blink/renderer/core/timing/dom_window_performance.h"
#include "third_party/blink/renderer/core/timing/window_performance.h"
#include "third_party/blink/renderer/modules/mediastream/media_stream.h"
#include "third_party/blink/renderer/modules/permissions/permission_utils.h"
#include "third_party/blink/renderer/modules/webaudio/audio_listener.h"
#include "third_party/blink/renderer/modules/webaudio/audio_playback_stats.h"
#include "third_party/blink/renderer/modules/webaudio/audio_sink_info.h"
#include "third_party/blink/renderer/modules/webaudio/audio_worklet.h"
#include "third_party/blink/renderer/modules/webaudio/media_element_audio_source_node.h"
#include "third_party/blink/renderer/modules/webaudio/media_stream_audio_destination_node.h"
#include "third_party/blink/renderer/modules/webaudio/media_stream_audio_source_node.h"
#include "third_party/blink/renderer/modules/webaudio/realtime_audio_destination_handler.h"
#include "third_party/blink/renderer/modules/webaudio/realtime_audio_destination_node.h"
#include "third_party/blink/renderer/platform/audio/audio_utilities.h"
#include "third_party/blink/renderer/platform/audio/vector_math.h"
#include "third_party/blink/renderer/platform/bindings/exception_messages.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_deque.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/heap/member.h"
#include "third_party/blink/renderer/platform/instrumentation/use_counter.h"
#include "third_party/blink/renderer/platform/media/player_id_generator.h"
#include "third_party/blink/renderer/platform/runtime_enabled_features.h"
#include "third_party/blink/renderer/platform/scheduler/public/post_cross_thread_task.h"
#include "third_party/blink/renderer/platform/wtf/cross_thread_functional.h"
#include "third_party/blink/renderer/platform/wtf/text/format.h"
#include "third_party/blink/renderer/platform/wtf/text/strcat.h"
#include "third_party/blink/renderer/platform/wtf/text/string_builder.h"

#if DEBUG_AUDIONODE_REFERENCES
#include <stdio.h>
#endif

namespace blink {

namespace {

// Number of AudioContexts still alive.  It's incremented when an
// AudioContext is created and decremented when the context is closed.
unsigned hardware_context_count = 0;

// A context ID that is incremented for each context that is created.
// This initializes the internal id for the context.
uint32_t context_id = 0;

// When the client does not have enough permission, the outputLatency property
// is quantized by 8ms to reduce the precision for privacy concerns.
constexpr double kOutputLatencyQuatizingFactor = 0.008;

// When the client has enough permission, the outputLatency property gets
// 1ms precision.
constexpr double kOutputLatencyMaxPrecisionFactor = 0.001;

// The threshold of continuous silence (in seconds) before the audio
// context is considered silent and the audibility change is reported.
constexpr double kSilenceThresholdSeconds = 2.0;

// Operations tracked in the WebAudio.AudioContext.Operation histogram.
enum class AudioContextOperation {
  kCreate,
  kClose,
  kDelete,
  kMaxValue = kDelete
};

// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
enum class AudioContextInterruptionType {
  kPlayAttemptWhileFrameHidden = 0,
  kFrameHiddenWhilePlaying = 1,
  kMaxValue = kFrameHiddenWhilePlaying
};

void RecordAudioContextOperation(AudioContextOperation operation) {
  base::UmaHistogramEnumeration("WebAudio.AudioContext.Operation", operation);
}

void RecordMediaPlaybackInterruptionType(AudioContextInterruptionType type) {
  base::UmaHistogramEnumeration(
      "WebAudio.AudioContext.MediaPlaybackWhileNotVisible.InterruptionType",
      type);
}

StringView LatencyCategoryToString(
    WebAudioLatencyHint::AudioContextLatencyCategory category) {
  switch (category) {
    case WebAudioLatencyHint::kCategoryInteractive:
      return "interactive";
    case WebAudioLatencyHint::kCategoryBalanced:
      return "balanced";
    case WebAudioLatencyHint::kCategoryPlayback:
      return "playback";
    case WebAudioLatencyHint::kCategoryExact:
      return "exact";
    case WebAudioLatencyHint::kLastValue:
      return "invalid";
    default:
      NOTREACHED();
  }
}

String GetAudioContextLogString(const WebAudioLatencyHint& latency_hint,
                                std::optional<float> sample_rate) {
  StringBuilder builder;
  builder.Append("({latency_hint=");
  builder.Append(LatencyCategoryToString(latency_hint.Category()));
  builder.Append('}');
  if (latency_hint.Category() == WebAudioLatencyHint::kCategoryExact) {
    FormatTo(builder, ", {{seconds={:.3f}}}", latency_hint.Seconds());
  }
  if (sample_rate.has_value()) {
    FormatTo(builder, ", {{sample_rate={:.0f}}}", sample_rate.value());
  }
  builder.Append(')');
  return builder.ReleaseString();
}

bool IsAudible(const AudioBus* rendered_data) {
  // Compute the energy in each channel and sum up the energy in each channel
  // for the total energy.
  float energy = 0;

  for (uint32_t k = 0; k < rendered_data->NumberOfChannels(); ++k) {
    base::span<const float> data = rendered_data->Channel(k)->Span();
    float channel_energy = vector_math::Vsvesq(data);
    energy += channel_energy;
  }

  return energy > 0;
}

const char* GetResumeErrorMessage(AudioContext::ResumeError error) {
  switch (error) {
    case AudioContext::ResumeError::kClosed:
      return "Cannot resume a closed AudioContext.";
    case AudioContext::ResumeError::kInterrupted:
      return "Cannot resume an interrupted AudioContext.";
  }
  NOTREACHED();
}

void RejectResolver(ScriptPromiseResolver<IDLUndefined>& resolver,
                    const String& message) {
  resolver.Reject(MakeGarbageCollected<DOMException>(
      DOMExceptionCode::kInvalidStateError, message));
}

}  // namespace

// Helper class that decides if the AudioPlaybackStats should be updated.
// It implements Privacy & Security mitigations as described here:
// https://wicg.github.io/audio-context-playout-stats/#mitigations
class AudioContext::StatsUpdateRestrictor {
 public:
  StatsUpdateRestrictor() : clock_(base::DefaultTickClock::GetInstance()) {}

  // Should only be called from the audio thread.
  bool IsVisibleOrHasPermission() const {
    return visible_.load(std::memory_order_relaxed) ||
           has_capture_permission_.load(std::memory_order_relaxed);
  }

  // Should only be called from the audio thread.
  bool CheckAndConsumeRateLimit() {
    constexpr base::TimeDelta kMinTimeBetweenStatUpdates = base::Seconds(1);
    base::TimeTicks now_time = clock_->NowTicks();
    if (now_time - last_update_time_ < kMinTimeBetweenStatUpdates) {
      return false;
    }

    last_update_time_ = now_time;
    return true;
  }

  void SetVisible(bool visible) {
    visible_.store(visible, std::memory_order_relaxed);
  }

  void SetCapturePermission(mojom::blink::PermissionStatus status) {
    has_capture_permission_.store(
        status == mojom::blink::PermissionStatus::GRANTED,
        std::memory_order_relaxed);
  }

  void SetClockForTesting(const base::TickClock* clock) { clock_ = clock; }

 private:
  // Only accessed on the audio thread.
  base::TimeTicks last_update_time_;
  raw_ptr<const base::TickClock> clock_;

  // `visible_` and `has_capture_permission_` are read on the audio thread and
  // set on the main thread, so they need to be atomic.
  std::atomic<bool> visible_ = false;
  std::atomic<bool> has_capture_permission_ = false;
};

AudioContext::SetSinkIdResolver::SetSinkIdResolver(
    ScriptState* script_state,
    AudioContext& audio_context,
    const V8UnionAudioSinkOptionsOrString& sink_id)
    : audio_context_(audio_context),
      resolver_(MakeGarbageCollected<ScriptPromiseResolver<IDLUndefined>>(
          script_state)) {
  DCHECK(IsMainThread());
  resolver_->SuppressDetachCheck();

  // Currently the only available AudioSinkOptions is a type of a silent sink,
  // which can be specified by an empty descriptor constructor.
  auto& frame_token = To<LocalDOMWindow>(audio_context_->GetExecutionContext())
                          ->GetLocalFrameToken();
  if (sink_id.GetContentType() ==
      V8UnionAudioSinkOptionsOrString::ContentType::kAudioSinkOptions) {
    sink_descriptor_ = WebAudioSinkDescriptor(frame_token);
  } else {
    sink_descriptor_ =
        WebAudioSinkDescriptor(sink_id.GetAsString(), frame_token);
  }

  TRACE_EVENT1("webaudio", "SetSinkIdResolver::SetSinkIdResolver",
               "sink_id (after setting sink_descriptor_)",
               audio_utilities::GetSinkIdForTracing(sink_descriptor_));
}

void AudioContext::SetSinkIdResolver::Trace(Visitor* visitor) const {
  visitor->Trace(audio_context_);
  visitor->Trace(resolver_);
}

void AudioContext::SetSinkIdResolver::Start() {
  TRACE_EVENT1("webaudio", "SetSinkIdResolver::Start", "sink_id",
               audio_utilities::GetSinkIdForTracing(sink_descriptor_));
  DCHECK(IsMainThread());

  if (is_started_ || !resolver_ || !resolver_->GetExecutionContext() ||
      !audio_context_ || audio_context_->IsContextCleared() ||
      audio_context_->PendingDeviceListUpdates() != 0 ||
      audio_context_->is_sink_change_event_pending_) {
    // No point in rejecting promise, as it will bail out upon detached
    // context anyway, or wait until pending updates / sinkchange finish.
    return;
  }
  is_started_ = true;

  // Refer to
  // https://webaudio.github.io/web-audio-api/#validating-sink-identifier for
  // sink_id/sink_descriptor validation steps.
  if (sink_descriptor_ == audio_context_->GetSinkDescriptor()) {
    OnSetSinkIdComplete(media::OutputDeviceStatus::OUTPUT_DEVICE_STATUS_OK);
  } else if (!audio_context_->IsValidSinkDescriptor(sink_descriptor_)) {
    OnSetSinkIdComplete(
        media::OutputDeviceStatus::OUTPUT_DEVICE_STATUS_ERROR_NOT_FOUND);
  } else {
    auto* audio_destination = audio_context_->destinationNode();
    // A sanity check to make sure we have valid audio_destination node from
    // `audio_context_`.
    if (!audio_destination) {
      OnSetSinkIdComplete(
          media::OutputDeviceStatus::OUTPUT_DEVICE_STATUS_ERROR_INTERNAL);
    } else {
      audio_context_->NotifySetSinkIdBegins();
      auto set_sink_id_completion_callback = blink::BindOnce(
          &SetSinkIdResolver::OnSetSinkIdComplete, WrapPersistent(this));
      auto set_sink_descriptor_callback = blink::BindOnce(
          &RealtimeAudioDestinationNode::SetSinkDescriptor,
          WrapWeakPersistent(
              static_cast<RealtimeAudioDestinationNode*>(audio_destination)),
          sink_descriptor_, std::move(set_sink_id_completion_callback));
      audio_context_->GetExecutionContext()
          ->GetTaskRunner(TaskType::kInternalMediaRealTime)
          ->PostTask(FROM_HERE, std::move(set_sink_descriptor_callback));
    }
  }
}

void AudioContext::SetSinkIdResolver::Resolve() {
  DCHECK(IsMainThread());
  DCHECK(resolver_);
  resolver_.Release()->Resolve();
}

void AudioContext::SetSinkIdResolver::RejectWithDOMException(
    DOMExceptionCode code,
    const String& message) {
  DCHECK(IsMainThread());
  DCHECK(resolver_);
  resolver_->RejectWithDOMException(code, message);
  resolver_ = nullptr;
}

void AudioContext::SetSinkIdResolver::Detach() {
  DCHECK(IsMainThread());
  if (resolver_) {
    resolver_->SuppressDetachCheck();
    resolver_ = nullptr;
  }
}

ScriptPromise<IDLUndefined> AudioContext::SetSinkIdResolver::GetPromise()
    const {
  DCHECK(IsMainThread());
  DCHECK(resolver_);
  return resolver_->Promise();
}

void AudioContext::SetSinkIdResolver::HandleOutputDeviceStatus(
    media::OutputDeviceStatus status) {
  TRACE_EVENT2(
      "webaudio", "SetSinkIdResolver::HandleOutputDeviceStatus", "sink_id",
      audio_utilities::GetSinkIdForTracing(sink_descriptor_), "status",
      static_cast<int>(status));
  switch (status) {
    case media::OutputDeviceStatus::OUTPUT_DEVICE_STATUS_OK:
      if (audio_context_ && !audio_context_->IsContextCleared()) {
        // Update AudioContext's sink ID, resolve the promise, and queue the
        // 'onsinkchange' event
        audio_context_->NotifySetSinkIdIsDone(
            sink_descriptor_, resolver_->GetScriptState(), this);
      }
      return;
    case media::OutputDeviceStatus::OUTPUT_DEVICE_STATUS_ERROR_NOT_FOUND:
      RejectWithDOMException(
          DOMExceptionCode::kNotFoundError,
          StrCat({"AudioContext.setSinkId(): failed: the device ",
                  String(sink_descriptor_.SinkId()), " is not found."}));
      return;
    case media::OutputDeviceStatus::OUTPUT_DEVICE_STATUS_ERROR_NOT_AUTHORIZED:
      RejectWithDOMException(
          DOMExceptionCode::kNotAllowedError,
          StrCat({"AudioContext.setSinkId() failed: access to the device ",
                  String(sink_descriptor_.SinkId()), " is not permitted."}));
      return;
    case media::OutputDeviceStatus::OUTPUT_DEVICE_STATUS_ERROR_TIMED_OUT:
      RejectWithDOMException(
          DOMExceptionCode::kTimeoutError,
          StrCat({"AudioContext.setSinkId() failed: the request for device ",
                  String(sink_descriptor_.SinkId()), " is timed out."}));
      return;
    case media::OutputDeviceStatus::OUTPUT_DEVICE_STATUS_ERROR_INTERNAL:
      RejectWithDOMException(
          DOMExceptionCode::kInvalidStateError,
          StrCat({"AudioContext.setSinkId() failed: the device ",
                  String(sink_descriptor_.SinkId()), " is not available."}));
      return;
  }
  NOTREACHED();
}

void AudioContext::SetSinkIdResolver::OnSetSinkIdComplete(
    media::OutputDeviceStatus status) {
  TRACE_EVENT2("webaudio", "SetSinkIdResolver::OnSetSinkIdComplete", "sink_id",
               audio_utilities::GetSinkIdForTracing(sink_descriptor_),
               "status", static_cast<int>(status));
  DCHECK(IsMainThread());

  if (!resolver_ || !audio_context_) {
    return;
  }

  ExecutionContext* execution_context = resolver_->GetExecutionContext();
  if (!execution_context || execution_context->IsContextDestroyed()) {
    return;
  }

  auto& resolvers = audio_context_->GetSetSinkIdResolver();
  CHECK(!resolvers.empty());
  CHECK_EQ(resolvers.front(), this);
  resolvers.pop_front();

  HandleOutputDeviceStatus(status);

  if (audio_context_) {
    audio_context_->ScheduleNextSetSinkIdResolver();
  }
}

AudioContext* AudioContext::Create(ExecutionContext* context,
                                   const AudioContextOptions* context_options,
                                   ExceptionState& exception_state) {
  DCHECK(IsMainThread());

  LocalDOMWindow& window = *To<LocalDOMWindow>(context);
  if (!window.GetFrame()) {
    exception_state.ThrowDOMException(
        DOMExceptionCode::kInvalidStateError,
        "Cannot create AudioContext on a detached document.");
    return nullptr;
  }

  window.CountUseOnlyInCrossOriginIframe(
      WebFeature::kAudioContextCrossOriginIframe);

  WebAudioLatencyHint latency_hint(WebAudioLatencyHint::kCategoryInteractive);
  switch (context_options->latencyHint()->GetContentType()) {
    case V8UnionAudioContextLatencyCategoryOrDouble::ContentType::
        kAudioContextLatencyCategory:
      latency_hint =
          WebAudioLatencyHint(context_options->latencyHint()
                                  ->GetAsAudioContextLatencyCategory()
                                  .AsString());
      break;
    case V8UnionAudioContextLatencyCategoryOrDouble::ContentType::kDouble:
      // This should be the requested output latency in seconds, without taking
      // into account double buffering (same as baseLatency).
      latency_hint =
          WebAudioLatencyHint(context_options->latencyHint()->GetAsDouble());

      base::UmaHistogramTimes("WebAudio.AudioContext.latencyHintMilliSeconds",
                              base::Seconds(latency_hint.Seconds()));
  }

  base::UmaHistogramEnumeration(
      "WebAudio.AudioContext.latencyHintCategory", latency_hint.Category(),
      WebAudioLatencyHint::AudioContextLatencyCategory::kLastValue);

  // This value can be `nullopt` when there's no user-provided options.
  std::optional<float> sample_rate;
  if (context_options->hasSampleRate()) {
    sample_rate = context_options->sampleRate();
  }

  std::optional<uint32_t> render_quantum_frames = 128;
  if (RuntimeEnabledFeatures::WebAudioConfigurableRenderQuantumEnabled(
          context) &&
      context_options->hasRenderSizeHint()) {
    UseCounter::Count(context, WebFeature::kWebAudioRenderSizeHint);
    const auto* hint = context_options->renderSizeHint();
    switch (hint->GetContentType()) {
      case V8UnionAudioContextRenderSizeCategoryOrUnsignedLong::ContentType::
          kUnsignedLong:
        render_quantum_frames = hint->GetAsUnsignedLong();
        break;
      case V8UnionAudioContextRenderSizeCategoryOrUnsignedLong::ContentType::
          kAudioContextRenderSizeCategory:
        if (hint->GetAsAudioContextRenderSizeCategory() ==
            V8AudioContextRenderSizeCategory::Enum::kHardware) {
          // Use `nullopt` to indicate a "hardware" hint.
          render_quantum_frames.reset();
        }
        break;
    }
  }

  // The empty string means the default audio device.
  auto frame_token = window.GetLocalFrameToken();
  WebAudioSinkDescriptor sink_descriptor(g_empty_string, frame_token);
  // In order to not break echo cancellation of PeerConnection audio, we must
  // not update the echo cancellation reference unless the sink ID is explicitly
  // specified.
  bool update_echo_cancellation_on_first_start = false;

  if (window.IsSecureContext() && context_options->hasSinkId()) {
    // Only try to update the echo cancellation reference if `sinkId` was
    // explicitly passed in the `AudioContextOptions` dictionary.
    update_echo_cancellation_on_first_start = true;
    if (context_options->sinkId()->IsString()) {
      sink_descriptor = WebAudioSinkDescriptor(
          context_options->sinkId()->GetAsString(), frame_token);
    } else {
      // Create a descriptor that represents a silent sink device.
      sink_descriptor = WebAudioSinkDescriptor(frame_token);
    }
  }

  // Validate options before trying to construct the actual context.
  if (sample_rate.has_value() &&
      !audio_utilities::IsValidAudioBufferSampleRate(sample_rate.value())) {
    exception_state.ThrowDOMException(
        DOMExceptionCode::kNotSupportedError,
        ExceptionMessages::IndexOutsideRange(
            "hardware sample rate", sample_rate.value(),
            audio_utilities::MinAudioBufferSampleRate(),
            ExceptionMessages::kInclusiveBound,
            audio_utilities::MaxAudioBufferSampleRate(),
            ExceptionMessages::kInclusiveBound));
    return nullptr;
  }

  // Validate renderSizeHint before constructing the context, because the
  // render quantum size drives the size of the buffers allocated during
  // construction. When sampleRate is not provided the context sample rate is
  // not known until the audio device has been created, so validate against the
  // maximum supported sample rate here; the actual bound is checked below.
  if (render_quantum_frames.has_value()) {
    const float validation_sample_rate =
        sample_rate.value_or(audio_utilities::MaxAudioBufferSampleRate());
    if (!audio_utilities::IsValidRenderQuantumSize(
            render_quantum_frames.value(), validation_sample_rate)) {
      exception_state.ThrowDOMException(
          DOMExceptionCode::kNotSupportedError,
          ExceptionMessages::IndexOutsideRange(
              "renderSizeHint", render_quantum_frames.value(),
              audio_utilities::MinRenderQuantumSize(),
              ExceptionMessages::kInclusiveBound,
              audio_utilities::MaxRenderQuantumSize(validation_sample_rate),
              ExceptionMessages::kInclusiveBound));
      return nullptr;
    }
  }

  SCOPED_UMA_HISTOGRAM_TIMER("WebAudio.AudioContext.CreateTime");
  AudioContext* audio_context = MakeGarbageCollected<AudioContext>(
      window, latency_hint, sample_rate, sink_descriptor,
      update_echo_cancellation_on_first_start, render_quantum_frames);
  // Must be called exactly once after construction, even if the context is
  // rejected below.
  audio_context->UpdateStateIfNeeded();

  // A context rejected after construction must be uninitialized. Otherwise it
  // stays alive with pending activity until the execution context is destroyed.
  if (audio_context->HasAllocationFailed()) {
    audio_context->UninitializeRejectedContext();
    exception_state.ThrowDOMException(
        DOMExceptionCode::kNotSupportedError,
        "The context could not be created due to memory limitation.");
    return nullptr;
  }

  // Now that the context sample rate is known, validate the render quantum
  // size against it. This cannot fail when sampleRate was provided, because
  // the exact bound was already checked above.
  if (!audio_utilities::IsValidRenderQuantumSize(
          audio_context->RenderQuantumFrames(), audio_context->sampleRate())) {
    audio_context->UninitializeRejectedContext();
    exception_state.ThrowDOMException(
        DOMExceptionCode::kNotSupportedError,
        ExceptionMessages::IndexOutsideRange(
            "renderSizeHint", audio_context->RenderQuantumFrames(),
            audio_utilities::MinRenderQuantumSize(),
            ExceptionMessages::kInclusiveBound,
            audio_utilities::MaxRenderQuantumSize(audio_context->sampleRate()),
            ExceptionMessages::kInclusiveBound));
    return nullptr;
  }

  // This starts the audio thread. The destination node's
  // provideInput() method will now be called repeatedly to render
  // audio.  Each time provideInput() is called, a portion of the
  // audio stream is rendered. Let's call this time period a "render
  // quantum". NOTE: for now AudioContext does not need an explicit
  // startRendering() call from JavaScript.  We may want to consider
  // requiring it for symmetry with OfflineAudioContext.
  audio_context->MaybeAllowAutoplayWithUnlockType(
      AutoplayUnlockType::kContextConstructor);
  if (audio_context->IsAllowedToStart(/*should_suppress_warning=*/true)) {
    TRACE_EVENT1("webaudio", "AudioContext::Create - allowed to start", "UUID",
                 audio_context->Uuid());
    audio_context->StartRendering();
    audio_context->ScheduleInitialTransitionToRunning();
  } else {
    TRACE_EVENT1("webaudio", "AudioContext::Create - NOT allowed to start",
                 "UUID", audio_context->Uuid());
  }

#if DEBUG_AUDIONODE_REFERENCES
  fprintf(stderr, "[%16p]: AudioContext::AudioContext(): %u #%u\n",
          audio_context, audio_context->context_id_, hardware_context_count);
#endif

  base::UmaHistogramSparse("WebAudio.AudioContext.MaxChannelsAvailable",
                           audio_context->destinationNode()->maxChannelCount());

  probe::DidCreateAudioContext(&window);

  return audio_context;
}

AudioContext::AudioContext(LocalDOMWindow& window,
                           const WebAudioLatencyHint& latency_hint,
                           std::optional<float> sample_rate,
                           WebAudioSinkDescriptor sink_descriptor,
                           bool update_echo_cancellation_on_first_start,
                           std::optional<uint32_t> render_quantum_frames)
    : BaseAudioContext(&window,
                       ContextType::kRealtimeContext,
                       render_quantum_frames.value_or(128)),
      PageVisibilityObserver(GetPageFromFrame()),
      context_id_(context_id++),
      audio_context_manager_(&window),
      permission_service_(&window),
      permission_receiver_(this, &window),
      sink_descriptor_(sink_descriptor),
      v8_sink_id_(
          MakeGarbageCollected<V8UnionAudioSinkInfoOrString>(g_empty_string)),
      media_device_service_(&window),
      media_device_service_receiver_(this, &window),
      should_interrupt_when_frame_is_hidden_(!CanPlayWhileHidden()),
      player_id_(GetNextMediaPlayerId()),
      media_player_host_(&window),
      media_player_receiver_(this, &window),
      media_player_observer_(&window),
      use_audibility_hysteresis_(base::FeatureList::IsEnabled(
          blink::features::kWebAudioAudibilityHysteresis)),
      stats_update_restrictor_(std::make_unique<StatsUpdateRestrictor>()) {
  ++hardware_context_count;
  RecordAudioContextOperation(AudioContextOperation::kCreate);
  SendLogMessage(__func__, GetAudioContextLogString(latency_hint, sample_rate));

  if (should_interrupt_when_frame_is_hidden_) {
    // The "media-playback-while-not-visible" permission policy default value
    // was overridden, which means that either this frame or an ancestor frame
    // changed the permission policy's default value. This should only happen if
    // the MediaPlaybackWhileNotVisiblePermissionPolicyEnabled runtime flag is
    // enabled.
    UseCounter::Count(
        GetExecutionContext(),
        WebFeature::kMediaPlaybackWhileNotVisiblePermissionPolicy);
  }

  auto* frame = GetLocalFrame();
  // The constructor should be called only when the frame is valid.
  CHECK(frame);
  frame->AddVisibilityObserver(this);
  is_frame_hidden_ = frame->IsHiddenForMediaPlayback();

  destination_node_ = RealtimeAudioDestinationNode::Create(
      this, sink_descriptor_, latency_hint, sample_rate,
      update_echo_cancellation_on_first_start);

  TRACE_EVENT2("webaudio", "AudioContext::AudioContext", "UUID", Uuid(),
               "AutoplayPolicy", static_cast<int>(GetAutoplayPolicy()));

  if (window.document() && window.document()->IsPrerendering()) {
    // In prerendering, the AudioContext will not start even if the
    // AutoplayPolicy permits it. the context will resume automatically
    // once the page is activated. See:
    // https://wicg.github.io/nav-speculation/prerendering.html#web-audio-patch
    autoplay_status_ = AutoplayStatus::kFailed;
    blocked_by_prerendering_ = true;
    window.document()->AddPostPrerenderingActivationStep(blink::BindOnce(
        &AudioContext::ResumeOnPrerenderActivation, WrapWeakPersistent(this)));
  } else {
    UpdateAutoplayRequirement();
  }

  Initialize();

  // Compute the base latency now and cache the value since it doesn't change
  // once the context is constructed.  We need the destination to be initialized
  // so we have to compute it here.
  //
  // Per specification, baseLatency is the processing latency of the
  // AudioContext caused by the rendering quantum size or the hardware buffer
  // size, whichever is greater.
  //
  size_t base_latency_frames = std::max(
      static_cast<size_t>(
          destinationNode()->GetAudioDestinationHandler().GetFramesPerBuffer()),
      static_cast<size_t>(RenderQuantumFrames()));
  const double context_sample_rate = sampleRate();
  base_latency_ = context_sample_rate > 0.0
                      ? base_latency_frames / context_sample_rate
                      : 0.0;
  SendLogMessage(__func__,
                 Format("=> (base latency={:.3f} seconds))", base_latency_));

  // Perform the initial permission check for the output latency precision.
  auto microphone_permission_name = mojom::blink::PermissionName::AUDIO_CAPTURE;
  ConnectToPermissionService(&window,
                             permission_service_.BindNewPipeAndPassReceiver(
                                 window.GetTaskRunner(TaskType::kPermission)));
  permission_service_->HasPermission(
      CreatePermissionDescriptor(microphone_permission_name),
      blink::BindOnce(&AudioContext::DidInitialPermissionCheck,
                      WrapWeakPersistent(this),
                      CreatePermissionDescriptor(microphone_permission_name)));

  // Initializes MediaDeviceService and `output_device_ids_` only for a valid
  // device identifier that is not the default sink or a silent sink.
  if (sink_descriptor_.Type() ==
          WebAudioSinkDescriptor::AudioSinkType::kAudible &&
      !sink_descriptor_.IsDefaultSinkId()) {
    InitializeMediaDeviceService();
  }

  // Initializes `v8_sink_id_` with the given `sink_descriptor_`.
  UpdateV8SinkId();

  EnsureAudioContextManagerService();
  if (audio_context_manager_.is_bound()) {
    audio_context_manager_->AudioContextCreated(context_id_);
  }

  stats_update_restrictor_->SetVisible(GetPage() && GetPage()->IsPageVisible());
}

void AudioContext::Uninitialize() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(main_thread_sequence_checker_);
  // This runs for a context rejected by Create(), via
  // UninitializeRejectedContext(), and again from ContextDestroyed() if the
  // context has not been collected by then. Check `is_cleared_` directly rather
  // than the override, which also reports true for a context that was only
  // close()d.
  if (BaseAudioContext::IsContextCleared()) {
    return;
  }
  DCHECK_NE(hardware_context_count, 0u);
  SendLogMessage(__func__, "");
  --hardware_context_count;
  StopRendering();
  DidClose();
  RecordAutoplayMetrics();
  BaseAudioContext::Uninitialize();
  DCHECK_EQ(pending_resume_resolvers_.size(), 0u);
}

void AudioContext::UninitializeRejectedContext() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(main_thread_sequence_checker_);
  // The constructor provisionally sets `autoplay_status_` to kFailed, which
  // MaybeAllowAutoplayWithUnlockType() would have upgraded had the context been
  // accepted. Drop it so that Uninitialize() does not record it.
  DCHECK(!autoplay_unlock_type_.has_value());
  autoplay_status_.reset();
  Uninitialize();
}

AudioContext::~AudioContext() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(main_thread_sequence_checker_);

  RecordAudioContextOperation(AudioContextOperation::kDelete);

  // If the context is destroyed while still audible, account for the
  // remaining audible time until destruction.
  if (!audible_start_timestamp_.is_null()) {
    total_audible_duration_ +=
        base::TimeTicks::Now() - audible_start_timestamp_;
  }
  UMA_HISTOGRAM_EXACT_LINEAR(
      "WebAudio.AudioContext.AudibleTime",
      base::saturated_cast<int>(total_audible_duration_.InSeconds()),
      /*exclusive_max=*/8);
  UMA_HISTOGRAM_BOOLEAN("WebAudio.AudioContext.DestroyedWithoutClose",
                        !is_closed_);

  // TODO(crbug.com/945379) Disable this DCHECK for now.  It's not terrible if
  // the autoplay metrics aren't recorded in some odd situations.  haraken@ said
  // that we shouldn't get here without also calling `Uninitialize()`, but it
  // can happen.  Until that is fixed, disable this DCHECK.

  // DCHECK(!autoplay_status_.has_value());
#if DEBUG_AUDIONODE_REFERENCES
  fprintf(stderr, "[%16p]: AudioContext::~AudioContext(): %u\n", this,
          context_id_);
#endif
}

void AudioContext::Trace(Visitor* visitor) const {
  visitor->Trace(close_resolver_);
  visitor->Trace(audio_context_manager_);
  visitor->Trace(audio_playback_stats_);
  visitor->Trace(permission_service_);
  visitor->Trace(permission_receiver_);
  visitor->Trace(set_sink_id_resolvers_);
  visitor->Trace(media_device_service_);
  visitor->Trace(media_device_service_receiver_);
  visitor->Trace(v8_sink_id_);
  visitor->Trace(media_player_host_);
  visitor->Trace(media_player_receiver_);
  visitor->Trace(media_player_observer_);
  visitor->Trace(pending_resume_resolvers_);
  visitor->Trace(deferred_resume_resolvers_);
  BaseAudioContext::Trace(visitor);
  PageVisibilityObserver::Trace(visitor);
}

ScriptPromise<IDLUndefined> AudioContext::suspendContext(
    ScriptState* script_state,
    ExceptionState& exception_state) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(main_thread_sequence_checker_);

  if (ContextState() == V8AudioContextState::Enum::kClosed) {
    return ScriptPromise<IDLUndefined>::RejectWithDOMException(
        script_state, MakeGarbageCollected<DOMException>(
                          DOMExceptionCode::kInvalidStateError,
                          "Cannot suspend a closed AudioContext."));
  }

  ScriptPromise<IDLUndefined> promise;
  base::OnceClosure callback;

  // Prevent autoplay from starting the context until resume() is called.
  suspended_by_user_ = true;

  pending_transition_to_suspend_count_++;

  if (RuntimeEnabledFeatures::AudioContextAsyncStateTransitionsEnabled()) {
    // The transition to "suspended" is executed asynchronously to prevent race
    // conditions when suspend() is called immediately after construction.
    // https://webaudio.github.io/web-audio-api/#dom-audiocontext-suspend
    auto* resolver = MakeGarbageCollected<ScriptPromiseResolver<IDLUndefined>>(
        script_state, exception_state.GetContext());
    promise = resolver->Promise();

    AddPendingPromiseResolver(resolver);

    // Probe reports the user action to the inspector synchronously.
    probe::DidSuspendAudioContext(GetExecutionContext());

    callback =
        blink::BindOnce(&AudioContext::PerformTransitionToSuspended,
                        WrapWeakPersistent(this), WrapWeakPersistent(resolver));
  } else {
    // Stop rendering now.
    if (destinationNode()) {
      SuspendRendering();
    }

    // Probe reports the suspension only when the promise is resolved.
    probe::DidSuspendAudioContext(GetExecutionContext());

    // Since we don't have any way of knowing when the hardware actually stops,
    // we'll just resolve the promise now.
    promise = ToResolvedUndefinedPromise(script_state);

    // Decrease pending_transition_to_suspend_count_ asynchronously for
    // the kAudioContextAsyncTransitionToSuspendedStateRead use counter.
    callback = blink::BindOnce(
        [](AudioContext* context) {
          if (context) {
            DCHECK_CALLED_ON_VALID_SEQUENCE(
                context->main_thread_sequence_checker_);
            if (context->pending_transition_to_suspend_count_ == 0) {
              // Cancelled by DidClose().
              return;
            }
            context->pending_transition_to_suspend_count_--;
          }
        },
        WrapWeakPersistent(this));
  }

  GetExecutionContext()
      ->GetTaskRunner(TaskType::kMediaElementEvent)
      ->PostTask(FROM_HERE, std::move(callback));

  return promise;
}

ScriptPromise<IDLUndefined> AudioContext::resumeContext(
    ScriptState* script_state,
    ExceptionState& exception_state) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(main_thread_sequence_checker_);

  if (ContextState() == V8AudioContextState::Enum::kClosed) {
    return ScriptPromise<IDLUndefined>::RejectWithDOMException(
        script_state, MakeGarbageCollected<DOMException>(
                          DOMExceptionCode::kInvalidStateError,
                          GetResumeErrorMessage(ResumeError::kClosed)));
  }

  auto* resolver = MakeGarbageCollected<ScriptPromiseResolver<IDLUndefined>>(
      script_state, exception_state.GetContext());
  resolver->SuppressDetachCheck();
  auto promise = resolver->Promise();

  // The context is no longer suspended by the user, so autoplay can start it.
  suspended_by_user_ = false;

  // A resume request made during an interruption normally arms the context to
  // restart when the interruption ends. Keep it pending while restricted.
  if (AutoplayPolicy::ShouldBlockForInitialAutoplayRestriction(
          *GetWindow()->document())) {
    std::ignore = IsAllowedToStart();
    AddPendingResumeResolver(resolver);
    return promise;
  }

  // Defer the resume until the frame visibility is known.
  if (should_interrupt_when_frame_is_hidden_ && !is_frame_hidden_.has_value()) {
    deferred_resume_resolvers_.push_back(resolver);
    return promise;
  }

  StartContextInterruptionWhenFrameHiddenIfNeeded();
  TransitionToInterruptedIfTriggeredWhileSuspended();
  if (ContextState() == V8AudioContextState::Enum::kInterrupted) {
    RejectResolver(*resolver, GetResumeErrorMessage(ResumeError::kInterrupted));
    return promise;
  }

  if (RuntimeEnabledFeatures::AudioContextAsyncStateTransitionsEnabled()) {
    ScheduleTransitionsToRunning({resolver});
    return promise;
  }

  if (ContextState() == V8AudioContextState::Enum::kRunning) {
    resolver->Resolve();
    return promise;
  }

  if (StartRenderingIfAllowed()) {
    probe::DidResumeAudioContext(GetExecutionContext());
  }

  AddPendingResumeResolver(resolver);

  return promise;
}

void AudioContext::ScheduleTransitionsToRunning(
    const HeapVector<Member<ScriptPromiseResolver<IDLUndefined>>>& resolvers) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(main_thread_sequence_checker_);
  DCHECK(RuntimeEnabledFeatures::AudioContextAsyncStateTransitionsEnabled());

  if (destinationNode()) {
    MaybeAllowAutoplayWithUnlockType(AutoplayUnlockType::kContextResume);
  }

  // If the context is not allowed to start, keep the promises pending until
  // it is allowed.
  if (!IsAllowedToStart()) {
    for (auto& resolver : resolvers) {
      AddPendingResumeResolver(resolver);
    }
    return;
  }

  // Start rendering instead of doing it in the transition task, so that
  // playback starts immediately. Skip it if already rendering.
  if (!IsPullingAudioGraph() && StartRenderingIfAllowed()) {
    probe::DidResumeAudioContext(GetExecutionContext());
  }

  // Keep each resolver pending until its PerformTransitionToRunning() settles
  // it in the call order, or until close() rejects it.
  auto task_runner =
      GetExecutionContext()->GetTaskRunner(TaskType::kMediaElementEvent);
  for (auto& resolver : resolvers) {
    AddPendingPromiseResolver(resolver);
    task_runner->PostTask(
        FROM_HERE, blink::BindOnce(&AudioContext::PerformTransitionToRunning,
                                   WrapWeakPersistent(this),
                                   WrapWeakPersistent(resolver.Get())));
  }
}

void AudioContext::PerformTransitionToRunning(
    ScriptPromiseResolver<IDLUndefined>* resume_resolver) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(main_thread_sequence_checker_);

  if (!HasPendingPromiseResolver(resume_resolver)) {
    return;
  }

  TransitionToInterruptedIfTriggeredWhileSuspended();
  if (ContextState() == V8AudioContextState::Enum::kInterrupted) {
    RemovePendingPromiseResolver(resume_resolver);
    RejectResolver(*resume_resolver,
                   GetResumeErrorMessage(ResumeError::kInterrupted));
    return;
  }

  if (ContextState() != V8AudioContextState::Enum::kRunning) {
    if (!IsPullingAudioGraph()) {
      StartRenderingIfAllowed();
    }

    SetContextState(V8AudioContextState::Enum::kRunning);
  }

  ResolvePendingResumeResolvers();
  ResolvePendingPromiseResolver(resume_resolver);
}

void AudioContext::StartContextInterruptionWhenFrameHiddenIfNeeded() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(main_thread_sequence_checker_);

  if (!should_interrupt_when_frame_is_hidden_ ||
      !is_frame_hidden_.has_value() || !is_frame_hidden_.value()) {
    return;
  }

  RecordMediaPlaybackInterruptionType(
      AudioContextInterruptionType::kPlayAttemptWhileFrameHidden);
  StartContextInterruption();
}

void AudioContext::TransitionToInterruptedIfTriggeredWhileSuspended() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(main_thread_sequence_checker_);

  if (ContextState() == V8AudioContextState::Enum::kSuspended &&
      is_interrupted_while_suspended_) {
    // Stop any rendering started before the interruption (for example by
    // AudioContext::Create() or ScheduleTransitionsToRunning()) and reset
    // audibility state so playback notifications resume cleanly afterward.
    if (IsPullingAudioGraph()) {
      destinationNode()->GetAudioDestinationHandler().StopRendering();
      ClearAudibilityState();
    }
    // When the interruption ends, the context should be in the running state.
    should_transition_to_running_after_interruption_ = true;
    SetContextState(V8AudioContextState::Enum::kInterrupted);
  }
}

bool AudioContext::StartRenderingIfAllowed() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(main_thread_sequence_checker_);

  // Restart the destination node to pull on the audio graph.
  if (destinationNode()) {
    MaybeAllowAutoplayWithUnlockType(AutoplayUnlockType::kContextResume);
    if (IsAllowedToStart()) {
      // Do not set the state to running here.  We wait for the
      // destination to start to set the state.
      StartRendering();
      return true;
    }
  }
  return false;
}

void AudioContext::ProcessDeferredResume() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(main_thread_sequence_checker_);
  CHECK(is_frame_hidden_.has_value());

  if (deferred_resume_resolvers_.empty()) {
    return;
  }

  // The context is no longer suspended by the user, so autoplay can start it.
  suspended_by_user_ = false;

  if (AutoplayPolicy::ShouldBlockForInitialAutoplayRestriction(
          *GetWindow()->document())) {
    std::ignore = IsAllowedToStart();
    for (auto& resolver : deferred_resume_resolvers_) {
      AddPendingResumeResolver(resolver);
    }
    deferred_resume_resolvers_.clear();
    return;
  }

  StartContextInterruptionWhenFrameHiddenIfNeeded();
  TransitionToInterruptedIfTriggeredWhileSuspended();
  if (ContextState() == V8AudioContextState::Enum::kInterrupted) {
    RejectDeferredResumeResolversWithException(
        GetResumeErrorMessage(ResumeError::kInterrupted));
    return;
  }

  if (RuntimeEnabledFeatures::AudioContextAsyncStateTransitionsEnabled()) {
    HeapVector<Member<ScriptPromiseResolver<IDLUndefined>>> resolvers;
    resolvers.swap(deferred_resume_resolvers_);
    ScheduleTransitionsToRunning(resolvers);
    return;
  }

  if (ContextState() == V8AudioContextState::Enum::kRunning) {
    HeapVector<Member<ScriptPromiseResolver<IDLUndefined>>> resolvers;
    resolvers.swap(deferred_resume_resolvers_);
    for (auto& resolver : resolvers) {
      resolver->Resolve();
    }
    return;
  }

  if (StartRenderingIfAllowed()) {
    probe::DidResumeAudioContext(GetExecutionContext());
  }

  // Register the deferred resume resolvers as pending resume resolvers
  // so that they are resolved when the state transition finishes, or
  // rejected if the context goes away before that.
  for (auto& resolver : deferred_resume_resolvers_) {
    AddPendingResumeResolver(resolver);
  }
  deferred_resume_resolvers_.clear();
}

bool AudioContext::IsPullingAudioGraph() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(main_thread_sequence_checker_);

  if (!destinationNode()) {
    return false;
  }

  return destinationNode()
      ->GetAudioDestinationHandler()
      .IsPullingAudioGraphAllowed();
}

AudioTimestamp* AudioContext::getOutputTimestamp(
    ScriptState* script_state) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(main_thread_sequence_checker_);

  AudioTimestamp* result = AudioTimestamp::Create();
  LocalDOMWindow* window = LocalDOMWindow::From(script_state);
  if (!window) {
    return result;
  }
  WindowPerformance* performance = DOMWindowPerformance::performance(*window);
  DCHECK(performance);

  DeferredTaskHandler::GraphAutoLocker locker(GetDeferredTaskHandler());
  double performance_time = performance->MonotonicTimeToDOMHighResTimeStamp(
      base::TimeTicks() + base::Seconds(output_position_.timestamp));
  result->setContextTime(output_position_.position);
  result->setPerformanceTime(performance_time < 0.0 ? 0.0 : performance_time);
  return result;
}

ScriptPromise<IDLUndefined> AudioContext::closeContext(
    ScriptState* script_state,
    ExceptionState& exception_state) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(main_thread_sequence_checker_);

  if (ContextState() == V8AudioContextState::Enum::kClosed) {
    return ScriptPromise<IDLUndefined>::RejectWithDOMException(
        script_state, MakeGarbageCollected<DOMException>(
                          DOMExceptionCode::kInvalidStateError,
                          "Cannot close a closed AudioContext."));
  }

  close_resolver_ = MakeGarbageCollected<ScriptPromiseResolver<IDLUndefined>>(
      script_state, exception_state.GetContext());
  auto promise = close_resolver_->Promise();

  // Stops the rendering, but it doesn't release the resources here.
  StopRendering();

  // Explicitly release resources to avoid memory leaks.
  permission_receiver_.reset();
  if (audioWorklet()) {
    audioWorklet()->TerminateProxies();
  }

  // The promise from closing context resolves immediately after this function.
  DidClose();

  probe::DidCloseAudioContext(GetExecutionContext());
  RecordAudioContextOperation(AudioContextOperation::kClose);

  return promise;
}

void AudioContext::DidClose() {
  if (is_closed_) {
    return;
  }
  is_closed_ = true;

  // Cancel any pending async transition to the "running" state.
  pending_initial_transition_to_running_ = false;
  // Clear the pending state transition to the "suspended" state.
  pending_transition_to_suspend_count_ = 0;

  EnsureAudioContextManagerService();
  if (audio_context_manager_.is_bound()) {
    audio_context_manager_->AudioContextClosed(context_id_);
    audio_context_manager_.reset();
  }

  SetContextState(V8AudioContextState::Enum::kClosed);

  if (auto* frame = GetLocalFrame()) {
    frame->RemoveVisibilityObserver(this);
  }

  SetPage(nullptr);

  permission_service_.reset();
  permission_receiver_.reset();
  UninitializeMediaDeviceService();
  if (media_player_host_.is_bound()) {
    OnMediaPlayerDisconnect();
  }

  if (close_resolver_) {
    close_resolver_->Resolve();
  }

  // Reject all pending resolvers for setSinkId() when closing AudioContext.
  HeapDeque<Member<SetSinkIdResolver>> set_sink_id_resolvers;
  set_sink_id_resolvers.Swap(set_sink_id_resolvers_);
  for (SetSinkIdResolver* set_sink_id_resolver : set_sink_id_resolvers) {
    set_sink_id_resolver->RejectWithDOMException(
        DOMExceptionCode::kInvalidStateError,
        "Cannot resolve pending promise from setSinkId(), AudioContext is "
        "going away");
  }

  RejectPendingPromiseResolversWithException("AudioContext is closed.");

  // Reject all resume() promises that are still deferred waiting for the
  // frame's visibility to become known. They can never settle now that the
  // context is closing.
  RejectDeferredResumeResolversWithException(
      "AudioContext closed before a pending resume() could complete.");
}

bool AudioContext::IsContextCleared() const {
  return close_resolver_ || BaseAudioContext::IsContextCleared();
}

void AudioContext::DetachPendingResolvers() {
  DCHECK(IsMainThread());

  for (auto& resolver : set_sink_id_resolvers_) {
    resolver->Detach();
  }
  set_sink_id_resolvers_.clear();

  for (auto& resolver : deferred_resume_resolvers_) {
    resolver->SuppressDetachCheck();
  }
  deferred_resume_resolvers_.clear();

  {
    DeferredTaskHandler::GraphAutoLocker locker(GetDeferredTaskHandler());
    for (auto& resolver : pending_resume_resolvers_) {
      resolver->SuppressDetachCheck();
    }
    pending_resume_resolvers_.clear();
  }

  BaseAudioContext::DetachPendingResolvers();
}

void AudioContext::ScheduleInitialTransitionToRunning() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(main_thread_sequence_checker_);
  DCHECK(!pending_initial_transition_to_running_);

  // Record for every AudioContext that starts (begins the initial
  // transition to running), regardless of the feature, so it can be
  // the denominator for the two state-read counters.
  UseCounter::Count(GetExecutionContext(),
                    WebFeature::kAudioContextAsyncStateTransitions);

  pending_initial_transition_to_running_ = true;

  base::OnceClosure callback;

  if (RuntimeEnabledFeatures::AudioContextAsyncStateTransitionsEnabled()) {
    // The state of AudioContext is "suspended" immediately after construction
    // and transitions to "running" asynchronously.
    // https://webaudio.github.io/web-audio-api/#AudioContext-constructors
    callback = blink::BindOnce(&AudioContext::PerformInitialTransitionToRunning,
                               WrapWeakPersistent(this));
  } else {
    SetContextState(V8AudioContextState::Enum::kRunning);
    // Clear pending_initial_transition_to_running_ asynchronously for
    // the kAudioContextAsyncTransitionToRunningStateRead use counter.
    callback = blink::BindOnce(
        [](AudioContext* context) {
          if (context) {
            DCHECK_CALLED_ON_VALID_SEQUENCE(
                context->main_thread_sequence_checker_);
            context->pending_initial_transition_to_running_ = false;
          }
        },
        WrapWeakPersistent(this));
  }

  GetExecutionContext()
      ->GetTaskRunner(TaskType::kMediaElementEvent)
      ->PostTask(FROM_HERE, std::move(callback));
}

void AudioContext::PerformInitialTransitionToRunning() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(main_thread_sequence_checker_);

  if (!pending_initial_transition_to_running_) {
    return;  // Cancelled by DidClose().
  }

  pending_initial_transition_to_running_ = false;

  // DidClose() clears pending_initial_transition_to_running_ whenever the
  // state becomes closed, so a closed context returns early above.
  CHECK_NE(ContextState(), V8AudioContextState::Enum::kClosed);

  if (ContextState() == V8AudioContextState::Enum::kSuspended) {
    SetContextState(V8AudioContextState::Enum::kRunning);
  }

  // Resolve pending resume() promises now that we are in the "running" state.
  ResolvePendingResumeResolvers();
}

void AudioContext::PerformTransitionToSuspended(
    ScriptPromiseResolver<IDLUndefined>* suspend_resolver) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(main_thread_sequence_checker_);

  if (pending_transition_to_suspend_count_ == 0) {
    return;  // Cancelled by DidClose().
  }

  pending_transition_to_suspend_count_--;

  if (ContextState() == V8AudioContextState::Enum::kClosed) {
    // Unreachable. The state only becomes closed via StopRendering() or
    // DidClose(), both of which are called together in closeContext() and
    // Uninitialize(). DidClose() clears pending_transition_to_suspend_count_,
    // making this method return early.
    CHECK_NE(ContextState(), V8AudioContextState::Enum::kClosed);
    return;
  }

  if (destinationNode()) {
    SuspendRendering();
  }

  ResolvePendingPromiseResolver(suspend_resolver);
}

void AudioContext::StartRendering() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(main_thread_sequence_checker_);
  SendLogMessage(__func__, "");
  TRACE_EVENT1("webaudio", __func__, "UUID", Uuid());

  if (!keep_alive_) {
    keep_alive_ = this;
  }
  was_audible_.store(false, std::memory_order_relaxed);
  accumulated_silence_time_.store(0.0, std::memory_order_relaxed);
  BaseAudioContext::StartRendering();
}

void AudioContext::StopRendering() {
  DCHECK(destinationNode());
  SendLogMessage(__func__, "");
  TRACE_EVENT1("webaudio", __func__, "UUID", Uuid());

  // It is okay to perform the following on a suspended AudioContext because
  // this method gets called from ExecutionContext::ContextDestroyed() meaning
  // the AudioContext is already unreachable from the user code.
  if (ContextState() != V8AudioContextState::Enum::kClosed) {
    destinationNode()->GetAudioDestinationHandler().StopRendering();

    ClearAudibilityState();
    SetContextState(V8AudioContextState::Enum::kClosed);
    GetDeferredTaskHandler().ClearHandlersToBeDeleted();
    keep_alive_.Clear();
  }
}

void AudioContext::SuspendRendering() {
  DCHECK(destinationNode());
  SendLogMessage(__func__, "");
  TRACE_EVENT2("webaudio", __func__, "UUID", Uuid(), "state",
               static_cast<int>(ContextState()));

  // Cancel any pending transitions to "running" and stop rendering regardless
  // of current state. This addresses a race condition when suspend() is called
  // after resume() but before the state has transitioned to "running".
  if (is_interrupted_while_suspended_) {
    should_transition_to_running_after_interruption_ = false;
  }
  destinationNode()->GetAudioDestinationHandler().StopRendering();

  ClearAudibilityState();

  if (ContextState() == V8AudioContextState::Enum::kRunning ||
      ContextState() == V8AudioContextState::Enum::kInterrupted) {
    SetContextState(V8AudioContextState::Enum::kSuspended);
  }
}

void AudioContext::SetVolumeMultiplier(double multiplier) {
  volume_multiplier_ = multiplier;
}

V8AudioContextState AudioContext::state() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(main_thread_sequence_checker_);

  // Track state reads during pending async transitions after construction and
  // after suspend(). Previously the state was updated immediately, but when
  // the AudioContextAsyncStateTransitions feature is enabled, the old state
  // is returned until the transition completes.
  // To measure existing usage even with the feature disabled, construction
  // and suspend() set the flag pending_initial_transition_to_running_ or
  // increase the counter pending_transition_to_suspend_count_, and clear the
  // flag or decrease the counter asynchronously to keep the pending state
  // transition window.
  if (pending_transition_to_suspend_count_ > 0) {
    UseCounter::Count(
        GetExecutionContext(),
        WebFeature::kAudioContextAsyncTransitionToSuspendedStateRead);
  } else if (pending_initial_transition_to_running_) {
    UseCounter::Count(
        GetExecutionContext(),
        WebFeature::kAudioContextAsyncTransitionToRunningStateRead);
  }
  return BaseAudioContext::state();
}

double AudioContext::baseLatency() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(main_thread_sequence_checker_);
  DCHECK(destinationNode());

  return base_latency_;
}

double AudioContext::outputLatency() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(main_thread_sequence_checker_);
  DCHECK(destinationNode());

  DeferredTaskHandler::GraphAutoLocker locker(GetDeferredTaskHandler());

  double factor = GetOutputLatencyQuantizingFactor();
  return std::round(output_position_.hardware_output_latency / factor) * factor;
}

AudioPlaybackStats* AudioContext::playbackStats() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(main_thread_sequence_checker_);
  if (!audio_playback_stats_) {
    audio_playback_stats_ = MakeGarbageCollected<AudioPlaybackStats>(this);
  }
  return audio_playback_stats_.Get();
}


ScriptPromise<IDLUndefined> AudioContext::setSinkId(
    ScriptState* script_state,
    const V8UnionAudioSinkOptionsOrString* v8_sink_id,
    ExceptionState& exception_state) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(main_thread_sequence_checker_);

  // setSinkId invoked from a detached document should throw kInvalidStateError
  // DOMException.
  if (!GetExecutionContext()) {
    return ScriptPromise<IDLUndefined>::RejectWithDOMException(
        script_state, MakeGarbageCollected<DOMException>(
                          DOMExceptionCode::kInvalidStateError,
                          "Cannot proceed setSinkId on a detached document."));
  }

  const auto& frame_token =
      To<LocalDOMWindow>(GetExecutionContext())->GetLocalFrameToken();
  WebAudioSinkDescriptor sink_descriptor =
      v8_sink_id->GetContentType() ==
              V8UnionAudioSinkOptionsOrString::ContentType::kAudioSinkOptions
          ? WebAudioSinkDescriptor(frame_token)
          : WebAudioSinkDescriptor(v8_sink_id->GetAsString(), frame_token);
  TRACE_EVENT1("webaudio", "AudioContext::setSinkId", "sink_id",
               audio_utilities::GetSinkIdForTracing(sink_descriptor));

  // setSinkId invoked from a closed AudioContext should throw
  // kInvalidStateError DOMException.
  if (ContextState() == V8AudioContextState::Enum::kClosed) {
    return ScriptPromise<IDLUndefined>::RejectWithDOMException(
        script_state,
        MakeGarbageCollected<DOMException>(
            DOMExceptionCode::kInvalidStateError,
            "Cannot proceed setSinkId on a closed AudioContext."));
  }

  if (!GetExecutionContext()->IsFeatureEnabled(
          network::mojom::PermissionsPolicyFeature::kSpeakerSelection)) {
    return ScriptPromise<IDLUndefined>::RejectWithDOMException(
        script_state, MakeGarbageCollected<DOMException>(
                          DOMExceptionCode::kNotAllowedError,
                          "Permissions-Policy disallows speaker selection."));
  }

  SetSinkIdResolver* resolver =
      MakeGarbageCollected<SetSinkIdResolver>(script_state, *this, *v8_sink_id);
  auto promise = resolver->GetPromise();

  set_sink_id_resolvers_.push_back(resolver);

  // Lazily initializes MediaDeviceService upon setSinkId() call.
  if (!is_media_device_service_initialized_) {
    InitializeMediaDeviceService();
  } else {
    // MediaDeviceService is initialized, so we can start a resolver if it is
    // the only request in the queue.
    if (set_sink_id_resolvers_.size() == 1 &&
        (pending_device_list_updates_ == 0)) {
      resolver->Start();
    }
  }

  return promise;
}

MediaElementAudioSourceNode* AudioContext::createMediaElementSource(
    HTMLMediaElement* media_element,
    ExceptionState& exception_state) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(main_thread_sequence_checker_);

  return MediaElementAudioSourceNode::Create(*this, *media_element,
                                             exception_state);
}

MediaStreamAudioSourceNode* AudioContext::createMediaStreamSource(
    MediaStream* media_stream,
    ExceptionState& exception_state) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(main_thread_sequence_checker_);

  return MediaStreamAudioSourceNode::Create(*this, *media_stream,
                                            exception_state);
}

MediaStreamAudioDestinationNode* AudioContext::createMediaStreamDestination(
    ExceptionState& exception_state) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(main_thread_sequence_checker_);

  // Set number of output channels to stereo by default.
  return MediaStreamAudioDestinationNode::Create(*this, 2, exception_state);
}

void AudioContext::NotifySourceNodeStart() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(main_thread_sequence_checker_);

  // Do nothing when the context is already closed. (crbug.com/1292101)
  if (ContextState() == V8AudioContextState::Enum::kClosed) {
    return;
  }

  source_node_started_ = true;
  if (!user_gesture_required_) {
    return;
  }

  MaybeAllowAutoplayWithUnlockType(AutoplayUnlockType::kSourceNodeStart);

  if (ContextState() == V8AudioContextState::Enum::kSuspended &&
      !suspended_by_user_ && IsAllowedToStart()) {
    StartRendering();
    SetContextState(V8AudioContextState::Enum::kRunning);

    ResolvePendingResumeResolvers();
  }
}

AutoplayPolicy::Type AudioContext::GetAutoplayPolicy() const {
  LocalDOMWindow* window = GetWindow();
  DCHECK(window);

  return AutoplayPolicy::GetAutoplayPolicyForDocument(*window->document());
}

bool AudioContext::AreAutoplayRequirementsFulfilled() const {
  DCHECK(GetWindow());

  switch (GetAutoplayPolicy()) {
    case AutoplayPolicy::Type::kNoUserGestureRequired:
      return true;
    case AutoplayPolicy::Type::kUserGestureRequired: {
      // user_gesture_required_ can remain set after the temporary restriction
      // clears. This policy only requires a gesture for cross-origin frames.
      LocalFrame* frame = GetWindow()->GetFrame();
      return !frame->IsCrossOriginToOutermostMainFrame() ||
             LocalFrame::HasTransientUserActivation(frame);
    }
    case AutoplayPolicy::Type::kDocumentUserActivationRequired:
      return AutoplayPolicy::IsDocumentAllowedToPlay(*GetWindow()->document());
  }

  NOTREACHED();
}

void AudioContext::MaybeAllowAutoplayWithUnlockType(AutoplayUnlockType type) {
  if (!user_gesture_required_ ||
      AutoplayPolicy::ShouldBlockForInitialAutoplayRestriction(
          *GetWindow()->document()) ||
      !AreAutoplayRequirementsFulfilled()) {
    return;
  }

  DCHECK(!autoplay_status_.has_value() ||
         autoplay_status_ != AutoplayStatus::kSucceeded);

  user_gesture_required_ = false;
  autoplay_status_ = AutoplayStatus::kSucceeded;

  DCHECK(!autoplay_unlock_type_.has_value());
  autoplay_unlock_type_ = type;
}

void AudioContext::UpdateAutoplayRequirement() {
  LocalDOMWindow* window = GetWindow();
  if (!window) {
    return;
  }

  if (AutoplayPolicy::ShouldBlockForInitialAutoplayRestriction(
          *window->document())) {
    autoplay_status_ = AutoplayStatus::kFailed;
    user_gesture_required_ = true;
  }

  switch (GetAutoplayPolicy()) {
    case AutoplayPolicy::Type::kNoUserGestureRequired:
      break;
    case AutoplayPolicy::Type::kUserGestureRequired:
      if (window->GetFrame() &&
          window->GetFrame()->IsCrossOriginToOutermostMainFrame()) {
        autoplay_status_ = AutoplayStatus::kFailed;
        user_gesture_required_ = true;
      }
      break;
    case AutoplayPolicy::Type::kDocumentUserActivationRequired:
      autoplay_status_ = AutoplayStatus::kFailed;
      user_gesture_required_ = true;
      break;
  }
}

bool AudioContext::IsAllowedToStart(bool should_suppress_warning) const {
  if (blocked_by_prerendering_) {
    // In prerendering, the AudioContext will not start rendering. See:
    // https://wicg.github.io/nav-speculation/prerendering.html#web-audio-patch
    return false;
  }

  // Prefer the normal policy's warning if it would independently block
  // playback.
  if (AutoplayPolicy::ShouldBlockForInitialAutoplayRestriction(
          *GetWindow()->document()) &&
      (!user_gesture_required_ || AreAutoplayRequirementsFulfilled())) {
    if (!should_suppress_warning) {
      GetWindow()->AddConsoleMessage(MakeGarbageCollected<ConsoleMessage>(
          mojom::blink::ConsoleMessageSource::kOther,
          mojom::blink::ConsoleMessageLevel::kWarning,
          "The AudioContext was not allowed to start because autoplay is "
          "temporarily blocked after session restore. Resume or recreate it "
          "after a user gesture in the page."));
    }
    return false;
  }

  if (!user_gesture_required_) {
    return true;
  }

  LocalDOMWindow* window = To<LocalDOMWindow>(GetExecutionContext());
  DCHECK(window);

  switch (GetAutoplayPolicy()) {
    case AutoplayPolicy::Type::kNoUserGestureRequired:
      NOTREACHED();
    case AutoplayPolicy::Type::kUserGestureRequired:
      DCHECK(window->GetFrame());
      DCHECK(window->GetFrame()->IsCrossOriginToOutermostMainFrame());
      if (!should_suppress_warning) {
        window->AddConsoleMessage(MakeGarbageCollected<ConsoleMessage>(
            mojom::blink::ConsoleMessageSource::kOther,
            mojom::blink::ConsoleMessageLevel::kWarning,
            "The AudioContext was not allowed to start. It must be resumed (or "
            "created) from a user gesture event handler. "
            "https://developer.chrome.com/blog/autoplay/#web_audio"));
      }
      break;
    case AutoplayPolicy::Type::kDocumentUserActivationRequired:
      if (!should_suppress_warning) {
        window->AddConsoleMessage(MakeGarbageCollected<ConsoleMessage>(
            mojom::blink::ConsoleMessageSource::kOther,
            mojom::blink::ConsoleMessageLevel::kWarning,
            "The AudioContext was not allowed to start. It must be resumed (or "
            "created) after a user gesture on the page. "
            "https://developer.chrome.com/blog/autoplay/#web_audio"));
      }
      break;
  }

  return false;
}

void AudioContext::RecordAutoplayMetrics() {
  if (!autoplay_status_.has_value() || !GetWindow()) {
    return;
  }

  ukm::UkmRecorder* ukm_recorder = GetWindow()->UkmRecorder();
  DCHECK(ukm_recorder);
  ukm::builders::Media_Autoplay_AudioContext(GetWindow()->UkmSourceID())
      .SetStatus(static_cast<int>(autoplay_status_.value()))
      .SetUnlockType(autoplay_unlock_type_
                         ? static_cast<int>(autoplay_unlock_type_.value())
                         : -1)
      .SetSourceNodeStarted(source_node_started_)
      .Record(ukm_recorder);

  // Record autoplay_status_ value.
  base::UmaHistogramEnumeration("WebAudio.Autoplay", autoplay_status_.value());

  if (GetWindow()->GetFrame() &&
      GetWindow()->GetFrame()->IsCrossOriginToOutermostMainFrame()) {
    base::UmaHistogramEnumeration("WebAudio.Autoplay.CrossOrigin",
                                  autoplay_status_.value());
  }

  autoplay_status_.reset();

  // Record autoplay_unlock_type_ value.
  if (autoplay_unlock_type_.has_value()) {
    base::UmaHistogramEnumeration("WebAudio.Autoplay.UnlockType",
                                  autoplay_unlock_type_.value());

    autoplay_unlock_type_.reset();
  }
}

void AudioContext::ContextLifecycleStateChanged(
    mojom::blink::FrameLifecycleState state) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(main_thread_sequence_checker_);
  BaseAudioContext::ContextLifecycleStateChanged(state);
  if (state == mojom::blink::FrameLifecycleState::kFrozen) {
    ClearAudibilityState();
  }
}

void AudioContext::ContextDestroyed() {
  permission_receiver_.reset();
  Uninitialize();
}

bool AudioContext::HasPendingActivity() const {
  // There's no pending activity if the context is closed.
  if (ContextState() == V8AudioContextState::Enum::kClosed) {
    return false;
  }
  // Suspended contexts count as having activity even though they are basically
  // idle with nothing going on. However, they can be resumed at any time, so we
  // don't want contexts going away prematurely.
  return BaseAudioContext::HasPendingActivity() ||
         permission_receiver_.is_bound();
}

RealtimeAudioDestinationNode* AudioContext::destinationNode() const {
  return static_cast<RealtimeAudioDestinationNode*>(
      BaseAudioContext::destinationNode());
}

bool AudioContext::HandlePreRenderTasks(
    uint32_t frames_to_process,
    const AudioIOPosition* output_position,
    const AudioCallbackMetric* metric,
    base::TimeDelta playout_delay,
    const media::AudioGlitchInfo& glitch_info) {
  DCHECK(IsAudioThread());

  bool is_stat_collection_allowed =
      stats_update_restrictor_->IsVisibleOrHasPermission();

  if (is_stat_collection_allowed) {
    pending_audio_frame_stats_.Update(frames_to_process, sampleRate(),
                                      playout_delay, glitch_info);
  }

  // At the beginning of every render quantum, try to update the internal
  // rendering graph state (from main thread changes).  It's OK if the lock is
  // not acquired, we'll just take slightly longer to pick up the changes.
  DeferredTaskHandler::GraphAutoTryLocker try_locker(GetDeferredTaskHandler());
  if (try_locker.IsAcquired()) {
    GetDeferredTaskHandler().HandleDeferredTasks();

    ScheduleCleanupPendingResumePromisesOnMainThread();

    // Check to see if source nodes can be stopped because the end time has
    // passed.
    HandleStoppableSourceNodes();

    // Update the dirty state of the AudioListenerHandler.
    listener()->Handler().UpdateState();

    // Update output timestamp and metric. The timestamp of what is currently
    // being played (e.g. getOutputTimestamp().contextTime) cannot be later
    // than what is being rendered. (AudioContext.currentTime)
    output_position_ = *output_position;
    if (output_position_.position > currentTime()) {
      output_position_.position = currentTime();
    }

    callback_metric_ = *metric;

    if (is_stat_collection_allowed &&
        stats_update_restrictor_->CheckAndConsumeRateLimit()) {
      audio_frame_stats_.Absorb(pending_audio_frame_stats_);
    }
  }

  // Realtime context ignores the return result, but return true, just in case.
  return true;
}

void AudioContext::NotifyAudibleAudioStarted(unsigned sequence_id) {
  DCHECK(IsMainThread());
  // Discard the task if a lifecycle transition (suspend/close) has occurred
  // since it was posted from the audio thread.
  if (sequence_id != audibility_sequence_id_.load(std::memory_order_relaxed)) {
    return;
  }
  if (ContextState() != V8AudioContextState::Enum::kRunning) {
    return;
  }
  if (!audible_start_timestamp_.is_null()) {
    return;
  }
  audible_start_timestamp_ = base::TimeTicks::Now();

  EnsureAudioContextManagerService();
  if (audio_context_manager_.is_bound()) {
    audio_context_manager_->AudioContextAudiblePlaybackStarted(context_id_);
  }

  EnsureMediaPlayerConnection();
  if (media_player_observer_.is_bound()) {
    media_player_observer_->OnMediaMetadataChanged(
        /*has_audio=*/true, /*has_video=*/false,
        media::MediaContentType::kAmbient);
    media_player_observer_->OnMediaPlaying();
  }
}

void AudioContext::HandlePostRenderTasks() {
  DCHECK(IsAudioThread());

  // The lock will very rarely be contended and this method is called
  // frequently.  If the lock is not acquired there will be some nodes which
  // will take slightly longer than usual to be deleted or removed from the
  // render graph (in which case they'll render silence).
  DeferredTaskHandler::GraphAutoTryLocker try_locker(GetDeferredTaskHandler());
  if (try_locker.IsAcquired()) {
    // Take care of AudioNode tasks if the lock failed to be acquired
    // previously.
    GetDeferredTaskHandler().BreakConnections();

    GetDeferredTaskHandler().HandleDeferredTasks();
    GetDeferredTaskHandler().RequestToDeleteHandlersOnMainThread();
  }
}

void AudioContext::HandleAudibility(AudioBus* destination_bus) {
  DCHECK(IsAudioThread());

  bool is_audible = IsAudible(destination_bus);
  double silence_time = 0.0;

  if (is_audible) {
    ++total_audible_renders_;
    accumulated_silence_time_.store(0.0, std::memory_order_relaxed);
  } else if (use_audibility_hysteresis_) {
    silence_time =
        accumulated_silence_time_.load(std::memory_order_relaxed) +
        destination_bus->length() / static_cast<double>(sampleRate());
    accumulated_silence_time_.store(silence_time, std::memory_order_relaxed);
  }

  unsigned sequence_id =
      audibility_sequence_id_.load(std::memory_order_relaxed);
  bool previous_audible = was_audible_.load(std::memory_order_relaxed);
  bool new_audible_state = previous_audible;
  if (is_audible) {
    new_audible_state = true;
  } else if (!use_audibility_hysteresis_ ||
             silence_time >= kSilenceThresholdSeconds) {
    new_audible_state = false;
  }

  if (previous_audible != new_audible_state) {
    was_audible_.store(new_audible_state, std::memory_order_relaxed);
    if (new_audible_state) {
      PostCrossThreadTask(
          *task_runner_, FROM_HERE,
          CrossThreadBindOnce(&AudioContext::NotifyAudibleAudioStarted,
                              WrapCrossThreadPersistent(this), sequence_id));
    } else {
      PostCrossThreadTask(
          *task_runner_, FROM_HERE,
          CrossThreadBindOnce(&AudioContext::NotifyAudibleAudioStopped,
                              WrapCrossThreadPersistent(this), sequence_id,
                              silence_time));
    }
  }
}

void AudioContext::HandleVolumeMultiplier(AudioBus* destination_bus) {
  if (volume_multiplier_ != 1.0) {
    destination_bus->Scale(volume_multiplier_);
  }
}

void AudioContext::ClearAudibilityState() {
  DCHECK(IsMainThread());
  was_audible_.store(false, std::memory_order_relaxed);

  double silence_time =
      use_audibility_hysteresis_
          ? accumulated_silence_time_.load(std::memory_order_relaxed)
          : 0.0;
  accumulated_silence_time_.store(0.0, std::memory_order_relaxed);
  // Increment the sequence ID to invalidate any pending stale async tasks.
  unsigned current_sequence_id =
      audibility_sequence_id_.fetch_add(1, std::memory_order_relaxed) + 1;

  // If the context was actively playing audible audio when suspended or
  // closed, we must notify the browser that it has stopped playing.
  if (!audible_start_timestamp_.is_null()) {
    NotifyAudibleAudioStopped(current_sequence_id, silence_time);
  }
}

void AudioContext::NotifyAudibleAudioStopped(unsigned sequence_id,
                                             double silence_time) {
  DCHECK(IsMainThread());
  // Discard the task if a lifecycle transition (suspend/close) has occurred
  // since it was posted from the audio thread.
  if (sequence_id != audibility_sequence_id_.load(std::memory_order_relaxed)) {
    return;
  }
  if (audible_start_timestamp_.is_null()) {
    return;
  }

  base::TimeDelta duration = base::TimeTicks::Now() - audible_start_timestamp_;
  duration =
      std::max(base::TimeDelta(), duration - base::Seconds(silence_time));
  total_audible_duration_ += duration;
  audible_start_timestamp_ = base::TimeTicks();

  EnsureAudioContextManagerService();
  if (audio_context_manager_.is_bound()) {
    audio_context_manager_->AudioContextAudiblePlaybackStopped(context_id_);
  }

  EnsureMediaPlayerConnection();
  if (media_player_observer_.is_bound()) {
    media_player_observer_->OnMediaMetadataChanged(
        /*has_audio=*/false, /*has_video=*/false,
        media::MediaContentType::kAmbient);
  }
}

void AudioContext::EnsureAudioContextManagerService() {
  if (audio_context_manager_.is_bound() || !GetWindow() ||
      !GetWindow()->GetFrame()) {
    return;
  }

  GetWindow()->GetFrame()->GetBrowserInterfaceBroker().GetInterface(
      mojo::GenericPendingReceiver(
          audio_context_manager_.BindNewPipeAndPassReceiver(
              GetWindow()->GetTaskRunner(TaskType::kInternalMedia))));

  audio_context_manager_.set_disconnect_handler(blink::BindOnce(
      &AudioContext::OnAudioContextManagerServiceConnectionError,
      WrapWeakPersistent(this)));
}

void AudioContext::OnAudioContextManagerServiceConnectionError() {
  audio_context_manager_.reset();
}

AudioCallbackMetric AudioContext::GetCallbackMetric() const {
  // Return a copy under the graph lock because returning a reference would
  // allow seeing the audio thread changing the struct values. This method
  // gets called once per second and the size of the struct is small, so
  // creating a copy is acceptable here.
  DeferredTaskHandler::GraphAutoLocker locker(GetDeferredTaskHandler());
  return callback_metric_;
}

base::TimeDelta AudioContext::PlatformBufferDuration() const {
  return destinationNode()
      ->GetAudioDestinationHandler()
      .GetPlatformBufferDuration();
}

void AudioContext::OnPermissionStatusChange(
    mojom::blink::PermissionStatusWithDetailsPtr status) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(main_thread_sequence_checker_);

  stats_update_restrictor_->SetCapturePermission(status->status);
  microphone_permission_status_ = status->status;
  if (is_media_device_service_initialized_) {
    CHECK_LT(pending_device_list_updates_, std::numeric_limits<int>::max());
    pending_device_list_updates_++;
    media_device_service_->EnumerateDevices(
        /* audio input */ false,
        /* video input */ false,
        /* audio output */ true,
        /* request_video_input_capabilities */ false,
        /* request_audio_input_capabilities */ false,
        blink::BindOnce(&AudioContext::DevicesEnumerated,
                        WrapWeakPersistent(this)));
  }
}

void AudioContext::DidInitialPermissionCheck(
    mojom::blink::PermissionDescriptorPtr descriptor,
    mojom::blink::PermissionStatusWithDetailsPtr status_with_details) {
  if (ContextState() == V8AudioContextState::Enum::kClosed) {
    return;
  }

  mojom::blink::PermissionStatus status = status_with_details->status;
  if (descriptor->name == mojom::blink::PermissionName::AUDIO_CAPTURE &&
      status == mojom::blink::PermissionStatus::GRANTED) {
    // If the initial permission check is successful, the current implementation
    // avoids listening the future permission change in this AudioContext's
    // lifetime. This is acceptable because the current UI pattern asks to
    // reload the page when the permission is taken away.
    stats_update_restrictor_->SetCapturePermission(status);
    microphone_permission_status_ = status;
    permission_receiver_.reset();
    return;
  }

  // The initial permission check failed, start listening the future permission
  // change.
  DCHECK(permission_service_.is_bound());
  mojo::PendingRemote<mojom::blink::PermissionObserver> observer;
  permission_receiver_.Bind(
      observer.InitWithNewPipeAndPassReceiver(),
      GetExecutionContext()->GetTaskRunner(TaskType::kPermission));
  permission_service_->AddPermissionObserver(
      CreatePermissionDescriptor(mojom::blink::PermissionName::AUDIO_CAPTURE),
      mojom::blink::PermissionStatusWithDetails::New(
          microphone_permission_status_, nullptr),
      std::move(observer));
}

double AudioContext::GetOutputLatencyQuantizingFactor() const {
  return microphone_permission_status_ ==
                 mojom::blink::PermissionStatus::GRANTED
             ? kOutputLatencyMaxPrecisionFactor
             : kOutputLatencyQuatizingFactor;
}

void AudioContext::NotifySetSinkIdBegins() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(main_thread_sequence_checker_);

  // This performs step 5 to 9 from the second part of setSinkId() algorithm:
  // https://webaudio.github.io/web-audio-api/#dom-audiocontext-setsinkid-domstring-or-audiosinkoptions-sinkid
  sink_transition_flag_was_running_ =
      ContextState() == V8AudioContextState::Enum::kRunning;
  destinationNode()->GetAudioDestinationHandler().StopRendering();
  if (sink_transition_flag_was_running_) {
    SetContextState(V8AudioContextState::Enum::kSuspended);
  }
}

void AudioContext::NotifySetSinkIdIsDone(
    WebAudioSinkDescriptor pending_sink_descriptor,
    ScriptState* script_state,
    SetSinkIdResolver* resolver) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(main_thread_sequence_checker_);
  TRACE_EVENT1("webaudio", "AudioContext::NotifySetSinkIdIsDone", "sink_id",
               audio_utilities::GetSinkIdForTracing(pending_sink_descriptor));

  sink_descriptor_ = pending_sink_descriptor;

  if (sink_transition_flag_was_running_) {
    destinationNode()->GetAudioDestinationHandler().StartRendering();
  }

  // The sink ID was given and has been accepted; it will be used as an output
  // audio device.
  is_sink_id_given_ = true;

  // This performs steps 11 and 12 from the second part of the setSinkId()
  // algorithm:
  // https://webaudio.github.io/web-audio-api/#dom-audiocontext-setsinkid-domstring-or-audiosinkoptions-sinkid
  UpdateV8SinkId();

  DCHECK(resolver);
  resolver->Resolve();

  // Dispatch the sinkchange event in a separate task to allow the microtasks
  // queued by the promise resolution above to execute first.
  ExecutionContext* execution_context = ExecutionContext::From(script_state);
  DCHECK(execution_context);
  DCHECK(!is_sink_change_event_pending_);
  is_sink_change_event_pending_ = true;
  execution_context->GetTaskRunner(TaskType::kMediaElementEvent)
      ->PostTask(FROM_HERE,
                 blink::BindOnce(&AudioContext::DispatchSinkChangeEvent,
                                 WrapWeakPersistent(this),
                                 WrapPersistent(script_state)));
}

void AudioContext::DispatchSinkChangeEvent(ScriptState* script_state) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(main_thread_sequence_checker_);
  if (IsContextCleared()) {
    is_sink_change_event_pending_ = false;
    return;
  }

  if (script_state->ContextIsValid()) {
    ScriptState::Scope scope(script_state);
    DispatchEvent(*Event::Create(event_type_names::kSinkchange));
  }

  if (sink_transition_flag_was_running_) {
    SetContextState(V8AudioContextState::Enum::kRunning);
    sink_transition_flag_was_running_ = false;
  }

  is_sink_change_event_pending_ = false;
  ScheduleNextSetSinkIdResolver();
}

void AudioContext::ScheduleNextSetSinkIdResolver() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(main_thread_sequence_checker_);
  if (IsContextCleared() || set_sink_id_resolvers_.empty() ||
      pending_device_list_updates_ != 0 || is_sink_change_event_pending_) {
    return;
  }

  if (ExecutionContext* execution_context = GetExecutionContext()) {
    // Prevent potential stack overflow under heavy load by scheduling the next
    // resolver start asynchronously instead of invoking it directly.
    execution_context->GetTaskRunner(TaskType::kMediaElementEvent)
        ->PostTask(FROM_HERE,
                   blink::BindOnce(&SetSinkIdResolver::Start,
                                   WrapWeakPersistent(
                                       set_sink_id_resolvers_.front().Get())));
  }
}

void AudioContext::InitializeMediaDeviceService() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(main_thread_sequence_checker_);

  auto* execution_context = GetExecutionContext();

  execution_context->GetBrowserInterfaceBroker().GetInterface(
      media_device_service_.BindNewPipeAndPassReceiver(
          execution_context->GetTaskRunner(TaskType::kInternalMediaRealTime)));

  media_device_service_->AddMediaDevicesListener(
      /* audio input */ true,
      /* video input */ false,
      /* audio output */ true,
      media_device_service_receiver_.BindNewPipeAndPassRemote(
          execution_context->GetTaskRunner(TaskType::kInternalMediaRealTime)));

  is_media_device_service_initialized_ = true;

  CHECK_LT(pending_device_list_updates_, std::numeric_limits<int>::max());
  pending_device_list_updates_++;
  media_device_service_->EnumerateDevices(
      /* audio input */ false,
      /* video input */ false,
      /* audio output */ true,
      /* request_video_input_capabilities */ false,
      /* request_audio_input_capabilities */ false,
      blink::BindOnce(&AudioContext::DevicesEnumerated,
                      WrapWeakPersistent(this)));
}

void AudioContext::DevicesEnumerated(
    const Vector<Vector<WebMediaDeviceInfo>>& enumeration,
    Vector<mojom::blink::VideoInputDeviceCapabilitiesPtr>
        video_input_capabilities,
    Vector<mojom::blink::AudioInputDeviceCapabilitiesPtr>
        audio_input_capabilities) {
  Vector<WebMediaDeviceInfo> output_devices =
      enumeration[static_cast<wtf_size_t>(
          mojom::blink::MediaDeviceType::kMediaAudioOutput)];

  TRACE_EVENT1("webaudio", "AudioContext::DevicesEnumerated",
               "DeviceEnumeration",
               audio_utilities::GetDeviceEnumerationForTracing(output_devices));

  UpdateOutputDeviceList(mojom::blink::MediaDeviceType::kMediaAudioOutput,
                         output_devices);

  CHECK_GT(pending_device_list_updates_, 0);
  pending_device_list_updates_--;

  // Start the first resolver in the queue once `output_device_ids_` is
  // initialized from `UpdateOutputDeviceList()` above.
  if (!set_sink_id_resolvers_.empty() && (pending_device_list_updates_ == 0)) {
    set_sink_id_resolvers_.front()->Start();
  }
}

void AudioContext::OnDevicesChanged(mojom::blink::MediaDeviceType device_type,
                                    const Vector<WebMediaDeviceInfo>& devices,
                                    bool /*has_permission*/) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(main_thread_sequence_checker_);
  // AudioContext does not dispatch devicechange events; it only uses the
  // browser-redacted `devices` list to track valid output sink IDs and detect
  // when the active sink disconnects.
  UpdateOutputDeviceList(device_type, devices);
}

void AudioContext::UpdateOutputDeviceList(
    mojom::blink::MediaDeviceType device_type,
    const Vector<WebMediaDeviceInfo>& devices) {
  SendLogMessage(__func__, "");

  if (device_type == mojom::blink::MediaDeviceType::kMediaAudioOutput) {
    output_device_ids_.clear();
    for (const auto& device : devices) {
      if (device.device_id == media::AudioDeviceDescription::kDefaultDeviceId) {
        // Use the empty string to represent the default audio sink.
        output_device_ids_.insert(g_empty_string);
        output_device_ids_.insert(
            String(media::AudioDeviceDescription::kDefaultDeviceId));
      } else {
        output_device_ids_.insert(String::FromUtf8(device.device_id));
      }
    }
  }

  // If the device in use was disconnected (i.e. the current `sink_descriptor_`
  // is invalid), we need to decide how to handle the rendering.
  if (!IsValidSinkDescriptor(sink_descriptor_)) {
    SendLogMessage(__func__, "=> invalid sink descriptor");
    if (is_sink_id_given_) {
      // If the user's intent is to select a specific output device, do not
      // fallback to the default audio device. Invoke `RenderError` routine
      // instead.
      SendLogMessage(__func__,
                     "=> sink was explicitly specified, throwing error.");
      HandleRenderError();
    } else {
      // If there was no sink selected, manually call `SetSinkDescriptor()` to
      // fallback to the default audio output device to keep the audio playing.
      SendLogMessage(__func__,
                     "=> sink was not explicitly specified, falling back to "
                     "default sink.");
      DispatchEvent(*Event::Create(event_type_names::kError));
      GetExecutionContext()->AddConsoleMessage(MakeGarbageCollected<
                                               ConsoleMessage>(
          mojom::ConsoleMessageSource::kOther,
          mojom::ConsoleMessageLevel::kInfo,
          StrCat(
              {"[AudioContext] Fallback to the default device due to an invalid"
               " audio device change. (",
               String(sink_descriptor_.SinkId().Utf8()), ")"})));
      sink_descriptor_ = WebAudioSinkDescriptor(
          g_empty_string,
          To<LocalDOMWindow>(GetExecutionContext())->GetLocalFrameToken());
      auto* destination_node = destinationNode();
      if (destination_node) {
        destination_node->SetSinkDescriptor(sink_descriptor_,
                                            base::DoNothing());
      }
      UpdateV8SinkId();
    }
  }
}

void AudioContext::OnFrameHidden() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(main_thread_sequence_checker_);
  TRACE_EVENT1("webaudio", __func__, "UUID", Uuid());

  if (is_frame_hidden_.has_value() && is_frame_hidden_.value()) {
    return;
  }

  bool was_visibility_unknown = !is_frame_hidden_.has_value();
  is_frame_hidden_ = true;

  if (should_interrupt_when_frame_is_hidden_) {
    if (was_visibility_unknown && !deferred_resume_resolvers_.empty()) {
      ProcessDeferredResume();
    } else {
      // The frame is not rendered, so the audio context should be suspended.
      StartContextInterruption();
      RecordMediaPlaybackInterruptionType(
          AudioContextInterruptionType::kFrameHiddenWhilePlaying);
    }
  }
}

void AudioContext::OnFrameShown() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(main_thread_sequence_checker_);
  TRACE_EVENT1("webaudio", __func__, "UUID", Uuid());

  if (is_frame_hidden_.has_value() && !is_frame_hidden_.value()) {
    return;
  }

  bool was_visibility_unknown = !is_frame_hidden_.has_value();
  is_frame_hidden_ = false;

  if (should_interrupt_when_frame_is_hidden_) {
    // The frame is rendered, so the audio context should be resumed.
    EndContextInterruption();
    if (was_visibility_unknown && !deferred_resume_resolvers_.empty()) {
      ProcessDeferredResume();
    }
  }
}

void AudioContext::PageVisibilityChanged() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(main_thread_sequence_checker_);
  stats_update_restrictor_->SetVisible(GetPage() && GetPage()->IsPageVisible());
}

void AudioContext::UninitializeMediaDeviceService() {
  if (media_device_service_.is_bound()) {
    media_device_service_.reset();
  }
  if (media_device_service_receiver_.is_bound()) {
    media_device_service_receiver_.reset();
  }
  output_device_ids_.clear();
}

void AudioContext::UpdateV8SinkId() {
  if (sink_descriptor_.Type() ==
      WebAudioSinkDescriptor::AudioSinkType::kSilent) {
    v8_sink_id_->Set(AudioSinkInfo::Create(String("none")));
  } else {
    v8_sink_id_->Set(sink_descriptor_.SinkId());
  }
}

bool AudioContext::IsValidSinkDescriptor(
    const WebAudioSinkDescriptor& sink_descriptor) const {
  return sink_descriptor.Type() ==
             WebAudioSinkDescriptor::AudioSinkType::kSilent ||
         output_device_ids_.Contains(sink_descriptor.SinkId());
}

void AudioContext::OnRenderError() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(main_thread_sequence_checker_);

  CHECK(GetExecutionContext());
  render_error_occurred_ = true;
  GetExecutionContext()
      ->GetTaskRunner(TaskType::kMediaElementEvent)
      ->PostTask(FROM_HERE, blink::BindOnce(&AudioContext::HandleRenderError,
                                            WrapPersistent(this)));
}

void AudioContext::ResumeOnPrerenderActivation() {
  CHECK(blocked_by_prerendering_);
  TRACE_EVENT2("webaudio", __func__, "UUID", Uuid(), "state",
               static_cast<int>(ContextState()));
  blocked_by_prerendering_ = false;

  // Re-evaluate autoplay policy on activation.
  UpdateAutoplayRequirement();

  switch (ContextState()) {
    case V8AudioContextState::Enum::kSuspended:
      MaybeAllowAutoplayWithUnlockType(AutoplayUnlockType::kContextConstructor);
      if (!suspended_by_user_ &&
          IsAllowedToStart(/*should_suppress_warning=*/false)) {
        StartRendering();
        ScheduleInitialTransitionToRunning();
      }
      break;
    case V8AudioContextState::Enum::kRunning:
      NOTREACHED();
    case V8AudioContextState::Enum::kClosed:
    // Prerender activation doesn't automatically resume audio playback
    // when the context is in the `interrupted` state.
    // TODO(crbug.com/374805121): Add the spec URL for this interruption
    // behavior when it has been published.
    case V8AudioContextState::Enum::kInterrupted:
      break;
  }
}

void AudioContext::TransferAudioFrameStatsTo(
    AudioFrameStatsAccumulator& receiver) {
  DeferredTaskHandler::GraphAutoLocker locker(GetDeferredTaskHandler());
  receiver.Absorb(audio_frame_stats_);
}

int AudioContext::PendingDeviceListUpdates() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(main_thread_sequence_checker_);

  return pending_device_list_updates_;
}

void AudioContext::StartContextInterruption() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(main_thread_sequence_checker_);
  TRACE_EVENT2("webaudio", __func__, "UUID", Uuid(), "state",
               static_cast<int>(ContextState()));
  SendLogMessage(__func__, "");
  V8AudioContextState::Enum context_state = ContextState();
  if (context_state == V8AudioContextState::Enum::kClosed ||
      context_state == V8AudioContextState::Enum::kInterrupted) {
    return;
  }

  if (context_state == V8AudioContextState::Enum::kRunning) {
    // The context is running, so we need to stop the rendering.
    destinationNode()->GetAudioDestinationHandler().StopRendering();
    ClearAudibilityState();
    should_transition_to_running_after_interruption_ = true;
    SetContextState(V8AudioContextState::Enum::kInterrupted);
  }

  // If the context is suspended, we don't make the transition to interrupted
  // state, because of privacy reasons. The suspended->interrupted transition is
  // only made when resumeContext() is called during an ongoing interruption.
  is_interrupted_while_suspended_ = true;
}

void AudioContext::EndContextInterruption() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(main_thread_sequence_checker_);
  TRACE_EVENT2("webaudio", __func__, "UUID", Uuid(), "state",
               static_cast<int>(ContextState()));
  SendLogMessage(__func__, "");
  is_interrupted_while_suspended_ = false;
  if (ContextState() == V8AudioContextState::Enum::kClosed) {
    return;
  }

  if (should_transition_to_running_after_interruption_) {
    destinationNode()->GetAudioDestinationHandler().StartRendering();
    should_transition_to_running_after_interruption_ = false;
    SetContextState(V8AudioContextState::Enum::kRunning);
  }
}

void AudioContext::HandleRenderError() {
  SendLogMessage(__func__, "");

  LocalDOMWindow* window = To<LocalDOMWindow>(GetExecutionContext());
  if (window && window->GetFrame()) {
    window->AddConsoleMessage(MakeGarbageCollected<ConsoleMessage>(
        mojom::blink::ConsoleMessageSource::kOther,
        mojom::blink::ConsoleMessageLevel::kError,
        "The AudioContext encountered an error from the audio device or the "
        "WebAudio renderer."));
  }

  // Implements
  // https://webaudio.github.io/web-audio-api/#error-handling-on-a-running-audio-context
  switch (ContextState()) {
    case V8AudioContextState::Enum::kRunning:
    case V8AudioContextState::Enum::kInterrupted:
      // TODO(https://crbug.com/353641602): starting or stopping the renderer
      // should happen on the render thread, but this is the current convention.
      destinationNode()->GetAudioDestinationHandler().StopRendering();
      ClearAudibilityState();

      DispatchEvent(*Event::Create(event_type_names::kError));
      suspended_by_user_ = false;
      SetContextState(V8AudioContextState::Enum::kSuspended);
      return;
    case V8AudioContextState::Enum::kSuspended:
      DispatchEvent(*Event::Create(event_type_names::kError));
      return;
    case V8AudioContextState::Enum::kClosed:
      return;
  }
  NOTREACHED();
}

void AudioContext::invoke_onrendererror_from_platform_for_testing() {
  destinationNode()
      ->GetAudioDestinationHandler()
      .invoke_onrendererror_from_platform_for_testing();
}

void AudioContext::set_clock_for_testing(const base::TickClock* clock) {
  stats_update_restrictor_->SetClockForTesting(clock);
}

void AudioContext::SendLogMessage(const char* const function_name,
                                  const String& message) const {
  WebRtcLogMessage(base::StrCat(
      {"[WA]AC::", function_name, " ", message.Utf8(),
       " [state=", GetStateStringForLogMessage(),
       " sink_descriptor_=", sink_descriptor_.SinkId().Utf8(),
       ", sink_id_given_=", base::ToString(is_sink_id_given_), "]"}));
}

LocalFrame* AudioContext::GetLocalFrame() const {
  LocalDOMWindow* window = GetWindow();
  if (!window) {
    return nullptr;
  }

  return window->GetFrame();
}

Page* AudioContext::GetPageFromFrame() const {
  LocalFrame* frame = GetLocalFrame();
  if (!frame) {
    return nullptr;
  }

  return frame->GetPage();
}

void AudioContext::EnsureMediaPlayerConnection() {
  if (media_player_host_.is_bound() || !GetWindow()) {
    return;
  }

  GetWindow()
      ->GetFrame()
      ->GetRemoteNavigationAssociatedInterfaces()
      ->GetInterface(media_player_host_.BindNewEndpointAndPassReceiver(
          GetWindow()->GetTaskRunner(TaskType::kInternalMedia)));
  media_player_host_.set_disconnect_handler(blink::BindOnce(
      &AudioContext::OnMediaPlayerDisconnect, WrapWeakPersistent(this)));

  media_player_host_->OnMediaPlayerAdded(
      media_player_receiver_.BindNewEndpointAndPassRemote(
          GetWindow()->GetTaskRunner(TaskType::kInternalMedia)),
      media_player_observer_.BindNewEndpointAndPassReceiver(
          GetWindow()->GetTaskRunner(TaskType::kInternalMedia)),
      player_id_);
  media_player_observer_.set_disconnect_handler(blink::BindOnce(
      &AudioContext::OnMediaPlayerDisconnect, WrapWeakPersistent(this)));
}

void AudioContext::OnMediaPlayerDisconnect() {
  media_player_host_.reset();
  media_player_receiver_.reset();
  media_player_observer_.reset();
  volume_multiplier_ = 1.0;
}

bool AudioContext::CanPlayWhileHidden() const {
  return GetExecutionContext()->IsFeatureEnabled(
      network::mojom::blink::PermissionsPolicyFeature::
          kMediaPlaybackWhileNotVisible,
      ReportOptions::kDoNotReport);
}

void AudioContext::ScheduleCleanupPendingResumePromisesOnMainThread() {
  DCHECK(IsAudioThread());
  AssertGraphOwner();

  // Resolve any pending promises created by resume(). Only do this if we
  // haven't already started cleaning up pending resume promises. This
  // gets called very often and it takes some time to resolve the promises
  // in the main thread.

  if (pending_resume_resolvers_.empty()) {
    return;
  }

  if (has_posted_cleanup_pending_resume_task_) {
    return;
  }

  PostCrossThreadTask(
      *task_runner_, FROM_HERE,
      CrossThreadBindOnce(&AudioContext::PerformCleanupPendingResumePromises,
                          WrapCrossThreadPersistent(this)));
  has_posted_cleanup_pending_resume_task_ = true;
}

void AudioContext::PerformCleanupPendingResumePromises() {
  DCHECK(IsMainThread());

  // When a posted task is performed, the execution context might be gone.
  if (!GetExecutionContext()) {
    has_posted_cleanup_pending_resume_task_ = false;
    return;
  }

  if (!pending_resume_resolvers_.empty()) {
    if (ContextState() == V8AudioContextState::Enum::kClosed) {
      RejectPendingResumeResolversWithException(
          GetResumeErrorMessage(ResumeError::kClosed));
    } else {
      SetContextState(V8AudioContextState::Enum::kRunning);
      ResolvePendingResumeResolvers();
    }
  }

  has_posted_cleanup_pending_resume_task_ = false;
}

void AudioContext::RejectPendingPromiseResolversWithException(
    const String& message) {
  DCHECK(IsMainThread());

  {
    DeferredTaskHandler::GraphAutoLocker locker(GetDeferredTaskHandler());
    pending_resume_resolvers_.clear();
  }
  BaseAudioContext::RejectPendingPromiseResolversWithException(message);
}

void AudioContext::AddPendingResumeResolver(
    ScriptPromiseResolver<IDLUndefined>* resolver) {
  DCHECK(IsMainThread());

  DeferredTaskHandler::GraphAutoLocker locker(GetDeferredTaskHandler());
  pending_resume_resolvers_.push_back(resolver);
  AddPendingPromiseResolver(resolver);
}

void AudioContext::ResolvePendingResumeResolvers() {
  DCHECK(IsMainThread());

  HeapVector<Member<ScriptPromiseResolver<IDLUndefined>>> resolvers;
  {
    DeferredTaskHandler::GraphAutoLocker locker(GetDeferredTaskHandler());
    resolvers.swap(pending_resume_resolvers_);
    RemovePendingPromiseResolvers(resolvers);
  }

  for (auto& resolver : resolvers) {
    resolver->Resolve();
  }
}

void AudioContext::RejectPendingResumeResolversWithException(
    const String& message) {
  DCHECK(IsMainThread());

  HeapVector<Member<ScriptPromiseResolver<IDLUndefined>>> resolvers;
  {
    DeferredTaskHandler::GraphAutoLocker locker(GetDeferredTaskHandler());
    resolvers.swap(pending_resume_resolvers_);
    RemovePendingPromiseResolvers(resolvers);
  }

  for (auto& resolver : resolvers) {
    RejectResolver(*resolver, message);
  }
}

void AudioContext::RejectDeferredResumeResolversWithException(
    const String& message) {
  DCHECK(IsMainThread());

  HeapVector<Member<ScriptPromiseResolver<IDLUndefined>>> resolvers;
  resolvers.swap(deferred_resume_resolvers_);
  for (auto& resolver : resolvers) {
    RejectResolver(*resolver, message);
  }
}

}  // namespace blink
