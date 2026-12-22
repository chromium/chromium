// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_PUBLIC_WEB_WEB_FRAME_OWNER_PROPERTIES_H_
#define THIRD_PARTY_BLINK_PUBLIC_WEB_WEB_FRAME_OWNER_PROPERTIES_H_

#include <optional>
#include <utility>

#include "third_party/blink/public/common/frame/frame_name_digest.h"
#include "third_party/blink/public/mojom/css/preferred_color_scheme.mojom-shared.h"
#include "third_party/blink/public/mojom/frame/color_scheme.mojom-shared.h"
#include "third_party/blink/public/mojom/frame/frame_owner_properties.mojom-shared.h"
#include "third_party/blink/public/mojom/scroll/scrollbar_mode.mojom-shared.h"

namespace blink {

struct WebFrameOwnerProperties {
  // Null if the browsing context container's name is missing or empty.
  std::optional<FrameNameDigest> name_digest;
  mojom::ScrollbarMode scrollbar_mode{mojom::ScrollbarMode::kAuto};
  int margin_width{-1};
  int margin_height{-1};
  bool allow_fullscreen{false};
  bool allow_payment_request{false};
  bool is_display_none{false};
  mojom::ColorScheme color_scheme{mojom::ColorScheme::kLight};
  mojom::PreferredColorScheme preferred_color_scheme{
      mojom::PreferredColorScheme::kLight};
  mojom::FrameResponsiveSizing responsive_sizing{
      mojom::FrameResponsiveSizing::kNone};

 public:
  WebFrameOwnerProperties() = default;

#if INSIDE_BLINK
  WebFrameOwnerProperties(std::optional<FrameNameDigest> name_digest,
                          mojom::ScrollbarMode scrollbar_mode,
                          int margin_width,
                          int margin_height,
                          bool allow_fullscreen,
                          bool allow_payment_request,
                          bool is_display_none,
                          mojom::ColorScheme color_scheme,
                          mojom::PreferredColorScheme preferred_color_scheme,
                          mojom::FrameResponsiveSizing responsive_sizing)
      : name_digest(std::move(name_digest)),
        scrollbar_mode(scrollbar_mode),
        margin_width(margin_width),
        margin_height(margin_height),
        allow_fullscreen(allow_fullscreen),
        allow_payment_request(allow_payment_request),
        is_display_none(is_display_none),
        color_scheme(color_scheme),
        preferred_color_scheme(preferred_color_scheme),
        responsive_sizing(responsive_sizing) {}
#endif
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_PUBLIC_WEB_WEB_FRAME_OWNER_PROPERTIES_H_
