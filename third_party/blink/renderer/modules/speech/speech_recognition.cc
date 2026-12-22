/*
 * Copyright (C) 2012 Google Inc. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 *  * Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 *  * Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS ``AS IS'' AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL THE COPYRIGHT OWNER OR
 * CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
 * EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
 * PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
 * PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY
 * OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "third_party/blink/renderer/modules/speech/speech_recognition.h"

#include <algorithm>
#include <optional>

#include "base/check.h"
#include "base/compiler_specific.h"
#include "base/feature_list.h"
#include "base/metrics/histogram_functions.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "media/base/audio_parameters.h"
#include "media/base/channel_layout.h"
#include "media/base/media_switches.h"
#include "media/mojo/mojom/speech_recognition.mojom-blink.h"
#include "media/mojo/mojom/speech_recognition_audio_forwarder.mojom-blink.h"
#include "media/mojo/mojom/speech_recognition_error.mojom-blink.h"
#include "media/mojo/mojom/speech_recognition_result.mojom-blink.h"
#include "media/mojo/mojom/speech_recognizer.mojom-blink.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "services/network/public/mojom/permissions_policy/permissions_policy_feature.mojom-shared.h"
#include "third_party/blink/public/platform/modules/mediastream/web_media_stream_audio_sink.h"
#include "third_party/blink/public/platform/modules/mediastream/web_media_stream_track.h"
#include "third_party/blink/renderer/bindings/core/v8/idl_types.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise_resolver.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_media_track_settings.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_observable_array_speech_recognition_phrase.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_speech_recognition_availability_status.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_speech_recognition_options.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_speech_recognition_quality.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/frame/navigator.h"
#include "third_party/blink/renderer/core/page/page.h"
#include "third_party/blink/renderer/modules/mediastream/media_stream_track.h"
#include "third_party/blink/renderer/modules/mediastream/speech_recognition_media_stream_audio_sink.h"
#include "third_party/blink/renderer/modules/speech/speech_recognition_controller.h"
#include "third_party/blink/renderer/modules/speech/speech_recognition_error_event.h"
#include "third_party/blink/renderer/modules/speech/speech_recognition_event.h"
#include "third_party/blink/renderer/modules/speech/speech_recognition_phrase.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/heap/member.h"
#include "third_party/blink/renderer/platform/instrumentation/tracing/trace_event.h"
#include "third_party/blink/renderer/platform/instrumentation/use_counter.h"
#include "third_party/blink/renderer/platform/mediastream/media_stream_source.h"
#include "third_party/blink/renderer/platform/runtime_enabled_features.h"

namespace {
const char kExceptionMessageCrossOriginAccess[] =
    "Access denied from cross-origin iframes.";
const char kExceptionMessagePermissionPolicy[] =
    "Access denied because the Permission Policy is not enabled.";
constexpr char kExceptionMessageDetachedContext[] =
    "Execution context is detached.";
constexpr char kExceptionMessageTransientActivationRequired[] =
    "Requires handling a user gesture when availability is \"downloadable\".";
constexpr char kExceptionMessageStickyActivationRequired[] =
    "Requires sticky activation when availability is \"downloadable\".";
constexpr char kWebSpeechErrorOccurredHistogram[] =
    "Accessibility.WebSpeech.ErrorOccurred";
constexpr char kWebSpeechSetProcessLocallyHistogram[] =
    "Accessibility.WebSpeech.SetProcessLocally";
constexpr char kWebSpeechDownloadActivationOutcomeHistogram[] =
    "Accessibility.WebSpeech.DownloadActivationOutcome";

// When enabled, Web Speech API trace events under the "speech" category include
// the recognized utterance text. This is strictly for local debugging/benchmark
// use and will never be enabled by default or shipped, to avoid logging PII in
// field traces.
BASE_FEATURE(kWebSpeechTraceUtterance, base::FEATURE_DISABLED_BY_DEFAULT);

// Consolidates simple Web Speech lifecycle trace events into a single
// out-of-line call site to avoid duplicating Perfetto template expansions.
NOINLINE void TraceWebSpeechEvent(const char* event_name) {
  TRACE_EVENT_INSTANT("speech", "SpeechRecognition::Event", "event",
                      event_name);
}

// LINT.IfChange(WebSpeechDownloadActivationOutcome)
//
// Outcome of SpeechRecognition.install() activation check without transient
// activation. Persisted to logs; entries must not be renumbered and values
// must never be reused.
enum class WebSpeechDownloadActivationOutcome {
  // Blocked: relaxed path not authorized.
  kBlockedNoTransientActivation = 0,
  // Blocked: missing sticky activation.
  kBlockedNoStickyActivation = 1,
  // Allowed with sticky activation.
  kRelaxed = 2,
  // Allowed without sticky activation (requirement disabled).
  kAllowedNoStickyActivation = 3,
  kMaxValue = kAllowedNoStickyActivation,
};

// LINT.ThenChange(//tools/metrics/histograms/metadata/accessibility/enums.xml:WebSpeechDownloadActivationOutcome,
// //third_party/blink/renderer/modules/speech/speech_recognition_test.cc:WebSpeechDownloadActivationOutcome)

blink::V8SpeechRecognitionAvailabilityStatus AvailabilityStatusToV8(
    media::mojom::blink::AvailabilityStatus status) {
  switch (status) {
    case media::mojom::blink::AvailabilityStatus::kUnavailable:
      return blink::V8SpeechRecognitionAvailabilityStatus(
          blink::V8SpeechRecognitionAvailabilityStatus::Enum::kUnavailable);
    case media::mojom::blink::AvailabilityStatus::kDownloadable:
    case media::mojom::blink::AvailabilityStatus::
        kDownloadableWithoutTransientUserActivation:
      return blink::V8SpeechRecognitionAvailabilityStatus(
          blink::V8SpeechRecognitionAvailabilityStatus::Enum::kDownloadable);
    case media::mojom::blink::AvailabilityStatus::kDownloading:
      return blink::V8SpeechRecognitionAvailabilityStatus(
          blink::V8SpeechRecognitionAvailabilityStatus::Enum::kDownloading);
    case media::mojom::blink::AvailabilityStatus::kAvailable:
      return blink::V8SpeechRecognitionAvailabilityStatus(
          blink::V8SpeechRecognitionAvailabilityStatus::Enum::kAvailable);
  }
}

media::mojom::blink::SpeechRecognitionQuality SpeechRecognitionQualityToMojom(
    blink::V8SpeechRecognitionQuality quality) {
  switch (quality.AsEnum()) {
    case blink::V8SpeechRecognitionQuality::Enum::kCommand:
      return media::mojom::blink::SpeechRecognitionQuality::kCommand;
    case blink::V8SpeechRecognitionQuality::Enum::kDictation:
      return media::mojom::blink::SpeechRecognitionQuality::kDictation;
    case blink::V8SpeechRecognitionQuality::Enum::kConversation:
      return media::mojom::blink::SpeechRecognitionQuality::kConversation;
  }
  NOTREACHED();
}

bool IsMediaStreamTrackEnded(blink::MediaStreamTrack* track) {
  return track->Ended() ||
         track->GetReadyState() == blink::MediaStreamSource::kReadyStateEnded ||
         track->Component()->GetReadyState() ==
             blink::MediaStreamSource::kReadyStateEnded;
}

// Only observe a live cross-frame track context; same-frame teardown is
// handled by `SpeechRecognition::ContextDestroyed()`.
blink::ExecutionContext* TrackContextToObserve(
    blink::SpeechRecognition* recognition,
    blink::MediaStreamTrack* track) {
  blink::ExecutionContext* track_context = track->GetExecutionContext();
  if (!track_context || track_context->IsContextDestroyed() ||
      track_context == recognition->GetExecutionContext()) {
    return nullptr;
  }
  return track_context;
}
}  // namespace

namespace blink {

// Observes the input track for one session. `MediaStreamTrack` has no
// `RemoveObserver()`, so `Disconnect()` makes a stale observer inert.
class SpeechRecognition::TrackObserver final
    : public GarbageCollected<TrackObserver>,
      public MediaStreamTrack::Observer,
      public ExecutionContextLifecycleObserver {
 public:
  TrackObserver(SpeechRecognition* recognition, MediaStreamTrack* track)
      : ExecutionContextLifecycleObserver(
            TrackContextToObserve(recognition, track)),
        recognition_(recognition),
        track_(track) {}

  void Disconnect() {
    recognition_ = nullptr;
    track_ = nullptr;
  }

  void TrackChangedState() override {
    if (recognition_ && track_ && IsMediaStreamTrackEnded(track_.Get())) {
      recognition_->ScheduleStopForEndedTrack(this);
    }
  }

  // Destroying a track's context ends it without `TrackChangedState()`, so a
  // cross-frame track's context is observed too.
  void ContextDestroyed() override {
    if (recognition_) {
      recognition_->ScheduleStopForEndedTrack(this);
    }
  }

  void Trace(Visitor* visitor) const override {
    visitor->Trace(recognition_);
    visitor->Trace(track_);
    MediaStreamTrack::Observer::Trace(visitor);
    ExecutionContextLifecycleObserver::Trace(visitor);
  }

 private:
  WeakMember<SpeechRecognition> recognition_;
  WeakMember<MediaStreamTrack> track_;
};

SpeechRecognition* SpeechRecognition::Create(ExecutionContext* context) {
  return MakeGarbageCollected<SpeechRecognition>(To<LocalDOMWindow>(context));
}

void SpeechRecognition::setProcessLocally(bool process_locally) {
  base::UmaHistogramBoolean(kWebSpeechSetProcessLocallyHistogram,
                            process_locally);
  process_locally_ = process_locally;
}

void SpeechRecognition::start(ExceptionState& exception_state) {
  // https://wicg.github.io/nav-speculation/prerendering.html#web-speech-patch
  // If this is called in prerendering, it should be deferred.
  if (DomWindow() && DomWindow()->document()->IsPrerendering()) {
    DomWindow()->document()->AddPostPrerenderingActivationStep(
        BindOnce(&SpeechRecognition::CheckAvailabilityAndStart,
                 WrapWeakPersistent(this), /*exception_state=*/nullptr,
                 /*media_stream_track=*/nullptr));
    return;
  }
  CheckAvailabilityAndStart(&exception_state, /*media_stream_track=*/nullptr);
}

