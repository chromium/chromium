// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/viz/service/performance_hint/boost_manager.h"

#include "base/test/scoped_feature_list.h"
#include "base/test/simple_test_tick_clock.h"
#include "components/viz/common/features.h"
#include "components/viz/service/performance_hint/hint_session.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace viz {
namespace {

using BoostType = HintSession::BoostType;

class BoostManagerTest : public testing::Test {
 protected:
  BoostManagerTest() {
    test_tick_clock_.SetNowTicks(base::TimeTicks() + base::Seconds(100));
    manager_.SetTickClockForTesting(&test_tick_clock_);
  }

  base::SimpleTestTickClock test_tick_clock_;
  BoostManager manager_;

  static constexpr base::TimeDelta kTargetFrameDuration =
      base::Milliseconds(10);
  static constexpr base::TimeDelta kActualFrameDuration = base::Milliseconds(7);

  void ExecuteAndAssert(BoostType provided_boost_type,
                        base::TimeTicks provided_draw_start,
                        base::TimeDelta expected_frame_duration) {
    base::TimeDelta frame_duration =
        manager_.GetFrameDuration(kTargetFrameDuration, kActualFrameDuration,
                                  provided_draw_start, provided_boost_type);
    ASSERT_EQ(frame_duration, expected_frame_duration);
  }
};

TEST_F(BoostManagerTest, WakeUpBoostExperimentDisabled) {
  base::TimeTicks draw_start = test_tick_clock_.NowTicks();

  // Use BoostType::kWakeUpBoost, it only increase actual duration.
  ExecuteAndAssert(BoostType::kWakeUpBoost, draw_start,
                   1.5 * kTargetFrameDuration);
  ExecuteAndAssert(BoostType::kDefault, draw_start, kActualFrameDuration);
}

// Verifies the 2-second debounce before relaxing ADPF target duration for
// low-fps passive video, the 3/4 interval scaling (floored at base target and
// capped at `kMaxRelaxedTargetDuration`), the 50 fps threshold, and immediate
// reset on `std::nullopt`.
TEST_F(BoostManagerTest, PowerEfficiencyDebounceAndTargetRelaxation) {
  base::test::ScopedFeatureList enabled(
      features::kAdpfRelaxFrameDeadlineOnFullscreenVideo);
  constexpr base::TimeDelta kBaseTarget = base::Milliseconds(6);
  EXPECT_EQ(manager_.SetBaseTargetDuration(kBaseTarget), kBaseTarget);

  // Stays at base target until the 2-second debounce completes.
  manager_.UpdatePassiveVideo(base::Hertz(30));
  test_tick_clock_.Advance(BoostManager::kPassiveVideoDebounce -
                           base::Milliseconds(1));
  manager_.UpdatePassiveVideo(base::Hertz(30));
  EXPECT_EQ(manager_.GetTargetDuration(), kBaseTarget);

  test_tick_clock_.Advance(base::Milliseconds(1));
  manager_.UpdatePassiveVideo(base::Hertz(30));
  EXPECT_EQ(manager_.GetTargetDuration(), base::Hertz(30) * 3 / 4);

  // Never shrinks below base target, caps slow video at 75% of 24 fps, and
  // leaves >= 50 fps video at base target.
  constexpr base::TimeDelta kLargeBaseTarget = base::Milliseconds(30);
  EXPECT_EQ(manager_.SetBaseTargetDuration(kLargeBaseTarget), kLargeBaseTarget);
  EXPECT_EQ(manager_.SetBaseTargetDuration(kBaseTarget),
            base::Hertz(30) * 3 / 4);

  manager_.UpdatePassiveVideo(base::Hertz(15));
  EXPECT_EQ(manager_.GetTargetDuration(),
            BoostManager::kMaxRelaxedTargetDuration);

  manager_.UpdatePassiveVideo(BoostManager::kMinRelaxedVideoInterval);
  EXPECT_EQ(manager_.GetTargetDuration(), kBaseTarget);

  // `std::nullopt` exits immediately and requires a fresh debounce to re-enter.
  manager_.UpdatePassiveVideo(base::Hertz(30));
  ASSERT_EQ(manager_.GetTargetDuration(), base::Hertz(30) * 3 / 4);
  manager_.UpdatePassiveVideo(std::nullopt);
  EXPECT_EQ(manager_.GetTargetDuration(), kBaseTarget);
  manager_.UpdatePassiveVideo(base::Hertz(30));
  EXPECT_EQ(manager_.GetTargetDuration(), kBaseTarget);
}

// Verifies that an ADPF boost (`WakeUp()` / `NotifyWorkloadIncrease()`)
// immediately exits power-efficiency mode, restores the latest base target,
// and restarts the debounce window.
TEST_F(BoostManagerTest, PowerEfficiencyOnBoostRestoresTargetImmediately) {
  base::test::ScopedFeatureList enabled(
      features::kAdpfRelaxFrameDeadlineOnFullscreenVideo);
  manager_.SetBaseTargetDuration(base::Milliseconds(6));
  manager_.UpdatePassiveVideo(base::Hertz(30));
  test_tick_clock_.Advance(BoostManager::kPassiveVideoDebounce);
  manager_.UpdatePassiveVideo(base::Hertz(30));
  ASSERT_EQ(manager_.GetTargetDuration(), base::Hertz(30) * 3 / 4);

  // Base target updates take effect once a boost exits power-efficiency mode.
  constexpr base::TimeDelta kUpdatedBaseTarget = base::Milliseconds(8);
  EXPECT_EQ(manager_.SetBaseTargetDuration(kUpdatedBaseTarget),
            base::Hertz(30) * 3 / 4);
  manager_.OnBoost();
  EXPECT_EQ(manager_.GetTargetDuration(), kUpdatedBaseTarget);

  // Next passive frame restarts the 2-second debounce before relaxing again.
  test_tick_clock_.Advance(base::Milliseconds(33));
  manager_.UpdatePassiveVideo(base::Hertz(30));
  EXPECT_EQ(manager_.GetTargetDuration(), kUpdatedBaseTarget);
  test_tick_clock_.Advance(BoostManager::kPassiveVideoDebounce);
  manager_.UpdatePassiveVideo(base::Hertz(30));
  EXPECT_EQ(manager_.GetTargetDuration(), base::Hertz(30) * 3 / 4);
}

// Verifies that target relaxation stays off by default when the feature flag
// is not enabled.
TEST_F(BoostManagerTest, PowerEfficiencyDisabledByDefault) {
  constexpr base::TimeDelta kBaseTarget = base::Milliseconds(6);
  manager_.SetBaseTargetDuration(kBaseTarget);
  manager_.UpdatePassiveVideo(base::Hertz(30));
  test_tick_clock_.Advance(BoostManager::kPassiveVideoDebounce);
  manager_.UpdatePassiveVideo(base::Hertz(30));
  EXPECT_EQ(manager_.GetTargetDuration(), kBaseTarget);
}

}  // namespace
}  // namespace viz
