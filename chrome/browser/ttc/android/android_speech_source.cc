// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ttc/android/android_speech_source.h"

#include <stdint.h>

#include <string>
#include <string_view>
#include <utility>

#include "base/android/jni_android.h"
#include "base/android/jni_array.h"
#include "base/android/jni_string.h"
#include "base/check.h"
#include "base/containers/span.h"
#include "base/sequence_checker.h"
#include "media/base/audio_parameters.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/browser/ttc/android/jni_headers/TtcSpeechRecognizer_jni.h"

namespace ttc {

namespace {

constexpr int kExpectedSampleRateHz = 16000;
constexpr int kExpectedChannels = 1;

}  // namespace

AndroidSpeechSource::AndroidSpeechSource() {
  java_recognizer_.Reset(Java_TtcSpeechRecognizer_create(
      base::android::AttachCurrentThread(), reinterpret_cast<intptr_t>(this)));
}

AndroidSpeechSource::~AndroidSpeechSource() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  on_hypothesis_.Reset();
  on_segment_reset_.Reset();
  on_unavailable_.Reset();
  Java_TtcSpeechRecognizer_destroy(base::android::AttachCurrentThread(),
                                   java_recognizer_);
}

void AndroidSpeechSource::Start(std::string_view locale,
                                HypothesisCallback on_hypothesis,
                                SegmentResetCallback on_segment_reset,
                                UnavailableCallback on_unavailable) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(!locale.empty());
  CHECK(!is_started_);
  is_started_ = true;
  on_hypothesis_ = std::move(on_hypothesis);
  on_segment_reset_ = std::move(on_segment_reset);
  on_unavailable_ = std::move(on_unavailable);
  Java_TtcSpeechRecognizer_start(base::android::AttachCurrentThread(),
                                 java_recognizer_, locale);
}

void AndroidSpeechSource::Stop() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  is_started_ = false;
  on_hypothesis_.Reset();
  on_segment_reset_.Reset();
  on_unavailable_.Reset();
  Java_TtcSpeechRecognizer_stop(base::android::AttachCurrentThread(),
                                java_recognizer_);
}

void AndroidSpeechSource::PushAudioChunk(base::span<const int16_t> pcm_data,
                                         const media::AudioParameters& params) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!is_started_ || pcm_data.empty() ||
      params.sample_rate() != kExpectedSampleRateHz ||
      params.channels() != kExpectedChannels) {
    return;
  }
  JNIEnv* env = base::android::AttachCurrentThread();
  Java_TtcSpeechRecognizer_pushAudio(
      env, java_recognizer_,
      base::android::ToJavaByteArray(env, base::as_bytes(pcm_data)));
}

void AndroidSpeechSource::OnHypothesis(const std::string& text, bool is_final) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!on_hypothesis_) {
    return;
  }
  // Copy locally in case the callback calls Stop() synchronously.
  HypothesisCallback callback = on_hypothesis_;
  callback.Run(Hypothesis{.text = text, .is_final = is_final});
}

void AndroidSpeechSource::OnSegmentReset() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!on_segment_reset_) {
    return;
  }
  SegmentResetCallback callback = on_segment_reset_;
  callback.Run();
}

void AndroidSpeechSource::OnUnavailable() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  is_started_ = false;
  on_hypothesis_.Reset();
  on_segment_reset_.Reset();
  if (on_unavailable_) {
    std::move(on_unavailable_).Run();
  }
}

}  // namespace ttc

DEFINE_JNI(TtcSpeechRecognizer)
