// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/viz/service/display/frame_deadline_decider.h"

#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "base/rand_util.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/simple_test_tick_clock.h"
#include "base/test/test_mock_time_task_runner.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "components/viz/common/constants.h"
#include "components/viz/common/features.h"
#include "components/viz/common/frame_sinks/begin_frame_args.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace viz {
namespace {

constexpr base::TimeDelta k120HzVsyncInterval = base::Milliseconds(8);
constexpr int k120HzMaxPendingSwaps = 4;
constexpr int k120HzAllowedBuffers = k120HzMaxPendingSwaps + 1;

class FrameDeadlineDeciderTest : public testing::Test {
 public:
  FrameDeadlineDeciderTest() = default;
  ~FrameDeadlineDeciderTest() override = default;

 protected:
  std::optional<base::MetricsSubSampler::ScopedAlwaysSampleForTesting>
      always_sample_{std::in_place};
};

PossibleDeadlines CreatePossibleDeadlines(
    size_t os_preferred_index,
    std::vector<PossibleDeadline> deadlines) {
  return PossibleDeadlines(os_preferred_index, std::move(deadlines));
}

size_t SelectDeadline(
    FrameDeadlineDecider& decider,
    const PossibleDeadlines& possible_deadlines,
    base::TimeDelta vsync_interval,
    int max_allowed_buffers,
    base::TimeTicks frame_time,
    std::optional<base::TimeTicks> earliest_input_time,
    bool is_handling_interaction,
    bool prefers_low_latency = false,
    std::optional<bool> has_active_low_latency_surface = std::nullopt) {
  const FrameDeadlineDecider::QueryResult result = decider.QueryDeadline(
      possible_deadlines, vsync_interval, max_allowed_buffers, frame_time,
      earliest_input_time, is_handling_interaction, prefers_low_latency,
      has_active_low_latency_surface.value_or(prefers_low_latency));
  decider.CommitDeadline(
      possible_deadlines, vsync_interval, max_allowed_buffers, frame_time,
      is_handling_interaction, result, prefers_low_latency,
      has_active_low_latency_surface.value_or(prefers_low_latency));
  return result.deadline_index;
}

TEST_F(FrameDeadlineDeciderTest, FeatureDisabledFallback) {
#if BUILDFLAG(IS_ANDROID)
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      features::kUseAndroidCustomFrameDeadlines);
#endif

  base::HistogramTester histogram_tester;
  FrameDeadlineDecider decider(true);

  auto deadlines = CreatePossibleDeadlines(
      1, {PossibleDeadline(1, base::Milliseconds(4), base::Milliseconds(12)),
          PossibleDeadline(2, base::Milliseconds(8), base::Milliseconds(16)),
          PossibleDeadline(3, base::Milliseconds(12), base::Milliseconds(20))});

  EXPECT_EQ(
      1u, SelectDeadline(decider, deadlines, k120HzVsyncInterval,
                         k120HzAllowedBuffers, base::TimeTicks(), std::nullopt,
                         /*is_handling_interaction=*/false));
  histogram_tester.ExpectUniqueSample(
      "Viz.FrameDeadlineDecider.SelectionReason3",
      FrameDeadlineDecider::SelectionReason::kPlatformPreferred, 1);
}

TEST_F(FrameDeadlineDeciderTest, SelectedSustainableDeadline_True) {
  base::HistogramTester histogram_tester;
  FrameDeadlineDecider decider(/*use_platform_preferred_deadlines=*/true);

  // k120HzAllowedBuffers = 5, k120HzVsyncInterval = 8 ms.
  // max_sustainable_delta = (5 * 8 ms) + 1 ms = 41 ms.
  // 41 ms <= 41 ms -> sustainable (true).
  auto deadlines = CreatePossibleDeadlines(
      0, {PossibleDeadline(1, base::Milliseconds(8), base::Milliseconds(41))});

  SelectDeadline(decider, deadlines, k120HzVsyncInterval, k120HzAllowedBuffers,
                 base::TimeTicks(), std::nullopt,
                 /*is_handling_interaction=*/false);

  histogram_tester.ExpectUniqueSample(
      "Viz.FrameDeadlineDecider.SelectedSustainableDeadline2", true, 1);
  histogram_tester.ExpectUniqueSample(
      "Viz.FrameDeadlineDecider.SelectionReason3",
      FrameDeadlineDecider::SelectionReason::kPlatformPreferred, 1);
}

TEST_F(FrameDeadlineDeciderTest, SelectedSustainableDeadline_False) {
  base::HistogramTester histogram_tester;
  FrameDeadlineDecider decider(/*use_platform_preferred_deadlines=*/true);

  // k120HzAllowedBuffers = 5, k120HzVsyncInterval = 8 ms.
  // max_sustainable_delta = (5 * 8 ms) + 1 ms = 41 ms.
  // 42 ms > 41 ms -> unsustainable (false).
  auto deadlines = CreatePossibleDeadlines(
      0, {PossibleDeadline(1, base::Milliseconds(8), base::Milliseconds(42))});

  SelectDeadline(decider, deadlines, k120HzVsyncInterval, k120HzAllowedBuffers,
                 base::TimeTicks(), std::nullopt,
                 /*is_handling_interaction=*/false);

  histogram_tester.ExpectUniqueSample(
      "Viz.FrameDeadlineDecider.SelectedSustainableDeadline2", false, 1);
  histogram_tester.ExpectUniqueSample(
      "Viz.FrameDeadlineDecider.SelectionReason3",
      FrameDeadlineDecider::SelectionReason::kPlatformPreferred, 1);
}

TEST_F(FrameDeadlineDeciderTest, HistogramsNotRecordedWhenSubsampledOut) {
  always_sample_.reset();
  base::MetricsSubSampler::ScopedNeverSampleForTesting never_sample;

  base::HistogramTester histogram_tester;
  FrameDeadlineDecider decider(/*use_platform_preferred_deadlines=*/true);

  auto deadlines = CreatePossibleDeadlines(
      0, {PossibleDeadline(1, base::Milliseconds(8), base::Milliseconds(41))});

  SelectDeadline(decider, deadlines, k120HzVsyncInterval, k120HzAllowedBuffers,
                 base::TimeTicks(), std::nullopt,
                 /*is_handling_interaction=*/false);

  histogram_tester.ExpectTotalCount(
      "Viz.FrameDeadlineDecider.SelectedSustainableDeadline2", 0);
  histogram_tester.ExpectTotalCount("Viz.FrameDeadlineDecider.SelectionReason3",
                                    0);
}

TEST_F(FrameDeadlineDeciderTest,
       SelectFutureFrameDeadlineRespectsHeadroomAndTolerance) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      features::kSelectFutureFrameDeadline);
  base::SimpleTestTickClock tick_clock;
  const base::TimeTicks t0 = base::TimeTicks() + base::Milliseconds(1000);
  const base::TimeTicks t1 = t0 + k120HzVsyncInterval;
  FrameDeadlineDecider decider(/*use_platform_preferred_deadlines=*/true);
  decider.SetTickClockForTesting(&tick_clock);
  const auto deadlines0 = CreatePossibleDeadlines(
      0, {PossibleDeadline(1, base::Milliseconds(6), base::Milliseconds(14)),
          PossibleDeadline(2, base::Milliseconds(14), base::Milliseconds(22))});
  const auto deadlines1 = CreatePossibleDeadlines(
      0, {PossibleDeadline(3, base::Milliseconds(6), base::Milliseconds(14)),
          PossibleDeadline(4, base::Milliseconds(14), base::Milliseconds(22))});

  tick_clock.SetNowTicks(t0 + base::Milliseconds(5));
  const size_t first_selected =
      SelectDeadline(decider, deadlines0, k120HzVsyncInterval,
                     k120HzAllowedBuffers, t0, std::nullopt,
                     /*is_handling_interaction=*/false);
  tick_clock.SetNowTicks(t1 + base::Milliseconds(1));
  const size_t second_selected =
      SelectDeadline(decider, deadlines1, k120HzVsyncInterval,
                     k120HzAllowedBuffers, t1, std::nullopt,
                     /*is_handling_interaction=*/false);

  // Frame 0 slot 0 (t0+6ms) is within 1.5ms headroom of now (t0+5ms), so it
  // advances to slot 1 (t0+14ms). Frame 1 slot 0 (t1+6ms = t0+14ms) collides
  // within slot_tolerance (4ms) of the prior latch (t0+14ms), so it advances to
  // slot 1 (t1+14ms = t0+22ms).
  EXPECT_EQ(first_selected, 1u);
  EXPECT_EQ(second_selected, 1u);
}

TEST_F(FrameDeadlineDeciderTest,
       SelectFutureFrameDeadlineDoesNotLockCustomSequenceLater) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      features::kSelectFutureFrameDeadline);
  base::SimpleTestTickClock tick_clock;
  const base::TimeTicks t0 = base::TimeTicks() + base::Milliseconds(1000);
  const base::TimeTicks t1 = t0 + k120HzVsyncInterval;
  const base::TimeTicks t2 = t1 + 2 * k120HzVsyncInterval;
  FrameDeadlineDecider decider(/*use_platform_preferred_deadlines=*/false);
  decider.SetTickClockForTesting(&tick_clock);
  // Target present_delta = 3 * 8ms = 24ms selects slot 1 (24ms) on a new
  // sequence. When frame 0 misses slot 1's latch headroom and shifts to slot 2
  // (32ms), frame 1 collides with that latch and stays on slot 2, while frame 2
  // (still inside the 50ms ongoing-sequence window after skipping one VSync so
  // the queued latch clears) returns to the anchored base slot 1.
  const auto deadlines = CreatePossibleDeadlines(
      0, {PossibleDeadline(1, base::Milliseconds(8), base::Milliseconds(16)),
          PossibleDeadline(2, base::Milliseconds(16), base::Milliseconds(24)),
          PossibleDeadline(3, base::Milliseconds(24), base::Milliseconds(32))});

  tick_clock.SetNowTicks(t0 + base::Milliseconds(15));
  const size_t first_selected =
      SelectDeadline(decider, deadlines, k120HzVsyncInterval,
                     /*max_allowed_buffers=*/3, t0, std::nullopt,
                     /*is_handling_interaction=*/false);
  tick_clock.SetNowTicks(t1 + base::Milliseconds(1));
  const size_t second_selected =
      SelectDeadline(decider, deadlines, k120HzVsyncInterval,
                     /*max_allowed_buffers=*/3, t1, std::nullopt,
                     /*is_handling_interaction=*/false);
  tick_clock.SetNowTicks(t2 + base::Milliseconds(1));
  const size_t third_selected =
      SelectDeadline(decider, deadlines, k120HzVsyncInterval,
                     /*max_allowed_buffers=*/3, t2, std::nullopt,
                     /*is_handling_interaction=*/false);

  EXPECT_EQ(first_selected, 2u);
  EXPECT_EQ(second_selected, 2u);
  EXPECT_EQ(third_selected, 1u);
}

TEST_F(FrameDeadlineDeciderTest, OngoingInteractionSequenceRetention) {
  base::HistogramTester histogram_tester;
  FrameDeadlineDecider decider(/*use_platform_preferred_deadlines=*/false);
  decider.SetStrategyForTesting(features::FrameDeadlineDeciderSequenceStrategy::
                                    kPresentationDeltaLocking);
  base::TimeTicks base_time = base::TimeTicks() + base::Milliseconds(1000);

  auto deadlines = CreatePossibleDeadlines(
      0, {PossibleDeadline(1, base::Milliseconds(8), base::Milliseconds(16)),
          PossibleDeadline(2, base::Milliseconds(16), base::Milliseconds(24)),
          PossibleDeadline(3, base::Milliseconds(32), base::Milliseconds(40))});

  // Frame 1 (t=0ms): Start interactive sequence. Locked to 40ms delta (index
  // 2).
  EXPECT_EQ(SelectDeadline(decider, deadlines, k120HzVsyncInterval,
                           k120HzAllowedBuffers, base_time, std::nullopt,
                           /*is_handling_interaction=*/true),
            2u);
  histogram_tester.ExpectBucketCount(
      "Viz.FrameDeadlineDecider.SelectionReason3",
      FrameDeadlineDecider::SelectionReason::kChromePreferredNewSequence, 1);

  // Frame 2 (t=150ms): Active interaction continues (> 50ms threshold).
  // Because both previous and current frames are interactive, sequence is
  // retained (locked to 40ms / index 2).
  EXPECT_EQ(SelectDeadline(decider, deadlines, k120HzVsyncInterval, 3,
                           base_time + base::Milliseconds(150), std::nullopt,
                           /*is_handling_interaction=*/true),
            2u);
  histogram_tester.ExpectBucketCount(
      "Viz.FrameDeadlineDecider.SelectionReason3",
      FrameDeadlineDecider::SelectionReason::kOngoingSequence, 1);
}

TEST_F(FrameDeadlineDeciderTest, InteractionEndSequenceRetention) {
  FrameDeadlineDecider decider(/*use_platform_preferred_deadlines=*/false);
  decider.SetStrategyForTesting(features::FrameDeadlineDeciderSequenceStrategy::
                                    kPresentationDeltaLocking);
  base::TimeTicks base_time = base::TimeTicks() + base::Milliseconds(1000);

  auto deadlines = CreatePossibleDeadlines(
      0, {PossibleDeadline(1, base::Milliseconds(8), base::Milliseconds(16)),
          PossibleDeadline(2, base::Milliseconds(16), base::Milliseconds(24)),
          PossibleDeadline(3, base::Milliseconds(32), base::Milliseconds(40))});

  // Frame 1 (t=0ms): Start interactive sequence. Locked to 40ms delta (index
  // 2).
  EXPECT_EQ(SelectDeadline(decider, deadlines, k120HzVsyncInterval,
                           k120HzAllowedBuffers, base_time, std::nullopt,
                           /*is_handling_interaction=*/true),
            2u);

  // Frame 2 (t=20ms): Interaction ends (is_handling_interaction = false).
  // Arrives within 50ms grace period (20ms <= 50ms), so sequence is retained
  // for this frame (index 2).
  EXPECT_EQ(SelectDeadline(decider, deadlines, k120HzVsyncInterval, 3,
                           base_time + base::Milliseconds(20), std::nullopt,
                           /*is_handling_interaction=*/false),
            2u);
}

