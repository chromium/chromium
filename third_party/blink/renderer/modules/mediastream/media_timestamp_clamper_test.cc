// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/mediastream/media_timestamp_clamper.h"

#include "base/time/time.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/performance/time_clamper.h"
#include "third_party/blink/renderer/core/timing/performance.h"

namespace blink {
namespace {

TEST(MediaTimestampClamperTest, DedicatedMediaTimeClamper) {
  WarmUpMediaTimeClampers();

  for (bool cross_origin_isolated : {false, true}) {
    SCOPED_TRACE(cross_origin_isolated);
    const base::TimeDelta resolution = base::Microseconds(
        cross_origin_isolated ? TimeClamper::kFineResolutionMicroseconds
                              : TimeClamper::kCoarseResolutionMicroseconds);
    const base::TimeDelta fixed_delta = base::Seconds(50);
    const base::TimeTicks fixed_ticks = base::TimeTicks() + fixed_delta;
    const base::TimeDelta fixed_perf =
        ClampPerformanceTimeResolutionAsTimeDelta(fixed_delta,
                                                  cross_origin_isolated);
    const base::TimeDelta fixed_media =
        ClampMediaTimeResolutionAsTimeDelta(fixed_delta, cross_origin_isolated);
    EXPECT_EQ(MediaMonotonicTimeToRelativeTimeDelta(
                  fixed_ticks, base::TimeTicks(), cross_origin_isolated),
              base::TimeDelta());
    EXPECT_EQ(MediaMonotonicTimeToRelativeTimeDelta(
                  base::TimeTicks(), fixed_ticks, cross_origin_isolated),
              base::TimeDelta());

    // Checks that the media clamper is independent of Performance's. Each
    // TimeClamper derives a pseudorandom rounding threshold per bucket from
    // its own secret, so for a value in the middle of a bucket two clampers
    // round in opposite directions with probability 1/2. With a shared
    // clamper, all 128 buckets below would match for each sign. With
    // independent clampers, they all match only with probability 2^-128.
    int pos_diffs = 0;
    int neg_diffs = 0;
    for (int i = 0; i < 128; ++i) {
      const base::TimeDelta sample =
          base::Seconds(10) + i * resolution + resolution / 2;
      const base::TimeDelta perf_clamped =
          ClampPerformanceTimeResolutionAsTimeDelta(sample,
                                                    cross_origin_isolated);
      EXPECT_EQ(
          perf_clamped.InMillisecondsF(),
          Performance::ClampTimeResolution(sample, cross_origin_isolated));

      const base::TimeDelta media_clamped =
          ClampMediaTimeResolutionAsTimeDelta(sample, cross_origin_isolated);
      EXPECT_EQ(media_clamped % resolution, base::TimeDelta());
      EXPECT_LE((media_clamped - sample).magnitude(), resolution);
      if (media_clamped != perf_clamped) {
        ++pos_diffs;
      }

      const base::TimeDelta neg_sample = -sample;
      if (ClampMediaTimeResolutionAsTimeDelta(neg_sample,
                                              cross_origin_isolated) !=
          ClampPerformanceTimeResolutionAsTimeDelta(neg_sample,
                                                    cross_origin_isolated)) {
        ++neg_diffs;
      }

      // Origin stays on Performance's clamper; media time uses media clamper.
      const base::TimeTicks sample_ticks = base::TimeTicks() + sample;
      EXPECT_EQ(MediaMonotonicTimeToRelativeTimeDelta(sample_ticks, fixed_ticks,
                                                      cross_origin_isolated),
                fixed_media - perf_clamped);
      EXPECT_EQ(MediaMonotonicTimeToRelativeTimeDelta(fixed_ticks, sample_ticks,
                                                      cross_origin_isolated),
                media_clamped - fixed_perf);
    }
    EXPECT_GT(pos_diffs, 0);
    EXPECT_GT(neg_diffs, 0);
  }
}

}  // namespace
}  // namespace blink
