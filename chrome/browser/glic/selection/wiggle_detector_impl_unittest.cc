// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/selection/wiggle_detector_impl.h"

#include <cmath>
#include <cstddef>
#include <limits>
#include <memory>
#include <numbers>
#include <vector>

#include "base/numerics/safe_conversions.h"
#include "base/time/time.h"
#include "chrome/browser/glic/selection/wiggle_detector_factory.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gfx/geometry/point_f.h"
#include "ui/gfx/geometry/vector2d_f.h"

namespace glic {

namespace {

using Sensitivity = WiggleDetectorImpl::Sensitivity;

constexpr Sensitivity kAllSensitivities[] = {
    Sensitivity::kLevel0, Sensitivity::kLevel1, Sensitivity::kLevel2,
    Sensitivity::kLevel3};

// A typical mouse move rate.
constexpr base::TimeDelta kSampleInterval = base::Milliseconds(8);

struct Sample {
  gfx::PointF position;
  base::TimeTicks time;
};

// Builds a pointer path piece by piece. Each call returns only the new
// samples, continuing from where the last piece ended.
class PathBuilder {
 public:
  // Back and forth along the x axis: `strokes` strokes of `length` dips,
  // each taking `stroke_duration`.
  std::vector<Sample> Zigzag(float length,
                             base::TimeDelta stroke_duration,
                             int strokes) {
    std::vector<Sample> samples;
    int steps = base::ClampRound(stroke_duration / kSampleInterval);
    for (int stroke = 0; stroke < strokes; ++stroke) {
      gfx::PointF start = position_;
      for (int step = 1; step <= steps; ++step) {
        float progress = static_cast<float>(step) / steps;
        Append(start + gfx::Vector2dF(direction_ * length * progress, 0.0f),
               samples);
      }
      direction_ = -direction_;
    }
    return samples;
  }

  // Circles of `radius` dips around a center `radius` to the left of the
  // current position, one circle per `period`.
  std::vector<Sample> Circles(float radius,
                              base::TimeDelta period,
                              base::TimeDelta duration) {
    std::vector<Sample> samples;
    gfx::PointF center = position_ - gfx::Vector2dF(radius, 0.0f);
    for (base::TimeDelta elapsed = kSampleInterval; elapsed <= duration;
         elapsed += kSampleInterval) {
      auto angle =
          static_cast<float>(2 * std::numbers::pi * (elapsed / period));
      Append(center + gfx::Vector2dF(radius * std::cos(angle),
                                     radius * std::sin(angle)),
             samples);
    }
    return samples;
  }

  // A straight line moving by `step` every sample.
  std::vector<Sample> Line(const gfx::Vector2dF& step,
                           base::TimeDelta duration) {
    std::vector<Sample> samples;
    for (base::TimeDelta elapsed = kSampleInterval; elapsed <= duration;
         elapsed += kSampleInterval) {
      Append(position_ + step, samples);
    }
    return samples;
  }

  // The pointer stays put but keeps reporting its position.
  std::vector<Sample> Hold(base::TimeDelta duration,
                           base::TimeDelta interval = kSampleInterval) {
    std::vector<Sample> samples;
    for (base::TimeDelta elapsed = interval; elapsed <= duration;
         elapsed += interval) {
      Append(position_, samples, interval);
    }
    return samples;
  }

 private:
  void Append(const gfx::PointF& position,
              std::vector<Sample>& samples,
              base::TimeDelta interval = kSampleInterval) {
    position_ = position;
    time_ += interval;
    samples.push_back({position_, time_});
  }