TEST_F(FrameDeadlineDeciderTest, InteractionEndGracePeriodExpiration) {
  FrameDeadlineDecider decider(/*use_platform_preferred_deadlines=*/false);
  base::TimeTicks base_time = base::TimeTicks() + base::Milliseconds(1000);

  auto deadlines = CreatePossibleDeadlines(
      0, {PossibleDeadline(1, base::Milliseconds(8), base::Milliseconds(16)),
          PossibleDeadline(2, base::Milliseconds(16), base::Milliseconds(24)),
          PossibleDeadline(3, base::Milliseconds(32), base::Milliseconds(40))});

  // Frame 1 (t=0ms): Start interactive sequence. Locked to 40ms delta (index
  // 2).
  EXPECT_EQ(SelectDeadline(decider, deadlines, k120HzVsyncInterval,
                           k120HzAllowedBuffers, base_time, std::nullopt,
                           /*is_handling_interaction=*/true),
            2u);

  // Frame 2 (t=60ms): Interaction ends (is_handling_interaction = false) after
  // 60ms gap (> 50ms threshold). Because interaction ended,
  // max_non_interactive_idle_duration_ (50ms) applies. 60ms > 50ms, so sequence
  // resets (recalculates for max_allowed_buffers = 3 -> 24ms / index 1).
  EXPECT_EQ(SelectDeadline(decider, deadlines, k120HzVsyncInterval, 3,
                           base_time + base::Milliseconds(60), std::nullopt,
                           /*is_handling_interaction=*/false),
            1u);
}

TEST_F(FrameDeadlineDeciderTest, NonInteractiveToInteractiveTransitionTimeout) {
  FrameDeadlineDecider decider(/*use_platform_preferred_deadlines=*/false);
  base::TimeTicks base_time = base::TimeTicks() + base::Milliseconds(1000);

  auto deadlines = CreatePossibleDeadlines(
      0, {PossibleDeadline(1, base::Milliseconds(8), base::Milliseconds(16)),
          PossibleDeadline(2, base::Milliseconds(16), base::Milliseconds(24)),
          PossibleDeadline(3, base::Milliseconds(32), base::Milliseconds(40))});

  // Frame 1 (t=0ms): Start non-interactive sequence. Locked to 40ms delta
  // (index 2).
  EXPECT_EQ(SelectDeadline(decider, deadlines, k120HzVsyncInterval,
                           k120HzAllowedBuffers, base_time, std::nullopt,
                           /*is_handling_interaction=*/false),
            2u);

  // Frame 2 (t=80ms): Interactive gesture starts (is_handling_interaction =
  // true) after 80ms gap. Because previous frame was non-interactive, the
  // transition frame uses max_non_interactive_idle_duration_ (50ms). 80ms >
  // 50ms, so preceding sequence resets and target deadline is recalculated for
  // max_allowed_buffers = 3 (24ms / index 1).
  EXPECT_EQ(SelectDeadline(decider, deadlines, k120HzVsyncInterval, 3,
                           base_time + base::Milliseconds(80), std::nullopt,
                           /*is_handling_interaction=*/true),
            1u);
}

TEST_F(FrameDeadlineDeciderTest,
       NotifyMinSupportedVsyncIntervalCapsPresentationDelta) {
  FrameDeadlineDecider decider(/*use_platform_preferred_deadlines=*/false);

  auto deadlines_60hz = CreatePossibleDeadlines(
      0, {PossibleDeadline(1, base::Milliseconds(8), base::Milliseconds(16)),
          PossibleDeadline(2, base::Milliseconds(16), base::Milliseconds(32)),
          PossibleDeadline(3, base::Milliseconds(32), base::Milliseconds(48)),
          PossibleDeadline(4, base::Milliseconds(48), base::Milliseconds(64))});

  // 1. Without NotifyMinSupportedVsyncInterval, target_present_delta (48ms)
  // selects Index 2 (48ms).
  EXPECT_EQ(SelectDeadline(decider, deadlines_60hz, base::Milliseconds(16),
                           /*max_allowed_buffers=*/3, base::TimeTicks::Now(),
                           std::nullopt,
                           /*is_handling_interaction=*/true),
            2u);

  decider.OnDisplayInvisible();

  // 2. After NotifyMinSupportedVsyncInterval(8ms) [120 Hz peak -> presentation
  // cap = 24ms], target_present_delta is capped to <= 24ms, selecting Index 0
  // (16ms) instead of Index 2.
  decider.NotifyMinSupportedVsyncInterval(base::Milliseconds(8));
  EXPECT_EQ(SelectDeadline(decider, deadlines_60hz, base::Milliseconds(16),
                           /*max_allowed_buffers=*/3, base::TimeTicks::Now(),
                           std::nullopt,
                           /*is_handling_interaction=*/true),
            0u);
}

TEST_F(FrameDeadlineDeciderTest,
       NotifyMinSupportedVsyncIntervalUpdatedDuringSession) {
  FrameDeadlineDecider decider(/*use_platform_preferred_deadlines=*/false);

  auto deadlines_60hz = CreatePossibleDeadlines(
      0, {PossibleDeadline(1, base::Milliseconds(8), base::Milliseconds(16)),
          PossibleDeadline(2, base::Milliseconds(16), base::Milliseconds(32)),
          PossibleDeadline(3, base::Milliseconds(32), base::Milliseconds(48)),
          PossibleDeadline(4, base::Milliseconds(48), base::Milliseconds(64))});

  // 1. Notify 16ms min supported vsync interval (60 Hz only display ->
  // presentation cap = 48ms). Target present delta (48ms) <= presentation cap
  // (48ms), so Index 2 (48ms) is selected.
  decider.NotifyMinSupportedVsyncInterval(base::Milliseconds(16));
  EXPECT_EQ(SelectDeadline(decider, deadlines_60hz, base::Milliseconds(16),
                           /*max_allowed_buffers=*/3, base::TimeTicks::Now(),
                           std::nullopt,
                           /*is_handling_interaction=*/true),
            2u);

  decider.OnDisplayInvisible();

  // 2. Display capabilities change (e.g., external 120 Hz display connected,
  // 8ms min vsync interval). Presentation cap is now 24ms. Target present delta
  // is capped to <= 24ms, selecting Index 0 (16ms).
  decider.NotifyMinSupportedVsyncInterval(base::Milliseconds(8));
  EXPECT_EQ(SelectDeadline(decider, deadlines_60hz, base::Milliseconds(16),
                           /*max_allowed_buffers=*/3, base::TimeTicks::Now(),
                           std::nullopt,
                           /*is_handling_interaction=*/true),
            0u);
}

TEST_F(FrameDeadlineDeciderTest, OsPreferredDeltaLocking_StableSequence) {
  FrameDeadlineDecider decider(/*use_platform_preferred_deadlines=*/false);
  decider.SetStrategyForTesting(
      features::FrameDeadlineDeciderSequenceStrategy::kOsPreferredDeltaLocking);

  auto deadlines = CreatePossibleDeadlines(
      0, {PossibleDeadline(1, base::Milliseconds(8), base::Milliseconds(16)),
          PossibleDeadline(2, base::Milliseconds(16), base::Milliseconds(24)),
          PossibleDeadline(3, base::Milliseconds(24), base::Milliseconds(32)),
          PossibleDeadline(4, base::Milliseconds(32), base::Milliseconds(40)),
          PossibleDeadline(5, base::Milliseconds(40), base::Milliseconds(48))});

  base::TimeTicks base_time = base::TimeTicks() + base::Milliseconds(1000);

  // Frame 0: Initial frame of sequence selects index 3 (40ms).
  EXPECT_EQ(SelectDeadline(decider, deadlines, k120HzVsyncInterval,
                           k120HzAllowedBuffers, base_time, std::nullopt,
                           /*is_handling_interaction=*/true),
            3u);

  // Frames 1..9: Stable consecutive frames in sequence.
  for (int i = 1; i <= 9; ++i) {
    base::TimeTicks frame_time = base_time + (i * k120HzVsyncInterval);
    EXPECT_EQ(SelectDeadline(decider, deadlines, k120HzVsyncInterval,
                             k120HzAllowedBuffers, frame_time, std::nullopt,
                             /*is_handling_interaction=*/true),
              3u);
  }
}

TEST_F(FrameDeadlineDeciderTest, OsPreferredDeltaLocking_VsyncJitterShift) {
  base::TimeTicks base_time = base::TimeTicks() + base::Milliseconds(1000);

  auto deadlines_f1 = CreatePossibleDeadlines(
      0, {PossibleDeadline(1, base::Milliseconds(8), base::Milliseconds(16)),
          PossibleDeadline(2, base::Milliseconds(16), base::Milliseconds(24)),
          PossibleDeadline(3, base::Milliseconds(24), base::Milliseconds(32)),
          PossibleDeadline(4, base::Milliseconds(32), base::Milliseconds(40)),
          PossibleDeadline(5, base::Milliseconds(40), base::Milliseconds(48))});

  // VSync jitter (+3ms latch phase shift) on Frame 2.
  auto deadlines_f2_shifted = CreatePossibleDeadlines(
      0, {PossibleDeadline(1, base::Milliseconds(11), base::Milliseconds(19)),
          PossibleDeadline(2, base::Milliseconds(19), base::Milliseconds(27)),
          PossibleDeadline(3, base::Milliseconds(27), base::Milliseconds(35)),
          PossibleDeadline(4, base::Milliseconds(35), base::Milliseconds(43)),
          PossibleDeadline(5, base::Milliseconds(43), base::Milliseconds(51))});

  FrameDeadlineDecider decider(/*use_platform_preferred_deadlines=*/false);
  decider.SetStrategyForTesting(
      features::FrameDeadlineDeciderSequenceStrategy::kOsPreferredDeltaLocking);

  EXPECT_EQ(SelectDeadline(decider, deadlines_f1, k120HzVsyncInterval,
                           k120HzAllowedBuffers, base_time, std::nullopt,
                           /*is_handling_interaction=*/true),
            3u);  // 40ms (offset = 40 - 16 = 24ms)

  // OS preferred is 19ms. Target = 19 + 24 = 43ms.
  // Max sustainable = 5 * 8ms + 1ms = 41ms.
  // Candidate 3 (43ms) > 41ms -> filtered out.
  // Sustainable candidates: [19ms, 27ms, 35ms]. Best: index 2 (35ms).
  EXPECT_EQ(SelectDeadline(decider, deadlines_f2_shifted, k120HzVsyncInterval,
                           k120HzAllowedBuffers,
                           base_time + k120HzVsyncInterval, std::nullopt,
                           /*is_handling_interaction=*/true),
            2u);  // 35ms (SUSTAINABLE)
}

TEST_F(FrameDeadlineDeciderTest, OsPreferredDeltaLocking_RefreshRateSwitch) {
  FrameDeadlineDecider decider(/*use_platform_preferred_deadlines=*/false);
  decider.SetStrategyForTesting(
      features::FrameDeadlineDeciderSequenceStrategy::kOsPreferredDeltaLocking);

  base::TimeTicks base_time = base::TimeTicks() + base::Milliseconds(1000);

  // Frame 1: 120Hz (8ms vsync), 5 buffers.
  auto deadlines_120hz = CreatePossibleDeadlines(
      0, {PossibleDeadline(1, base::Milliseconds(8), base::Milliseconds(16)),
          PossibleDeadline(2, base::Milliseconds(16), base::Milliseconds(24)),
          PossibleDeadline(3, base::Milliseconds(24), base::Milliseconds(32)),
          PossibleDeadline(4, base::Milliseconds(32), base::Milliseconds(40))});

  EXPECT_EQ(SelectDeadline(decider, deadlines_120hz, k120HzVsyncInterval,
                           k120HzAllowedBuffers, base_time, std::nullopt,
                           /*is_handling_interaction=*/true),
            3u);  // 40ms (offset = 40 - 16 = 24ms)

  // Frame 2: Switch to 60Hz (16.67ms vsync), 3 buffers.
  // Max sustainable = 3 * 16.67ms + 1ms = 51ms.
  constexpr base::TimeDelta k60HzVsyncInterval = base::Microseconds(16667);
  auto deadlines_60hz = CreatePossibleDeadlines(
      0, {PossibleDeadline(1, base::Microseconds(8333),
                           base::Microseconds(16667)),  // OS pref
          PossibleDeadline(2, base::Microseconds(16667),
                           base::Microseconds(33333)),  // 33.33ms
          PossibleDeadline(3, base::Microseconds(33333),
                           base::Microseconds(50000)),  // 50ms
          PossibleDeadline(
              4, base::Microseconds(50000),
              base::Microseconds(66667))});  // 66.67ms (unsustainable)

  // Target = 16.67ms + 24ms = 40.67ms.
  // Sustainable candidates: [16.67ms, 33.33ms, 50.00ms].
  // |33.33 - 40.67| = 7.34ms, |50.00 - 40.67| = 9.33ms.
  // Closest sustainable is index 1 (33.33ms).
  EXPECT_EQ(SelectDeadline(decider, deadlines_60hz, k60HzVsyncInterval,
                           /*max_allowed_buffers=*/3,
                           base_time + k60HzVsyncInterval, std::nullopt,
                           /*is_handling_interaction=*/true),
            1u);
}

