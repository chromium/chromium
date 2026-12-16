// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TTC_CORE_SPEECH_SPEECH_SOURCE_H_
#define CHROME_BROWSER_TTC_CORE_SPEECH_SPEECH_SOURCE_H_

#include <stdint.h>

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/containers/span.h"
#include "base/functional/callback.h"
#include "base/time/time.h"

namespace media {
class AudioParameters;
}  // namespace media

namespace ttc {

// Interface for an on-device (or fallback) speech recognizer that delivers
// incremental hypotheses during a TTC session. One implementation per platform
// (for example, Android's recognizer on Android desktop, SODA on desktop).
class SpeechSource {
 public:
  // Word-level audio timing within a Hypothesis segment.
  struct WordTiming {
    std::string text;
    base::TimeDelta audio_start_time;
    base::TimeDelta audio_end_time;

    bool operator==(const WordTiming&) const = default;
  };

  // Current hypothesis for the active speech segment. Passed synchronously to
  // HypothesisCallback; `text` is only valid for the duration of the call.
  struct Hypothesis {
    // Current UTF-8 transcript for the active segment.
    std::string_view text;
    // True when the segment is finalized and the next hypothesis begins a new
    // segment.
    bool is_final = false;
    // Cumulative duration of PCM audio pushed via PushAudioChunk() (not
    // wall-clock time) corresponding to the end of `text`, if the source
    // reports audio timing. Measured from Start(), or from the most recent
    // `on_segment_reset` callback.
    std::optional<base::TimeDelta> audio_end_time;
    // Optional per-word audio timing entries aligned with `text`, measured in
    // the same audio clock as `audio_end_time`. Empty when the source only
    // reports segment-level timing or no word timing.
    std::vector<WordTiming> word_timings;
  };

  using HypothesisCallback = base::RepeatingCallback<void(const Hypothesis&)>;
  using SegmentResetCallback = base::RepeatingClosure;
  using UnavailableCallback = base::OnceClosure;

  virtual ~SpeechSource() = default;

  // Starts recognition for `locale` (non-empty BCP-47 tag, e.g. "en-US").
  // Runs `on_hypothesis` as partial and final results arrive,
  // `on_segment_reset` if the recognizer restarts or drops the current
  // unsettled segment without a final hypothesis, or `on_unavailable` if
  // recognition cannot start or permanently stops. Callers must call Stop()
  // before calling Start() again. Never runs any callback synchronously from
  // Start().
  virtual void Start(std::string_view locale,
                     HypothesisCallback on_hypothesis,
                     SegmentResetCallback on_segment_reset,
                     UnavailableCallback on_unavailable) = 0;

  // Stops recognition and clears callbacks. Must be idempotent and safe to call
  // synchronously from any callback.
  virtual void Stop() = 0;

  // Feeds a captured signed 16-bit PCM chunk to the recognizer. Calls while
  // stopped are a no-op.
  virtual void PushAudioChunk(base::span<const int16_t> pcm_data,
                              const media::AudioParameters& params) = 0;
};

}  // namespace ttc

#endif  // CHROME_BROWSER_TTC_CORE_SPEECH_SPEECH_SOURCE_H_
