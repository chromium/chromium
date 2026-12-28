// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef MEDIA_AUDIO_ANDROID_AAUDIO_STREAM_WRAPPER_H_
#define MEDIA_AUDIO_ANDROID_AAUDIO_STREAM_WRAPPER_H_

#include <aaudio/AAudio.h>

#include "base/android/requires_api.h"
#include "base/containers/span.h"
#include "base/functional/callback_forward.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/sequence_checker.h"
#include "base/synchronization/lock.h"
#include "media/audio/android/audio_device.h"
#include "media/base/audio_parameters.h"

namespace media {

class AAudioDestructionHelper;
class AAudioCallbackStatsReporter;
class AAudioGlitchReporter;

// Small wrapper around AAudioStream which handles its lifetime.
class AAudioStreamWrapper {
 public:
  enum class StreamType {
    kInput,
    kOutput,
  };

  // Outcome of `Start()` and `Stop()`. `kDisconnected` indicates the stream
  // was disconnected by the OS and must be closed and reopened.
  enum class Result {
    kOk,
    kDisconnected,
    kError,
  };

  // Interface to report errors or provide/request audio data.
  // Called on AAudio's realtime audio thread.
  // Do not perform blocking operations from these callback, or call
  // Open()/Start()/Stop()/Close() without jumping to a different thread first.
  class DataCallback {
   public:
    virtual ~DataCallback() = default;

    // `audio_data` will be exactly big enough to contain `frames * channels`
    // interleaved samples, in accordance with the `params` passed to
    // `AAudioStreamWrapper` at construction time.
    virtual bool OnAudioDataRequested(base::span<float> audio_data) = 0;
    virtual void OnError() = 0;
    virtual void OnDeviceChange() = 0;
  };

  AAudioStreamWrapper(DataCallback* callback,
                      StreamType stream_type,
                      const AudioParameters& params,
                      android::AudioDevice device,
                      aaudio_usage_t usage);

  AAudioStreamWrapper(const AAudioStreamWrapper&) = delete;
  AAudioStreamWrapper& operator=(const AAudioStreamWrapper&) = delete;

  ~AAudioStreamWrapper();

  // Manage the underlying stream's lifetime.
  // `Open()` returns whether the stream was successfully opened.
  bool Open();
  Result Start();
  Result Stop();
  void Close();  // No other calls should be made after this one.

  // Called on AAudio's realtime thread. Forwards calls to `callback_`.
  aaudio_data_callback_result_t OnAudioDataRequested(void* audio_data,
                                                     int32_t num_frames);
  void OnStreamError(aaudio_result_t error);

  // Returns a closure which runs the error callback registered with AAudio.
  // It can be run after `this` is destroyed, to simulate a callback that was
  // already in flight when the stream was closed. It must not be run once the
  // deferred teardown posted by the destructor has completed.
  base::RepeatingClosure GetErrorCallbackForTesting();

  // Returns the ID of the "actual" device the stream was opened with, in
  // particular resolving to a non-default device ID if the default device was
  // requested. Returns `std::nullopt` if the actual device ID cannot be
  // resolved, for instance if the stream is not open.
  std::optional<android::AudioDeviceId> GetActualDeviceId();

  // Returns the amount of unplayed audio relative to |delay_timestamp|.
  base::TimeDelta GetOutputDelay(base::TimeTicks delay_timestamp);

  // Returns the time at which the next sample read from `aaudio_stream_` was
  // recorded.
  base::TimeTicks GetCaptureTimestamp();

 private:
  SEQUENCE_CHECKER(sequence_checker_);

  void EmitSetDeviceIdResultToHistogram(bool success);
  void LogFramesPerBurstChangesToUma();

  const AudioParameters params_;
  const android::AudioDevice requested_device_;

  int32_t frames_per_burst_on_open_;

  // Whether this class is using an input or an output stream.
  StreamType stream_type_;

  aaudio_usage_t usage_;
  aaudio_performance_mode_t performance_mode_;

  const raw_ref<DataCallback> callback_;

  bool is_closed_ = false;

  raw_ptr<AAudioStream> aaudio_stream_ = nullptr;

  // Constant used for calculating latency. Amount of nanoseconds per frame.
  const double ns_per_frame_;

  // Helper to log underruns/overruns to UMAs.
  std::unique_ptr<AAudioGlitchReporter> glitch_reporter_;

  // Bound to the audio data callback. Outlives |this| in case the callbacks
  // continue after |this| is destroyed. See crbug.com/1183255.
  std::unique_ptr<AAudioDestructionHelper> destruction_helper_;

  std::unique_ptr<AAudioCallbackStatsReporter> callback_stats_reporter_;
};

}  // namespace media

#endif  // MEDIA_AUDIO_ANDROID_AAUDIO_STREAM_WRAPPER_H_