TEST_F(FrameDeadlineDeciderTest,
       OsPreferredDeltaLocking_BufferCountReductionClamping) {
  FrameDeadlineDecider decider(/*use_platform_preferred_deadlines=*/false);
  decider.SetStrategyForTesting(
      features::FrameDeadlineDeciderSequenceStrategy::kOsPreferredDeltaLocking);

  base::TimeTicks base_time = base::TimeTicks() + base::Milliseconds(1000);

  auto deadlines = CreatePossibleDeadlines(
      0, {PossibleDeadline(1, base::Milliseconds(8), base::Milliseconds(16)),
          PossibleDeadline(2, base::Milliseconds(16), base::Milliseconds(24)),
          PossibleDeadline(3, base::Milliseconds(24), base::Milliseconds(32)),
          PossibleDeadline(4, base::Milliseconds(32), base::Milliseconds(40))});

  // Frame 1: 5 buffers (max sustainable = 41ms) -> selects index 3 (40ms).
  EXPECT_EQ(SelectDeadline(decider, deadlines, k120HzVsyncInterval,
                           k120HzAllowedBuffers, base_time, std::nullopt,
                           /*is_handling_interaction=*/true),
            3u);

  // Frame 2: Buffers reduced from 5 to 3 (max sustainable = 3 * 8 + 1 = 25ms).
  // Target = 16 + 24 = 40ms.
  // Candidates > 25ms (index 2: 32ms, index 3: 40ms) are filtered out.
  // Sustainable candidates: index 0 (16ms), index 1 (24ms).
  // Closest to 40ms is index 1 (24ms).
  EXPECT_EQ(SelectDeadline(decider, deadlines, k120HzVsyncInterval,
                           /*max_allowed_buffers=*/3,
                           base_time + k120HzVsyncInterval, std::nullopt,
                           /*is_handling_interaction=*/true),
            1u);
}

TEST_F(FrameDeadlineDeciderTest, OsPreferredDeltaLocking_SequenceTimeoutReset) {
  FrameDeadlineDecider decider(/*use_platform_preferred_deadlines=*/false);
  decider.SetStrategyForTesting(
      features::FrameDeadlineDeciderSequenceStrategy::kOsPreferredDeltaLocking);

  base::TimeTicks base_time = base::TimeTicks() + base::Milliseconds(1000);

  auto deadlines_5buf = CreatePossibleDeadlines(
      0, {PossibleDeadline(1, base::Milliseconds(8), base::Milliseconds(16)),
          PossibleDeadline(2, base::Milliseconds(32), base::Milliseconds(40))});

  auto deadlines_3buf = CreatePossibleDeadlines(
      0, {PossibleDeadline(1, base::Milliseconds(8), base::Milliseconds(16)),
          PossibleDeadline(2, base::Milliseconds(16), base::Milliseconds(24)),
          PossibleDeadline(3, base::Milliseconds(32), base::Milliseconds(40))});

  // Frame 1 (t=0ms): Start interaction sequence with 5 buffers -> selects 40ms
  // (index 1).
  EXPECT_EQ(SelectDeadline(decider, deadlines_5buf, k120HzVsyncInterval,
                           k120HzAllowedBuffers, base_time, std::nullopt,
                           /*is_handling_interaction=*/true),
            1u);

  // Frame 2 (t=3500ms): Gap of 3.5s > 3.0s interactive timeout resets sequence
  // state. Recalculates new sequence target for 3 buffers: (3 * 8ms) = 24ms ->
  // selects index 1 (24ms).
  EXPECT_EQ(SelectDeadline(decider, deadlines_3buf, k120HzVsyncInterval,
                           /*max_allowed_buffers=*/3,
                           base_time + base::Milliseconds(3500), std::nullopt,
                           /*is_handling_interaction=*/true),
            1u);
}

TEST_F(
    FrameDeadlineDeciderTest,
    OsPreferredDeltaLocking_NotifyMinSupportedVsyncIntervalCapsSustainableDelta) {
  FrameDeadlineDecider decider(/*use_platform_preferred_deadlines=*/false);
  decider.SetStrategyForTesting(
      features::FrameDeadlineDeciderSequenceStrategy::kOsPreferredDeltaLocking);

  // Notify display capability (supports 120Hz peak / 8ms min vsync interval)
  // before the interaction sequence begins.
  decider.NotifyMinSupportedVsyncInterval(base::Milliseconds(8));

  base::TimeTicks base_time = base::TimeTicks() + base::Milliseconds(1000);
  constexpr base::TimeDelta k60HzVsyncInterval = base::Milliseconds(16);

  auto deadlines_f1 = CreatePossibleDeadlines(
      0, {PossibleDeadline(1, base::Milliseconds(8), base::Milliseconds(16)),
          PossibleDeadline(2, base::Milliseconds(16), base::Milliseconds(24)),
          PossibleDeadline(3, base::Milliseconds(24), base::Milliseconds(32))});

  // Frame 1: Sequence starts at 60Hz (16ms vsync), 3 allowed buffers.
  // QueryDeadline caps initial target to min(3 * 16ms, 3 * 8ms) = 24ms.
  // Selects index 1 (24ms). Sequence offset = 24 - 16 = 8ms.
  EXPECT_EQ(SelectDeadline(decider, deadlines_f1, k60HzVsyncInterval,
                           /*max_allowed_buffers=*/3, base_time, std::nullopt,
                           /*is_handling_interaction=*/true),
            1u);

  // Frame 2 (subsequent frame in sequence at 60Hz):
  // VSync jitter (+3ms phase shift) shifts deadlines to [19ms, 27ms, 35ms].
  // Target delta = 19ms + 8ms = 27ms.
  // With min supported vsync interval = 8ms, max_sustainable_delta in
  // SelectDeadlineOsPreferredLocking is capped to (3 * 8ms) + 1ms = 25ms.
  // Candidate index 1 (27ms > 25ms) is filtered out.
  // The closest sustainable deadline is index 0 (19ms).
  auto deadlines_f2_shifted = CreatePossibleDeadlines(
      0, {PossibleDeadline(1, base::Milliseconds(11), base::Milliseconds(19)),
          PossibleDeadline(2, base::Milliseconds(19), base::Milliseconds(27)),
          PossibleDeadline(3, base::Milliseconds(27), base::Milliseconds(35))});

  EXPECT_EQ(SelectDeadline(decider, deadlines_f2_shifted, k60HzVsyncInterval,
                           /*max_allowed_buffers=*/3,
                           base_time + k60HzVsyncInterval, std::nullopt,
                           /*is_handling_interaction=*/true),
            0u);
}

TEST_F(FrameDeadlineDeciderTest,
       QueryDeadlineWithoutCommitDoesNotUpdateSequenceOrHistograms) {
  base::HistogramTester histogram_tester;
  FrameDeadlineDecider decider(/*use_platform_preferred_deadlines=*/false);
  const base::TimeTicks t0 = base::TimeTicks() + base::Milliseconds(1000);
  auto deadlines = CreatePossibleDeadlines(
      0, {PossibleDeadline(1, base::Milliseconds(8), base::Milliseconds(16)),
          PossibleDeadline(2, base::Milliseconds(16), base::Milliseconds(24)),
          PossibleDeadline(3, base::Milliseconds(32), base::Milliseconds(40))});
  FrameDeadlineDecider::QueryResult aborted_query = decider.QueryDeadline(
      deadlines, k120HzVsyncInterval, k120HzAllowedBuffers, t0,
      t0 - base::Milliseconds(60), /*is_handling_interaction=*/false,
      /*prefers_low_latency=*/false, /*has_active_low_latency_surface=*/false);
  ASSERT_EQ(1u, aborted_query.deadline_index);
  histogram_tester.ExpectTotalCount("Viz.FrameDeadlineDecider.SelectionReason3",
                                    0);
  const base::TimeTicks t1 = t0 + k120HzVsyncInterval;
  FrameDeadlineDecider::QueryResult retry_query = decider.QueryDeadline(
      deadlines, k120HzVsyncInterval, k120HzAllowedBuffers, t1, std::nullopt,
      /*is_handling_interaction=*/false, /*prefers_low_latency=*/false,
      /*has_active_low_latency_surface=*/false);

  decider.CommitDeadline(deadlines, k120HzVsyncInterval, k120HzAllowedBuffers,
                         t1, /*is_handling_interaction=*/false, retry_query,
                         /*prefers_low_latency=*/false,
                         /*has_active_low_latency_surface=*/false);

  EXPECT_EQ(2u, retry_query.deadline_index);
  EXPECT_EQ(FrameDeadlineDecider::SelectionReason::kChromePreferredNewSequence,
            retry_query.reason);
  histogram_tester.ExpectUniqueSample(
      "Viz.FrameDeadlineDecider.SelectionReason3",
      FrameDeadlineDecider::SelectionReason::kChromePreferredNewSequence, 1);
}

#if BUILDFLAG(IS_ANDROID)
class AndroidFrameDeadlineDeciderTest : public FrameDeadlineDeciderTest {
 public:
  AndroidFrameDeadlineDeciderTest() = default;
  ~AndroidFrameDeadlineDeciderTest() override = default;
};

TEST_F(AndroidFrameDeadlineDeciderTest, SingleFrameSequenceDefaultOffset) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      features::kUseAndroidCustomFrameDeadlines,
      {{"presentation_offset", "0"}});

  FrameDeadlineDecider decider(false);

  // Setup 120Hz deadlines.
  // num_buffers = 4 + 1 = 5.
  // Target present multiplier = max(1, 5 + 0) = 5.
  // Target present delta = 5 * 8ms = 40ms.
  // OS preferred = index 0 (present = 16ms).
  // Custom matches index 2 (present = 40ms).
  // Deadlines:
  // index 0: 16ms (OS preferred)
  // index 1: 32ms (before target)
  // index 2: 40ms (custom target)
  // index 3: 48ms (after target)
  auto deadlines = CreatePossibleDeadlines(
      0, {
             PossibleDeadline(1, base::Milliseconds(8),
                              base::Milliseconds(16)),  // OS preferred
             PossibleDeadline(2, base::Milliseconds(24),
                              base::Milliseconds(32)),  // Before target
             PossibleDeadline(3, base::Milliseconds(32),
                              base::Milliseconds(40)),  // Custom target
             PossibleDeadline(4, base::Milliseconds(40),
                              base::Milliseconds(48))  // After target
         });

  EXPECT_EQ(
      2u, SelectDeadline(decider, deadlines, k120HzVsyncInterval,
                         k120HzAllowedBuffers, base::TimeTicks(), std::nullopt,
                         /*is_handling_interaction=*/false));
}

TEST_F(AndroidFrameDeadlineDeciderTest, SingleFrameSequenceNegativeOffset) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      features::kUseAndroidCustomFrameDeadlines,
      {{"presentation_offset", "-1"}});

  FrameDeadlineDecider decider(false);

  // Setup 120Hz deadlines.
  // num_buffers = 4 + 1 = 5.
  // Target present multiplier = max(1, 5 - 1) = 4.
  // Target present delta = 4 * 8ms = 32ms.
  // OS preferred = index 0 (present = 16ms).
  // Custom matches index 2 (present = 32ms).
  // Deadlines:
  // index 0: 16ms (OS preferred)
  // index 1: 24ms (before target)
  // index 2: 32ms (custom target)
  // index 3: 40ms (after target)
  auto deadlines = CreatePossibleDeadlines(
      0, {
             PossibleDeadline(1, base::Milliseconds(8),
                              base::Milliseconds(16)),  // OS preferred
             PossibleDeadline(2, base::Milliseconds(16),
                              base::Milliseconds(24)),  // Before target
             PossibleDeadline(3, base::Milliseconds(24),
                              base::Milliseconds(32)),  // Custom target
             PossibleDeadline(4, base::Milliseconds(32),
                              base::Milliseconds(40))  // After target
         });

  EXPECT_EQ(
      2u, SelectDeadline(decider, deadlines, k120HzVsyncInterval,
                         k120HzAllowedBuffers, base::TimeTicks(), std::nullopt,
                         /*is_handling_interaction=*/false));
}

TEST_F(AndroidFrameDeadlineDeciderTest, SanityGuardFallback) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      features::kUseAndroidCustomFrameDeadlines,
      {{"presentation_offset", "-4"}});

  base::HistogramTester histogram_tester;
  FrameDeadlineDecider decider(false);

  // Setup 120Hz deadlines.
  // num_buffers = 4 + 1 = 5.
  // Target present multiplier = max(1, 5 - 4) = 1.
  // Target present delta = 1 * 8ms = 8ms.
  // Preferred index = 1 (16ms).
  // Custom target is index 0 (present = 8ms).
  // Since custom presentation (8ms) < native preferred (16ms), sanity guard
  // triggers and falls back to preferred (index 1).
  auto deadlines = CreatePossibleDeadlines(
      1, {
             PossibleDeadline(1, base::Milliseconds(4),
                              base::Milliseconds(8)),  // Custom target
             PossibleDeadline(2, base::Milliseconds(8),
                              base::Milliseconds(16))  // OS preferred
         });

  EXPECT_EQ(
      1u, SelectDeadline(decider, deadlines, k120HzVsyncInterval,
                         k120HzAllowedBuffers, base::TimeTicks(), std::nullopt,
                         /*is_handling_interaction=*/false));
  histogram_tester.ExpectUniqueSample(
      "Viz.FrameDeadlineDecider.SelectionReason3",
      FrameDeadlineDecider::SelectionReason::kOsPreferredChromePreferredSooner,
      1);
}

TEST_F(AndroidFrameDeadlineDeciderTest, SelectionReason_FallbackExceedsTarget) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      features::kUseAndroidCustomFrameDeadlines,
      {{"presentation_offset", "-4"}});

  base::HistogramTester histogram_tester;
  FrameDeadlineDecider decider(false);

  // Setup 120Hz deadlines.
  // num_buffers = 4 + 1 = 5.
  // Target present multiplier = max(1, 5 - 4) = 1.
  // Target present delta = 1 * 8ms = 8ms.
  // Preferred index = 0 (16ms).
  // Custom target is index 0 (present = 16ms), which is > 8ms target.
  // Falls back to OS preferred with kOsPreferredNoDeadlineWithinTarget.
  auto deadlines = CreatePossibleDeadlines(
      0, {PossibleDeadline(1, base::Milliseconds(8), base::Milliseconds(16))});

  EXPECT_EQ(
      0u, SelectDeadline(decider, deadlines, k120HzVsyncInterval,
                         k120HzAllowedBuffers, base::TimeTicks(), std::nullopt,
                         /*is_handling_interaction=*/false));

  histogram_tester.ExpectUniqueSample(
      "Viz.FrameDeadlineDecider.SelectionReason3",
      FrameDeadlineDecider::SelectionReason::kOsPreferredNoDeadlineWithinTarget,
      1);
}

