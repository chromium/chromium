// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/events/devices/input_device_observer_mac.h"

#import <AppKit/AppKit.h>
#include <stdint.h>

#include <optional>
#include <vector>

#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/events/devices/input_device_event_observer.h"

namespace ui {
namespace {

// Records the device types it is notified about.
class RecordingObserver : public InputDeviceEventObserver {
 public:
  void OnInputDeviceConfigurationChanged(uint8_t input_device_types) override {
    changed_device_types_.push_back(input_device_types);
  }

  const std::vector<uint8_t>& changed_device_types() const {
    return changed_device_types_;
  }

 private:
  std::vector<uint8_t> changed_device_types_;
};

class InputDeviceObserverMacTest : public testing::Test {
 protected:
  void SetUp() override {
    // InputDeviceObserverMac outlives each test, so start from a known state.
    SetHasTouchscreen(false);
    InputDeviceObserverMac::GetInstance()->AddObserver(&observer_);
  }

  void TearDown() override {
    InputDeviceObserverMac::GetInstance()->RemoveObserver(&observer_);
    SetHasTouchscreen(std::nullopt);
  }

  // Pretends a touchscreen was attached or detached, which changes the screen
  // parameters.
  void SetHasTouchscreen(std::optional<bool> has_touchscreen) {
    InputDeviceObserverMac::GetInstance()->SetHasTouchscreenForTesting(
        has_touchscreen);
    ChangeScreenParameters();
  }

  void ChangeScreenParameters() {
    [NSNotificationCenter.defaultCenter
        postNotificationName:NSApplicationDidChangeScreenParametersNotification
                      object:nil];
  }

  RecordingObserver observer_;
};

TEST_F(InputDeviceObserverMacTest,
       NotifiesWhenTouchscreenIsAttachedOrDetached) {
  SetHasTouchscreen(true);
  EXPECT_TRUE(InputDeviceObserverMac::GetInstance()->HasTouchscreen());
  EXPECT_THAT(observer_.changed_device_types(),
              testing::ElementsAre(InputDeviceEventObserver::kTouchscreen));

  SetHasTouchscreen(false);
  EXPECT_FALSE(InputDeviceObserverMac::GetInstance()->HasTouchscreen());
  EXPECT_THAT(observer_.changed_device_types(),
              testing::ElementsAre(InputDeviceEventObserver::kTouchscreen,
                                   InputDeviceEventObserver::kTouchscreen));
}

// The screen parameters change for many reasons. Observers only hear about the
// changes that attach or detach a touchscreen.
TEST_F(InputDeviceObserverMacTest, IgnoresOtherScreenParameterChanges) {
  ChangeScreenParameters();
  EXPECT_TRUE(observer_.changed_device_types().empty());

  SetHasTouchscreen(true);
  ChangeScreenParameters();
  EXPECT_EQ(1u, observer_.changed_device_types().size());
}

}  // namespace
}  // namespace ui
