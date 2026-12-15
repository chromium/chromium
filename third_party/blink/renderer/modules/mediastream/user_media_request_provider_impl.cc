// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/mediastream/user_media_request_provider_impl.h"

#include "base/metrics/histogram_functions.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_html_media_stream_constraints.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_media_stream_constraints.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_media_track_constraints.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_union_boolean_mediatrackconstraints.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_union_domexception_overconstrainederror.h"
#include "third_party/blink/renderer/core/dom/dom_exception.h"
#include "third_party/blink/renderer/core/dom/events/event.h"
#include "third_party/blink/renderer/core/dom/space_split_string.h"
#include "third_party/blink/renderer/core/event_type_names.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/html/html_camera_element.h"
#include "third_party/blink/renderer/core/html/html_capability_element_metrics_util.h"
#include "third_party/blink/renderer/core/html/html_media_capture_element_base.h"
#include "third_party/blink/renderer/core/html/html_media_track_element_base.h"
#include "third_party/blink/renderer/core/html/html_microphone_element.h"
#include "third_party/blink/renderer/modules/mediastream/html_media_track_element_media_track.h"
#include "third_party/blink/renderer/modules/mediastream/html_user_media_element_media_stream.h"
#include "third_party/blink/renderer/modules/mediastream/media_capture_element_constraints.h"
#include "third_party/blink/renderer/modules/mediastream/media_stream.h"
#include "third_party/blink/renderer/modules/mediastream/media_stream_track.h"
#include "third_party/blink/renderer/modules/mediastream/overconstrained_error.h"
#include "third_party/blink/renderer/modules/mediastream/user_media_client.h"
#include "third_party/blink/renderer/modules/mediastream/user_media_request.h"
#include "third_party/blink/renderer/platform/mediastream/media_stream_descriptor.h"