TEST_F(AndroidFrameDeadlineDeciderTest, BinarySearchLessThanOrEqualSelection) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      features::kUseAndroidCustomFrameDeadlines,
      {{"presentation_offset", "-1"}});

  FrameDeadlineDecider decider(false);

  // Setup 120Hz deadlines.
  // num_buffers = 4 + 1 = 5.
  // Target present multiplier = max(1, 5 - 1) = 4.
  // Target present delta = 4 * 8ms = 32ms.
  // OS preferred = index 0 (present = 16ms).
  // Elements available (sorted):
  // index 0: present = 16ms
  // index 1: present = 28ms (largest element <= 32ms)
  // index 2: present = 36ms (greater than target 32ms)
  auto deadlines = CreatePossibleDeadlines(
      0, {PossibleDeadline(1, base::Milliseconds(8),
                           base::Milliseconds(16)),  // OS preferred
          PossibleDeadline(2, base::Milliseconds(20),
                           base::Milliseconds(28)),  // LTE custom target
          PossibleDeadline(3, base::Milliseconds(28), base::Milliseconds(36))});

  EXPECT_EQ(
      1u, SelectDeadline(decider, deadlines, k120HzVsyncInterval,
                         k120HzAllowedBuffers, base::TimeTicks(), std::nullopt,
                         /*is_handling_interaction=*/false));
}

TEST_F(AndroidFrameDeadlineDeciderTest, SequenceLockingAndReset) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      features::kUseAndroidCustomFrameDeadlines,
      {{"presentation_offset", "0"}});

  FrameDeadlineDecider decider(false);
  decider.SetStrategyForTesting(features::FrameDeadlineDeciderSequenceStrategy::
                                    kPresentationDeltaLocking);
  base::TimeTicks base_time = base::TimeTicks() + base::Milliseconds(1000);

  // 1. Start sequence: max_pending_swaps = 4. Target = (4+1)*8 = 40ms.
  // Deadlines: [16ms (pref), 40ms]
  // Should select index 1 (40ms).
  auto deadlines_1 = CreatePossibleDeadlines(
      0, {
             PossibleDeadline(1, base::Milliseconds(8),
                              base::Milliseconds(16)),  // OS preferred
             PossibleDeadline(2, base::Milliseconds(32),
                              base::Milliseconds(40))  // Custom target
         });
  EXPECT_EQ(1u, SelectDeadline(decider, deadlines_1, k120HzVsyncInterval,
                               k120HzAllowedBuffers, base_time, std::nullopt,
                               /*is_handling_interaction=*/false));

  // 2. Subsequent frame 30ms later: max_pending_swaps = 2.
  // Recalculated target would be (2+1)*8 = 24ms.
  // Deadlines: [16ms (pref), 24ms, 40ms]
  // If locked, should select index 2 (40ms) because it is closest to previous
  // (40ms). If recalculated, would select index 1 (24ms).
  auto deadlines_2 = CreatePossibleDeadlines(
      0, {
             PossibleDeadline(1, base::Milliseconds(8),
                              base::Milliseconds(16)),  // OS preferred
             PossibleDeadline(2, base::Milliseconds(16),
                              base::Milliseconds(24)),  // Recalculate target
             PossibleDeadline(3, base::Milliseconds(32),
                              base::Milliseconds(40))  // Lock target
         });
  EXPECT_EQ(2u, SelectDeadline(decider, deadlines_2, k120HzVsyncInterval, 3,
                               base_time + base::Milliseconds(30), std::nullopt,
                               /*is_handling_interaction=*/false));

  // 3. New frame 90ms after start (60ms gap > 50ms timeout).
  // Target = 24ms. Deadlines: [16ms (pref), 24ms, 40ms]
  // Should recalculate and select index 1 (24ms).
  EXPECT_EQ(1u, SelectDeadline(decider, deadlines_2, k120HzVsyncInterval, 3,
                               base_time + base::Milliseconds(90), std::nullopt,
                               /*is_handling_interaction=*/false));
}

TEST_F(AndroidFrameDeadlineDeciderTest,
       LatencyCapping_StartOfSequence_SatisfiesTarget) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      features::kUseAndroidCustomFrameDeadlines,
      {{"presentation_offset", "0"}});

  FrameDeadlineDecider decider(false);

  // Setup 120Hz deadlines.
  // num_buffers = 4 + 1 = 5.
  // Target present multiplier = max(1, 5 + 0) = 5.
  // Target present delta = 5 * 8ms = 40ms.
  // OS preferred = index 0 (present = 16ms).
  // Custom matches index 2 (present = 40ms).
  auto deadlines = CreatePossibleDeadlines(
      0, {PossibleDeadline(1, base::Milliseconds(8),
                           base::Milliseconds(16)),  // OS preferred
          PossibleDeadline(2, base::Milliseconds(24), base::Milliseconds(32)),
          PossibleDeadline(3, base::Milliseconds(32),
                           base::Milliseconds(40)),  // Custom target
          PossibleDeadline(4, base::Milliseconds(40), base::Milliseconds(48))});

  base::TimeTicks frame_time = base::TimeTicks::Now();
  // Input timestamp is 10ms before frame_time.
  // Input delta = 10ms.
  // Vsync interval = 8ms.
  // Latency cap = 100ms (kPerceptibleLatencyThreshold) - 8ms - 2ms = 90ms.
  // Max present delta = 90ms - 10ms = 80ms.
  // Target present delta from presentation offset 0 = (4 + 1) * 8ms = 40ms.
  // Since target present delta (40ms) <= max present delta (80ms), the target
  // is not reduced. Custom matches index 2 (present = 40ms).
  EXPECT_EQ(2u, SelectDeadline(decider, deadlines, k120HzVsyncInterval,
                               k120HzAllowedBuffers, frame_time,
                               frame_time - base::Milliseconds(10),
                               /*is_handling_interaction=*/false));
}

TEST_F(AndroidFrameDeadlineDeciderTest,
       LatencyCapping_StartOfSequence_ExceedsTarget_Fallback) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      features::kUseAndroidCustomFrameDeadlines,
      {{"presentation_offset", "0"}});

  FrameDeadlineDecider decider(false);

  // Setup 120Hz deadlines.
  // num_buffers = 4 + 1 = 5.
  // Target present multiplier = max(1, 5 + 0) = 5.
  // Target present delta = 5 * 8ms = 40ms.
  // OS preferred = index 0 (present = 16ms).
  // Deadlines:
  // index 0: 16ms (OS preferred)
  // index 1: 24ms (offset -2)
  // index 2: 32ms (offset -1)
  // index 3: 40ms (offset 0)
  auto deadlines = CreatePossibleDeadlines(
      0, {PossibleDeadline(1, base::Milliseconds(8),
                           base::Milliseconds(16)),  // OS preferred
          PossibleDeadline(2, base::Milliseconds(16), base::Milliseconds(24)),
          PossibleDeadline(3, base::Milliseconds(24), base::Milliseconds(32)),
          PossibleDeadline(4, base::Milliseconds(32), base::Milliseconds(40))});

  base::TimeTicks frame_time = base::TimeTicks::Now();
  // Input timestamp is 60ms before frame_time.
  // Input delta = 60ms.
  // Vsync interval = 8ms.
  // Latency cap = 100ms (kPerceptibleLatencyThreshold) - 8ms - 2ms = 90ms.
  // Max present delta = 90ms - 60ms = 30ms.
  // Target present delta from presentation offset 0 = (4 + 1) * 8ms = 40ms.
  // Since max present delta (30ms) < target present delta (40ms), the target is
  // capped at 30ms. Largest deadline present delta <= 30ms is 24ms (index 1).
  // Should select index 1.
  EXPECT_EQ(1u, SelectDeadline(decider, deadlines, k120HzVsyncInterval,
                               k120HzAllowedBuffers, frame_time,
                               frame_time - base::Milliseconds(60),
                               /*is_handling_interaction=*/false));
}

TEST_F(AndroidFrameDeadlineDeciderTest,
       LatencyCapping_FutureInputTimestamp_ClampedToZero) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      features::kUseAndroidCustomFrameDeadlines,
      {{"presentation_offset", "0"}});

  FrameDeadlineDecider decider(false);

  // Setup deadlines.
  // OS preferred = index 0 (present = 16ms).
  // Custom target = index 3 (present = 120ms) because we pass
  // max_pending_swaps = 14, targeting (14+1)*8ms = 120ms presentation delta.
  auto deadlines = CreatePossibleDeadlines(
      0,
      {PossibleDeadline(1, base::Milliseconds(8), base::Milliseconds(16)),
       PossibleDeadline(2, base::Milliseconds(72), base::Milliseconds(80)),
       PossibleDeadline(3, base::Milliseconds(88), base::Milliseconds(96)),
       PossibleDeadline(4, base::Milliseconds(112), base::Milliseconds(120))});

  base::TimeTicks frame_time = base::TimeTicks::Now();
  // Input timestamp is 40ms in the FUTURE.
  // If clamped to 0:
  //   input_delta = 0
  //   latency_cap = 90ms (for 8ms vsync)
  //   max_present_delta = 90ms - 0 = 90ms
  //   target present delta (120ms) is capped at 90ms.
  //   Largest deadline <= 90ms is 80ms (index 1).
  //   Should select index 1.
  // If NOT clamped:
  //   input_delta = -40ms
  //   max_present_delta = 90ms - (-40ms) = 130ms
  //   target present delta (120ms) is NOT capped (120ms < 130ms).
  //   Should select index 3.
  EXPECT_EQ(1u, SelectDeadline(decider, deadlines, k120HzVsyncInterval,
                               15,  // max_pending_swaps = 14 -> allowed
                                    // = 15 -> target = 15 * 8 = 120ms
                               frame_time, frame_time + base::Milliseconds(40),
                               /*is_handling_interaction=*/false));
}

class AndroidLowLatencyFrameDeadlineDeciderTest
    : public AndroidFrameDeadlineDeciderTest {
 protected:
  void SetUp() override {
    AndroidFrameDeadlineDeciderTest::SetUp();
    scoped_feature_list_.InitAndEnableFeatureWithParameters(
        features::kUseAndroidCustomFrameDeadlines,
        {{"enable_navigation_low_latency", "true"},
         {"presentation_offset", "0"}});
    tick_clock_.SetNowTicks(kFrameTime);
    decider_ = std::make_unique<FrameDeadlineDecider>(
        /*use_platform_preferred_deadlines=*/false);
    decider_->SetTickClockForTesting(&tick_clock_);
  }

  size_t SelectLowLatency(
      const PossibleDeadlines& deadlines,
      bool prefers_low_latency,
      base::TimeTicks frame_time = kFrameTime,
      bool is_handling_interaction = false,
      std::optional<bool> has_active_low_latency_surface = std::nullopt) {
    return SelectDeadline(*decider_, deadlines, k120HzVsyncInterval,
                          k120HzAllowedBuffers, frame_time, std::nullopt,
                          is_handling_interaction, prefers_low_latency,
                          has_active_low_latency_surface);
  }

  static constexpr base::TimeTicks kFrameTime =
      base::TimeTicks() + base::Milliseconds(1000);

  base::test::ScopedFeatureList scoped_feature_list_;
  base::SimpleTestTickClock tick_clock_;
  std::unique_ptr<FrameDeadlineDecider> decider_;
};

TEST_F(AndroidLowLatencyFrameDeadlineDeciderTest,
       SkipsSlotBelowMinLatchHeadroom) {
  base::HistogramTester histogram_tester;
  const auto deadlines = CreatePossibleDeadlines(
      2, {PossibleDeadline(1, base::Microseconds(1500), base::Milliseconds(8)),
          PossibleDeadline(2, base::Microseconds(1501), base::Milliseconds(16)),
          PossibleDeadline(3, base::Milliseconds(16), base::Milliseconds(24))});

  tick_clock_.SetNowTicks(kFrameTime + base::Microseconds(1));
  const size_t with_1us_past_frame_time =
      SelectLowLatency(deadlines, /*prefers_low_latency=*/true);
  decider_->OnDisplayInvisible();
  tick_clock_.SetNowTicks(kFrameTime);
  const size_t at_exact_headroom =
      SelectLowLatency(deadlines, /*prefers_low_latency=*/true);

  EXPECT_EQ(with_1us_past_frame_time, 1u);
  EXPECT_EQ(at_exact_headroom, 0u);
  histogram_tester.ExpectUniqueSample(
      "Viz.FrameDeadlineDecider.SelectionReason3",
      FrameDeadlineDecider::SelectionReason::kLowLatency, 2);
}

TEST_F(AndroidLowLatencyFrameDeadlineDeciderTest,
       ClampsExpiredSlotsToOsPreferredIndex) {
  const auto deadlines = CreatePossibleDeadlines(
      1, {PossibleDeadline(1, base::Milliseconds(6), base::Milliseconds(14)),
          PossibleDeadline(2, base::Milliseconds(14), base::Milliseconds(22)),
          PossibleDeadline(3, base::Milliseconds(22), base::Milliseconds(30))});

  tick_clock_.SetNowTicks(kFrameTime + base::Milliseconds(16));
  const size_t selected =
      SelectLowLatency(deadlines, /*prefers_low_latency=*/true);

  EXPECT_EQ(selected, 1u);
}

