// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef MEDIA_AUDIO_ANDROID_AAUDIO_UTIL_H_
#define MEDIA_AUDIO_ANDROID_AAUDIO_UTIL_H_

#include <aaudio/AAudio.h>

#include <string_view>

namespace media {

std::string_view PerformanceModeToStringView(aaudio_performance_mode_t mode);

// Only covers the usages we request. The usage affects how Android routes and
// prioritizes the stream.
std::string_view UsageToStringView(aaudio_usage_t usage);

std::string_view InputPresetToStringView(aaudio_input_preset_t preset);

}  // namespace media

#endif  // MEDIA_AUDIO_ANDROID_AAUDIO_UTIL_H_
