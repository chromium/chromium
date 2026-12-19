// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_BROWSER_SPEECH_TTS_SYNTHESIZER_HOST_MAC_H_
#define CONTENT_BROWSER_SPEECH_TTS_SYNTHESIZER_HOST_MAC_H_

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>

#include "base/functional/callback.h"
#include "base/memory/weak_ptr.h"
#include "base/sequence_checker.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "content/common/content_export.h"
#include "content/services/tts_mac/public/mojom/tts_mac.mojom.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"

namespace content {

struct UtteranceContinuousParameters;

// Browser-side coordinator that strips SSML markup, forwards macOS native TTS
// synthesis requests to the sandboxed `TtsService` utility process, and relays
// validated UTF-16 playback events back to `TtsController`.
//
// Sequence-affine: must be constructed, called, and destroyed on a single
// sequence (the browser UI thread).
class CONTENT_EXPORT TtsSynthesizerHostMac final
    : public tts_mac::mojom::TtsEventObserver {
 public:
  static constexpr base::TimeDelta kDefaultIdleTimeout = base::Seconds(30);

  using ServiceLauncher = base::RepeatingCallback<void(
      mojo::PendingReceiver<tts_mac::mojom::TtsService>)>;

  TtsSynthesizerHostMac();
  TtsSynthesizerHostMac(const TtsSynthesizerHostMac&) = delete;
  TtsSynthesizerHostMac& operator=(const TtsSynthesizerHostMac&) = delete;
  ~TtsSynthesizerHostMac() override;

  // Strips SSML markup from `utterance`, starts synthesis in the utility
  // service, and invokes `on_speak_finished` with whether speaking began.
  void Speak(int utterance_id,
             const std::string& utterance,
             const std::string& native_voice_identifier,
             const UtteranceContinuousParameters& params,
             base::OnceCallback<void(bool)> on_speak_finished);

  // Cancels any in-flight or active utterance and schedules idle teardown.
  bool StopSpeaking();

  // Pauses the active utterance if not already paused.
  void Pause();

  // Resumes the active utterance if currently paused.
  void Resume();

  // Returns whether an utterance is currently active or awaiting SSML parsing.
  bool IsSpeaking() const;

  // Stops active speech and immediately disconnects the utility service.
  void Shutdown();

  // Overrides utility service launch for unit tests.
  void SetServiceLauncherForTesting(ServiceLauncher launcher);

  // Returns whether the Mojo remote to `TtsService` is currently bound.
  bool IsServiceBoundForTesting() const;

  // Flushes queued Mojo messages to `TtsService` if bound.
  void FlushForTesting();

 private:
  // tts_mac::mojom::TtsEventObserver:
  void OnStarted() override;
  void OnWordBoundary(uint32_t char_index, uint32_t char_length) override;
  void OnFinished() override;
  void OnError() override;

  // Dispatches `parsed_utterance` to the utility service if `request_seq` is
  // still current.
  void SendSpeakRequest(uint64_t request_seq,
                        const std::string& native_voice_identifier,
                        const UtteranceContinuousParameters& params,
                        base::OnceCallback<void(bool)> on_speak_finished,
                        const std::string& parsed_utterance);

  // Launches and binds the utility service if not already connected.
  void EnsureServiceBound();

  // Resets per-utterance tracking fields without notifying `TtsController`.
  void ClearActiveUtteranceState();

  // Resets active utterance state and reports `TTS_EVENT_ERROR` to
  // `TtsController`.
  void FailActiveUtterance();

  // Handles unexpected disconnection of the `TtsService` remote.
  void OnServiceDisconnected();

  // Handles disconnection of the per-utterance `TtsEventObserver` pipe.
  void OnObserverDisconnected();

  // Starts the idle disconnect timer if the service is bound and idle.
  void ScheduleIdleReset();

  SEQUENCE_CHECKER(sequence_checker_);

  ServiceLauncher service_launcher_for_testing_;
  mojo::Remote<tts_mac::mojom::TtsService> service_remote_;
  // Bound from when the active utterance is sent to the service until that
  // utterance ends, fails or is stopped. `service_remote_` is bound for at
  // least as long.
  mojo::Receiver<tts_mac::mojom::TtsEventObserver> utterance_observer_receiver_{
      this};
  base::OneShotTimer idle_timer_;

  // Incremented whenever the active utterance changes, so that the reply to a
  // StripSSML() call made for an earlier utterance is dropped.
  uint64_t request_sequence_ = 0;
  // The active utterance, set from Speak() until it ends, fails or is stopped.
  std::optional<int> utterance_id_;
  size_t utterance_utf16_length_ = 0;
  int last_char_index_ = 0;
  bool started_ = false;
  bool paused_ = false;
  // Set if OnStarted() arrives while `paused_` so TTS_EVENT_START is deferred
  // until Resume() instead of marking a paused tab audible.
  bool pending_start_event_ = false;

  base::WeakPtrFactory<TtsSynthesizerHostMac> weak_factory_{this};
};

}  // namespace content

#endif  // CONTENT_BROWSER_SPEECH_TTS_SYNTHESIZER_HOST_MAC_H_