TEST_F(AndroidLowLatencyFrameDeadlineDeciderTest,
       AdvancesPastCollidingPriorLatchEvenOnLateDraw) {
  const base::TimeTicks t1 = kFrameTime + k120HzVsyncInterval;
  const auto early_prior = CreatePossibleDeadlines(
      0, {PossibleDeadline(0, base::Milliseconds(23), base::Milliseconds(31))});
  const auto early_deadlines = CreatePossibleDeadlines(
      1, {PossibleDeadline(1, base::Milliseconds(6), base::Milliseconds(14)),
          PossibleDeadline(2, base::Milliseconds(15), base::Milliseconds(23)),
          PossibleDeadline(3, base::Milliseconds(23), base::Milliseconds(31))});
  const auto late_prior = CreatePossibleDeadlines(
      0, {PossibleDeadline(0, base::Milliseconds(22), base::Milliseconds(30))});
  const auto late_deadlines = CreatePossibleDeadlines(
      1, {PossibleDeadline(1, base::Milliseconds(6), base::Milliseconds(14)),
          PossibleDeadline(2, base::Milliseconds(14), base::Milliseconds(22)),
          PossibleDeadline(3, base::Milliseconds(22), base::Milliseconds(30)),
          PossibleDeadline(4, base::Milliseconds(38), base::Milliseconds(46))});
  const auto all_colliding_prior = CreatePossibleDeadlines(
      0, {PossibleDeadline(0, base::Milliseconds(30), base::Milliseconds(38))});
  const auto all_colliding_deadlines = CreatePossibleDeadlines(
      1, {PossibleDeadline(1, base::Milliseconds(6), base::Milliseconds(14)),
          PossibleDeadline(2, base::Milliseconds(14), base::Milliseconds(22))});

  ASSERT_EQ(
      SelectLowLatency(early_prior, /*prefers_low_latency=*/false, kFrameTime),
      0u);
  tick_clock_.SetNowTicks(t1 + base::Milliseconds(2));
  const size_t early_selected =
      SelectLowLatency(early_deadlines, /*prefers_low_latency=*/true, t1);
  decider_->OnDisplayInvisible();
  ASSERT_EQ(
      SelectLowLatency(late_prior, /*prefers_low_latency=*/false, kFrameTime),
      0u);
  tick_clock_.SetNowTicks(t1 + base::Milliseconds(22));
  const size_t late_selected =
      SelectLowLatency(late_deadlines, /*prefers_low_latency=*/true, t1);
  decider_->OnDisplayInvisible();
  ASSERT_EQ(SelectLowLatency(all_colliding_prior, /*prefers_low_latency=*/false,
                             kFrameTime),
            0u);
  tick_clock_.SetNowTicks(t1 + base::Milliseconds(2));
  const size_t all_colliding_selected = SelectLowLatency(
      all_colliding_deadlines, /*prefers_low_latency=*/true, t1);

  EXPECT_EQ(early_selected, 2u);
  EXPECT_EQ(late_selected, 2u);
  EXPECT_EQ(all_colliding_selected, 1u);
}

TEST_F(AndroidLowLatencyFrameDeadlineDeciderTest,
       MinSupportedVsyncTightensCollisionTolerance) {
  constexpr base::TimeDelta k60HzVsyncInterval = base::Milliseconds(16);
  const base::TimeTicks t1 = kFrameTime + k60HzVsyncInterval;
  FrameDeadlineDecider decider_120hz_panel(
      /*use_platform_preferred_deadlines=*/false);
  decider_120hz_panel.NotifyMinSupportedVsyncInterval(k120HzVsyncInterval);
  decider_120hz_panel.SetTickClockForTesting(&tick_clock_);
  const auto prior_deadlines = CreatePossibleDeadlines(
      0, {PossibleDeadline(0, base::Milliseconds(18), base::Milliseconds(34))});
  const auto deadlines = CreatePossibleDeadlines(
      1, {PossibleDeadline(1, base::Milliseconds(8), base::Milliseconds(16)),
          PossibleDeadline(2, base::Milliseconds(24), base::Milliseconds(32))});
  ASSERT_EQ(SelectDeadline(*decider_, prior_deadlines, k60HzVsyncInterval,
                           /*max_allowed_buffers=*/3, kFrameTime, std::nullopt,
                           /*is_handling_interaction=*/false),
            0u);
  ASSERT_EQ(
      SelectDeadline(decider_120hz_panel, prior_deadlines, k60HzVsyncInterval,
                     /*max_allowed_buffers=*/3, kFrameTime, std::nullopt,
                     /*is_handling_interaction=*/false),
      0u);
  tick_clock_.SetNowTicks(t1);

  const size_t selected_60hz = SelectDeadline(
      *decider_, deadlines, k60HzVsyncInterval, /*max_allowed_buffers=*/3, t1,
      std::nullopt, /*is_handling_interaction=*/false,
      /*prefers_low_latency=*/true);
  const size_t selected_120hz =
      SelectDeadline(decider_120hz_panel, deadlines, k60HzVsyncInterval,
                     /*max_allowed_buffers=*/3, t1, std::nullopt,
                     /*is_handling_interaction=*/false,
                     /*prefers_low_latency=*/true);

  EXPECT_EQ(selected_60hz, 1u);
  EXPECT_EQ(selected_120hz, 0u);
}

TEST_F(AndroidLowLatencyFrameDeadlineDeciderTest,
       HysteresisHoldsTwoDrawsThenExitsOnThird) {
  const auto deadlines = CreatePossibleDeadlines(
      1, {PossibleDeadline(1, base::Milliseconds(6), base::Milliseconds(14)),
          PossibleDeadline(2, base::Milliseconds(14), base::Milliseconds(22)),
          PossibleDeadline(3, base::Milliseconds(22), base::Milliseconds(30))});
  tick_clock_.SetNowTicks(kFrameTime + base::Milliseconds(2));
  ASSERT_EQ(SelectLowLatency(deadlines, /*prefers_low_latency=*/true), 0u);
  const base::TimeTicks t1 = kFrameTime + k120HzVsyncInterval;
  const base::TimeTicks t2 = t1 + k120HzVsyncInterval;
  const base::TimeTicks t3 = t2 + k120HzVsyncInterval;

  tick_clock_.SetNowTicks(t1 + base::Milliseconds(2));
  const FrameDeadlineDecider::QueryResult draw1 = decider_->QueryDeadline(
      deadlines, k120HzVsyncInterval, k120HzAllowedBuffers, t1, std::nullopt,
      /*is_handling_interaction=*/false, /*prefers_low_latency=*/false,
      /*has_active_low_latency_surface=*/false);
  decider_->CommitDeadline(deadlines, k120HzVsyncInterval, k120HzAllowedBuffers,
                           t1, /*is_handling_interaction=*/false, draw1,
                           /*prefers_low_latency=*/false,
                           /*has_active_low_latency_surface=*/false);
  tick_clock_.SetNowTicks(t2 + base::Milliseconds(2));
  const FrameDeadlineDecider::QueryResult draw2 = decider_->QueryDeadline(
      deadlines, k120HzVsyncInterval, k120HzAllowedBuffers, t2, std::nullopt,
      /*is_handling_interaction=*/false, /*prefers_low_latency=*/false,
      /*has_active_low_latency_surface=*/false);
  decider_->CommitDeadline(deadlines, k120HzVsyncInterval, k120HzAllowedBuffers,
                           t2, /*is_handling_interaction=*/false, draw2,
                           /*prefers_low_latency=*/false,
                           /*has_active_low_latency_surface=*/false);
  tick_clock_.SetNowTicks(t3 + base::Milliseconds(2));
  const FrameDeadlineDecider::QueryResult draw3 = decider_->QueryDeadline(
      deadlines, k120HzVsyncInterval, k120HzAllowedBuffers, t3, std::nullopt,
      /*is_handling_interaction=*/false, /*prefers_low_latency=*/false,
      /*has_active_low_latency_surface=*/false);

  EXPECT_TRUE(draw1.is_low_latency_selection());
  EXPECT_EQ(draw1.deadline_index, 0u);
  EXPECT_TRUE(draw2.is_low_latency_selection());
  EXPECT_EQ(draw2.deadline_index, 0u);
  EXPECT_FALSE(draw3.is_low_latency_selection());
  EXPECT_EQ(draw3.deadline_index, 2u);
  EXPECT_EQ(draw3.reason,
            FrameDeadlineDecider::SelectionReason::kChromePreferredNewSequence);
}

TEST_F(AndroidLowLatencyFrameDeadlineDeciderTest,
       HysteresisResetsOnDisplayInvisibleAndIdleGap) {
  FrameDeadlineDecider decider_idle(
      /*use_platform_preferred_deadlines=*/false);
  decider_idle.SetTickClockForTesting(&tick_clock_);
  const auto deadlines = CreatePossibleDeadlines(
      1, {PossibleDeadline(1, base::Milliseconds(6), base::Milliseconds(14)),
          PossibleDeadline(2, base::Milliseconds(14), base::Milliseconds(22)),
          PossibleDeadline(3, base::Milliseconds(30), base::Milliseconds(38))});
  tick_clock_.SetNowTicks(kFrameTime + base::Milliseconds(2));
  ASSERT_EQ(SelectLowLatency(deadlines, /*prefers_low_latency=*/true), 0u);
  ASSERT_EQ(SelectDeadline(decider_idle, deadlines, k120HzVsyncInterval,
                           k120HzAllowedBuffers, kFrameTime, std::nullopt,
                           /*is_handling_interaction=*/false,
                           /*prefers_low_latency=*/true),
            0u);

  decider_->OnDisplayInvisible();
  const FrameDeadlineDecider::QueryResult after_invisible =
      decider_->QueryDeadline(deadlines, k120HzVsyncInterval,
                              k120HzAllowedBuffers,
                              kFrameTime + k120HzVsyncInterval, std::nullopt,
                              /*is_handling_interaction=*/false,
                              /*prefers_low_latency=*/false,
                              /*has_active_low_latency_surface=*/false);
  const FrameDeadlineDecider::QueryResult after_idle =
      decider_idle.QueryDeadline(
          deadlines, k120HzVsyncInterval, k120HzAllowedBuffers,
          kFrameTime + base::Milliseconds(51), std::nullopt,
          /*is_handling_interaction=*/false,
          /*prefers_low_latency=*/false,
          /*has_active_low_latency_surface=*/false);

  EXPECT_FALSE(after_invisible.is_low_latency_selection());
  EXPECT_FALSE(after_idle.is_low_latency_selection());
}

TEST_F(AndroidLowLatencyFrameDeadlineDeciderTest,
       InteractionOverridesAndDisablesLowLatency) {
  base::HistogramTester histogram_tester;
  const auto deadlines = CreatePossibleDeadlines(
      1, {PossibleDeadline(1, base::Milliseconds(6), base::Milliseconds(14)),
          PossibleDeadline(2, base::Milliseconds(14), base::Milliseconds(22)),
          PossibleDeadline(3, base::Milliseconds(30), base::Milliseconds(38))});

  tick_clock_.SetNowTicks(kFrameTime + base::Milliseconds(2));
  const FrameDeadlineDecider::QueryResult result = decider_->QueryDeadline(
      deadlines, k120HzVsyncInterval, k120HzAllowedBuffers, kFrameTime,
      std::nullopt, /*is_handling_interaction=*/true,
      /*prefers_low_latency=*/true, /*has_active_low_latency_surface=*/true);
  decider_->CommitDeadline(deadlines, k120HzVsyncInterval, k120HzAllowedBuffers,
                           kFrameTime, /*is_handling_interaction=*/true, result,
                           /*prefers_low_latency=*/true,
                           /*has_active_low_latency_surface=*/true);

  EXPECT_FALSE(result.is_low_latency_selection());
  EXPECT_EQ(result.deadline_index, 2u);
  histogram_tester.ExpectUniqueSample(
      "Viz.FrameDeadlineDecider.SelectionReason3",
      FrameDeadlineDecider::SelectionReason::kChromePreferredNewSequence, 1);
}

TEST_F(AndroidLowLatencyFrameDeadlineDeciderTest,
       QueryResultHoldDrawsAcrossDirectHoldAndDisabled) {
  const auto deadlines = CreatePossibleDeadlines(
      1, {PossibleDeadline(1, base::Milliseconds(6), base::Milliseconds(14)),
          PossibleDeadline(2, base::Milliseconds(14), base::Milliseconds(22)),
          PossibleDeadline(3, base::Milliseconds(30), base::Milliseconds(38))});
  const base::TimeTicks t1 = kFrameTime + k120HzVsyncInterval;

  tick_clock_.SetNowTicks(kFrameTime + base::Milliseconds(2));
  const FrameDeadlineDecider::QueryResult direct_result =
      decider_->QueryDeadline(deadlines, k120HzVsyncInterval,
                              k120HzAllowedBuffers, kFrameTime, std::nullopt,
                              /*is_handling_interaction=*/false,
                              /*prefers_low_latency=*/true,
                              /*has_active_low_latency_surface=*/true);
  decider_->CommitDeadline(deadlines, k120HzVsyncInterval, k120HzAllowedBuffers,
                           kFrameTime, /*is_handling_interaction=*/false,
                           direct_result, /*prefers_low_latency=*/true,
                           /*has_active_low_latency_surface=*/true);
  tick_clock_.SetNowTicks(t1 + base::Milliseconds(2));
  const FrameDeadlineDecider::QueryResult hold_result = decider_->QueryDeadline(
      deadlines, k120HzVsyncInterval, k120HzAllowedBuffers, t1, std::nullopt,
      /*is_handling_interaction=*/false, /*prefers_low_latency=*/false,
      /*has_active_low_latency_surface=*/false);
  base::test::ScopedFeatureList disabled_feature;
  disabled_feature.InitAndEnableFeatureWithParameters(
      features::kUseAndroidCustomFrameDeadlines,
      {{"enable_navigation_low_latency", "false"}});
  FrameDeadlineDecider disabled_decider(
      /*use_platform_preferred_deadlines=*/false);
  disabled_decider.SetTickClockForTesting(&tick_clock_);
  tick_clock_.SetNowTicks(kFrameTime + base::Milliseconds(2));
  const FrameDeadlineDecider::QueryResult disabled_result =
      disabled_decider.QueryDeadline(deadlines, k120HzVsyncInterval,
                                     k120HzAllowedBuffers, kFrameTime,
                                     std::nullopt,
                                     /*is_handling_interaction=*/false,
                                     /*prefers_low_latency=*/true,
                                     /*has_active_low_latency_surface=*/true);

  EXPECT_EQ(direct_result.low_latency_hold_draws, 0);
  EXPECT_TRUE(direct_result.is_low_latency_selection());
  EXPECT_EQ(direct_result.reason,
            FrameDeadlineDecider::SelectionReason::kLowLatency);
  EXPECT_EQ(hold_result.low_latency_hold_draws, 1);
  EXPECT_TRUE(hold_result.is_low_latency_selection());
  EXPECT_EQ(hold_result.reason,
            FrameDeadlineDecider::SelectionReason::kLowLatency);
  EXPECT_EQ(disabled_result.low_latency_hold_draws, std::nullopt);
  EXPECT_FALSE(disabled_result.is_low_latency_selection());
  EXPECT_EQ(disabled_result.reason,
            FrameDeadlineDecider::SelectionReason::kChromePreferredNewSequence);
}

