// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TTC_CORE_SPEECH_FAKE_SPEECH_SOURCE_H_
#define CHROME_BROWSER_TTC_CORE_SPEECH_FAKE_SPEECH_SOURCE_H_

#include <stddef.h>
#include <stdint.h>

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/containers/span.h"
#include "base/time/time.h"
#include "chrome/browser/ttc/core/speech/speech_source.h"

namespace ttc {

// Test double for SpeechSource that records calls and lets tests inject
// hypotheses and unavailability events.
class FakeSpeechSource : public SpeechSource {
 public:
  FakeSpeechSource();
  FakeSpeechSource(const FakeSpeechSource&) = delete;
  FakeSpeechSource& operator=(const FakeSpeechSource&) = delete;
  ~FakeSpeechSource() override;

  // SpeechSource:
  void Start(std::string_view locale,
             HypothesisCallback on_hypothesis,
             SegmentResetCallback on_segment_reset,
             UnavailableCallback on_unavailable) override;
  void Stop() override;
  void PushAudioChunk(base::span<const int16_t> pcm_data,
                      const media::AudioParameters& params) override;

  // Delivers a hypothesis to the registered callback, if started.
  void EmitHypothesis(
      std::string_view text,
      bool is_final = false,
      std::optional<base::TimeDelta> audio_end_time = std::nullopt,
      std::vector<WordTiming> word_timings = {});

  // Signals that the recognizer dropped the current unsettled segment (e.g. on
  // a session restart), if started.
  void EmitSegmentReset();

  // Delivers unavailability and marks the source stopped, if started.
  void EmitUnavailable();

  bool is_started() const { return is_started_; }
  const std::string& locale() const { return locale_; }
  size_t pushed_chunk_count() const { return pushed_chunk_count_; }
  size_t pushed_sample_count() const { return pushed_sample_count_; }
  size_t stop_count() const { return stop_count_; }

 private:
  bool is_started_ = false;
  std::string locale_;
  HypothesisCallback on_hypothesis_;
  SegmentResetCallback on_segment_reset_;
  UnavailableCallback on_unavailable_;
  size_t pushed_chunk_count_ = 0;
  size_t pushed_sample_count_ = 0;
  size_t stop_count_ = 0;
};

}  // namespace ttc

#endif  // CHROME_BROWSER_TTC_CORE_SPEECH_FAKE_SPEECH_SOURCE_H_
