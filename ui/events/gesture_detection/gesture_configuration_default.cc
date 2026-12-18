// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/no_destructor.h"
#include "build/build_config.h"
#include "ui/display/screen.h"
#include "ui/events/gesture_detection/gesture_configuration.h"

#if BUILDFLAG(IS_MAC)
#include "ui/base/ui_base_features.h"
#endif

namespace ui {
namespace {
class GestureConfigurationDefault : public GestureConfiguration {
 public:
  // If `touchscreen`, uses the touchscreen settings from
  // gesture_configuration_aura.cc.
  explicit GestureConfigurationDefault(bool touchscreen) {
    if (touchscreen) {
      set_fling_touchscreen_tap_suppression_enabled(true);
      set_min_gesture_bounds_length(default_radius());
      set_velocity_tracker_strategy(VelocityTracker::Strategy::LSQ2_RESTRICTED);
      set_two_finger_tap_enabled(true);
    }
  }

  GestureConfigurationDefault(const GestureConfigurationDefault&) = delete;
  GestureConfigurationDefault& operator=(const GestureConfigurationDefault&) =
      delete;

  ~GestureConfigurationDefault() override = default;
};

}  // namespace

// Returns the touchscreen configuration while Mac direct touch events are
// enabled, and the default one otherwise. Each is created on first use.
GestureConfiguration* GestureConfiguration::GetPlatformSpecificInstance() {
#if BUILDFLAG(IS_MAC)
  // Not cached, so tests can toggle the feature.
  if (features::IsMacDirectTouchEventsEnabled()) {
    static base::NoDestructor<GestureConfigurationDefault> touchscreen(true);
    return touchscreen.get();
  }
#endif
  static base::NoDestructor<GestureConfigurationDefault> instance(false);
  return instance.get();
}

}  // namespace ui
