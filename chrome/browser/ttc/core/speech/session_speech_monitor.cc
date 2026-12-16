// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ttc/core/speech/session_speech_monitor.h"

#include <stddef.h>
#include <stdint.h>

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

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

namespace {

constexpr base::TimeDelta kMaxWordAnchorLead = base::Milliseconds(75);

struct TimingToken {
  std::string text;
  size_t timing_index = 0;
};

// Looks ahead slightly to resynchronize `hyp_tokens[h..]` and
// `timing_tokens[t..]` across punctuation or tokenization diffs, preferring
// the longest consecutive token run and leaving ambiguous single-token repeated
// words unaligned.
std::optional<std::pair<size_t, size_t>> FindResyncOffsets(
    base::span<const std::string> hyp_tokens,
    size_t h,
    base::span<const TimingToken> timing_tokens,
    size_t t) {
  constexpr size_t kMaxLookahead = 3;
  const size_t hyp_limit = std::min(hyp_tokens.size(), h + kMaxLookahead + 1);
  const size_t timing_limit =
      std::min(timing_tokens.size(), t + kMaxLookahead + 1);
  size_t best_dh = 0;
  size_t best_dt = 0;
  size_t best_run = 0;
  size_t best_skip = kMaxLookahead + 1;
  bool tied = false;
  for (size_t total_skip = 1; total_skip <= kMaxLookahead; ++total_skip) {
    for (size_t dh = 0; dh <= total_skip; ++dh) {
      const size_t dt = total_skip - dh;
      if (h + dh >= hyp_tokens.size() || t + dt >= timing_tokens.size() ||
          hyp_tokens[h + dh] != timing_tokens[t + dt].text) {
        continue;
      }
      size_t run = 0;
      while (h + dh + run < hyp_tokens.size() &&
             t + dt + run < timing_tokens.size() &&
             hyp_tokens[h + dh + run] == timing_tokens[t + dt + run].text) {
        ++run;
      }
      if (run > best_run || (run == best_run && total_skip < best_skip)) {
        best_dh = dh;
        best_dt = dt;
        best_run = run;
        best_skip = total_skip;
        tied = false;
      } else if (run == best_run && total_skip == best_skip) {
        tied = true;
      }
    }
  }
  if (best_run == 0 || tied) {
    return std::nullopt;
  }
  if (best_run == 1) {
    const std::string& token = hyp_tokens[h + best_dh];
    size_t hyp_matches = 0;
    for (size_t i = h; i < hyp_limit; ++i) {
      if (hyp_tokens[i] == token) {
        ++hyp_matches;
      }
    }
    size_t timing_matches = 0;
    for (size_t i = t; i < timing_limit; ++i) {
      if (timing_tokens[i].text == token) {
        ++timing_matches;
      }
    }
    if (hyp_matches > 1 || timing_matches > 1) {
      return std::nullopt;
    }
  }
  return std::pair(best_dh, best_dt);
}

// Maps each token index in `hypothesis_text` (under
// DeicticWordDetector::Tokenize) to an index in `word_timings`, or nullopt if
// tokenization diverges and the token cannot be aligned.
std::vector<std::optional<size_t>> MapTokensToWordTimings(
    std::string_view hypothesis_text,
    base::span<const SpeechSource::WordTiming> word_timings) {
  if (word_timings.empty()) {
    return {};
  }
  const std::vector<std::string> hyp_tokens =
      DeicticWordDetector::Tokenize(hypothesis_text);
  std::vector<std::optional<size_t>> result(hyp_tokens.size());
  if (hyp_tokens.empty()) {
    return result;
  }

  std::vector<TimingToken> timing_tokens;
  timing_tokens.reserve(word_timings.size());
  for (size_t i = 0; i < word_timings.size(); ++i) {
    for (std::string& token :
         DeicticWordDetector::Tokenize(word_timings[i].text)) {
      timing_tokens.push_back({.text = std::move(token), .timing_index = i});
    }
  }

  size_t h = 0;
  size_t t = 0;
  while (h < hyp_tokens.size() && t < timing_tokens.size()) {
    if (hyp_tokens[h] == timing_tokens[t].text) {
      result[h] = timing_tokens[t].timing_index;
      ++h;
      ++t;
      continue;
    }
    if (std::optional<std::pair<size_t, size_t>> offsets =
            FindResyncOffsets(hyp_tokens, h, timing_tokens, t)) {
      h += offsets->first;
      t += offsets->second;
    } else {
      ++h;
      ++t;
    }
  }
  return result;
}

base::TimeDelta WordAnchorAudioTime(const SpeechSource::WordTiming& timing) {
  const base::TimeDelta end =
      std::max(timing.audio_start_time, timing.audio_end_time);
  const base::TimeDelta duration = end - timing.audio_start_time;
  return timing.audio_start_time + std::min(kMaxWordAnchorLead, duration / 2);
}

base::TimeTicks AudioTimeToTimeTicks(base::TimeDelta audio_time,
                                     base::TimeDelta total_audio_pushed,
                                     base::TimeTicks last_audio_push_time) {
  const base::TimeDelta lookback =
      std::max(base::TimeDelta(), total_audio_pushed - audio_time);
  return last_audio_push_time - lookback;
}

}  // namespace