  gfx::PointF position_{500.0f, 500.0f};
  base::TimeTicks time_ = base::TimeTicks() + base::Seconds(1);
  float direction_ = 1.0f;
};

// Returns the indices of the samples at which `detector` fired.
std::vector<size_t> Feed(WiggleDetector& detector,
                         const std::vector<Sample>& samples) {
  std::vector<size_t> fired;
  for (size_t i = 0; i < samples.size(); ++i) {
    if (detector.AddSample(samples[i].position, samples[i].time)) {
      fired.push_back(i);
    }
  }
  return fired;
}

TEST(WiggleDetectorImplTest, StraightLineNeverFires) {
  for (Sensitivity sensitivity : kAllSensitivities) {
    WiggleDetectorImpl detector(sensitivity);
    PathBuilder path;
    EXPECT_TRUE(
        Feed(detector, path.Line(gfx::Vector2dF(6.0f, 2.0f), base::Seconds(4)))
            .empty());
  }
}

TEST(WiggleDetectorImplTest, ZigzagFiresAfterSeveralReversals) {
  WiggleDetectorImpl detector(Sensitivity::kLevel2);
  PathBuilder path;
  EXPECT_TRUE(
      Feed(detector, path.Zigzag(100.0f, base::Milliseconds(100), 5)).empty());
  EXPECT_EQ(
      Feed(detector, path.Zigzag(100.0f, base::Milliseconds(100), 3)).size(),
      1u);
}

TEST(WiggleDetectorImplTest, CirclesAreWeakerThanZigzag) {
  // About the same speed: ~1 dip/ms.
  constexpr base::TimeDelta kDuration = base::Seconds(3);
  std::vector<Sample> zigzag =
      PathBuilder().Zigzag(100.0f, base::Milliseconds(100), 30);
  std::vector<Sample> circles =
      PathBuilder().Circles(50.0f, base::Milliseconds(300), kDuration);

  WiggleDetectorImpl level2(Sensitivity::kLevel2);
  EXPECT_FALSE(Feed(level2, zigzag).empty());
  level2.Reset();
  EXPECT_TRUE(Feed(level2, circles).empty());

  // Even the most sensitive level takes longer to fire on circles.
  WiggleDetectorImpl level3(Sensitivity::kLevel3);
  std::vector<size_t> zigzag_fired = Feed(level3, zigzag);
  level3.Reset();
  std::vector<size_t> circles_fired = Feed(level3, circles);
  ASSERT_FALSE(zigzag_fired.empty());
  ASSERT_FALSE(circles_fired.empty());
  EXPECT_LT(zigzag_fired.front(), circles_fired.front());
}

TEST(WiggleDetectorImplTest, PauseAtEachEndNeverFires) {
  WiggleDetectorImpl detector(Sensitivity::kLevel3);
  PathBuilder path;
  for (int i = 0; i < 20; ++i) {
    // A pause longer than the waypoint gap makes each stroke a new start.
    EXPECT_TRUE(
        Feed(detector, path.Zigzag(100.0f, base::Milliseconds(60), 1)).empty());
    EXPECT_TRUE(Feed(detector, path.Hold(base::Milliseconds(120))).empty());
  }

  detector.Reset();
  EXPECT_FALSE(
      Feed(detector, path.Zigzag(100.0f, base::Milliseconds(60), 20)).empty());
}

TEST(WiggleDetectorImplTest, SlowZigzagNeverFires) {
  // Turns fade faster than they add up. Strokes are 4 waypoints long, 88 ms
  // apart, so no gap between waypoints is long enough to start over.
  WiggleDetectorImpl detector(Sensitivity::kLevel2);
  PathBuilder path;
  EXPECT_TRUE(Feed(detector, path.Hold(kSampleInterval)).empty());
  EXPECT_TRUE(
      Feed(detector, path.Zigzag(88.0f, base::Milliseconds(352), 20)).empty());
}

TEST(WiggleDetectorImplTest, ProgressFadesDuringAPause) {
  WiggleDetectorImpl detector(Sensitivity::kLevel2);
  PathBuilder path;
  EXPECT_TRUE(
      Feed(detector, path.Zigzag(100.0f, base::Milliseconds(100), 5)).empty());
  EXPECT_TRUE(Feed(detector, path.Hold(base::Seconds(2))).empty());
  // Without the pause, these strokes fire (see
  // ZigzagFiresAfterSeveralReversals).
  EXPECT_TRUE(
      Feed(detector, path.Zigzag(100.0f, base::Milliseconds(100), 3)).empty());
}

// Mice faster than 1000 Hz report less than 1 ms apart.
TEST(WiggleDetectorImplTest, ProgressFadesWithSubMillisecondSamples) {
  WiggleDetectorImpl detector(Sensitivity::kLevel2);
  PathBuilder path;
  EXPECT_TRUE(
      Feed(detector, path.Zigzag(100.0f, base::Milliseconds(100), 5)).empty());
  EXPECT_TRUE(
      Feed(detector, path.Hold(base::Seconds(2), base::Microseconds(500)))
          .empty());
  EXPECT_TRUE(
      Feed(detector, path.Zigzag(100.0f, base::Milliseconds(100), 3)).empty());
}

TEST(WiggleDetectorImplTest, NonFinitePositionStartsOver) {
  constexpr float kNan = std::numeric_limits<float>::quiet_NaN();
  constexpr float kInf = std::numeric_limits<float>::infinity();
  for (const gfx::PointF& bad_position :
       {gfx::PointF(kNan, 0.0f), gfx::PointF(0.0f, kInf),
        gfx::PointF(-kInf, 0.0f)}) {
    WiggleDetectorImpl detector(Sensitivity::kLevel2);
    PathBuilder path;
    std::vector<Sample> start = path.Zigzag(100.0f, base::Milliseconds(100), 5);
    EXPECT_TRUE(Feed(detector, start).empty());
    EXPECT_FALSE(detector.AddSample(bad_position,
                                    start.back().time + base::Milliseconds(1)));
    // Progress is gone, but the detector still works.
    EXPECT_TRUE(Feed(detector, path.Zigzag(100.0f, base::Milliseconds(100), 3))
                    .empty());
    EXPECT_FALSE(
        Feed(detector, path.Zigzag(100.0f, base::Milliseconds(100), 20))
            .empty());
  }
}

TEST(WiggleDetectorImplTest, OverflowingHopStartsOver) {
  WiggleDetectorImpl detector(Sensitivity::kLevel2);
  base::TimeTicks time = base::TimeTicks() + base::Seconds(1);
  EXPECT_FALSE(detector.AddSample(gfx::PointF(-3e38f, 0.0f), time));
  EXPECT_FALSE(detector.AddSample(gfx::PointF(3e38f, 0.0f),
                                  time + base::Milliseconds(8)));
  EXPECT_FALSE(
      Feed(detector, PathBuilder().Zigzag(100.0f, base::Milliseconds(100), 20))
          .empty());
}

TEST(WiggleDetectorImplTest, OverflowingHopLengthStartsOver) {
  WiggleDetectorImpl detector(Sensitivity::kLevel2);
  PathBuilder path;
  std::vector<Sample> start = path.Zigzag(100.0f, base::Milliseconds(100), 5);
  EXPECT_TRUE(Feed(detector, start).empty());
  // Finite displacement (~1e20) whose squared length overflows float.
  EXPECT_FALSE(detector.AddSample(gfx::PointF(1e20f, 0.0f),
                                  start.back().time + base::Milliseconds(1)));
  EXPECT_TRUE(
      Feed(detector, path.Zigzag(100.0f, base::Milliseconds(100), 3)).empty());
  EXPECT_FALSE(
      Feed(detector, path.Zigzag(100.0f, base::Milliseconds(100), 20)).empty());
}

// Straightness of huge hops must not overflow and fire early.
TEST(WiggleDetectorImplTest, HugeHopsFireLikeNormalHops) {
  // One sample per stroke, so every sample is a waypoint and a U-turn.
  WiggleDetectorImpl normal(Sensitivity::kLevel0);
  std::vector<size_t> normal_fired =
      Feed(normal, PathBuilder().Zigzag(100.0f, kSampleInterval, 20));
  WiggleDetectorImpl huge(Sensitivity::kLevel0);
  std::vector<size_t> huge_fired =
      Feed(huge, PathBuilder().Zigzag(1e10f, kSampleInterval, 20));
  ASSERT_FALSE(normal_fired.empty());
  EXPECT_EQ(huge_fired, normal_fired);
}

// Non-linear huge hops exercise `cov_yy_d` and `cov_xy_d` in the large-cov
// fallback and verify low linearity is preserved.
TEST(WiggleDetectorImplTest, HugeCirclesMatchNormalCircles) {
  WiggleDetectorImpl normal(Sensitivity::kLevel0);
  std::vector<size_t> normal_fired = Feed(
      normal,
      PathBuilder().Circles(100.0f, base::Milliseconds(72), base::Seconds(1)));
  WiggleDetectorImpl huge(Sensitivity::kLevel0);
  std::vector<size_t> huge_fired = Feed(
      huge,
      PathBuilder().Circles(1e10f, base::Milliseconds(72), base::Seconds(1)));
  ASSERT_FALSE(normal_fired.empty());
  EXPECT_EQ(huge_fired, normal_fired);
}

TEST(WiggleDetectorImplTest, ResetClearsProgress) {
  WiggleDetectorImpl detector(Sensitivity::kLevel2);
  PathBuilder path;
  EXPECT_TRUE(
      Feed(detector, path.Zigzag(100.0f, base::Milliseconds(100), 5)).empty());
  detector.Reset();
  EXPECT_TRUE(
      Feed(detector, path.Zigzag(100.0f, base::Milliseconds(100), 3)).empty());
}

TEST(WiggleDetectorImplTest, StartsOverAfterFiring) {
  WiggleDetectorImpl detector(Sensitivity::kLevel3);
  std::vector<size_t> fired =
      Feed(detector, PathBuilder().Zigzag(150.0f, base::Milliseconds(80), 20));
  ASSERT_GE(fired.size(), 2u);
  // The second detection takes a full wiggle again, not one more reversal.
  EXPECT_GE(fired[1] - fired[0], fired[0]);
}

TEST(WiggleDetectorImplTest, MoreSensitiveLevelsFireSooner) {
  std::vector<Sample> wiggle =
      PathBuilder().Zigzag(150.0f, base::Milliseconds(80), 20);
  std::vector<size_t> first_fired;
  for (Sensitivity sensitivity : kAllSensitivities) {
    WiggleDetectorImpl detector(sensitivity);
    std::vector<size_t> fired = Feed(detector, wiggle);
    ASSERT_FALSE(fired.empty());
    first_fired.push_back(fired.front());
  }
  EXPECT_GT(first_fired[0], first_fired[1]);
  EXPECT_GT(first_fired[1], first_fired[2]);
  EXPECT_GE(first_fired[2], first_fired[3]);
}

TEST(WiggleDetectorFactoryTest, HasEveryType) {
  EXPECT_THAT(GetAvailableWiggleDetectorTypes(),
              testing::UnorderedElementsAre(
                  WiggleDetectorType::kLegacyShake, WiggleDetectorType::kLevel0,
                  WiggleDetectorType::kLevel1, WiggleDetectorType::kLevel2,
                  WiggleDetectorType::kLevel3));
  for (WiggleDetectorType type : GetAvailableWiggleDetectorTypes()) {
    EXPECT_TRUE(CreateWiggleDetector(type));
  }
}

TEST(WiggleDetectorFactoryTest, CreatesDetectorWithMatchingSensitivity) {
  std::vector<Sample> wiggle =
      PathBuilder().Zigzag(150.0f, base::Milliseconds(80), 20);
  constexpr struct {
    WiggleDetectorType type;
    Sensitivity sensitivity;
  } kCases[] = {
      {WiggleDetectorType::kLevel0, Sensitivity::kLevel0},
      {WiggleDetectorType::kLevel1, Sensitivity::kLevel1},
      {WiggleDetectorType::kLevel2, Sensitivity::kLevel2},
      {WiggleDetectorType::kLevel3, Sensitivity::kLevel3},
  };
  for (const auto& test_case : kCases) {
    std::unique_ptr<WiggleDetector> from_factory =
        CreateWiggleDetector(test_case.type);
    ASSERT_TRUE(from_factory);
    WiggleDetectorImpl direct(test_case.sensitivity);
    EXPECT_EQ(Feed(*from_factory, wiggle), Feed(direct, wiggle));
  }
}

}  // namespace

}  // namespace glic