// TODO(crbug.com/384797834): Add Web Platform Tests for MediaStreamTrack
// support.
void SpeechRecognition::start(MediaStreamTrack* media_stream_track,
                              ExceptionState& exception_state) {
  DCHECK(media_stream_track && media_stream_track->Component());

  if (IsMediaStreamTrackEnded(media_stream_track) ||
      media_stream_track->Component()->GetSourceType() !=
          MediaStreamSource::kTypeAudio) {
    exception_state.ThrowDOMException(DOMExceptionCode::kInvalidStateError,
                                      "The MediaStreamTrack is not of kind "
                                      "'audio' or is not of state 'live'.");
    return;
  }

  // https://wicg.github.io/nav-speculation/prerendering.html#web-speech-patch
  // If this is called in prerendering, it should be deferred.
  if (DomWindow() && DomWindow()->document()->IsPrerendering()) {
    DomWindow()->document()->AddPostPrerenderingActivationStep(BindOnce(
        &SpeechRecognition::CheckAvailabilityAndStart, WrapWeakPersistent(this),
        /*exception_state=*/nullptr, WrapPersistent(media_stream_track)));
    return;
  }
  CheckAvailabilityAndStart(&exception_state, media_stream_track);
}

void SpeechRecognition::stopFunction() {
  // https://wicg.github.io/nav-speculation/prerendering.html#web-speech-patch
  // If this is called in prerendering, it should be deferred.
  if (DomWindow() && DomWindow()->document()->IsPrerendering()) {
    DomWindow()->document()->AddPostPrerenderingActivationStep(
        BindOnce(&SpeechRecognition::stopFunction, WrapWeakPersistent(this)));
    return;
  }

  if (!controller_)
    return;

  if (started_ && !stopping_) {
    stopping_ = true;
    ResetAudioSink();
    if (receiver_.is_bound()) {
      session_->StopCapture();
    } else {
      // If `StartController()` has not run yet (e.g. a muted MediaStreamTrack
      // has not delivered its first audio buffer), there is no browser session
      // to stop. End the session locally and asynchronously on the same
      // `kMiscPlatformAPI` task runner used by the audio sink, matching the
      // browser's `AbortSilently()` behavior before audio capture starts.
      GetExecutionContext()
          ->GetTaskRunner(TaskType::kMiscPlatformAPI)
          ->PostTask(FROM_HERE, BindOnce(&SpeechRecognition::Ended,
                                         WrapWeakPersistent(this)));
    }
  }
}

