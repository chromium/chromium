// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ntp_customization/android_theme_color_payload_utils.h"

#include <optional>
#include <string>
#include <string_view>

#include "base/base64.h"
#include "components/sync/protocol/theme_android_specifics.pb.h"
#include "components/sync/protocol/theme_types.pb.h"

namespace ntp_customization {

std::string EncodeColorPayload(
    const sync_pb::UserColorTheme& user_color_theme) {
  // Wrap in `ThemeAndroidSpecifics` so other theme fields (such as
  // `ntp_background.main_color`) can share this payload via separate decoders.
  sync_pb::ThemeAndroidSpecifics payload;
  // Copy `user_color_theme` as a whole instead of copying individual fields, so
  // unrecognized fields and variants from newer Chrome versions are kept.
  *payload.mutable_user_color_theme() = user_color_theme;
  return base::Base64Encode(payload.SerializeAsString());
}

std::optional<sync_pb::UserColorTheme> DecodeColorPayload(
    std::string_view color_payload) {
  std::string bytes;
  if (!base::Base64Decode(color_payload, &bytes)) {
    return std::nullopt;
  }

  sync_pb::ThemeAndroidSpecifics payload;
  if (!payload.ParseFromString(bytes) ||
      !payload.user_color_theme().has_color()) {
    return std::nullopt;
  }

  return payload.user_color_theme();
}

}  // namespace ntp_customization
