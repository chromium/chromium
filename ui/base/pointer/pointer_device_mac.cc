// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/base/pointer/pointer_device.h"

#include <utility>

#include "ui/base/ui_base_features.h"
#include "ui/events/devices/input_device_observer_mac.h"
#include "ui/events/velocity_tracker/motion_event.h"

namespace ui {

namespace {

// AppKit doesn't report how many touches a touchscreen can track at once. In
// testing, a touchscreen (MacBook Pro 16-inch PROLED XDR Display) tracked at
// least as many as Chrome can deliver to a page, so that limit is reported.
constexpr int kMaxTouchPoints = MotionEvent::MAX_TOUCH_POINT_COUNT;

// Touchscreens are only reported while web content receives their touches.
bool HasTouchscreen() {
  return features::IsMacDirectTouchEventsEnabled() &&
         InputDeviceObserverMac::GetInstance()->HasTouchscreen();
}

}  // namespace

std::pair<int, int> GetAvailablePointerAndHoverTypesImpl() {
  // Every Mac is assumed to have a mouse or trackpad. As on other desktop
  // platforms, a touchscreen adds a coarse pointer, but as long as some pointer
  // can hover, hovering is the only hover type reported.
  int pointer_types = POINTER_TYPE_FINE;
  if (HasTouchscreen()) {
    pointer_types |= POINTER_TYPE_COARSE;
  }
  return {pointer_types, HOVER_TYPE_HOVER};
}

TouchScreensAvailability GetTouchScreensAvailability() {
  return HasTouchscreen() ? TouchScreensAvailability::ENABLED
                          : TouchScreensAvailability::NONE;
}

int MaxTouchPoints() {
  return HasTouchscreen() ? kMaxTouchPoints : 0;
}

}  // namespace ui
