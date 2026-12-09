// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ttc/android/session_view_android.h"

#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gfx/geometry/point.h"

namespace ttc {

// TODO(crbug.com/594871120): Add a browser test that runs
// SessionViewAndroid::OnPointerLocationsReported(), with `show_mark` on and
// off.
TEST(SessionViewAndroidTest, PointerMarkCenterInContainer) {
  // DIPs are scaled to pixels.
  EXPECT_EQ(
      PointerMarkCenterInContainer(gfx::Point(100, 50), /*dip_scale=*/2.0f,
                                   /*content_offset_x_px=*/0.0f,
                                   /*content_offset_y_dip=*/0.0f),
      gfx::Point(200, 100));
  // The horizontal offset is in pixels, and the vertical one in DIPs.
  EXPECT_EQ(
      PointerMarkCenterInContainer(gfx::Point(100, 50), /*dip_scale=*/2.0f,
                                   /*content_offset_x_px=*/30.0f,
                                   /*content_offset_y_dip=*/56.0f),
      gfx::Point(230, 212));
  // The result is the nearest pixel.
  EXPECT_EQ(
      PointerMarkCenterInContainer(gfx::Point(101, 51), /*dip_scale=*/1.75f,
                                   /*content_offset_x_px=*/0.0f,
                                   /*content_offset_y_dip=*/0.0f),
      gfx::Point(177, 89));
}

}  // namespace ttc
