// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/filters/audio_renderer_algorithm.h"

#include <memory>
#include <string>

#include "base/memory/scoped_refptr.h"
#include "base/strings/stringprintf.h"
#include "base/time/time.h"
#include "media/audio/simple_sources.h"
#include "media/base/audio_buffer.h"
#include "media/base/audio_bus.h"
#include "media/base/audio_parameters.h"
#include "media/base/channel_layout.h"
#include "media/base/media_util.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "testing/perf/perf_result_reporter.h"

namespace media {

namespace {

constexpr int kSampleRate = 48000;
constexpr int kFramesPerBuffer = 1024;
constexpr int kOutputFrames = 480;  // 10 ms, a typical audio callback.
constexpr int kSimulatedSeconds = 60;
constexpr double kSineFrequencyHz = 440.0;

// Plays 1 minute of stereo 48 kHz sine-wave audio through
// AudioRendererAlgorithm at `playback_rate`, as AudioRendererImpl::Render does
// when a user picks a playback speed. Reports the CPU time spent in
// FillBuffer() per minute of output.
void RunPlaybackRateBenchmark(double playback_rate) {
  NullMediaLog media_log;
  AudioRendererAlgorithm algorithm(&media_log);
  AudioParameters params(AudioParameters::AUDIO_PCM_LINEAR,
                         ChannelLayoutConfig::Stereo(), kSampleRate,
                         kOutputFrames);
  algorithm.Initialize(params, /*is_encrypted=*/false);

  SineWaveAudioSource sine_source(params.channels(), kSineFrequencyHz,
                                  kSampleRate);
  std::unique_ptr<AudioBus> input_bus =
      AudioBus::Create(params.channels(), kFramesPerBuffer);
  auto buffer_pool = base::MakeRefCounted<AudioBufferMemoryPool>();
  std::unique_ptr<AudioBus> output =
      AudioBus::Create(params.channels(), kOutputFrames);

  auto fill_queue = [&]() {
    while (!algorithm.IsQueueFull()) {
      sine_source.OnMoreData(base::TimeDelta(), base::TimeTicks(), {},
                             input_bus.get());
      algorithm.EnqueueBuffer(AudioBuffer::CopyFrom(
          CHANNEL_LAYOUT_STEREO, kSampleRate, base::TimeDelta(),
          input_bus.get(), buffer_pool));
    }
  };

  const int total_callbacks = kSimulatedSeconds * kSampleRate / kOutputFrames;
  base::TimeDelta total;
  for (int i = 0; i < total_callbacks; ++i) {
    fill_queue();
    const base::TimeTicks t0 = base::TimeTicks::Now();
    const int frames_filled =
        algorithm.FillBuffer(output.get(), 0, kOutputFrames, playback_rate);
    total += base::TimeTicks::Now() - t0;
    ASSERT_EQ(frames_filled, kOutputFrames);
  }

  perf_test::PerfResultReporter reporter(
      "audio_renderer_algorithm",
      base::StringPrintf("rate_%.2f", playback_rate));
  reporter.RegisterImportantMetric("_fill_per_minute", "ms");
  reporter.AddResult("_fill_per_minute",
                     total.InMillisecondsF() * 60 / kSimulatedSeconds);
}

class AudioRendererAlgorithmPerfTest : public testing::TestWithParam<double> {};

}  // namespace

TEST_P(AudioRendererAlgorithmPerfTest, PlaybackRate) {
  RunPlaybackRateBenchmark(GetParam());
}

INSTANTIATE_TEST_SUITE_P(All,
                         AudioRendererAlgorithmPerfTest,
                         testing::Values(1.0, 1.25, 1.5, 2.0));

}  // namespace media
