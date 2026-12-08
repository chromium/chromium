// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/viz/service/frame_sinks/frame_sink_throttler.h"

#include <algorithm>

#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "components/viz/common/features.h"
#include "components/viz/common/frame_sinks/begin_frame_args.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace viz {

class FrameSinkThrottlerTest : public testing::Test {
 public:
  FrameSinkThrottlerTest() = default;
  ~FrameSinkThrottlerTest() override = default;

  bool IsThrottledBySimpleCadence() {
    return throttler_.IsThrottledBySimpleCadence();
  }

 protected:
  FrameSinkThrottler throttler_;
};

TEST_F(FrameSinkThrottlerTest, DefaultStateAllowsThrottling) {
  EXPECT_EQ(throttler_.begin_frame_interval(), base::TimeDelta());
  EXPECT_FALSE(IsThrottledBySimpleCadence());
  EXPECT_TRUE(throttler_.throttling_allowed());
}

TEST_F(FrameSinkThrottlerTest, BasicThrottleInterval) {
  base::TimeDelta interval = base::Hertz(30);
  throttler_.SetThrottleInterval(interval);
  EXPECT_EQ(throttler_.begin_frame_interval(), interval);
  EXPECT_FALSE(IsThrottledBySimpleCadence());

  throttler_.SetThrottleInterval(base::TimeDelta());
  EXPECT_EQ(throttler_.begin_frame_interval(), base::TimeDelta());
}

// SetAllowThrottling(false) never sets begin_frame_interval().
TEST_F(FrameSinkThrottlerTest, ThrottlingNotAllowed) {
  throttler_.SetAllowThrottling(false);

  // Attempting to set various cadences should not reset begin_frame_interval().
  // Basic throttling
  base::TimeDelta interval = base::Hertz(24);
  throttler_.SetThrottleInterval(interval);
  EXPECT_EQ(throttler_.begin_frame_interval(), base::TimeDelta());

  // Cadence throttling
  base::TimeDelta cadence_interval = base::Hertz(30);
  throttler_.SetCadenceThrottleInterval(cadence_interval);
  EXPECT_EQ(throttler_.begin_frame_interval(), base::TimeDelta());

  // Cadence throttling with compatible known vsync interval
  throttler_.SetLastKnownVsync(base::Hertz(60));
  EXPECT_TRUE(IsThrottledBySimpleCadence());
  EXPECT_EQ(throttler_.begin_frame_interval(), base::TimeDelta());

  // Cadence throttling with incompatible known vsync interval
  throttler_.SetLastKnownVsync(base::Hertz(144));
  EXPECT_FALSE(IsThrottledBySimpleCadence());
  EXPECT_EQ(throttler_.begin_frame_interval(), base::TimeDelta());
}

// If a cadence interval is set, throttling to said interval
// should be possible if the cadence interval is a perfect
// divisor of the last known vsync interval.
TEST_F(FrameSinkThrottlerTest, SetCadenceThrottleInterval) {
  base::TimeDelta cadence_interval = base::Hertz(30);
  throttler_.SetCadenceThrottleInterval(cadence_interval);
  // Cadence throttling should activate without knowing vsync interval
  EXPECT_TRUE(IsThrottledBySimpleCadence());
  EXPECT_EQ(throttler_.begin_frame_interval(), cadence_interval);

  // Set a compatible vsync interval (60Hz) triggers throttling.
  throttler_.SetLastKnownVsync(base::Hertz(60));
  EXPECT_TRUE(IsThrottledBySimpleCadence());
  EXPECT_EQ(throttler_.begin_frame_interval(), cadence_interval);

  // Set an incompatible vsync interval (60Hz vs 24Hz) prevents throttling.
  throttler_.SetCadenceThrottleInterval(base::Hertz(24));
  EXPECT_FALSE(IsThrottledBySimpleCadence());
  EXPECT_EQ(throttler_.begin_frame_interval(), base::TimeDelta());
}

TEST_F(FrameSinkThrottlerTest, ThrottleVsCadenceIntervalPriority) {
  base::TimeDelta throttle_interval = base::Hertz(20);
  base::TimeDelta cadence_interval = base::Hertz(30);
  base::TimeDelta vsync_interval = base::Hertz(60);

  throttler_.SetLastKnownVsync(vsync_interval);
  throttler_.SetCadenceThrottleInterval(cadence_interval);
  throttler_.SetThrottleInterval(throttle_interval);

  // Cadence throttle takes priority over explicit throttling because it is an
  // even divisor of the vsync interval, and 20Hz would show 30Hz content
  // unevenly.
  EXPECT_TRUE(IsThrottledBySimpleCadence());
  EXPECT_EQ(throttler_.begin_frame_interval(), cadence_interval);

  // Changing the last known vsync interval to not be a multiple of the
  // cadence interval causes the begin_frame_interval() to fall back
  // on the explicit throttle interval. 20Hz is 7.2 vsyncs at 144Hz.
  throttler_.SetLastKnownVsync(base::Hertz(144));
  EXPECT_FALSE(IsThrottledBySimpleCadence());
  EXPECT_EQ(throttler_.begin_frame_interval(), base::Hertz(144) * 7);
}

