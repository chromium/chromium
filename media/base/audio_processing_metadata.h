// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef MEDIA_BASE_AUDIO_PROCESSING_METADATA_H_
#define MEDIA_BASE_AUDIO_PROCESSING_METADATA_H_

#include <optional>

#include "media/base/media_export.h"

namespace media {

struct AudioInputBufferParameters;

// Per-buffer metadata produced by audio processing.
struct MEDIA_EXPORT AudioProcessingMetadata {
  // Reads metadata from `params` in capture shared memory, treating
  // out-of-range or non-finite values as absent.
  static AudioProcessingMetadata FromAudioInputBufferParameters(
      const AudioInputBufferParameters& params);

  // Writes this metadata into `params` in capture shared memory.
  void WriteToAudioInputBufferParameters(
      AudioInputBufferParameters& params) const;

  // Normalized voice isolation effort in [0.0, 1.0], or std::nullopt when
  // voice isolation is inactive or no estimate is available.
  std::optional<double> voice_isolation_effort;

  friend bool operator==(const AudioProcessingMetadata&,
                         const AudioProcessingMetadata&) = default;
};

}  // namespace media

#endif  // MEDIA_BASE_AUDIO_PROCESSING_METADATA_H_
