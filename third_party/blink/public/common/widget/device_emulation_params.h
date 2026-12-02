// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_PUBLIC_COMMON_WIDGET_DEVICE_EMULATION_PARAMS_H_
#define THIRD_PARTY_BLINK_PUBLIC_COMMON_WIDGET_DEVICE_EMULATION_PARAMS_H_

#include <optional>

#include "build/build_config.h"
#include "third_party/blink/public/mojom/device_posture/device_posture_provider.mojom-shared.h"
#include "third_party/blink/public/mojom/widget/device_emulation_params.mojom-shared.h"
#include "ui/display/mojom/screen_orientation.mojom.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/point_f.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"

namespace blink {

// All sizes are measured in device independent pixels.
struct DeviceEmulationParams {
  mojom::EmulatedScreenType screen_type = mojom::EmulatedScreenType::kDesktop;

  // Emulated screen size. Typically full / physical size of the device screen
  // in DIP. Empty size means using default value: original one for kDesktop
  // screen position, equal to |view_size| for kMobile.
  gfx::Size screen_size;

  // Position of view on the screen. Missing position means using default value:
  // original one for kDesktop screen position, (0, 0) for kMobile.
  std::optional<gfx::Point> view_position;

  // Emulated view size. A width or height of 0 means no override in that
  // dimension, but the other can still be applied. When both are 0, then the
  // |scale| will be applied to the view instead.
  gfx::Size view_size;

  // If zero, the original device scale factor is preserved.
  float device_scale_factor = 0;

  // Scale the contents of the main frame. The view's size will be scaled by
  // this number when they are not specified in |view_size|.
  float scale = 1;

  // Forced viewport offset for screenshots during emulation, (-1, -1) for
  // disabled.
  gfx::PointF viewport_offset = gfx::PointF(-1, -1);

  // Viewport scale for screenshots during emulation, 0 for current.
  float viewport_scale = 0;

  // Optional screen orientation type, with mojom::ScreenOrientation::kUndefined
  // value meaning no emulation necessary.
  display::mojom::ScreenOrientation screen_orientation_type =
      display::mojom::ScreenOrientation::kUndefined;

  // Screen orientation angle, used together with screenOrientationType.
  uint32_t screen_orientation_angle = 0;

  // Screen viewport segments dimensions.
  std::vector<gfx::Rect> viewport_segments;

  // Device posture, the default is "continuous".
  mojom::DevicePostureType device_posture =
      mojom::DevicePostureType::kContinuous;

  // Forces the scrollbar type.
  mojom::ScrollbarTypeOverride scrollbar_type_override =
      mojom::ScrollbarTypeOverride::kDefault;

  // Forces viewport meta tag to be enabled.
  bool force_viewport_meta = false;

  // Forces text size adjust (text autosizing) to be enabled.
  bool force_text_size_adjust = false;

  DeviceEmulationParams() = default;

  friend bool operator==(const DeviceEmulationParams&,
                         const DeviceEmulationParams&) = default;
};

// Whether scrollbars of `type` can be enabled on this platform.
constexpr bool IsScrollbarTypeOverrideSupported(
    mojom::ScrollbarTypeOverride type) {
  switch (type) {
    case mojom::ScrollbarTypeOverride::kDefault:
    case mojom::ScrollbarTypeOverride::kOverlay:
      return true;
    case mojom::ScrollbarTypeOverride::kClassic:
      // Classic scrollbars require NativeClassicTheme() to return a classic
      // theme: ScrollbarThemeFluent or ScrollbarThemeAura on Win and Linux,
      // ScrollbarThemeMac on Mac. On ChromeOS the web theme engine is an
      // overlay NativeThemeAura with its mode fixed at construction, so it
      // cannot paint classic scrollbars. On Android and iOS
      // NativeClassicTheme() falls back to NativeTheme(). Keep this gate in
      // sync with NativeClassicTheme().
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC)
      return true;
#else
      return false;
#endif
  }
}

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_PUBLIC_COMMON_WIDGET_DEVICE_EMULATION_PARAMS_H_
