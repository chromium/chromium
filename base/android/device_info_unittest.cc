// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/android/device_info.h"

#include <string>

#include "base/android/device_info_test_support.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace base::android::device_info {

TEST(DeviceInfoTest, ScopedDeviceName) {
  const std::string original_device_name = device_name();

  {
    ScopedDeviceName outer_override("Outer Test Device");
    EXPECT_EQ("Outer Test Device", device_name());

    {
      ScopedDeviceName inner_override("Inner Test Device");
      EXPECT_EQ("Inner Test Device", device_name());
    }

    EXPECT_EQ("Outer Test Device", device_name());

    {
      ScopedDeviceName empty_override("");
      EXPECT_EQ("", device_name());

      {
        ScopedDeviceName nested_override("Nested After Empty");
        EXPECT_EQ("Nested After Empty", device_name());
      }

      EXPECT_EQ("", device_name());
    }

    EXPECT_EQ("Outer Test Device", device_name());
  }

  EXPECT_EQ(original_device_name, device_name());
}

TEST(DeviceInfoTest, RetailDemoModeOverrideUpdatesCachedValue) {
  // Test builds report false unless a test overrides it. Reading the value
  // fills the native cache.
  EXPECT_FALSE(is_retail_demo_mode());

  set_is_retail_demo_mode_for_testing(true);
  EXPECT_TRUE(is_retail_demo_mode());
  EXPECT_TRUE(is_retail_demo_mode());

  reset_is_retail_demo_mode_for_testing();
  EXPECT_FALSE(is_retail_demo_mode());
}

TEST(DeviceInfoTest, FormFactorOverridesSyncAndDoNotPoisonSiblings) {
  const bool initial_tv = is_tv();
  const bool initial_automotive = is_automotive();
  const bool initial_desktop = is_desktop();
  const bool initial_xr = is_xr();
  const bool initial_foldable = is_foldable();

  auto expect_initial = [&]() {
    EXPECT_EQ(initial_tv, is_tv());
    EXPECT_EQ(initial_automotive, is_automotive());
    EXPECT_EQ(initial_desktop, is_desktop());
    EXPECT_EQ(initial_xr, is_xr());
    EXPECT_EQ(initial_foldable, is_foldable());
  };

  set_is_desktop_for_testing(true);
  EXPECT_TRUE(is_desktop());
  EXPECT_FALSE(is_automotive());
  EXPECT_FALSE(is_xr());
  EXPECT_FALSE(is_foldable());
  reset_is_desktop_for_testing();
  expect_initial();

  set_is_automotive_for_testing(true);
  EXPECT_TRUE(is_automotive());
  EXPECT_FALSE(is_desktop());
  reset_is_automotive_for_testing();
  expect_initial();

  set_is_xr_for_testing();
  EXPECT_TRUE(is_xr());
  EXPECT_FALSE(is_automotive());
  reset_is_xr_for_testing();
  expect_initial();

  set_is_foldable_for_testing(!initial_foldable);
  EXPECT_EQ(!initial_foldable, is_foldable());
  reset_is_foldable_for_testing();
  expect_initial();
}

}  // namespace base::android::device_info
