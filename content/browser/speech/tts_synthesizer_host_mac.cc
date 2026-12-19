// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/speech/tts_synthesizer_host_mac.h"

#include <utility>

#include "base/functional/bind.h"
#include "base/location.h"
#include "base/numerics/safe_conversions.h"
#include "base/strings/utf_string_conversions.h"
#include "content/public/browser/service_process_host.h"
#include "content/public/browser/tts_controller.h"
#include "content/public/browser/tts_utterance.h"
#include "content/public/common/content_switches.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "third_party/blink/public/strings/grit/blink_strings.h"

namespace content {

namespace {

constexpr int kNoLength = -1;

}  // namespace

TtsSynthesizerHostMac::TtsSynthesizerHostMac() = default;

TtsSynthesizerHostMac::~TtsSynthesizerHostMac() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  Shutdown();
}

void TtsSynthesizerHostMac::Speak(
    int utterance_id,
    const std::string& utterance,
    const std::string& native_voice_identifier,
    const UtteranceContinuousParameters& params,
    base::OnceCallback<void(bool)> on_speak_finished) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  idle_timer_.Stop();
  if (utterance_observer_receiver_.is_bound()) {
    utterance_observer_receiver_.reset();
    service_remote_->Stop();
  }

  const uint64_t request_seq = ++request_sequence_;
  ClearActiveUtteranceState();
  utterance_id_ = utterance_id;

  TtsController::GetInstance()->StripSSML(
      utterance, base::BindOnce(&TtsSynthesizerHostMac::SendSpeakRequest,
                                weak_factory_.GetWeakPtr(), request_seq,
                                native_voice_identifier, params,
                                std::move(on_speak_finished)));
}

void TtsSynthesizerHostMac::SendSpeakRequest(
    uint64_t request_seq,
    const std::string& native_voice_identifier,
    const UtteranceContinuousParameters& params,
    base::OnceCallback<void(bool)> on_speak_finished,
    const std::string& parsed_utterance) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (request_seq != request_sequence_) {
    std::move(on_speak_finished).Run(false);
    return;
  }

  EnsureServiceBound();
  // Only used as the upper bound of the word boundaries that the service may
  // report, so invalid UTF-8 is not an error here. The service reports an
  // error for text that it cannot convert.
  utterance_utf16_length_ = base::UTF8ToUTF16(parsed_utterance).size();

  auto request = tts_mac::mojom::TtsUtteranceRequest::New(
      parsed_utterance, native_voice_identifier, params.rate, params.pitch,
      params.volume);

  mojo::PendingRemote<tts_mac::mojom::TtsEventObserver> observer_remote =
      utterance_observer_receiver_.BindNewPipeAndPassRemote();
  // `base::Unretained(this)` is safe because `this` owns
  // `utterance_observer_receiver_`.
  utterance_observer_receiver_.set_disconnect_handler(base::BindOnce(
      &TtsSynthesizerHostMac::OnObserverDisconnected, base::Unretained(this)));

  service_remote_->Speak(std::move(request), std::move(observer_remote));
  if (paused_) {
    service_remote_->Pause();
  }
  std::move(on_speak_finished).Run(true);
}

bool TtsSynthesizerHostMac::StopSpeaking() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  ++request_sequence_;
  if (utterance_observer_receiver_.is_bound()) {
    utterance_observer_receiver_.reset();
    service_remote_->Stop();
  }
  ClearActiveUtteranceState();
  ScheduleIdleReset();
  return true;
}

void TtsSynthesizerHostMac::Pause() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!paused_ && utterance_id_) {
    if (utterance_observer_receiver_.is_bound()) {
      service_remote_->Pause();
    }
    paused_ = true;
    TtsController::GetInstance()->OnTtsEvent(*utterance_id_, TTS_EVENT_PAUSE,
                                             last_char_index_, kNoLength,
                                             std::string());
  }
}

void TtsSynthesizerHostMac::Resume() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (paused_ && utterance_id_) {
    if (utterance_observer_receiver_.is_bound()) {
      service_remote_->Resume();
    }
    paused_ = false;
    const int resumed_id = *utterance_id_;
    TtsController::GetInstance()->OnTtsEvent(resumed_id, TTS_EVENT_RESUME,
                                             last_char_index_, kNoLength,
                                             std::string());
    if (pending_start_event_ && utterance_id_ == resumed_id && !paused_) {
      pending_start_event_ = false;
      TtsController::GetInstance()->OnTtsEvent(resumed_id, TTS_EVENT_START,
                                               /*char_index=*/0, kNoLength,
                                               std::string());
    }
  }
}

bool TtsSynthesizerHostMac::IsSpeaking() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return utterance_id_.has_value();
}

void TtsSynthesizerHostMac::Shutdown() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  StopSpeaking();
  idle_timer_.Stop();
  service_remote_.reset();
}

