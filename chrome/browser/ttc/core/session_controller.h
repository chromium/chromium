// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TTC_CORE_SESSION_CONTROLLER_H_
#define CHROME_BROWSER_TTC_CORE_SESSION_CONTROLLER_H_

#include <string>

#include "base/containers/span.h"
#include "base/observer_list_types.h"
#include "chrome/browser/ttc/app/public/audio_envelope.h"
#include "chrome/browser/ttc/core/states.h"
#include "components/ttc/app/public/error_codes.h"
#include "components/ttc/app/public/page_context_types.h"
#include "components/ttc/app/public/tool_types.h"

class Profile;

namespace gfx {
class Point;
}  // namespace gfx

namespace ttc {

class Conversation;
class DebugSink;
class SessionJournal;

// Why the user might not hear the model's replies.
enum class SpeakerVolumeWarning {
  // The system muted the output.
  kMuted,
  // The output volume is at or below `kTtcSpeakerVolumeMinPercent`.
  kLow,
};

// High-level lifecycle coordinator for a TTC session. Manages the lifetime
// of the session UI (SessionView) and the model interaction (Conversation).
// Agnostic of the underlying MES transport protocol.
class SessionController {
 public:
  class Observer : public base::CheckedObserver {
   public:
    virtual void OnSessionLifecycleChanged(SessionLifecycle lifecycle) {}
    virtual void OnModelTurnStarted() {}
    virtual void OnModelTurnComplete() {}
    virtual void OnModelInterrupted() {}
    virtual void OnError(ErrorCode error) {}
    virtual void OnToolExecutionCompleted(const std::string& tool_name,
                                          const base::DictValue& arguments,
                                          const ToolResponse& response) {}
    virtual void OnInputTranscription(const std::string& text) {}
    virtual void OnOutputTranscription(const std::string& text) {}
    virtual void OnTranscriptionsUpdated(const std::string& user_transcript,
                                         const std::string& model_transcript) {}
    virtual void OnModelAudioEnvelopeReady(const AudioEnvelope& envelope) {}
    virtual void OnUserAudioLevelUpdate(float audio_level) {}
    // TTC's own microphone control (`SessionControllerImpl::SetMicMuted()`)
    // muted or unmuted the session: TTC stops or resumes capturing audio.
    virtual void OnMicMutedChanged(bool muted) {}
    // The party currently speaking changed.
    virtual void OnSpeakerChanged(Speaker speaker) {}
    // The voice-focused tab changed, maybe to one in another window: the
    // session follows the window the user is in, see
    // `SessionViewDelegate::GetBrowserWindowInterface()`. First sent
    // asynchronously after the session starts, and not once it's finished.
    // TODO(b/594443768): Also send when only the window changes, e.g. on
    // Android from one window without contents to another.
    virtual void OnVoiceFocusChanged() {}
    // Microphone capture started or stopped.
    virtual void OnMicCaptureChanged(bool capturing) {}
    // The OS or hardware muted or unmuted the microphone. Capture keeps
    // running, so audio levels continue at zero while muted. See
    // `SessionController::OnSystemMicMuteChanged()`.
    virtual void OnSystemMicMuteChanged(bool muted, bool at_stream_start) {}
    // The user might not hear the model because of the system's output
    // volume. Only reported while the session is live. Muting is reported when
    // the session goes live muted and each time the system mutes the output
    // after that. Low volume is reported at most once per session, when the
    // model speaks.
    virtual void OnSpeakerVolumeWarning(SpeakerVolumeWarning warning) {}
    // The user is taken to be pointing at `points`, in DIPs relative to the
    // top left of the voice-focused contents. Reported when the get_pointer
    // tool tells the model so. With speech capture, a point that comes from a
    // word such as "this" is reported when the word is heard instead, whether
    // or not the tool later answers with it. A report adds to those before
    // it: a view that marks the points keeps the marks that it is showing.
    virtual void OnPointerLocationsReported(
        base::span<const gfx::Point> points) {}
    // The active tab transitioned to a restricted page that TTC cannot read or
    // act on (excluding crashed renderers and about:blank).
    virtual void OnPageRestricted(PageRestrictionReason reason) {}
  };

