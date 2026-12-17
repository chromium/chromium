// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TTC_APP_CONVERSATION_IMPL_H_
#define CHROME_BROWSER_TTC_APP_CONVERSATION_IMPL_H_

#include <stdint.h>

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/containers/span.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "chrome/browser/ttc/app/audio_logger.h"
#include "chrome/browser/ttc/app/playback_status_reporter.h"
#include "chrome/browser/ttc/app/public/audio_controller.h"
#include "chrome/browser/ttc/app/speaker_tracker.h"
#include "chrome/browser/ttc/app/user_audio_end_signaller.h"
#include "chrome/browser/ttc/core/states.h"
#include "components/ttc/app/public/conversation.h"
#include "components/ttc/app/public/page_context_types.h"
#include "components/ttc/app/public/tool_types.h"
#include "components/ttc/app/ttc_backend.h"

namespace media {
class AudioParameters;
}

namespace ttc {

class SessionController;

// Manages a voice/multimodal conversation session with the TTC model.
// Wires AudioController to TtcBackend for bidirectional streaming, handling
// speech capture, audio playback, interruptions, transcripts, and tools.
class ConversationImpl : public Conversation,
                         public AudioController::Observer,
                         public TtcBackend::Observer {
 public:
  // `backend` and `audio_controller` are required and provided to enable
  // dependency injection in tests. Use MakeConversationImpl() to create a
  // conversation using the production versions of these.
  ConversationImpl(std::unique_ptr<TtcBackend> backend,
                   std::unique_ptr<AudioController> audio_controller,
                   SessionController& session_controller);
  ~ConversationImpl() override;

  ConversationImpl(const ConversationImpl&) = delete;
  ConversationImpl& operator=(const ConversationImpl&) = delete;

  // Conversation implementation:
  void Start() override;
  void Stop() override;
  void SendTextInput(const std::string& text) override;
  void SendContextUpdate(PageContextUpdate update) override;
  void OnPageContextInvalidated() override;
  void SetMicMuted(bool muted) override;
  void SetHotlAudioSink(HotlAudioSinkCallback sink) override;
  void SetAudioCaptureTap(AudioCaptureTapCallback tap) override;
  SessionJournal& GetJournal() override;

  // AudioController::Observer implementation:
  void OnCapturedAudio(base::span<const int16_t> pcm_data,
                       const media::AudioParameters& params,
                       float energy) override;
  void OnCaptureStarted() override;
  void OnCaptureStopped() override;
  void OnCaptureMuted(bool muted, bool at_stream_start) override;
  void OnModelAudioEnvelopeReady(const AudioEnvelope& envelope) override;
  void OnPlaybackProgress(base::TimeDelta played_duration,
                          bool did_fully_drain_queue) override;
  void OnAudioError(ErrorCode error) override;
  void OnPlaybackError() override;

  // TtcBackend::Observer implementation:
  void OnBackendInitialized() override;
  void OnBackendClosed() override;
  void OnBackendError(ErrorCode error) override;
  void OnTranscriptions(const std::string& input_transcription,
                        const std::string& output_transcription) override;
  void OnAudioOutput(base::span<const int16_t> audio_data,
                     int64_t sequence_number) override;
  void OnGenerationStateChanged(bool started,
                                bool completed,
                                bool interrupted) override;
  void OnModelTurnStateUpdate(ModelTurnStateUpdate update,
                              int64_t generation_id) override;
  void OnUserTurnStateUpdate(UserTurnStateUpdate update) override;
  void OnToolCallBatch(std::vector<PendingToolCall> tool_calls) override;
  void OnJournalEvent(const ServerJournalEvent& journal_event) override;

  AudioController* audio_controller() { return audio_controller_.get(); }
  TtcBackend* backend() { return backend_.get(); }
  Speaker speaker() const { return speaker_tracker_.speaker(); }

 private:
  enum class HotlDrainState {
    kIdle,
    kDraining,
    kTailGuard,
  };

  bool IsHotlRoutingActive() const;
  void FinishHotlPlaybackDrain(std::string_view reason);
  void ActivatePendingHotlAudioSink(std::string_view reason);
  static ToolResponse OnToolResponseSending(
      base::WeakPtr<ConversationImpl> weak_this,
      std::optional<int64_t> generation_id,
      ToolResponse response);
  void ClearAudioSuppressionForToolResponse(
      std::optional<int64_t> generation_id);
  void OnSpeakerChanged(Speaker old_speaker, Speaker new_speaker);
  void SendPlaybackStatusReport(base::TimeDelta playback_progress,
                                bool playback_complete,
                                int64_t generation_id);
  void SendAudioStreamEnd();

  std::unique_ptr<TtcBackend> backend_;
  std::unique_ptr<AudioController> audio_controller_;

  // Buffers captured audio during the user's turn so it can be logged to the
  // journal when the turn ends.
  AudioLogger audio_logger_;

  // Safe because the SessionController owns this object.
  const raw_ref<SessionController> session_controller_;

  SpeakerTracker speaker_tracker_;
  UserAudioEndSignaller user_audio_end_signaller_;
  std::unique_ptr<PlaybackStatusReporter> playback_status_reporter_;

  HotlAudioSinkCallback hotl_audio_sink_;
  // Non-null while waiting for already-queued model playback to drain and for
  // the post-drain tail guard before activating `hotl_audio_sink_`. Mutually
  // exclusive with `hotl_audio_sink_`.
  HotlAudioSinkCallback pending_hotl_audio_sink_;
  HotlDrainState hotl_drain_state_ = HotlDrainState::kIdle;
  base::OneShotTimer hotl_playback_drain_timer_;
  // Tracks whether incoming model audio for the active turn was suppressed by
  // HOTL routing so clearing the sink early (for example, on a speech error or
  // drain cancellation) does not resume playback mid-sentence or over an open
  // confirmation. Cleared when a matching tool response is sent, on turn
  // boundaries, or on Stop().
  bool suppressed_current_turn_audio_ = false;
  AudioCaptureTapCallback audio_capture_tap_;

  base::ScopedObservation<AudioController, AudioController::Observer>
      audio_controller_observation_{this};
  base::WeakPtrFactory<ConversationImpl> weak_ptr_factory_{this};
};

}  // namespace ttc

#endif  // CHROME_BROWSER_TTC_APP_CONVERSATION_IMPL_H_
