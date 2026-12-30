// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/platform_window/platform_window_delegate.h"

#include <sstream>

#include "base/notimplemented.h"
#include "base/notreached.h"
#include "third_party/skia/include/core/SkPath.h"
#include "ui/base/owned_window_anchor.h"
#include "ui/gfx/display_color_spaces.h"
#include "ui/gfx/geometry/point_f.h"
#include "ui/gfx/geometry/size.h"

namespace ui {

bool PlatformWindowDelegate::State::WillProduceFrameOnUpdateFrom(
    const State& old) const {
  // None of the following changes will produce a new frame:
  // - bounds origin and fullscreen type: no relayout scheduled.
  // - geometry size: only changes the Wayland window geometry, not the content.
  // - ui scale: does not imply in a new frame per-se, though inherently implies
  //   in bounds_dip and/or size_px change. See its declaration for further
  //   explanation.
  //
  // Anything else will produce a frame, except for the occlusion state. We do
  // not check that here since there isn't enough information to determine if
  // it will produce a frame, as it depends on whether native occlusion is
  // enabled and if the ui compositor changes visibility.
  //
  // Note: Changing the window state or WM capabilities produces a new frame as
  // the delegate schedules a relayout even without a bounds change.
#if BUILDFLAG(IS_LINUX)
  if (old.wm_capabilities != wm_capabilities) {
    return true;
  }
#endif
  return old.window_state != window_state ||
         old.bounds_dip.size() != bounds_dip.size() || old.size_px != size_px ||
         old.window_scale != window_scale;
}

std::string PlatformWindowDelegate::State::ToString() const {
  std::stringstream result;
  result << "State {";
  result << "window_state = " << static_cast<int>(window_state);
  result << ", tiled_edges = {left = " << tiled_edges.left
         << ", right = " << tiled_edges.right << ", top = " << tiled_edges.top
         << ", bottom = " << tiled_edges.bottom << "}";
#if BUILDFLAG(IS_LINUX)
  result << ", wm_capabilities = {window_menu = " << wm_capabilities.window_menu
         << ", maximize = " << wm_capabilities.maximize
         << ", fullscreen = " << wm_capabilities.fullscreen
         << ", minimize = " << wm_capabilities.minimize << "}";
#endif
  result << ", bounds_dip = " << bounds_dip.ToString();
  result << ", geometry_size_dip = " << geometry_size_dip.ToString();
  result << ", size_px = " << size_px.ToString();
  result << ", window_scale = " << window_scale;
  result << ", ui_scale = " << ui_scale;
  result << ", occlusion_state = " << static_cast<int>(occlusion_state);
  result << "}";
  return result.str();
}

PlatformWindowDelegate::PlatformWindowDelegate() = default;

PlatformWindowDelegate::~PlatformWindowDelegate() = default;

gfx::Insets PlatformWindowDelegate::CalculateInsetsInDIP(
    PlatformWindowState window_state) const {
  return gfx::Insets();
}

#if BUILDFLAG(IS_LINUX)
void PlatformWindowDelegate::OnWindowTiledStateChanged(
    WindowTiledEdges new_tiled_edges) {}

void PlatformWindowDelegate::OnCompositorEnforcedNativeFrameChanged() {}
void PlatformWindowDelegate::OnWindowManagerCapabilitiesChanged(
    WindowManagerCapabilities new_capabilities) {}
#endif

std::optional<gfx::Size> PlatformWindowDelegate::GetMinimumSizeForWindow()
    const {
  return std::nullopt;
}

std::optional<gfx::Size> PlatformWindowDelegate::GetMaximumSizeForWindow()
    const {
  return std::nullopt;
}

bool PlatformWindowDelegate::CanMaximize() const {
  return false;
}

bool PlatformWindowDelegate::CanFullscreen() const {
  return false;
}

SkPath PlatformWindowDelegate::GetWindowMaskForWindowShapeInPixels() {
  return SkPath();
}

void PlatformWindowDelegate::OnOcclusionStateChanged(
    PlatformWindowOcclusionState occlusion_state) {}

int64_t PlatformWindowDelegate::OnStateUpdate(const State& old,
                                              const State& latest) {
  NOTREACHED();
}

std::optional<OwnedWindowAnchor>
PlatformWindowDelegate::GetOwnedWindowAnchorAndRectInDIP() {
  return std::nullopt;
}

bool PlatformWindowDelegate::OnRotateFocus(
    PlatformWindowDelegate::RotateDirection direction,
    bool reset) {
  return false;
}

gfx::Rect PlatformWindowDelegate::ConvertRectToPixels(
    const gfx::Rect& rect_in_dip) const {
  return rect_in_dip;
}

gfx::Rect PlatformWindowDelegate::ConvertRectToDIP(
    const gfx::Rect& rect_in_pixels) const {
  return rect_in_pixels;
}

gfx::Rect PlatformWindowDelegate::ConvertRectToEnclosedDIP(
    const gfx::Rect& rect_in_pixels) const {
  return ConvertRectToDIP(rect_in_pixels);
}

gfx::Point PlatformWindowDelegate::ConvertPointToPixels(
    const gfx::Point& point_in_dip) const {
  return point_in_dip;
}

gfx::PointF PlatformWindowDelegate::ConvertScreenPointToLocalDIP(
    const gfx::Point& screen_in_pixels) const {
  return gfx::PointF(screen_in_pixels);
}

gfx::Insets PlatformWindowDelegate::ConvertInsetsToPixels(
    const gfx::Insets& insets_dip) const {
  return insets_dip;
}

void PlatformWindowDelegate::OnDisplayColorSpacesChanged(
    scoped_refptr<gfx::DisplayColorSpacesRef> color_spaces) {
  NOTIMPLEMENTED_LOG_ONCE();
}

}  // namespace ui