  virtual ~SessionController() = default;

  // Registers `observer` and immediately calls `OnSessionLifecycleChanged` on
  // it with the current session lifecycle state.
  virtual void AddObserver(Observer* observer) = 0;
  virtual void RemoveObserver(Observer* observer) = 0;

  // Submits a user text query into the active session conversation.
  virtual void SendTextInput(const std::string& text) = 0;

  // Called when the session encounters an error.
  virtual void OnError(ErrorCode error) = 0;

  // Ends the session asynchronously
  virtual void EndSessionAsync() = 0;

  // The profile this session belongs to.
  virtual Profile* GetProfile() = 0;

  // Instrumentation for chrome://ttc-internals. Null unless the TTC debug
  // tools are enabled. Valid for the lifetime of this object.
  virtual DebugSink* GetDebugSink() = 0;

  // The journal this session's events are recorded in.
  virtual SessionJournal& GetJournal() = 0;

  // The current lifecycle state of this session.
  virtual SessionLifecycle GetSessionLifecycle() const = 0;

  // Sets the current lifecycle state of this session.
  virtual void SetSessionLifecycle(SessionLifecycle lifecycle) = 0;

  // Sets the server-assigned session ID for this session.
  virtual void SetSessionId(const std::string& session_id) = 0;

  // Queues the tools in `tool_calls` to run one at a time, in order, calling
  // each call's callback with its result (or an error). Once a call fails,
  // remaining queued and subsequent calls from the same model turn are
  // cancelled with `kActionsCancelled` without being run. `tool_calls` must
  // not be empty.
  virtual void ProcessToolCallBatch(
      std::vector<PendingToolCall> tool_calls) = 0;

  // Returns a list of available tools to use for this session.
  virtual std::vector<ToolDefinition> GetToolDefinitions() = 0;

  // Called when the level (loudness) of the user's captured microphone audio
  // changes. `audio_level` is normalized to the [0, 1] range.
  virtual void UserAudioLevelUpdate(float audio_level) = 0;

  // Called by `Conversation` when microphone capture starts or stops.
  virtual void OnMicCaptureChanged(bool capturing) = 0;

  // Called by `Conversation` when the system mutes or unmutes the microphone,
  // e.g. with a hardware switch. Capture keeps running while muted, so audio
  // capture callbacks and audio level updates continue, at zero. TTC's own mute
  // (`SessionControllerImpl::SetMicMuted()`, reported as
  // `Observer::OnMicMutedChanged()`) stops capture instead and doesn't call
  // this. `at_stream_start` is true when the microphone was already muted as
  // capture started.
  virtual void OnSystemMicMuteChanged(bool muted, bool at_stream_start) = 0;

  // Called by `Conversation` to notify about model turn lifecycle and
  // transcripts. `OnModelTurnStarted()` also starts a new model turn for queued
  // tool execution.
  virtual void OnModelTurnStarted() = 0;
  virtual void OnModelTurnComplete() = 0;
  virtual void OnModelInterrupted() = 0;
  // The backend streams each turn's transcription in increments: `text` is the
  // next piece of the user's (input) or the model's (output) transcription,
  // not the whole transcription so far.
  virtual void OnInputTranscription(const std::string& text) = 0;
  virtual void OnOutputTranscription(const std::string& text) = 0;
  virtual void OnModelAudioEnvelopeReady(const AudioEnvelope& envelope) = 0;

  // Called by `Conversation` when the party currently speaking in the
  // conversation changes.
  virtual void OnSpeakerChanged(Speaker speaker) = 0;
};

}  // namespace ttc

#endif  // CHROME_BROWSER_TTC_CORE_SESSION_CONTROLLER_H_
