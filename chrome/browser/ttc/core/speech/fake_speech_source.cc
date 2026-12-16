// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ttc/core/speech/fake_speech_source.h"

#include <utility>
#include <vector>

#include "base/check.h"

namespace ttc {

FakeSpeechSource::FakeSpeechSource() = default;

FakeSpeechSource::~FakeSpeechSource() = default;

void FakeSpeechSource::Start(std::string_view locale,
                             HypothesisCallback on_hypothesis,
                             SegmentResetCallback on_segment_reset,
                             UnavailableCallback on_unavailable) {
  CHECK(!is_started_);
  CHECK(!locale.empty());
  is_started_ = true;
  locale_ = std::string(locale);
  on_hypothesis_ = std::move(on_hypothesis);
  on_segment_reset_ = std::move(on_segment_reset);
  on_unavailable_ = std::move(on_unavailable);
}

void FakeSpeechSource::Stop() {
  is_started_ = false;
  on_hypothesis_.Reset();
  on_segment_reset_.Reset();
  on_unavailable_.Reset();
  ++stop_count_;
}

void FakeSpeechSource::PushAudioChunk(base::span<const int16_t> pcm_data,
                                      const media::AudioParameters& params) {
  if (!is_started_) {
    return;
  }
  ++pushed_chunk_count_;
  pushed_sample_count_ += pcm_data.size();
}

void FakeSpeechSource::EmitHypothesis(
    std::string_view text,
    bool is_final,
    std::optional<base::TimeDelta> audio_end_time,
    std::vector<WordTiming> word_timings) {
  if (!is_started_ || !on_hypothesis_) {
    return;
  }
  HypothesisCallback callback = on_hypothesis_;
  callback.Run(Hypothesis{.text = text,
                          .is_final = is_final,
                          .audio_end_time = audio_end_time,
                          .word_timings = std::move(word_timings)});
}

void FakeSpeechSource::EmitSegmentReset() {
  if (!is_started_ || !on_segment_reset_) {
    return;
  }
  SegmentResetCallback callback = on_segment_reset_;
  callback.Run();
}

void FakeSpeechSource::EmitUnavailable() {
  if (!is_started_) {
    return;
  }
  is_started_ = false;
  on_hypothesis_.Reset();
  on_segment_reset_.Reset();
  if (on_unavailable_) {
    std::move(on_unavailable_).Run();
  }
}

}  // namespace ttc
