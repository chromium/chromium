// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_COMMON_READ_ANYTHING_READ_ANYTHING_UTIL_H_
#define CHROME_COMMON_READ_ANYTHING_READ_ANYTHING_UTIL_H_

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

// Returns font names, in order, that should be shown to the user as choices
// based on the provided `language_code`. If `language_code` is empty, returns
// all fonts.
[[nodiscard]] std::vector<std::string> GetSupportedFonts(
    std::string_view language_code);

// Records `font_name` in histograms.
void LogFontName(std::string_view font_name);

// Adjusts `font_scale` up or down by `increment` steps and returns the
// nearest valid font scale.
[[nodiscard]] double AdjustFontScale(double font_scale, int increment);

// Records `font_scale` in histograms.
void LogFontScale(double font_scale);

// Generous silent cap on free-text AI Playback "Other" feedback sent over Mojo
// IPC so an untrusted renderer cannot queue multi-MB reports on disk.
inline constexpr size_t kMaxAiPlaybackFeedbackOtherTextBytes = 10 * 1024;

// Returns true iff `text` is already canonical (non-empty, ASCII-trimmed,
// NUL-free valid UTF-8 allowing Unicode noncharacters, within
// `kMaxAiPlaybackFeedbackOtherTextBytes`). Otherwise rewrites `text` into its
// canonical form (or clears it if invalid UTF-8 or empty) and returns false.
[[nodiscard]] bool CanonicalizeAiPlaybackFeedbackOtherText(std::string& text);

#endif  // CHROME_COMMON_READ_ANYTHING_READ_ANYTHING_UTIL_H_
