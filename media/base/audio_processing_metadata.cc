// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/base/audio_processing_metadata.h"

#include <limits>

#include "base/check.h"
#include "media/base/audio_parameters.h"

namespace media {

namespace {

// Sentinel written to `AudioInputBufferParameters::voice_isolation_effort`
// when no reading is present.
constexpr double kNoVoiceIsolationEffort =
    std::numeric_limits<double>::lowest();

constexpr bool IsVoiceIsolationEffortInRange(double effort) {
  return effort >= 0.0 && effort <= 1.0;
}

}  // namespace

// static
AudioProcessingMetadata AudioProcessingMetadata::FromAudioInputBufferParameters(
    const AudioInputBufferParameters& params) {
  AudioProcessingMetadata metadata;
  // Read once from shared memory before validating.
  const double voice_isolation_effort = params.voice_isolation_effort;
  if (IsVoiceIsolationEffortInRange(voice_isolation_effort)) {
    metadata.voice_isolation_effort = voice_isolation_effort;
  }
  return metadata;
}

void AudioProcessingMetadata::WriteToAudioInputBufferParameters(
    AudioInputBufferParameters& params) const {
  DCHECK(!voice_isolation_effort.has_value() ||
         IsVoiceIsolationEffortInRange(*voice_isolation_effort));
  params.voice_isolation_effort =
      voice_isolation_effort.value_or(kNoVoiceIsolationEffort);
}

}  // namespace media