TEST_F(FrameSinkThrottlerTest, ThrottleWinsWhenItKeepsCadence) {
  // 60Hz content on a 60Hz display.
  throttler_.SetLastKnownVsync(base::Hertz(60));
  throttler_.SetCadenceThrottleInterval(base::Hertz(60));
  EXPECT_EQ(throttler_.begin_frame_interval(), base::Hertz(60));

  // Throttling to 30Hz shows every other frame, which is still even.
  throttler_.SetThrottleInterval(base::Hertz(30));
  EXPECT_EQ(throttler_.begin_frame_interval(), base::Hertz(30));

  // 30Hz content can also be shown evenly at 30Hz or 15Hz, but not at 20Hz.
  throttler_.SetCadenceThrottleInterval(base::Hertz(30));
  EXPECT_EQ(throttler_.begin_frame_interval(), base::Hertz(30));
  throttler_.SetThrottleInterval(base::Hertz(15));
  EXPECT_EQ(throttler_.begin_frame_interval(), base::Hertz(15));
  throttler_.SetThrottleInterval(base::Hertz(20));
  EXPECT_EQ(throttler_.begin_frame_interval(), base::Hertz(30));

  // A throttle that is shorter than the cadence never wins.
  throttler_.SetThrottleInterval(base::Hertz(60));
  EXPECT_EQ(throttler_.begin_frame_interval(), base::Hertz(30));

  // When the cadence goes away the throttle applies.
  throttler_.SetCadenceThrottleInterval(base::TimeDelta());
  EXPECT_EQ(throttler_.begin_frame_interval(), base::Hertz(60));
}

TEST_F(FrameSinkThrottlerTest, CadenceWinsWhenOverrideDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      features::kExplicitThrottleOverridesSimpleCadence);

  throttler_.SetLastKnownVsync(base::Hertz(60));
  throttler_.SetCadenceThrottleInterval(base::Hertz(60));
  throttler_.SetThrottleInterval(base::Hertz(30));
  EXPECT_EQ(throttler_.begin_frame_interval(), base::Hertz(60));
}

TEST_F(FrameSinkThrottlerTest, ExplicitIntervalSnapsToVsync) {
  const base::TimeDelta throttle_interval = base::Hertz(30);

  // With no known vsync interval the requested interval is used as is.
  throttler_.SetThrottleInterval(throttle_interval);
  EXPECT_EQ(throttler_.begin_frame_interval(), throttle_interval);

  // A whole number of vsyncs is left alone.
  throttler_.SetLastKnownVsync(base::Hertz(60));
  EXPECT_EQ(throttler_.begin_frame_interval(), throttle_interval);

  // 30Hz is 4.8 vsyncs at 144Hz, and is delivered on every 5th.
  throttler_.SetLastKnownVsync(base::Hertz(144));
  EXPECT_EQ(throttler_.begin_frame_interval(), base::Hertz(144) * 5);

  // 30Hz is 3.3 vsyncs at 100Hz, and is delivered on every 3rd.
  throttler_.SetLastKnownVsync(base::Hertz(100));
  EXPECT_EQ(throttler_.begin_frame_interval(), base::Hertz(100) * 3);

  // An interval shorter than a vsync is delivered on every vsync.
  throttler_.SetLastKnownVsync(base::Hertz(24));
  EXPECT_EQ(throttler_.begin_frame_interval(), base::Hertz(24));

  // No throttle stays no throttle.
  throttler_.SetThrottleInterval(base::TimeDelta());
  EXPECT_EQ(throttler_.begin_frame_interval(), base::TimeDelta());
}

TEST_F(FrameSinkThrottlerTest, ExplicitIntervalDoesNotSnapWhenDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      features::kSnapThrottledBeginFrameInterval);

  const base::TimeDelta throttle_interval = base::Hertz(30);
  throttler_.SetThrottleInterval(throttle_interval);
  throttler_.SetLastKnownVsync(base::Hertz(144));
  EXPECT_EQ(throttler_.begin_frame_interval(), throttle_interval);
}

TEST_F(FrameSinkThrottlerTest, ScreenCaptureUnthrottlesVideoCadence) {
  base::TimeDelta cadence_interval = base::Hertz(30);
  throttler_.SetCadenceThrottleInterval(cadence_interval);

  // Simulate screen capture start: allow_throttling = false.
  throttler_.SetAllowThrottling(false);

  // Should be unthrottled (0), overriding cadence.
  EXPECT_EQ(throttler_.begin_frame_interval(), base::TimeDelta());
  EXPECT_FALSE(throttler_.throttling_allowed());

  // Simulate screen capture stop: allow_throttling = true.
  throttler_.SetAllowThrottling(true);
  EXPECT_EQ(throttler_.begin_frame_interval(), cadence_interval);
  EXPECT_TRUE(throttler_.throttling_allowed());
}

}  // namespace viz