void SpeechRecognition::abort() {
  // https://wicg.github.io/nav-speculation/prerendering.html#web-speech-patch
  // If this is called in prerendering, it should be deferred.
  if (DomWindow() && DomWindow()->document()->IsPrerendering()) {
    DomWindow()->document()->AddPostPrerenderingActivationStep(
        BindOnce(&SpeechRecognition::abort, WrapWeakPersistent(this)));
    return;
  }

  if (!controller_)
    return;

  if (started_ && !stopping_) {
    stopping_ = true;
    ResetAudioSink();
    if (receiver_.is_bound()) {
      session_->Abort();
    } else {
      // If `StartController()` has not run yet (e.g. a muted MediaStreamTrack
      // has not delivered its first audio buffer), there is no browser session
      // to abort. End the session locally and asynchronously on the same
      // `kMiscPlatformAPI` task runner used by the audio sink, matching the
      // browser's `AbortSilently()` behavior before audio capture starts.
      GetExecutionContext()
          ->GetTaskRunner(TaskType::kMiscPlatformAPI)
          ->PostTask(FROM_HERE, BindOnce(&SpeechRecognition::Ended,
                                         WrapWeakPersistent(this)));
    }
  }
}

// Returns a promise that resolves to a enum indicating whether on-device
// speech recognition is available for a given BCP-47 language code.
ScriptPromise<V8SpeechRecognitionAvailabilityStatus>
SpeechRecognition::available(ScriptState* script_state,
                             const blink::SpeechRecognitionOptions* options,
                             ExceptionState& exception_state) {
  LocalDOMWindow& window = *LocalDOMWindow::From(script_state);
  UseCounter::Count(window, WebFeature::kWebSpeechSttAvailable);
  auto* controller = SpeechRecognitionController::From(window);
  if (!controller || !script_state->ContextIsValid()) {
    exception_state.ThrowDOMException(DOMExceptionCode::kInvalidStateError,
                                      kExceptionMessageDetachedContext);
    return EmptyPromise();
  }

  if (options->langs().empty()) {
    exception_state.ThrowTypeError("Langs array cannot be empty.");
    return EmptyPromise();
  }

  auto* resolver = MakeGarbageCollected<
      ScriptPromiseResolver<V8SpeechRecognitionAvailabilityStatus>>(
      script_state, exception_state.GetContext());
  auto result = resolver->Promise();
  bool is_cross_origin_iframe = window.IsCrossSiteSubframeIncludingScheme();

  // Return unavailable if the Permission Policy is not enabled, or if the API
  // is accessed from a cross-origin iframe.
  if (!window.IsFeatureEnabled(network::mojom::PermissionsPolicyFeature::
                                   kOnDeviceSpeechRecognition) ||
      is_cross_origin_iframe) {
    resolver->Resolve(AvailabilityStatusToV8(
        media::mojom::blink::AvailabilityStatus::kUnavailable));
    return result;
  }

  if (options->processLocally()) {
    V8SpeechRecognitionQuality quality =
        options->hasQuality() ? options->quality()
                              : V8SpeechRecognitionQuality(
                                    V8SpeechRecognitionQuality::Enum::kCommand);
    controller->AvailableOnDevice(
        options->langs(), SpeechRecognitionQualityToMojom(quality),
        BindOnce(
            [](ScriptPromiseResolver<V8SpeechRecognitionAvailabilityStatus>*
                   resolver,
               media::mojom::blink::AvailabilityStatus status) {
              resolver->Resolve(AvailabilityStatusToV8(status));
            },
            WrapPersistent(resolver)));
  } else {
    // If not specifically requesting on-device, assume general (cloud)
    // speech recognition is available.
    resolver->Resolve(AvailabilityStatusToV8(
        media::mojom::blink::AvailabilityStatus::kAvailable));
  }

  return result;
}

