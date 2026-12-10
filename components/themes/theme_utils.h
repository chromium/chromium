// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_THEMES_THEME_UTILS_H_
#define COMPONENTS_THEMES_THEME_UTILS_H_

#include <optional>

#include "base/values.h"
#include "components/sync/protocol/theme_types.pb.h"
#include "ui/base/mojom/themes.mojom-forward.h"
#include "ui/color/color_provider_key.h"

namespace themes {

// Converts a protobuf `NtpCustomBackground` message into a preference
// dictionary containing background metadata (URL, attributions, main color, etc.).
base::DictValue GetBackgroundDictFromProto(
    const sync_pb::NtpCustomBackground& ntp_background);

// Converts a background preference dictionary into a protobuf
// `NtpCustomBackground` message.
sync_pb::NtpCustomBackground GetProtoFromBackgroundDict(
    const base::DictValue& dict);

// Converts a Mojom `BrowserColorVariant` enum value into its Sync proto
// equivalent.
sync_pb::UserColorTheme::BrowserColorVariant BrowserColorVariantToProtoEnum(
    ui::mojom::BrowserColorVariant color_variant);

// Converts a Sync proto `BrowserColorVariant` enum value into its Mojom
// equivalent, mapping unspecified values to `kSystem`.
ui::mojom::BrowserColorVariant ProtoEnumToBrowserColorVariant(
    sync_pb::UserColorTheme::BrowserColorVariant color_variant);

// Converts a Mojom `BrowserColorVariant` enum value into a `ColorProviderKey`
// scheme variant. Returns `std::nullopt` for `kSystem`.
std::optional<ui::ColorProviderKey::SchemeVariant>
BrowserColorVariantToSchemeVariant(
    ui::mojom::BrowserColorVariant color_variant);

}  // namespace themes

#endif  // COMPONENTS_THEMES_THEME_UTILS_H_
