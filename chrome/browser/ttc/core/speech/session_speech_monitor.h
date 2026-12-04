// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TTC_CORE_SPEECH_SESSION_SPEECH_MONITOR_H_
#define CHROME_BROWSER_TTC_CORE_SPEECH_SESSION_SPEECH_MONITOR_H_

#include <stdint.h>

#include <memory>
#include <string>
#include <string_view>

#include "base/containers/span.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/time/time.h"
#include "chrome/browser/ttc/core/speech/deictic_word_detector.h"
#include "chrome/browser/ttc/core/speech/speech_source.h"
#include "chrome/browser/ttc/core/states.h"

namespace media {
class AudioParameters;
}  // namespace media

namespace ttc {

class Conversation;

// Feeds a session's captured microphone audio from `Conversation`'s audio tap
// into a `SpeechSource`, runs `DeicticWordDetector` on the resulting
// hypotheses, and notifies callbacks with each detected word's estimated spoken
// time (or retracted slot). Keeps the detector in sync while suppressing
// callbacks while the model is speaking so playback echo does not trigger
// detections.
class SessionSpeechMonitor {
 public:
  using WordDetectedCallback = base::RepeatingCallback<
      void(uint64_t slot_id, std::string_view word, base::TimeTicks time)>;
  using WordRetractedCallback = base::RepeatingCallback<void(uint64_t slot_id)>;

  // `conversation` must outlive this monitor. `speech_lag` is subtracted from
  // arrival time when `source` does not report audio timing. The word callbacks
  // may stop or destroy the monitor.
  SessionSpeechMonitor(Conversation& conversation,
                       std::unique_ptr<SpeechSource> source,
                       std::string_view locale,
                       base::TimeDelta speech_lag,
                       WordDetectedCallback on_word_detected,
                       WordRetractedCallback on_word_retracted);
  SessionSpeechMonitor(const SessionSpeechMonitor&) = delete;
  SessionSpeechMonitor& operator=(const SessionSpeechMonitor&) = delete;
  ~SessionSpeechMonitor();

  // Starts `source_` and attaches to `conversation_`'s audio capture tap. Does
  // nothing if `locale_` is unsupported or the monitor is already active.
  void Start();

  // Stops `source_` and detaches from the audio capture tap.
  void Stop();

  // Updates the current speaker. Hypotheses arriving while the model speaks
  // still advance the detector to stay in sync with the active segment, but
  // do not fire word callbacks.
  void OnSpeakerChanged(Speaker speaker);

 private:
  void OnCapturedAudio(base::span<const int16_t> pcm_data,
                       const media::AudioParameters& params);
  void OnHypothesis(const SpeechSource::Hypothesis& hypothesis);
  void OnSegmentReset();

  const raw_ref<Conversation> conversation_;
  std::unique_ptr<SpeechSource> source_;
  const std::string locale_;
  const base::TimeDelta speech_lag_;
  DeicticWordDetector detector_;
  WordDetectedCallback on_word_detected_;
  WordRetractedCallback on_word_retracted_;

  bool active_ = false;
  Speaker speaker_ = Speaker::kIdle;
  base::TimeDelta total_audio_pushed_;
  base::TimeTicks last_audio_push_time_;

  // Invalidated by Stop().
  base::WeakPtrFactory<SessionSpeechMonitor> weak_factory_{this};
};

}  // namespace ttc

#endif  // CHROME_BROWSER_TTC_CORE_SPEECH_SESSION_SPEECH_MONITOR_H_
