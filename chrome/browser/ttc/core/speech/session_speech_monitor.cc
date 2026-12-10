// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ttc/core/speech/session_speech_monitor.h"

#include <stddef.h>
#include <stdint.h>

#include <algorithm>
#include <memory>
#include <string_view>
#include <utility>

#include "base/check.h"
#include "base/check_op.h"
#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/histogram_functions.h"
#include "base/numerics/safe_conversions.h"
#include "base/time/time.h"
#include "chrome/browser/ttc/core/speech/deictic_word_detector.h"
#include "chrome/browser/ttc/core/speech/speech_source.h"
#include "chrome/browser/ttc/core/states.h"
#include "components/ttc/app/public/conversation.h"
#include "media/base/audio_parameters.h"
#include "media/base/audio_timestamp_helper.h"

namespace ttc {

SessionSpeechMonitor::SessionSpeechMonitor(
    Conversation& conversation,
    std::unique_ptr<SpeechSource> source,
    std::string_view locale,
    base::TimeDelta speech_lag,
    WordDetectedCallback on_word_detected,
    WordRetractedCallback on_word_retracted)
    : conversation_(conversation),
      source_(std::move(source)),
      speech_lag_(speech_lag),
      detector_(locale),
      on_word_detected_(std::move(on_word_detected)),
      on_word_retracted_(std::move(on_word_retracted)) {
  CHECK(source_);
  CHECK(on_word_detected_);
  CHECK(on_word_retracted_);
  CHECK(DeicticWordDetector::IsLanguageSupported(locale));

  // `base::Unretained(this)` is safe: `source_` is owned by `this` and stopped
  // in `Stop()`, and the audio capture tap is cleared in `Stop()`, which the
  // destructor calls. The source runs no callback from inside `Start()`, so
  // none runs before this constructor returns.
  source_->Start(
      locale,
      base::BindRepeating(&SessionSpeechMonitor::OnHypothesis,
                          base::Unretained(this)),
      base::BindRepeating(&SessionSpeechMonitor::OnSegmentReset,
                          base::Unretained(this)),
      base::BindOnce(&SessionSpeechMonitor::Stop, base::Unretained(this)));
  // A source that broke that rule would have stopped the monitor by now, and
  // nothing would detach a tap that is attached after that.
  CHECK(active_);
  conversation_->SetAudioCaptureTap(base::BindRepeating(
      &SessionSpeechMonitor::OnCapturedAudio, base::Unretained(this)));
}

SessionSpeechMonitor::~SessionSpeechMonitor() {
  Stop();
}

void SessionSpeechMonitor::Stop() {
  if (!active_) {
    return;
  }
  active_ = false;
  // The counts of a turn that is under way are recorded now.
  OnTurnEnded();
  // If a word callback led here, OnHypothesis() reports nothing more.
  weak_factory_.InvalidateWeakPtrs();
  conversation_->SetAudioCaptureTap(base::NullCallback());
  source_->Stop();
}

void SessionSpeechMonitor::OnSpeakerChanged(Speaker speaker) {
  if (!active_) {
    return;
  }
  speaker_ = speaker;
  if (speaker_ == Speaker::kUser) {
    in_turn_ = true;
  }
}

void SessionSpeechMonitor::OnTurnEnded() {
  if (!in_turn_) {
    return;
  }
  base::UmaHistogramExactLinear("Ttc.GetPointer.Speech.WordsDetectedPerTurn",
                                words_detected_in_turn_, 20);
  base::UmaHistogramExactLinear("Ttc.GetPointer.Speech.WordsRetractedPerTurn",
                                words_retracted_in_turn_, 20);
  in_turn_ = false;
  words_detected_in_turn_ = 0;
  words_retracted_in_turn_ = 0;
}

void SessionSpeechMonitor::OnCapturedAudio(
    base::span<const int16_t> pcm_data,
    const media::AudioParameters& params) {
  // Stop() clears the tap, so no audio arrives while inactive.
  CHECK(active_);
  if (pcm_data.empty()) {
    return;
  }
  CHECK(params.IsValid());
  CHECK_EQ(pcm_data.size() % params.channels(), 0u);
  const size_t frames = pcm_data.size() / params.channels();
  total_audio_pushed_ += media::AudioTimestampHelper::FramesToTime(
      base::checked_cast<int64_t>(frames), params.sample_rate());
  // TODO(crbug.com/592328064): No audio arrives here while the microphone is
  // muted or HOTL has it, and the audio clock is not reset for such a gap. A
  // hypothesis with audio timing for speech from before the gap, if it arrives
  // after the gap, gets a time that is late by the length of the gap. Keep the
  // times of a few earlier chunks to place it, once a source reports audio
  // timing.
  last_audio_push_time_ = base::TimeTicks::Now();
  source_->PushAudioChunk(pcm_data, params);
}

void SessionSpeechMonitor::OnHypothesis(
    const SpeechSource::Hypothesis& hypothesis) {
  // Stop() stops the source, which clears its callbacks.
  CHECK(active_);

  const DeicticWordDetector::Update update =
      detector_.ProcessHypothesis(hypothesis.text, hypothesis.is_final);
  // Suppress both detections and retractions while the model speaks so
  // playback echo revisions do not alter the turn's cached snapshots (which
  // are cleared when the model turn completes).
  if (speaker_ == Speaker::kModel) {
    return;
  }

  // The server's report that the user is speaking can arrive after the
  // recognizer has heard a word, so OnSpeakerChanged() may not have opened the
  // turn yet. A word opens it too; otherwise it would not be counted.
  if (!update.retracted_slot_ids.empty() || !update.detected.empty()) {
    in_turn_ = true;
  }
  // A word callback may stop or destroy this monitor, e.g. by ending the
  // session. Nothing more is reported after that.
  const base::WeakPtr<SessionSpeechMonitor> weak_this =
      weak_factory_.GetWeakPtr();
  for (uint64_t slot_id : update.retracted_slot_ids) {
    ++words_retracted_in_turn_;
    on_word_retracted_.Run(slot_id);
    if (!weak_this) {
      return;
    }
  }
  if (update.detected.empty()) {
    return;
  }

  base::TimeTicks word_time;
  if (hypothesis.audio_end_time && !last_audio_push_time_.is_null()) {
    // The word was spoken that long before the end of the audio pushed so
    // far, and no later than that: no audio has come in since.
    const base::TimeDelta lookback = std::max(
        base::TimeDelta(), total_audio_pushed_ - *hypothesis.audio_end_time);
    word_time = last_audio_push_time_ - lookback;
  } else {
    word_time = base::TimeTicks::Now() - speech_lag_;
  }
  for (const DeicticWordDetector::Detection& detection : update.detected) {
    ++words_detected_in_turn_;
    on_word_detected_.Run(detection.slot_id, detection.word, word_time);
    if (!weak_this) {
      return;
    }
  }
}

void SessionSpeechMonitor::OnSegmentReset() {
  CHECK(active_);
  detector_.Reset();
  total_audio_pushed_ = base::TimeDelta();
  last_audio_push_time_ = base::TimeTicks();
}

}  // namespace ttc
