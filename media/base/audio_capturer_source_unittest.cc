// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/base/audio_capturer_source.h"

#include <cstdint>
#include <memory>
#include <string>

#include "base/time/time.h"
#include "media/base/audio_bus.h"
#include "media/base/audio_glitch_info.h"
#include "media/base/audio_processing_metadata.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace media {
namespace {

class MockCaptureCallback : public AudioCapturerSource::CaptureCallback {
 public:
  MOCK_METHOD(void,
              Capture,
              (const AudioBus* audio_source,
               base::TimeTicks audio_capture_time,
               const AudioGlitchInfo& glitch_info,
               double volume),
              (override));
  MOCK_METHOD(void,
              OnCaptureError,
              (AudioCapturerSource::ErrorCode code, const std::string& message),
              (override));
  MOCK_METHOD(void, OnCaptureMuted, (bool is_muted), (override));
};

TEST(AudioCapturerSourceTest, DefaultCaptureWithMetadataForwardsToCapture) {
  constexpr int kChannels = 1;
  constexpr int kFrames = 480;
  constexpr double kVolume = 0.75;
  constexpr double kVoiceIsolationEffort = 0.65;
  constexpr base::TimeDelta kGlitchDuration = base::Milliseconds(10);
  constexpr uint32_t kGlitchCount = 2u;

  std::unique_ptr<AudioBus> audio_bus = AudioBus::Create(kChannels, kFrames);
  audio_bus->Zero();
  const base::TimeTicks capture_time = base::TimeTicks::Now();
  const AudioGlitchInfo glitch_info{.duration = kGlitchDuration,
                                    .count = kGlitchCount};

  MockCaptureCallback callback;
  AudioCapturerSource::CaptureCallback* interface_callback = &callback;

  EXPECT_CALL(callback,
              Capture(audio_bus.get(), capture_time, glitch_info, kVolume))
      .Times(2);

  interface_callback->CaptureWithMetadata(
      audio_bus.get(), capture_time, glitch_info,
      AudioProcessingMetadata{.voice_isolation_effort = kVoiceIsolationEffort},
      kVolume);
  interface_callback->CaptureWithMetadata(audio_bus.get(), capture_time,
                                          glitch_info,
                                          AudioProcessingMetadata{}, kVolume);
}

}  // namespace
}  // namespace media