TEST_F(AndroidLowLatencyFrameDeadlineDeciderTest,
       LowLatencyDropsBackToEarliestSlotAfterCollidingEntry) {
  const auto deadlines = CreatePossibleDeadlines(
      1, {PossibleDeadline(1, base::Milliseconds(6), base::Milliseconds(14)),
          PossibleDeadline(2, base::Milliseconds(14), base::Milliseconds(22)),
          PossibleDeadline(3, base::Milliseconds(22), base::Milliseconds(30)),
          PossibleDeadline(4, base::Milliseconds(30), base::Milliseconds(38))});
  ASSERT_EQ(
      SelectLowLatency(deadlines, /*prefers_low_latency=*/false, kFrameTime),
      3u);
  // Enter low-latency 1 VSync after the buffered frame (target latch T+30ms) so
  // slots 0..2 collide; after a 32ms pause (still inside the 50ms sequence
  // window), slot 0 clears the queued latch and should be selected immediately.
  const base::TimeTicks t1 = kFrameTime + k120HzVsyncInterval;
  const base::TimeTicks t2 = t1 + k120HzVsyncInterval;
  const base::TimeTicks t6 = kFrameTime + 6 * k120HzVsyncInterval;
  const base::TimeTicks t7 = t6 + k120HzVsyncInterval;
  const base::TimeTicks t8 = t7 + k120HzVsyncInterval;
  const base::TimeTicks t9 = t8 + k120HzVsyncInterval;

  tick_clock_.SetNowTicks(t1 + base::Milliseconds(2));
  const FrameDeadlineDecider::QueryResult entry = decider_->QueryDeadline(
      deadlines, k120HzVsyncInterval, k120HzAllowedBuffers, t1, std::nullopt,
      /*is_handling_interaction=*/false, /*prefers_low_latency=*/true,
      /*has_active_low_latency_surface=*/true);
  decider_->CommitDeadline(deadlines, k120HzVsyncInterval, k120HzAllowedBuffers,
                           t1, /*is_handling_interaction=*/false, entry,
                           /*prefers_low_latency=*/true,
                           /*has_active_low_latency_surface=*/true);
  tick_clock_.SetNowTicks(t2 + base::Milliseconds(2));
  const FrameDeadlineDecider::QueryResult colliding_ongoing =
      decider_->QueryDeadline(deadlines, k120HzVsyncInterval,
                              k120HzAllowedBuffers, t2, std::nullopt,
                              /*is_handling_interaction=*/false,
                              /*prefers_low_latency=*/true,
                              /*has_active_low_latency_surface=*/true);
  decider_->CommitDeadline(deadlines, k120HzVsyncInterval, k120HzAllowedBuffers,
                           t2, /*is_handling_interaction=*/false,
                           colliding_ongoing, /*prefers_low_latency=*/true,
                           /*has_active_low_latency_surface=*/true);
  tick_clock_.SetNowTicks(t6 + base::Milliseconds(2));
  const FrameDeadlineDecider::QueryResult recovered = decider_->QueryDeadline(
      deadlines, k120HzVsyncInterval, k120HzAllowedBuffers, t6, std::nullopt,
      /*is_handling_interaction=*/false, /*prefers_low_latency=*/true,
      /*has_active_low_latency_surface=*/true);
  decider_->CommitDeadline(deadlines, k120HzVsyncInterval, k120HzAllowedBuffers,
                           t6, /*is_handling_interaction=*/false, recovered,
                           /*prefers_low_latency=*/true,
                           /*has_active_low_latency_surface=*/true);
  tick_clock_.SetNowTicks(t7 + base::Milliseconds(2));
  ASSERT_EQ(SelectLowLatency(deadlines, /*prefers_low_latency=*/false, t7), 0u);
  tick_clock_.SetNowTicks(t8 + base::Milliseconds(2));
  ASSERT_EQ(SelectLowLatency(deadlines, /*prefers_low_latency=*/false, t8), 0u);
  tick_clock_.SetNowTicks(t9 + base::Milliseconds(2));
  const FrameDeadlineDecider::QueryResult exit_result = decider_->QueryDeadline(
      deadlines, k120HzVsyncInterval, k120HzAllowedBuffers, t9, std::nullopt,
      /*is_handling_interaction=*/false, /*prefers_low_latency=*/false,
      /*has_active_low_latency_surface=*/false);

  EXPECT_EQ(entry.deadline_index, 3u);
  EXPECT_EQ(entry.reason, FrameDeadlineDecider::SelectionReason::kLowLatency);
  EXPECT_TRUE(entry.is_low_latency_selection());
  EXPECT_EQ(colliding_ongoing.deadline_index, 3u);
  EXPECT_EQ(colliding_ongoing.reason,
            FrameDeadlineDecider::SelectionReason::kLowLatency);
  EXPECT_TRUE(colliding_ongoing.is_low_latency_selection());
  EXPECT_EQ(recovered.deadline_index, 0u);
  EXPECT_EQ(recovered.reason,
            FrameDeadlineDecider::SelectionReason::kLowLatency);
  EXPECT_TRUE(recovered.is_low_latency_selection());
  EXPECT_EQ(exit_result.deadline_index, 3u);
  EXPECT_EQ(exit_result.reason,
            FrameDeadlineDecider::SelectionReason::kChromePreferredNewSequence);
  EXPECT_FALSE(exit_result.is_low_latency_selection());
}

TEST_F(AndroidLowLatencyFrameDeadlineDeciderTest,
       LowLatencyCapExpiresAndStaysCappedUntilClientClears) {
  const auto deadlines = CreatePossibleDeadlines(
      1, {PossibleDeadline(1, base::Milliseconds(6), base::Milliseconds(14)),
          PossibleDeadline(2, base::Milliseconds(14), base::Milliseconds(22)),
          PossibleDeadline(3, base::Milliseconds(30), base::Milliseconds(38))});
  const base::TimeTicks before_cap =
      kFrameTime + kAndroidCustomFrameDeadlineNavigationMaxHoldDuration -
      k120HzVsyncInterval;
  const base::TimeTicks at_cap =
      kFrameTime + kAndroidCustomFrameDeadlineNavigationMaxHoldDuration;
  const base::TimeTicks after_cap = at_cap + k120HzVsyncInterval;
  const base::TimeTicks after_idle_while_capped = after_cap + base::Seconds(5);
  const base::TimeTicks clear_time =
      after_idle_while_capped + k120HzVsyncInterval;
  const base::TimeTicks rearm_time = clear_time + 5 * k120HzVsyncInterval;

  // Step within the 3s cap idle-reset threshold so the cap window stays live
  // continuously until it expires at 10s.
  for (base::TimeDelta elapsed; elapsed < base::Seconds(9);
       elapsed += base::Seconds(2)) {
    const base::TimeTicks t = kFrameTime + elapsed;
    tick_clock_.SetNowTicks(t + base::Milliseconds(2));
    ASSERT_EQ(SelectLowLatency(deadlines, /*prefers_low_latency=*/true, t), 0u);
  }
  tick_clock_.SetNowTicks(before_cap + base::Milliseconds(2));
  const size_t before_cap_idx =
      SelectLowLatency(deadlines, /*prefers_low_latency=*/true, before_cap);
  tick_clock_.SetNowTicks(at_cap + base::Milliseconds(2));
  const FrameDeadlineDecider::QueryResult at_cap_result =
      decider_->QueryDeadline(deadlines, k120HzVsyncInterval,
                              k120HzAllowedBuffers, at_cap, std::nullopt,
                              /*is_handling_interaction=*/false,
                              /*prefers_low_latency=*/true,
                              /*has_active_low_latency_surface=*/true);
  decider_->CommitDeadline(deadlines, k120HzVsyncInterval, k120HzAllowedBuffers,
                           at_cap, /*is_handling_interaction=*/false,
                           at_cap_result, /*prefers_low_latency=*/true,
                           /*has_active_low_latency_surface=*/true);
  tick_clock_.SetNowTicks(after_cap + base::Milliseconds(2));
  const FrameDeadlineDecider::QueryResult still_capped_result =
      decider_->QueryDeadline(deadlines, k120HzVsyncInterval,
                              k120HzAllowedBuffers, after_cap, std::nullopt,
                              /*is_handling_interaction=*/false,
                              /*prefers_low_latency=*/true,
                              /*has_active_low_latency_surface=*/true);
  decider_->CommitDeadline(deadlines, k120HzVsyncInterval, k120HzAllowedBuffers,
                           after_cap, /*is_handling_interaction=*/false,
                           still_capped_result, /*prefers_low_latency=*/true,
                           /*has_active_low_latency_surface=*/true);
  tick_clock_.SetNowTicks(after_idle_while_capped + base::Milliseconds(2));
  const FrameDeadlineDecider::QueryResult still_capped_after_idle =
      decider_->QueryDeadline(deadlines, k120HzVsyncInterval,
                              k120HzAllowedBuffers, after_idle_while_capped,
                              std::nullopt, /*is_handling_interaction=*/false,
                              /*prefers_low_latency=*/true,
                              /*has_active_low_latency_surface=*/true);
  tick_clock_.SetNowTicks(clear_time + base::Milliseconds(2));
  ASSERT_EQ(
      SelectLowLatency(deadlines, /*prefers_low_latency=*/false, clear_time),
      2u);
  tick_clock_.SetNowTicks(rearm_time + base::Milliseconds(2));
  const size_t rearmed_idx =
      SelectLowLatency(deadlines, /*prefers_low_latency=*/true, rearm_time);

  EXPECT_EQ(before_cap_idx, 0u);
  EXPECT_FALSE(at_cap_result.is_low_latency_selection());
  EXPECT_EQ(at_cap_result.deadline_index, 2u);
  EXPECT_FALSE(still_capped_result.is_low_latency_selection());
  EXPECT_EQ(still_capped_result.deadline_index, 2u);
  EXPECT_FALSE(still_capped_after_idle.is_low_latency_selection());
  EXPECT_EQ(still_capped_after_idle.deadline_index, 2u);
  EXPECT_EQ(rearmed_idx, 0u);
}

TEST_F(AndroidLowLatencyFrameDeadlineDeciderTest,
       UnrelatedSurfaceDrawDoesNotResetTrippedLowLatencyCap) {
  const auto deadlines = CreatePossibleDeadlines(
      1, {PossibleDeadline(1, base::Milliseconds(6), base::Milliseconds(14)),
          PossibleDeadline(2, base::Milliseconds(14), base::Milliseconds(22)),
          PossibleDeadline(3, base::Milliseconds(30), base::Milliseconds(38))});
  for (base::TimeDelta elapsed;
       elapsed < kAndroidCustomFrameDeadlineNavigationMaxHoldDuration;
       elapsed += base::Seconds(2)) {
    const base::TimeTicks t = kFrameTime + elapsed;
    tick_clock_.SetNowTicks(t + base::Milliseconds(2));
    ASSERT_EQ(SelectLowLatency(deadlines, /*prefers_low_latency=*/true, t), 0u);
  }
  const base::TimeTicks at_cap =
      kFrameTime + kAndroidCustomFrameDeadlineNavigationMaxHoldDuration;
  const base::TimeTicks unrelated_draw_time = at_cap + k120HzVsyncInterval;
  const base::TimeTicks stuck_client_draw_time =
      unrelated_draw_time + 5 * k120HzVsyncInterval;
  const base::TimeTicks all_cleared_time =
      stuck_client_draw_time + 5 * k120HzVsyncInterval;
  const base::TimeTicks rearm_time = all_cleared_time + 5 * k120HzVsyncInterval;

  auto query_and_commit = [&](base::TimeTicks frame_time,
                              bool prefers_low_latency,
                              bool has_active_low_latency_surface) {
    tick_clock_.SetNowTicks(frame_time + base::Milliseconds(2));
    const FrameDeadlineDecider::QueryResult result = decider_->QueryDeadline(
        deadlines, k120HzVsyncInterval, k120HzAllowedBuffers, frame_time,
        std::nullopt, /*is_handling_interaction=*/false, prefers_low_latency,
        has_active_low_latency_surface);
    decider_->CommitDeadline(
        deadlines, k120HzVsyncInterval, k120HzAllowedBuffers, frame_time,
        /*is_handling_interaction=*/false, result, prefers_low_latency,
        has_active_low_latency_surface);
    return result;
  };
  const FrameDeadlineDecider::QueryResult at_cap_result =
      query_and_commit(at_cap, /*prefers_low_latency=*/true,
                       /*has_active_low_latency_surface=*/true);
  const FrameDeadlineDecider::QueryResult unrelated_draw_result =
      query_and_commit(unrelated_draw_time, /*prefers_low_latency=*/false,
                       /*has_active_low_latency_surface=*/true);
  const FrameDeadlineDecider::QueryResult stuck_client_result =
      query_and_commit(stuck_client_draw_time, /*prefers_low_latency=*/true,
                       /*has_active_low_latency_surface=*/true);
  const FrameDeadlineDecider::QueryResult all_cleared_result =
      query_and_commit(all_cleared_time, /*prefers_low_latency=*/false,
                       /*has_active_low_latency_surface=*/false);
  const FrameDeadlineDecider::QueryResult rearmed_result =
      query_and_commit(rearm_time, /*prefers_low_latency=*/true,
                       /*has_active_low_latency_surface=*/true);

  EXPECT_FALSE(at_cap_result.is_low_latency_selection());
  EXPECT_EQ(at_cap_result.deadline_index, 2u);
  EXPECT_FALSE(unrelated_draw_result.is_low_latency_selection());
  EXPECT_EQ(unrelated_draw_result.deadline_index, 2u);
  EXPECT_FALSE(stuck_client_result.is_low_latency_selection());
  EXPECT_EQ(stuck_client_result.deadline_index, 2u);
  EXPECT_FALSE(all_cleared_result.is_low_latency_selection());
  EXPECT_EQ(all_cleared_result.deadline_index, 2u);
  EXPECT_TRUE(rearmed_result.is_low_latency_selection());
  EXPECT_EQ(rearmed_result.deadline_index, 0u);
}