namespace blink {

namespace {

void StopAllTracks(const MediaStreamVector& streams) {
  for (MediaStream* stream : streams) {
    if (!stream) {
      continue;
    }
    for (MediaStreamTrack* track : stream->getTracks()) {
      if (track) {
        track->stopTrack(track->GetExecutionContext());
      }
    }
  }
}

}  // namespace

UserMediaRequestProviderCallbacks::UserMediaRequestProviderCallbacks(
    HTMLMediaCaptureElementBase* element)
    : element_(element) {}

void UserMediaRequestProviderCallbacks::OnSuccess(
    const MediaStreamVector& streams,
    CaptureController* capture_controller) {
  request_ = nullptr;
  if (cancelled_ || !element_) {
    StopAllTracks(streams);
    return;
  }

  base::TimeTicks start_time = element_->MediaStreamRequestStartTime();
  element_->ResetMediaStreamRequestTime();
  if (!start_time.is_null()) {
    RecordCapabilityElementTimeToStreamOrTrack(
        element_->TagQName(), base::TimeTicks::Now() - start_time);
  }
  RecordCapabilityElementMediaRequestOutcome(
      element_->TagQName(), CapabilityElementMediaRequestOutcome::kSuccess);

  if (streams.empty()) {
    return;
  }
  MediaStream* stream = streams[0];
  if (auto* track_element =
          DynamicTo<HTMLMediaTrackElementBase>(element_.Get())) {
    MediaStreamTrack* track = nullptr;
    if (track_element->IsHTMLCameraElement()) {
      MediaStreamTrackVector video_tracks = stream->getVideoTracks();
      track = video_tracks.empty() ? nullptr : video_tracks[0];
    } else if (track_element->IsHTMLMicrophoneElement()) {
      MediaStreamTrackVector audio_tracks = stream->getAudioTracks();
      track = audio_tracks.empty() ? nullptr : audio_tracks[0];
    }
    if (track) {
      HTMLMediaTrackElementMediaTrack::From(*track_element).SetMediaTrack(track);
      track_element->EnqueueEvent(*Event::Create(event_type_names::kTrack),
                                  TaskType::kDOMManipulation);
    } else {
      StopAllTracks(streams);
      element_->SetError(MakeGarbageCollected<DOMException>(
          DOMExceptionCode::kNotFoundError, "No matching media track found"));
      element_->EnqueueEvent(*Event::Create(event_type_names::kError),
                             TaskType::kDOMManipulation);
    }
  } else if (auto* user_media =
                 DynamicTo<HTMLUserMediaElement>(element_.Get())) {
    HTMLUserMediaElementMediaStream::From(*user_media).SetMediaStream(stream);
    element_->EnqueueEvent(*Event::Create(event_type_names::kStream),
                           TaskType::kDOMManipulation);
  }
}

void UserMediaRequestProviderCallbacks::OnError(
    ScriptWrappable* callback_this_value,
    const V8MediaStreamError* error,
    CaptureController* capture_controller,
    UserMediaRequestResult result) {
  request_ = nullptr;
  if (!cancelled_ && element_ && element_->GetExecutionContext()) {
    base::TimeTicks start_time = element_->MediaStreamRequestStartTime();
    element_->ResetMediaStreamRequestTime();
    DOMException* dom_exception = nullptr;
    if (error) {
      if (error->IsDOMException()) {
        dom_exception = error->GetAsDOMException();
      } else if (error->IsOverconstrainedError()) {
        dom_exception = error->GetAsOverconstrainedError();
      }
    }
    element_->SetError(dom_exception);

    if (!start_time.is_null()) {
      RecordCapabilityElementMediaTimeToError(
          element_->TagQName(), base::TimeTicks::Now() - start_time);
    }
    CapabilityElementMediaRequestOutcome outcome =
        CapabilityElementMediaRequestOutcome::kOtherError;
    switch (result) {
      case UserMediaRequestResult::kOk:
        outcome = CapabilityElementMediaRequestOutcome::kSuccess;
        break;
      case UserMediaRequestResult::kNotAllowedError:
      case UserMediaRequestResult::kNotAllowedByUserError:
        outcome = CapabilityElementMediaRequestOutcome::kNotAllowedError;
        break;
      case UserMediaRequestResult::kNotFoundError:
        outcome = CapabilityElementMediaRequestOutcome::kNotFoundError;
        break;
      case UserMediaRequestResult::kNotReadableError:
        outcome = CapabilityElementMediaRequestOutcome::kNotReadableError;
        break;
      case UserMediaRequestResult::kOverConstrainedError:
        outcome = CapabilityElementMediaRequestOutcome::kOverconstrainedError;
        break;
      case UserMediaRequestResult::kSecurityError:
        outcome = CapabilityElementMediaRequestOutcome::kSecurityError;
        break;
      case UserMediaRequestResult::kAbortError:
        outcome = CapabilityElementMediaRequestOutcome::kAbortError;
        break;
      case UserMediaRequestResult::kTimedOut:
      case UserMediaRequestResult::kInvalidConstraints:
      case UserMediaRequestResult::kContextDestroyed:
      case UserMediaRequestResult::kNotSupportedError:
      case UserMediaRequestResult::kInsecureContext:
      case UserMediaRequestResult::kInvalidStateError:
        if (error && error->IsOverconstrainedError()) {
          outcome = CapabilityElementMediaRequestOutcome::kOverconstrainedError;
        } else {
          outcome = CapabilityElementMediaRequestOutcome::kOtherError;
        }
        break;
    }
    RecordCapabilityElementMediaRequestOutcome(element_->TagQName(), outcome);

    if (result == UserMediaRequestResult::kNotAllowedByUserError) {
      element_->EnqueueEvent(*Event::Create(event_type_names::kCancel),
                             TaskType::kDOMManipulation);
    } else {
      base::UmaHistogramBoolean(
          "Blink.CapabilityElement.UserMedia.GumApi.OverconstrainedError",
          error && error->IsOverconstrainedError());
      element_->EnqueueEvent(*Event::Create(event_type_names::kError),
                             TaskType::kDOMManipulation);
    }
  }
}

void UserMediaRequestProviderCallbacks::Trace(Visitor* visitor) const {
  visitor->Trace(element_);
  visitor->Trace(request_);
  UserMediaRequest::Callbacks::Trace(visitor);
}

// static
void UserMediaRequestProviderImpl::ProvideTo(LocalDOMWindow& window) {
  if (!UserMediaRequestProvider::From(window)) {
    UserMediaRequestProvider::ProvideTo(
        window, MakeGarbageCollected<UserMediaRequestProviderImpl>(window));
  }
}

UserMediaRequestProviderImpl::UserMediaRequestProviderImpl(
    LocalDOMWindow& window)
    : UserMediaRequestProvider(window) {}

void UserMediaRequestProviderImpl::StartRequest(
    HTMLMediaCaptureElementBase* element,
    const Vector<mojom::blink::PermissionDescriptorPtr>&
        permission_descriptors) {
  if (permission_descriptors.empty()) {
    return;
  }

  LocalDOMWindow* window = element->GetDocument().domWindow();
  if (!window) {
    return;
  }

  ScriptState* script_state = ToScriptStateForMainWorld(window->GetFrame());
  if (!script_state) {
    return;
  }
  ScriptState::Scope scope(script_state);

  UserMediaClient* client = UserMediaClient::From(window);
  if (!client) {
    return;
  }

  if (auto* user_media = DynamicTo<HTMLUserMediaElement>(element)) {
    MediaStream* existing_stream =
        HTMLUserMediaElementMediaStream::stream(*user_media);
    if (existing_stream && existing_stream->active()) {
      return;
    }
  } else if (auto* track_element =
                 DynamicTo<HTMLMediaTrackElementBase>(element)) {
    MediaStreamTrack* existing_track =
        HTMLMediaTrackElementMediaTrack::From(*track_element).MediaTrack();
    if (existing_track && !existing_track->Ended()) {
      return;
    }
  }

  // Retrieve stored constraints for this element (populated via
  // setConstraints).
  const MediaCaptureElementConstraints& element_constraints =
      MediaCaptureElementConstraints::From(*element);
  MediaTrackConstraints* video_constraints =
      element_constraints.VideoConstraints();
  MediaTrackConstraints* audio_constraints =
      element_constraints.AudioConstraints();

  if (!element_constraints.DidSetConstraints()) {
    if (element->IsHTMLCameraElement()) {
      video_constraints = MediaTrackConstraints::Create();
    } else if (element->IsHTMLMicrophoneElement()) {
      audio_constraints = MediaTrackConstraints::Create();
    } else {
      video_constraints = MediaTrackConstraints::Create();
      audio_constraints = MediaTrackConstraints::Create();
    }
  }

  // Validate presence of required constraints based on requested permissions.
  if (permission_descriptors.size() == 2) {
    // Both camera and microphone requested.
    if (!audio_constraints && !video_constraints) {
      RecordCapabilityElementConstraintsValidationError(
          element->TagQName(),
          CapabilityElementMediaConstraintsValidationError::kBothMissing);
      RecordCapabilityElementMediaRequestOutcome(
          element->TagQName(),
          CapabilityElementMediaRequestOutcome::kConstraintsValidationError);
      RecordCapabilityElementMediaTimeToError(
          element->TagQName(),
          base::TimeTicks::Now() - element->MediaStreamRequestStartTime());
      element->ResetMediaStreamRequestTime();
      element->SetError(MakeGarbageCollected<DOMException>(
          DOMExceptionCode::kNotSupportedError, "No constraints set"));
      element->EnqueueEvent(*Event::Create(event_type_names::kError),
                            TaskType::kDOMManipulation);
      return;
    }
  } else if (permission_descriptors[0]->name ==
             mojom::blink::PermissionName::AUDIO_CAPTURE) {
    // Microphone / audio-only element.
    if (!audio_constraints) {
      RecordCapabilityElementConstraintsValidationError(
          element->TagQName(),
          CapabilityElementMediaConstraintsValidationError::kAudioMissing);
      RecordCapabilityElementMediaRequestOutcome(
          element->TagQName(),
          CapabilityElementMediaRequestOutcome::kConstraintsValidationError);
      RecordCapabilityElementMediaTimeToError(
          element->TagQName(),
          base::TimeTicks::Now() - element->MediaStreamRequestStartTime());
      element->ResetMediaStreamRequestTime();
      element->SetError(MakeGarbageCollected<DOMException>(
          DOMExceptionCode::kNotSupportedError, "No audio constraints set"));
      element->EnqueueEvent(*Event::Create(event_type_names::kError),
                            TaskType::kDOMManipulation);
      return;
    }
  } else {
    // Camera / video-only element.
    CHECK_EQ(permission_descriptors[0]->name,
             mojom::blink::PermissionName::VIDEO_CAPTURE);
    if (!video_constraints) {
      RecordCapabilityElementConstraintsValidationError(
          element->TagQName(),
          CapabilityElementMediaConstraintsValidationError::kVideoMissing);
      RecordCapabilityElementMediaRequestOutcome(
          element->TagQName(),
          CapabilityElementMediaRequestOutcome::kConstraintsValidationError);
      RecordCapabilityElementMediaTimeToError(
          element->TagQName(),
          base::TimeTicks::Now() - element->MediaStreamRequestStartTime());
      element->ResetMediaStreamRequestTime();
      element->SetError(MakeGarbageCollected<DOMException>(
          DOMExceptionCode::kNotSupportedError, "No video constraints set"));
      element->EnqueueEvent(*Event::Create(event_type_names::kError),
                            TaskType::kDOMManipulation);
      return;
    }
  }

  RecordCapabilityElementConstraintsValidationError(
      element->TagQName(),
      CapabilityElementMediaConstraintsValidationError::kNoError);

  MediaStreamConstraints* request_constraints =
      MediaStreamConstraints::Create();
  if (audio_constraints) {
    request_constraints->setAudio(
        MakeGarbageCollected<V8UnionBooleanOrMediaTrackConstraints>(
            audio_constraints));
  }
  if (video_constraints) {
    request_constraints->setVideo(
        MakeGarbageCollected<V8UnionBooleanOrMediaTrackConstraints>(
            video_constraints));
  }

  ExceptionState exception_state(window->GetIsolate());
  auto* callbacks =
      MakeGarbageCollected<UserMediaRequestProviderCallbacks>(element);
  UserMediaRequest* request =
      UserMediaRequest::Create(window, client, UserMediaRequestType::kUserMedia,
                               request_constraints, callbacks, exception_state);

  if (exception_state.HadException()) {
    RecordCapabilityElementMediaRequestOutcome(
        element->TagQName(), CapabilityElementMediaRequestOutcome::kOtherError);
    RecordCapabilityElementMediaTimeToError(
        element->TagQName(),
        base::TimeTicks::Now() - element->MediaStreamRequestStartTime());
    element->ResetMediaStreamRequestTime();
    element->SetError(MakeGarbageCollected<DOMException>(
        DOMExceptionCode::kOperationError, "Stream creation failed"));
    element->EnqueueEvent(*Event::Create(event_type_names::kError),
                          TaskType::kDOMManipulation);
    return;
  }

  if (request) {
    CancelRequest(element);
    callbacks->SetRequest(request);
    pending_requests_.Set(element, callbacks);
    request->Start();
  }
}

void UserMediaRequestProviderImpl::CancelRequest(
    HTMLMediaCaptureElementBase* element) {
  if (!element) {
    return;
  }
  auto it = pending_requests_.find(element);
  if (it == pending_requests_.end()) {
    return;
  }
  UserMediaRequestProviderCallbacks* callbacks = it->value;
  pending_requests_.erase(it);
  if (!callbacks) {
    return;
  }
  callbacks->Cancel();
  UserMediaRequest* request = callbacks->Request();
  if (!request) {
    return;
  }
  if (LocalDOMWindow* window = GetSupplementable()) {
    if (UserMediaClient* client = UserMediaClient::From(window)) {
      client->CancelUserMediaRequest(request);
    }
  }
}

void UserMediaRequestProviderImpl::Trace(Visitor* visitor) const {
  visitor->Trace(pending_requests_);
  UserMediaRequestProvider::Trace(visitor);
}

}  // namespace blink
