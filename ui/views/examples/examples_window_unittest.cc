// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"
#include "ui/views/examples/examples_window_internal.h"

namespace views::examples::internal {

TEST(ExamplesWindowTest, InitialWindowSizeLandscape) {
  // Height is 60% of the work area height, width keeps a 4:3 ratio.
  EXPECT_EQ(gfx::Size(825, 619),
            GetInitialWindowSize(gfx::Rect(0, 0, 1920, 1032)));
  EXPECT_EQ(gfx::Size(1280, 960),
            GetInitialWindowSize(gfx::Rect(0, 0, 2560, 1600)));
}

TEST(ExamplesWindowTest, InitialWindowSizeUltraWide) {
  EXPECT_EQ(gfx::Size(1120, 840),
            GetInitialWindowSize(gfx::Rect(0, 0, 3440, 1400)));
}

TEST(ExamplesWindowTest, InitialWindowSizePortrait) {
  // Width is 60% of the work area width, height keeps a 4:3 ratio.
  EXPECT_EQ(gfx::Size(1296, 972),
            GetInitialWindowSize(gfx::Rect(0, 0, 2160, 3840)));
}

TEST(ExamplesWindowTest, InitialWindowSizeSquareIsTreatedAsPortrait) {
  EXPECT_EQ(gfx::Size(900, 675),
            GetInitialWindowSize(gfx::Rect(0, 0, 1500, 1500)));
}

TEST(ExamplesWindowTest, InitialWindowSizeIsNeverSmallerThanMinimum) {
  // Landscape: 60% of 700 = 420 high, 560 wide.
  EXPECT_EQ(kMinimumInitialSize,
            GetInitialWindowSize(gfx::Rect(0, 0, 1024, 700)));
  // Portrait: 60% of 1080 = 648 wide, 486 high.
  EXPECT_EQ(kMinimumInitialSize,
            GetInitialWindowSize(gfx::Rect(0, 0, 1080, 1872)));
}

TEST(ExamplesWindowTest, InitialWindowSizeIgnoresWorkAreaOrigin) {
  EXPECT_EQ(GetInitialWindowSize(gfx::Rect(0, 0, 1920, 1032)),
            GetInitialWindowSize(gfx::Rect(1920, 48, 1920, 1032)));
}

}  // namespace views::examples::internal
