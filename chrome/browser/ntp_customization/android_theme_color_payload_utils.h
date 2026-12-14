// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_NTP_CUSTOMIZATION_ANDROID_THEME_COLOR_PAYLOAD_UTILS_H_
#define CHROME_BROWSER_NTP_CUSTOMIZATION_ANDROID_THEME_COLOR_PAYLOAD_UTILS_H_

#include <optional>
#include <string>
#include <string_view>

#include "components/sync/protocol/theme_types.pb.h"

// Converts a synced Android custom color to and from a string so it can be
// saved locally.

namespace ntp_customization {

// Serializes `user_color_theme` into a base64 string so it can be stored in
// prefs. Any fields or color variants on `user_color_theme` that this version
// of Chrome does not recognize yet are kept as-is.
std::string EncodeColorPayload(const sync_pb::UserColorTheme& user_color_theme);

// Decodes a string produced by `EncodeColorPayload()`. Returns `std::nullopt`
// if the string is invalid or does not contain a color.
std::optional<sync_pb::UserColorTheme> DecodeColorPayload(
    std::string_view color_payload);

}  // namespace ntp_customization

#endif  // CHROME_BROWSER_NTP_CUSTOMIZATION_ANDROID_THEME_COLOR_PAYLOAD_UTILS_H_