// Returns a promise that resolves to a boolean indicating whether the
// installation of an on-device speech recognition language pack for a given
// BCP-47 language code was initiated successfully.
ScriptPromise<IDLBoolean> SpeechRecognition::install(
    ScriptState* script_state,
    const blink::SpeechRecognitionOptions* options,
    ExceptionState& exception_state) {
  LocalDOMWindow& window = *LocalDOMWindow::From(script_state);
  auto* controller = SpeechRecognitionController::From(window);
  if (!controller || !script_state->ContextIsValid()) {
    exception_state.ThrowDOMException(DOMExceptionCode::kInvalidStateError,
                                      kExceptionMessageDetachedContext);
    return EmptyPromise();
  }
  if (options->langs().empty()) {
    exception_state.ThrowTypeError("Langs array cannot be empty.");
    return EmptyPromise();
  }

  auto* resolver = MakeGarbageCollected<ScriptPromiseResolver<IDLBoolean>>(
      script_state, exception_state.GetContext());
  // Block access for cross-origin iframes.
  if (window.IsCrossSiteSubframeIncludingScheme()) {
    resolver->Reject(
        MakeGarbageCollected<DOMException>(DOMExceptionCode::kNotAllowedError,
                                           kExceptionMessageCrossOriginAccess));
    return resolver->Promise();
  }

  // Block access if the Permission Policy is not enabled.
  if (!window.IsFeatureEnabled(network::mojom::PermissionsPolicyFeature::
                                   kOnDeviceSpeechRecognition)) {
    resolver->Reject(MakeGarbageCollected<DOMException>(
        DOMExceptionCode::kNotAllowedError, kExceptionMessagePermissionPolicy));
    return resolver->Promise();
  }
  auto result = resolver->Promise();

  if (!options->processLocally()) {
    // Installation is only relevant for on-device processing.
    resolver->Resolve(false);
    return result;
  }

  V8SpeechRecognitionQuality quality =
      options->hasQuality() ? options->quality()
                            : V8SpeechRecognitionQuality(
                                  V8SpeechRecognitionQuality::Enum::kCommand);
  controller->AvailableOnDevice(
      options->langs(), SpeechRecognitionQualityToMojom(quality),
      BindOnce(
          [](ScriptPromiseResolver<IDLBoolean>* resolver,
             ScriptState* script_state,
             const blink::SpeechRecognitionOptions* options,
             media::mojom::blink::AvailabilityStatus status) {
            if (!script_state->ContextIsValid()) {
              return;
            }
            LocalDOMWindow& window = *LocalDOMWindow::From(script_state);
            auto* controller = SpeechRecognitionController::From(window);
            LocalFrame* frame = window.GetFrame();
            if (!controller || !frame) {
              resolver->RejectWithDOMException(
                  DOMExceptionCode::kInvalidStateError,
                  kExceptionMessageDetachedContext);
              return;
            }
            switch (status) {
              case media::mojom::blink::AvailabilityStatus::kDownloadable: {
                if (!LocalFrame::ConsumeTransientUserActivation(frame)) {
                  base::UmaHistogramEnumeration(
                      kWebSpeechDownloadActivationOutcomeHistogram,
                      WebSpeechDownloadActivationOutcome::
                          kBlockedNoTransientActivation);
                  resolver->RejectWithDOMException(
                      DOMExceptionCode::kNotAllowedError,
                      kExceptionMessageTransientActivationRequired);
                  return;
                }
                break;
              }
              case media::mojom::blink::AvailabilityStatus::
                  kDownloadableWithoutTransientUserActivation: {
                // Do not consume transient activation in the relaxed path.
                if (LocalFrame::HasTransientUserActivation(frame)) {
                  break;
                }
                // Sticky activation is required. Outcome reflects observed
                // activation to measure impact when disabled.
                const bool has_sticky_activation =
                    frame->HasStickyUserActivation();
                const bool enforce_sticky_activation =
                    base::FeatureList::IsEnabled(
                        media::kOnDeviceWebSpeechRequiresStickyActivation);
                WebSpeechDownloadActivationOutcome outcome;
                if (has_sticky_activation) {
                  outcome = WebSpeechDownloadActivationOutcome::kRelaxed;
                } else if (enforce_sticky_activation) {
                  outcome = WebSpeechDownloadActivationOutcome::
                      kBlockedNoStickyActivation;
                } else {
                  outcome = WebSpeechDownloadActivationOutcome::
                      kAllowedNoStickyActivation;
                }
                base::UmaHistogramEnumeration(
                    kWebSpeechDownloadActivationOutcomeHistogram, outcome);
                if (enforce_sticky_activation && !has_sticky_activation) {
                  resolver->RejectWithDOMException(
                      DOMExceptionCode::kNotAllowedError,
                      kExceptionMessageStickyActivationRequired);
                  return;
                }
                break;
              }
              case media::mojom::blink::AvailabilityStatus::kUnavailable:
                resolver->Resolve(false);
                return;
              case media::mojom::blink::AvailabilityStatus::kDownloading:
              case media::mojom::blink::AvailabilityStatus::kAvailable:
                // These statuses don't require special user activation checks
                // for installation.
                break;
            }

            V8SpeechRecognitionQuality callback_quality =
                options->hasQuality()
                    ? options->quality()
                    : V8SpeechRecognitionQuality(
                          V8SpeechRecognitionQuality::Enum::kCommand);
            controller->Install(
                options->langs(),
                SpeechRecognitionQualityToMojom(callback_quality),
                BindOnce([](ScriptPromiseResolver<IDLBoolean>* resolver,
                            bool success) { resolver->Resolve(success); },
                         WrapPersistent(resolver)));
          },
          WrapPersistent(resolver), WrapPersistent(script_state),
          WrapPersistent(options)));

  return result;
}

