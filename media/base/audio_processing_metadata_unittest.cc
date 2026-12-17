// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/base/audio_processing_metadata.h"

#include <array>
#include <limits>

#include "media/base/audio_parameters.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace media {
namespace {

TEST(AudioProcessingMetadataTest, AudioInputBufferParametersRoundTrip) {
  constexpr double kMinEffort = 0.0;
  constexpr double kMidEffort = 0.65;
  constexpr double kMaxEffort = 1.0;

  // Writing empty metadata overwrites any prior value in `params` and
  // deserializes back to empty metadata.
  AudioInputBufferParameters params = {};
  params.voice_isolation_effort = kMidEffort;
  AudioProcessingMetadata{}.WriteToAudioInputBufferParameters(params);
  EXPECT_EQ(AudioProcessingMetadata::FromAudioInputBufferParameters(params),
            AudioProcessingMetadata{});

  // Boundary values (0.0 and 1.0) and interior readings round-trip unchanged.
  constexpr std::array<double, 3> kValidEfforts = {
      kMinEffort,
      kMidEffort,
      kMaxEffort,
  };
  for (double effort : kValidEfforts) {
    SCOPED_TRACE(effort);
    const AudioProcessingMetadata metadata{.voice_isolation_effort = effort};
    metadata.WriteToAudioInputBufferParameters(params);
    EXPECT_EQ(params.voice_isolation_effort, effort);
    EXPECT_EQ(AudioProcessingMetadata::FromAudioInputBufferParameters(params),
              metadata);
  }
}

TEST(AudioProcessingMetadataTest,
     FromAudioInputBufferParametersIgnoresInvalidValues) {
  constexpr double kBelowMinEffort = -0.1;
  constexpr double kAboveMaxEffort = 1.1;
  constexpr std::array<double, 6> kInvalidEfforts = {
      std::numeric_limits<double>::lowest(),
      std::numeric_limits<double>::quiet_NaN(),
      std::numeric_limits<double>::infinity(),
      -std::numeric_limits<double>::infinity(),
      kBelowMinEffort,
      kAboveMaxEffort,
  };

  // Non-finite and out-of-range values from shared memory are treated as
  // absent.
  AudioInputBufferParameters params = {};
  for (double raw_effort : kInvalidEfforts) {
    SCOPED_TRACE(raw_effort);
    params.voice_isolation_effort = raw_effort;
    EXPECT_EQ(AudioProcessingMetadata::FromAudioInputBufferParameters(params),
              AudioProcessingMetadata{});
  }
}

}  // namespace
}  // namespace media
