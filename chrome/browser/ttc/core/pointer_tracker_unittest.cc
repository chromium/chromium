// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ttc/core/pointer_tracker.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <optional>
#include <vector>

#include "base/time/time.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gfx/geometry/point_f.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/gfx/geometry/test/geometry_util.h"

namespace ttc {
namespace {

using ::testing::IsEmpty;
using ::testing::SizeIs;

constexpr base::TimeTicks kStart = base::TimeTicks() + base::Minutes(1);

// The dwell radius: a dwell's centroid is within this of the resting spot.
constexpr float kRadius = 12.0f;

base::TimeTicks At(base::TimeDelta offset) {
  return kStart + offset;
}

// Records a straight move from `from` to `to` with a sample every `step`,
// starting at `start` and ending exactly at `start + duration` on `to`.
void Move(PointerTracker& tracker,
          base::TimeDelta start,
          base::TimeDelta duration,
          const gfx::PointF& from,
          const gfx::PointF& to,
          base::TimeDelta step = base::Milliseconds(16)) {
  for (base::TimeDelta t;; t += step) {
    t = std::min(t, duration);
    float fraction = duration.is_zero() ? 1.0f : t / duration;
    gfx::PointF point(from.x() + (to.x() - from.x()) * fraction,
                      from.y() + (to.y() - from.y()) * fraction);
    tracker.RecordSample(At(start + t), point);
    if (t >= duration) {
      break;
    }
  }
}

TEST(PointerTrackerTest, EmptyTrackerHasNoSamples) {
  PointerTracker tracker;
  EXPECT_THAT(
      tracker.ResolveLocations(At(base::Seconds(4)), At(base::Seconds(5))),
      IsEmpty());
}

// A pointer that stopped recently is dwelling where it stopped.
TEST(PointerTrackerTest, RecentSampleIsReturned) {
  PointerTracker tracker;
  tracker.RecordSample(At(base::Seconds(0)), gfx::PointF(10, 10));
  tracker.RecordSample(At(base::Seconds(1)), gfx::PointF(300, 200));
  std::vector<PointerTracker::Location> results =
      tracker.ResolveLocations(At(base::Seconds(0)), At(base::Seconds(3)));

  ASSERT_THAT(results, SizeIs(1));
  EXPECT_POINTF_EQ(gfx::PointF(300, 200), results[0].point);
  EXPECT_EQ(results[0].time, At(base::Seconds(1)));
  EXPECT_FALSE(results[0].is_press);
  EXPECT_TRUE(results[0].is_dwell);
}

TEST(PointerTrackerTest, PressIsReported) {
  PointerTracker tracker;
  tracker.RecordSample(At(base::Seconds(0)), gfx::PointF(10, 10),
                       /*is_press=*/true);
  std::vector<PointerTracker::Location> results =
      tracker.ResolveLocations(At(base::Seconds(0)), At(base::Seconds(1)));

  ASSERT_THAT(results, SizeIs(1));
  EXPECT_TRUE(results[0].is_press);
}

// Aura synthesizes mouse moves at the pointer's current position when content
// changes under it. Those are not movement, so they must not keep a parked
// pointer looking active.
TEST(PointerTrackerTest, MoveToSamePointIsNotMovement) {
  PointerTracker tracker;
  tracker.RecordSample(At(base::Seconds(0)), gfx::PointF(10, 10));
  for (int i = 1; i <= 20; ++i) {
    tracker.RecordSample(At(base::Seconds(i)), gfx::PointF(10, 10));
  }
  EXPECT_EQ(tracker.sample_count_for_testing(), 1u);
  // 20 s after the real move the pointer is parked despite the synthesized
  // moves at 1 s..20 s.
  EXPECT_THAT(
      tracker.ResolveLocations(At(base::Seconds(19)), At(base::Seconds(20))),
      IsEmpty());
  // A press at the same point is a gesture and counts.
  tracker.RecordSample(At(base::Seconds(21)), gfx::PointF(10, 10),
                       /*is_press=*/true);
  EXPECT_THAT(
      tracker.ResolveLocations(At(base::Seconds(21)), At(base::Seconds(21))),
      SizeIs(1));
}

// A pointer that had not moved for longer than the idle limit when the turn's
// window opened is parked, not pointing: nothing is returned so no image is
// captured. How long the turn has lasted makes no difference.
TEST(PointerTrackerTest, ParkedPointerHasNoSamples) {
  PointerTracker tracker;
  tracker.RecordSample(At(base::Seconds(0)), gfx::PointF(10, 10));
  // The turn starts at 17 s, so its window opens 16 s after the pointer
  // arrived; the idle limit is 15 s.
  EXPECT_THAT(
      tracker.ResolveLocations(At(base::Seconds(17)), At(base::Seconds(18))),
      IsEmpty());
  // History is 20 s, so the sample is still kept.
  EXPECT_EQ(tracker.sample_count_for_testing(), 1u);
  // A window opening right at the limit still counts, whether the tool is
  // called right away or 3 s into the turn.
  EXPECT_THAT(
      tracker.ResolveLocations(At(base::Seconds(16)), At(base::Seconds(16))),
      SizeIs(1));
  EXPECT_THAT(
      tracker.ResolveLocations(At(base::Seconds(16)), At(base::Seconds(19))),
      SizeIs(1));
}

// Samples older than the history as of now are only still there because
// nothing has been recorded since; resolving prunes them.
TEST(PointerTrackerTest, SamplesOlderThanHistoryArePruned) {
  PointerTracker tracker;
  tracker.RecordSample(At(base::Seconds(0)), gfx::PointF(10, 10));
  // The window opens at 9 s, within the idle limit, but the tool is called
  // 21 s after the sample.
  EXPECT_THAT(
      tracker.ResolveLocations(At(base::Seconds(10)), At(base::Seconds(21))),
      IsEmpty());
  EXPECT_EQ(tracker.sample_count_for_testing(), 0u);
}

TEST(PointerTrackerTest, OldSamplesArePruned) {
  PointerTracker tracker;
  tracker.RecordSample(At(base::Seconds(0)), gfx::PointF(1, 1));
  tracker.RecordSample(At(base::Seconds(10)), gfx::PointF(2, 2));
  EXPECT_EQ(tracker.sample_count_for_testing(), 2u);
  // History is 20 s. A sample exactly 20 s old is still kept.
  tracker.RecordSample(At(base::Seconds(20)), gfx::PointF(3, 3));
  EXPECT_EQ(tracker.sample_count_for_testing(), 3u);
  // The first two fall out; the sample at 20 s and the new one stay.
  tracker.RecordSample(At(base::Seconds(31)), gfx::PointF(4, 4));
  EXPECT_EQ(tracker.sample_count_for_testing(), 2u);
}

TEST(PointerTrackerTest, SampleCountIsCapped) {
  PointerTracker::Config config;
  config.max_samples = 10;
  PointerTracker tracker(config);
  for (int i = 0; i < 50; ++i) {
    tracker.RecordSample(At(base::Milliseconds(16 * i)), gfx::PointF(i, 0));
  }
  EXPECT_EQ(tracker.sample_count_for_testing(), 10u);
  // The most recent samples are the ones kept.
  std::vector<PointerTracker::Location> results = tracker.ResolveLocations(
      At(base::Seconds(0)), At(base::Milliseconds(800)));
  ASSERT_THAT(results, SizeIs(1));
  EXPECT_POINTF_EQ(gfx::PointF(49, 0), results[0].point);
}

// Moves that arrive faster than the sampling interval are dropped; presses
// never are.
TEST(PointerTrackerTest, MovesWithinMinIntervalAreDropped) {
  PointerTracker tracker;
  for (int ms : {0, 5, 10, 16, 20, 32}) {
    tracker.RecordSample(At(base::Milliseconds(ms)), gfx::PointF(ms, 0));
  }
  EXPECT_EQ(tracker.sample_count_for_testing(), 3u);
  tracker.RecordSample(At(base::Milliseconds(33)), gfx::PointF(33, 0),
                       /*is_press=*/true);
  EXPECT_EQ(tracker.sample_count_for_testing(), 4u);
}

TEST(PointerTrackerTest, OutOfOrderSampleTakesTheLastSamplesTime) {
  PointerTracker tracker;
  tracker.RecordSample(At(base::Seconds(2)), gfx::PointF(1, 1));
  // A press, so that it is kept despite being within the sampling interval of
  // the (clamped) previous time.
  tracker.RecordSample(At(base::Seconds(1)), gfx::PointF(500, 500),
                       /*is_press=*/true);
  std::vector<PointerTracker::Location> results =
      tracker.ResolveLocations(At(base::Seconds(0)), At(base::Seconds(3)));
  ASSERT_THAT(results, SizeIs(1));
  EXPECT_POINTF_EQ(gfx::PointF(500, 500), results[0].point);
  EXPECT_EQ(results[0].time, At(base::Seconds(2)));
}

TEST(PointerTrackerTest, ClearForgetsEverything) {
  PointerTracker tracker;
  tracker.RecordSample(At(base::Seconds(0)), gfx::PointF(1, 1));
  tracker.Clear();
  EXPECT_EQ(tracker.sample_count_for_testing(), 0u);
  EXPECT_THAT(
      tracker.ResolveLocations(At(base::Seconds(0)), At(base::Seconds(1))),
      IsEmpty());
}

// The common case: the user moves to a spot, stops, and speaks. No samples
// arrive while the pointer is still, so the dwell is inferred from the gap.
TEST(PointerTrackerTest, HoverThenSpeakIsADwell) {
  PointerTracker tracker;
  Move(tracker, base::Seconds(0), base::Milliseconds(500), gfx::PointF(0, 0),
       gfx::PointF(300, 200));
  // Pointer rests at (300, 200). The user starts speaking 1 s later and the
  // tool is called 2 s after that.
  std::vector<PointerTracker::Location> results = tracker.ResolveLocations(
      At(base::Milliseconds(1500)), At(base::Milliseconds(3500)));

  ASSERT_THAT(results, SizeIs(1));
  EXPECT_POINTF_NEAR(gfx::PointF(300, 200), results[0].point, kRadius);
  // The run began with the last few samples of the approach.
  EXPECT_LE(results[0].time, At(base::Milliseconds(500)));
  EXPECT_GE(results[0].time, At(base::Milliseconds(400)));
  EXPECT_TRUE(results[0].is_dwell);
  EXPECT_FALSE(results[0].is_press);
}

// A pointer that stopped well before the turn is still returned if it
// arrived within the idle limit, even though no sample falls in the window.
TEST(PointerTrackerTest, PositionBeforeWindowCountsIfRecent) {
  PointerTracker tracker;
  tracker.RecordSample(At(base::Seconds(0)), gfx::PointF(10, 10));
  // Turn starts 5 s later; window opens at 4 s, after the only sample.
  std::vector<PointerTracker::Location> results =
      tracker.ResolveLocations(At(base::Seconds(5)), At(base::Seconds(6)));

  ASSERT_THAT(results, SizeIs(1));
  EXPECT_POINTF_EQ(gfx::PointF(10, 10), results[0].point);
  EXPECT_TRUE(results[0].is_dwell);
}

// Movement during the turn with no pause anywhere falls back to the most
// recent position.
TEST(PointerTrackerTest, ContinuousMotionFallsBackToLatestSample) {
  PointerTracker tracker;
  // Turn starts at 1 s; the pointer sweeps across the page from 1 s to 3 s and
  // the tool is called at exactly 3 s, so no run lasts 300 ms.
  Move(tracker, base::Seconds(1), base::Seconds(2), gfx::PointF(0, 0),
       gfx::PointF(1000, 0));
  std::vector<PointerTracker::Location> results =
      tracker.ResolveLocations(At(base::Seconds(1)), At(base::Seconds(3)));

  ASSERT_THAT(results, SizeIs(1));
  EXPECT_POINTF_EQ(gfx::PointF(1000, 0), results[0].point);
  EXPECT_FALSE(results[0].is_dwell);
}

// The most recent dwell comes first; with max_results raised, earlier
// dwells follow it, up to the cap.
TEST(PointerTrackerTest, MultipleResultsAreNewestFirstAndCapped) {
  PointerTracker::Config config;
  config.max_results = 2;
  PointerTracker tracker(config);
  tracker.RecordSample(At(base::Seconds(0)), gfx::PointF(100, 100));
  Move(tracker, base::Seconds(1), base::Milliseconds(500),
       gfx::PointF(100, 100), gfx::PointF(500, 100));
  // Dwell at B from 1.5 s to 3 s, then move to C and dwell there.
  Move(tracker, base::Seconds(3), base::Milliseconds(500),
       gfx::PointF(500, 100), gfx::PointF(500, 400));
  std::vector<PointerTracker::Location> results =
      tracker.ResolveLocations(At(base::Seconds(0)), At(base::Seconds(5)));

  ASSERT_THAT(results, SizeIs(2));
  EXPECT_POINTF_NEAR(gfx::PointF(500, 400), results[0].point, kRadius);
  EXPECT_POINTF_NEAR(gfx::PointF(500, 100), results[1].point, kRadius);
  EXPECT_TRUE(results[0].is_dwell);
  EXPECT_TRUE(results[1].is_dwell);
}

// A click is the strongest pointing gesture: it counts even if the pointer
// immediately moves on, and a click where the pointer already rests does not
// make a second result for the same spot. A press's own point is returned
// rather than its run's centroid.
TEST(PointerTrackerTest, PressCountsWithoutDwelling) {
  PointerTracker::Config config;
  config.max_results = 3;
  PointerTracker tracker(config);
  tracker.RecordSample(At(base::Seconds(0)), gfx::PointF(100, 100));
  tracker.RecordSample(At(base::Seconds(1)), gfx::PointF(101, 100),
                       /*is_press=*/true);
  // Move away, click without stopping, keep moving until the tool is called.
  Move(tracker, base::Milliseconds(1500), base::Milliseconds(500),
       gfx::PointF(101, 100), gfx::PointF(500, 300));
  tracker.RecordSample(At(base::Milliseconds(2016)), gfx::PointF(520, 310),
                       /*is_press=*/true);
  Move(tracker, base::Milliseconds(2032), base::Milliseconds(468),
       gfx::PointF(540, 320), gfx::PointF(900, 600));
  std::vector<PointerTracker::Location> results = tracker.ResolveLocations(
      At(base::Milliseconds(0)), At(base::Milliseconds(2500)));

  ASSERT_THAT(results, SizeIs(2));
  EXPECT_POINTF_EQ(gfx::PointF(520, 310), results[0].point);
  EXPECT_TRUE(results[0].is_press);
  EXPECT_TRUE(results[0].is_dwell);
  EXPECT_POINTF_EQ(gfx::PointF(101, 100), results[1].point);
  EXPECT_TRUE(results[1].is_press);
  EXPECT_EQ(results[1].time, At(base::Seconds(0)));
}

// Only the part of a run inside the turn's window counts. A pointer that rested
// (and was clicked) at a spot before the window but moves away right after the
// window opens did not dwell there during the turn.
TEST(PointerTrackerTest, RestBeforeWindowOnlyCountsInsideWindow) {
  PointerTracker::Config config;
  config.max_results = 3;
  PointerTracker tracker(config);
  // Clicked at A well before the turn, e.g. during the previous turn.
  tracker.RecordSample(At(base::Seconds(0)), gfx::PointF(100, 100),
                       /*is_press=*/true);
  // The turn starts at 5 s, so the window opens at 4 s. The pointer leaves A
  // 100 ms later and keeps moving until the tool is called.
  Move(tracker, base::Milliseconds(4100), base::Milliseconds(900),
       gfx::PointF(100, 100), gfx::PointF(900, 100));
  std::vector<PointerTracker::Location> results =
      tracker.ResolveLocations(At(base::Seconds(5)), At(base::Seconds(5)));

  // A is neither a dwell nor a press for this turn, so the fallback applies.
  ASSERT_THAT(results, SizeIs(1));
  EXPECT_POINTF_NEAR(gfx::PointF(900, 100), results[0].point, kRadius);
  EXPECT_FALSE(results[0].is_dwell);
  EXPECT_FALSE(results[0].is_press);
}

TEST(PointerTrackerTest, LocationOverride) {
  PointerTracker tracker;
  tracker.RecordSample(At(base::Seconds(5)), gfx::PointF(100, 100),
                       /*is_press=*/true);
  tracker.SetLocationOverride(gfx::PointF(300, 200));
  // Neither what is recorded nor being cleared changes the answer.
  tracker.RecordSample(At(base::Seconds(6)), gfx::PointF(500, 100),
                       /*is_press=*/true);
  tracker.Clear();
  std::vector<PointerTracker::Location> results =
      tracker.ResolveLocations(At(base::Seconds(60)), At(base::Seconds(61)));
  ASSERT_THAT(results, SizeIs(1));
  EXPECT_EQ(results[0].point, gfx::PointF(300, 200));
  EXPECT_TRUE(results[0].is_press);
  EXPECT_TRUE(results[0].is_dwell);

  tracker.SetLocationOverride(std::nullopt);
  EXPECT_THAT(
      tracker.ResolveLocations(At(base::Seconds(60)), At(base::Seconds(61))),
      SizeIs(0));
}

TEST(PointerTrackerTest, PositionAtEmptyOrBeforeFirstSample) {
  PointerTracker tracker;
  EXPECT_EQ(tracker.PositionAt(At(base::Seconds(1))), std::nullopt);

  tracker.RecordSample(At(base::Seconds(5)), gfx::PointF(100, 200));
  EXPECT_EQ(tracker.PositionAt(At(base::Seconds(4))), std::nullopt);
}

TEST(PointerTrackerTest, PositionAtExactAndInterpolated) {
  PointerTracker tracker;
  tracker.RecordSample(At(base::Milliseconds(1000)), gfx::PointF(100, 200));
  tracker.RecordSample(At(base::Milliseconds(1100)), gfx::PointF(300, 600));

  EXPECT_EQ(tracker.PositionAt(At(base::Milliseconds(1000))),
            gfx::PointF(100, 200));

  std::optional<gfx::PointF> at_quarter =
      tracker.PositionAt(At(base::Milliseconds(1025)));
  ASSERT_TRUE(at_quarter.has_value());
  EXPECT_POINTF_EQ(gfx::PointF(150, 300), *at_quarter);

  std::optional<gfx::PointF> at_mid =
      tracker.PositionAt(At(base::Milliseconds(1050)));
  ASSERT_TRUE(at_mid.has_value());
  EXPECT_POINTF_EQ(gfx::PointF(200, 400), *at_mid);

  EXPECT_EQ(tracker.PositionAt(At(base::Milliseconds(1100))),
            gfx::PointF(300, 600));
}

TEST(PointerTrackerTest, PositionAtDoesNotInterpolateAcrossRestGap) {
  PointerTracker tracker;
  tracker.RecordSample(At(base::Seconds(0)), gfx::PointF(50, 75));
  tracker.RecordSample(At(base::Seconds(17)), gfx::PointF(400, 400));

  // A gap at least min_dwell_duration long means the pointer rested at the
  // earlier sample rather than drifting smoothly across the gap.
  EXPECT_EQ(tracker.PositionAt(At(base::Seconds(14))), gfx::PointF(50, 75));
  EXPECT_EQ(tracker.PositionAt(At(base::Seconds(17))), gfx::PointF(400, 400));
}

TEST(PointerTrackerTest, PositionAtUsesLatestSampleAtDuplicateTime) {
  PointerTracker tracker;
  tracker.RecordSample(At(base::Seconds(1)), gfx::PointF(100, 100));
  tracker.RecordSample(At(base::Seconds(1)), gfx::PointF(120, 140),
                       /*is_press=*/true);

  EXPECT_EQ(tracker.PositionAt(At(base::Seconds(1))), gfx::PointF(120, 140));
}

TEST(PointerTrackerTest, PositionAtAfterLastSampleAndParked) {
  PointerTracker tracker;
  tracker.RecordSample(At(base::Seconds(0)), gfx::PointF(50, 75));

  // Within the 15 s idle limit (and right at it), the pointer is resting there.
  EXPECT_EQ(tracker.PositionAt(At(base::Seconds(15))), gfx::PointF(50, 75));

  // Past the idle limit, it is parked.
  EXPECT_EQ(tracker.PositionAt(At(base::Seconds(15) + base::Milliseconds(1))),
            std::nullopt);

  // A later move does not retroactively un-park an earlier time.
  tracker.RecordSample(At(base::Seconds(17)), gfx::PointF(400, 400));
  EXPECT_EQ(tracker.PositionAt(At(base::Seconds(16))), std::nullopt);
  EXPECT_EQ(tracker.PositionAt(At(base::Seconds(17))), gfx::PointF(400, 400));
}

TEST(PointerTrackerTest, PositionAtLocationOverride) {
  PointerTracker tracker;
  tracker.SetLocationOverride(gfx::PointF(300, 200));
  EXPECT_EQ(tracker.PositionAt(At(base::Seconds(60))), gfx::PointF(300, 200));

  tracker.SetLocationOverride(std::nullopt);
  EXPECT_EQ(tracker.PositionAt(At(base::Seconds(60))), std::nullopt);
}

TEST(PointerTrackerTest, ResolveAtEmptyParkedFutureAndOverride) {
  PointerTracker tracker;
  EXPECT_EQ(tracker.ResolveAt(At(base::Seconds(1)), At(base::Seconds(1))),
            std::nullopt);

  // Samples strictly after word_time + word_window_after do not count.
  tracker.RecordSample(At(base::Seconds(5)), gfx::PointF(100, 200));
  EXPECT_EQ(tracker.ResolveAt(At(base::Seconds(4)), At(base::Seconds(5))),
            std::nullopt);

  // Within the 15 s idle limit (and right at it), the pointer is resting there.
  tracker.Clear();
  tracker.RecordSample(At(base::Seconds(0)), gfx::PointF(50, 75));
  std::optional<PointerTracker::ResolvedTarget> at_limit =
      tracker.ResolveAt(At(base::Seconds(15)), At(base::Seconds(15)));
  ASSERT_TRUE(at_limit.has_value());
  EXPECT_POINTF_EQ(gfx::PointF(50, 75), at_limit->point);
  EXPECT_FALSE(at_limit->is_press);
  EXPECT_FALSE(at_limit->is_area);

  // Past the idle limit, it is parked.
  EXPECT_EQ(tracker.ResolveAt(At(base::Seconds(15) + base::Milliseconds(1)),
                              At(base::Seconds(15) + base::Milliseconds(1))),
            std::nullopt);

  // A later move does not retroactively un-park an earlier time.
  tracker.RecordSample(At(base::Seconds(17)), gfx::PointF(400, 400));
  EXPECT_EQ(tracker.ResolveAt(At(base::Seconds(16)), At(base::Seconds(17))),
            std::nullopt);
  std::optional<PointerTracker::ResolvedTarget> resumed =
      tracker.ResolveAt(At(base::Seconds(17)), At(base::Seconds(17)));
  ASSERT_TRUE(resumed.has_value());
  EXPECT_POINTF_EQ(gfx::PointF(400, 400), resumed->point);

  // Respects SetLocationOverride().
  tracker.SetLocationOverride(gfx::PointF(300, 200));
  std::optional<PointerTracker::ResolvedTarget> overridden =
      tracker.ResolveAt(At(base::Seconds(60)), At(base::Seconds(60)));
  ASSERT_TRUE(overridden.has_value());
  EXPECT_POINTF_EQ(gfx::PointF(300, 200), overridden->point);
  EXPECT_TRUE(overridden->is_press);
  EXPECT_FALSE(overridden->is_area);

  tracker.SetLocationOverride(std::nullopt);
  EXPECT_EQ(tracker.ResolveAt(At(base::Seconds(60)), At(base::Seconds(60))),
            std::nullopt);

  // Sample within `idle_limit` of `word_time` (5 s) but older than
  // `now - Config::history` (45 s - 20 s = 25 s) is ignored without pruning
  // `samples_`.
  PointerTracker history_tracker;
  history_tracker.RecordSample(At(base::Seconds(10)), gfx::PointF(50, 60));
  EXPECT_EQ(history_tracker.sample_count_for_testing(), 1u);
  EXPECT_EQ(
      history_tracker.ResolveAt(At(base::Seconds(15)), At(base::Seconds(45))),
      std::nullopt);
  EXPECT_EQ(history_tracker.sample_count_for_testing(), 1u);
}

TEST(PointerTrackerTest, ResolveAtExactInterpolatedAndDuplicateTime) {
  {
    PointerTracker tracker;
    tracker.RecordSample(At(base::Milliseconds(1000)), gfx::PointF(100, 200));
    tracker.RecordSample(At(base::Milliseconds(1100)), gfx::PointF(300, 600));

    const base::TimeTicks now = At(base::Milliseconds(1100));
    std::optional<PointerTracker::ResolvedTarget> at_start =
        tracker.ResolveAt(At(base::Milliseconds(1000)), now);
    ASSERT_TRUE(at_start.has_value());
    EXPECT_POINTF_EQ(gfx::PointF(100, 200), at_start->point);
    EXPECT_FALSE(at_start->is_area);

    std::optional<PointerTracker::ResolvedTarget> at_quarter =
        tracker.ResolveAt(At(base::Milliseconds(1025)), now);
    ASSERT_TRUE(at_quarter.has_value());
    EXPECT_POINTF_EQ(gfx::PointF(150, 300), at_quarter->point);

    std::optional<PointerTracker::ResolvedTarget> at_mid =
        tracker.ResolveAt(At(base::Milliseconds(1050)), now);
    ASSERT_TRUE(at_mid.has_value());
    EXPECT_POINTF_EQ(gfx::PointF(200, 400), at_mid->point);

    std::optional<PointerTracker::ResolvedTarget> at_end =
        tracker.ResolveAt(At(base::Milliseconds(1100)), now);
    ASSERT_TRUE(at_end.has_value());
    EXPECT_POINTF_EQ(gfx::PointF(300, 600), at_end->point);
  }

  // Sparse samples straddling word_time where both are outside the window
  // still interpolate across < min_dwell_duration gaps.
  {
    PointerTracker tracker;
    tracker.RecordSample(At(base::Milliseconds(1000)), gfx::PointF(100, 200));
    tracker.RecordSample(At(base::Milliseconds(1200)), gfx::PointF(300, 400));

    std::optional<PointerTracker::ResolvedTarget> interpolated =
        tracker.ResolveAt(At(base::Milliseconds(1040)),
                          At(base::Milliseconds(1200)));
    ASSERT_TRUE(interpolated.has_value());
    EXPECT_POINTF_NEAR(interpolated->point, gfx::PointF(140, 240), 1.0f);
    EXPECT_FALSE(interpolated->is_press);
    EXPECT_FALSE(interpolated->is_area);
  }

  // Duplicate-time press wins; non-press samples resolve to the latest sample.
  {
    PointerTracker tracker;
    tracker.RecordSample(At(base::Seconds(1)), gfx::PointF(100, 100));
    tracker.RecordSample(At(base::Seconds(1)), gfx::PointF(120, 140),
                         /*is_press=*/true);

    std::optional<PointerTracker::ResolvedTarget> resolved =
        tracker.ResolveAt(At(base::Seconds(1)), At(base::Seconds(1)));
    ASSERT_TRUE(resolved.has_value());
    EXPECT_POINTF_EQ(gfx::PointF(120, 140), resolved->point);
    EXPECT_TRUE(resolved->is_press);
  }
  {
    PointerTracker::Config config;
    config.min_sample_interval = base::TimeDelta();
    PointerTracker tracker(config);
    tracker.RecordSample(At(base::Milliseconds(1000)), gfx::PointF(100, 100));
    tracker.RecordSample(At(base::Milliseconds(1000)), gfx::PointF(180, 220));
    tracker.RecordSample(At(base::Milliseconds(1100)), gfx::PointF(260, 300));

    std::optional<PointerTracker::ResolvedTarget> resolved = tracker.ResolveAt(
        At(base::Milliseconds(1000)), At(base::Milliseconds(1100)));
    ASSERT_TRUE(resolved.has_value());
    EXPECT_POINTF_EQ(gfx::PointF(180, 220), resolved->point);
  }
}

TEST(PointerTrackerTest, ResolveAtDoesNotInterpolateAcrossRestGap) {
  {
    PointerTracker tracker;
    tracker.RecordSample(At(base::Seconds(0)), gfx::PointF(50, 75));
    tracker.RecordSample(At(base::Seconds(17)), gfx::PointF(400, 400));

    std::optional<PointerTracker::ResolvedTarget> resting =
        tracker.ResolveAt(At(base::Seconds(14)), At(base::Seconds(17)));
    ASSERT_TRUE(resting.has_value());
    EXPECT_POINTF_EQ(gfx::PointF(50, 75), resting->point);

    std::optional<PointerTracker::ResolvedTarget> moved =
        tracker.ResolveAt(At(base::Seconds(17)), At(base::Seconds(17)));
    ASSERT_TRUE(moved.has_value());
    EXPECT_POINTF_EQ(gfx::PointF(400, 400), moved->point);
  }

  // Same when both samples around a >= min_dwell_duration rest gap fall inside
  // the word window, including an adjacent-control jump separated by 40 DIPs.
  {
    PointerTracker tracker;
    tracker.RecordSample(At(base::Milliseconds(1000)), gfx::PointF(100, 200));
    tracker.RecordSample(At(base::Milliseconds(1400)), gfx::PointF(140, 200));

    std::optional<PointerTracker::ResolvedTarget> resting = tracker.ResolveAt(
        At(base::Milliseconds(1250)), At(base::Milliseconds(1500)));
    ASSERT_TRUE(resting.has_value());
    EXPECT_POINTF_EQ(gfx::PointF(100, 200), resting->point);
  }

  // Resting at (100, 100) before the window, then moving away inside
  // +word_window_after must still hold the resting target at word_time.
  {
    PointerTracker tracker;
    tracker.RecordSample(At(base::Milliseconds(400)), gfx::PointF(100, 100));
    tracker.RecordSample(At(base::Milliseconds(1050)), gfx::PointF(300, 100));
    tracker.RecordSample(At(base::Milliseconds(1080)), gfx::PointF(320, 100));
    tracker.RecordSample(At(base::Milliseconds(1110)), gfx::PointF(340, 100));

    std::optional<PointerTracker::ResolvedTarget> resolved = tracker.ResolveAt(
        At(base::Milliseconds(1000)), At(base::Milliseconds(1150)));
    ASSERT_TRUE(resolved.has_value());
    EXPECT_POINTF_EQ(gfx::PointF(100, 100), resolved->point);
    EXPECT_FALSE(resolved->is_area);
  }
}

TEST(PointerTrackerTest, ResolveAtPrefersPressInsideWindow) {
  PointerTracker tracker;
  tracker.RecordSample(At(base::Seconds(1)), gfx::PointF(10, 10),
                       /*is_press=*/true);
  Move(tracker, base::Seconds(2), base::Milliseconds(200), gfx::PointF(10, 10),
       gfx::PointF(400, 400));
  tracker.RecordSample(At(base::Milliseconds(2500)), gfx::PointF(350, 360),
                       /*is_press=*/true);
  Move(tracker, base::Milliseconds(2520), base::Milliseconds(100),
       gfx::PointF(350, 360), gfx::PointF(500, 500));

  std::optional<PointerTracker::ResolvedTarget> pressed = tracker.ResolveAt(
      At(base::Milliseconds(2600)), At(base::Milliseconds(2700)));
  ASSERT_TRUE(pressed.has_value());
  EXPECT_POINTF_EQ(pressed->point, gfx::PointF(350, 360));
  EXPECT_TRUE(pressed->is_press);
  EXPECT_FALSE(pressed->is_area);
}

TEST(PointerTrackerTest, ResolveAtInterpolatesContinuousSweepBetweenWords) {
  PointerTracker tracker;
  // Continuous 1 s sweep from (100, 200) to (900, 200).
  Move(tracker, base::Seconds(1), base::Seconds(1), gfx::PointF(100, 200),
       gfx::PointF(900, 200));

  // "from here" at 1.25 s -> (300, 200); "to here" at 1.75 s -> (700, 200).
  std::optional<PointerTracker::ResolvedTarget> first = tracker.ResolveAt(
      At(base::Milliseconds(1250)), At(base::Milliseconds(2000)));
  std::optional<PointerTracker::ResolvedTarget> second = tracker.ResolveAt(
      At(base::Milliseconds(1750)), At(base::Milliseconds(2000)));

  ASSERT_TRUE(first.has_value());
  ASSERT_TRUE(second.has_value());
  EXPECT_FALSE(first->is_area);
  EXPECT_FALSE(second->is_area);
  EXPECT_POINTF_NEAR(first->point, gfx::PointF(300, 200), 5.0f);
  EXPECT_POINTF_NEAR(second->point, gfx::PointF(700, 200), 5.0f);
}

TEST(PointerTrackerTest, ResolveAtDetectsAreaGestureAndIgnoresSmallJitter) {
  PointerTracker tracker;
  // Small 8 DIP hover jitter around (300, 300) should NOT trigger is_area.
  for (int i = 0; i < 16; ++i) {
    const float angle = i * 0.8f;
    tracker.RecordSample(
        At(base::Milliseconds(1000 + i * 20)),
        gfx::PointF(300 + 8 * std::cos(angle), 300 + 8 * std::sin(angle)));
  }
  std::optional<PointerTracker::ResolvedTarget> jitter = tracker.ResolveAt(
      At(base::Milliseconds(1300)), At(base::Milliseconds(1350)));
  ASSERT_TRUE(jitter.has_value());
  EXPECT_FALSE(jitter->is_area);
  EXPECT_POINTF_NEAR(jitter->point, gfx::PointF(300, 300), 5.0f);

  // Circling over a 120x100 DIP chart centered at (400, 250) triggers is_area.
  tracker.Clear();
  constexpr int kSteps = 20;
  for (int i = 0; i <= kSteps; ++i) {
    const float angle = (2.0f * std::numbers::pi_v<float> * i) / kSteps;
    tracker.RecordSample(
        At(base::Milliseconds(2000 + i * 20)),
        gfx::PointF(400 + 60 * std::cos(angle), 250 + 50 * std::sin(angle)));
  }
  std::optional<PointerTracker::ResolvedTarget> area = tracker.ResolveAt(
      At(base::Milliseconds(2350)), At(base::Milliseconds(2450)));
  ASSERT_TRUE(area.has_value());
  EXPECT_TRUE(area->is_area);
  EXPECT_POINTF_NEAR(area->point, gfx::PointF(400, 250), 10.0f);
  EXPECT_NEAR(area->area_bounds.x(), 340.0f, 5.0f);
  EXPECT_NEAR(area->area_bounds.y(), 200.0f, 5.0f);
  EXPECT_NEAR(area->area_bounds.width(), 120.0f, 5.0f);
  EXPECT_NEAR(area->area_bounds.height(), 100.0f, 5.0f);
}

TEST(PointerTrackerTest, ResolveAtTrimsIncomingBallisticTransitBeforeArea) {
  PointerTracker tracker;
  // Fast 600 DIP straight ballistic approach in 160 ms (~3750 DIP/s) from
  // (0, 300) to (600, 300).
  Move(tracker, base::Milliseconds(1000), base::Milliseconds(160),
       gfx::PointF(0, 300), gfx::PointF(600, 300), base::Milliseconds(16));
  // Immediately circle around (600, 300) with a 50x40 radius.
  constexpr int kSteps = 16;
  for (int i = 1; i <= kSteps; ++i) {
    const float angle = (2.0f * std::numbers::pi_v<float> * i) / kSteps;
    tracker.RecordSample(
        At(base::Milliseconds(1160 + i * 20)),
        gfx::PointF(600 + 50 * std::cos(angle), 300 + 40 * std::sin(angle)));
  }

  std::optional<PointerTracker::ResolvedTarget> resolved = tracker.ResolveAt(
      At(base::Milliseconds(1450)), At(base::Milliseconds(1500)));
  ASSERT_TRUE(resolved.has_value());
  EXPECT_TRUE(resolved->is_area);
  EXPECT_GT(resolved->point.x(), 575.0f);
  EXPECT_LT(resolved->point.x(), 625.0f);
  EXPECT_NEAR(resolved->point.y(), 300.0f, 15.0f);
  EXPECT_GE(resolved->area_bounds.x(), 540.0f);
}

TEST(PointerTrackerTest,
     ResolveAtTrimsIncomingTransitEdgesAndPreservesFirstScrubPass) {
  // Leading micro-jitter before a fast ballistic flick still trims the
  // incoming transit prefix.
  {
    PointerTracker tracker;
    tracker.RecordSample(At(base::Milliseconds(1000)), gfx::PointF(0, 300));
    tracker.RecordSample(At(base::Milliseconds(1020)), gfx::PointF(1, 301));
    tracker.RecordSample(At(base::Milliseconds(1040)), gfx::PointF(0, 300));
    Move(tracker, base::Milliseconds(1056), base::Milliseconds(160),
         gfx::PointF(0, 300), gfx::PointF(600, 300), base::Milliseconds(16));
    constexpr int kSteps = 14;
    for (int i = 1; i <= kSteps; ++i) {
      const float angle = (2.0f * std::numbers::pi_v<float> * i) / kSteps;
      tracker.RecordSample(
          At(base::Milliseconds(1216 + i * 16)),
          gfx::PointF(600 + 50 * std::cos(angle), 300 + 40 * std::sin(angle)));
    }
    std::optional<PointerTracker::ResolvedTarget> resolved = tracker.ResolveAt(
        At(base::Milliseconds(1400)), At(base::Milliseconds(1450)));
    ASSERT_TRUE(resolved.has_value());
    EXPECT_TRUE(resolved->is_area);
    EXPECT_GT(resolved->point.x(), 575.0f);
    EXPECT_LT(resolved->point.x(), 625.0f);
    EXPECT_GE(resolved->area_bounds.x(), 540.0f);
  }

  // An initial >= min_dwell_duration pause before a fast flick still trims the
  // transit prefix. Without skipping the leading pause, the combined speed
  // drops below 800 DIP/s (300 DIP / 0.46 s = 652 DIP/s) and trimming fails.
  {
    PointerTracker tracker;
    tracker.RecordSample(At(base::Milliseconds(980)), gfx::PointF(300, 300));
    Move(tracker, base::Milliseconds(1280), base::Milliseconds(160),
         gfx::PointF(300, 300), gfx::PointF(600, 300), base::Milliseconds(16));
    constexpr int kSteps = 10;
    for (int i = 1; i <= kSteps; ++i) {
      const float angle = (2.0f * std::numbers::pi_v<float> * i) / kSteps;
      tracker.RecordSample(
          At(base::Milliseconds(1440 + i * 16)),
          gfx::PointF(600 + 50 * std::cos(angle), 300 + 40 * std::sin(angle)));
    }
    std::optional<PointerTracker::ResolvedTarget> resolved = tracker.ResolveAt(
        At(base::Milliseconds(1480)), At(base::Milliseconds(1620)));
    ASSERT_TRUE(resolved.has_value());
    EXPECT_TRUE(resolved->is_area);
    EXPECT_GT(resolved->point.x(), 575.0f);
    EXPECT_LT(resolved->point.x(), 625.0f);
    EXPECT_GE(resolved->area_bounds.x(), 540.0f);
  }

  // A parallel-axis horizontal scrub after an incoming horizontal flick does
  // not trim away the first forward pass across the scrubbed region (even when
  // the return pass stops short of the left edge at x=580 instead of x=550).
  {
    PointerTracker tracker;
    Move(tracker, base::Milliseconds(1000), base::Milliseconds(80),
         gfx::PointF(0, 300), gfx::PointF(400, 300), base::Milliseconds(20));
    tracker.RecordSample(At(base::Milliseconds(1100)), gfx::PointF(550, 300));
    tracker.RecordSample(At(base::Milliseconds(1120)), gfx::PointF(650, 300));
    tracker.RecordSample(At(base::Milliseconds(1140)), gfx::PointF(750, 300));
    tracker.RecordSample(At(base::Milliseconds(1160)), gfx::PointF(650, 300));
    tracker.RecordSample(At(base::Milliseconds(1180)), gfx::PointF(580, 300));
    tracker.RecordSample(At(base::Milliseconds(1200)), gfx::PointF(650, 300));
    tracker.RecordSample(At(base::Milliseconds(1220)), gfx::PointF(750, 300));

    std::optional<PointerTracker::ResolvedTarget> resolved = tracker.ResolveAt(
        At(base::Milliseconds(1200)), At(base::Milliseconds(1250)));
    ASSERT_TRUE(resolved.has_value());
    EXPECT_TRUE(resolved->is_area);
    EXPECT_NEAR(resolved->point.x(), 654.0f, 5.0f);
    EXPECT_NEAR(resolved->area_bounds.x(), 550.0f, 5.0f);
    EXPECT_NEAR(resolved->area_bounds.width(), 200.0f, 5.0f);
  }
}

TEST(PointerTrackerTest, ResolveAtDoesNotTreatFlickWithOvershootAndRestAsArea) {
  // Fast flick from (0, 300) toward (500, 300) that overshoots to (535, 300),
  // corrects back to (500, 300), and settles there. Trimming must not isolate
  // the overshoot-correction suffix as an area gesture.
  PointerTracker tracker;
  Move(tracker, base::Milliseconds(1000), base::Milliseconds(80),
       gfx::PointF(0, 300), gfx::PointF(470, 300), base::Milliseconds(20));
  tracker.RecordSample(At(base::Milliseconds(1100)), gfx::PointF(535, 300));
  tracker.RecordSample(At(base::Milliseconds(1120)), gfx::PointF(500, 300));
  tracker.RecordSample(At(base::Milliseconds(1140)), gfx::PointF(501, 300));
  tracker.RecordSample(At(base::Milliseconds(1160)), gfx::PointF(500, 300));

  std::optional<PointerTracker::ResolvedTarget> resolved = tracker.ResolveAt(
      At(base::Milliseconds(1160)), At(base::Milliseconds(1300)));
  ASSERT_TRUE(resolved.has_value());
  EXPECT_FALSE(resolved->is_area);
  EXPECT_POINTF_EQ(gfx::PointF(500, 300), resolved->point);
}

TEST(PointerTrackerTest, ResolveAtAreaGestureAndPressBoundaries) {
  // Gesture with radius > area_gesture_max_radius_dip (300 DIP) is not area.
  {
    PointerTracker tracker;
    constexpr int kSteps = 12;
    for (int i = 0; i <= kSteps; ++i) {
      const float angle = (2.0f * std::numbers::pi_v<float> * i) / kSteps;
      tracker.RecordSample(At(base::Milliseconds(1000 + i * 20)),
                           gfx::PointF(400 + 320 * std::cos(angle),
                                       400 + 320 * std::sin(angle)));
    }
    std::optional<PointerTracker::ResolvedTarget> resolved = tracker.ResolveAt(
        At(base::Milliseconds(1120)), At(base::Milliseconds(1260)));
    ASSERT_TRUE(resolved.has_value());
    EXPECT_FALSE(resolved->is_area);
  }

  // Tortuosity just below 1.8 (~1.68) is not an area gesture, whereas just
  // above 1.8 (~1.89) is an area gesture.
  {
    PointerTracker tracker;
    tracker.RecordSample(At(base::Milliseconds(1000)), gfx::PointF(100, 100));
    tracker.RecordSample(At(base::Milliseconds(1060)), gfx::PointF(115, 132));
    tracker.RecordSample(At(base::Milliseconds(1120)), gfx::PointF(145, 132));
    tracker.RecordSample(At(base::Milliseconds(1180)), gfx::PointF(160, 100));
    std::optional<PointerTracker::ResolvedTarget> resolved = tracker.ResolveAt(
        At(base::Milliseconds(1100)), At(base::Milliseconds(1200)));
    ASSERT_TRUE(resolved.has_value());
    EXPECT_FALSE(resolved->is_area);
  }
  {
    PointerTracker tracker;
    tracker.RecordSample(At(base::Milliseconds(1000)), gfx::PointF(100, 100));
    tracker.RecordSample(At(base::Milliseconds(1060)), gfx::PointF(115, 139));
    tracker.RecordSample(At(base::Milliseconds(1120)), gfx::PointF(145, 139));
    tracker.RecordSample(At(base::Milliseconds(1180)), gfx::PointF(160, 100));
    std::optional<PointerTracker::ResolvedTarget> resolved = tracker.ResolveAt(
        At(base::Milliseconds(1100)), At(base::Milliseconds(1200)));
    ASSERT_TRUE(resolved.has_value());
    EXPECT_TRUE(resolved->is_area);
  }

  // Two presses within the spoken-word window resolve to the latest press.
  {
    PointerTracker tracker;
    tracker.RecordSample(At(base::Milliseconds(1000)), gfx::PointF(120, 140),
                         /*is_press=*/true);
    tracker.RecordSample(At(base::Milliseconds(1080)), gfx::PointF(260, 290),
                         /*is_press=*/true);
    std::optional<PointerTracker::ResolvedTarget> resolved = tracker.ResolveAt(
        At(base::Milliseconds(1050)), At(base::Milliseconds(1150)));
    ASSERT_TRUE(resolved.has_value());
    EXPECT_TRUE(resolved->is_press);
    EXPECT_FALSE(resolved->is_area);
    EXPECT_POINTF_EQ(gfx::PointF(260, 290), resolved->point);
  }
}

}  // namespace
}  // namespace ttc