void SpeechRecognition::ResultRetrieved(
    Vector<media::mojom::blink::WebSpeechRecognitionResultPtr> results) {
  if (GetExecutionContext()) {
    UseCounter::Count(GetExecutionContext(),
                      WebFeature::kWebSpeechSttResultRetrieved);
  }
  auto it = std::stable_partition(
      results.begin(), results.end(),
      [](const auto& result) { return !result->is_provisional; });
  wtf_size_t provisional_count = static_cast<wtf_size_t>(results.end() - it);

  // Add the new results to the previous final results.
  HeapVector<Member<SpeechRecognitionResult>> aggregated_results =
      std::move(final_results_);
  aggregated_results.reserve(aggregated_results.size() + results.size());

  // Track the end of the most recent audio recognized in this batch, so the
  // dispatched event can be stamped with the time the speech actually ended
  // rather than the time this event happened to be constructed.
  std::optional<base::TimeDelta> latest_audio_end_time;
  for (const auto& result : results) {
    HeapVector<Member<SpeechRecognitionAlternative>> alternatives;
    alternatives.ReserveInitialCapacity(result->hypotheses.size());
    for (const auto& hypothesis : result->hypotheses) {
      alternatives.push_back(MakeGarbageCollected<SpeechRecognitionAlternative>(
          hypothesis->utterance, hypothesis->confidence));
    }
    if (result->audio_end_time.has_value() &&
        (!latest_audio_end_time.has_value() ||
         *result->audio_end_time > *latest_audio_end_time)) {
      latest_audio_end_time = result->audio_end_time;
    }
    aggregated_results.push_back(SpeechRecognitionResult::Create(
        std::move(alternatives), !result->is_provisional,
        result->audio_start_time, result->audio_end_time));
  }

  // |aggregated_results| now contains the following (in the given order):
  //
  // (1) previous final results from |final_results_|
  // (2) new final results from |results|
  // (3) new provisional results from |results|

  // |final_results_| = (1) + (2).
  HeapVector<Member<SpeechRecognitionResult>> new_final_results(
      base::span(aggregated_results)
          .first(aggregated_results.size() - provisional_count));
  final_results_ = std::move(new_final_results);

  // The recognizer reports timestamps as offsets from the start of the audio
  // stream, so rebase them onto the time the stream started. If the recognizer
  // did not supply timestamps, audio never started, or result timestamps are
  // disabled, fall back to now. Audio start is reported after the first audio
  // chunk is captured, so never stamp the event later than now.
  base::TimeTicks event_time_stamp = base::TimeTicks::Now();
  if (RuntimeEnabledFeatures::WebSpeechTimestampsEnabled() &&
      latest_audio_end_time.has_value() && !audio_start_ticks_.is_null()) {
    event_time_stamp =
        std::min(audio_start_ticks_ + *latest_audio_end_time, event_time_stamp);
  }

  const wtf_size_t result_index = aggregated_results.size() - results.size();
  TRACE_EVENT_INSTANT(
      "speech", "SpeechRecognition::ResultRetrieved", "event", "result", "data",
      [&](perfetto::TracedValue context) {
        const bool trace_utterance =
            base::FeatureList::IsEnabled(kWebSpeechTraceUtterance);
        perfetto::TracedDictionary dict = std::move(context).WriteDictionary();
        dict.Add("result_index", result_index);
        dict.Add("new_result_count", results.size());
        dict.Add("final_count", results.size() - provisional_count);
        dict.Add("provisional_count", provisional_count);
        dict.Add("total_result_count", aggregated_results.size());
        dict.Add("event_time_stamp_us",
                 event_time_stamp.since_origin().InMicroseconds());
        if (latest_audio_end_time.has_value()) {
          dict.Add("latest_audio_end_time_ms",
                   latest_audio_end_time->InMilliseconds());
        }
        perfetto::TracedArray results_array = dict.AddArray("results");
        for (const auto& result : results) {
          perfetto::TracedDictionary result_dict =
              results_array.AppendDictionary();
          result_dict.Add("is_final", !result->is_provisional);
          result_dict.Add("hypothesis_count", result->hypotheses.size());
          if (result->audio_start_time.has_value()) {
            result_dict.Add("audio_start_time_ms",
                            result->audio_start_time->InMilliseconds());
          }
          if (result->audio_end_time.has_value()) {
            result_dict.Add("audio_end_time_ms",
                            result->audio_end_time->InMilliseconds());
          }
          if (!result->hypotheses.empty()) {
            const auto& top = result->hypotheses[0];
            result_dict.Add("top_confidence", top->confidence);
            result_dict.Add("top_utterance_length", top->utterance.length());
            if (trace_utterance) {
              result_dict.Add("top_utterance", top->utterance);
            }
          }
        }
      });

  // We dispatch an event with (1) + (2) + (3).
  DispatchEvent(*SpeechRecognitionEvent::CreateResult(
      result_index, std::move(aggregated_results), event_time_stamp));
}

