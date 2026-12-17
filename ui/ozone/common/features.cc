// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/ozone/common/features.h"

namespace ui {

// Overlay delegation is required for delegated compositing. This doesn't enable
// delegated compositing, but rather allows usage of subsurfaces for delegation.
BASE_FEATURE(kWaylandOverlayDelegation, base::FEATURE_DISABLED_BY_DEFAULT);

// Controls whether support for the fractional_scale_v1 protocol should be
// enabled.
BASE_FEATURE(kWaylandFractionalScaleV1, base::FEATURE_ENABLED_BY_DEFAULT);

// Reports PlatformWindowOcclusionState changes for Wayland toplevel windows
// based on xdg_toplevel::suspended and unanswered wl_surface.frame callbacks.
BASE_FEATURE(kWaylandWindowOcclusion, base::FEATURE_ENABLED_BY_DEFAULT);

// Controls whether support for the xdg-toplevel-drag protocol should be
// enabled. On Lacros it will then be used even if the Exo-only extended-drag
// protocol is supported.
BASE_FEATURE(kWaylandXdgToplevelDrag, base::FEATURE_ENABLED_BY_DEFAULT);

// This debug/dev flag pretty-prints DRM modeset configuration logs for ease
// of reading. For more information, see: http://crbug.com/233006802
BASE_FEATURE(kPrettyPrintDrmModesetConfigLogs,
             base::FEATURE_DISABLED_BY_DEFAULT);

// If enabled, Chromium will try to use the smallest valid size for the cursor
// plane that fits the cursor bitmap.
BASE_FEATURE(kUseDynamicCursorSize, base::FEATURE_ENABLED_BY_DEFAULT);

// TODO(crbug.com/40235357): Remove this and dispatch all ui events on
// corresponding `wl_pointer.frame` calls when when linux compositors comply
// with the protocol.
BASE_FEATURE(kDispatchPointerEventsOnFrameEvent,
             base::FEATURE_DISABLED_BY_DEFAULT);

// TODO(crbug.com/40235357): Remove this and dispatch all ui events on
// corresponding `wl_touch.frame` calls when when linux compositors comply with
// the protocol. For instance, on Gnome/Wayland, KDE and Weston compositors a
// wl_touch.up does not come accompanied by a respective wl_touch.frame event.
// On these scenarios be conservative and always dispatch the events
// immediately.
BASE_FEATURE(kDispatchTouchEventsOnFrameEvent,
             base::FEATURE_DISABLED_BY_DEFAULT);

// If enabled, touchpad scroll events are delivered in newly scaled surface
// coordinates rather than being scaled by 10x.
BASE_FEATURE(kWaylandUnscaledTouchpadScrolling,
             base::FEATURE_DISABLED_BY_DEFAULT);
const base::FeatureParam<double> kWaylandUnscaledTouchpadScrollingNewFactor{
    &kWaylandUnscaledTouchpadScrolling, "scroll_scaling_factor", 2.5};

// Kill switch for composing c with cedilla from Dead<acute> + c on Wayland
// when GTK would do so (pt_BR locales or the "cedilla" input method).
BASE_FEATURE(kWaylandCedillaCompose, base::FEATURE_ENABLED_BY_DEFAULT);

// Controls whether Ozone/Wayland composes dead-key and Multi_key sequences via
// libxkbcommon (honouring ~/.XCompose, $XCOMPOSEFILE, and locale Compose
// tables) instead of the static CharacterComposer sequence table.
BASE_FEATURE(kWaylandXkbCompose, base::FEATURE_ENABLED_BY_DEFAULT);

// Kill switch for binding the experimental xx_pip_shell_v1 global, which maps
// picture-in-picture windows to xx_pip_v1 surfaces on Wayland.
BASE_FEATURE(kWaylandXxPip, base::FEATURE_ENABLED_BY_DEFAULT);

bool IsWaylandOverlayDelegationEnabled() {
  return base::FeatureList::IsEnabled(kWaylandOverlayDelegation);
}

bool IsWaylandFractionalScaleV1Enabled() {
  return base::FeatureList::IsEnabled(kWaylandFractionalScaleV1);
}

bool IsWaylandWindowOcclusionEnabled() {
  return base::FeatureList::IsEnabled(kWaylandWindowOcclusion);
}

bool IsWaylandXdgToplevelDragEnabled() {
  return base::FeatureList::IsEnabled(kWaylandXdgToplevelDrag);
}

bool IsPrettyPrintDrmModesetConfigLogsEnabled() {
  return base::FeatureList::IsEnabled(kPrettyPrintDrmModesetConfigLogs);
}

bool IsUseDynamicCursorSizeEnabled() {
  return base::FeatureList::IsEnabled(kUseDynamicCursorSize);
}

bool IsDispatchPointerEventsOnFrameEventEnabled() {
  return base::FeatureList::IsEnabled(kDispatchPointerEventsOnFrameEvent);
}

bool IsDispatchTouchEventsOnFrameEventEnabled() {
  return base::FeatureList::IsEnabled(kDispatchTouchEventsOnFrameEvent);
}

bool IsWaylandUnscaledTouchpadScrollingEnabled() {
  return base::FeatureList::IsEnabled(kWaylandUnscaledTouchpadScrolling);
}

double GetWaylandUnscaledTouchpadScrollingNewFactor() {
  return kWaylandUnscaledTouchpadScrollingNewFactor.Get();
}

bool IsWaylandXkbComposeEnabled() {
  return base::FeatureList::IsEnabled(kWaylandXkbCompose);
}

}  // namespace ui
