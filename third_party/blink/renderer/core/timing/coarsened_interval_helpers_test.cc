// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/timing/coarsened_interval_helpers.h"

#include "testing/gtest/include/gtest/gtest.h"

namespace blink {

TEST(CoarsenedIntervalHelpersTest, WindowBlockingDuration) {
  const base::TimeTicks start = base::TimeTicks() + base::Seconds(1);
  const Vector<TimingInterval> tasks = {
      {start, start + base::Milliseconds(60)},
      {start + base::Milliseconds(80), start + base::Milliseconds(150)}};
  const base::TimeTicks render_start = start + base::Milliseconds(200);
  const base::TimeTicks render_end = start + base::Milliseconds(220);
  const base::TimeDelta threshold = base::Milliseconds(50);

  // The 70 ms task is combined with the 20 ms render phase. Both tasks
  // contribute their time beyond the 50 ms threshold.
  EXPECT_EQ(UnsafeBlockingDuration(tasks, render_start, render_end, threshold),
            base::Milliseconds(50));
  for (bool cross_origin_isolated_capability : {false, true}) {
    EXPECT_EQ(
        CoarsenedBlockingDuration(tasks, render_start, render_end, threshold,
                                  cross_origin_isolated_capability),
        base::Milliseconds(50));
  }
}

TEST(CoarsenedIntervalHelpersTest, CongestedMomentBlockingDuration) {
  const base::TimeTicks start =
      base::TimeTicks() + base::Seconds(1) + base::Microseconds(37);
  const Vector<TimingInterval> tasks = {
      {start, start + base::Milliseconds(250)}};
  const base::TimeDelta threshold = base::Milliseconds(200);

  // A worker congested moment is a single span with no render phase and
  // a 200 ms blocking threshold, rather than the window's 50 ms threshold.
  EXPECT_EQ(UnsafeBlockingDuration(tasks, base::TimeTicks(), base::TimeTicks(),
                                   threshold),
            base::Milliseconds(50));
  for (bool cross_origin_isolated_capability : {false, true}) {
    const base::TimeDelta duration =
        CoarsenedIntervalsDuration(tasks, cross_origin_isolated_capability);
    EXPECT_EQ(
        CoarsenedBlockingDuration(tasks, base::TimeTicks(), base::TimeTicks(),
                                  threshold, cross_origin_isolated_capability),
        duration - threshold);
  }
}

}  // namespace blink