void SpeechRecognition::ErrorOccurred(
    media::mojom::blink::SpeechRecognitionErrorPtr error) {
  if (GetExecutionContext()) {
    UseCounter::Count(GetExecutionContext(), WebFeature::kWebSpeechSttError);
  }
  base::UmaHistogramEnumeration(kWebSpeechErrorOccurredHistogram, error->code);
  if (error->code ==
      media::mojom::blink::SpeechRecognitionErrorCode::kNoMatch) {
    TraceWebSpeechEvent("nomatch");
    DispatchEvent(*SpeechRecognitionEvent::CreateNoMatch(nullptr));
  } else {
    TRACE_EVENT_INSTANT("speech", "SpeechRecognition::ErrorOccurred", "event",
                        "error", "error_code", error->code);
    // TODO(primiano): message?
    DispatchEvent(*SpeechRecognitionErrorEvent::Create(error->code, String()));
  }
}

void SpeechRecognition::Started() {
  TraceWebSpeechEvent("start");
  DispatchEvent(*Event::Create(event_type_names::kStart));
}

void SpeechRecognition::AudioStarted() {
  // Per spec, result timestamps are relative to the `audiostart` event, so
  // record that instant as the time origin for incoming result offsets.
  audio_start_ticks_ = base::TimeTicks::Now();
  TraceWebSpeechEvent("audiostart");
  DispatchEvent(*Event::Create(event_type_names::kAudiostart));
}

void SpeechRecognition::SoundStarted() {
  TraceWebSpeechEvent("soundstart");
  DispatchEvent(*Event::Create(event_type_names::kSoundstart));
  TraceWebSpeechEvent("speechstart");
  DispatchEvent(*Event::Create(event_type_names::kSpeechstart));
}

void SpeechRecognition::SoundEnded() {
  TraceWebSpeechEvent("speechend");
  DispatchEvent(*Event::Create(event_type_names::kSpeechend));
  TraceWebSpeechEvent("soundend");
  DispatchEvent(*Event::Create(event_type_names::kSoundend));
}

void SpeechRecognition::AudioEnded() {
  TraceWebSpeechEvent("audioend");
  DispatchEvent(*Event::Create(event_type_names::kAudioend));
}

void SpeechRecognition::ResetAudioSink() {
  if (track_observer_) {
    track_observer_->Disconnect();
    track_observer_ = nullptr;
  }
  if (audio_sink_) {
    // WebMediaStreamAudioSink is part of the Blink public API, so it expects a
    // WebMediaStreamTrack wrapper rather than the internal MediaStreamComponent
    // object. We create a temporary wrapper to pass the component pointer.
    WebMediaStreamAudioSink::RemoveFromAudioTrack(
        audio_sink_.Get(), WebMediaStreamTrack(stream_track_->Component()));
    stream_track_->UnregisterSink(audio_sink_.Get());
    audio_sink_ = nullptr;
  }
  stream_track_ = nullptr;
}

void SpeechRecognition::Ended() {
  if (!GetExecutionContext() || !started_) {
    return;
  }
  started_ = false;
  stopping_ = false;
  session_.reset();
  receiver_.reset();
  ResetAudioSink();
  TraceWebSpeechEvent("end");
  DispatchEvent(*Event::Create(event_type_names::kEnd));
}

const AtomicString& SpeechRecognition::InterfaceName() const {
  return event_target_names::kSpeechRecognition;
}

ExecutionContext* SpeechRecognition::GetExecutionContext() const {
  return ExecutionContextLifecycleObserver::GetExecutionContext();
}

void SpeechRecognition::ContextDestroyed() {
  ResetAudioSink();
  controller_ = nullptr;
}

bool SpeechRecognition::HasPendingActivity() const {
  return started_;
}

void SpeechRecognition::PageVisibilityChanged() {
#if BUILDFLAG(IS_ANDROID)
  if (!GetPage()->IsPageVisible())
    abort();
#endif
}

void SpeechRecognition::OnPhrasesChanged() {
  phrases_update_scheduled_ = false;
  // Only on device speech recognition supports contextual biasing.
  if (phrases_->size() > 0 && !process_locally_) {
    ErrorOccurred(media::mojom::blink::SpeechRecognitionError::New(
        media::mojom::blink::SpeechRecognitionErrorCode::kPhrasesNotSupported,
        media::mojom::blink::SpeechAudioErrorDetails::kNone));
    return;
  }

  // If the speech recognition session has started, update the phrases.
  if (started_ && receiver_.is_bound()) {
    CHECK(session_);
    Vector<media::mojom::blink::SpeechRecognitionPhrasePtr> wtf_phrases;
    for (const auto& phrase : *phrases_) {
      wtf_phrases.emplace_back(
          media::mojom::blink::SpeechRecognitionPhrase::New(phrase->phrase(),
                                                            phrase->boost()));
    }
    media::mojom::blink::SpeechRecognitionRecognitionContextPtr
        recognition_context =
            media::mojom::blink::SpeechRecognitionRecognitionContext::New(
                std::move(wtf_phrases));

    session_->UpdateRecognitionContext(std::move(recognition_context));
  }
}

void SpeechRecognition::SchedulePhrasesUpdate() {
  if (phrases_update_scheduled_) {
    return;
  }
  phrases_update_scheduled_ = true;
  GetExecutionContext()
      ->GetTaskRunner(TaskType::kMiscPlatformAPI)
      ->PostTask(FROM_HERE, BindOnce(&SpeechRecognition::OnPhrasesChanged,
                                     WrapWeakPersistent(this)));
}