TEST_F(AndroidLowLatencyFrameDeadlineDeciderTest,
       LowLatencyCapResetsAfterIdleGapBetweenLoads) {
  const auto deadlines = CreatePossibleDeadlines(
      1, {PossibleDeadline(1, base::Milliseconds(6), base::Milliseconds(14)),
          PossibleDeadline(2, base::Milliseconds(14), base::Milliseconds(22)),
          PossibleDeadline(3, base::Milliseconds(30), base::Milliseconds(38))});
  const base::TimeTicks second_load_start =
      kFrameTime + kAndroidCustomFrameDeadlineNavigationMaxHoldDuration +
      base::Seconds(2);
  const base::TimeTicks second_load_next =
      second_load_start + k120HzVsyncInterval;

  tick_clock_.SetNowTicks(kFrameTime + base::Milliseconds(2));
  ASSERT_EQ(SelectLowLatency(deadlines, /*prefers_low_latency=*/true), 0u);
  // Display sits completely idle past the 10s cap with no untagged frames
  // drawn between the two loads.
  tick_clock_.SetNowTicks(second_load_start + base::Milliseconds(2));
  const FrameDeadlineDecider::QueryResult second_load_first =
      decider_->QueryDeadline(deadlines, k120HzVsyncInterval,
                              k120HzAllowedBuffers, second_load_start,
                              std::nullopt, /*is_handling_interaction=*/false,
                              /*prefers_low_latency=*/true,
                              /*has_active_low_latency_surface=*/true);
  decider_->CommitDeadline(deadlines, k120HzVsyncInterval, k120HzAllowedBuffers,
                           second_load_start, /*is_handling_interaction=*/false,
                           second_load_first, /*prefers_low_latency=*/true,
                           /*has_active_low_latency_surface=*/true);
  tick_clock_.SetNowTicks(second_load_next + base::Milliseconds(2));
  const size_t second_load_second_idx = SelectLowLatency(
      deadlines, /*prefers_low_latency=*/true, second_load_next);

  EXPECT_TRUE(second_load_first.is_low_latency_selection());
  EXPECT_EQ(second_load_first.deadline_index, 0u);
  EXPECT_EQ(second_load_second_idx, 0u);
}

TEST_F(AndroidLowLatencyFrameDeadlineDeciderTest,
       LowLatencyCapResetsAfterIdleGapEvenWhenNextFrameIsInteractive) {
  const auto deadlines = CreatePossibleDeadlines(
      1, {PossibleDeadline(1, base::Milliseconds(6), base::Milliseconds(14)),
          PossibleDeadline(2, base::Milliseconds(14), base::Milliseconds(22)),
          PossibleDeadline(3, base::Milliseconds(30), base::Milliseconds(38))});
  const base::TimeTicks interactive_frame_time =
      kFrameTime + kAndroidCustomFrameDeadlineNavigationMaxHoldDuration +
      base::Seconds(2);
  // Advance past the buffered interactive draw's 30ms latch slot (+ tolerance)
  // while staying well inside the 3s cap idle-reset threshold.
  const base::TimeTicks next_load_frame_time =
      interactive_frame_time + 5 * k120HzVsyncInterval;

  tick_clock_.SetNowTicks(kFrameTime + base::Milliseconds(2));
  ASSERT_EQ(SelectLowLatency(deadlines, /*prefers_low_latency=*/true), 0u);
  // After an untripped >3s display-idle gap, an interactive low-latency frame
  // resets the stale cap window even though interaction takes priority.
  tick_clock_.SetNowTicks(interactive_frame_time + base::Milliseconds(2));
  const FrameDeadlineDecider::QueryResult interactive_result =
      decider_->QueryDeadline(deadlines, k120HzVsyncInterval,
                              k120HzAllowedBuffers, interactive_frame_time,
                              std::nullopt, /*is_handling_interaction=*/true,
                              /*prefers_low_latency=*/true,
                              /*has_active_low_latency_surface=*/true);
  decider_->CommitDeadline(deadlines, k120HzVsyncInterval, k120HzAllowedBuffers,
                           interactive_frame_time,
                           /*is_handling_interaction=*/true, interactive_result,
                           /*prefers_low_latency=*/true,
                           /*has_active_low_latency_surface=*/true);
  tick_clock_.SetNowTicks(next_load_frame_time + base::Milliseconds(2));
  const FrameDeadlineDecider::QueryResult next_load_result =
      decider_->QueryDeadline(deadlines, k120HzVsyncInterval,
                              k120HzAllowedBuffers, next_load_frame_time,
                              std::nullopt, /*is_handling_interaction=*/false,
                              /*prefers_low_latency=*/true,
                              /*has_active_low_latency_surface=*/true);

  EXPECT_FALSE(interactive_result.is_low_latency_selection());
  EXPECT_TRUE(next_load_result.is_low_latency_selection());
  EXPECT_EQ(next_load_result.deadline_index, 0u);
}

TEST_F(
    AndroidLowLatencyFrameDeadlineDeciderTest,
    LateLowLatencyDrawStaysClampedToOsPreferredWithSelectFutureFrameDeadline) {
  base::test::ScopedFeatureList future_deadline_feature;
  future_deadline_feature.InitAndEnableFeature(
      features::kSelectFutureFrameDeadline);
  const auto deadlines = CreatePossibleDeadlines(
      1, {PossibleDeadline(1, base::Milliseconds(6), base::Milliseconds(14)),
          PossibleDeadline(2, base::Milliseconds(14), base::Milliseconds(22)),
          PossibleDeadline(3, base::Milliseconds(30), base::Milliseconds(38))});

  tick_clock_.SetNowTicks(kFrameTime + base::Milliseconds(14));
  const FrameDeadlineDecider::QueryResult result = decider_->QueryDeadline(
      deadlines, k120HzVsyncInterval, k120HzAllowedBuffers, kFrameTime,
      std::nullopt, /*is_handling_interaction=*/false,
      /*prefers_low_latency=*/true, /*has_active_low_latency_surface=*/true);

  EXPECT_TRUE(result.is_low_latency_selection());
  EXPECT_EQ(result.deadline_index, 1u);
  EXPECT_EQ(result.unadjusted_deadline_index, std::nullopt);
}

TEST_F(AndroidLowLatencyFrameDeadlineDeciderTest,
       RootOnlyLowLatencyCapResetsAfterIdleGap) {
  const auto deadlines = CreatePossibleDeadlines(
      1, {PossibleDeadline(1, base::Milliseconds(6), base::Milliseconds(14)),
          PossibleDeadline(2, base::Milliseconds(14), base::Milliseconds(22)),
          PossibleDeadline(3, base::Milliseconds(30), base::Milliseconds(38))});
  for (base::TimeDelta elapsed;
       elapsed < kAndroidCustomFrameDeadlineNavigationMaxHoldDuration;
       elapsed += base::Seconds(2)) {
    const base::TimeTicks t = kFrameTime + elapsed;
    tick_clock_.SetNowTicks(t + base::Milliseconds(2));
    ASSERT_EQ(SelectLowLatency(deadlines, /*prefers_low_latency=*/true, t,
                               /*is_handling_interaction=*/false,
                               /*has_active_low_latency_surface=*/false),
              0u);
  }
  const base::TimeTicks at_cap =
      kFrameTime + kAndroidCustomFrameDeadlineNavigationMaxHoldDuration;
  const base::TimeTicks short_gap_root = at_cap + 5 * k120HzVsyncInterval;
  const base::TimeTicks after_idle_root = short_gap_root + base::Seconds(4);

  auto query_and_commit_root = [&](base::TimeTicks frame_time) {
    tick_clock_.SetNowTicks(frame_time + base::Milliseconds(2));
    const FrameDeadlineDecider::QueryResult result = decider_->QueryDeadline(
        deadlines, k120HzVsyncInterval, k120HzAllowedBuffers, frame_time,
        std::nullopt, /*is_handling_interaction=*/false,
        /*prefers_low_latency=*/true,
        /*has_active_low_latency_surface=*/false);
    decider_->CommitDeadline(deadlines, k120HzVsyncInterval,
                             k120HzAllowedBuffers, frame_time,
                             /*is_handling_interaction=*/false, result,
                             /*prefers_low_latency=*/true,
                             /*has_active_low_latency_surface=*/false);
    return result;
  };
  const FrameDeadlineDecider::QueryResult at_cap_result =
      query_and_commit_root(at_cap);
  const FrameDeadlineDecider::QueryResult short_gap_result =
      query_and_commit_root(short_gap_root);
  const FrameDeadlineDecider::QueryResult after_idle_result =
      query_and_commit_root(after_idle_root);

  EXPECT_FALSE(at_cap_result.is_low_latency_selection());
  EXPECT_EQ(at_cap_result.deadline_index, 2u);
  EXPECT_FALSE(short_gap_result.is_low_latency_selection());
  EXPECT_EQ(short_gap_result.deadline_index, 2u);
  EXPECT_TRUE(after_idle_result.is_low_latency_selection());
  EXPECT_EQ(after_idle_result.deadline_index, 0u);
}

TEST_F(AndroidLowLatencyFrameDeadlineDeciderTest,
       TrippedActiveSurfaceCapResetsWhenSurfaceClearsOnRootDraw) {
  const auto deadlines = CreatePossibleDeadlines(
      1, {PossibleDeadline(1, base::Milliseconds(6), base::Milliseconds(14)),
          PossibleDeadline(2, base::Milliseconds(14), base::Milliseconds(22)),
          PossibleDeadline(3, base::Milliseconds(30), base::Milliseconds(38))});
  for (base::TimeDelta elapsed;
       elapsed < kAndroidCustomFrameDeadlineNavigationMaxHoldDuration;
       elapsed += base::Seconds(2)) {
    const base::TimeTicks t = kFrameTime + elapsed;
    tick_clock_.SetNowTicks(t + base::Milliseconds(2));
    ASSERT_EQ(SelectLowLatency(deadlines, /*prefers_low_latency=*/true, t), 0u);
  }
  const base::TimeTicks at_cap =
      kFrameTime + kAndroidCustomFrameDeadlineNavigationMaxHoldDuration;
  const base::TimeTicks root_after_clear = at_cap + 5 * k120HzVsyncInterval;

  tick_clock_.SetNowTicks(at_cap + base::Milliseconds(2));
  const FrameDeadlineDecider::QueryResult at_cap_result =
      decider_->QueryDeadline(deadlines, k120HzVsyncInterval,
                              k120HzAllowedBuffers, at_cap, std::nullopt,
                              /*is_handling_interaction=*/false,
                              /*prefers_low_latency=*/true,
                              /*has_active_low_latency_surface=*/true);
  decider_->CommitDeadline(deadlines, k120HzVsyncInterval, k120HzAllowedBuffers,
                           at_cap, /*is_handling_interaction=*/false,
                           at_cap_result, /*prefers_low_latency=*/true,
                           /*has_active_low_latency_surface=*/true);
  tick_clock_.SetNowTicks(root_after_clear + base::Milliseconds(2));
  const FrameDeadlineDecider::QueryResult after_clear_root =
      decider_->QueryDeadline(deadlines, k120HzVsyncInterval,
                              k120HzAllowedBuffers, root_after_clear,
                              std::nullopt, /*is_handling_interaction=*/false,
                              /*prefers_low_latency=*/true,
                              /*has_active_low_latency_surface=*/false);

  EXPECT_FALSE(at_cap_result.is_low_latency_selection());
  EXPECT_EQ(at_cap_result.deadline_index, 2u);
  EXPECT_TRUE(after_clear_root.is_low_latency_selection());
  EXPECT_EQ(after_clear_root.deadline_index, 0u);
}

