// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef UI_EVENTS_DEVICES_INPUT_DEVICE_OBSERVER_MAC_H_
#define UI_EVENTS_DEVICES_INPUT_DEVICE_OBSERVER_MAC_H_

#include <optional>

#include "base/no_destructor.h"
#include "base/observer_list.h"
#include "ui/events/devices/events_devices_export.h"
#include "ui/events/devices/input_device_event_observer.h"

namespace ui {

// Notifies InputDeviceEventObservers when a touchscreen is attached or
// detached. Must be used on the main thread.
class EVENTS_DEVICES_EXPORT InputDeviceObserverMac {
 public:
  static InputDeviceObserverMac* GetInstance();

  InputDeviceObserverMac(const InputDeviceObserverMac&) = delete;
  InputDeviceObserverMac& operator=(const InputDeviceObserverMac&) = delete;

  void AddObserver(InputDeviceEventObserver* observer);
  void RemoveObserver(InputDeviceEventObserver* observer);

  // Returns whether any screen is a touchscreen.
  bool HasTouchscreen() const;

  // Makes HasTouchscreen() return `has_touchscreen`, or the real value again if
  // it is nullopt. As with a real touchscreen, observers aren't notified until
  // the screen parameters change.
  void SetHasTouchscreenForTesting(std::optional<bool> has_touchscreen);

 private:
  friend class base::NoDestructor<InputDeviceObserverMac>;

  InputDeviceObserverMac();
  ~InputDeviceObserverMac();

  void OnScreenParametersChanged();

  std::optional<bool> has_touchscreen_for_testing_;

  // What HasTouchscreen() returned when the screen parameters last changed.
  bool had_touchscreen_;

  base::ObserverList<InputDeviceEventObserver>::Unchecked observers_;
};

}  // namespace ui

#endif  // UI_EVENTS_DEVICES_INPUT_DEVICE_OBSERVER_MAC_H_