void SpeechRecognition::OnPhrasesSet(
    GarbageCollectedMixin* tree_scope,
    ScriptState* script_state,
    V8ObservableArraySpeechRecognitionPhrase& observable_array,
    uint32_t index,
    Member<SpeechRecognitionPhrase>& phrase) {
  static_cast<SpeechRecognition*>(
      reinterpret_cast<ActiveScriptWrappableBase*>(tree_scope))
      ->SchedulePhrasesUpdate();
}

void SpeechRecognition::OnPhrasesDelete(
    GarbageCollectedMixin* tree_scope,
    ScriptState* script_state,
    V8ObservableArraySpeechRecognitionPhrase& observable_array,
    uint32_t index) {
  static_cast<SpeechRecognition*>(
      reinterpret_cast<ActiveScriptWrappableBase*>(tree_scope))
      ->SchedulePhrasesUpdate();
}

void SpeechRecognition::OnConnectionError() {
  // On-device recognition (`process_locally_`) has no network, so a dropped
  // pipe (e.g. an unexpected service crash) maps to "aborted" instead of the
  // default "network" code, which only applies to cloud-based recognition.
  media::mojom::blink::SpeechRecognitionErrorCode error_code =
      process_locally_
          ? media::mojom::blink::SpeechRecognitionErrorCode::kAborted
          : media::mojom::blink::SpeechRecognitionErrorCode::kNetwork;
  ErrorOccurred(media::mojom::blink::SpeechRecognitionError::New(
      error_code, media::mojom::blink::SpeechAudioErrorDetails::kNone));
  Ended();
}

void SpeechRecognition::ScheduleStopForEndedTrack(TrackObserver* observer) {
  // `track_observer_` is cleared on stop, abort, end, and context destruction.
  DCHECK(observer);
  if (observer != track_observer_.Get()) {
    return;
  }

  // Defer stopping so observer callbacks stay re-entrancy safe and
  // same-task `stop()`/`abort()` calls still take precedence.
  GetExecutionContext()
      ->GetTaskRunner(TaskType::kMiscPlatformAPI)
      ->PostTask(FROM_HERE, BindOnce(&SpeechRecognition::OnTrackEnded,
                                     WrapWeakPersistent(this),
                                     WrapWeakPersistent(observer)));
}

void SpeechRecognition::OnTrackEnded(TrackObserver* observer) {
  if (!observer || observer != track_observer_.Get()) {
    return;
  }
  stopFunction();
}

void SpeechRecognition::CheckAvailabilityAndStart(
    ExceptionState* exception_state,
    MediaStreamTrack* media_stream_track) {
  if (!controller_ || !GetExecutionContext()) {
    if (exception_state) {
      exception_state->ThrowDOMException(
          DOMExceptionCode::kInvalidStateError,
          "Cannot start speech recognition on a detached document.");
    }
    return;
  }

  if (started_) {
    // https://wicg.github.io/speech-api/#dom-speechrecognition-start
    // The spec says that if the start method is called on an already started
    // object (that is, start has previously been called, and no error or end
    // event has fired on the object), the user agent must throw an
    // "InvalidStateError" DOMException and ignore the call. But, if it's called
    // after prerendering activation, `exception_state` is null since it's
    // STACK_ALLOCATED and it can't be passed.
    if (exception_state) {
      exception_state->ThrowDOMException(DOMExceptionCode::kInvalidStateError,
                                         "recognition has already started.");
    }
    return;
  }

  bool can_use_on_device_recognition = DomWindow()->IsFeatureEnabled(
      network::mojom::PermissionsPolicyFeature::kOnDeviceSpeechRecognition);

  if (process_locally_ && !can_use_on_device_recognition) {
    if (exception_state) {
      exception_state->ThrowDOMException(DOMExceptionCode::kNotAllowedError,
                                         kExceptionMessagePermissionPolicy);
    } else {
      ErrorOccurred(media::mojom::blink::SpeechRecognitionError::New(
          media::mojom::blink::SpeechRecognitionErrorCode::kNotAllowed,
          media::mojom::blink::SpeechAudioErrorDetails::kNone));
    }
    return;
  }

  if (process_locally_ && lang_) {
    controller_->AvailableOnDevice(
        Vector<String>{lang_}, SpeechRecognitionQualityToMojom(quality_),
        BindOnce(
            [](SpeechRecognition* speech_recognition,
               MediaStreamTrack* media_stream_track,
               media::mojom::blink::AvailabilityStatus status) {
              if (!speech_recognition || speech_recognition->started_) {
                return;
              }

              if (status !=
                  media::mojom::blink::AvailabilityStatus::kAvailable) {
                speech_recognition->ErrorOccurred(
                    media::mojom::blink::SpeechRecognitionError::New(
                        media::mojom::blink::SpeechRecognitionErrorCode::
                            kLanguageNotSupported,
                        media::mojom::blink::SpeechAudioErrorDetails::kNone));
                return;
              }

              speech_recognition->StartInternal(media_stream_track);
            },
            WrapWeakPersistent(this), WrapPersistent(media_stream_track)));
    return;
  }

  StartInternal(media_stream_track);
}

