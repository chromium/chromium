// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TTC_ANDROID_ANDROID_SPEECH_SOURCE_H_
#define CHROME_BROWSER_TTC_ANDROID_ANDROID_SPEECH_SOURCE_H_

#include <stdint.h>

#include <string>
#include <string_view>

#include "base/containers/span.h"
#include "base/sequence_checker.h"
#include "chrome/browser/ttc/android/jni_headers/TtcSpeechRecognizer_shared_jni.h"
#include "chrome/browser/ttc/core/speech/speech_source.h"
#include "third_party/jni_zero/jni_zero.h"

namespace media {
class AudioParameters;
}  // namespace media

namespace ttc {

// SpeechSource backed by Android's on-device SpeechRecognizer via
// TtcSpeechRecognizer.java. Must be created and used on the UI thread.
class AndroidSpeechSource : public SpeechSource {
 public:
  AndroidSpeechSource();
  AndroidSpeechSource(const AndroidSpeechSource&) = delete;
  AndroidSpeechSource& operator=(const AndroidSpeechSource&) = delete;
  ~AndroidSpeechSource() override;

  // SpeechSource:
  void Start(std::string_view locale,
             HypothesisCallback on_hypothesis,
             SegmentResetCallback on_segment_reset,
             UnavailableCallback on_unavailable) override;
  void Stop() override;
  void PushAudioChunk(base::span<const int16_t> pcm_data,
                      const media::AudioParameters& params) override;

  // Called from Java via JNI.
  void OnHypothesis(const std::string& text, bool is_final);
  void OnSegmentReset();
  void OnUnavailable();

 private:
  SEQUENCE_CHECKER(sequence_checker_);

  jni_zero::ScopedJavaGlobalRef<JTtcSpeechRecognizer> java_recognizer_;
  // True from Start() until Stop() or until the recognizer reports that it is
  // unavailable.
  bool is_started_ = false;
  HypothesisCallback on_hypothesis_;
  SegmentResetCallback on_segment_reset_;
  UnavailableCallback on_unavailable_;
};

}  // namespace ttc

#endif  // CHROME_BROWSER_TTC_ANDROID_ANDROID_SPEECH_SOURCE_H_