SessionSpeechMonitor::SessionSpeechMonitor(
    Conversation& conversation,
    std::unique_ptr<SpeechSource> source,
    std::string_view locale,
    base::TimeDelta speech_lag,
    WordDetectedCallback on_word_detected,
    WordRetractedCallback on_word_retracted,
    WordTimeUpdatedCallback on_word_time_updated)
    : conversation_(conversation),
      source_(std::move(source)),
      speech_lag_(speech_lag),
      detector_(locale),
      on_word_detected_(std::move(on_word_detected)),
      on_word_retracted_(std::move(on_word_retracted)),
      on_word_time_updated_(std::move(on_word_time_updated)) {
  CHECK(source_);
  CHECK(on_word_detected_);
  CHECK(on_word_retracted_);
  CHECK(on_word_time_updated_);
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
  const bool has_audio_clock = !last_audio_push_time_.is_null();
  const bool has_word_timings =
      has_audio_clock && !hypothesis.word_timings.empty();
  if (update.detected.empty() &&
      (!has_word_timings || update.surviving.empty())) {
    return;
  }

  const std::vector<std::optional<size_t>> token_timings =
      has_word_timings
          ? MapTokensToWordTimings(hypothesis.text, hypothesis.word_timings)
          : std::vector<std::optional<size_t>>();

  auto resolve_token_time =
      [&](size_t token_index) -> std::optional<base::TimeTicks> {
    if (!has_word_timings || token_index >= token_timings.size() ||
        !token_timings[token_index].has_value()) {
      return std::nullopt;
    }
    const SpeechSource::WordTiming& timing =
        hypothesis.word_timings[*token_timings[token_index]];
    return AudioTimeToTimeTicks(WordAnchorAudioTime(timing),
                                total_audio_pushed_, last_audio_push_time_);
  };

  if (has_word_timings) {
    for (const DeicticWordDetector::Detection& slot : update.surviving) {
      if (std::optional<base::TimeTicks> refined_time =
              resolve_token_time(slot.token_index)) {
        on_word_time_updated_.Run(slot.slot_id, slot.word, *refined_time);
        if (!weak_this) {
          return;
        }
      }
    }
  }

  if (update.detected.empty()) {
    return;
  }

  base::TimeTicks fallback_word_time;
  if (hypothesis.audio_end_time && has_audio_clock) {
    fallback_word_time = AudioTimeToTimeTicks(
        *hypothesis.audio_end_time, total_audio_pushed_, last_audio_push_time_);
  } else {
    fallback_word_time = base::TimeTicks::Now() - speech_lag_;
  }
  for (const DeicticWordDetector::Detection& detection : update.detected) {
    ++words_detected_in_turn_;
    const base::TimeTicks word_time =
        resolve_token_time(detection.token_index).value_or(fallback_word_time);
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
