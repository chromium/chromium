// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/events/devices/input_device_observer_mac.h"

#import <AppKit/AppKit.h>

// Forward-define the NSScreen API for touchscreens. Delete when Chromium builds
// against the macOS 27 SDK. This isn't in ui/base/cocoa/macos27_sdk.h because
// //ui/base depends on //ui/events/devices, so including that header here would
// create a circular dependency.
#if !defined(__MAC_27_0)

typedef NS_OPTIONS(NSUInteger, NSScreenTouchCapabilities) {
  NSScreenTouchCapabilitiesNone = 0,
  NSScreenTouchCapabilitiesMultiTouch = 0x1 << 0,
} API_AVAILABLE(macos(27.0));

@interface NSScreen (macOS27SDK)

@property(readonly)
    NSScreenTouchCapabilities touchCapabilities API_AVAILABLE(macos(27.0));

@end

#endif

namespace ui {

namespace {

bool AnyScreenIsTouchscreen() {
  if (@available(macOS 27, *)) {
    for (NSScreen* screen in NSScreen.screens) {
      if (screen.touchCapabilities & NSScreenTouchCapabilitiesMultiTouch) {
        return true;
      }
    }
  }
  return false;
}

}  // namespace

// static
InputDeviceObserverMac* InputDeviceObserverMac::GetInstance() {
  static base::NoDestructor<InputDeviceObserverMac> instance;
  return instance.get();
}

InputDeviceObserverMac::InputDeviceObserverMac()
    : had_touchscreen_(HasTouchscreen()) {
  // Attaching or detaching a screen changes the screen parameters. `this` is
  // never destroyed, so it never stops observing.
  [NSNotificationCenter.defaultCenter
      addObserverForName:NSApplicationDidChangeScreenParametersNotification
                  object:nil
                   queue:nil
              usingBlock:^(NSNotification* notification) {
                OnScreenParametersChanged();
              }];
}

InputDeviceObserverMac::~InputDeviceObserverMac() = default;

void InputDeviceObserverMac::AddObserver(InputDeviceEventObserver* observer) {
  observers_.AddObserver(observer);
}

void InputDeviceObserverMac::RemoveObserver(
    InputDeviceEventObserver* observer) {
  observers_.RemoveObserver(observer);
}

bool InputDeviceObserverMac::HasTouchscreen() const {
  if (has_touchscreen_for_testing_.has_value()) {
    return *has_touchscreen_for_testing_;
  }
  return AnyScreenIsTouchscreen();
}

void InputDeviceObserverMac::SetHasTouchscreenForTesting(
    std::optional<bool> has_touchscreen) {
  has_touchscreen_for_testing_ = has_touchscreen;
}

void InputDeviceObserverMac::OnScreenParametersChanged() {
  // The screen parameters also change for reasons that have nothing to do with
  // touchscreens, such as a new resolution.
  const bool has_touchscreen = HasTouchscreen();
  if (has_touchscreen == had_touchscreen_) {
    return;
  }

  had_touchscreen_ = has_touchscreen;
  observers_.Notify(
      &InputDeviceEventObserver::OnInputDeviceConfigurationChanged,
      InputDeviceEventObserver::kTouchscreen);
}

}  // namespace ui
