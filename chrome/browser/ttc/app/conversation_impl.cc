// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ttc/app/conversation_impl.h"

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/check_op.h"
#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "chrome/browser/ttc/app/playback_status_reporter.h"
#include "chrome/browser/ttc/app/public/audio_controller.h"
#include "chrome/browser/ttc/core/features.h"
#include "chrome/browser/ttc/core/session_controller.h"
#include "chrome/browser/ttc/core/states.h"
#include "components/actor/core/journal_details_builder.h"
#include "components/ttc/app/public/error_codes.h"
#include "components/ttc/app/public/session_journal.h"
#include "components/ttc/app/public/tool_types.h"

namespace ttc {

ConversationImpl::ConversationImpl(
    std::unique_ptr<TtcBackend> backend,
    std::unique_ptr<AudioController> audio_controller,
    SessionController& session_controller)
    : backend_(std::move(backend)),
      audio_controller_(std::move(audio_controller)),
      session_controller_(session_controller),
      speaker_tracker_(base::BindRepeating(&ConversationImpl::OnSpeakerChanged,
                                           base::Unretained(this))),
      user_audio_end_signaller_(
          base::BindRepeating(&ConversationImpl::SendAudioStreamEnd,
                              base::Unretained(this))) {
  CHECK(backend_);
  CHECK(audio_controller_);
  backend_->BindConversation(*this);
}

ConversationImpl::~ConversationImpl() {
  Stop();
}

void ConversationImpl::Start() {
  audio_controller_observation_.Observe(audio_controller_.get());
  const std::vector<ToolDefinition> complete_toolset =
      session_controller_->GetToolDefinitions();
  backend_->Connect(this, complete_toolset);
}

void ConversationImpl::Stop() {
  weak_ptr_factory_.InvalidateWeakPtrs();
  user_audio_end_signaller_.OnAudioInterrupted();

  audio_controller_observation_.Reset();
  hotl_playback_drain_timer_.Stop();
  hotl_drain_state_ = HotlDrainState::kIdle;
  pending_hotl_audio_sink_.Reset();
  hotl_audio_sink_.Reset();
  suppressed_current_turn_audio_ = false;
  audio_capture_tap_.Reset();

  audio_controller_->StopCapture();
  audio_controller_->StopPlayback();
  playback_status_reporter_.reset();

  if (backend_->is_transport_connected()) {
    backend_->Close();
  }
}

void ConversationImpl::SendTextInput(const std::string& text) {
  backend_->SendTextInput(text);
}

void ConversationImpl::SendContextUpdate(PageContextUpdate update) {
  if (session_controller_->GetSessionLifecycle() ==
      SessionLifecycle::kFinished) {
    return;
  }
  backend_->SendContextUpdate(std::move(update));
}

void ConversationImpl::OnPageContextInvalidated() {
  SendContextUpdate(ClearedPageContext{});
}

void ConversationImpl::SetMicMuted(bool muted) {
  if (muted) {
    const bool was_capturing = audio_controller_->is_capturing();
    audio_controller_->StopCapture();
    // App-level mute stops capture without triggering OnCaptureMuted()
    // (which only reports OS/hardware mute), so notify the signaller here
    // as well.
    if (was_capturing && !IsHotlRoutingActive()) {
      user_audio_end_signaller_.DidChangeMute(/*muted=*/true);
    }
  } else {
    if (!IsHotlRoutingActive()) {
      user_audio_end_signaller_.DidChangeMute(/*muted=*/false);
    }
    audio_controller_->StartCapture(/*device_id=*/"");
  }
}

void ConversationImpl::SetHotlAudioSink(HotlAudioSinkCallback sink) {
  if (!sink) {
    hotl_playback_drain_timer_.Stop();
    hotl_drain_state_ = HotlDrainState::kIdle;
    if (pending_hotl_audio_sink_) {
      pending_hotl_audio_sink_.Reset();
      session_controller_->GetJournal().Log(
          "TtcHotlPlaybackDrainEnded",
          actor::JournalDetailsBuilder().Add("reason", "cancelled").Build());
    }
    hotl_audio_sink_.Reset();
    return;
  }

  user_audio_end_signaller_.OnAudioInterrupted();

  if (pending_hotl_audio_sink_) {
    // Keep the existing drain or tail-guard timer running so repeated
    // SetHotlAudioSink() calls cannot extend the drain deadline.
    pending_hotl_audio_sink_ = std::move(sink);
    return;
  }

  const base::TimeDelta drain_timeout = kHotlPlaybackDrainTimeout.Get();
  if (audio_controller_->is_playing() && drain_timeout.is_positive()) {
    hotl_audio_sink_.Reset();
    pending_hotl_audio_sink_ = std::move(sink);
    hotl_drain_state_ = HotlDrainState::kDraining;
    session_controller_->GetJournal().Log(
        "TtcHotlPlaybackDrainStarted",
        actor::JournalDetailsBuilder()
            .Add("timeout_ms", drain_timeout.InMilliseconds())
            .Build());
    hotl_playback_drain_timer_.Start(
        FROM_HERE, drain_timeout,
        base::BindOnce(&ConversationImpl::FinishHotlPlaybackDrain,
                       base::Unretained(this), "timeout"));
    return;
  }

  hotl_audio_sink_ = std::move(sink);
  audio_controller_->ClearPlaybackQueue();
  // If generation has already completed for the active turn, notify the backend
  // that playback is complete so it does not hang waiting for flushed audio. Do
  // not send completion while generation is still in progress (for example,
  // during a blocking tool call), because reporting `playback_complete` before
  // `kGenerationCompleted` interrupts the model turn on the backend.
  if (playback_status_reporter_) {
    suppressed_current_turn_audio_ = true;
    playback_status_reporter_->OnPlaybackQueueCleared();
  }
}

bool ConversationImpl::IsHotlRoutingActive() const {
  return hotl_audio_sink_ || pending_hotl_audio_sink_;
}

void ConversationImpl::FinishHotlPlaybackDrain(std::string_view reason) {
  CHECK(pending_hotl_audio_sink_);
  CHECK_EQ(hotl_drain_state_, HotlDrainState::kDraining);
  hotl_playback_drain_timer_.Stop();
  audio_controller_->ClearPlaybackQueue();
  if (playback_status_reporter_) {
    suppressed_current_turn_audio_ = true;
    playback_status_reporter_->OnPlaybackQueueCleared();
  }

  const base::TimeDelta tail_guard = kHotlPlaybackDrainTailGuard.Get();
  if (tail_guard.is_positive()) {
    hotl_drain_state_ = HotlDrainState::kTailGuard;
    hotl_playback_drain_timer_.Start(
        FROM_HERE, tail_guard,
        base::BindOnce(&ConversationImpl::ActivatePendingHotlAudioSink,
                       base::Unretained(this), std::string(reason)));
    return;
  }

  ActivatePendingHotlAudioSink(reason);
}

void ConversationImpl::ActivatePendingHotlAudioSink(std::string_view reason) {
  CHECK(pending_hotl_audio_sink_);
  hotl_playback_drain_timer_.Stop();
  hotl_drain_state_ = HotlDrainState::kIdle;
  hotl_audio_sink_ = std::move(pending_hotl_audio_sink_);
  session_controller_->GetJournal().Log(
      "TtcHotlPlaybackDrainEnded",
      actor::JournalDetailsBuilder().Add("reason", reason).Build());
  audio_controller_->ClearPlaybackQueue();
}

void ConversationImpl::SetAudioCaptureTap(AudioCaptureTapCallback tap) {
  CHECK(!tap || !audio_capture_tap_);
  audio_capture_tap_ = std::move(tap);
}

SessionJournal& ConversationImpl::GetJournal() {
  return session_controller_->GetJournal();
}

void ConversationImpl::OnCapturedAudio(base::span<const int16_t> pcm_data,
                                       const media::AudioParameters& params,
                                       float energy) {
  session_controller_->UserAudioLevelUpdate(energy);

  if (pending_hotl_audio_sink_) {
    // Withhold microphone audio from both the backend and the pending HOTL sink
    // while queued model playback drains and the tail guard runs, reducing
    // speaker bleed into the sink and keeping early user answers off the
    // backend.
    return;
  }

  if (hotl_audio_sink_) {
    // Avoid logging local confirmation audio to the persistent session journal.
    // Copy the callback locally to protect against synchronous re-entrancy
    // (e.g. if the sink unregisters itself upon matching a keyword).
    HotlAudioSinkCallback sink = hotl_audio_sink_;
    sink.Run(pcm_data, params);
    return;
  }

  audio_logger_.OnCapturedAudio(base::as_bytes(pcm_data), params,
                                speaker_tracker_.speaker());
  backend_->SendAudioChunk(pcm_data);
  user_audio_end_signaller_.OnAudioSent();

  if (audio_capture_tap_) {
    // Copy locally in case the tap unregisters itself synchronously or stops
    // the conversation. Keep this last so no members are touched afterward.
    AudioCaptureTapCallback tap = audio_capture_tap_;
    tap.Run(pcm_data, params);
  }
}

void ConversationImpl::OnCaptureStarted() {
  session_controller_->OnMicCaptureChanged(/*capturing=*/true);
}

void ConversationImpl::OnCaptureStopped() {
  audio_logger_.OnCaptureStopped();

  // No more audio levels arrive, so settle the UI at silence.
  session_controller_->UserAudioLevelUpdate(0.0f);
  session_controller_->OnMicCaptureChanged(/*capturing=*/false);
}

void ConversationImpl::OnCaptureMuted(bool muted, bool at_stream_start) {
  session_controller_->OnSystemMicMuteChanged(muted, at_stream_start);
  if (!at_stream_start && !IsHotlRoutingActive()) {
    user_audio_end_signaller_.DidChangeMute(muted);
  }
}

void ConversationImpl::OnModelAudioEnvelopeReady(
    const AudioEnvelope& envelope) {
  session_controller_->OnModelAudioEnvelopeReady(envelope);
}

void ConversationImpl::OnPlaybackProgress(base::TimeDelta played_duration,
                                          bool did_fully_drain_queue) {
  if (playback_status_reporter_) {
    playback_status_reporter_->OnPlaybackProgress(played_duration,
                                                  did_fully_drain_queue);
  }
  if (did_fully_drain_queue && hotl_drain_state_ == HotlDrainState::kDraining) {
    FinishHotlPlaybackDrain("drained");
  }
}

void ConversationImpl::OnAudioError(ErrorCode error) {
  session_controller_->OnError(error);
}

void ConversationImpl::OnPlaybackError() {
  if (playback_status_reporter_) {
    playback_status_reporter_->OnPlaybackError();
  }
  if (pending_hotl_audio_sink_) {
    ActivatePendingHotlAudioSink("playback_error");
  }
}

void ConversationImpl::OnBackendInitialized() {
  if (session_controller_->GetSessionLifecycle() ==
      SessionLifecycle::kFinished) {
    return;
  }
  std::optional<std::string> session_id = backend_->GetSessionId();
  if (!session_id.has_value()) {
    session_controller_->GetJournal().Log("TtcBackendMissingSessionId", {});
    session_controller_->OnError(ErrorCode::kInternalBackendError);
    backend_->Close();
    return;
  }
  CHECK(!session_id->empty());
  session_controller_->SetSessionId(*session_id);
  audio_controller_->StartCapture(/*device_id=*/"");
  session_controller_->SetSessionLifecycle(SessionLifecycle::kLive);
}

void ConversationImpl::OnBackendClosed() {
  const SessionLifecycle lifecycle = session_controller_->GetSessionLifecycle();
  if (lifecycle == SessionLifecycle::kFinished) {
    return;
  }
  session_controller_->GetJournal().Log("TtcBackendClosed", {});
  if (lifecycle == SessionLifecycle::kInitializing) {
    session_controller_->OnError(ErrorCode::kInternalBackendError);
    return;
  }
  session_controller_->EndSessionAsync();
}

void ConversationImpl::OnBackendError(ErrorCode error) {
  session_controller_->OnError(error);
}

void ConversationImpl::OnTranscriptions(
    const std::string& input_transcription,
    const std::string& output_transcription) {
  if (!input_transcription.empty()) {
    session_controller_->OnInputTranscription(input_transcription);
  }
  if (!output_transcription.empty()) {
    session_controller_->OnOutputTranscription(output_transcription);
  }
}

void ConversationImpl::OnAudioOutput(base::span<const int16_t> audio_data,
                                     int64_t sequence_number) {
  // Drop incoming model audio while a HOTL sink is draining or active, and keep
  // dropping trailing chunks for any turn whose playback was already suppressed
  // or completed.
  if (IsHotlRoutingActive()) {
    if (playback_status_reporter_) {
      suppressed_current_turn_audio_ = true;
    }
    return;
  }
  if (suppressed_current_turn_audio_ ||
      (playback_status_reporter_ &&
       playback_status_reporter_->is_playback_completed())) {
    return;
  }
  audio_controller_->PlayAudio(audio_data);
}

void ConversationImpl::OnGenerationStateChanged(bool started,
                                                bool completed,
                                                bool interrupted) {
  session_controller_->GetJournal().Log("TtcGenerationStateChanged",
                                        actor::JournalDetailsBuilder()
                                            .Add("started", started)
                                            .Add("completed", completed)
                                            .Add("interrupted", interrupted)
                                            .Build());
  if (interrupted) {
    audio_controller_->ClearPlaybackQueue();
    if (hotl_drain_state_ == HotlDrainState::kDraining) {
      FinishHotlPlaybackDrain("interrupted");
    }
    session_controller_->OnModelInterrupted();
  }
  if (started) {
    session_controller_->OnModelTurnStarted();
  }
  if (completed) {
    session_controller_->OnModelTurnComplete();
  }
}

void ConversationImpl::OnModelTurnStateUpdate(ModelTurnStateUpdate update,
                                              int64_t generation_id) {
  speaker_tracker_.OnModelTurnStateUpdate(update);

  if (update == ModelTurnStateUpdate::kInterrupted) {
    audio_controller_->ClearPlaybackQueue();
  }

  switch (update) {
    case ModelTurnStateUpdate::kTurnStarted:
      session_controller_->OnModelTurnStarted();
      suppressed_current_turn_audio_ = IsHotlRoutingActive();
      playback_status_reporter_ = std::make_unique<PlaybackStatusReporter>(
          generation_id,
          base::BindRepeating(&ConversationImpl::SendPlaybackStatusReport,
                              base::Unretained(this)));
      break;
    case ModelTurnStateUpdate::kGenerationCompleted:
      if (playback_status_reporter_) {
        playback_status_reporter_->OnGenerationCompleted(
            audio_controller_->is_playing());
      }
      break;
    case ModelTurnStateUpdate::kInterrupted:
      if (playback_status_reporter_) {
        playback_status_reporter_->OnInterrupted();
      }
      if (hotl_drain_state_ == HotlDrainState::kDraining) {
        FinishHotlPlaybackDrain("interrupted");
      }
      break;
    case ModelTurnStateUpdate::kTurnCompleted:
      suppressed_current_turn_audio_ = false;
      if (playback_status_reporter_) {
        playback_status_reporter_->CompleteIfNeeded();
        playback_status_reporter_.reset();
      }
      break;
  }
}

void ConversationImpl::OnUserTurnStateUpdate(UserTurnStateUpdate update) {
  speaker_tracker_.OnUserTurnStateUpdate(update);
}

void ConversationImpl::SendAudioStreamEnd() {
  if (session_controller_->GetSessionLifecycle() ==
      SessionLifecycle::kFinished) {
    return;
  }
  backend_->SendAudioStreamEnd();
}

void ConversationImpl::OnSpeakerChanged(Speaker old_speaker,
                                        Speaker new_speaker) {
  if (old_speaker == Speaker::kUser) {
    audio_logger_.DumpToJournal(session_controller_->GetJournal());
  }
  session_controller_->OnSpeakerChanged(new_speaker);
}

void ConversationImpl::SendPlaybackStatusReport(
    base::TimeDelta playback_progress,
    bool playback_complete,
    int64_t generation_id) {
  backend_->ReportPlaybackStatus(playback_progress, playback_complete,
                                 generation_id);
}

// static
ToolResponse ConversationImpl::OnToolResponseSending(
    base::WeakPtr<ConversationImpl> weak_this,
    std::optional<int64_t> generation_id,
    ToolResponse response) {
  if (weak_this) {
    weak_this->ClearAudioSuppressionForToolResponse(generation_id);
  }
  return response;
}

void ConversationImpl::ClearAudioSuppressionForToolResponse(
    std::optional<int64_t> generation_id) {
  if (IsHotlRoutingActive()) {
    return;
  }
  if (generation_id.has_value() && playback_status_reporter_ &&
      playback_status_reporter_->generation_id() == *generation_id) {
    suppressed_current_turn_audio_ = false;
  }
}

void ConversationImpl::OnToolCallBatch(
    std::vector<PendingToolCall> tool_calls) {
  const std::optional<int64_t> generation_id =
      playback_status_reporter_
          ? std::optional<int64_t>(playback_status_reporter_->generation_id())
          : std::nullopt;
  for (PendingToolCall& tool_call : tool_calls) {
    tool_call.callback =
        base::BindOnce(&ConversationImpl::OnToolResponseSending,
                       weak_ptr_factory_.GetWeakPtr(), generation_id)
            .Then(std::move(tool_call.callback));
  }
  session_controller_->ProcessToolCallBatch(std::move(tool_calls));
}

void ConversationImpl::OnJournalEvent(const ServerJournalEvent& journal_event) {
  session_controller_->GetJournal().HandleServerJournalEvent(journal_event);
}

}  // namespace ttc
