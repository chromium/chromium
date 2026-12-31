// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chromeos/ui/frame/frame_utils.h"

#include <algorithm>
#include <optional>

#include "chromeos/constants/chromeos_features.h"
#include "chromeos/ui/base/chromeos_ui_constants.h"
#include "chromeos/ui/base/display_util.h"
#include "chromeos/ui/base/window_properties.h"
#include "chromeos/ui/base/window_state_type.h"
#include "ui/aura/client/aura_constants.h"
#include "ui/aura/env.h"
#include "ui/aura/window.h"
#include "ui/base/hit_test.h"
#include "ui/display/screen.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/rounded_corners_f.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_delegate.h"
#include "ui/views/window/frame_view.h"
#include "ui/views/window/hit_test_utils.h"

namespace chromeos {

using WindowOpacity = views::Widget::InitParams::WindowOpacity;

namespace {

gfx::Insets GetResizeBorderInsets(aura::Window* frame_window,
                                  bool is_touch_down) {
  if (auto* insets = frame_window->GetProperty(chromeos::kResizeBorderInsets);
      insets) {
    return is_touch_down ? insets->for_touch : insets->for_mouse;
  }

  return gfx::Insets();
}

}  // namespace

int FrameBorderNonClientHitTest(
    views::FrameView* view,
    const gfx::Point& point_in_widget,
    const views::FrameView::HitTestCallback& non_client_hit_test_callback) {
  gfx::Rect expanded_bounds = view->bounds();
  int outside_bounds = chromeos::kResizeOutsideBoundsSize;

  const bool is_touch_down = aura::Env::GetInstance()->is_touch_down();
  if (is_touch_down) {
    outside_bounds *= chromeos::kResizeOutsideBoundsScaleForTouch;
  }
  expanded_bounds.Inset(-outside_bounds);

  if (!expanded_bounds.Contains(point_in_widget))
    return HTNOWHERE;

  // Check the frame first, as we allow a small area overlapping the contents
  // to be used for resize handles.
  views::Widget* widget = view->GetWidget();
  aura::Window* frame_window = widget->GetNativeWindow();
  const bool has_resize_border = ShouldShowResizeBorder(frame_window);
  const gfx::Insets resize_border_insets =
      has_resize_border ? GetResizeBorderInsets(frame_window, is_touch_down)
                        : gfx::Insets();

  int frame_component = view->GetHTComponentForFrame(
      point_in_widget, resize_border_insets, chromeos::kResizeAreaCornerSize,
      chromeos::kResizeAreaCornerSize, has_resize_border);
  if (frame_component != HTNOWHERE)
    return frame_component;

  if (!non_client_hit_test_callback.is_null()) {
    int result = non_client_hit_test_callback.Run(point_in_widget);
    if (result != HTNOWHERE) {
      return result;
    }
  }

  int client_component =
      widget->client_view()->NonClientHitTest(point_in_widget);
  if (client_component != HTNOWHERE)
    return client_component;

  // Check if it intersects with children (frame caption button, back button,
  // etc.).
  int hit_test_component =
      views::GetHitTestComponent(widget->non_client_view(), point_in_widget);
  if (hit_test_component != HTNOWHERE)
    return hit_test_component;

  // Caption is a safe default.
  return HTCAPTION;
}

void ResolveInferredOpacity(views::Widget::InitParams* params) {
  DCHECK_EQ(params->opacity, WindowOpacity::kInferred);
  if (params->type == views::Widget::InitParams::TYPE_WINDOW &&
      params->layer_type == ui::LAYER_TEXTURED) {
    // A framed window may have a rounded corner which requires the
    // window to be transparent. WindowManager controls the actual
    // opaque-ness of the window depending on its window state.
    params->init_properties_container.SetProperty(
        chromeos::kWindowManagerManagesOpacityKey, true);
    params->opacity = WindowOpacity::kTranslucent;
  } else {
    params->opacity = WindowOpacity::kOpaque;
  }
}

bool ShouldUseRestoreFrame(const views::Widget* widget) {
  aura::Window* window = widget->GetNativeWindow();
  // This is true when dragging a maximized window in ash. During this phase,
  // the window should look as if it was restored, but keep its maximized state.
  if (window->GetProperty(chromeos::kFrameRestoreLookKey))
    return true;

  // Maximized and fullscreen windows should use the maximized frame.
  if (widget->IsMaximized() || widget->IsFullscreen())
    return false;

  return true;
}

bool ShouldShowResizeBorder(const aura::Window* window) {
  static std::array<chromeos::WindowStateType, 3> blocklist_clamshell_states{
      chromeos::WindowStateType::kFullscreen,
      chromeos::WindowStateType::kMaximized,
      chromeos::WindowStateType::kMinimized};
  static std::array<chromeos::WindowStateType, 2>
      additional_blocklist_tablet_states{
          chromeos::WindowStateType::kPrimarySnapped,
          chromeos::WindowStateType::kSecondarySnapped};

  const bool in_tablet_mode = display::Screen::Get()->InTabletMode();
  const auto window_state_type =
      window->GetProperty(chromeos::kWindowStateTypeKey);
  if (in_tablet_mode) {
    return !std::ranges::contains(blocklist_clamshell_states,
                                  window_state_type) &&
           !std::ranges::contains(additional_blocklist_tablet_states,
                                  window_state_type);

  } else {
    return !std::ranges::contains(blocklist_clamshell_states,
                                  window_state_type);
  }
}

SnapDirection GetSnapDirectionForWindow(aura::Window* window, bool left_top) {
  const bool is_primary_display_layout = chromeos::IsDisplayLayoutPrimary(
      display::Screen::Get()->GetDisplayNearestWindow(window));
  if (left_top) {
    return is_primary_display_layout ? SnapDirection::kPrimary
                                     : SnapDirection::kSecondary;
  } else {
    return is_primary_display_layout ? SnapDirection::kSecondary
                                     : SnapDirection::kPrimary;
  }
}

gfx::RoundedCornersF GetWindowRoundedCorners() {
  const int corner_radius = features::IsRoundedWindowsEnabled()
                                ? kRoundedWindowCornerRadius
                                : kRoundedWindowSmallCornerRadius;

  const bool rounded_bottom_corners = features::IsRoundedWindowsEnabled();
  return gfx::RoundedCornersF(corner_radius, corner_radius,
                              rounded_bottom_corners ? corner_radius : 0,
                              rounded_bottom_corners ? corner_radius : 0);
}

bool CanPropertyEffectWindowRoundedCorners(const void* class_property_key) {
  return class_property_key == kWindowHasRoundedCornersKey ||
         class_property_key == aura::client::kWindowRoundedCornersKey;
}

bool HasLargeRoundedCorners(const gfx::RoundedCornersF& radii) {
  return std::max({radii.upper_left(), radii.upper_right(), radii.lower_right(),
                   radii.lower_left()}) > kRoundedWindowSmallCornerRadius;
}

}  // namespace chromeos
