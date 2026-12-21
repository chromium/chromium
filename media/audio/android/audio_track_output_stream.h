// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef MEDIA_AUDIO_ANDROID_AUDIO_TRACK_OUTPUT_STREAM_H_
#define MEDIA_AUDIO_ANDROID_AUDIO_TRACK_OUTPUT_STREAM_H_

#include <memory>

#include "base/memory/raw_ptr.h"
#include "base/time/tick_clock.h"
#include "media/audio/android/muteable_audio_output_stream.h"
#include "media/base/android/media_jni_headers/AudioTrackOutputStream_shared_jni.h"
#include "media/base/audio_parameters.h"
#include "third_party/jni_zero/jni_zero.h"

namespace media {

class AudioManagerBase;

// A MuteableAudioOutputStream implementation based on the Android AudioTrack
// API.
class MEDIA_EXPORT AudioTrackOutputStream : public MuteableAudioOutputStream {
 public:
  AudioTrackOutputStream(AudioManagerBase* manager,
                         const AudioParameters& params);

  AudioTrackOutputStream(const AudioTrackOutputStream&) = delete;
  AudioTrackOutputStream& operator=(const AudioTrackOutputStream&) = delete;

  ~AudioTrackOutputStream() override;

  // AudioOutputStream implementation.
  bool Open() override;
  void Start(AudioSourceCallback* callback) override;
  void Stop() override;
  void SetVolume(double volume) override;
  void GetVolume(double* volume) override;
  void Close() override;
  void Flush() override;

  // MuteableAudioOutputStream implementation.
  void SetMute(bool muted) override;

  // AudioOutputStream::SourceCallback implementation methods called from Java.
  jni_zero::ScopedJavaLocalRef<JAudioTrackOutputStream_AudioBufferInfo>
  OnMoreData(JNIEnv* env,
             jni_zero::JavaRef<JByteBuffer> audio_data,
             int64_t delay);
  void OnError(JNIEnv* env);
  int64_t GetAddress(JNIEnv* env, jni_zero::JavaRef<JByteBuffer> byte_buffer);

 private:
  const AudioParameters params_;

  raw_ptr<AudioManagerBase> audio_manager_;
  raw_ptr<AudioSourceCallback> callback_ = nullptr;
  bool muted_ = false;
  double volume_ = 1.0;

  // Extra buffer for PCM format.
  std::unique_ptr<AudioBus> audio_bus_;

  raw_ptr<const base::TickClock> tick_clock_;

  // Java AudioTrackOutputStream instance.
  jni_zero::ScopedJavaGlobalRef<JAudioTrackOutputStream> j_audio_output_stream_;
};

}  // namespace media

#endif  // MEDIA_AUDIO_ANDROID_AUDIO_TRACK_OUTPUT_STREAM_H_
