// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ttc/android/android_speech_source.h"

#include <stddef.h>
#include <stdint.h>

#include <algorithm>
#include <optional>
#include <vector>

#include "base/base_paths.h"
#include "base/check.h"
#include "base/containers/span.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/numerics/byte_conversions.h"
#include "base/path_service.h"
#include "base/run_loop.h"
#include "base/test/bind.h"
#include "base/threading/thread_restrictions.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "chrome/browser/ttc/core/speech/speech_source.h"
#include "chrome/test/base/platform_browser_test.h"
#include "content/public/test/browser_test.h"
#include "media/base/audio_parameters.h"
#include "media/base/channel_layout.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace ttc {
namespace {

// 100 ms of 16 kHz mono audio, the chunk that a TTC session delivers.
constexpr size_t kChunkSamples = 1600;

// Returns 20 s of speech as 16 kHz mono from the 48 kHz stereo PCM16 test
// fixture by averaging 3 left-channel samples per output sample.
std::vector<int16_t> ReadSpeech() {
  base::ScopedAllowBlockingForTesting allow_blocking;
  base::FilePath path;
  CHECK(base::PathService::Get(base::DIR_SRC_TEST_DATA_ROOT, &path));
  std::optional<std::vector<uint8_t>> bytes = base::ReadFileToBytes(
      path.AppendASCII("media/test/data/speech_16b_stereo_48kHz.raw"));
  CHECK(bytes);

  constexpr size_t kFrameBytes = 4;
  std::vector<int16_t> pcm;
  base::span<const uint8_t> rest(*bytes);
  while (rest.size() >= 3 * kFrameBytes) {
    int sum = 0;
    for (size_t frame = 0; frame < 3; ++frame) {
      sum += base::I16FromLittleEndian(
          rest.subspan(frame * kFrameBytes).first<2u>());
    }
    pcm.push_back(static_cast<int16_t>(sum / 3));
    rest = rest.subspan(3 * kFrameBytes);
  }
  return pcm;
}

using AndroidSpeechSourceBrowserTest = PlatformBrowserTest;

// Smoke test exercising the JNI bridge (Start, PushAudioChunk, Stop, and
// destroying a started source) without requiring an installed language pack.
IN_PROC_BROWSER_TEST_F(AndroidSpeechSourceBrowserTest, StartPushAndStopSmoke) {
  const media::AudioParameters params(
      media::AudioParameters::AUDIO_PCM_LOW_LATENCY,
      media::ChannelLayoutConfig::Mono(), 16000, kChunkSamples);
  const std::vector<int16_t> silence(kChunkSamples, 0);

  AndroidSpeechSource source;
  source.Start("en-US", base::DoNothing(), base::DoNothing(),
               base::DoNothing());
  source.PushAudioChunk(silence, params);
  source.Stop();

  // Also verify destroying a started source tears down cleanly without crashes.
  {
    AndroidSpeechSource started_source;
    started_source.Start("en-US", base::DoNothing(), base::DoNothing(),
                         base::DoNothing());
    started_source.PushAudioChunk(silence, params);
  }
  base::RunLoop().RunUntilIdle();
}

// Manual test for verifying on-device recognition on an Android device or
// emulator with an installed en-US language pack. Feeds recorded speech at
// microphone pace, then 5 s of silence for the final result. Run with
// --run-manual.
IN_PROC_BROWSER_TEST_F(AndroidSpeechSourceBrowserTest,
                       MANUAL_FeedsRecordedSpeech) {
  std::vector<int16_t> pcm = ReadSpeech();
  ASSERT_FALSE(pcm.empty());
  pcm.resize(pcm.size() + 50 * kChunkSamples);

  const media::AudioParameters params(
      media::AudioParameters::AUDIO_PCM_LOW_LATENCY,
      media::ChannelLayoutConfig::Mono(), 16000, kChunkSamples);

  AndroidSpeechSource source;
  int hypothesis_count = 0;
  bool unavailable = false;
  base::RunLoop run_loop;
  source.Start("en-US",
               base::BindLambdaForTesting(
                   [&](const SpeechSource::Hypothesis& hypothesis) {
                     if (!hypothesis.text.empty()) {
                       ++hypothesis_count;
                     }
                   }),
               base::DoNothing(), base::BindLambdaForTesting([&] {
                 unavailable = true;
                 run_loop.Quit();
               }));

  base::span<const int16_t> rest(pcm);
  base::RepeatingTimer timer;
  timer.Start(FROM_HERE, base::Milliseconds(100),
              base::BindLambdaForTesting([&] {
                if (rest.empty()) {
                  run_loop.Quit();
                  return;
                }
                const size_t size = std::min(rest.size(), kChunkSamples);
                source.PushAudioChunk(rest.first(size), params);
                rest = rest.subspan(size);
              }));
  run_loop.Run();
  source.Stop();

  EXPECT_FALSE(unavailable);
  EXPECT_GT(hypothesis_count, 0);
}

}  // namespace
}  // namespace ttc
