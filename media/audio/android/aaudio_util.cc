// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/audio/android/aaudio_util.h"

namespace media {

std::string_view PerformanceModeToStringView(aaudio_performance_mode_t mode) {
  switch (mode) {
    case AAUDIO_PERFORMANCE_MODE_NONE:
      return "None";
    case AAUDIO_PERFORMANCE_MODE_POWER_SAVING:
      return "PowerSaving";
    case AAUDIO_PERFORMANCE_MODE_LOW_LATENCY:
      return "LowLatency";
    default:
      return "Unknown";
  }
}

std::string_view UsageToStringView(aaudio_usage_t usage) {
  switch (usage) {
    case AAUDIO_USAGE_MEDIA:
      return "Media";
    case AAUDIO_USAGE_VOICE_COMMUNICATION:
      return "VoiceCommunication";
    default:
      return "Other";
  }
}

std::string_view InputPresetToStringView(aaudio_input_preset_t preset) {
  switch (preset) {
    case AAUDIO_INPUT_PRESET_GENERIC:
      return "Generic";
    case AAUDIO_INPUT_PRESET_CAMCORDER:
      return "Camcorder";
    case AAUDIO_INPUT_PRESET_VOICE_RECOGNITION:
      return "VoiceRecognition";
    case AAUDIO_INPUT_PRESET_VOICE_COMMUNICATION:
      return "VoiceCommunication";
    case AAUDIO_INPUT_PRESET_UNPROCESSED:
      return "Unprocessed";
    default:
      return "Unknown";
  }
}

}  // namespace media
