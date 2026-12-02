// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/base/audio_shifter.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <numbers>
#include <string>
#include <vector>

#include "base/time/time.h"
#include "media/base/audio_bus.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "testing/perf/perf_result_reporter.h"

namespace media {

namespace {

constexpr int kSampleRate = 48000;
constexpr int kChannels = 2;
constexpr int kFramesPerBuffer = 480;  // 10 ms.
constexpr base::TimeDelta kBufferDuration = base::Milliseconds(10);
constexpr int kSimulatedSeconds = 600;

// Drives an AudioShifter the way TrackAudioRenderer does for remote WebRTC
// audio: 10 ms buffers pushed with noisy playout timestamps from a sender whose
// clock is skewed by `skew_ppm`, and 10 ms buffers pulled on the local output
// clock. Reports the CPU time spent in Pull().
void RunShifterBenchmark(double skew_ppm, const std::string& story) {
  AudioShifter shifter(base::Seconds(5), base::Milliseconds(20),
                       base::Seconds(20), kSampleRate, kChannels);
  std::unique_ptr<AudioBus> output =
      AudioBus::Create(kChannels, kFramesPerBuffer);

  const base::TimeTicks origin = base::TimeTicks() + base::Seconds(1000);
  const base::TimeDelta end_to_end_latency = base::Milliseconds(80);
  const base::TimeDelta playback_latency = base::Milliseconds(20);
  // A sender clock that runs fast produces 10 ms of audio in less than 10 ms of
  // local time.
  const base::TimeDelta push_period = kBufferDuration / (1.0 + skew_ppm * 1e-6);

  uint32_t lcg = 12345;
  auto jitter = [&lcg]() {
    lcg = lcg * 1664525u + 1013904223u;
    // Uniform in [-3 ms, 3 ms], below the 20 ms clock accuracy.
    return base::Microseconds(static_cast<int>(lcg % 6001) - 3000);
  };

  int64_t pushed = 0;
  int64_t pulled = 0;
  const int64_t total_pulls = kSimulatedSeconds * 100;
  std::vector<base::TimeDelta> pull_times;
  pull_times.reserve(total_pulls);
  double phase = 0;

  while (pulled < total_pulls) {
    const base::TimeTicks next_push = origin + push_period * pushed;
    const base::TimeTicks next_pull = origin + kBufferDuration * pulled;
    if (next_push <= next_pull) {
      std::unique_ptr<AudioBus> input =
          AudioBus::Create(kChannels, kFramesPerBuffer);
      for (int i = 0; i < kFramesPerBuffer; ++i) {
        const float sample = std::sin(phase);
        phase += 2 * std::numbers::pi * 440.0 / kSampleRate;
        for (int c = 0; c < kChannels; ++c) {
          input->channel(c)[i] = sample;
        }
      }
      shifter.Push(std::move(input), next_push + end_to_end_latency + jitter());
      ++pushed;
    } else {
      const base::TimeTicks start = base::TimeTicks::Now();
      shifter.Pull(output.get(), next_pull + playback_latency);
      pull_times.push_back(base::TimeTicks::Now() - start);
      ++pulled;
    }
  }

  base::TimeDelta total;
  for (const base::TimeDelta t : pull_times) {
    total += t;
  }
  std::sort(pull_times.begin(), pull_times.end());
  const base::TimeDelta p999 =
      pull_times[static_cast<size_t>(pull_times.size() * 0.999)];

  perf_test::PerfResultReporter reporter("audio_shifter", story);
  reporter.RegisterImportantMetric("_pull_total_per_minute", "us");
  reporter.RegisterImportantMetric("_pull_p999", "us");
  reporter.RegisterImportantMetric("_pull_max", "us");
  reporter.AddResult("_pull_total_per_minute",
                     total.InMicrosecondsF() * 60 / kSimulatedSeconds);
  reporter.AddResult("_pull_p999", p999.InMicrosecondsF());
  reporter.AddResult("_pull_max", pull_times.back().InMicrosecondsF());
}

}  // namespace

TEST(AudioShifterPerfTest, SenderClockSlow) {
  RunShifterBenchmark(-100, "sender_clock_slow_100ppm");
}

TEST(AudioShifterPerfTest, SenderClockFast) {
  RunShifterBenchmark(100, "sender_clock_fast_100ppm");
}

TEST(AudioShifterPerfTest, SenderClockMatched) {
  RunShifterBenchmark(0, "sender_clock_matched");
}

}  // namespace media
