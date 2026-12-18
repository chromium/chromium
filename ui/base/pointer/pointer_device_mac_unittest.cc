// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/base/pointer/pointer_device.h"

#include <optional>

#include "base/auto_reset.h"
#include "base/test/scoped_feature_list.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/ui_base_features.h"
#include "ui/events/devices/input_device_observer_mac.h"

namespace ui {
namespace {

class PointerDeviceMacTest : public testing::Test {
 protected:
  void TearDown() override {
    InputDeviceObserverMac::GetInstance()->SetHasTouchscreenForTesting(
        std::nullopt);
  }

  void SetHasTouchscreen(bool has_touchscreen) {
    InputDeviceObserverMac::GetInstance()->SetHasTouchscreenForTesting(
        has_touchscreen);
  }

  // Lets the feature be enabled on macOS versions without touchscreen support.
  base::AutoReset<bool> ignore_macos_version_ =
      features::IgnoreMacOSVersionForMacDirectTouchEventsForTesting();
  base::test::ScopedFeatureList feature_list_;
};

TEST_F(PointerDeviceMacTest, NoTouchscreen) {
  feature_list_.InitAndEnableFeature(features::kMacDirectTouchEvents);
  SetHasTouchscreen(false);

  const auto [pointer_types, hover_types] = GetAvailablePointerAndHoverTypes();
  EXPECT_EQ(pointer_types, POINTER_TYPE_FINE);
  EXPECT_EQ(hover_types, HOVER_TYPE_HOVER);
  EXPECT_EQ(GetTouchScreensAvailability(), TouchScreensAvailability::NONE);
  EXPECT_EQ(MaxTouchPoints(), 0);
}

// A touchscreen adds a coarse pointer. The mouse or trackpad stays the primary
// pointer, and since it can hover, hovering stays the only hover type.
TEST_F(PointerDeviceMacTest, Touchscreen) {
  feature_list_.InitAndEnableFeature(features::kMacDirectTouchEvents);
  SetHasTouchscreen(true);

  const auto [pointer_types, hover_types] = GetAvailablePointerAndHoverTypes();
  EXPECT_EQ(pointer_types, POINTER_TYPE_FINE | POINTER_TYPE_COARSE);
  EXPECT_EQ(hover_types, HOVER_TYPE_HOVER);
  EXPECT_EQ(GetPrimaryPointerType(), POINTER_TYPE_FINE);
  EXPECT_EQ(GetPrimaryHoverType(), HOVER_TYPE_HOVER);
  EXPECT_EQ(GetTouchScreensAvailability(), TouchScreensAvailability::ENABLED);
  EXPECT_EQ(MaxTouchPoints(), 16);
}

// Without the feature, web content doesn't receive a touchscreen's touches, so
// the touchscreen isn't reported.
TEST_F(PointerDeviceMacTest, TouchscreenWithFeatureDisabled) {
  feature_list_.InitAndDisableFeature(features::kMacDirectTouchEvents);
  SetHasTouchscreen(true);

  const auto [pointer_types, hover_types] = GetAvailablePointerAndHoverTypes();
  EXPECT_EQ(pointer_types, POINTER_TYPE_FINE);
  EXPECT_EQ(hover_types, HOVER_TYPE_HOVER);
  EXPECT_EQ(GetTouchScreensAvailability(), TouchScreensAvailability::NONE);
  EXPECT_EQ(MaxTouchPoints(), 0);
}

}  // namespace
}  // namespace ui