TEST_F(AndroidLowLatencyFrameDeadlineDeciderTest,
       PreCapRootDrawsDoNotStarveSubsequentChildNavigation) {
  const auto deadlines = CreatePossibleDeadlines(
      1, {PossibleDeadline(1, base::Milliseconds(6), base::Milliseconds(14)),
          PossibleDeadline(2, base::Milliseconds(14), base::Milliseconds(22)),
          PossibleDeadline(3, base::Milliseconds(30), base::Milliseconds(38))});
  for (base::TimeDelta elapsed :
       {base::Seconds(0), base::Seconds(2), base::Seconds(4), base::Seconds(6),
        base::Seconds(8), base::Seconds(9)}) {
    const base::TimeTicks t = kFrameTime + elapsed;
    tick_clock_.SetNowTicks(t + base::Milliseconds(2));
    ASSERT_EQ(SelectLowLatency(deadlines, /*prefers_low_latency=*/true, t,
                               /*is_handling_interaction=*/false,
                               /*has_active_low_latency_surface=*/false),
              0u);
  }
  const base::TimeTicks child_start = kFrameTime + base::Milliseconds(9500);
  const base::TimeTicks past_root_cap = kFrameTime + base::Milliseconds(10500);
  const base::TimeTicks at_child_cap =
      child_start + kAndroidCustomFrameDeadlineNavigationMaxHoldDuration;

  auto query_and_commit_child = [&](base::TimeTicks frame_time) {
    tick_clock_.SetNowTicks(frame_time + base::Milliseconds(2));
    const FrameDeadlineDecider::QueryResult result = decider_->QueryDeadline(
        deadlines, k120HzVsyncInterval, k120HzAllowedBuffers, frame_time,
        std::nullopt, /*is_handling_interaction=*/false,
        /*prefers_low_latency=*/true,
        /*has_active_low_latency_surface=*/true);
    decider_->CommitDeadline(deadlines, k120HzVsyncInterval,
                             k120HzAllowedBuffers, frame_time,
                             /*is_handling_interaction=*/false, result,
                             /*prefers_low_latency=*/true,
                             /*has_active_low_latency_surface=*/true);
    return result;
  };
  const FrameDeadlineDecider::QueryResult child_start_result =
      query_and_commit_child(child_start);
  const FrameDeadlineDecider::QueryResult past_root_cap_result =
      query_and_commit_child(past_root_cap);
  for (base::TimeTicks t = past_root_cap + base::Seconds(2); t < at_child_cap;
       t += base::Seconds(2)) {
    ASSERT_TRUE(query_and_commit_child(t).is_low_latency_selection());
  }
  const FrameDeadlineDecider::QueryResult at_child_cap_result =
      query_and_commit_child(at_child_cap);

  EXPECT_TRUE(child_start_result.is_low_latency_selection());
  EXPECT_EQ(child_start_result.deadline_index, 0u);
  EXPECT_TRUE(past_root_cap_result.is_low_latency_selection());
  EXPECT_EQ(past_root_cap_result.deadline_index, 0u);
  EXPECT_FALSE(at_child_cap_result.is_low_latency_selection());
  EXPECT_EQ(at_child_cap_result.deadline_index, 2u);
}

TEST_F(AndroidLowLatencyFrameDeadlineDeciderTest,
       PreCapBriefChildDrawDoesNotDoubleRootCap) {
  const auto deadlines = CreatePossibleDeadlines(
      1, {PossibleDeadline(1, base::Milliseconds(6), base::Milliseconds(14)),
          PossibleDeadline(2, base::Milliseconds(14), base::Milliseconds(22)),
          PossibleDeadline(3, base::Milliseconds(30), base::Milliseconds(38))});
  tick_clock_.SetNowTicks(kFrameTime + base::Milliseconds(2));
  ASSERT_EQ(SelectLowLatency(deadlines, /*prefers_low_latency=*/true,
                             kFrameTime, /*is_handling_interaction=*/false,
                             /*has_active_low_latency_surface=*/true),
            0u);
  const base::TimeTicks root_start = kFrameTime + base::Milliseconds(500);
  for (base::TimeDelta elapsed;
       elapsed < kAndroidCustomFrameDeadlineNavigationMaxHoldDuration;
       elapsed += base::Seconds(2)) {
    const base::TimeTicks t = root_start + elapsed;
    tick_clock_.SetNowTicks(t + base::Milliseconds(2));
    ASSERT_EQ(SelectLowLatency(deadlines, /*prefers_low_latency=*/true, t,
                               /*is_handling_interaction=*/false,
                               /*has_active_low_latency_surface=*/false),
              0u);
  }
  const base::TimeTicks before_root_cap =
      root_start + kAndroidCustomFrameDeadlineNavigationMaxHoldDuration -
      base::Milliseconds(100);
  const base::TimeTicks at_root_cap =
      root_start + kAndroidCustomFrameDeadlineNavigationMaxHoldDuration;

  tick_clock_.SetNowTicks(before_root_cap + base::Milliseconds(2));
  const FrameDeadlineDecider::QueryResult before_root_cap_result =
      decider_->QueryDeadline(deadlines, k120HzVsyncInterval,
                              k120HzAllowedBuffers, before_root_cap,
                              std::nullopt, /*is_handling_interaction=*/false,
                              /*prefers_low_latency=*/true,
                              /*has_active_low_latency_surface=*/false);
  decider_->CommitDeadline(deadlines, k120HzVsyncInterval, k120HzAllowedBuffers,
                           before_root_cap, /*is_handling_interaction=*/false,
                           before_root_cap_result, /*prefers_low_latency=*/true,
                           /*has_active_low_latency_surface=*/false);
  tick_clock_.SetNowTicks(at_root_cap + base::Milliseconds(2));
  const FrameDeadlineDecider::QueryResult at_root_cap_result =
      decider_->QueryDeadline(deadlines, k120HzVsyncInterval,
                              k120HzAllowedBuffers, at_root_cap, std::nullopt,
                              /*is_handling_interaction=*/false,
                              /*prefers_low_latency=*/true,
                              /*has_active_low_latency_surface=*/false);

  EXPECT_TRUE(before_root_cap_result.is_low_latency_selection());
  EXPECT_EQ(before_root_cap_result.deadline_index, 0u);
  EXPECT_FALSE(at_root_cap_result.is_low_latency_selection());
  EXPECT_EQ(at_root_cap_result.deadline_index, 2u);
}

TEST_F(AndroidLowLatencyFrameDeadlineDeciderTest,
       PreCapInterveningRootDrawsDoNotStarveSecondChildNavigation) {
  const auto deadlines = CreatePossibleDeadlines(
      1, {PossibleDeadline(1, base::Milliseconds(6), base::Milliseconds(14)),
          PossibleDeadline(2, base::Milliseconds(14), base::Milliseconds(22)),
          PossibleDeadline(3, base::Milliseconds(30), base::Milliseconds(38))});
  tick_clock_.SetNowTicks(kFrameTime + base::Milliseconds(2));
  ASSERT_EQ(SelectLowLatency(deadlines, /*prefers_low_latency=*/true,
                             kFrameTime, /*is_handling_interaction=*/false,
                             /*has_active_low_latency_surface=*/true),
            0u);
  for (base::TimeDelta elapsed : {base::Seconds(2), base::Seconds(4),
                                  base::Seconds(6), base::Seconds(8)}) {
    const base::TimeTicks t = kFrameTime + elapsed;
    tick_clock_.SetNowTicks(t + base::Milliseconds(2));
    ASSERT_EQ(SelectLowLatency(deadlines, /*prefers_low_latency=*/true, t,
                               /*is_handling_interaction=*/false,
                               /*has_active_low_latency_surface=*/false),
              0u);
  }
  const base::TimeTicks second_nav_start =
      kFrameTime + kAndroidCustomFrameDeadlineNavigationMaxHoldDuration;
  const base::TimeTicks second_nav_next = second_nav_start + base::Seconds(2);

  tick_clock_.SetNowTicks(second_nav_start + base::Milliseconds(2));
  const FrameDeadlineDecider::QueryResult second_nav_first =
      decider_->QueryDeadline(deadlines, k120HzVsyncInterval,
                              k120HzAllowedBuffers, second_nav_start,
                              std::nullopt, /*is_handling_interaction=*/false,
                              /*prefers_low_latency=*/true,
                              /*has_active_low_latency_surface=*/true);
  decider_->CommitDeadline(deadlines, k120HzVsyncInterval, k120HzAllowedBuffers,
                           second_nav_start, /*is_handling_interaction=*/false,
                           second_nav_first, /*prefers_low_latency=*/true,
                           /*has_active_low_latency_surface=*/true);
  tick_clock_.SetNowTicks(second_nav_next + base::Milliseconds(2));
  const FrameDeadlineDecider::QueryResult second_nav_second =
      decider_->QueryDeadline(deadlines, k120HzVsyncInterval,
                              k120HzAllowedBuffers, second_nav_next,
                              std::nullopt, /*is_handling_interaction=*/false,
                              /*prefers_low_latency=*/true,
                              /*has_active_low_latency_surface=*/true);

  EXPECT_TRUE(second_nav_first.is_low_latency_selection());
  EXPECT_EQ(second_nav_first.deadline_index, 0u);
  EXPECT_TRUE(second_nav_second.is_low_latency_selection());
  EXPECT_EQ(second_nav_second.deadline_index, 0u);
}

TEST_F(AndroidLowLatencyFrameDeadlineDeciderTest,
       RootOnlyLowLatencyYieldsDuringInteractionEndGracePeriod) {
  const auto deadlines = CreatePossibleDeadlines(
      1, {PossibleDeadline(1, base::Milliseconds(6), base::Milliseconds(14)),
          PossibleDeadline(2, base::Milliseconds(14), base::Milliseconds(22)),
          PossibleDeadline(3, base::Milliseconds(30), base::Milliseconds(38))});
  const base::TimeTicks mid_scroll_root_time =
      kFrameTime + 2 * k120HzVsyncInterval;
  const base::TimeTicks after_grace_root_time =
      mid_scroll_root_time + base::Milliseconds(60);
  tick_clock_.SetNowTicks(kFrameTime + base::Milliseconds(2));
  ASSERT_EQ(SelectLowLatency(deadlines, /*prefers_low_latency=*/true,
                             kFrameTime, /*is_handling_interaction=*/true,
                             /*has_active_low_latency_surface=*/false),
            2u);

  tick_clock_.SetNowTicks(mid_scroll_root_time + base::Milliseconds(2));
  const FrameDeadlineDecider::QueryResult mid_scroll_root =
      decider_->QueryDeadline(deadlines, k120HzVsyncInterval,
                              k120HzAllowedBuffers, mid_scroll_root_time,
                              std::nullopt, /*is_handling_interaction=*/false,
                              /*prefers_low_latency=*/true,
                              /*has_active_low_latency_surface=*/false);
  decider_->CommitDeadline(deadlines, k120HzVsyncInterval, k120HzAllowedBuffers,
                           mid_scroll_root_time,
                           /*is_handling_interaction=*/false, mid_scroll_root,
                           /*prefers_low_latency=*/true,
                           /*has_active_low_latency_surface=*/false);
  tick_clock_.SetNowTicks(after_grace_root_time + base::Milliseconds(2));
  const FrameDeadlineDecider::QueryResult after_grace_root =
      decider_->QueryDeadline(deadlines, k120HzVsyncInterval,
                              k120HzAllowedBuffers, after_grace_root_time,
                              std::nullopt, /*is_handling_interaction=*/false,
                              /*prefers_low_latency=*/true,
                              /*has_active_low_latency_surface=*/false);

  EXPECT_FALSE(mid_scroll_root.is_low_latency_selection());
  EXPECT_EQ(mid_scroll_root.reason,
            FrameDeadlineDecider::SelectionReason::kOngoingSequence);
  EXPECT_EQ(mid_scroll_root.deadline_index, 2u);
  EXPECT_TRUE(after_grace_root.is_low_latency_selection());
  EXPECT_EQ(after_grace_root.deadline_index, 0u);
}

#endif  // BUILDFLAG(IS_ANDROID)

TEST_F(FrameDeadlineDeciderTest,
       VsyncSubsamplingShiftsPlatformPreferredDeadline) {
  auto deadlines = CreatePossibleDeadlines(
      0, {PossibleDeadline(1, base::Milliseconds(8), base::Milliseconds(16)),
          PossibleDeadline(2, base::Milliseconds(16), base::Milliseconds(24)),
          PossibleDeadline(3, base::Milliseconds(24), base::Milliseconds(32))});

  // Shifts by (subsampling_factor - 1) when preferred latch_delta (8ms) is
  // shorter than `vsync_interval`.
  EXPECT_EQ(0u, FrameDeadlineDecider::GetPlatformPreferredDeadlineIndex(
                    deadlines, base::Milliseconds(8), 1));
  EXPECT_EQ(1u, FrameDeadlineDecider::GetPlatformPreferredDeadlineIndex(
                    deadlines, base::Milliseconds(16), 2));
  EXPECT_EQ(2u, FrameDeadlineDecider::GetPlatformPreferredDeadlineIndex(
                    deadlines, base::Milliseconds(24), 3));
  // Out-of-bounds factor clamps to the last available timeline.
  EXPECT_EQ(2u, FrameDeadlineDecider::GetPlatformPreferredDeadlineIndex(
                    deadlines, base::Milliseconds(32), 4));

  // When SF's app work duration is < 1 * P (e.g. 6.5ms at 120Hz), shifts by
  // (factor - 1) = 1 to 14.83ms without overshooting to 23.17ms.
  auto short_latch_deadlines = CreatePossibleDeadlines(
      0, {PossibleDeadline(1, base::Milliseconds(6.5), base::Milliseconds(16)),
          PossibleDeadline(2, base::Milliseconds(14.83),
                           base::Milliseconds(24.33)),
          PossibleDeadline(3, base::Milliseconds(23.17),
                           base::Milliseconds(32.67))});
  EXPECT_EQ(1u, FrameDeadlineDecider::GetPlatformPreferredDeadlineIndex(
                    short_latch_deadlines, base::Milliseconds(16.666), 2));

  // If the OS-preferred latch_delta already covers `vsync_interval` (e.g.
  // 16.6ms app work duration at 120Hz), do not shift.
  auto long_latch_deadlines = CreatePossibleDeadlines(
      0, {PossibleDeadline(1, base::Milliseconds(16.6), base::Milliseconds(33)),
          PossibleDeadline(2, base::Milliseconds(24.9),
                           base::Milliseconds(41.3))});
  EXPECT_EQ(0u, FrameDeadlineDecider::GetPlatformPreferredDeadlineIndex(
                    long_latch_deadlines, base::Milliseconds(16.666), 2));

  // QueryDeadline early-outs to the shifted index regardless of
  // `use_platform_preferred_deadlines`.
  for (bool use_platform_preferred : {true, false}) {
    FrameDeadlineDecider decider(use_platform_preferred);
    const FrameDeadlineDecider::QueryResult result = decider.QueryDeadline(
        deadlines, base::Milliseconds(16), /*max_allowed_buffers=*/3,
        base::TimeTicks(), std::nullopt, /*is_handling_interaction=*/false,
        /*prefers_low_latency=*/false,
        /*has_active_low_latency_surface=*/false,
        /*vsync_subsampling_factor=*/2);
    EXPECT_EQ(result.deadline_index, 1u);
    EXPECT_EQ(result.reason,
              FrameDeadlineDecider::SelectionReason::kPlatformPreferred);
  }
}

}  // namespace
}  // namespace viz