void TtsSynthesizerHostMac::OnStarted() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (started_) {
    utterance_observer_receiver_.ReportBadMessage("Duplicate OnStarted");
    service_remote_.reset();
    FailActiveUtterance();
    return;
  }
  started_ = true;
  last_char_index_ = 0;
  if (paused_) {
    pending_start_event_ = true;
    return;
  }
  TtsController::GetInstance()->OnTtsEvent(*utterance_id_, TTS_EVENT_START,
                                           /*char_index=*/0, kNoLength,
                                           std::string());
}

void TtsSynthesizerHostMac::OnWordBoundary(uint32_t char_index,
                                           uint32_t char_length) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  const uint64_t end = uint64_t{char_index} + char_length;
  if (char_length == 0 || end > utterance_utf16_length_ ||
      !base::IsValueInRangeForNumericType<int>(end)) {
    utterance_observer_receiver_.ReportBadMessage("Out-of-range word boundary");
    service_remote_.reset();
    FailActiveUtterance();
    return;
  }
  last_char_index_ = static_cast<int>(char_index);
  TtsController::GetInstance()->OnTtsEvent(
      *utterance_id_, TTS_EVENT_WORD, last_char_index_,
      static_cast<int>(char_length), std::string());
}

void TtsSynthesizerHostMac::OnFinished() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // Reset active state before `OnTtsEvent`, which synchronously dispatches the
  // next queued utterance on `this`.
  ++request_sequence_;
  const int completed_id = *utterance_id_;
  const int end_char_index = base::saturated_cast<int>(utterance_utf16_length_);
  utterance_observer_receiver_.reset();
  ClearActiveUtteranceState();
  ScheduleIdleReset();

  TtsController::GetInstance()->OnTtsEvent(
      completed_id, TTS_EVENT_END, end_char_index, kNoLength, std::string());
}

void TtsSynthesizerHostMac::OnError() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  FailActiveUtterance();
}

void TtsSynthesizerHostMac::SetServiceLauncherForTesting(
    ServiceLauncher launcher) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  service_launcher_for_testing_ = std::move(launcher);
}

bool TtsSynthesizerHostMac::IsServiceBoundForTesting() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return service_remote_.is_bound();
}

void TtsSynthesizerHostMac::FlushForTesting() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (service_remote_.is_bound()) {
    service_remote_.FlushForTesting();  // IN-TEST
  }
}

void TtsSynthesizerHostMac::EnsureServiceBound() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (service_remote_.is_bound()) {
    return;
  }

  auto receiver = service_remote_.BindNewPipeAndPassReceiver();
  if (service_launcher_for_testing_) {
    service_launcher_for_testing_.Run(std::move(receiver));
  } else {
    // AVSpeechSynthesizerDelegate callbacks require an NS/CFRunLoop pump on the
    // utility process main thread (MessagePumpNSRunLoop when sandboxed).
    ServiceProcessHost::Launch(
        std::move(receiver),
        ServiceProcessHost::Options()
            .WithDisplayName(IDS_TTS_SERVICE_DISPLAY_NAME)
            .WithExtraCommandLineSwitches({switches::kMessageLoopTypeUi})
            .Pass());
  }

  // `base::Unretained(this)` is safe because `this` owns `service_remote_`.
  service_remote_.set_disconnect_handler(base::BindOnce(
      &TtsSynthesizerHostMac::OnServiceDisconnected, base::Unretained(this)));
}

void TtsSynthesizerHostMac::ClearActiveUtteranceState() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  utterance_id_.reset();
  utterance_utf16_length_ = 0;
  last_char_index_ = 0;
  started_ = false;
  paused_ = false;
  pending_start_event_ = false;
}

void TtsSynthesizerHostMac::FailActiveUtterance() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // As in OnFinished(), reset active state before `OnTtsEvent`.
  ++request_sequence_;
  const int failed_id = *utterance_id_;
  const int char_index = last_char_index_;
  utterance_observer_receiver_.reset();
  ClearActiveUtteranceState();
  ScheduleIdleReset();

  TtsController::GetInstance()->OnTtsEvent(
      failed_id, TTS_EVENT_ERROR, char_index, kNoLength, std::string());
}

void TtsSynthesizerHostMac::OnServiceDisconnected() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  idle_timer_.Stop();
  service_remote_.reset();
  // An utterance that has not been sent to the service yet is not affected:
  // SendSpeakRequest() launches the service again.
  if (utterance_observer_receiver_.is_bound()) {
    FailActiveUtterance();
  }
}

void TtsSynthesizerHostMac::OnObserverDisconnected() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  idle_timer_.Stop();
  service_remote_.reset();
  FailActiveUtterance();
}

void TtsSynthesizerHostMac::ScheduleIdleReset() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // A timer that is already running is left alone, so that StopSpeaking()
  // calls made while nothing is being spoken don't keep the service alive.
  if (!service_remote_.is_bound() || idle_timer_.IsRunning()) {
    return;
  }
  // `base::Unretained` is safe because `this` owns both `idle_timer_` and
  // `service_remote_`. Speak() stops the timer, so it only fires while idle.
  idle_timer_.Start(
      FROM_HERE, kDefaultIdleTimeout,
      base::BindOnce(&mojo::Remote<tts_mac::mojom::TtsService>::reset,
                     base::Unretained(&service_remote_)));
}

}  // namespace content
