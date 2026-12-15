// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/base/audio_capturer_source.h"

#include "base/time/time.h"

namespace media {

void AudioCapturerSource::CaptureCallback::CaptureWithMetadata(
    const AudioBus* audio_source,
    base::TimeTicks audio_capture_time,
    const AudioGlitchInfo& glitch_info,
    const AudioProcessingMetadata& metadata,
    double volume) {
  Capture(audio_source, audio_capture_time, glitch_info, volume);
}

}  // namespace media