void SpeechRecognition::StartInternal(MediaStreamTrack* media_stream_track) {
  // If this is called from a bound task (eg. from
  // SpeechRecognitionController::AvailableOnDevice), the caller must not invoke
  // it after the ExecutionContext is destroyed.
  CHECK(GetExecutionContext());

  if (auto* window = DomWindow()) {
    if (!lang_.empty() && window->navigator()) {
      bool is_relaxed_lang = false;
      for (const String& accept_lang : window->navigator()->languages()) {
        if (EqualIgnoringAsciiCase(accept_lang, lang_)) {
          is_relaxed_lang = true;
          break;
        }
      }
      base::UmaHistogramBoolean("Accessibility.WebSpeech.RelaxedLanguageUsed",
                                is_relaxed_lang);
    }
  }

  final_results_.clear();
  audio_start_ticks_ = base::TimeTicks();
  started_ = true;
  stopping_ = false;
  stream_track_ = nullptr;

  auto task_runner =
      GetExecutionContext()->GetTaskRunner(TaskType::kMiscPlatformAPI);
  if (RuntimeEnabledFeatures::MediaStreamTrackWebSpeechEnabled() &&
      media_stream_track) {
    if (IsMediaStreamTrackEnded(media_stream_track)) {
      // The track ended while `start()` was deferred. Match `stopFunction()`
      // before capture: `stopping_` makes `stop()`/`abort()` no-ops until end.
      stopping_ = true;
      task_runner->PostTask(FROM_HERE, BindOnce(&SpeechRecognition::Ended,
                                                WrapWeakPersistent(this)));
      return;
    }

    stream_track_ = media_stream_track;
    SpeechRecognitionMediaStreamAudioSink* sink =
        MakeGarbageCollected<SpeechRecognitionMediaStreamAudioSink>(
            GetExecutionContext(),
            BindOnce(&SpeechRecognition::StartController,
                     WrapWeakPersistent(this),
                     session_.BindNewPipeAndPassReceiver(task_runner)));
    WebMediaStreamAudioSink::AddToAudioTrack(
        sink, WebMediaStreamTrack(stream_track_->Component()));
    stream_track_->RegisterSink(sink);
    audio_sink_ = sink;
    track_observer_ =
        MakeGarbageCollected<TrackObserver>(this, stream_track_.Get());
    stream_track_->AddObserver(track_observer_.Get());
  } else {
    StartController(session_.BindNewPipeAndPassReceiver(task_runner));
  }
}

void SpeechRecognition::StartController(
    mojo::PendingReceiver<media::mojom::blink::SpeechRecognitionSession>
        session_receiver,
    mojo::PendingReceiver<media::mojom::blink::SpeechRecognitionAudioForwarder>
        audio_forwarder_receiver,
    std::optional<media::AudioParameters> audio_parameters) {
  // If this is called from a bound task (eg. from
  // SpeechRecognitionMediaStreamAudioSink), the caller must not invoke it after
  // the ExecutionContext is destroyed.
  CHECK(GetExecutionContext());
  // `ResetAudioSink()` removes the sink under the deliverer lock before
  // `stopFunction()`/`abort()` posts `Ended()` to `TaskType::kMiscPlatformAPI`
  // (the same FIFO runner used by `SpeechRecognitionMediaStreamAudioSink`), so
  // any in-flight `OnSetFormat()` task runs while `stopping_` is still true.
  if (!started_ || stopping_ || receiver_.is_bound()) {
    return;
  }
  UseCounter::Count(GetExecutionContext(), WebFeature::kWebSpeechSttStart);

  LocalDOMWindow* window = DomWindow();
  bool can_use_on_device_recognition = window->IsFeatureEnabled(
      network::mojom::PermissionsPolicyFeature::kOnDeviceSpeechRecognition);

  mojo::PendingRemote<media::mojom::blink::SpeechRecognitionSessionClient>
      session_client;
  // See https://bit.ly/2S0zRAS for task types.
  receiver_.Bind(
      session_client.InitWithNewPipeAndPassReceiver(),
      GetExecutionContext()->GetTaskRunner(TaskType::kMiscPlatformAPI));
  receiver_.set_disconnect_handler(BindOnce(
      &SpeechRecognition::OnConnectionError, WrapWeakPersistent(this)));
  auto params = controller_->BuildStartSpeechRecognitionRequestParams(
      std::move(session_receiver), std::move(session_client), *grammars_,
      phrases_.Get(), lang_, continuous_, interim_results_, max_alternatives_,
      unspoken_punctuation_, can_use_on_device_recognition,
      /*allow_cloud_fallback=*/!process_locally_,
      SpeechRecognitionQualityToMojom(quality_),
      std::move(audio_forwarder_receiver), std::move(audio_parameters));
  controller_->Start(std::move(params));
}

SpeechRecognition::SpeechRecognition(LocalDOMWindow* window)
    : ActiveScriptWrappable<SpeechRecognition>({}),
      ExecutionContextLifecycleObserver(window),
      PageVisibilityObserver(window->GetFrame() ? window->GetFrame()->GetPage()
                                                : nullptr),
      grammars_(SpeechGrammarList::Create()),
      phrases_(MakeGarbageCollected<V8ObservableArraySpeechRecognitionPhrase>(
          static_cast<ActiveScriptWrappableBase*>(this),
          &OnPhrasesSet,
          &OnPhrasesDelete)),
      controller_(SpeechRecognitionController::From(*window)),
      receiver_(this, window),
      session_(window) {}

SpeechRecognition::~SpeechRecognition() = default;

void SpeechRecognition::Trace(Visitor* visitor) const {
  visitor->Trace(stream_track_);
  visitor->Trace(audio_sink_);
  visitor->Trace(track_observer_);
  visitor->Trace(grammars_);
  visitor->Trace(phrases_);
  visitor->Trace(controller_);
  visitor->Trace(final_results_);
  visitor->Trace(receiver_);
  visitor->Trace(session_);
  EventTarget::Trace(visitor);
  ExecutionContextLifecycleObserver::Trace(visitor);
  PageVisibilityObserver::Trace(visitor);
}

}  // namespace blink
